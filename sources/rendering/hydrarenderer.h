// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 - present Mikael Sundell

#pragma once

#include <QImage>
#include <QList>
#include <QString>
#include <QStringList>
#include <memory>

namespace stageviz {

class Session;

/**
 * @brief An independent CPU Hydra preview of the active Stageviz scene.
 */
class HydraRenderer final {
public:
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
     * @param cameraPath Optional authored USD camera instead of the viewport free camera.
     * @param settingsPath Optional authored USD RenderSettings prim.
     * @return Owned image and convergence state.
     */
    Frame renderFrame(Session& session, int width, int height, bool fitResolution = false,
                      const QString& output = QStringLiteral("color"), const QString& channel = QStringLiteral("rgb"),
                      const QString& cameraPath = {}, const QString& settingsPath = {});

    /**
     * @brief Writes the last beauty buffer as a full-float scene-linear RGBA OpenEXR.
     *
     * @param filename Destination EXR path.
     */
    void saveLinearExr(const QString& filename) const;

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
