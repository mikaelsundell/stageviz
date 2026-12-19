// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 - present Mikael Sundell

#include "cameranavigation.h"
#include <algorithm>
#include <cmath>
#include <pxr/base/gf/frustum.h>
#include <pxr/base/gf/math.h>

namespace stageviz::cameraNavigation {

double
panScale(const pxr::GfCamera& camera, double distance, int viewportHeight)
{
    if (viewportHeight <= 0)
        return 0.0;
    const auto window = camera.GetFrustum().GetWindow().GetSize();
    return window[1] * (camera.GetProjection() == pxr::GfCamera::Orthographic ? 1.0 : distance) / viewportHeight;
}

double
dollyDistance(double distance, double factor, const pxr::GfRange3d& range)
{
    if (!std::isfinite(factor) || factor <= 0.0)
        return distance;

    double next = distance * factor;
    if (factor > 1.0 && distance < 2.0 && !range.IsEmpty()) {
        const auto size = range.GetSize();
        const double extent = std::max({ size[0], size[1], size[2] });
        if (std::isfinite(extent) && extent > 0.0)
            next = distance + std::min(extent / 25.0, factor);
    }
    return std::isfinite(next) ? std::max(0.01, next) : distance;
}

double
frameDistance(const pxr::GfRange3d& bounds, double fov, double fit, double nearClipping)
{
    if (bounds.IsEmpty())
        return 0.0;
    const auto size = bounds.GetSize();
    const double extent = std::max({ size[0], size[1], size[2] });
    if (!std::isfinite(extent) || extent <= 0.0)
        return 0.0;

    const double halfAngle = std::isfinite(fov) && fov > 0.0 ? fov * 0.5 : 0.5;
    const double tangent = std::tan(pxr::GfDegreesToRadians(halfAngle));
    if (!std::isfinite(tangent) || tangent <= 0.0)
        return 0.0;
    const double margin = extent * fit * 0.5;
    const double distance = margin / tangent;
    if (!std::isfinite(distance))
        return 0.0;
    return distance < nearClipping + extent * 0.5 ? nearClipping + margin : distance;
}

}  // namespace stageviz::cameraNavigation
