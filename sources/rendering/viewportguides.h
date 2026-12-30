// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 - present Mikael Sundell

#pragma once

#include <QList>
#include <QPointF>
#include <QRectF>
#include <QScopedPointer>
#include <pxr/base/gf/range3d.h>
#include <pxr/usd/sdf/path.h>

class QPainter;
PXR_NAMESPACE_USING_DIRECTIVE

namespace stageviz {
class ViewportHost;
class ViewportGuidesPrivate;

/**
 * @brief Draws and picks document light and camera guides without adding USD geometry.
 *
 * Guides are an always-visible editor overlay, excluded from render exports,
 * render geometry bounds, material overrides and viewport color capture. Picks return
 * the original USD prim path, including instance proxies.
 */
class ViewportGuides {
public:
    /**
     * @brief Constructs the guide component for its owning viewport.
     */
    explicit ViewportGuides(ViewportHost& host);

    /**
     * @brief Destroys the component.
     */
    ~ViewportGuides();

    /**
     * @brief Invalidates the cached guide path inventory after a stage resync.
     */
    void invalidate();

    /**
     * @brief Sets the evaluated USD animation time.
     */
    void setTimeCode(double time);

    /**
     * @brief Returns world-space bounds of visible guides under the given paths, or all visible guides.
     */
    GfRange3d framingRange(const QList<SdfPath>& paths) const;

    /**
     * @brief Draws guide shapes using the current camera and selection colors.
     */
    void draw(QPainter& painter);

    /**
     * @brief Returns the nearest guide hit in logical viewport coordinates.
     */
    SdfPath pick(const QPointF& pos);

    /**
     * @brief Returns guide prim paths whose guides intersect a logical sweep rectangle.
     */
    QList<SdfPath> pathsInRect(const QRectF& rect);

private:
    QScopedPointer<ViewportGuidesPrivate> p;
};
}  // namespace stageviz
