// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 - present Mikael Sundell

#include "materialpurposesceneindex.h"
#include <mutex>
#include <pxr/imaging/hd/containerDataSourceEditor.h>
#include <pxr/imaging/hd/materialBindingSchema.h>
#include <pxr/imaging/hd/materialBindingsSchema.h>
#include <pxr/imaging/hd/sceneIndexPluginRegistry.h>
#include <pxr/imaging/hd/sceneIndexPrimView.h>
#include <pxr/imaging/hd/tokens.h>

PXR_NAMESPACE_USING_DIRECTIVE

namespace stageviz {
namespace {
    thread_local MaterialPurposeSceneIndex::RefPtr* installing = nullptr;
}

MaterialPurposeSceneIndex::Installation::Installation(RefPtr& filter)
    : m_previous(installing)
{
    static std::once_flag registered;
    std::call_once(registered, [] {
        const HdSceneIndexPluginRegistry::SceneIndexAppendCallback append =
            [](const std::string&, const HdSceneIndexBaseRefPtr& input,
               const HdContainerDataSourceHandle&) -> HdSceneIndexBaseRefPtr {
            if (!installing)
                return input;
            *installing = MaterialPurposeSceneIndex::New(input);
            return *installing;
        };
        HdSceneIndexPluginRegistry::GetInstance().RegisterSceneIndexForRenderer(
            {}, append, nullptr, 0, HdSceneIndexPluginRegistry::InsertionOrderAtStart);
    });
    installing = &filter;
}

MaterialPurposeSceneIndex::Installation::~Installation() { installing = m_previous; }

MaterialPurposeSceneIndex::MaterialPurposeSceneIndex(const HdSceneIndexBaseRefPtr& input)
    : HdSingleInputFilteringSceneIndexBase(input)
{}

MaterialPurposeSceneIndex::RefPtr
MaterialPurposeSceneIndex::New(const HdSceneIndexBaseRefPtr& input)
{
    return TfCreateRefPtr(new MaterialPurposeSceneIndex(input));
}

void
MaterialPurposeSceneIndex::setPurpose(std::optional<MaterialPurpose> purpose)
{
    if (m_purpose == purpose)
        return;
    m_purpose = purpose;
    const auto& input = _GetInputSceneIndex();
    HdSceneIndexObserver::DirtiedPrimEntries entries;
    for (const auto& path : HdSceneIndexPrimView(input, SdfPath::AbsoluteRootPath())) {
        if (HdMaterialBindingsSchema::GetFromParent(input->GetPrim(path).dataSource))
            entries.emplace_back(path, HdDataSourceLocatorSet { HdMaterialBindingsSchema::GetDefaultLocator() });
    }
    _SendPrimsDirtied(entries);
}

HdSceneIndexPrim
MaterialPurposeSceneIndex::GetPrim(const SdfPath& path) const
{
    auto prim = _GetInputSceneIndex()->GetPrim(path);
    if (!m_purpose)
        return prim;
    const auto bindings = HdMaterialBindingsSchema::GetFromParent(prim.dataSource);
    if (!bindings)
        return prim;
    const auto all = HdMaterialBindingsSchemaTokens->allPurpose;
    const auto requested = materialBindingPurpose(*m_purpose);
    auto binding = bindings.GetMaterialBinding(requested.IsEmpty() ? all : requested);
    if (!binding.GetPath())
        binding = bindings.GetMaterialBinding(all);

    // Both native resolvers see the same effective binding. Keep the shader
    // network and render-context resolution on the original material prim.
    const TfToken names[] { all, HdTokens->preview, HdTokens->full };
    const auto source = binding.GetContainer();
    const HdDataSourceBaseHandle values[] { source, source, source };
    HdContainerDataSourceEditor editor(prim.dataSource);
    editor.Set(HdMaterialBindingsSchema::GetDefaultLocator(),
               HdMaterialBindingsSchema::BuildRetained(source ? 3 : 0, names, values));
    prim.dataSource = editor.Finish();
    return prim;
}

SdfPathVector
MaterialPurposeSceneIndex::GetChildPrimPaths(const SdfPath& path) const
{
    return _GetInputSceneIndex()->GetChildPrimPaths(path);
}

void
MaterialPurposeSceneIndex::_PrimsAdded(const HdSceneIndexBase&, const HdSceneIndexObserver::AddedPrimEntries& entries)
{
    _SendPrimsAdded(entries);
}

void
MaterialPurposeSceneIndex::_PrimsRemoved(const HdSceneIndexBase&,
                                         const HdSceneIndexObserver::RemovedPrimEntries& entries)
{
    _SendPrimsRemoved(entries);
}

void
MaterialPurposeSceneIndex::_PrimsDirtied(const HdSceneIndexBase&,
                                         const HdSceneIndexObserver::DirtiedPrimEntries& entries)
{
    if (!m_purpose) {
        _SendPrimsDirtied(entries);
        return;
    }
    auto rewritten = entries;
    const auto& locator = HdMaterialBindingsSchema::GetDefaultLocator();
    for (auto& entry : rewritten) {
        if (entry.dirtyLocators.Intersects(locator))
            entry.dirtyLocators.insert(locator);
    }
    _SendPrimsDirtied(rewritten);
}

}  // namespace stageviz
