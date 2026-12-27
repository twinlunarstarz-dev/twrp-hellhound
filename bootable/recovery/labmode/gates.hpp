#ifndef LAB_MODE_GATES_HPP
#define LAB_MODE_GATES_HPP
#include <string>
#include <vector>
#include "lab_common.hpp"
#include "manifest.hpp"
#include "partition_map.hpp"
namespace lab {
struct TargetDef {
    std::string name;
    std::string required_token;
    bool needs_destructive_pair;
    PartitionTier tier;
    const PartitionInfo* info;
    TargetDef();
};
const TargetDef* FindTargetDef(const char* name, std::string& err);
const TargetDef* FindTargetDef(const std::string& name);
bool TargetInV1Allowlist(const std::string& target_name);
bool AbsoluteDenyPartition(const std::string& target_name);
bool LabRequiredTokens(const PartitionInfo* info, std::vector<std::string>& tokens, std::string& reason);
bool CheckImgTokenGates(const LabItem& item, const std::vector<std::string>& supplied, std::string& err);
bool ValidateImgCeremony(const LabItem& item, std::string& err);
bool ValidateSlotPairBatch(const std::vector<LabItem>& items, std::string& err);
bool IsLowerHex64(const std::string& value);
bool TwoStrikeTrip(const std::vector<std::string>& history, const std::string& mnemonic);
}
#endif
