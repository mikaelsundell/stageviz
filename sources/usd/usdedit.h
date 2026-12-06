// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell
// https://github.com/mikaelsundell/stageviz

#pragma once

#include "stageviz.h"
#include <QList>
#include <QSet>
#include <QString>
#include <pxr/usd/usd/editTarget.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usd/stageLoadRules.h>

PXR_NAMESPACE_USING_DIRECTIVE

namespace stageviz {
namespace edit {

    /**
     * @brief Reads a shader or schema default, falling back to the USD type default.
     *
     * Does not author USD. Call under the stage lock on the caller thread;
     * shader metadata lookup may load plugins and acquire Python's GIL.
     *
     * @param stage Stage containing the attribute.
     * @param attribute Attribute whose default should be read.
     * @return Complete default value.
     */
    VtValue attributeDefaultValue(const UsdStageRefPtr& stage, const UsdAttribute& attribute);

    /**
     * @brief Reads a vector component or an array element without changing the value.
     *
     * @param value Complete value to inspect.
     * @param index Zero-based component or element index.
     * @return Component value, or an empty value for an unsupported type or index.
     */
    VtValue valueComponent(const VtValue& value, int index);

    /**
     * @brief Copies a value with one vector component or array element replaced.
     *
     * Does not author USD. Calls can be composed to edit nested array/vector
     * values before submitting the complete result to an undoable command.
     *
     * @param value Complete original value.
     * @param index Zero-based component or element index.
     * @param replacement New component or element value.
     * @return Modified complete value, or an empty value for an invalid edit.
     */
    VtValue withValueComponent(const VtValue& value, int index, const VtValue& replacement);

    /**
     * @brief Temporarily authors one attribute default in a captured edit target.
     *
     * Call begin/set/restore under the stage lock. Always restore before committing
     * an undoable command or abandoning the editor; destruction does not acquire locks.
     */
    class AttributePreview {
    public:
        /**
         * @brief Captures the original default and mapped spec path without authoring.
         */
        bool begin(const UsdStageRefPtr& stage, const SdfPath& path);
        /**
         * @brief Updates the preview only while the captured target is still current.
         */
        bool set(const VtValue& value);
        /**
         * @brief Restores the captured layer even if the active stage or target changed.
         */
        void restore();
        /**
         * @brief Reports whether committing to the current stage/target is still valid.
         */
        bool matches(const UsdStageRefPtr& stage) const;

    private:
        struct Data {
            UsdStageRefPtr stage;
            UsdEditTarget target;
            SdfPath path;
            SdfPath specPath;
            SdfPathVector missingParents;
            VtValue previous;
            bool hadDefault = false;
            bool hadSpec = false;
            bool active = false;
        } d;
    };

    /**
     * @class NamespaceEditor
     * @brief Performs Stageviz structural namespace edits on a USD stage.
     *
     * NamespaceEditor centralizes prim add, remove, rename, and reparent
     * operations used by Stageviz commands. Structural edits require a valid local
     * edit target. Namespace dependency repairs may update other local layers.
     * Payload load rules follow the moved or renamed hierarchy.
     *
     * Rename and reparent use UsdNamespaceEditor to preserve dependency paths and
     * semantic notices. Failed move batches roll back through reverse namespace edits;
     * the guarded Sdf fast path applies eligible batches atomically.
     * Removal uses SdfBatchNamespaceEdit.
     */
    class NamespaceEditor {
    public:
        /**
         * @struct Change
         * @brief Describes a structural namespace change performed by the editor.
         */
        struct Change {
            enum class Type { Add, Remove, Rename, Reparent };

            Type type = Type::Add;
            SdfPath oldPath;
            SdfPath newPath;
        };

        /**
         * @brief Constructs a namespace editor for a stage.
         *
         * @param stage Stage that owns the namespace being edited.
         * @param editTarget Edit target used for structural authoring.
         */
        NamespaceEditor(const UsdStageRefPtr& stage, const UsdEditTarget& editTarget);

        /**
         * @brief Adds an Xform prim at an absolute path.
         *
         * The parent must be valid for Stageviz layer authoring and the
         * destination path must not already exist.
         *
         * @param path Absolute path of the Xform to create.
         * @param error Receives a descriptive failure reason.
         *
         * @return True when the Xform was created.
         */
        bool addXform(const SdfPath& path, QString& error);

        /**
         * @brief Removes one prim hierarchy from the supplied edit target.
         *
         * @param path Root prim path to remove.
         * @param error Receives a descriptive failure reason.
         *
         * @return True when the prim was removed.
         */
        bool removePrim(const SdfPath& path, QString& error);

        /**
         * @brief Removes multiple prim hierarchies as one Sdf namespace batch.
         *
         * Descendant input paths covered by another removed root are ignored.
         *
         * @param paths Prim paths to remove.
         * @param error Receives a descriptive failure reason.
         *
         * @return True when the batch was applied.
         */
        bool removePrims(const QList<SdfPath>& paths, QString& error);

        /**
         * @brief Renames a prim while preserving USD semantic rename notices.
         *
         * The source and destination must share the same parent. This operation
         * intentionally uses UsdNamespaceEditor so ObjectsChanged reports
         * RenameSource/RenameDestination and OutlinerTree can preserve item state.
         *
         * @param from Existing prim path.
         * @param to Destination prim path under the same parent.
         * @param error Receives a descriptive failure reason.
         *
         * @return True when the rename was applied.
         */
        bool renamePrim(const SdfPath& from, const SdfPath& to, QString& error);

        /**
         * @brief Reparents one prim to a destination path.
         *
         * @param from Existing prim path.
         * @param to Destination prim path.
         * @param error Receives a descriptive failure reason.
         *
         * @return True when the reparent was applied.
         */
        bool reparentPrim(const SdfPath& from, const SdfPath& to, QString& error);

        /**
         * @brief Reparents multiple prims and repairs USD dependency paths.
         *
         * All source and destination paths are validated against the unchanged
         * stage before the moves are applied. Failed moves roll back the batch.
         * Stageviz composition-arc and
         * strongest-layer restrictions remain in force. Explicit load rules and
         * inherited loading policy follow moved roots; unrelated rules are retained.
         *
         * @param moves Source-to-destination prim path pairs.
         * @param error Receives a descriptive failure reason.
         *
         * @return True when the batch was applied.
         */
        bool reparentPrims(const QList<QPair<SdfPath, SdfPath>>& moves, QString& error);

        /**
         * @brief Returns the successfully applied structural changes.
         *
         * The returned mappings can be used by Stageviz update code when generic
         * Sdf resync notices do not contain semantic source/destination paths.
         */
        const QList<Change>& changes() const;

    private:
        bool validateMove(const SdfPath& from, const SdfPath& to, const QSet<SdfPath>& sourcePaths,
                          QString& error) const;
        /**
         * @brief Computes explicit and inherited load rules after the supplied namespace moves.
         */
        UsdStageLoadRules remappedLoadRules(const QList<QPair<SdfPath, SdfPath>>& moves) const;

        UsdStageRefPtr stage_;
        UsdEditTarget editTarget_;
        QList<Change> changes_;
    };

}  // namespace edit
}  // namespace stageviz
