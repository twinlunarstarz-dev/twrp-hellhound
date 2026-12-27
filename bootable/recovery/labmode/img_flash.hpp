/*
 * img_flash.hpp - img-class staged-flash pipeline (spec section 4) as one
 * testable unit: hash gate -> target allowlist + absolute-deny re-check ->
 * token gates -> sparse detection/conversion -> boot geometry + appended-DTB
 * gates (p8/p9 lineage) -> extent fit -> quota pre-check with eviction plan
 * -> backup-generation pruning -> swap intent persistence -> GuardedFlash
 * (backup/chunked-write/readback-hash/commit per section 4.3) -> cleanup.
 * Every refusal journals through the caller's journal handle and returns a
 * verdict from the frozen taxonomy; nothing here ever opens an absolute-deny
 * block node in any mode.
 */
#ifndef _LAB_MODE_IMG_FLASH_HPP
#define _LAB_MODE_IMG_FLASH_HPP

#include <string>

#include "guarded_writer.hpp"
#include "lab_common.hpp"
#include "labd.hpp"
#include "manifest.hpp"

namespace lab {

struct ImgItemResult {
    Verdict verdict;
    std::string detail;
    std::string staged_path;      /* converted raw path when converted */
    bool converted_to_raw;
    unsigned long long extent_len;
    std::string backup_path;
    std::string backup_sha;
    std::string prior_sha256;     /* banked pre-write target content hash (boot-path targets) */
    ImgItemResult() : verdict(VERDICT_HARNESS_ERROR), converted_to_raw(false), extent_len(0) {}
};

/* Resolves a v1 allowlist target onto a concrete path: simulated block files
 * under --sim-blocks, or canonical /dev/block nodes (mmcblk0pN plus by-name
 * fallback for the four known labels). Existence is checked here; opening is
 * the caller's job so refusal paths never touch block devices they should
 * not. */
/* Idle-loop maintenance: usage census + eviction planning with zero demand.
 * Exposed for the supervisor's periodic housekeeping pass. */
bool QuotaCheckAndEvict(LabdContext& ctx, long long demand_bytes, std::string& err);

bool ResolveImgTarget(const LabdContext& ctx, const std::string& target_name,
                      std::string& resolved_path, std::string& err);
bool HashImgTargetExtent(const LabdContext& ctx, const std::string& target_name,
                         unsigned long long extent_len, std::string& actual_sha256,
                         std::string& err);

/* Boot-path structural validation (spec 4.2.1/4.2.2) for boot candidates
 * (p8 boot, p9 recovery): ANDROID! magic, page_size 2048, BoardConfig anchor
 * addresses, blob span within partition, dtb:appended required on this LK
 * chain (dtb:none refused) and an appended FDT with plausible totalsize.
 * Shared by the labd pipeline and the touch UI picker validator so the same
 * gate rejects the same files. io_error (optional) distinguishes I/O faults
 * from validation refusals. */
bool ValidateStagedBootImage(const LabItem& item, const std::string& staged_path,
                             long long part_size, std::string& err,
                             bool* io_error = NULL);

/* Boot-path banked-rollback rule (card E1): boot, recovery, system (boot-path
 * per orchestrator ruling) and the preloader HW parts (tier P "as above")
 * refuse a swap unless a prior-content hash was captured in the journal this
 * session. The gate auto-dumps (hashes) the current target content before the
 * write and journals the prior_hash record; if the dump or journal append
 * fails the write is refused fail-closed. */
bool IsBootPathPartition(const std::string& key);
bool BootPathPriorHashBankedInJournal(const std::string& journal_path,
                                      const std::string& session_id,
                                      const std::string& target,
                                      std::string& prior_sha);
bool BootPathBankedRollbackGate(LabdContext& ctx, const std::string& batch_id,
                                const std::string& target, BlockTarget* target_obj,
                                unsigned long long extent_len, std::string& prior_sha,
                                std::string& err);
bool FlashImgItem(LabdContext& ctx, const std::string& batch_id, long long seq,
                  const LabItem& item, ImgItemResult& out);

}  // namespace lab

#endif  // _LAB_MODE_IMG_FLASH_HPP