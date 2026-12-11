// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 - present Mikael Sundell

#pragma once

#include <cstdint>
#include <memory>
#include <pxr/base/vt/dictionary.h>
#include <pxr/imaging/hgi/hgi.h>
#include <pxr/imaging/hgi/shaderFunction.h>
#include <vector>

namespace stageviz {

/**
 * @brief
 * Retains compiled shader functions and idle linked OpenGL programs.
 *
 * Used only by Storm's resource registry. Hydra's task driver must remain the
 * real backend Hgi because platform presentation interop requires its concrete type.
 * All operations require the owner's serialized device access and current GL context.
 */
class ShaderCacheHgi final : public pxr::Hgi {
public:
    /**
     * @brief
     * Bounds unused shaders and programs using source and reported native sizes.
     */
    struct Limits {
        size_t functions = 256;
        size_t bytes = 64 * 1024 * 1024;
        double idleSeconds = 120;
        size_t programs = 96;
        size_t programBytes = 64 * 1024 * 1024;
    };

    /**
     * @brief
     * Borrows a backend that must outlive this cache.
     */
    explicit ShaderCacheHgi(pxr::Hgi* backend);

    /**
     * @brief
     * Borrows a backend with explicit retention limits.
     */
    ShaderCacheHgi(pxr::Hgi* backend, Limits limits);

    /**
     * @brief
     * Releases all retained shader programs and functions.
     */
    ~ShaderCacheHgi() override;

    /**
     * @brief
     * Compares all compilation inputs, excluding debug labels and output pointers.
     */
    static bool equivalent(const pxr::HgiShaderFunctionDesc& a, const pxr::HgiShaderFunctionDesc& b);

    /**
     * @brief
     * Reports hits, backend compilations, evictions and accounted idle retention.
     */
    pxr::VtDictionary statistics() const;

    /**
     * @brief
     * Records identities of currently leased functions without retaining resources.
     */
    std::vector<uint64_t> activeFunctions() const;

    /**
     * @brief
     * Checks whether every recorded function remains in the bounded cache.
     */
    bool containsFunctions(const std::vector<uint64_t>& identities) const;

    /**
     * @brief
     * Evicts unused shaders and programs to satisfy age, count and accounted-byte limits.
     */
    void trim();

    /**
     * @brief
     * Reuses a cached shader function or compiles one on the backend.
     */
    pxr::HgiShaderFunctionHandle CreateShaderFunction(const pxr::HgiShaderFunctionDesc& desc) override;

    /**
     * @brief
     * Releases a cached lease or destroys an uncached backend shader function.
     */
    void DestroyShaderFunction(pxr::HgiShaderFunctionHandle* handle) override;

    /**
     * @brief
     * Ends the backend frame and trims unused cached shader functions.
     */
    void EndFrame() override;

    /**
     * @brief
     * Reports whether the backend is supported.
     */
    bool IsBackendSupported() const override;

    /**
     * @brief
     * Creates graphics commands on the backend.
     */
    pxr::HgiGraphicsCmdsUniquePtr CreateGraphicsCmds(const pxr::HgiGraphicsCmdsDesc& desc) override;

    /**
     * @brief
     * Creates blit commands on the backend.
     */
    pxr::HgiBlitCmdsUniquePtr CreateBlitCmds() override;

    /**
     * @brief
     * Creates compute commands on the backend.
     */
    pxr::HgiComputeCmdsUniquePtr CreateComputeCmds(const pxr::HgiComputeCmdsDesc& desc) override;

    /**
     * @brief
     * Creates a texture on the backend.
     */
    pxr::HgiTextureHandle CreateTexture(const pxr::HgiTextureDesc& desc) override;

    /**
     * @brief
     * Destroys a texture through the backend.
     */
    void DestroyTexture(pxr::HgiTextureHandle* handle) override;

    /**
     * @brief
     * Creates a texture view on the backend.
     */
    pxr::HgiTextureViewHandle CreateTextureView(const pxr::HgiTextureViewDesc& desc) override;

    /**
     * @brief
     * Destroys a texture view through the backend.
     */
    void DestroyTextureView(pxr::HgiTextureViewHandle* handle) override;

    /**
     * @brief
     * Creates a sampler on the backend.
     */
    pxr::HgiSamplerHandle CreateSampler(const pxr::HgiSamplerDesc& desc) override;

    /**
     * @brief
     * Destroys a sampler through the backend.
     */
    void DestroySampler(pxr::HgiSamplerHandle* handle) override;

    /**
     * @brief
     * Creates a buffer on the backend.
     */
    pxr::HgiBufferHandle CreateBuffer(const pxr::HgiBufferDesc& desc) override;

    /**
     * @brief
     * Destroys a buffer through the backend.
     */
    void DestroyBuffer(pxr::HgiBufferHandle* handle) override;

    /**
     * @brief
     * Reuses an idle linked OpenGL program when its shader stages match.
     */
    pxr::HgiShaderProgramHandle CreateShaderProgram(const pxr::HgiShaderProgramDesc& desc) override;

    /**
     * @brief
     * Releases a cached program or destroys an uncached backend program.
     */
    void DestroyShaderProgram(pxr::HgiShaderProgramHandle* handle) override;

    /**
     * @brief
     * Creates resource bindings on the backend.
     */
    pxr::HgiResourceBindingsHandle CreateResourceBindings(const pxr::HgiResourceBindingsDesc& desc) override;

    /**
     * @brief
     * Destroys resource bindings through the backend.
     */
    void DestroyResourceBindings(pxr::HgiResourceBindingsHandle* handle) override;

    /**
     * @brief
     * Creates a graphics pipeline on the backend.
     */
    pxr::HgiGraphicsPipelineHandle CreateGraphicsPipeline(const pxr::HgiGraphicsPipelineDesc& desc) override;

    /**
     * @brief
     * Destroys a graphics pipeline through the backend.
     */
    void DestroyGraphicsPipeline(pxr::HgiGraphicsPipelineHandle* handle) override;

    /**
     * @brief
     * Creates a compute pipeline on the backend.
     */
    pxr::HgiComputePipelineHandle CreateComputePipeline(const pxr::HgiComputePipelineDesc& desc) override;

    /**
     * @brief
     * Destroys a compute pipeline through the backend.
     */
    void DestroyComputePipeline(pxr::HgiComputePipelineHandle* handle) override;

    /**
     * @brief
     * Returns the backend API name.
     */
    const pxr::TfToken& GetAPIName() const override;

    /**
     * @brief
     * Returns the backend capabilities.
     */
    const pxr::HgiCapabilities* GetCapabilities() const override;

    /**
     * @brief
     * Returns the backend indirect command encoder.
     */
    pxr::HgiIndirectCommandEncoder* GetIndirectCommandEncoder() const override;

    /**
     * @brief
     * Starts a frame on the backend.
     */
    void StartFrame() override;

    /**
     * @brief
     * Collects unused backend resources.
     */
    void GarbageCollect() override;

protected:
    /**
     * @brief
     * Submits commands to the backend.
     */
    bool _SubmitCmds(pxr::HgiCmds* cmds, pxr::HgiSubmitWaitType wait) override;

private:
    class Private;
    std::unique_ptr<Private> p;
};

}  // namespace stageviz
