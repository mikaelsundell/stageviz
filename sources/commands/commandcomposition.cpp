// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell
// https://github.com/mikaelsundell/stageviz

#include "commandcomposition.h"
#include "commandutils.h"
#include "fileformats.h"
#include "qtutils.h"
#include "selectionlist.h"
#include "tracelocks.h"
#include "usdutils.h"
#include <QDir>
#include <QFileInfo>
#include <algorithm>
#include <memory>
#include <pxr/usd/sdf/copyUtils.h>
#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/sdf/layerUtils.h>
#include <pxr/usd/sdf/payload.h>
#include <pxr/usd/sdf/reference.h>
#include <pxr/usd/sdf/schema.h>
#include <pxr/usd/usd/editContext.h>
#include <pxr/usd/usd/editTarget.h>
#include <pxr/usd/usd/payloads.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usd/references.h>
#include <pxr/usd/usd/variantSets.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdUtils/dependencies.h>
#include <vector>

namespace stageviz {

namespace {
    using command::appendError;
    using command::currentEditLayer;
    using command::pathText;
    using command::validateNotInstanceProxy;

    namespace variant {
        struct SelectionState {
            struct Item {
                SdfPath path;
                bool hadPrimSpec = false;
                bool hadVariantSelectionField = false;
                VtValue variantSelectionField;
            };

            QList<Item> items;
            bool captured = false;
        };
    }  // namespace variant

    SdfLayerRefPtr relocatedMergeCopy(const SdfLayerHandle& layer)
    {
        if (!layer)
            return {};

        const SdfLayerRefPtr copy = SdfLayer::CreateAnonymous("stageviz_merge.usda");
        if (!copy)
            return {};

        copy->TransferContent(layer);
        UsdUtilsModifyAssetPaths(
            copy,
            [&](const std::string& path) {
                if (path.empty() || SdfLayer::IsAnonymousLayerIdentifier(path))
                    return path;

                const std::string anchored = SdfComputeAssetPathRelativeToLayer(layer, path);
                const QString value = QString::fromStdString(anchored);
                if (!value.contains(':') && QDir::isRelativePath(value)) {
                    const QString realPath = QString::fromStdString(layer->GetRealPath());
                    const QDir anchor = realPath.isEmpty() ? QDir::current() : QFileInfo(realPath).absoluteDir();
                    return anchor.absoluteFilePath(value).toStdString();
                }
                return anchored;
            },
            true);
        return copy;
    }

    bool mergeLayer(Session* session, const SdfLayerHandle& sourceLayer, QString& error,
                    const UsdStageRefPtr& expectedStage = {}, const UsdEditTarget& expectedTarget = {})
    {
        if (!session || !sourceLayer) {
            error = "source layer missing";
            return false;
        }

        WRITE_LOCKER(locker, session->stageLock(), "stageLock");
        const UsdStageRefPtr stage = session->stageUnsafe();
        if (!stage) {
            error = "stage missing";
            return false;
        }
        if (expectedStage && (stage != expectedStage || stage->GetEditTarget() != expectedTarget)) {
            error = "stage or edit target changed";
            return false;
        }

        const SdfLayerHandle destinationLayer = stage->GetEditTarget().GetLayer();
        if (!destinationLayer) {
            error = "edit layer missing";
            return false;
        }

        if (!sourceLayer->IsAnonymous() && !destinationLayer->IsAnonymous()
            && sourceLayer->GetRealPath() == destinationLayer->GetRealPath()) {
            error = "cannot merge a layer into itself";
            return false;
        }

        const SdfLayerRefPtr anchoredSource = relocatedMergeCopy(sourceLayer);
        if (!anchoredSource) {
            error = "failed to prepare source layer";
            return false;
        }

        for (const SdfPrimSpecHandle& sourcePrim : anchoredSource->GetRootPrims()) {
            if (!sourcePrim)
                continue;

            const SdfPath sourcePath = sourcePrim->GetPath();
            QString pathError;
            const SdfPath destinationPath = stage::buildChildPath(stage, SdfPath::AbsoluteRootPath(),
                                                                  qt::StringToQString(sourcePath.GetName()), pathError);
            if (destinationPath.IsEmpty()) {
                error = pathError.isEmpty()
                            ? QString("failed to build destination path for %1").arg(pathText(sourcePath))
                            : pathError;
                return false;
            }

            if (!SdfCopySpec(anchoredSource, sourcePath, destinationLayer, destinationPath)) {
                error = QString("failed to merge prim: %1").arg(pathText(sourcePath));
                return false;
            }
        }

        return true;
    }

    struct MergeLayerState {
        SdfLayerRefPtr snapshot;
        SdfLayerHandle editLayer;
        bool captured = false;
    };

    Command mergeLayerCommand(const QString& filename, bool flatten, const UsdStageRefPtr& importedStage = {})
    {
        auto state = std::make_shared<MergeLayerState>();
        const QString title = flatten ? QStringLiteral("Merge flattened") : QStringLiteral("Merge stage");
        const QString successMessage = flatten ? QStringLiteral("Flattened stage merged")
                                               : QStringLiteral("Stage merged");

        return Command(
            [filename, flatten, state, title, successMessage, importedStage](Session* session) {
                if (!session || (filename.isEmpty() && !importedStage))
                    return;

                session->beginProgressBlock(title, 1);
                bool success = false;
                QString error;

                if (!state->captured) {
                    READ_LOCKER(locker, session->stageLock(), "stageLock");
                    const UsdStageRefPtr stage = session->stageUnsafe();
                    if (!stage) {
                        error = "stage missing";
                    }
                    else {
                        state->editLayer = stage->GetEditTarget().GetLayer();
                        if (!state->editLayer) {
                            error = "edit layer missing";
                        }
                        else {
                            state->snapshot = SdfLayer::CreateAnonymous("stageviz_merge_snapshot.usda");
                            if (!state->snapshot)
                                error = "failed to create merge snapshot";
                            else {
                                state->snapshot->TransferContent(state->editLayer);
                                state->captured = true;
                            }
                        }
                    }
                }

                if (state->captured) {
                    const QString absFilename = fileformats::absoluteIdentifier(filename);
                    UsdStageRefPtr sourceStage = importedStage;
                    try {
                        if (!sourceStage)
                            sourceStage = UsdStage::Open(qt::QStringToString(absFilename),
                                                         flatten ? UsdStage::LoadAll : UsdStage::LoadNone);
                    } catch (const std::exception&) {
                        error = "failed to open source stage";
                    }

                    if (sourceStage) {
                        SdfLayerHandle sourceLayer;
                        SdfLayerRefPtr flattenedLayer;
                        if (flatten) {
                            flattenedLayer = sourceStage->Flatten();
                            sourceLayer = flattenedLayer;
                        }
                        else {
                            sourceLayer = sourceStage->GetRootLayer();
                        }

                        if (!sourceLayer)
                            error = flatten ? "failed to flatten source stage" : "source layer missing";
                        else
                            success = mergeLayer(session, sourceLayer, error);
                    }
                    else if (error.isEmpty()) {
                        error = "failed to open source stage";
                    }
                }

                if (!success && state->captured && state->snapshot && state->editLayer) {
                    WRITE_LOCKER(locker, session->stageLock(), "stageLock");
                    const UsdStageRefPtr stage = session->stageUnsafe();
                    if (stage && stage->GetEditTarget().GetLayer() == state->editLayer)
                        state->editLayer->TransferContent(state->snapshot);
                }

                using Status = Session::Notify::Status;
                session->updateProgressNotify(Session::Notify(success
                                                                  ? successMessage
                                                                  : appendError(QString("%1 failed").arg(title), error),
                                                              {}, success ? Status::Success : Status::Error),
                                              1);
                session->endProgressBlock();
            },
            [state, title](Session* session) {
                if (!session || !state->captured || !state->snapshot || !state->editLayer)
                    return;

                session->beginProgressBlock(QString("Undo %1").arg(title.toLower()), 1);
                bool success = false;
                {
                    WRITE_LOCKER(locker, session->stageLock(), "stageLock");
                    const UsdStageRefPtr stage = session->stageUnsafe();
                    if (stage && stage->GetEditTarget().GetLayer() == state->editLayer) {
                        state->editLayer->TransferContent(state->snapshot);
                        success = true;
                    }
                }
                using Status = Session::Notify::Status;
                session->updateProgressNotify(Session::Notify(success ? QString("%1 undone").arg(title)
                                                                      : QString("Undo %1 failed").arg(title.toLower()),
                                                              {}, success ? Status::Success : Status::Error),
                                              1);
                session->endProgressBlock();
            });
    }

    struct CompositionArcState {
        SdfLayerHandle editLayer;
        SdfPath targetPath;
        TfToken field;
        bool hadPrimSpec = false;
        bool hadField = false;
        VtValue previousValue;
        bool captured = false;
    };

    Command addCompositionArc(const QString& filename, const SdfPath& targetPath, bool payloadArc)
    {
        auto state = std::make_shared<CompositionArcState>();
        const QString title = payloadArc ? QStringLiteral("Add payload") : QStringLiteral("Add reference");
        const QString successMessage = payloadArc ? QStringLiteral("Payload added") : QStringLiteral("Reference added");
        const TfToken field = payloadArc ? SdfFieldKeys->Payload : SdfFieldKeys->References;

        return Command(
            [filename, targetPath, payloadArc, state, title, successMessage, field](Session* session) {
                if (!session || filename.isEmpty() || targetPath.IsEmpty())
                    return;

                session->beginProgressBlock(title, 1);
                bool success = false;
                QString error;
                {
                    WRITE_LOCKER(locker, session->stageLock(), "stageLock");
                    const UsdStageRefPtr stage = session->stageUnsafe();
                    if (!stage || !targetPath.IsAbsolutePath() || !targetPath.IsPrimPath()) {
                        error = "invalid stage or target path";
                    }
                    else {
                        const SdfLayerHandle editLayer = stage->GetEditTarget().GetLayer();
                        const UsdPrim targetPrim = stage->GetPrimAtPath(targetPath);
                        if (!editLayer)
                            error = "edit layer missing";
                        else if (!targetPrim || !targetPrim.IsValid())
                            error = QString("target prim missing: %1").arg(pathText(targetPath));
                        else {
                            const QString absFilename = fileformats::absoluteIdentifier(filename);
                            UsdStageRefPtr sourceStage;
                            try {
                                sourceStage = UsdStage::Open(qt::QStringToString(absFilename), UsdStage::LoadNone);
                            } catch (const std::exception&) {}

                            if (!sourceStage || !sourceStage->GetDefaultPrim()) {
                                error = "source stage has no default prim";
                            }
                            else {
                                if (!state->captured) {
                                    state->editLayer = editLayer;
                                    state->targetPath = targetPath;
                                    state->field = field;
                                    state->hadPrimSpec = bool(editLayer->GetPrimAtPath(targetPath));
                                    state->hadField = editLayer->HasField(targetPath, field);
                                    if (state->hadField)
                                        state->previousValue = editLayer->GetField(targetPath, field);
                                    state->captured = true;
                                }

                                const std::string assetPath = stage::compositionAssetPath(editLayer, absFilename);
                                success = payloadArc ? targetPrim.GetPayloads().AddPayload(assetPath)
                                                     : targetPrim.GetReferences().AddReference(assetPath);
                                if (!success)
                                    error = payloadArc ? "failed to add payload" : "failed to add reference";
                            }
                        }
                    }
                }

                using Status = Session::Notify::Status;
                session->updateProgressNotify(
                    Session::Notify(success ? successMessage : appendError(QString("%1 failed").arg(title), error),
                                    { targetPath }, success ? Status::Success : Status::Error),
                    1);
                session->endProgressBlock();
            },
            [state, title](Session* session) {
                if (!session || !state->captured || !state->editLayer)
                    return;

                session->beginProgressBlock(QString("Undo %1").arg(title.toLower()), 1);
                bool success = false;
                {
                    WRITE_LOCKER(locker, session->stageLock(), "stageLock");
                    const UsdStageRefPtr stage = session->stageUnsafe();
                    if (stage && stage->GetEditTarget().GetLayer() == state->editLayer) {
                        if (state->hadField)
                            state->editLayer->SetField(state->targetPath, state->field, state->previousValue);
                        else
                            state->editLayer->EraseField(state->targetPath, state->field);

                        if (!state->hadPrimSpec) {
                            const SdfPrimSpecHandle primSpec = state->editLayer->GetPrimAtPath(state->targetPath);
                            if (primSpec && primSpec->IsInert())
                                stage::removePrimSpec(state->editLayer, state->targetPath);
                        }
                        success = true;
                    }
                }

                using Status = Session::Notify::Status;
                session->updateProgressNotify(Session::Notify(success ? QString("%1 undone").arg(title)
                                                                      : QString("Undo %1 failed").arg(title.toLower()),
                                                              { state->targetPath },
                                                              success ? Status::Success : Status::Error),
                                              1);
                session->endProgressBlock();
            });
    }
}  // namespace

namespace {
    enum class BatchMode { Merge, Flattened, Reference, Payload };

    struct BatchSource {
        QString filename;
        SdfLayerRefPtr converted;
        QString error;
    };

    struct CompositionBatchState {
        UsdStageRefPtr stage;
        UsdEditTarget target;
        SdfLayerRefPtr before;
        SdfLayerRefPtr after;
        QList<SdfPath> beforeSelection;
        QList<SdfPath> afterSelection;
        UsdStageLoadRules beforeLoadRules;
        UsdStageLoadRules afterLoadRules;
    };

    bool batchTargetMatches(Session* session, const CompositionBatchState& state)
    {
        return session->stageUnsafe() == state.stage && state.stage->GetEditTarget() == state.target
               && state.target.GetLayer()->PermissionToEdit();
    }

    void updateBatchSelection(Session* session, const CompositionBatchState& state, bool redo)
    {
        bool current = false;
        {
            READ_LOCKER(locker, session->stageLock(), "stageLock");
            current = batchTargetMatches(session, state);
        }
        if (current)
            session->selectionList()->updatePaths(redo ? state.afterSelection : state.beforeSelection);
    }

    void restoreCompositionBatch(Session* session, const std::shared_ptr<CompositionBatchState>& state, bool redo)
    {
        const auto snapshot = redo ? state->after : state->before;
        if (!session || !snapshot)
            return;
        command::beginDeferred(session, redo ? "Redo file import" : "Undo file import", 1);
        command::runWorker([session, state, snapshot, redo]() {
            bool restored = false;
            {
                WRITE_LOCKER(locker, session->stageLock(), "stageLock");
                if (batchTargetMatches(session, *state)) {
                    state->target.GetLayer()->TransferContent(snapshot);
                    state->stage->SetLoadRules(redo ? state->afterLoadRules : state->beforeLoadRules);
                    restored = true;
                }
            }
            command::queueToSession(session, [session, state, restored, redo]() {
                command::finishDeferred(session, restored ? "File import restored" : "Could not restore file import",
                                        {},
                                        restored ? Session::Notify::Status::Success : Session::Notify::Status::Error);
                if (restored)
                    updateBatchSelection(session, *state, redo);
            });
        });
    }

    Command compositionBatch(const QList<CompositionSource>& inputs, BatchMode mode, const SdfPath& targetPath = {},
                             bool interactive = false)
    {
        // Providers can be Python callbacks. Convert them on the caller's
        // thread, without interactive settings, before any stage authoring.
        QList<BatchSource> sources;
        for (const auto& input : inputs) {
            BatchSource source;
            source.filename = input.filename.isEmpty() ? QString() : fileformats::absoluteIdentifier(input.filename);
            try {
                if (mode == BatchMode::Merge || mode == BatchMode::Flattened) {
                    UsdStageRefPtr converted = input.stage;
                    if (!converted && !fileformats::isNative(source.filename)) {
                        converted = fileformats::read(source.filename, interactive, "merge");
                        if (!converted)
                            continue;
                    }
                    if (converted) {
                        const auto snapshot = fileformats::snapshot(converted);
                        if (snapshot)
                            source.converted = snapshot->GetRootLayer();
                        else
                            source.error = "could not snapshot converted source";
                    }
                }
                else if (input.stage || !fileformats::isNative(source.filename))
                    source.error = "references and payloads require native USD files";
            } catch (const std::exception& error) {
                source.error = QString::fromUtf8(error.what());
            }
            sources.append(source);
        }
        auto state = std::make_shared<CompositionBatchState>();
        return Command(
            [sources, mode, targetPath, state](Session* session) {
                if (!session || sources.isEmpty())
                    return;
                if (state->after) {
                    restoreCompositionBatch(session, state, true);
                    return;
                }
                {
                    READ_LOCKER(locker, session->stageLock(), "stageLock");
                    state->stage = session->stageUnsafe();
                    QString error;
                    const auto layer = currentEditLayer(state->stage, error);
                    if (!layer || !layer->PermissionToEdit()) {
                        if (error.isEmpty())
                            error = "edit layer is not editable";
                        locker.unlock();
                        session->notifyStatus(Session::Notify::Status::Error, "File import failed", error);
                        return;
                    }
                    state->target = state->stage->GetEditTarget();
                    state->beforeLoadRules = state->stage->GetLoadRules();
                    state->before = SdfLayer::CreateAnonymous("import_before.usda");
                    state->before->TransferContent(layer);
                }
                state->beforeSelection = session->selectionList()->paths();
                command::beginDeferred(session, "Import files", static_cast<int>(sources.size()));
                command::runWorker([session, sources, mode, targetPath, state]() {
                    int succeeded = 0;
                    int completed = 0;
                    QList<SdfPath> created;
                    const auto editLayer = state->target.GetLayer();
                    const auto checkpoint = SdfLayer::CreateAnonymous("import_checkpoint.usda");
                    for (const auto& source : sources) {
                        if (session->isProgressBlockCancelled())
                            break;
                        {
                            READ_LOCKER(locker, session->stageLock(), "stageLock");
                            if (!batchTargetMatches(session, *state))
                                break;
                        }
                        QString error = source.error;
                        bool success = false;
                        SdfPath createdPath;
                        bool checkpointCaptured = false;
                        UsdStageLoadRules checkpointRules;
                        try {
                            UsdStageRefPtr incoming;
                            SdfLayerRefPtr layer = source.converted;
                            if (error.isEmpty() && !layer) {
                                incoming = UsdStage::Open(source.filename.toStdString(), mode == BatchMode::Flattened
                                                                                             ? UsdStage::LoadAll
                                                                                             : UsdStage::LoadNone);
                                if (!incoming)
                                    error = "could not open source stage";
                                else if (mode == BatchMode::Merge)
                                    layer = incoming->GetRootLayer();
                                else if (mode == BatchMode::Flattened)
                                    layer = incoming->Flatten();
                                else if (!incoming->GetDefaultPrim())
                                    error = "source stage has no default prim";
                            }
                            {
                                READ_LOCKER(locker, session->stageLock(), "stageLock");
                                if (!batchTargetMatches(session, *state))
                                    break;
                                checkpoint->TransferContent(editLayer);
                                checkpointRules = state->stage->GetLoadRules();
                                checkpointCaptured = true;
                            }
                            if (error.isEmpty()) {
                                if (mode == BatchMode::Merge || mode == BatchMode::Flattened)
                                    success = mergeLayer(session, layer, error, state->stage, state->target);
                                else {
                                    WRITE_LOCKER(locker, session->stageLock(), "stageLock");
                                    if (!batchTargetMatches(session, *state))
                                        break;
                                    auto prim = state->stage->GetPrimAtPath(targetPath);
                                    if (targetPath.IsEmpty()) {
                                        createdPath
                                            = stage::buildChildPath(state->stage, SdfPath::AbsoluteRootPath(),
                                                                    QFileInfo(source.filename).completeBaseName(),
                                                                    error);
                                        if (!createdPath.IsEmpty())
                                            prim = UsdGeomXform::Define(state->stage, createdPath).GetPrim();
                                    }
                                    if (prim && validateNotInstanceProxy(state->stage, prim.GetPath(), error)) {
                                        const auto asset = stage::compositionAssetPath(editLayer, source.filename);
                                        success = mode == BatchMode::Reference
                                                      ? prim.GetReferences().AddReference(asset)
                                                      : prim.GetPayloads().AddPayload(asset);
                                        if (success && mode == BatchMode::Payload && !createdPath.IsEmpty())
                                            state->stage->Load(prim.GetPath());
                                    }
                                    else if (error.isEmpty())
                                        error = "target prim missing";
                                }
                            }
                        } catch (const std::exception& failure) {
                            success = false;
                            error = QString::fromUtf8(failure.what());
                        }
                        if (!success && checkpointCaptured) {
                            WRITE_LOCKER(locker, session->stageLock(), "stageLock");
                            if (batchTargetMatches(session, *state)) {
                                editLayer->TransferContent(checkpoint);
                                state->stage->SetLoadRules(checkpointRules);
                            }
                        }
                        if (success) {
                            ++succeeded;
                            if (!createdPath.IsEmpty())
                                created.append(createdPath);
                        }
                        session->updateProgressNotify(
                            Session::Notify(
                                success ? QString("Imported %1").arg(source.filename)
                                        : appendError(QString("Import failed: %1").arg(source.filename), error),
                                {}, success ? Session::Notify::Status::Success : Session::Notify::Status::Error),
                            ++completed);
                    }
                    bool current = false;
                    {
                        READ_LOCKER(locker, session->stageLock(), "stageLock");
                        current = batchTargetMatches(session, *state);
                        if (current) {
                            state->after = SdfLayer::CreateAnonymous("import_after.usda");
                            state->after->TransferContent(editLayer);
                            state->afterLoadRules = state->stage->GetLoadRules();
                        }
                    }
                    state->afterSelection = created.isEmpty() ? state->beforeSelection : created;
                    command::queueToSession(session, [session, state, current, succeeded, completed,
                                                      count = sources.size()]() {
                        const auto status = succeeded == count ? Session::Notify::Status::Success
                                            : succeeded > 0    ? Session::Notify::Status::Warning
                                                               : Session::Notify::Status::Error;
                        command::finishDeferred(session, QString("Imported %1 of %2 files").arg(succeeded).arg(count),
                                                {}, status, completed);
                        if (current)
                            updateBatchSelection(session, *state, true);
                    });
                });
            },
            [state](Session* session) { restoreCompositionBatch(session, state, false); });
    }

    QList<CompositionSource> compositionSources(const QStringList& filenames)
    {
        QList<CompositionSource> sources;
        for (const auto& filename : filenames)
            sources.append({ filename, {} });
        return sources;
    }
}  // namespace

Command
mergeStage(const QStringList& filenames, bool interactive)
{
    return mergeStage(compositionSources(filenames), interactive);
}

Command
mergeStage(const QList<CompositionSource>& sources, bool interactive)
{
    return compositionBatch(sources, BatchMode::Merge, {}, interactive);
}

Command
mergeFlattenedStage(const QStringList& filenames, bool interactive)
{
    return mergeFlattenedStage(compositionSources(filenames), interactive);
}

Command
mergeFlattenedStage(const QList<CompositionSource>& sources, bool interactive)
{
    return compositionBatch(sources, BatchMode::Flattened, {}, interactive);
}

Command
addReference(const QStringList& filenames, const SdfPath& targetPath)
{
    return compositionBatch(compositionSources(filenames), BatchMode::Reference, targetPath);
}

Command
addPayload(const QStringList& filenames, const SdfPath& targetPath)
{
    return compositionBatch(compositionSources(filenames), BatchMode::Payload, targetPath);
}

Command
mergeStage(const QString& filename, bool interactive)
{
    try {
        return fileformats::isNative(filename)
                   ? mergeLayerCommand(filename, false)
                   : mergeLayerCommand({}, false, fileformats::read(filename, interactive, "merge"));
    } catch (const std::exception& error) {
        const QString message = QString::fromUtf8(error.what());
        return Command([message](Session* session) {
            if (session)
                session->notifyStatus(Session::Notify::Status::Error, "File import failed", message);
        });
    }
}

Command
mergeFlattenedStage(const QString& filename, bool interactive)
{
    try {
        return fileformats::isNative(filename)
                   ? mergeLayerCommand(filename, true)
                   : mergeLayerCommand({}, true, fileformats::read(filename, interactive, "merge"));
    } catch (const std::exception& error) {
        const QString message = QString::fromUtf8(error.what());
        return Command([message](Session* session) {
            if (session)
                session->notifyStatus(Session::Notify::Status::Error, "File import failed", message);
        });
    }
}

Command
mergeStage(const UsdStageRefPtr& stage)
{
    return mergeLayerCommand({}, false, fileformats::snapshot(stage));
}

Command
mergeFlattenedStage(const UsdStageRefPtr& stage)
{
    return mergeLayerCommand({}, true, fileformats::snapshot(stage));
}

Command
addReference(const QString& filename, const SdfPath& targetPath)
{
    return addCompositionArc(filename, targetPath, false);
}

Command
addPayload(const QString& filename, const SdfPath& targetPath)
{
    return addCompositionArc(filename, targetPath, true);
}

Command
setVariantSelection(const QList<SdfPath>& paths, const QString& setName, const QString& value)
{
    auto state = std::make_shared<variant::SelectionState>();
    const std::string variantSetName = qt::QStringToString(setName);
    const std::string variantValue = qt::QStringToString(value);

    return Command(
        [paths, variantSetName, variantValue, state](Session* session) {
            if (!session || paths.isEmpty() || variantSetName.empty() || variantValue.empty())
                return;

            const QList<SdfPath> uniquePaths = path::uniquePaths(paths);

            session->beginProgressBlock("Set variant", uniquePaths.size());

            command::runWorker([session, uniquePaths, variantSetName, variantValue, state]() {
                QList<command::Result> pending;
                pending.reserve(16);

                QList<SdfPath> changed;
                path::PathCollector collector(changed);
                changed.reserve(uniquePaths.size());

                {
                    WRITE_LOCKER(locker, session->stageLock(), "stageLock");
                    const UsdStageRefPtr stage = session->stageUnsafe();

                    if (stage) {
                        QString editError;
                        const SdfLayerHandle editLayer = currentEditLayer(stage, editError);

                        if (editLayer) {
                            if (!state->captured) {
                                state->items.clear();
                                state->items.reserve(uniquePaths.size());

                                for (const SdfPath& inputPath : uniquePaths) {
                                    const SdfPath primPath = inputPath.IsPropertyPath() ? inputPath.GetPrimPath()
                                                                                        : inputPath;
                                    const UsdPrim prim = stage->GetPrimAtPath(primPath);

                                    if (!prim || !prim.IsValid() || prim.IsInstanceProxy())
                                        continue;

                                    UsdVariantSet variantSet = prim.GetVariantSet(variantSetName);
                                    if (!variantSet.IsValid())
                                        continue;

                                    const std::vector<std::string> names = variantSet.GetVariantNames();
                                    if (std::find(names.begin(), names.end(), variantValue) == names.end())
                                        continue;

                                    variant::SelectionState::Item item;
                                    item.path = primPath;
                                    item.hadPrimSpec = bool(editLayer->GetPrimAtPath(primPath));
                                    item.hadVariantSelectionField = editLayer->HasField(primPath,
                                                                                        SdfFieldKeys->VariantSelection);

                                    if (item.hadVariantSelectionField) {
                                        item.variantSelectionField
                                            = editLayer->GetField(primPath, SdfFieldKeys->VariantSelection);
                                    }

                                    state->items.append(item);
                                }

                                state->captured = true;
                            }
                        }
                    }
                }

                int completed = 0;
                for (const SdfPath& inputPath : uniquePaths) {
                    if (!session || session->isProgressBlockCancelled())
                        break;

                    command::Result result;
                    result.path = inputPath;
                    result.message = "Variant set";
                    result.status = Session::Notify::Status::Error;

                    QString error;
                    bool success = false;

                    try {
                        WRITE_LOCKER(locker, session->stageLock(), "stageLock");
                        const UsdStageRefPtr stage = session->stageUnsafe();

                        if (!stage) {
                            error = "Stage not available";
                        }
                        else {
                            QString editError;
                            const SdfLayerHandle editLayer = currentEditLayer(stage, editError);

                            if (!editLayer) {
                                error = editError;
                            }
                            else {
                                const SdfPath primPath = inputPath.IsPropertyPath() ? inputPath.GetPrimPath()
                                                                                    : inputPath;
                                const UsdPrim prim = stage->GetPrimAtPath(primPath);
                                if (!prim || !prim.IsValid()) {
                                    error = QString("prim missing: %1").arg(pathText(primPath));
                                }
                                else if (prim.IsInstanceProxy()) {
                                    error = QString("cannot edit instance proxy: %1").arg(pathText(primPath));
                                }
                                else {
                                    UsdVariantSet variantSet = prim.GetVariantSet(variantSetName);

                                    if (!variantSet.IsValid()) {
                                        error = QString("variant set missing: %1").arg(pathText(primPath));
                                    }
                                    else {
                                        const std::vector<std::string> names = variantSet.GetVariantNames();

                                        if (std::find(names.begin(), names.end(), variantValue) == names.end()) {
                                            error = QString("variant value missing: %1").arg(pathText(primPath));
                                        }
                                        else if (variantSet.GetVariantSelection() == variantValue) {
                                            success = true;
                                        }
                                        else {
                                            UsdEditContext context(stage, stage->GetEditTarget());

                                            success = variantSet.SetVariantSelection(variantValue);

                                            if (!success)
                                                error = QString("failed to set variant: %1").arg(pathText(primPath));
                                        }

                                        if (success)
                                            collector.append(primPath);
                                    }
                                }
                            }
                        }
                    } catch (...) {
                        success = false;
                        error = "exception";
                    }

                    result.success = success;
                    result.message = success ? "Variant set" : (error.isEmpty() ? "Variant set failed" : error);
                    result.status = success ? Session::Notify::Status::Success : Session::Notify::Status::Error;

                    pending.append(result);
                    ++completed;

                    if (pending.size() >= 16) {
                        const QList<command::Result> batch = pending;

                        command::queueToSession(session, [session, batch, completed]() {
                            command::flushResults(session, batch, completed);
                        });
                        pending.clear();
                    }
                }

                command::queueToSession(session, [session, pending, completed]() {
                    if (!pending.isEmpty())
                        command::flushResults(session, pending, completed);

                    session->endProgressBlock();
                });
            });
        },
        [state](Session* session) {
            if (!session || !state->captured || state->items.isEmpty())
                return;

            session->beginProgressBlock("Undo set variant", state->items.size());

            command::runWorker([session, state]() {
                QList<command::Result> pending;
                pending.reserve(16);

                int completed = 0;

                for (const variant::SelectionState::Item& item : state->items) {
                    if (!session || session->isProgressBlockCancelled())
                        break;

                    command::Result result;
                    result.path = item.path;
                    result.message = "Variant restored";
                    result.status = Session::Notify::Status::Error;

                    QString error;
                    bool success = false;

                    try {
                        WRITE_LOCKER(locker, session->stageLock(), "stageLock");
                        const UsdStageRefPtr stage = session->stageUnsafe();

                        if (!stage) {
                            error = "Stage not available";
                        }
                        else {
                            QString editError;
                            const SdfLayerHandle editLayer = currentEditLayer(stage, editError);

                            if (!editLayer) {
                                error = editError;
                            }
                            else if (!validateNotInstanceProxy(stage, item.path, error)) {
                                // Keep the undo path from authoring through a proxy after composition changes.
                            }
                            else {
                                if (item.hadVariantSelectionField) {
                                    editLayer->SetField(item.path, SdfFieldKeys->VariantSelection,
                                                        item.variantSelectionField);
                                }
                                else {
                                    editLayer->EraseField(item.path, SdfFieldKeys->VariantSelection);
                                }

                                if (!item.hadPrimSpec) {
                                    const SdfPrimSpecHandle primSpec = editLayer->GetPrimAtPath(item.path);
                                    if (primSpec && primSpec->IsInert()
                                        && !stage::removePrimSpec(editLayer, item.path)) {
                                        error = QString("failed to remove empty variant override: %1")
                                                    .arg(pathText(item.path));
                                    }
                                }

                                success = error.isEmpty();
                            }
                        }
                    } catch (...) {
                        success = false;
                        error = "exception";
                    }

                    result.success = success;
                    result.message = success ? "Variant restored"
                                             : (error.isEmpty() ? "Variant restore failed" : error);
                    result.status = success ? Session::Notify::Status::Success : Session::Notify::Status::Error;

                    pending.append(result);
                    ++completed;

                    if (pending.size() >= 16) {
                        const QList<command::Result> batch = pending;

                        command::queueToSession(session, [session, batch, completed]() {
                            command::flushResults(session, batch, completed);
                        });

                        pending.clear();
                    }
                }

                command::queueToSession(session, [session, pending, completed]() {
                    if (!pending.isEmpty())
                        command::flushResults(session, pending, completed);

                    session->endProgressBlock();
                });
            });
        });
}

namespace {

    enum class CompositionArc { Reference, Payload };

    Command newCompositionArcPath(const SdfPath& parentPath, const QString& nameInput, const QString& assetPath,
                                  const SdfPath& primPath, CompositionArc arc)
    {
        struct NewCompositionArcState {
            SdfPath parentPath;
            SdfPath createdPath;
            TfTokenVector oldParentOrder;
            SdfLayerRefPtr editLayer;
            VtValue oldOrderOpinion;
            QList<SdfPath> createdAncestorSpecs;
            QList<SdfPath> previousSelection;
            QList<SdfPath> previousMask;
        };

        auto state = std::make_shared<NewCompositionArcState>();
        const QString title = arc == CompositionArc::Reference ? QStringLiteral("New reference")
                                                               : QStringLiteral("New payload");
        const QString successMessage = arc == CompositionArc::Reference ? QStringLiteral("Reference created")
                                                                        : QStringLiteral("Payload created");
        const QString failureMessage = arc == CompositionArc::Reference ? QStringLiteral("New reference failed")
                                                                        : QStringLiteral("New payload failed");

        return Command(
            [parentPath, nameInput, assetPath, primPath, arc, state, title, successMessage,
             failureMessage](Session* session) {
                if (!session || parentPath.IsEmpty() || assetPath.isEmpty())
                    return;

                state->previousSelection = session->selectionList()->paths();
                state->previousMask = session->mask();

                command::beginDeferred(session, title, 1);

                command::runWorker([session, parentPath, nameInput, assetPath, primPath, arc, state, successMessage,
                                    failureMessage]() {
                    bool success = false;
                    QString error;
                    SdfPath newPath;
                    QList<SdfPath> changed;

                    {
                        WRITE_LOCKER(locker, session->stageLock(), "stageLock");
                        const UsdStageRefPtr stage = session->stageUnsafe();

                        if (!stage) {
                            error = "stage missing";
                        }
                        else {
                            QString editError;
                            const SdfLayerHandle editLayer = state->editLayer ? SdfLayerHandle(state->editLayer)
                                                                              : currentEditLayer(stage, editError);

                            if (!editLayer || !editLayer->PermissionToEdit()) {
                                error = editError.isEmpty() ? QStringLiteral("edit layer is not editable") : editError;
                            }
                            else if (!layer::validateChildParent(stage, editLayer, parentPath, error)) {}
                            else {
                                newPath = stage::buildChildPath(stage, parentPath, nameInput, error);

                                if (!newPath.IsEmpty()) {
                                    state->parentPath = parentPath;
                                    state->createdPath = newPath;
                                    state->oldParentOrder.clear();
                                    state->createdAncestorSpecs.clear();

                                    state->editLayer = editLayer;
                                    state->oldOrderOpinion = layer::childOrderOpinion(editLayer, parentPath);
                                    stage::captureChildOrder(stage, parentPath, state->oldParentOrder);

                                    for (SdfPath path = parentPath;
                                         !path.IsEmpty() && path != SdfPath::AbsoluteRootPath();
                                         path = path.GetParentPath()) {
                                        if (!editLayer->GetPrimAtPath(path))
                                            state->createdAncestorSpecs.prepend(path);
                                    }

                                    UsdEditContext context(stage, UsdEditTarget(editLayer));
                                    const UsdPrim prim = stage->DefinePrim(newPath, TfToken("Xform"));

                                    if (!prim || !prim.IsValid()) {
                                        error = "failed to define composition prim";
                                    }
                                    else {
                                        const std::string asset = qt::QStringToString(assetPath);
                                        bool authored = false;

                                        if (arc == CompositionArc::Reference) {
                                            authored = prim.GetReferences().AddReference(SdfReference(asset, primPath));
                                        }
                                        else {
                                            authored = prim.GetPayloads().AddPayload(SdfPayload(asset, primPath));

                                            if (authored)
                                                stage->Load(newPath);
                                        }

                                        if (!authored) {
                                            error = arc == CompositionArc::Reference
                                                        ? QStringLiteral("failed to author reference")
                                                        : QStringLiteral("failed to author payload");
                                        }
                                        else {
                                            TfTokenVector order = state->oldParentOrder;
                                            order.push_back(newPath.GetNameToken());
                                            stage::restoreChildOrder(stage, parentPath, order);

                                            path::appendUnique(changed, parentPath);
                                            path::appendUnique(changed, newPath);
                                            success = true;
                                        }
                                    }

                                    if (!success)
                                        stage::removePrimSpec(editLayer, newPath);
                                }
                            }
                        }
                    }

                    command::queueToSession(session, [session, newPath, changed, success, error, successMessage,
                                                      failureMessage]() {
                        using Status = Session::Notify::Status;

                        command::finishDeferred(session, success ? successMessage : appendError(failureMessage, error),
                                                changed, success ? Status::Success : Status::Error);

                        if (success)
                            session->selectionList()->updatePaths({ newPath });
                    });
                });
            },
            [state, title](Session* session) {
                if (!session || state->createdPath.IsEmpty())
                    return;

                command::beginDeferred(session, QString("Undo %1").arg(title.toLower()), 1);

                command::runWorker([session, state, title]() {
                    bool success = false;
                    QString error;
                    QList<SdfPath> changed;

                    {
                        WRITE_LOCKER(locker, session->stageLock(), "stageLock");
                        const UsdStageRefPtr stage = session->stageUnsafe();

                        if (!stage) {
                            error = "stage missing";
                        }
                        else {
                            QString editError;
                            const SdfLayerHandle editLayer = state->editLayer ? SdfLayerHandle(state->editLayer)
                                                                              : currentEditLayer(stage, editError);

                            if (!editLayer || !editLayer->PermissionToEdit()) {
                                error = editError.isEmpty() ? QStringLiteral("edit layer is not editable") : editError;
                            }
                            else if (!stage::removePrimSpec(editLayer, state->createdPath)) {
                                error = QString("failed to remove prim: %1").arg(pathText(state->createdPath));
                            }
                            else {
                                layer::restoreChildOrderOpinion(editLayer, state->parentPath, state->oldOrderOpinion);

                                for (auto it = state->createdAncestorSpecs.crbegin();
                                     it != state->createdAncestorSpecs.crend(); ++it) {
                                    const SdfPrimSpecHandle spec = editLayer->GetPrimAtPath(*it);
                                    if (spec && spec->IsInert())
                                        stage::removePrimSpec(editLayer, *it);
                                }

                                path::appendUnique(changed, state->parentPath);
                                path::appendUnique(changed, state->createdPath);
                                success = true;
                            }
                        }
                    }

                    command::queueToSession(session, [session, state, changed, success, error, title]() {
                        using Status = Session::Notify::Status;

                        command::finishDeferred(session,
                                                success
                                                    ? QString("%1 undone").arg(title.mid(4))
                                                    : appendError(QString("Undo %1 failed").arg(title.mid(4)), error),
                                                changed, success ? Status::Success : Status::Error);

                        if (success) {
                            session->selectionList()->updatePaths(state->previousSelection);
                            session->setMask(state->previousMask);
                        }
                    });
                });
            });
    }

}  // namespace

Command
newReferencePath(const SdfPath& parentPath, const QString& nameInput, const QString& assetPath, const SdfPath& primPath)
{
    return newCompositionArcPath(parentPath, nameInput, assetPath, primPath, CompositionArc::Reference);
}

Command
newPayloadPath(const SdfPath& parentPath, const QString& nameInput, const QString& assetPath, const SdfPath& primPath)
{
    return newCompositionArcPath(parentPath, nameInput, assetPath, primPath, CompositionArc::Payload);
}

}  // namespace stageviz
