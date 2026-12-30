// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 - present Mikael Sundell

#pragma once

#include "command.h"
#include <QString>
#include <pxr/base/gf/camera.h>
#include <pxr/usd/sdf/path.h>
#include <pxr/usd/usd/timeCode.h>

namespace stageviz {

/**
 * @brief Creates a USD camera initialized from a world-space view.
 */
Command
newCameraPath(const pxr::SdfPath& parent, const QString& name, const pxr::GfCamera& camera, pxr::UsdTimeCode time);

/**
 * @brief Authors a viewport camera move and any changed projection properties as one command.
 */
Command
editCamera(const pxr::SdfPath& path, const pxr::GfCamera& before, const pxr::GfCamera& after, pxr::UsdTimeCode time);

}  // namespace stageviz
