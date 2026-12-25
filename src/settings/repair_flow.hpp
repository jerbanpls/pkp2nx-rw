// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// What the repair screen says and does, apart from how it is shown.
#pragma once

#include "repair_view.hpp"
#include "rescue.hpp"

namespace o2n::repair
{

class Flow
{
  public:
    // Looks at the card. Nothing is changed.
    explicit Flow(const swupd::Paths& on);

    const Words& words() const { return now; }
    bool canRepair() const { return !now.hold.empty(); }
    // To be shown while repair() works.
    static Words working();
    void repair();

  private:
    void look();
    void say(Words::Face face, const std::string& title, const std::string& body);

    const swupd::Paths paths;
    swupd::Scan found{};
    Words now;
};

} // namespace o2n::repair
