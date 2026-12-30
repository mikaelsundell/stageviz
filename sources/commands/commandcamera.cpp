// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 - present Mikael Sundell

#include "commandcamera.h"
#include "commandprimprivate.h"
#include "commandutils.h"
#include "tracelocks.h"
#include <algorithm>
#include <cmath>
#include <memory>
#include <pxr/base/vt/array.h>
#include <pxr/base/vt/types.h>
#include <pxr/usd/sdf/changeBlock.h>
#include <pxr/usd/sdf/primSpec.h>
#include <pxr/usd/usd/editContext.h>
#include <pxr/usd/usdGeom/camera.h>
#include <utility>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE

namespace stageviz {

Command
newCameraPath(const SdfPath& parent, const QString& name, const GfCamera& camera, UsdTimeCode time)
{
    return command::createPrimCommand(
        parent, name, UsdGeomTokens->Camera, true, [camera, time](const UsdPrim& prim, QString& error) {
            const UsdGeomCamera result(prim);
            const auto parentWorld = result.ComputeParentToWorldTransform(time);
            double determinant = 0.0;
            const auto inverse = parentWorld.GetInverse(&determinant);
            if (std::abs(determinant) < 1e-12) {
                error = QStringLiteral("Camera parent has a singular transform");
                return false;
            }
            const auto projection = camera.GetProjection() == GfCamera::Orthographic ? UsdGeomTokens->orthographic
                                                                                     : UsdGeomTokens->perspective;
            const auto clip = camera.GetClippingRange();
            const auto& planes = camera.GetClippingPlanes();
            const auto stage = prim.GetStage();
            const double shutterQuarterFrame = 0.25 * stage->GetTimeCodesPerSecond() / stage->GetFramesPerSecond();
            const auto op = result.MakeMatrixXform();
            const bool ok = op && op.Set(camera.GetTransform() * inverse) && result.GetProjectionAttr().Set(projection)
                            && result.GetHorizontalApertureAttr().Set(camera.GetHorizontalAperture())
                            && result.GetVerticalApertureAttr().Set(camera.GetVerticalAperture())
                            && result.GetHorizontalApertureOffsetAttr().Set(camera.GetHorizontalApertureOffset())
                            && result.GetVerticalApertureOffsetAttr().Set(camera.GetVerticalApertureOffset())
                            && result.GetFocalLengthAttr().Set(camera.GetFocalLength())
                            && result.GetClippingRangeAttr().Set(GfVec2f(clip.GetMin(), clip.GetMax()))
                            && result.GetClippingPlanesAttr().Set(VtVec4fArray(planes.begin(), planes.end()))
                            && result.GetFStopAttr().Set(camera.GetFStop())
                            && result.GetFocusDistanceAttr().Set(camera.GetFocusDistance())
                            && result.GetShutterOpenAttr().Set(-shutterQuarterFrame)
                            && result.GetShutterCloseAttr().Set(shutterQuarterFrame);
            if (!ok)
                error = QStringLiteral("Could not initialize the camera");
            return ok;
        });
}

Command
editCamera(const SdfPath& path, const GfCamera& before, const GfCamera& after, UsdTimeCode time)
{
    struct State {
        UsdEditTarget target;
        SdfPath specPath;
        QList<SdfPath> missingPrims;
        QList<command::DependencyPropertyState> properties;
        bool applied = false;
    };
    auto state = std::make_shared<State>();
    auto restore = [state](const SdfLayerHandle& layer, QString& error) {
        SdfChangeBlock block;
        for (const auto& property : state->properties) {
            if (property.snapshotLayer)
                command::restoreDependencyProperty(layer, property, error);
            else if (const auto spec = layer->GetPropertyAtPath(property.propertyPath)) {
                if (const auto owner = layer->GetPrimAtPath(property.propertyPath.GetParentPath()))
                    owner->RemoveProperty(spec);
            }
        }
        for (const auto& path : state->missingPrims) {
            if (const auto spec = layer->GetPrimAtPath(path))
                layer->RemovePrimIfInert(spec);
        }
    };
    const auto run = [path, before, after, time, state, restore](Session* session, bool undo) {
        if (!session || (undo && !state->applied))
            return;
        command::beginDeferred(session, undo ? "Undo camera edit" : "Edit camera", 1);
        command::runWorker([=]() {
            QString error;
            {
                WRITE_LOCKER(locker, session->stageLock(), "stageLock");
                const auto stage = session->stageUnsafe();
                if (!undo && state->specPath.IsEmpty() && stage)
                    state->target = stage->GetEditTarget();
                const auto layer = state->target.GetLayer();
                const auto specPath = state->target.MapToSpecPath(path);
                const UsdGeomCamera camera(stage ? stage->GetPrimAtPath(path) : UsdPrim());
                if (!stage || !layer || !layer->PermissionToEdit() || !camera || specPath.IsEmpty()
                    || camera.GetPrim().IsInstanceProxy() || camera.GetPrim().IsInPrototype()) {
                    error = QStringLiteral("Cannot edit this camera in the target layer");
                }
                else if (undo) {
                    restore(layer, error);
                    state->applied = false;
                }
                else {
                    state->specPath = specPath;
                    state->properties.clear();
                    state->missingPrims.clear();
                    for (auto ancestor = specPath; !ancestor.IsAbsoluteRootPath();
                         ancestor = ancestor.GetParentPath()) {
                        if (!layer->GetPrimAtPath(ancestor))
                            state->missingPrims.append(ancestor);
                    }
                    auto snapshot = [&](const TfToken& name) {
                        command::DependencyPropertyState property;
                        property.propertyPath = specPath.AppendProperty(name);
                        if (layer->GetPropertyAtPath(property.propertyPath)
                            && !command::snapshotDependencyProperty(layer, property.propertyPath, property, error))
                            return false;
                        state->properties.append(property);
                        return true;
                    };
                    const auto projection = camera.GetProjectionAttr();
                    QList<std::pair<UsdAttribute, VtValue>> edits;
                    if (before.GetProjection() != after.GetProjection())
                        edits.append({ projection, VtValue(after.GetProjection() == GfCamera::Orthographic
                                                               ? UsdGeomTokens->orthographic
                                                               : UsdGeomTokens->perspective) });
                    auto edit = [&](const UsdAttribute& attribute, float original, float value) {
                        if (original != value)
                            edits.append({ attribute, VtValue(value) });
                    };
                    edit(camera.GetHorizontalApertureAttr(), before.GetHorizontalAperture(),
                         after.GetHorizontalAperture());
                    edit(camera.GetVerticalApertureAttr(), before.GetVerticalAperture(), after.GetVerticalAperture());
                    edit(camera.GetHorizontalApertureOffsetAttr(), before.GetHorizontalApertureOffset(),
                         after.GetHorizontalApertureOffset());
                    edit(camera.GetVerticalApertureOffsetAttr(), before.GetVerticalApertureOffset(),
                         after.GetVerticalApertureOffset());
                    edit(camera.GetFocusDistanceAttr(), before.GetFocusDistance(), after.GetFocusDistance());
                    const TfToken suffix("stagevizCamera");
                    const TfToken matrixName("xformOp:transform:stagevizCamera");
                    const auto order = camera.GetXformOpOrderAttr();
                    const bool moved = before.GetTransform() != after.GetTransform();
                    bool resetsStack = false;
                    UsdGeomXformOp baseOp;
                    bool foldOffset = false;
                    if (moved) {
                        const auto ops = camera.GetOrderedXformOps(&resetsStack);
                        const auto plainMatrix = camera.GetTransformOp();
                        const auto offset = camera.GetTransformOp(suffix);
                        const auto isStatic = [](const UsdGeomXformOp& op) {
                            return op && op.GetAttr().GetNumTimeSamples() == 0;
                        };
                        if (isStatic(plainMatrix) && !ops.empty() && ops.front() == plainMatrix) {
                            if (ops.size() == 1)
                                baseOp = plainMatrix;
                            else if (ops.size() == 2 && isStatic(offset) && ops.back() == offset) {
                                // Fold legacy offsets only when this layer owns the offset and its ordering.
                                const auto offsetStack = offset.GetAttr().GetPropertyStack();
                                const auto orderStack = order.GetPropertyStack();
                                if (offsetStack.size() == 1
                                    && offsetStack.front()
                                           == layer->GetPropertyAtPath(specPath.AppendProperty(matrixName))
                                    && !orderStack.empty()
                                    && orderStack.front()
                                           == layer->GetPropertyAtPath(specPath.AppendProperty(order.GetName()))) {
                                    baseOp = plainMatrix;
                                    foldOffset = true;
                                }
                            }
                        }
                    }
                    bool poseCaptured = true;
                    if (baseOp)
                        poseCaptured = snapshot(baseOp.GetName());
                    if (poseCaptured && moved && (!baseOp || foldOffset))
                        poseCaptured = snapshot(order.GetName()) && snapshot(matrixName);
                    if (poseCaptured && std::all_of(edits.cbegin(), edits.cend(), [&](const auto& change) {
                            return snapshot(change.first.GetName());
                        })) {
                        const UsdEditContext editContext(stage, state->target);
                        bool ok = true;
                        if (baseOp) {
                            const auto parent = resetsStack ? GfMatrix4d(1.0)
                                                            : camera.ComputeParentToWorldTransform(time);
                            double determinant = 0.0;
                            const auto inverse = parent.GetInverse(&determinant);
                            ok = std::abs(determinant) >= 1e-12 && baseOp.Set(after.GetTransform() * inverse);
                            if (ok && foldOffset)
                                ok = camera.SetXformOpOrder({ baseOp }, resetsStack)
                                     && camera.GetPrim().RemoveProperty(matrixName);
                        }
                        else if (moved) {
                            const auto world = camera.ComputeLocalToWorldTransform(time);
                            double determinant = 0.0;
                            const auto inverse = world.GetInverse(&determinant);
                            if (std::abs(determinant) < 1e-12) {
                                ok = false;
                            }
                            else {
                                auto op = camera.GetTransformOp(suffix);
                                GfMatrix4d previous(1.0);
                                if (op)
                                    op.Get(&previous, time);
                                else
                                    op = camera.AddTransformOp(UsdGeomXformOp::PrecisionDouble, suffix);
                                const auto attribute = op.GetAttr();
                                const bool animated = op && time.IsNumeric() && attribute.GetNumTimeSamples();
                                if (animated && !layer->GetNumTimeSamplesForPath(specPath.AppendProperty(matrixName))) {
                                    // A stronger layer's first time sample hides the weaker animation.
                                    // Copy the composed keys before writing anything to the edit target.
                                    std::vector<double> times;
                                    ok = attribute.GetTimeSamples(&times);
                                    std::vector<std::pair<double, GfMatrix4d>> samples;
                                    samples.reserve(times.size());
                                    for (const double sampleTime : times) {
                                        GfMatrix4d sample;
                                        if (!ok || !op.Get(&sample, UsdTimeCode(sampleTime))) {
                                            ok = false;
                                            break;
                                        }
                                        samples.emplace_back(sampleTime, sample);
                                    }
                                    for (const auto& [sampleTime, sample] : samples) {
                                        if (ok && sampleTime != time.GetValue())
                                            ok = op.Set(sample, UsdTimeCode(sampleTime));
                                    }
                                }
                                const auto editTime = animated ? time : UsdTimeCode::Default();
                                ok = ok && op && op.Set(after.GetTransform() * inverse * previous, editTime);
                            }
                        }
                        for (const auto& [attribute, value] : edits) {
                            if (!ok)
                                break;
                            const auto editTime = attribute.GetNumTimeSamples() ? time : UsdTimeCode::Default();
                            ok = attribute.Set(value, editTime);
                        }
                        state->applied = ok;
                        if (!ok) {
                            restore(layer, error);
                            if (error.isEmpty())
                                error = QStringLiteral("Could not author the camera edit");
                        }
                    }
                }
            }
            command::queueToSession(session, [session, path, error, undo]() {
                using Status = Session::Notify::Status;
                command::finishDeferred(session,
                                        error.isEmpty() ? (undo ? "Camera edit undone" : "Camera edited") : error,
                                        error.isEmpty() ? QList<SdfPath> { path } : QList<SdfPath> {},
                                        error.isEmpty() ? Status::Success : Status::Error);
            });
        });
    };
    return Command([run](Session* session) { run(session, false); }, [run](Session* session) { run(session, true); });
}

}  // namespace stageviz
