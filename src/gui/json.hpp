// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include <string>
#include <utility>
#include <vector>

// The little JSON the engine's lines need: read only.
namespace o2n::gui::json
{

// One value. Asking it for what it is not gives a default, never an error.
struct Value
{
    enum class Type
    {
        Null,
        Bool,
        Number,
        String,
        Array,
        Object,
    };

    // What it is, and the member that then holds it.
    Type type = Type::Null;
    std::string s;
    double n = 0.0;
    bool b   = false;
    // An object's members keep the order they came in.
    std::vector<std::pair<std::string, Value>> o;
    std::vector<Value> a;

    bool isNull() const;
    bool truthy() const;
    std::string str(const std::string& def = "") const;
    double num(double def = 0.0) const;

    size_t size() const;
    bool has(const std::string& key) const;
    const Value& operator[](size_t index) const;
    const Value& operator[](const std::string& key) const;
};

// False with `error` set when the text is not one JSON value.
bool parse(const std::string& text, Value& out, std::string* error = nullptr);

} // namespace o2n::gui::json
