// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell
// https://github.com/mikaelsundell/stageviz

#pragma once

#include "viewportcapture.h"
#include "viewstate.h"
#include <cstdint>
#include <memory>
#include <ostream>
#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/matrix4f.h>
#include <pxr/base/gf/vec2i.h>
#include <pxr/base/gf/vec4d.h>
#include <pxr/base/gf/vec4f.h>
#include <pxr/base/tf/token.h>
#include <pxr/imaging/hd/rprimCollection.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/imaging/hdx/task.h>
#include <pxr/usd/sdf/path.h>
#include <utility>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE

namespace stageviz {

/**
 * @brief Settings for the shared single-sample scene ID pass.
 *
 * Renders primId + depth once into dedicated non-MSAA Storm buffers.
 * A separate selected-geometry ID/depth pass preserves occluded silhouettes.
 * Comparing its depth with scene depth distinguishes visible and hidden outlines.
 * Single-sample buffers avoid integer MSAA resolve targets on Metal. Picking and outlines disable back-face
 * culling so reversed meshes remain selectable; color capture matches the
 * document culling settings.
 */
struct SceneIdSettings {
    bool enabled = false;
    HdCullStyle cullStyle = HdCullStyleNothing;
    SdfPathVector roots;
    TfTokenVector renderTags;
    HdReprSelector reprSelector = HdReprSelector(HdReprTokens->smoothHull);
    GfVec2i size = GfVec2i(0);
    GfVec4d viewport = GfVec4d(0.0);
    GfMatrix4d viewMatrix = GfMatrix4d(1.0);
    GfMatrix4d projectionMatrix = GfMatrix4d(1.0);
};

/**
 * @brief Identifies a picked drawable, instance, and geometry element.
 */
struct GpuPickResult {
    SdfPath path;
    int32_t primId = -1;
    int32_t instanceId = -1;
    int32_t elementId = -1;
    float depth = 1.0f;
};

struct SelectionProxyTarget {
    SdfPath proxyPath;
    SdfPath prototypeRootPath;
    SdfPath prototypePath;

    bool operator==(const SelectionProxyTarget& other) const
    {
        return proxyPath == other.proxyPath && prototypeRootPath == other.prototypeRootPath
               && prototypePath == other.prototypePath;
    }

    bool operator!=(const SelectionProxyTarget& other) const { return !(*this == other); }
};

struct HydraSelectionRprim {
    SdfPath path;
    bool fullySelected = false;
    std::vector<int32_t> instanceIndices;

    bool operator==(const HydraSelectionRprim& other) const
    {
        return path == other.path && fullySelected == other.fullySelected && instanceIndices == other.instanceIndices;
    }

    bool operator!=(const HydraSelectionRprim& other) const { return !(*this == other); }
};

/**
 * @brief Settings for the screen-space selection outline.
 *
 * Selected scene paths are resolved to Storm drawable and instance IDs.
 * Geometry subsets remain material-binding data on their owning geometry.
 */
struct SelectionOutlineSettings {
    bool enabled = false;
    SdfPathVector paths;
    SdfPathVector leadPaths;
    // Ordinary leaf geometry can use direct render-index lookup. Hierarchy,
    // native instance and proxy paths are resolved by the Hydra mapper.
    SdfPathVector directPaths;
    SdfPathVector leadDirectPaths;
    // Rprim paths produced by Stageviz's USD-to-Hydra selection mapper.
    // When resolved, these already account for native instance prototypes.
    std::vector<HydraSelectionRprim> hydraRprims;
    std::vector<HydraSelectionRprim> leadHydraRprims;
    bool hydraMappingResolved = false;
    bool leadHydraMappingResolved = false;
    std::vector<SelectionProxyTarget> proxyTargets;
    std::vector<SelectionProxyTarget> leadProxyTargets;
    GfVec4f color = GfVec4f(1.0f, 0.82f, 0.0f, 1.0f);
    GfVec4f secondaryColor = GfVec4f(220.0f / 255.0f, 220.0f / 255.0f, 220.0f / 255.0f, 1.0f);
    unsigned int radius = 3;
};

/**
 * @brief Parameters for the Stageviz post-process render task.
 *
 * The task owns Stageviz screen-space effects and the shared scene-ID pass used
 * by selection/capture. Ambient occlusion consumes the beauty depth AOV;
 * selection consumes the scene primId AOV plus a selected-ID lookup texture.
 */
struct RenderTaskParams {
    ViewState::AmbientOcclusionSettings ambientOcclusion;
    ColorManagementSettings colorManagement;
    bool applyColorManagement = false;
    GfVec2i colorSamplePixel = GfVec2i(-1);
    SceneIdSettings sceneIds;
    SelectionOutlineSettings selectionOutline;
    /**
     * @brief Prepares viewport selection resources before the first user selection.
     */
    bool prepareSelection = false;
    bool captureGpuPick = false;
    GfVec2i gpuPickPixel = GfVec2i(-1, -1);
    SdfPathVector gpuPickExcludes;
    bool captureVisible = false;
    bool captureObjects = false;
    bool captureElementId = false;
    GfVec2i captureElementPixel = GfVec2i(-1, -1);

    // Projection matrices for the thorough visible-capture scan. Each matrix
    // represents one narrowed camera tile rendered into the same full-size
    // single-sample primId/depth buffers. An empty list falls back to the
    // already-rendered viewport ID image.
    std::vector<GfMatrix4d> captureProjectionMatrices;
    float nearClip = 0.1f;
    float farClip = 10000.0f;
    bool orthographic = false;
    GfMatrix4f projectionMatrix = GfMatrix4f(1.0f);
    TfToken shaderPath;
    TfToken sceneIdShaderPath;

    bool enabled() const;
};
bool
operator==(const RenderTaskParams& lhs, const RenderTaskParams& rhs);
bool
operator!=(const RenderTaskParams& lhs, const RenderTaskParams& rhs);
std::ostream&
operator<<(std::ostream& out, const RenderTaskParams& params);

/**
 * @brief Hydra/Hgi post-process task used by the Stageviz viewport.
 *
 * The task is backend-independent. Storm renders one dedicated single-sample
 * primId/depth layer; HdxFullscreenShader/Hgi performs AO and outline
 * composition. Visible capture starts with the already-rendered primId image
 * and can then sweep narrowed camera tiles through the same fixed-size ID
 * buffers to detect sub-pixel distant geometry without deep-pick recursion.
 */
class RenderTask final : public HdxTask {
public:
    RenderTask(HdSceneDelegate* delegate, const SdfPath& id);
    ~RenderTask() override;

    void Prepare(HdTaskContext* ctx, HdRenderIndex* renderIndex) override;
    void Execute(HdTaskContext* ctx) override;

    /**
     * @brief Returns and clears the paths captured by the most recent capture request.
     */
    SdfPathVector takeCapturedVisiblePaths();

    /**
     * @brief Returns and clears the result of the most recent GPU pick request.
     */
    GpuPickResult takeGpuPickResult();

    /**
     * @brief Returns and clears the element ID captured at the requested scene-ID pixel.
     */
    int32_t takeCapturedElementId();

    /**
     * @brief Returns and clears the object-ID snapshot from the last capture request.
     */
    ViewportObjectIds takeCapturedObjects();

    /**
     * @brief Returns the latest color sample and clears it.
     */
    ViewportColorSample takeColorSample();

    static const TfToken& token();

protected:
    void _Sync(HdSceneDelegate* delegate, HdTaskContext* ctx, HdDirtyBits* dirtyBits) override;

private:
    class Shader;
    class SceneIdPass;

    RenderTaskParams m_params;
    ViewportColorSample m_colorSample;
    std::unique_ptr<Shader> m_shader;
    std::unique_ptr<SceneIdPass> m_sceneIdPass;
    std::unique_ptr<SceneIdPass> m_selectionIdPass;
    bool m_selectionUsesSceneIds = false;
    bool m_selectionWarmup = false;
    SdfPathVector m_capturedVisiblePaths;
    int32_t m_capturedElementId = -1;
    GpuPickResult m_gpuPickResult;
    ViewportObjectIds m_capturedObjects;
};

}  // namespace stageviz
