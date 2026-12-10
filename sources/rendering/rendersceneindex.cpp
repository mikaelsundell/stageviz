// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell
// https://github.com/mikaelsundell/stageviz

#include "rendersceneindex.h"
#include "paths.h"
#include "perfscope.h"
#include <QtGlobal>
#include <map>
#include <pxr/imaging/hd/containerDataSourceEditor.h>
#include <pxr/imaging/hd/dataSource.h>
#include <pxr/imaging/hd/materialBindingSchema.h>
#include <pxr/imaging/hd/materialBindingsSchema.h>
#include <pxr/imaging/hd/materialNetworkSchema.h>
#include <pxr/imaging/hd/materialNodeParameterSchema.h>
#include <pxr/imaging/hd/materialNodeSchema.h>
#include <pxr/imaging/hd/materialSchema.h>
#include <pxr/imaging/hd/meshSchema.h>
#include <pxr/imaging/hd/retainedDataSource.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/imaging/hd/visibilitySchema.h>
#include <utility>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE

namespace stageviz {

class RenderSceneIndexPrivate {
public:
    using TextureObserver = std::function<void(const SdfAssetPath&)>;
    class ObservedMaterialValue final : public HdSampledDataSource {
    public:
        HD_DECLARE_DATASOURCE(ObservedMaterialValue);

        ObservedMaterialValue(const HdSampledDataSourceHandle& input, const TextureObserver& observer);
        VtValue GetValue(Time time) override;
        bool GetContributingSampleTimesForInterval(Time start, Time end, std::vector<Time>* times) override;

    private:
        struct Data {
            HdSampledDataSourceHandle input;
            TextureObserver observer;
        };
        Data d;
    };

    class MaterialColorSpaceToken final : public HdTokenDataSource {
    public:
        HD_DECLARE_DATASOURCE(MaterialColorSpaceToken);

        explicit MaterialColorSpaceToken(const HdTokenDataSourceHandle& input);
        TfToken GetTypedValue(Time time) override;
        VtValue GetValue(Time time) override;
        bool GetContributingSampleTimesForInterval(Time start, Time end, std::vector<Time>* times) override;

    private:
        struct Data {
            HdTokenDataSourceHandle input;
        };
        Data d;
    };

    // Decorate only the fields requested by Hydra. Walking every node/input in
    // GetPrim eagerly duplicates MaterialX's network traversal on every sync.
    class MaterialColorSpaceDataSource final : public HdContainerDataSource {
    public:
        enum Level { Contexts, Network, Nodes, Node, Parameters, Parameter };
        HD_DECLARE_DATASOURCE(MaterialColorSpaceDataSource);

        MaterialColorSpaceDataSource(const HdContainerDataSourceHandle& input, Level level,
                                     const TextureObserver& observer, bool materialX = true);
        TfTokenVector GetNames() override;
        HdDataSourceBaseHandle Get(const TfToken& name) override;

    private:
        struct Data {
            HdContainerDataSourceHandle input;
            Level level = Contexts;
            TextureObserver observer;
            bool materialX = true;
        };
        Data d;
    };

    bool active() const;
    bool isDisplayPath(const SdfPath& path) const;
    bool isGprim(const HdSceneIndexPrim& prim) const;
    bool isGeomSubset(const HdSceneIndexPrim& prim) const;
    bool isMaterialTarget(const HdSceneIndexPrim& prim) const;
    bool isMesh(const HdSceneIndexPrim& prim) const;
    SdfPath effectiveMaterialPath() const;
    void unindexBindings(const SdfPath& path);
    void indexBindings(const SdfPath& path, const HdSceneIndexPrim& prim);
    HdContainerDataSourceHandle materialColorSpaces(const HdContainerDataSourceHandle& data) const;
    HdContainerDataSourceHandle createMaterialBindings(const SdfPath& materialPath) const;

    struct Data {
        // Keep override targets current as the input scene index changes. This
        // avoids traversing the full scene index whenever a display override is
        // toggled.
        std::set<pxr::SdfPath> gprimPaths;
        std::set<pxr::SdfPath> geomSubsetPaths;
        std::set<pxr::SdfPath> meshPaths;

        std::map<SdfPath, std::set<SdfPath>> bindings;
        std::map<SdfPath, std::map<TfToken, SdfPath>> bindingPurposes;
        std::map<SdfPath, std::map<TfToken, SdfPath>> presentedBindings;
        std::set<SdfPath> changedBindingTargets;
        bool bootstrapMeshes = false;
        std::set<SdfPath> preparingMeshes;
        bool equivalentUpdate = false;
        TextureObserver textureObserver;
        std::map<SdfPath, std::set<SdfPath>> materialTargets;
        std::set<SdfPath> preparedMaterials;
        std::set<SdfPath> pendingMaterials;
        bool progressiveMaterials = false;
        bool sceneMaterialsEnabled = true;
        RenderSceneIndex::Mode mode = RenderSceneIndex::None;
        SdfPath materialPath;
        SdfPath clayMaterialPath = paths::auxiliary::materials.AppendChild(TfToken("Clay"));
        bool doubleSidedOverrideEnabled = false;
        bool doubleSidedOverride = false;
    };
    Data d;
};

RenderSceneIndexPrivate::ObservedMaterialValue::ObservedMaterialValue(const HdSampledDataSourceHandle& input,
                                                                      const TextureObserver& observer)
    : d { input, observer }
{}

VtValue
RenderSceneIndexPrivate::ObservedMaterialValue::GetValue(Time time)
{
    const auto value = d.input->GetValue(time);
    if (value.IsHolding<SdfAssetPath>())
        d.observer(value.UncheckedGet<SdfAssetPath>());
    return value;
}

bool
RenderSceneIndexPrivate::ObservedMaterialValue::GetContributingSampleTimesForInterval(Time start, Time end,
                                                                                      std::vector<Time>* times)
{
    return d.input->GetContributingSampleTimesForInterval(start, end, times);
}

RenderSceneIndexPrivate::MaterialColorSpaceToken::MaterialColorSpaceToken(const HdTokenDataSourceHandle& input)
{
    d.input = input;
}

TfToken
RenderSceneIndexPrivate::MaterialColorSpaceToken::GetTypedValue(Time time)
{
    const TfToken value = d.input->GetTypedValue(time);
    return value == TfToken("raw") ? TfToken("none") : value;
}

VtValue
RenderSceneIndexPrivate::MaterialColorSpaceToken::GetValue(Time time)
{
    return VtValue(GetTypedValue(time));
}

bool
RenderSceneIndexPrivate::MaterialColorSpaceToken::GetContributingSampleTimesForInterval(Time start, Time end,
                                                                                        std::vector<Time>* times)
{
    return d.input->GetContributingSampleTimesForInterval(start, end, times);
}

RenderSceneIndexPrivate::MaterialColorSpaceDataSource::MaterialColorSpaceDataSource(
    const HdContainerDataSourceHandle& input, Level level, const TextureObserver& observer, bool materialX)
{
    d.input = input;
    d.level = level;
    d.observer = observer;
    d.materialX = materialX;
}

TfTokenVector
RenderSceneIndexPrivate::MaterialColorSpaceDataSource::GetNames()
{
    return d.input->GetNames();
}

HdDataSourceBaseHandle
RenderSceneIndexPrivate::MaterialColorSpaceDataSource::Get(const TfToken& name)
{
    const auto value = d.input->Get(name);
    if (d.level == Parameter) {
        if (d.materialX && name == HdMaterialNodeParameterSchemaTokens->colorSpace) {
            if (const auto token = HdTokenDataSource::Cast(value))
                return MaterialColorSpaceToken::New(token);
        }
        if (d.observer && name == HdMaterialNodeParameterSchemaTokens->value) {
            if (const auto sampled = HdSampledDataSource::Cast(value))
                return ObservedMaterialValue::New(sampled, d.observer);
        }
        return value;
    }
    bool wrap = d.level == Contexts || d.level == Nodes || d.level == Parameters;
    if (d.level == Network)
        wrap = name == HdMaterialNetworkSchemaTokens->nodes;
    if (d.level == Node && name == HdMaterialNodeSchemaTokens->parameters) {
        const auto identifier = HdMaterialNodeSchema(d.input).GetNodeIdentifier();
        const bool materialX = identifier && identifier->GetTypedValue(0).GetString().rfind("ND_", 0) == 0;
        if ((materialX || d.observer) && HdContainerDataSource::Cast(value))
            return New(HdContainerDataSource::Cast(value), Parameters, d.observer, materialX);
        return value;
    }
    if (wrap) {
        if (const auto container = HdContainerDataSource::Cast(value))
            return New(container, Level(d.level + 1), d.observer, d.materialX);
    }
    return value;
}

bool
RenderSceneIndexPrivate::active() const
{
    if (d.doubleSidedOverrideEnabled)
        return true;

    if (d.mode == RenderSceneIndex::Clay)
        return true;

    if (d.mode == RenderSceneIndex::Custom)
        return !d.materialPath.IsEmpty();

    return !d.sceneMaterialsEnabled || d.progressiveMaterials;
}

bool
RenderSceneIndexPrivate::isDisplayPath(const SdfPath& path) const
{
    return path == paths::auxiliary::display || path.HasPrefix(paths::auxiliary::display);
}

bool
RenderSceneIndexPrivate::isGprim(const HdSceneIndexPrim& prim) const
{
    const TfToken& type = prim.primType;

    // Keep presentation overrides available for every geometry primitive that
    // Stageviz/Storm can render. Mesh-specific schema edits remain guarded by
    // isMesh() below.
    return type == HdPrimTypeTokens->mesh || type == HdPrimTypeTokens->basisCurves || type == HdPrimTypeTokens->points
           || type == HdPrimTypeTokens->nurbsPatch || type == HdPrimTypeTokens->plane || type == HdPrimTypeTokens->cube
           || type == HdPrimTypeTokens->sphere || type == HdPrimTypeTokens->cylinder || type == HdPrimTypeTokens->cone
           || type == HdPrimTypeTokens->capsule;
}

bool
RenderSceneIndexPrivate::isGeomSubset(const HdSceneIndexPrim& prim) const
{
    return prim.primType == HdPrimTypeTokens->geomSubset;
}

bool
RenderSceneIndexPrivate::isMaterialTarget(const HdSceneIndexPrim& prim) const
{
    // GeomSubset prims carry their own materialBindings in the Hydra scene
    // index. These bindings are more specific than the parent mesh binding,
    // so viewport Clay/Custom presentation and Scene Materials Off must
    // filter them too.
    return isGprim(prim) || isGeomSubset(prim);
}

bool
RenderSceneIndexPrivate::isMesh(const HdSceneIndexPrim& prim) const
{
    return prim.primType == HdPrimTypeTokens->mesh;
}

SdfPath
RenderSceneIndexPrivate::effectiveMaterialPath() const
{
    if (d.mode == RenderSceneIndex::Clay)
        return d.clayMaterialPath;

    if (d.mode == RenderSceneIndex::Custom)
        return d.materialPath;

    return {};
}

HdContainerDataSourceHandle
RenderSceneIndexPrivate::createMaterialBindings(const SdfPath& materialPath) const
{
    using PathDataSource = HdRetainedTypedSampledDataSource<SdfPath>;

    TfTokenVector purposes;
    std::vector<HdDataSourceBaseHandle> bindings;

    purposes.push_back(HdMaterialBindingsSchemaTokens->allPurpose);
    bindings.push_back(HdMaterialBindingSchema::Builder().SetPath(PathDataSource::New(materialPath)).Build());

    return HdMaterialBindingsSchema::BuildRetained(purposes.size(), purposes.data(), bindings.data());
}

void
RenderSceneIndexPrivate::unindexBindings(const SdfPath& path)
{
    const auto found = d.bindings.find(path);
    if (found == d.bindings.end())
        return;
    for (const auto& material : found->second) {
        auto target = d.materialTargets.find(material);
        if (target != d.materialTargets.end()) {
            target->second.erase(path);
            if (target->second.empty()) {
                d.materialTargets.erase(target);
                d.pendingMaterials.erase(material);
            }
        }
    }
    d.bindings.erase(found);
    d.bindingPurposes.erase(path);
}

void
RenderSceneIndexPrivate::indexBindings(const SdfPath& path, const HdSceneIndexPrim& prim)
{
    std::map<TfToken, SdfPath> purposes;
    if (!isMaterialTarget(prim) || isDisplayPath(path) || !prim.dataSource) {
        unindexBindings(path);
        d.presentedBindings.erase(path);
        d.changedBindingTargets.erase(path);
        d.preparingMeshes.erase(path);
        return;
    }
    const auto bindings = HdMaterialBindingsSchema::GetFromParent(prim.dataSource).GetContainer();
    if (bindings) {
        for (const auto& purpose : bindings->GetNames()) {
            const HdMaterialBindingSchema binding(HdContainerDataSource::Cast(bindings->Get(purpose)));
            const auto source = binding.GetPath();
            const SdfPath material = source ? source->GetTypedValue(0) : SdfPath();
            if (!material.IsEmpty())
                purposes.emplace(purpose, material);
        }
    }
    const auto previous = d.bindingPurposes.find(path);
    if (previous != d.bindingPurposes.end() && previous->second == purposes)
        return;
    unindexBindings(path);
    d.changedBindingTargets.insert(path);
    if (purposes.empty()) {
        d.presentedBindings.erase(path);
        d.preparingMeshes.erase(path);
        return;
    }
    d.bindingPurposes[path] = purposes;
    if (prim.primType == HdPrimTypeTokens->mesh && d.bootstrapMeshes)
        d.preparingMeshes.insert(path);
    for (const auto& [purpose, material] : purposes) {
        d.bindings[path].insert(material);
        d.materialTargets[material].insert(path);
        if (!d.preparedMaterials.count(material))
            d.pendingMaterials.insert(material);
    }
}

void
RenderSceneIndex::rememberPresentedMaterials()
{
    if (p->d.sceneMaterialsEnabled && p->d.mode == None) {
        for (const auto& path : p->d.changedBindingTargets) {
            if (p->d.preparingMeshes.count(path))
                continue;
            const auto bindings = p->d.bindingPurposes.find(path);
            if (bindings == p->d.bindingPurposes.end())
                continue;
            for (const auto& [purpose, material] : bindings->second) {
                if (!p->d.progressiveMaterials || p->d.preparedMaterials.count(material)) {
                    p->d.presentedBindings[path][purpose] = material;
                    if (!p->d.progressiveMaterials) {
                        p->d.preparedMaterials.insert(material);
                        p->d.pendingMaterials.erase(material);
                    }
                }
            }
            auto presented = p->d.presentedBindings.find(path);
            if (presented != p->d.presentedBindings.end()) {
                for (auto it = presented->second.begin(); it != presented->second.end();) {
                    if (!bindings->second.count(it->first))
                        it = presented->second.erase(it);
                    else
                        ++it;
                }
            }
        }
    }
    p->d.changedBindingTargets.clear();
}

void
RenderSceneIndex::setProgressiveMaterialsEnabled(bool enabled)
{
    if (p->d.progressiveMaterials == enabled)
        return;
    p->d.progressiveMaterials = enabled;
    if (!enabled) {
        p->d.preparingMeshes.clear();
        // The last MaterialX prim may disappear with the mesh population.
        // Keep the empty-population hint until its replacement is synced.
        if (!p->d.meshPaths.empty())
            p->d.bootstrapMeshes = false;
    }
    dirtyMaterialBindings();
}

void
RenderSceneIndex::setTextureObserver(std::function<void(const SdfAssetPath&)> observer)
{
    p->d.textureObserver = std::move(observer);
}

HdContainerDataSourceHandle
RenderSceneIndexPrivate::materialColorSpaces(const HdContainerDataSourceHandle& data) const
{
    const auto material = HdMaterialSchema::GetFromParent(data).GetContainer();
    if (!material)
        return data;
    HdContainerDataSourceEditor editor(data);
    editor.Set(HdMaterialSchema::GetDefaultLocator(),
               MaterialColorSpaceDataSource::New(material, MaterialColorSpaceDataSource::Contexts, d.textureObserver));
    return editor.Finish();
}

size_t
RenderSceneIndex::pendingMaterialCount() const
{
    if (!p->d.progressiveMaterials || !p->d.sceneMaterialsEnabled || p->d.mode != None)
        return 0;
    if (p->d.preparingMeshes.empty())
        return p->d.pendingMaterials.size();
    std::set<SdfPath> pending = p->d.pendingMaterials;
    for (const auto& path : p->d.preparingMeshes) {
        const auto bindings = p->d.bindings.find(path);
        if (bindings != p->d.bindings.end())
            pending.insert(bindings->second.begin(), bindings->second.end());
    }
    return pending.size();
}

size_t
RenderSceneIndex::materialCount() const
{
    return p->d.materialTargets.size();
}

bool
RenderSceneIndex::hasPreparedMeshRestoration() const
{
    return p->d.progressiveMaterials && p->d.sceneMaterialsEnabled && p->d.mode == None && !p->d.preparingMeshes.empty()
           && p->d.pendingMaterials.empty();
}

size_t
RenderSceneIndex::advanceMaterialPreparation(size_t limit)
{
    if (!pendingMaterialCount()) {
        if (!p->d.meshPaths.empty()) {
            p->d.bootstrapMeshes = false;
            p->d.preparingMeshes.clear();
        }
        return 0;
    }
    size_t prepared = 0;
    std::set<SdfPath> preparedPaths;
    std::set<SdfPath> targets;
    while (prepared < limit && !p->d.pendingMaterials.empty()) {
        const SdfPath material = *p->d.pendingMaterials.begin();
        p->d.pendingMaterials.erase(material);
        p->d.preparedMaterials.insert(material);
        preparedPaths.insert(material);
        const auto& paths = p->d.materialTargets.at(material);
        targets.insert(paths.begin(), paths.end());
        ++prepared;
    }
    for (auto it = p->d.preparingMeshes.begin(); it != p->d.preparingMeshes.end();) {
        const auto bindings = p->d.bindings.find(*it);
        if (bindings == p->d.bindings.end()) {
            it = p->d.preparingMeshes.erase(it);
            continue;
        }
        const bool ready = std::all_of(bindings->second.begin(), bindings->second.end(),
                                       [&](const SdfPath& path) { return p->d.preparedMaterials.count(path); });
        size_t additional = 0;
        for (const auto& material : bindings->second)
            additional += !preparedPaths.count(material);
        // A single target may use several binding purposes; let it make
        // progress, but never release an entire restored library in one frame.
        const bool fits = preparedPaths.empty() || preparedPaths.size() + additional <= limit;
        if (ready && limit && fits) {
            targets.insert(*it);
            preparedPaths.insert(bindings->second.begin(), bindings->second.end());
            it = p->d.preparingMeshes.erase(it);
        }
        else
            ++it;
    }
    if (!targets.empty()) {
        p->d.bootstrapMeshes = false;
        dirtyMaterialBindings(targets);
    }
    return preparedPaths.size();
}

void
RenderSceneIndex::finishMaterialPreparation()
{
    if (!pendingMaterialCount())
        return;
    p->d.preparedMaterials.insert(p->d.pendingMaterials.begin(), p->d.pendingMaterials.end());
    p->d.pendingMaterials.clear();
    p->d.preparingMeshes.clear();
    p->d.bootstrapMeshes = false;
    dirtyMaterialBindings();
}

TfRefPtr<RenderSceneIndex>
RenderSceneIndex::New(const HdSceneIndexBaseRefPtr& inputSceneIndex)
{
    return TfCreateRefPtr(new RenderSceneIndex(inputSceneIndex));
}

RenderSceneIndex::RenderSceneIndex(const HdSceneIndexBaseRefPtr& inputSceneIndex)
    : HdSingleInputFilteringSceneIndexBase(inputSceneIndex)
    , p(new RenderSceneIndexPrivate())
{
    SetDisplayName("RenderSceneIndex");

    // The input may already contain a populated stage when this filter is
    // attached. Seed the target sets once, then keep them current from scene
    // index notices so UI override changes only dirty known targets.
    indexSubtree(SdfPath::AbsoluteRootPath());
}

RenderSceneIndex::~RenderSceneIndex() = default;

bool
RenderSceneIndex::sceneMaterialsEnabled() const
{
    return p->d.sceneMaterialsEnabled;
}

void
RenderSceneIndex::setSceneMaterialsEnabled(bool enabled)
{
    if (enabled == p->d.sceneMaterialsEnabled)
        return;

    p->d.sceneMaterialsEnabled = enabled;
    if (!enabled) {
        p->d.preparingMeshes.clear();
        p->d.bootstrapMeshes = false;
    }
    dirtyMaterialBindings();
}

RenderSceneIndex::Mode
RenderSceneIndex::mode() const
{
    return p->d.mode;
}

void
RenderSceneIndex::setMode(Mode mode)
{
    if (mode == p->d.mode)
        return;

    p->d.mode = mode;
    if (mode != None) {
        p->d.preparingMeshes.clear();
        p->d.bootstrapMeshes = false;
    }
    dirtyMaterialBindings();
}

SdfPath
RenderSceneIndex::materialPath() const
{
    return p->d.materialPath;
}

void
RenderSceneIndex::setMaterialPath(const SdfPath& materialPath)
{
    if (materialPath == p->d.materialPath)
        return;

    p->d.materialPath = materialPath;

    if (p->d.mode == Custom)
        dirtyMaterialBindings();
}

bool
RenderSceneIndex::doubleSidedOverrideEnabled() const
{
    return p->d.doubleSidedOverrideEnabled;
}

void
RenderSceneIndex::setDoubleSidedOverrideEnabled(bool enabled)
{
    if (enabled == p->d.doubleSidedOverrideEnabled)
        return;

    p->d.doubleSidedOverrideEnabled = enabled;
    dirtyDoubleSided();
}

bool
RenderSceneIndex::doubleSidedOverride() const
{
    return p->d.doubleSidedOverride;
}

void
RenderSceneIndex::setDoubleSidedOverride(bool doubleSided)
{
    if (doubleSided == p->d.doubleSidedOverride)
        return;

    p->d.doubleSidedOverride = doubleSided;

    if (p->d.doubleSidedOverrideEnabled)
        dirtyDoubleSided();
}

HdSceneIndexPrim
RenderSceneIndex::GetPrim(const SdfPath& primPath) const
{
    HdSceneIndexPrim prim = _GetInputSceneIndex()->GetPrim(primPath);

    // Deferring bindings alone still lets Storm generate every bound network
    // during the first sync. Keep those networks lazy as well as their targets.
    if (p->d.progressiveMaterials && prim.primType == HdPrimTypeTokens->material && prim.dataSource
        && p->d.materialTargets.count(primPath) && !p->d.preparedMaterials.count(primPath)) {
        HdContainerDataSourceEditor editor(prim.dataSource);
        editor.Set(HdMaterialSchema::GetDefaultLocator(), HdBlockDataSource::New());
        prim.dataSource = editor.Finish();
        return prim;
    }

    if (prim.primType == HdPrimTypeTokens->material) {
        prim.dataSource = p->materialColorSpaces(prim.dataSource);
        return prim;
    }

    if (!p->isMaterialTarget(prim))
        return prim;

    // Never override auxiliary display geometry such as the grid.
    if (p->isDisplayPath(primPath))
        return prim;

    if (!p->active() || !prim.dataSource)
        return prim;

    HdContainerDataSourceEditor editor(prim.dataSource);

    if (p->d.progressiveMaterials && p->d.sceneMaterialsEnabled && p->d.mode == None
        && p->d.preparingMeshes.count(primPath)) {
        // Initialize reintroduced mesh buffers with the same fallback layout
        // used on first load. Keep the mesh hidden for this preparation pass;
        // restoring its binding next frame reuses the already compiled variant.
        editor.Set(HdMaterialBindingsSchema::GetDefaultLocator(), HdBlockDataSource::New());
        editor.Set(
            HdVisibilitySchema::GetDefaultLocator(),
            HdVisibilitySchema::Builder().SetVisibility(HdRetainedTypedSampledDataSource<bool>::New(false)).Build());
    }

    if (p->d.mode == Clay || p->d.mode == Custom) {
        const SdfPath materialPath = p->effectiveMaterialPath();

        if (!materialPath.IsEmpty()) {
            editor.Set(HdMaterialBindingsSchema::GetDefaultLocator(), p->createMaterialBindings(materialPath));
        }
    }
    else if (!p->d.sceneMaterialsEnabled) {
        editor.Set(HdMaterialBindingsSchema::GetDefaultLocator(), HdBlockDataSource::New());
    }
    else if (p->d.progressiveMaterials) {
        const auto bindings = HdMaterialBindingsSchema::GetFromParent(prim.dataSource).GetContainer();
        if (bindings) {
            for (const auto& purpose : bindings->GetNames()) {
                const HdMaterialBindingSchema binding(HdContainerDataSource::Cast(bindings->Get(purpose)));
                const auto source = binding.GetPath();
                if (source && !p->d.preparedMaterials.count(source->GetTypedValue(0))) {
                    HdDataSourceBaseHandle replacement = HdBlockDataSource::New();
                    const auto previous = p->d.presentedBindings.find(primPath);
                    if (previous != p->d.presentedBindings.end()) {
                        const auto old = previous->second.find(purpose);
                        if (old != previous->second.end() && p->d.preparedMaterials.count(old->second)
                            && _GetInputSceneIndex()->GetPrim(old->second).primType == HdPrimTypeTokens->material) {
                            replacement = HdMaterialBindingSchema::Builder()
                                              .SetPath(HdRetainedTypedSampledDataSource<SdfPath>::New(old->second))
                                              .Build();
                        }
                    }
                    editor.Set(HdMaterialBindingsSchema::GetDefaultLocator().Append(purpose), replacement);
                }
            }
        }
    }
    // This allows both rasterized sides of the polygon to remain visible
    // while preserving true front/back-facing evaluation in the material.
    if (p->d.doubleSidedOverrideEnabled && p->isMesh(prim)) {
        using BoolDataSource = HdRetainedTypedSampledDataSource<bool>;

        editor.Set(HdMeshSchema::GetDoubleSidedLocator(), BoolDataSource::New(p->d.doubleSidedOverride));
    }

    prim.dataSource = editor.Finish();

    return prim;
}

SdfPathVector
RenderSceneIndex::GetChildPrimPaths(const SdfPath& primPath) const
{
    return _GetInputSceneIndex()->GetChildPrimPaths(primPath);
}

void
RenderSceneIndex::indexPrim(const SdfPath& path)
{
    p->d.gprimPaths.erase(path);
    p->d.geomSubsetPaths.erase(path);
    p->d.meshPaths.erase(path);

    if (p->isDisplayPath(path))
        return;

    const HdSceneIndexPrim prim = _GetInputSceneIndex()->GetPrim(path);
    p->indexBindings(path, prim);
    if (p->isGeomSubset(prim))
        p->d.geomSubsetPaths.insert(path);
    else if (p->isGprim(prim))
        p->d.gprimPaths.insert(path);

    if (p->isMesh(prim))
        p->d.meshPaths.insert(path);
}

void
RenderSceneIndex::indexSubtree(const SdfPath& root)
{
    std::vector<SdfPath> pending { root };
    while (!pending.empty()) {
        const SdfPath path = pending.back();
        pending.pop_back();

        if (p->isDisplayPath(path))
            continue;

        if (!path.IsAbsoluteRootPath())
            indexPrim(path);

        const SdfPathVector children = _GetInputSceneIndex()->GetChildPrimPaths(path);
        pending.insert(pending.end(), children.begin(), children.end());
    }
}

void
RenderSceneIndex::unindexSubtree(const SdfPath& root)
{
    auto eraseSubtree = [&root](std::set<SdfPath>& paths) {
        // SdfPath ordering keeps descendants contiguous after their root.
        // Avoid scanning every cached prim for each removal notice: muting
        // a large layer can send hundreds of thousands of sibling removals.
        auto first = paths.lower_bound(root);
        auto last = first;
        while (last != paths.end() && last->HasPrefix(root))
            ++last;
        paths.erase(first, last);
    };
    auto binding = p->d.bindings.lower_bound(root);
    while (binding != p->d.bindings.end() && binding->first.HasPrefix(root)) {
        const SdfPath path = binding->first;
        ++binding;
        p->d.preparingMeshes.erase(path);
        p->unindexBindings(path);
        p->d.presentedBindings.erase(path);
        p->d.changedBindingTargets.erase(path);
    }
    auto ready = p->d.preparedMaterials.lower_bound(root);
    while (ready != p->d.preparedMaterials.end() && ready->HasPrefix(root))
        ready = p->d.preparedMaterials.erase(ready);
    eraseSubtree(p->d.gprimPaths);
    eraseSubtree(p->d.geomSubsetPaths);
    eraseSubtree(p->d.meshPaths);
}

void
RenderSceneIndex::dirtyMaterialBindings()
{
    std::set<SdfPath> targets(p->d.gprimPaths);
    targets.insert(p->d.geomSubsetPaths.begin(), p->d.geomSubsetPaths.end());
    dirtyMaterialBindings(targets);
}

void
RenderSceneIndex::dirtyMaterialBindings(const std::set<SdfPath>& paths)
{
    p->d.changedBindingTargets.insert(paths.begin(), paths.end());
    if (!_IsObserved())
        return;
    HdSceneIndexObserver::DirtiedPrimEntries entries;
    HdSceneIndexObserver::RemovedPrimEntries removed;
    HdSceneIndexObserver::AddedPrimEntries added;
    HdDataSourceLocatorSet locators(HdMaterialBindingsSchema::GetDefaultLocator());
    locators.insert(HdVisibilitySchema::GetDefaultLocator());
    std::set<SdfPath> materials;
    for (const auto& path : paths) {
        const auto bindings = p->d.bindings.find(path);
        if (bindings != p->d.bindings.end())
            materials.insert(bindings->second.begin(), bindings->second.end());
        if (p->d.geomSubsetPaths.count(path)) {
            removed.push_back({ path });
            added.push_back({ path, HdPrimTypeTokens->geomSubset });
        }
        else if (p->d.gprimPaths.count(path))
            entries.push_back({ path, locators });
    }
    for (const auto& material : materials)
        entries.push_back({ material, HdDataSourceLocatorSet(HdMaterialSchema::GetDefaultLocator()) });
    if (!removed.empty())
        _SendPrimsRemoved(removed);
    if (!added.empty())
        _SendPrimsAdded(added);
    if (!entries.empty())
        _SendPrimsDirtied(entries);
}

void
RenderSceneIndex::dirtyDoubleSided()
{
    if (!_IsObserved())
        return;

    HdSceneIndexObserver::DirtiedPrimEntries entries;
    HdDataSourceLocatorSet locators;
    locators.insert(HdMeshSchema::GetDoubleSidedLocator());

    for (const SdfPath& path : p->d.meshPaths)
        entries.push_back({ path, locators });
    if (!entries.empty())
        _SendPrimsDirtied(entries);
}

bool
RenderSceneIndex::setEquivalentUpdate(bool active)
{
    const bool previous = std::exchange(p->d.equivalentUpdate, active);
    if (previous && !active) {
        // Refresh scene-delegate pull caches after USD replaced its data sources.
        // No locators changed: retain GPU dirty bits and all prepared render objects.
        _SendPrimsDirtied({ { SdfPath::AbsoluteRootPath(), HdDataSourceLocatorSet() } });
    }
    return previous;
}

void
RenderSceneIndex::refreshMaterials(const std::set<SdfPath>& paths)
{
    HdSceneIndexObserver::AddedPrimEntries entries;
    for (const auto& path : paths) {
        if (_GetInputSceneIndex()->GetPrim(path).primType == HdPrimTypeTokens->material) {
            if (p->d.progressiveMaterials && p->d.materialTargets.count(path)) {
                p->d.preparedMaterials.erase(path);
                p->d.pendingMaterials.insert(path);
                dirtyMaterialBindings(p->d.materialTargets.at(path));
            }
            entries.push_back({ path, HdPrimTypeTokens->material });
        }
    }
    // Shader removal can arrive without a material-root resync when the root
    // is an over. Resync only the owning material so native Hydra caches drop
    // the removed render context and resolve the newly composed network.
    if (!entries.empty())
        _SendPrimsAdded(entries);
}

void
RenderSceneIndex::_PrimsAdded(const HdSceneIndexBase& sender, const HdSceneIndexObserver::AddedPrimEntries& entries)
{
    if (p->d.equivalentUpdate)
        return;
    PerfScope perfScope("scene_index.added");
    Q_UNUSED(sender);
    for (const auto& entry : entries) {
        // Added notices enumerate individual prims, unlike hierarchical
        // removal notices. Walking each subtree repeatedly reindexes the
        // same descendants when a batch includes their ancestors as well.
        indexPrim(entry.primPath);
        if (entry.primType == HdPrimTypeTokens->material && p->d.materialTargets.count(entry.primPath)) {
            p->d.preparedMaterials.erase(entry.primPath);
            p->d.pendingMaterials.insert(entry.primPath);
        }
    }
    _SendPrimsAdded(entries);
}

void
RenderSceneIndex::_PrimsRemoved(const HdSceneIndexBase& sender, const HdSceneIndexObserver::RemovedPrimEntries& entries)
{
    if (p->d.equivalentUpdate)
        return;
    PerfScope perfScope("scene_index.removed");
    Q_UNUSED(sender);
    const bool hadMeshes = !p->d.meshPaths.empty();
    for (const auto& entry : entries)
        unindexSubtree(entry.primPath);
    if (p->d.progressiveMaterials && hadMeshes && p->d.meshPaths.empty())
        p->d.bootstrapMeshes = true;
    _SendPrimsRemoved(entries);
}

void
RenderSceneIndex::_PrimsDirtied(const HdSceneIndexBase& sender, const HdSceneIndexObserver::DirtiedPrimEntries& entries)
{
    if (p->d.equivalentUpdate)
        return;
    Q_UNUSED(sender);
    if (!p->d.preparingMeshes.empty()) {
        auto forwarded = entries;
        for (auto& entry : forwarded) {
            const bool preparing = p->d.preparingMeshes.count(entry.primPath);
            indexPrim(entry.primPath);
            if (preparing && !p->d.preparingMeshes.count(entry.primPath))
                entry.dirtyLocators.insert(HdVisibilitySchema::GetDefaultLocator());
        }
        _SendPrimsDirtied(forwarded);
        return;
    }
    for (const auto& entry : entries)
        indexPrim(entry.primPath);
    _SendPrimsDirtied(entries);
}

void
RenderSceneIndex::_PrimsRenamed(const HdSceneIndexBase& sender, const HdSceneIndexObserver::RenamedPrimEntries& entries)
{
    if (p->d.equivalentUpdate)
        return;
    Q_UNUSED(sender);
    for (const auto& entry : entries) {
        unindexSubtree(entry.oldPrimPath);
        indexSubtree(entry.newPrimPath);
    }
    _SendPrimsRenamed(entries);
}

}  // namespace stageviz
