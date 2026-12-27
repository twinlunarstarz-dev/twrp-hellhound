/*
 * labd.cpp - supervisor entry point. Owns argument parsing, pidfile flock
 * (single-instance guarantee), signal wiring (SIGTERM/SIGINT request
 * supervised stop; current item finishes first per stop semantics) and the
 * reconcile-on-start hook. All batch logic lives in runner.cpp; the host rig
 * drives this binary with --base/--sim-blocks/--sh/--timeout-bin overrides
 * so device and simulation share one code path.
 */
#include <cerrno>
#include <fcntl.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "journal.hpp"
#include "lab_common.hpp"
#include "labd.hpp"
#include "partition_map.hpp"

volatile sig_atomic_t g_lab_stop_flag = 0;

static void OnStopSignal(int) { g_lab_stop_flag = 1; }

namespace lab {

}  // namespace lab

int main(int argc, char** argv) {
    lab::Options opts;
    opts.base = TW_LAB_BASE_DIR;
    opts.sh_path = "/sbin/sh";
    opts.timeout_bin = "/sbin/timeout";
    opts.exit_after_batch = false;
    const char* layout_env = getenv("TW_LAB_LAYOUT_PATH");
    if (layout_env && *layout_env) opts.layout_path = layout_env;
#ifdef __ANDROID__
    if (opts.layout_path.empty()) opts.layout_path = "/sbin/PARTITION_LAYOUT.tsv";
#endif

    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--base" || a == "--sim-blocks" || a == "--sh" || a == "--timeout-bin" || a == "--layout") {
            if (i + 1 >= argc) {
                fprintf(stderr, "labd: %s requires a value\n", a.c_str());
                return 2;
            }
            std::string v = argv[++i];
            if (a == "--base") opts.base = v;
            else if (a == "--sim-blocks") opts.sim_blocks = v;
            else if (a == "--sh") opts.sh_path = v;
            else if (a == "--timeout-bin") opts.timeout_bin = v;
            else opts.layout_path = v;
        } else if (a == "--exit-after-batch") {
            opts.exit_after_batch = true;
        } else if (a == "--version") {
            printf("labd proto=%d default-base=%s\n", TW_LAB_PROTO_VERSION, TW_LAB_BASE_DIR);
            return 0;
        } else {
            fprintf(stderr, "labd: unknown argument %s\n", a.c_str());
            return 2;
        }
    }

    signal(SIGTERM, OnStopSignal);
    signal(SIGINT, OnStopSignal);
    signal(SIGHUP, SIG_IGN);

    lab::Paths early_paths;
    lab::BuildPaths(early_paths, opts.base);
    if (!lab::EnsureDirTree(early_paths.run)) {
        fprintf(stderr, "labd: run dir creation failed\n");
        return 1;
    }
    int pidfd = open(early_paths.pidfile.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (pidfd < 0) {
        fprintf(stderr, "labd: pidfile open failed\n");
        return 1;
    }
    if (flock(pidfd, LOCK_EX | LOCK_NB) != 0) {
        fprintf(stderr, "labd: another instance holds the pidfile lock\n");
        return 1;
    }
    if (ftruncate(pidfd, 0) != 0) { /* non-fatal: pid write only needs current offset */ }
    char pidbuf[32];
    int n = snprintf(pidbuf, sizeof(pidbuf), "%d\n", (int)getpid());
    if (write(pidfd, pidbuf, (size_t)n) != n) {
        fprintf(stderr, "labd: pidfile write failed\n");
        return 1;
    }
    fsync(pidfd);

    lab::LabdContext ctx;
    ctx.opts = opts;
    lab::BuildPaths(ctx.paths, opts.base);
    std::string err;
    if (!lab::MakeDirsForContext(ctx, err)) {
        fprintf(stderr, "labd: %s\n", err.c_str());
        return 1;
    }
    if (!ctx.journal.Open(ctx.paths.base, err)) {
        fprintf(stderr, "labd: journal open failed: %s\n", err.c_str());
        return 1;
    }
    if (!lab::StateLoad(ctx.paths.state_path, ctx.state, err)) {
        ctx.state = lab::LabState();
        ctx.state.phase = "idle";
    }
    ctx.state.pid = getpid();
    lab::PartitionMap layout;
    std::vector<std::string> sim;
    if (!opts.sim_blocks.empty()) sim.push_back(opts.sim_blocks);
    if (!opts.layout_path.empty()) {
        if (!lab::LoadPartitionMap(opts.layout_path, layout, err)) {
            fprintf(stderr, "labd: layout load failed: %s\n", err.c_str());
            ctx.journal.Close();
            return 1;
        }
    }
    if (!lab::CrosscheckPartitionLayout(layout, sim, err)) {
        fprintf(stderr, "labd: partition census failed: %s\n", err.c_str());
        ctx.journal.Close();
        return 1;
    }
    if (!lab::ReconcileOnStart(ctx, err)) {
        fprintf(stderr, "labd: reconcile failed: %s\n", err.c_str());
        ctx.journal.Close();
        return 1;
    }
    lab::StateSave(ctx.paths.state_path, ctx.state, err);

    int rc = lab::MainLoop(ctx);
    ctx.journal.Close();
    close(pidfd);
    return rc;
}