// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell
// https://github.com/mikaelsundell/stageviz

#include "commandstage.h"
#include "commandutils.h"
#include "tracelocks.h"
#include "usdutils.h"
#include <cmath>
#include <memory>
#include <pxr/usd/sdf/attributeSpec.h>
#include <pxr/usd/sdf/changeBlock.h>
#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/sdf/primSpec.h>
#include <pxr/usd/sdf/schema.h>
#include <pxr/usd/usd/editContext.h>
#include <pxr/usd/usd/editTarget.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usdGeom/tokens.h>
#include <pxr/usd/usdRender/settings.h>
#include <pxr/usd/usdRender/tokens.h>

namespace stageviz {

namespace {
    using command::currentEditLayer;
}  // namespace

Command
stageUp(Session::StageUp stageUp)
{
    auto state = std::make_shared<Session::StageUp>(Session::StageUp::Y);
    return Command(
        [stageUp, state](Session* session) {
            session->beginProgressBlock("Set stage up", 1);
            command::runWorker([session, stageUp, state]() {
                *state = session->stageUp();
                session->setStageUp(stageUp);
                command::queueToSession(session, [session, stageUp]() {
                    using Status = Session::Notify::Status;
                    const QString axis = (stageUp == Session::StageUp::Z) ? "Z" : "Y";
                    session->updateProgressNotify(Session::Notify(QString("Stage up set to %1").arg(axis), {},
                                                                  Status::Success),
                                                  1);
                    session->endProgressBlock();
                });
            });
        },
        [state](Session* session) {
            session->beginProgressBlock("Undo set stage up", 1);
            command::runWorker([session, state]() {
                session->setStageUp(*state);
                command::queueToSession(session, [session, state]() {
                    using Status = Session::Notify::Status;
                    const QString axis = (*state == Session::StageUp::Z) ? "Z" : "Y";
                    session->updateProgressNotify(Session::Notify(QString("Set stage up undone to %1").arg(axis), {},
                                                                  Status::Success),
                                                  1);
                    session->endProgressBlock();
                });
            });
        });
}

static Command
setStageFields(const QString& name, const QList<std::pair<TfToken, double>>& fields, bool valid)
{
    struct State {
        SdfLayerHandle root;
        QList<VtValue> previous;
        bool applied = false;
    };
    auto state = std::make_shared<State>();
    auto run = [name, fields, valid, state](Session* session, bool undo) {
        if (!session || (undo && !state->applied))
            return;
        command::beginDeferred(session, (undo ? "Undo " : "Set ") + name, 1);
        command::runWorker([=]() {
            bool success = false;
            {
                WRITE_LOCKER(locker, session->stageLock(), "stageLock");
                const auto stage = session->stageUnsafe();
                const auto root = stage ? stage->GetRootLayer() : SdfLayerHandle();
                if (valid && root && root->PermissionToEdit() && (!undo || root == state->root)) {
                    const auto path = SdfPath::AbsoluteRootPath();
                    QList<VtValue> current;
                    for (const auto& field : fields)
                        current.append(root->GetField(path, field.first));
                    if (!undo) {
                        state->root = root;
                        state->previous = current;
                    }
                    auto write = [&](const TfToken& field, const VtValue& value) {
                        if (value.IsEmpty())
                            root->EraseField(path, field);
                        else
                            root->SetField(path, field, value);
                        return root->GetField(path, field) == value;
                    };
                    SdfChangeBlock block;
                    success = true;
                    for (qsizetype i = 0; i < fields.size(); ++i) {
                        const auto& [field, value] = fields.at(i);
                        success = write(field, undo ? state->previous.at(i) : VtValue(value)) && success;
                    }
                    if (!success) {
                        for (qsizetype i = 0; i < fields.size(); ++i)
                            write(fields.at(i).first, current.at(i));
                    }
                    if (success)
                        state->applied = !undo;
                }
            }
            command::queueToSession(session, [=]() {
                using Status = Session::Notify::Status;
                command::finishDeferred(session,
                                        success
                                            ? (undo ? QString("Restored %1").arg(name) : QString("Set %1").arg(name))
                                            : QString("Could not edit stage metadata %1").arg(name),
                                        {}, success ? Status::Success : Status::Error);
                if (success)
                    session->notifyRedraw();
            });
        });
    };
    return Command([run](Session* session) { run(session, false); }, [run](Session* session) { run(session, true); });
}

Command
setStageMetersPerUnit(double value)
{
    return setStageFields("stage units", { { UsdGeomTokens->metersPerUnit, value } },
                          std::isfinite(value) && value > 0.0);
}

Command
setStageTimeCodesPerSecond(double value)
{
    return setStageFields("stage time-code rate", { { SdfFieldKeys->TimeCodesPerSecond, value } },
                          std::isfinite(value) && value > 0.0);
}

Command
setStageTimeCodeRange(std::optional<double> start, std::optional<double> end)
{
    QList<std::pair<TfToken, double>> fields;
    if (start)
        fields.append({ SdfFieldKeys->StartTimeCode, *start });
    if (end)
        fields.append({ SdfFieldKeys->EndTimeCode, *end });
    const bool valid = !fields.isEmpty() && (!start || std::isfinite(*start)) && (!end || std::isfinite(*end));
    return setStageFields("stage time-code range", fields, valid);
}

Command
setStageRenderingColorSpace(const TfToken& colorSpace)
{
    struct State {
        SdfPath createdSettings;
        SdfPathVector createdOvers;
        VtValue previousSettingsPath;
        command::RootPropertyState property;
        bool applied = false;
    };
    auto state = std::make_shared<State>();
    auto restore = [state](const SdfLayerHandle& root) {
        SdfChangeBlock block;
        if (!state->createdSettings.IsEmpty()) {
            const auto& key = UsdRenderTokens->renderSettingsPrimPath;
            if (state->previousSettingsPath.IsEmpty())
                root->EraseField(SdfPath::AbsoluteRootPath(), key);
            else
                root->SetField(SdfPath::AbsoluteRootPath(), key, state->previousSettingsPath);
            const auto prim = root->GetPrimAtPath(state->createdSettings);
            return !prim || root->GetPseudoRoot()->RemoveNameChild(prim);
        }
        const bool restored = command::restoreRootPropertyState(root, state->property);
        for (const auto& path : state->createdOvers) {
            if (const auto prim = root->GetPrimAtPath(path))
                root->RemovePrimIfInert(prim);
        }
        return restored;
    };
    auto run = [colorSpace, state, restore](Session* session, bool undo) {
        if (!session || (undo && !state->applied))
            return;
        command::beginDeferred(session, undo ? "Undo rendering space" : "Set rendering space", 1);
        command::runWorker([=]() {
            bool success = false;
            {
                WRITE_LOCKER(locker, session->stageLock(), "stageLock");
                const auto stage = session->stageUnsafe();
                const auto root = stage ? stage->GetRootLayer() : SdfLayerHandle();
                if (root && root->PermissionToEdit()) {
                    if (undo) {
                        success = restore(root);
                    }
                    else {
                        *state = {};
                        const auto settings = UsdRenderSettings::GetStageRenderSettings(stage);
                        auto path = settings ? settings.GetPath() : SdfPath("/RenderSettings");
                        if (!settings) {
                            for (int suffix = 1; stage->GetPrimAtPath(path) || root->GetPrimAtPath(path); ++suffix)
                                path = SdfPath("/RenderSettings_" + std::to_string(suffix));
                            state->createdSettings = path;
                            state->previousSettingsPath = root->GetField(SdfPath::AbsoluteRootPath(),
                                                                         UsdRenderTokens->renderSettingsPrimPath);
                        }
                        for (auto parent = path; parent.IsPrimPath() && !root->GetPrimAtPath(parent);
                             parent = parent.GetParentPath())
                            state->createdOvers.push_back(parent);
                        const auto attributePath = path.AppendProperty(UsdRenderTokens->renderingColorSpace);
                        state->property = command::captureRootPropertyState(root, attributePath);
                        {
                            SdfChangeBlock block;
                            const auto prim = settings ? SdfCreatePrimInLayer(root, path)
                                                       : SdfPrimSpec::New(root, path.GetName(), SdfSpecifierDef,
                                                                          "RenderSettings");
                            if (prim) {
                                auto attribute = root->GetAttributeAtPath(attributePath);
                                if (!attribute)
                                    attribute = SdfAttributeSpec::New(prim,
                                                                      UsdRenderTokens->renderingColorSpace.GetString(),
                                                                      SdfValueTypeNames->Token, SdfVariabilityUniform);
                                success = attribute && attribute->SetDefaultValue(VtValue(colorSpace));
                                if (success && !settings)
                                    root->SetField(SdfPath::AbsoluteRootPath(), UsdRenderTokens->renderSettingsPrimPath,
                                                   VtValue(path.GetString()));
                            }
                        }
                        TfToken composed;
                        const auto current = UsdRenderSettings::GetStageRenderSettings(stage);
                        if (!success || !current || current.GetPath() != path
                            || !current.GetRenderingColorSpaceAttr().Get(&composed) || composed != colorSpace) {
                            restore(root);
                            success = false;
                        }
                    }
                    state->applied = success && !undo;
                }
            }
            command::queueToSession(session, [=]() {
                using Status = Session::Notify::Status;
                command::finishDeferred(session,
                                        success ? (undo ? "Rendering space restored" : "Rendering space set")
                                                : "Could not edit the stage rendering space",
                                        {}, success ? Status::Success : Status::Error, 1);
                if (success)
                    session->notifyRedraw();
            });
        });
    };
    return Command([run](Session* session) { run(session, false); }, [run](Session* session) { run(session, true); });
}

Command
defaultPrimPath(const SdfPath& path)
{
    struct DefaultPrimState {
        SdfPath previousDefaultPrimPath;
        SdfPath newDefaultPrimPath;
    };

    auto state = std::make_shared<DefaultPrimState>();

    return Command(
        [path, state](Session* session) {
            if (!session || path.IsEmpty() || path == SdfPath::AbsoluteRootPath())
                return;

            session->beginProgressBlock("Set default prim", 1);

            command::runWorker([=]() {
                bool hadStage = true;
                bool success = false;
                QString error;

                {
                    WRITE_LOCKER(locker, session->stageLock(), "stageLock");
                    const UsdStageRefPtr stage = session->stageUnsafe();

                    if (!stage) {
                        hadStage = false;
                    }
                    else {
                        if (UsdPrim previousDefaultPrim = stage->GetDefaultPrim())
                            state->previousDefaultPrimPath = previousDefaultPrim.GetPath();
                        else
                            state->previousDefaultPrimPath = SdfPath();

                        QString editError;
                        const SdfLayerHandle editLayer = currentEditLayer(stage, editError);
                        const UsdPrim prim = stage->GetPrimAtPath(path);
                        if (!editLayer) {
                            error = editError;
                        }
                        else if (!prim || !prim.IsValid()) {
                            error = "invalid prim";
                        }
                        else if (path.GetParentPath() != SdfPath::AbsoluteRootPath()) {
                            error = "default prim must be a root prim";
                        }
                        else if (!layer::validatePrim(stage, editLayer, path, error)) {}
                        else {
                            UsdEditContext context(stage, UsdEditTarget(editLayer));
                            stage->SetDefaultPrim(prim);
                            state->newDefaultPrimPath = path;
                            success = true;
                        }
                    }
                }

                command::queueToSession(session, [=]() {
                    using Status = Session::Notify::Status;

                    if (!hadStage) {
                        session->updateProgressNotify(Session::Notify("Set default prim failed", { path },
                                                                      Status::Error),
                                                      1);
                        session->endProgressBlock();
                        return;
                    }

                    if (!success) {
                        session->updateProgressNotify(
                            Session::Notify(error.isEmpty() ? "Set default prim failed"
                                                            : QString("Set default prim failed: %1").arg(error),
                                            { path }, Status::Error),
                            1);
                        session->endProgressBlock();
                        return;
                    }

                    session->updateProgressNotify(Session::Notify("Default prim set", { path }, Status::Success), 1);
                    session->endProgressBlock();
                });
            });
        },
        [state](Session* session) {
            if (!session)
                return;

            session->beginProgressBlock("Undo set default prim", 1);

            command::runWorker([=]() {
                bool hadStage = true;
                bool success = false;
                QString error;

                {
                    WRITE_LOCKER(locker, session->stageLock(), "stageLock");
                    const UsdStageRefPtr stage = session->stageUnsafe();

                    if (!stage) {
                        hadStage = false;
                    }
                    else {
                        QString editError;
                        const SdfLayerHandle editLayer = currentEditLayer(stage, editError);
                        if (!editLayer) {
                            error = editError;
                        }
                        else if (state->previousDefaultPrimPath.IsEmpty()) {
                            UsdEditContext context(stage, UsdEditTarget(editLayer));
                            stage->ClearDefaultPrim();
                            success = true;
                        }
                        else {
                            const UsdPrim prim = stage->GetPrimAtPath(state->previousDefaultPrimPath);
                            if (!prim || !prim.IsValid()) {
                                error = "previous default prim missing";
                            }
                            else {
                                UsdEditContext context(stage, UsdEditTarget(editLayer));
                                stage->SetDefaultPrim(prim);
                                success = true;
                            }
                        }
                    }
                }

                command::queueToSession(session, [=]() {
                    using Status = Session::Notify::Status;

                    if (!hadStage) {
                        session->updateProgressNotify(Session::Notify("Undo set default prim failed", {}, Status::Error),
                                                      1);
                        session->endProgressBlock();
                        return;
                    }

                    if (!success) {
                        session->updateProgressNotify(
                            Session::Notify(error.isEmpty() ? "Undo set default prim failed"
                                                            : QString("Undo set default prim failed: %1").arg(error),
                                            {}, Status::Error),
                            1);
                        session->endProgressBlock();
                        return;
                    }

                    session->updateProgressNotify(Session::Notify("Default prim undone",
                                                                  { state->previousDefaultPrimPath }, Status::Success),
                                                  1);
                    session->endProgressBlock();
                });
            });
        });
}

Command
clearDefaultPrim()
{
    auto previousDefaultPrimPath = std::make_shared<SdfPath>();

    return Command(
        [previousDefaultPrimPath](Session* session) {
            if (!session)
                return;

            session->beginProgressBlock("Clear default prim", 1);

            command::runWorker([session, previousDefaultPrimPath]() {
                bool hadStage = true;
                bool success = false;
                QString error;

                {
                    WRITE_LOCKER(locker, session->stageLock(), "stageLock");
                    const UsdStageRefPtr stage = session->stageUnsafe();

                    if (!stage) {
                        hadStage = false;
                    }
                    else {
                        const UsdPrim previousDefaultPrim = stage->GetDefaultPrim();
                        if (!previousDefaultPrim) {
                            error = "stage has no default prim";
                        }
                        else {
                            QString editError;
                            const SdfLayerHandle editLayer = currentEditLayer(stage, editError);
                            if (!editLayer) {
                                error = editError;
                            }
                            else {
                                *previousDefaultPrimPath = previousDefaultPrim.GetPath();
                                UsdEditContext context(stage, UsdEditTarget(editLayer));
                                stage->ClearDefaultPrim();
                                success = true;
                            }
                        }
                    }
                }

                command::queueToSession(session, [session, previousDefaultPrimPath, hadStage, success, error]() {
                    using Status = Session::Notify::Status;
                    if (!hadStage || !success) {
                        const QString message = error.isEmpty() ? "Clear default prim failed"
                                                                : QString("Clear default prim failed: %1").arg(error);
                        session->updateProgressNotify(Session::Notify(message, { *previousDefaultPrimPath },
                                                                      Status::Error),
                                                      1);
                    }
                    else {
                        session->updateProgressNotify(Session::Notify("Default prim cleared",
                                                                      { *previousDefaultPrimPath }, Status::Success),
                                                      1);
                    }
                    session->endProgressBlock();
                });
            });
        },
        [previousDefaultPrimPath](Session* session) {
            if (!session || previousDefaultPrimPath->IsEmpty())
                return;

            session->beginProgressBlock("Undo clear default prim", 1);

            command::runWorker([session, previousDefaultPrimPath]() {
                bool success = false;
                QString error;

                {
                    WRITE_LOCKER(locker, session->stageLock(), "stageLock");
                    const UsdStageRefPtr stage = session->stageUnsafe();
                    if (!stage) {
                        error = "stage unavailable";
                    }
                    else {
                        QString editError;
                        const SdfLayerHandle editLayer = currentEditLayer(stage, editError);
                        const UsdPrim prim = stage->GetPrimAtPath(*previousDefaultPrimPath);
                        if (!editLayer) {
                            error = editError;
                        }
                        else if (!prim || !prim.IsValid()) {
                            error = "previous default prim missing";
                        }
                        else {
                            UsdEditContext context(stage, UsdEditTarget(editLayer));
                            stage->SetDefaultPrim(prim);
                            success = true;
                        }
                    }
                }

                command::queueToSession(session, [session, previousDefaultPrimPath, success, error]() {
                    using Status = Session::Notify::Status;
                    if (!success) {
                        const QString message = error.isEmpty()
                                                    ? "Undo clear default prim failed"
                                                    : QString("Undo clear default prim failed: %1").arg(error);
                        session->updateProgressNotify(Session::Notify(message, { *previousDefaultPrimPath },
                                                                      Status::Error),
                                                      1);
                    }
                    else {
                        session->updateProgressNotify(Session::Notify("Clear default prim undone",
                                                                      { *previousDefaultPrimPath }, Status::Success),
                                                      1);
                    }
                    session->endProgressBlock();
                });
            });
        });
}

}  // namespace stageviz
