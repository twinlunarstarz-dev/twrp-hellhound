/*
 * guarded_writer.hpp - staged-write pipeline with crash-consistent rollback
 * (spec section 4.3, card hard rule R12). Flow per flash: backup current
 * target extent -> record intent (active_swap in state.json, done by caller
 * BEFORE this runs) -> chunked pwrite <=1 MiB with per-chunk readback hash
 * compare -> full-extent readback sha256 vs staged sha -> commit marker +
 * journal commit event. Any divergence restores from backup and fails closed.
 * Extent-hash semantics: only [0, extent_len) is gated; the tail beyond the
 * staged extent is never written nor hashed (vault sliderfix lesson: image-
 * extent gates, whole-partition hashes would false-halt). BlockTarget is an
 * injection seam: device builds resolve /dev/block nodes (DevBlockTarget);
 * host dry-runs substitute regular files (FileBlockTarget) so the rig can
 * exercise the identical pipeline against simulated block targets.
 */
#ifndef _LAB_MODE_GUARDED_WRITER_HPP
#define _LAB_MODE_GUARDED_WRITER_HPP

#include <string>
#include <vector>

#include "../variables.h"
#include "journal.hpp"
#include "lab_common.hpp"

namespace lab {

class BlockTarget {
public:
    virtual ~BlockTarget() {}
    virtual bool OpenRW(std::string& err) = 0;
    virtual bool OpenRO(std::string& err) = 0;
    virtual void Close() = 0;
    virtual bool PreRead(void* buf, size_t len, unsigned long long off) = 0;
    virtual bool PWrite(const void* buf, size_t len, unsigned long long off) = 0;
    virtual unsigned long long SizeBytes() const = 0;
    virtual std::string Describe() const = 0;
};

class FileBlockTarget : public BlockTarget {
public:
    explicit FileBlockTarget(const std::string& path) : path_(path), fd_(-1), rw_(false) {}
    ~FileBlockTarget() { Close(); }
    bool OpenRW(std::string& err);
    bool OpenRO(std::string& err);
    void Close();
    bool PreRead(void* buf, size_t len, unsigned long long off);
    bool PWrite(const void* buf, size_t len, unsigned long long off);
    unsigned long long SizeBytes() const;
    std::string Describe() const { return path_; }
private:
    std::string path_;
    int fd_;
    bool rw_;
};

class DevBlockTarget : public BlockTarget {
public:
    explicit DevBlockTarget(const std::string& node) : node_(node), fd_(-1), rw_(false) {}
    ~DevBlockTarget() { Close(); }
    bool OpenRW(std::string& err);
    bool OpenRO(std::string& err);
    void Close();
    bool PreRead(void* buf, size_t len, unsigned long long off);
    bool PWrite(const void* buf, size_t len, unsigned long long off);
    unsigned long long SizeBytes() const;
    std::string Describe() const { return node_; }
private:
    std::string node_;
    int fd_;
    bool rw_;
};

struct FlashRequest {
    typedef bool (*CancelRequestedFn)(void*);
    typedef void (*ProgressFn)(void*, unsigned long long, unsigned long long);
    FlashRequest() : target(0), journal(0), cancel_requested(0), cancel_opaque(0), progress_fn(0), progress_opaque(0) {}
    BlockTarget* target;
    std::string staged_path;       /* raw image ready to write */
    unsigned long long extent_len; /* bytes to gate/write from offset 0 */
    std::string backup_dir;
    std::string target_name;       /* p8|p9|p22|p23 - journal label */
    std::string batch_id;
    Journal* journal;
    std::string commit_dir;        /* commit marker lands here */
    std::string active_swap_path;  /* crash-consistency sidecar (may be "") */
    ActiveSwapInfo swap;           /* filled on entry by caller (intent saved) */
    CancelRequestedFn cancel_requested;
    void* cancel_opaque;
    ProgressFn progress_fn;
    void* progress_opaque;
};

/* Runs the full guarded pipeline. On success: commit marker file exists and
 * swap fields are left for the caller to clear. On failure: backup restored
 * (if a backup was made) and false returned with verdict set. */
bool GuardedFlash(FlashRequest& req, std::string& err, Verdict& verdict_out);

/* Restore helper used both by GuardedFlash failure paths and by
 * reconcile-on-startup. Verifies the restored extent equals the backup. */
bool GuardedRestore(BlockTarget* target, const std::string& backup_path,
                    unsigned long long len, Journal* journal,
                    const std::string& batch_id, const std::string& expected_backup_sha,
                    std::string& err, Verdict& verdict_out);

}  // namespace lab

#endif  // _LAB_MODE_GUARDED_WRITER_HPP