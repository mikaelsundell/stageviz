// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell
// https://github.com/mikaelsundell/stageviz

#include "rendertask.h"
#include "perfscope.h"
#include <QScopeGuard>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <pxr/base/gf/vec2i.h>
#include <pxr/base/gf/vec3i.h>
#include <pxr/base/gf/vec4d.h>
#include <pxr/base/gf/vec4f.h>
#include <pxr/base/vt/value.h>
#include <pxr/imaging/hd/aov.h>
#include <pxr/imaging/hd/changeTracker.h>
#include <pxr/imaging/hd/renderIndex.h>
#include <pxr/imaging/hd/renderPass.h>
#include <pxr/imaging/hd/renderPassState.h>
#include <pxr/imaging/hd/rprim.h>
#include <pxr/imaging/hd/sceneDelegate.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/imaging/hd/vtBufferSource.h>
#include <pxr/imaging/hdSt/binding.h>
#include <pxr/imaging/hdSt/renderBuffer.h>
#include <pxr/imaging/hdSt/renderDelegate.h>
#include <pxr/imaging/hdSt/renderPassShader.h>
#include <pxr/imaging/hdSt/renderPassState.h>
#include <pxr/imaging/hdSt/resourceRegistry.h>
#include <pxr/imaging/hdSt/textureUtils.h>
#include <pxr/imaging/hdSt/tokens.h>
#include <pxr/imaging/hdSt/volume.h>
#include <pxr/imaging/hdx/fullscreenShader.h>
#include <pxr/imaging/hdx/pickTask.h>
#include <pxr/imaging/hgi/blitCmds.h>
#include <pxr/imaging/hgi/blitCmdsOps.h>
#include <pxr/imaging/hgi/hgi.h>
#include <pxr/imaging/hgi/shaderFunctionDesc.h>
#include <pxr/imaging/hgi/texture.h>
#include <pxr/imaging/hgi/tokens.h>
#include <pxr/imaging/hio/glslfx.h>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE

namespace stageviz {

namespace {

    constexpr HgiFormat kAOFormat = HgiFormatFloat16Vec4;
    constexpr int kSpiralTurnCount = 7;
    constexpr unsigned int kMaxSelectionRadius = 4;

    int sampleCount(ViewState::AmbientOcclusionQuality quality)
    {
        switch (quality) {
        case ViewState::AmbientOcclusionLow: return 8;
        case ViewState::AmbientOcclusionMedium: return 16;
        case ViewState::AmbientOcclusionUltra: return 32;
        case ViewState::AmbientOcclusionHigh:
        default: return 24;
        }
    }

    struct RawConstants {
        GfVec4f clipInfo = GfVec4f(0.0f);
        GfVec4f projInfo = GfVec4f(0.0f);
        GfVec2i screenSize = GfVec2i(1);
        float contactAmount = 1.0f;
        float contactRadius = 8.0f;
        float broadAmount = 0.4f;
        float broadRadius = 48.0f;
        float normalBias = 0.04f;
        float falloff = 2.0f;
        float contrast = 0.5f;
        int sampleCount = 24;
        int spiralTurnCount = kSpiralTurnCount;
        int prefilterEnabled = 1;
        int orthographic = 0;
    };

    struct BlurConstants {
        GfVec2i screenSize = GfVec2i(1);
        GfVec2i offset = GfVec2i(1, 0);
        float edgeSharpness = 1.0f;
        float blurRadius = 8.0f;
        float padding0 = 0.0f;
        float padding1 = 0.0f;
    };

    struct CompositeConstants {
        GfVec2i screenSize = GfVec2i(1);
        int debugMode = 0;
        int padding0 = 0;
    };

    struct SelectionConstants {
        GfVec4f color = GfVec4f(1.0f);
        GfVec4f secondaryColor = GfVec4f(1.0f);
        GfVec2i screenSize = GfVec2i(1);
        GfVec2i selectedMaskSize = GfVec2i(1);
        GfVec2i selectedInstanceMaskSize = GfVec2i(1);
        int selectedMaskCapacity = 0;
        int selectedInstancePairCount = 0;
        int radius = 3;
        float softnessStrength = 0.0f;
        float softnessFalloff = 0.0f;
        float padding0 = 0.0f;
        float padding1 = 0.0f;
    };

    HgiShaderFunctionTextureDesc textureDesc(const char* name, uint32_t bindIndex, HgiFormat format)
    {
        HgiShaderFunctionTextureDesc desc;
        desc.nameInShader = name;
        desc.bindIndex = bindIndex;
        desc.dimensions = 2;
        desc.format = format;
        return desc;
    }

    HgiShaderFunctionDesc baseFragmentDesc(const char* debugName)
    {
        HgiShaderFunctionDesc desc;
        desc.debugName = debugName;
        desc.shaderStage = HgiShaderStageFragment;
        HgiShaderFunctionAddStageInput(&desc, "uvOut", "vec2");
        HgiShaderFunctionAddStageOutput(&desc, "hd_FragColor", "vec4");
        return desc;
    }

    HgiShaderFunctionDesc rawDesc(HgiFormat depthFormat)
    {
        HgiShaderFunctionDesc desc = baseFragmentDesc("Stageviz Ambient Occlusion Raw");
        desc.textures.push_back(textureDesc("depthIn", 0, depthFormat));

        HgiShaderFunctionAddConstantParam(&desc, "uClipInfo", "vec4");
        HgiShaderFunctionAddConstantParam(&desc, "uProjInfo", "vec4");
        HgiShaderFunctionAddConstantParam(&desc, "uScreenSize", "ivec2");
        HgiShaderFunctionAddConstantParam(&desc, "uContactAmount", "float");
        HgiShaderFunctionAddConstantParam(&desc, "uContactRadius", "float");
        HgiShaderFunctionAddConstantParam(&desc, "uBroadAmount", "float");
        HgiShaderFunctionAddConstantParam(&desc, "uBroadRadius", "float");
        HgiShaderFunctionAddConstantParam(&desc, "uNormalBias", "float");
        HgiShaderFunctionAddConstantParam(&desc, "uFalloff", "float");
        HgiShaderFunctionAddConstantParam(&desc, "uContrast", "float");
        HgiShaderFunctionAddConstantParam(&desc, "uSampleCount", "int");
        HgiShaderFunctionAddConstantParam(&desc, "uSpiralTurnCount", "int");
        HgiShaderFunctionAddConstantParam(&desc, "uIsPrefilterEnabled", "int");
        HgiShaderFunctionAddConstantParam(&desc, "uIsOrthographic", "int");
        return desc;
    }

    HgiShaderFunctionDesc blurDesc()
    {
        HgiShaderFunctionDesc desc = baseFragmentDesc("Stageviz Ambient Occlusion Blur");
        desc.textures.push_back(textureDesc("aoIn", 0, kAOFormat));

        HgiShaderFunctionAddConstantParam(&desc, "uScreenSize", "ivec2");
        HgiShaderFunctionAddConstantParam(&desc, "uOffset", "ivec2");
        HgiShaderFunctionAddConstantParam(&desc, "uEdgeSharpness", "float");
        HgiShaderFunctionAddConstantParam(&desc, "uBlurRadius", "float");
        HgiShaderFunctionAddConstantParam(&desc, "uPadding0", "float");
        HgiShaderFunctionAddConstantParam(&desc, "uPadding1", "float");
        return desc;
    }

    HgiShaderFunctionDesc compositeDesc(HgiFormat colorFormat)
    {
        HgiShaderFunctionDesc desc = baseFragmentDesc("Stageviz Ambient Occlusion Composite");
        desc.textures.push_back(textureDesc("colorIn", 0, colorFormat));
        desc.textures.push_back(textureDesc("aoIn", 1, kAOFormat));

        HgiShaderFunctionAddConstantParam(&desc, "uScreenSize", "ivec2");
        HgiShaderFunctionAddConstantParam(&desc, "uDebugMode", "int");
        HgiShaderFunctionAddConstantParam(&desc, "uPadding0", "int");
        return desc;
    }

    HgiShaderFunctionDesc selectionDesc(HgiFormat colorFormat, HgiFormat sceneIdFormat)
    {
        HgiShaderFunctionDesc desc = baseFragmentDesc("Stageviz Selection Outline Composite");
        desc.textures.push_back(textureDesc("colorIn", 0, colorFormat));
        desc.textures.push_back(textureDesc("scenePrimIdIn", 1, sceneIdFormat));
        desc.textures.push_back(textureDesc("sceneInstanceIdIn", 2, HgiFormatInt32));
        desc.textures.push_back(textureDesc("selectedIdMaskIn", 3, HgiFormatInt32));
        desc.textures.push_back(textureDesc("selectedInstanceMaskIn", 4, HgiFormatInt32));
        desc.textures.push_back(textureDesc("selectionDepthIn", 5, HgiFormatFloat32));
        desc.textures.push_back(textureDesc("sceneDepthIn", 6, HgiFormatFloat32));

        HgiShaderFunctionAddConstantParam(&desc, "uSelectionColor", "vec4");
        HgiShaderFunctionAddConstantParam(&desc, "uSecondarySelectionColor", "vec4");
        HgiShaderFunctionAddConstantParam(&desc, "uScreenSize", "ivec2");
        HgiShaderFunctionAddConstantParam(&desc, "uSelectedMaskSize", "ivec2");
        HgiShaderFunctionAddConstantParam(&desc, "uSelectedInstanceMaskSize", "ivec2");
        HgiShaderFunctionAddConstantParam(&desc, "uSelectedMaskCapacity", "int");
        HgiShaderFunctionAddConstantParam(&desc, "uSelectedInstancePairCount", "int");
        HgiShaderFunctionAddConstantParam(&desc, "uRadius", "int");
        HgiShaderFunctionAddConstantParam(&desc, "uSoftnessStrength", "float");
        HgiShaderFunctionAddConstantParam(&desc, "uSoftnessFalloff", "float");
        HgiShaderFunctionAddConstantParam(&desc, "uPadding0", "float");
        HgiShaderFunctionAddConstantParam(&desc, "uPadding1", "float");
        return desc;
    }

    HdRprimCollection sceneCollection(SdfPathVector roots, const HdReprSelector& reprSelector)
    {
        if (roots.empty())
            roots.push_back(SdfPath::AbsoluteRootPath());
        SdfPath::RemoveDescendentPaths(&roots);

        HdRprimCollection collection(HdTokens->geometry, reprSelector, SdfPath::AbsoluteRootPath(), false);
        collection.SetRootPaths(roots);
        return collection;
    }

}  // namespace

class RenderTask::Shader {
public:
    explicit Shader(Hgi* value)
        : hgi(value)
        , raw(value, "Stageviz Ambient Occlusion Raw")
        , blur(value, "Stageviz Ambient Occlusion Blur")
        , composite(value, "Stageviz Ambient Occlusion Composite")
        , selection(value, "Stageviz Selection Outline Composite")
        , colorSampler(value, "Stageviz Color Sample")
    {
        HgiDepthStencilState depthState;
        depthState.depthTestEnabled = false;
        depthState.depthWriteEnabled = false;
        raw.SetDepthState(depthState);
        blur.SetDepthState(depthState);
        composite.SetDepthState(depthState);
        selection.SetDepthState(depthState);
        colorSampler.SetDepthState(depthState);
    }

    ~Shader()
    {
        destroyAoTextures();
        destroySelectedMask();
        destroySelectedInstanceMask();
        if (sampleTexture)
            hgi->DestroyTexture(&sampleTexture);
    }

    ViewportColorSample sampleColor(const TfToken& path, const HgiTextureHandle& linear,
                                    const HgiTextureHandle& display, GfVec2i pixel)
    {
        if (!linear || !display || path.IsEmpty())
            return {};
        const auto& input = linear->GetDescriptor();
        if (pixel[0] >= input.dimensions[0] || pixel[1] >= input.dimensions[1])
            return {};
        // Qt coordinates are top-left. OpenGL AOV texels have a bottom-left origin.
        if (hgi->GetAPIName() == HgiTokens->OpenGL)
            pixel[1] = input.dimensions[1] - 1 - pixel[1];

        if (!sampleTexture) {
            HgiTextureDesc desc;
            desc.debugName = "Stageviz Color Sample";
            desc.dimensions = GfVec3i(2, 1, 1);
            desc.format = HgiFormatFloat32Vec4;
            desc.usage = HgiTextureUsageBitsColorTarget;
            sampleTexture = hgi->CreateTexture(desc);
            if (!sampleTexture)
                return {};
        }
        const auto displayFormat = display->GetDescriptor().format;
        if (sampleShaderPath != path || sampleLinearFormat != input.format || sampleDisplayFormat != displayFormat) {
            auto desc = baseFragmentDesc("Stageviz Color Sample");
            desc.textures.push_back(textureDesc("linearIn", 0, input.format));
            desc.textures.push_back(textureDesc("displayIn", 1, displayFormat));
            HgiShaderFunctionAddConstantParam(&desc, "uSamplePixel", "ivec2");
            colorSampler.SetProgram(path, TfToken("Render::ColorSample"), desc);
            sampleShaderPath = path;
            sampleLinearFormat = input.format;
            sampleDisplayFormat = displayFormat;
        }
        colorSampler.BindTextures({ linear, display });
        colorSampler.SetShaderConstants(sizeof(pixel), &pixel);
        colorSampler.Draw(sampleTexture, HgiTextureHandle());

        size_t bytes = 0;
        const auto buffer = HdStTextureUtils::HgiTextureReadback<float>(hgi, sampleTexture, &bytes);
        const auto* rgba = buffer.get();
        if (!rgba || bytes < 8 * sizeof(float))
            return {};
        const auto channel = [](float value) {
            return std::isnan(value) ? 0 : qRound(std::clamp(value, 0.0f, 1.0f) * 255.0f);
        };
        return { GfVec4f(rgba[0], rgba[1], rgba[2], rgba[3]),
                 QColor(channel(rgba[4]), channel(rgba[5]), channel(rgba[6])) };
    }

    void destroyAoTextures()
    {
        if (!hgi)
            return;
        if (aoA)
            hgi->DestroyTexture(&aoA);
        if (aoB)
            hgi->DestroyTexture(&aoB);
        aoSize = GfVec2i(0);
    }

    void destroySelectedMask()
    {
        if (hgi && selectedIdMask)
            hgi->DestroyTexture(&selectedIdMask);
        selectedMaskSize = GfVec2i(0);
        selectedMaskCapacity = 0;
        selectedIds.clear();
        selectedLeadIds.clear();
    }

    void destroySelectedInstanceMask()
    {
        if (hgi && selectedInstanceMask)
            hgi->DestroyTexture(&selectedInstanceMask);
        selectedInstanceMaskSize = GfVec2i(0);
        selectedInstancePairs.clear();
        selectedLeadInstancePairs.clear();
        selectedInstancePairCount = 0;
    }

    bool uploadMask(HgiTextureHandle& texture, const GfVec2i& size, const std::vector<int32_t>& texels,
                    const char* name)
    {
        if (!texture || texture->GetDescriptor().dimensions != GfVec3i(size[0], size[1], 1)) {
            PerfScope scope("selection.mask.create");
            if (texture)
                hgi->DestroyTexture(&texture);
            HgiTextureDesc desc;
            desc.debugName = name;
            desc.type = HgiTextureType2D;
            desc.dimensions = GfVec3i(size[0], size[1], 1);
            desc.layerCount = 1;
            desc.mipLevels = 1;
            desc.sampleCount = HgiSampleCount1;
            desc.format = HgiFormatInt32;
            desc.usage = HgiTextureUsageBitsShaderRead;
            desc.pixelsByteSize = texels.size() * sizeof(int32_t);
            desc.initialData = texels.data();
            texture = hgi->CreateTexture(desc);
            return static_cast<bool>(texture);
        }
        HgiTextureCpuToGpuOp upload;
        upload.cpuSourceBuffer = texels.data();
        upload.bufferByteSize = texels.size() * sizeof(int32_t);
        upload.gpuDestinationTexture = texture;
        HgiBlitCmdsUniquePtr blit = hgi->CreateBlitCmds();
        blit->CopyTextureCpuToGpu(upload);
        hgi->SubmitCmds(blit.get());
        return true;
    }

    bool ensureSelectedInstanceMask(const std::vector<std::pair<int32_t, int32_t>>& pairs,
                                    const std::vector<std::pair<int32_t, int32_t>>& leadPairs, int minimumPairs = 0)
    {
        if (!hgi)
            return false;
        const size_t capacity = static_cast<size_t>(selectedInstanceMaskSize[0]) * selectedInstanceMaskSize[1];
        const size_t required = std::max(size_t(1), std::max(pairs.size(), static_cast<size_t>(minimumPairs))) * 3;
        if (selectedInstanceMask && capacity >= required && selectedInstancePairs == pairs
            && selectedLeadInstancePairs == leadPairs)
            return true;

        // Keep capacity across deselection. Pad the final row so the upload
        // always covers the entire texture, including multi-row pair tables.
        const size_t count = std::max(capacity, required);
        const int width = static_cast<int>(std::min(size_t(4096), count));
        const int height = static_cast<int>((count + width - 1) / width);
        const GfVec2i size(width, height);
        std::vector<int32_t> texels(static_cast<size_t>(width) * height, 0);
        for (size_t i = 0; i < pairs.size(); ++i) {
            texels[i * 3] = pairs[i].first;
            texels[i * 3 + 1] = pairs[i].second;
            texels[i * 3 + 2] = std::binary_search(leadPairs.begin(), leadPairs.end(), pairs[i]) ? 2 : 1;
        }
        if (!uploadMask(selectedInstanceMask, size, texels, "Stageviz Selected Instance Pairs")) {
            destroySelectedInstanceMask();
            return false;
        }
        selectedInstanceMaskSize = size;
        selectedInstancePairs = pairs;
        selectedLeadInstancePairs = leadPairs;
        selectedInstancePairCount = static_cast<int>(pairs.size());
        return true;
    }

    bool ensureAoTextures(const GfVec2i& newSize)
    {
        if (!hgi || newSize[0] <= 0 || newSize[1] <= 0)
            return false;

        if (aoA && aoB && aoSize == newSize)
            return true;

        destroyAoTextures();

        HgiTextureDesc desc;
        desc.type = HgiTextureType2D;
        desc.dimensions = GfVec3i(newSize[0], newSize[1], 1);
        desc.layerCount = 1;
        desc.mipLevels = 1;
        desc.sampleCount = HgiSampleCount1;
        desc.format = kAOFormat;
        desc.usage = HgiTextureUsageBitsColorTarget | HgiTextureUsageBitsShaderRead;

        desc.debugName = "Stageviz Ambient Occlusion A";
        aoA = hgi->CreateTexture(desc);
        desc.debugName = "Stageviz Ambient Occlusion B";
        aoB = hgi->CreateTexture(desc);

        if (!aoA || !aoB) {
            destroyAoTextures();
            return false;
        }

        aoSize = newSize;
        return true;
    }

    bool ensureSelectedMask(const std::vector<int32_t>& ids, const std::vector<int32_t>& leadIds,
                            int minimumCapacity = 0)
    {
        if (!hgi)
            return false;
        if (selectedIdMask && selectedMaskCapacity >= minimumCapacity && selectedIds == ids
            && selectedLeadIds == leadIds)
            return true;

        const int maxId = ids.empty() ? -1 : *std::max_element(ids.begin(), ids.end());
        const int capacity = std::max({ 1, selectedMaskCapacity, minimumCapacity, maxId + 1 });
        const int width = std::min(4096, capacity);
        const GfVec2i size(width, (capacity + width - 1) / width);
        std::vector<int32_t> mask(static_cast<size_t>(size[0]) * size[1], 0);
        for (int32_t id : ids) {
            if (id >= 0 && id < capacity)
                mask[static_cast<size_t>(id)] = std::binary_search(leadIds.begin(), leadIds.end(), id) ? 2 : 1;
        }
        if (!uploadMask(selectedIdMask, size, mask, "Stageviz Selected PrimId Mask")) {
            destroySelectedMask();
            return false;
        }
        selectedMaskCapacity = capacity;
        selectedMaskSize = size;
        selectedIds = ids;
        selectedLeadIds = leadIds;
        return true;
    }

    bool ensureAoPrograms(const TfToken& path, HgiFormat colorFormat, HgiFormat depthFormat)
    {
        if (path.IsEmpty())
            return false;

        if (aoShaderPath == path && aoColorFormat == colorFormat && aoDepthFormat == depthFormat)
            return true;

        HgiShaderFunctionDesc rawProgram = rawDesc(depthFormat);
        HgiShaderFunctionDesc blurProgram = blurDesc();
        HgiShaderFunctionDesc compositeProgram = compositeDesc(colorFormat);

        raw.SetProgram(path, TfToken("Render::AmbientOcclusion::Raw"), rawProgram);
        blur.SetProgram(path, TfToken("Render::AmbientOcclusion::Blur"), blurProgram);
        composite.SetProgram(path, TfToken("Render::AmbientOcclusion::Composite"), compositeProgram);

        aoShaderPath = path;
        aoColorFormat = colorFormat;
        aoDepthFormat = depthFormat;
        return true;
    }

    bool ensureSelectionProgram(const TfToken& path, HgiFormat colorFormat, HgiFormat sceneIdFormat)
    {
        if (path.IsEmpty())
            return false;

        if (selectionShaderPath == path && selectionColorFormat == colorFormat && this->sceneIdFormat == sceneIdFormat)
            return true;

        PerfScope scope("selection.composite.create");
        HgiShaderFunctionDesc selectionProgram = selectionDesc(colorFormat, sceneIdFormat);
        selection.SetProgram(path, TfToken("Render::Selection::Outline"), selectionProgram);

        selectionShaderPath = path;
        selectionColorFormat = colorFormat;
        this->sceneIdFormat = sceneIdFormat;
        return true;
    }

    std::unordered_map<std::string, std::unique_ptr<ColorTransform>> colorTransforms;
    Hgi* hgi = nullptr;
    HdxFullscreenShader raw;
    HdxFullscreenShader blur;
    HdxFullscreenShader composite;
    HdxFullscreenShader selection;
    HdxFullscreenShader colorSampler;
    HgiTextureHandle sampleTexture;
    TfToken sampleShaderPath;
    HgiFormat sampleLinearFormat = HgiFormatInvalid;
    HgiFormat sampleDisplayFormat = HgiFormatInvalid;

    HgiTextureHandle aoA;
    HgiTextureHandle aoB;
    GfVec2i aoSize = GfVec2i(0);

    HgiTextureHandle selectedIdMask;
    GfVec2i selectedMaskSize = GfVec2i(0);
    int selectedMaskCapacity = 0;
    std::vector<int32_t> selectedIds;
    std::vector<int32_t> selectedLeadIds;

    HgiTextureHandle selectedInstanceMask;
    GfVec2i selectedInstanceMaskSize = GfVec2i(0);
    int selectedInstancePairCount = 0;
    std::vector<std::pair<int32_t, int32_t>> selectedInstancePairs;
    std::vector<std::pair<int32_t, int32_t>> selectedLeadInstancePairs;

    TfToken aoShaderPath;
    HgiFormat aoColorFormat = HgiFormatInvalid;
    HgiFormat aoDepthFormat = HgiFormatInvalid;

    TfToken selectionShaderPath;
    HgiFormat selectionColorFormat = HgiFormatInvalid;
    HgiFormat sceneIdFormat = HgiFormatInvalid;
};

class RenderTask::SceneIdPass {
public:
    explicit SceneIdPass(HdRenderIndex* renderIndex, bool selectionOnly = false)
        : m_renderIndex(renderIndex)
        , m_selectionOnly(selectionOnly)
    {}

    ~SceneIdPass() { cleanup(); }

    bool sync(const SceneIdSettings& settings, const TfToken& sceneIdShaderPath)
    {
        m_settings = settings;

        if (!m_renderIndex || !m_settings.enabled)
            return true;

        if (!dynamic_cast<HdStRenderDelegate*>(m_renderIndex->GetRenderDelegate()))
            return false;

        if (!ensureResources(m_settings.size, sceneIdShaderPath))
            return false;

        configure();
        if (!m_selectionOnly)
            syncMembership(false, 0);
        return true;
    }

    void prepare(HdRenderIndex* renderIndex)
    {
        if (!enabled() || !m_renderPassState)
            return;

        m_renderPassState->SetAovBindings(m_aovBindings);
        m_renderPassState->Prepare(renderIndex->GetResourceRegistry());
    }

    HgiTextureHandle execute()
    {
        if (!enabled() || !m_renderPass || !m_renderPassState)
            return {};

        PerfScope scope(m_selectionOnly ? "selection.id_draw" : "selection.scene_id_draw");
        m_renderPassState->SetAovBindings(m_aovBindings);
        m_renderPass->Execute(m_renderPassState, m_settings.renderTags);
        return textureHandle(0);
    }

    HgiTextureHandle instanceIdTexture() const { return textureHandle(1); }
    HgiTextureHandle elementIdTexture() const { return textureHandle(2); }
    HgiTextureHandle depthTexture() const { return textureHandle(5); }

    int idCapacity()
    {
        refreshRprimPathCache();
        return m_rprimIdCapacity;
    }

    bool needsWarmup(const SceneIdSettings& settings) const
    {
        return !m_warmupValid || m_warmupIndexVersion != m_renderIndex->GetChangeTracker().GetRprimIndexVersion()
               || m_warmupSettings.size != settings.size || m_warmupSettings.roots != settings.roots
               || m_warmupSettings.reprSelector != settings.reprSelector
               || m_warmupSettings.renderTags != settings.renderTags
               || m_warmupSettings.cullStyle != settings.cullStyle;
    }

    void finishWarmup()
    {
        m_warmupSettings = m_settings;
        m_warmupIndexVersion = m_renderIndex->GetChangeTracker().GetRprimIndexVersion();
        m_warmupValid = true;
    }

    bool syncSelection(const SceneIdSettings& settings, SceneIdPass& scene, const std::vector<int32_t>& ids,
                       const std::vector<std::pair<int32_t, int32_t>>& instances, bool warmup)
    {
        const unsigned version = m_renderIndex->GetChangeTracker().GetRprimIndexVersion();
        const bool changed = !m_passSelectionValid || ids != m_passSelectedIds || instances != m_passSelectedInstances
                             || version != m_passIndexVersion;
        if (changed) {
            m_passEntries = instances;
            for (int32_t id : ids)
                m_passEntries.emplace_back(id, -1);
            std::sort(m_passEntries.begin(), m_passEntries.end());
            m_passEntries.erase(std::unique(m_passEntries.begin(), m_passEntries.end()), m_passEntries.end());
            scene.refreshRprimPathCache();
            m_passRoots.clear();
            for (const auto& entry : m_passEntries) {
                const auto found = scene.m_rprimPathsById.find(entry.first);
                if (found != scene.m_rprimPathsById.end()
                    && (m_passRoots.empty() || m_passRoots.back() != found->second))
                    m_passRoots.push_back(found->second);
            }
            SdfPath::RemoveDescendentPaths(&m_passRoots);
            m_passSelectedIds = ids;
            m_passSelectedInstances = instances;
            m_passIndexVersion = version;
            m_passSelectionValid = true;
        }
        SceneIdSettings selectedSettings = settings;
        selectedSettings.roots = warmup ? settings.roots : m_passRoots;
        selectedSettings.enabled = settings.enabled && (warmup || !m_passRoots.empty());
        if (!sync(selectedSettings, scene.m_sceneIdShaderPath))
            return false;
        if (selectedSettings.enabled) {
            const bool filterInstances = !instances.empty() || warmup;
            const int idCapacity = filterInstances ? scene.idCapacity() : 0;
            syncMembership(filterInstances, idCapacity);
        }
        return true;
    }

    // A picking-only collection: exclude previously picked rprims without
    // touching USD visibility, scene indices, or the regular outline ID image.
    GpuPickResult pickAt(const GfVec2i& pixel, const SdfPathVector& excludes)
    {
        GpuPickResult result;
        if (!enabled() || !m_renderPass || !m_renderIndex || m_aovBuffers.size() < 6)
            return result;

        HdRprimCollection pickCollection = sceneCollection(m_settings.roots, m_settings.reprSelector);
        pickCollection.SetExcludePaths(excludes);
        m_renderPass->SetRprimCollection(pickCollection);
        m_renderPass->Sync();
        prepare(m_renderIndex);
        execute();

        auto readInt = [&](size_t slot) -> int32_t {
            HdStRenderBuffer* buffer = m_aovBuffers[slot].get();
            if (!buffer || buffer->GetFormat() != HdFormatInt32 || pixel[0] < 0 || pixel[1] < 0
                || pixel[0] >= static_cast<int>(buffer->GetWidth())
                || pixel[1] >= static_cast<int>(buffer->GetHeight()))
                return -1;
            const auto* values = static_cast<const int32_t*>(buffer->Map());
            if (!values)
                return -1;
            const size_t offset = static_cast<size_t>(pixel[1]) * buffer->GetWidth() + pixel[0];
            const int32_t value = values[offset];
            buffer->Unmap();
            return value;
        };
        result.primId = readInt(0);
        if (result.primId >= 0) {
            result.instanceId = readInt(1);
            result.elementId = readInt(2);
            HdStRenderBuffer* depthBuffer = m_aovBuffers[5].get();
            if (depthBuffer && depthBuffer->GetFormat() == HdFormatFloat32) {
                const auto* depths = static_cast<const float*>(depthBuffer->Map());
                if (depths) {
                    result.depth = depths[static_cast<size_t>(pixel[1]) * depthBuffer->GetWidth() + pixel[0]];
                    depthBuffer->Unmap();
                }
            }
            result.path = resolvePath(result.primId, result.instanceId);
        }

        // Restore collection before the next regular scene-ID render.
        // A pick temporarily overrides the regular collection. Restore it and
        // invalidate the collection cache so the next configure is correct.
        m_renderPass->SetRprimCollection(sceneCollection(m_settings.roots, m_settings.reprSelector));
        m_renderPass->Sync();
        m_collectionValid = false;
        return result;
    }

    int32_t elementIdAt(const GfVec2i& pixel)
    {
        if (m_aovBuffers.size() <= 2 || !m_aovBuffers[2])
            return -1;

        HdStRenderBuffer* buffer = m_aovBuffers[2].get();
        const int width = static_cast<int>(buffer->GetWidth());
        const int height = static_cast<int>(buffer->GetHeight());
        if (width <= 0 || height <= 0 || buffer->GetFormat() != HdFormatInt32 || pixel[0] < 0 || pixel[1] < 0
            || pixel[0] >= width || pixel[1] >= height)
            return -1;

        const auto* values = static_cast<const int32_t*>(buffer->Map());
        if (!values)
            return -1;

        const size_t index = static_cast<size_t>(pixel[1]) * static_cast<size_t>(width) + static_cast<size_t>(pixel[0]);
        const int32_t value = values[index];
        buffer->Unmap();
        return value;
    }

    const std::vector<int32_t>& selectedPrimIds(SdfPathVector paths, SdfPathVector directPaths,
                                                const std::vector<SelectionProxyTarget>& proxyTargets,
                                                const std::vector<HydraSelectionRprim>& hydraRprims,
                                                bool hydraMappingResolved,
                                                std::vector<std::pair<int32_t, int32_t>>* selectedInstances,
                                                bool leadSelection = false)
    {
        auto& cachedPaths = leadSelection ? m_leadSelectedPaths : m_selectedPaths;
        auto& cachedDirectPaths = leadSelection ? m_leadSelectedDirectPaths : m_selectedDirectPaths;
        auto& cachedProxyTargets = leadSelection ? m_leadSelectedProxyTargets : m_selectedProxyTargets;
        auto& cachedHydraRprims = leadSelection ? m_leadSelectedHydraRprims : m_selectedHydraRprims;
        bool& cachedHydraMappingResolved = leadSelection ? m_leadHydraMappingResolved : m_hydraMappingResolved;
        auto& cachedInstancePairs = leadSelection ? m_leadSelectedInstancePairs : m_selectedInstancePairs;
        auto& cachedIds = leadSelection ? m_leadSelectedPrimIds : m_selectedPrimIds;
        unsigned& cachedRprimIndexVersion = leadSelection ? m_leadSelectedRprimIndexVersion
                                                          : m_selectedRprimIndexVersion;
        if (selectedInstances)
            selectedInstances->clear();
        if (!m_renderIndex || paths.empty()) {
            cachedPaths.clear();
            cachedDirectPaths.clear();
            cachedProxyTargets.clear();
            cachedHydraRprims.clear();
            cachedHydraMappingResolved = false;
            cachedInstancePairs.clear();
            cachedIds.clear();
            cachedRprimIndexVersion = std::numeric_limits<unsigned>::max();
            return cachedIds;
        }

        for (SdfPath& path : paths) {
            if (path.IsPropertyPath())
                path = path.GetPrimPath();
        }
        SdfPath::RemoveDescendentPaths(&paths);
        for (SdfPath& path : directPaths) {
            if (path.IsPropertyPath())
                path = path.GetPrimPath();
        }
        SdfPath::RemoveDescendentPaths(&directPaths);

        const unsigned rprimIndexVersion = m_renderIndex->GetChangeTracker().GetRprimIndexVersion();
        if (paths == cachedPaths && directPaths == cachedDirectPaths && proxyTargets == cachedProxyTargets
            && hydraRprims == cachedHydraRprims && hydraMappingResolved == cachedHydraMappingResolved
            && rprimIndexVersion == cachedRprimIndexVersion) {
            if (selectedInstances)
                *selectedInstances = cachedInstancePairs;
            return cachedIds;
        }

        std::vector<int32_t> ids;
        std::vector<std::pair<int32_t, int32_t>> instancePairs;
        std::unordered_set<int32_t> seen;

        auto appendRprim = [&](const SdfPath& path) {
            const HdRprim* rprim = m_renderIndex->GetRprim(path);
            if (!rprim)
                return int32_t(-1);
            const int32_t id = rprim->GetPrimId();
            if (id >= 0 && seen.insert(id).second)
                ids.push_back(id);
            return id;
        };

        auto appendInstancedRprimForScenePath = [&](const SdfPath& scenePath) {
            for (const SdfPath& rprimPath : m_renderIndex->GetRprimIds()) {
                HdSceneDelegate* sceneDelegate = m_renderIndex->GetSceneDelegateForRprim(rprimPath);
                if (!sceneDelegate)
                    continue;
                const SdfPath instancerId = sceneDelegate->GetInstancerId(rprimPath);
                if (instancerId.IsEmpty())
                    continue;
                for (const SdfPath& prototypeId : sceneDelegate->GetInstancerPrototypes(instancerId)) {
                    const VtIntArray indices = sceneDelegate->GetInstanceIndices(instancerId, prototypeId);
                    if (indices.empty())
                        continue;
                    const SdfPathVector scenePaths
                        = sceneDelegate->GetScenePrimPaths(rprimPath, std::vector<int>(indices.begin(), indices.end()));
                    const bool mapsToSelection
                        = std::any_of(scenePaths.begin(), scenePaths.end(), [&](const SdfPath& mappedPath) {
                              if (mappedPath == scenePath)
                                  return true;
                              // A selected scene ancestor also covers instanced
                              // rprims below it. Prototype rprims are not present in
                              // the scene-path subtree, so include them through the
                              // instancer's scene-path mapping.
                              if (mappedPath.HasPrefix(scenePath))
                                  return true;
                              // Depending on the instancer adapter, scene paths
                              // can identify the instance root while the rprim
                              // itself represents a proxy child beneath it.
                              return scenePath.HasPrefix(mappedPath) && scenePath.GetName() == rprimPath.GetName();
                          });
                    if (!mapsToSelection)
                        continue;
                    const HdRprim* rprim = m_renderIndex->GetRprim(rprimPath);
                    if (rprim && rprim->GetPrimId() >= 0 && seen.insert(rprim->GetPrimId()).second) {
                        ids.push_back(rprim->GetPrimId());
                    }
                }
            }
        };

        auto appendPrototypeRprims = [&](const SelectionProxyTarget& target) {
            if (target.prototypeRootPath.IsEmpty() || target.prototypePath.IsEmpty())
                return;

            std::string relativePath = target.prototypePath.MakeRelativePath(target.prototypeRootPath).GetString();
            while (!relativePath.empty() && relativePath.front() == '/')
                relativePath.erase(relativePath.begin());
            if (relativePath.empty())
                return;

            const std::string prototypeRootMarker = "/" + target.prototypeRootPath.GetName() + "/";
            const std::string prototypeMarker = "/UsdNiPrototype/";
            for (const SdfPath& rprimPath : m_renderIndex->GetRprimIds()) {
                const std::string& hydraPath = rprimPath.GetString();
                const size_t rootPosition = hydraPath.find(prototypeRootMarker);
                if (rootPosition == std::string::npos)
                    continue;
                const size_t prototypePosition = hydraPath.find(prototypeMarker, rootPosition);
                if (prototypePosition == std::string::npos)
                    continue;

                const std::string renderedPrimPath = hydraPath.substr(prototypePosition + prototypeMarker.size());
                if (renderedPrimPath != relativePath
                    && (renderedPrimPath.size() <= relativePath.size()
                        || renderedPrimPath.compare(0, relativePath.size(), relativePath) != 0
                        || renderedPrimPath[relativePath.size()] != '/'))
                    continue;

                appendRprim(rprimPath);
            }
        };

        if (hydraMappingResolved) {
            for (const SdfPath& root : directPaths) {
                appendRprim(root);
                for (const SdfPath& child : m_renderIndex->GetRprimSubtree(root))
                    appendRprim(child);
            }

            for (const HydraSelectionRprim& mapped : hydraRprims) {
                const HdRprim* rprim = m_renderIndex->GetRprim(mapped.path);
                const int32_t id = rprim ? rprim->GetPrimId() : -1;
                if (id >= 0) {
                    if (mapped.fullySelected) {
                        if (seen.insert(id).second)
                            ids.push_back(id);
                    }
                    else {
                        for (const int32_t instanceIndex : mapped.instanceIndices) {
                            if (instanceIndex >= 0)
                                instancePairs.emplace_back(id, instanceIndex);
                        }
                    }
                }
            }
        }
        else {
            for (const SdfPath& root : paths) {
                appendRprim(root);
                appendInstancedRprimForScenePath(root);
                const SdfPathVector descendants = m_renderIndex->GetRprimSubtree(root);
                for (const SdfPath& child : descendants)
                    appendRprim(child);
            }

            for (const SelectionProxyTarget& target : proxyTargets)
                appendPrototypeRprims(target);
        }

        std::sort(ids.begin(), ids.end());
        std::sort(instancePairs.begin(), instancePairs.end());
        instancePairs.erase(std::unique(instancePairs.begin(), instancePairs.end()), instancePairs.end());
        cachedPaths = paths;
        cachedDirectPaths = directPaths;
        cachedProxyTargets = proxyTargets;
        cachedHydraRprims = hydraRprims;
        cachedHydraMappingResolved = hydraMappingResolved;
        cachedInstancePairs = std::move(instancePairs);
        cachedIds = ids;
        cachedRprimIndexVersion = rprimIndexVersion;
        if (selectedInstances)
            *selectedInstances = cachedInstancePairs;
        return cachedIds;
    }

    SdfPathVector captureVisiblePaths(const std::vector<GfMatrix4d>& captureProjectionMatrices,
                                      bool includeViewportPass)
    {
        SdfPathVector result;
        if (!enabled() || m_aovBuffers.empty() || !m_aovBuffers[0] || !m_renderIndex)
            return result;

        std::unordered_set<uint64_t> visibleIds;
        visibleIds.reserve(512);

        // Include the normal viewport ID image when it was already needed for
        // selection, or when gridSize=1 requested the quick capture path. A
        // capture-only tiled scan can skip that extra full-view geometry pass.
        if (includeViewportPass)
            appendVisibleIds(visibleIds);

        if (!captureProjectionMatrices.empty()) {
            const SceneIdSettings viewportSettings = m_settings;

            // Reuse the exact same non-MSAA primId/depth allocation for every
            // tile. Only the narrowed projection changes, so memory use stays
            // constant even for a 4x4 or larger thorough scan.
            for (const GfMatrix4d& projectionMatrix : captureProjectionMatrices) {
                m_settings.projectionMatrix = projectionMatrix;
                configure();
                prepare(m_renderIndex);
                if (execute())
                    appendVisibleIds(visibleIds);
            }

            // Restore the viewport camera state before leaving the task. The
            // RenderTask parameters may be unchanged next frame, so relying on
            // a future Sync() to restore this would be incorrect.
            m_settings = viewportSettings;
            configure();
            prepare(m_renderIndex);
        }

        if (visibleIds.empty())
            return result;

        // Use the same origin/instance resolution as color-object snapshots.
        // Prim IDs alone identify propagated prototypes, not the visible USD
        // instance proxy. Resolve each distinct prim/instance pair only once.
        refreshRprimPathCache();

        result.reserve(visibleIds.size());
        for (const uint64_t id : visibleIds) {
            const SdfPath path = resolvePath(int32_t(id >> 32), int32_t(uint32_t(id)));
            if (!path.IsEmpty())
                result.push_back(path);
        }
        std::sort(result.begin(), result.end());
        result.erase(std::unique(result.begin(), result.end()), result.end());
        return result;
    }

    ViewportObjectIds captureObjects()
    {
        ViewportObjectIds result;
        if (!enabled() || m_aovBuffers.size() < 2)
            return result;
        auto* primBuffer = m_aovBuffers[0].get();
        auto* instanceBuffer = m_aovBuffers[1].get();
        if (!primBuffer || !instanceBuffer || primBuffer->GetFormat() != HdFormatInt32
            || instanceBuffer->GetFormat() != HdFormatInt32)
            return result;
        const int width = int(primBuffer->GetWidth());
        const int height = int(primBuffer->GetHeight());
        const auto* prims = static_cast<const int32_t*>(primBuffer->Map());
        const auto* instances = static_cast<const int32_t*>(instanceBuffer->Map());
        auto unmap = qScopeGuard([&]() {
            if (prims)
                primBuffer->Unmap();
            if (instances)
                instanceBuffer->Unmap();
        });
        if (prims && instances) {
            result.size = QSize(width, height);
            result.indices.resize(size_t(width) * height, -1);
            std::unordered_map<uint64_t, int32_t> ids;
            std::map<SdfPath, int32_t> pathIds;
            for (int y = 0; y < height; ++y) {
                for (int x = 0; x < width; ++x) {
                    const size_t source = size_t(height - 1 - y) * width + x;
                    const int32_t primId = prims[source];
                    if (primId < 0)
                        continue;
                    const uint64_t key = (uint64_t(uint32_t(primId)) << 32) | uint32_t(instances[source]);
                    auto it = ids.find(key);
                    if (it == ids.end()) {
                        const SdfPath path = resolvePath(primId, instances[source]);
                        int32_t id = -1;
                        if (!path.IsEmpty()) {
                            const auto inserted = pathIds.emplace(path, int32_t(result.paths.size()));
                            id = inserted.first->second;
                            if (inserted.second)
                                result.paths.append(path);
                        }
                        it = ids.emplace(key, id).first;
                    }
                    result.indices[size_t(y) * width + x] = it->second;
                }
            }
        }
        return result;
    }

    SdfPath resolvePath(int32_t primId, int32_t instanceId)
    {
        refreshRprimPathCache();
        const auto it = m_rprimPathsById.find(primId);
        if (it == m_rprimPathsById.end())
            return {};
        SdfPath path = it->second;

        // Resolve the Hydra rprim and instance ID through the scene
        // index origin data. The legacy scene-delegate mapping below
        // can return the propagated prototype path for native USD
        // instances, which is not a path in the authored stage and
        // therefore cannot select the corresponding outliner item.
        SdfPath delegateId;
        SdfPath instancerId;
        HdxPickHit hit {};
        hit.objectId = it->second;
        hit.instanceIndex = instanceId;
        if (m_renderIndex->GetSceneDelegateAndInstancerIds(it->second, &delegateId, &instancerId)) {
            hit.delegateId = delegateId;
            hit.instancerId = instancerId;
            const SdfPath originPath
                = HdxPrimOriginInfo::FromPickHit(m_renderIndex->GetTerminalSceneIndex(), hit).GetFullPath();
            if (!originPath.IsEmpty())
                path = originPath;
        }

        if (path == it->second) {
            if (HdSceneDelegate* sceneDelegate = m_renderIndex->GetSceneDelegateForRprim(it->second)) {
                // Resolve the scene path through the vectorized
                // instance mapping. The deprecated single-path API
                // can return synthetic propagated-prototype paths.
                const SdfPath instancerId = sceneDelegate->GetInstancerId(it->second);
                if (!instancerId.IsEmpty()) {
                    const SdfPathVector prototypes = sceneDelegate->GetInstancerPrototypes(instancerId);
                    for (const SdfPath& prototypeId : prototypes) {
                        const VtIntArray indices = sceneDelegate->GetInstanceIndices(instancerId, prototypeId);
                        if (indices.empty())
                            continue;
                        std::vector<int> instanceIndices(indices.begin(), indices.end());
                        const SdfPathVector scenePaths = sceneDelegate->GetScenePrimPaths(it->second, instanceIndices);
                        for (size_t i = 0; i < indices.size() && i < scenePaths.size(); ++i) {
                            if (indices[i] == instanceId && !scenePaths[i].IsEmpty()) {
                                path = scenePaths[i];
                                break;
                            }
                        }
                        if (path == it->second && scenePaths.size() == 1 && !scenePaths.front().IsEmpty())
                            path = scenePaths.front();
                        if (path != it->second)
                            break;
                    }
                }
                // Some instancer adapters map the rprim to the instance
                // root. The picked rprim's leaf identifies the proxy
                // child represented by that render primitive.
                if (path != it->second && path.GetName() != it->second.GetName())
                    path = path.AppendChild(TfToken(it->second.GetName()));
            }
        }
        return path;
    }

    bool enabled() const { return m_settings.enabled && m_settings.size[0] > 0 && m_settings.size[1] > 0; }

private:
    void syncMembership(bool filterInstances, int idCapacity)
    {
        const bool unfiltered = !filterInstances;
        auto registry = std::static_pointer_cast<HdStResourceRegistry>(m_renderIndex->GetResourceRegistry());
        static const TfToken membership("stagevizSelection");
        // A dedicated buffer keeps indices independent of aggregation offsets.
        // Membership updates do not create shader variants.
        const bool initialize = !m_membershipRange;
        if (initialize) {
            PerfScope scope("selection.membership.create");
            HdBufferSpecVector specs { HdBufferSpec(membership, HdTupleType { HdTypeInt32, 1 }) };
            m_membershipRange = registry->AllocateSingleBufferArrayRange(HdTokens->drawingShader, specs,
                                                                         HdBufferArrayUsageHintBitsStorage
                                                                             | HdBufferArrayUsageHintBitsSizeVarying);
        }
        if (initialize || unfiltered != m_membershipUnfiltered
            || (!unfiltered && m_membershipEntries != m_passEntries)) {
            const size_t required = unfiltered ? 1 : 1 + m_passEntries.size() * 2;
            const size_t reserved = idCapacity > 0 ? 1 + 2 * static_cast<size_t>(std::max(256, idCapacity)) : 1;
            m_membershipCapacity = std::max({ m_membershipCapacity, required, reserved });
            VtIntArray values(m_membershipCapacity, 0);
            // Both passes share the program. The full scene skips the selection-only alpha and membership tests.
            values[0] = m_selectionOnly ? (unfiltered ? -1 : static_cast<int>(m_passEntries.size())) : -2;
            for (size_t i = 0; !unfiltered && i < m_passEntries.size(); ++i) {
                values[1 + i * 2] = m_passEntries[i].first;
                values[2 + i * 2] = m_passEntries[i].second;
            }
            registry->AddSource(m_membershipRange, std::make_shared<HdVtBufferSource>(membership, VtValue(values)));
            m_membershipEntries = m_passEntries;
            m_membershipUnfiltered = unfiltered;
        }
        auto* state = static_cast<HdStRenderPassState*>(m_renderPassState.get());
        if (!m_membershipBound) {
            state->GetRenderPassShader()->AddBufferBinding(
                HdStBindingRequest(HdStBinding::SSBO, membership, m_membershipRange, false));
            m_membershipBound = true;
        }
    }

    void appendVisibleIds(std::unordered_set<uint64_t>& visibleIds)
    {
        if (m_aovBuffers.size() < 2 || !m_aovBuffers[0] || !m_aovBuffers[1])
            return;

        HdStRenderBuffer* primIdBuffer = m_aovBuffers[0].get();
        HdStRenderBuffer* instanceIdBuffer = m_aovBuffers[1].get();
        const int width = static_cast<int>(primIdBuffer->GetWidth());
        const int height = static_cast<int>(primIdBuffer->GetHeight());
        if (width <= 0 || height <= 0 || primIdBuffer->GetFormat() != HdFormatInt32
            || instanceIdBuffer->GetFormat() != HdFormatInt32)
            return;

        const auto* pixels = static_cast<const int32_t*>(primIdBuffer->Map());
        const auto* instances = static_cast<const int32_t*>(instanceIdBuffer->Map());
        auto unmap = qScopeGuard([&]() {
            if (pixels)
                primIdBuffer->Unmap();
            if (instances)
                instanceIdBuffer->Unmap();
        });
        if (!pixels || !instances)
            return;

        const size_t pixelCount = static_cast<size_t>(width) * static_cast<size_t>(height);
        for (size_t i = 0; i < pixelCount; ++i) {
            if (pixels[i] >= 0)
                visibleIds.insert((uint64_t(uint32_t(pixels[i])) << 32) | uint32_t(instances[i]));
        }
    }

    void refreshRprimPathCache()
    {
        if (!m_renderIndex)
            return;

        const unsigned version = m_renderIndex->GetChangeTracker().GetRprimIndexVersion();
        if (version == m_rprimPathCacheVersion)
            return;

        m_rprimPathsById.clear();
        m_rprimIdCapacity = 0;
        const SdfPathVector& rprimIds = m_renderIndex->GetRprimIds();
        m_rprimPathsById.reserve(rprimIds.size());
        for (const SdfPath& path : rprimIds) {
            const HdRprim* rprim = m_renderIndex->GetRprim(path);
            if (!rprim)
                continue;

            const int32_t id = rprim->GetPrimId();
            if (id >= 0) {
                m_rprimPathsById.emplace(id, path);
                m_rprimIdCapacity = std::max(m_rprimIdCapacity, id + 1);
            }
        }

        m_rprimPathCacheVersion = version;
    }

    bool ensureResources(const GfVec2i& size, const TfToken& sceneIdShaderPath)
    {
        if (size[0] <= 0 || size[1] <= 0 || sceneIdShaderPath.IsEmpty())
            return false;

        if (m_size != size) {
            cleanupBuffers();
            m_size = GfVec2i(0);
        }

        if (m_aovBuffers.empty() && !createBuffers(size))
            return false;

        if (!ensureRenderPass(sceneIdShaderPath))
            return false;

        m_size = size;
        m_sceneIdShaderPath = sceneIdShaderPath;
        return true;
    }

    bool createBuffers(const GfVec2i& size)
    {
        PerfScope scope(m_selectionOnly ? "selection.buffers.create" : "selection.scene_buffers.create");
        auto registry = std::static_pointer_cast<HdStResourceRegistry>(m_renderIndex->GetResourceRegistry());
        if (!registry)
            return false;

        // SceneId.glslfx is the same shallow-pick shader used by Hydra-style
        // picking. Its integer fragment outputs are declared in this order:
        // primId, instanceId, elementId, edgeId, pointId. Keep the bound color
        // AOVs in the exact same order. Binding only primId + elementId causes
        // the second attachment to receive instanceId (normally 0), which is
        // why every face previously appeared to have elementId 0.
        const TfToken aovs[] = { HdAovTokens->primId, HdAovTokens->instanceId, HdAovTokens->elementId,
                                 HdAovTokens->edgeId, HdAovTokens->pointId,    HdAovTokens->depth };
        const char* names[] = { "primId", "instanceId", "elementId", "edgeId", "pointId", "depth" };

        for (size_t i = 0; i < 6; ++i) {
            HdAovDescriptor desc = m_renderIndex->GetRenderDelegate()->GetDefaultAovDescriptor(aovs[i]);

            // The five picking IDs are signed integer render targets. Be
            // explicit because these buffers are single-sample on Metal.
            if (i < 5) {
                desc.format = HdFormatInt32;
                desc.multiSampled = false;
                desc.clearValue = VtValue(int32_t(-1));
            }
            else {
                desc.format = HdFormatFloat32;
                desc.multiSampled = false;
                desc.clearValue = VtValue(1.0f);
            }

            const SdfPath id(std::string(m_selectionOnly ? "/__Stageviz/SelectionIds/" : "/__Stageviz/SceneIds/")
                             + names[i]);
            auto buffer = std::make_unique<HdStRenderBuffer>(registry.get(), id);
            if (!buffer->Allocate(GfVec3i(size[0], size[1], 1), desc.format, false)) {
                cleanupBuffers();
                return false;
            }

            HdRenderPassAovBinding binding;
            binding.aovName = aovs[i];
            binding.renderBufferId = id;
            binding.renderBuffer = buffer.get();
            binding.aovSettings = desc.aovSettings;
            binding.clearValue = desc.clearValue;

            m_aovBuffers.push_back(std::move(buffer));
            m_aovBindings.push_back(binding);
        }
        return true;
    }

    bool ensureRenderPass(const TfToken& sceneIdShaderPath)
    {
        if (!m_renderPass) {
            m_renderPass = m_renderIndex->GetRenderDelegate()->CreateRenderPass(
                m_renderIndex, sceneCollection(m_settings.roots, m_settings.reprSelector));
            if (!m_renderPass)
                return false;
        }

        if (!m_renderPassState || m_sceneIdShaderPath != sceneIdShaderPath) {
            PerfScope scope(m_selectionOnly ? "selection.pass.create" : "selection.scene_pass.create");
            m_renderPassState = m_renderIndex->GetRenderDelegate()->CreateRenderPassState();
            m_membershipBound = false;
            auto* state = dynamic_cast<HdStRenderPassState*>(m_renderPassState.get());
            if (!state)
                return false;

            auto glslfx = std::make_shared<HioGlslfx>(sceneIdShaderPath, HioGlslfxTokens->defVal);
            state->SetRenderPassShader(std::make_shared<HdStRenderPassShader>(glslfx));
        }
        return true;
    }

    void configure()
    {
        auto* state = dynamic_cast<HdStRenderPassState*>(m_renderPassState.get());
        if (!state || !m_renderPass)
            return;

        state->SetStencilEnabled(false);
        state->SetEnableDepthTest(true);
        state->SetEnableDepthMask(true);
        state->SetDepthFunc(HdCmpFuncLEqual);
        state->SetAlphaThreshold(0.0001f);
        state->SetAlphaToCoverageEnabled(false);
        state->SetBlendEnabled(false);
        // HVT's OutlinePrimIdsTask uses HdCullStyleNothing for the same reason:
        // reversed single-sided geometry must still generate an ID silhouette.
        state->SetCullStyle(m_settings.cullStyle);
        state->SetLightingEnabled(false);
        state->SetConservativeRasterizationEnabled(false);
        state->SetMultiSampleEnabled(false);

        const float stepSize = m_renderIndex->GetRenderDelegate()->GetRenderSetting<float>(
            HdStRenderSettingsTokens->volumeRaymarchingStepSize, HdStVolume::defaultStepSize);
        const float stepSizeLighting = m_renderIndex->GetRenderDelegate()->GetRenderSetting<float>(
            HdStRenderSettingsTokens->volumeRaymarchingStepSizeLighting, HdStVolume::defaultStepSizeLighting);
        state->SetVolumeRenderingConstants(stepSize, stepSizeLighting);

        std::vector<GfVec4d> clipPlanes;
        state->SetCameraFramingState(m_settings.viewMatrix, m_settings.projectionMatrix, m_settings.viewport,
                                     clipPlanes);

        // Camera changes only require SetCameraFramingState above. Avoid
        // resetting/synchronizing the Hydra collection on every camera frame.
        const unsigned indexVersion = m_renderIndex->GetChangeTracker().GetRprimIndexVersion();
        if (m_collectionValid && m_settings.roots == m_collectionRoots && m_settings.reprSelector == m_collectionRepr
            && indexVersion == m_collectionIndexVersion)
            return;
        SdfPathVector roots = m_settings.roots;
        if (roots.empty())
            roots.push_back(SdfPath::AbsoluteRootPath());
        SdfPath::RemoveDescendentPaths(&roots);
        if (!m_collectionValid || roots != m_collectionRoots || m_settings.reprSelector != m_collectionRepr
            || indexVersion != m_collectionIndexVersion) {
            m_renderPass->SetRprimCollection(sceneCollection(roots, m_settings.reprSelector));
            m_renderPass->Sync();
            m_collectionRoots = std::move(roots);
            m_collectionRepr = m_settings.reprSelector;
            m_collectionIndexVersion = indexVersion;
            m_collectionValid = true;
        }
    }

    void cleanupBuffers()
    {
        if (m_renderIndex) {
            HdRenderParam* renderParam = m_renderIndex->GetRenderDelegate()->GetRenderParam();
            for (const auto& buffer : m_aovBuffers) {
                if (buffer)
                    buffer->Finalize(renderParam);
            }
        }
        m_aovBuffers.clear();
        m_aovBindings.clear();
    }

    void cleanup()
    {
        cleanupBuffers();
        m_renderPass.reset();
        m_renderPassState.reset();
        m_collectionValid = false;
        m_size = GfVec2i(0);
    }

    HgiTextureHandle textureHandle(size_t index) const
    {
        if (index >= m_aovBindings.size() || !m_aovBindings[index].renderBuffer)
            return {};

        const VtValue resource = m_aovBindings[index].renderBuffer->GetResource(false);
        if (!resource.IsHolding<HgiTextureHandle>())
            return {};
        return resource.UncheckedGet<HgiTextureHandle>();
    }

    HdRenderIndex* m_renderIndex = nullptr;
    bool m_selectionOnly = false;
    bool m_passSelectionValid = false;
    bool m_warmupValid = false;
    unsigned m_warmupIndexVersion = 0;
    SceneIdSettings m_warmupSettings;
    bool m_membershipUnfiltered = false;
    bool m_membershipBound = false;
    size_t m_membershipCapacity = 0;
    HdBufferArrayRangeSharedPtr m_membershipRange;
    std::vector<std::pair<int32_t, int32_t>> m_membershipEntries;
    std::vector<std::pair<int32_t, int32_t>> m_passEntries;
    std::vector<int32_t> m_passSelectedIds;
    std::vector<std::pair<int32_t, int32_t>> m_passSelectedInstances;
    SdfPathVector m_passRoots;
    unsigned m_passIndexVersion = std::numeric_limits<unsigned>::max();
    SceneIdSettings m_settings;
    HdRenderPassSharedPtr m_renderPass;
    HdRenderPassStateSharedPtr m_renderPassState;
    std::vector<std::unique_ptr<HdStRenderBuffer>> m_aovBuffers;
    HdRenderPassAovBindingVector m_aovBindings;
    GfVec2i m_size = GfVec2i(0);
    TfToken m_sceneIdShaderPath;

    bool m_collectionValid = false;
    SdfPathVector m_collectionRoots;
    HdReprSelector m_collectionRepr = HdReprSelector(HdReprTokens->smoothHull);
    unsigned m_collectionIndexVersion = std::numeric_limits<unsigned>::max();

    SdfPathVector m_selectedPaths;
    SdfPathVector m_selectedDirectPaths;
    std::vector<SelectionProxyTarget> m_selectedProxyTargets;
    std::vector<HydraSelectionRprim> m_selectedHydraRprims;
    bool m_hydraMappingResolved = false;
    std::vector<int32_t> m_selectedPrimIds;
    std::vector<std::pair<int32_t, int32_t>> m_selectedInstancePairs;
    unsigned m_selectedRprimIndexVersion = std::numeric_limits<unsigned>::max();

    SdfPathVector m_leadSelectedPaths;
    SdfPathVector m_leadSelectedDirectPaths;
    std::vector<SelectionProxyTarget> m_leadSelectedProxyTargets;
    std::vector<HydraSelectionRprim> m_leadSelectedHydraRprims;
    bool m_leadHydraMappingResolved = false;
    std::vector<int32_t> m_leadSelectedPrimIds;
    std::vector<std::pair<int32_t, int32_t>> m_leadSelectedInstancePairs;
    unsigned m_leadSelectedRprimIndexVersion = std::numeric_limits<unsigned>::max();

    std::unordered_map<int32_t, SdfPath> m_rprimPathsById;
    int m_rprimIdCapacity = 0;
    unsigned m_rprimPathCacheVersion = std::numeric_limits<unsigned>::max();
};

ViewportColorSample
RenderTask::takeColorSample()
{
    const auto sample = m_colorSample;
    m_colorSample = {};
    return sample;
}

bool
RenderTaskParams::enabled() const
{
    return applyColorManagement || prepareSelection || ambientOcclusion.enabled || sceneIds.enabled
           || selectionOutline.enabled || captureGpuPick || captureVisible || captureElementId || captureObjects
           || colorSamplePixel[0] >= 0;
}

bool
operator==(const RenderTaskParams& lhs, const RenderTaskParams& rhs)
{
    const auto& a = lhs.ambientOcclusion;
    const auto& b = rhs.ambientOcclusion;
    const auto& ia = lhs.sceneIds;
    const auto& ib = rhs.sceneIds;
    const auto& sa = lhs.selectionOutline;
    const auto& sb = rhs.selectionOutline;

    return lhs.applyColorManagement == rhs.applyColorManagement && lhs.colorManagement == rhs.colorManagement
           && lhs.colorSamplePixel == rhs.colorSamplePixel && a.enabled == b.enabled
           && a.contactAmount == b.contactAmount && a.contactRadius == b.contactRadius && a.broadAmount == b.broadAmount
           && a.broadRadius == b.broadRadius && a.normalBias == b.normalBias && a.falloff == b.falloff
           && a.contrast == b.contrast && a.edgeSharpness == b.edgeSharpness && a.blurEnabled == b.blurEnabled
           && a.blurRadius == b.blurRadius && a.quality == b.quality && a.debugMode == b.debugMode
           && ia.enabled == ib.enabled && ia.cullStyle == ib.cullStyle && ia.roots == ib.roots
           && ia.renderTags == ib.renderTags && ia.reprSelector == ib.reprSelector && ia.size == ib.size
           && ia.viewport == ib.viewport && ia.viewMatrix == ib.viewMatrix && ia.projectionMatrix == ib.projectionMatrix
           && sa.enabled == sb.enabled && sa.paths == sb.paths && sa.leadPaths == sb.leadPaths
           && sa.directPaths == sb.directPaths && sa.leadDirectPaths == sb.leadDirectPaths
           && sa.hydraRprims == sb.hydraRprims && sa.leadHydraRprims == sb.leadHydraRprims
           && sa.hydraMappingResolved == sb.hydraMappingResolved
           && sa.leadHydraMappingResolved == sb.leadHydraMappingResolved && sa.proxyTargets == sb.proxyTargets
           && sa.leadProxyTargets == sb.leadProxyTargets && sa.color == sb.color
           && sa.secondaryColor == sb.secondaryColor && sa.radius == sb.radius
           && lhs.prepareSelection == rhs.prepareSelection && lhs.captureObjects == rhs.captureObjects
           && lhs.captureVisible == rhs.captureVisible && lhs.captureElementId == rhs.captureElementId
           && lhs.captureElementPixel == rhs.captureElementPixel && lhs.captureGpuPick == rhs.captureGpuPick
           && lhs.gpuPickPixel == rhs.gpuPickPixel && lhs.gpuPickExcludes == rhs.gpuPickExcludes
           && lhs.captureProjectionMatrices == rhs.captureProjectionMatrices && lhs.nearClip == rhs.nearClip
           && lhs.farClip == rhs.farClip && lhs.orthographic == rhs.orthographic
           && lhs.projectionMatrix == rhs.projectionMatrix && lhs.shaderPath == rhs.shaderPath
           && lhs.sceneIdShaderPath == rhs.sceneIdShaderPath;
}

bool
operator!=(const RenderTaskParams& lhs, const RenderTaskParams& rhs)
{
    return !(lhs == rhs);
}

std::ostream&
operator<<(std::ostream& out, const RenderTaskParams& params)
{
    const auto& ao = params.ambientOcclusion;
    out << "RenderTaskParams(ambientOcclusion=" << ao.enabled << ", contact=" << ao.contactAmount << "@"
        << ao.contactRadius << "px, broad=" << ao.broadAmount << "@" << ao.broadRadius
        << "px, quality=" << static_cast<int>(ao.quality) << ", sceneIds=" << params.sceneIds.enabled
        << ", selectionOutline=" << params.selectionOutline.enabled
        << ", selectedPaths=" << params.selectionOutline.paths.size()
        << ", selectionRadius=" << params.selectionOutline.radius << ", captureVisible=" << params.captureVisible
        << ", captureElementId=" << params.captureElementId
        << ", captureTiles=" << params.captureProjectionMatrices.size() << ", nearClip=" << params.nearClip
        << ", farClip=" << params.farClip << ", orthographic=" << params.orthographic << ")";
    return out;
}

RenderTask::RenderTask(HdSceneDelegate* delegate, const SdfPath& id)
    : HdxTask(id)
{
    (void)delegate;
}

RenderTask::~RenderTask() = default;

const TfToken&
RenderTask::token()
{
    static const TfToken value("stagevizRenderTask");
    return value;
}

SdfPathVector
RenderTask::takeCapturedVisiblePaths()
{
    SdfPathVector paths;
    paths.swap(m_capturedVisiblePaths);
    return paths;
}

ViewportObjectIds
RenderTask::takeCapturedObjects()
{
    ViewportObjectIds result = std::move(m_capturedObjects);
    m_capturedObjects = {};
    return result;
}

GpuPickResult
RenderTask::takeGpuPickResult()
{
    GpuPickResult result = m_gpuPickResult;
    m_gpuPickResult = GpuPickResult {};
    return result;
}

int32_t
RenderTask::takeCapturedElementId()
{
    const int32_t value = m_capturedElementId;
    m_capturedElementId = -1;
    return value;
}

void
RenderTask::_Sync(HdSceneDelegate* delegate, HdTaskContext* ctx, HdDirtyBits* dirtyBits)
{
    (void)ctx;

    if ((*dirtyBits) & HdChangeTracker::DirtyParams) {
        RenderTaskParams params;
        if (_GetTaskParams(delegate, &params)) {
            m_params = params;

            if (!m_sceneIdPass)
                m_sceneIdPass = std::make_unique<SceneIdPass>(&delegate->GetRenderIndex());

            if (m_sceneIdPass && !m_sceneIdPass->sync(m_params.sceneIds, m_params.sceneIdShaderPath)) {
                m_params.sceneIds.enabled = false;
                m_params.prepareSelection = false;
                m_params.selectionOutline.enabled = false;
                m_params.captureVisible = false;
                m_params.captureElementId = false;
                m_params.captureObjects = false;
                m_params.captureGpuPick = false;
            }
        }
    }

    *dirtyBits = HdChangeTracker::Clean;
}

void
RenderTask::Prepare(HdTaskContext* ctx, HdRenderIndex* renderIndex)
{
    (void)ctx;

    if (!m_params.enabled())
        return;

    if ((m_params.applyColorManagement || m_params.prepareSelection || m_params.ambientOcclusion.enabled
         || m_params.selectionOutline.enabled || m_params.colorSamplePixel[0] >= 0)
        && !m_shader) {
        if (Hgi* hgi = _GetHgi())
            m_shader = std::make_unique<Shader>(hgi);
    }

    m_selectionUsesSceneIds = false;
    m_selectionWarmup = false;
    if (m_params.prepareSelection && m_params.sceneIds.enabled && m_shader) {
        if (!m_selectionIdPass)
            m_selectionIdPass = std::make_unique<SceneIdPass>(renderIndex, true);
        m_selectionWarmup = m_selectionIdPass->needsWarmup(m_params.sceneIds);
    }
    // Retain resources while idle, without uploading pass state or drawing IDs.
    if (m_sceneIdPass
        && (m_selectionWarmup || m_params.selectionOutline.enabled || m_params.captureVisible || m_params.captureGpuPick
            || m_params.captureElementId || m_params.captureObjects))
        m_sceneIdPass->prepare(renderIndex);
    const int maskCapacity = m_sceneIdPass && (m_params.prepareSelection || m_params.selectionOutline.enabled)
                                 ? m_sceneIdPass->idCapacity()
                                 : 0;
    if (m_params.selectionOutline.enabled && m_sceneIdPass && m_shader) {
        std::vector<std::pair<int32_t, int32_t>> selectedInstances;
        const std::vector<int32_t>& ids
            = m_sceneIdPass->selectedPrimIds(m_params.selectionOutline.paths, m_params.selectionOutline.directPaths,
                                             m_params.selectionOutline.proxyTargets,
                                             m_params.selectionOutline.hydraRprims,
                                             m_params.selectionOutline.hydraMappingResolved, &selectedInstances);
        std::vector<std::pair<int32_t, int32_t>> leadSelectedInstances;
        const std::vector<int32_t>& leadIds = m_sceneIdPass->selectedPrimIds(
            m_params.selectionOutline.leadPaths, m_params.selectionOutline.leadDirectPaths,
            m_params.selectionOutline.leadProxyTargets, m_params.selectionOutline.leadHydraRprims,
            m_params.selectionOutline.leadHydraMappingResolved, &leadSelectedInstances, true);
        m_shader->ensureSelectedMask(ids, leadIds, maskCapacity);
        m_shader->ensureSelectedInstanceMask(selectedInstances, leadSelectedInstances, std::max(256, maskCapacity));
        // No unselected drawable can erase a selection when every rprim is
        // fully selected. Reuse the scene IDs for Select All and root selections.
        m_selectionUsesSceneIds = selectedInstances.empty() && !ids.empty()
                                  && ids.size() == renderIndex->GetRprimIds().size();
        if (!m_selectionUsesSceneIds || m_selectionWarmup) {
            if (!m_selectionIdPass)
                m_selectionIdPass = std::make_unique<SceneIdPass>(renderIndex, true);
            if (!m_selectionIdPass->syncSelection(m_params.sceneIds, *m_sceneIdPass, ids, selectedInstances,
                                                  m_selectionWarmup))
                m_params.selectionOutline.enabled = false;
            m_selectionIdPass->prepare(renderIndex);
        }
    }
    else if (m_shader) {
        m_shader->ensureSelectedMask({}, {}, maskCapacity);
        m_shader->ensureSelectedInstanceMask({}, {}, std::max(256, maskCapacity));
        if (m_selectionWarmup && m_sceneIdPass) {
            if (m_selectionIdPass->syncSelection(m_params.sceneIds, *m_sceneIdPass, {}, {}, true))
                m_selectionIdPass->prepare(renderIndex);
            else
                m_selectionWarmup = false;
        }
    }
}

void
RenderTask::Execute(HdTaskContext* ctx)
{
    if (!ctx || !m_params.enabled())
        return;

    std::unique_ptr<PerfScope> warmupScope;
    if (m_selectionWarmup)
        warmupScope = std::make_unique<PerfScope>("selection.warmup");

    HgiTextureHandle scenePrimId;
    HgiTextureHandle sceneInstanceId;
    HgiTextureHandle selectedPrimId;
    HgiTextureHandle selectedInstanceId;
    HgiTextureHandle selectionDepth;
    HgiTextureHandle sceneDepth;
    const bool needsViewportSceneIds = m_selectionWarmup || m_params.selectionOutline.enabled
                                       || m_params.captureElementId || m_params.captureObjects
                                       || (m_params.captureVisible && m_params.captureProjectionMatrices.empty());
    if (m_params.sceneIds.enabled && m_sceneIdPass && needsViewportSceneIds) {
        scenePrimId = m_sceneIdPass->execute();
        sceneInstanceId = m_sceneIdPass->instanceIdTexture();
        sceneDepth = m_sceneIdPass->depthTexture();
    }
    if (((m_params.selectionOutline.enabled && !m_selectionUsesSceneIds) || m_selectionWarmup) && m_selectionIdPass) {
        selectedPrimId = m_selectionIdPass->execute();
        selectedInstanceId = m_selectionIdPass->instanceIdTexture();
        selectionDepth = m_selectionIdPass->depthTexture();
    }

    if (m_selectionUsesSceneIds) {
        selectedPrimId = scenePrimId;
        selectedInstanceId = sceneInstanceId;
        selectionDepth = sceneDepth;
    }

    if (m_params.captureElementId && m_sceneIdPass && scenePrimId)
        m_capturedElementId = m_sceneIdPass->elementIdAt(m_params.captureElementPixel);
    else if (m_params.captureElementId)
        m_capturedElementId = -1;

    if (m_params.ambientOcclusion.enabled && m_shader && !m_params.shaderPath.IsEmpty()) {
        HgiTextureHandle inputColor;
        HgiTextureHandle depth;
        if (_GetTaskContextData(ctx, HdAovTokens->color, &inputColor) && inputColor
            && _GetTaskContextData(ctx, HdAovTokens->depth, &depth) && depth) {
            const HgiTextureDesc& colorDesc = inputColor->GetDescriptor();
            const HgiTextureDesc& depthDesc = depth->GetDescriptor();
            const GfVec2i screenSize(std::max(1, colorDesc.dimensions[0]), std::max(1, colorDesc.dimensions[1]));

            if (m_shader->ensureAoTextures(screenSize)
                && m_shader->ensureAoPrograms(m_params.shaderPath, colorDesc.format, depthDesc.format)) {
                const float nearClip = std::max(1e-5f, m_params.nearClip);
                const float farClip = std::max(nearClip + 1e-4f, m_params.farClip);
                const GfMatrix4f& p = m_params.projectionMatrix;
                const float p00 = p[0][0];
                const float p11 = p[1][1];

                if (std::abs(p00) >= 1e-8f && std::abs(p11) >= 1e-8f) {
                    const auto& ao = m_params.ambientOcclusion;

                    RawConstants rawConstants;
                    rawConstants.clipInfo = GfVec4f(nearClip * farClip, nearClip - farClip, farClip,
                                                    0.5f * static_cast<float>(screenSize[0]) * std::abs(p00));
                    rawConstants.projInfo = GfVec4f(-2.0f / (static_cast<float>(screenSize[0]) * p00),
                                                    -2.0f / (static_cast<float>(screenSize[1]) * p11),
                                                    (1.0f - p[2][0]) / p00, (1.0f + p[2][1]) / p11);
                    rawConstants.screenSize = screenSize;
                    rawConstants.contactAmount = std::max(0.0f, ao.contactAmount);
                    rawConstants.contactRadius = std::max(1.0f, ao.contactRadius);
                    rawConstants.broadAmount = std::max(0.0f, ao.broadAmount);
                    rawConstants.broadRadius = std::max(1.0f, ao.broadRadius);
                    rawConstants.normalBias = std::max(0.0f, ao.normalBias);
                    rawConstants.falloff = std::max(0.1f, ao.falloff);
                    rawConstants.contrast = std::max(0.1f, ao.contrast);
                    rawConstants.sampleCount = sampleCount(ao.quality);
                    rawConstants.prefilterEnabled = ao.blurEnabled ? 1 : 0;
                    rawConstants.orthographic = m_params.orthographic ? 1 : 0;

                    m_shader->raw.BindTextures({ depth });
                    m_shader->raw.SetShaderConstants(sizeof(rawConstants), &rawConstants);
                    m_shader->raw.Draw(m_shader->aoA, HgiTextureHandle());

                    if (ao.blurEnabled) {
                        BlurConstants blurConstants;
                        blurConstants.screenSize = screenSize;
                        blurConstants.edgeSharpness = std::max(0.0f, ao.edgeSharpness);
                        blurConstants.blurRadius = std::max(1.0f, ao.blurRadius);

                        blurConstants.offset = GfVec2i(1, 0);
                        m_shader->blur.BindTextures({ m_shader->aoA });
                        m_shader->blur.SetShaderConstants(sizeof(blurConstants), &blurConstants);
                        m_shader->blur.Draw(m_shader->aoB, HgiTextureHandle());

                        blurConstants.offset = GfVec2i(0, 1);
                        m_shader->blur.BindTextures({ m_shader->aoB });
                        m_shader->blur.SetShaderConstants(sizeof(blurConstants), &blurConstants);
                        m_shader->blur.Draw(m_shader->aoA, HgiTextureHandle());
                    }

                    _ToggleRenderTarget(ctx);

                    HgiTextureHandle outputColor;
                    if (_GetTaskContextData(ctx, HdAovTokens->color, &outputColor) && outputColor
                        && outputColor != inputColor) {
                        CompositeConstants compositeConstants;
                        compositeConstants.screenSize = screenSize;
                        compositeConstants.debugMode = static_cast<int>(ao.debugMode);

                        m_shader->composite.BindTextures({ inputColor, m_shader->aoA });
                        m_shader->composite.SetShaderConstants(sizeof(compositeConstants), &compositeConstants);
                        m_shader->composite.Draw(outputColor, HgiTextureHandle());
                    }
                    else {
                        _ToggleRenderTarget(ctx);
                    }
                }
            }
        }
    }

    HgiTextureHandle sampleLinear;
    if (m_params.colorSamplePixel[0] >= 0)
        _GetTaskContextData(ctx, HdAovTokens->color, &sampleLinear);

    // Display conversion follows scene AO and precedes editor outlines. It
    // changes only color; depth and integer picking/capture AOVs remain raw.
    if (m_params.applyColorManagement && m_shader) {
        HgiTextureHandle input;
        if (_GetTaskContextData(ctx, HdAovTokens->color, &input) && input) {
            auto& transform = m_shader->colorTransforms[m_params.colorManagement.view.toStdString()];
            if (!transform)
                transform = std::make_unique<ColorTransform>(m_shader->hgi);
            if (transform->prepare(m_params.colorManagement, input->GetDescriptor().format)) {
                _ToggleRenderTarget(ctx);
                HgiTextureHandle output;
                if (_GetTaskContextData(ctx, HdAovTokens->color, &output) && output && input != output)
                    transform->draw(input, output, m_params.colorManagement);
                else
                    _ToggleRenderTarget(ctx);
            }
        }
    }

    m_colorSample = {};
    if (sampleLinear && m_shader) {
        HgiTextureHandle display;
        if (_GetTaskContextData(ctx, HdAovTokens->color, &display))
            m_colorSample = m_shader->sampleColor(m_params.shaderPath, sampleLinear, display,
                                                  m_params.colorSamplePixel);
    }

    if ((m_params.selectionOutline.enabled || m_selectionWarmup) && m_shader && selectedPrimId && selectedInstanceId
        && scenePrimId && selectionDepth && sceneDepth && m_shader->selectedIdMask && m_shader->selectedInstanceMask
        && !m_params.shaderPath.IsEmpty()) {
        HgiTextureHandle inputColor;
        if (_GetTaskContextData(ctx, HdAovTokens->color, &inputColor) && inputColor) {
            const HgiTextureDesc& colorDesc = inputColor->GetDescriptor();
            const HgiTextureDesc& sceneIdDesc = scenePrimId->GetDescriptor();
            const GfVec2i screenSize(std::max(1, colorDesc.dimensions[0]), std::max(1, colorDesc.dimensions[1]));

            if (m_shader->ensureSelectionProgram(m_params.shaderPath, colorDesc.format, sceneIdDesc.format)) {
                _ToggleRenderTarget(ctx);

                HgiTextureHandle outputColor;
                if (_GetTaskContextData(ctx, HdAovTokens->color, &outputColor) && outputColor
                    && outputColor != inputColor) {
                    SelectionConstants constants;
                    constants.color = m_params.selectionOutline.color;
                    constants.secondaryColor = m_params.selectionOutline.secondaryColor;
                    constants.screenSize = screenSize;
                    constants.selectedMaskSize = m_shader->selectedMaskSize;
                    constants.selectedInstanceMaskSize = m_shader->selectedInstanceMaskSize;
                    constants.selectedMaskCapacity = m_shader->selectedMaskCapacity;
                    constants.selectedInstancePairCount = m_shader->selectedInstancePairCount;
                    constants.radius = static_cast<int>(
                        std::clamp(m_params.selectionOutline.radius, 1u, kMaxSelectionRadius));
                    m_shader->selection.BindTextures({ inputColor, selectedPrimId, selectedInstanceId,
                                                       m_shader->selectedIdMask, m_shader->selectedInstanceMask,
                                                       selectionDepth, sceneDepth });
                    m_shader->selection.SetShaderConstants(sizeof(constants), &constants);
                    m_shader->selection.Draw(outputColor, HgiTextureHandle());
                    if (m_selectionWarmup)
                        m_selectionIdPass->finishWarmup();
                }
                else {
                    _ToggleRenderTarget(ctx);
                }
            }
        }
    }

    // Run the expensive thorough visibility scan only after the normal scene-ID
    // texture has been consumed by the outline. The scan reuses and overwrites
    // that ID buffer for each narrowed tile, so doing it earlier would corrupt
    // the current frame's selection mask.
    if (m_params.captureVisible && m_sceneIdPass) {
        m_capturedVisiblePaths = m_sceneIdPass->captureVisiblePaths(m_params.captureProjectionMatrices,
                                                                    static_cast<bool>(scenePrimId));
    }
    else if (m_params.captureVisible) {
        m_capturedVisiblePaths.clear();
    }

    if (m_params.captureObjects)
        m_capturedObjects = scenePrimId && m_sceneIdPass ? m_sceneIdPass->captureObjects() : ViewportObjectIds {};

    // Execute picking after the outline has consumed the unmodified ID image.
    if (m_params.captureGpuPick && m_sceneIdPass && m_params.sceneIds.enabled)
        m_gpuPickResult = m_sceneIdPass->pickAt(m_params.gpuPickPixel, m_params.gpuPickExcludes);
    else if (m_params.captureGpuPick)
        m_gpuPickResult = GpuPickResult {};
}

}  // namespace stageviz
