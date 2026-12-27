/*
 * guarded_writer.cpp - implementation of the crash-consistent staged-write
 * pipeline (spec section 4.3). Ordering contract: caller persists active_swap
 * intent BEFORE invoking GuardedFlash; GuardedFlash makes the backup visible
 * (tmp+rename+dir fsync) BEFORE its first write; the commit marker and
 * journal commit record land only after the full-extent readback hash gate
 * passes. Every failure path restores from the backup when one exists and
 * returns VERDICT_HARNESS_ERROR (fail closed, R12).
 */
#include "guarded_writer.hpp"

#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "sha256.hpp"
#include "validate_img.hpp"

#ifndef BLKGETSIZE64
#define BLKGETSIZE64 _IOR(0x12, 114, unsigned long long)
#endif

namespace lab {

class HashCtx : public Sha256 {
  public:
    std::string HexFinal() {
        unsigned char digest[32];
        Final(digest);
        return Sha256::HexDigestString(digest);
    }
};

static bool JournalEvent(Journal* journal, const std::string& batch_id,
                         const std::string& event, const std::string& detail) {
    if (!journal) return false;
    std::vector<std::string> shas;
    std::string jerr;
    return journal->Record(batch_id, event, "ok", detail, shas, "", jerr);
}

/* Sidecar writer: run/active-swap.json records exactly where the pipeline is.
 * Reconcile-on-startup treats its presence (success paths unlink it) as proof
 * a flash was interrupted mid-flight and restores from backup_path. Written
 * atomically (tmp + fsync + rename). */
static bool FsyncParent(const std::string& path) {
    size_t slash = path.rfind('/');
    std::string dir = slash == std::string::npos ? "." : (slash == 0 ? "/" : path.substr(0, slash));
    int fd = open(dir.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    bool ok = fsync(fd) == 0;
    close(fd);
    return ok;
}

static bool WriteActiveSwapSidecar(const std::string& path, const ActiveSwapInfo& swap,
                                   const char* phase) {
    if (path.empty()) return true;
    std::string tmp = path + ".tmp";
    std::string body = "{\"phase\":\"" + std::string(phase) + "\",";
    body += "\"target\":\"" + swap.target + "\",";
    body += "\"backup_path\":\"" + swap.backup_path + "\",";
    body += "\"staged_sha\":\"" + swap.staged_sha + "\",";
    body += "\"backup_sha\":\"" + swap.backup_sha + "\",";
    body += "\"extent_len\":" + std::to_string(swap.extent_len) + ",";
    body += "\"started_utc\":\"" + UtcNowString() + "\"}";
    int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return false;
    const char* p = body.c_str();
    size_t left = body.size();
    while (left > 0) {
        ssize_t w = write(fd, p, left);
        if (w <= 0) { close(fd); unlink(tmp.c_str()); return false; }
        p += w; left -= (size_t)w;
    }
    bool ok = fsync(fd) == 0;
    close(fd);
    if (!ok || rename(tmp.c_str(), path.c_str()) != 0) {
        unlink(tmp.c_str());
        return false;
    }
    return FsyncParent(path);
}

bool FileBlockTarget::OpenRW(std::string& err) {
    if (fd_ >= 0 && rw_) return true;
    Close();
    fd_ = open(path_.c_str(), O_RDWR | O_CLOEXEC);
    if (fd_ < 0) {
        err = "target open failed: " + path_;
        return false;
    }
    rw_ = true;
    return true;
}

bool FileBlockTarget::OpenRO(std::string& err) {
    if (fd_ >= 0 && !rw_) return true;
    Close();
    fd_ = open(path_.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd_ < 0) {
        err = "backup open failed: " + path_;
        return false;
    }
    return true;
}

void FileBlockTarget::Close() {
    if (fd_ >= 0) {
        close(fd_);
        fd_ = -1;
    }
    rw_ = false;
}

bool FileBlockTarget::PreRead(void* buf, size_t len, unsigned long long off) {
    if (fd_ < 0) return false;
    ssize_t got = pread(fd_, buf, len, (off_t)off);
    return got == (ssize_t)len;
}

bool FileBlockTarget::PWrite(const void* buf, size_t len, unsigned long long off) {
    if (fd_ < 0) return false;
    ssize_t put = pwrite(fd_, buf, len, (off_t)off);
    if (put != (ssize_t)len) return false;
    return fsync(fd_) == 0;
}

unsigned long long FileBlockTarget::SizeBytes() const {
    struct stat st;
    if (stat(path_.c_str(), &st) != 0) return 0;
    return (unsigned long long)st.st_size;
}

bool DevBlockTarget::OpenRW(std::string& err) {
    if (fd_ >= 0 && rw_) return true;
    Close();
    fd_ = open(node_.c_str(), O_RDWR | O_SYNC | O_CLOEXEC);
    if (fd_ < 0) {
        err = "block node open failed: " + node_;
        return false;
    }
    rw_ = true;
    return true;
}

bool DevBlockTarget::OpenRO(std::string& err) {
    if (fd_ >= 0 && !rw_) return true;
    Close();
    fd_ = open(node_.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd_ < 0) {
        err = "device read failed: " + node_;
        return false;
    }
    return true;
}

void DevBlockTarget::Close() {
    if (fd_ >= 0) {
        close(fd_);
        fd_ = -1;
    }
    rw_ = false;
}

bool DevBlockTarget::PreRead(void* buf, size_t len, unsigned long long off) {
    if (fd_ < 0) return false;
    ssize_t got = pread(fd_, buf, len, (off_t)off);
    return got == (ssize_t)len;
}

bool DevBlockTarget::PWrite(const void* buf, size_t len, unsigned long long off) {
    if (fd_ < 0) return false;
    ssize_t put = pwrite(fd_, buf, len, (off_t)off);
    if (put != (ssize_t)len) return false;
    return fsync(fd_) == 0;
}

unsigned long long DevBlockTarget::SizeBytes() const {
    /* Const accessor cannot reopen; labd opens first and caches size. This
     * implementation queries via a fresh descriptor on demand. */
    int fd = open(node_.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    unsigned long long sz = 0;
    if (ioctl(fd, BLKGETSIZE64, &sz) != 0) {
        /* Not a block device (host rig simulates partitions as plain
         * files): fall back to st_size. */
        struct stat stb;
        if (fstat(fd, &stb) == 0) sz = (unsigned long long)stb.st_size;
    }
    close(fd);
    return sz;
}

bool GuardedRestore(BlockTarget* target, const std::string& backup_path,
                    unsigned long long len, Journal* journal,
                    const std::string& batch_id, const std::string& expected_backup_sha,
                    std::string& err, Verdict& verdict_out) {
    verdict_out = VERDICT_OK;
    err.clear();
    FileBlockTarget backup(backup_path);
    if (!target || !journal) {
        err = "restore requires a target and journal";
        verdict_out = VERDICT_HARNESS_ERROR;
        return false;
    }
    if (!backup.OpenRO(err)) {
        verdict_out = VERDICT_HARNESS_ERROR;
        return false;
    }
    if (backup.SizeBytes() < len) {
        err = "backup is shorter than the active extent";
        backup.Close();
        verdict_out = VERDICT_HARNESS_ERROR;
        return false;
    }
    const size_t chunk = 1048576;
    std::vector<char> buf(chunk);
    HashCtx backup_ctx;
    for (unsigned long long off = 0; off < len;) {
        size_t n = (size_t)std::min<unsigned long long>(chunk, len - off);
        if (!backup.PreRead(buf.data(), n, off)) {
            err = "backup read failed";
            backup.Close();
            verdict_out = VERDICT_HARNESS_ERROR;
            return false;
        }
        backup_ctx.Update(buf.data(), n);
        off += n;
    }
    std::string actual_backup_sha = backup_ctx.HexFinal();
    if (!expected_backup_sha.empty() && actual_backup_sha != expected_backup_sha) {
        backup.Close();
        err = "backup hash does not match the recorded backup hash";
        verdict_out = VERDICT_HARNESS_ERROR;
        return false;
    }
    if (!target->OpenRW(err)) {
        verdict_out = VERDICT_HARNESS_ERROR;
        return false;
    }
    HashCtx restored_ctx;
    for (unsigned long long off = 0; off < len;) {
        size_t n = (size_t)std::min<unsigned long long>(chunk, len - off);
        if (!backup.PreRead(buf.data(), n, off) || !target->PWrite(buf.data(), n, off)) {
            err = "restore write failed";
            target->Close();
            backup.Close();
            verdict_out = VERDICT_HARNESS_ERROR;
            return false;
        }
        restored_ctx.Update(buf.data(), n);
        off += n;
    }
    HashCtx verify_ctx;
    for (unsigned long long off = 0; off < len;) {
        size_t n = (size_t)std::min<unsigned long long>(chunk, len - off);
        if (!target->PreRead(buf.data(), n, off)) {
            err = "restored target readback failed";
            target->Close();
            backup.Close();
            verdict_out = VERDICT_HARNESS_ERROR;
            return false;
        }
        verify_ctx.Update(buf.data(), n);
        off += n;
    }
    std::string restored_sha = restored_ctx.HexFinal();
    if (verify_ctx.HexFinal() != restored_sha || restored_sha != actual_backup_sha) {
        err = "restored target hash mismatch";
        target->Close();
        backup.Close();
        verdict_out = VERDICT_HARNESS_ERROR;
        return false;
    }
    if (!JournalEvent(journal, "(restore)", "restore_commit", "batch=" + batch_id + " backup_sha=" + actual_backup_sha + " extent=" + std::to_string(len))) {
        err = "restore commit journal failed";
        target->Close();
        backup.Close();
        verdict_out = VERDICT_HARNESS_ERROR;
        return false;
    }
    target->Close();
    backup.Close();
    return true;
}

static bool CreateBackup(BlockTarget* target, const std::string& backup_path,
                         unsigned long long len, std::string& backup_sha,
                         std::string& err) {
    if (!target || len == 0) {
        err = "invalid backup request";
        return false;
    }
    if (target->SizeBytes() < len) {
        err = "target is shorter than the requested extent";
        return false;
    }
    struct stat st;
    if (lstat(backup_path.c_str(), &st) == 0) {
        err = "backup already exists: " + backup_path;
        return false;
    }
    std::string tmp = backup_path + ".tmp." + std::to_string((long long)getpid());
    int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) {
        err = "backup temporary file open failed";
        return false;
    }
    const size_t chunk = 1048576;
    std::vector<char> buf(chunk);
    HashCtx ctx;
    bool ok = true;
    for (unsigned long long off = 0; off < len;) {
        size_t n = (size_t)std::min<unsigned long long>(chunk, len - off);
        if (!target->PreRead(buf.data(), n, off)) {
            ok = false;
            break;
        }
        ssize_t put = pwrite(fd, buf.data(), n, (off_t)off);
        if (put != (ssize_t)n) {
            ok = false;
            break;
        }
        ctx.Update(buf.data(), n);
        off += n;
    }
    if (ok && fsync(fd) != 0) ok = false;
    if (close(fd) != 0) ok = false;
    if (!ok) {
        unlink(tmp.c_str());
        err = "backup copy failed";
        return false;
    }
    if (rename(tmp.c_str(), backup_path.c_str()) != 0) {
        unlink(tmp.c_str());
        err = "backup rename failed";
        return false;
    }
    if (!FsyncParent(backup_path)) {
        unlink(backup_path.c_str());
        err = "backup directory sync failed";
        return false;
    }
    FileBlockTarget check(backup_path);
    if (!check.OpenRO(err)) {
        unlink(backup_path.c_str());
        return false;
    }
    HashCtx verify;
    for (unsigned long long off = 0; off < len;) {
        size_t n = (size_t)std::min<unsigned long long>(chunk, len - off);
        if (!check.PreRead(buf.data(), n, off)) {
            check.Close();
            unlink(backup_path.c_str());
            err = "backup verification read failed";
            return false;
        }
        verify.Update(buf.data(), n);
        off += n;
    }
    check.Close();
    backup_sha = ctx.HexFinal();
    if (verify.HexFinal() != backup_sha) {
        unlink(backup_path.c_str());
        err = "backup verification hash mismatch";
        return false;
    }
    return true;
}

bool GuardedFlash(FlashRequest& req, std::string& err, Verdict& verdict_out) {
    verdict_out = VERDICT_HARNESS_ERROR;
    err.clear();
    if (!req.target || !req.journal || req.extent_len == 0 || req.staged_path.empty()) {
        err = "invalid guarded flash request";
        return false;
    }
    FileBlockTarget staged(req.staged_path);
    if (!staged.OpenRO(err)) return false;
    if (staged.SizeBytes() < req.extent_len) {
        staged.Close();
        err = "staged image is shorter than the requested extent";
        return false;
    }
    if (!req.target->OpenRW(err)) {
        staged.Close();
        return false;
    }
    ActiveSwapInfo swap = req.swap;
    const std::string expected_staged_sha = swap.staged_sha;
    swap.valid = true;
    if (swap.target.empty()) swap.target = req.target_name;
    if (swap.backup_path.empty()) {
        swap.backup_path = req.backup_dir + "/batch_" + req.batch_id + "_" + req.target_name + ".bak";
    }
    std::string backup_sha;
    auto abort_before_write = [&](const std::string& message, Verdict verdict) -> bool {
        req.target->Close();
        staged.Close();
        req.swap = swap;
        req.swap.valid = false;
        if (!req.active_swap_path.empty() && unlink(req.active_swap_path.c_str()) == 0) {
            FsyncParent(req.active_swap_path);
        }
        err = message;
        verdict_out = verdict;
        return false;
    };
    if (!CreateBackup(req.target, swap.backup_path, req.extent_len, backup_sha, err)) {
        return abort_before_write("backup creation failed: " + err, VERDICT_HARNESS_ERROR);
    }
    swap.backup_sha = backup_sha;
    req.swap = swap;
    if (!JournalEvent(req.journal, req.batch_id, "backup",
                      "target=" + swap.target + " backup_path=" + swap.backup_path +
                      " backup_sha=" + swap.backup_sha +
                      " extent_len=" + std::to_string(req.extent_len))) {
        return abort_before_write("backup hash journal append failed", VERDICT_HARNESS_ERROR);
    }
    HashCtx staged_ctx;
    std::vector<char> stage_buf(1048576);
    for (unsigned long long off = 0; off < req.extent_len;) {
        size_t n = (size_t)std::min<unsigned long long>(stage_buf.size(), req.extent_len - off);
        if (!staged.PreRead(stage_buf.data(), n, off)) {
            return abort_before_write("staged image read failed", VERDICT_HARNESS_ERROR);
        }
        staged_ctx.Update(stage_buf.data(), n);
        off += n;
    }
    swap.staged_sha = staged_ctx.HexFinal();
    if (!expected_staged_sha.empty() && swap.staged_sha != expected_staged_sha) {
        return abort_before_write("staged image changed after manifest hash gate",
                                  VERDICT_VALIDATION_FAIL);
    }
    if (!WriteActiveSwapSidecar(req.active_swap_path, swap, "intent")) {
        return abort_before_write("active swap intent could not be persisted",
                                  VERDICT_HARNESS_ERROR);
    }
    bool restore_needed = false;
    auto fail = [&](const std::string& message, Verdict v) -> bool {
        if (!restore_needed) return abort_before_write(message, v);
        std::string restore_err;
        Verdict restore_verdict = VERDICT_HARNESS_ERROR;
        bool restored = GuardedRestore(req.target, swap.backup_path, req.extent_len, req.journal,
                                       req.batch_id, backup_sha, restore_err, restore_verdict);
        req.target->Close();
        staged.Close();
        req.swap = swap;
        req.swap.valid = !restored;
        if (restored) {
            unlink(req.active_swap_path.c_str());
            FsyncParent(req.active_swap_path);
            err = message + (restore_err.empty() ? "" : "; restore: " + restore_err);
            verdict_out = v;
        } else {
            WriteActiveSwapSidecar(req.active_swap_path, swap, "restore_failed");
            err = message + (restore_err.empty() ? "" : "; restore: " + restore_err);
            verdict_out = VERDICT_HARNESS_ERROR;
        }
        return false;
    };
    if (!WriteActiveSwapSidecar(req.active_swap_path, swap, "writing")) {
        return fail("active swap writing phase could not be persisted", VERDICT_HARNESS_ERROR);
    }
    std::vector<char> read_buf(1048576);
    std::vector<char> verify_buf(1048576);
    HashCtx original_ctx;
    HashCtx readback_ctx;
    const unsigned long long total_chunks =
        (req.extent_len + stage_buf.size() - 1) / stage_buf.size();
    unsigned long long chunk_index = 0;
    for (unsigned long long off = 0; off < req.extent_len;) {
        if (req.cancel_requested && req.cancel_requested(req.cancel_opaque)) {
            return fail("flash cancelled by lab mode", VERDICT_ABORTED);
        }
        size_t n = (size_t)std::min<unsigned long long>(stage_buf.size(), req.extent_len - off);
        if (!staged.PreRead(stage_buf.data(), n, off)) {
            return fail("staged image read failed during write", VERDICT_HARNESS_ERROR);
        }
        if (!req.target->PreRead(read_buf.data(), n, off)) {
            return fail("target pre-read failed", VERDICT_HARNESS_ERROR);
        }
        original_ctx.Update(read_buf.data(), n);
        HashCtx staged_chunk;
        staged_chunk.Update(stage_buf.data(), n);
        restore_needed = true;
        if (!req.target->PWrite(stage_buf.data(), n, off)) {
            return fail("target write failed", VERDICT_HARNESS_ERROR);
        }
        if (!req.target->PreRead(verify_buf.data(), n, off)) {
            return fail("per-chunk target readback failed", VERDICT_HARNESS_ERROR);
        }
        HashCtx written_chunk;
        written_chunk.Update(verify_buf.data(), n);
        if (written_chunk.HexFinal() != staged_chunk.HexFinal()) {
            return fail("per-chunk target readback does not match staged data", VERDICT_VALIDATION_FAIL);
        }
        readback_ctx.Update(verify_buf.data(), n);
        off += n;
        ++chunk_index;
        if (req.progress_fn) req.progress_fn(req.progress_opaque, chunk_index, total_chunks);
    }
    if (readback_ctx.HexFinal() != swap.staged_sha) {
        return fail("target readback does not match staged image", VERDICT_VALIDATION_FAIL);
    }
    std::string marker = req.commit_dir + "/committed_" + req.batch_id + "_" + req.target_name;
    std::string marker_tmp = marker + ".tmp." + std::to_string((long long)getpid());
    int mfd = open(marker_tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (mfd < 0) return fail("commit marker open failed", VERDICT_HARNESS_ERROR);
    std::string marker_data = "batch=" + req.batch_id + "\ntarget=" + req.target_name +
                              "\nstaged_sha=" + swap.staged_sha + "\nbackup_sha=" + backup_sha +
                              "\nextent=" + std::to_string(req.extent_len) + "\n";
    ssize_t mput = pwrite(mfd, marker_data.data(), marker_data.size(), 0);
    bool marker_ok = mput == (ssize_t)marker_data.size() && fsync(mfd) == 0;
    if (close(mfd) != 0) marker_ok = false;
    if (!marker_ok || rename(marker_tmp.c_str(), marker.c_str()) != 0) {
        unlink(marker_tmp.c_str());
        return fail("commit marker could not be persisted", VERDICT_HARNESS_ERROR);
    }
    if (!FsyncParent(marker)) {
        unlink(marker.c_str());
        return fail("commit marker directory sync failed", VERDICT_HARNESS_ERROR);
    }
    if (!JournalEvent(req.journal, req.batch_id, "commit", "batch=" + req.batch_id + " target=" + req.target_name +
                             " staged_sha=" + swap.staged_sha + " backup_sha=" + backup_sha)) {
        err = "commit journal append failed";
    }
    if (!WriteActiveSwapSidecar(req.active_swap_path, swap, "committed")) {
        err = "committed sidecar update failed";
    }
    if (unlink(req.active_swap_path.c_str()) != 0) {
        err = "active swap sidecar cleanup failed";
    } else {
        FsyncParent(req.active_swap_path);
    }
    req.swap = swap;
    req.swap.valid = false;
    verdict_out = VERDICT_OK;
    return true;
}

}  // namespace lab
