// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell
// https://github.com/mikaelsundell/stageviz

#include "usdedit.h"
#include "materialutils.h"
#include "perfscope.h"
#include "qtutils.h"
#include "usdutils.h"
#include <QSet>
#include <QStringList>
#include <pxr/base/gf/traits.h>
#include <pxr/base/vt/typeHeaders.h>
#include <pxr/base/vt/visitValue.h>
#include <pxr/usd/sdf/attributeSpec.h>
#include <pxr/usd/sdf/namespaceEdit.h>
#include <pxr/usd/sdf/primSpec.h>
#include <pxr/usd/sdf/relationshipSpec.h>
#include <pxr/usd/sdr/registry.h>
#include <pxr/usd/sdr/shaderNode.h>
#include <pxr/usd/sdr/shaderProperty.h>
#include <pxr/usd/usd/editContext.h>
#include <pxr/usd/usd/editTarget.h>
#include <pxr/usd/usd/namespaceEditor.h>
#include <pxr/usd/usd/primDefinition.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdShade/input.h>
#include <pxr/usd/usdShade/shader.h>

namespace stageviz {
namespace edit {

    namespace {
        struct ComponentVisitor {
            int index;
            VtValue replacement;
            bool modifying;

            template<typename T> VtValue operator()(const VtArray<T>& original) const
            {
                if (index < 0 || size_t(index) >= original.size())
                    return {};
                if (!modifying)
                    return VtValue(original[index]);
                VtValue converted = replacement;
                converted.Cast<T>();
                if (converted.IsEmpty())
                    return {};
                VtArray<T> result = original;
                result[index] = converted.UncheckedGet<T>();
                return VtValue(result);
            }

            template<typename T> VtValue operator()(const T& original) const
            {
                if constexpr (GfIsGfVec<T>::value) {
                    if (index < 0 || index >= T::dimension)
                        return {};
                    if (!modifying)
                        return VtValue(original[index]);
                    VtValue converted = replacement;
                    converted.Cast<typename T::ScalarType>();
                    if (converted.IsEmpty())
                        return {};
                    T result = original;
                    result[index] = converted.UncheckedGet<typename T::ScalarType>();
                    return VtValue(result);
                }
                return {};
            }
        };
    }  // namespace

    VtValue valueComponent(const VtValue& value, int index)
    {
        return VtVisitValue(value, ComponentVisitor { index, VtValue(), false });
    }

    VtValue withValueComponent(const VtValue& value, int index, const VtValue& replacement)
    {
        return VtVisitValue(value, ComponentVisitor { index, replacement, true });
    }

    VtValue attributeDefaultValue(const UsdStageRefPtr& stage, const UsdAttribute& attr)
    {
        VtValue fallback;
        attr.GetPrim().GetPrimDefinition().GetAttributeFallbackValue(attr.GetName(), &fallback);
        const auto node = MaterialUtils::nodeInfo(stage, attr.GetPrimPath());
        for (const auto& input : node.inputs)
            if (input.inputPath == attr.GetPath() && input.hasDefaultValue)
                fallback = input.defaultValue;
        if (fallback.IsEmpty()) {
            const UsdShadeShader shader(attr.GetPrim());
            const UsdShadeInput shaderInput(attr);
            TfToken id;
            if (shader && shaderInput && shader.GetIdAttr().Get(&id)) {
                const auto definition = SdrRegistry::GetInstance().GetShaderNodeByIdentifier(id);
                const auto input = definition ? definition->GetShaderInput(shaderInput.GetBaseName()) : nullptr;
                if (input)
                    fallback = input->GetDefaultValueAsSdfType();
            }
        }
        return fallback.IsEmpty() ? attr.GetTypeName().GetDefaultValue() : fallback;
    }


    bool AttributePreview::begin(const UsdStageRefPtr& stage, const SdfPath& path)
    {
        if (d.active || !stage)
            return false;
        const auto attr = stage->GetAttributeAtPath(path);
        const auto target = stage->GetEditTarget();
        const auto layer = target.GetLayer();
        const auto specPath = target.MapToSpecPath(path);
        if (!attr || attr.GetPrim().IsInstanceProxy() || attr.GetPrim().IsInPrototype() || !layer
            || !layer->PermissionToEdit() || specPath.IsEmpty())
            return false;
        d = {};
        d.stage = stage;
        d.target = target;
        d.path = path;
        d.specPath = specPath;
        d.hadSpec = bool(layer->GetAttributeAtPath(specPath));
        d.hadDefault = layer->HasField(specPath, SdfFieldKeys->Default, &d.previous);
        for (auto parent = specPath.GetParentPath(); !parent.IsEmpty() && !parent.IsAbsoluteRootPath();
             parent = parent.GetParentPath())
            if (!layer->GetPrimAtPath(parent))
                d.missingParents.push_back(parent);
        d.active = true;
        return true;
    }

    bool AttributePreview::matches(const UsdStageRefPtr& stage) const
    {
        return d.active && stage == d.stage && stage->GetEditTarget() == d.target;
    }

    bool AttributePreview::set(const VtValue& value)
    {
        if (!matches(d.stage) || !d.target.GetLayer()->PermissionToEdit())
            return false;
        UsdEditContext context(d.stage, d.target);
        const auto attr = d.stage->GetAttributeAtPath(d.path);
        return attr && attr.Set(value);
    }

    void AttributePreview::restore()
    {
        if (!d.active)
            return;
        d.active = false;
        const auto layer = d.target.GetLayer();
        if (d.hadDefault)
            layer->SetField(d.specPath, SdfFieldKeys->Default, d.previous);
        else
            layer->EraseField(d.specPath, SdfFieldKeys->Default);
        if (!d.hadSpec) {
            const auto spec = layer->GetAttributeAtPath(d.specPath);
            if (spec)
                layer->GetPrimAtPath(d.specPath.GetParentPath())->RemoveProperty(spec);
            for (const auto& path : d.missingParents)
                if (const auto prim = layer->GetPrimAtPath(path))
                    layer->RemovePrimIfInert(prim);
        }
        d = {};
    }

    namespace {
        bool isAffectedByMoves(const SdfPath& path, const QSet<SdfPath>& sources)
        {
            const SdfPath primPath = path.IsPropertyPath() ? path.GetPrimPath() : path;
            for (SdfPath ancestor = primPath; !ancestor.IsEmpty() && ancestor != SdfPath::AbsoluteRootPath();
                 ancestor = ancestor.GetParentPath()) {
                if (sources.contains(ancestor))
                    return true;
            }
            return false;
        }

        bool canUseBatchNamespaceEdit(const UsdStageRefPtr& stage, const SdfLayerHandle& editLayer,
                                      const QList<QPair<SdfPath, SdfPath>>& moves)
        {
            QSet<SdfPath> sources;
            sources.reserve(moves.size());
            for (const auto& move : moves)
                sources.insert(move.first);

            for (const SdfLayerHandle& layer : stage->GetLayerStack(true)) {
                if (!layer || !layer->GetRelocates().empty())
                    return false;

                bool safe = true;
                layer->Traverse(SdfPath::AbsoluteRootPath(), [&](const SdfPath& specPath) {
                    if (!safe)
                        return;

                    if (specPath.ContainsPrimVariantSelection()) {
                        safe = false;
                        return;
                    }

                    if (specPath.IsPrimPath()) {
                        const SdfPrimSpecHandle primSpec = layer->GetPrimAtPath(specPath);
                        if (primSpec
                            && (primSpec->HasInfo(SdfFieldKeys->References) || primSpec->HasInfo(SdfFieldKeys->Payload)
                                || primSpec->HasInfo(SdfFieldKeys->InheritPaths)
                                || primSpec->HasInfo(SdfFieldKeys->Specializes) || primSpec->HasVariantSetNames())) {
                            safe = false;
                            return;
                        }

                        if (layer != editLayer && isAffectedByMoves(specPath, sources)) {
                            safe = false;
                            return;
                        }
                    }
                    else if (specPath.IsPropertyPath()) {
                        const SdfRelationshipSpecHandle relationship = layer->GetRelationshipAtPath(specPath);
                        if (relationship && relationship->GetTargetPathList().HasKeys()) {
                            safe = false;
                            return;
                        }

                        const SdfAttributeSpecHandle attribute = layer->GetAttributeAtPath(specPath);
                        if (attribute
                            && (attribute->GetConnectionPathList().HasKeys()
                                || attribute->GetTypeName() == SdfValueTypeNames->PathExpression
                                || attribute->GetTypeName() == SdfValueTypeNames->PathExpressionArray)) {
                            safe = false;
                        }
                    }
                });

                if (!safe)
                    return false;
            }

            return true;
        }

    }  // namespace

    NamespaceEditor::NamespaceEditor(const UsdStageRefPtr& stage, const UsdEditTarget& editTarget)
        : stage_(stage)
        , editTarget_(editTarget)
    {}

    bool NamespaceEditor::addXform(const SdfPath& path, QString& error)
    {
        changes_.clear();

        if (!stage_ || !editTarget_.GetLayer()) {
            error = !stage_ ? "invalid stage" : "invalid edit target";
            return false;
        }

        if (path.IsEmpty() || path == SdfPath::AbsoluteRootPath() || !path.IsPrimPath()) {
            error = "invalid add path";
            return false;
        }

        const SdfPath parentPath = path.GetParentPath();
        QString validationError;
        if (!layer::validateParent(stage_, editTarget_.GetLayer(), parentPath, validationError)) {
            error = validationError;
            return false;
        }

        if (parentPath != SdfPath::AbsoluteRootPath() && stage::isInsideCompositionArc(stage_, parentPath)) {
            error = "cannot add inside composed prims";
            return false;
        }

        if (stage_->GetPrimAtPath(path)) {
            error = QString("destination already exists: %1").arg(qt::SdfPathToQString(path));
            return false;
        }

        UsdEditContext editContext(stage_, editTarget_);
        const UsdGeomXform xform = UsdGeomXform::Define(stage_, path);
        if (!xform || !xform.GetPrim()) {
            error = "failed to define Xform";
            return false;
        }

        changes_.append({ Change::Type::Add, SdfPath(), path });
        return true;
    }

    bool NamespaceEditor::removePrim(const SdfPath& path, QString& error) { return removePrims({ path }, error); }

    bool NamespaceEditor::removePrims(const QList<SdfPath>& paths, QString& error)
    {
        PerfScope perfScope("usd.namespace_remove");
        changes_.clear();

        if (!stage_ || !editTarget_.GetLayer()) {
            error = !stage_ ? "invalid stage" : "invalid edit target";
            return false;
        }

        const QList<SdfPath> roots = path::minimalRootPaths(path::uniquePaths(paths));
        if (roots.isEmpty())
            return true;

        SdfBatchNamespaceEdit batch;

        for (const SdfPath& root : roots) {
            if (root.IsEmpty() || root == SdfPath::AbsoluteRootPath() || !root.IsPrimPath()) {
                error = "invalid remove path";
                return false;
            }

            QString validationError;
            if (!layer::validatePrim(stage_, editTarget_.GetLayer(), root, validationError)) {
                error = validationError;
                return false;
            }

            const SdfPath parentPath = root.GetParentPath();
            if (parentPath != SdfPath::AbsoluteRootPath() && stage::isInsideCompositionArc(stage_, parentPath)) {
                error = "cannot remove inside composed prims";
                return false;
            }

            batch.Add(root, SdfPath::EmptyPath());
        }

        if (!editTarget_.GetLayer()->CanApply(batch)) {
            error = "Sdf namespace remove batch cannot be applied";
            return false;
        }

        if (!editTarget_.GetLayer()->Apply(batch)) {
            error = "Sdf namespace remove batch failed";
            return false;
        }

        for (const SdfPath& root : roots)
            changes_.append({ Change::Type::Remove, root, SdfPath() });

        return true;
    }

    bool NamespaceEditor::renamePrim(const SdfPath& from, const SdfPath& to, QString& error)
    {
        PerfScope perfScope("usd.namespace_rename");
        changes_.clear();

        if (!stage_ || !editTarget_.GetLayer()) {
            error = !stage_ ? "invalid stage" : "invalid edit target";
            return false;
        }

        if (from.IsEmpty() || to.IsEmpty() || !from.IsPrimPath() || !to.IsPrimPath()) {
            error = "invalid rename path";
            return false;
        }

        if (from == to)
            return true;

        const SdfPath parentPath = from.GetParentPath();
        if (parentPath.IsEmpty() || parentPath != to.GetParentPath()) {
            error = "invalid rename target";
            return false;
        }

        QString validationError;
        if (!layer::validatePrim(stage_, editTarget_.GetLayer(), from, validationError)) {
            error = validationError;
            return false;
        }

        // A same-parent rename does not edit the parent scope. Its strongest
        // opinion may legitimately live above the child in another local layer.
        if (!layer::validateParent(stage_, editTarget_.GetLayer(), parentPath, validationError, false)) {
            error = validationError;
            return false;
        }

        if (parentPath != SdfPath::AbsoluteRootPath() && stage::isInsideCompositionArc(stage_, parentPath)) {
            error = "cannot rename inside composed prims";
            return false;
        }

        const UsdPrim prim = stage_->GetPrimAtPath(from);
        if (!prim || !prim.IsValid()) {
            error = QString("prim missing: %1").arg(qt::SdfPathToQString(from));
            return false;
        }

        const UsdPrim defaultPrim = stage_->GetDefaultPrim();
        if (defaultPrim && defaultPrim.GetPath() == from) {
            error = "cannot rename default prim";
            return false;
        }

        if (stage_->GetPrimAtPath(to)) {
            error = QString("destination already exists: %1").arg(qt::SdfPathToQString(to));
            return false;
        }

        UsdEditContext editContext(stage_, editTarget_);
        UsdNamespaceEditor::EditOptions options;
        options.allowRelocatesAuthoring = false;
        UsdNamespaceEditor editor(stage_, options);

        if (!editor.RenamePrim(prim, to.GetNameToken())) {
            error = "RenamePrim failed";
            return false;
        }

        std::string whyNot;
        if (!editor.CanApplyEdits(&whyNot)) {
            error = whyNot.empty() ? QStringLiteral("USD namespace rename cannot be applied")
                                   : qt::StringToQString(whyNot);
            return false;
        }

        const UsdStageLoadRules loadRules = remappedLoadRules({ qMakePair(from, to) });

        if (!editor.ApplyEdits()) {
            error = "USD namespace rename failed";
            return false;
        }

        if (stage_->GetLoadRules() != loadRules)
            stage_->SetLoadRules(loadRules);
        changes_.append({ Change::Type::Rename, from, to });
        return true;
    }

    bool NamespaceEditor::reparentPrim(const SdfPath& from, const SdfPath& to, QString& error)
    {
        return reparentPrims({ qMakePair(from, to) }, error);
    }

    bool NamespaceEditor::reparentPrims(const QList<QPair<SdfPath, SdfPath>>& moves, QString& error)
    {
        PerfScope perfScope("usd.namespace_reparent");
        changes_.clear();

        if (!stage_ || !editTarget_.GetLayer()) {
            error = !stage_ ? "invalid stage" : "invalid edit target";
            return false;
        }

        if (moves.isEmpty())
            return true;

        QSet<SdfPath> sourcePaths;
        QSet<SdfPath> destinationPaths;
        QList<QPair<SdfPath, SdfPath>> effectiveMoves;
        effectiveMoves.reserve(moves.size());

        for (const auto& move : moves) {
            const SdfPath& from = move.first;
            const SdfPath& to = move.second;

            if (from == to)
                continue;

            if (sourcePaths.contains(from)) {
                error = QString("duplicate move source: %1").arg(qt::SdfPathToQString(from));
                return false;
            }

            if (destinationPaths.contains(to)) {
                error = QString("duplicate move destination: %1").arg(qt::SdfPathToQString(to));
                return false;
            }

            sourcePaths.insert(from);
            destinationPaths.insert(to);
            effectiveMoves.append(move);
        }

        if (effectiveMoves.isEmpty())
            return true;

        // Validate the batch against the unchanged stage before applying any
        // edits.  A destination cannot live below another source that is also
        // being moved by this batch: once that source is moved, the destination
        // parent disappears and a later edit would fail after an earlier edit
        // has already modified the stage.  Rejecting these dependencies up
        // front keeps failed batches transactional without copying the complete
        // layer stack on every reparent.
        for (const auto& move : effectiveMoves) {
            const SdfPath& from = move.first;
            const SdfPath& to = move.second;

            if (!validateMove(from, to, sourcePaths, error))
                return false;

            // Check ancestors against the source set instead of comparing every
            // move pair. The work is proportional to path depth rather than n².
            for (SdfPath ancestor = from.GetParentPath(); ancestor != SdfPath::AbsoluteRootPath();
                 ancestor = ancestor.GetParentPath()) {
                if (sourcePaths.contains(ancestor)) {
                    error = QString("overlapping move sources are not supported: %1 and %2")
                                .arg(qt::SdfPathToQString(from), qt::SdfPathToQString(ancestor));
                    return false;
                }
            }

            const SdfPath destinationParent = to.GetParentPath();
            for (SdfPath ancestor = destinationParent; ancestor != SdfPath::AbsoluteRootPath();
                 ancestor = ancestor.GetParentPath()) {
                if (sourcePaths.contains(ancestor) && ancestor != from) {
                    error = QString("move destination parent is also being moved: %1 below %2")
                                .arg(qt::SdfPathToQString(destinationParent), qt::SdfPathToQString(ancestor));
                    return false;
                }
            }
        }

        // Capture the intended load policy before changing namespace.  The
        // resulting rules are only applied if they are actually different;
        // this avoids an unnecessary stage-wide payload recomposition for the
        // common case where source and destination inherit the same policy.
        const UsdStageLoadRules loadRules = remappedLoadRules(effectiveMoves);

        if (effectiveMoves.size() >= 128 && canUseBatchNamespaceEdit(stage_, editTarget_.GetLayer(), effectiveMoves)) {
            SdfBatchNamespaceEdit batch;
            for (const auto& move : effectiveMoves)
                batch.Add(move.first, move.second);

            if (editTarget_.GetLayer()->CanApply(batch)) {
                if (!editTarget_.GetLayer()->Apply(batch)) {
                    error = "Sdf namespace move batch failed";
                    return false;
                }

                if (stage_->GetLoadRules() != loadRules)
                    stage_->SetLoadRules(loadRules);

                for (const auto& move : effectiveMoves) {
                    const Change::Type type = move.first.GetParentPath() == move.second.GetParentPath()
                                                  ? Change::Type::Rename
                                                  : Change::Type::Reparent;
                    changes_.append({ type, move.first, move.second });
                }
                return true;
            }

            // Keep the namespace editor path for batches the Sdf layer cannot
            // apply as one atomic namespace edit.
        }

        UsdEditContext editContext(stage_, editTarget_);
        UsdNamespaceEditor::EditOptions options;
        options.allowRelocatesAuthoring = false;

        // OpenUSD 25.11 effectively supports one queued namespace operation per
        // editor, so apply the requested moves one at a time.  Do not snapshot
        // the complete local layer stack: on production stages copying every
        // layer is far more expensive than the edit itself.  If a later move
        // fails, roll back the moves that already succeeded through the same
        // namespace editor API so dependency paths are repaired in reverse too.
        QList<QPair<SdfPath, SdfPath>> appliedMoves;
        appliedMoves.reserve(effectiveMoves.size());
        auto rollbackAppliedMoves = [&]() -> QString {
            QStringList rollbackErrors;

            for (auto it = appliedMoves.crbegin(); it != appliedMoves.crend(); ++it) {
                UsdNamespaceEditor rollbackEditor(stage_, options);
                std::string whyNot;

                if (!rollbackEditor.MovePrimAtPath(it->second, it->first)) {
                    rollbackErrors.append(QString("could not queue rollback: %1 -> %2")
                                              .arg(qt::SdfPathToQString(it->second), qt::SdfPathToQString(it->first)));
                    continue;
                }

                if (!rollbackEditor.CanApplyEdits(&whyNot)) {
                    rollbackErrors.append(
                        whyNot.empty() ? QString("rollback cannot be applied: %1 -> %2")
                                             .arg(qt::SdfPathToQString(it->second), qt::SdfPathToQString(it->first))
                                       : qt::StringToQString(whyNot));
                    continue;
                }

                if (!rollbackEditor.ApplyEdits()) {
                    rollbackErrors.append(QString("rollback failed: %1 -> %2")
                                              .arg(qt::SdfPathToQString(it->second), qt::SdfPathToQString(it->first)));
                }
            }

            return rollbackErrors.join("; ");
        };

        for (const auto& move : effectiveMoves) {
            UsdNamespaceEditor editor(stage_, options);
            std::string whyNot;

            if (!editor.MovePrimAtPath(move.first, move.second)) {
                const QString rollbackError = rollbackAppliedMoves();
                error = QString("USD namespace move could not be queued: %1 -> %2")
                            .arg(qt::SdfPathToQString(move.first), qt::SdfPathToQString(move.second));
                if (!rollbackError.isEmpty())
                    error += QString("; rollback: %1").arg(rollbackError);
                return false;
            }

            if (!editor.CanApplyEdits(&whyNot)) {
                const QString rollbackError = rollbackAppliedMoves();
                error = whyNot.empty() ? QStringLiteral("USD namespace move cannot be applied")
                                       : qt::StringToQString(whyNot);
                if (!rollbackError.isEmpty())
                    error += QString("; rollback: %1").arg(rollbackError);
                return false;
            }
            if (!editor.ApplyEdits()) {
                const QString rollbackError = rollbackAppliedMoves();
                error = "USD namespace move failed";
                if (!rollbackError.isEmpty())
                    error += QString("; rollback: %1").arg(rollbackError);
                return false;
            }
            appliedMoves.append(move);
        }

        if (stage_->GetLoadRules() != loadRules)
            stage_->SetLoadRules(loadRules);

        for (const auto& move : effectiveMoves) {
            const Change::Type type = move.first.GetParentPath() == move.second.GetParentPath()
                                          ? Change::Type::Rename
                                          : Change::Type::Reparent;
            changes_.append({ type, move.first, move.second });
        }

        return true;
    }

    const QList<NamespaceEditor::Change>& NamespaceEditor::changes() const { return changes_; }

    bool NamespaceEditor::validateMove(const SdfPath& from, const SdfPath& to, const QSet<SdfPath>& sourcePaths,
                                       QString& error) const
    {
        if (from.IsEmpty() || to.IsEmpty() || from == SdfPath::AbsoluteRootPath() || !from.IsPrimPath()
            || !to.IsPrimPath()) {
            error = "invalid move path";
            return false;
        }

        const UsdPrim defaultPrim = stage_->GetDefaultPrim();
        if (defaultPrim && defaultPrim.GetPath() == from) {
            error = "cannot move default prim";
            return false;
        }

        if (to.HasPrefix(from)) {
            error = "cannot move a prim below itself";
            return false;
        }

        QString validationError;
        if (!layer::validatePrim(stage_, editTarget_.GetLayer(), from, validationError)) {
            error = validationError;
            return false;
        }

        if (!layer::validateParent(stage_, editTarget_.GetLayer(), to.GetParentPath(), validationError)) {
            error = validationError;
            return false;
        }

        const SdfPath fromParentPath = from.GetParentPath();
        const SdfPath toParentPath = to.GetParentPath();

        if ((fromParentPath != SdfPath::AbsoluteRootPath() && stage::isInsideCompositionArc(stage_, fromParentPath))
            || (toParentPath != SdfPath::AbsoluteRootPath() && stage::isInsideCompositionArc(stage_, toParentPath))) {
            error = "cannot move into or out of composed prims";
            return false;
        }

        const UsdPrim existing = stage_->GetPrimAtPath(to);
        if (existing && !sourcePaths.contains(to)) {
            error = QString("destination already exists: %1").arg(qt::SdfPathToQString(to));
            return false;
        }

        return true;
    }

    UsdStageLoadRules NamespaceEditor::remappedLoadRules(const QList<QPair<SdfPath, SdfPath>>& moves) const
    {
        const UsdStageLoadRules original = stage_->GetLoadRules();
        UsdStageLoadRules result;

        // Move explicit rules that live on or below a moved subtree.  Rules at
        // a destination that is being replaced are dropped so stale destination
        // policy cannot override the moved subtree.
        for (const auto& rule : original.GetRules()) {
            SdfPath path = rule.first;
            bool moved = false;

            for (const auto& move : moves) {
                if (path == move.first || path.HasPrefix(move.first)) {
                    path = path.ReplacePrefix(move.first, move.second);
                    moved = true;
                    break;
                }
            }

            if (!moved) {
                bool replaced = false;
                for (const auto& move : moves) {
                    if (path == move.second || path.HasPrefix(move.second)) {
                        replaced = true;
                        break;
                    }
                }

                if (replaced)
                    continue;
            }

            result.AddRule(path, rule.second);
        }

        // If the moved root had no explicit rule, preserve its inherited source
        // policy only when the destination would otherwise inherit a different
        // policy.  Avoiding redundant destination rules is important: merely
        // changing the load-rule table can force payload recomposition across a
        // very large stage even when the effective policy is unchanged.
        for (const auto& move : moves) {
            bool hasExplicitRootRule = false;

            for (const auto& rule : original.GetRules()) {
                if (rule.first == move.first) {
                    hasExplicitRootRule = true;
                    break;
                }
            }

            if (hasExplicitRootRule)
                continue;

            const auto sourceRule = original.GetEffectiveRuleForPath(move.first);
            const auto destinationRule = result.GetEffectiveRuleForPath(move.second);

            if (sourceRule != destinationRule)
                result.AddRule(move.second, sourceRule);
        }

        return result;
    }

}  // namespace edit
}  // namespace stageviz
