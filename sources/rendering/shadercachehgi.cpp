// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 - present Mikael Sundell

#include "shadercachehgi.h"
#include "perfscope.h"
#include <algorithm>
#include <chrono>
#include <functional>
#include <list>
#include <pxr/imaging/hgi/blitCmds.h>
#include <pxr/imaging/hgi/computeCmds.h>
#include <pxr/imaging/hgi/computePipeline.h>
#include <pxr/imaging/hgi/graphicsCmds.h>
#include <pxr/imaging/hgi/graphicsPipeline.h>
#include <pxr/imaging/hgi/shaderProgram.h>
#include <pxr/imaging/hgi/tokens.h>

PXR_NAMESPACE_USING_DIRECTIVE

namespace stageviz {

namespace {
    using Clock = std::chrono::steady_clock;

    std::string code(const char* text) { return text ? text : ""; }

    bool blocksEqual(const HgiShaderFunctionParamBlockDescVector& a, const HgiShaderFunctionParamBlockDescVector& b)
    {
        if (a != b)
            return false;
        for (size_t i = 0; i < a.size(); ++i)
            for (size_t j = 0; j < a[i].members.size(); ++j)
                if (a[i].members[j].interpolation != b[i].members[j].interpolation
                    || a[i].members[j].sampling != b[i].members[j].sampling)
                    return false;
        return true;
    }
}  // namespace

class ShaderCacheHgi::Private {
public:
    struct Entry {
        HgiShaderFunctionDesc desc;
        std::string source, declarations, generated;
        size_t hash = 0, users = 1, bytes = 0;
        uint64_t identity = 0;
        size_t programs = 0;
        HgiShaderFunctionHandle handle;
        Clock::time_point used = Clock::now();
    };

    struct Program {
        HgiShaderProgramHandle handle;
        std::vector<Entry*> functions;
        size_t bytes = 0;
        bool leased = true;
        Clock::time_point used = Clock::now();
    };

    struct Data {
        Hgi* backend;
        Limits limits;
        std::list<Entry> entries;
        std::list<Program> programs;
        uint64_t hits = 0, misses = 0, evictions = 0;
        uint64_t programHits = 0, programLinks = 0, programEvictions = 0;
        uint64_t nextIdentity = 0;
    } d;

    Private(Hgi* backend, Limits limits)
        : d { backend, limits }
    {}
};

ShaderCacheHgi::ShaderCacheHgi(Hgi* backend)
    : ShaderCacheHgi(backend, Limits {})
{}

ShaderCacheHgi::ShaderCacheHgi(Hgi* backend, Limits limits)
    : p(std::make_unique<Private>(backend, limits))
{}

ShaderCacheHgi::~ShaderCacheHgi()
{
    for (auto& program : p->d.programs)
        p->d.backend->DestroyShaderProgram(&program.handle);
    for (auto& entry : p->d.entries)
        p->d.backend->DestroyShaderFunction(&entry.handle);
}

bool
ShaderCacheHgi::equivalent(const HgiShaderFunctionDesc& a, const HgiShaderFunctionDesc& b)
{
    auto x = a, y = b;
    x.debugName.clear();
    y.debugName.clear();
    if (bool(a.shaderCode) != bool(b.shaderCode) || x != y || code(a.shaderCode) != code(b.shaderCode)
        || code(a.shaderCodeDeclarations) != code(b.shaderCodeDeclarations) || a.buffers != b.buffers
        || a.stageGlobalMembers != b.stageGlobalMembers || !blocksEqual(a.stageInputBlocks, b.stageInputBlocks)
        || !blocksEqual(a.stageOutputBlocks, b.stageOutputBlocks))
        return false;
    // USD 25.11's descriptor equality omits these binding slots.
    for (size_t i = 0; i < a.textures.size(); ++i)
        if (a.textures[i].bindIndex != b.textures[i].bindIndex)
            return false;
    return true;
}

HgiShaderFunctionHandle
ShaderCacheHgi::CreateShaderFunction(const HgiShaderFunctionDesc& desc)
{
    trim();
    const auto source = code(desc.shaderCode), declarations = code(desc.shaderCodeDeclarations);
    const size_t hash = std::hash<std::string> {}(source) ^ std::hash<std::string> {}(declarations);
    for (auto it = p->d.entries.begin(); it != p->d.entries.end(); ++it) {
        // Stored descriptors borrow only our owned strings, never caller temporaries.
        it->desc.shaderCode = it->source.c_str();
        it->desc.shaderCodeDeclarations = it->declarations.c_str();
        if (it->hash == hash && equivalent(it->desc, desc)) {
            PerfScope reuse("shader_cache.reuse");
            ++p->d.hits;
            ++it->users;
            it->used = Clock::now();
            if (desc.generatedShaderCodeOut)
                *desc.generatedShaderCodeOut = it->generated;
            const auto handle = it->handle;
            p->d.entries.splice(p->d.entries.end(), p->d.entries, it);
            return handle;
        }
    }
    ++p->d.misses;
    std::string generated;
    auto input = desc;
    input.generatedShaderCodeOut = &generated;
    HgiShaderFunctionHandle handle;
    {
        PerfScope compile("shader_cache.compile");
        handle = p->d.backend->CreateShaderFunction(input);
    }
    if (desc.generatedShaderCodeOut)
        *desc.generatedShaderCodeOut = generated;
    if (desc.shaderCode && handle && handle->IsValid()) {
        Private::Entry entry;
        entry.desc = desc;
        entry.desc.shaderCode = nullptr;
        entry.desc.shaderCodeDeclarations = nullptr;
        entry.desc.generatedShaderCodeOut = nullptr;
        entry.source = source;
        entry.declarations = declarations;
        entry.generated = std::move(generated);
        entry.hash = hash;
        entry.handle = handle;
        entry.identity = ++p->d.nextIdentity;
        // Some drivers report no native byte size. Count owned source and a
        // conservative minimum per object as well as any reported GPU size.
        entry.bytes = source.size() + declarations.size() + entry.generated.size()
                      + std::max(size_t(4096), handle->GetByteSizeOfResource());
        p->d.entries.push_back(std::move(entry));
    }
    return handle;
}

void
ShaderCacheHgi::DestroyShaderFunction(HgiShaderFunctionHandle* handle)
{
    if (!handle || !*handle)
        return;
    for (auto it = p->d.entries.begin(); it != p->d.entries.end(); ++it) {
        auto& entry = *it;
        if (entry.handle == *handle) {
            if (entry.users)
                --entry.users;
            entry.used = Clock::now();
            *handle = {};
            p->d.entries.splice(p->d.entries.end(), p->d.entries, it);
            trim();
            return;
        }
    }
    p->d.backend->DestroyShaderFunction(handle);
}

void
ShaderCacheHgi::trim()
{
    const auto now = Clock::now();
    size_t idlePrograms = 0, programBytes = 0;
    for (const auto& program : p->d.programs) {
        if (!program.leased) {
            ++idlePrograms;
            programBytes += program.bytes;
        }
    }
    for (auto it = p->d.programs.begin(); it != p->d.programs.end();) {
        if (!it->leased
            && (idlePrograms > p->d.limits.programs || programBytes > p->d.limits.programBytes
                || std::chrono::duration<double>(now - it->used).count() >= p->d.limits.idleSeconds)) {
            --idlePrograms;
            programBytes -= it->bytes;
            p->d.backend->DestroyShaderProgram(&it->handle);
            for (auto* function : it->functions)
                --function->programs;
            it = p->d.programs.erase(it);
            ++p->d.programEvictions;
        }
        else
            ++it;
    }
    size_t idle = 0, bytes = 0;
    for (const auto& entry : p->d.entries)
        if (!entry.users && !entry.programs) {
            ++idle;
            bytes += entry.bytes;
        }
    for (auto it = p->d.entries.begin(); it != p->d.entries.end();) {
        if (!it->users && !it->programs
            && (idle > p->d.limits.functions || bytes > p->d.limits.bytes
                || std::chrono::duration<double>(now - it->used).count() >= p->d.limits.idleSeconds)) {
            --idle;
            bytes -= it->bytes;
            p->d.backend->DestroyShaderFunction(&it->handle);
            it = p->d.entries.erase(it);
            ++p->d.evictions;
        }
        else
            ++it;
    }
}

VtDictionary
ShaderCacheHgi::statistics() const
{
    size_t idle = 0, bytes = 0, idlePrograms = 0, programBytes = 0;
    for (const auto& entry : p->d.entries)
        if (!entry.users && !entry.programs) {
            ++idle;
            bytes += entry.bytes;
        }
    for (const auto& program : p->d.programs) {
        if (!program.leased) {
            ++idlePrograms;
            programBytes += program.bytes;
        }
    }
    return { { "shaderCacheHits", VtValue(p->d.hits) },
             { "shaderCacheCompilations", VtValue(p->d.misses) },
             { "shaderCacheEvictions", VtValue(p->d.evictions) },
             { "shaderCacheIdleFunctions", VtValue(uint64_t(idle)) },
             { "shaderCacheIdleBytes", VtValue(uint64_t(bytes)) },
             { "shaderCacheProgramHits", VtValue(p->d.programHits) },
             { "shaderCacheProgramLinks", VtValue(p->d.programLinks) },
             { "shaderCacheProgramEvictions", VtValue(p->d.programEvictions) },
             { "shaderCacheIdlePrograms", VtValue(uint64_t(idlePrograms)) },
             { "shaderCacheIdleProgramBytes", VtValue(uint64_t(programBytes)) } };
}

std::vector<uint64_t>
ShaderCacheHgi::activeFunctions() const
{
    std::vector<uint64_t> identities;
    for (const auto& entry : p->d.entries)
        if (entry.users)
            identities.push_back(entry.identity);
    return identities;
}

bool
ShaderCacheHgi::containsFunctions(const std::vector<uint64_t>& identities) const
{
    if (identities.empty())
        return false;
    // Identities are monotonic within this device, including after eviction.
    // A recompiled source must not satisfy an older readiness record.
    std::vector<uint64_t> retained;
    retained.reserve(p->d.entries.size());
    for (const auto& entry : p->d.entries)
        retained.push_back(entry.identity);
    std::sort(retained.begin(), retained.end());
    return std::all_of(identities.begin(), identities.end(),
                       [&](uint64_t id) { return std::binary_search(retained.begin(), retained.end(), id); });
}

void
ShaderCacheHgi::EndFrame()
{
    p->d.backend->EndFrame();
    trim();
}

bool
ShaderCacheHgi::_SubmitCmds(HgiCmds* cmds, HgiSubmitWaitType wait)
{
    p->d.backend->SubmitCmds(cmds, wait);
    return true;
}

bool
ShaderCacheHgi::IsBackendSupported() const
{
    return p->d.backend->IsBackendSupported();
}

HgiGraphicsCmdsUniquePtr
ShaderCacheHgi::CreateGraphicsCmds(const HgiGraphicsCmdsDesc& desc)
{
    return p->d.backend->CreateGraphicsCmds(desc);
}

HgiBlitCmdsUniquePtr
ShaderCacheHgi::CreateBlitCmds()
{
    return p->d.backend->CreateBlitCmds();
}

HgiComputeCmdsUniquePtr
ShaderCacheHgi::CreateComputeCmds(const HgiComputeCmdsDesc& desc)
{
    return p->d.backend->CreateComputeCmds(desc);
}

HgiTextureHandle
ShaderCacheHgi::CreateTexture(const HgiTextureDesc& desc)
{
    return p->d.backend->CreateTexture(desc);
}

void
ShaderCacheHgi::DestroyTexture(HgiTextureHandle* handle)
{
    p->d.backend->DestroyTexture(handle);
}

HgiTextureViewHandle
ShaderCacheHgi::CreateTextureView(const HgiTextureViewDesc& desc)
{
    return p->d.backend->CreateTextureView(desc);
}

void
ShaderCacheHgi::DestroyTextureView(HgiTextureViewHandle* handle)
{
    p->d.backend->DestroyTextureView(handle);
}

HgiSamplerHandle
ShaderCacheHgi::CreateSampler(const HgiSamplerDesc& desc)
{
    return p->d.backend->CreateSampler(desc);
}

void
ShaderCacheHgi::DestroySampler(HgiSamplerHandle* handle)
{
    p->d.backend->DestroySampler(handle);
}

HgiBufferHandle
ShaderCacheHgi::CreateBuffer(const HgiBufferDesc& desc)
{
    return p->d.backend->CreateBuffer(desc);
}

void
ShaderCacheHgi::DestroyBuffer(HgiBufferHandle* handle)
{
    p->d.backend->DestroyBuffer(handle);
}

HgiShaderProgramHandle
ShaderCacheHgi::CreateShaderProgram(const HgiShaderProgramDesc& desc)
{
    if (GetAPIName() != HgiTokens->OpenGL || !p->d.limits.programs || desc.shaderFunctions.empty())
        return p->d.backend->CreateShaderProgram(desc);

    trim();
    for (auto& program : p->d.programs) {
        // The GL program owns mutable uniform buffer state. Reuse an idle
        // program after its previous pipeline releases it.
        if (!program.leased && program.handle->GetShaderFunctions() == desc.shaderFunctions) {
            PerfScope reuse("shader_cache.program_reuse");
            ++p->d.programHits;
            program.leased = true;
            return program.handle;
        }
    }

    std::vector<Private::Entry*> functions;
    functions.reserve(desc.shaderFunctions.size());
    for (const auto& handle : desc.shaderFunctions) {
        const auto found = std::find_if(p->d.entries.begin(), p->d.entries.end(),
                                        [&](const auto& entry) { return entry.handle == handle; });
        if (found == p->d.entries.end())
            return p->d.backend->CreateShaderProgram(desc);
        functions.push_back(&*found);
    }

    HgiShaderProgramHandle handle;
    {
        PerfScope link("shader_cache.program_link");
        ++p->d.programLinks;
        handle = p->d.backend->CreateShaderProgram(desc);
    }
    if (handle && handle->IsValid()) {
        for (auto* function : functions)
            ++function->programs;
        p->d.programs.push_back({ handle, std::move(functions) });
    }
    return handle;
}

void
ShaderCacheHgi::DestroyShaderProgram(HgiShaderProgramHandle* handle)
{
    if (!handle || !*handle)
        return;
    for (auto it = p->d.programs.begin(); it != p->d.programs.end(); ++it) {
        if (it->handle != *handle)
            continue;
        it->leased = false;
        it->used = Clock::now();
        it->bytes = std::max(size_t(4096), it->handle->GetByteSizeOfResource());
        // Include pinned functions in the idle program budget. Shared
        // functions can be charged more than once for a conservative bound.
        for (const auto* function : it->functions)
            it->bytes += function->bytes;
        *handle = {};
        p->d.programs.splice(p->d.programs.end(), p->d.programs, it);
        trim();
        return;
    }
    p->d.backend->DestroyShaderProgram(handle);
}

HgiResourceBindingsHandle
ShaderCacheHgi::CreateResourceBindings(const HgiResourceBindingsDesc& desc)
{
    return p->d.backend->CreateResourceBindings(desc);
}

void
ShaderCacheHgi::DestroyResourceBindings(HgiResourceBindingsHandle* handle)
{
    p->d.backend->DestroyResourceBindings(handle);
}

HgiGraphicsPipelineHandle
ShaderCacheHgi::CreateGraphicsPipeline(const HgiGraphicsPipelineDesc& desc)
{
    return p->d.backend->CreateGraphicsPipeline(desc);
}

void
ShaderCacheHgi::DestroyGraphicsPipeline(HgiGraphicsPipelineHandle* handle)
{
    p->d.backend->DestroyGraphicsPipeline(handle);
}

HgiComputePipelineHandle
ShaderCacheHgi::CreateComputePipeline(const HgiComputePipelineDesc& desc)
{
    return p->d.backend->CreateComputePipeline(desc);
}

void
ShaderCacheHgi::DestroyComputePipeline(HgiComputePipelineHandle* handle)
{
    p->d.backend->DestroyComputePipeline(handle);
}

const TfToken&
ShaderCacheHgi::GetAPIName() const
{
    return p->d.backend->GetAPIName();
}

const HgiCapabilities*
ShaderCacheHgi::GetCapabilities() const
{
    return p->d.backend->GetCapabilities();
}

HgiIndirectCommandEncoder*
ShaderCacheHgi::GetIndirectCommandEncoder() const
{
    return p->d.backend->GetIndirectCommandEncoder();
}

void
ShaderCacheHgi::StartFrame()
{
    p->d.backend->StartFrame();
}

void
ShaderCacheHgi::GarbageCollect()
{
    p->d.backend->GarbageCollect();
}

}  // namespace stageviz
