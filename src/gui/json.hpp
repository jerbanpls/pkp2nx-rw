// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

// The little JSON the engine's lines need: read only.
namespace o2n::gui::json
{

// One value. Asking it for what it is not gives a default, never an error.
class Value
{
  public:
    using List    = std::vector<Value>;
    using Members = std::vector<std::pair<std::string, Value>>; // in the order they came in
    // Null, yes or no, a number, a text, a list, an object.
    std::variant<std::monostate, bool, double, std::string, List, Members> is;

    bool isNull() const;
    bool truthy() const; // in the sense of a script: not null, false, zero or empty
    std::string str(const std::string& def = {}) const; // def: for what is no text
    double num() const; // 0 for what is no number
    const List& list() const;
    const Members& members() const;

    size_t size() const; // of a list or an object
    bool has(const std::string& key) const;
    // Null for what is not there, so questions can go on from it.
    const Value& operator[](size_t index) const;
    const Value& operator[](const std::string& key) const;
};

// Nothing, with `error` set, when the text is not one JSON value.
std::optional<Value> parse(const std::string& text, std::string* error = nullptr);

} // namespace o2n::gui::json
