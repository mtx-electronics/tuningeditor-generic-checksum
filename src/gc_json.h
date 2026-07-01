// SPDX-License-Identifier: 0BSD
//
// gc_json.h — a tiny, dependency-free JSON value type with parse + dump.
//
// Why hand-rolled instead of a library: this plugin is meant to be a clean,
// self-contained example you can drop into your own project without pulling in
// third-party headers. The subset here (objects, arrays, strings, numbers,
// bools, null, with the standard string escapes) is all the config needs. A
// real plugin is free to use nlohmann/json or anything else instead.
//
// Convention used by the config: large integers (addresses, polynomials) are
// stored as STRINGS like "0x80000000" so they stay readable and never suffer
// double-precision rounding. Only small counts (e.g. width) are JSON numbers.

#pragma once
#include <string>
#include <vector>
#include <utility>

namespace gc::json {

struct Value {
    enum Type { Null, Bool, Num, Str, Arr, Obj };
    Type type = Null;

    bool        b   = false;   // Bool
    double      num = 0.0;     // Num
    std::string str;           // Str
    std::vector<Value> arr;                       // Arr
    std::vector<std::pair<std::string, Value>> obj; // Obj (insertion-ordered)

    bool isObj() const { return type == Obj; }
    bool isArr() const { return type == Arr; }
    bool isStr() const { return type == Str; }
    bool isNum() const { return type == Num; }
    bool isBool() const { return type == Bool; }

    // Object lookup (returns nullptr if absent or not an object).
    const Value *find(const std::string &key) const;

    // Convenience constructors for building trees to dump.
    static Value makeObj() { Value v; v.type = Obj;  return v; }
    static Value makeArr() { Value v; v.type = Arr;  return v; }
    static Value makeStr(std::string s) { Value v; v.type = Str; v.str = std::move(s); return v; }
    static Value makeNum(double n) { Value v; v.type = Num; v.num = n; return v; }
    static Value makeBool(bool x)  { Value v; v.type = Bool; v.b = x; return v; }

    void set(const std::string &key, Value v) { obj.emplace_back(key, std::move(v)); }
    void push(Value v) { arr.emplace_back(std::move(v)); }
};

// Parse JSON text. On success returns true and fills *out. On failure returns
// false and (if err != nullptr) a human-readable message.
bool parse(const std::string &text, Value *out, std::string *err = nullptr);

// Serialize to text. indent > 0 produces pretty-printed output.
std::string dump(const Value &v, int indent = 2);

} // namespace gc::json
