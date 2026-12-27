/*
 * json_mini.cpp - strict minimal JSON parser implementation (RFC 8259 subset,
 * hardened per header comment). See json_mini.hpp contract notes.
 */
#include "json_mini.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace lab {

const JsonValue* JsonValue::Find(const char* key) const {
    if (type != T_OBJ || key == NULL) return NULL;
    for (size_t i = 0; i < obj.size(); i++) {
        if (obj[i].first == key) return &obj[i].second;
    }
    return NULL;
}

bool JsonValue::AsBool(bool& out) const {
    if (type != T_BOOL) return false;
    out = bval;
    return true;
}

bool JsonValue::AsInt(long long& out) const {
    if (type != T_NUM) return false;
    if (nval != floor(nval)) return false;
    if (nval > 9.2e18 || nval < -9.2e18) return false;
    out = (long long)nval;
    return true;
}

bool JsonValue::AsString(std::string& out) const {
    if (type != T_STR) return false;
    out = sval;
    return true;
}

struct Parser {
    const std::string* s;
    size_t i;
    int depth;
    std::string* err;

    Parser(const std::string& text, std::string* e) : s(&text), i(0), depth(0), err(e) {}

    void Fail(const char* msg) {
        if (err->empty()) {
            char buf[160];
            snprintf(buf, sizeof(buf), "%s at offset %u", msg, (unsigned)i);
            *err = buf;
        }
    }

    void SkipWs() {
        while (i < s->size()) {
            char c = (*s)[i];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') i++;
            else break;
        }
    }

    bool ParseValue(JsonValue& out);
    bool ParseString(std::string& out);
    bool ParseNumber(double& out);
    bool ParseObject(JsonValue& out);
    bool ParseArray(JsonValue& out);
};

static void AppendUtf8(unsigned int cp, std::string& out) {
    if (cp < 0x80) {
        out.push_back((char)cp);
    } else if (cp < 0x800) {
        out.push_back((char)(0xc0 | (cp >> 6)));
        out.push_back((char)(0x80 | (cp & 0x3f)));
    } else if (cp < 0x10000) {
        out.push_back((char)(0xe0 | (cp >> 12)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3f)));
        out.push_back((char)(0x80 | (cp & 0x3f)));
    } else {
        out.push_back((char)(0xf0 | (cp >> 18)));
        out.push_back((char)(0x80 | ((cp >> 12) & 0x3f)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3f)));
        out.push_back((char)(0x80 | (cp & 0x3f)));
    }
}

static bool ParseHex4(const std::string& s, size_t i, unsigned int& out) {
    if (i + 4 > s.size()) return false;
    out = 0;
    for (int k = 0; k < 4; k++) {
        char c = s[i + k];
        unsigned int v;
        if (c >= '0' && c <= '9') v = (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') v = (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v = (unsigned)(c - 'A' + 10);
        else return false;
        out = out * 16 + v;
    }
    return true;
}

bool Parser::ParseString(std::string& out) {
    if (i >= s->size() || (*s)[i] != '"') { Fail("expected string"); return false; }
    i++;
    out.clear();
    while (i < s->size()) {
        char c = (*s)[i];
        if (c == '"') { i++; return true; }
        if ((unsigned char)c < 0x20) { Fail("control char in string"); return false; }
        if (c == '\\') {
            i++;
            if (i >= s->size()) { Fail("bad escape"); return false; }
            char e = (*s)[i];
            if (e == '"') { out.push_back('"'); i++; }
            else if (e == '\\') { out.push_back('\\'); i++; }
            else if (e == '/') { out.push_back('/'); i++; }
            else if (e == 'b') { out.push_back('\b'); i++; }
            else if (e == 'f') { out.push_back('\f'); i++; }
            else if (e == 'n') { out.push_back('\n'); i++; }
            else if (e == 'r') { out.push_back('\r'); i++; }
            else if (e == 't') { out.push_back('\t'); i++; }
            else if (e == 'u') {
                unsigned int hi;
                if (!ParseHex4(*s, i + 1, hi)) { Fail("bad unicode escape"); return false; }
                i += 5;
                unsigned int cp = hi;
                if (hi >= 0xd800 && hi <= 0xdbff) {
                    if (i + 1 < s->size() && (*s)[i] == '\\' && (*s)[i + 1] == 'u') {
                        unsigned int lo;
                        if (!ParseHex4(*s, i + 2, lo)) { Fail("bad surrogate pair"); return false; }
                        if (lo < 0xdc00 || lo > 0xdfff) { Fail("bad surrogate pair"); return false; }
                        cp = 0x10000 + ((hi - 0xd800) << 10) + (lo - 0xdc00);
                        i += 6;
                    } else {
                        Fail("lone high surrogate");
                        return false;
                    }
                } else if (hi >= 0xdc00 && hi <= 0xdfff) {
                    Fail("lone low surrogate");
                    return false;
                }
                AppendUtf8(cp, out);
            } else {
                Fail("unknown escape");
                return false;
            }
        } else {
            out.push_back(c);
            i++;
        }
        if (out.size() > kJsonMaxStringLen) { Fail("string too long"); return false; }
    }
    Fail("unterminated string");
    return false;
}

bool Parser::ParseNumber(double& out) {
    size_t start = i;
    if (i < s->size() && (*s)[i] == '+') { Fail("JSON forbids leading +"); return false; }
    if (i < s->size() && (*s)[i] == '-') i++;
    bool digits = false;
    size_t int_start = i;
    while (i < s->size() && ((*s)[i] >= '0' && (*s)[i] <= '9')) { i++; digits = true; }
    /* RFC 8259 grammar: a leading zero may not be followed by another digit */
    if (digits && (*s)[int_start] == '0' && int_start + 1 < i &&
        (*s)[int_start + 1] >= '0' && (*s)[int_start + 1] <= '9') {
        Fail("leading zero in number");
        return false;
    }
    if (i < s->size() && (*s)[i] == '.') {
        i++;
        while (i < s->size() && ((*s)[i] >= '0' && (*s)[i] <= '9')) { i++; digits = true; }
    }
    if (digits && i < s->size() && ((*s)[i] == 'e' || (*s)[i] == 'E')) {
        i++;
        if (i < s->size() && ((*s)[i] == '-' || (*s)[i] == '+')) i++;
        while (i < s->size() && ((*s)[i] >= '0' && (*s)[i] <= '9')) i++;
    }
    if (!digits) { Fail("bad number"); return false; }
    std::string span = s->substr(start, i - start);
    char* endp = NULL;
    double v = strtod(span.c_str(), &endp);
    if (endp == NULL || *endp != '\0' || !std::isfinite(v)) { Fail("bad number"); return false; }
    out = v;
    return true;
}

bool Parser::ParseObject(JsonValue& out) {
    i++;
    out.type = JsonValue::T_OBJ;
    SkipWs();
    if (i < s->size() && (*s)[i] == '}') { i++; return true; }
    while (true) {
        SkipWs();
        std::string key;
        if (!ParseString(key)) return false;
        SkipWs();
        if (i >= s->size() || (*s)[i] != ':') { Fail("expected colon"); return false; }
        i++;
        SkipWs();
        depth++;
        if ((size_t)depth > kJsonMaxDepth) { Fail("nesting too deep"); depth--; return false; }
        JsonValue val;
        bool ok = ParseValue(val);
        depth--;
        if (!ok) return false;
        bool dup = false;
        for (size_t k = 0; k < out.obj.size(); k++) {
            if (out.obj[k].first == key) { dup = true; break; }
        }
        if (dup) { Fail("duplicate object key"); return false; }
        out.obj.push_back(std::make_pair(key, val));
        SkipWs();
        if (i >= s->size()) { Fail("unterminated object"); return false; }
        if ((*s)[i] == ',') { i++; continue; }
        if ((*s)[i] == '}') { i++; return true; }
        Fail("expected comma or close-brace");
        return false;
    }
}

bool Parser::ParseArray(JsonValue& out) {
    i++;
    out.type = JsonValue::T_ARR;
    SkipWs();
    if (i < s->size() && (*s)[i] == ']') { i++; return true; }
    while (true) {
        SkipWs();
        depth++;
        if ((size_t)depth > kJsonMaxDepth) { Fail("nesting too deep"); depth--; return false; }
        JsonValue val;
        bool ok = ParseValue(val);
        depth--;
        if (!ok) return false;
        out.arr.push_back(val);
        SkipWs();
        if (i >= s->size()) { Fail("unterminated array"); return false; }
        if ((*s)[i] == ',') { i++; continue; }
        if ((*s)[i] == ']') { i++; return true; }
        Fail("expected comma or close-bracket");
        return false;
    }
}

bool Parser::ParseValue(JsonValue& out) {
    SkipWs();
    if (i >= s->size()) { Fail("unexpected end of input"); return false; }
    char c = (*s)[i];
    if (c == '{') return ParseObject(out);
    if (c == '[') return ParseArray(out);
    if (c == '"') {
        out.type = JsonValue::T_STR;
        return ParseString(out.sval);
    }
    if (c == 't' && s->compare(i, 4, "true") == 0) { i += 4; out.type = JsonValue::T_BOOL; out.bval = true; return true; }
    if (c == 'f' && s->compare(i, 5, "false") == 0) { i += 5; out.type = JsonValue::T_BOOL; out.bval = false; return true; }
    if (c == 'n' && s->compare(i, 4, "null") == 0) { i += 4; out.type = JsonValue::T_NULL; return true; }
    if (c == '-' || (c >= '0' && c <= '9')) {
        out.type = JsonValue::T_NUM;
        return ParseNumber(out.nval);
    }
    Fail("unexpected token");
    return false;
}

bool JsonParse(const std::string& text, JsonValue& out, std::string& err) {
    Parser p(text, &err);
    out = JsonValue();
    if (!p.ParseValue(out)) return false;
    p.SkipWs();
    if (p.i != text.size()) { p.Fail("trailing content after top-level value"); return false; }
    return true;
}

void JsonEscapeString(const std::string& in, std::string& out) {
    out.clear();
    out.reserve(in.size() + 8);
    for (size_t i = 0; i < in.size(); i++) {
        unsigned char c = (unsigned char)in[i];
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back((char)c);
                }
        }
    }
}

}  // namespace lab
