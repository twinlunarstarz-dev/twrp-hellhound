/*
 * lab_common.cpp - enum/name maps for LAB-MODE v1 (spec sections 6.2-6.4).
 */
#include "lab_common.hpp"
#include "partition_map.hpp"

#include <cstring>

namespace lab {

const char* const kLabTokens[] = {
    "CONFIRM-FLASH-BOOT",
    "CONFIRM-FLASH-RECOVERY",
    "CONFIRM-FLASH-CACHE",
    "CONFIRM-FLASH-DATA",
    "CONFIRM-HWBOOT-PARTITIONS",
    "CONFIRM-DESTRUCTIVE",
    "CONFIRM-OVERRIDE-ASYMMETRIC-SLOTS",
};
const int kLabTokenCount = 7;

bool LabTokenKnown(const char* s) {
    if (s == NULL) return false;
    const std::string token(s);
    for (int i = 0; i < kLabTokenCount; i++) {
        if (token == kLabTokens[i]) return true;
    }
    const std::vector<PartitionInfo>& parts = BuiltinPartitions();
    for (size_t i = 0; i < parts.size(); ++i) {
        if (token == PartitionToken(parts[i])) return true;
        const std::string hw = HardwareBootToken(parts[i]);
        if (!hw.empty() && token == hw) return true;
    }
    return false;
}

const char* VerdictMnemonic(Verdict v) {
    switch (v) {
        case VERDICT_OK: return "ok";
        case VERDICT_EXITED_NONZERO: return "exited_nonzero";
        case VERDICT_SIGNAL: return "signal";
        case VERDICT_TIMEOUT_KILL: return "timeout_kill";
        case VERDICT_OOM_GUARD: return "oom_guard";
        case VERDICT_VALIDATION_FAIL: return "validation_fail";
        case VERDICT_TOKEN_MISSING: return "token_missing";
        case VERDICT_HARNESS_ERROR: return "harness_error";
        case VERDICT_ABORTED: return "aborted";
    }
    return "harness_error";
}

bool VerdictFromMnemonic(const char* s, Verdict& out) {
    static const char* const names[] = {
        "ok", "exited_nonzero", "signal", "timeout_kill", "oom_guard",
        "validation_fail", "token_missing", "harness_error", "aborted",
    };
    if (s == NULL) return false;
    for (int i = 0; i < (int)(sizeof(names) / sizeof(names[0])); i++) {
        if (strcmp(s, names[i]) == 0) { out = (Verdict)i; return true; }
    }
    return false;
}

int VerdictWireCode(Verdict v) { return (int)v; }

const char* ItemClassName(int c) {
    static const char* const names[] = {"frag", "bin", "img", "probe"};
    if (c < 0 || c >= ITEM_CLASS_COUNT) return NULL;
    return names[c];
}

bool ItemClassFromName(const char* s, ItemClass& out) {
    static const char* const names[] = {"frag", "bin", "img", "probe"};
    if (s == NULL) return false;
    for (int i = 0; i < ITEM_CLASS_COUNT; i++) {
        if (strcmp(s, names[i]) == 0) { out = (ItemClass)i; return true; }
    }
    return false;
}

bool ActivatePolicyFromName(const char* s, ActivatePolicy& out) {
    if (s == NULL) return false;
    if (strcmp(s, "hold") == 0) { out = ACTIVATE_HOLD; return true; }
    if (strcmp(s, "reboot-system") == 0) { out = ACTIVATE_REBOOT_SYSTEM; return true; }
    if (strcmp(s, "reboot-recovery") == 0) { out = ACTIVATE_REBOOT_RECOVERY; return true; }
    return false;
}

const char* ActivatePolicyName(ActivatePolicy p) {
    switch (p) {
        case ACTIVATE_HOLD: return "hold";
        case ACTIVATE_REBOOT_SYSTEM: return "reboot-system";
        case ACTIVATE_REBOOT_RECOVERY: return "reboot-recovery";
    }
    return "hold";
}

}  // namespace lab