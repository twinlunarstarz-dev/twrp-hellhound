/*
 * quotas.hpp - soft-cap quota planning (spec section 6.1). Pure math over
 * aggregated byte totals: eviction order is stage -> logs -> inbox oldest-first;
 * journal-before-commit records and rollback backups are never evicted by the
 * planner (backup retention is governed by generation count instead). When
 * demand cannot fit after full eviction of evictable areas the plan fails and
 * the supervisor refuses staging (fail-closed).
 */
#ifndef _LAB_MODE_QUOTAS_HPP
#define _LAB_MODE_QUOTAS_HPP

#include <string>
#include <vector>

#include "../variables.h"

namespace lab {

struct UsageMap {
    long long stage_bytes;
    long long logs_bytes;
    long long inbox_bytes;
    long long journal_bytes;
    long long backups_bytes;
};

long long UsageTotal(const UsageMap& u);

struct EvictionPlanStep {
    std::string area;       /* "stage" | "logs" | "inbox" */
    long long bytes_to_free;
};

/* Fills plan with ordered eviction steps so that total+demand <= cap.
 * Returns false when even emptying all evictable areas is insufficient
 * (caller must refuse rather than touch protected areas). */
bool PlanEviction(const UsageMap& usage, long long demand_bytes, long long soft_cap,
                  std::vector<EvictionPlanStep>& plan);

bool JournalRotateNeeded(long long journal_bytes, long long cap_bytes);

}  // namespace lab

#endif  // _LAB_MODE_QUOTAS_HPP
