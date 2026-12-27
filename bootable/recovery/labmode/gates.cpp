#include "gates.hpp"
#include <algorithm>
#include <map>
#include <set>
namespace lab {
namespace {
bool Contains(const std::vector<std::string>& values, const std::string& value) {
    return std::find(values.begin(), values.end(), value) != values.end();
}
TargetDef* MutableTargetDef(const std::string& name) {
    static std::map<std::string, TargetDef> defs;
    std::map<std::string, TargetDef>::iterator it = defs.find(name);
    if (it == defs.end()) it = defs.insert(std::make_pair(name, TargetDef())).first;
    return &it->second;
}
bool ValidHash(const std::string& value) { return IsLowerHex64(value); }
}
TargetDef::TargetDef() : needs_destructive_pair(false), tier(PartitionTier::R), info(NULL) {}
const TargetDef* FindTargetDef(const char* name, std::string& err) {
    if (name == NULL) { err = "null target name"; return NULL; }
    const TargetDef* def = FindTargetDef(std::string(name));
    if (def == NULL) err = "unknown or non-writable partition target: " + std::string(name);
    return def;
}
const TargetDef* FindTargetDef(const std::string& name) {
    if (!IsCanonicalTargetKey(name) || AbsoluteDenyName(name)) return NULL;
    const PartitionInfo* info = FindPartition(name);
    if (info == NULL || !info->writable || AbsoluteDenyName(info->name)) return NULL;
    TargetDef* def = MutableTargetDef(name);
    def->name = info->key;
    def->tier = info->tier;
    def->info = info;
    def->needs_destructive_pair = !info->slot_pair.empty();
    std::vector<std::string> required;
    std::string reason;
    if (!LabRequiredTokens(info, required, reason)) return NULL;
    def->required_token = required.empty() ? "" : required[required.size() - 1];
    return def;
}
bool TargetInV1Allowlist(const std::string& target_name) { return FindTargetDef(target_name) != NULL; }
bool AbsoluteDenyPartition(const std::string& target_name) {
    if (target_name.find('/') != std::string::npos) return true;
    return AbsoluteDenyName(target_name) || target_name == "rpmb" || target_name == "gpt" ||
           target_name == "preloader" || target_name == "mmcblk0" || target_name == "mmcblk0rpmb";
}
bool LabRequiredTokens(const PartitionInfo* info, std::vector<std::string>& tokens, std::string& reason) {
    tokens.clear();
    reason.clear();
    if (info == NULL || !info->writable || AbsoluteDenyName(info->name) || !IsCanonicalTargetKey(info->key)) {
        reason = "target is not an allowed writable partition";
        return false;
    }
    tokens.push_back(PartitionToken(*info));
    if (IsHardwareBootTarget(info)) {
        std::string hw = HardwareBootToken(*info);
        if (hw.empty()) { reason = "hardware boot token unavailable"; return false; }
        tokens.push_back(hw);
    }
    return true;
}
bool IsLowerHex64(const std::string& value) {
    if (value.size() != 64) return false;
    for (size_t i = 0; i < value.size(); ++i) {
        char c = value[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}
bool ValidateImgCeremony(const LabItem& item, std::string& err) {
    err.clear();
    if (item.cls != ITEM_CLASS_IMG) return true;
    const PartitionInfo* info = FindPartition(item.img_target);
    if (info == NULL || info->key != item.img_target || !info->writable || AbsoluteDenyName(info->name)) {
        err = "img target is not a canonical writable partition";
        return false;
    }
    if (!ValidHash(item.sha256) || !ValidHash(item.source_sha256) || item.source_sha256 != item.sha256) {
        err = "source hash must be lowercase SHA-256 and match the payload";
        return false;
    }
    if (!ValidHash(item.target_sha256)) {
        err = "target hash must be lowercase SHA-256";
        return false;
    }
    if (item.img_mode == "swap" && item.target_sha256 != item.sha256) {
        err = "swap target hash must equal the staged image hash";
        return false;
    }
    if (item.img_mode != "swap" && item.img_mode != "verify-only") {
        err = "invalid image mode";
        return false;
    }
    if (info->tier == PartitionTier::S || info->tier == PartitionTier::P) {
        if (item.retype != info->name) {
            err = "typed partition name does not match target";
            return false;
        }
    } else if (!item.retype.empty() && item.retype != info->name) {
        err = "retype does not match target";
        return false;
    }
    if (IsHardwareBootTarget(info)) {
        if (item.slot_pair == "" || item.slot_pair != info->slot_pair) {
            err = "hardware boot target requires its slot-pair key";
            return false;
        }
    } else if (!item.slot_pair.empty()) {
        err = "slot_pair is only valid for hardware boot targets";
        return false;
    }
    if (item.img_mode == "swap" && !item.allow_destructive) {
        err = "swap requires allow_destructive=true";
        return false;
    }
    return true;
}
bool CheckImgTokenGates(const LabItem& item, const std::vector<std::string>& supplied, std::string& err) {
    if (!ValidateImgCeremony(item, err)) return false;
    if (item.cls != ITEM_CLASS_IMG) return true;
    const PartitionInfo* info = FindPartition(item.img_target);
    std::vector<std::string> required;
    std::string reason;
    if (!LabRequiredTokens(info, required, reason)) { err = reason; return false; }
    for (size_t i = 0; i < supplied.size(); ++i) {
        if (!LabTokenKnown(supplied[i].c_str())) { err = "unknown supplied token"; return false; }
    }
    for (size_t i = 0; i < required.size(); ++i) {
        if (!Contains(supplied, required[i])) {
            err = "missing required token: " + required[i];
            return false;
        }
    }
    return true;
}
bool TwoStrikeTrip(const std::vector<std::string>& history, const std::string& mnemonic) {
    size_t count = 0;
    for (size_t i = 0; i < history.size(); ++i) if (history[i] == mnemonic) ++count;
    return count >= 2;
}
bool ValidateSlotPairBatch(const std::vector<LabItem>& items, std::string& err) {
    err.clear();
    std::set<std::string> targets;
    for (size_t i = 0; i < items.size(); ++i) {
        if (items[i].cls != ITEM_CLASS_IMG) continue;
        if (!targets.insert(items[i].img_target).second) {
            err = "duplicate image target in batch: " + items[i].img_target;
            return false;
        }
        if (!ValidateImgCeremony(items[i], err)) return false;
        const PartitionInfo* info = FindPartition(items[i].img_target);
        if (info != NULL && IsHardwareBootTarget(info)) {
            bool pair = false;
            for (size_t j = 0; j < items.size(); ++j) {
                if (items[j].cls == ITEM_CLASS_IMG && items[j].img_target == info->slot_pair) {
                    const PartitionInfo* other = FindPartition(items[j].img_target);
                    if (other != NULL && other->slot_pair == info->key && items[j].slot_pair == info->key) {
                        pair = true;
                        if (items[i].sha256 != items[j].sha256) {
                            const char* override_token = "CONFIRM-OVERRIDE-ASYMMETRIC-SLOTS";
                            if (!Contains(items[i].tokens, override_token) || !Contains(items[j].tokens, override_token)) {
                                err = "asymmetric hardware boot slot images require explicit override confirmation";
                                return false;
                            }
                        }
                    }
                }
            }
            if (!pair) {
                err = "hardware boot slot pair is incomplete: " + info->key;
                return false;
            }
        }
    }
    return true;
}
}
