// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 - present Mikael Sundell
#pragma once

#include <QColor>
#include <QImage>
#include <QStringList>
#include <array>
#include <memory>
#include <optional>
#include <pxr/base/gf/vec4f.h>
#include <pxr/base/tf/token.h>
#include <pxr/imaging/hgi/hgi.h>
#include <pxr/imaging/hgi/texture.h>
#include <pxr/usd/usd/timeCode.h>

PXR_NAMESPACE_USING_DIRECTIVE
PXR_NAMESPACE_OPEN_SCOPE
class UsdGeomCamera;
PXR_NAMESPACE_CLOSE_SCOPE

namespace stageviz {

class ColorTransformPrivate;

/**
 * @brief Identifies the scene-linear RGB primaries of a renderer's output.
 */
enum class RenderingSpace { LinearRec709, ACEScg };

/**
 * @brief Returns the canonical USD token for a scene-linear rendering space.
 */
TfToken
renderingSpaceToken(RenderingSpace space);

/**
 * @brief Parses a supported USD working-space token or legacy alias.
 *
 * An empty token uses Linear Rec.709. Unsupported tokens return no value.
 */
std::optional<RenderingSpace>
parseRenderingSpace(const TfToken& token);

/**
 * @brief Returns the standard red, green, blue and white point xy coordinates in that order.
 */
std::array<float, 8>
renderingSpaceChromaticities(RenderingSpace space);

/**
 * @brief Display settings for scene-linear renderer output and an sRGB display.
 */
struct ColorManagementSettings {
    float exposure = 0.0f;
    float gamma = 1.0f;
    QString view = QStringLiteral("Un-tone-mapped");
    float cameraExposure = 1.0f;
    RenderingSpace renderingSpace = RenderingSpace::LinearRec709;

    bool operator==(const ColorManagementSettings& other) const
    {
        return exposure == other.exposure && gamma == other.gamma && view == other.view
               && cameraExposure == other.cameraExposure && renderingSpace == other.renderingSpace;
    }
};

/**
 * @brief Decodes one sRGB channel to its linear Rec.709 value.
 */
float
srgbToLinear(float value);

/**
 * @brief Encodes one linear Rec.709 channel as sRGB without clipping it.
 */
float
linearToSrgb(float value);

/**
 * @brief Converts an sRGB picker color to the renderer's linear space and preserves alpha.
 */
GfVec4f
renderingColorFromSrgb(const QColor& color, RenderingSpace space);

/**
 * @brief Previews an sRGB picker color through the complete scene display transform.
 *
 * Returns an invalid color if the display transform fails.
 */
QColor
displayColorFromSrgb(const QColor& color, const ColorManagementSettings& settings);

/**
 * @brief Returns a scene camera's linear exposure multiplier, with neutral exposure for invalid values.
 */
float
cameraExposureScale(const UsdGeomCamera& camera, UsdTimeCode time);

/**
 * @brief Returns views from Stageviz's bundled OCIO configuration for the sRGB display.
 */
QStringList
colorManagementViews();

/**
 * @brief Returns the pinned built-in OCIO configuration used by the viewport.
 */
QString
colorManagementConfig();

/**
 * @brief Converts premultiplied floating-point linear RGBA to a display swatch.
 *
 * Uses the selected OCIO view with neutral exposure and gamma, preserving alpha.
 * Returns a null image for unsupported input formats or a failed transform.
 */
QImage
colorManagementImage(const QImage& linear, const QString& view);

/**
 * @brief Applies viewport exposure, OCIO view and gamma to a floating-point image on the CPU.
 *
 * Input is scene-linear premultiplied RGBA32F. Output is premultiplied 8-bit RGBA.
 */
QImage
colorManagementImage(const QImage& linear, const ColorManagementSettings& settings);

/**
 * @brief Applies OCIO's generated GPU processor with cached Hgi shader and LUT resources.
 *
 * The alpha channel is preserved. Raw bypasses the view transform while retaining
 * exposure and viewing gamma. The caller owns the Hgi and input/output textures.
 */
class ColorTransform final {
public:
    /**
     * @brief Creates a transform for a caller-owned graphics interface.
     */
    explicit ColorTransform(Hgi* hgi);

    /**
     * @brief Releases cached shader, textures and samplers before Hgi destruction.
     */
    ~ColorTransform();

    /**
     * @brief Prepares a view processor, reusing resources for adjustment-only changes.
     */
    bool prepare(const ColorManagementSettings& settings, HgiFormat format);

    /**
     * @brief Transforms premultiplied color into a distinct output texture.
     */
    void draw(const HgiTextureHandle& input, const HgiTextureHandle& output, const ColorManagementSettings& settings);

private:
    std::unique_ptr<ColorTransformPrivate> p;
};

}  // namespace stageviz
