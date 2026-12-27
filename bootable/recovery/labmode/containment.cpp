/*
 * containment.cpp - implementation. Pure POSIX; identical semantics on
 * bionic (device) and glibc (host dry-run rig). The wrapper layer adds
 * `timeout -s TERM <N>` ahead of the payload when timeout_wrapper is set;
 * the labd-side monitor enforces the same deadline independently so absence
 * of the wrapper never weakens containment (both layers journalled by the
 * caller via which wrapper was active).
 */
#include "containment.hpp"

#include <ctime>

#include <fcntl.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace lab {

long long MonotonicMs() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void ApplyRlimitsInChild(const ChildSpec& spec) {
    struct rlimit rl;
    rl.rlim_cur = (rlim_t)spec.rlimit_as_mb * 1024 * 1024;
    rl.rlim_max = rl.rlim_cur;
    setrlimit(RLIMIT_AS, &rl);
    rl.rlim_cur = (rlim_t)spec.rlimit_fsize_mb * 1024 * 1024;
    rl.rlim_max = rl.rlim_cur;
    setrlimit(RLIMIT_FSIZE, &rl);
#ifdef __ANDROID__
    rl.rlim_cur = 128;
    rl.rlim_max = 128;
#else
    rl.rlim_cur = RLIM_INFINITY;
    rl.rlim_max = RLIM_INFINITY;
#endif
    setrlimit(RLIMIT_NPROC, &rl);
    rl.rlim_cur = (rlim_t)spec.timeout_s;
    rl.rlim_max = (rlim_t)spec.timeout_s + 5;
    setrlimit(RLIMIT_CPU, &rl);
}

pid_t LabSpawnChild(const ChildSpec& spec, std::string& err) {
    if (spec.exe_path.empty() || spec.argv.empty()) {
        err = "empty child spec";
        return -1;
    }
    std::vector<std::string> final_argv;
    if (!spec.timeout_wrapper.empty()) {
        char dur[24];
        snprintf(dur, sizeof(dur), "%lld", spec.timeout_s);
        final_argv.push_back(spec.timeout_wrapper);
        final_argv.push_back("-s");
        final_argv.push_back("TERM");
        final_argv.push_back(dur);
    }
    for (size_t i = 0; i < spec.argv.size(); i++) final_argv.push_back(spec.argv[i]);

    pid_t pid = fork();
    if (pid < 0) {
        err = "fork failed";
        return -1;
    }
    if (pid == 0) {
        setsid();
        ApplyRlimitsInChild(spec);
        int ofd = open(spec.out_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (ofd >= 0) {
            dup2(ofd, 1);
            if (ofd > 2) close(ofd);
        }
        int efd = open(spec.err_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (efd >= 0) {
            dup2(efd, 2);
            if (efd > 2) close(efd);
        }
        if (!spec.cwd.empty()) {
            if (chdir(spec.cwd.c_str()) != 0) _exit(127); /* wrong cwd => never exec */
        }
        std::vector<char*> cargv;
        for (size_t i = 0; i < final_argv.size(); i++) cargv.push_back(const_cast<char*>(final_argv[i].c_str()));
        cargv.push_back(NULL);
        if (spec.env.empty()) {
            execv(final_argv[0].c_str(), &cargv[0]);
        } else {
            /* frag env_allowlist enforcement: only listed names cross into the
             * child; everything else is dropped even if present here. */
            std::vector<std::string> envpairs;
            for (size_t i = 0; i < spec.env.size(); i++) {
                const char* v = getenv(spec.env[i].c_str());
                if (v != NULL) envpairs.push_back(spec.env[i] + "=" + v);
            }
            std::vector<char*> cenv;
            for (size_t i = 0; i < envpairs.size(); i++) cenv.push_back(const_cast<char*>(envpairs[i].c_str()));
            cenv.push_back(NULL);
            execve(final_argv[0].c_str(), &cargv[0], &cenv[0]);
        }
        _exit(127);
    }
    return pid;
}

void LabMonitorTick(ChildHandle& h, long long now_ms, long long grace_ms) {
    if (h.reaped || h.pid <= 0) return;
    int status = 0;
    pid_t done = waitpid(h.pid, &status, WNOHANG);
    if (done == h.pid) {
        h.reaped = true;
        if (WIFEXITED(status)) h.exit_code = WEXITSTATUS(status);
        if (WIFSIGNALED(status)) h.term_sig = WTERMSIG(status);
        return;
    }
    if (done < 0) {
        h.reaped = true;
        h.term_sig = 0;
        h.exit_code = -1;
        return;
    }
    if (!h.term_sent && now_ms >= h.deadline_ms) {
        kill(h.pid, SIGTERM);
        h.term_sent = true;
        h.term_sent_ms = now_ms;
        h.timed_out_ladder = true;
        return;
    }
    if (h.term_sent && !h.kill_sent && now_ms >= h.term_sent_ms + grace_ms) {
        kill(h.pid, SIGKILL);
        h.kill_sent = true;
        h.timed_out_ladder = true;
    }
}

std::string ReadLogTail(const std::string& path, size_t max_bytes) {
    FILE* fp = fopen(path.c_str(), "rb");
    if (fp == NULL) return std::string();
    fseek(fp, 0, SEEK_END);
    long size = ftell(fp);
    if (size < 0) {
        fclose(fp);
        return std::string();
    }
    long start = size > (long)max_bytes ? size - (long)max_bytes : 0;
    fseek(fp, start, SEEK_SET);
    std::string out;
    static char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), fp)) > 0) out.append(buf, n);
    fclose(fp);
    if (out.size() > max_bytes) out = out.substr(out.size() - max_bytes);
    return out;
}

bool OomMarkersPresent(const std::string& combined_tail) {
    static const char* const markers[] = {
        "Cannot allocate memory",   /* glibc ENOMEM strerror */
        "std::bad_alloc",           /* C++ allocation failure */
        "Out of memory",            /* bionic ENOMEM strerror variant */
        "ENOMEM",                   /* explicit errno reporting */
    };
    for (size_t i = 0; i < sizeof(markers) / sizeof(markers[0]); i++) {
        if (combined_tail.find(markers[i]) != std::string::npos) return true;
    }
    return false;
}

Verdict ClassifyExit(const ChildHandle& h, const std::string& log_tail) {
    if (h.timed_out_ladder) return VERDICT_TIMEOUT_KILL;
    if (h.term_sig == SIGXCPU) return VERDICT_TIMEOUT_KILL;
    if (h.term_sig != 0) {
        if (OomMarkersPresent(log_tail)) return VERDICT_OOM_GUARD;
        return VERDICT_SIGNAL;
    }
    if (h.exit_code != 0) return VERDICT_EXITED_NONZERO;
    return VERDICT_OK;
}

}  // namespace lab
