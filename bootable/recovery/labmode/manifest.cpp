/*
 * manifest.cpp - strict LAB-MODE v1 manifest validator (spec sections 2.2,
 * 6.2, 6.5). Every rejection carries the offending key/value so the
 * orchestrator can fix the manifest without guessing. Unknown keys are
 * rejected at every level: the wire format is frozen and silent tolerance of
 * typos would defeat the fail-closed contract. This TU is pure logic - no
 * filesystem access beyond ParseManifestFile - so host unit tests exercise
 * the identical rules against negative fixtures.
 */
#include "manifest.hpp"

#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "json_mini.hpp"
#include "partition_map.hpp"

namespace lab {

bool ClassFromString(const std::string& s, ItemClass& out) {
    return ItemClassFromName(s.c_str(), out);
}

static bool IsSafeId(const std::string& s) {
    if (s.empty() || s.size() > 64) return false;
    if (s[0] == '.') return false;
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') continue;
        return false;
    }
    return true;
}

static bool IsLowerHex64(const std::string& s) {
    if (s.size() != 64) return false;
    for (size_t i = 0; i < 64; i++) {
        char c = s[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

static bool IsEnvName(const std::string& s) {
    if (s.empty()) return false;
    char c0 = s[0];
    if (!((c0 >= 'a' && c0 <= 'z') || (c0 >= 'A' && c0 <= 'Z') || c0 == '_')) return false;
    for (size_t i = 1; i < s.size(); i++) {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_')) return false;
    }
    return true;
}

static const char* kMnemonics[] = {
    "ok", "exited_nonzero", "signal", "timeout_kill", "oom_guard",
    "validation_fail", "token_missing", "harness_error", "aborted",
};

static bool KnownMnemonicOrTwoStrike(const std::string& s) {
    if (s == "two_strike") return true;
    for (size_t i = 0; i < sizeof(kMnemonics) / sizeof(kMnemonics[0]); i++) {
        if (s == kMnemonics[i]) return true;
    }
    return false;
}

/* --- key-set enforcement ------------------------------------------------ */

static bool CheckKeys(const JsonValue& obj, const char* const* allowed, size_t n_allowed,
                      const char* where, std::string& err) {
    for (size_t i = 0; i < obj.obj.size(); i++) {
        const std::string& k = obj.obj[i].first;
        bool ok = false;
        for (size_t j = 0; j < n_allowed; j++) {
            if (k == allowed[j]) { ok = true; break; }
        }
        if (!ok) {
            err = std::string(where) + ": unknown key '" + k + "'";
            return false;
        }
    }
    return true;
}

static bool GetStr(const JsonValue& obj, const char* key, std::string& out,
                   bool required, const std::string& def, std::string& err) {
    const JsonValue* v = obj.Find(key);
    if (v == NULL) {
        if (required) {
            err = std::string("missing required key '") + key + "'";
            return false;
        }
        out = def;
        return true;
    }
    if (v->type != JsonValue::T_STR) {
        err = std::string("key '") + key + "' must be a string";
        return false;
    }
    if (!v->AsString(out)) {
        err = std::string("key '") + key + "' unreadable";
        return false;
    }
    return true;
}

static bool GetInt(const JsonValue& obj, const char* key, long long& out,
                   bool required, long long def, long long lo, long long hi,
                   std::string& err) {
    const JsonValue* v = obj.Find(key);
    if (v == NULL) {
        if (required) {
            err = std::string("missing required key '") + key + "'";
            return false;
        }
        out = def;
        return true;
    }
    if (!v->AsInt(out)) {
        err = std::string("key '") + key + "' must be an integer";
        return false;
    }
    if (out < lo || out > hi) {
        err = std::string("key '") + key + "' out of range [" + std::to_string(lo) +
              "," + std::to_string(hi) + "]";
        return false;
    }
    return true;
}

static bool GetBool(const JsonValue& obj, const char* key, bool& out,
                    bool required, bool def, std::string& err) {
    const JsonValue* v = obj.Find(key);
    if (v == NULL) {
        if (required) {
            err = std::string("missing required key '") + key + "'";
            return false;
        }
        out = def;
        return true;
    }
    return v->AsBool(out);
}

/* --- base64 (frag inline payloads) --------------------------------------- */

static int B64Val(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

bool Base64Decode(const std::string& in, std::string& out, std::string& err) {
    out.clear();
    std::string clean;
    for (size_t i = 0; i < in.size(); i++) {
        char c = in[i];
        if (c == '\n' || c == '\r' || c == ' ' || c == '\t') continue;
        clean += c;
    }
    if (clean.size() % 4 != 0) {
        err = "base64 length not multiple of 4";
        return false;
    }
    if (clean.size() % 4 != 0) {
        err = "base64 length not multiple of 4";
        return false;
    }
    size_t i = 0;
    while (i < clean.size()) {
        bool bad_group = false;
        bool seen_pad = false;
        for (int k = 0; k < 4; k++) {
            char c = clean[i + k];
            if (c == '=') {
                if (k < 2) bad_group = true;      /* padding cannot replace data */
                seen_pad = true;
            } else {
                if (seen_pad) bad_group = true;   /* data after padding is malformed */
                if (B64Val(c) < 0) bad_group = true;
            }
        }
        if (bad_group) {
            err = "invalid base64 group at offset " + std::to_string(i);
            return false;
        }
        /* padding must form a suffix of the stream */
        if (seen_pad) {
            bool tail_all_pad = true;
            for (size_t j = i + 4; j < clean.size(); j++) {
                if (clean[j] != '=') tail_all_pad = false;
            }
            if (!tail_all_pad) {
                err = "base64 padding must terminate the stream";
                return false;
            }
        }
        int v0 = B64Val(clean[i]);
        int v1 = B64Val(clean[i + 1]);
        unsigned char t0 = (unsigned char)((v0 << 2) | (v1 >> 4));
        out += (char)t0;
        if (clean[i + 2] != '=') {
            int v2 = B64Val(clean[i + 2]);
            unsigned char t1 = (unsigned char)((v1 << 4) | (v2 >> 2));
            out += (char)t1;
            if (clean[i + 3] != '=') {
                int v3 = B64Val(clean[i + 3]);
                unsigned char t2 = (unsigned char)((v2 << 6) | v3);
                out += (char)t2;
            }
        }
        i += 4;
    }
    return true;
}

/* --- class param validation ---------------------------------------------- */

static bool ApplyRlimits(const JsonValue& params, LabItem& item, std::string& err) {
    long long tmp = 0;
    if (!GetInt(params, "rlimit_as_mb", tmp, false, TW_LAB_RLIMIT_AS_MB,
                16, 2048, err)) return false;
    item.rlimit_as_mb = tmp;
    if (!GetInt(params, "rlimit_fsize_mb", tmp, false, TW_LAB_RLIMIT_FSIZE_MB,
                1, 512, err)) return false;
    item.rlimit_fsize_mb = tmp;
    return true;
}

static bool ValidateFragParams(const JsonValue& params, LabItem& item, std::string& err) {
    static const char* const allowed[] = {
        "script_ref", "inline_b64", "env_allowlist", "rlimit_as_mb", "rlimit_fsize_mb",
    };
    if (!CheckKeys(params, allowed, 5, "frag.params", err)) return false;
    if (!ApplyRlimits(params, item, err)) return false;
    std::string script_ref, inline_b64;
    bool has_ref = params.Find("script_ref") != NULL;
    bool has_inline = params.Find("inline_b64") != NULL;
    if (has_ref == has_inline) {
        err = "frag.params: exactly one of script_ref/inline_b64 required";
        return false;
    }
    if (has_ref) {
        if (!GetStr(params, "script_ref", script_ref, true, "", err)) return false;
        if (!IsSafeId(script_ref)) {
            err = "frag.params.script_ref: unsafe identifier";
            return false;
        }
        item.ref = script_ref;
    } else {
        if (!GetStr(params, "inline_b64", inline_b64, true, "", err)) return false;
        std::string decoded;
        if (!Base64Decode(inline_b64, decoded, err)) return false;
        if (decoded.size() > 40 * 1024) {
            err = "frag.params.inline_b64: decoded payload exceeds 40 KiB cap";
            return false;
        }
        item.inline_b64 = inline_b64;
    }
    const JsonValue* envv = params.Find("env_allowlist");
    if (envv != NULL) {
        if (envv->type != JsonValue::T_ARR) {
            err = "frag.params.env_allowlist: must be an array";
            return false;
        }
        for (size_t i = 0; i < envv->arr.size(); i++) {
            std::string name;
            if (!envv->arr[i].AsString(name) || !IsEnvName(name)) {
                err = "frag.params.env_allowlist: invalid environment name";
                return false;
            }
            item.env_allowlist.push_back(name);
        }
    }
    return true;
}

static bool ValidateBinParams(const JsonValue& params, LabItem& item, std::string& err) {
    static const char* const allowed[] = {
        "entry", "args", "cwd", "rlimit_as_mb", "rlimit_fsize_mb",
    };
    if (!CheckKeys(params, allowed, 5, "bin.params", err)) return false;
    if (!ApplyRlimits(params, item, err)) return false;
    std::string entry, cwd;
    if (!GetStr(params, "entry", entry, true, "", err)) return false;
    if (!IsSafeId(entry)) {
        err = "bin.params.entry: unsafe identifier";
        return false;
    }
    if (!item.ref.empty() && entry != item.ref) {
        err = "bin.params.entry must match item ref";
        return false;
    }
    const JsonValue* argsv = params.Find("args");
    if (argsv != NULL) {
        if (argsv->type != JsonValue::T_ARR) {
            err = "bin.params.args: must be an array";
            return false;
        }
        for (size_t i = 0; i < argsv->arr.size(); i++) {
            std::string a;
            if (!argsv->arr[i].AsString(a) || a.size() > 4096) {
                err = "bin.params.args: invalid argument";
                return false;
            }
            item.argv_extra.push_back(a);
        }
    }
    cwd = TW_LAB_BASE_DIR "/work";
    const JsonValue* cwdv = params.Find("cwd");
    if (cwdv != NULL) {
        if (cwdv->type != JsonValue::T_STR || !cwdv->AsString(cwd)) {
            err = "bin.params.cwd: must be a string";
            return false;
        }
    }
    if (cwd.compare(0, strlen(TW_LAB_BASE_DIR), TW_LAB_BASE_DIR) != 0 ||
        cwd.find("..") != std::string::npos) {
        err = "bin.params.cwd: must stay inside the lab root, no traversal";
        return false;
    }
    item.cwd = cwd;
    return true;
}

static bool ValidateImgParams(const JsonValue& params, LabItem& item, std::string& err) {
    static const char* const allowed[] = {
        "target", "mode", "dtb", "backup", "chunk_bytes", "activate",
    };
    if (!CheckKeys(params, allowed, 6, "img.params", err)) return false;
    std::string target, mode, dtb, activate;
    if (!GetStr(params, "target", target, true, "", err)) return false;
    if (!IsCanonicalTargetKey(target)) {
        err = "img.params.target: unknown or non-canonical partition key";
        return false;
    }
    if (!GetStr(params, "mode", mode, true, "", err)) return false;
    if (mode != "swap" && mode != "verify-only") {
        err = "img.params.mode: must be swap|verify-only";
        return false;
    }
    if (!GetStr(params, "dtb", dtb, true, "", err)) return false;
    if (dtb != "appended" && dtb != "none") {
        err = "img.params.dtb: must be appended|none";
        return false;
    }
    bool backup = false;
    if (!GetBool(params, "backup", backup, true, true, err)) return false;
    if (!backup) {
        err = "img.params.backup: must be true in v1 (no-flash-without-backup invariant)";
        return false;
    }
    long long chunk = 0;
    if (!GetInt(params, "chunk_bytes", chunk, false, TW_LAB_CHUNK_BYTES,
                TW_LAB_CHUNK_BYTES, TW_LAB_CHUNK_BYTES, err)) return false;
    activate = "hold";
    const JsonValue* av = params.Find("activate");
    if (av != NULL) {
        if (av->type != JsonValue::T_STR || !av->AsString(activate)) {
            err = "img.params.activate: must be a string";
            return false;
        }
    }
    if (!ActivatePolicyFromName(activate.c_str(), item.activate)) {
        err = "img.params.activate: must be hold|reboot-system|reboot-recovery";
        return false;
    }
    item.img_target = target;
    item.img_mode = mode;
    item.dtb_policy = dtb;
    item.img_backup = true;
    item.chunk_bytes = chunk;
    return true;
}

static bool ValidateProbeParams(const JsonValue& params, LabItem& item, std::string& err) {
    static const char* const allowed[] = {"ops"};
    if (!CheckKeys(params, allowed, 1, "probe.params", err)) return false;
    const JsonValue* opsv = params.Find("ops");
    if (opsv == NULL || opsv->type != JsonValue::T_ARR || opsv->arr.empty()) {
        err = "probe.params.ops: required non-empty array";
        return false;
    }
    if (opsv->arr.size() > 16) {
        err = "probe.params.ops: capped at 16 operations";
        return false;
    }
    for (size_t i = 0; i < opsv->arr.size(); i++) {
        const JsonValue& op = opsv->arr[i];
        if (op.type != JsonValue::T_OBJ) {
            err = "probe.params.ops[i]: must be an object";
            return false;
        }
        static const char* const op_allowed[] = {"kind", "dev", "off", "len"};
        if (!CheckKeys(op, op_allowed, 4, "probe op", err)) return false;
        ProbeOp po;
        std::string kind, dev;
        if (!GetStr(op, "kind", kind, true, "", err)) return false;
        bool known_kind = (kind == "dd-read" || kind == "sha256" ||
                           kind == "cat" || kind == "blockdev");
        if (!known_kind) {
            err = "probe.params.ops[i].kind: outside read-only whitelist (write-capable "
                  "operations are never accepted)";
            return false;
        }
        if (!GetStr(op, "dev", dev, true, "", err)) return false;
        /* prefix "mmcblk0" is 7 chars; require dev[7]=='p' then p<N> digits */
        if (dev.size() < 9 || dev.compare(0, 7, "mmcblk0") != 0 || dev[7] != 'p') {
            err = "probe.params.ops[i].dev: must be an mmcblk0 node label";
            return false;
        }
        for (size_t c = 8; c < dev.size(); c++) {
            if (dev[c] < '0' || dev[c] > '9') {
                err = "probe.params.ops[i].dev: malformed node label";
                return false;
            }
        }
        if (kind == "blockdev") {
            if (op.Find("off") != NULL || op.Find("len") != NULL) {
                err = "probe.params.ops[i]: blockdev takes only kind+dev";
                return false;
            }
            po.len = 0;
        } else {
            const JsonValue* ov = op.Find("off");
            if (ov != NULL && !ov->AsInt(po.off)) {
                err = "probe.params.ops[i].off: must be an integer";
                return false;
            }
            if (po.off < 0) {
                err = "probe.params.ops[i].off: must be >= 0";
                return false;
            }
            const JsonValue* lv = op.Find("len");
            if (lv != NULL) {
                if (!lv->AsInt(po.len)) {
                    err = "probe.params.ops[i].len: must be an integer";
                    return false;
                }
                if (po.len <= 0) {
                    err = "probe.params.ops[i].len: must be > 0";
                    return false;
                }
            } else if (kind == "dd-read" || kind == "cat") {
                err = "probe.params.ops[i].len: required for " + kind;
                return false;
            }
        }
        po.kind = kind;
        po.dev = dev;
        item.ops.push_back(po);
    }
    return true;
}

/* --- item / batch --------------------------------------------------------- */

static bool ParseItem(const JsonValue& jitem, long long expect_seq_min,
                      LabItem& item, std::string& err) {
    static const char* const allowed[] = {
        "seq", "class", "ref", "sha256", "params", "timeout_s",
        "expect", "tokens", "allow_destructive", "target_sha256",
        "source_sha256", "retype", "slot_pair",
    };
    if (jitem.type != JsonValue::T_OBJ) {
        err = "items[i]: must be an object";
        return false;
    }
    if (!CheckKeys(jitem, allowed, 13, "item", err)) return false;

    if (!GetInt(jitem, "seq", item.seq, true, 0, expect_seq_min,
                (long long)TW_LAB_MAX_ITEMS * 4, err)) return false;

    std::string cls_name;
    if (!GetStr(jitem, "class", cls_name, true, "", err)) return false;
    if (!ClassFromString(cls_name, item.cls)) {
        err = "item.class: must be frag|bin|img|probe";
        return false;
    }

    /* ref + sha256 are payload requirements for frag/bin/img; probe reads
     * device regions and carries no blob. */
    bool needs_blob = (item.cls != ITEM_CLASS_PROBE);
    if (needs_blob) {
        if (!GetStr(jitem, "ref", item.ref, true, "", err)) return false;
        if (!IsSafeId(item.ref)) {
            err = "item.ref: unsafe identifier";
            return false;
        }
        std::string sha;
        if (!GetStr(jitem, "sha256", sha, true, "", err)) return false;
        if (!IsLowerHex64(sha)) {
            err = "item.sha256: must be 64-char lowercase hex";
            return false;
        }
        item.sha256 = sha;
        if (item.cls == ITEM_CLASS_IMG) {
            if (!GetStr(jitem, "target_sha256", item.target_sha256, true, "", err)) return false;
            if (!IsLowerHex64(item.target_sha256)) {
                err = "item.target_sha256: must be 64-char lowercase hex";
                return false;
            }
            if (!GetStr(jitem, "source_sha256", item.source_sha256, false, sha, err)) return false;
            if (!IsLowerHex64(item.source_sha256) || item.source_sha256 != sha) {
                err = "item.source_sha256: must equal item.sha256";
                return false;
            }
            if (!GetStr(jitem, "retype", item.retype, false, "", err)) return false;
            if (!GetStr(jitem, "slot_pair", item.slot_pair, false, "", err)) return false;
        } else if (jitem.Find("target_sha256") != NULL || jitem.Find("source_sha256") != NULL ||
                   jitem.Find("retype") != NULL || jitem.Find("slot_pair") != NULL) {
            err = "image ceremony fields are only valid on img items";
            return false;
        }
    } else if (jitem.Find("ref") != NULL || jitem.Find("sha256") != NULL) {
        err = "probe items carry no ref/sha256 (device-region reads only)";
        return false;
    }

    /* timeout / rlimits / expect / tokens / destructive flag */
    if (!GetInt(jitem, "timeout_s", item.timeout_s, false, TW_LAB_DEFAULT_TIMEOUT_S,
                1, TW_LAB_MAX_BATCH_BUDGET_S, err)) return false;
    const JsonValue* pv = jitem.Find("params");
    if (pv == NULL || pv->type != JsonValue::T_OBJ) {
        err = "item.params: required object";
        return false;
    }
    const JsonValue* ev = jitem.Find("expect");
    if (ev != NULL) {
        if (ev->type != JsonValue::T_OBJ) {
            err = "item.expect: must be an object";
            return false;
        }
        static const char* const exp_allowed[] = {"exit", "signals"};
        if (!CheckKeys(*ev, exp_allowed, 2, "item.expect", err)) return false;
        const JsonValue* x = ev->Find("exit");
        if (x != NULL) {
            if (!x->AsInt(item.expect_exit)) {
                err = "item.expect.exit: must be an integer";
                return false;
            }
            item.has_expect_exit = true;
        }
        const JsonValue* sv = ev->Find("signals");
        if (sv != NULL) {
            if (sv->type != JsonValue::T_ARR) {
                err = "item.expect.signals: must be an array";
                return false;
            }
            for (size_t i = 0; i < sv->arr.size(); i++) {
                long long s = 0;
                if (!sv->arr[i].AsInt(s) || s < 1 || s > 64) {
                    err = "item.expect.signals: values must be signal numbers 1..64";
                    return false;
                }
                item.expect_signals.push_back(s);
            }
        }
    }
    const JsonValue* tv = jitem.Find("tokens");
    if (tv != NULL) {
        if (tv->type != JsonValue::T_ARR) {
            err = "item.tokens: must be an array";
            return false;
        }
        for (size_t i = 0; i < tv->arr.size(); i++) {
            std::string t;
            if (!tv->arr[i].AsString(t)) {
                err = "item.tokens: entries must be strings";
                return false;
            }
            if (!LabTokenKnown(t.c_str())) {
                err = "item.tokens: unknown token '" + t + "'";
                return false;
            }
            item.tokens.push_back(t);
        }
    }
    if (!GetBool(jitem, "allow_destructive", item.allow_destructive, false, false, err)) {
        return false;
    }

    switch (item.cls) {
        case ITEM_CLASS_FRAG:
            if (!ValidateFragParams(*pv, item, err)) return false;
            break;
        case ITEM_CLASS_BIN:
            if (!ValidateBinParams(*pv, item, err)) return false;
            break;
        case ITEM_CLASS_IMG:
            if (!ValidateImgParams(*pv, item, err)) return false;
            break;
        case ITEM_CLASS_PROBE:
            if (!ValidateProbeParams(*pv, item, err)) return false;
            break;
        default:
            err = "internal: unmapped class";
            return false;
    }
    return true;
}

bool ParseManifestText(const std::string& text, LabBatch& out, std::string& err) {
    out = LabBatch();
    JsonValue root;
    if (!JsonParse(text, root, err)) return false;
    if (root.type != JsonValue::T_OBJ) {
        err = "manifest: top level must be an object";
        return false;
    }
    static const char* const top_allowed[] = {
        "proto", "batch_id", "created_utc", "origin", "items",
        "max_runtime_s", "abort_on",
    };
    if (!CheckKeys(root, top_allowed, 7, "manifest", err)) return false;

    long long proto = 0;
    if (!GetInt(root, "proto", proto, true, 0, TW_LAB_PROTO_VERSION,
                TW_LAB_PROTO_VERSION, err)) return false;
    out.proto = proto;

    if (!GetStr(root, "batch_id", out.batch_id, true, "", err)) return false;
    if (!IsSafeId(out.batch_id)) {
        err = "batch_id: must match the safe identifier grammar (<=64 chars)";
        return false;
    }
    if (!GetStr(root, "created_utc", out.created_utc, true, "", err)) return false;
    if (out.created_utc.size() < 10) {
        err = "created_utc: must be an ISO-8601 timestamp";
        return false;
    }
    if (!GetStr(root, "origin", out.origin, true, "", err)) return false;
    if (out.origin != "orchestrator" && out.origin != "owner-console") {
        err = "origin: must be orchestrator|owner-console";
        return false;
    }

    const JsonValue* iv = root.Find("items");
    if (iv == NULL || iv->type != JsonValue::T_ARR || iv->arr.empty()) {
        err = "items: required non-empty array";
        return false;
    }
    if (iv->arr.size() > (size_t)TW_LAB_MAX_ITEMS) {
        err = "items: exceeds TW_LAB_MAX_ITEMS";
        return false;
    }
    long long prev_seq = 0;
    for (size_t i = 0; i < iv->arr.size(); i++) {
        LabItem item;
        if (!ParseItem(iv->arr[i], prev_seq + 1, item, err)) {
            char where[64];
            snprintf(where, sizeof(where), "items[%zu] ", i);
            err = where + err;
            return false;
        }
        prev_seq = item.seq;
        out.items.push_back(item);
    }

    if (!GetInt(root, "max_runtime_s", out.max_runtime_s, false,
                TW_LAB_DEFAULT_BATCH_BUDGET_S, 1, TW_LAB_MAX_BATCH_BUDGET_S, err)) {
        return false;
    }
    const JsonValue* av = root.Find("abort_on");
    if (av != NULL) {
        if (av->type != JsonValue::T_ARR) {
            err = "abort_on: must be an array";
            return false;
        }
        for (size_t i = 0; i < av->arr.size(); i++) {
            std::string m;
            if (!av->arr[i].AsString(m) || !KnownMnemonicOrTwoStrike(m)) {
                err = "abort_on: entries must be verdict mnemonics or two_strike";
                return false;
            }
            out.abort_on.push_back(m);
        }
    } else {
        out.abort_on.push_back("validation_fail");
        out.abort_on.push_back("token_missing");
        out.abort_on.push_back("two_strike");
    }
    return true;
}

bool ParseManifestFile(const std::string& path, LabBatch& out, std::string& err) {
    FILE* fp = fopen(path.c_str(), "rb");
    if (fp == NULL) {
        err = "manifest open failed: " + path;
        return false;
    }
    struct stat st;
    if (fstat(fileno(fp), &st) != 0 || st.st_size > TW_LAB_MANIFEST_MAX_BYTES) {
        fclose(fp);
        err = "manifest missing or exceeds size cap";
        return false;
    }
    std::string text;
    char buf[8192];
    size_t got = 0;
    while ((got = fread(buf, 1, sizeof(buf), fp)) > 0) text.append(buf, got);
    fclose(fp);
    return ParseManifestText(text, out, err);
}

}  // namespace lab