#ifndef _PLATFORM_NETWORKING_JKZONE_JSON_H
#define _PLATFORM_NETWORKING_JKZONE_JSON_H

// A small JSON reader and writer for what the lobby says in JSON: its
// status, the room chat's lines and the WebRTC signals. Enough for that, not
// a general library: numbers are doubles, objects keep their keys' order.

#include <stddef.h>
#include <stdint.h>
#include <string>
#include <utility>
#include <vector>

namespace jkzone {
namespace json {

enum Type
{
    J_NULL = 0,
    J_BOOL,
    J_NUM,
    J_STR,
    J_ARR,
    J_OBJ,
};

struct Value
{
    Type type = J_NULL;
    bool b = false;
    double num = 0;
    std::string str;                                  // UTF-8
    std::vector<Value> arr;
    std::vector<std::pair<std::string, Value>> obj;

    // A member, or a null value when there's none (or this isn't an object).
    const Value& operator[](const char* key) const;
    const Value& operator[](size_t idx) const;
    bool Has(const char* key) const;
    size_t Size() const { return type == J_ARR ? arr.size() : type == J_OBJ ? obj.size() : 0; }

    bool IsNull() const { return type == J_NULL; }
    bool IsStr() const { return type == J_STR; }
    bool IsNum() const { return type == J_NUM; }
    bool IsArr() const { return type == J_ARR; }
    bool IsObj() const { return type == J_OBJ; }

    // As a number, string or bool, with a default for any other type.
    double Num(double def = 0) const { return type == J_NUM ? num : type == J_BOOL ? (b ? 1 : 0) : def; }
    int Int(int def = 0) const { return type == J_NUM ? (int)num : type == J_BOOL ? (b ? 1 : 0) : def; }
    std::string Str(const std::string& def = "") const { return type == J_STR ? str : def; }
    bool Bool(bool def = false) const { return type == J_BOOL ? b : type == J_NUM ? num != 0 : def; }
};

// Parses text (UTF-8). false if it isn't JSON (or nests deeper than 64).
bool Parse(const std::string& text, Value& out);

// A string as JSON, quotes included.
std::string Quote(const std::string& utf8);

// Writes a value back as compact JSON.
std::string Write(const Value& v);

} // namespace json
} // namespace jkzone

#endif // _PLATFORM_NETWORKING_JKZONE_JSON_H
