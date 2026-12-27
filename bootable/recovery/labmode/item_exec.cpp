/*
 * item_exec.cpp - process-class execution (spec section 3). frag/bin run as
 * contained grandchildren (setsid + rlimits + optional timeout wrapper) with
 * the authoritative SIGTERM -> grace -> SIGKILL ladder owned by labd. Probe
 * items NEVER spawn a shell: section 6.2 restricts them to a structured
 * read-only op whitelist executed in-process with O_RDONLY opens only, so a
 * write-capable probe cannot exist even if the manifest lies. Frag bodies are
 * capped at 64 KiB (section 6.2); inline_b64 payloads are materialized into
 * the per-batch log directory before execution. Bin blobs pass the static
 * armv7 ELF gate (section 6.2 / G16) before spawn. Abort requests arriving
 * mid-child collapse the deadline on the next monitor tick.
 */
#include "item_exec.hpp"

#include <fcntl.h>
#include <linux/fs.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "gates.hpp"
#include "manifest.hpp"
#include "sha256.hpp"
#include "validate_img.hpp"

namespace lab {

static const long long kFragMaxBytes = 64 * 1024;      /* section 6.2 */
static const long long kBinMaxBytes = 32 * 1024 * 1024; /* section 6.2 */
static const long long kProbeOpCap = 16 * 1024 * 1024; /* per-op read ceiling */
static const long long kCatLogCap = 64 * 1024;         /* protect log quota */

static std::string MapToolPath(const LabdContext& ctx, const std::string& declared) {
    if (declared == "/sbin/sh") return ctx.opts.sh_path;
    return declared;
}

/* --- probe: structured read-only ops, in-process -------------------------- */

/* Dev labels resolve to real block nodes on-device; under --sim-blocks the
 * same label maps onto a regular file so the host rig exercises identical
 * code paths (spec 2.1 dry-run requirement). */
static bool ResolveProbeNode(const LabdContext& ctx, const std::string& dev_label,
                             std::string& node, std::string& err) {
    if (AbsoluteDenyPartition(dev_label.c_str())) {
        err = "dev '" + dev_label + "' hits the absolute denylist";
        return false;
    }
    if (!ctx.opts.sim_blocks.empty()) {
        node = ctx.opts.sim_blocks + "/" + dev_label;
        return true;
    }
    node = std::string("/dev/block/") + dev_label;
    return true;
}

static void AppendProbeLine(const std::string& logpath, const std::string& line) {
    FILE* fp = fopen(logpath.c_str(), "a");
    if (fp == NULL) return;
    fprintf(fp, "%s\n", line.c_str());
    fclose(fp);
}

static Verdict RunProbeOps(const LabdContext& ctx, const std::string& batch_id,
                           long long seq, const LabItem& item, ProcessItemResult& out) {
    char seqbuf[32];
    snprintf(seqbuf, sizeof(seqbuf), "%lld", seq);
    std::string logdir = ctx.paths.logs + "/" + batch_id;
    EnsureDirTree(logdir);
    std::string logpath = logdir + "/" + seqbuf + ".probe.log";
    FILE* logfile = fopen(logpath.c_str(), "w");
    if (logfile != NULL) fclose(logfile);

    bool any_error = false;
    std::string first_error;
    for (size_t i = 0; i < item.ops.size(); i++) {
        const ProbeOp& po = item.ops[i];
        std::string node, err;
        if (!ResolveProbeNode(ctx, po.dev, node, err)) {
            any_error = true;
            if (first_error.empty()) first_error = err;
            AppendProbeLine(logpath, std::string("op ") + seqbuf + "." +
                           std::to_string(i) + ": REFUSED " + err);
            continue;
        }
        int fd = open(node.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) {
            any_error = true;
            if (first_error.empty())
                first_error = po.kind + " " + node + ": " + strerror(errno);
            AppendProbeLine(logpath, "op open failed: " + node + " " + strerror(errno));
            continue;
        }
        if (po.kind == "blockdev") {
            unsigned long long size64 = 0;
            int okblk = 0;
#ifdef BLKGETSIZE64
            if (ioctl(fd, BLKGETSIZE64, &size64) == 0) okblk = 1;
#endif
            int ro = 0;
#ifdef BLKROGET
            if (ioctl(fd, BLKROGET, &ro) == 0) { /* ro flag recorded below */ }
#endif
            char line[192];
            if (okblk) {
                snprintf(line, sizeof(line),
                         "blockdev %s size=%llu ro=%d", po.dev.c_str(), size64, ro);
            } else {
                snprintf(line, sizeof(line), "blockdev %s ioctl_unavailable",
                         po.dev.c_str());
            }
            AppendProbeLine(logpath, line);
            close(fd);
            continue;
        }

        long long off = po.off;
        long long want = (po.len > 0) ? po.len : kProbeOpCap;
        if (want > kProbeOpCap) want = kProbeOpCap;

        if (po.kind == "sha256") {
            Sha256 hasher;
            static unsigned char buf[65536];
            long long remaining = want;
            while (remaining > 0) {
                ssize_t got = pread(fd, buf, (size_t)((remaining < (long long)sizeof(buf))
                                                           ? remaining
                                                           : (long long)sizeof(buf)),
                                    (off_t)off);
                if (got < 0) break;
                if (got == 0) break; /* EOF reached */
                hasher.Update(buf, (size_t)got);
                off += got;
                remaining -= got;
            }
            unsigned char digest[32];
            hasher.Final(digest);
            AppendProbeLine(logpath, "sha256 " + po.dev + " off=" + std::to_string(po.off) +
                                  " hex=" + Sha256::HexDigestString(digest));
            close(fd);
            continue;
        }

        /* dd-read and cat share the streaming copy path. */
        Sha256 hasher;
        static unsigned char buf[65536];
        long long done_total = 0;
        bool truncated_for_log = false;
        while (done_total < want) {
            size_t chunk = (size_t)((want - done_total < (long long)sizeof(buf))
                                        ? want - done_total
                                        : (long long)sizeof(buf));
            ssize_t got = pread(fd, buf, chunk, (off_t)(po.off + done_total));
            if (got < 0) {
                any_error = true;
                if (first_error.empty())
                    first_error = po.kind + " " + node + ": " + strerror(errno);
                break;
            }
            if (got == 0) break; /* EOF: short reads are findings, not errors */
            hasher.Update(buf, (size_t)got);
            if (po.kind == "cat" && done_total + got <= kCatLogCap) {
                std::string chunk((const char*)buf, (size_t)got);
                for (size_t q = 0; q < chunk.size(); q++) {
                    unsigned char uc = (unsigned char)chunk[q];
                    if (uc < 0x20 || uc > 0x7e) chunk[q] = '.';
                }
                AppendProbeLine(logpath, "cat-chunk " + chunk);
            } else if (po.kind == "cat") {
                truncated_for_log = true;
            }
            done_total += got;
        }
        AppendProbeLine(logpath, std::string(po.kind) + " " + po.dev +
                      " off=" + std::to_string(po.off) +
                      " bytes_read=" + std::to_string(done_total) +
                      (truncated_for_log ? " log_truncated" : ""));
        close(fd);
    }
    if (any_error) {
        out.verdict = VERDICT_HARNESS_ERROR;
        out.detail = "probe op failure: " + first_error;
        out.expect_matched = true;
        return out.verdict;
    }
    out.verdict = VERDICT_OK;
    out.detail = "probe ops complete: " + std::to_string(item.ops.size()) + " -> " + logpath;
    out.expect_matched = true; /* expectation fields are inert for probe class */
    return out.verdict;
}

/* --- frag inline materialization ------------------------------------------ */

static bool MaterializeInlineScript(const LabdContext& ctx, const std::string& batch_id,
                                    long long seq, const std::string& b64,
                                    std::string& path_out, std::string& err) {
    std::string decoded;
    if (!Base64Decode(b64, decoded, err)) return false;
    if ((long long)decoded.size() > kFragMaxBytes) {
        err = "inline frag exceeds 64 KiB cap";
        return false;
    }
    std::string logdir = ctx.paths.logs + "/" + batch_id;
    if (!EnsureDirTree(logdir)) {
        err = "cannot create log dir " + logdir;
        return false;
    }
    char name[64];
    snprintf(name, sizeof(name), "/inline-%lld.sh", seq);
    std::string path = logdir + name;
    FILE* fp = fopen(path.c_str(), "wb");
    if (fp == NULL) {
        err = "cannot write inline script " + path;
        return false;
    }
    if (!decoded.empty()) fwrite(decoded.data(), 1, decoded.size(), fp);
    fclose(fp);
    chmod(path.c_str(), 0644);
    path_out = path;
    return true;
}

/* --- main entry ------------------------------------------------------------- */

bool ExecuteProcessItem(LabdContext& ctx, const std::string& batch_id,
                        long long seq, const LabItem& item, ProcessItemResult& out) {
    out = ProcessItemResult();
    std::string err;

    if (item.cls == ITEM_CLASS_PROBE) {
        RunProbeOps(ctx, batch_id, seq, item, out);
        return out.verdict == VERDICT_OK;
    }

    std::string mapped;
    if (item.cls == ITEM_CLASS_FRAG && !item.inline_b64.empty()) {
        if (!MaterializeInlineScript(ctx, batch_id, seq, item.inline_b64, mapped, err)) {
            out.verdict = VERDICT_HARNESS_ERROR;
            out.detail = err;
            return false;
        }
    } else {
        if (!MapBatchBlob(ctx, batch_id, item.ref, mapped, err)) {
            out.verdict = VERDICT_HARNESS_ERROR;
            out.detail = err;
            return false;
        }
    }
    struct stat st;
    if (stat(mapped.c_str(), &st) != 0) {
        out.verdict = VERDICT_HARNESS_ERROR;
        out.detail = "blob missing on device: " + mapped;
        return false;
    }
    if (item.cls == ITEM_CLASS_FRAG && st.st_size > kFragMaxBytes) {
        out.verdict = VERDICT_VALIDATION_FAIL;
        out.detail = "frag body exceeds 64 KiB cap";
        return false;
    }
    if (item.cls == ITEM_CLASS_BIN) {
        if (st.st_size > kBinMaxBytes || st.st_size <= 0) {
            out.verdict = VERDICT_VALIDATION_FAIL;
            out.detail = "bin blob outside 1..32 MiB envelope";
            return false;
        }
        /* Static armv7 gate (G16): read the blob once, verify offline. */
        std::vector<unsigned char> blob((size_t)st.st_size);
        int bfd = open(mapped.c_str(), O_RDONLY | O_CLOEXEC);
        if (bfd < 0) {
            out.verdict = VERDICT_HARNESS_ERROR;
            out.detail = std::string("bin open failed: ") + strerror(errno);
            return false;
        }
        size_t got = 0;
        while (got < blob.size()) {
            ssize_t n = read(bfd, blob.data() + got, blob.size() - got);
            if (n <= 0) break;
            got += (size_t)n;
        }
        close(bfd);
        blob.resize(got);
        std::string elf_err;
        if (!ElfIsArmStaticBytes(blob.data(), blob.size(), elf_err)) {
            out.verdict = VERDICT_VALIDATION_FAIL;
            out.detail = "bin rejected by static-armv7 gate: " + elf_err;
            return false;
        }
        if (chmod(mapped.c_str(), 0755) != 0) {
            /* Non-fatal: exec may still succeed if mode already permits it. */
        }
        if (!item.cwd.empty()) EnsureDirTree(item.cwd);
    }

    ChildSpec spec;    spec.timeout_s = item.timeout_s;
    spec.rlimit_as_mb = item.rlimit_as_mb;
    spec.rlimit_fsize_mb = item.rlimit_fsize_mb;
    if (access(ctx.opts.timeout_bin.c_str(), X_OK) == 0) {
        spec.timeout_wrapper = ctx.opts.timeout_bin;
    }

    if (item.cls == ITEM_CLASS_FRAG) {
        spec.exe_path = MapToolPath(ctx, "/sbin/sh");
        spec.argv.push_back(spec.exe_path);
        spec.argv.push_back(mapped);
        spec.env = item.env_allowlist;
    } else { /* bin */
        spec.exe_path = mapped;
        spec.argv.push_back(mapped);
        for (size_t i = 0; i < item.argv_extra.size(); i++) {
            spec.argv.push_back(item.argv_extra[i]);
        }
        spec.cwd = item.cwd;
    }

    char seqbuf[32];
    snprintf(seqbuf, sizeof(seqbuf), "%lld", seq);
    std::string logdir = ctx.paths.logs + "/" + batch_id;
    EnsureDirTree(logdir);
    spec.out_path = logdir + "/" + seqbuf + ".out";
    spec.err_path = logdir + "/" + seqbuf + ".err";

    pid_t pid = LabSpawnChild(spec, err);
    if (pid < 0) {
        out.verdict = VERDICT_HARNESS_ERROR;
        out.detail = "spawn failed: " + err;
        return false;
    }
    ChildHandle h;
    h.pid = pid;
    h.start_ms = MonotonicMs();
    long long margin = spec.timeout_wrapper.empty() ? 0 : 2000;
    h.deadline_ms = h.start_ms + item.timeout_s * 1000 + margin;

    long long hard_limit_ms = h.start_ms + (item.timeout_s + 30) * 1000 + margin;
    while (!h.reaped) {
        long long now = MonotonicMs();
        /* Command drops (RUN/ABORT/STOP/PING) are consumed continuously so an
         * ABORT arriving mid-child collapses the deadline and the SIGTERM/KILL
         * ladder fires on the next tick. STOP semantics never preempt the
         * current item (supervised-stop contract). */
        std::string note;
        SweepCmdFiles(ctx, note);
        if (ctx.abort_requested && now < h.deadline_ms) {
            h.deadline_ms = now;
        }
        LabMonitorTick(h, now, 2000);
        if (!h.reaped && now > hard_limit_ms) {
            kill(pid, SIGKILL);
            LabMonitorTick(h, MonotonicMs(), 2000);
            if (!h.reaped) {
                out.verdict = VERDICT_HARNESS_ERROR;
                out.detail = "monitor hard-limit reached without reap";
                return false;
            }
            break;
        }
        if (!h.reaped) usleep(100000);
    }

    out.reaped = h.reaped;
    out.signaled = (h.term_sig != 0);
    out.exit_code = h.exit_code;
    out.term_sig = h.term_sig;

    std::string tail = ReadLogTail(spec.err_path, 512);
    if (tail.empty()) tail = ReadLogTail(spec.out_path, 512);
    out.verdict = ClassifyExit(h, tail);

    char codebuf[160];
    if (h.reaped && !out.signaled) {
        snprintf(codebuf, sizeof(codebuf), "exit=%d", out.exit_code);
    } else if (out.signaled) {
        snprintf(codebuf, sizeof(codebuf), "sig=%d", out.term_sig);
    } else {
        snprintf(codebuf, sizeof(codebuf), "unreaped");
    }
    out.detail = codebuf;
    /* Telemetry containment: captured stdout/stderr live only under logs/;
     * journal/state carry metadata plus the log location, never payload text. */
    out.detail += " | log=" +
                  (!spec.err_path.empty() ? spec.err_path : spec.out_path);

    /* Strict expectation matching. */
    if (item.has_expect_exit) {
        if (!(h.reaped && !out.signaled && out.exit_code == (int)item.expect_exit)) {
            out.expect_matched = false;
        }
    }
    if (!item.expect_signals.empty()) {
        bool hit = false;
        if (out.signaled) {
            for (size_t i = 0; i < item.expect_signals.size(); i++) {
                if ((long long)out.term_sig == item.expect_signals[i]) { hit = true; break; }
            }
        }
        if (!hit) out.expect_matched = false;
    }
    return true;
}

}  // namespace lab