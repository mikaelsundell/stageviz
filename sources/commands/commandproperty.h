// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell
// https://github.com/mikaelsundell/stageviz

#pragma once

#include "command.h"
#include <QList>
#include <QString>
#include <map>
#include <pxr/base/vt/value.h>
#include <pxr/usd/sdf/path.h>
#include <pxr/usd/sdf/types.h>
#include <pxr/usd/usd/stage.h>

PXR_NAMESPACE_USING_DIRECTIVE

namespace stageviz {

/**
 * @brief Applies a registered single-apply schema and preserves the edit-layer opinion for undo.
 *
 * @param primPath Prim receiving the schema.
 * @param schema Registered schema identifier.
 * @return Undoable schema application.
 */
Command
applyApiSchema(const SdfPath& primPath, const TfToken& schema);

/**
 * @brief Creates an undoable command that removes authored relationship targets and attribute connections.
 *
 * Only dependency fields authored in the current edit layer are removed. Undo
 * restores the original property specs exactly.
 *
 * @param propertyPaths Relationship or attribute property paths to clear.
 * @return Undoable dependency-clear command.
 */
Command
clearDependencies(const QList<SdfPath>& propertyPaths);

/**
 * @brief Removes local relationship opinions without authoring an explicit unbind.
 *
 * Only relationship specs in the current edit target are removed. Proxy and
 * prototype properties are read-only. Undo and redo retain the original edit
 * target and restore complete relationship specs, including targets and metadata.
 *
 * @param propertyPaths Scene paths of relationships whose local opinions should be cleared.
 * @return Undoable relationship-clearing command.
 */
Command
clearRelationships(const QList<SdfPath>& propertyPaths);

/**
 * @brief Creates an undoable command that adds an attribute to one or more prims.
 *
 * The attribute is authored in the active USD edit target using the specified
 * name and value type. When @p custom is true, the attribute is marked as a
 * custom USD property. Existing properties must not be overwritten.
 *
 * @param primPaths Prim paths that should receive the attribute.
 * @param name Name of the attribute to create.
 * @param type USD value type of the new attribute.
 * @param custom Whether to create a custom attribute.
 * @return Undoable attribute-creation command.
 */
Command
addAttributes(const QList<SdfPath>& primPaths, const TfToken& name, const SdfValueTypeName& type, bool custom);

/**
 * @brief Creates an undoable command that removes custom attributes.
 *
 * Only removable custom attributes may be deleted; schema-defined built-in
 * attributes are protected. The command operates on USD attribute property
 * paths rather than prim paths and preserves the previous authored state for
 * undo.
 *
 * @param attributePaths USD property paths of attributes to remove.
 * @return Undoable attribute-removal command.
 */
Command
removeAttributes(const QList<SdfPath>& attributePaths);

/**
 * @brief Authors the texture color space in the current edit target, or clears it when empty.
 *
 * MaterialX uses metadata on the asset input. UsdUVTexture uses its sourceColorSpace input.
 */
Command
setTextureColorSpace(const SdfPath& filenamePath, const TfToken& colorSpace);

/**
 * @brief Creates an undoable command that renames custom attributes.
 *
 * Schema-defined built-in attributes cannot be renamed. The new name must
 * be a valid USD property name and must not collide with another property
 * on any target prim. Renamed attributes remain custom properties.
 *
 * @param attributePaths USD property paths of attributes to rename.
 * @param newName New attribute name to apply to each target.
 * @return Undoable attribute-rename command.
 */
Command
renameAttributes(const QList<SdfPath>& attributePaths, const TfToken& newName);

/**
 * @brief Creates an undoable command that authors an attribute's default value.
 *
 * The value is authored in the active edit target. Undo restores the previous
 * edit-layer default opinion, or clears the newly authored default when none
 * existed previously.
 *
 * Supports scalar, vector, matrix, token/string, asset-path and VtArray values.
 * PropertyTree array editing reconstructs the typed array before submission.
 *
 * Editing xformOp:translate:pivot rebuilds the canonical paired
 * pivot/matrix/inverse-pivot stack while preserving the evaluated local
 * transform, so moving a pivot does not move the geometry.
 *
 * @param attributePath USD property path identifying the attribute.
 * @param value Typed value to author.
 * @return Undoable attribute-value command.
 */
Command
setAttributeValue(const SdfPath& attributePath, const VtValue& value);

/**
 * @brief Creates one undoable command that authors the same value to several attributes.
 *
 * Every path must identify an existing USD attribute compatible with @p value.
 * Previous edit-layer default opinions are captured individually and restored
 * by a single undo step. Standard xformOp:translate:pivot edits preserve each
 * prim's evaluated local transform.
 */
Command
setAttributeValues(const QList<SdfPath>& attributePaths, const VtValue& value);

/**
 * @brief Sets a separate complete value for each attribute in one undo step.
 *
 * Supports the same USD value types and edit-target behavior as the common-value
 * overload. Callers prepare complete values; component selection and editing
 * remain outside the command. Connections are preserved.
 *
 * @param attributeValues Attribute paths and their complete replacement values.
 * @return Undoable attribute value command.
 */
Command
setAttributeValues(const std::map<SdfPath, VtValue>& attributeValues);

/**
 * @brief Authors shader input values and creates any missing declared inputs in the same undo step.
 */
Command
setShaderInputValues(const QList<SdfPath>& inputPaths, const VtValue& value);

/**
 * @brief Creates one undoable command that clears edit-layer default values.
 *
 * Clearing the default value exposes any weaker composed default while leaving
 * the rest of each property spec intact. Undo restores every previous
 * edit-layer default exactly.
 */
Command
clearAttributeValues(const QList<SdfPath>& attributePaths);

/**
 * @brief Creates a command that removes one edit-layer attribute override.
 *
 * The attribute must be authored in the opened edit layer on a prim that also
 * has an underlying opinion from a weaker composition layer, such as a
 * sublayer, reference, or payload. Edit-layer-owned prims are never modified.
 *
 * The complete attribute spec is snapshotted before removal so undo restores
 * the authored value, metadata, connections, and other attribute information
 * exactly.
 *
 * If removing the attribute leaves an inert edit-layer prim spec, the empty
 * prim spec is removed so the weaker composed prim is exposed cleanly.
 *
 * @param attributePath USD attribute path whose edit-layer override should be removed.
 */
Command
clearAttributeOpinion(const SdfPath& attributePath);

/**
 * @brief Creates one undoable command that removes edit-layer overrides for several attributes.
 *
 * Attributes without an applicable edit-layer override are skipped. Each
 * removed property spec is snapshotted so undo restores the complete authored
 * property information.
 */
Command
clearAttributeOpinions(const QList<SdfPath>& attributePaths);

/**
 * @brief Property-opinion groups available in the Outliner Opinions menu.
 */
enum class OpinionGroup { All, Transforms, Visibility, Materials, Geometry, Primvars, Lights, Cameras, Other };

/**
 * @brief Finds clearable property groups authored in the current edit target.
 *
 * @param stage Composed stage to inspect.
 * @param paths Selected hierarchy roots.
 * @return Available groups, excluding All, in menu order.
 */
QList<OpinionGroup>
clearOpinionGroups(const UsdStageRefPtr& stage, const QList<SdfPath>& paths);

/**
 * @brief Creates a command that removes edit-layer property overrides from composed prims.
 *
 * The selected prims and their descendants are inspected recursively. Only
 * property specs on SdfSpecifierOver prim specs authored in the opened edit
 * layer are removed when the prim also has an underlying opinion from a weaker
 * layer, such as a sublayer, reference, or payload. SdfSpecifierDef prim specs
 * are traversed but never modified. This exposes the composed attribute or
 * relationship value again.
 *
 * Prim metadata and composition arcs are preserved, so clearing opinions does
 * not remove references, payloads, variants, or otherwise change payload load
 * state. Edit-layer-owned prims are ignored and are never deleted.
 *
 * If removing property opinions leaves an inert edit-layer prim spec, the empty
 * override spec is removed so the weaker composed prim is exposed cleanly.
 * All and Other also remove already-inert override containers, including nested
 * empty overs. Containers with metadata or composition arcs are retained.
 *
 * Undo restores the removed edit-layer property specs exactly.
 *
 * @param paths Root prim paths of the hierarchies whose property overrides should be removed.
 * @param group Property group to remove, or All for every property opinion.
 */
Command
clearOpinions(const QList<SdfPath>& paths, OpinionGroup group = OpinionGroup::All);

}  // namespace stageviz
