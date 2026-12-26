// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 - present Mikael Sundell

#pragma once

#include "materialpurpose.h"
#include <QImage>
#include <QList>
#include <QString>
#include <QStringList>
#include <memory>
#include <optional>
#include <pxr/base/vt/dictionary.h>

namespace stageviz {

class Session;

/**
 * @brief An independent Hydra preview of the active Stageviz scene with CPU image readback.
 */
class HydraRenderer final {
public:
    /**
     * @brief Largest supported width or height for an interactive preview.
     */
    static constexpr int maxPreviewDimension = 8192;

    /**
     * @brief Describes a registered renderer without testing its availability.
     */
    struct Plugin {
        QString id;
        QString displayName;
        QString libraryPath;
        int priority = 0;
        bool loaded = false;
    };

    /**
     * @brief Returns registered plugins in Hydra registry priority order.
     *
     * Configure PXR_PLUGINPATH_NAME before starting Stageviz. This method only
     * reads plugin metadata; it does not call IsSupported or load libraries.
     * An empty result is valid when no renderer plugins are registered.
     *
     * @return Renderer identifiers, display names, and library metadata.
     */
    static QList<Plugin> availableRenderers();

    /**
     * @brief Owns a display image copied from the selected renderer output.
     */
    struct Frame {
        QImage image;
        bool converged = false;
    };

    /**
     * @brief Holds original render components and the corresponding display color.
     */
    struct PixelSample {
        QList<double> values;
        QRgb displayColor;
    };

    /**
     * @brief Configures a registered CPU renderer for lazy initialization.
     *
     * @param rendererId Exact Hydra plugin identifier.
     */
    explicit HydraRenderer(const QString& rendererId);

    /**
     * @brief Releases the render delegate and its scene.
     */
    ~HydraRenderer();

    /**
     * @brief Advances the preview using the current stage and viewport camera.
     *
     * Call on the application thread. An empty frame lets the caller retry
     * when scene edits finish or an output buffer first becomes available.
     *
     * @param session Current Stageviz session.
     * @param width Requested preview width.
     * @param height Requested preview height.
     * @param fitResolution Expand the camera framing to fill the requested resolution.
     * @param output Renderer output token.
     * @param channel Preview channel. Unavailable channels fall back to the full output.
     * @param cameraPath Optional authored USD camera override for the active viewport camera.
     * @param settingsPath Optional authored USD RenderSettings prim.
     * @param minSamples Optional RenderMan minimum samples, or zero for the delegate default.
     * @param maxSamples Optional RenderMan maximum samples, or zero for the delegate default.
     * @param allAovs Keep all advertised outputs available for float export.
     * @param background sRGB backdrop for transparent areas of the Beauty preview.
     * @return Owned image and convergence state.
     */
    Frame renderFrame(Session& session, int width, int height, bool fitResolution = false,
                      const QString& output = QStringLiteral("color"), const QString& channel = QStringLiteral("rgb"),
                      const QString& cameraPath = {}, const QString& settingsPath = {}, int minSamples = 0,
                      int maxSamples = 0, bool allAovs = false, QRgb background = qRgb(0, 0, 0));

    /**
     * @brief Sets material binding and geometry purposes independently of the viewport.
     */
    void setPurposes(MaterialPurpose material, bool guides, bool proxy, bool render);

    /**
     * @brief Writes the last beauty buffer as a full-float scene-linear RGBA OpenEXR.
     *
     * @param filename Destination EXR path.
     */
    void saveLinearExr(const QString& filename) const;

    /**
     * @brief Writes the last scene-linear Beauty or the displayed image without viewer overlays.
     *
     * @param filename Destination image path.
     * @param display True to write the color-managed display pixels for the selected output and channel.
     */
    void saveImage(const QString& filename, bool display) const;

    /**
     * @brief Writes raw components of the requested or all active AOVs to a full-float OpenEXR.
     *
     * @param filename Destination EXR path.
     * @param aov Output token, or an empty string for all active outputs.
     */
    void saveAovs(const QString& filename, const QString& aov = {}) const;

    /**
     * @brief Samples the last frame in top-left image coordinates.
     *
     * @return Original AOV components and display color, or no sample outside an available frame.
     */
    std::optional<PixelSample> samplePixel(int x, int y) const;

    /**
     * @brief Pauses or resumes the delegate's background rendering.
     *
     * @return True when the delegate applied the change or has not been initialized.
     */
    bool setPaused(bool paused);

    /**
     * @brief Replaces delegate overrides for the next preview frame.
     *
     * Changing the overrides rebuilds the delegate on the application thread.
     * An empty dictionary restores the delegate defaults.
     */
    void setRendererSettings(const PXR_NS::VtDictionary& settings);

    /**
     * @brief Returns current advertised delegate settings and explicit overrides.
     */
    PXR_NS::VtDictionary rendererSettings() const;

    /**
     * @brief Returns output tokens advertised by the delegate after its first render.
     */
    QStringList availableAovs() const;

    /**
     * @brief Returns the preview channels of the last available output buffer.
     */
    QStringList availableChannels() const;

private:
    class Private;
    std::unique_ptr<Private> p;
};

}  // namespace stageviz
