// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 - present Mikael Sundell

#pragma once

#include "materialpurpose.h"
#include <optional>
#include <pxr/imaging/hd/filteringSceneIndex.h>

namespace stageviz {

/**
 * @brief Supplies a per-renderer material purpose from the composed Hydra bindings.
 */
class MaterialPurposeSceneIndex final : public pxr::HdSingleInputFilteringSceneIndexBase {
public:
    using RefPtr = pxr::TfRefPtr<MaterialPurposeSceneIndex>;

    /**
     * @brief Inserts a purpose filter around the composed scene index.
     */
    static RefPtr New(const pxr::HdSceneIndexBaseRefPtr& input);

    /**
     * @brief Captures the purpose filter installed during one imaging-engine construction.
     */
    class Installation {
    public:
        /**
         * @brief Registers and enables the filter for the engine being constructed.
         */
        explicit Installation(RefPtr& filter);

        /**
         * @brief Restores the previous construction scope.
         */
        ~Installation();

        Installation(const Installation&) = delete;
        Installation& operator=(const Installation&) = delete;

    private:
        RefPtr* m_previous;
    };

    /**
     * @brief Updates the optional material purpose override and invalidates affected bindings.
     */
    void setPurpose(std::optional<MaterialPurpose> purpose);

    /**
     * @brief Returns the prim with the currently requested material binding.
     */
    pxr::HdSceneIndexPrim GetPrim(const pxr::SdfPath& path) const override;

    /**
     * @brief Returns the input prim's children.
     */
    pxr::SdfPathVector GetChildPrimPaths(const pxr::SdfPath& path) const override;

protected:
    void _PrimsAdded(const pxr::HdSceneIndexBase&, const pxr::HdSceneIndexObserver::AddedPrimEntries& entries) override;

    void _PrimsRemoved(const pxr::HdSceneIndexBase&,
                       const pxr::HdSceneIndexObserver::RemovedPrimEntries& entries) override;

    void _PrimsDirtied(const pxr::HdSceneIndexBase&,
                       const pxr::HdSceneIndexObserver::DirtiedPrimEntries& entries) override;

private:
    explicit MaterialPurposeSceneIndex(const pxr::HdSceneIndexBaseRefPtr& input);

    std::optional<MaterialPurpose> m_purpose;
};

}  // namespace stageviz
