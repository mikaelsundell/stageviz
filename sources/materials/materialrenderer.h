// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell
// https://github.com/mikaelsundell/stageviz

#pragma once

#include "materialutils.h"
#include "stageviz.h"
#include <QImage>
#include <QObject>
#include <pxr/base/vt/value.h>
#include <pxr/usd/sdf/layer.h>

namespace stageviz {

class MaterialRendererPrivate;

/**
 * @class MaterialRenderer
 * @brief
 * Persistent renderer for material swatches and interactive previews.
 *
 * MaterialRenderer keeps warm Hydra/Storm render contexts for complete
 * UsdShade and MaterialX networks. Browser swatches are scheduled progressively
 * on an owned graphics worker using a GUI-created offscreen surface. Interactive edits
 * are prioritized ahead of background swatches. Non-structural edits are mirrored
 * through lightweight attribute overrides so the contexts can remain alive.
 */
class MaterialRenderer : public QObject {
    Q_OBJECT
public:
    /**
     * @brief Constructs a material renderer.
     */
    explicit MaterialRenderer(QObject* parent = nullptr);

    /**
     * @brief Releases the renderer and its private render contexts.
     */
    virtual ~MaterialRenderer();

    /**
     * @brief Renders a material from canonical fallback parameters.
     *
     * This path is retained for fallback rendering. Prefer the source-layer
     * overload for complete authored material networks.
     */
    void request(const SdfPath& materialPath, const MaterialParameters& parameters, bool forceRender = false);

    /**
     * @brief Renders the complete authored material network.
     *
     * @param materialPath Material prim to render.
     * @param sourceLayer Compact composed layer containing only this material network.
     * @param forceRender If true, bypass cached render state.
     */
    void request(const SdfPath& materialPath, const SdfLayerRefPtr& sourceLayer, bool forceRender = false);

    /**
     * @brief Renders a uniform, unlit shaderball for an unsupported material.
     *
     * @param materialPath Material prim used to identify the browser swatch.
     */
    void requestPlaceholder(const SdfPath& materialPath);

    /**
     * @brief Renders an interactive preview with one temporary input override.
     *
     * Repeated preview requests are coalesced and rendered through the same warm
     * authored-network context used by final browser swatches.
     *
     * @param materialPath Material prim to render.
     * @param sourceLayer Compact composed layer containing only this material network.
     * @param inputPath Shader input property to override.
     * @param value Temporary preview value.
     */
    void preview(const SdfPath& materialPath, const SdfLayerRefPtr& sourceLayer, const SdfPath& inputPath,
                 const VtValue& value);

    /**
     * @brief Mirrors a committed non-structural attribute edit into the warm contexts.
     */
    void syncAttribute(const SdfPath& inputPath, const VtValue& value);

    /**
     * @brief Clears incremental input overrides after a complete source refresh.
     */
    void clearOverrides();

    /**
     * @brief Invalidates the cached render state for a material.
     */
    void invalidate(const SdfPath& materialPath);

    /**
     * @brief Invalidates a material after its shader-network topology changed.
     *
     * In addition to the rendered image, this drops incremental value overrides
     * associated with the material so the next compact network snapshot becomes
     * the new authoritative state.
     *
     * @param materialPath Material whose active result is invalidated.
     * @param retainCompositions Keep content-keyed images for repeated layer composition switches.
     */
    void invalidateNetwork(const SdfPath& materialPath, bool retainCompositions = false);

    /**
     * @brief
     * Discards queued browser work that is no longer visible or selected.
     *
     * An already running render may finish; it never blocks the GUI thread.
     */
    void retainRequests(const QList<SdfPath>& materialPaths);

    /**
     * @brief Clears renderer state and cached material results.
     */
    void clear();

Q_SIGNALS:
    /**
     * @brief Emitted when cached display images need the current session's OCIO view.
     *
     * Linear renders remain cached. Consumers should request visible swatches;
     * exposure and gamma changes do not emit this signal.
     */
    void colorViewChanged();

    /**
     * @brief Emitted when a material image has been rendered successfully.
     */
    void rendered(const QString& materialPath, const QImage& image);

    /**
     * @brief Emitted when rendering a material fails.
     */
    void error(const QString& materialPath, const QString& message);

private:
    QScopedPointer<MaterialRendererPrivate> p;
};

}  // namespace stageviz
