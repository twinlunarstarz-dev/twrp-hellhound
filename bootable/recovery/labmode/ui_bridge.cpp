#include "ui_bridge.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <sstream>
#include <unistd.h>
#include <sys/stat.h>

#include "gates.hpp"
#include "img_flash.hpp"
#include "sha256.hpp"
#include "journal.hpp"
#include "partition_map.hpp"
#include "sparse_convert.hpp"
#include "validate_img.hpp"
#include "img_flash.hpp"

namespace lab {

static bool g_ui_lab_enabled = false;

static std::string NormalizeUiTarget(const std::string& target) {
    std::string base = target;
    size_t slash = base.find_last_of('/');
    if (slash != std::string::npos) base = base.substr(slash + 1);
    if (base == "mmcblk0boot0") return "pboot0";
    if (base == "mmcblk0boot1") return "pboot1";
    const std::string prefix = "mmcblk0p";
    if (base.compare(0, prefix.size(), prefix) == 0 && base.size() > prefix.size()) {
        const std::string number = base.substr(prefix.size());
        if (number.find_first_not_of("0123456789") == std::string::npos) return "p" + number;
    }
    const PartitionInfo* info = FindPartition(base);
    return info != NULL ? info->key : target;
}

void SetUiLabModeEnabled(bool enabled) { g_ui_lab_enabled = enabled; }
bool UiLabModeEnabled() { return g_ui_lab_enabled; }

static std::string JsonEscape(const std::string& value) {
    std::string out;
    for (size_t i = 0; i < value.size(); ++i) {
        char c = value[i];
        if (c == '\\' || c == '"') out.push_back('\\'), out.push_back(c);
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (static_cast<unsigned char>(c) < 32) {
            char buf[8];
            snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(c));
            out += buf;
        } else out.push_back(c);
    }
    return out;
}

static bool CopyRegularFile(const std::string& source, const std::string& destination,
                            std::string& error) {
    int in = open(source.c_str(), O_RDONLY);
    if (in < 0) { error = "cannot open UI source: " + source; return false; }
    struct stat st;
    if (fstat(in, &st) != 0 || !S_ISREG(st.st_mode)) {
        close(in);
        error = "UI source is not a regular file: " + source;
        return false;
    }
    int out = open(destination.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (out < 0) {
        close(in);
        error = "cannot create staged UI source: " + destination;
        return false;
    }
    std::vector<unsigned char> buffer(1024 * 1024);
    bool ok = true;
    for (;;) {
        ssize_t n = read(in, buffer.data(), buffer.size());
        if (n < 0) { ok = false; error = "read failed while staging UI source"; break; }
        if (n == 0) break;
        size_t off = 0;
        while (off < static_cast<size_t>(n)) {
            ssize_t written = write(out, buffer.data() + off, static_cast<size_t>(n) - off);
            if (written <= 0) { ok = false; error = "write failed while staging UI source"; break; }
            off += static_cast<size_t>(written);
        }
        if (!ok) break;
    }
    if (ok && fsync(out) != 0) { ok = false; error = "fsync failed while staging UI source"; }
    if (close(out) != 0 && ok) { ok = false; error = "close failed while staging UI source"; }
    close(in);
    if (!ok) unlink(destination.c_str());
    return ok;
}

UiPickerFit UiCheckPickerFit(unsigned long long image_bytes, long long partition_bytes,
                             const std::string& target_name) {
    UiPickerFit out;
    if (image_bytes == 0) {
        out.error = "image file is empty";
        return out;
    }
    if (partition_bytes <= 0) {
        out.error = "partition size is unavailable for " + target_name;
        return out;
    }
    if ((unsigned long long)partition_bytes < image_bytes) {
        std::ostringstream os;
        os << "image is larger than partition " << target_name << ": image " << image_bytes
           << " bytes, partition " << (unsigned long long)partition_bytes << " bytes";
        out.error = os.str();
        return out;
    }
    out.allowed = true;
    if ((unsigned long long)partition_bytes > image_bytes) {
        std::ostringstream os;
        os << "WARNING: image is smaller than partition " << target_name << ": image "
           << image_bytes << " bytes of " << (unsigned long long)partition_bytes << " bytes";
        out.warning = os.str();
    }
    return out;
}

std::string UiFormatBytes(unsigned long long bytes) {
    char buf[64];
    if (bytes >= (1024ULL * 1024ULL * 1024ULL))
        snprintf(buf, sizeof(buf), "%.2f GiB", (double)bytes / (1024.0 * 1024.0 * 1024.0));
    else if (bytes >= (1024ULL * 1024ULL))
        snprintf(buf, sizeof(buf), "%.1f MiB", (double)bytes / (1024.0 * 1024.0));
    else if (bytes >= 1024ULL)
        snprintf(buf, sizeof(buf), "%.1f KiB", (double)bytes / 1024.0);
    else
        snprintf(buf, sizeof(buf), "%llu B", bytes);
    return std::string(buf);
}

UiSourceCheck UiCheckSelectedSource(const std::string& path) {
    UiSourceCheck out;
    if (path.empty()) {
        out.error = "no image file selected";
        return out;
    }
    struct stat st;
    if (stat(path.c_str(), &st) != 0) {
        out.error = "cannot read selected file: " + path;
        return out;
    }
    if (!S_ISREG(st.st_mode)) {
        out.error = "selected path is not a regular file: " + path;
        return out;
    }
    out.bytes = (unsigned long long)st.st_size;
    if (out.bytes == 0) {
        out.error = "image file is empty: " + path;
        return out;
    }
    if (out.bytes < 8) {
        out.error = "image file is too small to be a valid image";
        return out;
    }
    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        out.error = "cannot open selected file: " + path;
        return out;
    }
    unsigned char magic[8];
    ssize_t got = read(fd, magic, sizeof(magic));
    close(fd);
    if (got != (ssize_t)sizeof(magic)) {
        out.error = "short read on selected file";
        return out;
    }
    if (ImgIsSparse(magic, sizeof(magic))) {
        out.sparse = true;
        out.accepted = true;
        out.info = "sparse image, " + UiFormatBytes(out.bytes);
        return out;
    }
    if (memcmp(magic, "ANDROID!", 8) == 0) {
        out.boot_class = true;
        LabItem probe;
        probe.img_target = "p8";
        probe.dtb_policy = "appended";
        std::string err;
        bool io_error = false;
        if (!ValidateStagedBootImage(probe, path, (long long)out.bytes, err, &io_error)) {
            out.error = "image rejected by structural validator: " + err;
            return out;
        }
        out.accepted = true;
        out.info = "boot image, " + UiFormatBytes(out.bytes) + " (" + err + ")";
        return out;
    }
    out.accepted = true;
    out.info = "raw image, " + UiFormatBytes(out.bytes);
    return out;
}

UiPickerFit UiCheckPickerTarget(const std::string& layout_path,
                                const std::string& target_key,
                                unsigned long long image_bytes) {
    UiPickerFit out;
    if (target_key.empty()) {
        out.error = "no target partition selected";
        return out;
    }
    if (AbsoluteDenyName(target_key)) {
        out.error = "partition " + target_key + " is hard-excluded from lab mode writes";
        return out;
    }
    PartitionInfo info;
    PartitionMap layout;
    std::string err;
    if (!ResolvePartitionGeometry(layout_path, target_key, info, layout, err)) {
        out.error = err;
        return out;
    }
    return UiCheckPickerFit(image_bytes, info.length, info.name);
}

std::string UiSliderLabel(const std::string& target_key,
                          const std::string& partition_name,
                          const std::string& source_sha) {
    std::string preview = source_sha;
    if (preview.size() > 12) preview = preview.substr(0, 12) + "...";
    const std::string name = partition_name.empty() ? target_key : partition_name;
    return "Swipe to flash " + name + " (" + target_key + ") sha256 " + preview;
}

UiFlashController::UiFlashController(LabdContext& ctx)
    : ctx_(ctx), prepared_(false), has_pair_(false), started_(false), cancel_requested_(false), status_("idle") {}

bool UiFlashController::StageSource(const std::string& source, const std::string& destination,
                                    std::string& sha256, std::string& error) {
    if (!CopyRegularFile(source, destination, error)) return false;
    int probe = open(destination.c_str(), O_RDONLY | O_CLOEXEC);
    if (probe < 0) {
        unlink(destination.c_str());
        error = "staged source probe failed";
        return false;
    }
    unsigned char magic[4];
    ssize_t magic_len = pread(probe, magic, sizeof(magic), 0);
    close(probe);
    if (magic_len == (ssize_t)sizeof(magic) && ImgIsSparse(magic, sizeof(magic))) {
        std::string raw = destination + ".raw";
        if (!SparseToRawFile(destination, raw, error)) {
            unlink(raw.c_str());
            unlink(destination.c_str());
            return false;
        }
        if (rename(raw.c_str(), destination.c_str()) != 0) {
            unlink(raw.c_str());
            unlink(destination.c_str());
            error = "staged sparse source rename failed";
            return false;
        }
    }
    if (!Sha256::HexFileSha256(destination, sha256, error)) {
        unlink(destination.c_str());
        return false;
    }
    return true;
}

bool UiFlashController::FillItem(const UiFlashRequest& request, const std::string& target,
                                 const std::string& staged, const std::string& source_sha,
                                 long long seq, LabItem& item, std::string& error) {
    PartitionInfo info;
    PartitionMap layout;
    if (!ResolvePartitionGeometry(ctx_.opts.layout_path, target, info, layout, error)) return false;
    const PartitionInfo* built = FindPartition(target);
    if (built == NULL || built->key != target || !built->writable) {
        error = "UI target is not writable: " + target;
        return false;
    }
    item = LabItem();
    item.cls = ITEM_CLASS_IMG;
    item.seq = seq;
    item.ref = staged;
    item.sha256 = source_sha;
    item.source_sha256 = source_sha;
    item.img_target = target;
    item.img_mode = request.img_mode.empty() ? "swap" : request.img_mode;
    item.timeout_s = 300;
    item.tokens = request.tokens;
    item.allow_destructive = request.allow_destructive;
    item.retype = request.retype.empty() ? built->name : request.retype;
    if (built->key == "p8" || built->key == "p9") item.dtb_policy = "appended";
    if (IsHardwareBootTarget(built)) item.slot_pair = built->slot_pair;
    const bool is_pair = target != request.target_key;
    const std::string& current_sha = is_pair ? request.pair_current_sha256 : request.current_sha256;
    const bool tier_sensitive = info.tier == PartitionTier::S || info.tier == PartitionTier::P;
    if (item.img_mode == "swap" && tier_sensitive && current_sha.empty()) {
        error = "current target SHA-256 is required for Tier S/P";
        return false;
    }
    const bool need_target_hash = item.img_mode == "verify-only" ||
        (item.img_mode == "swap" && (tier_sensitive || !current_sha.empty()));
    if (need_target_hash) {
        std::string actual_target;
        if (!HashImgTargetExtent(ctx_, target, static_cast<unsigned long long>(info.length), actual_target, error)) return false;
        if (item.img_mode == "verify-only") {
            item.target_sha256 = actual_target;
        } else if (actual_target != current_sha) {
            error = "current target SHA-256 mismatch";
            return false;
        } else {
            item.target_sha256 = source_sha;
        }
    } else {
        item.target_sha256 = source_sha;
    }
    return ValidateImgCeremony(item, error) && CheckImgTokenGates(item, item.tokens, error);
}

bool UiFlashController::Prepare(const UiFlashRequest& request, std::string& error) {
    prepared_ = false;
    has_pair_ = false;
    started_ = false;
    status_ = "idle";
    detail_.clear();
    warning_.clear();
    cancel_requested_ = false;
    error.clear();
    if (!UiLabModeEnabled()) { error = "lab mode is disabled"; status_ = "error"; detail_ = error; return false; }
    if (request.target_key.empty() || request.source_path.empty()) {
        error = "target and source are required";
        status_ = "error"; detail_ = error; return false;
    }
    std::string dirs_err;
    if (!MakeDirsForContext(ctx_, dirs_err)) { error = dirs_err; status_ = "error"; detail_ = error; return false; }
    std::string journal_err;
    if (!ctx_.journal.Open(ctx_.paths.base, journal_err)) { error = journal_err; status_ = "error"; detail_ = error; return false; }
    static unsigned long serial = 0;
    ++serial;
    std::ostringstream id;
    id << "ui-" << static_cast<long long>(time(NULL)) << "-" << static_cast<long long>(getpid()) << "-" << serial;
    batch_id_ = id.str();
    std::string batch_dir = ctx_.paths.inbox + "/" + batch_id_;
    if (!EnsureDirTree(batch_dir)) { error = "cannot create UI batch directory"; status_ = "error"; detail_ = error; return false; }
    req_ = request;
    req_.target_key = NormalizeUiTarget(req_.target_key);
    if (!req_.pair_target_key.empty()) req_.pair_target_key = NormalizeUiTarget(req_.pair_target_key);
    if (req_.img_mode.empty()) req_.img_mode = "swap";
    std::string source_sha;
    if (!StageSource(req_.source_path, batch_dir + "/source.img", source_sha, error)) {
        status_ = "error"; detail_ = error; return false;
    }
    if (!req_.source_sha.empty() && req_.source_sha != source_sha) {
        error = "source SHA-256 mismatch";
        status_ = "error"; detail_ = error; return false;
    }
    struct stat src_st;
    const std::string staged_target = batch_dir + "/source.img";
    if (stat(staged_target.c_str(), &src_st) != 0) {
        error = "staged source probe failed";
        status_ = "error"; detail_ = error; return false;
    }
    PartitionInfo target_geo;
    PartitionMap target_layout_map;
    if (!ResolvePartitionGeometry(ctx_.opts.layout_path, req_.target_key, target_geo,
                                  target_layout_map, error)) {
        status_ = "error"; detail_ = error; return false;
    }
    UiPickerFit target_fit = UiCheckPickerFit((unsigned long long)src_st.st_size,
                                              target_geo.length, target_geo.name);
    if (!target_fit.allowed) {
        error = target_fit.error;
        status_ = "error"; detail_ = error; return false;
    }
    if (!target_fit.warning.empty()) warning_ = target_fit.warning;
    if (target_geo.key == "p8" || target_geo.key == "p9") {
        LabItem probe_item;
        probe_item.img_target = target_geo.key;
        probe_item.dtb_policy = "appended";
        std::string verr;
        bool io_err = false;
        if (!ValidateStagedBootImage(probe_item, staged_target, target_geo.length, verr, &io_err)) {
            error = "image rejected by structural validator: " + verr;
            status_ = "error"; detail_ = error; return false;
        }
    }
    if (!FillItem(req_, req_.target_key, staged_target, source_sha, 1, item_, error)) {
        status_ = "error"; detail_ = error; return false;
    }
    const PartitionInfo* target_info = FindPartition(req_.target_key);
    if (target_info != NULL && IsHardwareBootTarget(target_info)) {
        if (!req_.flash_both_slots) {
            error = "hardware boot targets require both slots";
            status_ = "error"; detail_ = error; return false;
        }
        std::string pair = req_.pair_target_key.empty() ? target_info->slot_pair : req_.pair_target_key;
        if (pair != target_info->slot_pair) { error = "invalid hardware boot pair target"; status_ = "error"; detail_ = error; return false; }
        req_.pair_target_key = pair;
        PartitionInfo pair_geo;
        PartitionMap pair_layout_map;
        if (!ResolvePartitionGeometry(ctx_.opts.layout_path, pair, pair_geo, pair_layout_map, error)) {
            status_ = "error"; detail_ = error; return false;
        }
        UiPickerFit pair_fit = UiCheckPickerFit((unsigned long long)src_st.st_size,
                                                pair_geo.length, pair_geo.name);
        if (!pair_fit.allowed) {
            error = pair_fit.error;
            status_ = "error"; detail_ = error; return false;
        }
        if (!pair_fit.warning.empty() && warning_.empty()) warning_ = pair_fit.warning;
        std::string pair_sha;
        if (!StageSource(req_.source_path, batch_dir + "/source-pair.img", pair_sha, error)) {
            status_ = "error"; detail_ = error; return false;
        }
        if (!FillItem(req_, pair, batch_dir + "/source-pair.img", pair_sha, 2, pair_item_, error)) {
            status_ = "error"; detail_ = error; return false;
        }
        std::vector<LabItem> pair_items;
        pair_items.push_back(item_);
        pair_items.push_back(pair_item_);
        if (!ValidateSlotPairBatch(pair_items, error)) { status_ = "error"; detail_ = error; return false; }
        has_pair_ = true;
    } else if (!req_.pair_target_key.empty()) {
        error = "slot pair is only valid for hardware boot targets";
        status_ = "error"; detail_ = error; return false;
    }
    PartitionMap ui_layout;
    std::string layout_err;
    if (!ctx_.opts.layout_path.empty() && !ui_layout.LoadTsv(ctx_.opts.layout_path, layout_err)) {
        error = layout_err;
        status_ = "error";
        detail_ = error;
        return false;
    }
    std::vector<std::string> ui_sim;
    if (!ctx_.opts.sim_blocks.empty()) ui_sim.push_back(ctx_.opts.sim_blocks);
    if (!CrosscheckPartitionLayout(ui_layout, ui_sim, layout_err)) {
        error = "partition census failed: " + layout_err;
        status_ = "error";
        detail_ = error;
        return false;
    }
    prepared_ = true;
    status_ = "prepared";
    detail_ = "staged and validated " + req_.target_key;
    return true;
}

void UiFlashController::Finish(const std::string& status, const std::string& verdict,
                               const std::string& detail) {
    status_ = status;
    detail_ = detail;
    ctx_.state.phase = status == "running" ? "running" : "idle";
    ctx_.state.batch_id = batch_id_;
    ctx_.state.verdict = verdict;
    std::string error;
    if (!StateSave(ctx_.paths.state_path, ctx_.state, error)) detail_ += "; state save failed: " + error;
    NotifyState(ctx_);
}

bool UiFlashController::Start(std::string& error) {
    error.clear();
    if (!prepared_ || started_) { error = "UI flash is not prepared or has already started"; return false; }
    started_ = true;
    if (cancel_requested_ || ctx_.abort_requested || ctx_.stop_requested) {
        prepared_ = false;
        Finish("finished", "aborted", "cancelled before any write");
        return true;
    }
    Finish("running", "running", "flash started");
    ImgItemResult first;
    FlashImgItem(ctx_, batch_id_, 1, item_, first);
    std::vector<std::string> shas;
    shas.push_back(item_.sha256);
    std::string journal_err;
    ctx_.journal.Record(batch_id_, "item", VerdictMnemonic(first.verdict), first.detail, shas, "", journal_err);
    if (first.verdict != VERDICT_OK) {
        Finish("finished", VerdictMnemonic(first.verdict), first.detail);
        return true;
    }
    if (!has_pair_) {
        Finish("finished", VERDICT_OK == first.verdict ? "ok" : VerdictMnemonic(first.verdict), first.detail);
        return true;
    }
    ImgItemResult second;
    FlashImgItem(ctx_, batch_id_, 2, pair_item_, second);
    ctx_.journal.Record(batch_id_, "item", VerdictMnemonic(second.verdict), second.detail, shas, "", journal_err);
    if (second.verdict != VERDICT_OK) {
        std::string rollback_err;
        Verdict rollback_verdict = VERDICT_HARNESS_ERROR;
        if (!first.backup_path.empty()) {
            std::string resolved;
            if (ResolveImgTarget(ctx_, item_.img_target, resolved, rollback_err)) {
                BlockTarget* target = ctx_.opts.sim_blocks.empty()
                    ? static_cast<BlockTarget*>(new DevBlockTarget(resolved))
                    : static_cast<BlockTarget*>(new FileBlockTarget(resolved));
                if (target->OpenRW(rollback_err)) {
                    GuardedRestore(target, first.backup_path, first.extent_len, &ctx_.journal,
                                   batch_id_, first.backup_sha, rollback_err, rollback_verdict);
                    target->Close();
                }
                delete target;
            }
        }
        std::string detail = second.detail;
        if (!rollback_err.empty()) detail += "; pair rollback: " + rollback_err;
        Finish("finished", VerdictMnemonic(second.verdict), detail);
        return true;
    }
    Finish("finished", "ok", first.detail + "; " + second.detail);
    return true;
}

std::string UiFlashController::Poll() const {
    std::ostringstream out;
    out << "{\"status\":\"" << JsonEscape(status_) << "\",\"batch_id\":\"" << JsonEscape(batch_id_)
        << "\",\"target\":\"" << JsonEscape(req_.target_key) << "\",\"verdict\":\""
        << JsonEscape(ctx_.state.verdict) << "\",\"detail\":\"" << JsonEscape(detail_) << "\"";
    out << ",\"progress_target\":\"" << JsonEscape(ctx_.state.progress_target) << "\""
        << ",\"progress_chunk\":" << ctx_.state.progress_chunk
        << ",\"progress_chunks\":" << ctx_.state.progress_chunks
        << ",\"progress_pct\":" << ctx_.state.progress_pct;
    out << ",\"warning\":\"" << JsonEscape(warning_) << "\"";
    out << "}";
    return out.str();
}

void UiFlashController::Cancel() {
    cancel_requested_ = true;
    ctx_.abort_requested = true;
    ctx_.stop_requested = true;
    if (!started_ && prepared_) {
        status_ = "aborted";
        detail_ = "cancelled before any write";
        return;
    }
    if (status_ == "running") {
        status_ = "cancelling";
        detail_ = "cancellation requested";
    }
}

bool UiFlash(LabdContext& ctx, const UiFlashRequest& request, std::string& error) {
    UiFlashController controller(ctx);
    if (!controller.Prepare(request, error)) return false;
    return controller.Start(error);
}

}
