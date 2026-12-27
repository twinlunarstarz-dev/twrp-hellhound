#include "partition_map.hpp"
#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <linux/fs.h>
#include <set>
#include <sstream>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>
namespace lab {
namespace {
std::vector<std::string> Split(const std::string& s, char delim) {
    std::vector<std::string> out;
    std::string part;
    std::stringstream ss(s);
    while (std::getline(ss, part, delim)) out.push_back(part);
    if (!s.empty() && s[s.size() - 1] == delim) out.push_back("");
    return out;
}
std::string Trim(const std::string& s) {
    size_t a = 0;
    size_t b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}
bool ParseInt(const std::string& s, long long& value) {
    if (s.empty()) return false;
    char* end = NULL;
    errno = 0;
    long long v = std::strtoll(s.c_str(), &end, 10);
    if (errno != 0 || end == s.c_str() || *end != '\0' || v < 0) return false;
    value = v;
    return true;
}
std::string Upper(std::string s) {
    for (size_t i = 0; i < s.size(); ++i) if (s[i] >= 'a' && s[i] <= 'z') s[i] = static_cast<char>(s[i] - 'a' + 'A');
    return s;
}
std::string DefaultNode(const std::string& key) {
    if (key == "pboot0") return "/dev/block/mmcblk0boot0";
    if (key == "pboot1") return "/dev/block/mmcblk0boot1";
    if (key.size() > 1 && key[0] == 'p') return "/dev/block/mmcblk0p" + key.substr(1);
    return "/dev/block/" + key;
}
bool ReadNumber(const std::string& path, long long& value) {
    std::ifstream in(path.c_str());
    std::string s;
    if (!in || !(in >> s)) return false;
    return ParseInt(Trim(s), value);
}
bool WriteText(const std::string& path, const std::string& text) {
    std::ofstream out(path.c_str(), std::ios::trunc);
    if (!out) return false;
    out << text;
    out.flush();
    return out.good();
}
std::string SysfsFor(const PartitionInfo& info) {
    if (info.key == "pboot0") return "/sys/block/mmcblk0boot0";
    if (info.key == "pboot1") return "/sys/block/mmcblk0boot1";
    if (info.number > 0) return "/sys/block/mmcblk0/mmcblk0p" + std::to_string(info.number);
    return "";
}
}
PartitionInfo MakePartition(const std::string& name, const std::string& key, int number, long long offset, long long length, PartitionTier tier) {
    PartitionInfo info;
    info.name = name;
    info.key = key;
    info.token = key;
    info.node = DefaultNode(key);
    info.number = number;
    info.offset = offset;
    info.length = length;
    info.tier = tier;
    info.writable = true;
    return info;
}
const std::vector<PartitionInfo>& BuiltinPartitions() {
    static std::vector<PartitionInfo> v;
    if (!v.empty()) return v;
    v.push_back(MakePartition("proinfo", "p1", 1, 524288, 3145728, PartitionTier::S));
    v.push_back(MakePartition("nvram", "p2", 2, 3670016, 5242880, PartitionTier::S));
    v.push_back(MakePartition("protect1", "p3", 3, 8912896, 10485760, PartitionTier::S));
    v.push_back(MakePartition("protect2", "p4", 4, 19398656, 10485760, PartitionTier::S));
    v.push_back(MakePartition("lcm_info", "p5", 5, 29884416, 524288, PartitionTier::R));
    v.push_back(MakePartition("lk", "p6", 6, 30408704, 2097152, PartitionTier::S));
    v.push_back(MakePartition("para", "p7", 7, 32505856, 524288, PartitionTier::R));
    v.push_back(MakePartition("boot", "p8", 8, 33030144, 16777216, PartitionTier::S));
    PartitionInfo recovery = MakePartition("recovery", "p9", 9, 49807360, 16777216, PartitionTier::S);
    v.push_back(recovery);
    v.push_back(MakePartition("logo", "p10", 10, 66584576, 8388608, PartitionTier::S));
    v.push_back(MakePartition("expdb", "p11", 11, 74973184, 10485760, PartitionTier::R));
    v.push_back(MakePartition("seccfg", "p12", 12, 85458944, 524288, PartitionTier::S));
    v.push_back(MakePartition("oemkeystore", "p13", 13, 85983232, 2097152, PartitionTier::S));
    v.push_back(MakePartition("secro", "p14", 14, 88080384, 6291456, PartitionTier::S));
    v.push_back(MakePartition("keystore", "p15", 15, 94371840, 8388608, PartitionTier::S));
    v.push_back(MakePartition("tee1", "p16", 16, 102760448, 5242880, PartitionTier::S));
    v.push_back(MakePartition("tee2", "p17", 17, 108003328, 5242880, PartitionTier::S));
    v.push_back(MakePartition("frp", "p18", 18, 113246208, 1048576, PartitionTier::R));
    v.push_back(MakePartition("nvdata", "p19", 19, 114294784, 33554432, PartitionTier::R));
    v.push_back(MakePartition("metadata", "p20", 20, 147849216, 36700160, PartitionTier::R));
    v.push_back(MakePartition("system", "p21", 21, 184549376, 3758096384LL, PartitionTier::S));
    v.push_back(MakePartition("cache", "p22", 22, 3942645760LL, 419430400, PartitionTier::R));
    v.push_back(MakePartition("userdata", "p23", 23, 4362076160LL, 11254890496LL, PartitionTier::R));
    v.push_back(MakePartition("flashinfo", "p24", 24, 15616966656LL, 16777216, PartitionTier::R));
    PartitionInfo boot0 = MakePartition("boot0", "pboot0", 0, 0, 4194304, PartitionTier::P);
    boot0.slot_pair = "pboot1";
    PartitionInfo boot1 = MakePartition("boot1", "pboot1", 0, 0, 4194304, PartitionTier::P);
    boot1.slot_pair = "pboot0";
    v.push_back(boot0);
    v.push_back(boot1);
    return v;
}
namespace {
std::vector<PartitionInfo> g_active_partitions;
bool g_active_loaded = false;
}
const std::vector<PartitionInfo>& ActivePartitions() {
    static const std::vector<PartitionInfo> builtin = BuiltinPartitions();
    return g_active_loaded ? g_active_partitions : builtin;
}
void ResetActivePartitionMap() {
    g_active_partitions.clear();
    g_active_loaded = false;
}
const PartitionInfo* FindPartition(const std::string& name_or_key) {
    const std::vector<PartitionInfo>& v = ActivePartitions();
    for (size_t i = 0; i < v.size(); ++i) {
        if (v[i].key == name_or_key || v[i].token == name_or_key) return &v[i];
    }
    for (size_t i = 0; i < v.size(); ++i) if (v[i].name == name_or_key) return &v[i];
    if (name_or_key == "boot0" || name_or_key == "boot1") {
        const std::string key = name_or_key == "boot0" ? "pboot0" : "pboot1";
        for (size_t i = 0; i < v.size(); ++i) if (v[i].key == key) return &v[i];
    }
    return NULL;
}
bool IsCanonicalTargetKey(const std::string& key) {
    const PartitionInfo* info = FindPartition(key);
    return info != NULL && info->key == key && info->token == key && info->writable;
}
bool IsHardwareBootTarget(const PartitionInfo* info) {
    return info != NULL && (info->key == "pboot0" || info->key == "pboot1");
}
PartitionTier TargetTier(const char* name_or_key) {
    const PartitionInfo* info = FindPartition(name_or_key == NULL ? "" : name_or_key);
    return info == NULL ? PartitionTier::R : TargetTier(info);
}

PartitionTier TargetTier(const PartitionInfo* info) {
    return info == NULL ? PartitionTier::R : info->tier;
}
std::string PartitionTierName(PartitionTier tier) {
    if (tier == PartitionTier::P) return "P";
    if (tier == PartitionTier::S) return "S";
    return "R";
}
std::string PartitionToken(const PartitionInfo& info) {
    if (info.name == "userdata") return "CONFIRM-FLASH-DATA";
    return "CONFIRM-FLASH-" + Upper(info.name);
}
std::string HardwareBootToken(const PartitionInfo& info) {
    if (!IsHardwareBootTarget(&info)) return "";
    return "CONFIRM-HWBOOT-PARTITIONS";
}
bool AbsoluteDenyName(const std::string& name) {
    static const char* denied[] = {"rpmb", "gpt", "preloader", "mmcblk0", "mmcblk0rpmb"};
    for (size_t i = 0; i < sizeof(denied) / sizeof(denied[0]); ++i) if (name == denied[i]) return true;
    return false;
}
PartitionMap::PartitionMap() : loaded_(false) {
    partitions_ = BuiltinPartitions();
}
bool PartitionMap::LoadTsv(const std::string& path, std::string& err) {
    std::ifstream in(path.c_str());
    if (!in) { err = "cannot open partition layout: " + path; return false; }
    std::vector<PartitionInfo> loaded = BuiltinPartitions();
    std::set<std::string> seen;
    std::set<std::string> seen_names;
    std::string line;
    int line_no = 0;
    while (std::getline(in, line)) {
        ++line_no;
        line = Trim(line);
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> f = Split(line, '\t');
        if (f.size() < 5) { err = "invalid partition layout row " + std::to_string(line_no); return false; }
        std::string name = Trim(f[0]);
        const PartitionInfo* base = NULL;
        const std::vector<PartitionInfo>& builtin = BuiltinPartitions();
        for (size_t i = 0; i < builtin.size(); ++i) {
            if (builtin[i].name == name || builtin[i].key == name || builtin[i].token == name) {
                base = &builtin[i];
                break;
            }
        }
        if (base == NULL && (name == "boot0" || name == "boot1")) {
            const std::string key = name == "boot0" ? "pboot0" : "pboot1";
            for (size_t i = 0; i < builtin.size(); ++i) if (builtin[i].key == key) { base = &builtin[i]; break; }
        }
        if (base == NULL) { err = "unknown partition in layout: " + name; return false; }
        PartitionInfo info = *base;
        long long start = -1;
        long long size = -1;
        long long start_lba = -1;
        long long end_lba = -1;
        if (!ParseInt(Trim(f[1]), start_lba) || !ParseInt(Trim(f[2]), end_lba) ||
            !ParseInt(Trim(f[3]), start) || !ParseInt(Trim(f[4]), size) ||
            start_lba < 0 || end_lba < start_lba || start < 0 || size <= 0 ||
            start_lba > LLONG_MAX / 512 || end_lba - start_lba >= LLONG_MAX / 512 ||
            start != start_lba * 512 || size != (end_lba - start_lba + 1) * 512) {
            err = "invalid geometry in partition layout row " + std::to_string(line_no);
            return false;
        }
        info.offset = start;
        info.length = size;
        info.node = DefaultNode(info.key);
        seen_names.insert(info.name);
        if (!seen.insert(info.key).second) { err = "duplicate partition in layout: " + info.key; return false; }
        bool replaced = false;
        for (size_t i = 0; i < loaded.size(); ++i) {
            if (loaded[i].key == info.key) { loaded[i] = info; replaced = true; break; }
        }
        if (!replaced) loaded.push_back(info);
    }
    static const char* required[] = {
        "proinfo", "nvram", "protect1", "protect2", "lcm_info", "lk",
        "para", "boot", "recovery", "logo", "expdb", "seccfg",
        "oemkeystore", "secro", "keystore", "tee1", "tee2", "frp",
        "nvdata", "metadata", "system", "cache", "userdata", "flashinfo"
    };
    for (size_t i = 0; i < sizeof(required) / sizeof(required[0]); ++i) {
        if (!seen_names.count(required[i])) {
            err = "partition layout is missing required partition: " + std::string(required[i]);
            return false;
        }
    }
    partitions_.swap(loaded);
    loaded_ = true;
    return true;
}
const PartitionInfo* PartitionMap::Find(const std::string& name_or_key) const {
    std::string key = name_or_key;
    if (key == "boot0") key = "pboot0";
    if (key == "boot1") key = "pboot1";
    for (size_t i = 0; i < partitions_.size(); ++i) {
        if (partitions_[i].key == key || partitions_[i].name == name_or_key || partitions_[i].token == name_or_key) return &partitions_[i];
    }
    return NULL;
}
const std::vector<PartitionInfo>& PartitionMap::Partitions() const { return partitions_; }
bool PartitionMap::loaded() const { return loaded_; }
bool LoadPartitionMap(const std::string& path, PartitionMap& out, std::string& err) {
    ResetActivePartitionMap();
    if (!out.LoadTsv(path, err)) return false;
    g_active_partitions = out.Partitions();
    g_active_loaded = true;
    return true;
}
bool ResolvePartitionGeometry(const std::string& layout_path, const std::string& key, PartitionInfo& out, PartitionMap& layout, std::string& err) {
    ResetActivePartitionMap();
    if (!layout_path.empty()) {
        if (!layout.LoadTsv(layout_path, err)) return false;
        g_active_partitions = layout.Partitions();
        g_active_loaded = true;
    } else {
        ResetActivePartitionMap();
        layout = PartitionMap();
    }
    const PartitionInfo* info = layout.Find(key);
    if (info == NULL || info->key != info->token || !info->writable || AbsoluteDenyName(info->name)) {
        err = "unknown or non-writable partition target: " + key;
        return false;
    }
    out = *info;
    return true;
}
bool CensusBlockNode(const PartitionInfo& info, Census& out, std::string& err) {
    if (AbsoluteDenyName(info.name) || !info.writable) { err = "partition is not writable: " + info.name; return false; }
    std::vector<std::string> candidates;
    candidates.push_back(info.node);
    if (!IsHardwareBootTarget(&info) && info.number > 0) {
        candidates.push_back("/dev/block/mmcblk0p" + std::to_string(info.number));
    }
    if (IsHardwareBootTarget(&info)) {
        candidates.push_back(info.key == "pboot0" ? "/dev/block/mmcblk0boot0" : "/dev/block/mmcblk0boot1");
    }
    struct stat st;
    std::string selected;
    for (size_t i = 0; i < candidates.size(); ++i) {
        if (!candidates[i].empty() && lstat(candidates[i].c_str(), &st) == 0) { selected = candidates[i]; break; }
    }
    if (selected.empty()) { err = "block node not found for " + info.key; return false; }
    long long size = -1;
    if (S_ISBLK(st.st_mode)) {
        unsigned long long bytes = 0;
        int fd = open(selected.c_str(), O_RDONLY);
        if (fd < 0) { err = "cannot open block node for census: " + selected; return false; }
        int rc = ioctl(fd, BLKGETSIZE64, &bytes);
        int saved = errno;
        close(fd);
        if (rc != 0) { err = "BLKGETSIZE64 failed for " + selected + ": " + std::string(std::strerror(saved)); return false; }
        size = static_cast<long long>(bytes);
    } else {
        err = "target is not a direct block node: " + selected;
        return false;
    }
    long long start = -1;
    long long sysfs_size = -1;
    std::string sys = SysfsFor(info);
    if (!sys.empty()) {
        ReadNumber(sys + "/start", start);
        ReadNumber(sys + "/size", sysfs_size);
        if (sysfs_size > 0 && size > 0 && sysfs_size * 512 != size) {
            err = "sysfs size disagrees with block node for " + info.key;
            return false;
        }
    }
    out.path = selected;
    if (start >= 0) {
        if (start > (LLONG_MAX / 512)) { err = "partition offset overflow for " + info.key; return false; }
        out.offset = start * 512;
    } else {
        out.offset = -1;
    }
    out.length = size;
    return true;
}
bool CrosscheckPartitionLayout(const PartitionMap& layout, const std::vector<std::string>& sim_blocks, std::string& err) {
    const std::vector<PartitionInfo>& parts = layout.Partitions();
    for (size_t i = 0; i < parts.size(); ++i) {
        if (!parts[i].writable || AbsoluteDenyName(parts[i].name)) continue;
        if (!sim_blocks.empty()) {
            std::string selected;
            bool selected_valid = false;
            struct stat selected_st = {};
            for (size_t s = 0; s < sim_blocks.size(); ++s) {
                struct stat sim_st;
                if (stat(sim_blocks[s].c_str(), &sim_st) != 0) continue;
                std::vector<std::string> candidates;
                if (S_ISDIR(sim_st.st_mode)) {
                    candidates.push_back(sim_blocks[s] + "/" + parts[i].key + ".img");
                    candidates.push_back(sim_blocks[s] + "/p" + std::to_string(parts[i].number) + ".img");
                    candidates.push_back(sim_blocks[s] + "/" + parts[i].name + ".img");
                } else {
                    candidates.push_back(sim_blocks[s]);
                }
                for (size_t c = 0; c < candidates.size(); ++c) {
                    struct stat st;
                    if (stat(candidates[c].c_str(), &st) == 0 && S_ISREG(st.st_mode)) {
                        selected = candidates[c];
                        selected_st = st;
                        selected_valid = true;
                        break;
                    }
                }
                if (!selected.empty()) break;
            }
            if (!selected_valid) continue;
            if (static_cast<long long>(selected_st.st_size) != parts[i].length) {
                err = "simulated partition length mismatch for " + parts[i].key;
                return false;
            }
            continue;
        }
        Census c;
        if (!CensusBlockNode(parts[i], c, err)) return false;
        if (c.length != parts[i].length) { err = "partition length mismatch for " + parts[i].key; return false; }
        if ((!IsHardwareBootTarget(&parts[i]) && c.offset < 0) || (c.offset >= 0 && c.offset != parts[i].offset)) { err = "partition offset mismatch for " + parts[i].key; return false; }
    }
    return true;
}
bool SetHardwareBootForceRo(const PartitionInfo& info, bool force_ro, const std::string& sysfs_root, std::string& err) {
    if (!IsHardwareBootTarget(&info)) { err = "not a hardware boot partition"; return false; }
    /* Real device: sysfs_root empty -> /sys/block/mmcblk0bootN/force_ro.
     * Host rig: sysfs_root is the sim-blocks directory and mirrors the same
     * path so the clear->write->restore lifecycle is observable in tests. */
    std::string path = sysfs_root + SysfsFor(info) + "/force_ro";
    std::ifstream in(path.c_str());
    std::string value;
    if (!in || !(in >> value)) { err = "cannot read " + path; return false; }
    if (value == (force_ro ? "1" : "0")) return true;
    if (!WriteText(path, force_ro ? "1\n" : "0\n")) { err = "cannot set " + path; return false; }
    std::ifstream verify(path.c_str());
    if (!verify || !(verify >> value) || value != (force_ro ? "1" : "0")) { err = "force_ro verification failed for " + info.key; return false; }
    return true;
}
}
