// SPDX-License-Identifier: GPL-3.0-or-later
// Daily Checklist (Testing tab, off by default): what is left to do today, on a tab of its own (pkp_options_checklist.cpp). Read only.
#pragma once
#include "core/pkp_feature.h"
#include "core/pkp_settings.h"

namespace nxrt::games::pkp {

extern const Feature kChecklistFeature;

namespace checklist {
inline bool on() { return settings::get_bool(settings::Key::Testing) && settings::get_bool(settings::Key::Checklist); }
}  // namespace checklist

}  // namespace nxrt::games::pkp
