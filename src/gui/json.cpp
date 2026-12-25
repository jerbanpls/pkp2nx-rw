// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "json.hpp"

#include <charconv>
#include <cstdlib>
#include <string_view>
#include <utility>

using namespace o2n::gui::json;

namespace
{

// What asking for something that is not there gives.
template <typename T>
const T& none()
{
    static const T empty{};
    return empty;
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

    template <typename T>
    bool word(Value& v, std::string_view name, T meaning)
    {
        if (rest.substr(0, name.size()) != name)
            return fail("unknown word");
        rest.remove_prefix(name.size());
        v.is = meaning;
        return true;
    }

    // Reads one value; of a list or an object only that it begins.
    bool value(Value& v)
    {
        if (open.size() == DEEPEST)
            return fail("too many lists and objects inside each other");
        if (rest.empty())
            return fail("the text ends where a value belongs");
        switch (rest.front())
        {
        case 'n': return word(v, "null", std::monostate{});
        case 't': return word(v, "true", true);
        case 'f': return word(v, "false", false);
        case '"': return text(v.is.emplace<std::string>());
        case '[': v.is.emplace<Value::List>(); return begin(v);
        case '{': v.is.emplace<Value::Members>(); return begin(v);
        default: return number(v.is.emplace<double>());
        }
    }

    bool begin(Value& v)
    {
        rest.remove_prefix(1);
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
            auto* const list = std::get_if<Value::List>(&open.back()->is);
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
            return list ? &list->emplace_back() : member(std::get<Value::Members>(open.back()->is));
        }
        return nullptr;
    }

    Value* member(Value::Members& object)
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
                return &object.emplace_back(std::move(key), Value{}).second;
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
            return fail("not a number");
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
                return fail("a control character that is not escaped");
            if (rest.size() < 2)
                return fail("a string without its closing quote");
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
            return fail("\\u with fewer than four digits");
        const char* const end = rest.data() + 4;
        if (std::from_chars(rest.data(), end, code, 16).ptr != end)
            return fail("\\u with something else than hex digits");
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
            return fail("a low surrogate without a high one");
        if (kind == 0x36)
        {
            if (rest.size() < 6 || rest.substr(0, 2) != "\\u")
                return fail("a high surrogate without a low one");
            rest.remove_prefix(2);
            if (!unit(low))
                return false;
            if (low >> 10 != 0x37)
                return fail("a high surrogate before something else");
            code = 0x10000 + ((code & 0x3FF) << 10) + (low & 0x3FF);
        }
        appendUtf8(out, code);
        return true;
    }
};

} // namespace

const Value& Value::operator[](const std::string& key) const
{
    for (const auto& [name, value] : members())
        if (name == key)
            return value;
    return none<Value>();
}

const Value& Value::operator[](size_t index) const
{
    return index < list().size() ? list()[index] : none<Value>();
}

bool Value::has(const std::string& key) const { return &(*this)[key] != &none<Value>(); }

bool Value::isNull() const { return std::holds_alternative<std::monostate>(is); }

bool Value::truthy() const
{
    if (const bool* yes = std::get_if<bool>(&is))
        return *yes;
    return num() != 0.0 || !str().empty() || size() != 0;
}

std::string Value::str(const std::string& def) const
{
    const auto* text = std::get_if<std::string>(&is);
    return text ? *text : def;
}

double Value::num() const
{
    const double* number = std::get_if<double>(&is);
    return number ? *number : 0.0;
}

const Value::List& Value::list() const
{
    const auto* elements = std::get_if<List>(&is);
    return elements ? *elements : none<List>();
}

const Value::Members& Value::members() const
{
    const auto* named = std::get_if<Members>(&is);
    return named ? *named : none<Members>();
}

// It is one of the two at most.
size_t Value::size() const { return list().size() + members().size(); }

std::optional<Value> o2n::gui::json::parse(const std::string& text, std::string* error)
{
    Value all;
    Reader reader(text);
    if (reader.document(all))
        return all;
    if (error)
        *error = reader.error;
    return std::nullopt;
}
