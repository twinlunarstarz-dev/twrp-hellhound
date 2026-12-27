/*
 * quotas.cpp - eviction planning implementation. Ordering constants come from
 * spec section 6.1 verbatim; this file performs no filesystem operations.
 */
#include "quotas.hpp"

namespace lab {

long long UsageTotal(const UsageMap& u) {
    return u.stage_bytes + u.logs_bytes + u.inbox_bytes + u.journal_bytes + u.backups_bytes;
}

bool PlanEviction(const UsageMap& usage, long long demand_bytes, long long soft_cap,
                  std::vector<EvictionPlanStep>& plan) {
    plan.clear();
    long long total = UsageTotal(usage);
    if (total + demand_bytes <= soft_cap) return true;
    long long need = total + demand_bytes - soft_cap;

    struct AreaPair { const char* name; long long bytes; };
    /* Eviction order fixed by spec 6.1: stage -> logs -> inbox. Journal and
     * backups are protected from eviction here. */
    AreaPair areas[3] = {
        {"stage", usage.stage_bytes},
        {"logs", usage.logs_bytes},
        {"inbox", usage.inbox_bytes},
    };
    for (int a = 0; a < 3 && need > 0; a++) {
        long long avail = areas[a].bytes;
        if (avail <= 0) continue;
        long long take = (avail < need) ? avail : need;
        EvictionPlanStep step;
        step.area = areas[a].name;
        step.bytes_to_free = take;
        plan.push_back(step);
        need -= take;
    }
    if (need > 0) return false;
    return true;
}

bool JournalRotateNeeded(long long journal_bytes, long long cap_bytes) {
    return journal_bytes > cap_bytes;
}

}  // namespace lab
