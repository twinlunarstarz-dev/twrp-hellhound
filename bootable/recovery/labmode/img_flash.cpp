/*
 * img_flash.cpp - implementation of the img-class pipeline. Ordering follows
 * spec section 4 exactly: nothing is written to any target before the hash
 * gate, structural gates, quota plan and swap intent are all durable. The
 * function journals its own action records (quota evictions, gate refusals
 * are surfaced through the result for the runner's uniform outcome record).
 */
#include "img_flash.hpp"
#include "json_mini.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "gates.hpp"
#include "quotas.hpp"
#include "sha256.hpp"
#include "sparse_convert.hpp"
#include "validate_img.hpp"

namespace lab {

static const long long kBootSanityCapBytes = 64ll << 20;

static bool DirUsageRecursive(const std::string& dir, long long& bytes_out) {
    DIR* d = opendir(dir.c_str());
    if (d == NULL) return true; /* missing dir counts as zero */
    struct dirent* ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        std::string child = dir + "/" + ent->d_name;
        struct stat st;
        if (stat(child.c_str(), &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (!DirUsageRecursive(child, bytes_out)) {
                closedir(d);
                return false;
            }
        } else if (S_ISREG(st.st_mode)) {
            bytes_out += (long long)st.st_size;
        }
    }
    closedir(d);
    return true;
}

struct MtimePath {
    long long mtime;
    std::string path;
};

static void ListFilesByMtimeAsc(const std::string& dir, std::vector<MtimePath>& out) {
    DIR* d = opendir(dir.c_str());
    if (d == NULL) return;
    struct dirent* ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        std::string child = dir + "/" + ent->d_name;
        struct stat st;
        if (stat(child.c_str(), &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            ListFilesByMtimeAsc(child, out);
        } else if (S_ISREG(st.st_mode)) {
            MtimePath mp;
            mp.mtime = (long long)st.st_mtime;
            mp.path = child;
            out.push_back(mp);
        }
    }
    closedir(d);
    std::sort(out.begin(), out.end(), [](const MtimePath& a, const MtimePath& b) {
        return a.mtime < b.mtime;
    });
}

static bool EvictArea(const std::string& dir, long long need_bytes, long long& freed_out) {
    std::vector<MtimePath> files;
    ListFilesByMtimeAsc(dir, files);
    freed_out = 0;
    struct stat st;
    for (size_t i = 0; i < files.size() && freed_out < need_bytes; i++) {
        if (stat(files[i].path.c_str(), &st) != 0) continue;
        long long sz = S_ISREG(st.st_mode) ? (long long)st.st_size : 0;
        if (unlink(files[i].path.c_str()) == 0) freed_out += sz;
    }
    return freed_out >= need_bytes;
}

bool ResolveImgTarget(const LabdContext& ctx, const std::string& target_name,
                      std::string& resolved_path, std::string& err) {
    PartitionMap layout;
    if (!ctx.opts.layout_path.empty()) {
        if (!layout.LoadTsv(ctx.opts.layout_path, err)) return false;
    } else {
        layout = PartitionMap();
    }
    const PartitionInfo* info = layout.Find(target_name);
    if (info == NULL || info->key != info->token || !info->writable || AbsoluteDenyPartition(info->key)) {
        err = "target outside writable partition map: " + target_name;
        return false;
    }
    const std::string key = info->key;
    if (!ctx.opts.sim_blocks.empty()) {
        resolved_path = ctx.opts.sim_blocks + "/" + key + ".img";
        struct stat st;
        if (lstat(resolved_path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) {
            err = "simulated block file missing or not a regular file: " + resolved_path;
            return false;
        }
        return true;
    }
    std::vector<std::string> candidates;
    candidates.push_back(info->node);
    if (!IsHardwareBootTarget(info) && info->number > 0)
        candidates.push_back("/dev/block/mmcblk0p" + std::to_string(info->number));
    if (IsHardwareBootTarget(info))
        candidates.push_back(key == "pboot0" ? "/dev/block/mmcblk0boot0" : "/dev/block/mmcblk0boot1");
    struct stat st;
    for (size_t i = 0; i < candidates.size(); ++i) {
        if (candidates[i].empty() || AbsoluteDenyName(info->name)) continue;
        if (lstat(candidates[i].c_str(), &st) != 0 || !S_ISBLK(st.st_mode)) continue;
        resolved_path = candidates[i];
        return true;
    }
    err = "target block node not present: " + target_name;
    return false;
}


bool ValidateStagedBootImage(const LabItem& item, const std::string& staged_path,
                             long long part_size, std::string& err, bool* io_error) {
    if (io_error != NULL) *io_error = false;
    err.clear();
    struct stat st;
    if (stat(staged_path.c_str(), &st) != 0) {
        if (io_error != NULL) *io_error = true;
        err = "staged path vanished: " + staged_path;
        return false;
    }
    long long fsize = (long long)st.st_size;
    if (fsize > kBootSanityCapBytes) {
        err = "boot-lineage image exceeds sanity cap";
        return false;
    }
    FILE* fp = fopen(staged_path.c_str(), "rb");
    if (fp == NULL) {
        if (io_error != NULL) *io_error = true;
        err = "staged reopen failed";
        return false;
    }
    unsigned char* buf = (unsigned char*)malloc((size_t)fsize);
    if (buf == NULL) {
        fclose(fp);
        if (io_error != NULL) *io_error = true;
        err = "geometry buffer alloc failed";
        return false;
    }
    size_t got = fread(buf, 1, (size_t)fsize, fp);
    fclose(fp);
    bool ok = false;
    if ((long long)got != fsize) {
        if (io_error != NULL) *io_error = true;
        err = "staged short read";
    } else if (item.dtb_policy != "appended") {
        err = "boot candidate must declare dtb:appended (dtb:none refused on this LK chain)";
    } else if (!ValidateBootGeometryBytes(buf, (size_t)fsize, part_size, err)) {
        err = "boot geometry gate: " + err;
    } else {
        size_t dtb_off = 0;
        long long ts = 0;
        if (!FindAppendedDtb(buf, (size_t)fsize, dtb_off, ts, err)) {
            err = "appended-DTB gate: " + err;
        } else {
            char gbuf[160];
            snprintf(gbuf, sizeof(gbuf), "boot geometry ok; dtb found off=%zu totalsize=%lld", dtb_off, ts);
            err = gbuf;
            ok = true;
        }
    }
    free(buf);
    return ok;
}

static bool BootSanityGate(const LabItem& item, const std::string& staged_path,
                           long long part_size, ImgItemResult& out) {
    std::string err;
    bool io_error = false;
    if (ValidateStagedBootImage(item, staged_path, part_size, err, &io_error)) {
        out.detail = err;
        return true;
    }
    out.verdict = io_error ? VERDICT_HARNESS_ERROR : VERDICT_VALIDATION_FAIL;
    out.detail = err;
    return false;
}

bool QuotaCheckAndEvict(LabdContext& ctx, long long demand_bytes, std::string& err) {
    UsageMap u;
    u.stage_bytes = u.logs_bytes = u.inbox_bytes = u.journal_bytes = u.backups_bytes = 0;
    DirUsageRecursive(ctx.paths.stage, u.stage_bytes);
    DirUsageRecursive(ctx.paths.logs, u.logs_bytes);
    DirUsageRecursive(ctx.paths.inbox, u.inbox_bytes);
    DirUsageRecursive(ctx.paths.backup, u.backups_bytes);
    struct stat jst;
    if (stat(ctx.paths.journal_path.c_str(), &jst) == 0) {
        u.journal_bytes = (long long)jst.st_size;
    }
    std::vector<EvictionPlanStep> plan;
    if (!PlanEviction(u, demand_bytes, TW_LAB_SOFT_CAP_BYTES, plan)) {
        err = "quota soft cap exceeded even after full eviction planning";
        return false;
    }
    for (size_t i = 0; i < plan.size(); i++) {
        std::string dir;
        if (plan[i].area == "stage") dir = ctx.paths.stage;
        else if (plan[i].area == "logs") dir = ctx.paths.logs;
        else dir = ctx.paths.inbox;
        long long freed = 0;
        EvictArea(dir, plan[i].bytes_to_free, freed);
    }
    if (!plan.empty()) {
        std::string detail = "quota eviction executed ";
        for (size_t i = 0; i < plan.size(); i++) {
            detail += plan[i].area;
            detail += ":";
            detail += std::to_string(plan[i].bytes_to_free);
            detail += " ";
        }
        std::string jerr;
        ctx.journal.Record("", "intent", "ok", detail, std::vector<std::string>(), "", jerr);
    }
    return true;
}

static void PruneBackupGenerations(const LabdContext& ctx, const std::string& target_name) {
    std::vector<MtimePath> files;
    DIR* d = opendir(ctx.paths.backup.c_str());
    if (d == NULL) return;
    struct dirent* ent;
    std::string prefix = target_name + "-";
    while ((ent = readdir(d)) != NULL) {
        std::string name = ent->d_name;
        if (name.compare(0, prefix.size(), prefix) != 0) continue;
        if (name.size() >= 4 && name.compare(name.size() - 4, 4, ".tmp") == 0) continue;
        std::string child = ctx.paths.backup + "/" + name;
        struct stat st;
        if (stat(child.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) continue;
        MtimePath mp;
        mp.mtime = (long long)st.st_mtime;
        mp.path = child;
        files.push_back(mp);
    }
    closedir(d);
    std::sort(files.begin(), files.end(), [](const MtimePath& a, const MtimePath& b) {
        return a.mtime > b.mtime; /* newest first */
    });
    for (size_t i = TW_LAB_BACKUP_GENS; i < files.size(); i++) {
        unlink(files[i].path.c_str());
    }
}

static bool HashOpenTargetExtent(BlockTarget* target, unsigned long long len,
                             std::string& actual, std::string& err) {
    const size_t chunk = 1024 * 1024;
    std::vector<unsigned char> buf(chunk);
    Sha256 hash;
    unsigned long long off = 0;
    while (off < len) {
        size_t n = static_cast<size_t>(std::min<unsigned long long>(chunk, len - off));
        if (!target->PreRead(buf.data(), n, off)) { err = "target read failed during verify-only hash"; return false; }
        hash.Update(buf.data(), n);
        off += n;
    }
    unsigned char digest[32];
    hash.Final(digest);
    actual = Sha256::HexDigestString(digest);
    return true;
}

bool HashImgTargetExtent(const LabdContext& ctx, const std::string& target_name,
                         unsigned long long extent_len, std::string& actual_sha256,
                         std::string& err) {
    std::string resolved;
    if (!ResolveImgTarget(ctx, target_name, resolved, err)) return false;
    BlockTarget* target = ctx.opts.sim_blocks.empty()
        ? static_cast<BlockTarget*>(new DevBlockTarget(resolved))
        : static_cast<BlockTarget*>(new FileBlockTarget(resolved));
    if (!target->OpenRO(err)) {
        delete target;
        err = "cannot open target for verification: " + resolved;
        return false;
    }
    bool ok = HashOpenTargetExtent(target, extent_len, actual_sha256, err);
    target->Close();
    delete target;
    return ok;
}

bool IsBootPathPartition(const std::string& key) {
    return key == "p8" || key == "p9" || key == "p21" || key == "pboot0" || key == "pboot1";
}

bool BootPathPriorHashBankedInJournal(const std::string& journal_path,
                                      const std::string& session_id,
                                      const std::string& target,
                                      std::string& prior_sha) {
    FILE* fp = fopen(journal_path.c_str(), "rb");
    if (fp == NULL) return false;
    char line[8192];
    bool found = false;
    while (fgets(line, sizeof(line), fp) != NULL) {
        JsonValue v;
        std::string perr;
        if (!JsonParse(line, v, perr)) continue;
        const JsonValue* ev = v.Find("event");
        const JsonValue* sv = v.Find("session");
        const JsonValue* tv = v.Find("target");
        const JsonValue* pv = v.Find("prior_sha");
        std::string evs, svs, tvs, pvs;
        if (ev == NULL || sv == NULL || tv == NULL || pv == NULL) continue;
        if (!ev->AsString(evs) || !sv->AsString(svs) || !tv->AsString(tvs) || !pv->AsString(pvs)) continue;
        if (evs != "prior_hash" || svs != session_id || tvs != target) continue;
        if (!IsLowerHex64(pvs)) continue;
        prior_sha = pvs;
        found = true;
    }
    fclose(fp);
    return found;
}

bool BootPathBankedRollbackGate(LabdContext& ctx, const std::string& batch_id,
                                const std::string& target, BlockTarget* target_obj,
                                unsigned long long extent_len, std::string& prior_sha,
                                std::string& err) {
    prior_sha.clear();
    if (!IsBootPathPartition(target)) return true;
    const std::string sid = SessionId(ctx);
    if (BootPathPriorHashBankedInJournal(ctx.paths.journal_path, sid, target, prior_sha)) return true;
    if (target_obj == NULL || extent_len == 0) {
        err = "boot-path banked rollback refused: no prior-content hash in journal this session and no target extent to dump";
        return false;
    }
    std::string sha;
    std::string herr;
    if (!HashOpenTargetExtent(target_obj, extent_len, sha, herr)) {
        err = "boot-path banked rollback refused: auto-dump of current target content failed: " + herr;
        return false;
    }
    std::vector<std::string> shas;
    shas.push_back(sha);
    std::string extra = "\"session\":\"" + sid + "\",\"target\":\"" + target +
                        "\",\"prior_sha\":\"" + sha + "\",\"extent_len\":" +
                        std::to_string(extent_len);
    std::string jerr;
    if (!ctx.journal.Record(batch_id, "prior_hash", "ok",
                            "target=" + target + " prior_sha=" + sha +
                            " extent_len=" + std::to_string(extent_len),
                            shas, extra, jerr)) {
        err = "boot-path banked rollback refused: prior-content hash could not be captured in journal this session: " + jerr;
        return false;
    }
    prior_sha = sha;
    return true;
}

static bool CheckTargetGeometry(const LabdContext& ctx, const LabItem& item,
                                const std::string& resolved, std::string& err) {
    PartitionInfo info;
    PartitionMap layout;
    if (!ResolvePartitionGeometry(ctx.opts.layout_path, item.img_target, info, layout, err)) return false;
    struct stat st;
    if (lstat(resolved.c_str(), &st) != 0) { err = "target vanished before geometry census"; return false; }
    if (ctx.opts.sim_blocks.empty() && !S_ISBLK(st.st_mode)) { err = "device target is not a direct block node: " + resolved; return false; }
    if (!ctx.opts.sim_blocks.empty()) {
        if (!S_ISREG(st.st_mode) || static_cast<long long>(st.st_size) != info.length) {
            err = "simulated target length does not match partition layout: " + item.img_target;
            return false;
        }
        return true;
    }
    Census census;
    if (!CensusBlockNode(info, census, err)) return false;
    if (census.path != resolved) { err = "fresh block census resolved a different target: " + item.img_target; return false; }
    if (census.length != info.length) { err = "fresh block census length mismatch: " + item.img_target; return false; }
    if (census.offset < 0 || census.offset != info.offset) {
        err = "fresh block census offset mismatch or unavailable: " + item.img_target;
        return false;
    }
    return true;
}

static bool FlashCancelRequested(void* opaque) {
    LabdContext* ctx = static_cast<LabdContext*>(opaque);
    return ctx != NULL && (ctx->stop_requested || ctx->abort_requested);
}

static void FlashProgress(void* opaque, unsigned long long chunk, unsigned long long chunks) {
    LabdContext* ctx = static_cast<LabdContext*>(opaque);
    if (ctx == NULL) return;
    ctx->state.progress_chunk = chunk;
    ctx->state.progress_chunks = chunks;
    ctx->state.progress_pct = chunks == 0 ? 0U : (unsigned int)((chunk * 100ULL) / chunks);
    std::string serr;
    StateSave(ctx->paths.state_path, ctx->state, serr);
    NotifyState(*ctx);
}

bool FlashImgItem(LabdContext& ctx, const std::string& batch_id, long long seq,
                  const LabItem& item, ImgItemResult& out) {
    out = ImgItemResult();
    std::string err;
    std::string mapped;
    if (!MapBatchBlob(ctx, batch_id, item.ref, mapped, err)) {
        out.verdict = VERDICT_HARNESS_ERROR;
        out.detail = err;
        return true;
    }
    struct stat rst;
    if (stat(mapped.c_str(), &rst) != 0) {
        out.verdict = VERDICT_HARNESS_ERROR;
        out.detail = "blob missing on device: " + mapped;
        return true;
    }

    std::string staged_path = mapped;
    out.converted_to_raw = false;
    {
        int fd = open(mapped.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) {
            out.verdict = VERDICT_HARNESS_ERROR;
            out.detail = "blob open failed for sparse probe";
            return true;
        }
        unsigned char probe[4];
        ssize_t pg = pread(fd, probe, 4, 0);
        close(fd);
        bool sparse = (pg == 4) && ImgIsSparse(probe, 4);
        if (sparse) {
            char seqbuf[32];
            snprintf(seqbuf, sizeof(seqbuf), "%lld", seq);
            std::string raw = ctx.paths.stage + "/" + batch_id + "-" + seqbuf + ".raw";
            if (!SparseToRawFile(mapped, raw, err)) {
                out.verdict = VERDICT_VALIDATION_FAIL;
                out.detail = "sparse conversion failed: " + err;
                return true;
            }
            staged_path = raw;
            out.converted_to_raw = true;
        }
    }
    std::string actual;
    std::string hash_err;
    if (!Sha256::HexFileSha256(staged_path, actual, hash_err)) {
        out.verdict = VERDICT_HARNESS_ERROR;
        out.detail = "sha256 gate I/O failure: " + hash_err;
        return true;
    }
    if (actual != item.sha256) {
        out.verdict = VERDICT_VALIDATION_FAIL;
        out.detail = "staged sha256 gate mismatch: want " + item.sha256 + " got " + actual;
        return true;
    }

    /* Gate 2: allowlist + absolute-deny re-check (defense in depth). */
    if (AbsoluteDenyPartition(item.img_target)) {
        out.verdict = VERDICT_VALIDATION_FAIL;
        out.detail = "absolute-deny partition refused at staging layer";
        return true;
    }
    if (FindTargetDef(item.img_target) == NULL) {
        out.verdict = VERDICT_VALIDATION_FAIL;
        out.detail = "target outside v1 allowlist at staging layer";
        return true;
    }

    /* Gate 3: token gates (sections 6.4/6.5). */
    std::string gate_err;
    if (!ValidateImgCeremony(item, gate_err)) {
        out.verdict = VERDICT_VALIDATION_FAIL;
        out.detail = gate_err;
        return true;
    }
    if (!CheckImgTokenGates(item, item.tokens, gate_err)) {
        out.verdict = VERDICT_TOKEN_MISSING;
        out.detail = gate_err;
        return true;
    }

    /* Gate 4: resolve concrete target path. */
    std::string resolved;
    if (!ResolveImgTarget(ctx, item.img_target, resolved, err)) {
        out.verdict = VERDICT_HARNESS_ERROR;
        out.detail = err;
        return true;
    }
    if (!CheckTargetGeometry(ctx, item, resolved, err)) {
        out.verdict = VERDICT_HARNESS_ERROR;
        out.detail = err;
        return true;
    }

    struct stat sst;
    if (stat(staged_path.c_str(), &sst) != 0) {
        out.verdict = VERDICT_HARNESS_ERROR;
        out.detail = "staged file vanished";
        return true;
    }
    out.extent_len = (unsigned long long)sst.st_size;
    out.staged_path = staged_path;

    /* Open the target abstraction (sim file vs dev node). */
    FileBlockTarget sim_target(resolved);
    DevBlockTarget dev_target(resolved);
    BlockTarget* target = ctx.opts.sim_blocks.empty()
                            ? (BlockTarget*)&dev_target
                            : (BlockTarget*)&sim_target;
    if (!target->OpenRO(err)) {
        out.verdict = VERDICT_HARNESS_ERROR;
        out.detail = err;
        return true;
    }
    long long part_size = (long long)target->SizeBytes();
    if (part_size <= 0) {
        target->Close();
        out.verdict = VERDICT_HARNESS_ERROR;
        out.detail = "target size unavailable: " + resolved;
        return true;
    }

    /* Gate 5: boot-lineage structural gates for p8/p9 (spec 4.2.1/4.2.2). */
    if (item.img_target == "p8" || item.img_target == "p9") {
        if (!BootSanityGate(item, staged_path, part_size, out)) {
            target->Close();
            return true;
        }
    }

    /* Gate 6: extent fit (section 4.2.5). */
    if (!CheckExtentFit((long long)out.extent_len, part_size, err)) {
        target->Close();
        out.verdict = VERDICT_VALIDATION_FAIL;
        out.detail = "extent fit gate: " + err;
        return true;
    }

    /* Gate 6b: boot-path banked-rollback (card E1; system treated as
     * boot-path per the orchestrator ruling). Auto-dumps current target content
     * into the journal this session; refuses the write if it cannot. */
    if (item.img_mode == "swap" && IsBootPathPartition(item.img_target)) {
        std::string prior_sha;
        if (!BootPathBankedRollbackGate(ctx, batch_id, item.img_target, target,
                                        out.extent_len, prior_sha, err)) {
            target->Close();
            out.verdict = VERDICT_HARNESS_ERROR;
            out.detail = err;
            return true;
        }
        out.prior_sha256 = prior_sha;
    }

    /* verify-only mode (section 6.2): every structural gate above has now
     * run; the write phase is intentionally skipped. */
    if (item.img_mode == "verify-only") {
        std::string actual_target;
        if (!HashOpenTargetExtent(target, out.extent_len, actual_target, err) || actual_target != item.target_sha256) {
            target->Close();
            out.verdict = VERDICT_VALIDATION_FAIL;
            out.detail = "verify-only target hash mismatch: want " + item.target_sha256 + " got " + actual_target;
            return true;
        }
        target->Close();
        out.verdict = VERDICT_OK;
        out.detail = "verify-only: target hash and all gates passed (no write performed)";
        return true;
    }

    /* Gate 7: quota pre-check with eviction planning (section 6.1). */
    long long demand = out.converted_to_raw ? (long long)out.extent_len : 0;
    if (!QuotaCheckAndEvict(ctx, demand, err)) {
        target->Close();
        out.verdict = VERDICT_VALIDATION_FAIL;
        out.detail = err;
        return true;
    }

    /* Backup generation pruning keeps the protected backup area bounded. */
    PruneBackupGenerations(ctx, item.img_target);

    /* Swap intent persisted BEFORE any write (R12/D6 ordering). */
    ActiveSwapInfo swap;
    swap.target = item.img_target;
    swap.staged_sha = item.sha256;
    swap.backup_path = ctx.paths.backup + "/batch_" + batch_id + "_" + item.img_target + ".bak";
    swap.extent_len = (long long)out.extent_len;
    swap.started_utc = UtcNowString();
    ctx.state.active_swap = swap;
    ctx.state.active_swap.valid = true;
    ctx.state.progress_target = item.img_target;
    ctx.state.progress_chunk = 0;
    ctx.state.progress_chunks = 0;
    ctx.state.progress_pct = 0;
    std::string serr;
    if (!StateSave(ctx.paths.state_path, ctx.state, serr)) {
        ctx.state.active_swap.valid = false;
        target->Close();
        out.verdict = VERDICT_HARNESS_ERROR;
        out.detail = "failed to persist active-swap intent; no write attempted: " + serr;
        return true;
    }
    NotifyState(ctx);

    const PartitionInfo* hw_info = FindPartition(item.img_target);
    bool hardware_boot = hw_info != NULL && IsHardwareBootTarget(hw_info);
    bool force_ro_cleared = false;
    if (hardware_boot) {
        if (!SetHardwareBootForceRo(*hw_info, false, ctx.opts.sim_blocks, err)) {
            ctx.state.active_swap.valid = false;
            StateSave(ctx.paths.state_path, ctx.state, serr);
            target->Close();
            out.verdict = VERDICT_HARNESS_ERROR;
            out.detail = "failed to enable hardware-boot flash gate: " + err;
            return true;
        }
        force_ro_cleared = true;
        ctx.state.active_swap.force_ro_cleared = true;
        if (!StateSave(ctx.paths.state_path, ctx.state, serr)) {
            std::string restore_err;
            SetHardwareBootForceRo(*hw_info, true, ctx.opts.sim_blocks, restore_err);
            ctx.state.active_swap.valid = false;
            ctx.state.active_swap.force_ro_cleared = false;
            StateSave(ctx.paths.state_path, ctx.state, serr);
            target->Close();
            out.verdict = VERDICT_HARNESS_ERROR;
            out.detail = "failed to persist hardware-boot gate transition; no write attempted: " + serr;
            return true;
        }
        std::string gate_journal_err;
        if (!ctx.journal.Record(batch_id, "force_ro_clear", "ok",
                                "target=" + item.img_target, std::vector<std::string>(), "", gate_journal_err)) {
            std::string restore_err;
            SetHardwareBootForceRo(*hw_info, true, ctx.opts.sim_blocks, restore_err);
            ctx.state.active_swap.valid = false;
            ctx.state.active_swap.force_ro_cleared = false;
            StateSave(ctx.paths.state_path, ctx.state, serr);
            target->Close();
            out.verdict = VERDICT_HARNESS_ERROR;
            out.detail = "failed to journal hardware-boot gate transition; no write attempted: " + gate_journal_err;
            return true;
        }
    }

    FlashRequest req;
    req.target = target;
    req.staged_path = staged_path;
    req.extent_len = (unsigned long long)out.extent_len;
    req.backup_dir = ctx.paths.backup;
    req.target_name = item.img_target;
    req.batch_id = batch_id;
    req.journal = &ctx.journal;
    req.commit_dir = ctx.paths.commit;
    req.active_swap_path = ctx.paths.active_swap_path;
    req.swap = swap;
    req.cancel_requested = FlashCancelRequested;
    req.cancel_opaque = &ctx;
    req.progress_fn = FlashProgress;
    req.progress_opaque = &ctx;
    Verdict v;
    bool flashed = GuardedFlash(req, err, v);
    out.backup_path = req.swap.backup_path;
    out.backup_sha = req.swap.backup_sha;
    ctx.state.active_swap = req.swap;
    bool force_ro_restored = true;
    if (hardware_boot && force_ro_cleared) {
        std::string ro_err;
        if (!SetHardwareBootForceRo(*hw_info, true, ctx.opts.sim_blocks, ro_err)) {
            force_ro_restored = false;
            err = err.empty() ? ro_err : err + "; hardware-boot force-ro restore failed: " + ro_err;
        } else {
            force_ro_cleared = false;
            ctx.state.active_swap.force_ro_cleared = false;
        }
        std::string ro_journal_err;
        ctx.journal.Record(batch_id, "force_ro_restore", force_ro_restored ? "ok" : VerdictMnemonic(VERDICT_HARNESS_ERROR),
                           "target=" + item.img_target + (force_ro_restored ? "" : " " + ro_err),
                           std::vector<std::string>(), "", ro_journal_err);
    }
    ctx.state.active_swap.force_ro_cleared = force_ro_cleared;
    target->Close();
    ctx.state.active_swap = req.swap;
    ctx.state.active_swap.force_ro_cleared = force_ro_cleared;
    if (!force_ro_restored) {
        out.verdict = VERDICT_HARNESS_ERROR;
        out.detail = err;
        ctx.state.verdict = VerdictMnemonic(VERDICT_HARNESS_ERROR);
        ctx.state.phase = "failing";
        StateSave(ctx.paths.state_path, ctx.state, serr);
        return true;
    }
    if (!flashed) {
        out.verdict = v;
        out.detail = err;
        if (!StateSave(ctx.paths.state_path, ctx.state, serr)) out.detail += "; state clear failed: " + serr;
    } else if (!err.empty()) {
        ctx.state.verdict = VerdictMnemonic(VERDICT_HARNESS_ERROR);
        ctx.state.phase = "failing";
        out.verdict = VERDICT_HARNESS_ERROR;
        out.detail = "flash committed but post-commit cleanup failed: " + err;
        StateSave(ctx.paths.state_path, ctx.state, serr);
    } else {
        ctx.state.active_swap.valid = false;
        ctx.state.progress_chunk = 0;
        ctx.state.progress_chunks = 0;
        ctx.state.progress_pct = 0;
        ctx.state.progress_target.clear();
        if (!StateSave(ctx.paths.state_path, ctx.state, serr)) {
            out.verdict = VERDICT_HARNESS_ERROR;
            out.detail = "flash committed but final state persistence failed: " + serr;
        } else {
            out.verdict = VERDICT_OK;
            out.detail = "flash committed; backup=" + req.swap.backup_path;
        }
    }
    NotifyState(ctx);
    return true;
}

}  // namespace lab