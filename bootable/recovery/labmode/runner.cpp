/*
 * runner.cpp - batch pipeline, command-drop protocol, reconcile-on-startup
 * and the supervisor main loop (spec sections 2.1, 2.3, 2.4, 5.2; card
 * t_c3f8b82a). Every state transition is journaled BEFORE its side effect
 * and persisted atomically to state.json after every item (section 6.1).
 * Batch IDs are content-addressed digests in v1, so ledger dedupe makes a
 * replayed RUN a no-op instead of a re-flash. STOP never preempts the item
 * in flight (supervised-stop contract); ABORT collapses deadlines through
 * the command-sweep path consumed inside item execution.
 */
#include "labd.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "gates.hpp"
#include "img_flash.hpp"
#include "item_exec.hpp"
#include "journal.hpp"
#include "json_mini.hpp"
#include "manifest.hpp"

extern volatile sig_atomic_t g_lab_stop_flag;

namespace lab {

static const size_t kLedgerCap = 32;

/* --- command-drop protocol (section 2.1) ---------------------------------- */

bool SweepCmdFiles(LabdContext& ctx, std::string& note_out) {
    std::string note;
    bool saw_stop = false;

    std::vector<std::string> files;
    DIR* d = opendir(ctx.paths.cmds.c_str());
    if (d != NULL) {
        struct dirent* ent;
        while ((ent = readdir(d)) != NULL) {
            std::string nm(ent->d_name);
            if (nm.size() > 4 && nm.compare(nm.size() - 4, 4, ".cmd") == 0) {
                files.push_back(nm);
            }
        }
        closedir(d);
    }
    std::sort(files.begin(), files.end());

    static unsigned int tmp_serial = 0;
    for (size_t i = 0; i < files.size(); i++) {
        std::string src = ctx.paths.cmds + "/" + files[i];
        char tmpname[640];
        snprintf(tmpname, sizeof(tmpname), "%s.consumed-%u", src.c_str(), ++tmp_serial);
        std::string tmp = tmpname;
        /* Atomic consume: rename wins even if the host rewrote concurrently. */
        if (rename(src.c_str(), tmp.c_str()) != 0) continue;

        std::string body;
        FILE* fp = fopen(tmp.c_str(), "r");
        if (fp != NULL) {
            char linebuf[256];
            if (fgets(linebuf, sizeof(linebuf), fp) != NULL) body = linebuf;
            fclose(fp);
        }
        /* trim trailing whitespace/newline */
        while (!body.empty() &&
               (body[body.size() - 1] == '\n' || body[body.size() - 1] == '\r' ||
                body[body.size() - 1] == ' ' || body[body.size() - 1] == '\t')) {
            body.erase(body.size() - 1);
        }
        size_t sp = body.find(' ');
        std::string verb = (sp == std::string::npos) ? body : body.substr(0, sp);
        std::string arg = (sp == std::string::npos) ? "" : body.substr(sp + 1);

        if (verb == "RUN") {
            bool ok_id = !arg.empty() && arg.size() <= 48;
            if (ok_id) {
                for (size_t c = 0; c < arg.size() && ok_id; c++) {
                    char ch = arg[c];
                    bool good = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                                (ch >= '0' && ch <= '9') || ch == '.' || ch == '_' ||
                                ch == '-';
                    if (!good || (c == 0 && ch == '.')) ok_id = false;
                }
            }
            if (!ok_id) {
                note += "RUN rejected bad-id ";
            } else {
                bool dup = false;
                for (size_t l = 0; l < ctx.state.executed_ledger.size(); l++) {
                    if (ctx.state.executed_ledger[l].compare(0, arg.size(), arg) == 0 &&
                        ctx.state.executed_ledger[l].size() > arg.size() &&
                        ctx.state.executed_ledger[l][arg.size()] == ':') {
                        dup = true;
                        break;
                    }
                }
                if (!dup) {
                    for (size_t p = 0; p < ctx.pending.size(); p++) {
                        if (ctx.pending[p] == arg) { dup = true; break; }
                    }
                }
                if (dup) {
                    note += "RUN duplicate ignored ";
                } else {
                    ctx.pending.push_back(arg);
                    note += "RUN accepted ";
                }
            }
            note += arg + "\n";
        } else if (verb == "ABORT") {
            ctx.abort_requested = 1;
            note += "ABORT latched\n";
        } else if (verb == "STOP") {
            ctx.stop_after_item = 1;
            saw_stop = true;
            note += "STOP requested (current item finishes first)\n";
        } else if (verb == "PING") {
            note += "PING ack\n";
        } else {
            note += "ignored unknown verb\n";
        }
        unlink(tmp.c_str());
    }
    note_out = note;
    return saw_stop;
}

/* --- helpers ---------------------------------------------------------------- */

static bool LedgerHasBatch(const LabState& st, const std::string& batch_id) {
    std::string prefix = batch_id + ":";
    for (size_t i = 0; i < st.executed_ledger.size(); i++) {
        if (st.executed_ledger[i].compare(0, prefix.size(), prefix) == 0) return true;
    }
    return false;
}

static void LedgerAppend(LabState& st, const std::string& entry) {
    st.executed_ledger.push_back(entry);
    while (st.executed_ledger.size() > kLedgerCap) {
        st.executed_ledger.erase(st.executed_ledger.begin());
    }
}

/* abort_on rule evaluation: verdict mnemonics match directly; two_strike
 * consults the per-batch mnemonic history (section 2.3 / gates TwoStrikeTrip). */
static bool AbortRuleHit(const std::vector<std::string>& rules,
                         const std::string& mnemonic,
                         const std::vector<std::string>& history) {
    if (mnemonic == "ok") return false;
    for (size_t i = 0; i < rules.size(); i++) {
        if (rules[i] == "two_strike") {
            if (TwoStrikeTrip(history, mnemonic)) return true;
        } else if (rules[i] == mnemonic) {
            return true;
        }
    }
    return false;
}

/* --- batch pipeline ---------------------------------------------------------- */

bool RunBatch(LabdContext& ctx, const std::string& batch_id,
              std::string& final_verdict_out) {
    Journal& j = ctx.journal;
    LabState& st = ctx.state;
    std::string err;

    /* Replay guard: content-addressed IDs make duplicates harmless no-ops. */
    if (LedgerHasBatch(st, batch_id)) {
        std::string jerr;
        j.Record(batch_id, "outcome", "ok", "duplicate RUN ignored (ledger hit)",
                 std::vector<std::string>(), "", jerr);
        final_verdict_out = VerdictMnemonic(VERDICT_OK);
        return true;
    }

    std::string manifest_path = ctx.paths.inbox + "/" + batch_id + ".json";
    LabBatch man;
    if (!ParseManifestFile(manifest_path, man, err) || !ValidateSlotPairBatch(man.items, err)) {
        st.phase = "failing";
        st.batch_id = batch_id;
        st.verdict = VerdictMnemonic(VERDICT_VALIDATION_FAIL);
        StateSave(ctx.paths.state_path, st, err);
        std::string jerr;
        j.Record(batch_id, "intent", VerdictMnemonic(VERDICT_VALIDATION_FAIL),
                 "manifest rejected: " + err, std::vector<std::string>(), "", jerr);
        final_verdict_out = VerdictMnemonic(VERDICT_VALIDATION_FAIL);
        return false;
    }

    st.batch_id = batch_id;
    st.item_seq = 0;
    st.phase = "running";
    st.restart_count = 0;
    StateSave(ctx.paths.state_path, st, err);

    {
        char extra[160];
        snprintf(extra, sizeof(extra), "\"n_items\":%d", (int)man.items.size());
        std::string jerr;
        j.Record(batch_id, "intent", "ok",
                 "batch accepted budget_s=" + std::to_string(man.max_runtime_s),
                 std::vector<std::string>(), extra, jerr);
    }

    std::stable_sort(man.items.begin(), man.items.end(),
                     [](const LabItem& a, const LabItem& b) { return a.seq < b.seq; });

    long long deadline_ms = MonotonicMs() + (long long)man.max_runtime_s * 1000;
    std::vector<std::string> history;
    Verdict final_verdict = VERDICT_OK;
    std::string final_detail = "all items completed";
    bool aborted = false;

    for (size_t idx = 0; idx < man.items.size(); idx++) {
        std::string cmdnote;
        SweepCmdFiles(ctx, cmdnote);
        if (g_lab_stop_flag || ctx.stop_after_item) {
            final_verdict = VERDICT_ABORTED;
            final_detail = "stop requested before item " + std::to_string(idx);
            aborted = true;
            break;
        }
        if (ctx.abort_requested) {
            final_verdict = VERDICT_ABORTED;
            final_detail = "abort latched before item " + std::to_string(idx);
            aborted = true;
            break;
        }
        if (MonotonicMs() > deadline_ms) {
            final_verdict = VERDICT_TIMEOUT_KILL;
            final_detail = "batch budget exhausted at item " + std::to_string(idx);
            aborted = true;
            break;
        }

        const LabItem& item = man.items[idx];
        Verdict v = VERDICT_HARNESS_ERROR;
        std::string detail = "no executor result";
        std::string staged_to_clean;
        bool do_cleanup = false;

        if (item.cls == ITEM_CLASS_IMG) {
            ImgItemResult ir;
            FlashImgItem(ctx, batch_id, item.seq, item, ir);
            v = ir.verdict;
            detail = ir.detail;
            if (v == VERDICT_OK) {
                do_cleanup = true;
                staged_to_clean = ir.staged_path;
                if (item.activate != ACTIVATE_HOLD) {
                    st.activate_pending = ActivatePolicyName(item.activate);
                }
            }
        } else {
            ProcessItemResult pr;
            ExecuteProcessItem(ctx, batch_id, item.seq, item, pr);
            v = pr.verdict;
            detail = pr.detail;
            if (!pr.expect_matched) {
                detail += " | expectation mismatch";
            }
        }

        std::string mnem = VerdictMnemonic(v);
        st.item_seq = item.seq;
        st.item_cls = ItemClassName(item.cls);
        st.verdict = mnem;
        st.phase = "running";
        StateSave(ctx.paths.state_path, st, err);

        std::string escaped_class;
        std::string escaped_ref;
        JsonEscapeString(ItemClassName(item.cls), escaped_class);
        JsonEscapeString(item.ref, escaped_ref);
        std::string extra = "\"seq\":" + std::to_string((long long)item.seq) +
                            ",\"class\":\"" + escaped_class +
                            "\",\"target\":\"" + escaped_ref + "\"";
        std::string jerr;
        j.Record(batch_id, "item_outcome", mnem, detail, std::vector<std::string>(),
                 extra, jerr);

        if (do_cleanup && !staged_to_clean.empty()) {
            unlink(staged_to_clean.c_str());
        }

        history.push_back(mnem);
        if (v != VERDICT_OK) {
            final_verdict = v;
            final_detail = "first failing item seq=" + std::to_string(item.seq) + ": " +
                           detail;
            aborted = true;
            break;
        }
        if (AbortRuleHit(man.abort_on, mnem, history)) {
            final_verdict = v;
            final_detail = "abort_on rule matched at seq=" + std::to_string(item.seq);
            aborted = true;
            break;
        }
    }

    /* Crash-consistency: a completed batch never leaves an active swap. */
    st.active_swap.valid = false;
    if (aborted) {
        st.phase = "stopped";
    } else {
        st.phase = "idle";
    }
    LedgerAppend(st, batch_id + ":" + VerdictMnemonic(final_verdict));
    StateSave(ctx.paths.state_path, st, err);

    std::string jerr;
    j.Record(batch_id, "outcome", VerdictMnemonic(final_verdict), final_detail,
             std::vector<std::string>(), "", jerr);
    final_verdict_out = VerdictMnemonic(final_verdict);
    return final_verdict == VERDICT_OK;
}

/* --- reconcile on startup (section 5.2 restart semantics) ------------------- */

bool ReconcileOnStart(LabdContext& ctx, std::string& err) {
    ActiveSwapInfo& sw = ctx.state.active_swap;
    if (!sw.valid) return true;


    ctx.journal.Record("(reconcile)", "reconcile_intent", "ok",
                       "active swap found: target=" + sw.target +
                           " backup=" + sw.backup_path,
                       std::vector<std::string>(), "", err);

    std::string node;
    if (!ResolveImgTarget(ctx, sw.target, node, err)) {
        ctx.state.phase = "failing";
        StateSave(ctx.paths.state_path, ctx.state, err);
        ctx.journal.Record("(reconcile)", "reconcile_result", "harness_error",
                           "target unresolvable: " + err, std::vector<std::string>(),
                           "", err);
        return false;
    }
    DevBlockTarget target(node);
    Verdict rv;
    if (!GuardedRestore(&target, sw.backup_path, (unsigned long long)sw.extent_len,
                        &ctx.journal, "(reconcile)", ctx.state.active_swap.backup_sha, err, rv)) {
        ctx.state.phase = "failing";
        StateSave(ctx.paths.state_path, ctx.state, err);
        ctx.journal.Record("(reconcile)", "reconcile_result",
                           VerdictMnemonic(rv), "restore failed: " + err,
                           std::vector<std::string>(), "", err);
        return false;
    }
    sw.valid = false;
    ctx.state.phase = "idle";
    StateSave(ctx.paths.state_path, ctx.state, err);
    ctx.journal.Record("(reconcile)", "reconcile_result", "ok",
                       "interrupted flash rolled back from backup",
                       std::vector<std::string>(), "", err);
    return true;
}

/* --- main loop ---------------------------------------------------------------- */

int MainLoop(LabdContext& ctx) {
    std::string err;
    long long last_heartbeat_ms = 0;
    while (!g_lab_stop_flag) {
        if (!ctx.pending.empty()) {
            std::string batch = ctx.pending.front();
            ctx.pending.erase(ctx.pending.begin());
            std::string bverdict;
            RunBatch(ctx, batch, bverdict);
            if (ctx.stop_after_item) break;
            continue;
        }
        /* Idle tick: heartbeat stamp, housekeeping, command sweep. */
        long long now = MonotonicMs();
        if (now - last_heartbeat_ms >= TW_LAB_HEARTBEAT_S * 1000LL) {
            ctx.state.pid = getpid();
            ctx.state.heartbeat_utc = UtcNowString();
            StateSave(ctx.paths.state_path, ctx.state, err);
            last_heartbeat_ms = now;
        }
        std::string note;
        bool saw_stop = SweepCmdFiles(ctx, note);
        QuotaCheckAndEvict(ctx, 0, err); /* zero-demand maintenance pass */
        if (saw_stop) break;
        usleep(250 * 1000);
    }
    ctx.state.phase = "stopped";
    StateSave(ctx.paths.state_path, ctx.state, err);
    return 0;
}

}  // namespace lab