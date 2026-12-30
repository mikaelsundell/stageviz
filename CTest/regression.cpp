// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell

#include "bboxutils.h"
#include "commandcomposition.h"
#include "commandinstanceutils.h"
#include "commandlayer.h"
#include "commandlight.h"
#include "commandmaterial.h"
#include "commandmesh.h"
#include "commandpayload.h"
#include "commandpivot.h"
#include "commandprim.h"
#include "commandproperty.h"
#include "commandselection.h"
#include "commandstack.h"
#include "commandstage.h"
#include "commandtransform.h"
#include "commandutils.h"
#include "commandvisibility.h"
#include "console.h"
#include "fileformats.h"
#include "httpresolver.h"
#include "hydrarenderer.h"
#include "materialmenu.h"
#include "materialutils.h"
#include "notice.h"
#include "perfscope.h"
#include "qtutils.h"
#include "renderisolation.h"
#include "renderresources.h"
#include "rendersceneindex.h"
#include "renderselection.h"
#include "selectionlist.h"
#include "session.h"
#include "usdedit.h"
#include "usdutils.h"
#include "viewcamera.h"
#include "viewportcapture.h"
#include "viewstate.h"
#include <QColor>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <future>
#include <iostream>
#include <limits>
#include <map>
#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/range3d.h>
#include <pxr/base/gf/rotation.h>
#include <pxr/base/plug/plugin.h>
#include <pxr/base/plug/registry.h>
#include <pxr/base/tf/errorMark.h>
#include <pxr/imaging/hd/materialBindingSchema.h>
#include <pxr/imaging/hd/materialBindingsSchema.h>
// Windows COM defines interface as a macro, but Hydra uses it as a schema token.
#ifdef interface
#    undef interface
#endif
#include <pxr/imaging/hd/materialNetworkSchema.h>
#include <pxr/imaging/hd/materialNodeParameterSchema.h>
#include <pxr/imaging/hd/materialNodeSchema.h>
#include <pxr/imaging/hd/materialSchema.h>
#include <pxr/imaging/hd/retainedDataSource.h>
#include <pxr/imaging/hd/retainedSceneIndex.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/imaging/hd/visibilitySchema.h>
#include <pxr/imaging/hdx/selectionSceneIndexObserver.h>
#include <pxr/usd/ar/asset.h>
#include <pxr/usd/ar/resolver.h>
#include <pxr/usd/ar/timestamp.h>
#include <pxr/usd/sdf/assetPath.h>
#include <pxr/usd/sdf/fileFormat.h>
#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/sdf/namespaceEdit.h>
#include <pxr/usd/sdf/schema.h>
#include <pxr/usd/sdf/types.h>
#include <pxr/usd/usd/attribute.h>
#include <pxr/usd/usd/collectionAPI.h>
#include <pxr/usd/usd/editContext.h>
#include <pxr/usd/usd/payloads.h>
#include <pxr/usd/usd/primRange.h>
#include <pxr/usd/usd/references.h>
#include <pxr/usd/usd/relationship.h>
#include <pxr/usd/usd/variantSets.h>
#include <pxr/usd/usdGeom/bboxCache.h>
#include <pxr/usd/usdGeom/cube.h>
#include <pxr/usd/usdGeom/mesh.h>
#include <pxr/usd/usdGeom/scope.h>
#include <pxr/usd/usdGeom/sphere.h>
#include <pxr/usd/usdGeom/subset.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdGeom/xformCommonAPI.h>
#include <pxr/usd/usdGeom/xformable.h>
#include <pxr/usd/usdLux/distantLight.h>
#include <pxr/usd/usdLux/lightAPI.h>
#include <pxr/usd/usdLux/shapingAPI.h>
#include <pxr/usd/usdLux/sphereLight.h>
#include <pxr/usd/usdShade/material.h>
#include <pxr/usd/usdShade/materialBindingAPI.h>
#include <pxr/usd/usdShade/shader.h>
#include <pxr/usdImaging/usdImaging/sceneIndices.h>
#include <pxr/usdImaging/usdImaging/selectionSceneIndex.h>
#include <pxr/usdImaging/usdImaging/stageSceneIndex.h>
#include <stdexcept>

PXR_NAMESPACE_USING_DIRECTIVE
using stageviz::SelectionList;
using stageviz::Session;
using stageviz::ViewCamera;
using stageviz::ViewState;

namespace {
void
require(bool result, const char* message)
{
    if (!result)
        throw std::runtime_error(message);
}

// Each mode runs in a separate process: PerfScope caches its startup setting.
void
perfScopeLog(int mode)
{
    QTemporaryDir directory;
    require(directory.isValid(), "performance log temporary directory");
    const QByteArray path = QFile::encodeName(directory.filePath("phases.jsonl"));
    if (mode == 0)
        qunsetenv("STAGEVIZ_PERF_LOG");
    else
        qputenv("STAGEVIZ_PERF_LOG", mode == 1 ? QByteArray() : path);
    const bool enabled = mode == 2;
    require(stageviz::PerfScope::enabled() == enabled, "performance logging startup gate");
    // Later environment changes must not turn diagnostics on or redirect them.
    qputenv("STAGEVIZ_PERF_LOG", path + ".other");
    require(stageviz::PerfScope::enabled() == enabled, "performance logging cached gate");
    {
        stageviz::PerfScope outer("test.outer");
        {
            stageviz::PerfScope inner("test.inner");
        }
    }
    {
        stageviz::PerfScope appended("test.appended");
    }
    QFile file(QString::fromLocal8Bit(path));
    require(file.exists() == enabled, "disabled performance logging creates no file");
    require(!QFile::exists(QString::fromLocal8Bit(path + ".other")), "cached performance log destination");
    if (!enabled)
        return;
    require(file.open(QIODevice::ReadOnly), "read performance log");
    const auto lines = file.readAll().trimmed().split('\n');
    require(lines.size() == 3, "performance log appends one event per scope");
    const char* names[] = { "test.inner", "test.outer", "test.appended" };
    for (int i = 0; i < lines.size(); ++i) {
        QJsonParseError error;
        const auto document = QJsonDocument::fromJson(lines.at(i), &error);
        require(error.error == QJsonParseError::NoError && document.isObject(), "valid performance JSON line");
        const auto event = document.object();
        require(event.value("phase").toString() == QString::fromLatin1(names[i]), "performance phase name");
        require(event.value("start_ms").toDouble() > 0.0, "monotonic start timestamp");
        require(event.value("wall_start_ms").toDouble() > 0.0, "wall start timestamp");
        require(event.value("duration_ms").toDouble(-1.0) >= 0.0, "nonnegative scope duration");
        require(!event.value("thread").toString().isEmpty(), "performance thread identifier");
    }
}

void
writeFile(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    require(file.open(QIODevice::WriteOnly), "open fixture");
    require(file.write(bytes) == bytes.size(), "write fixture");
}

UsdStageRefPtr
diskStage(const QString& path)
{
    // Bypass the live layer registry so assertions inspect disk content.
    const auto layer = SdfLayer::OpenAsAnonymous(path.toStdString());
    require(bool(layer), "read saved layer from disk");
    const auto stage = UsdStage::Open(layer);
    require(bool(stage), "open saved layer");
    return stage;
}

bool
closeEnough(double a, double b, double epsilon = 1e-6)
{
    return std::abs(a - b) <= epsilon;
}

stageviz::XformState
captureXformState(const SdfLayerHandle& layer, const SdfPath& path)
{
    stageviz::XformState state;
    if (!layer)
        return state;

    state.hadPrimSpec = bool(layer->GetPrimAtPath(path));
    const SdfPath orderPath = path.AppendProperty(TfToken("xformOpOrder"));
    const SdfPath matrixPath = path.AppendProperty(TfToken("xformOp:transform"));
    state.hadXformOpOrderSpec = bool(layer->GetPropertyAtPath(orderPath));
    state.hadXformOpOrderDefault = layer->HasField(orderPath, SdfFieldKeys->Default);
    if (state.hadXformOpOrderDefault)
        state.xformOpOrderDefault = layer->GetField(orderPath, SdfFieldKeys->Default);
    state.hadMatrixOpSpec = bool(layer->GetPropertyAtPath(matrixPath));
    state.hadMatrixOpDefault = layer->HasField(matrixPath, SdfFieldKeys->Default);
    if (state.hadMatrixOpDefault)
        state.matrixOpDefault = layer->GetField(matrixPath, SdfFieldKeys->Default);
    return state;
}

void
drainWorkers()
{
    // Stageviz commands intentionally do their USD work on the global Qt
    // thread pool and queue completion back to the Session thread. Drain
    // both sides so command-factory tests remain deterministic.
    for (int i = 0; i < 6; ++i) {
        QThreadPool::globalInstance()->waitForDone();
        QCoreApplication::sendPostedEvents(nullptr, 0);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    }
}

void
executeCommand(stageviz::Command& command, Session& session)
{
    command.execute(&session);
    drainWorkers();
}

void
undoCommand(stageviz::Command& command, Session& session)
{
    command.undo(&session);
    drainWorkers();
}

QString
makeAssetFixture(const QString& path, const char* rootName = "/Asset")
{
    const auto stage = UsdStage::CreateNew(path.toStdString());
    require(bool(stage), "create asset fixture");
    const SdfPath root(rootName);
    stage->DefinePrim(root, TfToken("Xform"));
    stage->DefinePrim(root.AppendChild(TfToken("Geometry")), TfToken("Xform"));
    stage->SetDefaultPrim(stage->GetPrimAtPath(root));
    require(stage->GetRootLayer()->Save(), "save asset fixture");
    return path;
}

void
saveTwice(const QString& extension)
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary directory");
    Session session;
    session.setPreserveState(false);
    int retargets = 0;
    QObject::connect(&session, &Session::stageRetargeted, [&session, &retargets](const UsdStageRefPtr& replacement) {
        require(replacement == session.stage(), "retarget notification exposes the committed replacement");
        ++retargets;
    });
    require(session.newStage(), "new stage");
    const QString path = dir.filePath("scene." + extension);

    const auto original = session.stage();
    const auto originalRoot = original->GetRootLayer();
    session.stage()->DefinePrim(SdfPath("/World/First"));
    require(session.saveToFile(path), "first save");
    require(session.stage() == original && session.stage()->GetRootLayer() == originalRoot,
            "native first save preserves stage and root identity");
    require(retargets == 1, "first save announces presentation-preserving retargeting");
    require(!session.stage()->GetRootLayer()->IsAnonymous(), "first save retargets anonymous root layer");
    require(QDir::fromNativeSeparators(QString::fromStdString(session.stage()->GetRootLayer()->GetRealPath()))
                == QDir::fromNativeSeparators(path),
            "first save retargets root layer to destination");
    require(!session.stage()->GetRootLayer()->IsDirty(), "first save clears root dirty state");

    session.stage()->RemovePrim(SdfPath("/World/First"));
    session.stage()->DefinePrim(SdfPath("/World/Second"));
    require(session.saveToFile(path), "second save");
    require(retargets == 1, "ordinary saves do not request stage handoff");
    require(!session.stage()->GetRootLayer()->IsDirty(), "second save clears root dirty state");

    const auto reopened = diskStage(path);
    require(!reopened->GetPrimAtPath(SdfPath("/World/First")), "deleted prim remains deleted on disk");
    require(bool(reopened->GetPrimAtPath(SdfPath("/World/Second"))), "second edit saved");
}

void
saveRetargetIdentity()
{
    QTemporaryDir dir;
    require(dir.isValid(), "retarget fixture directory");
    for (const QString& extension : { QString("usda"), QString("usdc"), QString("usd") }) {
        const QString source = dir.filePath("source." + extension);
        {
            auto fixture = UsdStage::CreateNew(source.toStdString());
            auto prim = fixture->DefinePrim(SdfPath("/Data"));
            VtFloatArray values(8192);
            for (size_t i = 0; i < values.size(); ++i)
                values[i] = static_cast<float>(i) * 0.125f;
            auto attr = prim.CreateAttribute(TfToken("values"), SdfValueTypeNames->FloatArray);
            attr.Set(values);
            attr.Set(values, UsdTimeCode(3));
            require(fixture->GetRootLayer()->Save(), "save array fixture");
        }
        Session session;
        session.setPreserveState(false);
        require(session.loadFromFile(source), "load native fixture");
        const auto stage = session.stage();
        const auto root = stage->GetRootLayer();
        stage->DefinePrim(SdfPath("/Edited"));
        int loads = 0;
        QObject::connect(&session, &Session::stageChanged,
                         [&loads](UsdStageRefPtr, Session::LoadPolicy, Session::StageStatus) { ++loads; });
        const QString destination = dir.filePath("saved." + extension);
        require(session.saveToFile(destination), "same-codec Save As");
        require(session.stage() == stage && stage->GetRootLayer() == root, "compatible Save As retains identity");
        require(loads == 0, "Save As never announces a new document");
        require(!root->IsDirty(), "retargeted layer is clean");
        stage->DefinePrim(SdfPath("/SecondEdit"));
        require(session.saveToFile(destination), "save after retarget");
        const auto reopened = diskStage(destination);
        require(bool(reopened->GetPrimAtPath(SdfPath("/SecondEdit"))), "second edit persists");
        for (const auto time : { UsdTimeCode::Default(), UsdTimeCode(3) }) {
            VtFloatArray values;
            require(reopened->GetPrimAtPath(SdfPath("/Data")).GetAttribute(TfToken("values")).Get(&values, time),
                    "reopen array and time sample");
            require(values.size() == 8192, "Crate backing array size survives retarget");
            for (size_t i = 0; i < values.size(); ++i)
                require(values[i] == static_cast<float>(i) * 0.125f, "Crate backing values survive retarget");
        }
        require(!diskStage(source)->GetPrimAtPath(SdfPath("/Edited")), "Save As leaves source unchanged");
        if (extension != "usd") {
            const QString converted = dir.filePath(QString("converted.") + (extension == "usda" ? "usdc" : "usda"));
            require(session.saveToFile(converted), "typed codec conversion");
            require(session.stage() != stage, "typed codec conversion replaces incompatible root");
            require(loads == 0, "conversion still preserves logical document notifications");
            require(bool(diskStage(converted)->GetPrimAtPath(SdfPath("/SecondEdit"))), "converted output is readable");
        }
    }
    // A material library repeats layer-anchored textures across many inputs.
    // These absolute paths are context independent and must not force a flush.
    const QString texture = dir.filePath("texture.dat");
    writeFile(texture, "synthetic texture");
    const QString anchoredLibrary = dir.filePath("anchored.usda");
    {
        const auto library = UsdStage::CreateNew(anchoredLibrary.toStdString());
        for (int i = 0; i < 1500; ++i)
            library->DefinePrim(SdfPath("/Look" + std::to_string(i)))
                .CreateAttribute(TfToken("texture"), SdfValueTypeNames->Asset)
                .Set(SdfAssetPath(texture.toStdString()));
        require(library->GetRootLayer()->Save(), "save large anchored library");
    }
    Session anchored;
    anchored.setPreserveState(false);
    require(anchored.newStage(), "new stage with anchored library");
    anchored.stage()->GetRootLayer()->SetSubLayerPaths({ anchoredLibrary.toStdString() });
    int equivalentRetargets = 0;
    QObject::connect(&anchored, &Session::stageRetargeting,
                     [&](UsdStageRefPtr, bool begin, bool equivalent) { equivalentRetargets += begin && equivalent; });
    require(anchored.saveToFile(dir.filePath("first.usd")), "first save with large anchored library");
    require(equivalentRetargets == 1, "anchored library retains rendering across resolver context changes");
    require(QDir().mkpath(dir.filePath("old")) && QDir().mkpath(dir.filePath("new")), "resolver directories");
    writeFile(dir.filePath("old/lookup.png"), "old asset");
    writeFile(dir.filePath("new/lookup.png"), "new asset");
    const QString libraryPath = dir.filePath("library.usda");
    {
        auto library = UsdStage::CreateNew(libraryPath.toStdString());
        library->DefinePrim(SdfPath("/Look"))
            .CreateAttribute(TfToken("texture"), SdfValueTypeNames->Asset)
            .Set(SdfAssetPath("lookup.png"));
        require(library->GetRootLayer()->Save(), "save contextual asset library");
        auto source = UsdStage::CreateNew(dir.filePath("old/context.usda").toStdString());
        source->GetRootLayer()->SetSubLayerPaths({ libraryPath.toStdString() });
        require(source->GetRootLayer()->Save(), "save contextual root");
    }
    Session contextual;
    contextual.setPreserveState(false);
    require(contextual.loadFromFile(dir.filePath("old/context.usda")), "load contextual assets");
    const auto original = contextual.stage();
    SdfAssetPath asset;
    require(original->GetPrimAtPath(SdfPath("/Look")).GetAttribute(TfToken("texture")).Get(&asset),
            "read original asset");
    require(QDir::fromNativeSeparators(QString::fromStdString(asset.GetResolvedPath()))
                == dir.filePath("old/lookup.png"),
            "original search path");
    int retained = 0;
    QObject::connect(&contextual, &Session::stageRetargeting,
                     [&retained](UsdStageRefPtr, bool begin, bool) { retained += begin; });
    require(contextual.saveToFile(dir.filePath("new/context.usda")), "save with changed asset resolution");
    require(contextual.stage() != original && retained == 0, "changed asset context takes the real invalidation path");
    require(contextual.stage()->GetPrimAtPath(SdfPath("/Look")).GetAttribute(TfToken("texture")).Get(&asset),
            "read new asset");
    require(QDir::fromNativeSeparators(QString::fromStdString(asset.GetResolvedPath()))
                == dir.filePath("new/lookup.png"),
            "destination context resolves new asset");
    for (int kind = 0; kind < 3; ++kind) {
        const QString dependency = dir.filePath(QString("nested%1.usda").arg(kind));
        {
            const auto library = UsdStage::CreateNew(dependency.toStdString());
            const auto prim = library->DefinePrim(SdfPath("/Look"));
            const SdfAssetPath search("lookup.png");
            if (kind == 0)
                prim.CreateAttribute(TfToken("files"), SdfValueTypeNames->AssetArray)
                    .Set(VtArray<SdfAssetPath> { search });
            else if (kind == 1)
                prim.CreateAttribute(TfToken("file"), SdfValueTypeNames->Asset).Set(search, UsdTimeCode(2));
            else
                prim.SetCustomData(
                    VtDictionary { { "nested", VtValue(VtDictionary { { "file", VtValue(search) } }) } });
            require(library->GetRootLayer()->Save(), "save nested contextual asset library");
            const auto source = UsdStage::CreateNew(dir.filePath(QString("old/nested%1.usda").arg(kind)).toStdString());
            source->GetRootLayer()->SetSubLayerPaths({ dependency.toStdString() });
            require(source->GetRootLayer()->Save(), "save nested contextual root");
        }
        Session nested;
        nested.setPreserveState(false);
        require(nested.loadFromFile(dir.filePath(QString("old/nested%1.usda").arg(kind))), "load nested assets");
        int preserved = 0;
        QObject::connect(&nested, &Session::stageRetargeting,
                         [&](UsdStageRefPtr, bool begin, bool) { preserved += begin; });
        require(nested.saveToFile(dir.filePath(QString("new/nested%1.usda").arg(kind))), "save nested asset context");
        require(preserved == 0, "arrays, time samples and dictionaries detect changed asset resolution");
    }
}

void
saveFailure()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary directory");
    Session session;
    session.setPreserveState(false);
    require(session.newStage(), "new stage");
    const QString target = dir.filePath("scene.usda");
    // An existing directory at the destination deterministically fails the
    // replacement even when the test runs with elevated filesystem rights.
    require(QDir().mkpath(target), "create occupied destination");
    writeFile(target + "/original", "keep me");
    QString error;
    QObject::connect(&session, &Session::notifyStatusChanged, &session,
                     [&](Session::Notify::Status status, const QString& message, const QString&) {
                         if (status == Session::Notify::Status::Error)
                             error = message;
                     });
    session.stage()->DefinePrim(SdfPath("/World/Unsaved"));
    require(session.stage()->GetRootLayer()->IsAnonymous(), "failed-save fixture starts anonymous");
    require(session.stage()->GetRootLayer()->IsDirty(), "failed-save fixture starts dirty");

    TfErrorMark mark;
    require(!session.saveToFile(target), "save must fail");
    QCoreApplication::processEvents();
    mark.Clear();

    require(session.stage()->GetRootLayer()->IsAnonymous(), "failed save does not retarget live root layer");
    require(session.stage()->GetRootLayer()->IsDirty(), "failed save keeps live root dirty");
    require(bool(session.stage()->GetPrimAtPath(SdfPath("/World/Unsaved"))), "failed save keeps live edits");
    QFile original(target + "/original");
    require(original.open(QIODevice::ReadOnly) && original.readAll() == "keep me", "original preserved");
    const QString prefix = "Recovery file: ";
    const qsizetype index = error.indexOf(prefix);
    require(index >= 0, "recovery location reported");
    require(bool(diskStage(error.mid(index + prefix.size()))->GetPrimAtPath(SdfPath("/World"))),
            "complete recovery layer retained");
}

void
sublayerSave()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary directory");
    const QString childPath = dir.filePath("child.usda");
    const auto child = UsdStage::CreateNew(childPath.toStdString());
    child->DefinePrim(SdfPath("/Child"));
    require(child->GetRootLayer()->Save(), "save child fixture");
    Session session;
    session.setPreserveState(false);
    require(session.newStage(), "new stage");
    session.stage()->GetRootLayer()->SetSubLayerPaths({ childPath.toStdString() });
    require(session.setEditLayer(child->GetRootLayer()), "select sublayer");
    session.stage()->DefinePrim(SdfPath("/Child/Edited"));
    require(session.saveToFile(dir.filePath("scene.usda")), "save root and child");
    require(!child->GetRootLayer()->IsDirty(), "saved sublayer is clean");
    require(bool(diskStage(childPath)->GetPrimAtPath(SdfPath("/Child/Edited"))), "sublayer persisted");

    session.stage()->DefinePrim(SdfPath("/Child/Unsaved"));
    child->GetRootLayer()->SetPermissionToSave(false);
    require(!session.saveToFile(dir.filePath("scene.usda")), "unsavable sublayer fails whole save");
    child->GetRootLayer()->SetPermissionToSave(true);
    require(!diskStage(childPath)->GetPrimAtPath(SdfPath("/Child/Unsaved")), "failed save did not claim persistence");
}

void
saveLayerAsSublayer()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary layer Save As directory");
    const QString sourcePath = dir.filePath("Geometry.usda");
    const auto source = UsdStage::CreateNew(sourcePath.toStdString());
    require(bool(source), "create source sublayer");
    source->DefinePrim(SdfPath("/Geometry"));
    require(source->GetRootLayer()->Save(), "save source sublayer");

    const QString rootPath = dir.filePath("scene.usda");
    const auto root = UsdStage::CreateNew(rootPath.toStdString());
    require(bool(root), "create root layer");
    root->GetRootLayer()->SetSubLayerPaths({ sourcePath.toStdString() });
    require(root->GetRootLayer()->Save(), "save root layer");

    Session session;
    session.setPreserveState(false);
    require(session.loadFromFile(rootPath), "load stage with source sublayer");
    const UsdStageRefPtr stage = session.stage();
    const SdfLayerHandle sourceLayer = SdfLayer::FindRelativeToLayer(stage->GetRootLayer(), sourcePath.toStdString());
    require(bool(sourceLayer), "resolve source sublayer in stage");
    require(session.setEditLayer(sourceLayer), "set source sublayer as edit target");
    stage->DefinePrim(SdfPath("/Geometry/Edited"));
    require(sourceLayer->IsDirty(), "source sublayer has unsaved edits");

    const QString destinationPath = dir.filePath("Geometry_Renamed.usda");
    QString saveError;
    QObject::connect(&session, &Session::notifyStatusChanged, &session,
                     [&](Session::Notify::Status status, const QString& message, const QString&) {
                         if (status == Session::Notify::Status::Error)
                             saveError = message;
                     });
    TfErrorMark errorMark;
    const bool saved = session.saveLayerAs(QString::fromStdString(sourceLayer->GetIdentifier()), destinationPath);
    QCoreApplication::processEvents();
    if (!saved && !saveError.isEmpty())
        throw std::runtime_error(saveError.toStdString());
    require(saved, "save and retarget sublayer");
    require(errorMark.IsClean(), "Save Layer As does not produce a USD identifier collision");

    const SdfLayerHandle savedLayer = SdfLayer::FindRelativeToLayer(stage->GetRootLayer(),
                                                                    destinationPath.toStdString());
    require(bool(savedLayer), "root layer resolves the saved destination sublayer");
    require(savedLayer == stage->GetEditTarget().GetLayer(), "active edit target follows the saved sublayer");
    require(stage->GetRootLayer()->IsDirty(), "root layer is dirty after its sublayer path changes");
    require(bool(diskStage(destinationPath)->GetPrimAtPath(SdfPath("/Geometry/Edited"))),
            "Save Layer As persists the source sublayer edits at the new path");
    require(!bool(diskStage(sourcePath)->GetPrimAtPath(SdfPath("/Geometry/Edited"))),
            "Save Layer As leaves the original sublayer file unchanged");
}

void
saveAs()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary directory");
    require(QDir().mkpath(dir.filePath("old")) && QDir().mkpath(dir.filePath("new")), "fixture directories");
    const QString assetPath = dir.filePath("old/asset.usda");
    const auto asset = UsdStage::CreateNew(assetPath.toStdString());
    asset->DefinePrim(SdfPath("/Asset"));
    asset->DefinePrim(SdfPath("/Asset/Geometry"));
    asset->SetDefaultPrim(asset->GetPrimAtPath(SdfPath("/Asset")));
    require(asset->GetRootLayer()->Save(), "save asset fixture");
    const QString oldPath = dir.filePath("old/scene.usda");
    {
        const auto stage = UsdStage::CreateNew(oldPath.toStdString());
        stage->GetRootLayer()->SetSubLayerPaths({ "asset.usda" });
        const auto prim = stage->DefinePrim(SdfPath("/Referenced"));
        require(prim.GetReferences().AddReference("asset.usda"), "author reference");
        require(prim.CreateAttribute(TfToken("texture"), SdfValueTypeNames->Asset)
                    .Set(SdfAssetPath("textures/tile.<UDIM>.exr")),
                "author unresolved texture pattern");
        require(stage->GetRootLayer()->Save(), "save source fixture");
    }
    Session session;
    session.setPreserveState(false);
    require(session.loadFromFile(oldPath), "load source");
    const QString newPath = dir.filePath("new/scene.usda");
    require(session.saveToFile(newPath), "save in another directory");
    require(bool(session.stage()->GetPrimAtPath(SdfPath("/Referenced/Geometry"))), "live reference survives Save As");
    const auto reopened = diskStage(newPath);
    require(bool(reopened->GetPrimAtPath(SdfPath("/Referenced/Geometry"))), "saved reference survives Save As");
    require(bool(reopened->GetPrimAtPath(SdfPath("/Asset/Geometry"))), "sublayer survives Save As");
    SdfAssetPath texture;
    require(reopened->GetPrimAtPath(SdfPath("/Referenced")).GetAttribute(TfToken("texture")).Get(&texture),
            "texture authored");
    require(QString::fromStdString(texture.GetAssetPath()) == dir.filePath("old/textures/tile.<UDIM>.exr"),
            "unresolved texture keeps original anchor");
}

void
saveAsPayloadAnchor()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary directory");
    require(QDir().mkpath(dir.filePath("old")) && QDir().mkpath(dir.filePath("new")), "fixture directories");

    const QString assetPath = dir.filePath("old/payload.usda");
    const auto asset = UsdStage::CreateNew(assetPath.toStdString());
    asset->DefinePrim(SdfPath("/Asset"));
    asset->DefinePrim(SdfPath("/Asset/Geometry"));
    asset->SetDefaultPrim(asset->GetPrimAtPath(SdfPath("/Asset")));
    require(asset->GetRootLayer()->Save(), "save payload fixture");

    const QString oldPath = dir.filePath("old/scene.usda");
    {
        const auto stage = UsdStage::CreateNew(oldPath.toStdString());
        const auto prim = stage->DefinePrim(SdfPath("/Payloaded"));
        require(prim.GetPayloads().AddPayload("payload.usda"), "author relative payload");
        require(stage->GetRootLayer()->Save(), "save payload source fixture");
    }

    Session session;
    session.setPreserveState(false);
    require(session.loadFromFile(oldPath), "load payload source");
    require(bool(session.stage()->GetPrimAtPath(SdfPath("/Payloaded/Geometry"))), "source payload resolves");

    const QString newPath = dir.filePath("new/scene.usda");
    require(session.saveToFile(newPath), "save payload scene in another directory");
    require(bool(session.stage()->GetPrimAtPath(SdfPath("/Payloaded/Geometry"))), "live payload survives Save As");
    require(bool(diskStage(newPath)->GetPrimAtPath(SdfPath("/Payloaded/Geometry"))), "saved payload survives Save As");
}

void
corruptState()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary directory");
    const QString path = dir.filePath("scene.usda");
    {
        const auto stage = UsdStage::CreateNew(path.toStdString());
        stage->DefinePrim(SdfPath("/Keep"));
        require(stage->GetRootLayer()->Save(), "save fixture");
    }
    writeFile(path + ".session", "{ broken JSON");
    Session session;
    require(session.loadFromFile(path), "corrupt optional state must not reject stage");
    require(bool(session.stage()->GetPrimAtPath(SdfPath("/Keep"))), "valid stage retained");
}

void
payloadState(bool legacy)
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary directory");
    const QString assetPath = dir.filePath("payload.usda");
    const auto asset = UsdStage::CreateNew(assetPath.toStdString());
    asset->DefinePrim(SdfPath("/Asset"));
    asset->DefinePrim(SdfPath("/Asset/Geometry"));
    asset->SetDefaultPrim(asset->GetPrimAtPath(SdfPath("/Asset")));
    require(asset->GetRootLayer()->Save(), "save payload fixture");
    const QString path = dir.filePath("scene.usda");
    Session session;
    require(session.newStage(), "new stage");
    for (const char* name : { "/World/Loaded", "/World/Unloaded" })
        require(session.stage()->DefinePrim(SdfPath(name)).GetPayloads().AddPayload(assetPath.toStdString()),
                "author payload");
    session.stage()->Unload(SdfPath("/World/Unloaded"));
    const auto expected = session.stage()->GetLoadRules();
    require(session.saveToFile(path), "save payload state");
    if (legacy) {
        QJsonObject object;
        object["version"] = 3;
        object["loadedPayloads"] = QJsonArray { QString("/World/Loaded") };
        writeFile(path + ".session", QJsonDocument(object).toJson());
    }
    require(session.loadFromFile(path, Session::All), "reopen with load-all policy");
    require(session.stage()->GetPrimAtPath(SdfPath("/World/Loaded")).IsLoaded(), "loaded payload restored");
    require(!session.stage()->GetPrimAtPath(SdfPath("/World/Unloaded")).IsLoaded(), "unloaded payload restored");
    if (!legacy)
        require(session.stage()->GetLoadRules() == expected, "exact load rules restored");
    if (legacy) {
        QJsonObject object;
        object["loadedPayloads"] = QJsonArray();
        writeFile(path + ".session", QJsonDocument(object).toJson());
        require(session.loadState(path + ".session"), "read empty legacy list");
        require(!session.stage()->GetPrimAtPath(SdfPath("/World/Loaded")).IsLoaded(), "empty list unloads everything");
    }
}

void
reparentDependencies()
{
    const auto stage = UsdStage::CreateInMemory();
    stage->DefinePrim(SdfPath("/A"));
    stage->DefinePrim(SdfPath("/B"));
    const auto material = stage->DefinePrim(SdfPath("/A/Material"));
    material.CreateAttribute(TfToken("outputs:surface"), SdfValueTypeNames->Token);
    const auto mesh = stage->DefinePrim(SdfPath("/Mesh"));
    require(mesh.CreateRelationship(TfToken("material:binding")).SetTargets({ SdfPath("/A/Material") }),
            "binding fixture");
    require(mesh.CreateAttribute(TfToken("input"), SdfValueTypeNames->Token)
                .SetConnections({ SdfPath("/A/Material.outputs:surface") }),
            "connection fixture");
    stageviz::edit::NamespaceEditor editor(stage, stage->GetEditTarget());
    QString error;
    require(editor.reparentPrim(SdfPath("/A/Material"), SdfPath("/B/Material"), error), "move material");
    SdfPathVector paths;
    require(mesh.GetRelationship(TfToken("material:binding")).GetTargets(&paths)
                && paths == SdfPathVector { SdfPath("/B/Material") },
            "binding updated");
    require(mesh.GetAttribute(TfToken("input")).GetConnections(&paths)
                && paths == SdfPathVector { SdfPath("/B/Material.outputs:surface") },
            "connection updated");
    require(editor.reparentPrim(SdfPath("/B/Material"), SdfPath("/A/Material"), error), "reverse move");
    require(mesh.GetRelationship(TfToken("material:binding")).GetTargets(&paths)
                && paths == SdfPathVector { SdfPath("/A/Material") },
            "binding restored by undo path");
}

void
renameMaterialLayerParent()
{
    Session current;
    require(current.newStage(), "new layered material rename fixture");
    const auto stage = current.stage();
    const auto root = stage->GetRootLayer();
    stage->DefinePrim(SdfPath("/Materials"), TfToken("Scope"));
    const auto shape = UsdGeomCube::Define(stage, SdfPath("/World/Shape"));
    const auto first = SdfLayer::CreateAnonymous("material_layer1.usda");
    const auto second = SdfLayer::CreateAnonymous("material_layer2.usda");
    root->SetSubLayerPaths({ first->GetIdentifier(), second->GetIdentifier() });
    require(current.setEditLayer(first), "activate material definition layer");
    const auto material = UsdShadeMaterial::Define(stage, SdfPath("/Materials/Material2"));
    stage->GetPrimAtPath(SdfPath("/Materials")).SetChildrenReorder({ TfToken("Material2") });
    require(stageviz::stage::primLayerInfo(material.GetPrim()).definingLayer == first,
            "material definition belongs to the active sublayer");
    require(stageviz::stage::primLayerInfo(stage->GetPrimAtPath(SdfPath("/Materials"))).strongestLayer == root,
            "parent scope has a stronger root-layer definition");
    stage->SetEditTarget(UsdEditTarget(root));
    UsdShadeMaterialBindingAPI::Apply(shape.GetPrim()).Bind(material);
    stage->SetEditTarget(UsdEditTarget(first));
    const auto contents = [](const SdfLayerHandle& layer) {
        std::string value;
        layer->ExportToString(&value);
        return value;
    };
    const auto rootBefore = contents(root), firstBefore = contents(first), secondBefore = contents(second);
    auto rename = stageviz::renamePath(material.GetPath(), "Renamed");
    executeCommand(rename, current);
    require(stage->GetPrimAtPath(SdfPath("/Materials/Renamed"))
                && !stage->GetPrimAtPath(SdfPath("/Materials/Material2")),
            "renaming an owned child does not require owning its parent's strongest opinion");
    require(UsdShadeMaterialBindingAPI(shape.GetPrim()).ComputeBoundMaterial().GetPath()
                == SdfPath("/Materials/Renamed"),
            "namespace rename updates material bindings");
    undoCommand(rename, current);
    require(contents(root) == rootBefore && contents(first) == firstBefore && contents(second) == secondBefore,
            "layered material rename undo restores all affected layers exactly");
    require(current.setEditLayer(second), "activate unrelated material layer");
    auto wrongLayer = stageviz::renamePath(SdfPath("/Materials/Material2"), "Wrong");
    executeCommand(wrongLayer, current);
    require(!stage->GetPrimAtPath(SdfPath("/Materials/Wrong")) && contents(second) == secondBefore,
            "rename still rejects a material absent from the active layer");
    stage->SetEditTarget(UsdEditTarget(root));
    stage->OverridePrim(SdfPath("/Materials/Material2")).SetDisplayName("Look override");
    const auto provenance = stageviz::stage::primLayerInfo(stage->GetPrimAtPath(SdfPath("/Materials/Material2")));
    require(provenance.definingLayer == first && provenance.strongestLayer == root,
            "defining layer and stronger override layer remain distinct");
    require(current.setEditLayer(first), "restore material definition edit layer");
    auto strongerOverride = stageviz::renamePath(SdfPath("/Materials/Material2"), "Blocked");
    executeCommand(strongerOverride, current);
    require(!stage->GetPrimAtPath(SdfPath("/Materials/Blocked")),
            "the material itself must still pass strongest-opinion validation");
}

void
explicitOverridePathsApi()
{
    Session current;
    require(current.newStage(), "new explicit override fixture");
    const auto stage = current.stage();
    const auto root = stage->GetRootLayer();
    const auto base = SdfLayer::CreateAnonymous("override_source.usda");
    root->SetSubLayerPaths({ base->GetIdentifier() });
    stage->SetEditTarget(UsdEditTarget(base));
    UsdGeomCube::Define(stage, SdfPath("/World/Group/Child"));
    stage->SetEditTarget(UsdEditTarget(root));
    const auto text = [](const SdfLayerHandle& layer) {
        std::string result;
        layer->ExportToString(&result);
        return result;
    };
    const auto before = text(root), baseBefore = text(base);
    auto command = stageviz::overridePaths({ SdfPath("/World/Group/Child") });
    executeCommand(command, current);
    require(root->GetPrimAtPath(SdfPath("/World/Group/Child"))
                && root->GetPrimAtPath(SdfPath("/World/Group/Child"))->GetSpecifier() == SdfSpecifierOver,
            "explicit override authors an over despite an existing composed definition");
    require(stage->GetPrimAtPath(SdfPath("/World/Group/Child")).IsA<UsdGeomCube>(), "override preserves composed type");
    stage->SetEditTarget(UsdEditTarget(base));
    undoCommand(command, current);
    require(text(root) == before && text(base) == baseBefore, "override undo restores its original layer exactly");
    executeCommand(command, current);
    require(root->GetPrimAtPath(SdfPath("/World/Group/Child")), "override redo retains its original edit target");
    undoCommand(command, current);
    require(text(root) == before, "override redo undo prunes only newly created containers");
    stage->SetEditTarget(UsdEditTarget(root));
    auto invalid = stageviz::overridePaths({ SdfPath("/World/Group/Child"), SdfPath::AbsoluteRootPath() });
    executeCommand(invalid, current);
    require(text(root) == before, "invalid override batch authors nothing");
}

void
convertToMeshApi()
{
    Session current;
    require(current.newStage(), "new mesh conversion fixture");
    const auto stage = current.stage();
    const auto root = stage->GetRootLayer();
    const auto base = SdfLayer::CreateAnonymous("mesh_conversion_source.usda");
    root->SetSubLayerPaths({ base->GetIdentifier() });
    stage->SetEditTarget(UsdEditTarget(base));
    QList<SdfPath> paths;
    for (const auto* type : { "Cube", "Sphere", "Cone", "Cylinder", "Capsule", "Plane" }) {
        const SdfPath path(std::string("/Shapes/") + type);
        const auto prim = stage->DefinePrim(path, TfToken(type));
        UsdGeomXformable(prim).AddTranslateOp().Set(GfVec3d(3, 4, 5));
        prim.CreateRelationship(TfToken("material:binding")).SetTargets({ SdfPath("/Looks/Paint") });
        stage->DefinePrim(path.AppendChild(TfToken("Child")), TfToken("Xform"));
        paths.append(path);
    }
    const auto sphere = UsdGeomSphere(stage->GetPrimAtPath(SdfPath("/Shapes/Sphere")));
    sphere.GetRadiusAttr().Set(2.0, UsdTimeCode(1));
    sphere.GetRadiusAttr().Set(4.0, UsdTimeCode(2));
    const auto cylinder = stage->GetPrimAtPath(SdfPath("/Shapes/Cylinder"));
    cylinder.GetAttribute(TfToken("axis")).Set(TfToken("X"));
    cylinder.GetAttribute(TfToken("height")).Set(6.0);
    cylinder.GetAttribute(TfToken("radius")).Set(1.0);
    stage->SetEditTarget(UsdEditTarget(root));
    // Existing local geometry opinions must survive undo, including metadata
    // and samples that the converted mesh replaces.
    const auto localPoints = stage->GetPrimAtPath(SdfPath("/Shapes/Sphere"))
                                 .CreateAttribute(TfToken("points"), SdfValueTypeNames->Point3fArray, false);
    localPoints.Set(VtVec3fArray { GfVec3f(9, 8, 7) }, UsdTimeCode(4));
    localPoints.SetDocumentation("Preserved local property metadata");
    const auto text = [](const SdfLayerHandle& layer) {
        std::string result;
        layer->ExportToString(&result);
        return result;
    };
    const auto before = text(root), baseBefore = text(base);
    require(stageviz::canConvertToMesh(stage, paths), "supported shape batch is convertible");
    require(!stageviz::canConvertToMesh(stage, { SdfPath("/Shapes") }), "Xform is not convertible");
    auto command = stageviz::convertToMesh(paths, 16);
    executeCommand(command, current);
    for (const auto& path : paths) {
        const auto prim = stage->GetPrimAtPath(path);
        const UsdGeomMesh mesh(prim);
        require(bool(mesh), "conversion produces Mesh at original path");
        VtVec3fArray points, normals;
        VtIntArray counts, indices;
        require(mesh.GetPointsAttr().Get(&points) && !points.empty(), "mesh has points");
        require(mesh.GetNormalsAttr().Get(&normals) && !normals.empty(), "mesh has normals");
        require(mesh.GetFaceVertexCountsAttr().Get(&counts) && !counts.empty(), "mesh has faces");
        require(mesh.GetFaceVertexIndicesAttr().Get(&indices), "mesh has vertex indices");
        size_t vertices = 0;
        for (int count : counts) {
            require(count >= 3, "faces have at least three vertices");
            vertices += count;
        }
        require(vertices == indices.size(), "topology sizes match");
        for (int index : indices)
            require(index >= 0 && static_cast<size_t>(index) < points.size(), "topology indexes valid points");
        TfToken scheme;
        require(mesh.GetSubdivisionSchemeAttr().Get(&scheme) && scheme == UsdGeomTokens->none,
                "converted polygon mesh does not subdivide");
        require(bool(stage->GetPrimAtPath(path.AppendChild(TfToken("Child")))), "children survive conversion");
        SdfPathVector targets;
        require(prim.GetRelationship(TfToken("material:binding")).GetTargets(&targets)
                    && targets == SdfPathVector { SdfPath("/Looks/Paint") },
                "material relationship survives conversion");
        bool reset;
        GfMatrix4d transform;
        require(UsdGeomXformable(prim).GetLocalTransformation(&transform, &reset)
                    && transform.ExtractTranslation() == GfVec3d(3, 4, 5),
                "local transforms survive conversion");
    }
    const UsdGeomMesh converted(stage->GetPrimAtPath(SdfPath("/Shapes/Sphere")));
    VtVec3fArray first, second;
    require(converted.GetPointsAttr().Get(&first, UsdTimeCode(1))
                && converted.GetPointsAttr().Get(&second, UsdTimeCode(2)) && first.size() == second.size(),
            "dimension samples bake to mesh samples");
    for (size_t i = 0; i < first.size(); ++i)
        require(GfIsClose(second[i], first[i] * 2, 1e-5), "animated radius preserves sampled geometry");
    VtVec3fArray extent;
    require(UsdGeomMesh(cylinder).GetExtentAttr().Get(&extent) && extent.size() == 2
                && GfIsClose(extent[0], GfVec3f(-3, -1, -1), 1e-5) && GfIsClose(extent[1], GfVec3f(3, 1, 1), 1e-5),
            "axis-based conversion preserves dimensions and orientation");
    require(text(base) == baseBefore, "conversion never changes source layer");
    const auto after = text(root);
    stage->SetEditTarget(UsdEditTarget(base));
    undoCommand(command, current);
    require(text(root) == before && text(base) == baseBefore, "undo restores exact original edit layer");
    executeCommand(command, current);
    require(text(root) == after && text(base) == baseBefore, "redo uses captured target despite target change");
    undoCommand(command, current);
    stage->SetEditTarget(UsdEditTarget(root));
    auto invalid = stageviz::convertToMesh({ paths.first(), SdfPath("/Shapes") });
    executeCommand(invalid, current);
    require(text(root) == before, "unsupported mixed batch authors nothing");
    const int expectedFaces[] = { 100, 380, 1520, 6080 };
    const auto defaultLevel = current.viewState()->complexityLevel();
    for (int level = 0; level < 4; ++level) {
        current.viewState()->setComplexityLevel(static_cast<stageviz::ViewState::ComplexityLevel>(level));
        auto viewportCommand = stageviz::convertToMesh({ sphere.GetPath() });
        executeCommand(viewportCommand, current);
        const UsdGeomMesh mesh(stage->GetPrimAtPath(sphere.GetPath()));
        VtIntArray counts;
        VtVec3fArray points, normals;
        require(mesh.GetFaceVertexCountsAttr().Get(&counts) && counts.size() == expectedFaces[level],
                "default conversion bakes the Hydra sphere cage at the viewport subdivision level");
        require(mesh.GetPointsAttr().Get(&points, UsdTimeCode(1)) && mesh.GetNormalsAttr().Get(&normals, UsdTimeCode(1))
                    && normals.size() == points.size(),
                "viewport bake retains sampled points and smooth vertex normals");
        for (const auto& normal : normals)
            require(std::abs(normal.GetLength() - 1.0f) < 1e-5f, "baked smooth normals are normalized");
        const auto baked = text(root);
        undoCommand(viewportCommand, current);
        require(text(root) == before, "viewport bake undo restores exact authored opinions");
        current.viewState()->setComplexityLevel(stageviz::ViewState::Low);
        executeCommand(viewportCommand, current);
        require(text(root) == baked, "viewport bake redo retains captured subdivision level");
        undoCommand(viewportCommand, current);
    }
    current.viewState()->setComplexityLevel(defaultLevel);
    root->SetPermissionToEdit(false);
    require(!stageviz::canConvertToMesh(stage, paths), "locked layer disables conversion");
    executeCommand(invalid, current);
    require(text(root) == before, "locked layer remains unchanged");
    root->SetPermissionToEdit(true);
}

void
replaceMaterialNetworkApi()
{
    for (const auto type : { stageviz::MaterialType::PreviewSurface, stageviz::MaterialType::StandardSurface,
                             stageviz::MaterialType::OpenPBRSurface }) {
        Session current;
        require(current.newStage(), "new material replacement fixture");
        const auto stage = current.stage();
        const auto root = stage->GetRootLayer();
        const auto base = SdfLayer::CreateAnonymous("replace_source.usda");
        root->SetSubLayerPaths({ base->GetIdentifier() });
        stage->SetEditTarget(UsdEditTarget(base));
        const SdfPath path("/Looks/Paint");
        const auto material = UsdShadeMaterial::Define(stage, path);
        auto preview = UsdShadeShader::Define(stage, path.AppendChild(TfToken("PreviewSurface")));
        preview.CreateIdAttr(VtValue(TfToken("UsdPreviewSurface")));
        material.CreateSurfaceOutput().ConnectToSource(
            preview.CreateOutput(TfToken("surface"), SdfValueTypeNames->Token));
        auto standard = UsdShadeShader::Define(stage, path.AppendChild(TfToken("StandardSurface")));
        standard.CreateIdAttr(VtValue(TfToken("ND_standard_surface_surfaceshader")));
        material.CreateSurfaceOutput(TfToken("mtlx"))
            .ConnectToSource(standard.CreateOutput(TfToken("out"), SdfValueTypeNames->Token));
        const auto shape = UsdGeomCube::Define(stage, SdfPath("/World/Shape"));
        UsdShadeMaterialBindingAPI::Apply(shape.GetPrim()).Bind(material);
        stage->SetEditTarget(UsdEditTarget(root));
        material.GetPrim().SetDisplayName("Preserved paint");
        UsdShadeShader::Define(stage, path.AppendChild(TfToken("LocalUnused")));
        const auto text = [](const SdfLayerHandle& layer) {
            std::string result;
            layer->ExportToString(&result);
            return result;
        };
        const auto before = text(root), baseBefore = text(base);
        require(stageviz::canReplaceMaterialNetwork(stage, { path }), "root can replace mixed-context material");
        auto replace = stageviz::replaceMaterialNetwork({ path }, type);
        executeCommand(replace, current);
        int connected = 0;
        SdfPath newShader;
        for (const auto& output : material.GetOutputs()) {
            SdfPathVector connections;
            output.GetAttr().GetConnections(&connections);
            if (!connections.empty()) {
                ++connected;
                newShader = connections.front().GetPrimPath();
                require(output.GetAttr().GetName()
                            == (type == stageviz::MaterialType::PreviewSurface ? TfToken("outputs:surface")
                                                                               : TfToken("outputs:mtlx:surface")),
                        "only the replacement render context remains connected");
            }
        }
        require(connected == 1 && root->GetPrimAtPath(newShader), "replacement authors a fresh local shader");
        require(newShader != preview.GetPath() && newShader != standard.GetPath(),
                "replacement does not merge weaker shader inputs");
        TfToken id;
        UsdShadeShader(stage->GetPrimAtPath(newShader)).GetIdAttr().Get(&id);
        require(id
                    == (type == stageviz::MaterialType::PreviewSurface ? TfToken("UsdPreviewSurface")
                        : type == stageviz::MaterialType::StandardSurface
                            ? TfToken("ND_standard_surface_surfaceshader")
                            : TfToken("ND_open_pbr_surface_surfaceshader")),
                "replacement shader has the requested definition");
        require(UsdShadeMaterialBindingAPI(shape.GetPrim()).ComputeBoundMaterial().GetPath() == path,
                "geometry bindings remain attached to the same material");
        require(text(base) == baseBefore, "weaker material network is unchanged");
        stage->SetEditTarget(UsdEditTarget(base));
        require(!stageviz::canReplaceMaterialNetwork(stage, { path }),
                "weaker layer cannot replace stronger terminals");
        undoCommand(replace, current);
        require(text(root) == before && text(base) == baseBefore,
                "replacement undo restores exact local subtree and metadata");
        executeCommand(replace, current);
        require(text(base) == baseBefore && text(root) != before, "replacement redo uses the original edit target");
        undoCommand(replace, current);
        require(text(root) == before, "replacement redo undo is exact");
    }
}

void
layerAuthoringVariantsApi()
{
    Session current;
    require(current.newStage(), "new variant layer-authoring fixture");
    const auto stage = current.stage();
    const auto root = stage->GetRootLayer();
    const auto base = SdfLayer::CreateAnonymous("variant_material_source.usda");
    root->SetSubLayerPaths({ base->GetIdentifier() });
    stage->SetEditTarget(UsdEditTarget(base));
    const auto asset = UsdGeomXform::Define(stage, SdfPath("/Asset")).GetPrim();
    auto material = UsdShadeMaterial::Define(stage, SdfPath("/Asset/Paint"));
    auto shader = UsdShadeShader::Define(stage, SdfPath("/Asset/Paint/Surface"));
    shader.CreateIdAttr(VtValue(TfToken("UsdPreviewSurface")));
    material.CreateSurfaceOutput().ConnectToSource(shader.CreateOutput(TfToken("surface"), SdfValueTypeNames->Token));
    stage->SetEditTarget(UsdEditTarget(root));
    auto variants = asset.GetVariantSets().AddVariantSet("look");
    require(variants.AddVariant("replacement") && variants.SetVariantSelection("replacement"), "create look variant");
    const auto target = variants.GetVariantEditTarget();
    stage->SetEditTarget(target);
    require(!stageviz::canReplaceMaterialNetwork(stage, { material.GetPath() }),
            "variant replacement rejects stronger direct opinions even from a weaker sublayer");
    stage->SetEditTarget(UsdEditTarget(root));
    root->SetSubLayerPaths({});
    auto referencedAsset = UsdGeomXform::Define(stage, SdfPath("/Asset")).GetPrim();
    referencedAsset.GetReferences().AddReference(base->GetIdentifier(), SdfPath("/Asset"));
    material = UsdShadeMaterial(stage->GetPrimAtPath(SdfPath("/Asset/Paint")));
    stage->SetEditTarget(target);
    require(stageviz::canReplaceMaterialNetwork(stage, { SdfPath("/Asset/Paint") }),
            "variant replacement can override referenced material outputs");
    const auto text = [](const SdfLayerHandle& layer) {
        std::string result;
        layer->ExportToString(&result);
        return result;
    };
    const auto before = text(root), baseBefore = text(base);
    auto over = stageviz::overridePaths({ material.GetPath() });
    executeCommand(over, current);
    require(root->GetPrimAtPath(target.MapToSpecPath(material.GetPath())), "override uses the variant mapping");
    undoCommand(over, current);
    require(text(root) == before, "variant override undo restores its container exactly");
    auto replace = stageviz::replaceMaterialNetwork({ material.GetPath() }, stageviz::MaterialType::StandardSurface);
    executeCommand(replace, current);
    SdfPathVector connections;
    material.GetSurfaceOutput(TfToken("mtlx")).GetAttr().GetConnections(&connections);
    require(connections.size() == 1, "variant replacement connects the MaterialX terminal");
    material.GetSurfaceOutput().GetAttr().GetConnections(&connections);
    require(connections.empty(), "variant replacement blocks the weaker universal terminal");
    const auto replaced = text(root);
    require(replaced != before, "variant replacement authors local opinions");
    stage->SetEditTarget(UsdEditTarget(root));
    undoCommand(replace, current);
    require(text(root) == before && text(base) == baseBefore, "variant replacement undo preserves exact layers");
    executeCommand(replace, current);
    require(text(root) == replaced, "variant replacement redo retains its original target mapping");
    undoCommand(replace, current);
    root->SetPermissionToEdit(false);
    require(!stageviz::canReplaceMaterialNetwork(stage, { material.GetPath() }), "locked layer rejects replacement");
    root->SetPermissionToEdit(true);
    auto instance = UsdShadeMaterial::Define(stage, SdfPath("/MaterialInstance")).GetPrim();
    instance.GetReferences().AddInternalReference(material.GetPath());
    instance.SetInstanceable(true);
    require(instance.IsInstance() && !stageviz::canReplaceMaterialNetwork(stage, { instance.GetPath() }),
            "instance-root materials require make editable before adding shader children");
    auto assetInstance = UsdGeomXform::Define(stage, SdfPath("/AssetInstance")).GetPrim();
    assetInstance.GetReferences().AddInternalReference(SdfPath("/Asset"));
    assetInstance.SetInstanceable(true);
    const SdfPath proxy("/AssetInstance/Paint");
    require(stage->GetPrimAtPath(proxy).IsInstanceProxy() && !stageviz::canReplaceMaterialNetwork(stage, { proxy }),
            "proxy materials are read-only replacement targets");
}

void
clearInertMaterialOpinions()
{
    Session current;
    require(current.newStage(), "new inert material opinion fixture");
    const auto stage = current.stage();
    const auto root = stage->GetRootLayer();
    const auto base = SdfLayer::CreateAnonymous("material_definitions.usda");
    root->SetSubLayerPaths({ base->GetIdentifier() });
    stage->SetEditTarget(UsdEditTarget(base));
    stage->DefinePrim(SdfPath("/Materials"), TfToken("Scope"));
    UsdShadeMaterial::Define(stage, SdfPath("/Materials/Material1"));
    stage->SetEditTarget(UsdEditTarget(root));
    SdfCreatePrimInLayer(root, SdfPath("/Materials/Material1"));
    stage->DefinePrim(SdfPath("/After"), TfToken("Scope"));
    const auto text = [](const SdfLayerHandle& layer) {
        std::string result;
        layer->ExportToString(&result);
        return result;
    };
    const auto before = text(root), baseBefore = text(base);
    require(stageviz::clearOpinionGroups(stage, { SdfPath("/Materials") }).contains(stageviz::OpinionGroup::Other),
            "inert overrides offer Clear All and Other");
    auto clear = stageviz::clearOpinions({ SdfPath("/Materials") });
    executeCommand(clear, current);
    require(!root->GetPrimAtPath(SdfPath("/Materials")), "clear removes nested empty override containers");
    require(stage->GetPrimAtPath(SdfPath("/Materials/Material1")).IsDefined(), "weaker material remains defined");
    undoCommand(clear, current);
    require(text(root) == before && text(base) == baseBefore, "undo exactly restores nested empty overrides");
    executeCommand(clear, current);
    require(!root->GetPrimAtPath(SdfPath("/Materials")), "redo removes empty containers");
    undoCommand(clear, current);
    stage->GetPrimAtPath(SdfPath("/Materials/Material1")).SetDisplayName("Keep metadata");
    const auto metadataBefore = text(root);
    auto metadata = stageviz::clearOpinions({ SdfPath("/Materials") });
    executeCommand(metadata, current);
    require(text(root) == metadataBefore, "clear preserves metadata on overrides and their ancestors");
    require(text(base) == baseBefore, "clear never edits material definitions in other layers");
}

void
materialContainerLayers()
{
    for (const auto type : { stageviz::MaterialType::PreviewSurface, stageviz::MaterialType::StandardSurface,
                             stageviz::MaterialType::OpenPBRSurface, stageviz::MaterialType::GltfPbr }) {
        for (int mode = 0; mode < 3; ++mode) {
            Session current;
            require(current.newStage(), "new layered material fixture");
            const auto stage = current.stage();
            const auto root = stage->GetRootLayer();
            const auto first = SdfLayer::CreateAnonymous("material_owner.usda");
            const auto second = SdfLayer::CreateAnonymous("material_container.usda");
            root->SetSubLayerPaths({ first->GetIdentifier(), second->GetIdentifier() });
            stage->SetEditTarget(UsdEditTarget(second));
            stage->DefinePrim(SdfPath("/Materials"), TfToken("Scope"));
            UsdShadeMaterial::Define(stage, SdfPath("/Materials/Original"));
            require(current.setEditLayer(first), "activate new material layer");
            if (mode != 0) {
                const auto parent = stage->OverridePrim(SdfPath("/Materials"));
                parent.SetChildrenReorder({ TfToken("Original") });
                parent.SetCustomDataByKey(TfToken("containerNote"), VtValue(std::string("preserve")));
                if (mode == 2)
                    first->GetPrimAtPath(SdfPath("/Materials"))->SetSpecifier(SdfSpecifierDef);
            }
            const auto contents = [](const SdfLayerHandle& layer) {
                std::string value;
                layer->ExportToString(&value);
                return value;
            };
            const auto before = contents(first), otherBefore = contents(second);
            auto command = stageviz::newMaterial(type);
            executeCommand(command, current);
            require(first->GetPrimAtPath(SdfPath("/Materials"))->GetSpecifier() == SdfSpecifierDef,
                    "new material defines its local container");
            SdfPath created;
            for (const auto& child : stage->GetPrimAtPath(SdfPath("/Materials")).GetChildren()) {
                if (child.GetName() != TfToken("Original"))
                    created = child.GetPath();
            }
            require(!created.IsEmpty(), "new material was created");
            stage->MuteLayer(second->GetIdentifier());
            const auto material = stage->GetPrimAtPath(created);
            require(material && material.IsDefined() && material.IsA<UsdShadeMaterial>(),
                    "new material survives muting the original container layer");
            const bool preview = type == stageviz::MaterialType::PreviewSurface;
            const auto surface = UsdShadeMaterial(material).GetSurfaceOutput(preview ? TfToken() : TfToken("mtlx"));
            SdfPathVector connections;
            require(surface.GetAttr().GetConnections(&connections) && connections.size() == 1,
                    "new material has a connected surface shader");
            const auto shader = stageviz::MaterialUtils::nodeInfo(stage, connections.front().GetPrimPath());
            const TfToken colorName(preview ? "diffuseColor" : "base_color");
            const float stockColor = preview ? 0.18f : (type == stageviz::MaterialType::GltfPbr ? 1.0f : 0.8f);
            const auto color = std::find_if(shader.inputs.cbegin(), shader.inputs.cend(),
                                            [&](const auto& input) { return input.inputName == colorName; });
            require(color != shader.inputs.cend() && color->value == VtValue(GfVec3f(stockColor)),
                    "new material uses the shader's stock base color");
            for (const auto& input : shader.inputs) {
                if (input.hasAuthoredValue)
                    require(input.hasDefaultValue && input.value == input.defaultValue,
                            "authored starter input matches its shader definition");
            }
            require(!stage->GetPrimAtPath(SdfPath("/Materials/Original")), "original material is muted");
            stage->UnmuteLayer(second->GetIdentifier());
            undoCommand(command, current);
            require(contents(first) == before && contents(second) == otherBefore,
                    "undo restores exact container specifier, metadata and original layer contents");
            executeCommand(command, current);
            stage->MuteLayer(second->GetIdentifier());
            require(stage->GetPrimAtPath(created).IsDefined(), "redo retains independent material definition");
            stage->UnmuteLayer(second->GetIdentifier());
            undoCommand(command, current);
            require(contents(first) == before, "redo undo restores exact contents");
        }
    }
}

void
renameDependencies()
{
    const auto stage = UsdStage::CreateInMemory();
    stage->DefinePrim(SdfPath("/A"));
    const auto material = stage->DefinePrim(SdfPath("/A/Material"));
    material.CreateAttribute(TfToken("outputs:surface"), SdfValueTypeNames->Token);
    const auto mesh = stage->DefinePrim(SdfPath("/Mesh"));
    require(mesh.CreateRelationship(TfToken("material:binding")).SetTargets({ SdfPath("/A/Material") }),
            "binding fixture");
    require(mesh.CreateAttribute(TfToken("input"), SdfValueTypeNames->Token)
                .SetConnections({ SdfPath("/A/Material.outputs:surface") }),
            "connection fixture");

    stageviz::edit::NamespaceEditor editor(stage, stage->GetEditTarget());
    QString error;
    require(editor.renamePrim(SdfPath("/A/Material"), SdfPath("/A/Renamed"), error), "rename material");

    SdfPathVector paths;
    require(mesh.GetRelationship(TfToken("material:binding")).GetTargets(&paths)
                && paths == SdfPathVector { SdfPath("/A/Renamed") },
            "binding updated by rename");
    require(mesh.GetAttribute(TfToken("input")).GetConnections(&paths)
                && paths == SdfPathVector { SdfPath("/A/Renamed.outputs:surface") },
            "connection updated by rename");
}

void
reparentCollision()
{
    const auto stage = UsdStage::CreateInMemory();
    for (const char* path : { "/A", "/B", "/A/Part", "/B/Part" })
        stage->DefinePrim(SdfPath(path));

    UsdStageLoadRules rules = UsdStageLoadRules::LoadAll();
    rules.AddRule(SdfPath("/A/Part"), UsdStageLoadRules::NoneRule);
    stage->SetLoadRules(rules);
    const UsdStageLoadRules beforeRules = stage->GetLoadRules();

    std::string before;
    stage->GetRootLayer()->ExportToString(&before);

    stageviz::edit::NamespaceEditor editor(stage, stage->GetEditTarget());
    QString error;
    require(!editor.reparentPrim(SdfPath("/A/Part"), SdfPath("/B/Part"), error), "move onto existing prim fails");

    std::string after;
    stage->GetRootLayer()->ExportToString(&after);
    require(before == after, "collision failure leaves layer unchanged");
    require(stage->GetLoadRules() == beforeRules, "collision failure leaves load rules unchanged");
}

void
reparentIntoDescendant()
{
    const auto stage = UsdStage::CreateInMemory();
    stage->DefinePrim(SdfPath("/A"));
    stage->DefinePrim(SdfPath("/A/Child"));

    std::string before;
    stage->GetRootLayer()->ExportToString(&before);

    stageviz::edit::NamespaceEditor editor(stage, stage->GetEditTarget());
    QString error;
    require(!editor.reparentPrim(SdfPath("/A"), SdfPath("/A/Child/A"), error), "move into descendant fails");

    std::string after;
    stage->GetRootLayer()->ExportToString(&after);
    require(before == after, "descendant failure leaves layer unchanged");
}

void
reparentBatch()
{
    const auto stage = UsdStage::CreateInMemory();
    for (const char* path : { "/A", "/B", "/A/First", "/A/Second" })
        stage->DefinePrim(SdfPath(path));
    stageviz::edit::NamespaceEditor editor(stage, stage->GetEditTarget());
    QString error;
    require(editor.reparentPrims({ { SdfPath("/A/First"), SdfPath("/B/First") },
                                   { SdfPath("/A/Second"), SdfPath("/B/Second") } },
                                 error),
            "move both prims");
    require(bool(stage->GetPrimAtPath(SdfPath("/B/First"))) && bool(stage->GetPrimAtPath(SdfPath("/B/Second"))),
            "both moves applied");
    std::string before;
    stage->GetRootLayer()->ExportToString(&before);
    require(!editor.reparentPrims({ { SdfPath("/B/First"), SdfPath("/A/First") },
                                    { SdfPath("/B/Second"), SdfPath("/B/First/Second") } },
                                  error),
            "second move into a moved-away parent fails");
    std::string after;
    stage->GetRootLayer()->ExportToString(&after);
    require(before == after, "failed multi-move restores all layers");
}
void
renderMaterialColorSpacesApi()
{
    struct CountedNodes final : HdContainerDataSource {
        HdContainerDataSourceHandle input;
        int enumerations = 0;
        TfTokenVector GetNames() override
        {
            ++enumerations;
            return input->GetNames();
        }
        HdDataSourceBaseHandle Get(const TfToken& name) override { return input->Get(name); }
    };
    const auto parameter = [](const TfToken& colorSpace) {
        return HdMaterialNodeParameterSchema::Builder()
            .SetColorSpace(HdRetainedTypedSampledDataSource<TfToken>::New(colorSpace))
            .SetValue(HdRetainedTypedSampledDataSource<SdfAssetPath>::New(SdfAssetPath("synthetic.png")))
            .Build();
    };
    const auto parameters = HdRetainedContainerDataSource::New(TfToken("file"), parameter(TfToken("raw")),
                                                               TfToken("managed"), parameter(TfToken("srgb_texture")));
    const auto node = [&](const TfToken& identifier) {
        return HdMaterialNodeSchema::Builder()
            .SetNodeIdentifier(HdRetainedTypedSampledDataSource<TfToken>::New(identifier))
            .SetParameters(parameters)
            .Build();
    };
    const auto nodes = std::make_shared<CountedNodes>();
    nodes->input = HdRetainedContainerDataSource::New(TfToken("Image"), node(TfToken("ND_image_color3")),
                                                      TfToken("Preview"), node(TfToken("UsdPreviewSurface")));
    const auto network = HdMaterialNetworkSchema::Builder().SetNodes(nodes).Build();
    const auto data = HdRetainedContainerDataSource::New(HdMaterialSchemaTokens->material,
                                                         HdRetainedContainerDataSource::New(TfToken("mtlx"), network));
    const SdfPath path("/Material");
    const auto input = HdRetainedSceneIndex::New();
    input->AddPrims({ { path, HdPrimTypeTokens->material, data } });
    const auto filter = stageviz::RenderSceneIndex::New(input);
    const auto result = filter->GetPrim(path).dataSource;
    require(nodes->enumerations == 0, "querying a material does not eagerly traverse its network");
    const auto renderedNodes = HdMaterialSchema::GetFromParent(result).GetMaterialNetwork(TfToken("mtlx")).GetNodes();
    const auto image = renderedNodes.Get(TfToken("Image")).GetParameters();
    require(image.Get(TfToken("file")).GetColorSpace()->GetTypedValue(0) == TfToken("none"),
            "MaterialX raw alias becomes no-conversion render metadata");
    require(image.Get(TfToken("managed")).GetColorSpace()->GetTypedValue(0) == TfToken("srgb_texture"),
            "managed color spaces remain unchanged");
    require(image.Get(TfToken("file")).GetValue()->GetValue(0) == VtValue(SdfAssetPath("synthetic.png")),
            "normalization preserves texture assets and parameter values");
    require(renderedNodes.Get(TfToken("Preview")).GetParameters().Get(TfToken("file")).GetColorSpace()->GetTypedValue(0)
                == TfToken("raw"),
            "non-MaterialX node metadata is unchanged");
    require(HdMaterialNodeParameterSchema(parameters->Get(TfToken("file"))
                                              ? HdContainerDataSource::Cast(parameters->Get(TfToken("file")))
                                              : nullptr)
                    .GetColorSpace()
                    ->GetTypedValue(0)
                == TfToken("raw"),
            "source metadata is never rewritten");
    require(nodes->enumerations == 0, "reading one parameter does not enumerate unrelated nodes");
}

void
progressiveMaterialBindingsApi()
{
    const auto input = HdRetainedSceneIndex::New();
    const SdfPath a("/Materials/A"), b("/Materials/B"), left("/Left"), right("/Right");
    const auto data = [](const SdfPath& path) {
        const TfToken purpose = HdMaterialBindingsSchemaTokens->allPurpose;
        const HdDataSourceBaseHandle binding
            = HdMaterialBindingSchema::Builder().SetPath(HdRetainedTypedSampledDataSource<SdfPath>::New(path)).Build();
        return HdRetainedContainerDataSource::New(HdMaterialBindingsSchemaTokens->materialBindings,
                                                  HdMaterialBindingsSchema::BuildRetained(1, &purpose, &binding));
    };
    const auto bound = [](const HdSceneIndexBaseRefPtr& index, const SdfPath& path) {
        const auto bindings = HdMaterialBindingsSchema::GetFromParent(index->GetPrim(path).dataSource);
        const auto value = bindings.GetMaterialBinding().GetPath();
        return value ? value->GetTypedValue(0) : SdfPath();
    };
    const auto network = HdRetainedContainerDataSource::New(HdMaterialSchema::GetSchemaToken(),
                                                            HdRetainedContainerDataSource::New());
    input->AddPrims({ { a, HdPrimTypeTokens->material, network },
                      { b, HdPrimTypeTokens->material, network },
                      { left, HdPrimTypeTokens->mesh, data(a) },
                      { right, HdPrimTypeTokens->mesh, data(b) } });
    const auto filter = stageviz::RenderSceneIndex::New(input);
    require(bound(filter, left) == a && bound(filter, right) == b, "default presentation keeps authored bindings");
    filter->setProgressiveMaterialsEnabled(true);
    require(filter->pendingMaterialCount() == 2 && filter->materialCount() == 2, "distinct material demand is counted");
    require(bound(filter, left).IsEmpty() && bound(filter, right).IsEmpty(),
            "first presentation uses temporary fallback");
    require(!HdMaterialSchema::GetFromParent(filter->GetPrim(a).dataSource),
            "unprepared networks remain lazy during Storm sync");
    require(filter->advanceMaterialPreparation(), "advance first material");
    require(bound(filter, left) == a && bound(filter, right).IsEmpty() && filter->pendingMaterialCount() == 1,
            "one material advances independently");
    require(HdMaterialSchema::GetFromParent(filter->GetPrim(a).dataSource)
                && !HdMaterialSchema::GetFromParent(filter->GetPrim(b).dataSource),
            "only the prepared network becomes available");
    require(bound(input, left) == a && bound(input, right) == b, "progressive presentation never changes input data");
    input->DirtyPrims({ { left, HdDataSourceLocatorSet(HdMaterialBindingsSchema::GetDefaultLocator()) } });
    require(filter->pendingMaterialCount() == 1, "ordinary notices retain prepared materials");
    input->AddPrims({ { right, HdPrimTypeTokens->mesh, data(a) } });
    require(filter->pendingMaterialCount() == 0 && filter->materialCount() == 1, "reassignment drops obsolete demand");
    filter->refreshMaterials({ a });
    require(filter->pendingMaterialCount() == 1 && bound(filter, left).IsEmpty(),
            "topology invalidation requeues one material");
    filter->finishMaterialPreparation();
    require(bound(filter, left) == a && bound(filter, right) == a && !filter->pendingMaterialCount(),
            "explicit capture can complete all preparation");
    input->RemovePrims({ { a } });
    input->AddPrims({ { a, HdPrimTypeTokens->material, network } });
    require(filter->pendingMaterialCount() == 1 && bound(filter, left).IsEmpty(),
            "reintroduced material prepares surviving bindings again");
    filter->finishMaterialPreparation();
    input->RemovePrims({ { left }, { right } });
    require(filter->materialCount() == 0 && filter->pendingMaterialCount() == 0, "removal releases binding demand");
    input->AddPrims({ { left, HdPrimTypeTokens->mesh, data(b) } });
    require(filter->pendingMaterialCount() == 1, "new binding queues only its material");
    filter->setSceneMaterialsEnabled(false);
    require(filter->pendingMaterialCount() == 0 && bound(filter, left).IsEmpty(),
            "Scene Materials Off pauses preparation");
    filter->setSceneMaterialsEnabled(true);
    filter->setMode(stageviz::RenderSceneIndex::Clay);
    require(filter->pendingMaterialCount() == 0, "explicit presentation overrides pause preparation");
    filter->setMode(stageviz::RenderSceneIndex::None);
    require(filter->pendingMaterialCount() == 1, "restoring scene presentation resumes pending work");
    filter->setProgressiveMaterialsEnabled(false);
    require(bound(filter, left) == b && !filter->pendingMaterialCount(),
            "synchronous consumers retain complete bindings");
    input->AddPrims({ { right, HdPrimTypeTokens->mesh, data(a) } });
    filter->setProgressiveMaterialsEnabled(true);
    filter->refreshMaterials({ a, b });
    require(filter->advanceMaterialPreparation(0) == 0 && filter->pendingMaterialCount() == 2,
            "zero preparation budget leaves both networks pending");
    require(filter->advanceMaterialPreparation(8) == 2 && !filter->pendingMaterialCount() && bound(filter, left) == b
                && bound(filter, right) == a,
            "bounded preparation completes only actual demand and exposes the whole batch");

    filter->rememberPresentedMaterials();
    const SdfPath c("/Materials/C");
    input->AddPrims({ { c, HdPrimTypeTokens->material, network }, { left, HdPrimTypeTokens->mesh, data(c) } });
    require(bound(input, left) == c && bound(filter, left) == b && filter->pendingMaterialCount() == 1,
            "reassignment retains the presented material while the authored replacement prepares");
    filter->rememberPresentedMaterials();
    require(bound(filter, left) == b, "a fallback frame does not replace the remembered material");
    filter->advanceMaterialPreparation();
    require(bound(filter, left) == c, "prepared replacement becomes visible without an unbound frame");
    filter->rememberPresentedMaterials();
    input->AddPrims({ { left, HdPrimTypeTokens->mesh, data(a) } });
    require(bound(filter, left) == a, "returning to an already prepared material is immediate");
    input->AddPrims({ { left, HdPrimTypeTokens->mesh, data(SdfPath()) } });
    require(bound(filter, left).IsEmpty(), "intentional unbinding immediately clears the presented material");
    input->AddPrims({ { left, HdPrimTypeTokens->mesh, data(c) } });
    filter->rememberPresentedMaterials();
    filter->refreshMaterials({ a });
    input->AddPrims({ { left, HdPrimTypeTokens->mesh, data(a) } });
    input->RemovePrims({ { c } });
    require(bound(filter, left).IsEmpty(), "a deleted previous material is never resurrected for a handoff");

    const auto population = HdRetainedSceneIndex::New();
    population->AddPrims({ { a, HdPrimTypeTokens->material, network },
                           { left, HdPrimTypeTokens->mesh, data(a) },
                           { right, HdPrimTypeTokens->mesh, data(a) } });
    const auto restored = stageviz::RenderSceneIndex::New(population);
    restored->setProgressiveMaterialsEnabled(true);
    restored->finishMaterialPreparation();
    const auto visible = [](const HdSceneIndexBaseRefPtr& index, const SdfPath& path) {
        const auto value = HdVisibilitySchema::GetFromParent(index->GetPrim(path).dataSource).GetVisibility();
        return !value || value->GetTypedValue(0);
    };
    population->RemovePrims({ { left } });
    population->AddPrims({ { left, HdPrimTypeTokens->mesh, data(a) } });
    require(bound(restored, left) == a && visible(restored, left) && !restored->pendingMaterialCount(),
            "partial reactivation reuses the live mesh layout immediately");
    population->RemovePrims({ { left }, { right } });
    population->AddPrims({ { left, HdPrimTypeTokens->mesh, data(a) } });
    require(bound(population, left) == a && bound(restored, left).IsEmpty() && !visible(restored, left)
                && restored->pendingMaterialCount() == 1,
            "restoring an empty mesh population prepares the initial buffer layout without a visible fallback");
    require(restored->hasPreparedMeshRestoration(), "prepared restoration is eligible for a short in-paint batch");
    require(restored->advanceMaterialPreparation(0) == 0 && !visible(restored, left),
            "zero preparation budget preserves the hidden bootstrap pass");
    require(restored->advanceMaterialPreparation(1) == 1 && visible(restored, left) && bound(restored, left) == a,
            "prepared mesh restores its authored material and visibility together");
    require(!restored->hasPreparedMeshRestoration(), "completed restoration never requests another in-paint batch");
    population->RemovePrims({ { left } });
    population->AddPrims({ { left, HdPrimTypeTokens->mesh, data(a) } });
    population->AddPrims({ { left, HdPrimTypeTokens->mesh, data(SdfPath()) } });
    require(visible(restored, left) && !restored->pendingMaterialCount(),
            "clearing a binding during restoration never leaves a mesh hidden");
    population->RemovePrims({ { left } });
    population->AddPrims({ { b, HdPrimTypeTokens->material, network },
                           { left, HdPrimTypeTokens->mesh, data(a) },
                           { right, HdPrimTypeTokens->mesh, data(b) } });
    require(!restored->hasPreparedMeshRestoration(), "new material demand keeps restoration on the yielding path");
    require(restored->advanceMaterialPreparation(1) == 1 && restored->pendingMaterialCount() == 1,
            "restored materials obey the per-frame preparation budget");
    require(restored->advanceMaterialPreparation(1) == 1 && visible(restored, left) && visible(restored, right),
            "later preparation frames finish the restored population");
    population->RemovePrims({ { left }, { right } });
    population->AddPrims({ { left, HdPrimTypeTokens->mesh, data(a) } });
    require(!visible(restored, left), "restored mesh begins hidden preparation");
    restored->setSceneMaterialsEnabled(false);
    require(visible(restored, left) && !restored->pendingMaterialCount(),
            "disabling scene materials cancels hidden preparation safely");
    restored->setSceneMaterialsEnabled(true);
    require(visible(restored, left) && bound(restored, left) == a,
            "reenabling materials does not resurrect stale hidden preparation");
    population->RemovePrims({ { left } });
    restored->setProgressiveMaterialsEnabled(false);
    population->AddPrims({ { left, HdPrimTypeTokens->mesh, data(a) } });
    restored->setProgressiveMaterialsEnabled(true);
    require(!visible(restored, left), "empty-population hint survives temporary MaterialX detection changes");
    restored->finishMaterialPreparation();
    require(visible(restored, left) && bound(restored, left) == a, "complete capture finishes restored geometry");
}

void
renderMaterialContextInvalidationApi()
{
    struct Observer final : HdSceneIndexObserver {
        std::set<SdfPath> added;
        void PrimsAdded(const HdSceneIndexBase&, const AddedPrimEntries& entries) override
        {
            for (const auto& entry : entries)
                added.insert(entry.primPath);
        }
        void PrimsRemoved(const HdSceneIndexBase&, const RemovedPrimEntries&) override {}
        void PrimsRenamed(const HdSceneIndexBase&, const RenamedPrimEntries&) override {}
        void PrimsDirtied(const HdSceneIndexBase&, const DirtiedPrimEntries&) override {}
    } observer;
    const auto input = HdRetainedSceneIndex::New();
    input->AddPrims({ { SdfPath("/Paint"), HdPrimTypeTokens->material, nullptr },
                      { SdfPath("/Paint/Surface"), TfToken(), nullptr },
                      { SdfPath("/Shape"), HdPrimTypeTokens->mesh, nullptr } });
    const auto filter = stageviz::RenderSceneIndex::New(input);
    filter->AddObserver(HdSceneIndexObserverPtr(&observer));
    input->RemovePrims({ { SdfPath("/Paint/Surface") } });
    filter->refreshMaterials({ SdfPath("/Paint"), SdfPath("/Shape"), SdfPath("/Missing") });
    require(observer.added == std::set<SdfPath> { SdfPath("/Paint") }, "refresh resyncs only surviving material roots");
    observer.added.clear();
    input->RemovePrims({ { SdfPath("/Paint") } });
    filter->refreshMaterials({ SdfPath("/Paint") });
    require(observer.added.empty(), "deleted material is not reintroduced");
    filter->RemoveObserver(HdSceneIndexObserverPtr(&observer));
}

void
renderSceneIndexRemoval()
{
    struct Observer final : HdSceneIndexObserver {
        std::set<SdfPath> dirtied;
        std::set<SdfPath> added;
        void PrimsAdded(const HdSceneIndexBase&, const AddedPrimEntries& entries) override
        {
            for (const auto& entry : entries)
                added.insert(entry.primPath);
        }
        void PrimsRemoved(const HdSceneIndexBase&, const RemovedPrimEntries&) override {}
        void PrimsDirtied(const HdSceneIndexBase&, const DirtiedPrimEntries& entries) override
        {
            for (const auto& entry : entries)
                dirtied.insert(entry.primPath);
        }
        void PrimsRenamed(const HdSceneIndexBase&, const RenamedPrimEntries&) override {}
    } observer;
    const auto input = HdRetainedSceneIndex::New();
    input->AddPrims({ { SdfPath("/A/Mesh"), HdPrimTypeTokens->mesh, nullptr },
                      { SdfPath("/A/Mesh/Subset"), HdPrimTypeTokens->geomSubset, nullptr },
                      { SdfPath("/A/Nested/Mesh"), HdPrimTypeTokens->mesh, nullptr },
                      { SdfPath("/AA/Mesh"), HdPrimTypeTokens->mesh, nullptr },
                      { SdfPath("/B/Mesh"), HdPrimTypeTokens->mesh, nullptr },
                      { SdfPath("/B/Mesh/Subset"), HdPrimTypeTokens->geomSubset, nullptr },
                      { SdfPath("/B/Sphere"), HdPrimTypeTokens->sphere, nullptr } });
    const auto filter = stageviz::RenderSceneIndex::New(input);
    filter->AddObserver(HdSceneIndexObserverPtr(&observer));
    input->RemovePrims({ { SdfPath("/A") }, { SdfPath("/Missing") } });
    filter->setDoubleSidedOverrideEnabled(true);
    require(observer.dirtied == std::set<SdfPath> { SdfPath("/AA/Mesh"), SdfPath("/B/Mesh") },
            "subtree removal preserves similarly named siblings and other branches");
    observer.dirtied.clear();
    observer.added.clear();
    filter->setSceneMaterialsEnabled(false);
    require(observer.added == std::set<SdfPath> { SdfPath("/B/Mesh/Subset") },
            "removed subsets are absent from material override notifications");
    require(observer.dirtied == std::set<SdfPath> { SdfPath("/AA/Mesh"), SdfPath("/B/Mesh"), SdfPath("/B/Sphere") },
            "removed geometry is absent from material override notifications");
    input->RemovePrims({ { SdfPath("/AA/Mesh") }, { SdfPath("/B/Mesh") } });
    observer.dirtied.clear();
    filter->setDoubleSidedOverride(true);
    require(observer.dirtied.empty(), "individual mesh removals clear cached targets");
    input->AddPrims({ { SdfPath("/A/Readded"), HdPrimTypeTokens->mesh, nullptr } });
    observer.dirtied.clear();
    filter->setDoubleSidedOverride(false);
    require(observer.dirtied == std::set<SdfPath> { SdfPath("/A/Readded") }, "readded targets are indexed");
    input->RemovePrims({ { SdfPath::AbsoluteRootPath() } });
    observer.dirtied.clear();
    observer.added.clear();
    filter->setSceneMaterialsEnabled(true);
    require(observer.dirtied.empty() && observer.added.empty(), "root removal clears every target set");
    HdRetainedSceneIndex::AddedPrimEntries batch;
    HdSceneIndexObserver::RemovedPrimEntries removals;
    for (int index = 0; index < 5000; ++index) {
        const SdfPath removed("/Batch/M" + std::to_string(index));
        batch.push_back({ removed, HdPrimTypeTokens->mesh, nullptr });
        batch.push_back({ SdfPath("/Batch2/M" + std::to_string(index)), HdPrimTypeTokens->mesh, nullptr });
        removals.push_back({ removed });
    }
    input->AddPrims(batch);
    input->RemovePrims(removals);
    observer.dirtied.clear();
    filter->setDoubleSidedOverride(true);
    require(observer.dirtied.size() == 5000, "large sibling removal batches retain only surviving meshes");
    for (const SdfPath& path : observer.dirtied)
        require(path.HasPrefix(SdfPath("/Batch2")), "similarly named branches survive large batches");
    filter->RemoveObserver(HdSceneIndexObserverPtr(&observer));
}

}  // namespace

namespace {
void
mergeAssetPaths()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary directory");
    require(QDir().mkpath(dir.filePath("source")), "source directory");
    require(QDir().mkpath(dir.filePath("destination")), "destination directory");
    const QString sourceFile = dir.filePath("source/scene.usda");
    const auto source = UsdStage::CreateNew(sourceFile.toStdString());
    const UsdPrim part = source->DefinePrim(SdfPath("/Part"));
    part.CreateAttribute(TfToken("texture"), SdfValueTypeNames->Asset).Set(SdfAssetPath("textures/paint.<UDIM>.exr"));
    require(source->GetRootLayer()->Save(), "save merge source");
    Session session;
    session.setPreserveState(false);
    require(session.newStage(), "new stage");
    require(session.saveToFile(dir.filePath("destination/scene.usda")), "save destination");
    stageviz::Command merge = stageviz::mergeStage(sourceFile);
    executeCommand(merge, session);
    SdfAssetPath texture;
    require(session.stage()->GetPrimAtPath(SdfPath("/Part")).GetAttribute(TfToken("texture")).Get(&texture),
            "merged asset attribute");
    require(texture.GetAssetPath() == dir.filePath("source/textures/paint.<UDIM>.exr").toStdString(),
            "merged texture retains source anchor");
}

void
mergeCompositionAssetPaths()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary directory");
    require(QDir().mkpath(dir.filePath("source")), "source directory");
    require(QDir().mkpath(dir.filePath("destination")), "destination directory");

    const QString assetFile = dir.filePath("source/asset.usda");
    const auto asset = UsdStage::CreateNew(assetFile.toStdString());
    asset->DefinePrim(SdfPath("/Asset"));
    asset->DefinePrim(SdfPath("/Asset/Geometry"));
    asset->SetDefaultPrim(asset->GetPrimAtPath(SdfPath("/Asset")));
    require(asset->GetRootLayer()->Save(), "save composition asset fixture");

    const QString sourceFile = dir.filePath("source/scene.usda");
    const auto source = UsdStage::CreateNew(sourceFile.toStdString());
    require(source->DefinePrim(SdfPath("/Referenced")).GetReferences().AddReference("asset.usda"),
            "author relative merge reference");
    require(source->DefinePrim(SdfPath("/Payloaded")).GetPayloads().AddPayload("asset.usda"),
            "author relative merge payload");
    require(source->GetRootLayer()->Save(), "save merge composition source");

    Session session;
    session.setPreserveState(false);
    require(session.newStage(), "new stage");
    require(session.saveToFile(dir.filePath("destination/scene.usda")), "save merge destination");
    stageviz::Command merge = stageviz::mergeStage(sourceFile);
    executeCommand(merge, session);
    require(bool(session.stage()->GetPrimAtPath(SdfPath("/Referenced/Geometry"))),
            "merged reference retains source anchor");
    require(bool(session.stage()->GetPrimAtPath(SdfPath("/Payloaded/Geometry"))),
            "merged payload retains source anchor");
}

void
namespaceLoadRules()
{
    const auto stage = UsdStage::CreateInMemory();
    stage->DefinePrim(SdfPath("/A"));
    stage->DefinePrim(SdfPath("/B"));
    stage->DefinePrim(SdfPath("/A/Part"));
    stage->DefinePrim(SdfPath("/A/Part/Detail"));
    UsdStageLoadRules rules = UsdStageLoadRules::LoadAll();
    rules.AddRule(SdfPath("/A/Part"), UsdStageLoadRules::NoneRule);
    rules.AddRule(SdfPath("/A/Part/Detail"), UsdStageLoadRules::OnlyRule);
    rules.AddRule(SdfPath("/Unrelated"), UsdStageLoadRules::NoneRule);
    stage->SetLoadRules(rules);
    stageviz::edit::NamespaceEditor editor(stage, stage->GetEditTarget());
    QString error;
    require(editor.reparentPrim(SdfPath("/A/Part"), SdfPath("/B/Part"), error), "move load rules");
    const auto& moved = stage->GetLoadRules();
    require(moved.GetEffectiveRuleForPath(SdfPath("/B/Part/Other")) == UsdStageLoadRules::NoneRule,
            "unloaded descendant policy follows moved root");
    require(moved.GetEffectiveRuleForPath(SdfPath("/B/Part/Detail")) == UsdStageLoadRules::OnlyRule,
            "only rule follows moved descendant");
    require(moved.GetEffectiveRuleForPath(SdfPath("/Unrelated")) == UsdStageLoadRules::NoneRule,
            "unrelated exclusion preserved");
    require(editor.renamePrim(SdfPath("/B/Part"), SdfPath("/B/Renamed"), error), "rename load rules");
    require(stage->GetLoadRules().GetEffectiveRuleForPath(SdfPath("/B/Renamed/Other")) == UsdStageLoadRules::NoneRule,
            "rename preserves unloaded policy");
}

void
namespaceLoadRulesBatch()
{
    const auto stage = UsdStage::CreateInMemory();
    for (const char* path : { "/A", "/B", "/C", "/A/First", "/A/First/Detail", "/A/Second", "/A/Second/Detail" })
        stage->DefinePrim(SdfPath(path));

    UsdStageLoadRules rules = UsdStageLoadRules::LoadAll();
    rules.AddRule(SdfPath("/A/First"), UsdStageLoadRules::NoneRule);
    rules.AddRule(SdfPath("/A/First/Detail"), UsdStageLoadRules::OnlyRule);
    rules.AddRule(SdfPath("/A/Second"), UsdStageLoadRules::OnlyRule);
    rules.AddRule(SdfPath("/Unrelated"), UsdStageLoadRules::NoneRule);
    stage->SetLoadRules(rules);

    stageviz::edit::NamespaceEditor editor(stage, stage->GetEditTarget());
    QString error;
    require(editor.reparentPrims({ { SdfPath("/A/First"), SdfPath("/B/First") },
                                   { SdfPath("/A/Second"), SdfPath("/C/Second") } },
                                 error),
            "batch move load rules");

    const UsdStageLoadRules moved = stage->GetLoadRules();
    require(moved.GetEffectiveRuleForPath(SdfPath("/B/First/Other")) == UsdStageLoadRules::NoneRule,
            "batch move preserves none rule");
    require(moved.GetEffectiveRuleForPath(SdfPath("/B/First/Detail")) == UsdStageLoadRules::OnlyRule,
            "batch move preserves descendant only rule");
    require(moved.GetEffectiveRuleForPath(SdfPath("/C/Second")) == UsdStageLoadRules::OnlyRule,
            "batch move preserves second source rule");
    require(moved.GetEffectiveRuleForPath(SdfPath("/Unrelated")) == UsdStageLoadRules::NoneRule,
            "batch move preserves unrelated rule");
}

void
namespaceLoadRulesBatchFailure()
{
    const auto stage = UsdStage::CreateInMemory();
    for (const char* path : { "/A", "/B", "/A/First", "/A/First/Detail", "/A/Second" })
        stage->DefinePrim(SdfPath(path));

    UsdStageLoadRules rules = UsdStageLoadRules::LoadAll();
    rules.AddRule(SdfPath("/A/First"), UsdStageLoadRules::NoneRule);
    rules.AddRule(SdfPath("/A/First/Detail"), UsdStageLoadRules::OnlyRule);
    rules.AddRule(SdfPath("/A/Second"), UsdStageLoadRules::NoneRule);
    stage->SetLoadRules(rules);

    const UsdStageLoadRules beforeRules = stage->GetLoadRules();
    std::string beforeLayer;
    stage->GetRootLayer()->ExportToString(&beforeLayer);

    stageviz::edit::NamespaceEditor editor(stage, stage->GetEditTarget());
    QString error;
    require(!editor.reparentPrims({ { SdfPath("/A/First"), SdfPath("/B/First") },
                                    { SdfPath("/A/Second"), SdfPath("/B/First/Second") } },
                                  error),
            "invalid batch move fails");

    std::string afterLayer;
    stage->GetRootLayer()->ExportToString(&afterLayer);
    require(beforeLayer == afterLayer, "failed batch move restores layer");
    require(stage->GetLoadRules() == beforeRules, "failed batch move restores load rules");
}

void
namespaceLoadRulesRename()
{
    const auto stage = UsdStage::CreateInMemory();
    stage->DefinePrim(SdfPath("/World"));
    stage->DefinePrim(SdfPath("/World/Part"));
    stage->DefinePrim(SdfPath("/World/Part/Detail"));

    UsdStageLoadRules rules = UsdStageLoadRules::LoadAll();
    rules.AddRule(SdfPath("/World/Part"), UsdStageLoadRules::NoneRule);
    rules.AddRule(SdfPath("/World/Part/Detail"), UsdStageLoadRules::OnlyRule);
    stage->SetLoadRules(rules);

    stageviz::edit::NamespaceEditor editor(stage, stage->GetEditTarget());
    QString error;
    require(editor.renamePrim(SdfPath("/World/Part"), SdfPath("/World/Renamed"), error), "rename load rules");

    const UsdStageLoadRules renamed = stage->GetLoadRules();
    require(renamed.GetEffectiveRuleForPath(SdfPath("/World/Renamed/Other")) == UsdStageLoadRules::NoneRule,
            "rename preserves none rule");
    require(renamed.GetEffectiveRuleForPath(SdfPath("/World/Renamed/Detail")) == UsdStageLoadRules::OnlyRule,
            "rename preserves descendant only rule");
    require(renamed.GetEffectiveRuleForPath(SdfPath("/World/Part")) == UsdStageLoadRules::AllRule,
            "rename removes old-path rule");
}

void
exportSessionOpinions()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary directory");
    Session session;
    require(session.newStage(), "new stage");
    const auto stage = session.stage();
    stage->DefinePrim(SdfPath("/World/Part"));
    stage->SetEditTarget(UsdEditTarget(stage->GetSessionLayer()));
    stage->GetPrimAtPath(SdfPath("/World/Part"))
        .CreateAttribute(TfToken("marker"), SdfValueTypeNames->String)
        .Set(std::string("session opinion"));
    const QString file = dir.filePath("selection.usda");
    require(session.flattenPathsToFile({ SdfPath("/World/Part") }, file), "export selection");
    std::string marker;
    require(diskStage(file)->GetPrimAtPath(SdfPath("/World/Part")).GetAttribute(TfToken("marker")).Get(&marker)
                && marker == "session opinion",
            "selection export preserves session opinions");
}
void
exportSubsetMetadata()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary subset metadata directory");
    Session session;
    require(session.newStage(), "new subset metadata stage");
    const auto stage = session.stage();
    const auto layer = stage->GetRootLayer();
    const auto world = UsdGeomXform::Define(stage, SdfPath("/World")).GetPrim();
    UsdGeomXform::Define(stage, SdfPath("/Xform"));
    UsdGeomCube::Define(stage, SdfPath("/Xform/Cube"));
    auto instance = UsdGeomXform::Define(stage, SdfPath("/Xform_1")).GetPrim();
    instance.GetReferences().AddInternalReference(SdfPath("/Xform"));
    instance.SetInstanceable(true);
    stage->DefinePrim(SdfPath("/Sphere"), TfToken("Sphere"));
    stage->SetDefaultPrim(world);
    stage->SetMetadata(TfToken("metersPerUnit"), .001);
    stage->SetMetadata(TfToken("upAxis"), TfToken("Z"));
    layer->SetRootPrimOrder({ TfToken("World"), TfToken("Xform"), TfToken("Xform_1"), TfToken("Sphere") });
    std::string original;
    layer->ExportToString(&original);
    const auto exportPaths = [&](const QList<SdfPath>& paths, const QString& name) {
        const QString file = dir.filePath(name + ".usda");
        require(session.flattenPathsToFile(paths, file), "export subset with root metadata");
        std::string unchanged;
        layer->ExportToString(&unchanged);
        require(unchanged == original, "subset metadata cleanup never changes source layer");
        return diskStage(file);
    };
    const auto subset = exportPaths({ SdfPath("/Xform_1"), SdfPath("/Sphere") }, "selection");
    require(!subset->GetRootLayer()->HasDefaultPrim(), "omitted World does not remain the export default prim");
    require(!subset->GetPrimAtPath(SdfPath("/World")) && !subset->GetPrimAtPath(SdfPath("/Xform")),
            "metadata cleanup does not add omitted source objects");
    const TfTokenVector expected { TfToken("Xform_1"), TfToken("Sphere") };
    require(subset->GetRootLayer()->GetRootPrimOrder() == expected,
            "root order retains only existing names in their authored order");
    require(subset->GetPrimAtPath(SdfPath("/Xform_1")).IsInstance()
                && subset->GetPrimAtPath(SdfPath("/Xform_1/Cube")).IsInstanceProxy(),
            "cleaned export retains native instance and generated prototype geometry");
    double meters = 0;
    TfToken up;
    require(subset->GetMetadata(TfToken("metersPerUnit"), &meters) && meters == .001
                && subset->GetMetadata(TfToken("upAxis"), &up) && up == TfToken("Z"),
            "unrelated stage metadata is retained");
    const auto visible = exportPaths(stageviz::stage::visiblePaths(stage), "visible");
    require(!visible->GetRootLayer()->HasDefaultPrim(), "visible export clears omitted non-rendering default root");
    require(visible->GetRootLayer()->GetRootPrimOrder()
                == TfTokenVector({ TfToken("Xform"), TfToken("Xform_1"), TfToken("Sphere") }),
            "visible export removes only omitted root-order names");
    const auto valid = exportPaths({ SdfPath("/World"), SdfPath("/Sphere") }, "valid_default");
    require(valid->GetDefaultPrim().GetPath() == SdfPath("/World"), "included default prim is preserved");
    const auto emptyOrder = exportPaths({ SdfPath("/World") }, "single_root");
    const auto singleOrder = emptyOrder->GetRootLayer()->GetRootPrimOrder();
    // The USD writer may omit a redundant order statement for a single root.
    require(singleOrder.empty() || singleOrder == TfTokenVector { TfToken("World") },
            "single-root export has no stale order names");
    layer->SetRootPrimOrder({ TfToken("World"), TfToken("Xform") });
    layer->ExportToString(&original);
    const auto noOrder = exportPaths({ SdfPath("/Sphere") }, "no_surviving_order");
    require(noOrder->GetRootLayer()->GetRootPrimOrder().empty(),
            "order becomes empty when all named roots are omitted");
}

void
exportInstances()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary instance export directory");
    Session session;
    require(session.newStage(), "new instance export stage");
    const auto stage = session.stage();
    const auto library = UsdGeomXform::Define(stage, SdfPath("/Library"));
    library.GetVisibilityAttr().Set(UsdGeomTokens->invisible);
    UsdGeomXform::Define(stage, SdfPath("/Library/Source"));
    const auto body = UsdGeomCube::Define(stage, SdfPath("/Library/Source/Body")).GetPrim();
    const auto material = UsdShadeMaterial::Define(stage, SdfPath("/Looks/Material"));
    UsdShadeMaterialBindingAPI::Apply(body).Bind(material);
    UsdGeomCube::Define(stage, SdfPath("/Library/Source/Hidden")).GetVisibilityAttr().Set(UsdGeomTokens->invisible);
    const auto instance = UsdGeomXform::Define(stage, SdfPath("/World/Instance")).GetPrim();
    require(instance.GetReferences().AddInternalReference(SdfPath("/Library/Source")), "reference hidden source");
    instance.SetInstanceable(true);
    UsdGeomCube::Define(stage, SdfPath("/World/Ordinary"));
    UsdGeomCube::Define(stage, SdfPath("/World/Unrelated")).GetVisibilityAttr().Set(UsdGeomTokens->invisible);
    require(stage->GetPrimAtPath(SdfPath("/World/Instance/Body")).IsInstanceProxy(), "instance proxy fixture");

    const auto check = [&](const QList<SdfPath>& paths, const QString& name) {
        const QString file = dir.filePath(name + ".usda");
        require(session.flattenPathsToFile(paths, file), "export instance subset");
        const auto reopened = diskStage(file);
        const auto exportedInstance = reopened->GetPrimAtPath(SdfPath("/World/Instance"));
        require(exportedInstance && exportedInstance.IsInstance(), "export retains native instance");
        require(reopened->GetPrimAtPath(SdfPath("/World/Instance/Body")).IsA<UsdGeomCube>(),
                "export retains instance geometry without selected source");
        require(bool(UsdShadeMaterialBindingAPI(reopened->GetPrimAtPath(SdfPath("/World/Instance/Body")))
                         .ComputeBoundMaterial()),
                "export includes material dependency of instance proxy");
        require(bool(reopened->GetPrimAtPath(SdfPath("/World/Ordinary"))), "ordinary selected geometry exported");
        require(!reopened->GetPrimAtPath(SdfPath("/Library")), "source library is not added to exported scene");
        require(!reopened->GetPrimAtPath(SdfPath("/World/Unrelated")), "unrelated geometry excluded");
        return reopened;
    };
    const auto full = check({ SdfPath("/World/Ordinary"), SdfPath("/World/Instance") }, "selected_instance");
    require(bool(full->GetPrimAtPath(SdfPath("/World/Instance/Hidden"))),
            "selecting the instance root retains the complete hierarchy");
    const auto partial = check({ SdfPath("/World/Ordinary"), SdfPath("/World/Instance/Body") }, "selected_proxy");
    require(!partial->GetPrimAtPath(SdfPath("/World/Instance/Hidden")),
            "selecting a proxy child excludes unselected siblings");
    const auto visible = stageviz::stage::visiblePaths(stage);
    require(visible.contains(SdfPath("/World/Instance/Body")), "visible paths include instance proxies");
    require(!visible.contains(SdfPath("/World/Instance/Hidden")), "invisible proxy geometry excluded");
    const auto visibleExport = check(visible, "visible_instance");
    require(!visibleExport->GetPrimAtPath(SdfPath("/World/Instance/Hidden")),
            "visible export excludes hidden proxy geometry");
}

void
exportMultipleSessionOpinions()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary directory");
    Session session;
    require(session.newStage(), "new stage");
    const auto stage = session.stage();
    stage->DefinePrim(SdfPath("/World/First"));
    stage->DefinePrim(SdfPath("/World/Second"));
    stage->DefinePrim(SdfPath("/World/Unrelated"));

    stage->SetEditTarget(UsdEditTarget(stage->GetSessionLayer()));
    stage->GetPrimAtPath(SdfPath("/World/First"))
        .CreateAttribute(TfToken("marker"), SdfValueTypeNames->String)
        .Set(std::string("first"));
    stage->GetPrimAtPath(SdfPath("/World/Second"))
        .CreateAttribute(TfToken("marker"), SdfValueTypeNames->String)
        .Set(std::string("second"));
    stage->GetPrimAtPath(SdfPath("/World/Unrelated"))
        .CreateAttribute(TfToken("marker"), SdfValueTypeNames->String)
        .Set(std::string("unrelated"));

    const QString file = dir.filePath("selection.usda");
    require(session.flattenPathsToFile({ SdfPath("/World/First"), SdfPath("/World/Second") }, file),
            "export multiple selections");

    const auto reopened = diskStage(file);
    std::string first;
    std::string second;
    require(reopened->GetPrimAtPath(SdfPath("/World/First")).GetAttribute(TfToken("marker")).Get(&first)
                && first == "first",
            "first session opinion exported");
    require(reopened->GetPrimAtPath(SdfPath("/World/Second")).GetAttribute(TfToken("marker")).Get(&second)
                && second == "second",
            "second session opinion exported");
    require(!reopened->GetPrimAtPath(SdfPath("/World/Unrelated")), "unselected session opinion excluded");
}

void
selectionListApi()
{
    SelectionList selection;
    int changes = 0;
    QObject::connect(&selection, &SelectionList::selectionChanged, &selection,
                     [&](const QList<SdfPath>&) { ++changes; });

    require(selection.isValid(), "selection list reports valid");
    require(selection.paths().isEmpty(), "new selection has no paths");
    require(selection.isEmpty(), "new selection reports empty");

    selection.addPaths({ SdfPath("/A"), SdfPath("/B"), SdfPath("/A") });
    require(selection.paths() == QList<SdfPath>({ SdfPath("/A"), SdfPath("/B") }),
            "addPaths deduplicates while preserving order");
    require(selection.isSelected(SdfPath("/A")), "added path selected");
    require(!selection.isEmpty(), "non-empty selection reports non-empty");

    selection.removePaths({ SdfPath("/A") });
    require(selection.paths() == QList<SdfPath>({ SdfPath("/B") }), "removePaths removes path");
    selection.togglePaths({ SdfPath("/B"), SdfPath("/C") });
    require(selection.paths() == QList<SdfPath>({ SdfPath("/C") }), "togglePaths toggles both states");
    selection.updatePaths({ SdfPath("/D"), SdfPath("/E") });
    require(selection.paths() == QList<SdfPath>({ SdfPath("/D"), SdfPath("/E") }), "updatePaths replaces selection");
    selection.clear();
    require(selection.paths().isEmpty() && selection.isEmpty(), "clear empties selection");
    require(changes >= 5, "selection changes emit notifications");
}

// Independent, deliberately simple QList reference model. Do not optimize this:
// it defines the original observable selection semantics for regression tests.
struct ReferenceSelection {
    QList<SdfPath> paths;
    void add(const QList<SdfPath>& input)
    {
        for (const auto& path : input)
            if (!paths.contains(path))
                paths.append(path);
    }
    void remove(const QList<SdfPath>& input)
    {
        for (const auto& path : input)
            paths.removeAll(path);
    }
    void toggle(const QList<SdfPath>& input)
    {
        for (const auto& path : input) {
            if (paths.contains(path))
                paths.removeAll(path);
            else
                paths.append(path);
        }
    }
    void update(const QList<SdfPath>& input)
    {
        paths.clear();
        add(input);
    }
};

void
selectionListSemantics()
{
    SelectionList selection;
    ReferenceSelection reference;
    int notifications = 0;
    QList<SdfPath> lastNotification;
    QObject::connect(&selection, &SelectionList::selectionChanged, &selection, [&](const QList<SdfPath>& paths) {
        ++notifications;
        lastNotification = paths;
    });
    auto check = [&](const char* label) {
        require(selection.paths() == reference.paths, label);
        require(selection.isEmpty() == reference.paths.isEmpty(), "selection empty consistency");
        for (int i = 0; i < 12; ++i) {
            const SdfPath path("/Item" + std::to_string(i));
            require(selection.isSelected(path) == reference.paths.contains(path), "membership matches ordered list");
        }
    };
    auto operation = [&](int kind, const QList<SdfPath>& input) {
        const QList<SdfPath> before = reference.paths;
        const int prior = notifications;
        switch (kind) {
        case 0:
            selection.addPaths(input);
            reference.add(input);
            break;
        case 1:
            selection.removePaths(input);
            reference.remove(input);
            break;
        case 2:
            selection.togglePaths(input);
            reference.toggle(input);
            break;
        case 3:
            selection.updatePaths(input);
            reference.update(input);
            break;
        default:
            selection.clear();
            reference.paths.clear();
            break;
        }
        check("selection matches reference after operation");
        // togglePaths intentionally notifies for any nonempty input, including
        // a pair of toggles that restores the same final selection.
        const bool expectedSignal = kind == 2 ? !input.isEmpty() : before != reference.paths;
        require(notifications == prior + int(expectedSignal), "selection notification count");
        if (expectedSignal)
            require(lastNotification == reference.paths, "notification carries current selection");
    };

    operation(0, { SdfPath("/Item0"), SdfPath("/Item1"), SdfPath("/Item0") });
    operation(0, { SdfPath("/Item1") });
    operation(2, { SdfPath("/Item0"), SdfPath("/Item0") });
    operation(2, { SdfPath("/Item1"), SdfPath("/Item2"), SdfPath("/Item1") });
    operation(1, { SdfPath("/Item2"), SdfPath("/Item2") });
    operation(3, { SdfPath("/Item3"), SdfPath("/Item3"), SdfPath("/Item4") });
    operation(3, { SdfPath("/Item3"), SdfPath("/Item4") });
    operation(4, {});
    operation(4, {});
    operation(3, { SdfPath(), SdfPath("/Item0") });
    operation(3, { SdfPath(), SdfPath("/Item0") });
    operation(3, { SdfPath(), SdfPath("/Item0"), SdfPath() });
    operation(3, { SdfPath("/Item0"), SdfPath() });

    // Reproducible mixed operations, including duplicate toggles and no-ops.
    uint32_t seed = 0x5E1EC710u;
    auto next = [&]() {
        seed = seed * 1664525u + 1013904223u;
        return seed;
    };
    for (int step = 0; step < 2500; ++step) {
        QList<SdfPath> input;
        const int count = int(next() % 9);
        for (int i = 0; i < count; ++i)
            input.append(SdfPath("/Item" + std::to_string(next() % 12)));
        operation(int(next() % 5), input);
    }
}

void
selectionListLarge()
{
    SelectionList selection;
    int notifications = 0;
    QObject::connect(&selection, &SelectionList::selectionChanged, &selection,
                     [&](const QList<SdfPath>&) { ++notifications; });
    constexpr int count = 20000;
    QList<SdfPath> input;
    input.reserve(count);
    for (int i = 0; i < count; ++i)
        input.append(SdfPath("/World/Part" + std::to_string(i)));
    selection.addPaths(input);
    require(selection.paths() == input, "large unique selection retains insertion order");
    require(notifications == 1, "bulk add emits one notification");
    selection.addPaths(input);
    require(notifications == 1, "duplicate bulk add is a no-op");
    selection.updatePaths(input);
    require(notifications == 1, "identical bulk update is a no-op");
    QList<SdfPath> repeated;
    repeated.reserve(count * 2);
    for (const auto& path : input) {
        repeated.append(path);
        repeated.append(path);
    }
    selection.removePaths(repeated);
    require(selection.isEmpty(), "large duplicate removal clears selection");
    require(notifications == 2, "bulk removal emits once");
    selection.updatePaths(repeated);
    require(selection.paths() == input, "large update deduplicates and preserves order");
    selection.togglePaths(repeated);
    require(selection.paths() == input, "paired toggles preserve large selection and order");
    require(notifications == 4, "large update and toggle each notify once");
    for (int i = 0; i < count; ++i)
        require(selection.isSelected(input[i]), "large selection membership consistent");
}

void
viewCameraApi()
{
    ViewCamera camera(16.0 / 9.0, 50.0, ViewCamera::Horizontal);
    int changes = 0;
    QObject::connect(&camera, &ViewCamera::cameraChanged, &camera, [&](const GfCamera&) { ++changes; });

    camera.setAspectRatio(2.0);
    require(closeEnough(camera.aspectRatio(), 2.0), "camera aspect ratio roundtrip");
    camera.setAspectRatioLocked(true);
    require(camera.aspectRatioLocked(), "camera aspect lock roundtrip");
    camera.setLetterboxEnabled(true);
    require(camera.letterboxEnabled(), "camera letterbox roundtrip");
    camera.setLetterboxOpacity(2.0);
    require(closeEnough(camera.letterboxOpacity(), 1.0), "letterbox opacity clamps high");
    camera.setLetterboxOpacity(-1.0);
    require(closeEnough(camera.letterboxOpacity(), 0.0), "letterbox opacity clamps low");

    camera.setProjectionMode(ViewCamera::Physical);
    require(camera.projectionMode() == ViewCamera::Physical, "camera projection mode roundtrip");
    camera.setFov(42.0);
    require(closeEnough(camera.fov(), 42.0), "camera fov roundtrip");
    camera.setFovDirection(ViewCamera::Vertical);
    require(camera.fovDirection() == ViewCamera::Vertical, "camera fov direction roundtrip");
    camera.setFocalLength(85.0);
    camera.setSensorWidth(36.0);
    camera.setSensorHeight(24.0);
    require(closeEnough(camera.focalLength(), 85.0), "camera focal length roundtrip");
    require(closeEnough(camera.sensorWidth(), 36.0) && closeEnough(camera.sensorHeight(), 24.0),
            "camera sensor roundtrip");

    const GfVec3d focus(1.0, 2.0, 3.0);
    camera.setFocusPoint(focus);
    require(camera.focusPoint() == focus, "camera focus point roundtrip");
    camera.setFit(1.25);
    require(closeEnough(camera.fit(), 1.25), "camera fit roundtrip");
    camera.setCameraUp(ViewCamera::Y);
    require(camera.cameraUp() == ViewCamera::Y, "camera up roundtrip");
    camera.setAxisYaw(12.0);
    camera.setAxisPitch(-7.0);
    camera.setAxisRoll(3.0);
    require(closeEnough(camera.axisYaw(), 12.0) && closeEnough(camera.axisPitch(), -7.0)
                && closeEnough(camera.axisRoll(), 3.0),
            "camera axis roundtrip");
    camera.setCameraMode(ViewCamera::Tumble);
    require(camera.cameraMode() == ViewCamera::Tumble, "camera mode roundtrip");
    camera.setNearClipping(0.25);
    camera.setFarClipping(25000.0);
    require(closeEnough(camera.nearClipping(), 0.25) && closeEnough(camera.farClipping(), 25000.0),
            "camera clipping roundtrip");
    camera.setCameraDistance(25.0);
    require(closeEnough(camera.cameraDistance(), 25.0), "camera distance roundtrip");

    const GfBBox3d bbox(GfRange3d(GfVec3d(-2.0, -1.0, -3.0), GfVec3d(2.0, 1.0, 3.0)));
    camera.setBoundingBox(bbox);
    require(camera.boundingBox().GetRange() == bbox.GetRange(), "camera scene bounds roundtrip");
    camera.frame(bbox);
    require(!camera.isIdentity(), "frame changes identity view");
    require(camera.mapToFrustumHeight(100) > 0.0, "frustum mapping produces positive height");
    camera.tumble(3.0, -2.0);
    camera.truck(0.1, 0.2);
    camera.distance(0.9);
    const GfCamera usdCamera = camera.camera();
    require(usdCamera.GetClippingRange().GetMin() > 0.0, "camera produces valid USD camera");
    camera.reset();

    ViewCamera metricCamera(16.0 / 9.0, 40.0);
    const GfBBox3d metricBounds(GfRange3d(GfVec3d(-0.15, -0.15, -0.15), GfVec3d(0.15, 0.15, 0.33)));
    metricCamera.setBoundingBox(metricBounds);
    const GfRange3d metricGridRange(GfVec3d(-12.0, 0.0, -12.0), GfVec3d(12.0, 0.0, 12.0));
    metricCamera.setAuxiliaryRange(metricGridRange);
    metricCamera.setNearClipping(1.0);
    metricCamera.setFarClipping(2000000.0);
    metricCamera.setCameraDistance(0.8);
    const GfCamera metricUsdCamera = metricCamera.camera();
    const GfRange1f metricClip = metricUsdCamera.GetClippingRange();
    require(metricClip.GetMin() > 0.0 && metricClip.GetMin() < 1.0,
            "meter-scale scene reduces the near clip below one stage unit");
    require(metricClip.GetMax() < 2000000.0, "meter-scale scene derives a tighter far clip");
    const GfMatrix4d metricView = metricUsdCamera.GetFrustum().ComputeViewMatrix();
    for (size_t corner = 0; corner < 8; ++corner) {
        const double depth = -metricView.Transform(metricBounds.GetRange().GetCorner(corner))[2];
        if (depth > 0.0)
            require(depth >= metricClip.GetMin() && depth <= metricClip.GetMax(),
                    "adaptive clipping range contains forward scene bounds");
    }
    for (size_t corner = 0; corner < 8; ++corner) {
        const double depth = -metricView.Transform(metricGridRange.GetCorner(corner))[2];
        if (depth > 0.0)
            require(depth <= metricClip.GetMax(), "adaptive clipping range contains the enabled viewport grid");
    }
    metricCamera.setAuxiliaryRange(GfRange3d());
    const GfRange1f documentClip = metricCamera.camera().GetClippingRange();
    require(documentClip.GetMax() < metricClip.GetMax(), "disabled viewport grid no longer extends the far clip");

    ViewCamera closeupCamera(16.0 / 9.0, 40.0);
    const GfBBox3d closeupBounds(GfRange3d(GfVec3d(-2.205, -1.11, -0.024), GfVec3d(2.206, 1.11, 2.184)));
    closeupCamera.setBoundingBox(closeupBounds);
    closeupCamera.setCameraUp(ViewCamera::Z);
    closeupCamera.setAxisPitch(34.5);
    closeupCamera.setAxisRoll(62.0);
    closeupCamera.setFocusPoint(GfVec3d(-0.214, 0.230, 0.962));
    closeupCamera.setCameraDistance(2.261);
    closeupCamera.setAuxiliaryRange(GfRange3d(GfVec3d(-12.0, -12.0, 0.0), GfVec3d(12.0, 12.0, 0.0)));
    const GfRange1f closeupClip = closeupCamera.camera().GetClippingRange();
    require(closeupClip.GetMin() > 0.005, "close-up view inside stage bounds keeps a useful near plane");
    require(closeupClip.GetMax() / closeupClip.GetMin() < 2000.0,
            "close-up view inside stage bounds maintains depth precision");

    const GfBBox3d largeBounds(GfRange3d(GfVec3d(-100.0, -100.0, -100.0), GfVec3d(100.0, 100.0, 100.0)));
    metricCamera.setBoundingBox(largeBounds);
    metricCamera.setAuxiliaryRange(metricGridRange);
    metricCamera.frame(largeBounds);
    const GfCamera largeUsdCamera = metricCamera.camera();
    const GfRange1f largeClip = largeUsdCamera.GetClippingRange();
    require(largeClip.GetMin() > 0.0 && largeClip.GetMax() < 2000000.0, "large stage uses a bounded clipping range");
    require(largeClip.GetMax() / largeClip.GetMin() < 1000.0, "large stage retains useful depth precision");
    const GfMatrix4d largeView = largeUsdCamera.GetFrustum().ComputeViewMatrix();
    for (size_t corner = 0; corner < 8; ++corner) {
        const double depth = -largeView.Transform(largeBounds.GetRange().GetCorner(corner))[2];
        if (depth > 0.0)
            require(depth >= largeClip.GetMin() && depth <= largeClip.GetMax(),
                    "large stage bounds remain between adaptive clipping planes");
    }

    require(changes > 0, "camera mutations emit change notifications");
}

void
cameraLiveSceneClippingApi()
{
    ViewCamera camera(1.5, 40.0);
    const GfBBox3d framing(GfRange3d(GfVec3d(-23, -3, -3), GfVec3d(23, 3, 3)));
    camera.setBoundingBox(framing);
    camera.setCameraUp(ViewCamera::Z);
    camera.setCameraDistance(350);
    camera.setCameraView(ViewCamera::FrontView);
    camera.tumble(30, 0);
    const GfRange3d expanded(GfVec3d(-103, -3, -3), GfVec3d(-17, 3, 3));
    const auto before = camera.camera();
    const auto view = before.GetFrustum().ComputeViewMatrix();
    double farthest = 0;
    for (size_t corner = 0; corner < 8; ++corner)
        farthest = std::max(farthest, -view.Transform(expanded.GetCorner(corner))[2]);
    require(farthest > before.GetClippingRange().GetMax(), "stale framing bounds reproduce the clipping failure");
    const auto focus = camera.focusPoint();
    const auto distance = camera.cameraDistance();
    camera.setSceneRange(expanded);
    require(camera.boundingBox() == framing && camera.focusPoint() == focus && camera.cameraDistance() == distance,
            "current clipping bounds do not change framing, focus or zoom");
    require(camera.camera().GetTransform() == before.GetTransform(), "updating clipping does not move the camera");
    for (const auto mode : { ViewCamera::FieldOfView, ViewCamera::Orthographic, ViewCamera::Physical }) {
        camera.setProjectionMode(mode);
        for (int angle = 0; angle < 360; angle += 15) {
            camera.setAxisRoll(angle);
            const auto usdCamera = camera.camera();
            const auto matrix = usdCamera.GetFrustum().ComputeViewMatrix();
            for (size_t corner = 0; corner < 8; ++corner) {
                const double depth = -matrix.Transform(expanded.GetCorner(corner))[2];
                if (depth > 0)
                    require(depth >= usdCamera.GetClippingRange().GetMin()
                                && depth <= usdCamera.GetClippingRange().GetMax(),
                            "all current document corners survive a complete orbit");
            }
        }
    }
    camera.setFarClipping(100);
    require(camera.camera().GetClippingRange().GetMax() <= 100, "explicit far clipping remains an intentional limit");
}

void
cameraPreviewClippingApi()
{
    ViewCamera camera(1.5, 40.0);
    const GfRange3d scene(GfVec3d(-2), GfVec3d(2));
    camera.setBoundingBox(GfBBox3d(scene));
    camera.setSceneRange(scene);
    camera.setCameraDistance(20);
    const auto original = camera.camera();
    const auto focus = camera.focusPoint();
    int notifications = 0;
    QObject::connect(&camera, &ViewCamera::cameraChanged, [&notifications](const GfCamera&) { ++notifications; });
    const auto cameraWorld = original.GetTransform();
    const GfVec3d away = cameraWorld.TransformDir(GfVec3d(0, 0, -1000));
    const GfRange3d preview = GfBBox3d(scene, GfMatrix4d(1).SetTranslate(away)).ComputeAlignedRange();
    const auto view = original.GetFrustum().ComputeViewMatrix();
    require(-view.Transform(preview.GetMidpoint())[2] > original.GetClippingRange().GetMax(),
            "preview moves behind the original far plane");
    camera.setClippingPreviewRange(preview);
    const auto expanded = camera.camera();
    for (size_t corner = 0; corner < 8; ++corner) {
        const auto depth = -view.Transform(preview.GetCorner(corner))[2];
        require(depth < expanded.GetClippingRange().GetMax(), "all preview corners remain before the far plane");
    }
    require(camera.clippingSceneRange() == scene && camera.boundingBox() == GfBBox3d(scene)
                && camera.focusPoint() == focus && camera.cameraDistance() == 20
                && expanded.GetTransform() == original.GetTransform(),
            "preview never changes document bounds, framing or navigation");
    require(notifications == 0, "clipping previews do not emit navigation signals or dirty view state");
    camera.setClippingPreviewRange(GfRange3d());
    require(camera.camera().GetClippingRange() == original.GetClippingRange(),
            "clearing preview restores adaptive clip");
    camera.setFarClipping(100);
    camera.setClippingPreviewRange(preview);
    require(camera.camera().GetClippingRange().GetMax() <= 100, "preview respects the explicit far limit");
    camera.resetView();
    camera.setFarClipping(2000000);
    require(camera.camera().GetClippingRange().GetMax() < 1000, "reset discards transient clipping bounds");
}

void
sessionGeometryBoundsNotificationsApi()
{
    Session current;
    require(current.newStage(), "new changing scene bounds fixture");
    const auto stage = current.stage();
    auto sphere = UsdGeomSphere::Define(stage, SdfPath("/World/Sphere"));
    auto move = sphere.AddTranslateOp();
    move.Set(GfVec3d(20, 0, 0));
    sphere.GetRadiusAttr().Set(3.0);
    drainWorkers();
    int updates = 0;
    GfBBox3d notified;
    QObject::connect(&current, &Session::boundingBoxChanged, &current, [&](const GfBBox3d& box) {
        ++updates;
        notified = box;
    });
    move.Set(GfVec3d(-100, 0, 0));
    drainWorkers();
    require(updates > 0 && notified.ComputeAlignedRange().GetMin()[0] <= -103,
            "transform value changes notify views of current scene bounds");
    updates = 0;
    sphere.GetRadiusAttr().Set(8.0);
    drainWorkers();
    require(updates > 0 && notified.ComputeAlignedRange().GetMin()[0] <= -108,
            "primitive dimensions notify views of expanded geometry bounds");
}

void
viewportPurposeStateApi()
{
    QTemporaryDir dir;
    Session current;
    require(current.newStage(), "new purpose state stage");
    const auto state = current.viewState();
    require(state->showGuides() && state->showProxy() && state->showRender(),
            "all viewport purposes are enabled by default");
    int changes = 0;
    QObject::connect(state, &ViewState::purposesChanged, state, [&]() { ++changes; });
    state->setShowGuides(false);
    state->setShowGuides(false);
    state->setShowProxy(false);
    state->setShowRender(false);
    require(changes == 3, "purpose setters emit only for changed values");
    const QString filename = dir.filePath("purpose.session");
    require(current.saveState(filename), "save purpose state");
    state->setShowGuides(true);
    state->setShowProxy(true);
    state->setShowRender(true);
    require(current.loadState(filename), "reload purpose state");
    require(!state->showGuides() && !state->showProxy() && !state->showRender(), "purpose state restored");
}

void
viewStateApi()
{
    ViewState state;
    require(state.viewCamera() != nullptr, "view state exposes the Default camera");

    int backgroundChanges = 0;
    QObject::connect(&state, &ViewState::backgroundColorChanged, &state, [&](const QColor&) { ++backgroundChanges; });

    const QColor background(12, 34, 56, 255);
    const QColor grid(70, 80, 90, 255);
    state.setBackgroundColor(background);
    state.setGridColor(grid);
    state.setGridEnabled(false);
    require(state.backgroundColor() == background && state.gridColor() == grid && !state.gridEnabled(),
            "view presentation roundtrip");

    state.setMaterialMode(ViewState::Clay);
    require(state.materialMode() == ViewState::Clay, "material mode roundtrip");
    state.setOverrideMaterial(SdfPath("/Stageviz/Materials/Override"));
    require(state.overrideMaterial() == SdfPath("/Stageviz/Materials/Override")
                && state.materialMode() == ViewState::Override,
            "override material activates override mode");
    state.setOverrideMaterial(SdfPath());
    require(state.overrideMaterial().IsEmpty() && state.materialMode() == ViewState::All,
            "clearing override material restores all materials");

    state.setDefaultCameraLightEnabled(false);
    state.setDefaultDomeLightEnabled(true);
    state.setDomeLightTexture("  environment.exr  ");
    state.setDomeLightCameraVisibility(true);
    state.setSceneLightsEnabled(false);
    state.setSceneMaterialsEnabled(false);
    state.setDoubleSidedMode(ViewState::DoubleSided);
    require(!state.defaultCameraLightEnabled() && state.defaultDomeLightEnabled(), "view light toggles roundtrip");
    require(state.domeLightTexture() == "environment.exr" && state.domeLightCameraVisibility(),
            "dome settings roundtrip");
    require(!state.sceneLightsEnabled() && !state.sceneMaterialsEnabled(), "scene rendering toggles roundtrip");
    require(state.doubleSidedMode() == ViewState::DoubleSided, "double-sided mode roundtrip");

    state.setRenderMode(ViewState::Wireframe);
    state.setComplexityLevel(ViewState::VeryHigh);
    state.setRendererAov("depth");
    state.setSceneStatsEnabled(false);
    state.setPerformanceStatsEnabled(true);
    state.setCameraAxisEnabled(false);
    require(state.renderMode() == ViewState::Wireframe && state.complexityLevel() == ViewState::VeryHigh,
            "render state roundtrip");
    require(state.rendererAov() == "depth", "renderer AOV roundtrip");
    require(!state.sceneStatsEnabled() && state.performanceStatsEnabled() && !state.cameraAxisEnabled(),
            "HUD state roundtrip");
    require(backgroundChanges == 1, "view state suppresses duplicate background notifications");
    state.setBackgroundColor(background);
    require(backgroundChanges == 1, "identical view state value does not re-emit");
}

void
sessionCoreApi()
{
    Session session;
    require(session.stageLock() != nullptr && session.auxiliaryLock() != nullptr, "session exposes locks");
    require(session.commandStack() != nullptr && session.selectionList() != nullptr && session.viewState() != nullptr,
            "session exposes shared subsystems");

    int stageChanges = 0;
    int redraws = 0;
    int statusChanges = 0;
    int maskChanges = 0;
    int stageUpChanges = 0;
    int primChanges = 0;
    stageviz::NoticeBatch lastPrimBatch;
    QObject::connect(&session, &Session::primsChanged, &session, [&](const stageviz::NoticeBatch& batch) {
        ++primChanges;
        lastPrimBatch = batch;
    });
    QObject::connect(&session, &Session::stageChanged, &session,
                     [&](UsdStageRefPtr, Session::LoadPolicy, Session::StageStatus) { ++stageChanges; });
    QObject::connect(&session, &Session::redrawRequested, &session, [&]() { ++redraws; });
    QObject::connect(&session, &Session::notifyStatusChanged, &session,
                     [&](Session::Notify::Status, const QString&, const QString&) { ++statusChanges; });
    QObject::connect(&session, &Session::maskChanged, &session, [&](const QList<SdfPath>&) { ++maskChanges; });
    QObject::connect(&session, &Session::stageUpChanged, &session, [&](Session::StageUp) { ++stageUpChanges; });

    require(session.newStage(Session::None), "session newStage none");
    require(session.isLoaded() && session.stage() && session.stageUnsafe(), "session stage accessors");
    require(session.loadPolicy() == Session::None, "session load policy retained");
    require(session.auxiliary() && session.auxiliaryUnsafe(), "session auxiliary stage accessors");
    require(session.stage() != session.auxiliary(), "document and auxiliary stages are separate");
    require(session.filename().isEmpty(), "new anonymous stage has no filename");

    session.stage()->DefinePrim(SdfPath("/World"), TfToken("Xform"));
    session.setMask({ SdfPath("/World") });
    require(session.mask() == QList<SdfPath>({ SdfPath("/World") }), "session mask roundtrip");
    session.setStageUp(Session::Y);
    require(session.stageUp() == Session::Y && session.viewState()->viewCamera()->cameraUp() == ViewCamera::Y,
            "session stage-up synchronizes camera");
    session.setStageUp(Session::Z);
    require(session.stageUp() == Session::Z && session.viewState()->viewCamera()->cameraUp() == ViewCamera::Z,
            "session stage-up restores z");

    session.setPrimsUpdate(Session::Deferred);
    require(session.primsUpdate() == Session::Deferred, "session deferred prim mode roundtrip");
    session.stage()->DefinePrim(SdfPath("/World/Deferred"));
    session.setPrimsUpdate(Session::Immediate);
    require(session.primsUpdate() == Session::Immediate, "session immediate prim mode roundtrip");

    const UsdGeomXform deferredXform = UsdGeomXform::Define(session.stage(), SdfPath("/World/DeferredCompact"));
    UsdGeomXformOp deferredOp = deferredXform.AddTransformOp();
    deferredOp.Set(GfMatrix4d(1.0));
    drainWorkers();

    const int primChangesBeforeCompact = primChanges;
    session.setPrimsUpdate(Session::Deferred);
    for (int i = 0; i < 32; ++i) {
        GfMatrix4d matrix(1.0);
        matrix.SetTranslate(GfVec3d(double(i + 1), 0.0, 0.0));
        deferredOp.Set(matrix);
    }
    require(primChanges == primChangesBeforeCompact, "deferred prim edits do not emit immediately");
    session.setPrimsUpdate(Session::Immediate);
    require(primChanges == primChangesBeforeCompact + 1, "restoring immediate prim updates emits one signal");
    require(lastPrimBatch.entries.size() == 1, "deferred repeated info-only notices are compacted by path");
    require(lastPrimBatch.entries.first().changedInfoOnly, "compacted deferred transform notice remains info-only");

    session.notifyRedraw();
    session.notifyStatus(Session::Notify::Status::Warning, "warning", "details");
    require(redraws == 1 && statusChanges == 1, "session explicit notifications emitted");

    int progressBegin = 0;
    int progressEnd = 0;
    int progressUpdates = 0;
    QObject::connect(&session, &Session::progressBlockChanged, &session,
                     [&](const QString&, Session::ProgressMode mode) {
                         if (mode == Session::Running)
                             ++progressBegin;
                         else
                             ++progressEnd;
                     });
    QObject::connect(&session, &Session::progressNotifyChanged, &session,
                     [&](const Session::Notify&, size_t, size_t) { ++progressUpdates; });
    session.beginProgressBlock("test", 2);
    session.updateProgressNotify(Session::Notify("one"), 1);
    session.cancelProgressBlock();
    require(session.isProgressBlockCancelled(), "session progress cancellation roundtrip");
    session.endProgressBlock();
    require(progressBegin == 1 && progressEnd == 1 && progressUpdates == 1, "session progress signals emitted");
    require(stageChanges >= 1 && maskChanges >= 1 && stageUpChanges >= 2, "session state signals emitted");
}

void
httpCacheApi()
{
    const QString root = qEnvironmentVariable("STAGEVIZ_TEST_HTTP_ROOT");
    const QString directory = qEnvironmentVariable("STAGEVIZ_TEST_HTTP_CACHE");
    require(!root.isEmpty() && !directory.isEmpty(), "external HTTP cache fixture configured");
    require(stageviz::http::registerResolver(), "HTTP resolver registered before Session");
    stageviz::Session session;
    auto& resolver = ArGetResolver();
    const auto initial = session.httpCacheSettings();
    require(initial.value("temporary").toBool() && QDir(initial.value("directory").toString()).exists(),
            "default cache reports actual temporary folder");
    require(session.setHttpCacheSettings({ { "directory", directory }, { "maxBytes", 0 } }),
            "persistent folder configured");
    const auto pathFor = [&](const QString& name) {
        return QDir(directory).filePath(
            "stageviz-http-"
            + QString::fromLatin1(QCryptographicHash::hash((root + name).toUtf8(), QCryptographicHash::Sha256).toHex()));
    };
    writeFile(QDir(directory).filePath("unrelated.txt"), "not a cache file");
    writeFile(QDir(directory).filePath(QString(64, 'a')), "unrelated hash-named file");
    auto asset = resolver.OpenAsset(resolver.Resolve((root + "/data.bin").toStdString()));
    require(asset && asset->GetSize() == 256 * 1024, "cached body available");
    auto buffer = asset->GetBuffer();
    require(session.setHttpCacheSettings({ { "maxBytes", 1 } }), "cache target can be reduced");
    require(session.clearHttpCache() && QFileInfo::exists(pathFor("/data.bin")), "leased assets survive clearing");
    asset.reset();
    require(session.clearHttpCache() && QFileInfo::exists(pathFor("/data.bin")),
            "mapped buffers retain the cache lease");
    require(buffer.get()[1] == 1, "mapped bytes remain intact under eviction");
    buffer.reset();
    require(session.clearHttpCache() && session.httpCacheSettings().value("usedBytes").toULongLong() == 0,
            "unused cache bodies are removed");
    require(QFileInfo::exists(QDir(directory).filePath("unrelated.txt"))
                && QFileInfo::exists(QDir(directory).filePath(QString(64, 'a'))),
            "unrelated files are retained");
    require(session.setHttpCacheSettings({ { "maxBytes", 2 * 256 * 1024 } }), "two-body LRU target");
    resolver.Resolve((root + "/lru_a.bin").toStdString());
    QThread::msleep(5);
    resolver.Resolve((root + "/lru_b.bin").toStdString());
    QThread::msleep(5);
    resolver.Resolve((root + "/lru_a.bin").toStdString());
    QThread::msleep(5);
    resolver.Resolve((root + "/lru_c.bin").toStdString());
    require(QFileInfo::exists(pathFor("/lru_a.bin")) && !QFileInfo::exists(pathFor("/lru_b.bin"))
                && QFileInfo::exists(pathFor("/lru_c.bin")),
            "least recently used body evicted");
    require(session.clearHttpCache(), "clear LRU fixtures");
    require(session.setHttpCacheSettings({ { "maxBytes", 0 } }), "unlimited cache target");
    const auto noStore = (root + "/nostore.bin").toStdString();
    auto ephemeral = resolver.OpenAsset(ArResolvedPath(noStore));
    require(ephemeral && QFileInfo::exists(pathFor("/nostore.bin")), "no-store supports active readers");
    require(!QFileInfo::exists(pathFor("/nostore.bin") + ".json"), "no-store validators are not persisted");
    auto ephemeralBuffer = ephemeral->GetBuffer();
    ephemeral.reset();
    require(QFileInfo::exists(pathFor("/nostore.bin")), "no-store mapped buffer retains its lease");
    ephemeralBuffer.reset();
    require(!QFileInfo::exists(pathFor("/nostore.bin")), "no-store body removed after final reader");
    for (int repeat = 0; repeat < 3; ++repeat)
        require(!resolver.Resolve((root + "/revalidate.bin").toStdString()).empty(),
                "no-cache policy retained across 304");
    resolver.Resolve((root + "/corrupt.bin").toStdString());
    {
        QFile file(pathFor("/corrupt.bin"));
        require(file.open(QIODevice::ReadWrite) && file.write("bad", 3) == 3, "corrupt bytes without changing size");
    }
    require(session.setHttpCacheSettings({ { "directory", "" } }), "return to temporary storage");
    require(session.httpCacheSettings().value("temporary").toBool(), "temporary mode restored");
    require(session.setHttpCacheSettings({ { "directory", directory } }), "reopen disk cache");
    auto repaired = resolver.OpenAsset(resolver.Resolve((root + "/corrupt.bin").toStdString()));
    char first = -1;
    require(repaired && repaired->Read(&first, 1, 0) == 1 && first == 0,
            "SHA-256 rejects and repairs corrupt cached data");
    const auto before = session.httpCacheSettings().value("directory");
    require(!session.setHttpCacheSettings({ { "directory", QDir(directory).filePath("unrelated.txt") } })
                && session.httpCacheSettings().value("directory") == before,
            "invalid cache path preserves configuration");
    require(!session.setHttpCacheSettings({ { "maxBytes", -1 } }), "negative byte budget rejected");
    require(session.setHttpCacheSettings({ { "directory", QDir(directory).filePath("persistent") } }),
            "cross-process cache configured");
    require(!resolver.Resolve((root + "/persist.bin").toStdString()).empty(), "persistent body downloaded");
}

void
httpCacheReuseApi()
{
    require(stageviz::http::registerResolver(), "HTTP resolver registered");
    const QString directory = qEnvironmentVariable("STAGEVIZ_TEST_HTTP_CACHE") + "/persistent";
    stageviz::Session session;
    require(session.setHttpCacheSettings({ { "directory", directory }, { "maxBytes", 0 } }),
            "existing persistent cache selected");
    const auto path = ArGetResolver().Resolve(
        (qEnvironmentVariable("STAGEVIZ_TEST_HTTP_ROOT") + "/persist.bin").toStdString());
    const auto asset = ArGetResolver().OpenAsset(path);
    require(asset && asset->GetSize() == 256 * 1024, "cross-process HTTP cache hit");
}

void
httpResolverApi()
{
    const std::string root = qEnvironmentVariable("STAGEVIZ_TEST_HTTP_ROOT").toStdString();
    require(!root.empty(), "external HTTP fixture configured");
    require(stageviz::http::registerResolver(), "built-in HTTP metadata registered");
    ArResolver& resolver = ArGetResolver();
    const std::string world = root + "/assets/world.usda?local=1";
    require(resolver.GetExtension(world + "#fragment") == "usda", "URL extension excludes query and fragment");
    require(resolver.CreateIdentifier("../layers/base.usda", ArResolvedPath(world)) == root + "/layers/base.usda",
            "relative assets anchor to the URL directory");
    const auto resolved = resolver.Resolve(world);
    require(resolved.GetPathString() == world, "resolved paths retain HTTP identity");
    const auto asset = resolver.OpenAsset(resolved);
    require(asset && asset->GetSize() > 0 && asset->GetBuffer() && asset->GetFileUnsafe().first,
            "download supports USD buffers and filesystem-backed reads");
    char header[5];
    require(asset->Read(header, 5, 0) == 5 && std::string(header, 5) == "#usda", "HTTP byte reads");
    require(asset->Read(header, 1, asset->GetSize()) == 0, "HTTP asset end of file");
    require(resolver.GetModificationTimestamp(world, resolved).IsValid(), "conditional HTTP revalidation");
    const auto redirected = resolver.Resolve(root + "/redirect");
    require(redirected.GetPathString() == root + "/assets/world.usda?redirected=1",
            "redirect preserves final URL anchor");
    require(resolver.CreateIdentifier("models/component.usda", redirected) == root + "/assets/models/component.usda",
            "redirected layer children use the final directory");
    std::vector<std::future<bool>> readers;
    for (int i = 0; i < 8; ++i)
        readers.push_back(std::async(std::launch::async, [&]() {
            const auto path = resolver.Resolve(root + "/concurrent.bin");
            const auto data = resolver.OpenAsset(path);
            return data && data->GetSize() == 256 * 1024;
        }));
    for (auto& reader : readers)
        require(reader.get(), "concurrent HTTP readers share a complete download");
    bool timerFired = false;
    QTimer::singleShot(0, [&]() { timerFired = true; });
    require(!resolver.Resolve(root + "/slow.bin").empty(), "slow response downloaded");
    require(!timerFired, "synchronous network fetch does not reenter the caller's Qt event loop");
    QCoreApplication::processEvents();
    require(timerFired, "caller event processing still works after download");
    require(resolver.Resolve(root + "/missing").empty(), "HTTP 404 is unresolved");
    require(resolver.Resolve(root + "/partial").empty(), "truncated transfer is not published");
    require(resolver.Resolve(root + "/loop").empty(), "redirect loops are bounded");
    std::string whyNot;
    require(!resolver.CanWriteAssetToPath(resolved, &whyNot) && !whyNot.empty(), "HTTP authoring is read-only");
    require(resolver.ResolveForNewAsset(world).empty(), "HTTP cannot be a new write destination");
}

void
uriIdentifierApi()
{
    namespace formats = stageviz::fileformats;
    for (const QString& identifier :
         { QString("https://example.invalid/world.usda?local=1#scene"), QString("http://example.invalid/world.usda"),
           QString("omniverse://example.invalid/world.usdc") }) {
        require(formats::isRemoteIdentifier(identifier), "URI identified");
        require(formats::absoluteIdentifier(identifier) == identifier, "URI preserved verbatim");
        require(formats::isNative(identifier) && formats::supports(identifier), "URI format recognized");
        require(!formats::supports(identifier, true), "URI output is not advertised as writable");
        require(stageviz::stage::compositionAssetPath({}, identifier) == identifier.toStdString(),
                "URI composition asset path is preserved");
    }
    require(!formats::isRemoteIdentifier("C:/world.usda") && !formats::isRemoteIdentifier("C://world.usda"),
            "Windows drive prefixes are local paths");
    require(!formats::isRemoteIdentifier("folder/http://world.usda"), "scheme must begin the identifier");
    require(formats::absoluteIdentifier("world.usda") == QDir::current().absoluteFilePath("world.usda"),
            "local paths remain absolute");
    stageviz::Session session;
    require(session.newStage(), "URI save rejection fixture");
    require(!session.saveToFile("https://example.invalid/world.usda"), "URI stage save rejected");
    require(!session.copyToFile("https://example.invalid/world.usda"), "URI copy rejected");
    require(!session.flattenToFile("https://example.invalid/world.usda"), "URI flatten rejected");
}

void
usdzPackageExportApi()
{
    namespace formats = stageviz::fileformats;
    QTemporaryDir directory;
    require(directory.isValid(), "USDZ export fixture");
    const QString assets = directory.filePath("source");
    require(QDir().mkpath(assets), "create source assets");
    const QByteArray texture = QByteArray::fromBase64(
        "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+aUVcAAAAASUVORK5CYII=");
    require(QDir().mkpath(assets + "/RenderTextures"), "nested relative texture directory");
    writeFile(assets + "/RenderTextures/texture.png", texture);
    writeFile(assets + "/lookup.dat", "additional dependency");
    const auto library = UsdStage::CreateNew((assets + "/geometry.usda").toStdString());
    const auto cube = UsdGeomCube::Define(library, SdfPath("/Cube"));
    UsdGeomCube::Define(library, SdfPath("/Other"));
    const auto material = UsdShadeMaterial::Define(library, SdfPath("/Materials/Paint"));
    auto shader = UsdShadeShader::Define(library, SdfPath("/Materials/Paint/Texture"));
    shader.CreateIdAttr(VtValue(TfToken("UsdUVTexture")));
    shader.CreateInput(TfToken("file"), SdfValueTypeNames->Asset).Set(SdfAssetPath("RenderTextures/texture.png"));
    shader.GetPrim().CreateAttribute(TfToken("lookup"), SdfValueTypeNames->Asset).Set(SdfAssetPath("lookup.dat"));
    UsdShadeMaterialBindingAPI::Apply(cube.GetPrim()).Bind(material);
    require(library->GetRootLayer()->Save(), "save material library");
    const QString rootPath = assets + "/root.usda";
    {
        const auto root = UsdStage::CreateNew(rootPath.toStdString());
        root->GetRootLayer()->SetSubLayerPaths({ "geometry.usda" });
        require(root->GetRootLayer()->Save(), "save composition");
    }
    Session session;
    session.setPreserveState(false);
    require(session.loadFromFile(rootPath), "load package source");
    const auto stage = session.stage();
    stage->GetPrimAtPath(SdfPath("/Cube")).CreateAttribute(TfToken("unsaved"), SdfValueTypeNames->Int).Set(42);
    std::string before;
    stage->GetRootLayer()->ExportToString(&before);
    const auto selection = session.selectionList()->paths();
    const QString all = directory.filePath(QString::fromUtf8("all-å.usdz"));
    const QString selected = directory.filePath("selected.usdz");
    require(formats::exportFilters().contains("USDZ Package (*.usdz)"), "USDZ is an explicit export option");
    require(!formats::filters(true, true).contains("*.usdz"), "USDZ does not become an ordinary layer Save As");
    const QString anonymous = directory.filePath("anonymous-root.usdz");
    Session unsaved;
    unsaved.setPreserveState(false);
    require(unsaved.newStage(), "new anonymous package source");
    unsaved.stage()->GetRootLayer()->SetSubLayerPaths({ rootPath.toStdString() });
    require(unsaved.flattenToFile(anonymous), "anonymous root resolves textures through nested sublayers");
    require(session.flattenToFile(all), "export composed package with textures");
    require(session.flattenPathsToFile({ SdfPath("/Cube") }, selected),
            "export selected package with material dependency");
    require(session.stage() == stage && session.filename() == rootPath && session.selectionList()->paths() == selection,
            "package export preserves active document and selection");
    std::string after;
    stage->GetRootLayer()->ExportToString(&after);
    require(before == after && stage->GetRootLayer()->IsDirty(), "package export does not save or modify source");
    const auto bytes = [](const QString& file) {
        QFile input(file);
        require(input.open(QIODevice::ReadOnly), "read package bytes");
        return input.readAll();
    };
    const auto originalPackage = bytes(all);
    shader.GetInput(TfToken("file")).Set(SdfAssetPath("missing.png"));
    const QString partial = directory.filePath("missing-texture.usdz");
    require(session.flattenToFile(partial), "missing texture is skipped without failing package export");
    const auto partialStage = UsdStage::Open(partial.toStdString());
    require(partialStage && partialStage->GetPrimAtPath(SdfPath("/Cube")), "partial package remains readable");
    SdfAssetPath lookup;
    require(
        partialStage->GetPrimAtPath(SdfPath("/Materials/Paint/Texture")).GetAttribute(TfToken("lookup")).Get(&lookup),
        "other dependencies remain present");
    require(lookup.GetResolvedPath().find(".usdz[") != std::string::npos, "available dependency is still packaged");
    SdfAssetPath omitted;
    partialStage->GetPrimAtPath(SdfPath("/Materials/Paint/Texture")).GetAttribute(TfToken("inputs:file")).Get(&omitted);
    require(omitted.GetAssetPath().empty(), "missing asset reference is cleared only in the package");
    SdfAssetPath authored;
    shader.GetInput(TfToken("file")).Get(&authored);
    require(authored.GetAssetPath() == "missing.png", "source missing path remains repairable");
    require(bytes(all) == originalPackage, "partial export does not modify another package");
    require(QDir().rename(assets, directory.filePath("moved-source")), "move original dependencies away");
    for (const QString& filename : { all, selected, anonymous }) {
        const auto packaged = UsdStage::Open(filename.toStdString());
        require(packaged && packaged->GetPrimAtPath(SdfPath("/Cube")), "package reopens without source files");
        int value = 0;
        if (filename != anonymous)
            require(packaged->GetPrimAtPath(SdfPath("/Cube")).GetAttribute(TfToken("unsaved")).Get(&value)
                        && value == 42,
                    "package includes unsaved opinions");
        SdfAssetPath file;
        require(UsdShadeShader(packaged->GetPrimAtPath(SdfPath("/Materials/Paint/Texture")))
                    .GetInput(TfToken("file"))
                    .Get(&file),
                "packaged texture input");
        require(file.GetResolvedPath().find(".usdz[") != std::string::npos, "texture resolves inside package");
        const auto asset = ArGetResolver().OpenAsset(ArResolvedPath(file.GetResolvedPath()));
        require(asset && QByteArray(asset->GetBuffer().get(), static_cast<int>(asset->GetSize())) == texture,
                "packaged texture bytes preserved");
        require(bool(UsdShadeMaterialBindingAPI(packaged->GetPrimAtPath(SdfPath("/Cube"))).ComputeBoundMaterial()),
                "packaged material binding preserved");
        if (filename == selected)
            require(!packaged->GetPrimAtPath(SdfPath("/Other")), "selected export omits unrelated geometry");
    }
}

void
usdFileFormatDiscoveryApi()
{
    namespace formats = stageviz::fileformats;
    QTemporaryDir directory;
    require(directory.isValid(), "USD format metadata directory");
    writeFile(directory.filePath("plugInfo.json"), R"json({
        "Plugins": [{
            "Type": "resource", "Name": "stageviz_sdf_format_test", "Root": ".", "ResourcePath": ".",
            "Info": { "Types": {
                "StagevizTestReadOnlySdfFormat": {
                    "bases": ["SdfFileFormat"], "extensions": ["svsdfread"],
                    "formatId": "stageviz_read_fixture", "target": "usd", "primary": true,
                    "supportsReading": true, "supportsWriting": false, "supportsEditing": false
                },
                "StagevizTestWriteOnlySdfFormat": {
                    "bases": ["SdfFileFormat"], "extensions": ["svsdfwrite"],
                    "formatId": "stageviz_write_fixture", "target": "usd", "primary": true,
                    "supportsReading": false, "supportsWriting": true, "supportsEditing": false
                }
            }}
        }]
    })json");
    const auto registered = PlugRegistry::GetInstance().RegisterPlugins(
        directory.filePath("plugInfo.json").toStdString());
    require(!registered.empty(), "USD plugin metadata registered");
    require(SdfFileFormat::FindAllFileFormatExtensions().count("svsdfread") != 0, "SDK discovers fixture extension");
    require(formats::isNative("scene.svsdfread") && formats::isNative("scene.SVSDFWRITE"),
            "all registered USD extensions recognized");
    require(formats::supports("scene.svsdfread") && !formats::supports("scene.svsdfread", true),
            "native read-only capability respected");
    require(!formats::supports("scene.svsdfwrite") && formats::supports("scene.svsdfwrite", true),
            "native write-only capability respected");
    const QString reading = formats::filters(false, true);
    const QString writing = formats::filters(true, true);
    require(reading.contains("*.svsdfread") && !reading.contains("*.svsdfwrite"),
            "native open/reference filters use read metadata");
    require(writing.contains("*.svsdfwrite") && !writing.contains("*.svsdfread"),
            "native save/export filters use write metadata");
    require(formats::supports("scene.usdz", true) == SdfFileFormat::FormatSupportsWriting("usdz"),
            "package format write capability follows USD metadata");
    require(!formats::defaultExtension().isEmpty() && !formats::defaultExtension(true).isEmpty(),
            "default output extensions come from registered USD formats");
    formats::Format adapter;
    adapter.name = "Stageviz adapter fixture";
    adapter.extensions = { "svadapter" };
    adapter.loader = [](const QString&, const std::any&) { return UsdStage::CreateInMemory(); };
    formats::registerFormat(adapter);
    require(formats::filters().contains("*.svadapter") && !formats::filters(false, true).contains("*.svadapter"),
            "native-only composition dialogs exclude Stageviz converters");
    for (const QString& extension : { QString("svsdfread"), QString("svsdfwrite") }) {
        formats::Format conflict = adapter;
        conflict.name = "Conflicting native extension";
        conflict.extensions = { extension };
        bool rejected = false;
        try {
            formats::registerFormat(conflict);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        require(rejected, "Stageviz adapters cannot replace registered USD extensions");
    }
    formats::unregisterFormat(adapter.name);
}

void
fileInputPathsApi()
{
    namespace formats = stageviz::fileformats;
    QTemporaryDir directory;
    require(directory.isValid(), "input path fixture directory");
    int loads = 0;
    int dialogs = 0;
    QString loadedPath;
    formats::Format format;
    format.name = "Input path fixture";
    format.extensions = { "svpath" };
    format.settings = [&](const QString&, const QString&) -> std::optional<std::any> {
        ++dialogs;
        return std::any();
    };
    format.loader = [&](const QString& path, const std::any&) {
        ++loads;
        loadedPath = path;
        auto stage = UsdStage::CreateInMemory();
        UsdGeomCube::Define(stage, SdfPath("/Imported"));
        return stage;
    };
    formats::registerFormat(format);
    Session current;
    require(current.newStage(), "input path destination");
    auto keep = stageviz::newPrimPath(SdfPath("/"), "Keep", TfToken("Xform"));
    executeCommand(keep, current);
    const auto original = current.stage();
    const auto selection = current.selectionList()->paths();
    QString error;
    QObject::connect(&current, &Session::notifyStatusChanged, &current,
                     [&](Session::Notify::Status status, const QString& message, const QString&) {
                         if (status == Session::Notify::Status::Error)
                             error = message;
                     });
    for (const QString& name : { QString("hello.usd"), QString("hello.svpath") }) {
        const QString folder = directory.filePath(name);
        require(QDir().mkpath(folder), "extension-named directory");
        const QString child = QDir(folder).filePath(name);
        if (name.endsWith(".usd")) {
            auto fixture = UsdStage::CreateNew(child.toStdString());
            UsdGeomCube::Define(fixture, SdfPath("/Native"));
            require(fixture->GetRootLayer()->Save(), "save same-named inner USD file");
        }
        else
            writeFile(child, "synthetic converter input");
        bool rejected = false;
        try {
            formats::read(folder, true);
        } catch (const std::runtime_error& failure) {
            rejected = QString::fromUtf8(failure.what()).contains("Input path is a directory:");
        }
        require(rejected, "native and converted directory reads report the file type");
        require(!current.loadFromFile(folder, Session::All, true), "Session rejects directory inputs");
        require(error.contains("Input path is a directory:") && error.contains(folder),
                "Session reports the directory with its full path");
        require(current.stage() == original && current.selectionList()->paths() == selection,
                "rejected directory retains document and selection");
        require(loads == 0 && dialogs == 0, "directories never reach converter options or loader");
        require(bool(formats::read(child)), "same-named inner regular file remains readable");
        loads = 0;
    }
    const QString unicodeFolder = directory.filePath(QString::fromUtf8("parent \xC3\xA4 # %20.svpath"));
    require(QDir().mkpath(unicodeFolder), "Unicode extension-named parent directory");
    const QString unicodeFile = QDir(unicodeFolder).filePath(QString::fromUtf8("part \xE4\xB8\xAD %23.svpath"));
    writeFile(unicodeFile, "synthetic Unicode fixture");
    require(bool(formats::read(unicodeFile)), "Unicode file imports");
    require(loadedPath == QFileInfo(unicodeFile).canonicalFilePath(),
            "loader receives complete canonical Unicode path");
    bool missing = false;
    try {
        formats::read(directory.filePath("missing.svpath"));
    } catch (const std::runtime_error& failure) {
        missing = QString::fromUtf8(failure.what()).contains("Input file does not exist:");
    }
    require(missing, "missing-file errors remain distinct from directory errors");
    formats::unregisterFormat(format.name);
}

void
fileFormatRegistryApi()
{
    namespace formats = stageviz::fileformats;
    QTemporaryDir directory;
    require(directory.isValid(), "native converter fixture directory");
    formats::clear();
    const QString source = directory.filePath("source.nativeformat");
    writeFile(source, "synthetic external geometry");
    int loads = 0;
    int saves = 0;
    int dialogs = 0;
    bool cancel = false;
    bool fail = false;
    UsdStageRefPtr providerStage;
    UsdStageRefPtr saverStage;
    formats::Format format;
    format.name = "Native fixture";
    format.extensions = { ".NATIVEFORMAT", "nativeformat" };
    format.settings = [&](const QString&, const QString&) -> std::optional<std::any> {
        ++dialogs;
        if (cancel)
            return std::nullopt;
        return std::any(7);
    };
    format.loader = [&](const QString&, const std::any& options) -> UsdStageRefPtr {
        ++loads;
        if (options.has_value())
            require(std::any_cast<int>(options) == 7, "native options cross conversion boundary");
        if (fail)
            throw std::runtime_error("intentional native loader failure");
        const auto stage = UsdStage::CreateInMemory();
        UsdGeomCube::Define(stage, SdfPath("/NativeCube"));
        providerStage = stage;
        return stage;
    };
    format.saver = [&](const UsdStageRefPtr& input, const QString& output, const std::any&) {
        ++saves;
        saverStage = input;
        require(input && input->GetRootLayer()->IsAnonymous(), "native saver receives in-memory USD");
        input->DefinePrim(SdfPath("/SaverEdit"));
        writeFile(output, "converted geometry");
        if (fail)
            throw std::runtime_error("intentional native saver failure");
    };
    formats::registerFormat(format);
    require(formats::formats().size() == 1 && formats::formats().first().extensions == QStringList { "nativeformat" },
            "native registry normalizes and deduplicates extensions");
    require(formats::supports(source) && formats::supports(source, true), "native capabilities");
    require(formats::filters().contains("Native fixture (*.nativeformat)"), "native dialog filters");
    bool duplicateRejected = false;
    try {
        formats::registerFormat(format);
    } catch (const std::invalid_argument&) {
        duplicateRejected = true;
    }
    require(duplicateRejected, "native duplicate registration rejected");
    formats::Format reserved = format;
    reserved.name = "Reserved";
    reserved.extensions = { "usd" };
    bool reservedRejected = false;
    try {
        formats::registerFormat(reserved);
    } catch (const std::invalid_argument&) {
        reservedRejected = true;
    }
    require(reservedRejected, "native USD extensions protected");
    const auto converted = formats::read(source);
    require(converted && converted->GetRootLayer()->IsAnonymous(), "native loader returns anonymous USD snapshot");
    require(bool(converted->GetPrimAtPath(SdfPath("/NativeCube"))), "native loader USD stage");
    providerStage->DefinePrim(SdfPath("/ProviderEdit"));
    require(!converted->GetPrimAtPath(SdfPath("/ProviderEdit")), "import detaches provider-owned stage data");
    require(dialogs == 0, "batch conversion skips settings");
    Session session;
    session.setPreserveState(false);
    require(session.loadFromFile(source), "Session imports a native registered converter without Python");
    require(session.filename().isEmpty() && session.stage()->GetRootLayer()->IsAnonymous(),
            "external import remains native USD document");
    const auto originalStage = session.stage();
    cancel = true;
    require(!session.loadFromFile(source, Session::All, true), "native options cancellation");
    require(session.stage() == originalStage, "cancellation retains document");
    cancel = false;
    fail = true;
    require(!session.loadFromFile(source), "native loader failure rejected");
    require(session.stage() == originalStage, "native converter failure retains document");
    fail = false;
    const QString destination = directory.filePath("result.nativeformat");
    writeFile(destination, "original");
    fail = true;
    bool failureReported = false;
    try {
        formats::write(converted, destination);
    } catch (const std::runtime_error&) {
        failureReported = true;
    }
    require(failureReported, "native saver failure propagated");
    QFile output(destination);
    require(output.open(QIODevice::ReadOnly) && output.readAll() == "original",
            "failed native saver retains destination");
    output.close();
    fail = false;
    require(formats::write(converted, destination, true), "native saver atomic publication");
    require(dialogs == 2 && saves == 2, "single-file operations invoke native settings");
    require(output.open(QIODevice::ReadOnly) && output.readAll() == "converted geometry", "native output published");
    output.close();
    int snapshots = 0;
    UsdStageRefPtr prepared;
    const auto prepareSnapshot = [&]() {
        require(dialogs == 4, "export settings accepted before snapshot creation");
        ++snapshots;
        prepared = formats::snapshot(converted);
        return prepared;
    };
    cancel = true;
    require(!formats::write(prepareSnapshot, destination, true), "deferred export cancellation");
    require(snapshots == 0 && saves == 2, "cancelled export skips snapshot and saver");
    require(output.open(QIODevice::ReadOnly) && output.readAll() == "converted geometry",
            "cancelled export retains destination");
    output.close();
    cancel = false;
    require(formats::write(prepareSnapshot, destination, true), "deferred export succeeds");
    require(snapshots == 1 && saves == 3 && saverStage == prepared,
            "saver receives the prepared snapshot without copying it again");
    require(!converted->GetPrimAtPath(SdfPath("/SaverEdit")), "deferred saver edits remain isolated");
    cancel = true;
    require(!formats::write(UsdStageRefPtr(), destination, true), "direct export cancels before snapshot validation");
    cancel = false;
    bool invalidSnapshotRejected = false;
    try {
        formats::write([]() { return UsdStageRefPtr(); }, destination);
    } catch (const std::runtime_error&) {
        invalidSnapshotRejected = true;
    }
    require(invalidSnapshotRejected && saves == 3, "invalid prepared snapshot never reaches saver");
    require(session.newStage(), "new stage for native format merge");
    stageviz::Command merge = stageviz::mergeStage(source);
    const int calls = loads;
    executeCommand(merge, session);
    require(bool(session.stage()->GetPrimAtPath(SdfPath("/NativeCube"))), "native converted merge");
    undoCommand(merge, session);
    require(!session.stage()->GetPrimAtPath(SdfPath("/NativeCube")), "native converted merge undo");
    executeCommand(merge, session);
    require(bool(session.stage()->GetPrimAtPath(SdfPath("/NativeCube"))) && loads == calls,
            "native converted merge redo reuses snapshot");
    require(formats::unregisterFormat(format.name) && !formats::supports(source), "native registration removed");
    require(bool(converted->GetPrimAtPath(SdfPath("/NativeCube"))), "unregister retains caller-owned stage snapshots");
    require(!converted->GetPrimAtPath(SdfPath("/SaverEdit")), "saver cannot mutate the supplied stage");
    require(QDir(directory.path()).entryList({ "*.usd", "*.usda", "*.usdc" }, QDir::Files).isEmpty(),
            "conversion creates no intermediate USD files");
    require(session.newStage(), "new stage for in-memory merge");
    stageviz::Command inMemory = stageviz::mergeStage(converted);
    converted->DefinePrim(SdfPath("/CallerEdit"));
    executeCommand(inMemory, session);
    require(bool(session.stage()->GetPrimAtPath(SdfPath("/NativeCube")))
                && !session.stage()->GetPrimAtPath(SdfPath("/CallerEdit")),
            "stage merge detaches caller-owned data");
    undoCommand(inMemory, session);
    executeCommand(inMemory, session);
    require(!session.stage()->GetPrimAtPath(SdfPath("/CallerEdit")), "in-memory merge redo retains its own snapshot");
    const char firstProvider = 0;
    const char secondProvider = 0;
    format.provider = &firstProvider;
    formats::registerFormat(format);
    formats::Format other = format;
    other.name = "Other native provider";
    other.extensions = { "othernativeformat" };
    other.provider = &secondProvider;
    formats::registerFormat(other);
    formats::unregisterProvider(&firstProvider);
    require(!formats::supports(source) && formats::supports("source.othernativeformat"),
            "provider shutdown preserves independent native registrations");
    formats::unregisterProvider(&secondProvider);
    require(formats::formats().isEmpty(), "provider registrations released");

    format.extensions.clear();
    format.readExtensions = QStringList { ".READFORMAT", "sharedformat", "readformat" };
    format.writeExtensions = QStringList { "writeformat", "sharedformat" };
    formats::registerFormat(format);
    const auto metadata = formats::formats().first();
    require(metadata.readExtensions == QStringList { "readformat", "sharedformat" }
                && metadata.writeExtensions == QStringList { "writeformat", "sharedformat" }
                && metadata.extensions == QStringList { "readformat", "sharedformat", "writeformat" },
            "directional capabilities normalize and expose their union");
    require(formats::supports("input.readformat") && !formats::supports("input.readformat", true)
                && !formats::supports("output.writeformat") && formats::supports("output.writeformat", true)
                && formats::supports("both.sharedformat") && formats::supports("both.sharedformat", true),
            "supports distinguishes each extension's capabilities");
    require(formats::filters().contains("Native fixture (*.readformat *.sharedformat)")
                && !formats::filters().contains("*.writeformat")
                && formats::exportFilters().contains("Native fixture (*.writeformat *.sharedformat)")
                && !formats::exportFilters().contains("*.readformat"),
            "Merge and Export filters use directional extension lists");
    const QString readOnly = directory.filePath("input.readformat");
    const QString writeOnly = directory.filePath("output.writeformat");
    writeFile(readOnly, "synthetic source");
    require(formats::write(formats::read(readOnly), writeOnly), "directional conversion dispatch");
    const int previousLoads = loads;
    const int previousSaves = saves;
    bool readRejected = false;
    bool writeRejected = false;
    try {
        formats::read(writeOnly);
    } catch (const std::invalid_argument&) {
        readRejected = true;
    }
    try {
        formats::write(converted, readOnly);
    } catch (const std::invalid_argument&) {
        writeRejected = true;
    }
    require(readRejected && writeRejected && loads == previousLoads && saves == previousSaves,
            "unsupported direction never invokes a callback");
    formats::unregisterFormat(format.name);
    format.readExtensions = QStringList();
    formats::registerFormat(format);
    require(!formats::formats().first().readable && !formats::supports(readOnly) && formats::supports(writeOnly, true),
            "explicit empty read extensions disable reading despite a loader");
    formats::unregisterFormat(format.name);
    format.saver = {};
    bool missingCallbackRejected = false;
    try {
        formats::registerFormat(format);
    } catch (const std::invalid_argument&) {
        missingCallbackRejected = true;
    }
    require(missingCallbackRejected && formats::formats().isEmpty(),
            "directional extensions require the matching callback");
}

void
sessionFileApi()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary directory");

    Session session;
    session.setPreserveState(false);
    require(session.newStage(), "new stage");
    session.stage()->DefinePrim(SdfPath("/World"), TfToken("Xform"));
    session.stage()->DefinePrim(SdfPath("/World/Part"), TfToken("Xform"));

    const QString source = dir.filePath("source.usda");
    require(session.saveToFile(source), "save source");
    require(session.filename() == source, "save sets filename");
    const auto memory = session.snapshot();
    require(memory && memory->GetRootLayer()->IsAnonymous(), "Session snapshot is in memory");
    memory->DefinePrim(SdfPath("/SnapshotOnly"));
    require(!session.stage()->GetPrimAtPath(SdfPath("/SnapshotOnly")), "Session snapshot is isolated");
    const auto selected = session.snapshotPaths({ SdfPath("/World/Part") });
    require(selected && selected->GetRootLayer()->IsAnonymous() && selected->GetPrimAtPath(SdfPath("/World/Part")),
            "Session snapshots selected content in memory");
    require(!session.snapshotPaths({}), "empty in-memory selection rejected");

    const QString copy = dir.filePath("copy.usda");
    require(session.copyToFile(copy), "copy root layer");
    require(session.filename() == source, "copy does not retarget session filename");
    require(bool(diskStage(copy)->GetPrimAtPath(SdfPath("/World/Part"))), "copy contains authored prim");

    const QString flattened = dir.filePath("flattened.usda");
    require(session.flattenToFile(flattened), "flatten whole stage");
    require(bool(diskStage(flattened)->GetPrimAtPath(SdfPath("/World/Part"))), "flatten contains composed prim");
    require(!session.flattenPathsToFile({}, dir.filePath("empty.usda")), "empty selection export rejected");

    session.stage()->DefinePrim(SdfPath("/Transient"));
    QList<Session::StageStatus> reloadStatuses;
    const auto reloadConnection = QObject::connect(&session, &Session::stageChanged, &session,
                                                   [&](UsdStageRefPtr, Session::LoadPolicy,
                                                       Session::StageStatus status) { reloadStatuses.append(status); });
    require(session.reload(), "reload current stage");
    QObject::disconnect(reloadConnection);
    require(reloadStatuses == QList<Session::StageStatus>({ Session::Closed, Session::Loaded }),
            "reload closes the old stage once before publishing its replacement");
    require(!session.stage()->GetPrimAtPath(SdfPath("/Transient")), "reload discards unsaved edit");
    require(bool(session.stage()->GetPrimAtPath(SdfPath("/World/Part"))), "reload restores saved content");

    require(session.close(), "close stage");
    require(!session.isLoaded() && !session.stage(), "close clears current stage");
    require(session.loadFromFile(source, Session::All), "load stage after close");
    require(session.isLoaded() && session.loadPolicy() == Session::All, "load restores stage and policy");
    const UsdStageRefPtr beforeFailure = session.stage();
    const QString filenameBeforeFailure = session.filename();
    require(!session.loadFromFile(dir.filePath("missing.usda")), "missing native file rejected");
    require(session.stage() == beforeFailure && session.filename() == filenameBeforeFailure,
            "failed native load retains the current document");
    require(!session.loadFromFile(dir.filePath("missing.unknownformat")), "unregistered external file rejected");
    require(session.stage() == beforeFailure && session.filename() == filenameBeforeFailure,
            "failed external conversion retains the current document");
}

void
sessionLayerColorsApi()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary layer colors directory");
    Session current;
    current.setPreserveState(false);
    require(current.newStage(), "new layer colors stage");
    const QString rootId = QString::fromStdString(current.stage()->GetRootLayer()->GetIdentifier());
    const auto child = SdfLayer::CreateNew(dir.filePath("child.usda").toStdString());
    require(bool(child), "create colored child layer");
    const QString childId = QString::fromStdString(child->GetIdentifier());
    current.stage()->GetRootLayer()->SetSubLayerPaths({ child->GetIdentifier() });
    const QColor red("#d04030");
    const QColor blue("#3060c0");
    std::string before;
    current.stage()->GetRootLayer()->ExportToString(&before);
    current.setLayerColor(rootId, red);
    current.setLayerColor(childId, blue);
    std::string after;
    current.stage()->GetRootLayer()->ExportToString(&after);
    require(before == after, "colors do not author USD content");
    require(current.layerColor(rootId) == red && current.layerColor(childId) == blue && current.isStateDirty(),
            "set per-layer colors in session state");
    const QString state = dir.filePath("colors.session");
    require(current.saveState(state), "save layer colors");
    require(!current.isStateDirty(), "saving state clears its dirty marker");
    current.setLayerColor(childId, QColor());
    require(!current.layerColor(childId).isValid(), "clear layer color");
    require(current.loadState(state) && current.layerColor(childId) == blue, "restore layer colors from state");
    const QString file = dir.filePath("saved.usda");
    require(current.saveToFile(file), "save anonymous root as file");
    require(current.layerColor(file) == red, "root color survives Save As");
    const QString childCopy = dir.filePath("child-copy.usda");
    require(current.saveLayerAs(childId, childCopy) && current.layerColor(childCopy) == blue,
            "sublayer color follows Save Layer As");
    require(current.saveState(state), "save retargeted layer colors");
    require(current.saveToFile(file), "save retargeted sublayer link");
    Session restored;
    restored.setPreserveState(false);
    require(restored.loadFromFile(file) && restored.loadState(state), "reopen colored stage and session");
    require(restored.layerColor(file) == red && restored.layerColor(childCopy) == blue,
            "layer colors survive closing and reopening");
    require(restored.newStage() && !restored.layerColor(childCopy).isValid(), "new document clears old layer colors");
}

void
sessionEditLayerApi()
{
    Session session;
    require(session.newStage(), "new stage");
    const auto stage = session.stage();
    const SdfLayerRefPtr child = SdfLayer::CreateAnonymous("child.usda");
    stage->GetRootLayer()->SetSubLayerPaths({ child->GetIdentifier() });

    require(session.setEditLayer(child), "set local sublayer edit target");
    stage->DefinePrim(SdfPath("/ChildAuthored"));
    require(bool(child->GetPrimAtPath(SdfPath("/ChildAuthored"))), "authoring lands in selected edit layer");
    require(session.setEditLayer(stage->GetRootLayer()), "restore root edit target");

    const SdfLayerRefPtr foreign = SdfLayer::CreateAnonymous("foreign.usda");
    require(!session.setEditLayer(foreign), "foreign layer rejected as edit target");
}

void
createSublayerReplaceApi()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary layer replacement directory");
    for (const QString& suffix : { QString("usd"), QString("usda"), QString("usdc") }) {
        for (bool cached : { false, true }) {
            Session session;
            require(session.newStage(), "new layer replacement stage");
            const auto stage = session.stage();
            const QString filename = dir.filePath(QString("layer-%1.%2").arg(cached).arg(suffix));
            SdfLayerRefPtr old = SdfLayer::CreateNew(filename.toStdString());
            SdfCreatePrimInLayer(old, SdfPath("/Old"))->SetSpecifier(SdfSpecifierDef);
            require(old->Save(), "save nonempty destination fixture");
            std::string before;
            old->ExportToString(&before);
            if (cached)
                stage->GetRootLayer()->SetSubLayerPaths({ old->GetIdentifier() });
            else
                old.Reset();
            const auto parentPaths = stage->GetRootLayer()->GetSubLayerPaths();
            auto command = stageviz::createSublayer(filename);
            executeCommand(command, session);
            const SdfLayerRefPtr created = SdfLayer::Find(filename.toStdString());
            require(created && stage->HasLocalLayer(created), "replacement destination is attached to the stage");
            require(!created->GetPrimAtPath(SdfPath("/Old")), "new layer replaces previous destination contents");
            const auto disk = SdfLayer::OpenAsAnonymous(filename.toStdString());
            require(disk && !disk->GetPrimAtPath(SdfPath("/Old")),
                    "empty replacement is persisted for every USD format");
            undoCommand(command, session);
            require(stage->GetRootLayer()->GetSubLayerPaths() == parentPaths, "undo restores previous layer arcs");
            if (cached) {
                std::string restored;
                old->ExportToString(&restored);
                require(restored == before && stage->GetPrimAtPath(SdfPath("/Old")),
                        "undo restores cached layer contents and composed prims");
            }
            executeCommand(command, session);
            require(stage->HasLocalLayer(created) && !created->GetPrimAtPath(SdfPath("/Old")),
                    "redo restores the empty layer and its attachment");
        }
    }
    Session session;
    const QString rootFile = dir.filePath("root.usda");
    require(session.newStage() && session.saveToFile(rootFile), "save root replacement rejection fixture");
    const auto root = session.stage()->GetRootLayer();
    SdfCreatePrimInLayer(root, SdfPath("/Keep"))->SetSpecifier(SdfSpecifierDef);
    require(root->Save(), "save prim to protect from self replacement");
    auto self = stageviz::createSublayer(rootFile);
    executeCommand(self, session);
    require(root->GetPrimAtPath(SdfPath("/Keep"))
                && SdfLayer::OpenAsAnonymous(rootFile.toStdString())->GetPrimAtPath(SdfPath("/Keep")),
            "creating a sublayer cannot overwrite its own parent or the stage root");
}

void
sessionLayerCommands()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary directory");

    const QString sublayerPath = dir.filePath("sublayer.usda");
    const SdfLayerRefPtr sublayer = SdfLayer::CreateNew(sublayerPath.toStdString());
    require(bool(sublayer), "create file-backed sublayer");
    require(sublayer->Save(), "save file-backed sublayer");

    Session session;
    require(session.newStage(), "new stage for layer commands");
    const UsdStageRefPtr stage = session.stage();
    stage->GetRootLayer()->SetSubLayerPaths({ sublayerPath.toStdString() });
    require(stage->HasLocalLayer(sublayer), "sublayer is composed before command tests");
    const QString identifier = QString::fromStdString(sublayer->GetIdentifier());
    int muteNoticeCount = 0;
    QStringList lastMutedIdentifiers;
    QStringList lastUnmutedIdentifiers;
    QObject::connect(&session, &Session::layerMutingChanged, &session,
                     [&](const QStringList& muted, const QStringList& unmuted) {
                         ++muteNoticeCount;
                         lastMutedIdentifiers = muted;
                         lastUnmutedIdentifiers = unmuted;
                     });

    require(!session.isStateDirty(), "new stage starts with clean preserved state");
    stageviz::Command mute = stageviz::setLayerMuted(identifier, true);
    executeCommand(mute, session);
    require(stage->IsLayerMuted(identifier.toStdString()), "mute command mutes layer");
    require(session.isStateDirty(), "mute command marks preserved session state dirty");
    require(muteNoticeCount == 1 && lastMutedIdentifiers.contains(identifier),
            "stage mute notice reaches Session subscribers");
    undoCommand(mute, session);
    require(!stage->IsLayerMuted(identifier.toStdString()), "undo unmutes layer");
    require(session.isStateDirty(), "undoing a mute remains dirty until session state is saved");
    require(muteNoticeCount == 2 && lastUnmutedIdentifiers.contains(identifier),
            "stage unmute notice reaches Session subscribers");
    require(session.saveState(dir.filePath("layers.session")), "save preserved layer state");
    require(!session.isStateDirty(), "saving preserved state clears its dirty marker");
    executeCommand(mute, session);
    require(stage->IsLayerMuted(identifier.toStdString()), "redo mutes layer");
    require(session.isStateDirty(), "redoing a mute marks preserved session state dirty again");

    stageviz::Command lock = stageviz::setLayerPermissionToEdit(identifier, false);
    executeCommand(lock, session);
    require(!sublayer->PermissionToEdit(), "permission command locks layer");
    undoCommand(lock, session);
    require(sublayer->PermissionToEdit(), "undo restores layer permission");
    executeCommand(lock, session);
    require(!sublayer->PermissionToEdit(), "redo locks layer");
}

void
sessionLayerBatchApi()
{
    Session current;
    require(current.newStage(), "new layer batch fixture");
    const auto stage = current.stage();
    const auto root = stage->GetRootLayer();
    const auto parent = SdfLayer::CreateAnonymous("batch-parent.usda");
    const auto child = SdfLayer::CreateAnonymous("batch-child.usda");
    const auto sibling = SdfLayer::CreateAnonymous("batch-sibling.usda");
    parent->SetSubLayerPaths({ child->GetIdentifier() });
    root->SetSubLayerPaths({ parent->GetIdentifier(), sibling->GetIdentifier() });
    const QString parentId = QString::fromStdString(parent->GetIdentifier());
    const QString childId = QString::fromStdString(child->GetIdentifier());
    const QString siblingId = QString::fromStdString(sibling->GetIdentifier());
    const QStringList ids { parentId, childId, siblingId, childId };
    child->SetPermissionToEdit(false);
    auto lock = stageviz::setLayersPermissionToEdit(ids, false);
    executeCommand(lock, current);
    require(!parent->PermissionToEdit() && !child->PermissionToEdit() && !sibling->PermissionToEdit(),
            "one batch locks all selected layers");
    undoCommand(lock, current);
    require(parent->PermissionToEdit() && !child->PermissionToEdit() && sibling->PermissionToEdit(),
            "one undo restores individual mixed permissions");
    executeCommand(lock, current);
    require(!parent->PermissionToEdit() && !sibling->PermissionToEdit(), "batch permission redo");
    undoCommand(lock, current);
    stage->MuteLayer(child->GetIdentifier());
    auto mute = stageviz::setLayersMuted(ids, true);
    executeCommand(mute, current);
    require(stage->IsLayerMuted(parent->GetIdentifier()) && stage->IsLayerMuted(child->GetIdentifier())
                && stage->IsLayerMuted(sibling->GetIdentifier()),
            "children mute before parents");
    undoCommand(mute, current);
    require(!stage->IsLayerMuted(parent->GetIdentifier()) && stage->IsLayerMuted(child->GetIdentifier())
                && !stage->IsLayerMuted(sibling->GetIdentifier()),
            "one undo restores mixed mute states");
    executeCommand(mute, current);
    auto unmute = stageviz::setLayersMuted(ids, false);
    executeCommand(unmute, current);
    require(stage->HasLocalLayer(child) && !stage->IsLayerMuted(child->GetIdentifier()),
            "batch unmute restores parent before child");
    undoCommand(unmute, current);
    require(stage->IsLayerMuted(parent->GetIdentifier()) && stage->IsLayerMuted(child->GetIdentifier()),
            "batch unmute undo restores muted subtree");
    executeCommand(unmute, current);
    const auto originalRoot = root->GetSubLayerPaths();
    const auto originalParent = parent->GetSubLayerPaths();
    auto remove = stageviz::removeLayers(ids);
    executeCommand(remove, current);
    require(root->GetSubLayerPaths().empty() && parent->GetSubLayerPaths().empty(),
            "batch removes selected parent, child and sibling arcs");
    undoCommand(remove, current);
    require(root->GetSubLayerPaths() == originalRoot && parent->GetSubLayerPaths() == originalParent
                && stage->HasLocalLayer(child),
            "one undo restores removed layer handles and exact sibling order");
    executeCommand(remove, current);
    require(root->GetSubLayerPaths().empty(), "batch removal redo");
    undoCommand(remove, current);
    child->SetPermissionToEdit(true);
}

void
sessionLayerUpdateApi()
{
    QTemporaryDir dir;
    require(dir.isValid(), "layer update temporary directory");
    const auto childPath = dir.filePath("child.usda");
    const auto parentPath = dir.filePath("parent.usda");
    const auto otherPath = dir.filePath("other.usda");
    writeFile(childPath, "#usda 1.0\ndef Sphere \"Child\" {}\n");
    writeFile(parentPath, "#usda 1.0\n(subLayers = [@child.usda@])\ndef Xform \"Before\" {}\n");
    writeFile(otherPath, "#usda 1.0\ndef Cube \"OtherBefore\" {}\n");
    Session current;
    require(current.newStage(), "new layer update fixture");
    const auto stage = current.stage();
    const auto root = stage->GetRootLayer();
    const auto parent = SdfLayer::FindOrOpen(parentPath.toStdString());
    const auto child = SdfLayer::FindOrOpen(childPath.toStdString());
    const auto other = SdfLayer::FindOrOpen(otherPath.toStdString());
    root->SetSubLayerPaths({ parent->GetIdentifier(), other->GetIdentifier() });
    stage->SetEditTarget(child);
    stage->DefinePrim(SdfPath("/Unsaved"));
    std::string beforeChild, beforeParent, beforeOther;
    child->ExportToString(&beforeChild);
    parent->ExportToString(&beforeParent);
    other->ExportToString(&beforeOther);
    writeFile(childPath, "#usda 1.0\ndef Sphere \"ChildUpdated\" {}\n");
    writeFile(parentPath, "#usda 1.0\ndef Xform \"After\" {}\n");
    writeFile(otherPath, "#usda 1.0\ndef Cube \"OtherAfter\" {}\n");
    auto update = stageviz::updateLayers({ parentPath, childPath, parentPath });
    executeCommand(update, current);
    require(stage->GetPrimAtPath(SdfPath("/After")) && !stage->GetPrimAtPath(SdfPath("/Before"))
                && !stage->GetPrimAtPath(SdfPath("/ChildUpdated")),
            "selected parent update removes its former sublayer arc");
    require(stage->GetEditTarget().GetLayer() == root, "detached edit layer falls back to root");
    require(child->GetPrimAtPath(SdfPath("/ChildUpdated")) && !child->GetPrimAtPath(SdfPath("/Unsaved")),
            "selected child updates before its parent detaches it");
    require(stage->GetPrimAtPath(SdfPath("/OtherBefore")) && !stage->GetPrimAtPath(SdfPath("/OtherAfter")),
            "unselected layer remains unchanged in memory");
    undoCommand(update, current);
    std::string restored;
    child->ExportToString(&restored);
    require(restored == beforeChild && stage->GetEditTarget().GetLayer() == child,
            "undo restores unsaved contents and original edit target");
    parent->ExportToString(&restored);
    require(restored == beforeParent, "undo restores exact parent composition");
    writeFile(parentPath, "#usda 1.0\ndef Xform \"LaterDiskChange\" {}\n");
    executeCommand(update, current);
    require(stage->GetPrimAtPath(SdfPath("/After")) && !stage->GetPrimAtPath(SdfPath("/LaterDiskChange")),
            "redo uses captured update rather than later disk changes");
    undoCommand(update, current);
    child->SetPermissionToEdit(false);
    auto locked = stageviz::updateLayers({ childPath });
    executeCommand(locked, current);
    child->ExportToString(&restored);
    require(restored == beforeChild, "locked layer update rejected without edits");
    child->SetPermissionToEdit(true);
    std::string rootBefore;
    root->ExportToString(&rootBefore);
    auto anonymous = stageviz::updateLayers({ QString::fromStdString(root->GetIdentifier()) });
    executeCommand(anonymous, current);
    root->ExportToString(&restored);
    require(restored == rootBefore, "anonymous root is never cleared by reload");
    other->ExportToString(&restored);
    require(restored == beforeOther, "all updates preserve unselected layer contents");
}

void
sessionStateApi()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary directory");
    const QString stagePath = dir.filePath("scene.usda");
    const QString statePath = dir.filePath("scene.usda.session");

    Session session;
    require(session.newStage(), "new stage");
    session.stage()->DefinePrim(SdfPath("/World"));
    require(session.saveToFile(stagePath), "save stage before state test");

    ViewState* state = session.viewState();
    state->setGridEnabled(false);
    state->setRenderMode(ViewState::Wireframe);
    state->setComplexityLevel(ViewState::High);
    state->setRendererAov("depth");
    state->viewCamera()->setAspectRatio(2.39);
    state->viewCamera()->setAspectRatioLocked(true);
    state->viewCamera()->setFov(47.0);
    require(session.saveState(statePath), "save explicit session state");

    state->setGridEnabled(true);
    state->setRenderMode(ViewState::Shaded);
    state->setComplexityLevel(ViewState::Low);
    state->setRendererAov("color");
    state->viewCamera()->setAspectRatio(1.0);
    state->viewCamera()->setAspectRatioLocked(false);
    state->viewCamera()->setFov(25.0);

    require(session.loadState(statePath), "load explicit session state");
    require(!state->gridEnabled() && state->renderMode() == ViewState::Wireframe
                && state->complexityLevel() == ViewState::High && state->rendererAov() == "depth",
            "view state restored");
    require(closeEnough(state->viewCamera()->aspectRatio(), 2.39) && state->viewCamera()->aspectRatioLocked()
                && closeEnough(state->viewCamera()->fov(), 47.0),
            "camera state restored");

    const QString restrictedDirectory = dir.filePath("restricted");
    require(QDir().mkdir(restrictedDirectory), "create restricted state directory");
    const QString restrictedStatePath = QDir(restrictedDirectory).filePath("scene.session");
    require(session.saveState(restrictedStatePath), "create state file before restricting its directory");
    const QFile::Permissions originalPermissions = QFile::permissions(restrictedDirectory);
    require(QFile::setPermissions(restrictedDirectory, QFile::ReadOwner | QFile::ExeOwner),
            "restrict state directory to prevent temporary-file creation");
    state->setGridEnabled(true);
    const bool savedWithoutDirectoryWrite = session.saveState(restrictedStatePath);
    const bool permissionsRestored = QFile::setPermissions(restrictedDirectory, originalPermissions);
    require(permissionsRestored, "restore state directory permissions");
    require(savedWithoutDirectoryWrite, "update existing state file without directory write permission");

    std::vector<SdfLayerRefPtr> sublayers;
    QStringList sublayerIdentifiers;
    std::vector<std::string> sublayerPaths;
    for (int index = 0; index < 4; ++index) {
        const QString sublayerPath = dir.filePath(QString("layer%1.usda").arg(index));
        const SdfLayerRefPtr sublayer = SdfLayer::CreateNew(sublayerPath.toStdString());
        require(bool(sublayer), "create muted-state sublayer");
        require(sublayer->Save(), "save muted-state sublayer");
        sublayers.push_back(sublayer);
        sublayerIdentifiers.append(QString::fromStdString(sublayer->GetIdentifier()));
        sublayerPaths.push_back(sublayer->GetIdentifier());
    }
    session.stage()->GetRootLayer()->SetSubLayerPaths(sublayerPaths);
    require(session.saveToFile(stagePath), "save stage with four sublayers");

    for (int index = 0; index < 3; ++index)
        session.stage()->MuteLayer(sublayerIdentifiers[index].toStdString());
    require(session.saveToFile(stagePath), "save stage and preserved muted state");
    {
        QFile stateFile(statePath);
        require(stateFile.open(QIODevice::ReadOnly), "open saved muted-state sidecar");
        const QJsonDocument stateDocument = QJsonDocument::fromJson(stateFile.readAll());
        require(stateDocument.isObject(), "parse muted-state sidecar");
        const QJsonArray mutedLayers = stateDocument.object().value("mutedLayers").toArray();
        require(mutedLayers.size() == 3, "session sidecar stores all three muted layer identifiers");
        for (int index = 0; index < 3; ++index)
            require(mutedLayers.contains(sublayerIdentifiers[index]),
                    "session sidecar stores each muted layer identifier");
    }

    for (int index = 0; index < 3; ++index)
        session.stage()->UnmuteLayer(sublayerIdentifiers[index].toStdString());
    require(session.loadState(statePath), "restore muted state explicitly");
    for (int index = 0; index < 3; ++index)
        require(session.stage()->IsLayerMuted(sublayerIdentifiers[index].toStdString()),
                "loadState restores each muted layer");

    const QString mutedSnapshot = dir.filePath("muted-snapshot.session");
    require(QFile::copy(statePath, mutedSnapshot), "retain the explicitly saved muted state");
    for (int index = 0; index < 3; ++index)
        session.stage()->UnmuteLayer(sublayerIdentifiers[index].toStdString());
    require(session.isStateDirty(), "unmuting changes the remembered state");
    require(session.reload() && !session.isStateDirty(), "reload autosaves current remembered state");
    for (int index = 0; index < 3; ++index)
        require(!session.stage()->IsLayerMuted(sublayerIdentifiers[index].toStdString()),
                "reload preserves current unmuted state rather than an older companion snapshot");
    {
        QFile savedState(statePath);
        require(savedState.open(QIODevice::ReadOnly), "read the autosaved unmuted companion");
        require(QJsonDocument::fromJson(savedState.readAll()).object().value("mutedLayers").toArray().isEmpty(),
                "reload writes the current unmuted state to the companion");
    }
    require(session.loadState(mutedSnapshot), "explicit state loading restores the retained muted snapshot");
    for (int index = 0; index < 3; ++index)
        require(session.stage()->IsLayerMuted(sublayerIdentifiers[index].toStdString()),
                "explicit snapshot restores every muted layer");
    const UsdStageRefPtr disk = diskStage(stagePath);
    require(disk->GetMutedLayers().empty(), "USD stage file does not store mute state");
    require(disk->GetRootLayer()->GetSubLayerPaths().size() == 4,
            "USD stage file retains all four sublayer references");
    require(disk->GetLayerStack(false).size() == 5, "opening the USD stage independently composes all five layers");
}

void
sessionLayerStateApi()
{
    QTemporaryDir dir;
    const QString rootPath = dir.filePath("root.usda");
    const QString layerPath = dir.filePath("layer.usda");
    const QString editPath = dir.filePath("edit.usda");
    const QString sidecar = rootPath + ".session";
    auto layer = SdfLayer::CreateNew(layerPath.toStdString());
    auto edit = SdfLayer::CreateNew(editPath.toStdString());
    require(layer && edit && layer->Save() && edit->Save(), "create layer state fixture");
    Session current;
    require(current.newStage(), "new layer state stage");
    current.stage()->GetRootLayer()->SetSubLayerPaths({ layerPath.toStdString(), editPath.toStdString() });
    require(current.saveToFile(rootPath), "save layer state root");
    const auto bytes = [](const QString& path) {
        QFile file(path);
        require(file.open(QIODevice::ReadOnly), "read layer state file");
        return file.readAll();
    };
    const QByteArray rootBytes = bytes(rootPath);
    const QByteArray layerBytes = bytes(layerPath);
    auto lock = stageviz::setLayerPermissionToEdit(layerPath, false);
    executeCommand(lock, current);
    require(current.isStateDirty() && !layer->PermissionToEdit(), "locking dirties companion state");
    require(current.saveState(sidecar), "save lock state");
    executeCommand(lock, current);
    require(!current.isStateDirty(), "repeating the current lock setting leaves state clean");
    undoCommand(lock, current);
    require(current.isStateDirty() && layer->PermissionToEdit(), "unlock undo dirties state");
    executeCommand(lock, current);
    require(!layer->PermissionToEdit(), "lock redo");
    require(current.setEditLayer(edit), "select saved edit layer");
    current.stage()->MuteLayer(layerPath.toStdString());
    require(current.saveState(sidecar), "save mute lock and edit target together");
    QJsonObject saved = QJsonDocument::fromJson(bytes(sidecar)).object();
    require(saved.value("lockedLayers").toArray().contains(layerPath)
                && saved.value("editLayer").toString() == editPath,
            "companion stores lock and active edit layer");
    layer->SetPermissionToEdit(true);
    require(current.reload(), "reload layer controls");
    require(!layer->PermissionToEdit() && current.stage()->IsLayerMuted(layerPath.toStdString())
                && current.stage()->GetEditTarget().GetLayer() == edit && !current.isStateDirty(),
            "reload restores mute lock and edit target without dirtying state");
    require(bytes(rootPath) == rootBytes && bytes(layerPath) == layerBytes, "layer controls leave USD files unchanged");
    require(current.setEditLayer(current.stage()->GetRootLayer()) && current.isStateDirty(),
            "edit target changes dirty state");
    const auto write = [&](const QJsonObject& object) {
        QFile file(sidecar);
        require(file.open(QIODevice::WriteOnly | QIODevice::Truncate), "write test companion");
        file.write(QJsonDocument(object).toJson());
    };
    QJsonObject invalid = saved;
    invalid["lockedLayers"] = QJsonArray { 42 };
    write(invalid);
    require(!current.loadState(sidecar) && !layer->PermissionToEdit() && current.isStateDirty(),
            "malformed lock state fails before mutating state");
    saved["editLayer"] = layerPath;
    write(saved);
    require(current.loadState(sidecar)
                && current.stage()->GetEditTarget().GetLayer() == current.stage()->GetRootLayer(),
            "muted or locked edit target falls back to root");
    saved["lockedLayers"] = QJsonArray();
    saved["mutedLayers"] = QJsonArray();
    saved["editLayer"] = QStringLiteral("$root");
    write(saved);
    require(current.loadState(sidecar) && layer->PermissionToEdit()
                && !current.stage()->IsLayerMuted(layerPath.toStdString()),
            "empty controls clear previous locks and mutes");
    saved.remove("lockedLayers");
    saved.remove("editLayer");
    write(saved);
    layer->SetPermissionToEdit(false);
    require(current.loadState(sidecar) && !layer->PermissionToEdit(), "legacy companions leave lock state alone");
    layer->SetPermissionToEdit(true);
    saved["lockedLayers"] = QJsonArray { layerPath };
    saved["editLayer"] = editPath;
    write(saved);
    current.setPreserveState(false);
    require(current.reload() && layer->PermissionToEdit()
                && current.stage()->GetEditTarget().GetLayer() == current.stage()->GetRootLayer(),
            "Remember state off does not restore lock or edit target state");
}

void
sessionStateDirtyApi()
{
    QTemporaryDir dir;
    Session current;
    require(current.newStage(), "new companion state fixture");
    require(!current.isStateDirty(), "new stage camera initialization is clean");
    current.viewState()->viewCamera()->setCameraDistance(8);
    current.viewState()->setGridEnabled(!current.viewState()->gridEnabled());
    require(!current.isStateDirty(), "camera and view changes alone do not dirty a pristine Untitled stage");
    current.stage()->DefinePrim(SdfPath("/World/Cube"), TfToken("Cube"));
    current.viewState()->viewCamera()->setCameraDistance(9);
    require(current.isStateDirty(), "authored stage changes establish companion state tracking");
    require(current.newStage() && !current.isStateDirty(), "New resets state tracking eligibility");
    const QString filename = dir.filePath("state-root.usda");
    const QString sidecar = filename + ".session";
    require(current.saveToFile(filename), "establish root and sidecar");
    const auto read = [](const QString& path) {
        QFile file(path);
        require(file.open(QIODevice::ReadOnly), "read state fixture file");
        return file.readAll();
    };
    const auto usdBytes = read(filename);
    auto* camera = current.viewState()->viewCamera();
    int dirtyNotifications = 0;
    QObject::connect(&current, &Session::stateDirtyChanged, &current, [&](bool dirty) {
        if (dirty)
            ++dirtyNotifications;
    });
    drainWorkers();
    dirtyNotifications = 0;
    for (int i = 0; i < 100; ++i)
        camera->setCameraDistance(camera->cameraDistance() + 0.1);
    drainWorkers();
    require(current.isStateDirty() && dirtyNotifications == 1, "camera changes coalesce one dirty transition");
    QFile rootFile(filename);
    require(rootFile.open(QIODevice::ReadWrite), "open root timestamp fixture");
    require(rootFile.setFileTime(QDateTime::fromSecsSinceEpoch(1000000000), QFileDevice::FileModificationTime),
            "set deterministic root timestamp");
    rootFile.close();
    const auto rootTimestamp = QFileInfo(filename).lastModified();
    require(current.saveToFile(filename) && !current.isStateDirty(), "root document save clears state-only changes");
    require(read(filename) == usdBytes && QFileInfo(filename).lastModified() == rootTimestamp,
            "state-only document save does not rewrite unchanged USD");
    const double savedDistance = camera->cameraDistance();
    camera->setCameraDistance(savedDistance + 10);
    current.viewState()->setGridEnabled(false);
    require(current.isStateDirty(), "camera and view settings mark state dirty");
    require(!current.saveState(dir.filePath("missing/state.session")) && current.isStateDirty(),
            "failed state write retains dirtiness");
    require(current.loadState(sidecar) && !current.isStateDirty(), "restoring state is clean");
    require(closeEnough(camera->cameraDistance(), savedDistance), "camera distance round trip");
    camera->setProjectionMode(ViewCamera::Orthographic);
    camera->distance(1.7);
    current.viewState()->setAmbientOcclusionEnabled(true);
    current.viewState()->setAmbientOcclusionContactRadius(17.0f);
    require(current.isStateDirty() && current.saveState(sidecar), "save orthographic camera and ambient occlusion");
    const double aperture = camera->camera().GetVerticalAperture();
    camera->setProjectionMode(ViewCamera::Physical);
    current.viewState()->setAmbientOcclusionEnabled(false);
    current.viewState()->setAmbientOcclusionContactRadius(4.0f);
    require(current.loadState(sidecar) && !current.isStateDirty(), "orthographic state restoration stays clean");
    require(camera->projectionMode() == ViewCamera::Orthographic
                && closeEnough(camera->camera().GetVerticalAperture(), aperture)
                && current.viewState()->ambientOcclusionEnabled()
                && closeEnough(current.viewState()->ambientOcclusionContactRadius(), 17.0),
            "orthographic scale and ambient occlusion round trip");
    const SdfPath cameraPath("/World/Camera");
    current.stage()->DefinePrim(cameraPath, TfToken("Camera"));
    require(current.saveToFile(filename), "save the camera prim");
    current.viewState()->setCameraPath(cameraPath);
    require(current.isStateDirty() && current.saveState(sidecar), "remembering the active camera dirties only state");
    current.viewState()->setCameraPath({});
    require(current.loadState(sidecar) && current.viewState()->cameraPath() == cameraPath && !current.isStateDirty(),
            "remembered USD camera restores cleanly");
    require(current.loadFromFile(filename) && current.viewState()->cameraPath() == cameraPath,
            "reopening the stage restores the active USD camera");
    auto invalidState = QJsonDocument::fromJson(read(sidecar)).object();
    auto viewState = invalidState.value("viewState").toObject();
    viewState["cameraPath"] = "/World/MissingCamera";
    invalidState["viewState"] = viewState;
    const auto invalidStatePath = dir.filePath("missing-camera.session");
    QFile invalidFile(invalidStatePath);
    require(invalidFile.open(QIODevice::WriteOnly), "open missing-camera companion state");
    require(invalidFile.write(QJsonDocument(invalidState).toJson()) > 0, "write missing-camera companion state");
    invalidFile.close();
    require(current.loadState(invalidStatePath) && current.viewState()->cameraPath().IsEmpty()
                && !current.isStateDirty(),
            "missing camera falls back to the default view");
    camera->setCameraDistance(savedDistance + 1);
    const QString copied = dir.filePath("state-copy.usda");
    require(current.copyToFile(copied) && current.isStateDirty(), "copy leaves source state dirty");
    require(QJsonDocument::fromJson(read(copied + ".session")).object().value("stageFile").toString() == copied,
            "copied sidecar identifies its own root document");
    const QString asset = makeAssetFixture(dir.filePath("state-payload.usda"));
    auto stage = current.stage();
    require(stage->DefinePrim(SdfPath("/Payload"), TfToken("Xform")).GetPayloads().AddPayload(asset.toStdString()),
            "state payload fixture");
    require(current.saveToFile(filename), "save payload fixture and state");
    stage->Unload(SdfPath("/Payload"));
    require(current.isStateDirty(), "direct USD payload unload marks companion dirty");
    require(current.saveState(sidecar), "save explicit payload load rules");
    const QString unloadedSnapshot = dir.filePath("unloaded-snapshot.session");
    require(QFile::copy(sidecar, unloadedSnapshot), "retain explicitly saved unloaded rules");
    stage->Load(SdfPath("/Payload"));
    require(current.isStateDirty(), "payload reload marks companion dirty");
    require(current.reload() && !current.isStateDirty(), "document reload restores clean companion");
    stage = current.stage();
    require(stage->GetPrimAtPath(SdfPath("/Payload")).IsLoaded(),
            "reload autosaves and restores current loaded payload rules");
    require(current.loadState(sidecar) && stage->GetPrimAtPath(SdfPath("/Payload")).IsLoaded(),
            "reload writes current loaded rules to the canonical companion");
    require(current.loadState(unloadedSnapshot) && !current.isStateDirty()
                && !stage->GetPrimAtPath(SdfPath("/Payload")).IsLoaded(),
            "explicit snapshot restores the saved unloaded payload rules");
    const auto child = SdfLayer::CreateNew(dir.filePath("edit.usda").toStdString());
    require(child->Save(), "save edit-layer fixture");
    stage->GetRootLayer()->SetSubLayerPaths({ child->GetIdentifier() });
    require(current.saveToFile(filename) && current.setEditLayer(child), "edit target is a sublayer");
    camera->setCameraDistance(camera->cameraDistance() + 1);
    const auto previousState = read(sidecar);
    stage->DefinePrim(SdfPath("/ChildEdit"), TfToken("Xform"));
    require(current.saveLayer(QString::fromStdString(child->GetIdentifier())) && !child->IsDirty()
                && current.isStateDirty() && read(sidecar) == previousState,
            "saving a sublayer does not save or acknowledge root document state");
    require(current.saveLayer(QString::fromStdString(stage->GetRootLayer()->GetIdentifier())) && !current.isStateDirty()
                && !QFileInfo::exists(dir.filePath("edit.usda.session")),
            "only root saving writes the companion, even with a sublayer edit target");
    current.setPreserveState(false);
    camera->setCameraDistance(camera->cameraDistance() + 1);
    const auto previousSidecar = read(sidecar);
    require(current.saveLayer(QString::fromStdString(stage->GetRootLayer()->GetIdentifier())),
            "save root with preservation off");
    require(read(sidecar) == previousSidecar && current.isStateDirty(),
            "preservation off does not overwrite or acknowledge sidecar");
    current.setPreserveState(true);
    require(current.saveLayer(QString::fromStdString(stage->GetRootLayer()->GetIdentifier()))
                && !current.isStateDirty(),
            "saving root layer also saves its companion");
    require(current.reload() && !current.isStateDirty(), "loading saved view does not dirty state");
}

void
sessionLoadPolicyApi()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary directory");

    const QString assetPath = makeAssetFixture(dir.filePath("payload.usda"));
    const QString scenePath = dir.filePath("scene.usda");
    {
        const UsdStageRefPtr stage = UsdStage::CreateNew(scenePath.toStdString());
        require(bool(stage), "create load-policy fixture stage");
        const UsdPrim payload = stage->DefinePrim(SdfPath("/Payload"), TfToken("Xform"));
        require(payload.GetPayloads().AddPayload(assetPath.toStdString()), "author load-policy payload");
        require(stage->GetRootLayer()->Save(), "save load-policy fixture");
    }

    Session session;
    session.setPreserveState(false);

    require(session.loadFromFile(scenePath, Session::None), "load stage with load-none policy");
    require(session.loadPolicy() == Session::None, "session retains load-none policy");
    UsdPrim payload = session.stage()->GetPrimAtPath(SdfPath("/Payload"));
    require(bool(payload) && !payload.IsLoaded(), "load-none leaves payload unloaded");
    require(!session.stage()->GetPrimAtPath(SdfPath("/Payload/Geometry")),
            "load-none does not compose payload contents");

    require(session.reload(), "reload preserves load-none policy");
    require(session.loadPolicy() == Session::None, "reload retains load-none policy");
    payload = session.stage()->GetPrimAtPath(SdfPath("/Payload"));
    require(bool(payload) && !payload.IsLoaded(), "reload keeps payload unloaded");

    require(session.loadFromFile(scenePath, Session::All), "load stage with load-all policy");
    require(session.loadPolicy() == Session::All, "session retains load-all policy");
    payload = session.stage()->GetPrimAtPath(SdfPath("/Payload"));
    require(bool(payload) && payload.IsLoaded(), "load-all loads payload");
    require(bool(session.stage()->GetPrimAtPath(SdfPath("/Payload/Geometry"))), "load-all composes payload contents");
}

void
commandMergeApi()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary directory");
    const QString assetPath = makeAssetFixture(dir.filePath("asset.usda"));

    {
        Session session;
        require(session.newStage(), "new stage for destructive merge");
        stageviz::Command command = stageviz::mergeStage(assetPath);
        executeCommand(command, session);
        require(bool(session.stage()->GetPrimAtPath(SdfPath("/Asset/Geometry"))), "mergeStage copies authored content");
        undoCommand(command, session);
        require(!session.stage()->GetPrimAtPath(SdfPath("/Asset")), "mergeStage undo restores layer");
        executeCommand(command, session);
        require(bool(session.stage()->GetPrimAtPath(SdfPath("/Asset/Geometry"))), "mergeStage redo restores content");
    }
    {
        Session session;
        require(session.newStage(), "new stage for flattened merge");
        stageviz::Command command = stageviz::mergeFlattenedStage(assetPath);
        executeCommand(command, session);
        require(bool(session.stage()->GetPrimAtPath(SdfPath("/Asset/Geometry"))),
                "mergeFlattenedStage copies composed content");
        undoCommand(command, session);
        require(!session.stage()->GetPrimAtPath(SdfPath("/Asset")), "mergeFlattenedStage undo restores layer");
        executeCommand(command, session);
        require(bool(session.stage()->GetPrimAtPath(SdfPath("/Asset/Geometry"))),
                "mergeFlattenedStage redo restores content");
    }
    {
        Session session;
        require(session.newStage(), "new stage for sublayer command");
        const std::vector<std::string> before = session.stage()->GetRootLayer()->GetSubLayerPaths();
        stageviz::Command command = stageviz::addSublayer(assetPath);
        executeCommand(command, session);
        require(bool(session.stage()->GetPrimAtPath(SdfPath("/Asset/Geometry"))), "addSublayer composes content");
        require(session.stage()->GetRootLayer()->GetSubLayerPaths().size() == before.size() + 1,
                "addSublayer authors one sublayer path");
        undoCommand(command, session);
        require(session.stage()->GetRootLayer()->GetSubLayerPaths() == before,
                "addSublayer undo restores sublayer paths");
        require(!session.stage()->GetPrimAtPath(SdfPath("/Asset")), "addSublayer undo removes composition");
        executeCommand(command, session);
        require(bool(session.stage()->GetPrimAtPath(SdfPath("/Asset/Geometry"))),
                "addSublayer redo restores composition");
    }
    {
        Session session;
        require(session.newStage(), "new stage for reference command");
        session.stage()->DefinePrim(SdfPath("/Target"));
        stageviz::Command command = stageviz::addReference(assetPath, SdfPath("/Target"));
        executeCommand(command, session);
        require(session.stage()->GetPrimAtPath(SdfPath("/Target")).HasAuthoredReferences(),
                "addReference authors reference arc");
        require(bool(session.stage()->GetPrimAtPath(SdfPath("/Target/Geometry"))),
                "addReference composes default prim");
        undoCommand(command, session);
        require(bool(session.stage()->GetPrimAtPath(SdfPath("/Target"))), "addReference undo keeps target");
        require(!session.stage()->GetPrimAtPath(SdfPath("/Target")).HasAuthoredReferences(),
                "addReference undo restores reference field");
        require(!session.stage()->GetPrimAtPath(SdfPath("/Target/Geometry")),
                "addReference undo removes composed content");
        executeCommand(command, session);
        require(bool(session.stage()->GetPrimAtPath(SdfPath("/Target/Geometry"))),
                "addReference redo restores composition");
    }
    {
        Session session;
        require(session.newStage(Session::None), "new stage for payload command");
        session.stage()->DefinePrim(SdfPath("/Target"));
        stageviz::Command command = stageviz::addPayload(assetPath, SdfPath("/Target"));
        executeCommand(command, session);
        require(session.stage()->GetPrimAtPath(SdfPath("/Target")).HasPayload(), "addPayload authors payload arc");
        require(!session.stage()->GetPrimAtPath(SdfPath("/Target")).IsLoaded(), "addPayload respects load-none policy");
        undoCommand(command, session);
        require(bool(session.stage()->GetPrimAtPath(SdfPath("/Target"))), "addPayload undo keeps target");
        require(!session.stage()->GetPrimAtPath(SdfPath("/Target")).HasPayload(),
                "addPayload undo restores payload field");
        executeCommand(command, session);
        require(session.stage()->GetPrimAtPath(SdfPath("/Target")).HasPayload(),
                "addPayload redo restores payload arc");
    }
}

void
attributePreviewTargetApi()
{
    Session current;
    require(current.newStage(), "new preview fixture");
    const auto stage = current.stage();
    const auto root = stage->GetRootLayer();
    const auto base = SdfLayer::CreateAnonymous("preview_base.usda");
    root->SetSubLayerPaths({ base->GetIdentifier() });
    {
        UsdEditContext context(stage, base);
        stage->DefinePrim(SdfPath("/Asset")).CreateAttribute(TfToken("value"), SdfValueTypeNames->Double).Set(1.0);
    }
    auto variants = stage->GetPrimAtPath(SdfPath("/Asset")).GetVariantSets().AddVariantSet("look");
    variants.AddVariant("A");
    variants.SetVariantSelection("A");
    const auto target = variants.GetVariantEditTarget();
    stage->SetEditTarget(target);
    const auto text = [](const SdfLayerHandle& layer) {
        std::string value;
        layer->ExportToString(&value);
        return value;
    };
    const auto before = text(root);
    stageviz::edit::AttributePreview preview;
    const SdfPath path("/Asset.value");
    require(preview.begin(stage, path) && preview.set(VtValue(9.0)), "preview mapped variant property");
    require(root->GetAttributeAtPath(target.MapToSpecPath(path)), "preview authors mapped spec");
    stage->SetEditTarget(root);
    require(!preview.matches(stage) && !preview.set(VtValue(10.0)), "changed target rejects preview writes");
    preview.restore();
    require(text(root) == before, "cancel restores original target and removes temporary specs");
    preview.restore();
    stage->SetEditTarget(target);
    auto command = stageviz::setAttributeValues({ path }, VtValue(4.0));
    executeCommand(command, current);
    require(root->GetField(target.MapToSpecPath(path), SdfFieldKeys->Default) == VtValue(4.0),
            "command authors variant");
    stage->SetEditTarget(root);
    command.undo(&current);
    drainWorkers();
    require(!root->HasField(target.MapToSpecPath(path), SdfFieldKeys->Default),
            "undo restores original variant target");
    require(!root->HasField(path, SdfFieldKeys->Default), "undo does not author current target");
    executeCommand(command, current);
    require(root->GetField(target.MapToSpecPath(path), SdfFieldKeys->Default) == VtValue(4.0),
            "redo retains original target");
}

void
attributePivotVariantTargetApi()
{
    const auto text = [](const SdfLayerHandle& layer) {
        std::string value;
        layer->ExportToString(&value);
        return value;
    };
    for (bool matrixPivot : { false, true }) {
        for (bool authoredInVariant : { true, false }) {
            for (const SdfPath& primPath : { SdfPath("/Asset"), SdfPath("/Asset/Branch/Child") }) {
                Session current;
                require(current.newStage(), "new mapped pivot fixture");
                const auto stage = current.stage();
                const auto root = stage->GetRootLayer();
                const auto base = SdfLayer::CreateAnonymous("pivot_variant_base.usda");
                const auto asset = UsdGeomXform::Define(stage, SdfPath("/Asset"));
                auto variants = asset.GetPrim().GetVariantSets().AddVariantSet("look");
                variants.AddVariant("A");
                variants.SetVariantSelection("A");
                const auto target = variants.GetVariantEditTarget();
                const TfToken pivotName(matrixPivot ? "xformOp:transform:pivot" : "xformOp:translate:pivot");
                const auto authorPivot = [&](const UsdStageRefPtr& fixtureStage) {
                    const auto xform = UsdGeomXform::Define(fixtureStage, primPath);
                    if (matrixPivot) {
                        GfMatrix4d pivot(1.0);
                        pivot.SetTranslate(GfVec3d(1, 2, 3));
                        xform.AddTransformOp(UsdGeomXformOp::PrecisionDouble, TfToken("pivot")).Set(pivot);
                        xform.AddRotateZOp().Set(30.0f);
                        xform.AddTransformOp(UsdGeomXformOp::PrecisionDouble, TfToken("pivot"), true);
                        xform.SetResetXformStack(true);
                    }
                    else {
                        const auto pivot = xform.AddTranslateOp(UsdGeomXformOp::PrecisionDouble, TfToken("pivot"));
                        pivot.Set(GfVec3d(1, 2, 3));
                        pivot.Set(GfVec3d(2, 3, 4), UsdTimeCode(1));
                        pivot.GetAttr().SetDocumentation("Original pivot metadata");
                        xform.AddRotateZOp().Set(30.0f);
                        xform.AddTranslateOp(UsdGeomXformOp::PrecisionDouble, TfToken("pivot"), true);
                    }
                };
                if (authoredInVariant) {
                    UsdEditContext context(stage, target);
                    authorPivot(stage);
                }
                else {
                    {
                        const auto source = UsdStage::Open(base);
                        authorPivot(source);
                    }
                    asset.GetPrim().GetReferences().AddReference(base->GetIdentifier(), SdfPath("/Asset"));
                }
                // Unrelated transform specs outside the variant must survive undo.
                const auto prim = stage->GetPrimAtPath(primPath);
                prim.CreateAttribute(TfToken("xformOp:translate:outsideVariant"), SdfValueTypeNames->Double3)
                    .Set(GfVec3d(7, 8, 9));
                stage->SetEditTarget(target);
                const auto before = text(root);
                const auto baseBefore = text(base);
                const auto localBefore = UsdGeomXformCache().GetLocalToWorldTransform(prim);
                const auto attr = prim.GetAttribute(pivotName);
                VtValue originalValue;
                require(attr.Get(&originalValue), "original pivot value exists");
                GfMatrix4d newFrame(1.0);
                newFrame.SetTranslate(GfVec3d(4, 5, 6));
                const VtValue value = matrixPivot ? VtValue(newFrame) : VtValue(GfVec3d(4, 5, 6));
                auto command = stageviz::setAttributeValues({ attr.GetPath() }, value);
                executeCommand(command, current);
                const auto fixtureLabel = primPath.GetString() + (matrixPivot ? " matrix" : " vector")
                                          + (authoredInVariant ? " authored" : " inherited");
                require(root->GetField(target.MapToSpecPath(attr.GetPath()), SdfFieldKeys->Default) == value,
                        ("pivot edit authors mapped variant spec: " + fixtureLabel).c_str());
                require(GfIsClose(UsdGeomXformCache().GetLocalToWorldTransform(prim), localBefore, 1e-8),
                        "variant pivot edit preserves geometry");
                const auto authored = text(root);
                stage->SetEditTarget(root);
                command.undo(&current);
                drainWorkers();
                VtValue restored;
                require(attr.Get(&restored) && restored == originalValue, "undo restores variant pivot value");
                require(text(root) == before && text(base) == baseBefore,
                        "undo restores exact mapped specs and removes temporary ancestor specs");
                executeCommand(command, current);
                require(text(root) == authored && text(base) == baseBefore,
                        "redo restores exact mapped pivot edit in captured target");
                command.undo(&current);
                drainWorkers();
                require(text(root) == before && text(base) == baseBefore, "second undo restores exact original layers");
            }
        }
    }
}

void
boundsEvaluationTimeApi()
{
    const auto stage = UsdStage::CreateInMemory();
    const auto cube = UsdGeomCube::Define(stage, SdfPath("/Cube"));
    auto translate = UsdGeomXformable(cube).AddTranslateOp();
    translate.Set(GfVec3d(0.0));
    translate.Set(GfVec3d(10, 0, 0), UsdTimeCode(1));
    translate.Set(GfVec3d(20, 0, 0), UsdTimeCode(2));
    stageviz::bbox::clear();
    for (double time : { 1., 2., 1. }) {
        const auto box = stageviz::stage::geometryBounds(stage, { SdfPath("/Cube") }, UsdTimeCode(time));
        require(std::abs(box.ComputeAlignedRange().GetMidpoint()[0] - time * 10) < 1e-8,
                "bounds follow requested frame");
        GfMatrix4d pivot(1.0);
        QString error;
        require(stageviz::stage::worldPivotFrame(stage, SdfPath("/Cube"), pivot, error, UsdTimeCode(time)),
                "sampled pivot");
        require(std::abs(pivot.ExtractTranslation()[0] - time * 10) < 1e-8, "pivot follows requested frame");
    }
    require(std::abs(stageviz::stage::geometryBounds(stage, { SdfPath("/Cube") }).ComputeAlignedRange().GetMidpoint()[0])
                < 1e-8,
            "default-time authoring queries remain independent of playback");
}

void
renderSelectionUsdParityApi()
{
    const auto stage = UsdStage::CreateInMemory();
    UsdGeomXform::Define(stage, SdfPath("/Source"));
    UsdGeomCube::Define(stage, SdfPath("/Source/Shape"));
    for (const char* name : { "/A", "/B" }) {
        auto prim = stage->DefinePrim(SdfPath(name));
        prim.GetReferences().AddInternalReference(SdfPath("/Source"));
        prim.SetInstanceable(true);
    }
    UsdImagingCreateSceneIndicesInfo info;
    info.stage = stage;
    const auto indices = UsdImagingCreateSceneIndices(info);
    indices.stageSceneIndex->ApplyPendingUpdates();
    stageviz::RenderSelection mapper;
    mapper.setSceneIndex(indices.finalSceneIndex);
    const auto native = UsdImagingSelectionSceneIndex::New(indices.finalSceneIndex);
    HdxSelectionSceneIndexObserver observer;
    observer.SetSceneIndex(native);
    for (const SdfPathVector& roots :
         { SdfPathVector { SdfPath("/Source") }, SdfPathVector { SdfPath("/A") }, SdfPathVector { SdfPath("/B") },
           SdfPathVector { SdfPath("/A/Shape") }, SdfPathVector { SdfPath("/A"), SdfPath("/B") },
           SdfPathVector { SdfPath("/") } }) {
        native->ClearSelection();
        for (const auto& path : roots)
            native->AddSelection(path);
        const auto expected = observer.GetSelection();
        SdfPathVector direct;
        std::vector<stageviz::HydraSelectionRprim> mapped;
        require(mapper.resolve(stage, roots, &direct, &mapped), "resolve selection");
        for (const auto& item : mapped) {
            const auto state = expected->GetPrimSelectionState(HdSelection::HighlightModeSelect, item.path);
            require(state && state->fullySelected == item.fullySelected, "native selection coverage matches");
            std::set<int32_t> nativeInstances;
            for (const auto& array : state->instanceIndices)
                nativeInstances.insert(array.begin(), array.end());
            // AddRprim can coexist with AddInstance in USD's observer. Once the
            // whole rprim is selected, additional instance indices are redundant.
            if (!state->fullySelected)
                require(nativeInstances == std::set<int32_t>(item.instanceIndices.begin(), item.instanceIndices.end()),
                        "native instance indices match");
        }
        // The fixture contains only cube geometry. Check native coverage in
        // reverse too, so an empty or incomplete mapping cannot pass parity.
        for (const auto& selected : expected->GetSelectedPrimPaths(HdSelection::HighlightModeSelect)) {
            const auto type = indices.finalSceneIndex->GetPrim(selected).primType;
            if (type == HdPrimTypeTokens->cube || type == HdPrimTypeTokens->mesh)
                require(std::any_of(mapped.begin(), mapped.end(),
                                    [&](const auto& item) { return item.path == selected; }),
                        "every native selected drawable is mapped");
        }
        const auto first = mapped;
        require(mapper.resolve(stage, roots, &direct, &mapped) && first == mapped, "cached mapping retains selection");
    }
    const auto generation = mapper.generation();
    UsdGeomCube::Define(stage, SdfPath("/Source/Added"));
    indices.stageSceneIndex->ApplyPendingUpdates();
    require(mapper.generation() != generation, "topology change invalidates mapper");
    observer.SetSceneIndex({});
}

void
namespaceEditorCrudApi()
{
    const auto stage = UsdStage::CreateInMemory();
    stage->DefinePrim(SdfPath("/World"));
    stageviz::edit::NamespaceEditor editor(stage, stage->GetEditTarget());
    QString error;

    require(editor.addXform(SdfPath("/World/New"), error), "namespace add xform");
    require(bool(stage->GetPrimAtPath(SdfPath("/World/New"))), "namespace add materialized");
    require(!editor.changes().isEmpty()
                && editor.changes().last().type == stageviz::edit::NamespaceEditor::Change::Type::Add,
            "namespace add recorded semantic change");
    require(editor.renamePrim(SdfPath("/World/New"), SdfPath("/World/Renamed"), error), "namespace rename");
    require(bool(stage->GetPrimAtPath(SdfPath("/World/Renamed"))), "namespace rename materialized");
    require(editor.reparentPrim(SdfPath("/World/Renamed"), SdfPath("/Moved"), error), "namespace reparent");
    require(bool(stage->GetPrimAtPath(SdfPath("/Moved"))), "namespace reparent materialized");
    require(editor.removePrim(SdfPath("/Moved"), error), "namespace remove prim");
    require(!stage->GetPrimAtPath(SdfPath("/Moved")), "namespace remove materialized");

    stage->DefinePrim(SdfPath("/World/A"));
    stage->DefinePrim(SdfPath("/World/B"));
    stage->DefinePrim(SdfPath("/World/B/Child"));
    require(editor.removePrims({ SdfPath("/World/A"), SdfPath("/World/B"), SdfPath("/World/B/Child") }, error),
            "namespace batch remove");
    require(!stage->GetPrimAtPath(SdfPath("/World/A")) && !stage->GetPrimAtPath(SdfPath("/World/B")),
            "namespace batch remove covers descendants");
}

void
usdPathUtilsApi()
{
    const auto stage = UsdStage::CreateInMemory();
    stage->DefinePrim(SdfPath("/Root"));
    stage->DefinePrim(SdfPath("/Root/Name"));

    require(stageviz::identifier::makeSafeIdentifier(stage, SdfPath("/Root"), "123 bad name") == "_23_bad_name",
            "identifier sanitizes invalid leading digit and spaces");
    require(stageviz::identifier::makeSafeIdentifier(stage, SdfPath("/Root"), "Name") == "Name_1",
            "identifier uniquifies sibling name");
    require(stageviz::identifier::makeSafeIdentifier(stage, SdfPath("/Root"), "Name", SdfPath("/Root/Name")) == "Name",
            "identifier ignore path supports rename");

    const QList<SdfPath> input { SdfPath("/A/B"), SdfPath("/A"), SdfPath("/C"), SdfPath("/A/B"), SdfPath() };
    require(stageviz::path::uniquePaths(input) == QList<SdfPath>({ SdfPath("/A/B"), SdfPath("/A"), SdfPath("/C") }),
            "uniquePaths preserves first occurrence");
    const QList<SdfPath> roots = stageviz::path::minimalRootPaths(input);
    require(roots.contains(SdfPath("/A")) && roots.contains(SdfPath("/C")) && roots.size() == 2,
            "minimalRootPaths removes covered descendants");
    require(stageviz::path::minimalRootPaths({ SdfPath("/A/Child"), SdfPath("/Z"), SdfPath("/A/Child"), SdfPath() })
                == QList<SdfPath>({ SdfPath("/Z"), SdfPath("/A/Child") }),
            "native reduction preserves depth ordering");
    const QList<SdfPath> top = stageviz::path::topLevelPaths({ SdfPath("/A"), SdfPath("/A/B"), SdfPath("/C") });
    require(top.contains(SdfPath("/A")) && top.contains(SdfPath("/C")) && top.size() == 2,
            "topLevelPaths removes descendants");
    require(stageviz::path::isAffectedPath(SdfPath("/A/B.attr"), SdfPath("/A")), "property path affected by root");
    require(stageviz::path::isWithinRoots({ SdfPath("/A") }, SdfPath("/A/B")), "path lies within mask root");
    require(stageviz::path::isWithinRoots({}, SdfPath("/Anything")), "empty mask covers all paths");
    require(stageviz::path::isCoveredByRoots({ SdfPath("/A") }, SdfPath("/A/B")), "selection root covers descendant");
    require(stageviz::path::removeAffectedPaths({ SdfPath("/A"), SdfPath("/B/C") }, { SdfPath("/B") })
                == QList<SdfPath>({ SdfPath("/A") }),
            "removeAffectedPaths removes covered selection");
    require(stageviz::path::remapAffectedPaths({ SdfPath("/A"), SdfPath("/A/B"), SdfPath("/C") }, SdfPath("/A"),
                                               SdfPath("/D"))
                == QList<SdfPath>({ SdfPath("/D"), SdfPath("/D/B"), SdfPath("/C") }),
            "remapAffectedPaths preserves suffixes");
    QList<SdfPath> appended { SdfPath("/A") };
    stageviz::path::appendUnique(appended, SdfPath("/A"));
    stageviz::path::appendUnique(appended, SdfPath("/B"));
    require(appended == QList<SdfPath>({ SdfPath("/A"), SdfPath("/B") }), "appendUnique deduplicates");

    TfTokenVector order { TfToken("A"), TfToken("B"), TfToken("C") };
    require(stageviz::stage::removeChildOrderToken(order, TfToken("B"))
                == TfTokenVector({ TfToken("A"), TfToken("C") }),
            "remove child order token");
    require(stageviz::stage::insertChildOrderToken(order, TfToken("D"), 1)
                == TfTokenVector({ TfToken("A"), TfToken("D"), TfToken("B"), TfToken("C") }),
            "insert child order token");
    require(stageviz::stage::remapChildOrder(order, TfToken("B"), TfToken("X"))
                == TfTokenVector({ TfToken("A"), TfToken("X"), TfToken("C") }),
            "remap child order token");
}

void
transformInstanceTargets()
{
    const auto stage = UsdStage::CreateInMemory();
    const SdfPath source("/Source"), cube("/Source/Cube"), instance("/Instances/A"), external("/Instances/B");
    UsdGeomXform::Define(stage, source);
    UsdGeomCube::Define(stage, cube);
    UsdGeomXform::Define(stage, SdfPath("/Instances"));
    // Point-instancer prototypes are ordinary scene prims, not native USD
    // prototypes. Neither they nor bare instanceable prims imply instances.
    const auto points = stage->DefinePrim(SdfPath("/Points"), TfToken("PointInstancer"));
    points.CreateRelationship(TfToken("prototypes")).SetTargets({ source });
    const auto empty = UsdGeomXform::Define(stage, SdfPath("/Empty")).GetPrim();
    empty.SetInstanceable(true);
    require(stage->GetPrototypes().empty() && !empty.IsInstance(), "ordinary stage has no native prototypes");
    require(stageviz::stage::transformEditTargetPaths(stage, { cube }) == QList<SdfPath> { cube },
            "ordinary and point-instancer source geometry keeps its own transform target");
    require(stageviz::stage::transformPreservationPaths(stage, { source }).isEmpty(),
            "ordinary stage has no shared native instances to preserve");

    auto inst = UsdGeomXform::Define(stage, instance).GetPrim();
    inst.GetReferences().AddInternalReference(source);
    inst.SetInstanceable(true);
    require(inst.IsInstance() && !stage->GetPrototypes().empty(), "internal reference creates a native prototype");
    require(stageviz::stage::transformEditTargetPaths(stage, { cube }) == QList<SdfPath> { cube },
            "ordinary source children remain independently editable with native instances");
    require(stageviz::stage::transformEditTargetPaths(stage, { cube, instance })
                == QList<SdfPath>({ source, instance }),
            "mixed source and instance selections avoid applying shared edits twice");
    require(stageviz::stage::transformEditTargetPaths(stage, { instance.AppendChild(TfToken("Cube")) })
                == QList<SdfPath> { instance },
            "native instance proxies resolve to their instance root");
    require(stageviz::stage::transformPreservationPaths(stage, { source }) == QList<SdfPath> { instance },
            "shared internal instance roots are preserved when editing the source");

    const auto asset = UsdStage::CreateInMemory();
    UsdGeomXform::Define(asset, SdfPath("/Model"));
    UsdGeomCube::Define(asset, SdfPath("/Model/Part"));
    auto ext = UsdGeomXform::Define(stage, external).GetPrim();
    ext.GetReferences().AddReference(asset->GetRootLayer()->GetIdentifier(), SdfPath("/Model"));
    ext.SetInstanceable(true);
    require(ext.IsInstance(), "external reference is a native instance");
    require(stageviz::stage::transformPreservationPaths(stage, { source }) == QList<SdfPath> { instance },
            "external source layers are not mistaken for local shared sources");
    require(stageviz::stage::transformEditTargetPaths(stage, { external.AppendChild(TfToken("Part")) })
                == QList<SdfPath> { external },
            "external instance proxies keep their own instance target");

    inst.SetActive(false);
    require(stageviz::stage::transformEditTargetPaths(stage, { cube }) == QList<SdfPath> { cube },
            "deactivation removes internal source redirection even with other prototypes present");
    ext.SetActive(false);
    require(stage->GetPrototypes().empty(), "deactivating all native instances removes their prototypes");
    require(stageviz::stage::transformPreservationPaths(stage, { source }).isEmpty(),
            "no stale source mapping survives prototype removal");
    stage->GetPrimAtPath(instance).SetActive(true);
    stage->GetPrimAtPath(source).GetPayloads().AddPayload(asset->GetRootLayer()->GetIdentifier(), SdfPath("/Model"));
    stage->Unload(instance);
    require(!stage->GetPrimAtPath(instance).IsLoaded(), "instance payload unloaded");
    require(stageviz::stage::transformEditTargetPaths(stage, { cube }) == QList<SdfPath> { cube },
            "unloaded instances do not redirect source transforms");
    stage->Load(instance);
    require(stageviz::stage::transformEditTargetPaths(stage, { cube }) == QList<SdfPath> { cube },
            "loading an instance does not promote ordinary source child edits");
}

void
transformSourceChildApi()
{
    Session current;
    require(current.newStage(), "new source child transform stage");
    const auto stage = current.stage();
    const SdfPath source("/World/Source"), sphere("/World/Source/Sphere"), cube("/World/Source/Cube");
    const SdfPath instance("/World/Instance");
    UsdGeomXform::Define(stage, source).AddTranslateOp().Set(GfVec3d(2, 0, 0));
    const auto child = UsdGeomXformable(stage->DefinePrim(sphere, TfToken("Sphere")));
    child.AddTranslateOp().Set(GfVec3d(0, 3, 0));
    UsdGeomCube::Define(stage, cube).AddTranslateOp().Set(GfVec3d(0, -3, 0));
    auto copy = UsdGeomXform::Define(stage, instance);
    require(copy.GetPrim().GetReferences().AddInternalReference(source), "instance source hierarchy");
    copy.GetPrim().SetInstanceable(true);
    copy.MakeMatrixXform().Set(GfMatrix4d(1).SetTranslate(GfVec3d(10, 0, 0)));
    current.selectionList()->updatePaths({ sphere });
    const QList<SdfPath> unchanged { source, cube, instance, SdfPath("/World/Instance/Cube") };
    QList<GfMatrix4d> before;
    QString error;
    for (const SdfPath& path : unchanged) {
        GfMatrix4d world(1);
        require(stageviz::stage::worldTransform(stage, path, world, error), "capture unaffected source sibling/root");
        before.append(world);
    }
    std::string original;
    stage->GetRootLayer()->ExportToString(&original);
    const QList<GfMatrix4d> deltas { GfMatrix4d(1).SetTranslate(GfVec3d(1, 2, 3)),
                                     GfMatrix4d(1).SetRotate(GfRotation(GfVec3d::ZAxis(), 25)),
                                     GfMatrix4d(1).SetScale(GfVec3d(1.2, .8, 1.1)) };
    for (const GfMatrix4d& delta : deltas) {
        GfMatrix4d childBefore(1);
        require(stageviz::stage::worldTransform(stage, sphere, childBefore, error), "capture selected source child");
        stageviz::TransformOperation operation;
        require(stageviz::beginTransformOperation(stage, { sphere }, operation, error),
                "capture source child operation");
        require(operation.paths == QList<SdfPath> { sphere } && operation.targetCount == 1,
                "source child is the only authored transform target");
        QStringList errors;
        const auto prepared = stageviz::prepareTransforms(stage, operation.paths, operation.edit.before, &errors);
        require(errors.isEmpty(), "prepare source child transform");
        require(stageviz::applyTransformOperation(stage, operation, prepared, delta, &errors),
                "preview source child delta");
        const auto verify = [&]() {
            for (qsizetype i = 0; i < unchanged.size(); ++i) {
                GfMatrix4d world(1);
                require(stageviz::stage::worldTransform(stage, unchanged.at(i), world, error), "read unaffected prim");
                require(GfIsClose(world, before.at(i), 1e-6),
                        "source child edit leaves siblings and group roots fixed");
            }
            GfMatrix4d world(1), proxy(1);
            require(stageviz::stage::worldTransform(stage, sphere, world, error), "read moved source child");
            require(GfIsClose(world, childBefore * delta, 1e-6), "selected source child receives requested delta");
            require(stageviz::stage::worldTransform(stage, SdfPath("/World/Instance/Sphere"), proxy, error),
                    "read corresponding instance child");
            require(GfIsClose(proxy, world * before.at(0).GetInverse() * before.at(2), 1e-6),
                    "instance child inherits shared source edit in its own placement");
            require(stage->GetPrimAtPath(instance).IsInstance(), "source edit retains native instancing");
            require(current.selectionList()->paths() == QList<SdfPath> { sphere }, "source child selection retained");
        };
        verify();
        auto command = stageviz::setTransforms(operation);
        undoCommand(command, current);
        std::string restored;
        stage->GetRootLayer()->ExportToString(&restored);
        require(restored == original, "source child undo restores exact authored layer");
        executeCommand(command, current);
        verify();
        undoCommand(command, current);
    }
}

void
qtPathHashApi()
{
    QList<SdfPath> paths { SdfPath(),
                           SdfPath("/"),
                           SdfPath("."),
                           SdfPath(".."),
                           SdfPath("../Relative"),
                           SdfPath("/World/A"),
                           SdfPath("/World/A.attr"),
                           SdfPath("/World/A.rel[/World/B]"),
                           SdfPath("/World/A{variant=x}Child"),
                           SdfPath("Relative.attr") };
    for (int i = 0; i < 50000; ++i)
        paths.append(SdfPath("/World/Assembly/Part_" + std::to_string(i) + "/Mesh"));
    for (size_t seed : { size_t(0), size_t(1), std::numeric_limits<size_t>::max() }) {
        for (const auto& path : paths)
            require(qHash(path, seed) == qHash(SdfPath(path.GetString()), seed),
                    "equal USD paths have equal seeded Qt hashes, including non-prim paths");
    }
    QHash<SdfPath, qsizetype> values;
    QSet<SdfPath> membership;
    for (qsizetype i = 0; i < paths.size(); ++i) {
        values.insert(paths.at(i), i);
        membership.insert(paths.at(i));
    }
    require(values.size() == paths.size() && membership.size() == paths.size(),
            "Qt path containers retain distinct empty, root, variant, relative, property and large prim paths");
    for (qsizetype i = 0; i < paths.size(); ++i) {
        const SdfPath reparsed(paths.at(i).GetString());
        require(values.value(reparsed, -1) == i && membership.contains(reparsed),
                "Qt containers resolve reparsed USD paths independently of their source object");
    }
    for (qsizetype i = paths.size(); i-- > 0;) {
        require(values.remove(paths.at(i)) == 1 && membership.remove(paths.at(i)),
                "Qt path containers support removal after rehashing");
    }
    require(values.isEmpty() && membership.isEmpty(), "all Qt path keys were removed");
}

void
indexedPathApi()
{
    const QList<SdfPath> roots {
        SdfPath("/A"), SdfPath("/A/B"), SdfPath("/C.attr"), SdfPath("Relative"), SdfPath("/Variant{model=x}"), SdfPath()
    };
    const stageviz::path::PathIndex index(roots);
    for (const auto& path :
         { SdfPath("/A/B/C"), SdfPath("/AB"), SdfPath("/C"), SdfPath("/C.attr"), SdfPath("Relative/Child"),
           SdfPath("Other"), SdfPath("/Variant{model=x}Child"), SdfPath(), SdfPath("/") }) {
        bool covered = false;
        for (const auto& root : roots)
            covered = covered || (!root.IsEmpty() && path.HasPrefix(root));
        require(index.covers(path) == covered, "indexed coverage matches USD prefix semantics");
    }
    require(index.nearestAncestor(SdfPath("/A/B/C")) == SdfPath("/A/B"), "nearest indexed ancestor");
    require(index.outermostAncestor(SdfPath("/A/B/C")) == SdfPath("/A"), "outermost indexed ancestor");
    const stageviz::path::PathRelations relations({ SdfPath("/A/B"), SdfPath("/C.attr") });
    require(relations.intersects(SdfPath("/A")) && relations.intersects(SdfPath("/A/B/C"))
                && !relations.intersects(SdfPath("/AB")) && !relations.intersects(SdfPath()),
            "relation index tests both ancestors and descendants without sibling collisions");
    const QList<SdfPath> relativeRoots { SdfPath(".."), SdfPath("../A"), SdfPath("Relative") };
    const stageviz::path::PathIndex relativeIndex(relativeRoots);
    for (const auto& query : { SdfPath(".."), SdfPath("../A/B"), SdfPath("../../B"), SdfPath(".") }) {
        bool covered = false;
        for (const auto& root : relativeRoots)
            covered = covered || query.HasPrefix(root);
        require(relativeIndex.covers(query) == covered, "relative parent queries terminate and preserve USD semantics");
    }
    require(!stageviz::path::PathIndex().covers(SdfPath("/A")), "empty index covers nothing");
    require(stageviz::path::PathIndex({ SdfPath("/") }).covers(SdfPath("/A")), "absolute root covers prims");
    QList<SdfPath> inputs;
    for (int i = 0; i < 50000; ++i) {
        const SdfPath path("/World/P" + std::to_string(i) + "/Child");
        inputs.append(path);
        inputs.append(path);
    }
    inputs.append(SdfPath("/World"));
    require(stageviz::path::stableRootPaths(inputs) == QList<SdfPath> { SdfPath("/World") },
            "late ancestor reduces a large duplicate selection");
    require(stageviz::path::sortedRootPaths(inputs) == QList<SdfPath> { SdfPath("/World") },
            "sorted roots reduce a large duplicate selection");
    inputs = { SdfPath("/B/Child"), SdfPath("/A"), SdfPath("/B"), SdfPath("/A"), SdfPath() };
    require(stageviz::path::stableRootPaths(inputs) == QList<SdfPath> { SdfPath("/A"), SdfPath("/B") },
            "stable roots retain surviving input order");
    const QList<SdfPath> mixed { SdfPath("/Z"),
                                 SdfPath("/A/Child"),
                                 SdfPath("/A"),
                                 SdfPath("/A.attr"),
                                 SdfPath("Relative/Child"),
                                 SdfPath("Relative"),
                                 SdfPath("../A"),
                                 SdfPath(".."),
                                 SdfPath("/Var{v=x}Child"),
                                 SdfPath("/Var{v=x}"),
                                 SdfPath("/A"),
                                 SdfPath() };
    QList<SdfPath> expected;
    for (const auto& candidate : stageviz::path::uniquePaths(mixed)) {
        bool child = false;
        for (const auto& root : mixed)
            child = child || (candidate != root && candidate.HasPrefix(root));
        if (!child)
            expected.append(candidate);
    }
    std::sort(expected.begin(), expected.end());
    require(stageviz::path::sortedRootPaths(mixed) == expected,
            "sorted roots match prefix semantics for properties, variants, relative parents, duplicates and empties");
    QList<SdfPath> output { SdfPath("/A") };
    stageviz::path::PathCollector collector(output);
    for (const auto& path : inputs)
        collector.append(path);
    require(output == QList<SdfPath> { SdfPath("/A"), SdfPath("/B/Child"), SdfPath("/B") },
            "collector preserves initial values and insertion order");
    stageviz::NoticeBatch batch;
    stageviz::NoticeEntry entry;
    entry.path = SdfPath("/A.xformOp:transform");
    entry.changedInfoOnly = true;
    batch.entries.append(entry);
    require(stageviz::notice::onlyTransformProperties(batch), "transform values retain topology counts");
    batch.entries.first().changedInfoOnly = false;
    require(stageviz::notice::onlyTransformProperties(batch), "new transform attributes retain topology counts");
    stageviz::NoticeEntry stackRefresh;
    stackRefresh.path = SdfPath("/A");
    stackRefresh.changedInfoOnly = true;
    batch.entries.append(stackRefresh);
    require(stageviz::notice::onlyTransformProperties(batch), "stronger transform over stack refresh retains counts");
    batch.entries.last().changedFields = { TfToken("typeName") };
    require(!stageviz::notice::onlyTransformProperties(batch), "named prim fields remain conservative");
    batch.entries.removeLast();
    batch.entries.first().path = SdfPath("/A.points");
    require(!stageviz::notice::onlyTransformProperties(batch), "geometry changes invalidate counts");
    batch.entries.first().path = SdfPath("/A");
    require(!stageviz::notice::onlyTransformProperties(batch), "prim changes invalidate counts");
}

void
batchedTransformAuthoring()
{
    const auto source = UsdStage::CreateInMemory();
    QList<SdfPath> paths;
    for (int i = 0; i < 1000; ++i) {
        const SdfPath path("/World/Assembly/P" + std::to_string(i));
        UsdGeomCube::Define(source, path);
        paths.append(path);
    }
    const auto stage = UsdStage::CreateInMemory();
    stage->GetRootLayer()->GetSubLayerPaths().push_back(source->GetRootLayer()->GetIdentifier());
    // An existing inert ancestor must survive; only our new Assembly over goes.
    SdfCreatePrimInLayer(stage->GetRootLayer(), SdfPath("/World"));
    std::string original;
    stage->GetRootLayer()->ExportToString(&original);
    stageviz::TransformOperation operation;
    QString error;
    require(stageviz::beginTransformOperation(stage, paths, operation, error), "capture composed transform targets");
    QStringList errors;
    const auto prepared = stageviz::prepareTransforms(stage, operation.paths, operation.edit.before, &errors);
    require(errors.isEmpty() && prepared.size() == paths.size(), "batch creates previously absent attributes");
    const GfMatrix4d delta = GfMatrix4d(1).SetTranslate(GfVec3d(3, 4, 5));
    require(stageviz::applyTransformOperation(stage, operation, prepared, delta, &errors), "batch preview applies");
    UsdGeomXformCache cache(UsdTimeCode::Default());
    for (const auto& path : paths)
        require(GfIsClose(cache.GetLocalToWorldTransform(stage->GetPrimAtPath(path)), delta, 1e-8),
                "all composed targets receive preview");
    require(stageviz::restoreTransformOperation(stage, operation, &errors), "batch undo restores opinions");
    std::string restored;
    stage->GetRootLayer()->ExportToString(&restored);
    require(restored == original, "batch undo removes new ancestors and retains preexisting inert overs");
    require(!source->GetPrimAtPath(paths.first()).GetAttribute(TfToken("xformOp:transform")),
            "weaker geometry remains unchanged");

    const auto variantStage = UsdStage::CreateInMemory();
    const auto model = UsdGeomXform::Define(variantStage, SdfPath("/Model"));
    auto variants = model.GetPrim().GetVariantSets().AddVariantSet("shape");
    variants.AddVariant("test");
    variants.SetVariantSelection("test");
    {
        UsdEditContext context(variants.GetVariantEditContext());
        UsdGeomCube::Define(variantStage, SdfPath("/Model/Child"));
    }
    variantStage->GetRootLayer()->ExportToString(&original);
    UsdEditContext context(variants.GetVariantEditContext());
    for (const auto& target : { SdfPath("/Model/Child"), SdfPath("/Model") }) {
        require(stageviz::beginTransformOperation(variantStage, { target }, operation, error),
                "capture mapped variant transform target");
        const auto mapped = stageviz::prepareTransforms(variantStage, operation.paths, operation.edit.before, &errors);
        require(errors.isEmpty() && mapped.size() == 1, "prepare mapped variant transform override");
        require(stageviz::applyTransformOperation(variantStage, operation, mapped, delta, &errors),
                "apply mapped variant transform");
        require(bool(variantStage->GetRootLayer()->GetAttributeAtPath(
                    variantStage->GetEditTarget().MapToSpecPath(target).AppendProperty(TfToken("xformOp:transform")))),
                "transform attribute belongs to the mapped variant owner");
        require(!variantStage->GetRootLayer()->GetAttributeAtPath(SdfPath("/Model.xformOp:transform")),
                "variant-root transform does not escape into the model's nonvariant spec");
        require(!variantStage->GetRootLayer()->GetPrimAtPath(SdfPath("/Model/Child")),
                "mapped transform never authors outside its variant");
        require(stageviz::restoreTransformOperation(variantStage, operation, &errors), "restore mapped transform");
        variantStage->GetRootLayer()->ExportToString(&restored);
        require(restored == original, "mapped transform undo restores exact layer text");
    }
}

void
bboxCacheInvalidation()
{
    Session session;
    require(session.newStage(), "new bounds cache stage");
    const auto stage = session.stage();
    UsdGeomXform::Define(stage, SdfPath("/World/Parent"));
    const auto cube = UsdGeomCube::Define(stage, SdfPath("/World/Parent/Cube"));
    const auto matches = [](const GfBBox3d& actual, const GfBBox3d& expected) {
        const auto a = actual.ComputeAlignedRange(), b = expected.ComputeAlignedRange();
        return a.IsEmpty() == b.IsEmpty()
               && (a.IsEmpty() || (GfIsClose(a.GetMin(), b.GetMin(), 1e-8) && GfIsClose(a.GetMax(), b.GetMax(), 1e-8)));
    };
    const auto check = [&](const UsdPrim& prim) {
        UsdGeomBBoxCache reference(UsdTimeCode::Default(), UsdGeomImageable::GetOrderedPurposeTokens(), true);
        GfBBox3d actual;
        {
            QReadLocker lock(session.stageLock());
            stageviz::bbox::CacheGuard cache;
            actual = cache.ComputeWorldBound(prim);
        }
        require(matches(actual, reference.ComputeWorldBound(prim)), "shared bounds match a fresh USD cache");
        require(matches(session.boundingBox(), reference.ComputeWorldBound(stage->GetPseudoRoot())),
                "session aggregate notices mutations before deferred Qt delivery");
        // Preserve the existing framing policy, including explicitly requested
        // invisible descendants and overlapping parent/child selections.
        UsdGeomBBoxCache geometry(UsdTimeCode::Default(),
                                  { UsdGeomTokens->default_, UsdGeomTokens->proxy, UsdGeomTokens->render }, true);
        GfRange3d selectedRange;
        for (const UsdPrim& descendant : UsdPrimRange(stage->GetPseudoRoot())) {
            if (descendant.IsActive() && descendant.IsDefined() && UsdGeomImageable(descendant))
                selectedRange.UnionWith(geometry.ComputeWorldBound(descendant).ComputeAlignedRange());
        }
        const QList<SdfPath> selection { SdfPath("/World"), cube.GetPath(), SdfPath("/Missing") };
        for (int repeat = 0; repeat < 2; ++repeat)
            require(matches(session.boundingBox(selection), GfBBox3d(selectedRange)),
                    "cold and warm selection bounds retain traversal and purpose semantics");
    };
    check(cube.GetPrim());
    const auto translate = cube.AddTranslateOp();
    translate.Set(GfVec3d(10, 20, 30));
    check(cube.GetPrim());  // No event processing: the Qt notice batch is still pending.
    UsdGeomXformable(stage->GetPrimAtPath(SdfPath("/World/Parent"))).AddScaleOp().Set(GfVec3f(-2, 3, 4));
    check(cube.GetPrim());
    cube.GetSizeAttr().Set(7.0);
    check(cube.GetPrim());
    cube.GetVisibilityAttr().Set(UsdGeomTokens->invisible);
    check(stage->GetPseudoRoot());
    cube.GetVisibilityAttr().Set(UsdGeomTokens->inherited);
    check(stage->GetPseudoRoot());
    translate.Set(GfVec3d(-3, 4, 5));
    check(cube.GetPrim());
    cube.GetPrim().SetActive(false);
    check(stage->GetPseudoRoot());
    cube.GetPrim().SetActive(true);
    check(stage->GetPseudoRoot());
    const auto guide = UsdGeomCube::Define(stage, SdfPath("/World/Guide"));
    guide.CreatePurposeAttr().Set(UsdGeomTokens->guide);
    guide.AddTranslateOp().Set(GfVec3d(1000, 0, 0));
    check(stage->GetPseudoRoot());
    require(session.boundingBox({ guide.GetPath() }).ComputeAlignedRange().IsEmpty(),
            "selection bounds exclude guides while aggregate bounds include them");
    guide.CreatePurposeAttr().Set(UsdGeomTokens->render);
    check(stage->GetPseudoRoot());
    cube.SetResetXformStack(true);
    check(cube.GetPrim());
    require(session.close(), "close releases cached selection prims");
    require(session.newStage(), "replace bounds cache stage");
    const auto replacement = UsdGeomCube::Define(session.stage(), SdfPath("/World/Parent/Cube"));
    replacement.GetSizeAttr().Set(40.0);
    require(matches(session.boundingBox({ replacement.GetPath() }),
                    UsdGeomBBoxCache(UsdTimeCode::Default(), { UsdGeomTokens->default_ }, true)
                        .ComputeWorldBound(replacement.GetPrim())),
            "replacement stage with identical paths cannot reuse old bounds");
}

void
batchedAttributeAuthoring()
{
    Session session;
    require(session.newStage(), "new composed attribute stage");
    const auto source = UsdStage::CreateInMemory();
    QList<SdfPath> paths, properties;
    for (int i = 0; i < 256; ++i) {
        const SdfPath path("/Assembly/P" + std::to_string(i));
        UsdGeomCube::Define(source, path);
        paths.append(path);
        properties.append(path.AppendProperty(TfToken("custom:batch")));
    }
    const auto stage = session.stage();
    stage->GetRootLayer()->GetSubLayerPaths().push_back(source->GetRootLayer()->GetIdentifier());
    auto add = stageviz::addAttributes(paths, TfToken("custom:batch"), SdfValueTypeNames->Float, true);
    executeCommand(add, session);
    for (const auto& property : properties) {
        float value = -1;
        const auto attr = stage->GetAttributeAtPath(property);
        require(attr && attr.Get(&value) && value == 0.0f, "composed batch attribute created with default");
    }
    const auto first = stage->GetAttributeAtPath(properties.first());
    first.Set(3.0f, UsdTimeCode(1));
    first.SetDocumentation("retained batch metadata");
    std::string original, restored;
    stage->GetRootLayer()->ExportToString(&original);
    auto rename = stageviz::renameAttributes(properties, TfToken("custom:renamed"));
    executeCommand(rename, session);
    for (const auto& path : paths) {
        require(!stage->GetAttributeAtPath(path.AppendProperty(TfToken("custom:batch")))
                    && stage->GetAttributeAtPath(path.AppendProperty(TfToken("custom:renamed"))),
                "all composed custom attributes renamed");
    }
    float sample = 0;
    const auto renamed = stage->GetAttributeAtPath(paths.first().AppendProperty(TfToken("custom:renamed")));
    require(renamed.Get(&sample, UsdTimeCode(1)) && sample == 3.0f
                && renamed.GetDocumentation() == "retained batch metadata",
            "rename retains time samples and metadata");
    undoCommand(rename, session);
    stage->GetRootLayer()->ExportToString(&restored);
    require(restored == original, "batch rename undo restores exact authored specs");
    auto remove = stageviz::removeAttributes(properties);
    executeCommand(remove, session);
    for (const auto& property : properties)
        require(!stage->GetAttributeAtPath(property), "batch custom attributes removed");
    undoCommand(remove, session);
    stage->GetRootLayer()->ExportToString(&restored);
    require(restored == original, "batch removal undo restores exact authored specs");
    undoCommand(add, session);
    for (const auto& property : properties) {
        require(!stage->GetAttributeAtPath(property), "batch creation undo removes new attributes");
        require(!source->GetAttributeAtPath(property), "batch operations never author into weaker source");
    }

    Session mappedSession;
    require(mappedSession.newStage(), "new mapped attribute stage");
    const auto mappedStage = mappedSession.stage();
    const auto model = UsdGeomXform::Define(mappedStage, SdfPath("/Model"));
    auto variants = model.GetPrim().GetVariantSets().AddVariantSet("shape");
    variants.AddVariant("test");
    variants.SetVariantSelection("test");
    UsdEditContext context(variants.GetVariantEditContext());
    UsdGeomCube::Define(mappedStage, SdfPath("/Model/Child"));
    const auto mappedLayer = mappedStage->GetRootLayer();
    std::string mappedOriginal, mappedAdded, mappedRestored;
    mappedLayer->ExportToString(&mappedOriginal);
    const QList<SdfPath> mappedPaths { SdfPath("/Model"), SdfPath("/Model/Child") };
    const QList<SdfPath> mappedProperties { SdfPath("/Model.custom:mapped"), SdfPath("/Model/Child.custom:mapped") };
    auto mappedAdd = stageviz::addAttributes(mappedPaths, TfToken("custom:mapped"), SdfValueTypeNames->Float, true);
    executeCommand(mappedAdd, mappedSession);
    for (const auto& path : mappedProperties) {
        require(bool(mappedStage->GetAttributeAtPath(path)), "mapped attribute composes at scene path");
        require(mappedLayer->GetPropertyAtPath(mappedStage->GetEditTarget().MapToSpecPath(path))
                    && !mappedLayer->GetPropertyAtPath(path),
                "mapped attribute stays inside variant namespace");
    }
    mappedLayer->ExportToString(&mappedAdded);
    auto mappedRename = stageviz::renameAttributes(mappedProperties, TfToken("custom:renamed"));
    executeCommand(mappedRename, mappedSession);
    for (const auto& path : mappedPaths)
        require(bool(mappedStage->GetAttributeAtPath(path.AppendProperty(TfToken("custom:renamed")))),
                "mapped attribute rename composes");
    undoCommand(mappedRename, mappedSession);
    mappedLayer->ExportToString(&mappedRestored);
    require(mappedRestored == mappedAdded, "mapped rename undo restores exact layer text");
    auto mappedRemove = stageviz::removeAttributes(mappedProperties);
    executeCommand(mappedRemove, mappedSession);
    for (const auto& path : mappedProperties)
        require(!mappedStage->GetAttributeAtPath(path), "mapped attribute removal composes");
    undoCommand(mappedRemove, mappedSession);
    mappedLayer->ExportToString(&mappedRestored);
    require(mappedRestored == mappedAdded, "mapped removal snapshots restore the variant owner");
    undoCommand(mappedAdd, mappedSession);
    mappedLayer->ExportToString(&mappedRestored);
    require(mappedRestored == mappedOriginal, "mapped attribute creation undo restores exact layer text");
    executeCommand(mappedAdd, mappedSession);
    undoCommand(mappedAdd, mappedSession);
    mappedLayer->ExportToString(&mappedRestored);
    require(mappedRestored == mappedOriginal, "mapped attribute creation redo stays in its captured namespace");
}

void
specDeletionApi()
{
    require(stageviz::command::summarizeErrors({ "first", "second" }) == "first\nsecond",
            "small error summaries retain their complete diagnostics");
    QStringList errors;
    for (int i = 0; i < 10000; ++i)
        errors.append(QString("failed path %1").arg(i));
    const auto summary = stageviz::command::summarizeErrors(errors);
    require(summary.startsWith("failed path 0\n") && summary.contains("additional errors omitted")
                && summary.size() < 1024,
            "bulk error notifications retain a bounded sample and omission count");
    const auto stage = UsdStage::CreateInMemory();
    const auto layer = stage->GetRootLayer();
    auto keep = UsdGeomCube::Define(stage, SdfPath("/Root/Keep"));
    auto remove = UsdGeomCube::Define(stage, SdfPath("/Root/Remove"));
    const auto attr = keep.GetPrim().CreateAttribute(TfToken("custom:test"), SdfValueTypeNames->Float, true);
    attr.Set(2.0f);
    const auto relationship = keep.GetPrim().CreateRelationship(TfToken("custom:target"));
    relationship.AddTarget(remove.GetPath());
    const auto input = keep.GetPrim().CreateAttribute(TfToken("custom:input"), SdfValueTypeNames->Float, true);
    input.SetConnections({ SdfPath("/Root/Remove.outputs:value") });
    layer->GetPrimAtPath(SdfPath("/Root"))->SetNameChildrenOrder({ TfToken("Remove"), TfToken("Keep") });
    layer->SetRootPrimOrder({ TfToken("Root") });
    // Preserve the previous helper's complete Sdf-layer semantics, including
    // connection/target fields and explicit child/root order metadata.
    for (const auto& path : { attr.GetPath(), relationship.GetPath(), remove.GetPath(), SdfPath("/Root") }) {
        const auto reference = SdfLayer::CreateAnonymous("namespace_delete_reference.usda");
        const auto direct = SdfLayer::CreateAnonymous("direct_delete.usda");
        reference->TransferContent(layer);
        direct->TransferContent(layer);
        SdfBatchNamespaceEdit edits;
        edits.Add(path, SdfPath::EmptyPath());
        require(reference->CanApply(edits) && reference->Apply(edits), "reference namespace deletion succeeds");
        require(path.IsPropertyPath() ? stageviz::command::removePropertySpec(direct, path)
                                      : stageviz::stage::removePrimSpec(direct, path),
                "direct spec deletion succeeds");
        std::string expected, actual;
        reference->ExportToString(&expected);
        direct->ExportToString(&actual);
        require(actual == expected, "direct deletion preserves the previous complete layer result");
    }
    require(stageviz::command::removePropertySpec(layer, attr.GetPath()), "delete exact attribute spec");
    require(!layer->GetPropertyAtPath(attr.GetPath()) && layer->GetPropertyAtPath(relationship.GetPath()),
            "attribute deletion preserves unrelated relationship");
    require(stageviz::command::removePropertySpec(layer, attr.GetPath()), "absent property deletion is a no-op");
    layer->SetPermissionToEdit(false);
    require(!stageviz::command::removePropertySpec(layer, relationship.GetPath()),
            "readonly property deletion rejected");
    require(!stageviz::stage::removePrimSpec(layer, remove.GetPath()), "readonly prim deletion rejected");
    layer->SetPermissionToEdit(true);
    require(stageviz::command::removePropertySpec(layer, relationship.GetPath()), "delete exact relationship spec");
    require(stageviz::stage::removePrimSpec(layer, remove.GetPath()) && stage->GetPrimAtPath(keep.GetPath()),
            "nested prim deletion preserves siblings");
    require(stageviz::stage::removePrimSpec(layer, SdfPath("/Root")) && !stage->GetPrimAtPath(keep.GetPath()),
            "root prim deletion removes its subtree");
    const auto model = UsdGeomXform::Define(stage, SdfPath("/Model"));
    auto variants = model.GetPrim().GetVariantSets().AddVariantSet("shape");
    variants.AddVariant("test");
    variants.SetVariantSelection("test");
    {
        UsdEditContext context(variants.GetVariantEditContext());
        UsdGeomCube::Define(stage, SdfPath("/Model/Child"));
        const auto specPath = stage->GetEditTarget().MapToSpecPath(SdfPath("/Model/Child"));
        require(stageviz::stage::removePrimSpec(layer, specPath), "delete variant-owned child spec");
        require(!stage->GetPrimAtPath(SdfPath("/Model/Child")), "variant child deletion composed");
    }
    require(stage->GetPrimAtPath(SdfPath("/Model")) && variants.HasAuthoredVariantSelection(),
            "variant child deletion preserves model and variant selection");
}

void
usdStageUtilsApi()
{
    const auto stage = UsdStage::CreateInMemory();
    const UsdGeomXform world = UsdGeomXform::Define(stage, SdfPath("/World"));
    const UsdGeomCube visible = UsdGeomCube::Define(stage, SdfPath("/World/Visible"));
    const UsdGeomCube hidden = UsdGeomCube::Define(stage, SdfPath("/World/Hidden"));
    visible.CreateSizeAttr(VtValue(2.0));
    hidden.CreateSizeAttr(VtValue(2.0));

    QString error;
    const SdfLayerHandle root = stage->GetRootLayer();
    require(stageviz::layer::validatePrim(stage, root, SdfPath("/World"), error), "validate authored prim");
    require(stageviz::layer::validateParent(stage, root, SdfPath("/World"), error), "validate authored parent");
    require(stageviz::stage::isAuthored(stage, SdfPath("/World")), "authored prim query");
    require(stageviz::stage::isAuthoredInLayer(stage, root, SdfPath("/World")), "authored layer query");
    require(stageviz::stage::isStrongestInLayer(stage, root, SdfPath("/World")), "strongest layer query");
    require(stageviz::stage::isEditable(stage, SdfPath("/World")), "editable authored xform");
    require(stageviz::stage::isTransformEditable(stage, SdfPath("/World")), "transform editable query");

    const auto transformInstanceStage = UsdStage::CreateInMemory();
    const UsdPrim instanceSource = UsdGeomXform::Define(transformInstanceStage, SdfPath("/World/Source")).GetPrim();
    instanceSource.SetInstanceable(true);
    UsdGeomCube::Define(transformInstanceStage, SdfPath("/World/Source/Body"));
    const UsdPrim transformInstanceA
        = UsdGeomXform::Define(transformInstanceStage, SdfPath("/World/Instance_A")).GetPrim();
    require(transformInstanceA.GetReferences().AddInternalReference(instanceSource.GetPath()),
            "author transform instance A reference");
    transformInstanceA.SetInstanceable(true);
    const UsdPrim transformInstanceB
        = UsdGeomXform::Define(transformInstanceStage, SdfPath("/World/Instance_B")).GetPrim();
    require(transformInstanceB.GetReferences().AddInternalReference(instanceSource.GetPath()),
            "author transform instance B reference");
    transformInstanceB.SetInstanceable(true);
    const SdfPath instanceProxyA("/World/Instance_A/Body");
    const SdfPath instanceProxyB("/World/Instance_B/Body");
    require(transformInstanceStage->GetPrimAtPath(instanceProxyA).IsInstanceProxy()
                && transformInstanceStage->GetPrimAtPath(instanceProxyB).IsInstanceProxy(),
            "transform fixture exposes instance proxy children");
    require(stageviz::stage::transformEditTargetPath(transformInstanceStage, instanceProxyA)
                == SdfPath("/World/Instance_A"),
            "transform proxy resolves to its owning instance");
    require(stageviz::stage::transformEditTargetPath(transformInstanceStage,
                                                     instanceProxyB.AppendProperty(TfToken("size")))
                == SdfPath("/World/Instance_B"),
            "transform proxy property resolves to its owning instance");
    require(stageviz::stage::transformEditTargetPaths(transformInstanceStage,
                                                      { instanceProxyA, instanceProxyA, instanceProxyB })
                == QList<SdfPath>({ SdfPath("/World/Instance_A"), SdfPath("/World/Instance_B") }),
            "transform targets deduplicate proxy selections by owning instance");
    require(stageviz::stage::transformEditTargetPaths(transformInstanceStage,
                                                      { instanceProxyA, SdfPath("/World/Instance_A") })
                == QList<SdfPath>({ SdfPath("/World/Instance_A") }),
            "transform targets avoid double-applying selected instance descendants");
    require(!stageviz::stage::boundingBox(transformInstanceStage, { instanceProxyA }).GetRange().IsEmpty(),
            "instance proxy contributes bounds for the selection pivot");
    require(stageviz::stage::transformEditTargetPath(transformInstanceStage, SdfPath("/World/Source"))
                == SdfPath("/World/Source"),
            "ordinary transformable prim resolves to itself");

    stageviz::stage::setVisible(stage, { SdfPath("/World/Hidden") }, false);
    require(!stageviz::stage::isVisible(stage, SdfPath("/World/Hidden")), "visibility hide helper");
    QList<SdfPath> visiblePaths = stageviz::stage::visiblePaths(stage);
    require(visiblePaths.contains(SdfPath("/World/Visible")) && !visiblePaths.contains(SdfPath("/World/Hidden")),
            "visiblePaths respects authored invisibility");
    stageviz::stage::setVisible(stage, { SdfPath("/World") }, false, true);
    require(!stageviz::stage::isVisible(stage, SdfPath("/World/Visible")),
            "recursive visibility applies to descendants");
    stageviz::stage::setVisible(stage, { SdfPath("/World") }, true, true);

    const QList<SdfPath> leaves = stageviz::stage::leafPaths(stage);
    require(leaves.contains(SdfPath("/World/Visible")) && leaves.contains(SdfPath("/World/Hidden")),
            "leafPaths returns terminal prims");
    require(!stageviz::stage::boundingBox(stage, { SdfPath("/World/Visible") }).GetRange().IsEmpty(),
            "boundingBox returns geometry bounds");

    const SdfPath rename = stageviz::stage::buildRenamePath(stage, SdfPath("/World/Visible"), "123 part", error);
    require(rename == SdfPath("/World/_23_part"), "buildRenamePath sanitizes identifier");
    const SdfPath child = stageviz::stage::buildChildPath(stage, SdfPath("/World"), "New Child", error);
    require(child == SdfPath("/World/New_Child"), "buildChildPath sanitizes identifier");
    const SdfPath unique = stageviz::stage::buildUniqueXform(stage, "Visible", SdfPath("/World"));
    require(unique != SdfPath("/World/Visible") && unique.GetParentPath() == SdfPath("/World"),
            "buildUniqueXform avoids existing child");

    TfTokenVector captured;
    require(stageviz::stage::captureChildOrder(stage, SdfPath("/World"), captured), "capture child order");
    TfTokenVector desired = captured;
    std::reverse(desired.begin(), desired.end());
    stageviz::stage::restoreChildOrder(stage, SdfPath("/World"), desired);
    TfTokenVector restored;
    require(stageviz::stage::captureChildOrder(stage, SdfPath("/World"), restored), "recapture child order");
    require(restored == desired, "restore child order");

    GfMatrix4d before;
    require(stageviz::stage::worldTransform(stage, SdfPath("/World"), before, error), "read world transform");
    GfMatrix4d translated(1.0);
    translated.SetTranslate(GfVec3d(5.0, 6.0, 7.0));
    require(stageviz::stage::setWorldTransform(stage, SdfPath("/World"), translated, error), "set world transform");
    GfMatrix4d after;
    require(stageviz::stage::worldTransform(stage, SdfPath("/World"), after, error), "read changed world transform");
    require(GfIsClose(after.ExtractTranslation(), GfVec3d(5.0, 6.0, 7.0), 1e-6), "world transform roundtrip");
    GfVec3d pivot;
    require(stageviz::stage::worldPivot(stage, SdfPath("/World"), pivot, error), "read world pivot");
}

void
usdPayloadUtilsApi()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary directory");
    const QString assetPath = makeAssetFixture(dir.filePath("payload.usda"));
    const auto stage = UsdStage::CreateInMemory();
    stage->DefinePrim(SdfPath("/World"));
    const UsdPrim outer = stage->DefinePrim(SdfPath("/World/Outer"));
    require(outer.GetPayloads().AddPayload(assetPath.toStdString()), "author payload fixture");
    require(stageviz::stage::isPayload(stage, SdfPath("/World/Outer")), "isPayload identifies payload root");
    require(stageviz::stage::isPayloadHierarchy(stage, SdfPath("/World/Outer/Geometry")),
            "isPayloadHierarchy identifies payload descendant");
    require(stageviz::stage::isLoaded(stage, SdfPath("/World/Outer")), "loaded payload query");
    require(stageviz::stage::payloadPaths(stage, { SdfPath("/World/Outer") })
                == QList<SdfPath>({ SdfPath("/World/Outer") }),
            "payloadPaths returns direct payload");
    require(stageviz::stage::nearestPayloadPaths(stage, { SdfPath("/World/Outer/Geometry") })
                == QList<SdfPath>({ SdfPath("/World/Outer") }),
            "nearest payload resolves descendant");
    require(stageviz::stage::outermostPayloadPaths(stage, { SdfPath("/World/Outer") })
                == QList<SdfPath>({ SdfPath("/World/Outer") }),
            "outermost payload returns root");
    require(stageviz::stage::resolvePayloadPaths(stage, { SdfPath("/World/Outer/Geometry") })
                == QList<SdfPath>({ SdfPath("/World/Outer") }),
            "resolvePayloadPaths maps descendant");

    // A source can remain an ordinary prim while being marked instanceable.
    // Its children are composed into real instances as proxies, including
    // payload arcs authored after the instance references.
    const auto instanceStage = UsdStage::CreateInMemory();
    instanceStage->SetLoadRules(UsdStageLoadRules::LoadNone());
    instanceStage->DefinePrim(SdfPath("/World"));
    const UsdPrim source = instanceStage->DefinePrim(SdfPath("/World/Source"), TfToken("Xform"));
    source.SetInstanceable(true);
    const UsdPrim first = instanceStage->DefinePrim(SdfPath("/World/First"), TfToken("Xform"));
    require(first.GetReferences().AddInternalReference(SdfPath("/World/Source")), "author first instance reference");
    first.SetInstanceable(true);
    const UsdPrim second = instanceStage->DefinePrim(SdfPath("/World/Second"), TfToken("Xform"));
    require(second.GetReferences().AddInternalReference(SdfPath("/World/Source")), "author second instance reference");
    second.SetInstanceable(true);
    const UsdPrim sourcePayload = instanceStage->DefinePrim(SdfPath("/World/Source/GeometryPayload"), TfToken("Xform"));
    require(sourcePayload.GetPayloads().AddPayload(assetPath.toStdString()),
            "author payload below instanceable source");

    const SdfPath firstPayloadPath("/World/First/GeometryPayload");
    const SdfPath secondPayloadPath("/World/Second/GeometryPayload");
    const UsdPrim firstPayload = instanceStage->GetPrimAtPath(firstPayloadPath);
    const UsdPrim secondPayload = instanceStage->GetPrimAtPath(secondPayloadPath);
    require(source.IsInstanceable() && !source.IsInstance(), "instanceable source stays an ordinary prim");
    require(first.IsInstance() && second.IsInstance(), "referencing prims compose as instances");
    require(firstPayload && firstPayload.IsInstanceProxy() && firstPayload.HasPayload(),
            "first instance exposes payload proxy");
    require(secondPayload && secondPayload.IsInstanceProxy() && secondPayload.HasPayload(),
            "second instance exposes payload proxy");
    require(!firstPayload.IsLoaded() && !secondPayload.IsLoaded(), "instance proxy payloads honor LoadNone");
    require(stageviz::stage::resolvePayloadPaths(instanceStage, { SdfPath("/World/First") })
                == QList<SdfPath>({ firstPayloadPath }),
            "resolvePayloadPaths finds payloads below an instance root");
    require(stageviz::stage::resolvePayloadPaths(instanceStage, { SdfPath("/World/Second") })
                == QList<SdfPath>({ secondPayloadPath }),
            "resolvePayloadPaths keeps payload paths scoped to the selected instance");
    instanceStage->SetLoadRules(UsdStageLoadRules::LoadAll());
    require(instanceStage->GetPrimAtPath(firstPayloadPath).IsLoaded()
                && instanceStage->GetPrimAtPath(secondPayloadPath).IsLoaded(),
            "instance proxy payloads honor LoadAll");
    require(stageviz::stage::resolvePayloadPaths(instanceStage, { SdfPath("/World/First") })
                == QList<SdfPath>({ firstPayloadPath }),
            "resolvePayloadPaths remains instance-scoped under LoadAll");

    stage->Unload(SdfPath("/World/Outer"));
    require(!stageviz::stage::isLoaded(stage, SdfPath("/World/Outer")), "unloaded payload query");
    stageviz::payload::PayloadState state;
    QString error;
    require(stageviz::payload::applyLoad(stage, SdfPath("/World/Outer"), false, {}, {}, state, error),
            "applyLoad loads payload");
    require(stage->GetPrimAtPath(SdfPath("/World/Outer")).IsLoaded(), "applyLoad changed stage state");
    require(stageviz::payload::restoreState(stage, state, error), "restore payload state");
    require(!stage->GetPrimAtPath(SdfPath("/World/Outer")).IsLoaded(), "restoreState restores prior unload");

    stage->Load(SdfPath("/World/Outer"));
    stageviz::payload::PayloadState unloadState;
    require(stageviz::payload::applyUnload(stage, SdfPath("/World/Outer"), unloadState, error),
            "applyUnload unloads payload");
    require(!stage->GetPrimAtPath(SdfPath("/World/Outer")).IsLoaded(), "applyUnload changed stage state");
    require(stageviz::payload::restoreState(stage, unloadState, error), "restore unloaded state");
    require(stage->GetPrimAtPath(SdfPath("/World/Outer")).IsLoaded(), "restoreState restores prior load");

    UsdStageLoadRules rules = UsdStageLoadRules::LoadAll();
    rules.AddRule(SdfPath("/World/Outer"), UsdStageLoadRules::NoneRule);
    const UsdStageLoadRules remapped = stageviz::stage::remapLoadRules(rules, SdfPath("/World/Outer"),
                                                                       SdfPath("/World/Renamed"));
    require(remapped.GetEffectiveRuleForPath(SdfPath("/World/Renamed/Child")) == UsdStageLoadRules::NoneRule,
            "remapLoadRules moves inherited policy");
}

void
materialUtilsApi()
{
    const auto stage = UsdStage::CreateInMemory();
    const SdfPath previewPath = stageviz::MaterialUtils::createPreviewSurfaceMaterial(stage);
    const SdfPath standardPath = stageviz::MaterialUtils::createStandardSurfaceMaterial(stage);
    require(!previewPath.IsEmpty() && !standardPath.IsEmpty() && previewPath != standardPath,
            "material creators return unique paths");

    const QList<stageviz::MaterialEntry> materials = stageviz::MaterialUtils::sceneMaterials(stage);
    require(materials.size() == 2, "sceneMaterials finds supported materials");
    const auto previewIt = std::find_if(materials.cbegin(), materials.cend(), [&](const stageviz::MaterialEntry& e) {
        return e.materialPath == previewPath;
    });
    require(previewIt != materials.cend() && previewIt->shaderId == "UsdPreviewSurface",
            "preview material reports shader id");
    require(stageviz::MaterialUtils::shaderTypeLabel(previewIt->shaderId) == "USD Preview Surface",
            "shader type label");
    require(stageviz::MaterialUtils::isSupportedParameter(*previewIt, "baseColor"), "preview baseColor supported");
    require(!stageviz::MaterialUtils::isSupportedParameter(*previewIt, "transmission"),
            "preview unsupported transmission rejected");
    require(stageviz::MaterialUtils::inputName(*previewIt, "baseColor") == TfToken("diffuseColor"),
            "preview input name mapping");
    require(stageviz::MaterialUtils::inputPath(*previewIt, "roughness")
                == previewIt->shaderPath.AppendProperty(TfToken("inputs:roughness")),
            "preview input path mapping");

    const auto standardIt = std::find_if(materials.cbegin(), materials.cend(), [&](const stageviz::MaterialEntry& e) {
        return e.materialPath == standardPath;
    });
    require(standardIt != materials.cend() && standardIt->shaderId == "ND_standard_surface_surfaceshader",
            "standard material reports shader id");
    require(stageviz::MaterialUtils::shaderTypeLabel(standardIt->shaderId) == "MaterialX Standard Surface",
            "standard material reports display label");
    require(stageviz::MaterialUtils::isSupportedParameter(*standardIt, "roughness"),
            "standard material supports canonical roughness");
    require(stageviz::MaterialUtils::inputName(*standardIt, "roughness") == TfToken("specular_roughness"),
            "standard roughness maps to MaterialX specular_roughness");

    // Free MaterialX helper nodes must author only identity + outputs. Inputs are
    // NodeDef-declared and materialized lazily when edited/connected. This keeps
    // the USD network aligned with the installed MaterialX declaration and avoids
    // HdMtlx interface-validation failures caused by duplicating the full NodeDef
    // interface into every shader prim.
    {
        stageviz::MaterialXNodeDefinition constantDef;
        require(stageviz::MaterialUtils::materialXNodeDefinition("ND_constant_color3", &constantDef),
                "resolve MaterialX constant color3 NodeDef");

        const SdfPath helperPath("/Materials/Material/RegressionConstant");
        UsdShadeShader helper = UsdShadeShader::Define(stage, helperPath);
        require(bool(helper), "create MaterialX regression helper");

        QString helperError;
        require(stageviz::MaterialUtils::authorMaterialXNodeInterface(helper, constantDef, helperError),
                "author minimal MaterialX helper interface");
        require(stageviz::MaterialUtils::shaderId(helper.GetPrim()) == "ND_constant_color3",
                "MaterialX helper authors NodeDef id");
        require(helper.GetInputs().empty(), "MaterialX helper does not duplicate NodeDef inputs");

        const UsdShadeOutput helperOut = helper.GetOutput(TfToken("out"));
        require(bool(helperOut) && helperOut.GetTypeName() == SdfValueTypeNames->Color3f,
                "MaterialX helper authors typed output");

        const stageviz::MaterialNodeInfo helperInfo = stageviz::MaterialUtils::nodeInfo(stage, helperPath);
        require(!helperInfo.path.IsEmpty() && helperInfo.shaderId == "ND_constant_color3",
                "nodeInfo resolves minimal MaterialX helper");

        const SdfPath valuePath = helperPath.AppendProperty(TfToken("inputs:value"));
        const auto valueIt
            = std::find_if(helperInfo.inputs.cbegin(), helperInfo.inputs.cend(),
                           [&](const stageviz::MaterialInputInfo& input) { return input.inputPath == valuePath; });
        require(valueIt != helperInfo.inputs.cend() && valueIt->typeName == SdfValueTypeNames->Color3f,
                "nodeInfo exposes unauthored MaterialX NodeDef input");

        require(stageviz::MaterialUtils::ensureShaderInput(stage, valuePath),
                "ensureShaderInput materializes declared MaterialX input");
        const UsdShadeInput valueInput = helper.GetInput(TfToken("value"));
        require(bool(valueInput) && valueInput.GetTypeName() == SdfValueTypeNames->Color3f,
                "materialized MaterialX input preserves NodeDef type");

        require(valueInput.Set(GfVec3f(0.2f, 0.4f, 0.6f)), "set lazily-authored MaterialX helper input");
        GfVec3f helperValue;
        require(valueInput.Get(&helperValue) && GfIsClose(helperValue, GfVec3f(0.2f, 0.4f, 0.6f), 1e-6f),
                "read lazily-authored MaterialX helper input");
    }
    require(stageviz::MaterialUtils::inputPath(*standardIt, "roughness")
                == standardIt->shaderPath.AppendProperty(TfToken("inputs:specular_roughness")),
            "standard roughness input path uses MaterialX specular_roughness");
    require(!standardIt->shaderPath.AppendProperty(TfToken("inputs:roughness")).IsEmpty(),
            "standard roughness regression fixture path is valid");

    stageviz::MaterialEntry refreshedPreview;
    require(stageviz::MaterialUtils::materialEntry(stage, previewPath, &refreshedPreview),
            "materialEntry refreshes one material");
    require(refreshedPreview.materialPath == previewPath && refreshedPreview.shaderPath == previewIt->shaderPath
                && refreshedPreview.shaderId == previewIt->shaderId,
            "materialEntry preserves material identity");

    const stageviz::MaterialNodeInfo previewNode = stageviz::MaterialUtils::nodeInfo(stage, previewIt->shaderPath);
    require(previewNode.path == previewIt->shaderPath && previewNode.shaderId == "UsdPreviewSurface",
            "nodeInfo inspects preview shader");
    require(std::any_of(previewNode.inputs.cbegin(), previewNode.inputs.cend(),
                        [](const stageviz::MaterialInputInfo& input) {
                            return input.inputName == TfToken("diffuseColor")
                                   && input.typeName == SdfValueTypeNames->Color3f;
                        }),
            "nodeInfo exposes preview diffuseColor input");

    const SdfPath unique = stageviz::MaterialUtils::uniqueMaterialPath(stage, "123 bad material");
    require(unique.GetName() == "_123_bad_material", "unique material path sanitizes identifier");

    // Imported exporters can use the same leaf name for a Material and Shader.
    // They occupy separate USD namespaces but share the exported MX namespace.
    const auto collisionStage = UsdStage::CreateInMemory();
    const SdfPath collisionPath("/Materials/carpaint");
    const auto collisionMaterial = UsdShadeMaterial::Define(collisionStage, collisionPath);
    auto collisionShader = UsdShadeShader::Define(collisionStage, collisionPath.AppendChild(TfToken("carpaint")));
    collisionShader.CreateIdAttr(VtValue(TfToken("ND_UsdPreviewSurface_surfaceshader")));
    collisionShader.CreateInput(TfToken("diffuseColor"), SdfValueTypeNames->Color3f).Set(GfVec3f(.562f, .355f, .402f));
    collisionShader.CreateInput(TfToken("roughness"), SdfValueTypeNames->Float).Set(.5f);
    collisionShader.CreateOutput(TfToken("surface"), SdfValueTypeNames->Token);
    collisionMaterial.CreateSurfaceOutput(TfToken("mtlx"))
        .ConnectToSource(collisionShader.CreateOutput(TfToken("out"), SdfValueTypeNames->Token));
    QTemporaryDir collisionDir;
    require(collisionDir.isValid(), "collision export directory");
    const QString collisionFile = collisionDir.filePath("carpaint.mtlx");
    QString collisionError;
    const bool collisionExport = stageviz::MaterialUtils::exportMaterialX(collisionStage, collisionPath, collisionFile,
                                                                          collisionError);
    if (!collisionExport)
        std::cerr << collisionError.toStdString() << '\n';
    require(collisionExport, "MaterialX export accepts a material and surface shader with matching names");
    const auto collisionImported = UsdStage::CreateInMemory();
    QList<SdfPath> collisionMaterials;
    require(stageviz::MaterialUtils::importMaterialX(collisionImported, collisionFile, collisionMaterials,
                                                     collisionError)
                && collisionMaterials.size() == 1 && collisionMaterials.first().GetName() == "carpaint",
            "collision export preserves the material name on roundtrip");
    QString collisionId;
    const auto roundtripShader = stageviz::MaterialUtils::surfaceShader(
        UsdShadeMaterial(collisionImported->GetPrimAtPath(collisionMaterials.first())), &collisionId);
    GfVec3f roundtripColor;
    const auto valueSources = roundtripShader.GetInput(TfToken("diffuseColor")).GetValueProducingAttributes();
    require(roundtripShader && collisionId == "ND_UsdPreviewSurface_surfaceshader" && valueSources.size() == 1
                && valueSources.front().Get(&roundtripColor)
                && GfIsClose(roundtripColor, GfVec3f(.562f, .355f, .402f), 1e-5f),
            "collision export reconnects the renamed shader through the imported material interface");
    require(collisionShader.GetPrim().GetName() == TfToken("carpaint"),
            "export does not rename the shader in the source USD stage");

    // Exercise the supported Stageviz MaterialX path end-to-end: author a
    // MaterialX Standard Surface in USD, export it using Stageviz's MaterialX
    // serializer, import that file into a clean stage through UsdMtlxRead, and
    // verify that the translated USD material resolves back to the same shader
    // family and parameter values.
    QString standardShaderId;
    const UsdShadeShader standardShader
        = stageviz::MaterialUtils::surfaceShader(UsdShadeMaterial(stage->GetPrimAtPath(standardPath)),
                                                 &standardShaderId);
    require(standardShader && standardShaderId == "ND_standard_surface_surfaceshader",
            "standard material resolves before MaterialX export");
    require(bool(standardShader.GetInput(TfToken("specular_roughness"))),
            "standard material authors specular_roughness");
    require(!standardShader.GetInput(TfToken("roughness")), "standard material does not author legacy roughness input");
    require(standardShader.GetInput(TfToken("base_color")).Set(GfVec3f(0.1f, 0.2f, 0.3f)),
            "set MaterialX export base color");
    require(standardShader.GetInput(TfToken("metalness")).Set(0.7f), "set MaterialX export metalness");
    require(standardShader.GetInput(TfToken("specular_roughness")).Set(0.25f), "set MaterialX export roughness");
    require(standardShader.GetInput(TfToken("specular")).Set(0.65f), "set MaterialX export specular");
    require(standardShader.GetInput(TfToken("specular_IOR")).Set(1.7f), "set MaterialX export IOR");
    require(standardShader.GetInput(TfToken("coat")).Set(0.35f), "set MaterialX export coat");
    require(standardShader.GetInput(TfToken("coat_roughness")).Set(0.15f), "set MaterialX export coat roughness");
    require(standardShader.GetInput(TfToken("transmission")).Set(0.2f), "set MaterialX export transmission");
    require(standardShader.GetInput(TfToken("transmission_color")).Set(GfVec3f(0.8f, 0.7f, 0.6f)),
            "set MaterialX export transmission color");
    require(standardShader.GetInput(TfToken("opacity")).Set(GfVec3f(0.9f)), "set MaterialX export opacity");

    QTemporaryDir dir;
    require(dir.isValid(), "temporary directory");
    const QString mtlx = dir.filePath("standard_surface_roundtrip.mtlx");
    QString error;
    require(stageviz::MaterialUtils::exportMaterialX(stage, standardPath, mtlx, error),
            "export MaterialX Standard Surface");
    require(QFileInfo::exists(mtlx), "MaterialX export creates file");

    QFile exportedMaterialX(mtlx);
    require(exportedMaterialX.open(QIODevice::ReadOnly | QIODevice::Text), "read exported MaterialX");
    const QByteArray exportedMaterialXText = exportedMaterialX.readAll();
    require(exportedMaterialXText.contains("<standard_surface")
                && exportedMaterialXText.contains("type=\"surfaceshader\""),
            "MaterialX export preserves surfaceshader terminal type");
    require(!exportedMaterialXText.contains("type=\"terminal\""),
            "MaterialX export does not serialize Sdr terminal type");
    require(exportedMaterialXText.contains("name=\"specular_roughness\"")
                && exportedMaterialXText.contains("value=\"0.25\""),
            "MaterialX export serializes Standard Surface roughness correctly");
    require(!exportedMaterialXText.contains("<input name=\"roughness\""),
            "MaterialX export does not serialize legacy Standard Surface roughness");

    const UsdStageRefPtr importedStage = UsdStage::CreateInMemory();
    require(bool(importedStage), "create MaterialX import stage");

    QList<SdfPath> imported;
    error.clear();
    require(stageviz::MaterialUtils::importMaterialX(importedStage, mtlx, imported, error),
            "import exported MaterialX");
    require(imported.size() == 1 && bool(importedStage->GetPrimAtPath(imported.first())),
            "MaterialX roundtrip creates one usable USD material");

    QString importedShaderId;
    const UsdShadeShader importedShader
        = stageviz::MaterialUtils::surfaceShader(UsdShadeMaterial(importedStage->GetPrimAtPath(imported.first())),
                                                 &importedShaderId);
    require(bool(importedShader), "imported MaterialX resolves surface shader");
    require(importedShaderId.startsWith("ND_standard_surface"), "imported MaterialX exposes standard surface");

    const stageviz::MaterialParameters params = stageviz::MaterialUtils::readParameters(importedShader,
                                                                                        importedShaderId);

    const bool baseColorOk = GfIsClose(params.baseColor, GfVec3f(0.1f, 0.2f, 0.3f), 1e-5f);
    const bool metalnessOk = closeEnough(params.metalness, 0.7, 1e-5);
    const bool roughnessOk = closeEnough(params.roughness, 0.25, 1e-5);
    const bool specularOk = closeEnough(params.specular, 0.65, 1e-5);
    const bool iorOk = closeEnough(params.ior, 1.7, 1e-5);
    const bool coatOk = closeEnough(params.coat, 0.35, 1e-5);
    const bool coatRoughnessOk = closeEnough(params.coatRoughness, 0.15, 1e-5);
    const bool transmissionOk = closeEnough(params.transmission, 0.2, 1e-5);
    const bool transmissionColorOk = GfIsClose(params.transmissionColor, GfVec3f(0.8f, 0.7f, 0.6f), 1e-5f);
    const bool opacityOk = closeEnough(params.opacity, 0.9, 1e-5);

    if (!baseColorOk || !metalnessOk || !roughnessOk || !specularOk || !iorOk || !coatOk || !coatRoughnessOk
        || !transmissionOk || !transmissionColorOk || !opacityOk) {
        std::cerr << "material_utils_api imported shader id: " << importedShaderId.toStdString() << std::endl;
        std::cerr << "material_utils_api roundtrip values:"
                  << " baseColor=(" << params.baseColor[0] << ", " << params.baseColor[1] << ", " << params.baseColor[2]
                  << ")"
                  << " metalness=" << params.metalness << " roughness=" << params.roughness
                  << " specular=" << params.specular << " ior=" << params.ior << " coat=" << params.coat
                  << " coatRoughness=" << params.coatRoughness << " transmission=" << params.transmission
                  << " transmissionColor=(" << params.transmissionColor[0] << ", " << params.transmissionColor[1]
                  << ", " << params.transmissionColor[2] << ")"
                  << " opacity=" << params.opacity << std::endl;

        std::string importedStageText;
        if (importedStage->GetRootLayer()->ExportToString(&importedStageText)) {
            std::cerr << "material_utils_api imported USD:\n" << importedStageText << std::endl;
        }
    }

    require(baseColorOk && metalnessOk && roughnessOk && specularOk && iorOk && coatOk && coatRoughnessOk
                && transmissionOk && transmissionColorOk && opacityOk,
            "MaterialX export/import parameters roundtrip");

    stageviz::MaterialEntry importedEntry;
    require(stageviz::MaterialUtils::materialEntry(importedStage, imported.first(), &importedEntry),
            "materialEntry reads imported MaterialX material");
    require(importedEntry.shaderId == "ND_standard_surface_surfaceshader",
            "imported materialEntry preserves Standard Surface shader id");
    require(stageviz::MaterialUtils::inputName(importedEntry, "roughness") == TfToken("specular_roughness"),
            "imported materialEntry maps canonical roughness correctly");
    require(importedEntry.parameters.roughness == params.roughness,
            "imported materialEntry uses connected MaterialX parameter values");
}

void
materialMenuApi()
{
    using MaterialMenu = stageviz::MaterialMenu;

    require(MaterialMenu::compatibility(SdfValueTypeNames->Float, SdfValueTypeNames->Float)
                == MaterialMenu::Compatibility::Compatible,
            "material menu accepts exact socket types");
    require(MaterialMenu::compatibility(SdfValueTypeNames->Float2, SdfValueTypeNames->TexCoord2f)
                == MaterialMenu::Compatibility::Compatible,
            "material menu accepts float2 to texcoord2f");
    require(MaterialMenu::compatibility(SdfValueTypeNames->TexCoord2f, SdfValueTypeNames->Float2)
                == MaterialMenu::Compatibility::Compatible,
            "material menu accepts texcoord2f to float2");
    require(MaterialMenu::compatibility(SdfValueTypeNames->Float3, SdfValueTypeNames->Color3f)
                == MaterialMenu::Compatibility::Incompatible,
            "material menu rejects generic float3 to color3f");

    MaterialMenu::Request usdRequest;
    usdRequest.usdPreviewOnly = true;
    usdRequest.includeSearch = false;
    const QList<MaterialMenu::Choice> usdChoices = MaterialMenu::choices(usdRequest);
    require(!usdChoices.isEmpty(), "material menu discovers USD Preview helper nodes");
    require(std::all_of(usdChoices.cbegin(), usdChoices.cend(),
                        [](const MaterialMenu::Choice& choice) {
                            return choice.family == MaterialMenu::Family::UsdPreview;
                        }),
            "USD Preview request excludes MaterialX nodes");
    require(std::any_of(usdChoices.cbegin(), usdChoices.cend(),
                        [](const MaterialMenu::Choice& choice) {
                            return choice.shaderId == "UsdUVTexture" && choice.outputName == TfToken("rgb");
                        }),
            "USD Preview menu contains UV Texture");
    require(std::any_of(usdChoices.cbegin(), usdChoices.cend(),
                        [](const MaterialMenu::Choice& choice) {
                            return choice.shaderId == "UsdTransform2d"
                                   && choice.outputType == SdfValueTypeNames->Float2;
                        }),
            "USD Preview menu contains Transform2d");

    MaterialMenu::Request colorRequest;
    colorRequest.usdPreviewOnly = true;
    colorRequest.includeSearch = false;
    colorRequest.targetType = SdfValueTypeNames->Color3f;
    const QList<MaterialMenu::Choice> colorChoices = MaterialMenu::choices(colorRequest);
    require(std::any_of(colorChoices.cbegin(), colorChoices.cend(),
                        [](const MaterialMenu::Choice& choice) {
                            return choice.shaderId == "UsdUVTexture" && choice.outputName == TfToken("rgb");
                        }),
            "color input accepts UV Texture rgb");
    require(std::none_of(colorChoices.cbegin(), colorChoices.cend(),
                         [](const MaterialMenu::Choice& choice) {
                             return choice.shaderId == "UsdPrimvarReader_float3";
                         }),
            "color input rejects generic float3 primvar reader");

    MaterialMenu::Request vec2Request;
    vec2Request.usdPreviewOnly = true;
    vec2Request.includeSearch = false;
    vec2Request.targetType = SdfValueTypeNames->Float2;
    const QList<MaterialMenu::Choice> vec2Choices = MaterialMenu::choices(vec2Request);
    require(std::any_of(vec2Choices.cbegin(), vec2Choices.cend(),
                        [](const MaterialMenu::Choice& choice) { return choice.shaderId == "UsdTransform2d"; }),
            "float2 input exposes Transform2d");
    require(std::any_of(vec2Choices.cbegin(), vec2Choices.cend(),
                        [](const MaterialMenu::Choice& choice) { return choice.shaderId == "UsdPrimvarReader_float2"; }),
            "float2 input exposes PrimvarReader_float2");

    MaterialMenu::Request materialXRequest;
    materialXRequest.materialXOnly = true;
    materialXRequest.includeSearch = false;
    const QList<MaterialMenu::Choice> materialXChoices = MaterialMenu::choices(materialXRequest);
    require(!materialXChoices.isEmpty(), "material menu discovers MaterialX nodes");
    require(std::all_of(materialXChoices.cbegin(), materialXChoices.cend(),
                        [](const MaterialMenu::Choice& choice) {
                            return choice.family == MaterialMenu::Family::MaterialX && !choice.nodeDef.isEmpty();
                        }),
            "MaterialX request returns typed NodeDef choices");
    require(std::none_of(materialXChoices.cbegin(), materialXChoices.cend(),
                         [](const MaterialMenu::Choice& choice) {
                             return choice.nodeDef.startsWith(QStringLiteral("ND_UsdPrimvarReader_"));
                         }),
            "MaterialX menu excludes Storm-incompatible USD PrimvarReader compatibility nodes");

    MaterialMenu::Request materialXVec2Request;
    materialXVec2Request.materialXOnly = true;
    materialXVec2Request.includeSearch = false;
    materialXVec2Request.targetType = SdfValueTypeNames->Float2;
    const QList<MaterialMenu::Choice> materialXVec2Choices = MaterialMenu::choices(materialXVec2Request);
    require(!materialXVec2Choices.isEmpty(), "MaterialX float2 request discovers compatible nodes");
    require(std::none_of(materialXVec2Choices.cbegin(), materialXVec2Choices.cend(),
                         [](const MaterialMenu::Choice& choice) {
                             return choice.nodeDef.startsWith(QStringLiteral("ND_UsdPrimvarReader_"));
                         }),
            "MaterialX float2 menu excludes Storm-incompatible USD PrimvarReader nodes");

    const UsdStageRefPtr stage = UsdStage::CreateInMemory();
    UsdShadeShader source = UsdShadeShader::Define(stage, SdfPath("/Source"));
    UsdShadeShader target = UsdShadeShader::Define(stage, SdfPath("/Target"));
    const UsdShadeOutput vec2Out = source.CreateOutput(TfToken("vec2"), SdfValueTypeNames->Float2);
    const UsdShadeInput texcoordIn = target.CreateInput(TfToken("texcoord"), SdfValueTypeNames->TexCoord2f);
    const UsdShadeOutput vec3Out = source.CreateOutput(TfToken("vec3"), SdfValueTypeNames->Float3);
    const UsdShadeInput colorIn = target.CreateInput(TfToken("color"), SdfValueTypeNames->Color3f);

    require(MaterialMenu::connectionCompatibility(stage, vec2Out.GetAttr().GetPath(), texcoordIn.GetAttr().GetPath())
                == MaterialMenu::Compatibility::Compatible,
            "material menu path compatibility accepts float2 to texcoord2f");
    require(MaterialMenu::connectionCompatibility(stage, vec3Out.GetAttr().GetPath(), colorIn.GetAttr().GetPath())
                == MaterialMenu::Compatibility::Incompatible,
            "material menu path compatibility rejects float3 to color3f");
}

void
clearOpinionGroupsApi()
{
    Session current;
    require(current.newStage(), "new grouped reset fixture");
    const auto stage = current.stage();
    const auto root = stage->GetRootLayer();
    const auto weak = SdfLayer::CreateAnonymous("reset_base.usda");
    require(weak->ImportFromString(R"USD(#usda 1.0
 def Xform "Group" {
    def Sphere "Sphere" { }
    def Camera "Camera" { }
    def SphereLight "Light" (prepend apiSchemas = ["LightAPI"]) { }
    def Material "Material" { }
 }
)USD"),
            "prepare base opinions");
    root->SetSubLayerPaths({ weak->GetIdentifier() });
    require(root->ImportFromString((std::string(R"USD(#usda 1.0
 (
 subLayers = [@)USD") + weak->GetIdentifier()
                                    + R"USD(@]
 )
 over "Group" {
    over "Sphere" {
        double3 xformOp:translate = (3, 0, 0)
        uniform token[] xformOpOrder = ["xformOp:translate"]
        token visibility = "invisible"
        rel material:binding = </Group/Material>
        double radius = 4
        float primvars:test = 0.5
        string customNote = "keep"
    }
    over "Camera" {
        float focalLength = 100
    }
    over "Light" {
        float inputs:intensity = 10
    }
    over "Material" {
        color3f inputs:color = (1, 0, 0)
    }
 }
 def Sphere "Owned" {
    double radius = 8
 }
)USD")
                                       .c_str()),
            "prepare authored override groups");
    std::string original, base;
    root->ExportToString(&original);
    weak->ExportToString(&base);
    const QList<SdfPath> paths { SdfPath("/Group"), SdfPath("/Group/Sphere"), SdfPath("/Owned") };
    const auto groups = stageviz::clearOpinionGroups(stage, paths);
    require(groups.size() == 8, "all authored property groups discovered once");
    require(stageviz::clearOpinionGroups(stage, { SdfPath::AbsoluteRootPath() }) == groups,
            "stage-root selection discovers descendant override groups");
    for (const auto group : groups) {
        auto command = stageviz::clearOpinions(paths, group);
        executeCommand(command, current);
        require(!stageviz::clearOpinionGroups(stage, paths).contains(group), "only chosen group removed");
        require(stageviz::clearOpinionGroups(stage, paths).size() == 7, "unrelated groups retained");
        require(root->GetPropertyAtPath(SdfPath("/Owned.radius")), "owned definition properties retained");
        stage->SetEditTarget(UsdEditTarget(weak));
        undoCommand(command, current);
        std::string restored, unchanged;
        root->ExportToString(&restored);
        weak->ExportToString(&unchanged);
        require(restored == original && unchanged == base, "exact undo uses captured layer after target switch");
        stage->SetEditTarget(UsdEditTarget(root));
        executeCommand(command, current);
        require(!stageviz::clearOpinionGroups(stage, paths).contains(group), "group reset redo");
        undoCommand(command, current);
    }
    auto all = stageviz::clearOpinions(paths);
    executeCommand(all, current);
    require(stageviz::clearOpinionGroups(stage, paths).isEmpty(), "All removes all eligible property opinions");
    require(stage->GetPrimAtPath(SdfPath("/Group/Sphere")).IsDefined(), "base geometry survives All");
    undoCommand(all, current);
    root->SetPermissionToEdit(false);
    require(stageviz::clearOpinionGroups(stage, paths).isEmpty(), "locked edit layer offers no resets");
    root->SetPermissionToEdit(true);
    auto variants = stage->GetPrimAtPath(SdfPath("/Group/Sphere")).GetVariantSets().AddVariantSet("edit");
    variants.AddVariant("test");
    variants.SetVariantSelection("test");
    {
        UsdEditContext context(variants.GetVariantEditContext());
        stage->GetPrimAtPath(SdfPath("/Group/Sphere")).GetAttribute(TfToken("radius")).Set(12.0);
        const auto mapped = stage->GetEditTarget().MapToSpecPath(SdfPath("/Group/Sphere.radius"));
        root->ExportToString(&original);
        auto reset = stageviz::clearOpinions({ SdfPath("/Group") }, stageviz::OpinionGroup::Geometry);
        executeCommand(reset, current);
        require(!root->GetPropertyAtPath(mapped), "ancestor selection resets mapped variant-target properties");
        undoCommand(reset, current);
        std::string restored;
        root->ExportToString(&restored);
        require(restored == original, "mapped reset undo exactly restores variant authoring");
    }
}

void
makeEditableInstanceApi()
{
    for (const bool composed : { false, true }) {
        Session current;
        require(current.newStage(), "new make editable fixture");
        const auto stage = current.stage();
        const auto root = stage->GetRootLayer();
        const auto weak = SdfLayer::CreateAnonymous("instances.usda");
        root->SetSubLayerPaths({ weak->GetIdentifier() });
        const SdfLayerHandle authored = composed ? SdfLayerHandle(weak) : SdfLayerHandle(root);
        stage->SetEditTarget(UsdEditTarget(authored));
        const auto source = SdfPrimSpec::New(authored, "Flattened_Prototype_1", SdfSpecifierOver);
        SdfPrimSpec::New(source, "Cube", SdfSpecifierDef, "Cube");
        SdfPrimSpec::New(source, "Sphere", SdfSpecifierDef, "Sphere");
        for (const char* name : { "First", "Second" }) {
            auto instance = UsdGeomXform::Define(stage, SdfPath(std::string("/World/") + name));
            instance.GetPrim().GetReferences().AddInternalReference(source->GetPath());
            instance.GetPrim().SetInstanceable(true);
            instance.AddTranslateOp().Set(GfVec3d(name == std::string("First") ? 0 : 10, 0, 0));
        }
        stage->SetEditTarget(UsdEditTarget(root));
        const QList<SdfPath> selected { SdfPath("/World/First/Cube"), SdfPath("/World/First/Sphere") };
        current.selectionList()->updatePaths(selected);
        std::string original, originalWeak;
        root->ExportToString(&original);
        weak->ExportToString(&originalWeak);
        auto command = stageviz::makeEditablePaths(selected);
        executeCommand(command, current);
        require(!stage->GetPrimAtPath(SdfPath("/World/First")).IsInstance()
                    && !stage->GetPrimAtPath(SdfPath("/World/First")).IsInstanceable(),
                "proxy siblings resolve to one editable owning instance");
        require(stage->GetPrimAtPath(selected.first()).IsDefined()
                    && !stage->GetPrimAtPath(selected.first()).IsInstanceProxy(),
                "generated prototype contents become ordinary defined children");
        require(stage->GetPrimAtPath(SdfPath("/World/Second")).IsInstance()
                    && stage->GetPrimAtPath(SdfPath("/World/First")).HasAuthoredReferences(),
                "other instances and the selected instance reference are retained");
        require(current.selectionList()->paths() == selected, "make editable retains exact proxy-child selection");
        GfMatrix4d before(1), other(1), parent(1);
        QString error;
        require(stageviz::stage::worldTransform(stage, selected.first(), before, error)
                    && stageviz::stage::worldTransform(stage, SdfPath("/World/Second/Cube"), other, error)
                    && stageviz::stage::worldTransform(stage, SdfPath("/World/First"), parent, error),
                "capture editable child and retained instance placement");
        stageviz::XformEdit edit;
        edit.before = { before };
        edit.after = { before * GfMatrix4d(1).SetTranslate(GfVec3d(1, 2, 3)) };
        auto move = stageviz::setTransforms({ selected.first() }, edit);
        executeCommand(move, current);
        GfMatrix4d moved(1), unchanged(1);
        require(stageviz::stage::worldTransform(stage, selected.first(), moved, error)
                    && GfIsClose(moved, edit.after.first(), 1e-6),
                "editable child can move independently");
        require(stageviz::stage::worldTransform(stage, SdfPath("/World/Second/Cube"), unchanged, error)
                    && GfIsClose(unchanged, other, 1e-6),
                "editable child override leaves shared instance geometry fixed");
        require(stageviz::stage::worldTransform(stage, SdfPath("/World/First"), unchanged, error)
                    && GfIsClose(unchanged, parent, 1e-6),
                "moving an editable child leaves its parent fixed");
        undoCommand(move, current);
        stage->SetEditTarget(UsdEditTarget(weak));
        undoCommand(command, current);
        std::string restored, restoredWeak;
        root->ExportToString(&restored);
        weak->ExportToString(&restoredWeak);
        require(restored == original && restoredWeak == originalWeak,
                "undo restores exact layer metadata and newly created override specs after target switch");
        require(stage->GetPrimAtPath(selected.first()).IsInstanceProxy(), "undo restores proxy children");
        stage->SetEditTarget(UsdEditTarget(root));
        executeCommand(command, current);
        require(!stage->GetPrimAtPath(selected.first()).IsInstanceProxy(), "redo makes children editable again");
        undoCommand(command, current);
        root->SetPermissionToEdit(false);
        auto locked = stageviz::makeEditablePaths({ SdfPath("/World/First") });
        executeCommand(locked, current);
        root->SetPermissionToEdit(true);
        root->ExportToString(&restored);
        require(restored == original, "locked layer rejects make editable without authoring");
        if (!composed) {
            stage->SetEditTarget(UsdEditTarget(weak));
            auto ineffective = stageviz::makeEditablePaths({ SdfPath("/World/First") });
            executeCommand(ineffective, current);
            weak->ExportToString(&restoredWeak);
            require(restoredWeak == originalWeak && stage->GetPrimAtPath(selected.first()).IsInstanceProxy(),
                    "ineffective weaker override is rolled back without residual specs");
        }
        else {
            stage->SetEditTarget(UsdEditTarget(root));
            auto variants = stage->GetPrimAtPath(SdfPath("/World")).GetVariantSets().AddVariantSet("edit");
            variants.AddVariant("test");
            variants.SetVariantSelection("test");
            UsdEditContext context(variants.GetVariantEditContext());
            root->ExportToString(&original);
            auto variantCommand = stageviz::makeEditablePaths({ selected.first() });
            executeCommand(variantCommand, current);
            // Local layer-stack metadata is stronger than a variant opinion,
            // even when that local opinion comes from a weaker sublayer.
            require(stage->GetPrimAtPath(selected.first()).IsInstanceProxy(),
                    "ineffective variant opinion does not change instance state");
            root->ExportToString(&restored);
            require(restored == original, "ineffective mapped variant override leaves no residual specs");
        }
    }
}

void
commandMaterialApi()
{
    Session session;
    require(session.newStage(), "new stage");
    const UsdStageRefPtr stage = session.stage();

    UsdGeomCube::Define(stage, SdfPath("/Target"));
    const SdfPath firstMaterial = stageviz::MaterialUtils::createPreviewSurfaceMaterial(stage);
    const SdfPath secondMaterial = stageviz::MaterialUtils::createPreviewSurfaceMaterial(stage);
    require(!firstMaterial.IsEmpty() && !secondMaterial.IsEmpty() && firstMaterial != secondMaterial,
            "material command fixture creates two materials");

    stageviz::Command firstBind = stageviz::bindMaterial({ SdfPath("/Target") }, firstMaterial);
    executeCommand(firstBind, session);
    require(UsdShadeMaterialBindingAPI(stage->GetPrimAtPath(SdfPath("/Target"))).ComputeBoundMaterial().GetPath()
                == firstMaterial,
            "bindMaterial authors first binding");

    stageviz::Command secondBind = stageviz::bindMaterial({ SdfPath("/Target") }, secondMaterial);
    executeCommand(secondBind, session);
    require(UsdShadeMaterialBindingAPI(stage->GetPrimAtPath(SdfPath("/Target"))).ComputeBoundMaterial().GetPath()
                == secondMaterial,
            "bindMaterial replaces direct binding");
    undoCommand(secondBind, session);
    require(UsdShadeMaterialBindingAPI(stage->GetPrimAtPath(SdfPath("/Target"))).ComputeBoundMaterial().GetPath()
                == firstMaterial,
            "bindMaterial undo restores previous binding");

    stageviz::MaterialEntry entry;
    require(stageviz::MaterialUtils::materialEntry(stage, firstMaterial, &entry),
            "material command fixture resolves preview material");

    const SdfPath texturePath = firstMaterial.AppendChild(TfToken("Texture"));
    stageviz::Command newTexture = stageviz::newShaderNode(firstMaterial, "UsdUVTexture", "Texture", TfToken("rgb"),
                                                           SdfValueTypeNames->Float3);
    executeCommand(newTexture, session);
    UsdShadeShader texture(stage->GetPrimAtPath(texturePath));
    TfToken textureId;
    require(texture && texture.GetIdAttr().Get(&textureId) && textureId == TfToken("UsdUVTexture"),
            "newShaderNode creates requested USD helper node");
    require(texture.GetOutput(TfToken("rgb")).GetTypeName() == SdfValueTypeNames->Float3,
            "newShaderNode authors requested output type");

    undoCommand(newTexture, session);
    require(!stage->GetPrimAtPath(texturePath), "newShaderNode undo removes node");
    executeCommand(newTexture, session);
    require(bool(stage->GetPrimAtPath(texturePath)), "newShaderNode redo restores node");

    const SdfPath inputPath = entry.shaderPath.AppendProperty(TfToken("inputs:diffuseColor"));
    const SdfPath outputPath = texturePath.AppendProperty(TfToken("outputs:rgb"));
    require(bool(stage->GetAttributeAtPath(inputPath)) && bool(stage->GetAttributeAtPath(outputPath)),
            "shader connection fixture properties exist");

    stageviz::Command connect = stageviz::connectShaderInput(inputPath, outputPath);
    executeCommand(connect, session);
    SdfPathVector connections;
    require(stage->GetAttributeAtPath(inputPath).GetConnections(&connections)
                && connections == SdfPathVector { outputPath },
            "connectShaderInput authors connection");
    undoCommand(connect, session);
    connections.clear();
    const bool hasConnectionsAfterUndo = stage->GetAttributeAtPath(inputPath).GetConnections(&connections);
    require(!hasConnectionsAfterUndo || connections.empty(),
            "connectShaderInput undo restores previous unconnected state");

    executeCommand(connect, session);
    stageviz::Command disconnect = stageviz::disconnectShaderInputs({ inputPath });
    executeCommand(disconnect, session);
    connections.clear();
    require(stage->GetAttributeAtPath(inputPath).GetConnections(&connections) && connections.empty(),
            "disconnectShaderInputs clears connection");
    undoCommand(disconnect, session);
    connections.clear();
    require(stage->GetAttributeAtPath(inputPath).GetConnections(&connections)
                && connections == SdfPathVector { outputPath },
            "disconnectShaderInputs undo restores connection");

    // Disconnect once more so the node can be tested independently of an incoming dependency.
    executeCommand(disconnect, session);
    const SdfLayerHandle editLayer = stage->GetEditTarget().GetLayer();
    const SdfPath roughnessPath = entry.shaderPath.AppendProperty(TfToken("inputs:roughness"));
    require(editLayer && editLayer->GetPropertyAtPath(roughnessPath),
            "clearShaderInputs fixture has authored roughness");
    stageviz::Command resetInput = stageviz::clearShaderInputs({ roughnessPath });
    executeCommand(resetInput, session);
    require(!editLayer->GetPropertyAtPath(roughnessPath), "clearShaderInputs removes current edit-layer input opinion");
    undoCommand(resetInput, session);
    require(bool(editLayer->GetPropertyAtPath(roughnessPath)), "clearShaderInputs undo restores exact input property");

    stageviz::Command deleteNode = stageviz::deleteShaderNode(texturePath);
    executeCommand(deleteNode, session);
    require(!stage->GetPrimAtPath(texturePath), "deleteShaderNode removes helper node");
    undoCommand(deleteNode, session);
    require(bool(stage->GetPrimAtPath(texturePath)), "deleteShaderNode undo restores helper node");
}


void
relationshipOpinionsApi()
{
    Session current;
    require(current.newStage(), "new relationship opinion stage");
    const auto stage = current.stage();
    const auto root = stage->GetRootLayer();
    const auto weak = SdfLayer::CreateAnonymous("relationship_base.usda");
    require(
        weak->ImportFromString(
            "#usda 1.0\ndef Xform \"Object\" {\n    rel link = </WeakTarget>\n}\ndef Xform \"WeakTarget\" {}\ndef Xform \"LocalTarget\" {}\n"),
        "relationship source fixture");
    root->SetSubLayerPaths({ weak->GetIdentifier() });
    const auto prim = stage->GetPrimAtPath(SdfPath("/Object"));
    const auto rel = prim.GetRelationship(TfToken("link"));
    rel.SetTargets({ SdfPath("/LocalTarget") });
    rel.SetDocumentation("Local relationship metadata");
    const auto text = [](const SdfLayerHandle& layer) {
        std::string value;
        layer->ExportToString(&value);
        return value;
    };
    const auto before = text(root);
    auto clear = stageviz::clearRelationships({ rel.GetPath(), rel.GetPath() });
    executeCommand(clear, current);
    SdfPathVector targets;
    rel.GetTargets(&targets);
    require(targets == SdfPathVector { SdfPath("/WeakTarget") } && !root->GetRelationshipAtPath(rel.GetPath()),
            "clear reveals weaker targets without authoring an unbind");
    stage->SetEditTarget(UsdEditTarget(weak));
    undoCommand(clear, current);
    require(text(root) == before, "relationship undo restores metadata and targets in the original edit layer");
    executeCommand(clear, current);
    require(!root->GetRelationshipAtPath(rel.GetPath()), "relationship redo retains original edit target");
    undoCommand(clear, current);
    stage->SetEditTarget(UsdEditTarget(root));
    auto variants = prim.GetVariantSets().AddVariantSet("look");
    variants.AddVariant("test");
    variants.SetVariantSelection("test");
    {
        UsdEditContext context(variants.GetVariantEditContext());
        rel.SetTargets({ SdfPath("/WeakTarget") });
        const auto variantBefore = text(root);
        auto variantClear = stageviz::clearRelationships({ rel.GetPath() });
        executeCommand(variantClear, current);
        require(!root->GetRelationshipAtPath(stage->GetEditTarget().MapToSpecPath(rel.GetPath())),
                "clear maps relationship scene paths into the variant edit target");
        undoCommand(variantClear, current);
        require(text(root) == variantBefore, "variant relationship undo is exact");
    }
    const auto lockedBefore = text(root);
    root->SetPermissionToEdit(false);
    auto locked = stageviz::clearRelationships({ rel.GetPath() });
    executeCommand(locked, current);
    require(text(root) == lockedBefore, "locked relationship layer remains unchanged");
    root->SetPermissionToEdit(true);
    const auto instance = UsdGeomXform::Define(stage, SdfPath("/Instance")).GetPrim();
    instance.GetReferences().AddInternalReference(SdfPath("/Object"));
    // Put a relationship on a descendant to exercise read-only proxy rejection.
    UsdGeomXform::Define(stage, SdfPath("/Object/Child"))
        .GetPrim()
        .CreateRelationship(TfToken("link"))
        .SetTargets({ SdfPath("/WeakTarget") });
    instance.SetInstanceable(true);
    const auto proxyBefore = text(root);
    auto proxy = stageviz::clearRelationships({ SdfPath("/Instance/Child.link") });
    executeCommand(proxy, current);
    require(text(root) == proxyBefore, "generic proxy relationships remain read-only without ancestor promotion");
}

void
materialAssignmentSubsetsApi()
{
    Session current;
    require(current.newStage(), "new subset assignment stage");
    const auto stage = current.stage();
    const auto layer = stage->GetRootLayer();
    const auto mesh = UsdGeomMesh::Define(stage, SdfPath("/Mesh"));
    mesh.CreatePointsAttr().Set(VtVec3fArray { { -1, -1, 0 }, { 1, -1, 0 }, { 1, 1, 0 }, { -1, 1, 0 } });
    mesh.CreateFaceVertexCountsAttr().Set(VtIntArray { 3, 3 });
    mesh.CreateFaceVertexIndicesAttr().Set(VtIntArray { 0, 1, 2, 0, 2, 3 });
    const auto left = UsdGeomSubset::CreateGeomSubset(mesh, TfToken("Left"), UsdGeomTokens->face, VtIntArray { 0 },
                                                      TfToken("materialBind"));
    const auto right = UsdGeomSubset::CreateGeomSubset(mesh, TfToken("Right"), UsdGeomTokens->face, VtIntArray { 1 },
                                                       TfToken("materialBind"));
    const auto red = stageviz::MaterialUtils::createPreviewSurfaceMaterial(stage);
    const auto blue = stageviz::MaterialUtils::createPreviewSurfaceMaterial(stage);
    const auto green = stageviz::MaterialUtils::createPreviewSurfaceMaterial(stage);
    UsdShadeMaterialBindingAPI::Apply(left.GetPrim()).Bind(UsdShadeMaterial(stage->GetPrimAtPath(red)));
    UsdShadeMaterialBindingAPI::Apply(right.GetPrim()).Bind(UsdShadeMaterial(stage->GetPrimAtPath(blue)));
    const auto bound = [&](const UsdPrim& prim) {
        return UsdShadeMaterialBindingAPI(prim).ComputeBoundMaterial().GetPath();
    };
    const auto text = [&]() {
        std::string result;
        layer->ExportToString(&result);
        return result;
    };
    const auto original = text();
    auto assign = stageviz::assignMaterial({ mesh.GetPath() }, green);
    executeCommand(assign, current);
    require(bound(mesh.GetPrim()) == green && bound(left.GetPrim()) == green && bound(right.GetPrim()) == green,
            "mesh assignment overrides every material-binding subset");
    require(UsdShadeMaterialBindingAPI(left.GetPrim()).GetDirectBinding().GetMaterialPath() == red
                && UsdShadeMaterialBindingAPI(right.GetPrim()).GetDirectBinding().GetMaterialPath() == blue,
            "mesh assignment preserves underlying face bindings");
    undoCommand(assign, current);
    require(text() == original && bound(left.GetPrim()) == red && bound(right.GetPrim()) == blue,
            "undo restores exact preassignment face materials");
    executeCommand(assign, current);
    auto clear = stageviz::clearMaterial({ mesh.GetPath() });
    executeCommand(clear, current);
    require(bound(left.GetPrim()) == red && bound(right.GetPrim()) == blue, "clear reveals original face materials");
    undoCommand(clear, current);
    require(bound(right.GetPrim()) == green, "clear undo restores whole-mesh assignment");
    const auto wholeMesh = text();
    auto face = stageviz::assignMaterial({ left.GetPath() }, blue);
    executeCommand(face, current);
    require(bound(left.GetPrim()) == blue && bound(right.GetPrim()) == green && bound(mesh.GetPrim()) == green,
            "subset assignment automatically weakens mesh override and preserves sibling appearance");
    require(UsdShadeMaterialBindingAPI::GetMaterialBindingStrength(
                UsdShadeMaterialBindingAPI(mesh.GetPrim()).GetDirectBindingRel())
                == UsdShadeTokens->weakerThanDescendants,
            "subset bindings can win after mesh assignment");
    undoCommand(face, current);
    require(text() == wholeMesh && bound(left.GetPrim()) == green && bound(right.GetPrim()) == green,
            "one undo restores exact mesh override and original face bindings");
    executeCommand(face, current);
    require(bound(left.GetPrim()) == blue && bound(right.GetPrim()) == green, "redo restores face assignment");
    undoCommand(face, current);
    auto both = stageviz::assignMaterial({ left.GetPath(), right.GetPath() }, red);
    executeCommand(both, current);
    require(bound(left.GetPrim()) == red && bound(right.GetPrim()) == red,
            "multiple selected subsets are not overwritten by sibling preservation");
    undoCommand(both, current);
    require(text() == wholeMesh, "multi-subset undo restores exact layer");
    stage->SetEditTarget(stage->GetSessionLayer());
    auto layeredFace = stageviz::assignMaterial({ right.GetPath() }, red);
    executeCommand(layeredFace, current);
    require(bound(left.GetPrim()) == green && bound(right.GetPrim()) == red && text() == wholeMesh,
            "subset assignment overrides weaker mesh binding without changing its source layer");
    undoCommand(layeredFace, current);
    require(bound(left.GetPrim()) == green && bound(right.GetPrim()) == green
                && !stage->GetSessionLayer()->GetPrimAtPath(mesh.GetPath()),
            "layered subset undo removes created opinions and prim specs");
}

void
materialAssignmentInstancesApi()
{
    Session current;
    require(current.newStage(), "new assignment stage");
    const auto stage = current.stage();
    const auto root = stage->GetRootLayer();
    const SdfPath red = stageviz::MaterialUtils::createPreviewSurfaceMaterial(stage);
    const SdfPath blue = stageviz::MaterialUtils::createPreviewSurfaceMaterial(stage);
    const SdfPath green = stageviz::MaterialUtils::createPreviewSurfaceMaterial(stage);
    UsdGeomXform::Define(stage, SdfPath("/Source/Group"));
    for (const char* name : { "Left", "Right" }) {
        const auto mesh = UsdGeomCube::Define(stage, SdfPath(std::string("/Source/Group/") + name));
        UsdShadeMaterialBindingAPI::Apply(mesh.GetPrim()).Bind(UsdShadeMaterial(stage->GetPrimAtPath(red)));
    }
    for (const char* name : { "A", "B" }) {
        const auto prim = UsdGeomXform::Define(stage, SdfPath(std::string("/World/") + name)).GetPrim();
        prim.GetReferences().AddInternalReference(SdfPath("/Source"));
        prim.SetInstanceable(true);
    }
    const auto ordinary = UsdGeomCube::Define(stage, SdfPath("/World/Ordinary"));
    UsdShadeMaterialBindingAPI::Apply(ordinary.GetPrim()).Bind(UsdShadeMaterial(stage->GetPrimAtPath(red)));
    const SdfPath a("/World/A"), b("/World/B"), left("/World/A/Group/Left"), right("/World/A/Group/Right");
    const auto base = SdfLayer::CreateAnonymous("material_assignment_base.usda");
    base->TransferContent(root);
    root->Clear();
    const auto look = SdfLayer::CreateAnonymous("material_assignment_look.usda");
    root->SetSubLayerPaths({ look->GetIdentifier(), base->GetIdentifier() });
    stage->SetEditTarget(UsdEditTarget(look));
    const auto owner = stage->OverridePrim(a);
    owner.CreateAttribute(TfToken("keep"), SdfValueTypeNames->Int, true).Set(7);
    const auto text = [](const SdfLayerHandle& layer) {
        std::string result;
        layer->ExportToString(&result);
        return result;
    };
    const auto bound = [&](const SdfPath& path) {
        return UsdShadeMaterialBindingAPI(stage->GetPrimAtPath(path)).ComputeBoundMaterial().GetPath();
    };
    const auto checkInstances = [&]() {
        require(stage->GetPrimAtPath(a).IsInstance() && stage->GetPrimAtPath(b).IsInstance()
                    && stage->GetPrimAtPath(a).GetPrototype() == stage->GetPrimAtPath(b).GetPrototype(),
                "assignment preserves native prototype sharing");
        require(stage->GetPrimAtPath(left).IsInstanceProxy(), "selected child remains a proxy");
    };
    const auto initial = text(look), baseBefore = text(base), rootBefore = text(root);
    auto parent = stageviz::assignMaterial({ a }, blue);
    executeCommand(parent, current);
    checkInstances();
    require(bound(left) == blue && bound(right) == blue && bound(SdfPath("/World/B/Group/Left")) == red,
            "native strong parent binding overrides only its instance children");
    require(!look->GetPrimAtPath(left) && look->GetRelationshipAtPath(a.AppendProperty(TfToken("material:binding"))),
            "binding is authored on the instance root, never on proxy children");
    const auto assigned = text(look);
    undoCommand(parent, current);
    require(text(look) == initial, "undo restores exact local properties and schema metadata");
    executeCommand(parent, current);
    require(text(look) == assigned, "redo restores exact parent binding");
    auto child = stageviz::assignMaterial({ left, right }, green);
    executeCommand(child, current);
    require(bound(left) == green && bound(right) == green,
            "proxy children promote to one closest non-proxy ancestor and affect the whole instance");
    require(look->GetRelationshipAtPath(a.AppendProperty(TfToken("material:binding")))->GetCustomData().empty(),
            "assignment authors a native binding without custom bookkeeping");
    const auto childText = text(look);
    auto reset = stageviz::clearMaterial({ left, right });
    executeCommand(reset, current);
    int keep = 0;
    require(bound(left) == red && bound(right) == red && owner.GetAttribute(TfToken("keep")).Get(&keep) && keep == 7,
            "proxy Material Clear removes the ancestor binding while preserving unrelated opinions");
    stage->SetEditTarget(UsdEditTarget(root));
    undoCommand(reset, current);
    stage->SetEditTarget(UsdEditTarget(look));
    require(text(look) == childText && bound(right) == green, "reset undo restores complete binding metadata");
    undoCommand(child, current);
    undoCommand(parent, current);
    require(text(look) == initial, "assignment undo restores the original layer after reset undo");
    auto mixed = stageviz::assignMaterial({ left, SdfPath("/World/Ordinary") }, blue);
    executeCommand(mixed, current);
    require(bound(left) == blue && bound(SdfPath("/World/Ordinary")) == blue,
            "mixed ordinary and proxy targets assign together");
    stage->SetEditTarget(UsdEditTarget(root));
    undoCommand(mixed, current);
    require(text(look) == initial && text(root) == rootBefore, "undo uses the original edit target");
    stage->SetEditTarget(UsdEditTarget(look));
    auto again = stageviz::assignMaterial({ a }, blue);
    executeCommand(again, current);
    auto resetAll = stageviz::clearMaterial({ left });
    executeCommand(resetAll, current);
    require(bound(right) == red && owner.GetAttribute(TfToken("keep")).Get(&keep) && keep == 7,
            "proxy Material Clear removes only the promoted material opinion");
    undoCommand(resetAll, current);
    undoCommand(again, current);
    require(text(look) == initial && text(base) == baseBefore, "source bindings and geometry are unchanged");
    {
        stage->SetEditTarget(UsdEditTarget(root));
        auto variants = stage->GetPrimAtPath(b).GetVariantSets().AddVariantSet("look");
        variants.AddVariant("test");
        variants.SetVariantSelection("test");
        UsdEditContext context(variants.GetVariantEditContext());
        const auto before = text(root);
        auto variant = stageviz::assignMaterial({ SdfPath("/World/B/Group/Left") }, blue);
        executeCommand(variant, current);
        require(bound(SdfPath("/World/B/Group/Right")) == blue, "variant edit target supports promoted parent binding");
        undoCommand(variant, current);
        require(
            text(root) == before,
            ("variant-target undo restores exact opinions\nExpected:\n" + before + "\nActual:\n" + text(root)).c_str());
    }
    // Clear also works on native bindings authored outside Assign on local definitions.
    stage->SetEditTarget(UsdEditTarget(root));
    const auto local = UsdGeomXform::Define(stage, SdfPath("/Local")).GetPrim();
    local.GetReferences().AddInternalReference(SdfPath("/Source"));
    local.SetInstanceable(true);
    const auto beforeLocal = text(root);
    auto localAssign = stageviz::assignMaterial({ SdfPath("/Local/Group/Left") }, blue);
    executeCommand(localAssign, current);
    require(!stageviz::clearOpinionGroups(stage, { SdfPath("/Local") }).contains(stageviz::OpinionGroup::Materials),
            "generic Reset retains its existing protection of local definitions");
    auto localReset = stageviz::clearMaterial({ SdfPath("/Local/Group/Left") });
    executeCommand(localReset, current);
    require(local.IsInstance() && local.HasAuthoredReferences() && bound(SdfPath("/Local/Group/Left")) == red,
            "Clear on a local definition removes the binding but preserves source composition");
    undoCommand(localReset, current);
    undoCommand(localAssign, current);
    require(text(root) == beforeLocal, "local-definition undo restores exact layer contents");
    const auto manualBinding = UsdShadeMaterialBindingAPI::Apply(local);
    manualBinding.Bind(UsdShadeMaterial(stage->GetPrimAtPath(green)), UsdShadeTokens->strongerThanDescendants);
    manualBinding.Bind(UsdShadeMaterial(stage->GetPrimAtPath(blue)), UsdShadeTokens->strongerThanDescendants,
                       UsdShadeTokens->preview);
    manualBinding.GetDirectBindingRel().SetDocumentation("Preserve binding metadata on undo");
    const auto manualBefore = text(root);
    auto clearManual = stageviz::clearMaterial({ SdfPath("/Local/Group/Left") });
    executeCommand(clearManual, current);
    require(!root->GetRelationshipAtPath(SdfPath("/Local.material:binding"))
                && !root->GetRelationshipAtPath(SdfPath("/Local.material:binding:preview"))
                && local.HasAuthoredReferences(),
            "clear removes unmarked native bindings and preserves composition");
    undoCommand(clearManual, current);
    require(text(root) == manualBefore, "clear undo restores all binding purposes and metadata exactly");
    stage->SetEditTarget(UsdEditTarget(look));
    look->SetPermissionToEdit(false);
    auto locked = stageviz::assignMaterial({ left }, blue);
    executeCommand(locked, current);
    require(text(look) == initial, "locked layer rejects assignment before authoring");
    look->SetPermissionToEdit(true);
}

void
renderIsolationInstances()
{
    auto source = UsdStage::CreateInMemory();
    UsdGeomXform::Define(source, SdfPath("/Library/Inner"));
    auto body = UsdGeomCube::Define(source, SdfPath("/Library/Inner/Body"));
    body.GetSizeAttr().Set(2.0);
    auto material = UsdShadeMaterial::Define(source, SdfPath("/Looks/Surface"));
    auto shader = UsdShadeShader::Define(source, SdfPath("/ShaderLibrary/Surface"));
    shader.CreateIdAttr(VtValue(TfToken("UsdPreviewSurface")));
    material.CreateSurfaceOutput().ConnectToSource(shader.CreateOutput(TfToken("surface"), SdfValueTypeNames->Token));
    UsdShadeMaterialBindingAPI::Apply(body.GetPrim()).Bind(material);
    UsdGeomXform::Define(source, SdfPath("/Library/Outer"));
    for (const char* name : { "Left", "Right" }) {
        auto inner = UsdGeomXform::Define(source, SdfPath(std::string("/Library/Outer/") + name)).GetPrim();
        inner.GetReferences().AddInternalReference(SdfPath("/Library/Inner"));
        inner.SetInstanceable(true);
    }
    for (const char* name : { "A", "B" }) {
        auto outer = UsdGeomXform::Define(source, SdfPath(std::string("/World/") + name)).GetPrim();
        outer.GetReferences().AddInternalReference(SdfPath("/Library/Outer"));
        outer.SetInstanceable(true);
    }
    require(source->GetPrimAtPath(SdfPath("/World/A")).GetPrototype()
                == source->GetPrimAtPath(SdfPath("/World/B")).GetPrototype(),
            "fixture shares an outer native prototype");
    auto collectionMaterial = UsdShadeMaterial::Define(source, SdfPath("/Looks/CollectionSurface"));
    auto collectionOwner = source->DefinePrim(SdfPath("/Collections/Group"));
    auto collection = UsdCollectionAPI::Apply(collectionOwner, TfToken("parts"));
    collection.GetIncludesRel().SetTargets({ SdfPath("/World/A/Left/Body") });
    UsdShadeMaterialBindingAPI::Apply(source->GetPrimAtPath(SdfPath("/World/A")))
        .Bind(collection, collectionMaterial, TfToken("parts"), UsdShadeTokens->strongerThanDescendants);
    UsdGeomCube::Define(source, SdfPath("/Other"));
    source->GetPrimAtPath(SdfPath("/Library/Inner"))
        .CreateRelationship(TfToken("unrelated"))
        .SetTargets({ SdfPath("/Other") });
    UsdLuxDistantLight::Define(source, SdfPath("/Lighting/Key"));
    std::string original;
    source->GetRootLayer()->ExportToString(&original);
    const auto originalPopulation = source->GetPopulationMask();

    stageviz::RenderIsolation isolation;
    isolation.setStage(source);
    require(isolation.stage() == source && !isolation.active(), "unisolated stage has no extra population");
    isolation.setMask({ SdfPath("/World/A") });
    const auto rendered = isolation.stage();
    require(rendered && rendered != source && isolation.active(), "native isolation owns a private population");
    require(rendered->GetPrimAtPath(SdfPath("/World/A/Left/Body")).IsInstanceProxy(),
            "whole instance isolation retains nested proxy geometry");
    require(!rendered->GetPrimAtPath(SdfPath("/World/B")) && !rendered->GetPrimAtPath(SdfPath("/Other")),
            "unselected shared instances and arbitrary relationship targets stay excluded");
    require(bool(rendered->GetPrimAtPath(SdfPath("/Lighting/Key"))), "isolation retains scene lighting");
    require(bool(rendered->GetPrimAtPath(shader.GetPath())), "shader connections retain external network dependencies");
    require(UsdShadeMaterialBindingAPI(rendered->GetPrimAtPath(SdfPath("/World/A/Left/Body")))
                    .ComputeBoundMaterial()
                    .GetPath()
                == collectionMaterial.GetPath(),
            "external collection bindings retain their collection owner and material");
    auto isolatedBody = rendered->GetPrimAtPath(SdfPath("/World/A/Right/Body"));
    require(UsdShadeMaterialBindingAPI(isolatedBody).ComputeBoundMaterial().GetPath() == material.GetPath(),
            "proxy material bindings retain their external material");

    isolation.setMask({ SdfPath("/World/A/Left"), SdfPath("/World/B/Right") });
    require(isolation.stage() == rendered, "changing isolation reuses the render stage");
    require(rendered->GetPrimAtPath(SdfPath("/World/A/Left/Body"))
                && rendered->GetPrimAtPath(SdfPath("/World/B/Right/Body"))
                && !rendered->GetPrimAtPath(SdfPath("/World/A/Right"))
                && !rendered->GetPrimAtPath(SdfPath("/World/B/Left")),
            "nested selections do not produce a cross-product of shared instances");
    body.GetSizeAttr().Set(4.0);
    double size = 0;
    require(UsdGeomCube(rendered->GetPrimAtPath(SdfPath("/World/A/Left/Body"))).GetSizeAttr().Get(&size) && size == 4.0,
            "live source values propagate through shared layers");
    auto replacement = UsdShadeMaterial::Define(source, SdfPath("/Looks/Replacement"));
    UsdShadeMaterialBindingAPI(body.GetPrim()).Bind(replacement);
    require(isolation.stage() == rendered
                && UsdShadeMaterialBindingAPI(rendered->GetPrimAtPath(SdfPath("/World/B/Right/Body")))
                           .ComputeBoundMaterial()
                           .GetPath()
                       == replacement.GetPath(),
            "dependency notices update the private material population");
    const SdfPath addedLight("/Lighting/Added");
    UsdLuxDistantLight::Define(source, addedLight);
    require(isolation.stage() == rendered && rendered->GetPrimAtPath(addedLight),
            "structural notices invalidate the cached scene lights");
    source->RemovePrim(addedLight);
    isolation.setMask({});
    require(isolation.stage() == source && !isolation.active() && source->GetPrimAtPath(SdfPath("/Other"))
                && source->GetPrimAtPath(SdfPath("/World/B/Left/Body")),
            "clearing isolation returns the original full stage");
    isolation.setMask({ SdfPath("/World/A/Left") });
    require(isolation.stage() == rendered && !rendered->GetPrimAtPath(SdfPath("/World/B")),
            "re-entering isolation reuses its private population");
    isolation.setMask({});
    require(source->GetPopulationMask() == originalPopulation, "source population never changes");
    body.GetSizeAttr().Set(2.0);
    UsdShadeMaterialBindingAPI(body.GetPrim()).Bind(material);
    source->RemovePrim(replacement.GetPath());
    std::string after;
    source->GetRootLayer()->ExportToString(&after);
    require(after == original, "isolation leaves no authored USD changes");
    auto ordinary = UsdStage::CreateInMemory();
    UsdGeomCube::Define(ordinary, SdfPath("/Cube"));
    isolation.setStage(ordinary);
    isolation.setMask({ SdfPath("/Cube") });
    require(isolation.stage() != ordinary && isolation.active(),
            "ordinary geometry uses the same private population as instances");
}

void
renderIsolationOrdinaryPrims()
{
    auto source = UsdStage::CreateInMemory();
    UsdGeomXform::Define(source, SdfPath("/World"));
    const std::vector<TfToken> types { TfToken("Mesh"),   TfToken("Cube"),  TfToken("Sphere"), TfToken("BasisCurves"),
                                       TfToken("Points"), TfToken("Xform"), TfToken("Scope"),  TfToken("Camera") };
    for (const TfToken& type : types)
        source->DefinePrim(SdfPath("/World").AppendChild(type), type);
    std::string original;
    source->GetRootLayer()->ExportToString(&original);
    stageviz::RenderIsolation isolation;
    isolation.setStage(source);
    require(isolation.stage() == source && !isolation.active(), "no private stage is needed before isolation");
    UsdStageRefPtr rendered;
    for (const TfToken& type : types) {
        const SdfPath root = SdfPath("/World").AppendChild(type);
        isolation.setMask({ root });
        const auto current = isolation.stage();
        require(current && current != source && isolation.active(), "every prim type uses a private population");
        require(!rendered || current == rendered, "different prim types reuse the same private stage");
        rendered = current;
        require(current->GetPrimAtPath(root).GetTypeName() == type, "isolation retains the requested prim type");
        for (const TfToken& other : types)
            require(bool(current->GetPrimAtPath(SdfPath("/World").AppendChild(other))) == (other == type),
                    "ordinary isolation excludes unselected siblings");
    }
    isolation.setMask({ SdfPath("/World/Mesh"), SdfPath("/World/Points") });
    require(isolation.stage() == rendered && rendered->GetPrimAtPath(SdfPath("/World/Mesh"))
                && rendered->GetPrimAtPath(SdfPath("/World/Points"))
                && !rendered->GetPrimAtPath(SdfPath("/World/Cube")),
            "mixed ordinary prim types share a population mask");
    isolation.setMask({});
    require(isolation.stage() == source && !isolation.active(), "clearing ordinary isolation restores the full source");
    isolation.setMask({ SdfPath("/World/Cube") });
    require(isolation.stage() == rendered && !rendered->GetPrimAtPath(SdfPath("/World/Mesh")),
            "ordinary re-entry reuses a narrowed private stage");
    std::string after;
    source->GetRootLayer()->ExportToString(&after);
    require(after == original && source->GetPopulationMask() == UsdStagePopulationMask::All(),
            "ordinary isolation never authors source changes or changes its population");
}

void
commandSelectionApi()
{
    Session session;
    require(session.newStage(), "new stage");
    session.stage()->DefinePrim(SdfPath("/A"));
    session.stage()->DefinePrim(SdfPath("/A/Leaf"));
    session.stage()->DefinePrim(SdfPath("/B"));
    session.stage()->DefinePrim(SdfPath("/B/Leaf"));

    stageviz::Command select = stageviz::selectPaths({ SdfPath("/A") });
    executeCommand(select, session);
    require(session.selectionList()->paths() == QList<SdfPath>({ SdfPath("/A") }), "selectPaths command");
    undoCommand(select, session);
    require(session.selectionList()->paths().isEmpty(), "selectPaths undo");

    stageviz::Command all = stageviz::selectAll(false);
    executeCommand(all, session);
    const QList<SdfPath> roots = session.selectionList()->paths();
    require(roots.contains(SdfPath("/World")) && roots.contains(SdfPath("/A")) && roots.contains(SdfPath("/B"))
                && roots.size() == 3,
            "selectAll root mode");
    undoCommand(all, session);

    session.selectionList()->updatePaths({ SdfPath("/A/Leaf") });
    stageviz::Command invert = stageviz::selectInvert();
    executeCommand(invert, session);
    require(session.selectionList()->paths().contains(SdfPath("/B/Leaf"))
                && !session.selectionList()->paths().contains(SdfPath("/A/Leaf")),
            "selectInvert command");
    undoCommand(invert, session);
    require(session.selectionList()->paths() == QList<SdfPath>({ SdfPath("/A/Leaf") }), "selectInvert undo");

    stageviz::Command invertParents = stageviz::selectInvert(stageviz::SelectionDomain {});
    executeCommand(invertParents, session);
    const auto invertedParents = session.selectionList()->paths();
    require(invertedParents.size() == 2 && invertedParents.contains(SdfPath("/World"))
                && invertedParents.contains(SdfPath("/B")),
            "top-level inversion excludes the top-level prim containing a selected descendant");
    undoCommand(invertParents, session);

    const SdfPath front("/A/Front");
    const SdfPath back("/A/Back");
    UsdGeomSphere::Define(session.stage(), front);
    UsdGeomSphere::Define(session.stage(), back);
    UsdGeomSphere::Define(session.stage(), SdfPath("/A/Hidden"))
        .CreateVisibilityAttr()
        .Set(UsdGeomTokens->invisible, UsdTimeCode(1));
    UsdGeomSphere::Define(session.stage(), SdfPath("/B/OutsideMask"));
    session.setMask({ SdfPath("/A") });
    session.selectionList()->updatePaths({ front });
    stageviz::Command invertGeometry = stageviz::selectInvert(
        { stageviz::SelectionDomain::Kind::Geometry, {}, UsdTimeCode(1) });
    executeCommand(invertGeometry, session);
    require(session.selectionList()->paths() == QList<SdfPath>({ back }),
            "viewport invert excludes non-geometry, hidden geometry and geometry outside the mask");
    undoCommand(invertGeometry, session);
    require(session.selectionList()->paths() == QList<SdfPath>({ front }), "viewport invert undo");
    executeCommand(invertGeometry, session);
    require(session.selectionList()->paths() == QList<SdfPath>({ back }), "viewport invert redo");
    const stageviz::SelectionDomain spheres { stageviz::SelectionDomain::Kind::PrimType, TfToken("Sphere") };
    stageviz::Command selectSpheres = stageviz::selectAll(spheres);
    executeCommand(selectSpheres, session);
    const SdfPath hidden("/A/Hidden");
    require(session.selectionList()->paths() == QList<SdfPath>({ front, back, hidden }),
            "exact selection matches the USD prim type in the mask");
    undoCommand(selectSpheres, session);
    stageviz::Command invertSpheres = stageviz::selectInvert(spheres);
    executeCommand(invertSpheres, session);
    require(session.selectionList()->paths() == QList<SdfPath>({ front, hidden }),
            "exact inversion uses the same domain as exact selection");
    session.setMask({});

    stageviz::Command isolate = stageviz::isolatePaths({ SdfPath("/A") });
    executeCommand(isolate, session);
    require(session.mask() == QList<SdfPath>({ SdfPath("/A") }), "isolatePaths command");
    undoCommand(isolate, session);
    require(session.mask().isEmpty(), "isolatePaths undo");
}

void
newXformGroupingApi()
{
    for (bool selectCreated : { true, false }) {
        for (bool descendant : { false, true }) {
            Session current;
            require(current.newStage(), "new grouping fixture");
            auto parent = UsdGeomXform::Define(current.stage(), SdfPath("/World"));
            parent.AddTranslateOp().Set(GfVec3d(7, 8, 9));
            auto child = UsdGeomXform::Define(current.stage(), SdfPath("/World/A"));
            child.AddTranslateOp().Set(GfVec3d(1, 2, 3));
            UsdGeomXform::Define(current.stage(), SdfPath("/World/A/Child"));
            UsdGeomXform::Define(current.stage(), SdfPath("/World/B"));
            const QList<SdfPath> selection = descendant
                                                 ? QList<SdfPath> { SdfPath("/World/A/Child"), SdfPath("/World/A") }
                                                 : QList<SdfPath> { SdfPath("/World/A") };
            current.selectionList()->updatePaths(selection);
            GfMatrix4d before;
            QString error;
            require(stageviz::stage::worldTransform(current.stage(), SdfPath("/World/A"), before, error),
                    "capture placement");
            auto command = stageviz::newXformPath(SdfPath("/World"), "Group", selectCreated);
            for (int redo = 0; redo < 2; ++redo) {
                executeCommand(command, current);
                require(current.stage()->GetPrimAtPath(SdfPath("/World/Group/A/Child"))
                            && !current.stage()->GetPrimAtPath(SdfPath("/World/A")),
                        "group the selected root and subtree");
                require(bool(current.stage()->GetPrimAtPath(SdfPath("/World/B"))),
                        "leave unselected siblings unchanged");
                GfMatrix4d after;
                require(stageviz::stage::worldTransform(current.stage(), SdfPath("/World/Group/A"), after, error)
                            && GfIsClose(before, after, 1e-8),
                        "grouping preserves world placement");
                require(selectCreated ? current.selectionList()->paths() == QList<SdfPath> { SdfPath("/World/Group") }
                                      : current.selectionList()->paths().contains(SdfPath("/World/Group/A")),
                        "select the wrapper or remap selected children");
                undoCommand(command, current);
                require(!current.stage()->GetPrimAtPath(SdfPath("/World/Group"))
                            && current.stage()->GetPrimAtPath(SdfPath("/World/A/Child")),
                        "undo restores hierarchy");
                require(current.selectionList()->paths() == selection, "undo restores exact selection");
            }
        }
    }
    Session current;
    require(current.newStage(), "new empty Xform fixture");
    UsdGeomXform::Define(current.stage(), SdfPath("/World"));
    current.selectionList()->updatePaths({ SdfPath("/World") });
    auto command = stageviz::newXformPath(SdfPath("/World"), "Empty");
    executeCommand(command, current);
    require(bool(current.stage()->GetPrimAtPath(SdfPath("/World/Empty"))),
            "explicit destination parent creates an empty child");
}

void
crossLayerChildCreationApi()
{
    Session current;
    require(current.newStage(), "new cross-layer child fixture");
    const auto stage = current.stage();
    const auto root = stage->GetRootLayer();
    const auto look = SdfLayer::CreateAnonymous("children.usda");
    root->SetSubLayerPaths({ look->GetIdentifier() });
    UsdGeomXform::Define(stage, SdfPath("/World"));
    UsdGeomCube::Define(stage, SdfPath("/World/Existing"));
    const auto asset = UsdStage::CreateInMemory();
    UsdGeomXform::Define(asset, SdfPath("/Asset/Nested"));
    UsdGeomCube::Define(asset, SdfPath("/Asset/Nested/Original"));
    const auto reference = UsdGeomXform::Define(stage, SdfPath("/Referenced")).GetPrim();
    reference.GetReferences().AddReference(asset->GetRootLayer()->GetIdentifier(), SdfPath("/Asset"));
    const auto instance = UsdGeomXform::Define(stage, SdfPath("/Instance")).GetPrim();
    instance.GetReferences().AddReference(asset->GetRootLayer()->GetIdentifier(), SdfPath("/Asset"));
    instance.SetInstanceable(true);
    const auto text = [](const SdfLayerHandle& layer) {
        std::string value;
        layer->ExportToString(&value);
        return value;
    };
    const auto rootBefore = text(root), sourceBefore = text(asset->GetRootLayer());
    const QString assetId = QString::fromStdString(asset->GetRootLayer()->GetIdentifier());
    for (const auto& parent : { SdfPath("/World"), SdfPath("/Referenced/Nested") }) {
        for (bool seeded : { false, true }) {
            stage->SetEditTarget(look);
            if (seeded)
                stage->OverridePrim(parent).CreateAttribute(TfToken("keep"), SdfValueTypeNames->Int, true).Set(7);
            const auto before = text(look);
            const std::vector<std::function<stageviz::Command()>> commands {
                [&]() { return stageviz::newPrimPath(parent, "Added", TfToken("Xform")); },
                [&]() { return stageviz::newScopePath(parent, "Added"); },
                [&]() { return stageviz::newMeshPath(parent, "Added"); },
                [&]() { return stageviz::newLightPath(parent, "Added", stageviz::LightType::Point); },
                [&]() { return stageviz::newMaterialPath(parent, "Added"); },
                [&]() { return stageviz::newReferencePath(parent, "Added", assetId, SdfPath("/Asset")); },
                [&]() { return stageviz::newPayloadPath(parent, "Added", assetId, SdfPath("/Asset")); }
            };
            for (const auto& make : commands) {
                stage->SetEditTarget(look);
                auto command = make();
                executeCommand(command, current);
                const auto path = parent.AppendChild(TfToken("Added"));
                require(stage->GetPrimAtPath(path).IsDefined() && look->GetPrimAtPath(path),
                        "new child is defined in selected sublayer beneath another layer's parent");
                require(look->GetPrimAtPath(parent)->GetSpecifier() == SdfSpecifierOver,
                        "existing composed parent receives an over, not a replacement definition");
                stage->SetEditTarget(root);
                undoCommand(command, current);
                require(!stage->GetPrimAtPath(path) && text(look) == before,
                        "undo restores exact destination opinions after edit-target switch");
                executeCommand(command, current);
                require(bool(look->GetPrimAtPath(path)), "redo uses original creation layer after edit-target switch");
                undoCommand(command, current);
                require(text(look) == before && text(root) == rootBefore && text(asset->GetRootLayer()) == sourceBefore,
                        "creation leaves defining and referenced source layers unchanged");
            }
            look->Clear();
        }
    }
    stage->SetEditTarget(look);
    const auto emptyLook = text(look);
    QString error;
    require(!stageviz::layer::validateChildParent(stage, look, SdfPath("/Instance"), error),
            "reject instance root children");
    require(!stageviz::layer::validateChildParent(stage, look, SdfPath("/Instance/Nested"), error),
            "reject instance proxy children");
    auto rename = stageviz::renamePath(SdfPath("/World/Existing"), "Moved");
    executeCommand(rename, current);
    require(stage->GetPrimAtPath(SdfPath("/World/Existing")) && !stage->GetPrimAtPath(SdfPath("/World/Moved"))
                && text(root) == rootBefore && text(look) == emptyLook,
            "cross-layer rename keeps its original ownership restrictions");
}

void
rootPrimEditingOrder()
{
    for (bool explicitOrder : { false, true }) {
        for (int operation = 0; operation < 5; ++operation) {
            Session session;
            require(session.newStage(), "root editing fixture");
            const auto stage = session.stage();
            const auto root = stage->GetRootLayer();
            for (const auto name : { "/Root0", "/Root1", "/Root2" }) {
                UsdGeomXform::Define(stage, SdfPath(name));
                UsdGeomCube::Define(stage, SdfPath(std::string(name) + "/Mesh"));
            }
            if (explicitOrder)
                root->SetRootPrimOrder({ TfToken("Root2"), TfToken("Root0"), TfToken("Root1") });
            const auto order = [&]() {
                TfTokenVector result;
                stageviz::stage::captureChildOrder(stage, SdfPath::AbsoluteRootPath(), result);
                return result;
            };
            const auto before = order();
            session.viewState()->viewCamera()->setCameraUp(ViewCamera::Y);
            const auto opinion = root->GetField(SdfPath::AbsoluteRootPath(), SdfFieldKeys->PrimOrder);
            int begins = 0, ends = 0;
            QObject::connect(&session, &Session::stageRetargeting,
                             [&](UsdStageRefPtr value, bool begin, bool equivalent) {
                                 require(QThread::currentThread() == session.thread(),
                                         "ordering runs on session thread");
                                 require(value == stage && equivalent, "ordering preserves rendered stage");
                                 if (begin)
                                     ++begins;
                                 else
                                     ++ends;
                             });
            auto command = operation == 0   ? stageviz::deletePaths({ SdfPath("/Root1") })
                           : operation == 1 ? stageviz::copyPaths({ SdfPath("/Root1") })
                           : operation == 2 ? stageviz::instancePaths({ SdfPath("/Root1") })
                           : operation == 3 ? stageviz::movePath({ SdfPath("/Root1") }, SdfPath::AbsoluteRootPath(), 0)
                                            : stageviz::renamePath(SdfPath("/Root2"), QStringLiteral("Renamed"));
            executeCommand(command, session);
            const auto after = order();
            require(after != before, "root edit changes hierarchy or order");
            if (operation == 3)
                require(after.front() == TfToken("Root1"), "reorder moves to requested index");
            if (operation == 4) {
                auto renamedOrder = before;
                std::replace(renamedOrder.begin(), renamedOrder.end(), TfToken("Root2"), TfToken("Renamed"));
                require(after == renamedOrder, "rename preserves the sibling slot");
                if (!explicitOrder)
                    require(root->GetField(SdfPath::AbsoluteRootPath(), SdfFieldKeys->PrimOrder) == opinion,
                            "rename does not author a redundant root order opinion");
            }
            undoCommand(command, session);
            require(order() == before, "undo restores composed root order");
            if (operation == 1 || operation == 2)
                require(root->GetField(SdfPath::AbsoluteRootPath(), SdfFieldKeys->PrimOrder) == opinion,
                        "duplicate undo does not introduce redundant root metadata");
            executeCommand(command, session);
            require(order() == after, "redo restores edited root order");
            undoCommand(command, session);
            require(order() == before && begins == ends, "root order transactions remain paired");
            require(session.viewState()->viewCamera()->cameraUp() == ViewCamera::Y,
                    "root metadata preserves the independent camera up axis");
            if (operation == 3)
                require(begins == 4, "each genuine root reorder retains renderer resources");
            if (operation == 4 && explicitOrder)
                require(begins > 0, "rename repairs authored order while retaining renderer resources");
        }
    }
}

void
rootPrimCreationOrder()
{
    for (bool explicitOrder : { false, true }) {
        Session session;
        require(session.newStage(), "create root-order fixture");
        const auto stage = session.stage();
        const auto root = stage->GetRootLayer();
        const auto library = SdfLayer::CreateAnonymous("root-order-library.usda");
        UsdShadeMaterial::Define(UsdStage::Open(library), SdfPath("/Materials/Paint"));
        root->SetSubLayerPaths({ library->GetIdentifier() });
        if (explicitOrder)
            root->SetRootPrimOrder({ TfToken("Materials"), TfToken("World") });
        const VtValue opinion = root->GetField(SdfPath::AbsoluteRootPath(), SdfFieldKeys->PrimOrder);
        TfTokenVector before;
        stageviz::stage::captureChildOrder(stage, SdfPath::AbsoluteRootPath(), before);
        for (const auto& shape : { TfToken("Plane"), TfToken("Sphere"), TfToken("Cube"), TfToken("Mesh") }) {
            auto command = shape == TfToken("Mesh")
                               ? stageviz::newMeshPath(SdfPath::AbsoluteRootPath(), "Added")
                               : stageviz::newPrimPath(SdfPath::AbsoluteRootPath(), "Added", shape);
            executeCommand(command, session);
            require(bool(stage->GetPrimAtPath(SdfPath("/Added"))), "root primitive created");
            TfTokenVector expected = before;
            expected.push_back(TfToken("Added"));
            TfTokenVector actual;
            stageviz::stage::captureChildOrder(stage, SdfPath::AbsoluteRootPath(), actual);
            require(actual == expected, "new primitive appends after existing composed roots");
            require(root->GetField(SdfPath::AbsoluteRootPath(), SdfFieldKeys->PrimOrder) == opinion,
                    "creation does not rewrite an already-correct root order opinion");
            undoCommand(command, session);
            require(!stage->GetPrimAtPath(SdfPath("/Added")), "root primitive undo removes only the addition");
            require(root->GetField(SdfPath::AbsoluteRootPath(), SdfFieldKeys->PrimOrder) == opinion,
                    "undo preserves the exact original order opinion");
            executeCommand(command, session);
            require(bool(stage->GetPrimAtPath(SdfPath("/Added"))), "root primitive redo");
            require(root->GetField(SdfPath::AbsoluteRootPath(), SdfFieldKeys->PrimOrder) == opinion,
                    "redo avoids the same root-order resync");
            undoCommand(command, session);
        }
    }
}

void
commandAuthoringApi()
{
    Session session;
    require(session.newStage(), "new stage");
    session.stage()->DefinePrim(SdfPath("/World"), TfToken("Xform"));

    stageviz::Command newPrim = stageviz::newPrimPath(SdfPath("/World"), "123 part", TfToken("Xform"));
    executeCommand(newPrim, session);
    require(bool(session.stage()->GetPrimAtPath(SdfPath("/World/_23_part"))), "newPrimPath authors sanitized prim");
    undoCommand(newPrim, session);
    require(!session.stage()->GetPrimAtPath(SdfPath("/World/_23_part")), "newPrimPath undo");

    stageviz::Command scope = stageviz::newScopePath(SdfPath("/World"), "Scope");
    executeCommand(scope, session);
    require(session.stage()->GetPrimAtPath(SdfPath("/World/Scope")).GetTypeName() == TfToken("Scope"),
            "newScopePath authors scope");

    // This case needs an empty Xform; grouping behavior is covered separately.
    session.selectionList()->updatePaths({});
    stageviz::Command xform = stageviz::newXformPath(SdfPath("/World"), "Xform");
    executeCommand(xform, session);
    require(session.stage()->GetPrimAtPath(SdfPath("/World/Xform")).GetTypeName() == TfToken("Xform"),
            "newXformPath authors xform");

    stageviz::Command material = stageviz::newMaterialPath(SdfPath("/World"), "Material");
    executeCommand(material, session);
    require(session.stage()->GetPrimAtPath(SdfPath("/World/Material")).IsA<UsdShadeMaterial>(),
            "newMaterialPath authors material");

    stageviz::Command rename = stageviz::renamePath(SdfPath("/World/Xform"), "Renamed");
    executeCommand(rename, session);
    require(bool(session.stage()->GetPrimAtPath(SdfPath("/World/Renamed"))), "renamePath command");
    undoCommand(rename, session);
    require(bool(session.stage()->GetPrimAtPath(SdfPath("/World/Xform"))), "renamePath undo");

    stageviz::Command copy = stageviz::copyPaths({ SdfPath("/World/Xform") });
    executeCommand(copy, session);
    require(bool(session.stage()->GetPrimAtPath(SdfPath("/World/Xform_1"))), "copyPaths command");
    undoCommand(copy, session);
    require(!session.stage()->GetPrimAtPath(SdfPath("/World/Xform_1")), "copyPaths undo");

    session.stage()->DefinePrim(SdfPath("/World/Xform/Geom"), TfToken("Cube"));
    stageviz::Command instance = stageviz::instancePaths({ SdfPath("/World/Xform") });
    executeCommand(instance, session);
    const UsdPrim instancePrim = session.stage()->GetPrimAtPath(SdfPath("/World/Xform_1"));
    require(instancePrim && instancePrim.IsInstanceable(), "instancePaths authors instanceable prim");
    require(instancePrim.IsInstance(), "instancePaths composes as a USD instance");
    require(session.stage()->GetPrimAtPath(SdfPath("/World/Xform_1/Geom")).IsInstanceProxy(),
            "instancePaths exposes child as instance proxy");
    undoCommand(instance, session);
    require(!session.stage()->GetPrimAtPath(SdfPath("/World/Xform_1")), "instancePaths undo");

    stageviz::Command remove = stageviz::deletePaths({ SdfPath("/World/Scope") });
    executeCommand(remove, session);
    require(!session.stage()->GetPrimAtPath(SdfPath("/World/Scope")), "deletePaths command");
    undoCommand(remove, session);
    require(bool(session.stage()->GetPrimAtPath(SdfPath("/World/Scope"))), "deletePaths undo");

    // CommandStack itself depends on the global Stageviz Application/session
    // accessor. Native regression tests exercise command execute/undo directly
    // against their explicit Session; stack history behavior belongs in an
    // Application-backed integration test.
}

void
flattenedInstanceCleanupApi()
{
    Session current;
    require(current.newStage(), "new flattened cleanup stage");
    const auto stage = current.stage();
    const auto layer = stage->GetRootLayer();
    require(layer->ImportFromString(R"USD(#usda 1.0
 over "Flattened_Prototype_1" {
 def Cube "Geom" {

}
}
 over "Flattened_Prototype_99" {
 def Cube "Unrelated" {

}
}
 def Xform "One" (instanceable = true
 prepend references = </Flattened_Prototype_1>) {

}
 def Xform "Two" (instanceable = true
 prepend references = </Flattened_Prototype_1>) {

}
)USD"),
            "flattened cleanup fixture");
    require(stage->GetPrimAtPath(SdfPath("/One")).IsInstance(), "fixture has native instances");
    auto first = stageviz::deletePaths({ SdfPath("/One") });
    executeCommand(first, current);
    require(bool(layer->GetPrimAtPath(SdfPath("/Flattened_Prototype_1"))), "shared source retained");
    auto last = stageviz::deletePaths({ SdfPath("/Two") });
    executeCommand(last, current);
    require(!layer->GetPrimAtPath(SdfPath("/Flattened_Prototype_1")), "last instance removes its flattened source");
    require(bool(layer->GetPrimAtPath(SdfPath("/Flattened_Prototype_99"))), "unrelated hidden source retained");
    undoCommand(last, current);
    require(stage->GetPrimAtPath(SdfPath("/Two/Geom")).IsInstanceProxy(), "undo restores source and instance");
    executeCommand(last, current);
    require(!layer->GetPrimAtPath(SdfPath("/Flattened_Prototype_1")), "redo cleans source again");
    undoCommand(last, current);
    undoCommand(first, current);
    require(stage->GetPrimAtPath(SdfPath("/One/Geom")).IsInstanceProxy(), "undo restores shared instances");
    stage->GetPrimAtPath(SdfPath("/One")).SetInstanceable(false);
    stage->GetPrimAtPath(SdfPath("/Two")).SetInstanceable(false);
    auto editable = stageviz::deletePaths({ SdfPath("/One"), SdfPath("/Two") });
    executeCommand(editable, current);
    require(!layer->GetPrimAtPath(SdfPath("/Flattened_Prototype_1")), "editable reference users also clean source");
    undoCommand(editable, current);
    require(bool(stage->GetPrimAtPath(SdfPath("/One/Geom"))), "editable cleanup undo");
}

void
flattenedInstanceDependenciesApi()
{
    const std::vector<std::string> users {
        R"USD(def Xform "User" (prepend references = </Flattened_Prototype_1>) {

})USD",
        R"USD(def Xform "User" (active = false
 prepend references = </Flattened_Prototype_1>) {

})USD",
        R"USD(def Xform "User" (prepend payload = </Flattened_Prototype_1>) {

})USD",
        R"USD(def Xform "User" (prepend inherits = </Flattened_Prototype_1>) {

})USD",
        R"USD(def Xform "User" (prepend specializes = </Flattened_Prototype_1>) {

})USD",
        R"USD(def Xform "User" {
 rel target = </Flattened_Prototype_1/Geom>
})USD",
        R"USD(def Xform "User" {
 float input.connect = </Flattened_Prototype_1/Geom.output>
})USD",
        R"USD(def Xform "User" (variants = {
string look = "off"
}
 prepend variantSets = "look") {

            variantSet "look" = {
 "off" {

} "on" (prepend references = </Flattened_Prototype_1>) {

}
}

})USD"
    };
    for (const auto& user : users) {
        Session current;
        require(current.newStage(), "new dependency stage");
        const auto stage = current.stage();
        const auto layer = stage->GetRootLayer();
        require(layer->ImportFromString(std::string(R"USD(#usda 1.0
 over "Flattened_Prototype_1" {
 def Cube "Geom" {

}
}
 def Xform "One" (instanceable = true
 prepend references = </Flattened_Prototype_1>) {

}
)USD") + user),
                "authored dependency fixture");
        auto remove = stageviz::deletePaths({ SdfPath("/One") });
        executeCommand(remove, current);
        require(bool(layer->GetPrimAtPath(SdfPath("/Flattened_Prototype_1"))),
                "surviving authored user protects source");
        undoCommand(remove, current);
        require(stage->GetPrimAtPath(SdfPath("/One/Geom")).IsInstanceProxy(), "protected cleanup undo");
        if (user == users.front()) {
            executeCommand(remove, current);
            auto lastUser = stageviz::deletePaths({ SdfPath("/User") });
            executeCommand(lastUser, current);
            require(!layer->GetPrimAtPath(SdfPath("/Flattened_Prototype_1")), "last ordinary reference cleans source");
        }
    }
    for (bool muted : { false, true }) {
        Session current;
        require(current.newStage(), "new layered dependency stage");
        const auto stage = current.stage();
        const auto layer = stage->GetRootLayer();
        const auto weak = SdfLayer::CreateAnonymous("hidden-user.usda");
        require(weak->ImportFromString(R"USD(#usda 1.0
 def Xform "HiddenUser" (prepend references = </Flattened_Prototype_1>) {

}
)USD"),
                "hidden user layer");
        require(layer->ImportFromString(R"USD(#usda 1.0
 over "Flattened_Prototype_1" {
 def Cube "Geom" {

}
}
 def Xform "One" (instanceable = true
 prepend references = </Flattened_Prototype_1>) {

}
)USD"),
                "layered source fixture");
        layer->SetSubLayerPaths({ weak->GetIdentifier() });
        if (muted)
            stage->MuteLayer(weak->GetIdentifier());
        auto remove = stageviz::deletePaths({ SdfPath("/One") });
        executeCommand(remove, current);
        require(bool(layer->GetPrimAtPath(SdfPath("/Flattened_Prototype_1"))),
                "muted and active layer users protect source");
    }
}

void
flattenedInstanceNestedCleanupApi()
{
    Session current;
    require(current.newStage(), "new nested flattened stage");
    const auto stage = current.stage();
    const auto layer = stage->GetRootLayer();
    require(layer->ImportFromString(R"USD(#usda 1.0
 over "Flattened_Prototype_1" {
 def Cube "Geom" {

}
}
 over "Flattened_Prototype_2" {

    def Xform "Inner" (instanceable = true
 prepend references = </Flattened_Prototype_1>) {

}

}
 def Xform "Group" {

    def Xform "One" (instanceable = true
 prepend references = </Flattened_Prototype_2>) {

}

}
)USD"),
            "nested instance fixture");
    const auto sources = stageviz::command::flattenedInstanceSources(stage, layer, { SdfPath("/Group") });
    require(sources.contains(SdfPath("/Flattened_Prototype_2")), "collect outer source");
    require(sources.contains(SdfPath("/Flattened_Prototype_1")), "collect nested source");
    auto remove = stageviz::deletePaths({ SdfPath("/Group") });
    executeCommand(remove, current);
    require(!stage->GetPrimAtPath(SdfPath("/Group")), "group deleted");
    require(!layer->GetPrimAtPath(SdfPath("/Flattened_Prototype_2")), "outer helper removed");
    require(!layer->GetPrimAtPath(SdfPath("/Flattened_Prototype_1")), "nested helper removed");
    undoCommand(remove, current);
    require(stage->GetPrimAtPath(SdfPath("/Group/One/Inner/Geom")).IsInstanceProxy(), "nested cleanup undo");
    const auto user = stage->DefinePrim(SdfPath("/User"), TfToken("Xform"));
    user.GetReferences().AddInternalReference(SdfPath("/Flattened_Prototype_2"));
    executeCommand(remove, current);
    require(bool(layer->GetPrimAtPath(SdfPath("/Flattened_Prototype_2")))
                && bool(layer->GetPrimAtPath(SdfPath("/Flattened_Prototype_1"))),
            "surviving outer user protects its nested dependency");
    auto last = stageviz::deletePaths({ SdfPath("/User") });
    executeCommand(last, current);
    require(!layer->GetPrimAtPath(SdfPath("/Flattened_Prototype_2"))
                && !layer->GetPrimAtPath(SdfPath("/Flattened_Prototype_1")),
            "last nested user removes both helpers");
}

void
commandGeneratedGeometryApi()
{
    Session session;
    require(session.newStage(), "new stage");
    session.stage()->DefinePrim(SdfPath("/World"), TfToken("Xform"));

    struct Case {
        const char* name;
        const char* type;
        std::function<stageviz::Command()> make;
    };

    const std::vector<Case> cases {
        { "WaveMesh", "Mesh", [&]() { return stageviz::newMeshPath(SdfPath("/World"), "WaveMesh"); } },
        { "Particles", "Points", [&]() { return stageviz::newPointsPath(SdfPath("/World"), "Particles"); } },
        { "BasisCurves", "BasisCurves",
          [&]() { return stageviz::newBasisCurvesPath(SdfPath("/World"), "BasisCurves"); } },
        { "NurbsCurves", "NurbsCurves",
          [&]() { return stageviz::newNurbsCurvesPath(SdfPath("/World"), "NurbsCurves"); } },
        { "NurbsPatch", "NurbsPatch", [&]() { return stageviz::newNurbsPatchPath(SdfPath("/World"), "NurbsPatch"); } },
        { "PointInstancer", "PointInstancer",
          [&]() { return stageviz::newPointInstancerPath(SdfPath("/World"), "PointInstancer"); } },
    };

    for (const Case& item : cases) {
        const SdfPath path = SdfPath("/World").AppendChild(TfToken(item.name));
        stageviz::Command command = item.make();
        executeCommand(command, session);

        const UsdPrim prim = session.stage()->GetPrimAtPath(path);
        require(bool(prim), "generated geometry command creates prim");
        require(prim.GetTypeName() == TfToken(item.type), "generated geometry command preserves schema type");
        require(session.selectionList()->paths() == QList<SdfPath>({ path }), "generated geometry selects prim");

        if (prim.GetTypeName() == TfToken("Mesh")) {
            VtVec3fArray points;
            require(prim.GetAttribute(TfToken("points")).Get(&points) && !points.empty(), "wavy mesh has points");
        }
        else if (prim.GetTypeName() == TfToken("Points")) {
            VtVec3fArray points;
            VtFloatArray widths;
            require(prim.GetAttribute(TfToken("points")).Get(&points) && !points.empty(), "points prim has points");
            require(prim.GetAttribute(TfToken("widths")).Get(&widths) && widths.size() == points.size(),
                    "points prim has widths");
        }
        else if (prim.GetTypeName() == TfToken("BasisCurves") || prim.GetTypeName() == TfToken("NurbsCurves")) {
            VtVec3fArray points;
            VtIntArray counts;
            require(prim.GetAttribute(TfToken("points")).Get(&points) && !points.empty(), "curves have points");
            require(prim.GetAttribute(TfToken("curveVertexCounts")).Get(&counts) && !counts.empty(),
                    "curves have vertex counts");
        }
        else if (prim.GetTypeName() == TfToken("NurbsPatch")) {
            VtVec3fArray points;
            require(prim.GetAttribute(TfToken("points")).Get(&points) && points.size() == 25,
                    "NURBS patch has control grid");
        }
        else if (prim.GetTypeName() == TfToken("PointInstancer")) {
            require(bool(session.stage()->GetPrimAtPath(
                        path.AppendChild(TfToken("Prototypes")).AppendChild(TfToken("Cube")))),
                    "point instancer has Cube prototype");
            VtIntArray indices;
            VtVec3fArray positions;
            require(prim.GetAttribute(TfToken("protoIndices")).Get(&indices) && !indices.empty(),
                    "point instancer has prototype indices");
            require(prim.GetAttribute(TfToken("positions")).Get(&positions) && positions.size() == indices.size(),
                    "point instancer has positions");
        }

        undoCommand(command, session);
        require(!session.stage()->GetPrimAtPath(path), "generated geometry undo removes prim");
        executeCommand(command, session);
        require(bool(session.stage()->GetPrimAtPath(path)), "generated geometry redo recreates prim");
        undoCommand(command, session);
    }
}

void
commandPropertyApi()
{
    Session session;
    require(session.newStage(), "new stage");
    const UsdPrim prim = session.stage()->DefinePrim(SdfPath("/World"));
    const UsdAttribute attr = prim.CreateAttribute(TfToken("value"), SdfValueTypeNames->Float);
    attr.Set(1.0f);
    const SdfPath attrPath = attr.GetPath();

    stageviz::Command set = stageviz::setAttributeValue(attrPath, VtValue(2.5f));
    executeCommand(set, session);
    float value = 0.0f;
    require(attr.Get(&value) && closeEnough(value, 2.5), "setAttributeValue command");
    undoCommand(set, session);
    require(attr.Get(&value) && closeEnough(value, 1.0), "setAttributeValue undo");

    const UsdAttribute second = prim.CreateAttribute(TfToken("second"), SdfValueTypeNames->Float);
    second.Set(3.0f);
    stageviz::Command setMany = stageviz::setAttributeValues({ attrPath, second.GetPath() }, VtValue(4.0f));
    executeCommand(setMany, session);
    float secondValue = 0.0f;
    require(attr.Get(&value) && second.Get(&secondValue) && closeEnough(value, 4.0) && closeEnough(secondValue, 4.0),
            "setAttributeValues command");
    undoCommand(setMany, session);
    require(attr.Get(&value) && second.Get(&secondValue) && closeEnough(value, 1.0) && closeEnough(secondValue, 3.0),
            "setAttributeValues undo");

    stageviz::Command reset = stageviz::clearAttributeValues({ attrPath });
    executeCommand(reset, session);
    require(!attr.HasAuthoredValueOpinion(), "clearAttributeValues removes authored default");
    undoCommand(reset, session);
    require(attr.Get(&value) && closeEnough(value, 1.0), "clearAttributeValues undo restores value");

    const auto componentEdit = [&](const QList<SdfPath>& paths, int component) {
        std::map<SdfPath, VtValue> values;
        for (const auto& path : paths) {
            const auto attribute = session.stage()->GetAttributeAtPath(path);
            VtValue fullValue;
            require(attribute.Get(&fullValue), "read complete attribute value");
            const auto defaults = stageviz::edit::attributeDefaultValue(session.stage(), attribute);
            values[path] = stageviz::edit::withValueComponent(fullValue, component,
                                                              stageviz::edit::valueComponent(defaults, component));
            require(!values[path].IsEmpty(), "prepare modified complete value in the editor");
        }
        return stageviz::setAttributeValues(values);
    };
    const auto firstColor = prim.CreateAttribute(TfToken("color"), SdfValueTypeNames->Color3f);
    const auto secondColor = prim.CreateAttribute(TfToken("otherColor"), SdfValueTypeNames->Color3f);
    firstColor.Set(GfVec3f(.2f, .4f, .6f));
    secondColor.Set(GfVec3f(.9f, .7f, .5f));
    const SdfPathVector connections { SdfPath("/Source.outputs:color") };
    firstColor.SetConnections(connections);
    auto resetChannels = componentEdit({ firstColor.GetPath(), secondColor.GetPath() }, 0);
    executeCommand(resetChannels, session);
    GfVec3f rgb, other;
    require(firstColor.Get(&rgb) && rgb == GfVec3f(0, .4f, .6f) && secondColor.Get(&other)
                && other == GfVec3f(0, .7f, .5f),
            "channel reset preserves each target's other components");
    SdfPathVector sources;
    require(firstColor.GetConnections(&sources) && sources == connections, "channel reset retains connections");
    undoCommand(resetChannels, session);
    require(firstColor.Get(&rgb) && rgb == GfVec3f(.2f, .4f, .6f), "channel reset undo restores RGB");
    executeCommand(resetChannels, session);
    require(firstColor.Get(&rgb) && rgb == GfVec3f(0, .4f, .6f), "channel reset redo restores only R");

    const auto light = session.stage()->DefinePrim(SdfPath("/Light"), TfToken("RectLight"));
    const auto lightColor = light.GetAttribute(TfToken("inputs:color"));
    lightColor.Set(GfVec3f(.2f, .4f, .6f));
    auto resetLight = componentEdit({ lightColor.GetPath() }, 2);
    executeCommand(resetLight, session);
    require(lightColor.Get(&rgb) && rgb == GfVec3f(.2f, .4f, 1), "channel reset uses USD schema defaults");
    undoCommand(resetLight, session);

    for (const auto& fixture :
         { std::make_pair("UsdPreviewSurface", .18f), std::make_pair("ND_standard_surface_surfaceshader", .8f) }) {
        const auto shader = session.stage()->DefinePrim(SdfPath("/Shader"), TfToken("Shader"));
        shader.CreateAttribute(TfToken("info:id"), SdfValueTypeNames->Token).Set(TfToken(fixture.first));
        const TfToken inputName(std::string(fixture.first) == "UsdPreviewSurface" ? "inputs:diffuseColor"
                                                                                  : "inputs:base_color");
        const auto color = shader.CreateAttribute(inputName, SdfValueTypeNames->Color3f);
        color.Set(GfVec3f(.2f, .4f, .6f));
        auto resetShader = componentEdit({ color.GetPath() }, 1);
        executeCommand(resetShader, session);
        require(color.Get(&rgb) && rgb == GfVec3f(.2f, fixture.second, .6f), "channel reset uses shader defaults");
        undoCommand(resetShader, session);
        require(color.Get(&rgb) && rgb == GfVec3f(.2f, .4f, .6f), "shader reset undo restores all previous values");
    }

    const auto rgba = prim.CreateAttribute(TfToken("rgba"), SdfValueTypeNames->Color4d);
    rgba.Set(GfVec4d(.2, .4, .6, .9));
    auto resetAlpha = componentEdit({ rgba.GetPath() }, 3);
    executeCommand(resetAlpha, session);
    GfVec4d four;
    require(rgba.Get(&four) && four == GfVec4d(.2, .4, .6, 0), "RGBA reset preserves RGB and double precision");
    undoCommand(resetAlpha, session);

    const auto vector = prim.CreateAttribute(TfToken("vector"), SdfValueTypeNames->Int3);
    vector.Set(GfVec3i(2, 4, 6));
    const auto numbers = prim.CreateAttribute(TfToken("numbers"), SdfValueTypeNames->FloatArray);
    numbers.Set(VtFloatArray { 1, 2, 3 });
    const auto words = prim.CreateAttribute(TfToken("words"), SdfValueTypeNames->StringArray);
    words.Set(VtStringArray { "first", "second", "third" });
    const auto points = prim.CreateAttribute(TfToken("points"), SdfValueTypeNames->Float3Array);
    const VtVec3fArray originalPoints { GfVec3f(1, 2, 3), GfVec3f(4, 5, 6) };
    points.Set(originalPoints);
    const auto editedPoint
        = stageviz::edit::withValueComponent(stageviz::edit::valueComponent(VtValue(originalPoints), 1), 2,
                                             VtValue(9.f));
    auto edits = stageviz::setAttributeValues(std::map<SdfPath, VtValue> {
        { vector.GetPath(), stageviz::edit::withValueComponent(VtValue(GfVec3i(2, 4, 6)), 1, VtValue(0)) },
        { numbers.GetPath(), stageviz::edit::withValueComponent(VtValue(VtFloatArray { 1, 2, 3 }), 1, VtValue(0.f)) },
        { words.GetPath(), stageviz::edit::withValueComponent(VtValue(VtStringArray { "first", "second", "third" }), 1,
                                                              VtValue(std::string())) },
        { points.GetPath(), stageviz::edit::withValueComponent(VtValue(originalPoints), 1, editedPoint) } });
    executeCommand(edits, session);
    GfVec3i integerVector;
    VtFloatArray list;
    VtStringArray strings;
    VtVec3fArray pointValues;
    require(vector.Get(&integerVector) && integerVector == GfVec3i(2, 0, 6),
            "full-value command supports integer vector edits");
    require(numbers.Get(&list) && list == VtFloatArray({ 1, 0, 3 }),
            "full-value command preserves other list elements");
    require(words.Get(&strings) && strings == VtStringArray({ "first", "", "third" }),
            "full-value command supports string lists");
    require(points.Get(&pointValues) && pointValues == VtVec3fArray({ GfVec3f(1, 2, 3), GfVec3f(4, 5, 9) }),
            "nested list/vector edits retain other elements");
    undoCommand(edits, session);
    require(points.Get(&pointValues) && pointValues == originalPoints,
            "one undo restores the generic full-value batch");
    require(stageviz::edit::withValueComponent(VtValue(originalPoints), 9, editedPoint).IsEmpty(),
            "invalid component edits do not create a replacement value");
}

void
commandVisibilityStageApi()
{
    Session session;
    require(session.newStage(), "new stage");
    require(session.stageUp() == Session::Z, "new stage defaults to Z up");
    UsdGeomCube::Define(session.stage(), SdfPath("/Cube"));

    stageviz::Command hide = stageviz::hidePaths({ SdfPath("/Cube") }, false);
    executeCommand(hide, session);
    require(!stageviz::stage::isVisible(session.stage(), SdfPath("/Cube")), "hidePaths command");
    undoCommand(hide, session);
    require(stageviz::stage::isVisible(session.stage(), SdfPath("/Cube")), "hidePaths undo");

    stageviz::Command show = stageviz::showPaths({ SdfPath("/Cube") }, false);
    executeCommand(show, session);
    require(stageviz::stage::isVisible(session.stage(), SdfPath("/Cube")), "showPaths command");

    stageviz::Command up = stageviz::stageUp(Session::Y);
    executeCommand(up, session);
    require(session.stageUp() == Session::Y, "stageUp command");
    undoCommand(up, session);
    require(session.stageUp() == Session::Z, "stageUp undo");

    stageviz::Command makeDefault = stageviz::defaultPrimPath(SdfPath("/Cube"));
    executeCommand(makeDefault, session);
    require(session.stage()->GetDefaultPrim().GetPath() == SdfPath("/Cube"), "defaultPrimPath command");
    undoCommand(makeDefault, session);
    require(session.stage()->GetDefaultPrim().GetPath() == SdfPath("/World"),
            "defaultPrimPath undo restores previous default prim");

    stageviz::Command clearDefault = stageviz::clearDefaultPrim();
    executeCommand(makeDefault, session);
    executeCommand(clearDefault, session);
    require(!session.stage()->GetDefaultPrim(), "clearDefaultPrim command");
    undoCommand(clearDefault, session);
    require(session.stage()->GetDefaultPrim().GetPath() == SdfPath("/Cube"), "clearDefaultPrim undo");
}

void
commandMaterialVariantApi()
{
    Session session;
    require(session.newStage(), "new stage");
    const UsdPrim target = session.stage()->DefinePrim(SdfPath("/Target"));
    const SdfPath materialPath = stageviz::MaterialUtils::createPreviewSurfaceMaterial(session.stage());

    stageviz::Command bind = stageviz::bindMaterial({ SdfPath("/Target") }, materialPath);
    executeCommand(bind, session);
    const UsdShadeMaterial bound = UsdShadeMaterialBindingAPI(target).ComputeBoundMaterial();
    require(bound && bound.GetPath() == materialPath, "bindMaterial command");
    undoCommand(bind, session);
    require(!UsdShadeMaterialBindingAPI(target).ComputeBoundMaterial(), "bindMaterial undo");

    UsdVariantSet variants = target.GetVariantSets().AddVariantSet("trim");
    require(variants.AddVariant("Base") && variants.AddVariant("Sport"), "author variant fixture");
    require(variants.SetVariantSelection("Base"), "select base variant fixture");
    stageviz::Command variant = stageviz::setVariantSelection({ SdfPath("/Target") }, "trim", "Sport");
    executeCommand(variant, session);
    require(target.GetVariantSet("trim").GetVariantSelection() == "Sport", "setVariantSelection command");
    undoCommand(variant, session);
    require(target.GetVariantSet("trim").GetVariantSelection() == "Base", "setVariantSelection undo");
}

void
commandCompositionBatchApi()
{
    QTemporaryDir directory;
    require(directory.isValid(), "batch fixture directory");
    for (int mode = 0; mode < 4; ++mode) {
        const QString first = makeAssetFixture(directory.filePath(QString("first%1.usda").arg(mode)), "/First");
        const QString last = makeAssetFixture(directory.filePath(QString("last%1.usda").arg(mode)), "/Last");
        const QStringList files { first, directory.filePath("missing.usda"), last };
        Session session;
        require(session.newStage(Session::LoadPolicy::None), "new composition batch fixture");
        const auto stage = session.stage();
        const auto layer = stage->GetRootLayer();
        const auto rules = stage->GetLoadRules();
        session.selectionList()->updatePaths({ SdfPath("/World") });
        std::string before;
        layer->ExportToString(&before);
        stageviz::Command batch = mode == 0   ? stageviz::mergeStage(files)
                                  : mode == 1 ? stageviz::mergeFlattenedStage(files)
                                  : mode == 2 ? stageviz::addReference(files)
                                              : stageviz::addPayload(files);
        executeCommand(batch, session);
        const SdfPath firstPath(mode < 2 ? "/First" : ("/first" + std::to_string(mode)));
        const SdfPath lastPath(mode < 2 ? "/Last" : ("/last" + std::to_string(mode)));
        require(bool(stage->GetPrimAtPath(firstPath.AppendChild(TfToken("Geometry"))))
                    && bool(stage->GetPrimAtPath(lastPath.AppendChild(TfToken("Geometry")))),
                "successful files survive a failed source between them");
        std::string after;
        layer->ExportToString(&after);
        const auto afterSelection = session.selectionList()->paths();
        const auto afterRules = stage->GetLoadRules();
        undoCommand(batch, session);
        std::string undone;
        layer->ExportToString(&undone);
        require(undone == before && stage->GetLoadRules() == rules,
                "one undo restores exact edit-layer contents and payload load rules");
        require(session.selectionList()->paths() == QList<SdfPath> { SdfPath("/World") },
                "batch undo restores selection");
        if (mode < 2) {
            require(QFile::remove(first) && QFile::remove(last), "remove source files before redo");
        }
        executeCommand(batch, session);
        std::string redone;
        layer->ExportToString(&redone);
        require(redone == after && stage->GetLoadRules() == afterRules, "redo restores the captured batch result");
        require(session.selectionList()->paths() == afterSelection, "redo restores batch selection");
    }
    Session session;
    require(session.newStage(), "prepared source fixture");
    auto incoming = UsdStage::CreateInMemory();
    incoming->DefinePrim(SdfPath("/Prepared"), TfToken("Xform"));
    stageviz::Command batch = stageviz::mergeStage(QList<stageviz::CompositionSource> { { {}, incoming } });
    incoming->DefinePrim(SdfPath("/Later"), TfToken("Xform"));
    executeCommand(batch, session);
    require(bool(session.stage()->GetPrimAtPath(SdfPath("/Prepared")))
                && !session.stage()->GetPrimAtPath(SdfPath("/Later")),
            "prepared sources are detached at command construction");
    undoCommand(batch, session);
    const auto alternate = SdfLayer::CreateAnonymous("alternate.usda");
    session.stage()->GetRootLayer()->SetSubLayerPaths({ alternate->GetIdentifier() });
    session.stage()->SetEditTarget(alternate);
    executeCommand(batch, session);
    require(!alternate->GetPrimAtPath(SdfPath("/Prepared")), "redo never writes into a different edit target");

    Session cancelled;
    require(cancelled.newStage(), "cancellation fixture");
    const QString first = makeAssetFixture(directory.filePath("cancel_first.usda"), "/First");
    const QString last = makeAssetFixture(directory.filePath("cancel_last.usda"), "/Last");
    const QStringList files { first, last };
    const auto connection = QObject::connect(
        &cancelled, &Session::progressNotifyChanged, &cancelled,
        [&](const Session::Notify&, size_t completed, size_t) {
            if (completed == 1)
                cancelled.cancelProgressBlock();
        },
        Qt::DirectConnection);
    auto partial = stageviz::mergeStage(files);
    executeCommand(partial, cancelled);
    QObject::disconnect(connection);
    require(bool(cancelled.stage()->GetPrimAtPath(SdfPath("/First")))
                && !cancelled.stage()->GetPrimAtPath(SdfPath("/Last")),
            "progress cancellation stops before the next file");
    undoCommand(partial, cancelled);
    require(!cancelled.stage()->GetPrimAtPath(SdfPath("/First")),
            "one undo removes the completed part of a cancelled batch");
    executeCommand(partial, cancelled);
    require(bool(cancelled.stage()->GetPrimAtPath(SdfPath("/First")))
                && !cancelled.stage()->GetPrimAtPath(SdfPath("/Last")),
            "redo restores the cancelled batch result without resuming pending files");

    Session mapped;
    require(mapped.newStage(), "mapped target batch fixture");
    auto variants = mapped.stage()->GetPrimAtPath(SdfPath("/World")).GetVariantSets().AddVariantSet("look");
    variants.AddVariant("a");
    variants.SetVariantSelection("a");
    {
        UsdEditContext context(variants.GetVariantEditContext());
        std::string before;
        mapped.stage()->GetRootLayer()->ExportToString(&before);
        auto references = stageviz::addReference(files, SdfPath("/World"));
        executeCommand(references, mapped);
        require(mapped.stage()->GetPrimAtPath(SdfPath("/World")).HasAuthoredReferences(),
                "batch arcs respect variant-mapped edit targets");
        undoCommand(references, mapped);
        std::string after;
        mapped.stage()->GetRootLayer()->ExportToString(&after);
        require(after == before, "variant batch undo restores the exact local opinions");
    }
    mapped.stage()->GetRootLayer()->SetPermissionToEdit(false);
    auto locked = stageviz::mergeStage(files);
    executeCommand(locked, mapped);
    require(!mapped.stage()->GetPrimAtPath(SdfPath("/First")), "locked edit layers reject batch authoring");
    mapped.stage()->GetRootLayer()->SetPermissionToEdit(true);
}

void
commandCompositionApi()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary directory");
    const QString assetPath = makeAssetFixture(dir.filePath("asset.usda"));

    Session session;
    require(session.newStage(), "new stage");
    session.stage()->DefinePrim(SdfPath("/World"));

    stageviz::Command reference = stageviz::newReferencePath(SdfPath("/World"), "Reference", assetPath);
    executeCommand(reference, session);
    require(bool(session.stage()->GetPrimAtPath(SdfPath("/World/Reference/Geometry"))),
            "newReferencePath composes asset");
    require(session.stage()->GetPrimAtPath(SdfPath("/World/Reference")).HasAuthoredReferences(),
            "newReferencePath authors reference arc");
    undoCommand(reference, session);
    require(!session.stage()->GetPrimAtPath(SdfPath("/World/Reference")), "newReferencePath undo");

    stageviz::Command payload = stageviz::newPayloadPath(SdfPath("/World"), "Payload", assetPath);
    executeCommand(payload, session);
    require(session.stage()->GetPrimAtPath(SdfPath("/World/Payload")).HasPayload(),
            "newPayloadPath authors payload arc");
    require(bool(session.stage()->GetPrimAtPath(SdfPath("/World/Payload/Geometry"))), "newPayloadPath composes asset");
    undoCommand(payload, session);
    require(!session.stage()->GetPrimAtPath(SdfPath("/World/Payload")), "newPayloadPath undo");
}

void
pivotOperationApi()
{
    Session session;
    require(session.newStage(), "new pivot-frame fixture");
    const auto stage = session.stage();
    const auto parent = UsdGeomXform::Define(stage, SdfPath("/PivotWorld"));
    parent.AddRotateXYZOp().Set(GfVec3f(12, 23, 8));
    parent.AddScaleOp().Set(GfVec3f(1.2, 0.9, 1.1));
    const auto source = UsdGeomXform::Define(stage, SdfPath("/PivotWorld/Source"));
    const auto mesh = UsdGeomMesh::Define(stage, SdfPath("/PivotWorld/Source/Mesh"));
    mesh.AddTranslateOp().Set(GfVec3d(2, 3, 4));
    UsdGeomSubset::CreateGeomSubset(mesh, TfToken("A"), UsdGeomTokens->face, VtIntArray { 0 });
    UsdGeomSubset::CreateGeomSubset(mesh, TfToken("B"), UsdGeomTokens->face, VtIntArray { 1 });
    for (const auto& name : { "Selected", "Unselected" }) {
        const auto instance = UsdGeomXform::Define(stage, SdfPath(std::string("/PivotWorld/") + name));
        instance.GetPrim().GetReferences().AddInternalReference(source.GetPath());
        instance.GetPrim().SetInstanceable(true);
        instance.AddTranslateOp().Set(GfVec3d(7, 4, 2));
    }
    const QList<SdfPath> selected { mesh.GetPath().AppendChild(TfToken("A")), SdfPath("/PivotWorld/Selected/Mesh/A"),
                                    SdfPath("/PivotWorld/Selected/Mesh/B") };
    session.selectionList()->updatePaths(selected);
    const auto layer = stage->GetEditTarget().GetLayer();
    std::string original;
    layer->ExportToString(&original);
    const QList<GfMatrix4d> deltas { GfMatrix4d(1).SetTranslate(GfVec3d(1, -2, 3)),
                                     GfMatrix4d(1).SetRotate(GfRotation(GfVec3d::ZAxis(), 27)),
                                     GfMatrix4d(1).SetScale(GfVec3d(1.1, 0.8, 1.2)) };
    for (const auto& delta : deltas) {
        stageviz::PivotOperation operation;
        QString error;
        require(stageviz::beginPivotOperation(stage, selected, operation, error), "capture full pivot operation");
        require(operation.targetCount == 2, "subset/proxy/source pivot targets deduplicate");
        QStringList errors;
        require(stageviz::applyPivotOperation(stage, operation, delta, &errors), "apply full pivot delta");
        require(stageviz::applyPivotOperation(stage, operation, delta, &errors), "preview remains drag-start-relative");
        for (qsizetype i = 0; i < operation.paths.size(); ++i) {
            GfMatrix4d world(1.0), frame(1.0);
            require(stageviz::stage::worldTransform(stage, operation.paths.at(i), world, error), "read fixed object");
            require(stageviz::stage::worldPivotFrame(stage, operation.paths.at(i), frame, error),
                    "read full pivot frame");
            require(GfIsClose(world, operation.edit.before.at(i), 1e-6), "pivot edit leaves every object fixed");
            require(GfIsClose(frame,
                              i < operation.targetCount ? operation.beforeFrames.at(i) * delta
                                                        : operation.beforeFrames.at(i),
                              1e-6),
                    "selected pivot frames receive one delta; unselected inherited frames stay fixed");
        }
        std::string preview;
        layer->ExportToString(&preview);
        auto command = stageviz::setPivotTransforms(operation);
        undoCommand(command, session);
        std::string restored;
        layer->ExportToString(&restored);
        require(restored == original, "pivot undo restores exact authored properties");
        executeCommand(command, session);
        layer->ExportToString(&restored);
        require(restored == preview, "pivot redo restores exact preview");
        undoCommand(command, session);
        require(session.selectionList()->paths() == selected, "pivot commands preserve exact selected paths");
    }
    stageviz::PivotOperation rejected;
    QString error;
    require(stageviz::beginPivotOperation(stage, selected, rejected, error), "capture rejected pivot operation");
    require(!stageviz::applyPivotOperation(stage, rejected, GfMatrix4d(1).SetScale(GfVec3d(0, 1, 1))),
            "singular pivot deltas are rejected before authoring");
    std::string unchanged;
    layer->ExportToString(&unchanged);
    require(unchanged == original, "rejected pivot operation leaves layer unchanged");
}

void
transformOperationApi()
{
    for (int mode = 0; mode < 3; ++mode) {
        Session current;
        require(current.newStage(), "new shared transform operation stage");
        const auto stage = current.stage();
        auto world = UsdGeomXform::Define(stage, SdfPath("/World"));
        world.AddRotateXYZOp().Set(GfVec3f(13, 27, -8));
        world.AddScaleOp().Set(GfVec3f(1.3, 0.8, 1.1));
        auto source = UsdGeomXform::Define(stage, SdfPath("/World/Source"));
        source.AddTransformOp().Set(GfMatrix4d(1).SetRotate(GfRotation(GfVec3d(1, 2, 0), 31)));
        auto assembly = UsdGeomXform::Define(stage, SdfPath("/World/Source/Assembly"));
        assembly.AddTranslateOp().Set(GfVec3d(3, -2, 7));
        const SdfPath meshPath("/World/Source/Assembly/Mesh");
        auto mesh = UsdGeomMesh::Define(stage, meshPath);
        mesh.AddTranslateOp().Set(GfVec3d(4, 1, -2));
        UsdGeomSubset::CreateGeomSubset(mesh, TfToken("Front"), UsdGeomTokens->face, VtIntArray { 0 });
        UsdGeomSubset::CreateGeomSubset(mesh, TfToken("Back"), UsdGeomTokens->face, VtIntArray { 1 });
        for (const auto& name : { "One", "Two" }) {
            auto instance = UsdGeomXform::Define(stage, SdfPath(std::string("/World/") + name));
            instance.GetPrim().GetReferences().AddInternalReference(source.GetPath());
            instance.GetPrim().SetInstanceable(true);
        }
        UsdGeomXform(stage->GetPrimAtPath(SdfPath("/World/One")))
            .MakeMatrixXform()
            .Set(GfMatrix4d(1).SetTranslate(GfVec3d(12, 3, -5)));
        const QList<SdfPath> selected { SdfPath("/World/Source/Assembly/Mesh/Front"),
                                        SdfPath("/World/Source/Assembly/Mesh/Back"),
                                        SdfPath("/World/One/Assembly/Mesh/Front"),
                                        SdfPath("/World/One/Assembly/Mesh/Back") };
        current.selectionList()->updatePaths(selected);
        const QList<SdfPath> observed { meshPath, SdfPath("/World/One/Assembly/Mesh"),
                                        SdfPath("/World/Two/Assembly/Mesh") };
        QList<GfMatrix4d> before;
        QString error;
        for (const auto& path : observed) {
            GfMatrix4d matrix(1);
            require(stageviz::stage::worldTransform(stage, path, matrix, error), "read original object transform");
            before.append(matrix);
        }
        GfMatrix4d delta(1);
        if (mode == 0)
            delta.SetTranslate(GfVec3d(3, -4, 8));
        else if (mode == 1)
            delta.SetRotate(GfRotation(GfVec3d(1, 3, 2), 37));
        else
            delta.SetScale(GfVec3d(1.2, 0.7, 1.4));
        std::string original;
        const auto layer = stage->GetEditTarget().GetLayer();
        layer->ExportToString(&original);
        const auto verify = [&]() {
            for (qsizetype i = 0; i < observed.size(); ++i) {
                GfMatrix4d matrix(1);
                require(stageviz::stage::worldTransform(stage, observed.at(i), matrix, error),
                        "read transformed object");
                require(GfIsClose(matrix, i == 2 ? before.at(i) : before.at(i) * delta, 1e-6),
                        "shared source and selected proxy receive one world delta; unselected instance stays fixed");
            }
            require(current.selectionList()->paths() == selected, "transform keeps exact subset selection");
            for (const auto& path : selected)
                require(!stage->GetPrimAtPath(path).GetAttribute(TfToken("xformOp:transform")),
                        "transform never authors subset or shared prototype contents");
        };
        const auto verifyOriginal = [&]() {
            std::string restored;
            layer->ExportToString(&restored);
            require(restored == original, "transform restores exact original layer opinions");
        };
        stageviz::XformEdit input;
        for (const auto& path : selected) {
            GfMatrix4d matrix(1);
            require(stageviz::stage::worldTransform(stage, path.GetParentPath(), matrix, error),
                    "read selected subset owner");
            input.before.append(matrix);
            input.after.append(matrix * delta);
        }
        // This is exactly the state provided by Python's set_transforms API:
        // raw selection plus before/after matrices, without resolved snapshots.
        auto command = stageviz::setTransforms(selected, input);
        executeCommand(command, current);
        verify();
        undoCommand(command, current);
        verifyOriginal();
        executeCommand(command, current);
        verify();
        undoCommand(command, current);
        verifyOriginal();

        stageviz::TransformOperation operation;
        require(stageviz::beginTransformOperation(stage, selected, operation, error), "resolve interactive operation");
        require(operation.targetCount == 2 && operation.paths.size() == 3,
                "operation deduplicates subsets and captures one preservation root");
        verifyOriginal();  // Resolution itself must not author anything.
        QStringList errors;
        const auto prepared = stageviz::prepareTransforms(stage, operation.paths, operation.edit.before, &errors);
        require(errors.isEmpty(), "prepare resolved preview authoring");
        require(stageviz::applyTransformOperation(stage, operation, prepared, delta, &errors),
                "preview shared world delta");
        require(stageviz::applyTransformOperation(stage, operation, prepared, delta, &errors),
                "repeated previews use original state instead of accumulating deltas");
        verify();
        auto applied = stageviz::setTransforms(operation);
        undoCommand(applied, current);  // Applied registration skips initial execute.
        verifyOriginal();
        executeCommand(applied, current);
        verify();
        undoCommand(applied, current);
        verifyOriginal();

        stageviz::XformEdit conflict;
        conflict.before = { before.first(), before.first() };
        conflict.after = { before.first() * delta, before.first() };
        auto rejected = stageviz::setTransforms({ selected.at(0), selected.at(1) }, conflict);
        executeCommand(rejected, current);
        verifyOriginal();
        undoCommand(rejected, current);
        verifyOriginal();
        auto invalid = stageviz::setTransforms({ selected.first(), SdfPath("/Missing") }, conflict);
        executeCommand(invalid, current);
        verifyOriginal();
    }
}

void
commandMoveApi()
{
    Session session;
    require(session.newStage(), "new stage");
    UsdGeomXform::Define(session.stage(), SdfPath("/A"));
    UsdGeomXform::Define(session.stage(), SdfPath("/B"));
    UsdGeomXform part = UsdGeomXform::Define(session.stage(), SdfPath("/A/Part"));
    part.AddTranslateOp().Set(GfVec3d(3.0, 4.0, 5.0));

    QString error;
    GfMatrix4d before;
    require(stageviz::stage::worldTransform(session.stage(), SdfPath("/A/Part"), before, error),
            "move fixture world transform");

    stageviz::Command move = stageviz::movePath({ SdfPath("/A/Part") }, SdfPath("/B"), -1, true);
    executeCommand(move, session);
    require(bool(session.stage()->GetPrimAtPath(SdfPath("/B/Part")))
                && !session.stage()->GetPrimAtPath(SdfPath("/A/Part")),
            "movePath reparents prim");
    GfMatrix4d after;
    require(stageviz::stage::worldTransform(session.stage(), SdfPath("/B/Part"), after, error),
            "moved prim world transform readable");
    require(GfIsClose(before, after, 1e-6), "movePath preserves world transform");

    undoCommand(move, session);
    require(bool(session.stage()->GetPrimAtPath(SdfPath("/A/Part")))
                && !session.stage()->GetPrimAtPath(SdfPath("/B/Part")),
            "movePath undo restores namespace");
    GfMatrix4d restored;
    require(stageviz::stage::worldTransform(session.stage(), SdfPath("/A/Part"), restored, error),
            "restored prim world transform readable");
    require(GfIsClose(before, restored, 1e-6), "movePath undo restores world transform");

    // A sweep can contain both an internal-reference source and its proxies.
    // Editing source contents would change every prototype occurrence in a
    // different coordinate frame. Author roots and preserve unselected roots.
    for (int mode = 0; mode < 3; ++mode) {
        Session sharedSession;
        require(sharedSession.newStage(), "new shared-source transform stage");
        const auto sharedStage = sharedSession.stage();
        const SdfPath sourcePath("/World/Source");
        UsdGeomXform source = UsdGeomXform::Define(sharedStage, sourcePath);
        source.AddRotateXYZOp().Set(GfVec3f(12, 32, 7));
        UsdGeomXform nested = UsdGeomXform::Define(sharedStage, sourcePath.AppendChild(TfToken("Assembly")));
        nested.AddTranslateOp().Set(GfVec3d(4, 2, -3));
        const SdfPath bodyPath("/World/Source/Assembly/Body");
        UsdGeomCube body = UsdGeomCube::Define(sharedStage, bodyPath);
        body.AddTranslateOp().Set(GfVec3d(1, 2, 3));
        const SdfPath firstPath("/World/First");
        const SdfPath secondPath("/World/Second");
        for (const SdfPath& path : { firstPath, secondPath }) {
            UsdGeomXform instance = UsdGeomXform::Define(sharedStage, path);
            require(instance.GetPrim().GetReferences().AddInternalReference(sourcePath), "reference shared source");
            instance.GetPrim().SetInstanceable(true);
        }
        // First has a distinct root placement; Second inherits Source's root.
        UsdGeomXform first(sharedStage->GetPrimAtPath(firstPath));
        first.MakeMatrixXform().Set(GfMatrix4d(1).SetTranslate(GfVec3d(10, -2, 8)));
        const SdfPath firstBody("/World/First/Assembly/Body");
        const SdfPath secondBody("/World/Second/Assembly/Body");
        QList<SdfPath> targets = stageviz::stage::transformEditTargetPaths(sharedStage, { bodyPath, firstBody });
        require(targets == QList<SdfPath>({ sourcePath, firstPath }), "shared source and proxy resolve to roots");
        const auto preserved = stageviz::stage::transformPreservationPaths(sharedStage, targets);
        require(preserved == QList<SdfPath>({ secondPath }), "unselected inheriting instance needs preservation");
        targets.append(preserved);
        const QList<SdfPath> observed { bodyPath, firstBody, secondBody };
        QList<GfMatrix4d> before;
        QString error;
        for (const SdfPath& path : observed) {
            GfMatrix4d matrix(1);
            require(stageviz::stage::worldTransform(sharedStage, path, matrix, error), "capture shared geometry world");
            before.append(matrix);
        }
        GfMatrix4d delta(1);
        if (mode == 0)
            delta.SetTranslate(GfVec3d(2, -4, 11));
        else if (mode == 1)
            delta.SetRotate(GfRotation(GfVec3d(1, 2, 3), 27));
        else
            delta.SetScale(GfVec3d(1.3, 0.7, 1.1));
        stageviz::XformEdit edit;
        edit.delta = delta;
        edit.hasDelta = true;
        const auto layer = sharedStage->GetEditTarget().GetLayer();
        std::string original;
        layer->ExportToString(&original);
        QStringList rejected;
        const auto invalid = stageviz::prepareTransforms(sharedStage, { firstBody }, { GfMatrix4d(1) }, &rejected);
        require(!rejected.isEmpty() && invalid.size() == 1 && !invalid.first().fast,
                "prepared transforms reject proxy children before authoring");
        require(!stageviz::stage::setWorldTransform(sharedStage, firstBody, GfMatrix4d(1), error),
                "world transform helper rejects proxy authoring");
        require(!stageviz::stage::isTransformEditable(
                    sharedStage, sharedStage->GetPrimAtPath(firstPath).GetPrototype().GetPath().AppendPath(
                                     SdfPath("Assembly/Body"))),
                "prototype contents cannot be transform authoring targets");
        for (const SdfPath& path : targets) {
            GfMatrix4d matrix(1);
            require(stageviz::stage::worldTransform(sharedStage, path, matrix, error), "capture root world");
            edit.before.append(matrix);
            edit.after.append(preserved.contains(path) ? matrix : matrix * delta);
            edit.beforeState.append(captureXformState(layer, path));
        }
        auto command = stageviz::setTransforms(targets, edit);
        auto verify = [&]() {
            for (qsizetype i = 0; i < observed.size(); ++i) {
                GfMatrix4d matrix(1);
                require(stageviz::stage::worldTransform(sharedStage, observed.at(i), matrix, error),
                        "read moved geometry");
                require(GfIsClose(matrix, i == 2 ? before.at(i) : before.at(i) * delta, 1e-6),
                        "shared source and selected proxy move once; unselected proxy stays fixed");
            }
            require(!layer->GetPropertyAtPath(firstBody.AppendProperty(TfToken("xformOp:transform"))),
                    "no transform authored on proxy child");
            require(!sharedStage->GetPrimAtPath(bodyPath).GetAttribute(TfToken("xformOp:transform")),
                    "shared source child transform stack stays untouched");
        };
        executeCommand(command, sharedSession);
        verify();
        undoCommand(command, sharedSession);
        std::string undone;
        layer->ExportToString(&undone);
        require(undone == original, "shared-source undo restores exact layer including preservation opinions");
        executeCommand(command, sharedSession);
        verify();
    }

    // setTransforms executed normally as a command must restore both
    // the original world transforms and the exact authored xform state on undo.
    // One prim starts with a translate op while the other has no xform ops, so
    // undo also proves that temporary matrix-op authoring is removed correctly.
    {
        Session transformSession;
        require(transformSession.newStage(), "new stage for setTransforms execute/undo");
        const UsdStageRefPtr stage = transformSession.stage();
        const SdfLayerHandle editLayer = stage->GetEditTarget().GetLayer();

        const SdfPath firstPath("/TransformFirst");
        const SdfPath secondPath("/TransformSecond");

        UsdGeomXform first = UsdGeomXform::Define(stage, firstPath);
        UsdGeomXform second = UsdGeomXform::Define(stage, secondPath);
        require(bool(first) && bool(second), "define setTransforms execute/undo fixture");

        first.AddTranslateOp().Set(GfVec3d(1.0, 2.0, 3.0));

        const QList<SdfPath> paths { firstPath, secondPath };
        stageviz::XformEdit edit;
        QString error;

        for (const SdfPath& path : paths) {
            GfMatrix4d matrix(1.0);
            require(stageviz::stage::worldTransform(stage, path, matrix, error),
                    "capture setTransforms execute before matrix");
            edit.before.append(matrix);
            edit.beforeState.append(captureXformState(editLayer, path));
        }

        GfMatrix4d firstAfter(1.0);
        firstAfter.SetTranslate(GfVec3d(10.0, 20.0, 30.0));
        GfMatrix4d secondAfter(1.0);
        secondAfter.SetTranslate(GfVec3d(-4.0, 5.0, 6.0));
        edit.after = { firstAfter, secondAfter };

        std::string beforeLayer;
        require(editLayer->ExportToString(&beforeLayer), "capture setTransforms execute before layer");

        stageviz::Command setTransformCommand = stageviz::setTransforms(paths, edit);
        executeCommand(setTransformCommand, transformSession);

        for (qsizetype i = 0; i < paths.size(); ++i) {
            GfMatrix4d matrix(1.0);
            require(stageviz::stage::worldTransform(stage, paths.at(i), matrix, error),
                    "read setTransforms executed matrix");
            require(GfIsClose(matrix, edit.after.at(i), 1e-6), "setTransforms execute reaches requested world matrix");
        }

        undoCommand(setTransformCommand, transformSession);

        std::string undoneLayer;
        require(editLayer->ExportToString(&undoneLayer), "capture setTransforms execute undo layer");
        require(undoneLayer == beforeLayer, "setTransforms undo restores exact authored xform state");

        for (qsizetype i = 0; i < paths.size(); ++i) {
            GfMatrix4d matrix(1.0);
            require(stageviz::stage::worldTransform(stage, paths.at(i), matrix, error),
                    "read setTransforms undone matrix");
            require(GfIsClose(matrix, edit.before.at(i), 1e-6), "setTransforms undo restores original world matrix");
        }

        require(!editLayer->GetPropertyAtPath(secondPath.AppendProperty(TfToken("xformOp:transform"))),
                "setTransforms undo removes temporary matrix op");
        require(!editLayer->GetPropertyAtPath(secondPath.AppendProperty(TfToken("xformOpOrder"))),
                "setTransforms undo removes temporary xformOpOrder");

        executeCommand(setTransformCommand, transformSession);

        for (qsizetype i = 0; i < paths.size(); ++i) {
            GfMatrix4d matrix(1.0);
            require(stageviz::stage::worldTransform(stage, paths.at(i), matrix, error),
                    "read setTransforms redone matrix");
            require(GfIsClose(matrix, edit.after.at(i), 1e-6), "setTransforms redo restores requested world matrix");
        }

        undoCommand(setTransformCommand, transformSession);

        std::string secondUndoLayer;
        require(editLayer->ExportToString(&secondUndoLayer), "capture setTransforms second undo layer");
        require(secondUndoLayer == beforeLayer, "setTransforms redo/undo remains exactly reversible");
    }

    // Preparing a drag must preserve the active pivot pair and object matrix.
    // Flattening the pair can reactivate a different orphaned pivot attribute,
    // making the gizmo jump when a centered object starts moving.
    {
        Session pivotSession;
        require(pivotSession.newStage(), "new stage for same-layer pivot transform");
        const UsdStageRefPtr stage = pivotSession.stage();
        const SdfPath path("/Pivoted");
        UsdGeomXform xform = UsdGeomXform::Define(stage, path);
        require(bool(xform), "define same-layer pivot fixture");

        const GfVec3d localPivot(1729.29284668, -882.01162720, 748.30184936);
        const UsdGeomXformOp pivotOp = xform.AddTranslateOp(UsdGeomXformOp::PrecisionDouble, TfToken("pivot"), false);
        const UsdGeomXformOp matrixOp = xform.AddTransformOp(UsdGeomXformOp::PrecisionDouble);
        const UsdGeomXformOp inversePivotOp = xform.AddTranslateOp(UsdGeomXformOp::PrecisionDouble, TfToken("pivot"),
                                                                   true);
        require(bool(pivotOp) && bool(matrixOp) && bool(inversePivotOp), "author same-layer pivot transform ops");
        require(pivotOp.Set(localPivot), "author same-layer pivot value");
        require(matrixOp.Set(GfMatrix4d(1.0)), "author same-layer base matrix");

        QString error;
        GfVec3d pivotBefore;
        require(stageviz::stage::worldPivot(stage, path, pivotBefore, error),
                "read same-layer pivot before prepared transform");
        require(GfIsClose(pivotBefore, localPivot, 1e-6), "same-layer pivot starts at authored location");

        GfMatrix4d before(1.0);
        require(stageviz::stage::worldTransform(stage, path, before, error),
                "read same-layer pivot base world transform");

        stageviz::XformEdit edit;
        edit.before = { before };
        edit.beforeState = { captureXformState(stage->GetEditTarget().GetLayer(), path) };

        GfMatrix4d toOrigin(1.0);
        GfMatrix4d rotation(1.0);
        GfMatrix4d fromOrigin(1.0);
        toOrigin.SetTranslate(-pivotBefore);
        rotation.SetRotate(GfRotation(GfVec3d::ZAxis(), 37.0));
        fromOrigin.SetTranslate(pivotBefore);
        edit.delta = toOrigin * rotation * fromOrigin;
        edit.hasDelta = true;
        edit.after = { before * edit.delta };

        QStringList errors;
        const QList<stageviz::PreparedTransform> prepared = stageviz::prepareTransforms(stage, { path }, edit.before,
                                                                                        &errors);
        require(errors.isEmpty() && prepared.size() == 1 && prepared.first().fast,
                "prepare same-layer pivot matrix fast path");

        VtTokenArray preparedOrder;
        require(xform.GetXformOpOrderAttr().Get(&preparedOrder)
                    && preparedOrder
                           == VtTokenArray { TfToken("xformOp:translate:pivot"), TfToken("xformOp:transform"),
                                             TfToken("!invert!xformOp:translate:pivot") },
                "prepared same-layer pivot retains its active pair");
        GfMatrix4d preparedWorld(1.0);
        require(stageviz::stage::worldTransform(stage, path, preparedWorld, error)
                    && GfIsClose(preparedWorld, before, 1e-6),
                "drag preparation leaves the object unchanged");
        require(bool(stage->GetPrimAtPath(path).GetAttribute(TfToken("xformOp:translate:pivot"))),
                "prepared same-layer pivot keeps authored pivot attribute");

        require(stageviz::applyPreparedTransforms(stage, prepared, edit.after, edit.delta, true, &errors),
                "apply same-layer pivot rotation preview");
        require(errors.isEmpty(), "same-layer pivot preview has no errors");

        GfVec3d pivotAfterPreview;
        require(stageviz::stage::worldPivot(stage, path, pivotAfterPreview, error),
                "read same-layer pivot after prepared rotation");
        require(GfIsClose(pivotAfterPreview, pivotBefore, 1e-6),
                "same-layer pivot remains stable after prepared rotation");

        GfMatrix4d previewWorld(1.0);
        require(stageviz::stage::worldTransform(stage, path, previewWorld, error),
                "read same-layer pivot preview world transform");
        require(GfIsClose(previewWorld, edit.after.first(), 1e-6),
                "same-layer pivot preview reaches requested world transform");

        stageviz::Command pivotCommand = stageviz::setTransforms({ path }, edit);
        undoCommand(pivotCommand, pivotSession);

        GfVec3d pivotAfterUndo;
        require(stageviz::stage::worldPivot(stage, path, pivotAfterUndo, error), "read same-layer pivot after undo");
        require(GfIsClose(pivotAfterUndo, pivotBefore, 1e-6), "same-layer pivot restored after undo");

        executeCommand(pivotCommand, pivotSession);

        GfVec3d pivotAfterRedo;
        require(stageviz::stage::worldPivot(stage, path, pivotAfterRedo, error), "read same-layer pivot after redo");
        require(GfIsClose(pivotAfterRedo, pivotBefore, 1e-6), "same-layer pivot remains stable after redo");
    }

    // The interactive prepared path and the command redo path must author the
    // same final USD state, including selected parent/child transforms.
    {
        Session xformSession;
        require(xformSession.newStage(), "new stage for XformEdit");
        const UsdStageRefPtr stage = xformSession.stage();
        const SdfPath parentPath("/Parent");
        const SdfPath childPath("/Parent/Child");
        UsdGeomXform parent = UsdGeomXform::Define(stage, parentPath);
        UsdGeomXform child = UsdGeomXform::Define(stage, childPath);
        require(bool(parent) && bool(child), "define XformEdit fixture");

        parent.AddTransformOp().Set(GfMatrix4d(1.0));
        GfMatrix4d childLocal(1.0);
        childLocal.SetTranslate(GfVec3d(1.0, 2.0, 3.0));
        child.AddTransformOp().Set(childLocal);

        const QList<SdfPath> paths { parentPath, childPath };
        stageviz::XformEdit edit;
        QString error;
        for (const SdfPath& path : paths) {
            GfMatrix4d matrix(1.0);
            require(stageviz::stage::worldTransform(stage, path, matrix, error), "capture XformEdit before matrix");
            edit.before.append(matrix);
            edit.beforeState.append(captureXformState(stage->GetEditTarget().GetLayer(), path));
        }

        edit.delta.SetTranslate(GfVec3d(4.0, 5.0, 6.0));
        edit.hasDelta = true;
        edit.after = edit.before;
        for (qsizetype i = 0; i < edit.after.size(); ++i)
            edit.after[i] = edit.before.at(i) * edit.delta;

        std::string beforeLayer;
        require(stage->GetEditTarget().GetLayer()->ExportToString(&beforeLayer), "capture XformEdit before layer");

        QStringList prepareErrors;
        const QList<stageviz::PreparedTransform> prepared = stageviz::prepareTransforms(stage, paths, edit.before,
                                                                                        &prepareErrors);
        require(prepareErrors.isEmpty() && prepared.size() == paths.size(), "prepare shared XformEdit path");
        require(prepared.at(0).fast && prepared.at(1).fast, "prepared matrix xformOps use fast path");
        require(prepared.at(1).parentFollowsSelection, "prepared child tracks selected parent");

        QStringList applyErrors;
        QList<SdfPath> changed;
        require(stageviz::applyPreparedTransforms(stage, prepared, edit.after, edit.delta, edit.hasDelta, &applyErrors,
                                                  &changed),
                "apply shared XformEdit preview");
        require(applyErrors.isEmpty() && changed.size() == paths.size(), "shared XformEdit reports changed paths");

        std::string previewLayer;
        require(stage->GetEditTarget().GetLayer()->ExportToString(&previewLayer), "capture XformEdit preview layer");

        stageviz::Command xformCommand = stageviz::setTransforms(paths, edit);

        // The live gizmo has already authored previewLayer. An Applied history
        // entry must therefore undo from this state without re-executing first.
        undoCommand(xformCommand, xformSession);
        std::string undoneLayer;
        require(stage->GetEditTarget().GetLayer()->ExportToString(&undoneLayer), "capture XformEdit undo layer");
        require(undoneLayer == beforeLayer, "XformEdit undo restores exact authored state");

        executeCommand(xformCommand, xformSession);
        std::string redoneLayer;
        require(stage->GetEditTarget().GetLayer()->ExportToString(&redoneLayer), "capture XformEdit redo layer");
        require(redoneLayer == previewLayer, "XformEdit redo matches live preview authoring exactly");

        for (qsizetype i = 0; i < paths.size(); ++i) {
            GfMatrix4d matrix(1.0);
            require(stageviz::stage::worldTransform(stage, paths.at(i), matrix, error), "read XformEdit redone matrix");
            require(GfIsClose(matrix, edit.after.at(i), 1e-6), "XformEdit redo restores final world matrix");
        }
    }

    // Commands created without an interactive delta, such as the Python API,
    // must still handle selected parent/child paths correctly by falling back
    // to the canonical world-transform path where required.
    {
        Session commandSession;
        require(commandSession.newStage(), "new stage for XformEdit canonical fallback");
        const UsdStageRefPtr stage = commandSession.stage();
        const SdfPath parentPath("/FallbackParent");
        const SdfPath childPath("/FallbackParent/Child");
        UsdGeomXform::Define(stage, parentPath).AddTransformOp().Set(GfMatrix4d(1.0));
        GfMatrix4d childLocal(1.0);
        childLocal.SetTranslate(GfVec3d(1.0, 0.0, 0.0));
        UsdGeomXform::Define(stage, childPath).AddTransformOp().Set(childLocal);

        const QList<SdfPath> paths { parentPath, childPath };
        stageviz::XformEdit edit;
        QString error;
        for (const SdfPath& path : paths) {
            GfMatrix4d matrix(1.0);
            require(stageviz::stage::worldTransform(stage, path, matrix, error), "capture fallback before matrix");
            edit.before.append(matrix);
        }
        edit.after = edit.before;
        edit.after[0].SetTranslateOnly(GfVec3d(3.0, 0.0, 0.0));
        edit.after[1].SetTranslateOnly(GfVec3d(8.0, 0.0, 0.0));
        require(!edit.hasDelta, "canonical fallback fixture has no interaction delta");

        stageviz::Command fallbackCommand = stageviz::setTransforms(paths, edit);
        executeCommand(fallbackCommand, commandSession);
        for (qsizetype i = 0; i < paths.size(); ++i) {
            GfMatrix4d matrix(1.0);
            require(stageviz::stage::worldTransform(stage, paths.at(i), matrix, error),
                    "read fallback transformed matrix");
            require(GfIsClose(matrix, edit.after.at(i), 1e-6),
                    "XformEdit without delta reaches requested world matrix");
        }

        undoCommand(fallbackCommand, commandSession);
        for (qsizetype i = 0; i < paths.size(); ++i) {
            GfMatrix4d matrix(1.0);
            require(stageviz::stage::worldTransform(stage, paths.at(i), matrix, error), "read fallback undone matrix");
            require(GfIsClose(matrix, edit.before.at(i), 1e-6), "XformEdit fallback undo restores world matrix");
        }
    }

    // XformState must capture and restore the active edit layer rather than the
    // root layer. Undo must also remove an inert prim spec created only by the
    // interactive transform.
    {
        Session layerSession;
        require(layerSession.newStage(), "new stage for XformState edit-layer test");
        const UsdStageRefPtr stage = layerSession.stage();
        const SdfPath path("/Layered");

        // Model the normal override-layer workflow correctly: the active edit
        // layer must be stronger than the layer containing the source transform.
        // A root-layer opinion would be stronger than every sublayer and could
        // not be overridden by authoring into a sublayer.
        const SdfLayerRefPtr editLayer = SdfLayer::CreateAnonymous("xform_edit_layer.usda");
        const SdfLayerRefPtr sourceLayer = SdfLayer::CreateAnonymous("xform_source_layer.usda");
        require(bool(editLayer) && bool(sourceLayer), "create XformState layer stack");
        stage->GetRootLayer()->SetSubLayerPaths({ editLayer->GetIdentifier(), sourceLayer->GetIdentifier() });

        require(layerSession.setEditLayer(sourceLayer), "activate XformState source layer");
        UsdGeomXform::Define(stage, path).AddTranslateOp().Set(GfVec3d(1.0, 0.0, 0.0));
        require(bool(sourceLayer->GetPrimAtPath(path)), "source transform authored in weaker layer");

        require(layerSession.setEditLayer(editLayer), "activate XformState edit layer");
        require(stage->GetEditTarget().GetLayer() == editLayer, "XformState uses active edit layer");

        const QList<SdfPath> paths { path };
        stageviz::XformEdit edit;
        GfMatrix4d before(1.0);
        QString error;
        require(stageviz::stage::worldTransform(stage, path, before, error), "capture layered before transform");
        edit.before = { before };
        edit.beforeState = { captureXformState(editLayer, path) };
        GfMatrix4d delta(1.0);
        delta.SetTranslate(GfVec3d(2.0, 0.0, 0.0));
        edit.delta = delta;
        edit.hasDelta = true;
        edit.after = { before * delta };

        std::string beforeLayer;
        require(editLayer->ExportToString(&beforeLayer), "capture empty XformState edit layer");
        std::string beforeRootLayer;
        require(stage->GetRootLayer()->ExportToString(&beforeRootLayer), "capture layered root layer");
        std::string beforeSourceLayer;
        require(sourceLayer->ExportToString(&beforeSourceLayer), "capture layered source transform");

        QStringList errors;
        const QList<stageviz::PreparedTransform> prepared = stageviz::prepareTransforms(stage, paths, edit.before,
                                                                                        &errors);
        require(errors.isEmpty(), "prepare layered XformEdit");
        require(prepared.size() == 1 && prepared.first().fast && bool(prepared.first().matrixOp),
                "layered XformEdit prepares active-layer matrix fast path");
        require(stageviz::applyPreparedTransforms(stage, prepared, edit.after, edit.delta, true, &errors),
                "apply layered XformEdit preview");
        require(errors.isEmpty() && bool(editLayer->GetPrimAtPath(path)), "preview authors active edit layer");
        require(bool(editLayer->GetPropertyAtPath(path.AppendProperty(TfToken("xformOp:transform"))))
                    && bool(editLayer->GetPropertyAtPath(path.AppendProperty(TfToken("xformOpOrder")))),
                "layered preview authors matrix and order overrides");

        std::string previewRootLayer;
        require(stage->GetRootLayer()->ExportToString(&previewRootLayer), "capture root after layered preview");
        require(previewRootLayer == beforeRootLayer, "layered preview leaves root layer untouched");
        std::string previewSourceLayer;
        require(sourceLayer->ExportToString(&previewSourceLayer), "capture source after layered preview");
        require(previewSourceLayer == beforeSourceLayer, "layered preview leaves weaker source transform untouched");

        GfMatrix4d previewWorld(1.0);
        require(stageviz::stage::worldTransform(stage, path, previewWorld, error), "read layered preview transform");
        require(GfIsClose(previewWorld, edit.after.first(), 1e-6), "layered preview reaches requested world transform");

        stageviz::Command layeredCommand = stageviz::setTransforms(paths, edit);
        undoCommand(layeredCommand, layerSession);

        std::string undoneLayer;
        require(editLayer->ExportToString(&undoneLayer), "capture layered XformEdit undo");
        require(undoneLayer == beforeLayer, "XformState undo restores active edit layer exactly");
        require(!editLayer->GetPrimAtPath(path), "XformState undo removes temporary inert prim spec");

        std::string undoRootLayer;
        require(stage->GetRootLayer()->ExportToString(&undoRootLayer), "capture root after layered undo");
        require(undoRootLayer == beforeRootLayer, "layered undo leaves root layer untouched");
        std::string undoSourceLayer;
        require(sourceLayer->ExportToString(&undoSourceLayer), "capture source after layered undo");
        require(undoSourceLayer == beforeSourceLayer, "layered undo leaves weaker source transform untouched");

        executeCommand(layeredCommand, layerSession);

        GfMatrix4d redoneWorld(1.0);
        require(stageviz::stage::worldTransform(stage, path, redoneWorld, error), "read layered redo transform");
        require(GfIsClose(redoneWorld, edit.after.first(), 1e-6), "layered redo reaches requested world transform");

        std::string redoRootLayer;
        require(stage->GetRootLayer()->ExportToString(&redoRootLayer), "capture root after layered redo");
        require(redoRootLayer == beforeRootLayer, "layered redo leaves root layer untouched");
        std::string redoSourceLayer;
        require(sourceLayer->ExportToString(&redoSourceLayer), "capture source after layered redo");
        require(redoSourceLayer == beforeSourceLayer, "layered redo leaves weaker source transform untouched");

        undoCommand(layeredCommand, layerSession);
        std::string secondUndoLayer;
        require(editLayer->ExportToString(&secondUndoLayer), "capture layered second undo");
        require(secondUndoLayer == beforeLayer, "layered redo/undo remains exactly reversible");
    }
}

void
nestedPayloadUndo(bool overlapping)
{
    QTemporaryDir dir;
    require(dir.isValid(), "nested payload temporary directory");
    writeFile(dir.filePath("leaf.usda"), R"USD(#usda 1.0
(defaultPrim = "Leaf")
def Xform "Leaf" {
    def Cube "Body" {}
}
)USD");
    writeFile(dir.filePath("middle.usda"), R"USD(#usda 1.0
(defaultPrim = "Branch")
def Xform "Branch" {
    def Xform "ChildA" (prepend payload = @leaf.usda@</Leaf>) {}
    def Xform "ChildB" (prepend payload = @leaf.usda@</Leaf>) {}
}
)USD");
    writeFile(dir.filePath("asset.usda"), R"USD(#usda 1.0
(defaultPrim = "Asset")
def Xform "Asset" {
    def Xform "Mid" (prepend payload = @middle.usda@</Branch>) {}
}
)USD");
    writeFile(dir.filePath("layout.usda"), R"USD(#usda 1.0
def Xform "World" {
    def Xform "A" (prepend payload = @asset.usda@</Asset>) {}
    def Xform "B" (prepend payload = @asset.usda@</Asset>) {}
}
)USD");
    writeFile(dir.filePath("scene.usda"), R"USD(#usda 1.0
(
    defaultPrim = "World"
    subLayers = [@layout.usda@]
)
)USD");
    Session session;
    require(session.loadFromFile(dir.filePath("scene.usda"), Session::None), "load layered nested payload fixture");
    drainWorkers();
    bool rootResynced = false;
    QObject::connect(&session, &Session::primsChanged, &session, [&](const stageviz::NoticeBatch& batch) {
        for (const auto& entry : batch.entries)
            if (!entry.changedInfoOnly && entry.path == SdfPath::AbsoluteRootPath())
                rootResynced = true;
    });
    const auto stage = session.stage();
    const SdfPath parent("/World/A"), child("/World/A/Mid/ChildA"), sibling("/World/A/Mid/ChildB");
    const auto rules = [&]() {
        auto result = stage->GetLoadRules();
        result.Minimize();
        return result;
    };
    const auto initial = rules();
    if (overlapping) {
        auto load = stageviz::loadPayloads({ parent, SdfPath("/World/A/Mid"), child, SdfPath("/World/B"), parent });
        executeCommand(load, session);
        require(stage->GetPrimAtPath(child).IsLoaded(), "overlapping batch loads nested payloads");
        undoCommand(load, session);
        require(rules() == initial, "overlapping batch undo restores initial effective load rules");
        require(!rootResynced, "overlapping undo does not resync the whole stage");
        require(!stage->GetPrimAtPath(parent).IsLoaded() && !stage->GetPrimAtPath(SdfPath("/World/B")).IsLoaded(),
                "overlapping batch undo unloads both parents");
        executeCommand(load, session);
        require(stage->GetPrimAtPath(child).IsLoaded(), "overlapping batch redo restores loaded children");
    }
    else {
        auto load = stageviz::loadPayloads({ parent });
        executeCommand(load, session);
        auto exclude = stageviz::unloadPayloads({ child });
        executeCommand(exclude, session);
        const auto partial = rules();
        auto unload = stageviz::unloadPayloads({ parent });
        executeCommand(unload, session);
        undoCommand(unload, session);
        require(rules() == partial, "parent unload undo preserves nested exclusion rules");
        require(!rootResynced, "nested exclusion restore does not resync the whole stage");
        require(!stage->GetPrimAtPath(child).IsLoaded() && stage->GetPrimAtPath(sibling).IsLoaded(),
                "parent undo restores mixed nested load state");
        executeCommand(unload, session);
        undoCommand(unload, session);
        require(rules() == partial, "nested rules survive another redo and undo");
        auto loadChild = stageviz::loadPayloads({ parent, child });
        executeCommand(loadChild, session);
        require(stage->GetPrimAtPath(child).IsLoaded(), "explicit child loads below an already loaded parent");
        undoCommand(loadChild, session);
        require(rules() == partial, "load undo restores the prior child exclusion");
        const SdfPath mid("/World/A/Mid");
        stage->Load(mid, UsdLoadWithoutDescendants);
        const auto only = rules();
        auto unloadOnly = stageviz::unloadPayloads({ parent });
        executeCommand(unloadOnly, session);
        undoCommand(unloadOnly, session);
        require(rules() == only, "parent undo preserves LoadWithoutDescendants rules");
        auto loadUnderOnly = stageviz::loadPayloads({ child });
        executeCommand(loadUnderOnly, session);
        undoCommand(loadUnderOnly, session);
        require(stage->GetLoadRules().GetEffectiveRuleForPath(mid) == UsdStageLoadRules::OnlyRule,
                "loading and undoing a child retains its parent's OnlyRule");
        require(!stage->GetPrimAtPath(child).IsLoaded() && !stage->GetPrimAtPath(sibling).IsLoaded(),
                "OnlyRule still excludes both children after undo");
        auto descendantOnly = UsdStageLoadRules::LoadNone();
        descendantOnly.LoadWithDescendants(child);
        stage->SetLoadRules(descendantOnly);
        drainWorkers();
        rootResynced = false;
        const auto sparse = rules();
        auto unloadSparse = stageviz::unloadPayloads({ parent });
        executeCommand(unloadSparse, session);
        undoCommand(unloadSparse, session);
        require(rules() == sparse && stage->GetPrimAtPath(child).IsLoaded()
                    && !stage->GetPrimAtPath(sibling).IsLoaded(),
                "undo restores a loaded descendant beneath implicitly loaded ancestors");
        require(!rootResynced, "sparse descendant restoration remains scoped to its branch");
        auto scopedUndo = stageviz::unloadPayloads({ parent });
        executeCommand(scopedUndo, session);
        stage->Load(SdfPath("/World/B"));
        undoCommand(scopedUndo, session);
        require(stage->GetPrimAtPath(SdfPath("/World/B")).IsLoaded(),
                "undo does not overwrite an independent sibling load rule");
        require(stage->GetPrimAtPath(child).IsLoaded() && !stage->GetPrimAtPath(sibling).IsLoaded(),
                "scoped undo restores only its own nested payload state");
        stage->Unload(parent);
        const auto beforeNeighbors = rules();
        auto neighbors = stageviz::loadNeighborPayloads({ parent });
        executeCommand(neighbors, session);
        require(stage->GetPrimAtPath(parent).IsLoaded(), "neighbor command includes its unloaded source");
        undoCommand(neighbors, session);
        require(rules() == beforeNeighbors && stage->GetPrimAtPath(SdfPath("/World/B")).IsLoaded(),
                "neighbor undo preserves effective rules and the independent sibling");
    }
}

void
commandPayloadApi()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary directory");
    const QString assetPath = makeAssetFixture(dir.filePath("payload.usda"));

    Session session;
    require(session.newStage(), "new stage");
    const UsdPrim payloadPrim = session.stage()->DefinePrim(SdfPath("/Payload"));
    require(payloadPrim.GetPayloads().AddPayload(assetPath.toStdString()), "author payload fixture");
    require(payloadPrim.IsLoaded(), "payload fixture starts loaded");

    session.selectionList()->updatePaths({ SdfPath("/Payload/Geometry") });
    stageviz::Command select = stageviz::selectPayload();
    executeCommand(select, session);
    require(session.selectionList()->paths() == QList<SdfPath>({ SdfPath("/Payload") }),
            "selectPayload resolves descendant");
    undoCommand(select, session);
    require(session.selectionList()->paths() == QList<SdfPath>({ SdfPath("/Payload/Geometry") }), "selectPayload undo");

    stageviz::Command unload = stageviz::unloadPayloads({ SdfPath("/Payload") });
    executeCommand(unload, session);
    require(!session.stage()->GetPrimAtPath(SdfPath("/Payload")).IsLoaded(), "unloadPayloads command");
    undoCommand(unload, session);
    require(session.stage()->GetPrimAtPath(SdfPath("/Payload")).IsLoaded(), "unloadPayloads undo");

    session.stage()->Unload(SdfPath("/Payload"));
    stageviz::Command load = stageviz::loadPayloads({ SdfPath("/Payload") });
    executeCommand(load, session);
    require(session.stage()->GetPrimAtPath(SdfPath("/Payload")).IsLoaded(), "loadPayloads command");
    undoCommand(load, session);
    require(!session.stage()->GetPrimAtPath(SdfPath("/Payload")).IsLoaded(), "loadPayloads undo");

    require(session.newStage(Session::None), "new instance payload stage with LoadNone");
    const auto instanceStage = session.stage();
    instanceStage->DefinePrim(SdfPath("/World"));
    const UsdPrim source = instanceStage->DefinePrim(SdfPath("/World/Source"), TfToken("Xform"));
    source.SetInstanceable(true);
    const UsdPrim first = instanceStage->DefinePrim(SdfPath("/World/First"), TfToken("Xform"));
    require(first.GetReferences().AddInternalReference(source.GetPath()), "author command first instance");
    first.SetInstanceable(true);
    const UsdPrim second = instanceStage->DefinePrim(SdfPath("/World/Second"), TfToken("Xform"));
    require(second.GetReferences().AddInternalReference(source.GetPath()), "author command second instance");
    second.SetInstanceable(true);
    const UsdPrim sourcePayload = instanceStage->DefinePrim(SdfPath("/World/Source/GeometryPayload"), TfToken("Xform"));
    require(sourcePayload.GetPayloads().AddPayload(assetPath.toStdString()), "author command instance payload");

    const SdfPath firstPayloadPath("/World/First/GeometryPayload");
    const SdfPath secondPayloadPath("/World/Second/GeometryPayload");
    const QList<SdfPath> resolved = stageviz::stage::resolvePayloadPaths(instanceStage, { SdfPath("/World/First") });
    require(resolved == QList<SdfPath>({ firstPayloadPath }), "load command receives selected instance payload path");

    stageviz::Command instanceLoad = stageviz::loadPayloads(resolved);
    executeCommand(instanceLoad, session);
    require(instanceStage->GetPrimAtPath(firstPayloadPath).IsLoaded(), "loadPayloads loads selected instance proxy");
    require(!instanceStage->GetPrimAtPath(secondPayloadPath).IsLoaded(), "loadPayloads leaves other instance unloaded");
    undoCommand(instanceLoad, session);
    require(!instanceStage->GetPrimAtPath(firstPayloadPath).IsLoaded(), "instance proxy payload load undo");
    require(!instanceStage->GetPrimAtPath(secondPayloadPath).IsLoaded(),
            "instance proxy payload undo leaves sibling unloaded");
    executeCommand(instanceLoad, session);
    require(instanceStage->GetPrimAtPath(firstPayloadPath).IsLoaded(), "instance proxy payload load redo");
    require(!instanceStage->GetPrimAtPath(secondPayloadPath).IsLoaded(),
            "instance proxy payload redo leaves sibling unloaded");
}

void
geometrySubsetApi()
{
    Session session;
    require(session.newStage(), "subset stage created");
    const auto stage = session.stage();
    const SdfPath meshPath("/Mesh");
    const UsdGeomMesh mesh = UsdGeomMesh::Define(stage, meshPath);
    require(bool(mesh), "subset mesh defined");
    mesh.CreateFaceVertexCountsAttr().Set(VtArray<int> { 3, 3 });
    mesh.CreateFaceVertexIndicesAttr().Set(VtArray<int> { 0, 1, 2, 0, 2, 3 });
    mesh.CreatePointsAttr().Set(
        VtArray<GfVec3f> { GfVec3f(0, 0, 0), GfVec3f(1, 0, 0), GfVec3f(1, 1, 0), GfVec3f(0, 1, 0) });

    const TfToken family("materialBind");
    const auto left = UsdGeomSubset::CreateGeomSubset(mesh, TfToken("Left"), UsdGeomTokens->face, VtArray<int> { 0 },
                                                      family);
    const auto right = UsdGeomSubset::CreateGeomSubset(mesh, TfToken("Right"), UsdGeomTokens->face, VtArray<int> { 1 },
                                                       family);
    require(bool(left) && bool(right), "two face subsets created");
    UsdGeomSubset::SetFamilyType(mesh, family, UsdGeomTokens->partition);
    std::string validationReason;
    require(UsdGeomSubset::ValidateFamily(mesh, UsdGeomTokens->face, family, &validationReason),
            "complete subset partition valid");

    const SdfPath red = stageviz::MaterialUtils::createPreviewSurfaceMaterial(stage);
    const SdfPath blue = stageviz::MaterialUtils::createPreviewSurfaceMaterial(stage);
    require(red != blue && !red.IsEmpty() && !blue.IsEmpty(), "two subset materials created");
    require(UsdShadeMaterialBindingAPI::Apply(left.GetPrim()).Bind(UsdShadeMaterial(stage->GetPrimAtPath(red))),
            "bind left subset");
    require(UsdShadeMaterialBindingAPI::Apply(right.GetPrim()).Bind(UsdShadeMaterial(stage->GetPrimAtPath(blue))),
            "bind right subset");
    require(UsdShadeMaterialBindingAPI(left.GetPrim()).ComputeBoundMaterial().GetPath() == red,
            "left subset resolves red material");
    require(UsdShadeMaterialBindingAPI(right.GetPrim()).ComputeBoundMaterial().GetPath() == blue,
            "right subset resolves blue material");

    const auto subsets = UsdGeomSubset::GetGeomSubsets(mesh, UsdGeomTokens->face, family);
    require(subsets.size() == 2, "materialBind family enumerates both subsets");
    VtArray<int> indices;
    require(left.GetIndicesAttr().Get(&indices) && indices == VtArray<int> { 0 }, "left face index retained");
    require(right.GetIndicesAttr().Get(&indices) && indices == VtArray<int> { 1 }, "right face index retained");

    std::string layerText;
    require(stage->GetRootLayer()->ExportToString(&layerText), "subset layer exported");
    const auto reopenedLayer = SdfLayer::CreateAnonymous("subset.usda");
    require(reopenedLayer->ImportFromString(layerText), "subset layer roundtrip");
    const auto reopened = UsdStage::Open(reopenedLayer);
    require(bool(reopened) && bool(reopened->GetPrimAtPath(meshPath.AppendChild(TfToken("Left")))),
            "subset persists after reopening layer");
    require(UsdShadeMaterialBindingAPI(reopened->GetPrimAtPath(meshPath.AppendChild(TfToken("Right"))))
                    .ComputeBoundMaterial()
                    .GetPath()
                == blue,
            "subset binding persists after reopening layer");
    require(stageviz::stage::objectPaths(stage, { left.GetPath(), right.GetPath(), meshPath })
                == QList<SdfPath> { meshPath },
            "object projection resolves multiple subset paths to their owning geometry once");
    require(stageviz::stage::objectPaths(stage, { blue, left.GetPath(), blue, right.GetPath(), SdfPath(), SdfPath() })
                == QList<SdfPath>({ blue, meshPath, SdfPath() }),
            "object projection preserves first occurrence order and empty-path semantics");
    require(stageviz::stage::leafPaths(stage, {}, false).contains(meshPath)
                && !stageviz::stage::leafPaths(stage, {}, false).contains(left.GetPath()),
            "subset children do not replace geometry in leaf selection domains");
    auto singleSelection = stageviz::selectPaths({ left.GetPath() });
    executeCommand(singleSelection, session);
    require(session.selectionList()->paths() == QList<SdfPath> { left.GetPath() },
            "Session selection retains the exact selected subset path");
    undoCommand(singleSelection, session);
    auto selection = stageviz::selectPaths({ left.GetPath(), right.GetPath() });
    executeCommand(selection, session);
    require(session.selectionList()->paths() == QList<SdfPath>({ left.GetPath(), right.GetPath() }),
            "selection command preserves exact subset paths");
    undoCommand(selection, session);
    require(session.selectionList()->paths().isEmpty(), "undo restores the previous scene selection");
    executeCommand(selection, session);
    require(session.selectionList()->paths() == QList<SdfPath>({ left.GetPath(), right.GetPath() }),
            "redo restores exact subset paths");
    require(stageviz::stage::transformEditTargetPaths(stage, { left.GetPath(), right.GetPath() })
                == QList<SdfPath> { meshPath },
            "transform action resolves subsets to one object");
    require(!session.boundingBox({ left.GetPath() }).GetRange().IsEmpty(),
            "framing resolves subset bounds to its mesh");
    auto isolate = stageviz::isolatePaths({ left.GetPath() });
    executeCommand(isolate, session);
    require(session.mask() == QList<SdfPath> { meshPath }, "isolate action resolves subset to the mesh");
    require(session.selectionList()->paths() == QList<SdfPath>({ left.GetPath(), right.GetPath() }),
            "object actions leave stored subset selection unchanged");
    undoCommand(isolate, session);
    require(session.mask().isEmpty(), "undo restores isolate mask");
    auto hide = stageviz::hidePaths({ left.GetPath() }, false);
    executeCommand(hide, session);
    require(!stageviz::stage::isVisible(stage, meshPath), "hide subset action hides its object");
    require(session.selectionList()->paths() == QList<SdfPath>({ left.GetPath(), right.GetPath() }),
            "visibility action preserves exact subset selection");
    undoCommand(hide, session);
    require(stageviz::stage::isVisible(stage, meshPath), "undo restores object visibility");
    auto all = stageviz::selectAll(true);
    executeCommand(all, session);
    require(session.selectionList()->paths().contains(left.GetPath())
                && session.selectionList()->paths().contains(right.GetPath()),
            "recursive select-all retains subset paths in Session");
    undoCommand(all, session);
    require(session.selectionList()->paths() == QList<SdfPath>({ left.GetPath(), right.GetPath() }),
            "select-all undo restores exact prior subset selection");
}


void
commandAttributeLifecycleApi()
{
    Session session;
    require(session.newStage(), "attribute fixture stage");
    const auto stage = session.stage();
    stage->DefinePrim(SdfPath("/A"), TfToken("Xform"));
    stage->DefinePrim(SdfPath("/B"), TfToken("Xform"));
    const QList<SdfPath> prims { SdfPath("/A"), SdfPath("/B") };
    const TfToken initial("stageviz:regressionAttribute");
    const TfToken renamed("inputs:regressionAttribute");
    stageviz::Command add = stageviz::addAttributes(prims, initial, SdfValueTypeNames->Float, true);
    executeCommand(add, session);
    for (const auto& path : prims) {
        const auto attr = stage->GetPrimAtPath(path).GetAttribute(initial);
        require(bool(attr) && attr.IsCustom(), "addAttributes creates custom namespaced attribute on each prim");
    }
    undoCommand(add, session);
    for (const auto& path : prims)
        require(!stage->GetPrimAtPath(path).HasAttribute(initial), "addAttributes undo removes each attribute");
    executeCommand(add, session);

    QList<SdfPath> oldPaths;
    QList<SdfPath> newPaths;
    for (const auto& path : prims) {
        oldPaths.append(path.AppendProperty(initial));
        newPaths.append(path.AppendProperty(renamed));
    }
    stageviz::Command rename = stageviz::renameAttributes(oldPaths, renamed);
    executeCommand(rename, session);
    for (const auto& path : prims)
        require(stage->GetPrimAtPath(path).HasAttribute(renamed), "renameAttributes supports namespaced names");
    undoCommand(rename, session);
    for (const auto& path : prims)
        require(stage->GetPrimAtPath(path).HasAttribute(initial), "renameAttributes undo restores original names");
    executeCommand(rename, session);

    stageviz::Command remove = stageviz::removeAttributes(newPaths);
    executeCommand(remove, session);
    for (const auto& path : prims)
        require(!stage->GetPrimAtPath(path).HasAttribute(renamed), "removeAttributes removes custom attributes");
    undoCommand(remove, session);
    for (const auto& path : prims)
        require(stage->GetPrimAtPath(path).HasAttribute(renamed), "removeAttributes undo restores attributes");
}

void
commandPivotLifecycleApi()
{
    Session session;
    require(session.newStage(), "pivot fixture stage");
    const SdfPath path("/Cube");
    const auto cube = UsdGeomCube::Define(session.stage(), path);
    cube.CreateSizeAttr(VtValue(2.0));
    stageviz::Command center = stageviz::centerPivots({ path });
    executeCommand(center, session);
    require(bool(session.stage()->GetPrimAtPath(path)), "centerPivots preserves prim");
    undoCommand(center, session);
    require(bool(session.stage()->GetPrimAtPath(path)), "centerPivots undo preserves prim");
    executeCommand(center, session);
    stageviz::Command reset = stageviz::clearPivots({ path });
    executeCommand(reset, session);
    require(bool(session.stage()->GetPrimAtPath(path)), "clearPivots preserves prim");
    undoCommand(reset, session);
    require(bool(session.stage()->GetPrimAtPath(path)), "clearPivots undo preserves prim");
}

void
commandCenterPivotUsesObjectSpace()
{
    Session session;
    require(session.newStage(), "object-space pivot fixture stage");
    const UsdStageRefPtr stage = session.stage();

    const SdfPath parentPath("/Parent");
    const SdfPath path("/Parent/Cube");
    const UsdGeomXform parent = UsdGeomXform::Define(stage, parentPath);
    const UsdGeomCube cube = UsdGeomCube::Define(stage, path);
    require(bool(parent) && bool(cube), "define transformed pivot fixture");
    require(parent.AddTranslateOp().Set(GfVec3d(100.0, 200.0, 300.0)), "translate pivot fixture parent");
    require(cube.AddTranslateOp().Set(GfVec3d(10.0, 20.0, 30.0)), "translate pivot fixture prim");

    UsdGeomBBoxCache bboxCache(UsdTimeCode::Default(),
                               { UsdGeomTokens->default_, UsdGeomTokens->render, UsdGeomTokens->proxy }, true);
    const GfVec3d expectedObjectPivot
        = bboxCache.ComputeUntransformedBound(stage->GetPrimAtPath(path)).ComputeAlignedRange().GetMidpoint();
    const GfVec3d incorrectlyTransformedPivot
        = bboxCache.ComputeLocalBound(stage->GetPrimAtPath(path)).ComputeAlignedRange().GetMidpoint();
    require(!GfIsClose(expectedObjectPivot, incorrectlyTransformedPivot, 1e-6),
            "fixture distinguishes object-space and prim-transformed bounds");

    GfMatrix4d worldBefore(1.0);
    QString error;
    require(stageviz::stage::worldTransform(stage, path, worldBefore, error), "read pivot fixture world transform");

    stageviz::Command center = stageviz::centerPivots({ path });
    executeCommand(center, session);

    const UsdPrim prim = stage->GetPrimAtPath(path);
    GfVec3d authoredPivot(0.0);
    const UsdAttribute pivotAttr = prim.GetAttribute(TfToken("xformOp:translate:pivot"));
    require(bool(pivotAttr) && pivotAttr.Get(&authoredPivot), "centerPivots authors object-space pivot");
    require(GfIsClose(authoredPivot, expectedObjectPivot, 1e-6),
            "centerPivots stores the untransformed object-space bounds center");

    GfMatrix4d worldAfter(1.0);
    require(stageviz::stage::worldTransform(stage, path, worldAfter, error), "read centered pivot world transform");
    require(GfIsClose(worldBefore, worldAfter, 1e-6), "centering pivot preserves the prim world transform");

    GfVec3d gizmoWorldPivot(0.0);
    require(stageviz::stage::worldPivot(stage, path, gizmoWorldPivot, error), "read gizmo world pivot");
    require(GfIsClose(gizmoWorldPivot, worldAfter.Transform(expectedObjectPivot), 1e-6),
            "gizmo maps the object-space pivot to world space exactly once");

    const GfRange3d worldRange = bboxCache.ComputeWorldBound(prim).ComputeAlignedRange();
    require(GfIsClose(gizmoWorldPivot, worldRange.GetMidpoint(), 1e-6),
            "centered gizmo matches the transformed cube bounds center");
}

void
consoleUtf8Api()
{
    QTemporaryDir directory;
    require(directory.isValid(), "UTF-8 console fixture directory");
    const QString path = directory.filePath("utf8.log");
    stageviz::Console output;
    QString error;
    QString emitted;
    QObject::connect(&output, &stageviz::Console::textAppended, &output, [&](const QString& text) { emitted += text; });
    require(output.setOutputFile(path, false, error), "start UTF-8 capture");
    // Force a pipe drain after every byte, including inside 2/3/4-byte sequences.
    const QByteArray bytes("utf8:r\xC3\xA4ka \xE4\xB8\xAD \xF0\x9F\x98\x80\n");
    for (const char byte : bytes) {
        require(std::fwrite(&byte, 1, 1, stdout) == 1, "write UTF-8 byte");
        require(output.setOutputFile(path, true, error), "drain byte before continuing its UTF-8 sequence");
        QCoreApplication::processEvents();
    }
    output.stop();
    QCoreApplication::processEvents();
    require(output.text() == QString::fromUtf8(bytes) && emitted == output.text(),
            "UTF-8 history and emitted text preserve characters across pipe reads and file switches");
    QFile captured(path);
    require(captured.open(QIODevice::ReadOnly) && captured.readAll() == bytes,
            "file logging preserves raw UTF-8 bytes");
    require(output.start(), "restart console capture");
    std::fputs("\xE2\x82", stdout);
    output.stop();
    QCoreApplication::processEvents();
    require(output.text().endsWith(QChar::ReplacementCharacter), "truncated final UTF-8 sequence is visible");
    require(output.start(), "restart after truncated UTF-8");
    std::fputs("fresh\n", stdout);
    output.stop();
    QCoreApplication::processEvents();
    require(output.text().endsWith(QString(QChar::ReplacementCharacter) + "fresh\n"),
            "decoder state does not leak between capture lifetimes");
}

void
consoleOutputFileApi()
{
    QTemporaryDir directory;
    require(directory.isValid(), "temporary console directory");
    const QString first = directory.filePath("first.log");
    const QString second = directory.filePath("second.log");
    const auto contents = [](const QString& path) {
        QFile file(path);
        require(file.open(QIODevice::ReadOnly), "open captured console output");
        return file.readAll();
    };
    stageviz::Console output;
    QString error;
    require(output.setOutputFile(first, false, error), "start file logging");
    require(output.isRunning(), "file logging starts native console capture");
    std::fputs("stdout marker\n", stdout);
    std::fputs("stderr marker\n", stderr);
    require(!output.setOutputFile(directory.filePath("missing/log.txt"), true, error), "reject invalid destination");
    require(output.outputFile() == first, "failed open preserves current destination");
    std::fputs("after failed open\n", stdout);
    require(output.setOutputFile(second, false, error), "switch output destination");
    const QByteArray original = contents(first);
    require(original.contains("stdout marker\n") && original.contains("stderr marker\n")
                && original.contains("after failed open\n"),
            "both streams are flushed to the original file");
    std::fputs("second destination\n", stderr);
    require(output.setOutputFile(QString(), true, error), "stop file logging and drain pending bytes");
    require(contents(second) == QByteArray("second destination\n"), "switch does not leak prior output");
    require(output.outputFile().isEmpty(), "no active destination after stop");
    require(output.setOutputFile(first, true, error), "append to existing output");
    std::fputs("appended\n", stdout);
    require(output.setOutputFile(QString(), true, error), "flush appended output");
    require(contents(first) == original + "appended\n", "append preserves previous bytes");
    require(output.setOutputFile(first, false, error), "truncate output");
    std::fputs("truncated\n", stdout);
    require(output.setOutputFile(first, false, error), "truncate the active output file");
    std::fputs("replacement\n", stdout);
    require(output.setOutputFile(QString(), true, error), "flush truncated output");
    require(contents(first) == QByteArray("replacement\n"), "truncation leaves no stale bytes");
    std::fputs("console only\n", stdout);
    output.stop();
    QCoreApplication::processEvents();
    require(output.text().contains("console only\n"), "console keeps capturing after file logging stops");
    require(contents(first) == QByteArray("replacement\n"), "stopped file receives no further output");
}

void
renderResourcesApi()
{
    const auto color = stageviz::renderresources::defaultDomeTexture();
    require(color.endsWith("/StinsonBeach.hdr"), "default dome uses the HDx Stinson Beach HDRI");
    require(QDir::isAbsolutePath(color), "bundled HDRI resolves to an absolute asset path");
    QFile file(color);
    require(file.open(QIODevice::ReadOnly), "bundled HDRI exists and is readable");
    require(file.read(10).startsWith("#?RADIANCE"), "HDx HDRI has a Radiance header");
    require(stageviz::renderresources::path("missing-render-resource.exr").isEmpty(),
            "missing render resources return an empty path");
}

void
lightCommandApi()
{
    Session current;
    require(current.newStage(), "new light stage");
    UsdGeomXform::Define(current.stage(), SdfPath("/World"));
    const stageviz::LightType types[] = { stageviz::LightType::Point,   stageviz::LightType::Spot,
                                          stageviz::LightType::Distant, stageviz::LightType::Rect,
                                          stageviz::LightType::Disk,    stageviz::LightType::Cylinder,
                                          stageviz::LightType::Dome };
    const char* schemas[] = { "SphereLight", "SphereLight",   "DistantLight", "RectLight",
                              "DiskLight",   "CylinderLight", "DomeLight" };
    for (int i = 0; i < 7; ++i) {
        current.selectionList()->updatePaths({ SdfPath("/World") });
        auto command = stageviz::newLightPath(SdfPath("/World"), "Light", types[i]);
        for (int repeat = 0; repeat < 2; ++repeat) {
            executeCommand(command, current);
            const auto prim = current.stage()->GetPrimAtPath(SdfPath("/World/Light"));
            require(prim && prim.GetTypeName() == TfToken(schemas[i]), "standard USD light schema");
            require(bool(UsdLuxLightAPI(prim)), "new light exposes standard USD inputs");
            if (types[i] != stageviz::LightType::Dome) {
                bool normalize = false;
                UsdLuxLightAPI(prim).GetNormalizeAttr().Get(&normalize);
                require(normalize, "new lights including distant lights normalize their emitted power");
            }
            else {
                SdfAssetPath texture;
                TfToken format;
                require(prim.GetAttribute(TfToken("inputs:texture:file")).Get(&texture)
                            && texture.GetAssetPath() == stageviz::renderresources::defaultDomeTexture().toStdString(),
                        "new and redone dome lights use the HDx Stinson Beach HDRI");
                require(prim.GetAttribute(TfToken("inputs:texture:format")).Get(&format)
                            && format == TfToken("latlong"),
                        "dome HDRI uses latitude-longitude mapping");
            }
            require(prim.HasAPI<UsdLuxShapingAPI>() == (i == 1), "spot is a shaped sphere light");
            if (const UsdLuxSphereLight sphere { prim }) {
                const bool isSpot = types[i] == stageviz::LightType::Spot;
                float radius = -1.f;
                bool treatAsPoint = isSpot;
                require(sphere.GetRadiusAttr().Get(&radius) && radius == (isSpot ? 1.f : 0.f),
                        "new and redone spotlights have a finite radius and point lights have zero radius");
                require(sphere.GetTreatAsPointAttr().Get(&treatAsPoint) && treatAsPoint == !isSpot,
                        "only point lights request point treatment");
            }
            require(current.selectionList()->paths() == QList<SdfPath> { SdfPath("/World/Light") }, "select new light");
            undoCommand(command, current);
            require(!current.stage()->GetPrimAtPath(SdfPath("/World/Light")), "undo removes light");
            require(current.selectionList()->paths() == QList<SdfPath> { SdfPath("/World") },
                    "undo restores selection");
        }
    }
}

void
copyTransformApi()
{
    Session current;
    require(current.newStage(), "new copy-transform stage");
    const auto stage = current.stage();
    auto world = UsdGeomXform::Define(stage, SdfPath("/World"));
    world.AddRotateXYZOp().Set(GfVec3f(15, 25, -10));
    world.AddScaleOp().Set(GfVec3f(2, 0.5, 1.5));
    auto source = UsdGeomXform::Define(stage, SdfPath("/World/Source"));
    auto mesh = UsdGeomMesh::Define(stage, SdfPath("/World/Source/Body"));
    mesh.CreatePointsAttr(VtValue(VtVec3fArray { GfVec3f(0), GfVec3f(1, 0, 0), GfVec3f(0, 1, 0) }));
    UsdGeomSubset::CreateGeomSubset(mesh, TfToken("A"), UsdGeomTokens->face, VtIntArray { 0 });
    UsdGeomSubset::CreateGeomSubset(mesh, TfToken("B"), UsdGeomTokens->face, VtIntArray { 1 });
    for (const auto& name : { "One", "Two" }) {
        auto instance = UsdGeomXform::Define(stage, SdfPath(std::string("/World/") + name));
        instance.GetPrim().GetReferences().AddInternalReference(source.GetPath());
        instance.GetPrim().SetInstanceable(true);
    }
    stage->SetEditTarget(stage->GetSessionLayer());
    QString error;
    const SdfPath one("/World/One"), copy("/World/One_1");
    const auto before = GfMatrix4d(1).SetTranslate(GfVec3d(3, 4, 5));
    require(stageviz::stage::setWorldTransform(stage, one, before, error), "author stronger transform over");
    const QList<SdfPath> selected { SdfPath("/World/One/Body/A"), SdfPath("/World/One/Body/B") };
    current.selectionList()->updatePaths(selected);
    const auto delta = GfMatrix4d(1).SetTranslate(GfVec3d(0, 0, 7));
    auto command = stageviz::copyTransforms(selected, delta);
    for (int repeat = 0; repeat < 2; ++repeat) {
        executeCommand(command, current);
        require(stage->GetPrimAtPath(copy).IsInstance(), "copy retains instancing through stronger over");
        require(stage->GetPrimAtPath(copy.AppendChild(TfToken("Body"))).IsInstanceProxy(), "copy retains geometry");
        require(current.selectionList()->paths() == QList<SdfPath> { copy }, "one copy for multiple proxy subsets");
        GfMatrix4d actual(1);
        require(stageviz::stage::worldTransform(stage, copy, actual, error) && GfIsClose(actual, before * delta, 1e-6),
                "copy receives one world delta under rotated scaled parent");
        require(stageviz::stage::worldTransform(stage, one, actual, error) && GfIsClose(actual, before, 1e-6),
                "original remains unchanged");
        undoCommand(command, current);
        require(!stage->GetPrimAtPath(copy), "undo removes copy");
        require(current.selectionList()->paths() == selected, "undo restores exact subset paths");
    }
}

void
viewportColorQueryApi()
{
    stageviz::ViewportCapture capture;
    capture.image = QImage(6, 1, QImage::Format_ARGB32);
    capture.objects.size = capture.image.size();
    capture.objects.paths = { SdfPath("/Mixed"), SdfPath("/Magenta"), SdfPath("/Gray") };
    capture.objects.indices = { 0, 0, 0, 1, 2, -1 };
    const QColor colors[] = { QColor(200, 0, 0),   QColor::fromHsv(359, 255, 200), QColor(0, 0, 200),
                              QColor(160, 25, 82), QColor(150, 150, 150),          QColor(255, 0, 0) };
    for (int x = 0; x < 6; ++x)
        capture.image.setPixelColor(x, 0, colors[x]);
    require(capture.pathsByHue(0, 5, 0.5, 0.05, 2, 0.6) == QList<SdfPath> { SdfPath("/Mixed") },
            "red wraps at 360 degrees and coverage counts only visible object pixels");
    require(capture.pathsByHue(0, 5, 0.5, 0.05, 2, 0.8).isEmpty(), "coverage rejects a small colored fraction");
    require(capture.pathsByHue(335, 15, 0.5, 0.05, 1, 0) == QList<SdfPath> { SdfPath("/Magenta") },
            "shaded diagnostic magenta resolves to its object");
    require(capture.pathsByColor(QColor(200, 0, 0), 5, 1, 0) == QList<SdfPath> { SdfPath("/Mixed") },
            "RGB query compares displayed channels");
    require(capture.pathsByColor(QColor(255, 0, 0), 0, 1, 0).isEmpty(), "background colors never select an object");
    require(capture.pathsByHue(0, 180, 0.2, 0.05, 1, 0).size() == 2, "gray pixels do not acquire a red hue");
    const auto counts = capture.pixelCounts();
    require(counts == std::vector<size_t> { 3, 1, 1 }, "background is excluded from visible pixel counts");
    capture.objects.indices.clear();
    require(capture.pathsByColor(QColor(200, 0, 0), 5, 1, 0).isEmpty(), "invalid snapshots fail safely");
}

void
hydraRendererDiscovery()
{
    // Missing libraries are deliberate: enumeration must use metadata only.
    QTemporaryDir directory;
    require(directory.isValid(), "create Hydra metadata fixture");
    QFile metadata(directory.filePath("plugInfo.json"));
    require(metadata.open(QIODevice::WriteOnly), "write Hydra metadata fixture");
    metadata.write(R"({"Plugins":[{
        "Type":"library", "Name":"stagevizDiscoveryFixture", "Root":".",
        "LibraryPath":"missing-renderer.dylib", "ResourcePath":".",
        "Info":{"Types":{"StagevizDiscoveryRendererPlugin":{
            "bases":["HdRendererPlugin"], "displayName":"Metadata Only Renderer", "priority":-12345
        }}}
    }]})");
    metadata.close();
    const auto registered = PlugRegistry::GetInstance().RegisterPlugins(metadata.fileName().toStdString());
    require(!registered.empty(), "register metadata without loading missing library");
    const auto fixture = PlugRegistry::GetInstance().GetPluginWithName("stagevizDiscoveryFixture");
    require(fixture && !fixture->IsLoaded(), "fixture starts unloaded");
    const stageviz::HydraRenderer preview("StagevizDiscoveryRendererPlugin");
    require(!fixture->IsLoaded(), "constructing a preview defers loading until a frame is requested");

    for (int iteration = 0; iteration < 3; ++iteration) {
        const auto plugins = stageviz::HydraRenderer::availableRenderers();
        QSet<QString> ids;
        bool found = false;
        for (const auto& plugin : plugins) {
            require(!plugin.id.isEmpty() && !ids.contains(plugin.id), "renderer IDs are nonempty and unique");
            ids.insert(plugin.id);
            if (plugin.id == "StagevizDiscoveryRendererPlugin") {
                found = true;
                require(plugin.displayName == "Metadata Only Renderer", "renderer display name comes from metadata");
                require(plugin.priority == -12345, "renderer priority comes from metadata");
                require(plugin.libraryPath == fixture->GetPath().c_str(), "renderer library path comes from Plug");
                require(!plugin.loaded, "discovery reports unloaded library");
            }
        }
        require(found, "discover plugin even when its library is missing");
        require(!fixture->IsLoaded(), "repeated discovery never attempts to load renderer library");
    }
}

}  // namespace

int
main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    const std::map<std::string, std::function<void()>> cases {
        { "perf_scope_unset", [] { perfScopeLog(0); } },
        { "perf_scope_empty", [] { perfScopeLog(1); } },
        { "perf_scope_enabled", [] { perfScopeLog(2); } },
        { "render_material_context_invalidation_api", renderMaterialContextInvalidationApi },
        { "progressive_material_bindings_api", progressiveMaterialBindingsApi },
        { "render_material_color_spaces_api", renderMaterialColorSpacesApi },
        { "render_scene_index_removal", renderSceneIndexRemoval },
        { "hydra_renderer_discovery", hydraRendererDiscovery },
        { "save_twice_usda", [] { saveTwice("usda"); } },
        { "save_twice_usdc", [] { saveTwice("usdc"); } },
        { "save_failure", saveFailure },
        { "save_retarget_identity", saveRetargetIdentity },
        { "console_output_file_api", consoleOutputFileApi },
        { "console_utf8_api", consoleUtf8Api },
        { "viewport_color_query_api", viewportColorQueryApi },
        { "copy_transform_api", copyTransformApi },
        { "light_command_api", lightCommandApi },
        { "render_resources_api", renderResourcesApi },
        { "sublayer_save", sublayerSave },
        { "save_layer_as_sublayer", saveLayerAsSublayer },
        { "save_as", saveAs },
        { "save_as_payload_anchor", saveAsPayloadAnchor },
        { "corrupt_state", corruptState },
        { "payload_state", [] { payloadState(false); } },
        { "legacy_payload_state", [] { payloadState(true); } },
        { "reparent_dependencies", reparentDependencies },
        { "rename_dependencies", renameDependencies },
        { "rename_material_layer_parent", renameMaterialLayerParent },
        { "material_container_layers", materialContainerLayers },
        { "clear_inert_material_opinions", clearInertMaterialOpinions },
        { "explicit_override_paths_api", explicitOverridePathsApi },
        { "convert_to_mesh_api", convertToMeshApi },
        { "replace_material_network_api", replaceMaterialNetworkApi },
        { "layer_authoring_variants_api", layerAuthoringVariantsApi },
        { "reparent_collision", reparentCollision },
        { "reparent_into_descendant", reparentIntoDescendant },
        { "reparent_batch", reparentBatch },
        { "namespace_load_rules", namespaceLoadRules },
        { "namespace_load_rules_batch", namespaceLoadRulesBatch },
        { "namespace_load_rules_batch_failure", namespaceLoadRulesBatchFailure },
        { "namespace_load_rules_rename", namespaceLoadRulesRename },
        { "export_session_opinions", exportSessionOpinions },
        { "export_subset_metadata", exportSubsetMetadata },
        { "export_instances", exportInstances },
        { "export_multiple_session_opinions", exportMultipleSessionOpinions },
        { "merge_asset_paths", mergeAssetPaths },
        { "merge_composition_asset_paths", mergeCompositionAssetPaths },
        { "selection_list_api", selectionListApi },
        { "selection_list_semantics", selectionListSemantics },
        { "selection_list_large", selectionListLarge },
        { "view_camera_api", viewCameraApi },
        { "camera_live_scene_clipping_api", cameraLiveSceneClippingApi },
        { "camera_preview_clipping_api", cameraPreviewClippingApi },
        { "session_geometry_bounds_notifications_api", sessionGeometryBoundsNotificationsApi },
        { "viewport_purpose_state_api", viewportPurposeStateApi },
        { "view_state_api", viewStateApi },
        { "session_core_api", sessionCoreApi },
        { "session_file_api", sessionFileApi },
        { "file_format_registry_api", fileFormatRegistryApi },
        { "file_input_paths_api", fileInputPathsApi },
        { "usd_file_format_discovery_api", usdFileFormatDiscoveryApi },
        { "usdz_package_export_api", usdzPackageExportApi },
        { "uri_identifier_api", uriIdentifierApi },
        { "http_resolver_api", httpResolverApi },
        { "http_cache_api", httpCacheApi },
        { "http_cache_reuse_api", httpCacheReuseApi },
        { "session_layer_colors_api", sessionLayerColorsApi },
        { "session_edit_layer_api", sessionEditLayerApi },
        { "session_layer_commands", sessionLayerCommands },
        { "create_sublayer_replace_api", createSublayerReplaceApi },
        { "session_layer_batch_api", sessionLayerBatchApi },
        { "session_layer_update_api", sessionLayerUpdateApi },
        { "session_state_api", sessionStateApi },
        { "session_layer_state_api", sessionLayerStateApi },
        { "session_state_dirty_api", sessionStateDirtyApi },
        { "session_load_policy_api", sessionLoadPolicyApi },
        { "command_merge_api", commandMergeApi },
        { "namespace_editor_crud_api", namespaceEditorCrudApi },
        { "attribute_preview_target_api", attributePreviewTargetApi },
        { "attribute_pivot_variant_target_api", attributePivotVariantTargetApi },
        { "bounds_evaluation_time_api", boundsEvaluationTimeApi },
        { "render_selection_usd_parity_api", renderSelectionUsdParityApi },
        { "usd_path_utils_api", usdPathUtilsApi },
        { "transform_instance_targets", transformInstanceTargets },
        { "transform_source_child_api", transformSourceChildApi },
        { "indexed_path_api", indexedPathApi },
        { "qt_path_hash_api", qtPathHashApi },
        { "spec_deletion_api", specDeletionApi },
        { "batched_attribute_authoring", batchedAttributeAuthoring },
        { "bbox_cache_invalidation", bboxCacheInvalidation },
        { "batched_transform_authoring", batchedTransformAuthoring },
        { "usd_stage_utils_api", usdStageUtilsApi },
        { "usd_payload_utils_api", usdPayloadUtilsApi },
        { "material_utils_api", materialUtilsApi },
        { "geometry_subset_api", geometrySubsetApi },
        { "material_menu_api", materialMenuApi },
        { "command_material_api", commandMaterialApi },
        { "material_assignment_subsets_api", materialAssignmentSubsetsApi },
        { "material_assignment_instances_api", materialAssignmentInstancesApi },
        { "relationship_opinions_api", relationshipOpinionsApi },
        { "clear_opinion_groups_api", clearOpinionGroupsApi },
        { "make_editable_instance_api", makeEditableInstanceApi },
        { "flattened_instance_cleanup_api", flattenedInstanceCleanupApi },
        { "flattened_instance_dependencies_api", flattenedInstanceDependenciesApi },
        { "flattened_instance_nested_cleanup_api", flattenedInstanceNestedCleanupApi },
        { "command_selection_api", commandSelectionApi },
        { "render_isolation_instances", renderIsolationInstances },
        { "render_isolation_ordinary_prims", renderIsolationOrdinaryPrims },
        { "command_authoring_api", commandAuthoringApi },
        { "root_prim_creation_order", rootPrimCreationOrder },
        { "root_prim_editing_order", rootPrimEditingOrder },
        { "cross_layer_child_creation_api", crossLayerChildCreationApi },
        { "new_xform_grouping_api", newXformGroupingApi },
        { "command_generated_geometry_api", commandGeneratedGeometryApi },
        { "command_property_api", commandPropertyApi },
        { "command_attribute_lifecycle_api", commandAttributeLifecycleApi },
        { "command_pivot_lifecycle_api", commandPivotLifecycleApi },
        { "command_center_pivot_object_space", commandCenterPivotUsesObjectSpace },
        { "command_visibility_stage_api", commandVisibilityStageApi },
        { "command_material_variant_api", commandMaterialVariantApi },
        { "command_composition_api", commandCompositionApi },
        { "command_composition_batch_api", commandCompositionBatchApi },
        { "command_move_api", commandMoveApi },
        { "transform_operation_api", transformOperationApi },
        { "pivot_operation_api", pivotOperationApi },
        { "payload_nested_rules", [] { nestedPayloadUndo(false); } },
        { "payload_overlapping_batch", [] { nestedPayloadUndo(true); } },
        { "command_payload_api", commandPayloadApi }
    };
    if (argc != 2 || !cases.count(argv[1])) {
        std::cerr << "Pass one registered regression case name\n";
        return 2;
    }
    try {
        cases.at(argv[1])();
    } catch (const std::exception& error) {
        std::cerr << argv[1] << ": " << error.what() << '\n';
        return 1;
    } catch (...) {
        std::cerr << argv[1] << ": unknown exception\n";
        return 1;
    }

    return 0;
}
