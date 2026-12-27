/*
 * journal.hpp - durable audit trail and atomic state snapshot (spec section
 * 2.4 / 6.1, card t_c3f8b82a). journal.jsonl is append-ahead with fsync before
 * side effects; state.json is rewritten atomically (tmp + rename + dir fsync)
 * after every transition. The Journal class implements rotation at 8 MiB
 * keeping 4 generations; generation .N is the newest rotated file. Sequences
 * stay monotonic across restarts by rescanning the chain at Open(). Verdict
 * mnemonics are wire-stable per spec section 6.3 (see lab_common.hpp).
 */
#ifndef _LAB_MODE_JOURNAL_HPP
#define _LAB_MODE_JOURNAL_HPP

#include <string>
#include <vector>

#include "json_mini.hpp"
#include "../variables.h"

namespace lab {

/* In-flight swap bookkeeping persisted inside state.json so a restarted
 * labd can restore an interrupted flash before accepting new work. */
struct ActiveSwapInfo {
    std::string target;       /* logical partition name, e.g. "p8" */
    std::string backup_path;  /* golden backup taken before overwrite */
    std::string staged_sha;
    std::string backup_sha;
    long long extent_len;     /* bytes covered by the swap */
    std::string started_utc;
    bool valid;               /* false when no swap is active */
    bool force_ro_cleared;    /* hardware-boot write gate currently open */
    ActiveSwapInfo() : extent_len(0), valid(false), force_ro_cleared(false) {}
};

struct LabState {
    long proto;
    long long pid;
    std::string heartbeat_utc;
    std::string phase;         /* idle|running|stopped|failing */
    std::string batch_id;
    long long item_seq;
    std::string item_cls;
    std::string verdict;
    std::string activate_pending;
    int restart_count;         /* crash-restart budget per batch (max 3) */
    ActiveSwapInfo active_swap;
    std::string progress_target;
    unsigned long long progress_chunk;
    unsigned long long progress_chunks;
    unsigned int progress_pct;
    std::vector<std::string> executed_ledger; /* batch_id:verdict dedupe oracle */
    LabState()
        : proto(TW_LAB_PROTO_VERSION), pid(0), item_seq(0), restart_count(0), progress_chunk(0), progress_chunks(0), progress_pct(0) {}
};

bool StateLoad(const std::string& path, LabState& out, std::string& err);
bool StateSave(const std::string& path, const LabState& state, std::string& err);
std::string UtcNowString();

class Journal {
  public:
    Journal() : fd_(-1), seq_(0), keep_(TW_LAB_JOURNAL_KEEP) {}
    ~Journal() { Close(); }
    bool Open(const std::string& base_dir, std::string& err);
    void Close();
    /* One record = one JSON object per line. verdict/detail are journaled
     * verbatim; shas and extra are emitted as arrays/objects when given. */
    bool Record(const std::string& batch_id, const std::string& event,
                const std::string& verdict, const std::string& detail,
                const std::vector<std::string>& shas, const std::string& extra_json,
                std::string& err);

  private:
    bool RotateIfNeeded(std::string& err);
    int fd_;
    std::string path_;
    long long seq_;
    int keep_;
};

}  // namespace lab

#endif  // _LAB_MODE_JOURNAL_HPP