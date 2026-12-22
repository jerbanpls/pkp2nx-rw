// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include <string>
#include <utility>
#include <vector>

namespace o2n::gui::json
{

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

    Type type = Type::Null;
    bool b    = false;
    double n  = 0.0;
    std::string s;
    std::vector<Value> a;
    std::vector<std::pair<std::string, Value>> o;

    const Value& operator[](const std::string& key) const;
    const Value& operator[](size_t index) const;
    bool has(const std::string& key) const;
    bool isNull() const;
    std::string str(const std::string& def = "") const;
    double num(double def = 0.0) const;
    bool truthy() const;
    size_t size() const;
};

bool parse(const std::string& text, Value& out, std::string* error = nullptr);

} // namespace o2n::gui::json
