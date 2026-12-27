/*
 * manifest.hpp - LAB-MODE v1 batch manifest model and strict validator
 * implementing the FROZEN wire format of spec section 2.2 and the per-class
 * parameter tables of section 6.2 (card t_c3f8b82a). Parsing is fail-closed:
 * unknown keys, wrong types, out-of-range values and policy violations all
 * produce validation refusals with actionable detail; nothing downstream ever
 * sees a partially-valid batch. Struct fields mirror the skeleton exactly:
 * proto/batch_id/created_utc/origin/items[]/max_runtime_s/abort_on with each
 * item carrying seq/class/ref/sha256/params/timeout_s/expect/tokens.
 */
#ifndef _LAB_MODE_MANIFEST_HPP
#define _LAB_MODE_MANIFEST_HPP

#include <string>
#include <vector>

#include "lab_common.hpp"

namespace lab {

/* ItemClass / ActivatePolicy enums and their name mappers live in
 * lab_common.hpp (frozen wire vocabulary, spec sections 3 and 6.3). */

/* One read-only probe operation (spec 6.2 probe row). Write-capable kinds do
 * not exist in v1; anything outside the whitelist is a validation refusal. */
struct ProbeOp {
    std::string kind;   /* dd-read | sha256 | cat | blockdev */
    std::string dev;    /* mmcblk0pN style label, resolved by the executor */
    long long off;      /* byte offset, >= 0 */
    long long len;      /* byte length, > 0 (dd-read/cat); 0 = whole region */
    ProbeOp() : off(0), len(0) {}
};

struct LabItem {
    long long seq;
    ItemClass cls;
    std::string ref;            /* payload blob name inside inbox/<batch_id>/ */
    std::string sha256;         /* 64-hex lowercase, verified before execution */
    long long timeout_s;        /* defaulted per class table (6.2) */
    long long rlimit_as_mb;     /* default TW_LAB_RLIMIT_AS_MB, per-item tune */
    long long rlimit_fsize_mb;  /* default TW_LAB_RLIMIT_FSIZE_MB */
    bool has_expect_exit;
    long long expect_exit;
    std::vector<long long> expect_signals;
    std::vector<std::string> tokens;
    bool allow_destructive;
    /* frag */
    std::string inline_b64;                 /* mutually exclusive with ref */
    std::vector<std::string> env_allowlist;
    /* bin */
    std::vector<std::string> argv_extra;
    std::string cwd;                        /* must stay inside the lab root */
    /* img */
    std::string img_target;
    std::string target_sha256;
    std::string source_sha256;
    std::string retype;
    std::string slot_pair;
    std::string img_mode;                   /* swap | verify-only */
    std::string dtb_policy;                 /* appended | none */
    ActivatePolicy activate;                /* host-driven reboot intent */
    bool img_backup;                        /* must be true in v1 */
    long long chunk_bytes;                  /* must equal TW_LAB_CHUNK_BYTES */
    /* probe */
    std::vector<ProbeOp> ops;

    LabItem()
        : seq(0), cls(ITEM_CLASS_FRAG), timeout_s(0), rlimit_as_mb(0),
          rlimit_fsize_mb(0), has_expect_exit(false), expect_exit(-1),
          allow_destructive(false), activate(ACTIVATE_HOLD),
          img_backup(true), chunk_bytes(TW_LAB_CHUNK_BYTES) {}
};

struct LabBatch {
    long long proto;
    std::string batch_id;
    std::string created_utc;
    std::string origin;               /* orchestrator | owner-console */
    std::vector<LabItem> items;
    long long max_runtime_s;          /* batch wall-clock budget (R4) */
    std::vector<std::string> abort_on; /* verdict mnemonics halting the batch */
    LabBatch() : proto(TW_LAB_PROTO_VERSION), max_runtime_s(TW_LAB_DEFAULT_BATCH_BUDGET_S) {}
};

/* Strict parse + validate. Returns false with an actionable err on any
 * violation of sections 2.2 / 6.2 / 6.5 (including p23 being disabled). */
bool ParseManifestText(const std::string& text, LabBatch& out, std::string& err);
bool ParseManifestFile(const std::string& path, LabBatch& out, std::string& err);

/* Base64 decode for frag params.inline_b64 (fail-closed on padding/charset). */
bool Base64Decode(const std::string& in, std::string& out, std::string& err);

}  // namespace lab

#endif  // _LAB_MODE_MANIFEST_HPP