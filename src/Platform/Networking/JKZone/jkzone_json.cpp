#include "jkzone_json.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace jkzone {
namespace json {

static const Value kNull;

const Value& Value::operator[](const char* key) const
{
    if (type != J_OBJ || !key)
        return kNull;
    for (const auto& kv : obj)
        if (kv.first == key)
            return kv.second;
    return kNull;
}

const Value& Value::operator[](size_t idx) const
{
    if (type != J_ARR || idx >= arr.size())
        return kNull;
    return arr[idx];
}

bool Value::Has(const char* key) const
{
    if (type != J_OBJ || !key)
        return false;
    for (const auto& kv : obj)
        if (kv.first == key)
            return true;
    return false;
}

namespace {

struct Reader
{
    const char* p;
    const char* end;
    int depth = 0;

    void Skip()
    {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r'))
            p++;
    }

    bool Lit(const char* s)
    {
        size_t n = strlen(s);
        if ((size_t)(end - p) < n || memcmp(p, s, n))
            return false;
        p += n;
        return true;
    }

    static void PutUtf8(std::string& out, uint32_t cp)
    {
        if (cp < 0x80)
            out += (char)cp;
        else if (cp < 0x800)
        {
            out += (char)(0xC0 | (cp >> 6));
            out += (char)(0x80 | (cp & 0x3F));
        }
        else if (cp < 0x10000)
        {
            out += (char)(0xE0 | (cp >> 12));
            out += (char)(0x80 | ((cp >> 6) & 0x3F));
            out += (char)(0x80 | (cp & 0x3F));
        }
        else
        {
            out += (char)(0xF0 | (cp >> 18));
            out += (char)(0x80 | ((cp >> 12) & 0x3F));
            out += (char)(0x80 | ((cp >> 6) & 0x3F));
            out += (char)(0x80 | (cp & 0x3F));
        }
    }

    bool Hex4(uint32_t& out)
    {
        if (end - p < 4)
            return false;
        out = 0;
        for (int i = 0; i < 4; i++)
        {
            char c = *p++;
            out <<= 4;
            if (c >= '0' && c <= '9')
                out |= (uint32_t)(c - '0');
            else if (c >= 'a' && c <= 'f')
                out |= (uint32_t)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F')
                out |= (uint32_t)(c - 'A' + 10);
            else
                return false;
        }
        return true;
    }

    bool String(std::string& out)
    {
        if (p >= end || *p != '"')
            return false;
        p++;
        while (p < end && *p != '"')
        {
            char c = *p++;
            if ((unsigned char)c < 0x20)
                return false;
            if (c != '\\')
            {
                out += c;
                continue;
            }
            if (p >= end)
                return false;
            char e = *p++;
            switch (e)
            {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u':
                {
                    uint32_t cp;
                    if (!Hex4(cp))
                        return false;
                    if (cp >= 0xD800 && cp < 0xDC00)
                    {
                        uint32_t lo;
                        if (end - p >= 6 && p[0] == '\\' && p[1] == 'u')
                        {
                            p += 2;
                            if (!Hex4(lo))
                                return false;
                            if (lo >= 0xDC00 && lo < 0xE000)
                                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                            else
                                cp = 0xFFFD;
                        }
                        else
                            cp = 0xFFFD;
                    }
                    else if (cp >= 0xDC00 && cp < 0xE000)
                        cp = 0xFFFD;
                    PutUtf8(out, cp);
                    break;
                }
                default:
                    return false;
            }
        }
        if (p >= end)
            return false;
        p++;
        return true;
    }

    bool Number(double& out)
    {
        const char* start = p;
        if (p < end && *p == '-')
            p++;
        if (p >= end || !(*p >= '0' && *p <= '9'))
            return false;
        while (p < end && ((*p >= '0' && *p <= '9') || *p == '.' || *p == 'e' || *p == 'E' || *p == '+' || *p == '-'))
            p++;
        std::string s(start, p);
        char* stop = NULL;
        out = strtod(s.c_str(), &stop);
        return stop && *stop == 0;
    }

    bool Parse(Value& v)
    {
        if (++depth > 64)
            return false;
        Skip();
        if (p >= end)
            return false;
        bool ok = true;
        switch (*p)
        {
            case 'n':
                ok = Lit("null");
                v.type = J_NULL;
                break;
            case 't':
                ok = Lit("true");
                v.type = J_BOOL;
                v.b = true;
                break;
            case 'f':
                ok = Lit("false");
                v.type = J_BOOL;
                v.b = false;
                break;
            case '"':
                v.type = J_STR;
                ok = String(v.str);
                break;
            case '[':
                v.type = J_ARR;
                p++;
                Skip();
                if (p < end && *p == ']')
                {
                    p++;
                    break;
                }
                for (;;)
                {
                    v.arr.emplace_back();
                    if (!Parse(v.arr.back()))
                        return false;
                    Skip();
                    if (p < end && *p == ',')
                    {
                        p++;
                        continue;
                    }
                    if (p < end && *p == ']')
                    {
                        p++;
                        break;
                    }
                    return false;
                }
                break;
            case '{':
                v.type = J_OBJ;
                p++;
                Skip();
                if (p < end && *p == '}')
                {
                    p++;
                    break;
                }
                for (;;)
                {
                    Skip();
                    std::string key;
                    if (!String(key))
                        return false;
                    Skip();
                    if (p >= end || *p != ':')
                        return false;
                    p++;
                    v.obj.emplace_back(key, Value());
                    if (!Parse(v.obj.back().second))
                        return false;
                    Skip();
                    if (p < end && *p == ',')
                    {
                        p++;
                        continue;
                    }
                    if (p < end && *p == '}')
                    {
                        p++;
                        break;
                    }
                    return false;
                }
                break;
            default:
                v.type = J_NUM;
                ok = Number(v.num);
                break;
        }
        depth--;
        return ok;
    }
};

} // namespace

bool Parse(const std::string& text, Value& out)
{
    out = Value();
    Reader r;
    r.p = text.data();
    r.end = text.data() + text.size();
    if (!r.Parse(out))
    {
        out = Value();
        return false;
    }
    r.Skip();
    if (r.p != r.end)
    {
        out = Value();
        return false;
    }
    return true;
}

std::string Quote(const std::string& s)
{
    std::string out = "\"";
    for (unsigned char c : s)
    {
        switch (c)
        {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (c < 0x20)
                {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                }
                else
                    out += (char)c;
        }
    }
    out += '"';
    return out;
}

std::string Write(const Value& v)
{
    switch (v.type)
    {
        case J_NULL: return "null";
        case J_BOOL: return v.b ? "true" : "false";
        case J_NUM:
        {
            char buf[64];
            if (v.num == floor(v.num) && fabs(v.num) < 9.0e15)
                snprintf(buf, sizeof(buf), "%lld", (long long)v.num);
            else
                snprintf(buf, sizeof(buf), "%.17g", v.num);
            return buf;
        }
        case J_STR: return Quote(v.str);
        case J_ARR:
        {
            std::string out = "[";
            for (size_t i = 0; i < v.arr.size(); i++)
            {
                if (i)
                    out += ",";
                out += Write(v.arr[i]);
            }
            return out + "]";
        }
        case J_OBJ:
        {
            std::string out = "{";
            for (size_t i = 0; i < v.obj.size(); i++)
            {
                if (i)
                    out += ",";
                out += Quote(v.obj[i].first) + ":" + Write(v.obj[i].second);
            }
            return out + "}";
        }
    }
    return "null";
}

} // namespace json
} // namespace jkzone
