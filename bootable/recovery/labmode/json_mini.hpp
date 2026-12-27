/*
 * json_mini.hpp - strict minimal JSON parser contract (RFC 8259 subset) used
 * by LAB-MODE v1 manifests and state files (card t_c3f8b82a, spec section
 * 2.2 wire format). Hardening rules baked into the implementation:
 * duplicate object keys rejected, control characters inside strings
 * rejected, lone surrogates rejected, nesting depth capped at
 * kJsonMaxDepth, string length capped at kJsonMaxStringLen, trailing content
 * after the top-level value rejected. Numbers are doubles; AsInt refuses
 * non-integral and out-of-range values. Intentionally dependency-free so
 * identical parsing runs on-device and in host unit tests.
 */
#ifndef _LAB_MODE_JSON_MINI_HPP
#define _LAB_MODE_JSON_MINI_HPP

#include <string>
#include <utility>
#include <vector>

namespace lab {

const size_t kJsonMaxDepth = 24;
const size_t kJsonMaxStringLen = 64 * 1024;

struct JsonValue {
    enum Type { T_NULL, T_BOOL, T_NUM, T_STR, T_ARR, T_OBJ };
    Type type;
    bool bval;
    double nval;
    std::string sval;
    std::vector<std::pair<std::string, JsonValue> > obj;
    std::vector<JsonValue> arr;

    JsonValue() : type(T_NULL), bval(false), nval(0.0) {}

    const JsonValue* Find(const char* key) const;
    bool AsBool(bool& out) const;
    bool AsInt(long long& out) const;
    bool AsString(std::string& out) const;
};

bool JsonParse(const std::string& text, JsonValue& out, std::string& err);
void JsonEscapeString(const std::string& in, std::string& out);

}  // namespace lab

#endif  // _LAB_MODE_JSON_MINI_HPP
