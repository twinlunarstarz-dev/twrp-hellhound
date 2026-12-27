#ifndef LAB_MODE_PARTITION_MAP_HPP
#define LAB_MODE_PARTITION_MAP_HPP
#include <string>
#include <vector>
namespace lab {
enum class PartitionTier { R, S, P };
struct PartitionInfo {
    std::string name;
    std::string key;
    std::string token;
    std::string node;
    int number;
    long long offset;
    long long length;
    PartitionTier tier;
    bool writable;
    std::string slot_pair;
};
struct Census {
    std::string path;
    long long offset;
    long long length;
    Census() : offset(-1), length(-1) {}
};
PartitionInfo MakePartition(const std::string& name, const std::string& key, int number, long long offset, long long length, PartitionTier tier);
const std::vector<PartitionInfo>& BuiltinPartitions();
const std::vector<PartitionInfo>& ActivePartitions();
void ResetActivePartitionMap();
const PartitionInfo* FindPartition(const std::string& name_or_key);
bool IsCanonicalTargetKey(const std::string& key);
bool IsHardwareBootTarget(const PartitionInfo* info);
PartitionTier TargetTier(const PartitionInfo* info);
PartitionTier TargetTier(const char* name_or_key);
std::string PartitionTierName(PartitionTier tier);
std::string PartitionToken(const PartitionInfo& info);
std::string HardwareBootToken(const PartitionInfo& info);
bool AbsoluteDenyName(const std::string& name);
class PartitionMap {
public:
    PartitionMap();
    bool LoadTsv(const std::string& path, std::string& err);
    const PartitionInfo* Find(const std::string& name_or_key) const;
    const std::vector<PartitionInfo>& Partitions() const;
    bool loaded() const;
private:
    std::vector<PartitionInfo> partitions_;
    bool loaded_;
};
bool LoadPartitionMap(const std::string& path, PartitionMap& out, std::string& err);
bool ResolvePartitionGeometry(const std::string& layout_path, const std::string& key, PartitionInfo& out, PartitionMap& layout, std::string& err);
bool CensusBlockNode(const PartitionInfo& info, Census& out, std::string& err);
bool CrosscheckPartitionLayout(const PartitionMap& layout, const std::vector<std::string>& sim_blocks, std::string& err);
bool SetHardwareBootForceRo(const PartitionInfo& info, bool force_ro, const std::string& sysfs_root, std::string& err);
}
#endif
