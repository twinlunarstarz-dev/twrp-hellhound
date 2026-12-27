/*
 * item_exec.hpp - process-class item pipeline (frag/bin/probe) per spec
 * section 3. Containment facts enforced here: blob must live inside the lab
 * root (MapLabPath), payload runs as session-leader grandchild under preset
 * rlimits with toybox-timeout wrapper when available, stdout/stderr captured
 * per item, classification via the frozen taxonomy. Expectation matching is
 * strict: when an item declares expect.exit or expect.signals, the observed
 * outcome must match exactly or the item fails even if it exited cleanly.
 */
#ifndef _LAB_MODE_ITEM_EXEC_HPP
#define _LAB_MODE_ITEM_EXEC_HPP

#include <string>

#include "containment.hpp"
#include "lab_common.hpp"
#include "labd.hpp"
#include "manifest.hpp"

namespace lab {

struct ProcessItemResult {
    Verdict verdict;
    std::string detail;
    bool expect_matched;
    int exit_code;
    int term_sig;
    bool signaled;
    bool reaped;
    ProcessItemResult()
        : verdict(VERDICT_HARNESS_ERROR), expect_matched(true), exit_code(-1),
          term_sig(0), signaled(false), reaped(false) {}
};

/* LabdContext is mutable: the monitor loop consumes command drops and can
 * set abort_requested mid-flight (spec 3.2 supervised-stop semantics). */
bool ExecuteProcessItem(LabdContext& ctx, const std::string& batch_id,
                        long long seq, const LabItem& item, ProcessItemResult& out);

}  // namespace lab

#endif  // _LAB_MODE_ITEM_EXEC_HPP
