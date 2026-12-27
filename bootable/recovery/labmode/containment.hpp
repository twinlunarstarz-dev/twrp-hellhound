/*
 * containment.hpp - child-process containment (spec section 3.2). Each
 * payload runs as a session-leader grandchild (setsid) under preset rlimits
 * (RLIMIT_AS default 256 MiB, RLIMIT_FSIZE, RLIMIT_NPROC, RLIMIT_CPU), with
 * stdout/stderr captured to per-item log files. Two timeout layers per spec:
 * an optional toybox `timeout -s TERM` wrapper (present in this ramdisk as
 * /sbin/timeout) plus the authoritative labd-side deadline monitor implementing
 * the SIGTERM -> 2 s grace -> SIGKILL ladder. Classification of the resulting
 * wait status follows the frozen section 6.3 taxonomy; oom_guard detection is
 * a documented best-effort heuristic over allocator-failure markers in the
 * captured logs (bionic/glibc message variants included).
 */
#ifndef _LAB_MODE_CONTAINMENT_HPP
#define _LAB_MODE_CONTAINMENT_HPP

#include <string>
#include <vector>

#include <sys/types.h>

#include "lab_common.hpp"

namespace lab {

struct ChildSpec {
    std::string exe_path;              /* absolute path */
    std::vector<std::string> argv;     /* argv[0] == exe_path expected */
    std::string out_path;
    std::string err_path;
    long long timeout_s;
    long long rlimit_as_mb;
    long long rlimit_fsize_mb;
    std::string timeout_wrapper;       /* "" disables the wrapper layer */
    std::string cwd;                   /* "" inherits the supervisor cwd */
    std::vector<std::string> env;      /* allowlisted env NAMES; empty = inherit all */
};

struct ChildHandle {
    pid_t pid;
    long long start_ms;
    long long deadline_ms;
    long long term_sent_ms;
    bool term_sent;
    bool kill_sent;
    bool reaped;
    int exit_code;
    int term_sig;
    bool timed_out_ladder;
    ChildHandle()
        : pid(-1), start_ms(0), deadline_ms(0), term_sent_ms(0), term_sent(false),
          kill_sent(false), reaped(false), exit_code(-1), term_sig(0),
          timed_out_ladder(false) {}
};

long long MonotonicMs();
pid_t LabSpawnChild(const ChildSpec& spec, std::string& err);
/* Non-blocking sweep: reaps finished children, runs the SIGTERM/KILL ladder
 * past deadlines. Safe to call every tick from the supervisor loop. */
void LabMonitorTick(ChildHandle& h, long long now_ms, long long grace_ms);
std::string ReadLogTail(const std::string& path, size_t max_bytes);
bool OomMarkersPresent(const std::string& combined_tail);
Verdict ClassifyExit(const ChildHandle& h, const std::string& log_tail);

}  // namespace lab

#endif  // _LAB_MODE_CONTAINMENT_HPP
