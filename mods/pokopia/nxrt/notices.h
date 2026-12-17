// SPDX-License-Identifier: GPL-3.0-or-later
// Switch port of nxrt/notices.h: the PC overlay's on-screen messages. The Switch has no overlay: a notice goes to the log.
// Takes C strings (no heap on game threads): call sites that built a std::string pass .c_str() of a fixed buffer instead.
#pragma once
#include "nxrt/log.h"

namespace nxrt::notices {
inline void post(const char* source, const char* text, double = 0) { NXLOG_I("notice", "%s: %s", source, text); }
}  // namespace nxrt::notices
