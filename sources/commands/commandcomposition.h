// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell
// https://github.com/mikaelsundell/stageviz

#pragma once

#include "command.h"
#include <QList>
#include <QString>
#include <QStringList>
#include <pxr/usd/sdf/path.h>
#include <pxr/usd/usd/stage.h>

PXR_NAMESPACE_USING_DIRECTIVE

namespace stageviz {

/**
 * @brief
 * Identifies a file or an already converted in-memory source for a composition batch.
 *
 * Converted stages are detached when the command is constructed. The filename
 * supplies the source label and asset anchor; it may be empty for an in-memory stage.
 */
struct CompositionSource {
    QString filename;
    UsdStageRefPtr stage;
};

/**
 * @brief
 * Merges files in input order as one undoable command.
 *
 * External converters run on the caller's thread, silently by default using
 * remembered options. Interactive mode requests their settings callbacks.
 * Native USD files
 * load sequentially in the command worker. Failed files leave no partial edits;
 * successful files form one undo step. Redo restores the captured result.
 */
Command
mergeStage(const QStringList& filenames, bool interactive = false);

/**
 * @brief
 * Merges files and converted stages together in one undoable batch.
 */
Command
mergeStage(const QList<CompositionSource>& sources, bool interactive = false);

/**
 * @brief
 * Flattens and merges files in one undoable batch.
 */
Command
mergeFlattenedStage(const QStringList& filenames, bool interactive = false);

/**
 * @brief
 * Flattens and merges prepared sources in one undoable batch.
 */
Command
mergeFlattenedStage(const QList<CompositionSource>& sources, bool interactive = false);

/**
 * @brief
 * Adds references in order as one undoable batch.
 *
 * An empty target creates a unique root Xform for each asset. Otherwise all
 * references are added to the existing target. Every source requires a default prim.
 *
 * @param filenames Native USD asset identifiers.
 * @param targetPath Existing target prim, or empty to create separate containers.
 */
Command
addReference(const QStringList& filenames, const SdfPath& targetPath = SdfPath());

/**
 * @brief
 * Adds payloads in order as one undoable batch, optionally creating separate containers.
 *
 * @param filenames Native USD asset identifiers with default prims.
 * @param targetPath Existing target prim, or empty to create separate root Xforms.
 */
Command
addPayload(const QStringList& filenames, const SdfPath& targetPath = SdfPath());

/**
 * @brief Creates an undoable command that merges authored USD content into the current edit layer.
 *
 * The active edit layer is snapshotted before the merge. Undo restores the
 * complete previous edit-layer contents exactly.
 */
Command
mergeStage(const QString& filename, bool interactive = false);

/**
 * @brief Creates an undoable command that flattens an incoming stage and merges it into the current edit layer.
 */
Command
mergeFlattenedStage(const QString& filename, bool interactive = false);

/**
 * @brief Captures an in-memory stage and merges it without retaining caller-owned mutable data.
 *
 * Undo restores the edit layer; redo reuses the captured stage without invoking a loader.
 */
Command
mergeStage(const UsdStageRefPtr& stage);

/**
 * @brief Captures and merges the composed content of an in-memory stage with undo/redo.
 */
Command
mergeFlattenedStage(const UsdStageRefPtr& stage);

/**
 * @brief Creates an undoable command that authors a reference on an existing prim.
 */
Command
addReference(const QString& filename, const SdfPath& targetPath);

/**
 * @brief Creates an undoable command that authors a payload on an existing prim.
 */
Command
addPayload(const QString& filename, const SdfPath& targetPath);

/**
 * @brief Creates an undoable command that sets a USD variant selection.
 *
 * The selection is authored into the stage's current edit target, so composed
 * prims receive a stronger variant-selection opinion without modifying their
 * source layer. Only prims that expose @p setName and contain @p value are
 * modified.
 *
 * Undo restores the edit layer's previous variantSelection field exactly. If
 * the command created an otherwise-inert override prim solely for the variant
 * opinion, undo removes that empty override again.
 *
 * @param paths Prim paths whose variant selection should be changed.
 * @param setName Variant set name.
 * @param value Variant value to select.
 * @return Undoable variant-selection command.
 */
Command
setVariantSelection(const QList<SdfPath>& paths, const QString& setName, const QString& value);

/**
 * @brief Creates an Xform prim with a reference composition arc.
 *
 * The prim is created under @p parentPath using a unique name and authors a
 * reference to @p assetPath. When @p primPath is empty, the referenced file's
 * default prim is used.
 *
 * @param parentPath Parent prim path.
 * @param nameInput Desired prim name.
 * @param assetPath Referenced USD asset path.
 * @param primPath Optional prim path inside the referenced asset.
 */
Command
newReferencePath(const SdfPath& parentPath, const QString& nameInput, const QString& assetPath,
                 const SdfPath& primPath = SdfPath());

/**
 * @brief Creates an Xform prim with a payload composition arc.
 *
 * The prim is created under @p parentPath using a unique name and authors a
 * payload to @p assetPath. When @p primPath is empty, the payload file's
 * default prim is used.
 *
 * @param parentPath Parent prim path.
 * @param nameInput Desired prim name.
 * @param assetPath Payload USD asset path.
 * @param primPath Optional prim path inside the payload asset.
 */
Command
newPayloadPath(const SdfPath& parentPath, const QString& nameInput, const QString& assetPath,
               const SdfPath& primPath = SdfPath());

}  // namespace stageviz
