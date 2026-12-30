// SPDX-License-Identifier: GPL-3.0-or-later
// What's Missing (Testing tab, off by default): a tab in the game's Settings that names what the save still lacks. It only reads.
#pragma once
#include "core/pkp_feature.h"
#include "core/pkp_settings.h"

namespace nxrt::games::pkp {

extern const Feature kMissingFeature;   // no hooks: the Settings screen shows missing_tab() (pkp_options_model.h)

namespace missing {
inline bool on() { return settings::get_bool(settings::Key::Testing) && settings::get_bool(settings::Key::Missing); }
}  // namespace missing

}  // namespace nxrt::games::pkp
