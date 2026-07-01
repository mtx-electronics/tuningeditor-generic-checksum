// SPDX-License-Identifier: 0BSD
//
// gc_json.cpp — a small recursive-descent JSON parser and a serializer.
// Scope: objects, arrays, strings (with \" \\ \/ \b \f \n \r \t \uXXXX),
// numbers, true/false/null. Good enough for configuration files.

#include "gc_json.h"
#include <cstdio>
#include <cstring>

namespace gc::json {

const Value *Value::find(const std::string &key) const
{
    if (type != Obj) return nullptr;
    for (const auto &kv : obj)
        if (kv.first == key) return &kv.second;
    return nullptr;
}

// ── parser ───────────────────────────────────────────────────────────────────
namespace {

struct Parser {
    const char *p, *end;
    std::string *err;

    bool fail(const char *msg) { if (err) *err = msg; return false; }
    void ws() { while (p < end && (*p==' '||*p=='\t'||*p=='\n'||*p=='\r')) ++p; }

    bool value(Value &out);
    bool string(std::string &out);
    bool number(Value &out);
    bool object(Value &out);
    bool array(Value &out);

    bool literal(const char *lit, Value v, Value &out) {
        size_t n = std::strlen(lit);
        if (size_t(end - p) >= n && std::strncmp(p, lit, n) == 0) { p += n; out = v; return true; }
        return fail("invalid literal");
    }
};

void appendUtf8(std::string &s, unsigned cp)
{
    if (cp <= 0x7F) s.push_back(char(cp));
    else if (cp <= 0x7FF) { s.push_back(char(0xC0 | (cp >> 6))); s.push_back(char(0x80 | (cp & 0x3F))); }
    else { s.push_back(char(0xE0 | (cp >> 12)));
           s.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
           s.push_back(char(0x80 | (cp & 0x3F))); }
}

bool Parser::string(std::string &out)
{
    if (p >= end || *p != '"') return fail("expected string");
    ++p;
    while (p < end) {
        char c = *p++;
        if (c == '"') return true;
        if (c == '\\') {
            if (p >= end) return fail("bad escape");
            char e = *p++;
            switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    if (end - p < 4) return fail("bad \\u");
                    unsigned cp = 0;
                    for (int i = 0; i < 4; ++i) {
                        char h = *p++; cp <<= 4;
                        if (h>='0'&&h<='9') cp |= unsigned(h-'0');
                        else if (h>='a'&&h<='f') cp |= unsigned(h-'a'+10);
                        else if (h>='A'&&h<='F') cp |= unsigned(h-'A'+10);
                        else return fail("bad hex in \\u");
                    }
                    appendUtf8(out, cp);
                    break;
                }
                default: return fail("unknown escape");
            }
        } else {
            out.push_back(c);
        }
    }
    return fail("unterminated string");
}

bool Parser::number(Value &out)
{
    const char *start = p;
    if (p < end && (*p=='-'||*p=='+')) ++p;
    bool any = false;
    while (p < end && ((*p>='0'&&*p<='9')||*p=='.'||*p=='e'||*p=='E'||*p=='+'||*p=='-')) { ++p; any=true; }
    if (!any) return fail("invalid number");
    out.type = Value::Num;
    out.num = std::strtod(std::string(start, p).c_str(), nullptr);
    return true;
}

bool Parser::array(Value &out)
{
    out.type = Value::Arr;
    ++p; ws();
    if (p < end && *p == ']') { ++p; return true; }
    while (true) {
        Value v; ws();
        if (!value(v)) return false;
        out.arr.push_back(std::move(v));
        ws();
        if (p < end && *p == ',') { ++p; continue; }
        if (p < end && *p == ']') { ++p; return true; }
        return fail("expected , or ] in array");
    }
}

bool Parser::object(Value &out)
{
    out.type = Value::Obj;
    ++p; ws();
    if (p < end && *p == '}') { ++p; return true; }
    while (true) {
        ws();
        std::string key;
        if (!string(key)) return false;
        ws();
        if (p >= end || *p != ':') return fail("expected : in object");
        ++p; ws();
        Value v;
        if (!value(v)) return false;
        out.obj.emplace_back(std::move(key), std::move(v));
        ws();
        if (p < end && *p == ',') { ++p; continue; }
        if (p < end && *p == '}') { ++p; return true; }
        return fail("expected , or } in object");
    }
}

bool Parser::value(Value &out)
{
    ws();
    if (p >= end) return fail("unexpected end of input");
    char c = *p;
    switch (c) {
        case '{': return object(out);
        case '[': return array(out);
        case '"': { out.type = Value::Str; return string(out.str); }
        case 't': return literal("true",  Value::makeBool(true),  out);
        case 'f': return literal("false", Value::makeBool(false), out);
        case 'n': return literal("null",  Value(),                out);
        default:  return number(out);
    }
}

} // namespace

bool parse(const std::string &text, Value *out, std::string *err)
{
    Parser ps{ text.c_str(), text.c_str() + text.size(), err };
    Value v;
    if (!ps.value(v)) return false;
    ps.ws();
    if (ps.p != ps.end) { if (err) *err = "trailing characters"; return false; }
    if (out) *out = std::move(v);
    return true;
}

// ── serializer ───────────────────────────────────────────────────────────────
namespace {

void escape(const std::string &s, std::string &o)
{
    o.push_back('"');
    for (char c : s) {
        switch (c) {
            case '"':  o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\b': o += "\\b";  break;
            case '\f': o += "\\f";  break;
            case '\n': o += "\\n";  break;
            case '\r': o += "\\r";  break;
            case '\t': o += "\\t";  break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char buf[8]; std::snprintf(buf, sizeof buf, "\\u%04x", c & 0xFF); o += buf;
                } else o.push_back(c);
        }
    }
    o.push_back('"');
}

void num(double d, std::string &o)
{
    // Emit integers without a decimal point; otherwise %g.
    if (d == static_cast<double>(static_cast<long long>(d))) {
        char buf[32]; std::snprintf(buf, sizeof buf, "%lld", static_cast<long long>(d)); o += buf;
    } else {
        char buf[32]; std::snprintf(buf, sizeof buf, "%g", d); o += buf;
    }
}

void write(const Value &v, std::string &o, int indent, int depth)
{
    const std::string pad(indent ? size_t(indent * (depth + 1)) : 0, ' ');
    const std::string padEnd(indent ? size_t(indent * depth) : 0, ' ');
    const char *nl = indent ? "\n" : "";
    switch (v.type) {
        case Value::Null: o += "null"; break;
        case Value::Bool: o += v.b ? "true" : "false"; break;
        case Value::Num:  num(v.num, o); break;
        case Value::Str:  escape(v.str, o); break;
        case Value::Arr:
            if (v.arr.empty()) { o += "[]"; break; }
            o += '['; o += nl;
            for (size_t i = 0; i < v.arr.size(); ++i) {
                o += pad; write(v.arr[i], o, indent, depth + 1);
                if (i + 1 < v.arr.size()) o += ',';
                o += nl;
            }
            o += padEnd; o += ']';
            break;
        case Value::Obj:
            if (v.obj.empty()) { o += "{}"; break; }
            o += '{'; o += nl;
            for (size_t i = 0; i < v.obj.size(); ++i) {
                o += pad; escape(v.obj[i].first, o); o += indent ? ": " : ":";
                write(v.obj[i].second, o, indent, depth + 1);
                if (i + 1 < v.obj.size()) o += ',';
                o += nl;
            }
            o += padEnd; o += '}';
            break;
    }
}

} // namespace

std::string dump(const Value &v, int indent)
{
    std::string o;
    write(v, o, indent, 0);
    return o;
}

} // namespace gc::json
