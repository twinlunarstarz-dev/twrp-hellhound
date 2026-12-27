/*
 * labd.hpp - supervisor context, options and path layout for the LAB-MODE v1
 * labd daemon (card t_c3f8b82a, spec sections 2-6). Pure POSIX/C++11 so the
 * host dry-run rig compiles and exercises the identical supervisor code with
 * injected paths (--base), simulated block targets (--sim-blocks) and
 * interpreter/wrapper overrides (--sh, --timeout-bin). No TWRP dependencies.
 */
#ifndef _LAB_MODE_LABD_HPP
#define _LAB_MODE_LABD_HPP

#include <string>
#include <vector>

#include "journal.hpp"

namespace lab {

struct Paths {
    std::string base;
    std::string inbox;
    std::string run;
    std::string cmds;
    std::string commit;
    std::string logs;
    std::string stage;
    std::string backup;
    std::string journal_path;
    std::string state_path;
    std::string pidfile;
    std::string active_swap_path;
};

struct Options {
    std::string base;            /* default TW_LAB_BASE_DIR */
    std::string sim_blocks;      /* "" = real /dev/block nodes; else dir with pN.img files */
    std::string sh_path;         /* default /sbin/sh */
    std::string timeout_bin;     /* default /sbin/timeout */
    std::string layout_path;     /* authoritative partition TSV; empty uses built-in map */
    bool exit_after_batch;       /* rig convenience: exit when queue drains */
};

struct LabdContext {
    Paths paths;
    Options opts;
    Journal journal;
    LabState state;
    std::vector<std::string> pending;   /* batch ids queued via RUN, FIFO */
    bool abort_requested;
    bool stop_requested;
    bool stop_after_item;
    long long last_heartbeat_ms;
    std::string session_id;             /* one id per labd run; scopes boot-path rollback banking */
    typedef void (*StateCallback)(const LabState& state, void* opaque);
    StateCallback state_callback;
    void* state_callback_opaque;
    LabdContext() : abort_requested(false), stop_requested(false),
                    stop_after_item(false), last_heartbeat_ms(0),
                    state_callback(NULL), state_callback_opaque(NULL) {}
};

inline void NotifyState(const LabdContext& ctx) {
    if (ctx.state_callback != NULL)
        ctx.state_callback(ctx.state, ctx.state_callback_opaque);
}

/* Returns the running labd session id, minting one on first use. Boot-path
 * rollback banking only honours prior_hash journal records stamped with the
 * current session id (card E1 banked-rollback rule). */
std::string SessionId(LabdContext& ctx);

void BuildPaths(Paths& p, const std::string& base);
bool EnsureDirTree(const std::string& dir);
bool MakeDirsForContext(LabdContext& ctx, std::string& err);

/* Maps a manifest-declared on-device path onto the running root (identity on
 * device; prefix substitution for host simulations). Enforces that the result
 * stays inside the lab base (containment rule). */
bool MapLabPath(const LabdContext& ctx, const std::string& declared, std::string& mapped, std::string& err);
bool MapBatchBlob(const LabdContext& ctx, const std::string& batch_id, const std::string& ref, std::string& mapped, std::string& err);

/* Command drop-file protocol: .cmd-suffixed files under run/cmds carry one line
 * "VERB arg..." processed atomically (rename-then-process). Verbs: RUN,
 * ABORT, STOP, PING. Returns true when a shutdown-worthy STOP was seen. */
bool SweepCmdFiles(LabdContext& ctx, std::string& note_out);

/* Full batch pipeline for one manifest; synchronous with internal ticks for
 * child monitoring and cmd sweeping. Fills state/journal per spec section 5. */
bool RunBatch(LabdContext& ctx, const std::string& batch_id, std::string& final_verdict_out);

bool ReconcileOnStart(LabdContext& ctx, std::string& err);
int MainLoop(LabdContext&);

}  // namespace lab

#endif  // _LAB_MODE_LABD_HPP