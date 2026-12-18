#pragma once
#include "swupd_key.h"

#ifdef PKP_RELEASE_ONLY
static constexpr auto &evidenceKey = updateProdKey;
#else
// Native tests supply a disposable verification header.
static constexpr auto &evidenceKey = updateKey;
#endif
