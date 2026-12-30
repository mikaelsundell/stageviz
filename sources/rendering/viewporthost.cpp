// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell
// https://github.com/mikaelsundell/stageviz

#include "viewporthost.h"

namespace stageviz {

bool
ViewportHost::projectGuideToScreen(const GfVec3d& world, QPointF& screen)
{
    return projectWorldToScreen(world, screen);
}

}  // namespace stageviz
