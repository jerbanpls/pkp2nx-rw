// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "json.hpp"

#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace o2n::gui::json
{
namespace
{

const Value& nullSentinel()
{
    static const Value kNull;
    return kNull;
}

class Parser
{
  public:
    explicit Parser(const std::string& src) : text(src)
    {
    }

    bool run(Value& out)
    {
        out = Value{};
        skipWs();
        if (!parseValue(out))
            return false;
        skipWs();
        if (pos < text.size())
            return fail("text after the value");
        return true;
    }

    const std::string& error() const
    {
        return err;
    }

  private:
    const std::string& text;
    size_t pos = 0;
    int depth  = 0;
    std::string err;

    bool fail(const char* msg)
    {
        if (err.empty())
            err = msg;
        return false;
    }

    void skipWs()
    {
        while (pos < text.size())
        {
            char c = text[pos];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r')
                ++pos;
            else
                break;
        }
    }

    bool matchLiteral(const char* lit, size_t len)
    {
        if (text.size() - pos < len)
            return fail("unknown word");
        if (std::memcmp(text.data() + pos, lit, len) != 0)
            return fail("unknown word");
        pos += len;
        return true;
    }

    bool parseHex4(uint32_t& out)
    {
        if (text.size() - pos < 4)
            return fail("short \\u escape");
        uint32_t val = 0;
        for (int i = 0; i < 4; ++i)
        {
            char c = text[pos + static_cast<size_t>(i)];
            val <<= 4;
            if (c >= '0' && c <= '9')
                val |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f')
                val |= static_cast<uint32_t>(10 + (c - 'a'));
            else if (c >= 'A' && c <= 'F')
                val |= static_cast<uint32_t>(10 + (c - 'A'));
            else
                return fail("bad \\u escape");
        }
        pos += 4;
        out = val;
        return true;
    }

    static void appendUtf8(std::string& dst, uint32_t cp)
    {
        if (cp <= 0x7F)
        {
            dst.push_back(static_cast<char>(cp));
        }
        else if (cp <= 0x7FF)
        {
            dst.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            dst.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
        else if (cp <= 0xFFFF)
        {
            dst.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            dst.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            dst.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
        else
        {
            dst.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            dst.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            dst.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            dst.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    bool parseString(std::string& out)
    {
        ++pos; // opening '"'
        out.clear();
        while (pos < text.size())
        {
            unsigned char ch = static_cast<unsigned char>(text[pos]);
            if (ch == '"')
            {
                ++pos;
                return true;
            }
            if (ch < 0x20)
                return fail("control character in a string");
            if (ch != '\\')
            {
                out.push_back(static_cast<char>(ch));
                ++pos;
                continue;
            }

            ++pos;
            if (pos >= text.size())
                return fail("unterminated string");
            char esc = text[pos++];
            switch (esc)
            {
            case '"':
            case '\\':
            case '/':
                out.push_back(esc);
                break;
            case 'b':
                out.push_back('\b');
                break;
            case 'f':
                out.push_back('\f');
                break;
            case 'n':
                out.push_back('\n');
                break;
            case 'r':
                out.push_back('\r');
                break;
            case 't':
                out.push_back('\t');
                break;
            case 'u':
            {
                uint32_t cp = 0;
                if (!parseHex4(cp))
                    return false;
                if (cp >= 0xD800 && cp <= 0xDBFF)
                {
                    if (text.size() - pos < 6 || text[pos] != '\\' || text[pos + 1] != 'u')
                        return fail("lone surrogate");
                    pos += 2;
                    uint32_t lo = 0;
                    if (!parseHex4(lo))
                        return false;
                    if (lo < 0xDC00 || lo > 0xDFFF)
                        return fail("bad surrogate pair");
                    cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
                }
                else if (cp >= 0xDC00 && cp <= 0xDFFF)
                {
                    return fail("lone surrogate");
                }
                appendUtf8(out, cp);
                break;
            }
            default:
                return fail("bad escape");
            }
        }
        return fail("unterminated string");
    }

    bool parseNumber(double& out)
    {
        size_t start = pos;
        if (pos < text.size() && text[pos] == '-')
            ++pos;
        size_t digitsStart = pos;
        while (pos < text.size())
        {
            char c = text[pos];
            if ((c >= '0' && c <= '9') || c == '.' || c == 'e' || c == 'E' || c == '+' || c == '-')
                ++pos;
            else
                break;
        }
        if (pos == digitsStart)
            return fail("bad number");
        std::string slice = text.substr(start, pos - start);
        char* end         = nullptr;
        out               = std::strtod(slice.c_str(), &end);
        if (!end || end != slice.c_str() + slice.size())
            return fail("bad number");
        return true;
    }

    bool parseArray(Value& out)
    {
        out.type = Value::Type::Array;
        ++pos; // '['
        skipWs();
        if (pos < text.size() && text[pos] == ']')
        {
            ++pos;
            return true;
        }
        while (true)
        {
            Value elem;
            if (!parseValue(elem))
                return false;
            out.a.push_back(std::move(elem));
            skipWs();
            if (pos >= text.size())
                return fail("expected , or ]");
            if (text[pos] == ']')
            {
                ++pos;
                return true;
            }
            if (text[pos] != ',')
                return fail("expected , or ]");
            ++pos;
            skipWs();
        }
    }

    bool parseObject(Value& out)
    {
        out.type = Value::Type::Object;
        ++pos; // '{'
        skipWs();
        if (pos < text.size() && text[pos] == '}')
        {
            ++pos;
            return true;
        }
        while (true)
        {
            if (pos >= text.size() || text[pos] != '"')
                return fail("expected a key");
            std::string key;
            if (!parseString(key))
                return false;
            skipWs();
            if (pos >= text.size() || text[pos] != ':')
                return fail("expected :");
            ++pos;
            skipWs();
            Value val;
            if (!parseValue(val))
                return false;
            out.o.emplace_back(std::move(key), std::move(val));
            skipWs();
            if (pos >= text.size())
                return fail("expected , or }");
            if (text[pos] == '}')
            {
                ++pos;
                return true;
            }
            if (text[pos] != ',')
                return fail("expected , or }");
            ++pos;
            skipWs();
        }
    }

    bool parseValue(Value& out)
    {
        if (depth >= 64)
            return fail("nested too deeply");
        ++depth;

        bool ok = false;
        if (pos >= text.size())
        {
            fail("unexpected end");
        }
        else
        {
            char c = text[pos];
            if (c == 'n')
            {
                if (matchLiteral("null", 4))
                {
                    out.type = Value::Type::Null;
                    ok       = true;
                }
            }
            else if (c == 't')
            {
                if (matchLiteral("true", 4))
                {
                    out.type = Value::Type::Bool;
                    out.b    = true;
                    ok       = true;
                }
            }
            else if (c == 'f')
            {
                if (matchLiteral("false", 5))
                {
                    out.type = Value::Type::Bool;
                    out.b    = false;
                    ok       = true;
                }
            }
            else if (c == '"')
            {
                out.type = Value::Type::String;
                ok       = parseString(out.s);
            }
            else if (c == '[')
            {
                ok = parseArray(out);
            }
            else if (c == '{')
            {
                ok = parseObject(out);
            }
            else
            {
                out.type = Value::Type::Number;
                ok       = parseNumber(out.n);
            }
        }

        --depth;
        return ok;
    }
};

} // namespace

const Value& Value::operator[](const std::string& key) const
{
    if (type != Type::Object)
        return nullSentinel();
    for (const auto& entry : o)
    {
        if (entry.first == key)
            return entry.second;
    }
    return nullSentinel();
}

const Value& Value::operator[](size_t index) const
{
    if (type != Type::Array || index >= a.size())
        return nullSentinel();
    return a[index];
}

bool Value::has(const std::string& key) const
{
    return &((*this)[key]) != &nullSentinel();
}

bool Value::isNull() const
{
    return type == Type::Null;
}

std::string Value::str(const std::string& def) const
{
    return type == Type::String ? s : def;
}

double Value::num(double def) const
{
    return type == Type::Number ? n : def;
}

bool Value::truthy() const
{
    switch (type)
    {
    case Type::Bool:
        return b;
    case Type::Number:
        return n != 0.0;
    case Type::String:
        return !s.empty();
    case Type::Array:
        return !a.empty();
    case Type::Object:
        return !o.empty();
    default:
        return false;
    }
}

size_t Value::size() const
{
    if (type == Type::Array)
        return a.size();
    if (type == Type::Object)
        return o.size();
    return 0;
}

bool parse(const std::string& text, Value& out, std::string* error)
{
    Parser parser(text);
    if (parser.run(out))
        return true;
    if (error)
        *error = parser.error();
    return false;
}

} // namespace o2n::gui::json
