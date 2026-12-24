// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "json.hpp"

#include <charconv>
#include <cstdlib>
#include <string_view>
#include <utility>

namespace o2n::gui::json
{
namespace
{

// What asking for a missing member or element gives.
const Value& nothing()
{
    static const Value none;
    return none;
}

constexpr size_t DEEPEST = 64; // lists and objects in each other

void appendUtf8(std::string& out, unsigned code)
{
    if (code < 0x80)
    {
        out += static_cast<char>(code);
        return;
    }
    // The first byte says with its high bits how many follow, of six bits each.
    int follow = code < 0x800 ? 1 : code < 0x10000 ? 2 : 3;
    out += static_cast<char>((0xFF80u >> follow) | (code >> (6 * follow)));
    while (follow-- > 0)
        out += static_cast<char>(0x80u | ((code >> (6 * follow)) & 0x3Fu));
}

// Reads without calling itself: the lists and objects that are open are kept in a row, and each
// step gives the place for the next value.
class Reader
{
  public:
    explicit Reader(std::string_view all) : rest(all) {}

    const char* error = nullptr;

    bool document(Value& top)
    {
        top         = Value{};
        Value* here = &top;
        blanks();
        while (here && value(*here))
            here = nextPlace();
        if (error)
            return false;
        blanks();
        return rest.empty() || fail("text after the value");
    }

  private:
    std::string_view rest; // what is not read yet
    std::vector<Value*> open;
    bool begun = false; // the innermost one was opened just now, and has nothing in it

    // The first thing that is wrong is what is told.
    bool fail(const char* why)
    {
        if (!error)
            error = why;
        return false;
    }

    void blanks()
    {
        const size_t n = rest.find_first_not_of(" \t\r\n");
        rest.remove_prefix(n == std::string_view::npos ? rest.size() : n);
    }

    bool take(char c)
    {
        if (rest.empty() || rest.front() != c)
            return false;
        rest.remove_prefix(1);
        return true;
    }

    bool word(Value& v, std::string_view name, Value::Type type, bool b = false)
    {
        if (rest.substr(0, name.size()) != name)
            return fail("unknown word");
        rest.remove_prefix(name.size());
        v.type = type;
        v.b    = b;
        return true;
    }

    // Reads one value; of a list or an object only that it begins.
    bool value(Value& v)
    {
        if (open.size() == DEEPEST)
            return fail("nested too deeply");
        if (rest.empty())
            return fail("unexpected end");
        switch (rest.front())
        {
        case 'n': return word(v, "null", Value::Type::Null);
        case 't': return word(v, "true", Value::Type::Bool, true);
        case 'f': return word(v, "false", Value::Type::Bool);
        case '"': v.type = Value::Type::String; return text(v.s);
        case '[': return begin(v, Value::Type::Array);
        case '{': return begin(v, Value::Type::Object);
        default: v.type = Value::Type::Number; return number(v.n);
        }
    }

    bool begin(Value& v, Value::Type type)
    {
        rest.remove_prefix(1);
        v.type = type;
        open.push_back(&v);
        begun = true;
        return true;
    }

    // Where the next value goes; nullptr after the last one, or when something is wrong. A
    // place stays good: nothing is added beside an open list or object.
    Value* nextPlace()
    {
        while (!open.empty())
        {
            Value& in       = *open.back();
            const bool list = in.type == Value::Type::Array;
            const bool first = std::exchange(begun, false);
            blanks();
            if (take(list ? ']' : '}'))
            {
                open.pop_back();
                continue;
            }
            if (!first && !take(','))
            {
                fail(list ? "expected , or ]" : "expected , or }");
                return nullptr;
            }
            blanks();
            return list ? &in.a.emplace_back() : member(in);
        }
        return nullptr;
    }

    Value* member(Value& object)
    {
        std::string key;
        if (rest.empty() || rest.front() != '"')
            fail("expected a key");
        else if (text(key))
        {
            blanks();
            if (take(':'))
            {
                blanks();
                return &object.o.emplace_back(std::move(key), Value{}).second;
            }
            fail("expected :");
        }
        return nullptr;
    }

    bool number(double& n)
    {
        const std::string all(rest.substr(0, rest.find_first_not_of("0123456789.eE+-")));
        char* end = nullptr;
        n         = std::strtod(all.c_str(), &end);
        if (all.empty() || *end)
            return fail("bad number");
        rest.remove_prefix(all.size());
        return true;
    }

    // Reads from the opening quote to the closing one.
    bool text(std::string& out)
    {
        rest.remove_prefix(1);
        for (;;)
        {
            size_t plain = 0;
            while (plain < rest.size() && rest[plain] != '"' && rest[plain] != '\\' &&
                   static_cast<unsigned char>(rest[plain]) >= 0x20)
                ++plain;
            out += rest.substr(0, plain);
            rest.remove_prefix(plain);
            if (take('"'))
                return true;
            if (!rest.empty() && rest.front() != '\\')
                return fail("control character in a string");
            if (rest.size() < 2)
                return fail("unterminated string");
            const char letter = rest[1];
            rest.remove_prefix(2);
            if (!(letter == 'u' ? unicode(out) : escape(out, letter)))
                return false;
        }
    }

    bool escape(std::string& out, char letter)
    {
        constexpr std::string_view LETTERS = "\"\\/bfnrt", MEANING = "\"\\/\b\f\n\r\t";
        const size_t which = LETTERS.find(letter);
        if (which == std::string_view::npos)
            return fail("bad escape");
        out += MEANING[which];
        return true;
    }

    bool unit(unsigned& code)
    {
        if (rest.size() < 4)
            return fail("short \\u escape");
        const char* const end = rest.data() + 4;
        if (std::from_chars(rest.data(), end, code, 16).ptr != end)
            return fail("bad \\u escape");
        rest.remove_prefix(4);
        return true;
    }

    // What is beyond 16 bits comes as two units: a high surrogate and a low one.
    bool unicode(std::string& out)
    {
        unsigned code = 0, low = 0;
        if (!unit(code))
            return false;
        const unsigned kind = code >> 10;
        if (kind == 0x37)
            return fail("lone surrogate");
        if (kind == 0x36)
        {
            if (rest.size() < 6 || rest.substr(0, 2) != "\\u")
                return fail("lone surrogate");
            rest.remove_prefix(2);
            if (!unit(low))
                return false;
            if (low >> 10 != 0x37)
                return fail("bad surrogate pair");
            code = 0x10000 + ((code & 0x3FF) << 10) + (low & 0x3FF);
        }
        appendUtf8(out, code);
        return true;
    }
};

} // namespace

const Value& Value::operator[](const std::string& key) const
{
    for (const auto& [name, value] : o)
        if (name == key)
            return value;
    return nothing();
}

const Value& Value::operator[](size_t index) const
{
    return index < a.size() ? a[index] : nothing();
}

bool Value::has(const std::string& key) const { return &(*this)[key] != &nothing(); }

bool Value::isNull() const { return type == Type::Null; }

// Arrays and objects count by what they hold (size() is 0 for everything else).
bool Value::truthy() const
{
    const bool yes    = type == Type::Bool && b;
    const bool number = type == Type::Number && n != 0.0;
    const bool text   = type == Type::String && !s.empty();
    return yes || number || text || size() != 0;
}

std::string Value::str(const std::string& def) const { return type == Type::String ? s : def; }

double Value::num(double def) const { return type == Type::Number ? n : def; }

// Only one of the two is ever filled.
size_t Value::size() const { return a.size() + o.size(); }

bool parse(const std::string& text, Value& out, std::string* error)
{
    Reader reader(text);
    const bool good = reader.document(out);
    if (!good && error)
        *error = reader.error;
    return good;
}

} // namespace o2n::gui::json
