// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 - present Mikael Sundell

#pragma once

#include <pxr/base/gf/camera.h>
#include <pxr/base/gf/range3d.h>

namespace stageviz::cameraNavigation {

/**
 * @brief Converts viewport pixels to world units at the orbit target.
 */
double
panScale(const pxr::GfCamera& camera, double distance, int viewportHeight);

/**
 * @brief Applies the view camera's dolly curve, including recovery near the target.
 */
double
dollyDistance(double distance, double factor, const pxr::GfRange3d& range);

/**
 * @brief Computes the perspective distance needed to frame world-space bounds.
 */
double
frameDistance(const pxr::GfRange3d& bounds, double fov, double fit, double nearClipping);

}  // namespace stageviz::cameraNavigation
