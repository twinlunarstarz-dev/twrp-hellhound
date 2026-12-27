/*
 * lab_common.hpp - shared LAB-MODE v1 constants and enums.
 * Card t_c3f8b82a; spec artifacts/lab-mode-spec-v1/LAB-MODE-SPEC.md (sealed rev 1.1).
 * Base path/quota constants live in ../variables.h per bootable/recovery idiom;
 * this header adds protocol-level enums and helpers used by both labd (device)
 * and the host-side unit tests / dry-run rig. Pure C++11, no TWRP dependencies.
 */
#ifndef _LAB_MODE_LAB_COMMON_HPP
#define _LAB_MODE_LAB_COMMON_HPP

#include "../variables.h"

namespace lab {

enum { kLabProtoMajor = TW_LAB_PROTO_VERSION };

/* Exit-status classification taxonomy - spec section 6.3 wire map.
 * Wire codes are frozen: ok=0 exited_nonzero=1 signal=2 timeout_kill=3
 * oom_guard=4 validation_fail=5 token_missing=6 harness_error=7 aborted=8. */
enum Verdict {
    VERDICT_OK = 0,
    VERDICT_EXITED_NONZERO = 1,
    VERDICT_SIGNAL = 2,
    VERDICT_TIMEOUT_KILL = 3,
    VERDICT_OOM_GUARD = 4,
    VERDICT_VALIDATION_FAIL = 5,
    VERDICT_TOKEN_MISSING = 6,
    VERDICT_HARNESS_ERROR = 7,
    VERDICT_ABORTED = 8,
};

const char* VerdictMnemonic(Verdict v);
bool VerdictFromMnemonic(const char* s, Verdict& out);
int VerdictWireCode(Verdict v);

enum ItemClass {
    ITEM_CLASS_FRAG = 0,
    ITEM_CLASS_BIN,
    ITEM_CLASS_IMG,
    ITEM_CLASS_PROBE,
    ITEM_CLASS_COUNT
};
const char* ItemClassName(int c);
bool ItemClassFromName(const char* s, ItemClass& out);

extern const char* const kLabTokens[];
extern const int kLabTokenCount;
bool LabTokenKnown(const char* s);

enum ActivatePolicy {
    ACTIVATE_HOLD = 0,
    ACTIVATE_REBOOT_SYSTEM,
    ACTIVATE_REBOOT_RECOVERY,
};
bool ActivatePolicyFromName(const char* s, ActivatePolicy& out);
const char* ActivatePolicyName(ActivatePolicy p);

}  // namespace lab

#endif  // _LAB_MODE_LAB_COMMON_HPP
