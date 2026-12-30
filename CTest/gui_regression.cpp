// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell

#include "application.h"
#include "bboxutils.h"
#include "changesdialog.h"
#include "colormanagement.h"
#include "commandcamera.h"
#include "commandlayer.h"
#include "commandlight.h"
#include "commandmaterial.h"
#include "commandpayload.h"
#include "commandpivot.h"
#include "commandprim.h"
#include "commandproperty.h"
#include "commandselection.h"
#include "commandstack.h"
#include "commandtransform.h"
#include "commandvisibility.h"
#include "console.h"
#include "fileformats.h"
#include "gizmoprojection.h"
#include "indextree.h"
#include "layerdialog.h"
#include "layeritem.h"
#include "layertree.h"
#include "materialbrowser.h"
#include "materialdialog.h"
#include "materialgraph.h"
#include "materialrenderer.h"
#include "materialtree.h"
#include "materialutils.h"
#include "mcp/mcpserver.h"
#include "outliner/outlinertree.h"
#include "outliner/outlinerview.h"
#include "outliner/primitem.h"
#include "paths.h"
#include "propertyitem.h"
#include "propertytree.h"
#include "propertyview.h"
#include "pythoninterpreter.h"
#include "qtutils.h"
#include "renderengine.h"
#include "renderresources.h"
#include "renderview.h"
#include "session.h"
#include "settings.h"
#include "shadercachehgi.h"
#include "spinbox.h"
#include "treewidget.h"
#include "ui.h"
#include "usdutils.h"
#include "viewcamera.h"
#include "viewcontext.h"
#include "viewer.h"
#include "viewportauxiliary.h"
#include "viewportgizmo.h"
#include "viewportguides.h"
#include "viewporthost.h"
#include "viewportselection.h"
#include "viewporttransform.h"
#include "viewportwidget.h"
#include "viewstate.h"
#include <OpenColorIO/OpenColorIO.h>
#include <QApplication>
#include <QColor>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QCursor>
#include <QDialog>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QFont>
#include <QGraphicsRectItem>
#include <QGraphicsScene>
#include <QGraphicsSimpleTextItem>
#include <QGraphicsView>
#include <QHash>
#include <QHeaderView>
#include <QImage>
#include <QItemSelectionModel>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QPainter>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QScopeGuard>
#include <QScrollBar>
#include <QSemaphore>
#include <QSet>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyle>
#include <QStyleOptionSpinBox>
#include <QSurfaceFormat>
#include <QTemporaryDir>
#include <QTextDocument>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidgetItem>
#include <QTreeWidgetItemIterator>
#include <QWheelEvent>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <pxr/base/gf/camera.h>
#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/range1f.h>
#include <pxr/base/gf/rotation.h>
#include <pxr/base/gf/vec2f.h>
#include <pxr/base/gf/vec3d.h>
#include <pxr/base/gf/vec4f.h>
#include <pxr/base/tf/errorMark.h>
#include <pxr/imaging/cameraUtil/conformWindow.h>
#include <pxr/imaging/hgi/blitCmds.h>
#include <pxr/imaging/hgi/blitCmdsOps.h>
#include <pxr/imaging/hgi/shaderProgram.h>
#include <pxr/imaging/hgi/tokens.h>
#include <pxr/imaging/hgiGL/hgi.h>
#include <pxr/usd/sdf/primSpec.h>
#include <pxr/usd/sdf/schema.h>
#include <pxr/usd/usd/payloads.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usdGeom/basisCurves.h>
#include <pxr/usd/usdGeom/camera.h>
#include <pxr/usd/usdGeom/cube.h>
#include <pxr/usd/usdGeom/mesh.h>
#include <pxr/usd/usdGeom/metrics.h>
#include <pxr/usd/usdGeom/sphere.h>
#include <pxr/usd/usdGeom/subset.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdLux/domeLight.h>
#include <pxr/usd/usdLux/domeLight_1.h>
#include <pxr/usd/usdLux/lightFilter.h>
#include <pxr/usd/usdShade/material.h>
#include <pxr/usd/usdShade/materialBindingAPI.h>
#include <pxr/usd/usdShade/shader.h>
#include <set>
#include <sstream>
#include <stdexcept>

PXR_NAMESPACE_USING_DIRECTIVE

namespace {
void
require(bool result, const char* message)
{
    if (!result)
        throw std::runtime_error(message);
}

void
settingsApi()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary settings directory");

    const QSettings::Format previousFormat = QSettings::defaultFormat();
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());

    {
        stageviz::Settings settings;

        // Use a unique key for this process so the default-value check
        // cannot collide with settings left behind by earlier test runs.
        const QString key = QStringLiteral("tests/native/value_%1").arg(QCoreApplication::applicationPid());

        require(settings.value(key, 42).toInt() == 42, "settings returns default value");

        settings.setValue(key, QStringLiteral("stored"));
        require(settings.value(key).toString() == QStringLiteral("stored"), "settings value roundtrip");
        const auto organizations = QDir(dir.path()).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        require(!organizations.isEmpty(), "settings honors the isolated default format and directory");
    }

    QSettings::setDefaultFormat(previousFormat);
}

void
uiApi()
{
    stageviz::UI ui;
    {
        QSplitter splitter;
        splitter.addWidget(new QWidget());
        splitter.addWidget(new QWidget());
        auto* handle = splitter.handle(1);
        handle->ensurePolished();
        QApplication::setOverrideCursor(Qt::CrossCursor);
        QMouseEvent press(QEvent::MouseButtonPress, QPointF(2, 2), QPointF(2, 2), Qt::LeftButton, Qt::LeftButton,
                          Qt::NoModifier);
        QApplication::sendEvent(handle, &press);
        require(QApplication::overrideCursor() && QApplication::overrideCursor()->shape() == Qt::SplitHCursor,
                "splitter drag pins the resize cursor");
        handle->setCursor(Qt::ArrowCursor);
        require(QApplication::overrideCursor()->shape() == Qt::SplitHCursor,
                "widget cursor changes do not replace an active splitter drag cursor");
        QMouseEvent release(QEvent::MouseButtonRelease, QPointF(2, 2), QPointF(2, 2), Qt::LeftButton, Qt::NoButton,
                            Qt::NoModifier);
        QApplication::sendEvent(handle, &release);
        require(QApplication::overrideCursor() && QApplication::overrideCursor()->shape() == Qt::CrossCursor,
                "splitter release restores the prior cursor override");
        QApplication::restoreOverrideCursor();

        QTreeWidget tree;
        tree.setColumnCount(2);
        tree.ensurePolished();
        auto* header = tree.header();
        header->ensurePolished();
        header->setStretchLastSection(false);
        header->resizeSection(0, 100);
        const int edge = header->sectionViewportPosition(0) + header->sectionSize(0);
        for (int offset : { -7, 7 }) {
            const QPointF position(edge + offset, 4);
            QMouseEvent hover(QEvent::MouseMove, position, position, Qt::NoButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(header->viewport(), &hover);
            require(header->viewport()->cursor().shape() == Qt::SplitHCursor,
                    "resize hover cursor covers both sides of the widened header grip");
        }
        for (int offset : { -8, 8, 10 }) {
            const QPointF outside(edge + offset, 4);
            QMouseEvent hoverOutside(QEvent::MouseMove, outside, outside, Qt::NoButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(header->viewport(), &hoverOutside);
            require(header->viewport()->cursor().shape() != Qt::SplitHCursor,
                    "header hover cursor returns to normal outside Qt's actual grip");
        }
        const QPointF position(edge - 7, 4);
        QMouseEvent headerPress(QEvent::MouseButtonPress, position, position, Qt::LeftButton, Qt::LeftButton,
                                Qt::NoModifier);
        QApplication::sendEvent(header->viewport(), &headerPress);
        require(QApplication::overrideCursor() && QApplication::overrideCursor()->shape() == Qt::SplitHCursor,
                "column resize pins the header cursor");
        header->unsetCursor();
        require(QApplication::overrideCursor()->shape() == Qt::SplitHCursor,
                "header cursor changes do not replace an active column drag cursor");
        QApplication::sendEvent(header->viewport(), &release);
        require(!QApplication::overrideCursor(), "column release clears its temporary cursor override");
    }
    int colorChanges = 0;
    QObject::connect(&ui, &stageviz::UI::colorChanged, &ui, [&](stageviz::UI::ColorRole) { ++colorChanges; });

    const QColor accent(11, 22, 33, 255);
    ui.setColor(stageviz::UI::Accent, accent);
    require(ui.color(stageviz::UI::Accent) == accent, "ui color roundtrip");
    require(colorChanges == 1, "ui color signal emitted");

    ui.setFontSize(stageviz::UI::Small, 11);
    ui.setFontSize(stageviz::UI::Medium, 13);
    ui.setFontSize(stageviz::UI::Large, 17);
    require(ui.fontSize(stageviz::UI::Small) == 11 && ui.fontSize(stageviz::UI::Medium) == 13
                && ui.fontSize(stageviz::UI::Large) == 17,
            "ui font size roundtrip");

    ui.setIconSize(stageviz::UI::Small, 16);
    ui.setIconSize(stageviz::UI::Medium, 24);
    ui.setIconSize(stageviz::UI::Large, 32);
    require(ui.iconSize(stageviz::UI::Small) == 16 && ui.iconSize(stageviz::UI::Medium) == 24
                && ui.iconSize(stageviz::UI::Large) == 32,
            "ui icon size roundtrip");

    require(ui.gizmoSize(stageviz::UI::Small) == 32 && ui.gizmoSize(stageviz::UI::Medium) == 64
                && ui.gizmoSize(stageviz::UI::Large) == 128,
            "UI gizmo size defaults");
    ui.setGizmoSize(stageviz::UI::Small, 24);
    ui.setGizmoSize(stageviz::UI::Medium, 48);
    ui.setGizmoSize(stageviz::UI::Large, 96);
    require(ui.gizmoSize(stageviz::UI::Small) == 24 && ui.gizmoSize(stageviz::UI::Medium) == 48
                && ui.gizmoSize(stageviz::UI::Large) == 96,
            "UI gizmo size roundtrip");

    require(ui.axisSize(stageviz::UI::Small) == 36 && ui.axisSize(stageviz::UI::Medium) == 72
                && ui.axisSize(stageviz::UI::Large) == 144,
            "UI corner-axis size defaults preserve the existing medium size");
    int axisSizeChanges = 0;
    QObject::connect(&ui, &stageviz::UI::axisSizeChanged, &ui, [&](stageviz::UI::UIScale) { ++axisSizeChanges; });
    ui.setAxisSize(stageviz::UI::Medium, 96);
    ui.setAxisSize(stageviz::UI::Medium, 96);
    ui.setAxisSize(stageviz::UI::Medium, 0);
    ui.setAxisSize(stageviz::UI::Medium, -1);
    require(ui.axisSize(stageviz::UI::Medium) == 96 && axisSizeChanges == 1,
            "axis size signals real changes and rejects non-positive sizes");

    const QString originalIcon = ui.iconPath(stageviz::UI::Open);
    require(!originalIcon.isEmpty(), "ui exposes icon resource path");
    ui.setIconPath(stageviz::UI::Open, originalIcon);
    require(ui.iconPath(stageviz::UI::Open) == originalIcon, "ui icon path roundtrip");
    require(!ui.icon(stageviz::UI::Open).isNull(), "ui resolves icon pixmap");
    require(ui.iconPath(stageviz::UI::Arrow) == QStringLiteral(":/icons/resources/Arrow.png")
                && !ui.icon(stageviz::UI::Arrow).isNull(),
            "ui resolves the Arrow icon resource");
    require(ui.iconPath(stageviz::UI::Display) == QStringLiteral(":/icons/resources/Display.png")
                && !ui.icon(stageviz::UI::Display).isNull(),
            "ui resolves the Display icon resource");
    require(ui.iconPath(stageviz::UI::Instance) == QStringLiteral(":/icons/resources/Instance.png")
                && !ui.icon(stageviz::UI::Instance).isNull(),
            "ui resolves the instance-parent icon resource");
    require(ui.iconPath(stageviz::UI::Proxy) == QStringLiteral(":/icons/resources/Proxy.png")
                && !ui.icon(stageviz::UI::Proxy).isNull(),
            "ui resolves the separate instance-proxy icon resource");

    const QString sheet = QStringLiteral("QWidget { color: rgba(1, 2, 3, 255); }");
    ui.setStyleSheet(sheet);
    require(ui.styleSheet() == sheet, "UI stylesheet roundtrip");
    ui.refresh();

    require(ui.transformMoveSnap() == 1.0 && ui.transformRotateSnap() == 1.0 && ui.transformScaleSnap() == 1.0,
            "UI transform snap defaults");
    ui.setTransformMoveSnap(0.25);
    ui.setTransformRotateSnap(5.0);
    ui.setTransformScaleSnap(0.5);
    require(ui.transformMoveSnap() == 0.25 && ui.transformRotateSnap() == 5.0 && ui.transformScaleSnap() == 0.5,
            "UI transform snap roundtrip");

    const QColorSpace srgb = QColorSpace::SRgb;
    ui.setColorSpace(srgb);
    require(ui.colorSpace() == srgb, "ui color space roundtrip");
}

void
renderEngineApi()
{
    const UsdStageRefPtr stage = UsdStage::CreateInMemory();
    require(bool(stage), "create render stage");
    UsdGeomCube::Define(stage, SdfPath("/Cube")).CreateSizeAttr(VtValue(2.0));

    const UsdStageRefPtr auxiliary = UsdStage::CreateInMemory();
    require(bool(auxiliary), "create auxiliary render stage");
    UsdGeomCube::Define(auxiliary, SdfPath("/Guide")).CreateSizeAttr(VtValue(0.25));

    GfCamera camera;
    GfMatrix4d view(1.0);
    view.SetLookAt(GfVec3d(0.0, 0.0, 5.0), GfVec3d(0.0, 0.0, 0.0), GfVec3d(0.0, 1.0, 0.0));
    camera.SetTransform(view.GetInverse());
    camera.SetPerspectiveFromAspectRatioAndFieldOfView(1.0, 45.0, GfCamera::FOVVertical);
    camera.SetClippingRange(GfRange1f(0.1f, 1000.0f));

    stageviz::RenderEngine engine(stageviz::RenderEngine::ContextMode::Offscreen);
    require(engine.isConverged(), "an uninitialized renderer has no pending maintenance");
    engine.setStage(stage);
    engine.setAuxiliaryStage(auxiliary);
    engine.setCamera(camera);
    engine.setSize(GfVec2i(96, 96));
    engine.setViewport(GfVec4d(0.0, 0.0, 96.0, 96.0));

    stageviz::RenderEngine::Settings settings;
    settings.sceneLightsEnabled = false;
    settings.sceneMaterialsEnabled = true;
    settings.defaultCameraLightEnabled = true;
    settings.defaultDomeLightEnabled = false;
    settings.complexity = 1.0;
    engine.setSettings(settings);
    engine.setMask({ SdfPath("/Cube") });
    engine.setSelected({ SdfPath("/Cube") });
    engine.setSelectionColor(QColor(255, 200, 0));

    require(engine.stage() == stage, "render engine stage roundtrip");
    require(engine.auxiliaryStage() == auxiliary, "render engine auxiliary roundtrip");
    require(engine.size() == GfVec2i(96, 96), "render engine size roundtrip");
    require(engine.viewport() == GfVec4d(0.0, 0.0, 96.0, 96.0), "render engine viewport roundtrip");
    require(engine.settings().defaultCameraLightEnabled, "render engine settings roundtrip");
    require(engine.camera().GetTransform() == camera.GetTransform(), "render engine camera roundtrip");

    require(engine.initialize(), "initialize offscreen render engine");
    require(engine.isInitialized(), "render engine reports initialized");
    engine.refreshAuxiliaryStage();

    const QImage image = engine.renderImage();
    require(!image.isNull(), "offscreen render returns image");
    require(image.width() == 96 && image.height() == 96, "offscreen render respects requested size");
    require(!engine.hgiApiName().isEmpty(), "render engine exposes Hgi API");
    require(!engine.rendererAovs().isEmpty(), "render engine exposes renderer AOVs");
    (void)engine.renderStats();
    (void)engine.isColorCorrectionCapable();

    engine.setMask({});
    engine.setSelected({});
    engine.setAuxiliaryStage(nullptr);
    require(!engine.auxiliaryStage(), "render engine clears auxiliary stage");
    engine.reset();
    require(!engine.isInitialized(), "render engine reset releases renderer");

    // Viewport outlines are intentionally disabled in offscreen export mode.
    // Exercise the viewport engine in a real current GL context and framebuffer.
    QSurfaceFormat format;
    format.setDepthBufferSize(24);
    format.setStencilBufferSize(8);
    QOpenGLContext context;
    context.setFormat(format);
    require(context.create(), "create viewport selection GL context");
    QOffscreenSurface surface;
    surface.setFormat(context.format());
    surface.create();
    require(surface.isValid() && context.makeCurrent(&surface), "activate viewport selection GL context");
    {
        const auto subset = UsdGeomSubset::Define(stage, SdfPath("/Cube/Faces"));
        subset.CreateElementTypeAttr().Set(UsdGeomTokens->face);
        subset.CreateIndicesAttr().Set(VtIntArray { 0 });
        stageviz::RenderEngine viewport(stageviz::RenderEngine::ContextMode::Current);
        viewport.setStage(stage);
        viewport.setCamera(camera);
        viewport.setSettings(settings);
        viewport.setSize(GfVec2i(96, 96));
        viewport.setViewport(GfVec4d(0, 0, 96, 96));
        viewport.setSelectionColor(QColor(255, 200, 0));
        QOpenGLFramebufferObjectFormat framebufferFormat;
        framebufferFormat.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
        QOpenGLFramebufferObject framebuffer(96, 96, framebufferFormat);
        const auto draw = [&](const QList<SdfPath>& paths) {
            viewport.setSelected(paths);
            require(framebuffer.bind(), "bind viewport selection framebuffer");
            require(viewport.renderToCurrentFramebuffer(), "render viewport selection");
            const QImage result = framebuffer.toImage();
            framebuffer.release();
            return result;
        };
        const QImage parentImage = draw({ SdfPath("/Cube") });
        require(draw({ subset.GetPath() }) == parentImage,
                "viewport projects selected subset to the same whole-object outline as its parent");
        require(draw({}) != parentImage, "whole-object selection has a visible viewport outline");
        viewport.reset();
    }
    context.doneCurrent();
}

void
renderResourceSharingApi()
{
    require(QCoreApplication::testAttribute(Qt::AA_ShareOpenGLContexts), "application enables shared GL contexts");
    const auto stage = UsdStage::CreateInMemory();
    UsdGeomCube::Define(stage, SdfPath("/Cube"));
    stageviz::RenderEngine first(stageviz::RenderEngine::ContextMode::Offscreen);
    stageviz::RenderEngine second(stageviz::RenderEngine::ContextMode::Offscreen);
    const auto draw = [&](stageviz::RenderEngine& engine) {
        engine.setStage(stage);
        engine.setSize(GfVec2i(64, 64));
        engine.setViewport(GfVec4d(0, 0, 64, 64));
        require(!engine.renderImage().isNull(), "render with a shared resource device");
        return engine.renderStats();
    };
    const auto a = draw(first);
    const auto b = draw(second);
    require(a.count("stagevizResourceDomain") && a.count("stagevizResourceRegistry"),
            "resource identities are observable");
    require(a.find("stagevizResourceDomain")->second == b.find("stagevizResourceDomain")->second
                && a.find("stagevizResourceRegistry")->second == b.find("stagevizResourceRegistry")->second,
            "independent render indices share one Hgi and Storm registry");
    first.reset();
    const auto replacement = draw(first);
    require(replacement.find("stagevizResourceRegistry")->second == b.find("stagevizResourceRegistry")->second,
            "replacing an index preserves the live shared registry");

    QSemaphore entered, release;
    auto* worker = QThread::create([&]() {
        require(first.tryWithRenderDevice(nullptr,
                                          [&]() {
                                              entered.release();
                                              release.acquire();
                                          }),
                "worker acquires resource ownership");
    });
    worker->start();
    require(entered.tryAcquire(1, 10000), "worker holds shared resource ownership");
    bool painted = false;
    QElapsedTimer timer;
    timer.start();
    const bool acquired = second.tryWithRenderDevice(nullptr, [&]() { painted = true; });
    const qint64 elapsed = timer.elapsed();
    release.release();
    require(worker->wait(10000), "resource worker exits");
    delete worker;
    require(!acquired && !painted && elapsed < 100, "busy preview leaves the viewport paint unblocked");
    require(second.tryWithRenderDevice(nullptr, [&]() { painted = true; }) && painted,
            "viewport retries successfully after preview completion");
}

void
materialHandoffApi()
{
    QOpenGLContext context;
    require(context.create(), "create material handoff GL context");
    QOffscreenSurface surface;
    surface.setFormat(context.format());
    surface.create();
    require(surface.isValid() && context.makeCurrent(&surface), "activate material handoff context");
    const auto stage = UsdStage::CreateInMemory();
    auto cube = UsdGeomMesh::Define(stage, SdfPath("/Model/Cube"));
    cube.CreatePointsAttr(
        VtValue(VtVec3fArray { GfVec3f(-1, -1, -1), GfVec3f(1, -1, -1), GfVec3f(1, 1, -1), GfVec3f(-1, 1, -1),
                               GfVec3f(-1, -1, 1), GfVec3f(1, -1, 1), GfVec3f(1, 1, 1), GfVec3f(-1, 1, 1) }));
    cube.CreateFaceVertexCountsAttr(VtValue(VtIntArray(6, 4)));
    cube.CreateFaceVertexIndicesAttr(
        VtValue(VtIntArray { 0, 3, 2, 1, 4, 5, 6, 7, 0, 4, 7, 3, 1, 2, 6, 5, 3, 7, 6, 2, 0, 1, 5, 4 }));
    cube.CreateSubdivisionSchemeAttr(VtValue(UsdGeomTokens->none));
    cube.CreateExtentAttr(VtValue(VtVec3fArray { GfVec3f(-1), GfVec3f(1) }));
    const auto paint = [&](const char* name, const GfVec3f& color) {
        const SdfPath path(std::string("/Model/Materials/") + name);
        auto material = UsdShadeMaterial::Define(stage, path);
        auto shader = UsdShadeShader::Define(stage, path.AppendChild(TfToken("Surface")));
        shader.CreateIdAttr(VtValue(TfToken("ND_standard_surface_surfaceshader")));
        shader.CreateInput(TfToken("base"), SdfValueTypeNames->Float).Set(0.f);
        shader.CreateInput(TfToken("specular"), SdfValueTypeNames->Float).Set(0.f);
        shader.CreateInput(TfToken("emission"), SdfValueTypeNames->Float).Set(1.f);
        shader.CreateInput(TfToken("emission_color"), SdfValueTypeNames->Color3f).Set(color);
        material.CreateSurfaceOutput(TfToken("mtlx"))
            .ConnectToSource(shader.CreateOutput(TfToken("out"), SdfValueTypeNames->Token));
        return material;
    };
    const auto red = paint("Red", GfVec3f(1, 0, 0));
    const auto blue = paint("Blue", GfVec3f(0, 0, 1));
    auto binding = UsdShadeMaterialBindingAPI::Apply(cube.GetPrim());
    binding.Bind(red);
    GfCamera camera;
    GfMatrix4d view(1);
    view.SetLookAt(GfVec3d(0, 0, 5), GfVec3d(0), GfVec3d(0, 1, 0));
    camera.SetTransform(view.GetInverse());
    camera.SetPerspectiveFromAspectRatioAndFieldOfView(1, 45, GfCamera::FOVVertical);
    stageviz::RenderEngine engine(stageviz::RenderEngine::ContextMode::Current);
    engine.setStage(stage);
    engine.setCamera(camera);
    engine.setSize(GfVec2i(64, 64));
    engine.setViewport(GfVec4d(0, 0, 64, 64));
    engine.setProgressiveMaterialsEnabled(true);
    stageviz::RenderEngine::Settings settings;
    settings.sceneLightsEnabled = false;
    settings.defaultDomeLightEnabled = false;
    engine.setSettings(settings);
    QOpenGLFramebufferObjectFormat format;
    format.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
    QOpenGLFramebufferObject framebuffer(64, 64, format);
    const auto drawImage = [&]() {
        require(framebuffer.bind() && engine.renderToCurrentFramebuffer(true), "render material handoff frame");
        const QImage result = framebuffer.toImage();
        framebuffer.release();
        return result;
    };
    const auto draw = [&]() { return drawImage().pixelColor(32, 32); };
    for (int i = 0; i < 8; ++i)
        draw();
    const QColor before = draw();
    require(before.red() > before.blue() + 100, "initial material is visibly red");
    const QImage unselected = drawImage();
    engine.setSelectionColor(QColor(255, 0, 255));
    engine.setSecondarySelectionColor(QColor(255, 0, 255));
    engine.setSelected({ cube.GetPath() });
    const QImage selected = drawImage();
    require(selected != unselected, "MaterialX selection presents an outline on demand");
    engine.setSelected({});
    require(drawImage() == unselected, "clearing MaterialX selection restores the original image");
    QFile trace(qEnvironmentVariable("STAGEVIZ_PERF_LOG"));
    require(trace.open(QIODevice::ReadOnly), "read the MaterialX render trace");
    require(!trace.readAll().contains("\"phase\":\"selection.warmup\""),
            "MaterialX selection never warms up a speculative full-scene pass");
    for (const auto& axis : { UsdGeomTokens->z, UsdGeomTokens->y, UsdGeomTokens->z }) {
        require(UsdGeomSetStageUpAxis(stage, axis), "author stage up-axis metadata");
        require(draw() == before && engine.pendingMaterialCount() == 0,
                "the first frame after an up-axis change retains prepared material shading");
    }
    binding.Bind(blue);
    require(binding.ComputeBoundMaterial().GetPath() == blue.GetPath(), "USD already contains the new binding");
    const QColor handoff = draw();
    require(handoff == before, "first reassignment frame retains old shading without a blank pass");
    for (int i = 0; i < 8; ++i)
        draw();
    const QColor after = draw();
    require(after.blue() > after.red() + 100 && engine.pendingMaterialCount() == 0,
            "new blue material completes the handoff");
    require(stage->GetPrimAtPath(SdfPath("/Model")).SetActive(false), "deactivate model and its own materials");
    const QColor hidden = draw();
    engine.setProgressiveMaterialsEnabled(false);
    require(stage->GetPrimAtPath(SdfPath("/Model")).SetActive(true), "reactivate model and its own materials");
    engine.setProgressiveMaterialsEnabled(true);
    require(draw() == hidden, "reactivation stays hidden instead of showing an unshaded fallback");
    for (int i = 0; i < 8; ++i)
        draw();
    require(draw() == after && engine.pendingMaterialCount() == 0,
            "model-owned materials restore without stale shading");
    // Keep material definitions live while the complete mesh population is
    // removed. This exercises the prepared restoration batch rather than
    // conflating it with material-network reconstruction.
    for (int cycle = 0; cycle < 3; ++cycle) {
        require(stage->GetPrimAtPath(SdfPath("/Model/Cube")).SetActive(false),
                "deactivate complete warm mesh population");
        draw();
        require(stage->GetPrimAtPath(SdfPath("/Model/Cube")).SetActive(true),
                "reactivate complete warm mesh population");
        for (int frame = 0; frame < 4; ++frame) {
            const QColor restored = draw();
            require(restored == hidden || restored == after, "warm restoration never presents fallback shading");
        }
        require(draw() == after && !engine.pendingMaterialCount(), "warm restoration converges to the same material");
    }
    require(UsdGeomSetStageUpAxis(stage, UsdGeomTokens->y), "change up axis alongside a material edit");
    const UsdShadeMaterialBindingAPI restoredBinding(stage->GetPrimAtPath(SdfPath("/Model/Cube")));
    const auto restoredRed = UsdShadeMaterial::Get(stage, SdfPath("/Model/Materials/Red"));
    require(restoredBinding.Bind(restoredRed), "change the material before Hydra processes the up-axis edit");
    for (int i = 0; i < 8; ++i)
        draw();
    require(draw() == before && !engine.pendingMaterialCount(),
            "an up-axis edit does not swallow pending material edits");
    engine.reset();
}

void
shaderFunctionCacheApi()
{
    HgiShaderFunctionDesc desc;
    desc.shaderStage = HgiShaderStageCompute;
    desc.computeDescriptor.localSize = GfVec3i(1);
    desc.shaderCode = "void main() {}";
    auto other = desc;
    other.debugName = "another label";
    require(stageviz::ShaderCacheHgi::equivalent(desc, other), "labels do not change compiled shader identity");
    HgiShaderFunctionAddBuffer(&other, "data", "float", 0, HgiBindingTypePointer);
    require(!stageviz::ShaderCacheHgi::equivalent(desc, other), "buffer declarations affect shader identity");
    other = desc;
    HgiShaderFunctionAddTexture(&desc, "image", 0);
    HgiShaderFunctionAddTexture(&other, "image", 1);
    require(!stageviz::ShaderCacheHgi::equivalent(desc, other), "texture binding slots affect shader identity");
    desc.textures.clear();
    other = desc;
    other.shaderCodeDeclarations = "#define VARIANT 1";
    require(!stageviz::ShaderCacheHgi::equivalent(desc, other), "source declarations affect shader identity");
    other = desc;
    other.shaderCode = "void main() { uint variant = 1; }";
    require(!stageviz::ShaderCacheHgi::equivalent(desc, other), "source content affects shader identity");

    QOpenGLContext context;
    require(context.create(), "create shader cache GL context");
    QOffscreenSurface surface;
    surface.setFormat(context.format());
    surface.create();
    require(surface.isValid() && context.makeCurrent(&surface), "activate shader cache context");
    auto backend = Hgi::CreatePlatformDefaultHgi();
    require(bool(backend), "create shader cache backend");
    const auto count = [](const VtDictionary& stats, const char* key) {
        return stats.find(key)->second.Get<uint64_t>();
    };
    {
        stageviz::ShaderCacheHgi cache(backend.get(), { 2, 16 * 1024 * 1024, 120 });
        auto first = cache.CreateShaderFunction(desc);
        require(first && first->IsValid(), "compile cache fixture shader");
        auto second = cache.CreateShaderFunction(desc);
        require(second == first, "identical live shaders share their immutable compiled function");
        const auto readiness = cache.activeFunctions();
        require(readiness.size() == 1 && cache.containsFunctions(readiness),
                "readiness records identify shared live functions without duplicate leases");
        const auto retained = first;
        cache.DestroyShaderFunction(&first);
        require(!first && second->IsValid(), "one client cannot destroy another client's shader");
        cache.DestroyShaderFunction(&second);
        require(count(cache.statistics(), "shaderCacheIdleFunctions") == 1, "last release retains an idle shader");
        require(cache.containsFunctions(readiness), "idle retained functions remain ready without pinning");
        first = cache.CreateShaderFunction(desc);
        require(first == retained && count(cache.statistics(), "shaderCacheCompilations") == 1,
                "reuse after release bypasses backend compilation");
        cache.DestroyShaderFunction(&first);
        for (int i = 0; i < 4; ++i) {
            const std::string source = "void main() { uint variant = " + std::to_string(i) + "; }";
            other = desc;
            other.shaderCode = source.c_str();
            auto handle = cache.CreateShaderFunction(other);
            require(handle && handle->IsValid(), "compile distinct eviction fixture shader");
            cache.DestroyShaderFunction(&handle);
        }
        require(count(cache.statistics(), "shaderCacheIdleFunctions") == 2
                    && count(cache.statistics(), "shaderCacheEvictions") >= 3,
                "least recently used idle functions obey the entry limit");
        require(!cache.containsFunctions(readiness), "eviction invalidates recorded shader readiness");
        first = cache.CreateShaderFunction(desc);
        require(!cache.containsFunctions(readiness), "recompilation never revives an expired function identity");
        const auto renewed = cache.activeFunctions();
        require(cache.containsFunctions(renewed), "readiness can recover after earlier unrelated evictions");
        cache.DestroyShaderFunction(&first);
        require(count(cache.statistics(), "shaderCacheIdleFunctions") == 2,
                "readiness records do not extend the bounded idle cache");
    }
    for (const auto limits :
         { stageviz::ShaderCacheHgi::Limits { 8, 1, 120 }, stageviz::ShaderCacheHgi::Limits { 8, 1024 * 1024, 0 } }) {
        stageviz::ShaderCacheHgi cache(backend.get(), limits);
        auto handle = cache.CreateShaderFunction(desc);
        require(handle && handle->IsValid(), "compile byte/age eviction fixture");
        cache.trim();
        require(handle->IsValid() && !count(cache.statistics(), "shaderCacheEvictions"),
                "retention limits never evict a leased shader");
        cache.DestroyShaderFunction(&handle);
        require(!count(cache.statistics(), "shaderCacheIdleFunctions")
                    && count(cache.statistics(), "shaderCacheEvictions") == 1,
                "idle retention obeys byte and age limits");
    }
    if (backend->GetAPIName() == HgiTokens->OpenGL) {
        stageviz::ShaderCacheHgi cache(backend.get(), { 0, 0, 120, 1, 16 * 1024 * 1024 });
        auto function = cache.CreateShaderFunction(desc);
        require(function && function->IsValid(), "compile program cache fixture");
        const auto identity = cache.activeFunctions();
        HgiShaderProgramDesc programDesc;
        programDesc.shaderFunctions = { function };
        auto first = cache.CreateShaderProgram(programDesc);
        require(first && first->IsValid(), "link the first OpenGL program");
        auto concurrent = cache.CreateShaderProgram(programDesc);
        require(concurrent && concurrent->IsValid() && concurrent != first,
                "simultaneous clients keep independent GL program state");
        cache.DestroyShaderProgram(&concurrent);
        const auto linked = first;
        cache.DestroyShaderProgram(&first);
        cache.DestroyShaderFunction(&function);
        require(count(cache.statistics(), "shaderCacheIdlePrograms") == 1
                    && count(cache.statistics(), "shaderCacheProgramEvictions") == 1
                    && cache.containsFunctions(identity),
                "idle GL program retention is bounded and keeps its shader alive");
        function = cache.CreateShaderFunction(desc);
        programDesc.shaderFunctions = { function };
        programDesc.debugName = "same compiled stages";
        first = cache.CreateShaderProgram(programDesc);
        require(first == linked && count(cache.statistics(), "shaderCacheProgramHits") == 1
                    && count(cache.statistics(), "shaderCacheProgramLinks") == 2,
                "reusing an idle linked program bypasses the backend linker");
        cache.DestroyShaderProgram(&first);
        cache.DestroyShaderFunction(&function);
    }
    backend->GarbageCollect();
}

void
renderPrimitiveSelectionApi()
{
    QSurfaceFormat format;
    format.setDepthBufferSize(24);
    format.setStencilBufferSize(8);
    QOpenGLContext context;
    context.setFormat(format);
    require(context.create(), "create primitive selection context");
    QOffscreenSurface surface;
    surface.setFormat(context.format());
    surface.create();
    require(surface.isValid() && context.makeCurrent(&surface), "activate primitive selection context");
    {
        QOpenGLFramebufferObjectFormat framebufferFormat;
        framebufferFormat.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
        QOpenGLFramebufferObject framebuffer(128, 128, framebufferFormat);
        for (const char* type : { "Cone", "Cube", "Sphere", "Cylinder", "Capsule" }) {
            const auto stage = UsdStage::CreateInMemory();
            UsdGeomXform::Define(stage, SdfPath("/Group"));
            stage->DefinePrim(SdfPath("/Group/Shape"), TfToken(type));
            stageviz::RenderEngine viewport(stageviz::RenderEngine::ContextMode::Current);
            viewport.setStage(stage);
            GfCamera camera;
            GfMatrix4d view(1.);
            view.SetLookAt(GfVec3d(4, 3, 6), GfVec3d(0), GfVec3d(0, 1, 0));
            camera.SetTransform(view.GetInverse());
            camera.SetPerspectiveFromAspectRatioAndFieldOfView(1., 45., GfCamera::FOVVertical);
            camera.SetClippingRange(GfRange1f(.1f, 100.f));
            viewport.setCamera(camera);
            viewport.setSize(GfVec2i(128));
            viewport.setViewport(GfVec4d(0, 0, 128, 128));
            viewport.setSelectionColor(QColor(255, 200, 0));
            const auto draw = [&](const QList<SdfPath>& paths) {
                viewport.setSelected(paths);
                require(framebuffer.bind(), "bind primitive selection framebuffer");
                for (int i = 0; i < 3; ++i)
                    require(viewport.renderToCurrentFramebuffer(), "render primitive selection");
                const QImage image = framebuffer.toImage();
                framebuffer.release();
                return image;
            };
            const auto orangePixels = [](const QImage& image) {
                int count = 0;
                for (int y = 0; y < image.height(); ++y) {
                    for (int x = 0; x < image.width(); ++x) {
                        const QColor color = image.pixelColor(x, y);
                        count += color.red() > 200 && color.green() > 100 && color.green() < 230 && color.blue() < 60;
                    }
                }
                return count;
            };
            require(orangePixels(draw({})) == 0, "unselected primitive has no selection outline");
            const QImage parent = draw({ SdfPath("/Group") });
            require(orangePixels(parent) > 8, "parent selection outlines every analytic primitive type");
            require(draw({ SdfPath("/Group/Shape") }) == parent,
                    "direct and parent selection outline the same analytic primitive");
            viewport.reset();
        }
    }
    context.doneCurrent();
}

void
renderCpuDisplayImageApi()
{
    const QColor picked = QColor::fromRgbF(0.5f, 0.25f, 0.75f, 0.4f);
    const auto rec709 = stageviz::renderingColorFromSrgb(picked, stageviz::RenderingSpace::LinearRec709);
    const auto acescg = stageviz::renderingColorFromSrgb(picked, stageviz::RenderingSpace::ACEScg);
    require(std::abs(rec709[0] - 0.214041f) < 0.00001f && rec709[3] == picked.alphaF(),
            "sRGB picker color is decoded and alpha is preserved");
    require(std::abs(acescg[0] - rec709[0]) > 0.01f && acescg[3] == picked.alphaF(),
            "an ACEScg renderer receives the picker color in the declared gamut");

    QImage linear(3, 1, QImage::Format_RGBA32FPx4_Premultiplied);
    auto* row = reinterpret_cast<float*>(linear.scanLine(0));
    const float pixels[] = { 2, 2, 2, 1, 4, 4, 4, 1, 8, 8, 8, 1 };
    std::copy(std::begin(pixels), std::end(pixels), row);
    stageviz::ColorManagementSettings settings;
    for (const QString& view : stageviz::colorManagementViews())
        if (view.contains("ACES") && view.contains("SDR"))
            settings.view = view;
    require(settings.view.contains("ACES"), "find the configured ACES SDR view");
    const auto aces = stageviz::colorManagementImage(linear, settings);
    require(!aces.isNull(), "convert HDR highlights through the CPU ACES display path");
    require(qRed(aces.pixel(0, 0)) < qRed(aces.pixel(1, 0)) && qRed(aces.pixel(1, 0)) < qRed(aces.pixel(2, 0)),
            "ACES rolls off three distinct scene-linear HDR highlights");

    settings.view = "Raw";
    settings.exposure = -3.0f;
    const auto raw = stageviz::colorManagementImage(linear, settings);
    require(!raw.isNull(), "convert exposure-adjusted HDR highlights in Raw");
    require(qRed(raw.pixel(0, 0)) == 64 && qRed(raw.pixel(1, 0)) == 128 && qRed(raw.pixel(2, 0)) == 255,
            "exposure is applied before quantization and Raw bypasses the OCIO view");
    settings.gamma = 2.0f;
    const auto gamma = stageviz::colorManagementImage(linear, settings);
    require(!gamma.isNull() && qRed(gamma.pixel(0, 0)) == 128 && qRed(gamma.pixel(1, 0)) == 180
                && qRed(gamma.pixel(2, 0)) == 255,
            "viewing gamma follows exposure and keeps the final highlight range");
    require(std::equal(std::begin(pixels), std::end(pixels), row), "display conversion leaves the float source intact");
}

void
renderColorManagementApi(bool useOpenGL)
{
    namespace OCIO = OCIO_NAMESPACE;
    QOpenGLContext context;
    if (useOpenGL) {
        auto format = context.format();
        format.setVersion(4, 5);
        format.setProfile(QSurfaceFormat::CoreProfile);
        context.setFormat(format);
    }
    require(context.create(), "create color transform context");
    QOffscreenSurface surface;
    surface.setFormat(context.format());
    surface.create();
    require(surface.isValid() && context.makeCurrent(&surface), "activate color transform context");
    {
        HgiUniquePtr hgi = useOpenGL ? HgiUniquePtr(new HgiGL()) : Hgi::CreatePlatformDefaultHgi();
        require(bool(hgi), "create color transform Hgi");
        hgi->StartFrame();
        // Include negatives, HDR values, alpha coverage and a neutral gray.
        const std::vector<float> pixels { .18f, .18f, .18f, 1, 0,     0,   0,   1, 1,    1,     1,   1,
                                          4,    .5f,  .02f, 1, -.01f, .1f, .5f, 1, .09f, .045f, .2f, .5f };
        const QImage linear(reinterpret_cast<const uchar*>(pixels.data()), 6, 1,
                            QImage::Format_RGBA32FPx4_Premultiplied);
        HgiTextureDesc desc;
        desc.debugName = "Color regression input";
        desc.dimensions = GfVec3i(6, 1, 1);
        desc.format = HgiFormatFloat32Vec4;
        desc.usage = HgiTextureUsageBitsShaderRead | HgiTextureUsageBitsColorTarget;
        desc.pixelsByteSize = pixels.size() * sizeof(float);
        desc.initialData = pixels.data();
        auto input = hgi->CreateTexture(desc);
        desc.initialData = nullptr;
        auto output = hgi->CreateTexture(desc);
        require(bool(input) && bool(output), "allocate color regression textures");
        {
            stageviz::ColorTransform transform(hgi.get());
            const auto config = OCIO::Config::CreateFromBuiltinConfig(
                stageviz::colorManagementConfig().toUtf8().constData());
            for (const QString& view : stageviz::colorManagementViews()) {
                for (const auto& space : {
                         std::pair { stageviz::RenderingSpace::LinearRec709, "Linear Rec.709 (sRGB)" },
                         std::pair { stageviz::RenderingSpace::ACEScg, "ACEScg" },
                     }) {
                    for (const auto& adjustment : { std::pair<float, float>(0, 1), { 1, 1 }, { -1, 1.5f } }) {
                        stageviz::ColorManagementSettings settings;
                        settings.view = view;
                        settings.renderingSpace = space.first;
                        settings.exposure = adjustment.first;
                        settings.gamma = adjustment.second;
                        require(transform.prepare(settings, desc.format), "prepare OCIO GPU processor");
                        transform.draw(input, output, settings);
                        std::vector<float> actual(pixels.size(), -99);
                        HgiTextureGpuToCpuOp read;
                        read.gpuSourceTexture = output;
                        read.cpuDestinationBuffer = actual.data();
                        read.destinationBufferByteSize = actual.size() * sizeof(float);
                        auto blit = hgi->CreateBlitCmds();
                        blit->CopyTextureGpuToCpu(read);
                        hgi->SubmitCmds(blit.get(), HgiSubmitWaitTypeWaitUntilCompleted);
                        const QImage cpuDisplay = stageviz::colorManagementImage(linear, settings);
                        require(!cpuDisplay.isNull(), "convert the same float image on the CPU");
                        OCIO::ConstCPUProcessorRcPtr cpu;
                        if (view != "Raw") {
                            auto display = OCIO::DisplayViewTransform::Create();
                            display->setSrc(space.second);
                            display->setDisplay("sRGB - Display");
                            display->setView(view.toUtf8().constData());
                            cpu = config->getProcessor(display)->getDefaultCPUProcessor();
                        }
                        for (size_t i = 0; i < pixels.size(); i += 4) {
                            const float alpha = pixels[i + 3];
                            float expected[4] { pixels[i] / alpha, pixels[i + 1] / alpha, pixels[i + 2] / alpha,
                                                alpha };
                            for (int c = 0; c < 3; ++c)
                                expected[c] *= std::exp2(settings.exposure);
                            if (cpu)
                                cpu->applyRGBA(expected);
                            for (int c = 0; c < 3; ++c) {
                                const float value = expected[c];
                                expected[c] = std::copysign(std::pow(std::abs(value), 1.0f / settings.gamma), value)
                                              * alpha;
                                require(std::isfinite(actual[i + c]) && std::abs(actual[i + c] - expected[c]) < .003f,
                                        "OCIO GPU agrees with CPU reference for SDR/HDR/negative/alpha values");
                                require(std::abs(cpuDisplay.constBits()[i + c]
                                                 - qRound(255.0f * std::clamp(actual[i + c], 0.0f, alpha)))
                                            <= 1,
                                        "CPU IPR bytes agree with quantized viewport RGB");
                            }
                            require(std::abs(actual[i + 3] - alpha) < .00001f, "display transform preserves alpha");
                        }
                    }
                }
            }
        }
        hgi->DestroyTexture(&input);
        hgi->DestroyTexture(&output);
        hgi->EndFrame();
    }
    context.doneCurrent();
}

void
renderDisplayModeWarmupApi()
{
    const auto warmupCount = []() {
        QFile trace(qEnvironmentVariable("STAGEVIZ_PERF_LOG"));
        require(trace.open(QIODevice::ReadOnly), "display mode initialization trace exists");
        int count = 0;
        for (const QByteArray& line : trace.readAll().split('\n'))
            count += QJsonDocument::fromJson(line).object().value("phase").toString()
                     == "viewport.display_modes.warmup";
        return count;
    };
    QOpenGLContext context;
    require(context.create(), "create display mode context");
    QOffscreenSurface surface;
    surface.setFormat(context.format());
    surface.create();
    require(surface.isValid() && context.makeCurrent(&surface), "activate display mode context");
    {
        QOpenGLFramebufferObjectFormat format;
        format.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
        QOpenGLFramebufferObject framebuffer(128, 128, format);
        const auto stage = UsdStage::CreateInMemory();
        UsdGeomCube::Define(stage, SdfPath("/Cube"));
        stageviz::RenderEngine viewport(stageviz::RenderEngine::ContextMode::Current);
        viewport.setStage(stage);
        GfCamera camera;
        GfMatrix4d view(1.);
        view.SetLookAt(GfVec3d(4, 3, 8), GfVec3d(0), GfVec3d(0, 1, 0));
        camera.SetTransform(view.GetInverse());
        camera.SetPerspectiveFromAspectRatioAndFieldOfView(1., 45., GfCamera::FOVVertical);
        camera.SetClippingRange(GfRange1f(.1f, 100.f));
        viewport.setCamera(camera);
        viewport.setSize(GfVec2i(128));
        viewport.setViewport(GfVec4d(0, 0, 128, 128));
        auto settings = viewport.settings();
        settings.ambientOcclusion.enabled = false;
        viewport.setSettings(settings);
        const auto draw = [&](UsdImagingGLDrawMode mode) {
            auto current = viewport.settings();
            current.drawMode = mode;
            viewport.setSettings(current);
            require(framebuffer.bind(), "bind display mode framebuffer");
            TfErrorMark mark;
            for (int i = 0; i < 3; ++i)
                require(viewport.renderToCurrentFramebuffer(), "render requested display mode");
            require(mark.IsClean(), "display mode warmup renders without USD errors");
            require(viewport.settings().drawMode == mode, "hidden preparation preserves requested display mode");
            const QImage image = framebuffer.toImage();
            framebuffer.release();
            return image;
        };
        const QImage shaded = draw(UsdImagingGLDrawMode::DRAW_SHADED_SMOOTH);
        require(warmupCount() == 1, "both display modes warm once before first switch");
        const QImage wireframe = draw(UsdImagingGLDrawMode::DRAW_WIREFRAME_ON_SURFACE);
        require(wireframe != shaded, "wireframe switch changes the displayed image");
        require(warmupCount() == 1, "first wireframe switch reuses warmed display modes");
        require(draw(UsdImagingGLDrawMode::DRAW_SHADED_SMOOTH) == shaded,
                "returning to shaded restores the image without a hidden wireframe frame");
        require(warmupCount() == 1, "ordinary redraw and mode switches do not repeat warmup");
        settings.complexity = 1.1;
        viewport.setSettings(settings);
        draw(UsdImagingGLDrawMode::DRAW_SHADED_SMOOTH);
        require(warmupCount() == 2, "quality changes prepare both new representations once");
        draw(UsdImagingGLDrawMode::DRAW_WIREFRAME_ON_SURFACE);
        require(warmupCount() == 2, "wireframe at the new quality is already prepared");
        UsdGeomCube::Define(stage, SdfPath("/Other"));
        draw(UsdImagingGLDrawMode::DRAW_SHADED_SMOOTH);
        require(warmupCount() == 3, "new geometry refreshes display mode preparation once");
        UsdGeomXformable(stage->GetPrimAtPath(SdfPath("/Other"))).AddTranslateOp().Set(GfVec3d(.1, 0, 0));
        draw(UsdImagingGLDrawMode::DRAW_SHADED_SMOOTH);
        require(warmupCount() == 3, "ordinary transform edits reuse prepared representations");
        const auto auxiliary = UsdStage::CreateInMemory();
        UsdGeomXform::Define(auxiliary, SdfPath("/Display"));
        const auto helper = UsdGeomCube::Define(auxiliary, SdfPath("/Display/Helper"));
        UsdGeomXformable(helper).AddTranslateOp().Set(GfVec3d(3, 0, 0));
        viewport.setAuxiliaryStage(auxiliary);
        const QImage shadedWithHelper = draw(UsdImagingGLDrawMode::DRAW_SHADED_SMOOTH);
        const int withHelper = warmupCount();
        require(withHelper > 3, "support geometry prepares its display modes before switching");
        draw(UsdImagingGLDrawMode::DRAW_WIREFRAME_ON_SURFACE);
        require(warmupCount() == withHelper, "support geometry also reuses warmed display modes");
        require(draw(UsdImagingGLDrawMode::DRAW_SHADED_SMOOTH) == shadedWithHelper,
                "hidden support geometry preparation preserves the presented image");
        viewport.setMask({ SdfPath("/Cube") });
        const QImage isolatedShaded = draw(UsdImagingGLDrawMode::DRAW_SHADED_SMOOTH);
        require(draw(UsdImagingGLDrawMode::DRAW_WIREFRAME_ON_SURFACE) != isolatedShaded,
                "isolated geometry supports the prepared wireframe representation");
        viewport.setMask({ SdfPath("/Other") });
        draw(UsdImagingGLDrawMode::DRAW_SHADED_SMOOTH);
        require(warmupCount() == withHelper, "mask changes reuse full-scene GPU preparation");
        viewport.setMask({});
        require(draw(UsdImagingGLDrawMode::DRAW_SHADED_SMOOTH) == shadedWithHelper,
                "clearing isolation restores the cached full-scene image");
        require(warmupCount() == withHelper, "clearing isolation retains full-scene preparation");
        viewport.setMask({ SdfPath("/Cube") });
        draw(UsdImagingGLDrawMode::DRAW_SHADED_SMOOTH);
        UsdGeomCube::Define(stage, SdfPath("/AddedWhileIsolated"));
        viewport.setMask({ SdfPath("/AddedWhileIsolated") });
        draw(UsdImagingGLDrawMode::DRAW_SHADED_SMOOTH);
        require(warmupCount() == withHelper + 1, "new source geometry invalidates shared preparation");
        draw(UsdImagingGLDrawMode::DRAW_WIREFRAME_ON_SURFACE);
        require(warmupCount() == withHelper + 1, "new isolated geometry prepares both representations once");
        viewport.setMask({});
        draw(UsdImagingGLDrawMode::DRAW_SHADED_SMOOTH);
        require(warmupCount() == withHelper + 2, "restoring an edited full scene refreshes its preparation");
        viewport.reset();
    }
    context.doneCurrent();
}

void
renderCoincidentSelectionApi()
{
    const auto traceCounts = []() {
        QFile trace(qEnvironmentVariable("STAGEVIZ_PERF_LOG"));
        require(trace.open(QIODevice::ReadOnly), "selection initialization trace exists");
        std::pair<int, int> counts { 0, 0 };
        for (const QByteArray& line : trace.readAll().split('\n')) {
            if (line.isEmpty())
                continue;
            const QString phase = QJsonDocument::fromJson(line).object().value("phase").toString();
            counts.first += phase.startsWith("selection.") && phase.endsWith(".create");
            counts.second += phase == "selection.warmup";
        }
        return counts;
    };
    QOpenGLContext context;
    require(context.create(), "create coincident selection context");
    QOffscreenSurface surface;
    surface.setFormat(context.format());
    surface.create();
    require(surface.isValid() && context.makeCurrent(&surface), "activate coincident selection context");
    {
        QOpenGLFramebufferObjectFormat format;
        format.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
        QOpenGLFramebufferObject framebuffer(128, 128, format);
        const auto asset = UsdStage::CreateInMemory();
        UsdGeomXform::Define(asset, SdfPath("/Shape"));
        UsdGeomCube::Define(asset, SdfPath("/Shape/Body"));
        for (bool instanced : { false, true }) {
            const auto stage = UsdStage::CreateInMemory();
            for (const char* name : { "/A", "/B" }) {
                const auto prim = UsdGeomXform::Define(stage, SdfPath(name)).GetPrim();
                prim.GetReferences().AddReference(asset->GetRootLayer()->GetIdentifier(), SdfPath("/Shape"));
                prim.SetInstanceable(instanced);
            }
            stageviz::RenderEngine viewport(stageviz::RenderEngine::ContextMode::Current);
            viewport.setStage(stage);
            GfCamera camera;
            GfMatrix4d view(1.);
            view.SetLookAt(GfVec3d(0, 0, 8), GfVec3d(0), GfVec3d(0, 1, 0));
            camera.SetTransform(view.GetInverse());
            camera.SetPerspectiveFromAspectRatioAndFieldOfView(1., 45., GfCamera::FOVVertical);
            camera.SetClippingRange(GfRange1f(.1f, 100.f));
            viewport.setCamera(camera);
            viewport.setSize(GfVec2i(128));
            viewport.setViewport(GfVec4d(0, 0, 128, 128));
            viewport.setSelectionColor(QColor(255, 0, 255));
            viewport.setSecondarySelectionColor(QColor(255, 0, 255));
            const auto draw = [&](const QList<SdfPath>& paths, bool occluded = false) {
                viewport.setSelected(paths);
                require(framebuffer.bind(), "bind coincident selection framebuffer");
                TfErrorMark mark;
                for (int i = 0; i < 3; ++i)
                    require(viewport.renderToCurrentFramebuffer(), "render coincident selection");
                for (const auto& error : mark)
                    std::cerr << "RENDER ERROR " << error.GetCommentary() << '\n';
                require(mark.IsClean(), "coincident selection renders without USD errors");
                QImage image = framebuffer.toImage();
                framebuffer.release();
                int count = 0;
                for (int y = 0; y < image.height(); ++y) {
                    for (int x = 0; x < image.width(); ++x) {
                        const QColor color = image.pixelColor(x, y);
                        count += occluded ? color.red() > color.green() + 40 && color.blue() > color.green() + 40
                                                && color.red() < color.green() + 180
                                          : color.red() > 220 && color.green() < 70 && color.blue() > 220;
                    }
                }
                return count;
            };
            require(draw({}) == 0, "unselected warmup produces no outline");
            const auto initialized = traceCounts();
            require(initialized.first > 0 && initialized.second > 0, "selection resources warm before any selection");
            require(draw({}) == 0 && traceCounts() == initialized, "idle redraw does not repeat selection warmup");
            require(draw({ SdfPath("/A/Body") }) > 20, "first coincident mesh or instance proxy stays outlined");
            require(traceCounts() == initialized, "first selection reuses initialized resources and pipelines");
            require(draw({ SdfPath("/B/Body") }) > 20, "second coincident mesh or instance proxy stays outlined");
            require(traceCounts() == initialized, "next selection reuses initialized resources and pipelines");
            require(draw({ SdfPath("/A"), SdfPath("/B") }) > 20, "coincident parent selection stays outlined");
            const auto translation = UsdGeomXformable(stage->GetPrimAtPath(SdfPath("/A"))).AddTranslateOp();
            translation.Set(GfVec3d(0, 0, -3));
            require(draw({ SdfPath("/A/Body") }) == 0, "occluded outline does not use the bright visible color");
            require(draw({ SdfPath("/A/Body") }, true) > 20, "occluded mesh or instance retains a dim outline");
            translation.Set(GfVec3d(2, 0, -3));
            require(draw({ SdfPath("/A/Body") }) > 20, "partially exposed selection retains bright edges");
            require(draw({ SdfPath("/A/Body") }, true) > 20, "partially occluded selection retains dim edges");
            UsdGeomImageable(stage->GetPrimAtPath(SdfPath("/B"))).MakeInvisible();
            require(draw({ SdfPath("/A/Body") }) > 20, "removing an occluder restores the outline");
            require(draw({ SdfPath("/B/Body") }) == 0, "invisible selected geometry stays hidden");
            require(draw({ SdfPath("/B/Body") }, true) == 0, "USD-invisible geometry has no occluded outline");
            require(draw({}, true) == 0, "clearing selection removes occluded outlines");
            viewport.setSize(GfVec2i(96));
            viewport.setViewport(GfVec4d(0, 0, 96, 96));
            require(draw({ SdfPath("/A") }) > 20, "resizing reallocates selection buffers");
            viewport.reset();
        }
    }
    context.doneCurrent();
}

void
numericEditorApi()
{
    stageviz::SpinBox spin;
    spin.setLocale(QLocale::c());
    spin.setRange(-100., 100.);
    spin.setDecimals(2);
    spin.setValue(42.);
    auto* line = spin.findChild<QLineEdit*>();
    require(line && line->isReadOnly(), "numeric editor starts in scrub mode");
    require(spin.focusPolicy() == Qt::NoFocus && line->focusPolicy() == Qt::NoFocus,
            "scrubbing does not claim keyboard focus or tab stops");
    require(line->cursor().shape() == Qt::SizeHorCursor, "scrub mode advertises horizontal dragging");
    QKeyEvent firstDigit(QEvent::ShortcutOverride, Qt::Key_7, Qt::NoModifier, "7");
    firstDigit.ignore();
    QApplication::sendEvent(line, &firstDigit);
    require(!firstDigit.isAccepted(), "digits remain application shortcuts outside explicit numeric editing");
    QKeyEvent scrubDigit(QEvent::KeyPress, Qt::Key_7, Qt::NoModifier, "7");
    QApplication::sendEvent(line, &scrubDigit);
    require(line->isReadOnly() && spin.value() == 42., "typing in scrub mode cannot start manual entry");
    QMouseEvent doubleClick(QEvent::MouseButtonDblClick, QPointF(10, 10), QPointF(10, 10), Qt::LeftButton,
                            Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(line, &doubleClick);
    require(spin.focusPolicy() == Qt::StrongFocus && line->focusPolicy() == Qt::StrongFocus,
            "double-click explicitly enables keyboard focus");
    for (const auto& key : { std::make_pair(Qt::Key_7, QString("7")), std::make_pair(Qt::Key_Period, QString(".")),
                             std::make_pair(Qt::Key_5, QString("5")) }) {
        QKeyEvent press(QEvent::KeyPress, key.first, Qt::NoModifier, key.second);
        QApplication::sendEvent(line, &press);
    }
    require(!line->isReadOnly() && qAbs(spin.value() - 7.5) < 1e-8, "typing replaces the double-clicked value");
    require(line->cursor().shape() == Qt::IBeamCursor, "direct entry uses the text cursor");
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(line, &enter);
    require(line->isReadOnly(), "Enter returns numeric editor to scrub mode");
    require(spin.focusPolicy() == Qt::NoFocus && line->focusPolicy() == Qt::NoFocus,
            "committing restores application keyboard focus policy");
    require(line->cursor().shape() == Qt::SizeHorCursor, "committing restores the scrub cursor");

    spin.setValue(42.);
    QApplication::sendEvent(line, &doubleClick);
    require(spin.isTextEditing() && line->selectedText() == line->text(), "double-click selects the complete value");
    for (QWidget* target : { static_cast<QWidget*>(line), static_cast<QWidget*>(&spin) }) {
        for (auto key : { Qt::Key_5, Qt::Key_A, Qt::Key_Delete }) {
            QKeyEvent shortcut(QEvent::ShortcutOverride, key, Qt::NoModifier);
            shortcut.ignore();
            QApplication::sendEvent(target, &shortcut);
            require(shortcut.isAccepted(), "direct entry keeps application shortcuts in the numeric editor");
        }
    }
    QKeyEvent five(QEvent::KeyPress, Qt::Key_5, Qt::NoModifier, "5");
    QApplication::sendEvent(line, &five);
    require(spin.value() == 5., "first digit replaces the double-clicked value");
    QApplication::sendEvent(line, &enter);
    QKeyEvent shortcut(QEvent::ShortcutOverride, Qt::Key_A, Qt::NoModifier, "a");
    shortcut.ignore();
    QApplication::sendEvent(line, &shortcut);
    require(!shortcut.isAccepted(), "unrelated application shortcuts remain available outside text editing");

    class ArrowSpinBox : public stageviz::SpinBox {
    public:
        using QDoubleSpinBox::initStyleOption;
    } arrows;
    arrows.setRange(-100000., 100000.);
    arrows.resize(180, 40);
    arrows.show();
    QCoreApplication::processEvents();
    QStyleOptionSpinBox option;
    arrows.initStyleOption(&option);
    const int repeatDelay = arrows.style()->styleHint(QStyle::SH_SpinBox_ClickAutoRepeatThreshold, &option, &arrows)
                            + 3 * arrows.style()->styleHint(QStyle::SH_SpinBox_ClickAutoRepeatRate, &option, &arrows)
                            + 100;
    for (const auto control : { QStyle::SC_SpinBoxUp, QStyle::SC_SpinBoxDown }) {
        const QPoint start = arrows.style()->subControlRect(QStyle::CC_SpinBox, &option, control, &arrows).center();
        for (const QPoint end : { start, start - QPoint(0, QApplication::startDragDistance() + 30) }) {
            arrows.setValue(0.);
            QMouseEvent press(QEvent::MouseButtonPress, start, arrows.mapToGlobal(start), Qt::LeftButton,
                              Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(&arrows, &press);
            require(arrows.value() == (control == QStyle::SC_SpinBoxUp ? arrows.singleStep() : -arrows.singleStep()),
                    "arrow press retains normal step adjustment");
            QMouseEvent move(QEvent::MouseMove, end, arrows.mapToGlobal(end), Qt::NoButton, Qt::LeftButton,
                             Qt::NoModifier);
            QApplication::sendEvent(&arrows, &move);
            const bool dragged = end != start;
            require(arrows.isScrubbing() == dragged, "dragging from either arrow starts value scrubbing");
            if (dragged) {
                const auto checkValue = [&](const QPoint& position) {
                    const QPoint delta = position - start;
                    const double expected = (delta.x() - delta.y()) * arrows.singleStep() * arrows.scrubSensitivity();
                    require(qAbs(arrows.value() - expected) < 1e-8, "arrow scrub follows pointer displacement");
                };
                checkValue(end);
                const double heldValue = arrows.value();
                QEventLoop held;
                QTimer::singleShot(repeatDelay, &held, &QEventLoop::quit);
                held.exec();
                require(arrows.value() == heldValue, "native repeat stops as soon as scrubbing takes over");
                for (const QPoint position : { end + QPoint(12, 0), end - QPoint(8, 0), end }) {
                    QMouseEvent drag(QEvent::MouseMove, position, arrows.mapToGlobal(position), Qt::NoButton,
                                     Qt::LeftButton, Qt::NoModifier);
                    QApplication::sendEvent(&arrows, &drag);
                    checkValue(position);
                }
            }
            QMouseEvent release(QEvent::MouseButtonRelease, end, arrows.mapToGlobal(end), Qt::LeftButton, Qt::NoButton,
                                Qt::NoModifier);
            QApplication::sendEvent(&arrows, &release);
            const double releasedValue = arrows.value();
            QEventLoop idle;
            QTimer::singleShot(repeatDelay, &idle, &QEventLoop::quit);
            idle.exec();
            require(arrows.value() == releasedValue, "arrow stepping stops after release, including a drag outside");
            require(!arrows.isScrubbing(), "release ends arrow scrubbing");
            require(!arrows.hasFocus() && !arrows.findChild<QLineEdit*>()->hasFocus(),
                    "arrow clicks and scrubs leave keyboard focus available to the application");
        }
    }
}

void
renderEngineHdriApi()
{
    const auto stage = UsdStage::CreateInMemory();
    const auto cube = UsdGeomCube::Define(stage, SdfPath("/Cube"));
    const auto material = UsdShadeMaterial::Define(stage, SdfPath("/Material"));
    auto shader = UsdShadeShader::Define(stage, SdfPath("/Material/Surface"));
    shader.CreateIdAttr(VtValue(TfToken("UsdPreviewSurface")));
    shader.CreateInput(TfToken("diffuseColor"), SdfValueTypeNames->Color3f).Set(GfVec3f(.8f, .02f, .01f));
    auto opacity = shader.CreateInput(TfToken("opacity"), SdfValueTypeNames->Float);
    material.CreateSurfaceOutput().ConnectToSource(shader.CreateOutput(TfToken("surface"), SdfValueTypeNames->Token));
    UsdShadeMaterialBindingAPI::Apply(cube.GetPrim()).Bind(material);
    const auto auxiliary = UsdStage::CreateInMemory();
    UsdGeomXform::Define(auxiliary, stageviz::paths::auxiliary::display);

    QSurfaceFormat format;
    format.setDepthBufferSize(24);
    QOpenGLContext context;
    context.setFormat(format);
    require(context.create(), "create HDRI viewport context");
    QOffscreenSurface surface;
    surface.setFormat(context.format());
    surface.create();
    require(context.makeCurrent(&surface), "activate HDRI viewport context");
    {
        stageviz::RenderEngine engine(stageviz::RenderEngine::ContextMode::Current);
        engine.setStage(stage);
        engine.setAuxiliaryStage(auxiliary);
        GfCamera camera;
        camera.SetTransform(GfMatrix4d(1).SetTranslate(GfVec3d(0, 0, 5)));
        camera.SetPerspectiveFromAspectRatioAndFieldOfView(1., 45., GfCamera::FOVVertical);
        camera.SetClippingRange(GfRange1f(.1f, 100.f));
        engine.setCamera(camera);
        engine.setSize(GfVec2i(96));
        engine.setViewport(GfVec4d(0, 0, 96, 96));
        stageviz::RenderEngine::Settings settings;
        settings.defaultDomeLightEnabled = true;
        settings.defaultCameraLightEnabled = true;
        QOpenGLFramebufferObjectFormat fboFormat;
        fboFormat.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
        QOpenGLFramebufferObject fbo(96, 96, fboFormat);
        for (float alpha : { 1.f, .5f, 0.f, 1.f }) {
            opacity.Set(alpha);
            for (bool background : { false, true }) {
                settings.domeLightCameraVisibility = background;
                engine.setSettings(settings);
                require(fbo.bind() && engine.renderToCurrentFramebuffer(), "render HDRI and opacity change");
                const QImage image = fbo.toImage();
                int redPixels = 0;
                for (int y = 24; y < 72; ++y) {
                    for (int x = 24; x < 72; ++x) {
                        const QColor color = image.pixelColor(x, y);
                        redPixels += color.red() > 25 && color.red() > 1.5 * color.green()
                                     && color.red() > 1.5 * color.blue();
                    }
                }
                require(alpha > 0 ? redPixels > 100 : redPixels == 0,
                        "helper presentation preserves opaque/translucent objects and zero opacity");
            }
        }
        const auto renderDome = [&](const QString& texture) {
            settings.defaultCameraLightEnabled = false;
            settings.domeLightTexture = texture;
            engine.setSettings(settings);
            require(fbo.bind() && engine.renderToCurrentFramebuffer(), "render dome texture override");
            return fbo.toImage();
        };
        const QImage defaultDome = renderDome(QString());
        require(renderDome(stageviz::renderresources::defaultDomeTexture()) == defaultDome,
                "empty viewport HDRI selects the HDx Stinson Beach texture");
        engine.reset();
    }
    context.doneCurrent();
}

void
propertyMaterialLightDropdownApi()
{
    auto* current = stageviz::session();
    require(current->newStage(), "new material/light dropdown fixture");
    const auto stage = current->stage();
    auto texture = UsdShadeShader::Define(stage, SdfPath("/Texture"));
    texture.CreateIdAttr(VtValue(TfToken("UsdUVTexture")));
    auto image = UsdShadeShader::Define(stage, SdfPath("/Image"));
    image.CreateIdAttr(VtValue(TfToken("ND_image_color3")));
    struct Choice {
        UsdAttribute attribute;
        QStringList expected;
    };
    QList<Choice> choices;
    for (const auto& name : { "wrapS", "wrapT" })
        choices.append({ texture.CreateInput(TfToken(name), SdfValueTypeNames->Token).GetAttr(),
                         { "black", "clamp", "repeat", "mirror", "useMetadata" } });
    choices.append({ texture.CreateInput(TfToken("sourceColorSpace"), SdfValueTypeNames->Token).GetAttr(),
                     { "raw", "sRGB", "auto" } });
    for (const auto& name : { "uaddressmode", "vaddressmode", "frameendaction" })
        choices.append({ image.CreateInput(TfToken(name), SdfValueTypeNames->String).GetAttr(),
                         { "constant", "clamp", "periodic", "mirror" } });
    choices.append({ image.CreateInput(TfToken("filtertype"), SdfValueTypeNames->String).GetAttr(),
                     { "closest", "linear", "cubic" } });
    for (const auto& choice : choices) {
        if (choice.attribute.GetTypeName() == SdfValueTypeNames->String)
            choice.attribute.Set(choice.expected.first().toStdString());
        else
            choice.attribute.Set(TfToken(choice.expected.first().toStdString()));
    }
    const auto dome = UsdLuxDomeLight_1::Define(stage, SdfPath("/Dome"));
    const auto filter = UsdLuxLightFilter::Define(stage, SdfPath("/Filter"));
    for (const auto& prim : { dome.GetPrim(), filter.GetPrim() }) {
        for (const auto& attribute : prim.GetAttributes()) {
            VtTokenArray allowed;
            if (attribute.GetMetadata(SdfFieldKeys->AllowedTokens, &allowed) && !allowed.empty()) {
                QStringList expected;
                for (const auto& value : allowed)
                    expected.append(QString::fromStdString(value.GetString()));
                choices.append({ attribute, expected });
            }
        }
    }
    texture.CreateInput(TfToken("label"), SdfValueTypeNames->String).Set(std::string("free text"));
    QThreadPool::globalInstance()->waitForDone();
    stageviz::PropertyTree tree;
    tree.updateStage(stage);
    for (const auto& choice : choices) {
        tree.updateSelection({ choice.attribute.GetPrimPath() });
        stageviz::PropertyItem* found = nullptr;
        QTreeWidgetItemIterator it(&tree);
        while (*it) {
            auto* item = dynamic_cast<stageviz::PropertyItem*>(*it);
            if (item && item->propertyPath() == choice.attribute.GetPath())
                found = item;
            ++it;
        }
        require(found && found->editor() == stageviz::PropertyItem::TokenEditor,
                "material and light enum attributes use dropdowns");
        for (const auto& value : choice.expected)
            require(found->editorOptions().contains(value), "dropdown contains the shader/schema enum value");
        std::cout << choice.attribute.GetPath() << ": " << found->editorOptions().join(", ").toStdString() << '\n';
    }
    tree.updateSelection({ texture.GetPath() });
    QTreeWidgetItemIterator it(&tree);
    while (*it) {
        auto* item = dynamic_cast<stageviz::PropertyItem*>(*it);
        if (item && item->propertyPath() == texture.GetPath().AppendProperty(TfToken("inputs:label")))
            require(item->editor() == stageviz::PropertyItem::TextEditor,
                    "unconstrained shader strings retain text editing");
        ++it;
    }
    tree.updateSelection({ image.GetPath() });
    tree.expandAll();
    tree.resize(640, 600);
    tree.show();
    auto* address = tree.findItems("inputs:uaddressmode", Qt::MatchExactly | Qt::MatchRecursive, 0).value(0);
    require(address, "find string-valued MaterialX address input");
    tree.setCurrentItem(address, stageviz::PropertyItem::Value);
    tree.editItem(address, stageviz::PropertyItem::Value);
    const auto drain = []() {
        for (int i = 0; i < 6; ++i) {
            QThreadPool::globalInstance()->waitForDone();
            QCoreApplication::sendPostedEvents(nullptr, 0);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
        }
    };
    drain();
    auto* combo = qobject_cast<QComboBox*>(tree.itemWidget(address, stageviz::PropertyItem::Value));
    require(combo && combo->findText("mirror") >= 0, "MaterialX string opens a dropdown");
    current->commandStack()->clear();
    combo->setCurrentText("mirror");
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(combo, &enter);
    drain();
    std::string value;
    const auto attr = image.GetInput(TfToken("uaddressmode")).GetAttr();
    require(attr.Get(&value) && value == "mirror", "dropdown preserves the MaterialX string type");
    current->commandStack()->undo();
    drain();
    require(attr.Get(&value) && value == "constant", "undo restores the MaterialX string choice");
    current->commandStack()->redo();
    drain();
    require(attr.Get(&value) && value == "mirror", "redo restores the MaterialX string choice");
}

void
colorChannelMenuApi()
{
    auto* current = stageviz::session();
    require(current->newStage(), "new color menu stage");
    const auto stage = current->stage();
    auto shader = UsdShadeShader::Define(stage, SdfPath("/Material/Surface"));
    shader.CreateIdAttr(VtValue(TfToken("UsdPreviewSurface")));
    const auto input = shader.CreateInput(TfToken("diffuseColor"), SdfValueTypeNames->Color3f);
    const GfVec3f initial(.2f, .4f, .6f);
    input.Set(initial);
    stageviz::MaterialEntry entry;
    entry.materialPath = SdfPath("/Material");
    entry.shaderPath = shader.GetPath();
    entry.shaderId = "UsdPreviewSurface";
    const auto drain = []() {
        for (int i = 0; i < 6; ++i) {
            QThreadPool::globalInstance()->waitForDone();
            QCoreApplication::sendPostedEvents(nullptr, 0);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
        }
    };
    for (bool material : { false, true }) {
        stageviz::PropertyTree properties;
        stageviz::MaterialTree materials;
        QTreeWidget* tree = material ? static_cast<QTreeWidget*>(&materials) : &properties;
        if (material) {
            materials.setMaterials({ entry });
            QObject::connect(&materials, &stageviz::MaterialTree::clearInputsRequested, &materials,
                             [current](const QList<SdfPath>& paths) {
                                 current->commandStack()->execute(
                                     new stageviz::Command(stageviz::clearAttributeValues(paths)));
                             });
        }
        else {
            properties.updateStage(stage);
            properties.updateSelection({ shader.GetPath() });
        }
        tree->resize(640, 800);
        tree->expandAll();
        tree->show();
        QApplication::setActiveWindow(tree);
        drain();
        auto parentRow = [&]() {
            QTreeWidgetItemIterator it(tree);
            while (*it) {
                auto* item = *it++;
                if (item->childCount() == 3 && item->child(0)->text(0) == "R"
                    && (material ? item->data(0, Qt::UserRole).toString()
                                       == QString::fromStdString(input.GetAttr().GetPath().GetString())
                                 : dynamic_cast<stageviz::PropertyItem*>(item)
                                       && static_cast<stageviz::PropertyItem*>(item)->propertyPath()
                                              == input.GetAttr().GetPath()))
                    return item;
            }
            return static_cast<QTreeWidgetItem*>(nullptr);
        };
        auto menuAction = [&](QTreeWidgetItem* row, const QString& desired, bool channel) {
            require(row, "color context row exists");
            tree->scrollToItem(row);
            bool found = false;
            bool safe = false;
            QTimer watchdog;
            watchdog.setSingleShot(true);
            QObject::connect(&watchdog, &QTimer::timeout, &watchdog, [&]() {
                for (auto* widget : QApplication::topLevelWidgets())
                    if (auto* menu = qobject_cast<QMenu*>(widget))
                        menu->close();
            });
            QTimer::singleShot(0, tree, [&]() {
                QMenu* menu = nullptr;
                for (auto* widget : QApplication::topLevelWidgets())
                    if (auto* candidate = qobject_cast<QMenu*>(widget); candidate && candidate->isVisible()) {
                        menu = candidate;
                        break;
                    }
                if (!menu)
                    return;
                QAction* action = nullptr;
                safe = true;
                for (auto* candidate : menu->actions()) {
                    if (candidate->text() == desired)
                        action = candidate;
                    if (channel
                        && (candidate->text() == "Clear value" || candidate->text() == "Default value"
                            || candidate->text() == "Clear" || candidate->text() == "Remove attribute"))
                        safe = false;
                }
                found = action && action->isEnabled();
                if (!found)
                    std::cerr << "Color menu action missing/disabled: " << desired.toStdString() << '\n';
                if (found && (desired.startsWith("Reset ") || desired == "Clear value")) {
                    menu->setActiveAction(action);
                    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
                    QApplication::sendEvent(menu, &enter);
                }
                else
                    menu->close();
            });
            watchdog.start(5000);
            const QPoint position(60, tree->visualItemRect(row).center().y());
            if (material)
                QMetaObject::invokeMethod(tree, "customContextMenuRequested", Qt::DirectConnection,
                                          Q_ARG(QPoint, position));
            else {
                QContextMenuEvent event(QContextMenuEvent::Mouse, position, tree->viewport()->mapToGlobal(position));
                QApplication::sendEvent(tree->viewport(), &event);
            }
            watchdog.stop();
            require(found && safe, "channel menus expose only component resets; parent exposes whole-value clear");
        };
        for (int channel = 0; channel < 3; ++channel) {
            current->commandStack()->clear();
            auto* parent = parentRow();
            require(parent, "color parent has RGB children");
            menuAction(parent->child(channel), QString("Reset %1").arg(parent->child(channel)->text(0)), true);
            drain();
            GfVec3f expected = initial;
            expected[channel] = .18f;
            GfVec3f value;
            require(input.Get(&value) && value == expected, "Reset R/G/B preserves the other channels");
            current->commandStack()->undo();
            drain();
            require(input.Get(&value) && value == initial, "channel menu reset is undoable");
            require(!current->commandStack()->canUndo(), "channel menu reset is one undo step");
            current->commandStack()->redo();
            drain();
            require(input.Get(&value) && value == expected, "channel menu reset is redoable");
            current->commandStack()->undo();
            drain();
        }
        menuAction(parentRow(), material ? "Clear value" : "Clear", false);
        if (material) {
            drain();
            require(!input.GetAttr().HasAuthoredValueOpinion(), "parent Clear Value removes the entire RGB value");
            require(bool(input.GetAttr()), "parent Clear Value retains the input slot");
            current->commandStack()->undo();
            drain();
            GfVec3f restored;
            require(input.Get(&restored) && restored == initial, "undo parent clear restores all RGB channels");
        }
    }
}

void
outlinerLightIconApi()
{
    auto* current = stageviz::session();
    require(current->newStage(), "new light icon stage");
    const auto stage = current->stage();
    const auto expected = QIcon(stageviz::ui()->icon(stageviz::UI::IconRole::Light)).pixmap(16, 16).toImage();
    require(!expected.isNull(), "Light icon is embedded in the application resources");
    QTreeWidget tree;
    for (const char* type :
         { "CylinderLight", "DiskLight", "DistantLight", "DomeLight", "DomeLight_1", "GeometryLight", "PortalLight",
           "RectLight", "SphereLight", "PluginLight", "LightFilter", "PluginLightFilter" }) {
        const SdfPath path(std::string("/") + type);
        const auto prim = stage->DefinePrim(path, TfToken(type));
        require(bool(prim), "define light icon fixture");
        stageviz::PrimItem item(&tree, stage, path);
        const auto icon = qvariant_cast<QIcon>(item.data(stageviz::PrimItem::Name, Qt::DecorationRole));
        const std::string message = std::string(type) + " uses the Light icon";
        require(icon.pixmap(16, 16).toImage() == expected, message.c_str());
    }
    for (const char* type : { "Mesh", "Volume" }) {
        const auto prim = stage->DefinePrim(SdfPath(std::string("/") + type), TfToken(type));
        prim.AddAppliedSchema(TfToken(std::string("Mesh") == type ? "MeshLightAPI" : "VolumeLightAPI"));
        stageviz::PrimItem item(&tree, stage, prim.GetPath());
        const auto icon = qvariant_cast<QIcon>(item.data(stageviz::PrimItem::Name, Qt::DecorationRole));
        require(icon.pixmap(16, 16).toImage() == expected, "API-schema lights use the Light icon");
    }
}

void
propertyNumericEntryApi()
{
    auto* current = stageviz::session();
    require(current->newStage(), "new property numeric entry stage");
    const auto stage = current->stage();
    const auto prim = stage->DefinePrim(SdfPath("/Asset"));
    const auto drain = []() {
        for (int i = 0; i < 6; ++i) {
            QThreadPool::globalInstance()->waitForDone();
            QCoreApplication::sendPostedEvents(nullptr, 0);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
        }
    };
    struct Fixture {
        SdfValueTypeName type;
        VtValue before;
        VtValue after;
    };
    const std::vector<Fixture> fixtures { { SdfValueTypeNames->Float, VtValue(1.f), VtValue(7.f) },
                                          { SdfValueTypeNames->Double, VtValue(1.), VtValue(7.) },
                                          { SdfValueTypeNames->Int, VtValue(1), VtValue(7) },
                                          { SdfValueTypeNames->Double3, VtValue(GfVec3d(1, 2, 3)),
                                            VtValue(GfVec3d(7, 2, 3)) } };
    for (const auto& fixture : fixtures) {
        const auto attr = prim.CreateAttribute(fixture.type.GetAsToken(), fixture.type);
        for (const auto key : { Qt::Key_Return, Qt::Key_Enter, Qt::Key_Tab }) {
            attr.Set(fixture.before);
            stageviz::PropertyTree tree;
            tree.updateStage(stage);
            tree.updateSelection({ prim.GetPath() });
            tree.resize(640, 600);
            tree.expandAll();
            tree.show();
            tree.activateWindow();
            QApplication::setActiveWindow(&tree);
            drain();
            stageviz::PropertyItem* row = nullptr;
            QTreeWidgetItemIterator it(&tree);
            while (*it) {
                auto* item = dynamic_cast<stageviz::PropertyItem*>(*it);
                if (item && item->propertyPath() == attr.GetPath()
                    && (fixture.type != SdfValueTypeNames->Double3 || tree.itemWidget(item, 1))) {
                    row = item;
                    break;
                }
                ++it;
            }
            require(row, "numeric property row exists");
            auto* unrelated = tree.topLevelItem(0);
            require(unrelated != row, "numeric entry starts with another row selected");
            const QPoint position(tree.columnWidth(0) - 6, tree.visualItemRect(unrelated).center().y());
            QMouseEvent press(QEvent::MouseButtonPress, QPointF(position),
                              QPointF(tree.viewport()->mapToGlobal(position)), Qt::LeftButton, Qt::LeftButton,
                              Qt::NoModifier);
            QApplication::sendEvent(tree.viewport(), &press);
            QMouseEvent release(QEvent::MouseButtonRelease, QPointF(position),
                                QPointF(tree.viewport()->mapToGlobal(position)), Qt::LeftButton, Qt::NoButton,
                                Qt::NoModifier);
            QApplication::sendEvent(tree.viewport(), &release);
            require(tree.selectedItems() == QList<QTreeWidgetItem*> { unrelated },
                    "row background selects a property row");
            tree.scrollToItem(row);
            auto* spin = qobject_cast<QAbstractSpinBox*>(tree.itemWidget(row, 1));
            require(spin, "numeric property exposes a persistent editor before the first double-click");
            auto* line = spin->findChild<QLineEdit*>();
            require(line, "numeric property has a line editor");
            QMouseEvent doubleClick(QEvent::MouseButtonDblClick, QPointF(10, 10), QPointF(10, 10), Qt::LeftButton,
                                    Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(line, &doubleClick);
            require(tree.selectedItems() == QList<QTreeWidgetItem*> { unrelated },
                    "numeric controls preserve the explicitly selected property row");
            line->selectAll();
            require(!line->isReadOnly(), "double-click enables numeric property typing");
            current->commandStack()->clear();
            QKeyEvent digit(QEvent::KeyPress, Qt::Key_7, Qt::KeypadModifier, "7");
            QApplication::sendEvent(line, &digit);
            if (key == Qt::Key_Tab)
                tree.setFocus();
            else {
                QKeyEvent enter(QEvent::KeyPress, key, key == Qt::Key_Enter ? Qt::KeypadModifier : Qt::NoModifier);
                QApplication::sendEvent(line, &enter);
            }
            drain();
            VtValue value;
            if (!attr.Get(&value) || value != fixture.after)
                std::cerr << "Property numeric entry type=" << fixture.type.GetAsToken().GetString()
                          << " key=" << int(key) << " actual=" << value << '\n';
            require(attr.Get(&value) && value == fixture.after, "numeric entry commits to USD");
            current->commandStack()->undo();
            drain();
            require(attr.Get(&value) && value == fixture.before, "undo restores typed numeric property");
            require(!current->commandStack()->canUndo(), "numeric entry creates exactly one undo step");
            current->commandStack()->redo();
            drain();
            require(attr.Get(&value) && value == fixture.after, "redo restores typed numeric property");
        }
    }
}

void
importOptionsPersistenceApi()
{
    const auto phase = qEnvironmentVariable("STAGEVIZ_TEST_IMPORT_OPTIONS_PHASE");
    if (phase.isEmpty()) {
        QTemporaryDir settings;
        require(settings.isValid(), "persistent import options settings directory");
        for (const auto& step : { QString("store"), QString("restore") }) {
            QProcess child;
            auto environment = QProcessEnvironment::systemEnvironment();
            environment.insert("STAGEVIZ_TEST_SETTINGS_DIR", settings.path());
            environment.insert("STAGEVIZ_TEST_IMPORT_OPTIONS_PHASE", step);
            child.setProcessEnvironment(environment);
            child.start(QCoreApplication::applicationFilePath(), { "import_options_persistence_api" });
            require(child.waitForStarted(10000) && child.waitForFinished(30000), "import preferences child finishes");
            const auto output = child.readAllStandardOutput() + child.readAllStandardError();
            if (child.exitStatus() != QProcess::NormalExit || child.exitCode() != 0)
                std::cerr << output.toStdString() << '\n';
            require(child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0,
                    "import options survive a real process restart");
        }
        return;
    }
    // Application normally appends the PID to isolate concurrent tests. These
    // two children deliberately share only their disposable preference store.
    const auto root = qEnvironmentVariable("STAGEVIZ_TEST_SETTINGS_DIR");
    require(!root.isEmpty(), "persistence child requires an isolated settings root");
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, QDir(root).filePath("shared"));
    stageviz::Viewer viewer;
    const auto output = stageviz::app()->pythonInterpreter()->executeScriptWithOutput(
        "import os,runpy\n"
        "_options_ns=runpy.run_path(os.path.join(os.environ['STAGEVIZ_TEST_PYTHON_DIR'],'testmultifileimports.py'))\n"
        "_options_test=_options_ns['MultiFileImportTest'](disposable=True)\n"
        "_options_test.snapshot=lambda label: None\n"
        "_options_test.setup()\n"
        "try:\n"
        "    _options_test.persistence(os.environ['STAGEVIZ_TEST_IMPORT_OPTIONS_PHASE'])\n"
        "finally:\n"
        "    _options_test.cleanup()\n"
        "print('IMPORT_OPTIONS_PERSISTENCE_OK')\n");
    if (!output.contains("IMPORT_OPTIONS_PERSISTENCE_OK"))
        std::cerr << output.toStdString() << '\n';
    require(output.contains("IMPORT_OPTIONS_PERSISTENCE_OK"), "persisted import options pass Python assertions");
}

void
compositionBatchPythonApi()
{
    stageviz::Viewer viewer;
    auto* app = static_cast<stageviz::Application*>(QCoreApplication::instance());
    const auto output = app->pythonInterpreter()->executeScriptWithOutput(
        "import os,runpy\n"
        "_batch_ns=runpy.run_path(os.path.join(os.environ['STAGEVIZ_TEST_PYTHON_DIR'],'testmultifileimports.py'))\n"
        "_batch_test=_batch_ns['MultiFileImportTest'](disposable=True)\n"
        // This offscreen case verifies bindings and USD/history state; live
        // screenshots remain part of the external MCP suite.
        "_batch_test.snapshot=lambda label: None\n"
        "_batch_test.setup()\n"
        "try:\n"
        "    _batch_test.plugins()\n"
        "    _batch_test.api()\n"
        "finally:\n"
        "    _batch_test.cleanup()\n"
        "print('COMPOSITION_BATCH_API_OK')\n");
    if (!output.contains("COMPOSITION_BATCH_API_OK"))
        std::cerr << output.toStdString() << '\n';
    require(output.contains("COMPOSITION_BATCH_API_OK"), "composition list bindings pass embedded Python assertions");
}

void
viewerDirectoryDropApi()
{
    class DropViewer : public stageviz::Viewer {
    public:
        using Viewer::dragEnterEvent;
        using Viewer::dropEvent;
    };
    QTemporaryDir directory;
    require(directory.isValid(), "directory drop fixture");
    auto* current = stageviz::session();
    DropViewer viewer;
    QEventLoop settled;
    QTimer::singleShot(100, &settled, &QEventLoop::quit);
    settled.exec();
    require(current->newStage(), "directory drop destination");
    const auto original = current->stage();
    const auto selected = current->selectionList()->paths();
    const QString folder = directory.filePath("hello.usd");
    require(QDir().mkpath(folder), "USD-named directory");
    const QString child = QDir(folder).filePath("hello.usd");
    auto fixture = UsdStage::CreateNew(child.toStdString());
    UsdGeomCube::Define(fixture, SdfPath("/Inner"));
    require(fixture->GetRootLayer()->Save(), "inner USD file");
    const auto enterAccepted = [&](const QList<QUrl>& urls) {
        QMimeData mime;
        mime.setUrls(urls);
        QDragEnterEvent event(QPoint(10, 10), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        viewer.dragEnterEvent(&event);
        return event.isAccepted();
    };
    require(enterAccepted({ QUrl::fromLocalFile(child) }), "file inside an extension-named folder is accepted");
    require(!enterAccepted({ QUrl::fromLocalFile(folder) }), "directory with USD extension is rejected");
    require(!enterAccepted({ QUrl::fromLocalFile(child), QUrl::fromLocalFile(folder) }),
            "mixed file/directory drops are rejected as a whole");
    require(!enterAccepted({ QUrl::fromLocalFile(directory.filePath("missing.usd")) }), "missing local drop rejected");
    require(enterAccepted({ QUrl("https://example.invalid/scene.usda") }),
            "remote USD drops keep their existing policy");
    bool menuShown = false;
    QTimer::singleShot(0, &viewer, [&]() {
        if (auto* menu = viewer.findChild<QMenu*>("fileDropMenu")) {
            menuShown = true;
            menu->close();
        }
    });
    QMimeData mime;
    mime.setUrls({ QUrl::fromLocalFile(folder) });
    QDropEvent event(QPointF(10, 10), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    viewer.dropEvent(&event);
    QCoreApplication::processEvents();
    require(!event.isAccepted() && !menuShown, "directory drop creates no Open/Merge menu");
    require(current->stage() == original && current->selectionList()->paths() == selected,
            "directory drop preserves document and selection");
}

void
viewerMultiFileDropApi()
{
    class DropViewer : public stageviz::Viewer {
    public:
        using Viewer::dragEnterEvent;
        using Viewer::dropEvent;
    };
    auto* current = stageviz::session();
    QTemporaryDir directory;
    require(directory.isValid(), "multi-file fixture directory");
    QList<QUrl> urls;
    for (int i = 0; i < 10; ++i) {
        const QString folder = directory.filePath(QString::number(i));
        require(QDir().mkpath(folder), "fixture asset directory");
        const QString file = QDir(folder).filePath("asset.usda");
        auto stage = UsdStage::CreateNew(file.toStdString());
        auto root = UsdGeomXform::Define(stage, SdfPath("/Model"));
        UsdGeomSphere::Define(stage, SdfPath("/Model/Shape" + std::to_string(i)));
        stage->SetDefaultPrim(root.GetPrim());
        require(stage->GetRootLayer()->Save(), "save dropped asset");
        urls.append(QUrl::fromLocalFile(file));
    }
    require(current->newStage(), "new drop fixture stage");
    DropViewer viewer;
    const auto roots = [&]() {
        std::vector<UsdPrim> result;
        for (const auto& prim : current->stage()->GetPseudoRoot().GetChildren())
            result.push_back(prim);
        return result;
    };
    const auto wait = [&]() {
        QElapsedTimer elapsed;
        elapsed.start();
        while (elapsed.elapsed() < 15000) {
            QCoreApplication::processEvents();
            if (current->primsUpdate() == stageviz::Session::PrimsUpdate::Immediate)
                return;
            QThread::msleep(1);
        }
        require(false, "file batch finishes within timeout");
    };
    const auto drop = [&](const QList<QUrl>& locations, const QString& actionName) {
        QEventLoop settled;
        QTimer::singleShot(100, &settled, &QEventLoop::quit);
        settled.exec();
        QMimeData mime;
        mime.setUrls(locations);
        QDragEnterEvent enter(QPoint(10, 10), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        viewer.dragEnterEvent(&enter);
        require(enter.isAccepted(), "supported multiple URLs accepted on drag enter");
        bool inspected = false;
        QTimer::singleShot(30, &viewer, [&]() {
            auto* menu = viewer.findChild<QMenu*>("fileDropMenu");
            require(menu && menu->isVisible(), "file drop action menu appears");
            auto* open = menu->findChild<QAction*>("dropOpen");
            require(open && open->isEnabled() == (locations.size() == 1), "Open is available only for one file");
            const bool nativeOnly = std::all_of(locations.cbegin(), locations.cend(), [](const QUrl& url) {
                return stageviz::fileformats::isNative(url.toLocalFile());
            });
            require(menu->findChild<QAction*>("dropMergeReference")->isEnabled() == nativeOnly
                        && menu->findChild<QAction*>("dropMergePayload")->isEnabled() == nativeOnly,
                    "persistent arc drop actions require native USD files");
            inspected = true;
            if (actionName.isEmpty()) {
                menu->close();
                return;
            }
            auto* action = menu->findChild<QAction*>(actionName);
            require(action && action->isEnabled(), "chosen drop merge action is enabled");
            menu->setActiveAction(action);
            const QPoint position = menu->actionGeometry(action).center();
            const QPoint global = menu->mapToGlobal(position);
            QMouseEvent press(QEvent::MouseButtonPress, QPointF(position), QPointF(global), Qt::LeftButton,
                              Qt::LeftButton, Qt::NoModifier);
            QMouseEvent release(QEvent::MouseButtonRelease, QPointF(position), QPointF(global), Qt::LeftButton,
                                Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(menu, &press);
            QApplication::sendEvent(menu, &release);
        });
        QDropEvent event(QPointF(10, 10), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        viewer.dropEvent(&event);
        require(inspected && event.isAccepted() == !actionName.isEmpty(), "drop acceptance follows menu choice");
        wait();
    };
    for (const QString& action : { QString("dropMergeStage"), QString("dropMergeFlattened"),
                                   QString("dropMergeReference"), QString("dropMergePayload") }) {
        require(current->newStage(), "reset drop destination");
        current->selectionList()->updatePaths({});
        current->commandStack()->clear();
        drop(urls, action);
        require(roots().size() == 11, "all ten assets create distinct roots beside World");
        for (int i = 0; i < 10; ++i) {
            const auto root = roots()[i + 1];
            require(bool(root.GetChild(TfToken("Shape" + std::to_string(i)))), "batch preserves input and undo order");
        }
        require(current->commandStack()->canUndo(), "one undo command exists for the batch");
        current->commandStack()->undo();
        wait();
        require(roots().size() == 1 && roots().front().GetPath() == SdfPath("/World")
                    && !current->commandStack()->canUndo(),
                "one undo removes all imported roots and generated containers");
        current->commandStack()->redo();
        wait();
        require(roots().size() == 11, "redo restores every imported file");
    }
    require(current->newStage(), "new cancelled drop stage");
    current->commandStack()->clear();
    drop(urls, QString());
    require(!current->commandStack()->canUndo() && roots().size() == 1,
            "cancelling a batch menu leaves the stage and history untouched");
    QMimeData unsupported;
    auto mixed = urls;
    mixed.append(QUrl::fromLocalFile(directory.filePath("unsupported.unknown")));
    unsupported.setUrls(mixed);
    QDragEnterEvent enter(QPoint(10, 10), Qt::CopyAction, &unsupported, Qt::LeftButton, Qt::NoModifier);
    viewer.dragEnterEvent(&enter);
    require(!enter.isAccepted(), "mixed unsupported batches are rejected as a whole");

    const bool nativeDialogsDisabled = QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs, true);
    for (const QString& name : { QString("fileMergeStage"), QString("fileMergeFlattened"),
                                 QString("fileMergeReference"), QString("fileMergePayload") }) {
        require(current->newStage(), "reset multiple-file dialog destination");
        current->selectionList()->updatePaths({ SdfPath("/World") });
        current->commandStack()->clear();
        bool inspected = false;
        QTimer::singleShot(0, &viewer, [&]() {
            auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            require(dialog && dialog->fileMode() == QFileDialog::ExistingFiles,
                    "all merge dialogs enable multiple existing files");
            QStringList quoted;
            for (const auto& url : urls)
                quoted.append(QString("\"%1\"").arg(url.toLocalFile()));
            auto* editor = dialog->findChild<QLineEdit*>("fileNameEdit");
            require(editor, "non-native file dialog has a filename editor");
            editor->setText(quoted.join(' '));
            inspected = true;
            QMetaObject::invokeMethod(dialog, "accept", Qt::QueuedConnection);
        });
        auto* action = viewer.findChild<QAction*>(name);
        require(action && action->isEnabled(), "merge menu action is available");
        action->trigger();
        require(inspected, "multiple-file dialog was inspected");
        wait();
        if (name == "fileMergeStage" || name == "fileMergeFlattened")
            require(roots().size() == 11, "multi-selection dialog merges every selected file");
        else {
            const auto target = current->stage()->GetPrimAtPath(SdfPath("/World"));
            for (int i = 0; i < 10; ++i)
                require(bool(target.GetChild(TfToken("Shape" + std::to_string(i)))),
                        "all references or payloads compose on the original selected target");
        }
        require(current->commandStack()->canUndo(), "dialog imports form one undo command");
        current->commandStack()->undo();
        wait();
        require(roots().size() == 1 && !current->commandStack()->canUndo(), "dialog batch undo restores the stage");
    }
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs, nativeDialogsDisabled);

    QStringList optionCalls, loaded;
    QList<int> loadedOptions;
    int requestedOptions = 7;
    bool serialized = true;
    stageviz::fileformats::Format format;
    format.name = "Batch test converter";
    format.extensions = { "svbatch" };
    format.settings = [&](const QString& file,
                          const QString& operation) -> std::optional<stageviz::fileformats::Format::Options> {
        require(operation == "merge", "batch conversions retain the merge operation");
        const QString name = QFileInfo(file).completeBaseName();
        optionCalls.append(name);
        const auto count = optionCalls.size();
        QDialog options(&viewer);
        QTimer::singleShot(60, &options, &QDialog::accept);
        options.exec();
        serialized = serialized && optionCalls.size() == count;
        if (name == "cancel")
            return std::nullopt;
        return stageviz::fileformats::Format::Options(requestedOptions);
    };
    format.loader = [&](const QString& file, const stageviz::fileformats::Format::Options& options) {
        const auto name = QFileInfo(file).completeBaseName();
        if (name == "bad")
            throw std::runtime_error("Synthetic conversion failure");
        loaded.append(name);
        loadedOptions.append(options.has_value() ? std::any_cast<int>(options) : 1);
        auto stage = UsdStage::CreateInMemory();
        auto sphere = UsdGeomSphere::Define(stage, SdfPath("/" + name.toStdString()));
        stage->SetDefaultPrim(sphere.GetPrim());
        return stage;
    };
    stageviz::fileformats::registerFormat(format);
    QList<QUrl> converted;
    for (const QString& name : { QString("first"), QString("cancel"), QString("bad"), QString("last") }) {
        QFile file(directory.filePath(name + ".svbatch"));
        require(file.open(QIODevice::WriteOnly), "create external batch fixture");
        file.write("synthetic");
        file.close();
        converted.append(QUrl::fromLocalFile(file.fileName()));
    }
    require(current->newStage(), "new adapter batch destination");
    current->selectionList()->updatePaths({});
    current->commandStack()->clear();
    drop({ converted.first() }, "dropMergeStage");
    require(optionCalls == QStringList { "first" } && loadedOptions == QList<int> { 7 },
            "single-file imports show settings and remember successful options");
    loaded.clear();
    loadedOptions.clear();
    require(current->newStage(), "reset silent adapter batch destination");
    current->selectionList()->updatePaths({});
    current->commandStack()->clear();
    drop(converted, "dropMergeStage");
    require(serialized && optionCalls == QStringList { "first" }, "multiple-file imports never open settings dialogs");
    require(loaded == QStringList({ "first", "cancel", "last" }) && loadedOptions == QList<int>({ 7, 7, 7 })
                && roots().size() == 4,
            "silent imports reuse saved options and continue after a conversion failure");
    current->commandStack()->undo();
    wait();
    require(!current->commandStack()->canUndo() && roots().size() == 1,
            "successful conversions share one history entry");
    requestedOptions = 9;
    drop({ converted[1] }, "dropMergeStage");
    require(!current->commandStack()->canUndo(), "cancelled single-file settings do not create an import command");
    drop({ converted[2] }, "dropMergeStage");
    require(!current->commandStack()->canUndo()
                && std::any_cast<int>(stageviz::fileformats::importOptions(format.name)) == 7,
            "cancelled and failed conversions preserve the last successful options");
    require(stageviz::fileformats::unregisterFormat(format.name), "release batch fixture converter");
}

void
propertyMatrixSummaryApi()
{
    auto* current = stageviz::session();
    require(current->newStage(), "new matrix summary fixture");
    const auto prim = current->stage()->DefinePrim(SdfPath("/Matrix"));
    const auto attr = prim.CreateAttribute(TfToken("matrix"), SdfValueTypeNames->Matrix4d);
    GfMatrix4d matrix(1.0);
    matrix[0][1] = -8.67361738e-19;
    matrix[0][2] = 1.23456789123;
    matrix[1][0] = 1.0e-9;
    matrix[1][2] = -1.0e-8;
    matrix[2][0] = 123456789.12345678;
    attr.Set(matrix);
    stageviz::PropertyTree tree;
    tree.updateStage(current->stage());
    tree.updateSelection({ prim.GetPath() });
    auto* item = tree.findItems("matrix", Qt::MatchExactly | Qt::MatchRecursive, 0).value(0);
    require(item && item->childCount() == 4, "matrix exposes four row summaries");
    require(item->child(0)->text(1) == "(1, 0, 1.23456789, 0)", "summary rounds like component editors");
    require(item->child(1)->text(1) == "(0, 1, -0.00000001, 0)",
            "summary removes signed zero but retains visible digits");
    require(!item->child(2)->text(1).contains('e'), "large summary values also use fixed notation");
    tree.expandAll();
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            auto* spin = qobject_cast<QDoubleSpinBox*>(tree.itemWidget(item->child(row)->child(column), 1));
            require(spin && spin->decimals() == 8, "matrix editor and summary use eight decimal places");
        }
    }
    GfMatrix4d after;
    require(attr.Get(&after) && after == matrix, "display rounding preserves full authored precision");
}

void
propertyRefreshLayoutApi()
{
    auto* session = stageviz::session();
    require(session->newStage(), "new property layout stage");
    const auto prim = UsdGeomCube::Define(session->stage(), SdfPath("/Cube")).GetPrim();
    const auto label = prim.CreateAttribute(TfToken("layoutLabel"), SdfValueTypeNames->String);
    const auto count = prim.CreateAttribute(TfToken("layoutCount"), SdfValueTypeNames->Int);
    const auto weights = prim.CreateAttribute(TfToken("layoutWeights"), SdfValueTypeNames->FloatArray);
    require(label.Set(std::string("original")) && count.Set(3) && weights.Set(VtFloatArray(32, 1.0f)),
            "author non-camera properties");

    stageviz::PropertyView view;
    view.resize(500, 300);
    view.show();
    auto* tree = view.findChild<stageviz::PropertyTree*>("propertyTree");
    auto* filter = view.findChild<QLineEdit*>("filter");
    require(tree && filter, "find the property tree and filter");
    const auto drain = [] {
        for (int i = 0; i < 6; ++i) {
            QThreadPool::globalInstance()->waitForDone();
            QCoreApplication::sendPostedEvents();
            QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
        }
    };
    const auto find = [&](const QString& name) {
        return tree->findItems(name, Qt::MatchExactly | Qt::MatchRecursive).value(0);
    };
    const auto edit = [&](const UsdAttribute& attr, const VtValue& value) {
        session->commandStack()->execute(
            new stageviz::Command(stageviz::setAttributeValues({ attr.GetPath() }, value)));
        drain();
    };

    session->commandStack()->execute(new stageviz::Command(stageviz::selectPaths({ prim.GetPath() })));
    drain();
    filter->setText("layout");
    auto* array = find("layoutWeights");
    auto* labelRow = find("layoutLabel");
    auto* countRow = find("layoutCount");
    auto* countEditor = countRow ? qobject_cast<QSpinBox*>(tree->itemWidget(countRow, 1)) : nullptr;
    require(array && labelRow && countEditor, "filter shows the array, text and integer entries");
    find("Attributes")->setExpanded(true);
    array->setExpanded(true);
    require(array->childCount() == 32, "visible array rows expand on demand");
    tree->setCurrentItem(array->child(10), 1);
    tree->doItemsLayout();
    tree->verticalScrollBar()->setValue(5);
    const int scroll = tree->verticalScrollBar()->value();
    require(scroll > 0, "fixture scrolls with the filter applied");
    const QPersistentModelIndex activeRow(tree->indexFromItem(array->child(10), 1));
    const QPersistentModelIndex labelIndex(tree->indexFromItem(labelRow, 1));

    edit(label, VtValue(std::string("refreshed")));
    edit(count, VtValue(7));
    edit(weights, VtValue(VtFloatArray(32, 2.0f)));
    require(labelIndex.isValid() && labelIndex.data().toString() == "refreshed" && countEditor->value() == 7
                && activeRow.isValid() && activeRow.data().toString() == "2",
            "value notices update non-camera rows and embedded editors in place");
    require(array->isExpanded() && tree->currentIndex() == activeRow && tree->verticalScrollBar()->value() == scroll,
            "value updates keep expansion, current cell and scroll position");

    edit(weights, VtValue(VtFloatArray(33, 3.0f)));
    array = find("layoutWeights");
    require(array && array->isExpanded() && array->childCount() == 33 && !array->isHidden()
                && tree->currentItem() == array->child(10) && tree->currentColumn() == 1
                && tree->verticalScrollBar()->value() == scroll,
            "structural refresh retains the layout after reapplying the filter");

    filter->setText("refreshed");
    require(!find("layoutLabel")->isHidden(), "filter can match a value");
    edit(label, VtValue(std::string("original")));
    require(find("layoutLabel")->isHidden(), "value update refreshes matching rows without changing the selection");
}

void
propertyPreviewCancellationApi()
{
    auto* current = stageviz::session();
    require(current->newStage(), "new property preview stage");
    const auto stage = current->stage();
    const auto prim = stage->DefinePrim(SdfPath("/Asset"));
    const auto attr = prim.CreateAttribute(TfToken("vector"), SdfValueTypeNames->Double3);
    attr.Set(GfVec3d(1, 2, 3));
    const auto alternate = SdfLayer::CreateAnonymous("alternate.usda");
    stage->GetRootLayer()->SetSubLayerPaths({ alternate->GetIdentifier() });
    stageviz::PropertyTree tree;
    tree.updateStage(stage);
    auto editor = [&]() {
        tree.updateSelection({ SdfPath("/Asset") });
        tree.expandAll();
        QTreeWidgetItemIterator it(&tree);
        while (*it) {
            auto* item = dynamic_cast<stageviz::PropertyItem*>(*it);
            if (item && item->propertyPath() == attr.GetPath())
                if (auto* spin = qobject_cast<stageviz::SpinBox*>(tree.itemWidget(item, stageviz::PropertyItem::Value)))
                    return spin;
            ++it;
        }
        return static_cast<stageviz::SpinBox*>(nullptr);
    };
    for (bool changeTarget : { false, true }) {
        auto* spin = editor();
        require(spin, "vector component editor exists");
        require(QMetaObject::invokeMethod(spin, "scrubStarted", Qt::DirectConnection), "start preview signal");
        require(QMetaObject::invokeMethod(spin, "scrubbed", Qt::DirectConnection, Q_ARG(double, 9.0)),
                "update preview signal");
        GfVec3d value;
        require(attr.Get(&value) && value != GfVec3d(1, 2, 3), "widget previews USD value");
        if (changeTarget)
            stage->SetEditTarget(alternate);
        tree.updateSelection({});
        require(attr.Get(&value) && value == GfVec3d(1, 2, 3), "rebuilding editor cancels preview in original layer");
        require(!alternate->GetAttributeAtPath(attr.GetPath()), "cancel never writes replacement edit layer");
    }
}

void
propertyAssetEditorApi()
{
    auto* current = stageviz::session();
    require(current->newStage(), "new property asset fixture");
    const auto dome = UsdLuxDomeLight::Define(current->stage(), SdfPath("/Dome"));
    const auto asset = dome.CreateTextureFileAttr(VtValue(SdfAssetPath("original.exr")));
    const auto format = dome.GetTextureFormatAttr();
    const auto sync = current->stage()->GetPrimAtPath(SdfPath("/Dome")).GetAttribute(TfToken("light:materialSyncMode"));
    const auto drain = []() {
        QElapsedTimer elapsed;
        elapsed.start();
        int settled = 0;
        while (settled < 6 && elapsed.elapsed() < 5000) {
            QCoreApplication::sendPostedEvents(nullptr, 0);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
            settled = QThreadPool::globalInstance()->waitForDone(10) ? settled + 1 : 0;
        }
        require(settled == 6, "asset editor workers settle while Qt events remain responsive");
    };
    drain();
    stageviz::PropertyTree tree;
    tree.updateStage(current->stage());
    tree.updateSelection({ SdfPath("/Dome") });
    tree.expandAll();
    tree.resize(640, 600);
    tree.show();
    drain();
    const auto find = [&](const SdfPath& path) -> stageviz::PropertyItem* {
        QTreeWidgetItemIterator it(&tree);
        while (*it) {
            auto* item = dynamic_cast<stageviz::PropertyItem*>(*it);
            if (item && item->propertyPath() == path)
                return item;
            ++it;
        }
        return nullptr;
    };
    auto* fileItem = find(asset.GetPath());
    require(fileItem && !fileItem->icon(stageviz::PropertyItem::Browse).isNull(), "asset attribute has an Open helper");
    require(fileItem->editor() == stageviz::PropertyItem::TextEditor, "asset text editor remains unchanged");
    for (const auto& attr : { format, sync }) {
        auto* item = find(attr.GetPath());
        VtTokenArray allowed;
        require(item && attr.GetMetadata(SdfFieldKeys->AllowedTokens, &allowed), "USD provides token choices");
        require(item->editor() == stageviz::PropertyItem::TokenEditor, "schema token attributes use dropdowns");
        for (const auto& token : allowed)
            require(item->editorOptions().contains(QString::fromStdString(token.GetString())),
                    "dropdown includes USD allowed token");
    }
    tree.setCurrentItem(find(format.GetPath()), stageviz::PropertyItem::Value);
    tree.editItem(find(format.GetPath()), stageviz::PropertyItem::Value);
    drain();
    auto* combo = qobject_cast<QComboBox*>(tree.itemWidget(find(format.GetPath()), stageviz::PropertyItem::Value));
    require(combo && combo->findText("angular") >= 0, "texture format opens the allowed-token dropdown");
    combo->setCurrentText("angular");
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(combo, &enter);
    drain();
    TfToken token;
    require(format.Get(&token) && token == TfToken("angular"), "dropdown choice authors the token");
    current->commandStack()->undo();
    drain();
    require(format.Get(&token) && token == TfToken("automatic"), "undo restores the previous token");
    current->commandStack()->redo();
    drain();
    require(format.Get(&token) && token == TfToken("angular"), "redo restores the dropdown choice");
    QTemporaryDir directory;
    const QString chosen = directory.filePath("chosen.exr");
    QFile file(chosen);
    require(file.open(QIODevice::WriteOnly), "create asset chooser fixture");
    file.close();
    const bool previousNative = QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, true);
    QSettings preferences(PROJECT_IDENTIFIER, PROJECT_NAME);
    const bool hadAssetDir = preferences.contains("assetDir");
    const QVariant previousAssetDir = preferences.value("assetDir");
    bool dialogSeen = false;
    const auto browse = [&](bool cancel) {
        QTimer watchdog;
        QElapsedTimer elapsed;
        elapsed.start();
        bool timedOut = false;
        QObject::connect(&watchdog, &QTimer::timeout, &tree, [&]() {
            if (elapsed.elapsed() < 5000)
                return;
            timedOut = true;
            for (auto* widget : QApplication::topLevelWidgets()) {
                if (auto* dialog = qobject_cast<QFileDialog*>(widget); dialog && dialog->isVisible())
                    dialog->reject();
            }
        });
        watchdog.start(100);
        QTimer chooserDriver;
        QObject::connect(&chooserDriver, &QTimer::timeout, &tree, [&]() {
            for (auto* widget : QApplication::topLevelWidgets()) {
                auto* dialog = qobject_cast<QFileDialog*>(widget);
                if (!dialog || !dialog->isVisible())
                    continue;
                dialogSeen = true;
                if (cancel || timedOut) {
                    dialog->reject();
                    continue;
                }
                // Construction/model loading may process events before the
                // chooser becomes visible. Keep polling rather than losing a
                // single timer callback during that work.
                auto* filename = dialog->findChild<QLineEdit*>("fileNameEdit");
                if (!filename)
                    continue;
                dialog->setDirectory(directory.path());
                filename->setText(chosen);
                QMetaObject::invokeMethod(dialog, "accept", Qt::QueuedConnection);
            }
        });
        chooserDriver.start(25);
        fileItem = find(asset.GetPath());
        require(fileItem, "reacquire the asset row after previous edits");
        tree.scrollToItem(fileItem);
        const QPoint position(tree.header()->sectionViewportPosition(stageviz::PropertyItem::Browse) + 16,
                              tree.visualItemRect(fileItem).center().y());
        QMouseEvent press(QEvent::MouseButtonPress, QPointF(position), QPointF(tree.viewport()->mapToGlobal(position)),
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(tree.viewport(), &press);
        QMouseEvent release(QEvent::MouseButtonRelease, QPointF(position),
                            QPointF(tree.viewport()->mapToGlobal(position)), Qt::LeftButton, Qt::NoButton,
                            Qt::NoModifier);
        QApplication::sendEvent(tree.viewport(), &release);
        chooserDriver.stop();
        watchdog.stop();
        drain();
        require(!timedOut, "file chooser automation completes without manual intervention");
    };
    current->commandStack()->clear();
    browse(true);
    SdfAssetPath value;
    require(dialogSeen && asset.Get(&value) && value.GetAssetPath() == "original.exr", "cancel preserves asset path");
    dialogSeen = false;
    browse(false);
    asset.Get(&value);
    if (!dialogSeen || value.GetAssetPath() != chosen.toStdString())
        std::cerr << "Asset chooser: dialog=" << dialogSeen << ", value=" << value.GetAssetPath()
                  << ", expected=" << chosen.toStdString() << '\n';
    require(dialogSeen && asset.Get(&value) && value.GetAssetPath() == chosen.toStdString(),
            "Open helper authors chosen asset");
    current->commandStack()->undo();
    drain();
    require(asset.Get(&value) && value.GetAssetPath() == "original.exr", "undo restores original asset path");
    current->commandStack()->redo();
    drain();
    require(asset.Get(&value) && value.GetAssetPath() == chosen.toStdString(), "redo restores chosen asset path");
    if (hadAssetDir)
        preferences.setValue("assetDir", previousAssetDir);
    else
        preferences.remove("assetDir");
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, previousNative);

    current->selectionList()->updatePaths({ SdfPath("/Dome") });
    stageviz::PropertyView view;
    view.resize(640, 600);
    view.show();
    drain();
    auto* embedded = view.findChild<stageviz::PropertyTree*>("propertyTree");
    require(embedded && embedded->columnCount() == 3, "Designer Property View preserves the Browse column");
    require(!embedded->isColumnHidden(stageviz::PropertyItem::Browse)
                && embedded->columnWidth(stageviz::PropertyItem::Browse) == 32,
            "Property View keeps the file helper column visible at its fixed width");
    stageviz::PropertyItem* embeddedFile = nullptr;
    QTreeWidgetItemIterator iterator(embedded);
    while (*iterator) {
        auto* item = dynamic_cast<stageviz::PropertyItem*>(*iterator);
        if (item && item->propertyPath() == asset.GetPath())
            embeddedFile = item;
        ++iterator;
    }
    require(embeddedFile && !embeddedFile->icon(stageviz::PropertyItem::Browse).isNull(),
            "embedded dome-light asset displays the Open icon");
    embedded->expandAll();
    embedded->scrollToItem(embeddedFile);
    embedded->setCurrentItem(embeddedFile, stageviz::PropertyItem::Value);
    embedded->editItem(embeddedFile, stageviz::PropertyItem::Value);
    drain();
    auto* editor = qobject_cast<QLineEdit*>(embedded->itemWidget(embeddedFile, stageviz::PropertyItem::Value));
    const int helperLeft = embedded->header()->sectionViewportPosition(stageviz::PropertyItem::Browse);
    require(editor && editor->isVisible() && editor->geometry().right() < helperLeft,
            "asset text editor leaves the Open helper visible");
}

void
materialNumericEditorApi()
{
    auto* current = stageviz::session();
    const auto drain = []() {
        for (int i = 0; i < 6; ++i) {
            QThreadPool::globalInstance()->waitForDone();
            QCoreApplication::sendPostedEvents(nullptr, 0);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
        }
    };
    struct Fixture {
        SdfValueTypeName type;
        VtValue initial;
        VtValue typed;
    };
    for (const auto& fixture :
         { Fixture { SdfValueTypeNames->Int, VtValue(1), VtValue(5) },
           Fixture { SdfValueTypeNames->Float2, VtValue(GfVec2f(1)), VtValue(GfVec2f(5, 1)) },
           Fixture { SdfValueTypeNames->Float3, VtValue(GfVec3f(1)), VtValue(GfVec3f(5, 1, 1)) },
           Fixture { SdfValueTypeNames->Float4, VtValue(GfVec4f(1)), VtValue(GfVec4f(5, 1, 1, 1)) } }) {
        require(current->newStage(), "new material numeric fixture");
        QList<stageviz::MaterialEntry> entries;
        QList<UsdAttribute> attributes;
        for (const auto& name : { "One", "Two" }) {
            stageviz::MaterialEntry entry;
            entry.materialPath = SdfPath(std::string("/Materials/") + name);
            entry.shaderPath = entry.materialPath.AppendChild(TfToken("Surface"));
            auto shader = UsdShadeShader::Define(current->stage(), entry.shaderPath);
            auto input = shader.CreateInput(TfToken("test"), fixture.type);
            input.Set(fixture.initial);
            attributes.append(input.GetAttr());
            stageviz::MaterialInputInfo info;
            info.parameter = "test";
            info.label = "Test";
            info.group = "Inputs";
            info.inputPath = input.GetAttr().GetPath();
            info.typeName = fixture.type;
            info.hasValue = true;
            info.value = fixture.initial;
            entry.inputs.insert("test", info);
            entries.append(entry);
        }
        drain();
        current->commandStack()->clear();
        stageviz::MaterialTree tree;
        tree.setMaterials(entries);
        tree.resize(640, 480);
        tree.expandAll();
        tree.show();
        drain();
        auto* selected = tree.topLevelItem(0);
        const QPoint rowPosition(tree.columnWidth(0) - 6, tree.visualItemRect(selected).center().y());
        QMouseEvent rowPress(QEvent::MouseButtonPress, QPointF(rowPosition),
                             QPointF(tree.viewport()->mapToGlobal(rowPosition)), Qt::LeftButton, Qt::LeftButton,
                             Qt::NoModifier);
        QApplication::sendEvent(tree.viewport(), &rowPress);
        QMouseEvent rowRelease(QEvent::MouseButtonRelease, QPointF(rowPosition),
                               QPointF(tree.viewport()->mapToGlobal(rowPosition)), Qt::LeftButton, Qt::NoButton,
                               Qt::NoModifier);
        QApplication::sendEvent(tree.viewport(), &rowRelease);
        require(tree.selectedItems() == QList<QTreeWidgetItem*> { selected }, "row background selects a material row");
        auto* item = tree.topLevelItem(0)->child(0);
        if (item->childCount())
            item = item->child(0);
        auto* spin = qobject_cast<stageviz::SpinBox*>(tree.itemWidget(item, 1));
        require(spin, "material numeric inputs use the shared SpinBox");
        auto* line = spin->findChild<QLineEdit*>();
        require(line && line->isReadOnly(), "material numeric input starts in scrub mode");
        QMouseEvent doubleClick(QEvent::MouseButtonDblClick, QPointF(10, 10), QPointF(10, 10), Qt::LeftButton,
                                Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(line, &doubleClick);
        require(tree.selectedItems() == QList<QTreeWidgetItem*> { selected },
                "material controls preserve the explicitly selected row");
        QKeyEvent shortcut(QEvent::ShortcutOverride, Qt::Key_5, Qt::NoModifier, "5");
        shortcut.ignore();
        QApplication::sendEvent(line, &shortcut);
        require(shortcut.isAccepted(), "material numeric entry claims application shortcuts");
        QKeyEvent five(QEvent::KeyPress, Qt::Key_5, Qt::NoModifier, "5");
        QApplication::sendEvent(line, &five);
        require(spin->value() == 5., "typing replaces the entire material component value");
        QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QApplication::sendEvent(line, &enter);
        drain();
        const auto authoredValuesEqual = [&](const VtValue& expected) {
            for (const auto& attribute : attributes) {
                VtValue value;
                if (!attribute.Get(&value) || value != expected)
                    return false;
            }
            return true;
        };
        require(authoredValuesEqual(fixture.typed),
                "numeric commit updates both materials and preserves other components");
        current->commandStack()->undo();
        drain();
        require(authoredValuesEqual(fixture.initial), "undo restores material numeric values");
        current->commandStack()->redo();
        drain();
        require(authoredValuesEqual(fixture.typed), "redo restores typed material numeric values");

        QMouseEvent press(QEvent::MouseButtonPress, QPointF(10, 10), QPointF(10, 10), Qt::LeftButton, Qt::LeftButton,
                          Qt::NoModifier);
        QApplication::sendEvent(line, &press);
        QMouseEvent move(QEvent::MouseMove, QPointF(40, 10), QPointF(40, 10), Qt::NoButton, Qt::LeftButton,
                         Qt::NoModifier);
        QApplication::sendEvent(line, &move);
        QMouseEvent release(QEvent::MouseButtonRelease, QPointF(40, 10), QPointF(40, 10), Qt::LeftButton, Qt::NoButton,
                            Qt::NoModifier);
        QApplication::sendEvent(line, &release);
        drain();
        if (!(spin->value() > 5. && !authoredValuesEqual(fixture.typed)))
            std::cerr << "Material numeric fixture " << fixture.type.GetAsToken().GetString()
                      << ": scrub value=" << spin->value() << ", text editing=" << spin->isTextEditing()
                      << ", USD unchanged=" << authoredValuesEqual(fixture.typed) << '\n';
        require(spin->value() > 5. && !authoredValuesEqual(fixture.typed), "scrub release commits the material edit");
        QApplication::sendEvent(line, &enter);
        drain();
        current->commandStack()->undo();
        drain();
        require(authoredValuesEqual(fixture.typed), "scrub release and editingFinished create one undoable edit");
    }
}

void
materialSwatchColorViewApi()
{
    auto* state = stageviz::session()->viewState();
    const QString originalView = state->colorView();
    const float originalExposure = state->exposure(), originalGamma = state->gamma();
    state->setColorView(QStringLiteral("Raw"));
    const auto stage = UsdStage::CreateInMemory();
    const SdfPath path("/Materials/HDR");
    const auto material = UsdShadeMaterial::Define(stage, path);
    auto shader = UsdShadeShader::Define(stage, path.AppendChild(TfToken("Surface")));
    shader.CreateIdAttr(VtValue(TfToken("UsdPreviewSurface")));
    shader.CreateInput(TfToken("diffuseColor"), SdfValueTypeNames->Color3f).Set(GfVec3f(0));
    shader.CreateInput(TfToken("emissiveColor"), SdfValueTypeNames->Color3f).Set(GfVec3f(4, .18f, .02f));
    material.CreateSurfaceOutput().ConnectToSource(shader.CreateOutput(TfToken("surface"), SdfValueTypeNames->Token));
    const auto cube = UsdGeomCube::Define(stage, SdfPath("/Cube"));
    UsdShadeMaterialBindingAPI::Apply(cube.GetPrim()).Bind(material);
    {
        stageviz::RenderEngine engine(stageviz::RenderEngine::ContextMode::Offscreen);
        engine.setStage(stage);
        engine.setSize(GfVec2i(64));
        GfCamera camera;
        GfMatrix4d view(1.);
        view.SetLookAt(GfVec3d(0, 0, 8), GfVec3d(0), GfVec3d(0, 1, 0));
        camera.SetTransform(view.GetInverse());
        camera.SetPerspectiveFromAspectRatioAndFieldOfView(1., 45., GfCamera::FOVVertical);
        engine.setCamera(camera);
        const QImage linear = engine.renderLinearImage();
        require(!linear.isNull() && linear.format() == QImage::Format_RGBA32FPx4_Premultiplied,
                "linear swatch capture retains floating point RGBA");
        const auto* center = reinterpret_cast<const float*>(linear.constScanLine(32)) + 32 * 4;
        require(center[0] > 1.0f && center[3] > .99f, "linear capture preserves HDR values above one");
        const QImage converted = stageviz::colorManagementImage(linear, QStringLiteral("Un-tone-mapped"));
        const QImage gpu = engine.renderImage();
        const QColor a = converted.pixelColor(32, 32), b = gpu.pixelColor(32, 32);
        require(std::abs(a.red() - b.red()) <= 2 && std::abs(a.green() - b.green()) <= 2
                    && std::abs(a.blue() - b.blue()) <= 2,
                "cached linear CPU conversion agrees with direct GPU display output");
    }
    const auto renderCount = []() {
        QFile trace(qEnvironmentVariable("STAGEVIZ_PERF_LOG"));
        require(trace.open(QIODevice::ReadOnly), "material render trace exists");
        int count = 0;
        for (const auto& line : trace.readAll().split('\n'))
            count += QJsonDocument::fromJson(line).object().value("phase").toString()
                     == "material.swatch.linear_render";
        return count;
    };
    stageviz::MaterialRenderer renderer;
    QImage image;
    QString error;
    int viewChanges = 0;
    QObject::connect(&renderer, &stageviz::MaterialRenderer::rendered, &renderer,
                     [&](const QString&, const QImage& value) { image = value; });
    QObject::connect(&renderer, &stageviz::MaterialRenderer::error, &renderer,
                     [&](const QString&, const QString& value) { error = value; });
    QObject::connect(&renderer, &stageviz::MaterialRenderer::colorViewChanged, &renderer, [&]() { ++viewChanges; });
    const auto request = [&]() {
        image = {};
        renderer.request(path, stage->GetRootLayer());
        QElapsedTimer timer;
        timer.start();
        while (image.isNull() && error.isEmpty() && timer.elapsed() < 60000) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
            QThread::msleep(1);
        }
        require(error.isEmpty() && !image.isNull(), "render color-managed material swatch");
    };
    request();
    const QImage raw = image;
    const int renders = renderCount();
    require(renders == 1, "one geometry render populates the swatch cache");
    for (int sweep = 0; sweep < 2; ++sweep) {
        for (const QString& colorView : state->colorViews()) {
            state->setColorView(colorView);
            request();
            require(renderCount() == renders, "view changes reuse the cached linear shaderball");
            require(image.pixelColor(0, 0).alpha() == 0, "view changes preserve transparent swatch background");
            if (colorView == "Raw")
                require(image == raw, "returning to Raw restores identical pixels without cumulative transforms");
            if (colorView == "ACES 1.0 - SDR Video")
                require(image != raw, "tone mapping updates the displayed swatch");
        }
    }
    const int changes = viewChanges;
    const QImage neutral = image;
    state->setExposure(3);
    state->setGamma(2);
    request();
    require(viewChanges == changes && image == neutral && renderCount() == renders,
            "viewport exposure and gamma do not affect material swatches");
    renderer.invalidate(path);
    renderer.syncAttribute(shader.GetInput(TfToken("emissiveColor")).GetAttr().GetPath(),
                           VtValue(GfVec3f(.02f, 4, .18f)));
    request();
    require(renderCount() == renders + 1 && image != neutral,
            "material edits invalidate the linear cache and rerender once");
    state->setColorView(QStringLiteral("ACES 1.0 - SDR Video"));
    request();
    require(renderCount() == renders + 1, "view conversion reuses the newly authored material image");
    state->setColorView(QStringLiteral("Raw"));
    renderer.invalidateNetwork(path, true);
    request();
    require(image == raw && renderCount() == renders + 1,
            "returning to an identical authored composition reuses its linear image");
    shader.GetInput(TfToken("emissiveColor")).Set(GfVec3f(.02f, .18f, 4));
    renderer.invalidateNetwork(path, true);
    request();
    require(image != raw && renderCount() == renders + 2, "new composition content renders once");
    shader.GetInput(TfToken("emissiveColor")).Set(GfVec3f(4, .18f, .02f));
    renderer.invalidateNetwork(path, true);
    request();
    require(image == raw && renderCount() == renders + 2,
            "switching back uses content rather than source-layer identity");
    renderer.invalidateNetwork(path);
    request();
    require(renderCount() == renders + 3, "explicit network invalidation discards cached compositions");
    state->setColorView(originalView);
    state->setExposure(originalExposure);
    state->setGamma(originalGamma);
}

void
materialRawColorSpaceApi()
{
    QTemporaryDir directory;
    require(directory.isValid(), "create synthetic raw texture fixture");
    const QString texture = directory.filePath("data.png");
    QImage pixels(8, 8, QImage::Format_RGBA8888);
    pixels.fill(QColor(128, 128, 128));
    require(pixels.save(texture), "save synthetic data texture");
    const auto stage = UsdStage::CreateInMemory();
    for (const char* space : { "raw", "none", "srgb_texture" }) {
        const SdfPath path(std::string("/Materials/") + space);
        const auto material = UsdShadeMaterial::Define(stage, path);
        auto image = UsdShadeShader::Define(stage, path.AppendChild(TfToken("Image")));
        image.CreateIdAttr(VtValue(TfToken("ND_image_color3")));
        const auto file = image.CreateInput(TfToken("file"), SdfValueTypeNames->Asset);
        file.Set(SdfAssetPath(texture.toStdString()));
        file.GetAttr().SetColorSpace(TfToken(space));
        auto surface = UsdShadeShader::Define(stage, path.AppendChild(TfToken("Surface")));
        surface.CreateIdAttr(VtValue(TfToken("ND_standard_surface_surfaceshader")));
        surface.CreateInput(TfToken("base"), SdfValueTypeNames->Float).Set(0.0f);
        surface.CreateInput(TfToken("specular"), SdfValueTypeNames->Float).Set(0.0f);
        surface.CreateInput(TfToken("emission"), SdfValueTypeNames->Float).Set(1.0f);
        surface.CreateInput(TfToken("emission_color"), SdfValueTypeNames->Color3f)
            .ConnectToSource(image.CreateOutput(TfToken("out"), SdfValueTypeNames->Color3f));
        material.CreateSurfaceOutput(TfToken("mtlx"))
            .ConnectToSource(surface.CreateOutput(TfToken("out"), SdfValueTypeNames->Token));
    }
    std::string authored;
    stage->GetRootLayer()->ExportToString(&authored);
    auto* state = stageviz::session()->viewState();
    const QString originalView = state->colorView();
    state->setColorView(QStringLiteral("Raw"));
    std::ostringstream warnings;
    auto* previous = std::cerr.rdbuf(warnings.rdbuf());
    const auto restore = qScopeGuard([&]() {
        std::cerr.rdbuf(previous);
        state->setColorView(originalView);
    });
    stageviz::MaterialRenderer renderer;
    QImage rendered;
    QString error;
    QObject::connect(&renderer, &stageviz::MaterialRenderer::rendered, &renderer,
                     [&](const QString&, const QImage& image) { rendered = image; });
    QObject::connect(&renderer, &stageviz::MaterialRenderer::error, &renderer,
                     [&](const QString&, const QString& message) { error = message; });
    const auto render = [&](const char* space, bool force = false) {
        rendered = {};
        error.clear();
        renderer.request(SdfPath(std::string("/Materials/") + space), stage->GetRootLayer(), force);
        QElapsedTimer timer;
        timer.start();
        while (rendered.isNull() && error.isEmpty() && timer.elapsed() < 60000) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
            QThread::msleep(1);
        }
        require(error.isEmpty() && !rendered.isNull(), "render the synthetic color-space network");
        return rendered.pixelColor(rendered.width() / 2, rendered.height() / 2);
    };
    const QColor raw = render("raw");
    const QColor none = render("none");
    const QColor srgb = render("srgb_texture");
    require(raw == none && raw.alpha() == 255, "raw data is identical to MaterialX none without gamma conversion");
    require(raw.red() > srgb.red() + 40, "sRGB textures still receive their authored decode");
    pixels = QImage(16, 16, QImage::Format_RGBA8888);
    pixels.fill(QColor(0, 0, 240));
    require(pixels.save(texture), "replace texture data at its existing asset path");
    const QColor reloaded = render("raw", true);
    require(reloaded.blue() > reloaded.red() + 100 && reloaded.blue() > raw.blue() + 40,
            "shared texture cache reloads changed files instead of retaining stale pixels");
    require(warnings.str().find("Unsupported color space transform") == std::string::npos,
            "supported raw/none/sRGB inputs generate no unsupported-transform warning");
    std::string after;
    stage->GetRootLayer()->ExportToString(&after);
    require(after == authored, "render-only normalization preserves all authored color-space metadata");
}

void
materialPreviewWorkerApi()
{
    const auto stage = UsdStage::CreateInMemory();
    for (const char* name : { "A", "B", "C" }) {
        const SdfPath path(std::string("/Materials/") + name);
        const auto material = UsdShadeMaterial::Define(stage, path);
        auto shader = UsdShadeShader::Define(stage, path.AppendChild(TfToken("Surface")));
        shader.CreateIdAttr(VtValue(TfToken("ND_standard_surface_surfaceshader")));
        shader.CreateInput(TfToken("base_color"), SdfValueTypeNames->Color3f).Set(GfVec3f(.7f, .1f, .2f));
        material.CreateSurfaceOutput(TfToken("mtlx"))
            .ConnectToSource(shader.CreateOutput(TfToken("out"), SdfValueTypeNames->Token));
    }
    stageviz::MaterialRenderer renderer;
    QString error;
    QStringList delivered;
    bool guiDelivery = true;
    QObject::connect(&renderer, &stageviz::MaterialRenderer::rendered, &renderer,
                     [&](const QString& path, const QImage& image) {
                         guiDelivery = guiDelivery && QThread::currentThread() == qApp->thread();
                         require(!image.isNull(), "live MaterialX worker returns a real image");
                         delivered.append(path);
                     });
    QObject::connect(&renderer, &stageviz::MaterialRenderer::error, &renderer,
                     [&](const QString&, const QString& message) { error = message; });
    renderer.request(SdfPath("/Materials/A"), stage->GetRootLayer());
    renderer.request(SdfPath("/Materials/B"), stage->GetRootLayer());
    renderer.request(SdfPath("/Materials/C"), stage->GetRootLayer());
    renderer.retainRequests({ SdfPath("/Materials/B") });
    const auto wait = [&]() {
        QElapsedTimer elapsed;
        elapsed.start();
        while (delivered.isEmpty() && error.isEmpty() && elapsed.elapsed() < 60000) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
            QThread::msleep(1);
        }
        require(error.isEmpty() && !delivered.isEmpty(), "graphics worker completes live previews");
    };
    wait();
    require(delivered == QStringList { "/Materials/B" }, "obsolete queued browser renders are canceled");
    require(guiDelivery, "worker results are delivered on the GUI thread");
    QFile trace(qEnvironmentVariable("STAGEVIZ_PERF_LOG"));
    require(trace.open(QIODevice::ReadOnly), "worker render trace exists");
    const QString guiThread = QString::number(reinterpret_cast<quintptr>(QThread::currentThreadId()), 16);
    bool workerRender = false;
    for (const auto& line : trace.readAll().split('\n')) {
        const auto row = QJsonDocument::fromJson(line).object();
        if (row.value("phase").toString() == "material.swatch.linear_render") {
            require(row.value("thread").toString() != guiThread, "expensive render never executes on the GUI thread");
            workerRender = true;
        }
    }
    require(workerRender, "live MaterialX rendering is measured on its worker");
    delivered.clear();
    renderer.request(SdfPath("/Materials/A"), stage->GetRootLayer(), true);
    QCoreApplication::processEvents(QEventLoop::AllEvents, 1);
    renderer.clear();
    delivered.clear();
    renderer.request(SdfPath("/Materials/C"), stage->GetRootLayer(), true);
    wait();
    require(delivered == QStringList { "/Materials/C" }, "clearing a document discards stale in-flight results");
}

void
materialSwatchAlphaApi()
{
    stageviz::MaterialRenderer renderer;
    QImage image;
    QString error;
    QObject::connect(&renderer, &stageviz::MaterialRenderer::rendered, &renderer,
                     [&](const QString&, const QImage& result) { image = result; });
    QObject::connect(&renderer, &stageviz::MaterialRenderer::error, &renderer,
                     [&](const QString&, const QString& message) { error = message; });
    const auto checkRender = [&](const std::function<void()>& request) {
        image = {};
        error.clear();
        request();
        QElapsedTimer timer;
        timer.start();
        while (image.isNull() && error.isEmpty() && timer.elapsed() < 60000) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
            QThread::msleep(1);
        }
        require(error.isEmpty() && !image.isNull(), "render a material swatch");
        require(image.hasAlphaChannel(), "material swatch retains alpha");
        for (const QPoint corner : { QPoint(0, 0), QPoint(image.width() - 1, 0), QPoint(0, image.height() - 1),
                                     QPoint(image.width() - 1, image.height() - 1) })
            require(image.pixelColor(corner).alpha() == 0, "swatch background is fully transparent");
        require(image.pixelColor(image.width() / 2, image.height() / 2).alpha() == 255,
                "opaque shaderball remains visible against the transparent background");
    };

    const SdfPath path("/Materials/Swatch");
    checkRender([&]() { renderer.request(path, stageviz::MaterialParameters()); });

    const auto stage = UsdStage::CreateInMemory();
    const auto material = UsdShadeMaterial::Define(stage, path);
    auto shader = UsdShadeShader::Define(stage, path.AppendChild(TfToken("Surface")));
    shader.CreateIdAttr(VtValue(TfToken("UsdPreviewSurface")));
    const auto color = shader.CreateInput(TfToken("diffuseColor"), SdfValueTypeNames->Color3f);
    color.Set(GfVec3f(.5f));
    material.CreateSurfaceOutput().ConnectToSource(shader.CreateOutput(TfToken("surface"), SdfValueTypeNames->Token));
    checkRender([&]() { renderer.request(path, stage->GetRootLayer()); });
    checkRender([&]() {
        renderer.preview(path, stage->GetRootLayer(), color.GetAttr().GetPath(), VtValue(GfVec3f(.8f, .2f, .1f)));
    });

    checkRender([&]() { renderer.requestPlaceholder(SdfPath("/Materials/Unknown")); });
    const QColor placeholderCenter = image.pixelColor(image.width() / 2, image.height() / 2);
    const QColor placeholderNearby = image.pixelColor(image.width() / 2 + 12, image.height() / 2 + 7);
    require(std::abs(placeholderCenter.red() - placeholderCenter.green()) <= 2
                && std::abs(placeholderCenter.green() - placeholderCenter.blue()) <= 2,
            "unsupported materials use a neutral gray shaderball placeholder");
    require(placeholderCenter == placeholderNearby, "unsupported-material placeholder has no lighting gradient");
}

void
materialBrowserApi()
{
    stageviz::MaterialBrowser browser;

    stageviz::MaterialEntry first;
    first.materialPath = SdfPath("/Materials/First");
    first.shaderPath = SdfPath("/Materials/First/PreviewSurface");
    first.name = QStringLiteral("First");
    first.shaderId = QStringLiteral("UsdPreviewSurface");

    stageviz::MaterialEntry second;
    second.materialPath = SdfPath("/Materials/Second");
    second.shaderPath = SdfPath("/Materials/Second/StandardSurface");
    second.name = QStringLiteral("Second");
    second.shaderId = QStringLiteral("ND_standard_surface_surfaceshader");

    browser.setEntries({ first, second });
    require(browser.entries().size() == 2, "material browser stores entries");
    require(browser.swatch(0).hasAlphaChannel() && browser.swatch(0).pixelColor(0, 0).alpha() == 0,
            "pending swatches leave the browser card background visible");
    require(browser.entry(0) && browser.entry(0)->materialPath == first.materialPath,
            "material browser exposes entry by row");
    require(browser.entry(-1) == nullptr && browser.entry(99) == nullptr,
            "material browser rejects invalid entry rows");
    require(browser.rowForMaterialPath(second.materialPath) == 1, "material browser finds row from material path");

    int selectionChanges = 0;
    QObject::connect(&browser, &stageviz::MaterialBrowser::selectionChanged, &browser, [&]() { ++selectionChanges; });
    browser.selectRow(1);
    require(browser.selectedRows() == QList<int>({ 1 }), "material browser selects one source row");
    require(browser.selectedEntries().size() == 1
                && browser.selectedEntries().first().materialPath == second.materialPath,
            "material browser returns selected entry");
    browser.selectRows({ 0, 1 });
    const QList<int> selectedRows = browser.selectedRows();
    require(selectedRows.contains(0) && selectedRows.contains(1) && selectedRows.size() == 2,
            "material browser supports multi-selection");
    require(selectionChanges > 0, "material browser emits selection changes");

    browser.setViewMode(stageviz::MaterialBrowser::List);
    require(browser.viewMode() == stageviz::MaterialBrowser::List, "material browser switches to list mode");
    browser.setViewMode(stageviz::MaterialBrowser::Details);
    require(browser.viewMode() == stageviz::MaterialBrowser::Details, "material browser switches to details mode");
    browser.setViewMode(stageviz::MaterialBrowser::Icons);
    require(browser.viewMode() == stageviz::MaterialBrowser::Icons, "material browser switches back to icon mode");

    browser.setFilter(QStringLiteral("Second"));
    require(browser.filter() == QStringLiteral("Second"), "material browser filter roundtrip");
    browser.setFilter(QString());
    require(browser.filter().isEmpty(), "material browser filter clears");

    browser.setSwatchSize(144);
    require(browser.swatchSize() == 144, "material browser swatch size roundtrip");
    QImage swatch(32, 32, QImage::Format_RGBA8888);
    swatch.fill(QColor(20, 40, 60, 255));
    browser.setSwatch(0, swatch);
    require(!browser.swatch(0).isNull() && browser.swatch(0).size() == QSize(32, 32),
            "material browser caches swatch image");
    browser.selectRow(0);
    browser.setEntries({ second, first });
    require(browser.selectedRows() == QList<int> { 1 }, "entry reorder retains selection by native USD path");
    require(browser.swatch(1) == swatch, "entry reorder retains the matching material swatch");
    browser.setEntries({ first });
    require(browser.selectedRows() == QList<int> { 0 } && browser.swatch(0) == swatch,
            "entry removal retains the surviving selection and swatch");
    browser.setEntries({ first, second });
    require(browser.selectedRows() == QList<int> { 0 } && browser.swatch(0) == swatch,
            "append-only refresh retains the existing selection and swatch");
    browser.invalidateSwatch(0);
    require(!browser.swatch(0).isNull(), "invalidating swatch keeps previous image visible");

    const SdfPath renamed("/Materials/Renamed");
    browser.remapEntryPath(first.materialPath, renamed);
    require(browser.rowForMaterialPath(first.materialPath) == -1 && browser.rowForMaterialPath(renamed) == 0,
            "material browser remaps renamed material path");

    stageviz::MaterialEntry updated = *browser.entry(0);
    updated.name = QStringLiteral("Updated");
    require(browser.updateEntry(0, updated), "material browser updates one row");
    require(browser.entry(0) && browser.entry(0)->name == QStringLiteral("Updated"),
            "material browser exposes updated row");
    require(!browser.updateEntry(10, updated), "material browser rejects invalid row update");

    QList<stageviz::MaterialEntry> entries;
    for (int index = 0; index < 200; ++index) {
        auto entry = first;
        entry.materialPath = SdfPath("/Materials/Paint" + std::to_string(index));
        entry.name = QString::number(index);
        entries.append(entry);
    }
    browser.setEntries(entries);
    browser.resize(500, 400);
    QList<int> demand;
    QObject::connect(&browser, &stageviz::MaterialBrowser::swatchRequestsChanged, &browser,
                     [&](const QList<int>& rows) { demand = rows; });
    browser.show();
    QCoreApplication::processEvents();
    browser.refreshVisibleSwatches();
    auto* icons = browser.findChild<QListWidget*>("icons");
    require(icons && !demand.isEmpty() && demand.size() < 200, "browser requests a bounded visible set");
    for (int row : demand)
        require(icons->visualItemRect(icons->item(row)).intersects(icons->viewport()->rect()),
                "browser does not prefetch offscreen material networks");
    auto* scroll = icons->verticalScrollBar();
    scroll->setValue(0);
    const int size = browser.swatchSize();
    const QPointF position = icons->viewport()->rect().center();
    const QPointF globalPosition = icons->viewport()->mapToGlobal(position.toPoint());
    QWheelEvent wheel(position, globalPosition, QPoint(), QPoint(0, -120), Qt::NoButton, Qt::NoModifier,
                      Qt::NoScrollPhase, false);
    QApplication::sendEvent(icons->viewport(), &wheel);
    require(scroll->value() > 0 && browser.swatchSize() == size,
            "ordinary mouse wheel scrolls swatches without resizing");
    QWheelEvent shifted(position, globalPosition, QPoint(), QPoint(0, 120), Qt::NoButton, Qt::ShiftModifier,
                        Qt::NoScrollPhase, false);
    QApplication::sendEvent(icons->viewport(), &shifted);
    require(browser.swatchSize() > size, "Shift plus mouse wheel resizes swatches");
    const int verticalSize = browser.swatchSize();
    QWheelEvent horizontalShift(position, globalPosition, QPoint(), QPoint(120, 0), Qt::NoButton, Qt::ShiftModifier,
                                Qt::NoScrollPhase, false);
    QApplication::sendEvent(icons->viewport(), &horizontalShift);
    require(browser.swatchSize() > verticalSize, "Shift plus horizontal wheel input also resizes swatches");
    const int horizontalSize = browser.swatchSize();
    QWheelEvent pixelShift(position, globalPosition, QPoint(-30, 0), QPoint(), Qt::NoButton, Qt::ShiftModifier,
                           Qt::ScrollUpdate, false);
    QApplication::sendEvent(icons->viewport(), &pixelShift);
    require(browser.swatchSize() < horizontalSize, "Shift plus pixel-only horizontal scrolling resizes downward");
    browser.hide();
    QCoreApplication::processEvents();
    browser.refreshVisibleSwatches();
    require(demand.isEmpty(), "hidden browser cancels obsolete preview requests");
}

void
materialBrowserDisplayMenuApi()
{
    stageviz::MaterialBrowser browser;

    stageviz::MaterialEntry preview;
    preview.materialPath = SdfPath("/Materials/Preview");
    preview.shaderPath = SdfPath("/Materials/Preview/Surface");
    preview.name = QStringLiteral("Preview");
    preview.shaderId = QStringLiteral("UsdPreviewSurface");
    preview.layerIdentifiers = { QStringLiteral("layer-a.usda") };

    stageviz::MaterialEntry standard;
    standard.materialPath = SdfPath("/Materials/Standard");
    standard.shaderPath = SdfPath("/Materials/Standard/Surface");
    standard.name = QStringLiteral("Standard");
    standard.shaderId = QStringLiteral("ND_standard_surface_surfaceshader");
    standard.layerIdentifiers = { QStringLiteral("layer-a.usda") };

    stageviz::MaterialEntry openPbr;
    openPbr.materialPath = SdfPath("/Materials/OpenPBR");
    openPbr.shaderPath = SdfPath("/Materials/OpenPBR/Surface");
    openPbr.name = QStringLiteral("OpenPBR");
    openPbr.shaderId = QStringLiteral("ND_open_pbr_surface_surfaceshader");
    openPbr.layerIdentifiers = { QStringLiteral("layer-b.usda") };

    stageviz::MaterialEntry vray;
    vray.materialPath = SdfPath("/Materials/VRay");
    vray.shaderPath = SdfPath("/Materials/VRay/Surface");
    vray.name = QStringLiteral("VRay");
    vray.shaderId = QStringLiteral("vray:MtlSingleBRDF");
    vray.layerIdentifiers = { QStringLiteral("layer-b.usda") };

    browser.setEntries({ preview, standard, openPbr, vray });
    browser.show();
    QCoreApplication::processEvents(QEventLoop::AllEvents, 25);

    auto* display = browser.findChild<QToolButton*>("display");
    auto* icons = browser.findChild<QListWidget*>("icons");
    auto* list = browser.findChild<QListWidget*>("list");
    auto* details = browser.findChild<QTreeWidget*>("details");
    require(display && icons, "MaterialBrowser exposes Display button and icon list");

    const auto openMenu = [&](const std::function<void(const QList<QAction*>&)>& inspect) {
        bool menuFound = false;
        bool filtered = false;
        QTimer inspection;
        inspection.setSingleShot(true);
        QObject::connect(&inspection, &QTimer::timeout, &browser, [&]() {
            auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
            if (!menu)
                return;
            menuFound = true;
            require(display->isChecked(), "material Display button stays highlighted while its menu is open");
            QList<QAction*> actions;
            const auto collect = [&](auto&& self, QMenu* parent) -> void {
                for (auto* action : parent->actions()) {
                    actions.append(action);
                    if (action->menu())
                        self(self, action->menu());
                }
            };
            collect(collect, menu);
            inspect(actions);
            for (auto* action : actions)
                filtered |= action->isCheckable() && !action->isChecked();
            menu->close();
        });
        inspection.start(0);
        display->click();
        inspection.stop();
        require(menuFound, "material Display popup remains open for filter inspection");
        require(display->isChecked() == filtered, "material Display highlight follows active filters after closing");
        return menuFound;
    };

    bool layerAndTypeEntriesFound = false;
    const bool firstMenuFound = openMenu([&](const QList<QAction*>& actions) {
        require(std::any_of(actions.begin(), actions.end(),
                            [](auto* action) { return action->menu() && action->text() == "Referenced assets"; }),
                "external layers appear in Referenced assets submenu");
        require(std::none_of(actions.begin(), actions.end(),
                             [](auto* action) { return action->menu() && action->text() == "Packages"; }),
                "empty Packages group is omitted");
        bool layerFound = false;
        QStringList materialTypes;
        bool inMaterialTypes = false;
        for (QAction* action : actions) {
            if (action->text() == "layer-a.usda" && action->isCheckable())
                layerFound = true;
            if (action->text() == "Material types") {
                inMaterialTypes = true;
                continue;
            }
            if (!inMaterialTypes)
                continue;
            if (action->isSeparator())
                materialTypes.append(QString());
            else if (action->isCheckable())
                materialTypes.append(action->text());
            if (action->text() == "USD Preview Surface" && action->isCheckable())
                action->trigger();
        }
        const QStringList expected { "USD Preview Surface",       "", "MaterialX Standard Surface",
                                     "MaterialX OpenPBR Surface", "", "vray:MtlSingleBRDF" };
        layerAndTypeEntriesFound = layerFound && materialTypes == expected;
    });
    require(firstMenuFound && layerAndTypeEntriesFound,
            "Display menu separates USD Preview Surface, MaterialX, and other shader types");
    require(icons->item(0)->isHidden() && !icons->item(1)->isHidden() && !icons->item(2)->isHidden()
                && !icons->item(3)->isHidden(),
            "material type filter hides only the selected shader type");

    const bool secondMenuFound = openMenu([&](const QList<QAction*>& actions) {
        for (QAction* action : actions) {
            if (action->text() == "layer-a.usda" && action->isCheckable())
                action->trigger();
        }
    });
    require(secondMenuFound, "Display menu reopens with the active material filters");
    require(icons->item(0)->isHidden() && icons->item(1)->isHidden() && !icons->item(2)->isHidden()
                && !icons->item(3)->isHidden(),
            "material layer filter hides only materials from the selected layer");

    const QSet<QString> typeIds { preview.shaderId, standard.shaderId, openPbr.shaderId, vray.shaderId };
    const QSet<QString> layerIds { QStringLiteral("layer-a.usda"), QStringLiteral("layer-b.usda") };
    const auto setGroup = [&](const QSet<QString>& keys, bool checked) {
        require(openMenu([&](const QList<QAction*>& actions) {
                    for (QAction* action : actions) {
                        if (action->isCheckable() && keys.contains(action->data().toString())
                            && action->isChecked() != checked)
                            action->trigger();
                    }
                }),
                "open material Display menu to change a filter group");
    };
    const auto checkGroup = [&](const QSet<QString>& keys, bool checked) {
        require(openMenu([&](const QList<QAction*>& actions) {
                    int found = 0;
                    for (QAction* action : actions) {
                        if (action->isCheckable() && keys.contains(action->data().toString())) {
                            ++found;
                            require(action->isChecked() == checked, "Display menu preserves all/none checkbox state");
                        }
                    }
                    require(found == keys.size(), "Display menu retains every available filter option");
                }),
                "reopen material Display menu to verify filter state");
    };
    const auto checkRows = [&](const QSet<int>& visible) {
        require(list && details, "material browser exposes every presentation mode");
        for (int row = 0; row < icons->count(); ++row) {
            const bool hidden = !visible.contains(row);
            require(icons->item(row)->isHidden() == hidden && list->item(row)->isHidden() == hidden
                        && details->topLevelItem(row)->isHidden() == hidden,
                    "material filters agree in icon, list and detail views");
        }
    };

    setGroup(layerIds, true);
    setGroup(typeIds, false);
    checkRows({});
    checkGroup(typeIds, false);
    browser.setEntries({ preview, standard, openPbr, vray });
    checkRows({});
    checkGroup(typeIds, false);
    require(openMenu([&](const QList<QAction*>& actions) {
                for (QAction* action : actions)
                    if (action->isCheckable() && action->data().toString() == standard.shaderId)
                        action->trigger();
            }),
            "select one material type from an empty filter");
    checkRows({ 1 });
    setGroup(typeIds, true);
    checkRows({ 0, 1, 2, 3 });
    checkGroup(typeIds, true);

    setGroup(layerIds, false);
    checkRows({});
    checkGroup(layerIds, false);
    require(openMenu([&](const QList<QAction*>& actions) {
                for (QAction* action : actions)
                    if (action->isCheckable() && action->data().toString() == "layer-a.usda")
                        action->trigger();
            }),
            "select one material layer from an empty filter");
    checkRows({ 0, 1 });
    setGroup(layerIds, true);
    checkRows({ 0, 1, 2, 3 });
    require(!display->isChecked(), "fully enabled material display has no filtering indicator");
    require(openMenu([&](const QList<QAction*>& actions) {
                for (auto* action : actions)
                    if (action->data().toString() == preview.shaderId)
                        action->trigger();
            }),
            "hide preview material type before creating another preview");
    auto created = preview;
    created.materialPath = SdfPath("/Materials/NewPreview");
    created.shaderPath = SdfPath("/Materials/NewPreview/Surface");
    created.name = "NewPreview";
    browser.setEntries({ preview, standard, openPbr, vray, created });
    require(display->isChecked() && icons->item(4)->isHidden(),
            "filter indicator warns that a newly added material is hidden by its type");
    bool contextFound = false;
    QTimer::singleShot(0, &browser, [&]() {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        require(menu && display->isChecked(), "context-opened material Display menu stays highlighted");
        contextFound = true;
        for (auto* action : menu->actions())
            if (action->data().toString() == preview.shaderId && !action->isChecked())
                action->trigger();
        menu->close();
    });
    const QPoint point = display->rect().center();
    QContextMenuEvent context(QContextMenuEvent::Mouse, point, display->mapToGlobal(point));
    QApplication::sendEvent(display, &context);
    require(contextFound && !display->isChecked() && !icons->item(4)->isHidden(),
            "clearing filtering through the context menu clears the indicator and reveals the new material");
    auto packaged = preview;
    packaged.layerIdentifiers = { QStringLiteral("/assets/car.usdz[0/paint.usdc]") };
    browser.setEntries({ packaged });
    require(openMenu([&](const QList<QAction*>& actions) {
                int matches = 0;
                for (auto* action : actions) {
                    require(action->text() != "Referenced assets", "empty Referenced assets group is omitted");
                    if (action->data().toString() == packaged.layerIdentifiers.front()) {
                        ++matches;
                        require(action->text() == "paint.usdc"
                                    && action->toolTip() == packaged.layerIdentifiers.front(),
                                "package entries show internal filename and full identifier tooltip");
                        action->trigger();
                    }
                }
                require(matches == 1, "packaged source appears exactly once");
            }),
            "open grouped package filters");
    require(icons->item(0)->isHidden() && display->isChecked(), "nested package filter updates rows and indicator");
}

void
materialUnknownSurfaceContextApi()
{
    const UsdStageRefPtr stage = UsdStage::CreateInMemory();
    const SdfPath materialPath("/Materials/VRay");
    UsdShadeMaterial material = UsdShadeMaterial::Define(stage, materialPath);
    UsdShadeShader materialId = UsdShadeShader::Define(stage, materialPath.AppendChild(TfToken("MaterialID")));
    materialId.CreateIdAttr(VtValue(TfToken("vray:MtlMaterialID")));
    UsdShadeShader singleBrdf = UsdShadeShader::Define(stage, materialPath.AppendChild(TfToken("SingleBRDF")));
    singleBrdf.CreateIdAttr(VtValue(TfToken("vray:MtlSingleBRDF")));
    UsdShadeShader brdf = UsdShadeShader::Define(stage, materialPath.AppendChild(TfToken("BRDF")));
    brdf.CreateIdAttr(VtValue(TfToken("vray:BRDFVRayMtl")));

    materialId.CreateInput(TfToken("base_mtl"), SdfValueTypeNames->Token)
        .ConnectToSource(singleBrdf.CreateOutput(TfToken("out"), SdfValueTypeNames->Token));
    singleBrdf.CreateInput(TfToken("brdf"), SdfValueTypeNames->Token)
        .ConnectToSource(brdf.CreateOutput(TfToken("out"), SdfValueTypeNames->Token));
    material.CreateSurfaceOutput(TfToken("vray"))
        .ConnectToSource(materialId.CreateOutput(TfToken("surface"), SdfValueTypeNames->Token));

    const QList<stageviz::MaterialEntry> entries = stageviz::MaterialUtils::sceneMaterials(stage);
    require(entries.size() == 1, "material discovery includes custom renderer surface contexts");
    require(entries.first().materialPath == materialPath && entries.first().shaderPath == materialId.GetPath()
                && entries.first().shaderId == QStringLiteral("vray:MtlMaterialID"),
            "custom renderer material keeps its connected root shader for graph display");

    QString error;
    const SdfLayerRefPtr network = stageviz::MaterialUtils::materialNetworkLayer(stage, materialPath, error);
    require(network && error.isEmpty(), "custom renderer material network snapshot is available");
    if (!network)
        return;
    std::string serialized;
    require(network->ExportToString(&serialized), "custom renderer network snapshot can be inspected");
    require(serialized.find("vray:MtlMaterialID") != std::string::npos
                && serialized.find("vray:MtlSingleBRDF") != std::string::npos
                && serialized.find("vray:BRDFVRayMtl") != std::string::npos,
            "material graph snapshot retains every custom shader node");
}

void
materialSelectMultiSelectionApi()
{
    stageviz::Session* current = stageviz::session();
    require(current->newStage(), "new multi-material selection fixture");
    const UsdStageRefPtr stage = current->stage();

    QList<SdfPath> expectedPaths;
    QList<int> materialRows;
    constexpr int materialCount = 10;
    for (int index = 0; index < materialCount; ++index) {
        const QString suffix = QString::number(index);
        const SdfPath materialPath((QStringLiteral("/Materials/Select") + suffix).toStdString());
        const SdfPath geometryPath((QStringLiteral("/World/Geometry") + suffix).toStdString());
        const UsdShadeMaterial material = UsdShadeMaterial::Define(stage, materialPath);
        UsdShadeShader surface = UsdShadeShader::Define(stage, materialPath.AppendChild(TfToken("Surface")));
        surface.CreateIdAttr(VtValue(TfToken("UsdPreviewSurface")));
        material.CreateSurfaceOutput().ConnectToSource(
            surface.CreateOutput(TfToken("surface"), SdfValueTypeNames->Token));

        const UsdGeomCube geometry = UsdGeomCube::Define(stage, geometryPath);
        require(UsdShadeMaterialBindingAPI::Apply(geometry.GetPrim()).Bind(material),
                "bind fixture geometry to its material");
        expectedPaths.append(geometryPath);
        materialRows.append(index);
    }

    stageviz::MaterialDialog dialog;
    dialog.show();
    auto* browser = dialog.findChild<stageviz::MaterialBrowser*>("browserWidget");
    require(browser && browser->entries().size() == materialCount, "Material Editor lists all fixture materials");
    if (!browser || browser->entries().size() != materialCount)
        return;

    browser->selectRows(materialRows);
    require(browser->selectedEntries().size() == materialCount,
            "browser retains every selected material before context menu");
    auto* icons = browser->findChild<QListWidget*>("icons");
    require(icons && icons->item(0), "Material Editor exposes the selected material cards");
    if (!icons || !icons->item(0))
        return;

    const QPoint position = icons->visualItemRect(icons->item(0)).center();
    const QPoint globalPosition = icons->viewport()->mapToGlobal(position);
    bool selectActionFound = false;
    QTimer::singleShot(0, &dialog, [&]() {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (!menu)
            return;
        for (QAction* action : menu->actions()) {
            if (action->text() == "Select") {
                selectActionFound = true;
                const QPoint menuPosition = menu->actionGeometry(action).center();
                const QPoint menuGlobalPosition = menu->mapToGlobal(menuPosition);
                QMouseEvent press(QEvent::MouseButtonPress, QPointF(menuPosition), QPointF(menuGlobalPosition),
                                  Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                QApplication::sendEvent(menu, &press);
                QMouseEvent release(QEvent::MouseButtonRelease, QPointF(menuPosition), QPointF(menuGlobalPosition),
                                    Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
                QApplication::sendEvent(menu, &release);
                return;
            }
        }
    });

    QMouseEvent press(QEvent::MouseButtonPress, QPointF(position), QPointF(globalPosition), Qt::RightButton,
                      Qt::RightButton, Qt::NoModifier);
    QApplication::sendEvent(icons->viewport(), &press);
    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(position), QPointF(globalPosition), Qt::RightButton,
                        Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(icons->viewport(), &release);

    require(selectActionFound, "material context menu Select action is available");
    const QList<SdfPath> selectedPaths = current->selectionList()->paths();
    std::set<SdfPath> selectedSet;
    for (const SdfPath& path : selectedPaths)
        selectedSet.insert(path);
    require(selectedPaths.size() == materialCount, "Select gathers one prim for every selected material");
    for (const SdfPath& path : std::as_const(expectedPaths))
        require(selectedSet.find(path) != selectedSet.end(), "Select includes every prim bound to a selected material");
}

void
materialFollowSelectionApi()
{
    auto* current = stageviz::session();
    require(current->newStage(), "new material follow fixture");
    const auto stage = current->stage();
    for (int i = 0; i < 30; ++i) {
        const auto path = SdfPath((QStringLiteral("/Looks/Material%1").arg(i, 2, 10, QChar('0'))).toStdString());
        const auto material = UsdShadeMaterial::Define(stage, path);
        auto shader = UsdShadeShader::Define(stage, path.AppendChild(TfToken("Surface")));
        shader.CreateIdAttr(VtValue(TfToken("UsdPreviewSurface")));
        material.CreateSurfaceOutput().ConnectToSource(
            shader.CreateOutput(TfToken("surface"), SdfValueTypeNames->Token));
    }
    stageviz::MaterialDialog dialog;
    dialog.resize(600, 550);
    dialog.show();
    const auto drain = []() {
        for (int i = 0; i < 4; ++i) {
            QCoreApplication::sendPostedEvents(nullptr, 0);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
        }
    };
    drain();
    auto* browser = dialog.findChild<stageviz::MaterialBrowser*>("browserWidget");
    auto* follow = browser->findChild<QToolButton*>("follow");
    auto* clear = browser->findChild<QToolButton*>("clear");
    auto* display = browser->findChild<QToolButton*>("display");
    require(follow && clear && display && !follow->isChecked() && !follow->icon().isNull(),
            "Follow starts off with native icon");
    require(clear->geometry().right() < follow->geometry().left()
                && follow->geometry().right() < display->geometry().left(),
            "Follow appears immediately between Clear and Display");
    browser->selectRow(0);
    const SdfPath last("/Looks/Material29"), first("/Looks/Material00");
    current->selectionList()->updatePaths({ last });
    drain();
    require(browser->selectedRows() == QList<int> { 0 }, "disabled follow preserves editor selection");
    follow->setChecked(true);
    drain();
    require(browser->selectedEntries().size() == 1 && browser->selectedEntries().first().materialPath == last,
            "enabling Follow immediately selects current stage material");
    const auto mesh = UsdGeomMesh::Define(stage, SdfPath("/World/Mesh"));
    mesh.CreatePointsAttr().Set(VtVec3fArray { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 } });
    mesh.CreateFaceVertexCountsAttr().Set(VtIntArray { 3 });
    mesh.CreateFaceVertexIndicesAttr().Set(VtIntArray { 0, 1, 2 });
    const auto subset = UsdGeomSubset::CreateGeomSubset(mesh, TfToken("Face"), UsdGeomTokens->face, VtIntArray { 0 },
                                                        TfToken("materialBind"));
    const auto material = UsdShadeMaterial(stage->GetPrimAtPath(first));
    UsdShadeMaterialBindingAPI::Apply(mesh.GetPrim()).Bind(material);
    UsdShadeMaterialBindingAPI::Apply(subset.GetPrim()).Bind(material);
    for (const auto& path : { SdfPath("/World"), mesh.GetPath(), subset.GetPath() }) {
        current->selectionList()->updatePaths({ path });
        drain();
        require(browser->selectedEntries().size() == 1 && browser->selectedEntries().first().materialPath == last,
                "following geometry, groups and subsets does not infer their bound materials");
        require(current->selectionList()->paths() == QList<SdfPath> { path },
                "following never adds materials to stage selection");
    }
    for (auto mode :
         { stageviz::MaterialBrowser::Icons, stageviz::MaterialBrowser::List, stageviz::MaterialBrowser::Details }) {
        browser->setViewMode(mode);
        current->selectionList()->updatePaths({ first });
        drain();
        current->selectionList()->updatePaths({ last });
        drain();
        const int row = browser->rowForMaterialPath(last);
        if (mode == stageviz::MaterialBrowser::Details) {
            auto* view = browser->findChild<QTreeWidget*>("details");
            require(view->viewport()->rect().intersects(view->visualItemRect(view->topLevelItem(row))),
                    "Follow scrolls detail view");
        }
        else {
            auto* view = browser->findChild<QListWidget*>(mode == stageviz::MaterialBrowser::Icons ? "icons" : "list");
            require(view->viewport()->rect().intersects(view->visualItemRect(view->item(row))),
                    "Follow scrolls icon and list views");
        }
    }
    browser->setViewMode(stageviz::MaterialBrowser::Icons);
    auto* splitter = dialog.findChild<QSplitter*>("splitter");
    auto* browserSplitter = dialog.findChild<QSplitter*>("browserSplitter");
    auto* icons = browser->findChild<QListWidget*>("icons");
    require(splitter && browserSplitter && icons, "material editor layout controls exist");
    splitter->setSizes({ splitter->width(), 0 });
    browserSplitter->setSizes({ browserSplitter->height(), 0 });
    drain();
    require(icons->verticalScrollBar()->maximum() > 0, "material library can be scrolled");
    icons->verticalScrollBar()->setValue(icons->verticalScrollBar()->maximum() / 2);
    const auto panelSizes = splitter->sizes();
    const auto graphSizes = browserSplitter->sizes();
    const int scroll = icons->verticalScrollBar()->value();
    require(panelSizes.last() == 0 && graphSizes.last() == 0 && scroll > 0,
            "browser-only layout and manual scrolling are established");
    dialog.hide();
    dialog.show();
    drain();
    require(splitter->sizes() == panelSizes && browserSplitter->sizes() == graphSizes,
            "reshowing the editor preserves collapsed panels");
    require(icons->verticalScrollBar()->value() == scroll, "reshowing does not follow unchanged selection again");
    dialog.hide();
    current->selectionList()->updatePaths({ first });
    dialog.show();
    drain();
    require(browser->selectedEntries().size() == 1 && browser->selectedEntries().first().materialPath == first,
            "opening editor follows the material selected while closed");
    follow->setChecked(false);
    current->selectionList()->updatePaths({ last });
    drain();
    require(browser->selectedEntries().first().materialPath == first, "turning Follow off stops synchronization");
}

void
materialGraphDisconnectedNetworkLayoutApi()
{
    stageviz::Session* current = stageviz::session();
    require(current->newStage(), "new disconnected material graph fixture");

    const UsdStageRefPtr stage = current->stage();
    UsdShadeMaterial material = UsdShadeMaterial::Define(stage, SdfPath("/Material"));

    UsdShadeShader primarySurface = UsdShadeShader::Define(stage, SdfPath("/Material/PrimarySurface"));
    primarySurface.CreateIdAttr(VtValue(TfToken("UsdPreviewSurface")));
    UsdShadeShader primaryInput = UsdShadeShader::Define(stage, SdfPath("/Material/PrimaryInput"));
    primaryInput.CreateIdAttr(VtValue(TfToken("UsdUVTexture")));
    primarySurface.CreateInput(TfToken("diffuseColor"), SdfValueTypeNames->Color3f)
        .ConnectToSource(primaryInput.CreateOutput(TfToken("rgb"), SdfValueTypeNames->Color3f));
    material.CreateSurfaceOutput().ConnectToSource(
        primarySurface.CreateOutput(TfToken("surface"), SdfValueTypeNames->Token));

    UsdShadeShader alternateSurface = UsdShadeShader::Define(stage, SdfPath("/Material/AlternateSurface"));
    alternateSurface.CreateIdAttr(VtValue(TfToken("vray:MtlMaterialID")));
    UsdShadeShader alternateInput = UsdShadeShader::Define(stage, SdfPath("/Material/AlternateInput"));
    alternateInput.CreateIdAttr(VtValue(TfToken("vray:MtlSingleBRDF")));
    alternateSurface.CreateInput(TfToken("base_mtl"), SdfValueTypeNames->Token)
        .ConnectToSource(alternateInput.CreateOutput(TfToken("out"), SdfValueTypeNames->Token));

    const QList<stageviz::MaterialEntry> materials = stageviz::MaterialUtils::sceneMaterials(stage);
    require(materials.size() == 1 && materials.first().shaderPath == primarySurface.GetPath(),
            "primary surface remains the selected material network");

    stageviz::MaterialGraph graph;
    graph.resize(900, 600);
    graph.setMaterial(materials.first());
    QCoreApplication::processEvents();
    const QGraphicsScene* scene = graph.graphicsView()->scene();
    require(scene, "material graph scene exists");

    QHash<QString, QPointF> nodePositions;
    for (QGraphicsItem* item : scene->items()) {
        auto* node = dynamic_cast<QGraphicsRectItem*>(item);
        if (!node || node->parentItem() || node->rect().width() < 200.0)
            continue;
        for (QGraphicsItem* child : node->childItems()) {
            auto* title = dynamic_cast<QGraphicsSimpleTextItem*>(child);
            if (!title)
                continue;
            nodePositions.insert(title->text(), node->pos());
            break;
        }
    }

    require(nodePositions.contains("PrimarySurface") && nodePositions.contains("PrimaryInput")
                && nodePositions.contains("AlternateSurface") && nodePositions.contains("AlternateInput"),
            "both primary and disconnected material nodes are present");
    require(nodePositions.value("PrimaryInput").x() == 0.0 && nodePositions.value("PrimarySurface").x() == 330.0,
            "primary network keeps its established left-to-right ordering");
    require(nodePositions.value("AlternateSurface").x() == nodePositions.value("PrimarySurface").x()
                && nodePositions.value("AlternateInput").x() < nodePositions.value("AlternateSurface").x(),
            "disconnected network aligns its root and retains connection-directed columns");
}

void
materialGraphSharedBranchLayoutApi()
{
    auto* current = stageviz::session();
    require(current->newStage(), "new shared-source material graph fixture");
    const auto stage = current->stage();
    const auto material = UsdShadeMaterial::Define(stage, SdfPath("/Material"));
    const auto shader = [&](const char* name, const char* id) {
        auto result = UsdShadeShader::Define(stage, SdfPath(std::string("/Material/") + name));
        result.CreateIdAttr(VtValue(TfToken(id)));
        result.CreateOutput(TfToken("out"), SdfValueTypeNames->Color3f);
        return result;
    };
    const auto connect = [](UsdShadeShader target, const char* input, const UsdShadeShader& source) {
        require(target.CreateInput(TfToken(input), SdfValueTypeNames->Color3f)
                    .ConnectToSource(source.GetOutput(TfToken("out"))),
                "connect graph layout fixture");
    };
    const auto primary = shader("Primary", "UsdPreviewSurface");
    material.CreateSurfaceOutput().ConnectToSource(primary.GetOutput(TfToken("out")));
    const auto shared = shader("SharedUV", "UsdPrimvarReader_float2");
    auto textureA = shader("TextureA", "UsdUVTexture");
    const auto textureB = shader("TextureB", "UsdUVTexture");
    const auto textureC = shader("TextureC", "UsdUVTexture");
    const auto extra = shader("Extra", "UsdUVTexture");
    connect(textureA, "st", shared);
    connect(textureB, "st", shared);
    connect(textureC, "st", shared);
    connect(extra, "rgb", textureB);
    connect(primary, "diffuseColor", textureA);
    connect(primary, "emissiveColor", extra);
    connect(primary, "normal", textureC);
    // A tall sibling exercises size-aware packing rather than equal row spacing.
    for (int i = 0; i < 20; ++i)
        textureA.CreateInput(TfToken("extra" + std::to_string(i)), SdfValueTypeNames->Float);
    shader("Standard", "ND_standard_surface_surfaceshader");
    shader("OpenPBR", "ND_open_pbr_surface_surfaceshader");
    const auto unknown = shader("AUnknownRoot", "vendor:Surface");
    const auto unknownInput = shader("AUnknownInput", "vendor:Texture");
    connect(unknown, "color", unknownInput);
    const auto cycleA = shader("CycleA", "vendor:Cycle");
    const auto cycleB = shader("CycleB", "vendor:Cycle");
    connect(cycleA, "color", cycleB);
    connect(cycleB, "color", cycleA);

    std::string before;
    stage->GetRootLayer()->ExportToString(&before);
    stageviz::MaterialGraph graph;
    graph.setMaterial(stageviz::MaterialUtils::sceneMaterials(stage).first());
    const auto nodes = [&]() {
        QHash<QString, QGraphicsRectItem*> result;
        for (QGraphicsItem* item : graph.graphicsView()->scene()->items()) {
            auto* node = dynamic_cast<QGraphicsRectItem*>(item);
            if (!node || node->parentItem() || node->rect().width() < 200.0)
                continue;
            for (QGraphicsItem* child : node->childItems()) {
                if (auto* title = dynamic_cast<QGraphicsSimpleTextItem*>(child)) {
                    result.insert(title->text(), node);
                    break;
                }
            }
        }
        return result;
    };
    auto items = nodes();
    require(items.size() == 12, "all supported, unknown and cyclic nodes are laid out");
    const qreal rootX = items.value("Primary")->pos().x();
    for (const char* root : { "Standard", "OpenPBR", "AUnknownRoot", "CycleA" })
        require(items.value(root)->pos().x() == rootX, "network roots share the same right-hand column");
    for (const auto& key : items.keys()) {
        const auto* node = items.value(key);
        require(std::isfinite(node->pos().x()) && std::isfinite(node->pos().y()),
                "cyclic networks receive finite positions");
        for (const auto& other : items.keys()) {
            if (key != other)
                require(!node->sceneBoundingRect().intersects(items.value(other)->sceneBoundingRect()),
                        "shared sources and variable node heights do not overlap node bodies");
        }
    }
    for (const char* texture : { "TextureA", "TextureB", "TextureC" })
        require(items.value("SharedUV")->pos().x() < items.value(texture)->pos().x(),
                "shared UV source is left of every consumer, including the longer branch");
    require(items.value("TextureA")->pos().y() != items.value("TextureC")->pos().y(),
            "branches sharing a source receive distinct vertical positions");
    qreal supportedBottom = 0.0;
    for (const char* name :
         { "Primary", "SharedUV", "TextureA", "TextureB", "TextureC", "Extra", "Standard", "OpenPBR" })
        supportedBottom = std::max(supportedBottom, items.value(name)->sceneBoundingRect().bottom());
    require(items.value("AUnknownRoot")->sceneBoundingRect().top() > supportedBottom
                && items.value("AUnknownInput")->sceneBoundingRect().top() > supportedBottom,
            "supported network blocks precede unknown networks regardless of path ordering");
    QHash<QString, QPointF> positions;
    for (auto it = items.cbegin(); it != items.cend(); ++it)
        positions.insert(it.key(), it.value()->pos());
    graph.rebuild();
    items = nodes();
    for (auto it = items.cbegin(); it != items.cend(); ++it)
        require(it.value()->pos() == positions.value(it.key()), "automatic layout is deterministic");
    const QPointF userPosition = items.value("TextureA")->pos() + QPointF(13, 27);
    items.value("TextureA")->setPos(userPosition);
    graph.refresh();
    require(nodes().value("TextureA")->pos() == userPosition, "notice refresh preserves manual node positioning");
    std::string after;
    stage->GetRootLayer()->ExportToString(&after);
    require(before == after, "automatic graph layout does not author USD");
}

void
materialDialogRefreshAfterLayerRemovalApi()
{
    stageviz::Session* current = stageviz::session();
    require(current->newStage(), "new material layer-removal fixture");

    const UsdStageRefPtr stage = current->stage();
    const SdfLayerHandle root = stage->GetRootLayer();
    const SdfLayerRefPtr materialLayer = SdfLayer::CreateAnonymous("material-layer.usda");
    root->SetSubLayerPaths({ materialLayer->GetIdentifier() });
    require(current->setEditLayer(materialLayer), "set material fixture edit layer");

    UsdShadeMaterial material = UsdShadeMaterial::Define(stage, SdfPath("/Materials/LayerMaterial"));
    UsdShadeShader surface = UsdShadeShader::Define(stage, SdfPath("/Materials/LayerMaterial/PreviewSurface"));
    surface.CreateIdAttr(VtValue(TfToken("UsdPreviewSurface")));
    material.CreateSurfaceOutput().ConnectToSource(surface.CreateOutput(TfToken("surface"), SdfValueTypeNames->Token));
    require(current->setEditLayer(root), "restore root edit layer after fixture creation");

    stageviz::MaterialDialog dialog;
    dialog.show();
    auto* browser = dialog.findChild<stageviz::MaterialBrowser*>("browserWidget");
    require(browser && browser->entries().size() == 1, "material from sublayer is listed in the dialog");
    Q_EMIT browser->materialActivated(material.GetPath());
    QCoreApplication::processEvents();
    require(dialog.findChildren<stageviz::MaterialGraph*>().size() == 1, "material graph tab is open");

    current->commandStack()->execute(
        new stageviz::Command(stageviz::removeLayer(QString::fromStdString(materialLayer->GetIdentifier()))));

    const auto waitUntil = [](const std::function<bool()>& predicate) {
        QElapsedTimer timer;
        timer.start();
        do {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            if (predicate())
                return true;
            QThread::msleep(1);
        } while (timer.elapsed() < 10000);
        return false;
    };
    // Swatch rendering can delay both worker notices and the debounced refresh.
    // Observe the actual browser/tab result instead of racing a fixed 300 ms timer.
    require(waitUntil([&]() {
                return browser->entries().isEmpty() && dialog.findChildren<stageviz::MaterialGraph*>().isEmpty();
            }),
            "removing a material's owning layer refreshes browser entries and closes its graph tab");
    require(root->GetSubLayerPaths().empty() && !stage->GetPrimAtPath(SdfPath("/Materials/LayerMaterial")),
            "layer removal is reflected in composed USD as well as the material dialog");
    current->commandStack()->undo();
    require(waitUntil([&]() { return browser->entries().size() == 1; }),
            "undoing layer removal restores the material browser entry");
    current->commandStack()->redo();
    require(waitUntil([&]() { return browser->entries().isEmpty(); }),
            "redoing layer removal removes the restored browser entry");
}


void
propertyRevealFileApi()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary property file reveal directory");
    require(QDir(dir.path()).mkdir("nested"), "create nested layer directory");
    const QString assetFile = dir.filePath("nested/box.usda");
    const auto asset = UsdStage::CreateNew(assetFile.toStdString());
    const auto box = UsdGeomXform::Define(asset, SdfPath("/Box")).GetPrim();
    asset->SetDefaultPrim(box);
    require(asset->GetRootLayer()->Save(), "save reveal asset");
    const QString childFile = dir.filePath("nested/child.usda");
    const auto child = UsdStage::CreateNew(childFile.toStdString());
    const auto payload = UsdGeomXform::Define(child, SdfPath("/Payload")).GetPrim();
    require(payload.GetPayloads().AddPayload("box.usda"), "author relative payload in sublayer");
    payload.CreateAttribute(TfToken("texture"), SdfValueTypeNames->Asset).Set(SdfAssetPath("box.usda"));
    payload.CreateAttribute(TfToken("missingTexture"), SdfValueTypeNames->Asset).Set(SdfAssetPath("missing.exr"));
    const auto reference = UsdGeomXform::Define(child, SdfPath("/Reference")).GetPrim();
    require(reference.GetReferences().AddReference("box.usda"), "author relative reference in sublayer");
    require(child->GetRootLayer()->Save(), "save reveal sublayer");
    const QString rootFile = dir.filePath("root.usda");
    const auto fixture = UsdStage::CreateNew(rootFile.toStdString());
    fixture->GetRootLayer()->SetSubLayerPaths({ "nested/child.usda" });
    // A stronger prim spec must not change the anchor of the weaker payload.
    fixture->OverridePrim(SdfPath("/Payload")).SetCustomDataByKey(TfToken("stronger"), VtValue(true));
    require(fixture->GetRootLayer()->Save(), "save reveal scene");

    stageviz::PropertyView view;
    view.resize(640, 800);
    view.show();
    auto* current = stageviz::session();
    require(current->loadFromFile(rootFile, stageviz::Session::None), "load reveal scene");
    auto* tree = view.findChild<stageviz::PropertyTree*>("propertyTree");
    require(tree, "find reveal property tree");
    const auto select = [&](const char* path) {
        current->commandStack()->execute(
            new stageviz::Command(stageviz::selectPaths(*path ? QList<SdfPath> { SdfPath(path) } : QList<SdfPath>())));
        for (int i = 0; i < 6; ++i) {
            QThreadPool::globalInstance()->waitForDone();
            QCoreApplication::sendPostedEvents(nullptr, 0);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        }
        tree->expandAll();
    };
    const auto find = [&](const QString& name, const QString& parent = QString()) -> QTreeWidgetItem* {
        QTreeWidgetItemIterator it(tree);
        while (*it) {
            if ((*it)->text(0) == name && (parent.isEmpty() || ((*it)->parent() && (*it)->parent()->text(0) == parent)))
                return *it;
            ++it;
        }
        return nullptr;
    };
    const auto menuTarget = [&](QTreeWidgetItem* row) {
        require(row, "find file reveal row");
        tree->scrollToItem(row);
        const QPoint point = tree->visualItemRect(row).center();
        QString target;
        bool inspected = false;
        QTimer::singleShot(0, tree, [&]() {
            // Inspect this live popup only. Closing a menu may destroy other
            // top-level widgets, invalidating a raw topLevelWidgets() snapshot.
            auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
            require(menu && menu->isVisible() && menu->parentWidget() == tree,
                    "active popup belongs to the property tree");
            for (QAction* action : menu->actions()) {
                if (action->objectName() == "propertyRevealFile") {
                    require(action->isEnabled(), "file reveal action enabled");
                    target = action->data().toString();
                }
            }
            inspected = true;
            menu->close();
        });
        QContextMenuEvent event(QContextMenuEvent::Mouse, point, tree->viewport()->mapToGlobal(point));
        QApplication::sendEvent(tree->viewport(), &event);
        require(inspected, "inspect property context menu");
        return target;
    };
    select("/Payload");
    require(menuTarget(find("Asset", "Payload")) == assetFile,
            "payload reveal resolves relative to its authored sublayer");
    require(menuTarget(find("texture")) == assetFile, "asset attribute reveals its resolved file");
    require(menuTarget(find("missingTexture")).isEmpty(), "missing asset has no reveal action");
    require(menuTarget(find("Prim Path", "Payload")).isEmpty(), "USD prim paths are not filesystem paths");
    require(menuTarget(find("Strongest Layer")) == rootFile, "strongest layer row reveals the layer file");
    select("/Reference");
    require(menuTarget(find("Asset", "References")) == assetFile,
            "reference reveal resolves relative to its authored sublayer");
    select("");
    require(menuTarget(find("filePath")) == rootFile, "stage filename row reveals its full path");
}

void
materialRevealFileApi()
{
    QTemporaryDir dir;
    require(dir.isValid() && QDir(dir.path()).mkdir("nested"), "temporary material reveal fixture");
    const QString texture = dir.filePath("nested/texture.png");
    QFile file(texture);
    require(file.open(QIODevice::WriteOnly) && file.write("fixture") == 7, "create reveal texture file");
    file.close();
    const auto child = UsdStage::CreateNew(dir.filePath("nested/material.usda").toStdString());
    UsdShadeMaterial::Define(child, SdfPath("/Material"));
    auto shader = UsdShadeShader::Define(child, SdfPath("/Material/Image"));
    shader.CreateIdAttr(VtValue(TfToken("ND_image_color3")));
    shader.CreateInput(TfToken("file"), SdfValueTypeNames->Asset).Set(SdfAssetPath("texture.png"));
    shader.CreateInput(TfToken("missing"), SdfValueTypeNames->Asset).Set(SdfAssetPath("missing.png"));
    shader.CreateInput(TfToken("empty"), SdfValueTypeNames->Asset).Set(SdfAssetPath());
    shader.CreateInput(TfToken("text"), SdfValueTypeNames->String).Set(texture.toStdString());
    require(child->GetRootLayer()->Save(), "save material reveal sublayer");
    const QString scene = dir.filePath("root.usda");
    const auto root = UsdStage::CreateNew(scene.toStdString());
    root->GetRootLayer()->SetSubLayerPaths({ "nested/material.usda" });
    require(root->GetRootLayer()->Save(), "save material reveal root");
    auto* current = stageviz::session();
    require(current->loadFromFile(scene, stageviz::Session::None), "load material reveal fixture");
    stageviz::MaterialEntry entry;
    entry.materialPath = SdfPath("/Material");
    entry.shaderPath = SdfPath("/Material/Image");
    entry.shaderId = "ND_image_color3";
    stageviz::MaterialTree tree;
    tree.resize(640, 800);
    tree.setMaterials({ entry });
    tree.show();
    tree.expandAll();
    QCoreApplication::processEvents();
    const auto menuTarget = [&](const char* input) {
        QTreeWidgetItem* row = nullptr;
        const QString path = QStringLiteral("/Material/Image.inputs:%1").arg(input);
        QTreeWidgetItemIterator it(&tree);
        while (*it) {
            if ((*it)->data(0, Qt::UserRole).toString() == path)
                row = *it;
            ++it;
        }
        require(row, "find material file input row");
        tree.scrollToItem(row);
        const QPoint point = tree.visualItemRect(row).center();
        QString target;
        bool inspected = false;
        QTimer::singleShot(0, &tree, [&]() {
            auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
            require(menu, "open material input context menu");
            const auto actions = menu->actions();
            for (int i = 0; i < actions.size(); ++i) {
                QAction* action = actions[i];
                if (action->objectName() != "materialRevealFile")
                    continue;
                require(i > 0 && actions[i - 1]->isSeparator(), "file reveal follows a divider");
                require(action->isEnabled(), "material file reveal is enabled");
#ifdef Q_OS_MAC
                require(action->text() == "Reveal in Finder", "macOS file reveal label");
#elif defined(Q_OS_WIN)
                require(action->text() == "Reveal in Explorer", "Windows file reveal label");
#else
                require(action->text() == "Reveal in folder", "file reveal label");
#endif
                target = action->data().toString();
                require(action->toolTip() == target, "file reveal tooltip contains full path");
            }
            inspected = true;
            menu->close();
        });
        QContextMenuEvent event(QContextMenuEvent::Mouse, point, tree.viewport()->mapToGlobal(point));
        QApplication::sendEvent(tree.viewport(), &event);
        require(inspected, "inspect material file context menu");
        return target;
    };
    require(menuTarget("file") == texture, "material texture resolves relative to its authored sublayer");
    require(menuTarget("missing").isEmpty(), "missing material asset has no reveal action");
    require(menuTarget("empty").isEmpty(), "empty material asset has no reveal action");
    require(menuTarget("text").isEmpty(), "string inputs are not treated as files");
    const auto attr = current->stage()->GetAttributeAtPath(SdfPath("/Material/Image.inputs:file"));
    require(attr.Set(SdfAssetPath(texture.toStdString())), "author absolute texture path");
    require(menuTarget("file") == texture, "material reveal reads the current absolute asset value");
    require(attr.Set(SdfAssetPath(dir.path().toStdString())), "author directory asset path");
    require(menuTarget("file").isEmpty(), "directory assets are not offered as revealable files");
}

void
geometrySubsetGuiApi()
{
    QTemporaryDir directory;
    const QString file = directory.filePath("subsets.usda");
    const auto fixture = UsdStage::CreateNew(file.toStdString());
    UsdGeomXform::Define(fixture, SdfPath("/World"));
    const auto mesh = UsdGeomMesh::Define(fixture, SdfPath("/World/Mesh"));
    mesh.CreateFaceVertexCountsAttr().Set(VtArray<int> { 3, 3 });
    mesh.CreateFaceVertexIndicesAttr().Set(VtArray<int> { 0, 1, 2, 0, 2, 3 });
    mesh.CreatePointsAttr().Set(
        VtArray<GfVec3f> { GfVec3f(0, 0, 0), GfVec3f(1, 0, 0), GfVec3f(1, 1, 0), GfVec3f(0, 1, 0) });
    mesh.AddTranslateOp().Set(GfVec3d(1, 2, 3));
    mesh.GetPrim().SetCustomDataByKey(TfToken("test"), VtValue(1));
    const auto front = UsdGeomSubset::CreateGeomSubset(mesh, TfToken("Front"), UsdGeomTokens->face, VtArray<int> { 0 },
                                                       TfToken("materialBind"));
    const auto back = UsdGeomSubset::CreateGeomSubset(mesh, TfToken("Back"), UsdGeomTokens->face, VtArray<int> { 1 },
                                                      TfToken("materialBind"));
    const auto red = UsdShadeMaterial::Define(fixture, SdfPath("/World/Looks/Red"));
    const auto blue = UsdShadeMaterial::Define(fixture, SdfPath("/World/Looks/Blue"));
    require(UsdShadeMaterialBindingAPI::Apply(front.GetPrim()).Bind(red), "bind front subset material");
    require(UsdShadeMaterialBindingAPI::Apply(back.GetPrim()).Bind(blue), "bind back subset material");
    const auto instance = UsdGeomXform::Define(fixture, SdfPath("/Instance")).GetPrim();
    require(instance.GetReferences().AddInternalReference(SdfPath("/World")), "reference subset fixture instance");
    instance.SetInstanceable(true);
    require(fixture->GetRootLayer()->Save(), "save subset presentation fixture");

    stageviz::OutlinerView outliner;
    stageviz::PropertyView properties;
    auto* current = stageviz::session();
    require(current->loadFromFile(file), "load subset presentation fixture");
    QCoreApplication::processEvents();
    auto* tree = outliner.findChild<stageviz::OutlinerTree*>("outlinerTree");
    auto* propertyTree = properties.findChild<stageviz::PropertyTree*>("propertyTree");
    require(tree && propertyTree, "find outliner and property trees");
    const auto findProperty = [&](const SdfPath& path) -> stageviz::PropertyItem* {
        std::function<stageviz::PropertyItem*(QTreeWidgetItem*)> find =
            [&](QTreeWidgetItem* parent) -> stageviz::PropertyItem* {
            for (int i = 0; i < parent->childCount(); ++i) {
                auto* item = dynamic_cast<stageviz::PropertyItem*>(parent->child(i));
                if (item && item->propertyPath() == path)
                    return item;
                if (auto* child = find(parent->child(i)))
                    return child;
            }
            return nullptr;
        };
        return find(propertyTree->invisibleRootItem());
    };
    const auto waitUntil = [](const std::function<bool()>& predicate) {
        QElapsedTimer timer;
        timer.start();
        do {
            QCoreApplication::processEvents();
            if (predicate())
                return true;
            QThread::msleep(10);
        } while (timer.elapsed() < 5000);
        return false;
    };
    std::function<void(QTreeWidgetItem*)> checkOutliner = [&](QTreeWidgetItem* parent) {
        for (int i = 0; i < parent->childCount(); ++i) {
            const auto* item = parent->child(i);
            const SdfPath path(item->data(0, stageviz::PrimItem::Path).toString().toStdString());
            const auto prim = current->stage()->GetPrimAtPath(path);
            require(!prim || !prim.IsA<UsdGeomSubset>(), "outliner excludes ordinary and proxy subset rows");
            checkOutliner(parent->child(i));
        }
    };
    checkOutliner(tree->invisibleRootItem());
    current->commandStack()->execute(new stageviz::Command(stageviz::selectPaths({ SdfPath("/World/Mesh") })));
    const auto sections = propertyTree->findItems("subsets", Qt::MatchExactly | Qt::MatchRecursive, 0);
    require(sections.size() == 1 && sections.first()->childCount() == 2 && sections.first()->text(1) == "2 values"
                && sections.first()->parent()->text(0) == "Attributes",
            "owning mesh presents both geometry subsets under Attributes");
    const auto topSection = [&](const QString& name) {
        const auto items = propertyTree->findItems(name, Qt::MatchExactly, 0);
        return items.isEmpty() ? static_cast<QTreeWidgetItem*>(nullptr) : items.first();
    };
    const auto* primSectionAtStart = topSection("Prim");
    const auto* compositionSectionAtStart = topSection("Composition");
    const auto* metadataSectionAtStart = topSection("Metadata");
    const auto* attributesSectionAtStart = topSection("Attributes");
    const auto* relationshipsSectionAtStart = topSection("Relationships");
    require(primSectionAtStart && primSectionAtStart->isExpanded() && compositionSectionAtStart
                && compositionSectionAtStart->isExpanded() && metadataSectionAtStart
                && metadataSectionAtStart->isExpanded() && attributesSectionAtStart
                && attributesSectionAtStart->isExpanded() && relationshipsSectionAtStart
                && relationshipsSectionAtStart->isExpanded(),
            "top-level property sections start expanded");
    require(!sections.first()->isExpanded(), "nested subsets starts collapsed");
    bool attributeCountOk = false;
    bool relationshipCountOk = false;
    attributesSectionAtStart->text(1).toInt(&attributeCountOk);
    relationshipsSectionAtStart->text(1).toInt(&relationshipCountOk);
    require(attributeCountOk && relationshipCountOk, "Attributes and Relationships show their item counts");
    propertyTree->expandItem(sections.first()->parent());
    auto* transform = findProperty(SdfPath("/World/Mesh.xformOp:translate"));
    require(transform, "mesh exposes its transform property");
    propertyTree->collapseItem(transform);
    propertyTree->expandItem(transform);
    auto* attributes = sections.first()->parent();
    propertyTree->collapseItem(attributes);
    propertyTree->expandItem(attributes);
    auto* primSection = propertyTree->findItems("Prim", Qt::MatchExactly, 0).first();
    propertyTree->collapseItem(primSection);
    const SdfPath indicesPath("/World/Mesh/Front.indices");
    auto* indices = findProperty(indicesPath);
    require(indices && indices->text(1) == "1 values", "subset indices show their array size");
    propertyTree->expandItem(indices);
    require(indices->childCount() == 1 && indices->child(0)->text(1) == "0", "expanding indices loads face indices");
    auto* binding = findProperty(SdfPath("/World/Mesh/Front.material:binding"));
    require(binding && binding->valuePath() == red.GetPath(), "subset property row exposes its resolved material");

    const auto drain = []() {
        for (int i = 0; i < 6; ++i) {
            QThreadPool::globalInstance()->waitForDone();
            QCoreApplication::sendPostedEvents(nullptr, 0);
            QCoreApplication::processEvents();
        }
    };
    // Editing the property uses the existing undoable array editor.
    current->commandStack()->clear();
    indices->child(0)->setText(1, "1");
    drain();
    const auto authoredIndices = [&]() {
        VtIntArray value;
        current->stage()->GetAttributeAtPath(indicesPath).Get(&value);
        return value;
    };
    require(waitUntil([&]() { return authoredIndices() == VtIntArray { 1 }; }),
            "subset indices edit authors the property");
    require(current->commandStack()->canUndo(), "subset property edit registers an undo command");
    current->commandStack()->undo();
    drain();
    require(waitUntil([&]() { return authoredIndices() == VtIntArray { 0 }; }), "undo restores subset indices");
    require(!current->commandStack()->canUndo(), "one array edit creates exactly one undo step");
    current->commandStack()->redo();
    drain();
    require(waitUntil([&]() { return authoredIndices() == VtIntArray { 1 }; }), "redo restores subset indices edit");
    current->commandStack()->execute(
        new stageviz::Command(stageviz::bindMaterial({ front.GetPath() }, blue.GetPath())));
    require(waitUntil([&]() {
                auto* item = findProperty(SdfPath("/World/Mesh/Front.material:binding"));
                return item && item->valuePath() == blue.GetPath();
            }),
            "material-binding notices refresh the owning mesh properties");
    checkOutliner(tree->invisibleRootItem());

    current->commandStack()->execute(new stageviz::Command(stageviz::selectPaths({ SdfPath("/Instance/Mesh") })));
    attributes = propertyTree->findItems("Attributes", Qt::MatchExactly, 0).first();
    transform = findProperty(SdfPath("/Instance/Mesh.xformOp:translate"));
    primSection = propertyTree->findItems("Prim", Qt::MatchExactly, 0).first();
    require(attributes->isExpanded() && transform && transform->isExpanded() && !primSection->isExpanded(),
            "property expansion state persists across prim selections");
    indices = findProperty(SdfPath("/Instance/Mesh/Front.indices"));
    require(indices, "proxy geometry exposes subset properties");
    propertyTree->expandItem(indices);
    auto* element = dynamic_cast<stageviz::PropertyItem*>(indices->child(0));
    require(element && !element->valueEditable(), "proxy subset indices are inspectable and read-only");

    tree->expandAll();
    QCoreApplication::processEvents();
    const auto selectedRows = [&]() {
        QList<SdfPath> result;
        std::function<void(QTreeWidgetItem*)> visit = [&](QTreeWidgetItem* parent) {
            for (int i = 0; i < parent->childCount(); ++i) {
                auto* child = parent->child(i);
                if (tree->isItemSelected(child))
                    result.append(SdfPath(child->data(0, stageviz::PrimItem::Path).toString().toStdString()));
                visit(child);
            }
        };
        visit(tree->invisibleRootItem());
        return result;
    };
    for (const SdfPath& owner : { SdfPath("/World/Mesh"), SdfPath("/Instance/Mesh") }) {
        const SdfPath subsetPath = owner.AppendChild(TfToken("Front"));
        current->commandStack()->execute(new stageviz::Command(stageviz::selectPaths({ subsetPath })));
        QCoreApplication::processEvents();
        require(current->selectionList()->paths() == QList<SdfPath> { subsetPath },
                "Session preserves selected ordinary and proxy subset paths after UI projection");
        require(selectedRows() == QList<SdfPath> { owner }, "Outliner represents subset selection on its parent mesh");
        auto* directIndices = findProperty(subsetPath.AppendProperty(TfToken("indices")));
        require(directIndices && directIndices->parent()->text(0) == "Attributes",
                "PropertyTree inspects selected subset directly");
        require(propertyTree->findItems("subsets", Qt::MatchExactly | Qt::MatchRecursive, 0).isEmpty(),
                "selected subset does not become its parent's property inspector");
        current->commandStack()->execute(
            new stageviz::Command(stageviz::selectPaths({ subsetPath, owner.AppendChild(TfToken("Back")) })));
        QCoreApplication::processEvents();
        require(current->selectionList()->paths().size() == 2 && selectedRows() == QList<SdfPath> { owner },
                "multiple stored subset paths project to one Outliner row without feedback");
    }
    current->commandStack()->execute(new stageviz::Command(stageviz::selectPaths({ mesh.GetPath() })));
    auto* subsetIndices = findProperty(front.GetPath().AppendProperty(TfToken("indices")));
    auto* subsetRow = dynamic_cast<stageviz::PropertyItem*>(subsetIndices ? subsetIndices->parent() : nullptr);
    require(subsetRow && subsetRow->valuePath() == front.GetPath(),
            "subset property group exposes its exact path for the Select action");
}

void
outlinerClearOpinionsMenuApi()
{
    stageviz::OutlinerView view;
    view.resize(500, 400);
    view.show();
    auto* current = stageviz::session();
    require(current->newStage(), "new reset menu fixture");
    const auto stage = current->stage();
    const auto root = stage->GetRootLayer();
    const auto weak = SdfLayer::CreateAnonymous("reset-menu-base.usda");
    require(weak->ImportFromString("#usda 1.0\ndef Sphere \"Sphere\" { }\n"), "base menu geometry");
    root->SetSubLayerPaths({ weak->GetIdentifier() });
    stage->GetPrimAtPath(SdfPath("/Sphere")).GetAttribute(TfToken("visibility")).Set(TfToken("invisible"));
    current->commandStack()->execute(new stageviz::Command(stageviz::selectPaths({ SdfPath("/Sphere") })));
    for (int i = 0; i < 6; ++i) {
        QThreadPool::globalInstance()->waitForDone();
        QCoreApplication::sendPostedEvents(nullptr, 0);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    }
    auto* tree = view.findChild<stageviz::OutlinerTree*>("outlinerTree");
    require(tree, "find reset menu tree");
    tree->expandAll();
    auto* row = tree->findItems("Sphere", Qt::MatchExactly | Qt::MatchRecursive).value(0);
    require(row, "find reset menu prim row");
    const auto inspect = [&](bool locked) {
        QStringList labels;
        bool enabled = false;
        QTimer::singleShot(0, tree, [&]() {
            for (auto* widget : QApplication::allWidgets()) {
                auto* menu = qobject_cast<QMenu*>(widget);
                if (!menu || menu->objectName() != "clearOpinionsMenu")
                    continue;
                enabled = menu->menuAction()->isEnabled();
                for (auto* action : menu->actions())
                    labels.append(action->isSeparator() ? "separator" : action->text());
            }
            for (auto* widget : QApplication::topLevelWidgets()) {
                if (auto* menu = qobject_cast<QMenu*>(widget); menu && menu->isVisible())
                    menu->close();
            }
        });
        const QPoint point = tree->visualItemRect(row).center();
        QContextMenuEvent event(QContextMenuEvent::Mouse, point, tree->viewport()->mapToGlobal(point));
        QApplication::sendEvent(tree->viewport(), &event);
        require(labels
                    == (locked ? QStringList { "Clear", "All" }
                               : QStringList { "Clear", "All", "separator", "Visibility" }),
                "reset menu shows only edit-layer property groups below All and divider");
        require(enabled != locked, "locked edit layer disables reset menu");
    };
    inspect(false);
    root->SetPermissionToEdit(false);
    inspect(true);
    root->SetPermissionToEdit(true);
}

void
outlinerLayerColorsApi()
{
    stageviz::LayerTree layers;
    layers.resize(420, 300);
    layers.show();
    stageviz::OutlinerView view;
    view.resize(420, 300);
    view.show();
    auto* current = stageviz::session();
    require(current->newStage(), "new colored Outliner fixture");
    const auto stage = current->stage();
    const auto root = stage->GetRootLayer();
    const auto child = SdfLayer::CreateAnonymous("colored-child.usda");
    root->SetSubLayerPaths({ child->GetIdentifier() });
    UsdGeomXform::Define(stage, SdfPath("/RootOwned"));
    require(current->setEditLayer(child), "select colored child layer");
    UsdGeomXform::Define(stage, SdfPath("/ChildOwned"));
    require(current->setEditLayer(root), "restore colored root layer");
    auto* tree = view.findChild<stageviz::OutlinerTree*>("outlinerTree");
    require(tree, "find colored Outliner tree");
    const auto drain = []() {
        for (int i = 0; i < 6; ++i) {
            QThreadPool::globalInstance()->waitForDone();
            QCoreApplication::sendPostedEvents(nullptr, 0);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        }
    };
    const auto find = [&](const QString& path) -> QTreeWidgetItem* {
        QTreeWidgetItemIterator it(tree);
        while (*it) {
            if ((*it)->data(0, stageviz::PrimItem::Path).toString() == path)
                return *it;
            ++it;
        }
        return nullptr;
    };
    const auto strip = [&](const QString& path, int column = 0) {
        auto* row = find(path);
        require(row, "find colored row");
        tree->scrollToItem(row);
        drain();
        const QRect rect = tree->visualItemRect(row);
        const QImage image = tree->viewport()->grab().toImage();
        return image.pixelColor(qRound((column * 3 + 1) * image.devicePixelRatio()),
                                qRound(rect.center().y() * image.devicePixelRatio()));
    };
    const auto layerStrip = [&](const QString& identifier) {
        QTreeWidgetItemIterator it(&layers);
        while (*it && static_cast<stageviz::LayerItem*>(*it)->identifier() != identifier)
            ++it;
        require(*it, "find colored layer row");
        auto* row = *it;
        layers.setCurrentItem(row);
        layers.scrollToItem(row);
        drain();
        const QImage image = layers.viewport()->grab().toImage();
        return image.pixelColor(qRound(image.devicePixelRatio()),
                                qRound(layers.visualItemRect(row).center().y() * image.devicePixelRatio()));
    };
    const QString rootId = QString::fromStdString(root->GetIdentifier());
    const QString childId = QString::fromStdString(child->GetIdentifier());
    const QColor red("#d04030");
    const QColor blue("#3060c0");
    current->setLayerColor(rootId, red);
    current->setLayerColor(childId, blue);
    drain();
    tree->expandAll();
    require(find("/ChildOwned")->data(0, stageviz::PrimItem::StrongestLayer).toString() == childId,
            "row identifies its strongest prim spec layer");
    require(strip("/RootOwned") == red && strip("/ChildOwned") == blue, "row starts show assigned layer colors");
    UsdGeomXform::Define(stage, SdfPath("/SameLayerSource"));
    const auto sameLayer = UsdGeomXform::Define(stage, SdfPath("/SameLayerCopy")).GetPrim();
    sameLayer.GetReferences().AddInternalReference(SdfPath("/SameLayerSource"));
    drain();
    require(find("/SameLayerCopy")->data(0, stageviz::PrimItem::CompositionLayers).toStringList()
                == QStringList { rootId },
            "multiple specs from one layer contribute one color strip");
    layers.refresh();
    layers.expandAll();
    require(layerStrip(rootId) == red && layerStrip(childId) == blue,
            "Layer Editor root and sublayer strips match colors while selected");
    current->commandStack()->execute(new stageviz::Command(stageviz::selectPaths({ SdfPath("/ChildOwned") })));
    drain();
    QElapsedTimer selectedPaint;
    selectedPaint.start();
    QColor selectedColor;
    do {
        selectedColor = strip("/ChildOwned");
        if (selectedColor == blue)
            break;
        QThread::msleep(5);
    } while (selectedPaint.elapsed() < 2000);
    require(selectedColor == blue, "color strip remains visible over selected row");
    current->commandStack()->execute(new stageviz::Command(stageviz::hidePaths({ SdfPath("/ChildOwned") }, false)));
    drain();
    const QStringList expectedLayers { childId, rootId };
    for (int i = 0; i < 100; ++i)
        require(find("/ChildOwned")->data(0, stageviz::PrimItem::CompositionLayers).toStringList() == expectedLayers,
                "cached composition lists contributing layers from weak to strong");
    require(find("/ChildOwned")->data(0, stageviz::PrimItem::StrongestLayer).toString() == rootId,
            "strongest-layer role still identifies the override layer");
    require(strip("/ChildOwned") == blue && strip("/ChildOwned", 1) == red,
            "override adds its color to the right of the base layer while selected");
    current->commandStack()->execute(new stageviz::Command(stageviz::clearOpinions({ SdfPath("/ChildOwned") })));
    drain();
    require(strip("/ChildOwned") == blue && strip("/ChildOwned", 1) != red,
            "reset override restores the single underlying layer color");
    current->commandStack()->undo();
    drain();
    require(strip("/ChildOwned") == blue && strip("/ChildOwned", 1) == red,
            "undo restores the full composition marker");
    current->setLayerColor(rootId, QColor());
    drain();
    require(strip("/RootOwned") != red && strip("/ChildOwned") == blue && strip("/ChildOwned", 1) != red,
            "clearing a layer color removes only its composition strip");
    require(layerStrip(rootId) != red && layerStrip(childId) == blue,
            "clearing root color removes its Layer Editor strip and keeps the sublayer color");
}

void
outlinerEditLayerFontApi()
{
    stageviz::OutlinerView view;
    auto* current = stageviz::session();
    require(current->newStage(), "new Outliner font fixture");
    const auto stage = current->stage();
    const auto root = stage->GetRootLayer();
    const auto child = SdfLayer::CreateAnonymous("font-child.usda");
    root->SetSubLayerPaths({ child->GetIdentifier() });
    UsdGeomXform::Define(stage, SdfPath("/RootOwned"));
    const auto payloadStage = UsdStage::CreateInMemory();
    UsdGeomXform::Define(payloadStage, SdfPath("/Asset"));
    UsdGeomCube::Define(payloadStage, SdfPath("/Asset/Cube"));
    const auto payload = UsdGeomXform::Define(stage, SdfPath("/Payload")).GetPrim();
    require(payload.GetPayloads().AddPayload(payloadStage->GetRootLayer()->GetIdentifier(), SdfPath("/Asset")),
            "add font fixture payload");
    require(current->setEditLayer(child), "select font fixture sublayer");
    UsdGeomXform::Define(stage, SdfPath("/ChildOwned"));
    require(current->setEditLayer(root), "select root edit layer");
    auto* tree = view.findChild<stageviz::OutlinerTree*>("outlinerTree");
    require(tree, "find Outliner font tree");
    const auto drain = []() {
        for (int i = 0; i < 6; ++i) {
            QThreadPool::globalInstance()->waitForDone();
            QCoreApplication::sendPostedEvents(nullptr, 0);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        }
    };
    const auto italic = [&](const QString& path) {
        QTreeWidgetItemIterator it(tree);
        while (*it) {
            if ((*it)->data(0, stageviz::PrimItem::Path).toString() == path)
                return (*it)->font(0).italic();
            ++it;
        }
        throw std::runtime_error("missing Outliner font row");
    };
    drain();
    require(!italic("/") && !italic("/RootOwned") && italic("/ChildOwned"),
            "only prims absent from the root edit layer are italic");
    require(!italic("/Payload") && italic("/Payload/Cube"),
            "payload root uses normal font while external contents are italic");
    require(current->setEditLayer(child), "switch to child edit layer");
    drain();
    require(!italic("/") && italic("/RootOwned") && !italic("/ChildOwned"),
            "italics refresh when the edit layer changes");
    require(current->setEditLayer(root), "restore root edit layer");
    drain();
    current->commandStack()->execute(new stageviz::Command(stageviz::hidePaths({ SdfPath("/ChildOwned") }, false)));
    drain();
    require(root->GetPrimAtPath(SdfPath("/ChildOwned")) && !italic("/ChildOwned"),
            "authoring an edit-layer override removes italics");
    current->commandStack()->execute(new stageviz::Command(stageviz::clearOpinions({ SdfPath("/ChildOwned") })));
    drain();
    require(!root->GetPrimAtPath(SdfPath("/ChildOwned")) && italic("/ChildOwned"),
            "resetting the override restores italics");
    current->commandStack()->undo();
    drain();
    require(!italic("/ChildOwned"), "undo restores the override and its normal font");
    current->commandStack()->redo();
    drain();
    require(italic("/ChildOwned"), "redo removes the override and restores italics");
}

void
outlinerDefinedPrimsApi()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary defined prims directory");
    const auto fixture = UsdStage::CreateInMemory();
    fixture->DefinePrim(SdfPath("/Source"), TfToken("Xform"));
    UsdGeomCube::Define(fixture, SdfPath("/Source/Cube"));
    const UsdPrim instance = fixture->DefinePrim(SdfPath("/Instance"), TfToken("Xform"));
    require(instance.GetReferences().AddInternalReference(SdfPath("/Source")), "reference instance source");
    require(instance.SetInstanceable(true), "enable fixture instancing");
    fixture->DefinePrim(SdfPath("/UntypedGroup"));
    fixture->DefinePrim(SdfPath("/Flattened_Prototype_UserGroup"));

    const QString assetPath = dir.filePath("asset.usda");
    const auto asset = UsdStage::CreateNew(assetPath.toStdString());
    UsdGeomCube::Define(asset, SdfPath("/Geometry"));
    require(asset->GetRootLayer()->Save(), "save payload fixture");
    const QString file = dir.filePath("flattened.usda");
    require(fixture->Export(file.toStdString()), "flatten instance fixture");
    const auto flattened = UsdStage::Open(file.toStdString());
    require(flattened->DefinePrim(SdfPath("/Inactive"), TfToken("Xform")).SetActive(false), "deactivate fixture prim");
    flattened->OverridePrim(SdfPath("/UnresolvedOver/Nested"));
    const UsdPrim payload = flattened->DefinePrim(SdfPath("/Payload"), TfToken("Xform"));
    require(payload.GetPayloads().AddPayload(assetPath.toStdString(), SdfPath("/Geometry")), "add payload fixture");
    require(flattened->GetRootLayer()->Save(), "save unloaded payload fixture");

    stageviz::OutlinerView view;
    auto* current = stageviz::session();
    require(current->loadFromFile(file, stageviz::Session::None), "load flattened stage with unloaded payload");
    auto* tree = view.findChild<stageviz::OutlinerTree*>("outlinerTree");
    require(tree, "find defined prim Outliner");
    tree->setDisplayFilters({}, {}, false);
    const auto drain = []() {
        for (int i = 0; i < 6; ++i) {
            QThreadPool::globalInstance()->waitForDone();
            QCoreApplication::sendPostedEvents(nullptr, 0);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        }
    };
    const auto find = [&](const SdfPath& path) -> QTreeWidgetItem* {
        QTreeWidgetItemIterator it(tree);
        while (*it) {
            if ((*it)->data(0, stageviz::PrimItem::Path).toString() == QString::fromStdString(path.GetString()))
                return *it;
            ++it;
        }
        return nullptr;
    };
    drain();
    const auto stage = current->stage();
    int helperCount = 0;
    SdfPath helperPath;
    for (const UsdPrim& prim : stage->GetPseudoRoot().GetAllChildren()) {
        if (!prim.IsDefined()) {
            require(!find(prim.GetPath()), "undefined root excluded from Outliner");
            if (prim.GetName().GetString().find("Flattened_Prototype_") == 0) {
                ++helperCount;
                helperPath = prim.GetPath();
            }
        }
    }
    require(helperCount > 0, "USD flattening produced undefined prototype roots");
    require(!find(SdfPath("/UnresolvedOver/Nested")), "undefined descendants excluded");
    require(find(SdfPath("/UntypedGroup")) && find(SdfPath("/UntypedGroup"))->isHidden(),
            "defined untyped group remains in the model but is hidden by default");
    require(find(SdfPath("/Flattened_Prototype_UserGroup")),
            "defined group with prototype-like name remains in the model");
    require(find(SdfPath("/Inactive")), "inactive defined prim remains visible");
    require(find(SdfPath("/Payload")) && !stage->GetPrimAtPath(SdfPath("/Payload")).IsLoaded(),
            "unloaded payload remains visible");
    require(stage->GetPrimAtPath(SdfPath("/Instance")).IsInstance() && find(SdfPath("/Instance/Cube")),
            "instance and its proxy geometry remain visible");

    tree->setDisplayFilters({}, {}, true);
    drain();
    require(find(helperPath) && find(SdfPath("/UnresolvedOver/Nested")),
            "Untyped display option includes typeless over prims");

    tree->setDisplayFilters({}, {}, false);
    drain();
    const SdfPath changing("/Changing");
    stage->OverridePrim(changing);
    drain();
    require(!find(changing), "new undefined prim stays hidden during resync");
    stage->DefinePrim(changing);
    stage->DefinePrim(changing.AppendChild(TfToken("Child")));
    drain();
    require(find(changing) && find(changing.AppendChild(TfToken("Child"))), "newly defined subtree enters the model");
    stage->GetRootLayer()->GetPrimAtPath(changing)->SetSpecifier(SdfSpecifierOver);
    drain();
    require(!find(changing) && !find(changing.AppendChild(TfToken("Child"))),
            "undefined subtree removed during resync");
    stage->DefinePrim(changing);
    drain();
    require(find(changing) && find(changing.AppendChild(TfToken("Child"))), "redefined subtree returns during resync");
}

void
outlinerEmptyGroupCheckboxApi()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary empty group checkbox directory");
    const auto asset = UsdStage::CreateNew(dir.filePath("asset.usda").toStdString());
    UsdGeomXform::Define(asset, SdfPath("/Asset"));
    require(asset->GetRootLayer()->Save(), "save checkbox asset");
    const QString layerFile = dir.filePath("branch.usda");
    const auto branch = UsdStage::CreateNew(layerFile.toStdString());
    UsdGeomXform::Define(branch, SdfPath("/World/Branch"));
    const auto branchGate = UsdGeomXform::Define(branch, SdfPath("/World/Branch/Gate")).GetPrim();
    require(branchGate.GetPayloads().AddPayload("asset.usda", SdfPath("/Asset")), "author branch payload");
    require(branch->GetRootLayer()->Save(), "save checkbox branch");
    const QString file = dir.filePath("scene.usda");
    const auto fixture = UsdStage::CreateNew(file.toStdString());
    UsdGeomXform::Define(fixture, SdfPath("/World/Branch"));
    const auto sibling = UsdGeomXform::Define(fixture, SdfPath("/World/Sibling")).GetPrim();
    require(sibling.GetPayloads().AddPayload("asset.usda", SdfPath("/Asset")), "author sibling payload");
    UsdGeomCube::Define(fixture, SdfPath("/World/AlwaysVisible"));
    fixture->GetRootLayer()->SetSubLayerPaths({ "branch.usda" });
    require(fixture->GetRootLayer()->Save(), "save checkbox scene");

    stageviz::OutlinerView view;
    auto* current = stageviz::session();
    require(current->loadFromFile(file, stageviz::Session::None), "load checkbox scene");
    auto* tree = view.findChild<stageviz::OutlinerTree*>("outlinerTree");
    require(tree, "find empty group checkbox tree");
    const auto drain = []() {
        for (int i = 0; i < 6; ++i) {
            QThreadPool::globalInstance()->waitForDone();
            QCoreApplication::sendPostedEvents(nullptr, 0);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        }
    };
    const auto state = [&](const QString& path) {
        QTreeWidgetItemIterator it(tree);
        while (*it) {
            if ((*it)->data(0, stageviz::PrimItem::Path).toString() == path)
                return (*it)->checkState(0);
            ++it;
        }
        throw std::runtime_error("missing empty group checkbox row");
    };
    const auto run = [&](stageviz::Command command) {
        current->commandStack()->execute(new stageviz::Command(std::move(command)));
        drain();
    };
    run(stageviz::loadPayloads({ SdfPath("/World/Branch/Gate"), SdfPath("/World/Sibling") }));
    for (int i = 0; i < 100; ++i)
        require(state("/") == Qt::Checked, "loaded payloads stay checked; ordinary geometry is excluded");
    run(stageviz::setLayerMuted(layerFile, true));
    require(state("/World/Branch") == Qt::Unchecked && state("/World") == Qt::PartiallyChecked
                && state("/") == Qt::PartiallyChecked,
            "empty group contributes unchecked after its payload layer is muted");
    current->commandStack()->undo();
    drain();
    require(state("/") == Qt::Checked, "unmuting restores cached parent state");
    current->commandStack()->redo();
    drain();
    require(state("/") == Qt::PartiallyChecked, "redo invalidates cached aggregate");
    current->commandStack()->undo();
    drain();
    run(stageviz::newPrimPath(SdfPath("/World"), "Target", TfToken("Xform"), false));
    require(state("/World/Target") == Qt::Unchecked && state("/") == Qt::PartiallyChecked,
            "inserting an empty group invalidates checked parent cache");
    run(stageviz::movePath({ SdfPath("/World/Branch") }, SdfPath("/World/Target"), -1));
    require(state("/World/Target") == Qt::Checked && state("/") == Qt::Checked,
            "moving populated children into the empty group invalidates both branches");
    current->commandStack()->undo();
    drain();
    require(state("/") == Qt::PartiallyChecked, "undoing the move restores the empty group");
    current->commandStack()->undo();
    drain();
    require(state("/") == Qt::Checked, "removing the empty group invalidates the parent cache");
    run(stageviz::unloadPayloads({ SdfPath("/World/Branch/Gate") }));
    require(state("/") == Qt::PartiallyChecked, "unloading a gate invalidates cached loaded state");
    current->commandStack()->undo();
    drain();
    require(state("/") == Qt::Checked, "undo restores cached gate load state");
}

void
outlinerInstancePayloadResyncApi()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary instance payload directory");

    const QString assetPath = dir.filePath(QStringLiteral("payload_asset.usda"));
    const auto assetStage = UsdStage::CreateNew(assetPath.toStdString());
    require(bool(assetStage), "create payload asset stage");
    assetStage->DefinePrim(SdfPath("/Geometry"), TfToken("Xform"));
    assetStage->SetDefaultPrim(assetStage->GetPrimAtPath(SdfPath("/Geometry")));
    require(assetStage->GetRootLayer()->Save(), "save payload asset stage");

    const QString scenePath = dir.filePath(QStringLiteral("instance_payload_scene.usda"));
    const auto sourceStage = UsdStage::CreateNew(scenePath.toStdString());
    require(bool(sourceStage), "create instance payload scene");
    sourceStage->DefinePrim(SdfPath("/World"), TfToken("Xform"));
    const UsdPrim source = sourceStage->DefinePrim(SdfPath("/World/Source"), TfToken("Xform"));
    source.SetInstanceable(true);

    const UsdPrim first = sourceStage->DefinePrim(SdfPath("/World/First"), TfToken("Xform"));
    require(first.GetReferences().AddInternalReference(source.GetPath()), "author first instance reference");
    first.SetInstanceable(true);
    const UsdPrim second = sourceStage->DefinePrim(SdfPath("/World/Second"), TfToken("Xform"));
    require(second.GetReferences().AddInternalReference(source.GetPath()), "author second instance reference");
    second.SetInstanceable(true);

    const UsdPrim payload = sourceStage->DefinePrim(SdfPath("/World/Source/GeometryPayload"), TfToken("Xform"));
    require(payload.GetPayloads().AddPayload(assetPath.toStdString(), SdfPath("/Geometry")),
            "author payload below instance source");
    require(sourceStage->GetRootLayer()->Save(), "save instance payload scene");

    stageviz::Session* currentSession = stageviz::session();
    require(currentSession, "application session is available");
    stageviz::OutlinerView view;
    require(currentSession->loadFromFile(scenePath, stageviz::Session::None), "load instance payload scene unloaded");
    QCoreApplication::processEvents();

    auto* tree = view.findChild<stageviz::OutlinerTree*>(QStringLiteral("outlinerTree"));
    require(tree, "outliner view contains its OutlinerTree");
    require(tree->payloadEnabled(), "Outliner enables payload rows for LoadNone stages");

    const SdfPath firstPayloadPath("/World/First/GeometryPayload");
    const SdfPath secondPayloadPath("/World/Second/GeometryPayload");
    const auto findPathItem = [](QTreeWidget* widget, const SdfPath& path) -> QTreeWidgetItem* {
        const QString wanted = QString::fromStdString(path.GetString());
        std::function<QTreeWidgetItem*(QTreeWidgetItem*)> find = [&](QTreeWidgetItem* parent) {
            const int count = parent ? parent->childCount() : widget->topLevelItemCount();
            for (int i = 0; i < count; ++i) {
                QTreeWidgetItem* item = parent ? parent->child(i) : widget->topLevelItem(i);
                if (item->data(0, stageviz::PrimItem::Path).toString() == wanted)
                    return item;
                if (QTreeWidgetItem* child = find(item))
                    return child;
            }
            return static_cast<QTreeWidgetItem*>(nullptr);
        };
        return find(nullptr);
    };
    const auto drainWorkers = []() {
        for (int i = 0; i < 6; ++i) {
            QThreadPool::globalInstance()->waitForDone();
            QCoreApplication::sendPostedEvents(nullptr, 0);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        }
    };
    const auto waitUntil = [](const std::function<bool()>& predicate) {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 10000) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
            if (predicate())
                return true;
            QThread::msleep(10);
        }
        return predicate();
    };

    const UsdStageRefPtr stage = currentSession->stage();
    require(stage->GetPrimAtPath(firstPayloadPath).IsInstanceProxy(), "first payload is an instance proxy");
    require(stage->GetPrimAtPath(secondPayloadPath).IsInstanceProxy(), "second payload is an instance proxy");
    require(!stage->GetPrimAtPath(firstPayloadPath).IsLoaded(), "first instance payload starts unloaded");
    require(!stage->GetPrimAtPath(secondPayloadPath).IsLoaded(), "sibling instance payload starts unloaded");
    require(findPathItem(tree, firstPayloadPath), "Outliner shows the unloaded first instance payload");
    require(findPathItem(tree, firstPayloadPath)->checkState(0) == Qt::Unchecked,
            "Outliner marks the first instance payload as unloaded");

    currentSession->commandStack()->execute(new stageviz::Command(stageviz::loadPayloads({ firstPayloadPath })));
    drainWorkers();
    require(waitUntil([&]() {
                QTreeWidgetItem* item = findPathItem(tree, firstPayloadPath);
                return stage->GetPrimAtPath(firstPayloadPath).IsLoaded() && item && item->checkState(0) == Qt::Checked;
            }),
            "Outliner marks the loaded instance payload row checked");
    require(!stage->GetPrimAtPath(secondPayloadPath).IsLoaded(), "loading one instance leaves its sibling unloaded");
    require(findPathItem(tree, secondPayloadPath)->checkState(0) == Qt::Unchecked,
            "Outliner leaves the sibling instance payload unchecked");

    currentSession->commandStack()->undo();
    drainWorkers();
    require(waitUntil([&]() {
                QTreeWidgetItem* item = findPathItem(tree, firstPayloadPath);
                return !stage->GetPrimAtPath(firstPayloadPath).IsLoaded() && item
                       && item->checkState(0) == Qt::Unchecked;
            }),
            "Outliner marks the unloaded instance payload row unchecked after undo");

    currentSession->commandStack()->redo();
    drainWorkers();
    require(waitUntil([&]() {
                QTreeWidgetItem* item = findPathItem(tree, firstPayloadPath);
                return stage->GetPrimAtPath(firstPayloadPath).IsLoaded() && item && item->checkState(0) == Qt::Checked;
            }),
            "Outliner restores the loaded instance payload row after redo");
}

void
outlinerPayloadCheckboxApi(bool rapid)
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary checkbox fixture directory");
    const QString asset = dir.filePath("asset.usda");
    const QString scene = dir.filePath("scene.usda");
    {
        const auto stage = UsdStage::CreateNew(asset.toStdString());
        stage->DefinePrim(SdfPath("/Asset"), TfToken("Xform"));
        stage->DefinePrim(SdfPath("/Asset/Body"), TfToken("Cube"));
        require(stage->GetRootLayer()->Save(), "save checkbox payload asset");
    }
    {
        const auto stage = UsdStage::CreateNew(scene.toStdString());
        stage->DefinePrim(SdfPath("/World"), TfToken("Xform"));
        stage->DefinePrim(SdfPath("/World/Ordinary"), TfToken("Cube"));
        for (const char* path : { "/World/A", "/World/B" }) {
            const auto prim = stage->DefinePrim(SdfPath(path), TfToken("Xform"));
            require(prim.GetPayloads().AddPayload(asset.toStdString(), SdfPath("/Asset")), "add checkbox payload");
        }
        require(stage->GetRootLayer()->Save(), "save checkbox scene");
    }
    auto* current = stageviz::session();
    // This fixture tests checkbox/load policy behavior, independently of the
    // remembered-state autosaves covered by the dedicated state regressions.
    current->setPreserveState(false);
    stageviz::OutlinerView view;
    require(current->loadFromFile(scene, stageviz::Session::None), "load checkbox scene in Payloads mode");
    const auto drain = []() {
        for (int i = 0; i < 8; ++i) {
            QCoreApplication::sendPostedEvents(nullptr, 0);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
            QThreadPool::globalInstance()->waitForDone();
        }
    };
    drain();
    auto* tree = view.findChild<stageviz::OutlinerTree*>(QStringLiteral("outlinerTree"));
    require(tree && tree->payloadEnabled(), "payload checkbox tree available");
    const auto row = [&](const char* path) {
        for (QTreeWidgetItemIterator it(tree); *it; ++it) {
            if ((*it)->data(0, stageviz::PrimItem::Path).toString() == QLatin1String(path))
                return *it;
        }
        return static_cast<QTreeWidgetItem*>(nullptr);
    };
    const auto loaded = [&](const char* path) { return current->stage()->GetPrimAtPath(SdfPath(path)).IsLoaded(); };
    auto* stack = current->commandStack();
    stack->clear();
    if (rapid) {
        row("/World/A")->setCheckState(0, Qt::Checked);
        row("/World/A")->setCheckState(0, Qt::Unchecked);
        drain();
        require(!loaded("/World/A") && row("/World/A")->checkState(0) == Qt::Unchecked,
                "queued opposite clicks retain the last requested state");
        require(!stack->canUndo(), "cancelled checkbox batch adds no command");
        row("/World/A")->setCheckState(0, Qt::Checked);
        row("/World/A")->setCheckState(0, Qt::Unchecked);
        row("/World/A")->setCheckState(0, Qt::Checked);
        drain();
        require(loaded("/World/A") && !loaded("/World/B"), "odd click burst loads only its target");
        stack->undo();
        drain();
        require(!loaded("/World/A"), "coalesced checkbox batch is undoable");
        stack->redo();
        drain();
        require(loaded("/World/A"), "coalesced checkbox batch is redoable");
        stack->clear();
        row("/World/B")->setCheckState(0, Qt::Checked);
        require(current->loadFromFile(scene, stageviz::Session::None), "replace stage with a checkbox batch pending");
        drain();
        require(!loaded("/World/A") && !loaded("/World/B"), "stage replacement cancels old checkbox timer");
    }
    else {
        row("/")->setCheckState(0, Qt::Checked);
        drain();
        require(loaded("/World/A") && loaded("/World/B"), "root checkbox loads all payload gates");
        require(row("/")->checkState(0) == Qt::Checked, "root is checked when all payload gates load");
        stack->undo();
        drain();
        require(!loaded("/World/A") && !loaded("/World/B"), "root checkbox undo unloads both gates");
        require(row("/")->checkState(0) == Qt::Unchecked && row("/World")->checkState(0) == Qt::Unchecked,
                "ordinary geometry does not leave grouping rows partially checked after undo");
        stack->redo();
        drain();
        row("/")->setCheckState(0, Qt::Unchecked);
        drain();
        stack->undo();
        drain();
        require(row("/")->checkState(0) == Qt::Checked, "undo root unload restores checked aggregation");
        stack->clear();
        current->commandStack()->execute(new stageviz::Command(stageviz::unloadPayloads({ SdfPath("/World/A") })));
        drain();
        require(row("/")->checkState(0) == Qt::PartiallyChecked, "mixed gates produce partial grouping state");
        stack->undo();
        drain();
        require(row("/")->checkState(0) == Qt::Checked, "command undo restores checked grouping state");
    }
}

void
treeWidgetSelectionApi()
{
    stageviz::TreeWidget tree;
    tree.setColumnCount(1);
    auto* root = new QTreeWidgetItem(&tree, QStringList { "root" });
    auto* a = new QTreeWidgetItem(root, QStringList { "a" });
    auto* b = new QTreeWidgetItem(root, QStringList { "b" });
    tree.expandAll();
    tree.setSelectionMode(QAbstractItemView::ExtendedSelection);

    // TreeWidget deliberately uses Qt's native selection model.
    a->setSelected(true);
    require(tree.isItemSelected(a), "TreeWidget recognizes native selection");
    require(tree.selectedItems().size() == 1, "TreeWidget selects one row");
    require(tree.selectionModel()->hasSelection(), "TreeWidget updates native selection model");

    b->setSelected(true);
    require(tree.selectedItems().size() == 2, "TreeWidget supports native multi-selection");
    require(!tree.hasExternalSelection(), "TreeWidget does not use external selection");

    tree.clearSelection();
    require(tree.selectedItems().isEmpty(), "TreeWidget clears native selection");
    require(!tree.selectionModel()->hasSelection(), "TreeWidget native model is cleared");
}

void
indexTreeSelectionApi()
{
    stageviz::IndexTree tree;
    tree.setColumnCount(1);
    auto* root = new QTreeWidgetItem(&tree, QStringList { "root" });
    auto* a = new QTreeWidgetItem(root, QStringList { "a" });
    auto* b = new QTreeWidgetItem(root, QStringList { "b" });
    auto* nested = new QTreeWidgetItem(a, QStringList { "nested" });
    root->setData(0, Qt::UserRole, "/root");
    a->setData(0, Qt::UserRole, "/root/a");
    b->setData(0, Qt::UserRole, "/root/b");
    nested->setData(0, Qt::UserRole, "/root/a/nested");
    tree.expandAll();
    tree.setSelectionMode(QAbstractItemView::ExtendedSelection);

    // Exercise the concrete IndexTree rather than its TreeWidget base.
    tree.setSelection(QSet<QString> { "/root/a/nested", "/missing" }, QSet<QString> { "/root", "/root/a" },
                      Qt::UserRole);
    require(tree.selectedItemCount() == 2, "IndexTree retains uninstantiated selected paths");
    require(tree.isItemSelected(nested) && !tree.isItemSelected(b), "IndexTree resolves path selection");
    require(tree.hasSelectedDescendants(root) && tree.hasSelectedDescendants(a), "IndexTree tracks selected ancestors");
    require(!tree.selectionModel()->hasSelection(), "IndexTree does not populate native selection");

    tree.setItemSelected(b, true);
    require(tree.isItemSelected(b) && tree.isItemSelected(nested), "IndexTree edits path selection");
    require(tree.selectedItemCount() == 2, "IndexTree converts paths to instantiated pointers");
    tree.setItemSelected(nested, false);
    require(tree.selectedItemCount() == 1 && tree.isItemSelected(b), "IndexTree deselects one item");
    tree.clearSelection();
    require(tree.selectedItemCount() == 0 && !tree.hasSelectedDescendants(root),
            "IndexTree clears selection and ancestor cache");

    tree.setSelectionItems(QSet<QTreeWidgetItem*> { a, b }, QSet<QTreeWidgetItem*> { root });
    require(tree.selectedItemCount() == 2 && tree.hasSelectedDescendants(root), "IndexTree pointer-backed selection");
    tree.selectAll();
    require(tree.selectedItemCount() == 4, "IndexTree selectAll includes descendants");
    tree.clearSelection();
    require(!tree.selectionModel()->hasSelection(), "IndexTree native selection remains empty");
}

void
indexTreeSelectionModesApi()
{
    stageviz::IndexTree tree;
    tree.setColumnCount(2);
    tree.setColumnSelectable(0, true);
    tree.setColumnSelectable(1, false);
    require(tree.columnSelectable(0) && !tree.columnSelectable(1), "selection respects selectable columns");
    auto* root = new QTreeWidgetItem(&tree, QStringList { "root", "state" });
    auto* a = new QTreeWidgetItem(root, QStringList { "a", "state" });
    auto* b = new QTreeWidgetItem(root, QStringList { "b", "state" });
    tree.expandAll();
    tree.setSelectionMode(QAbstractItemView::ExtendedSelection);

    a->setSelected(true);
    require(!tree.hasExternalSelection() && tree.isItemSelected(a), "native mode uses Qt selection");
    tree.setSelectionItems({ a }, { root });
    require(tree.hasExternalSelection() && tree.isItemSelected(a), "pointer mode activates");
    require(tree.hasSelectedDescendants(root), "pointer mode ancestor highlight");
    require(!tree.selectionModel()->hasSelection(), "pointer mode clears native selection");
    tree.setItemSelected(b, true);
    require(tree.selectedItemCount() == 2, "pointer mode adds second selection");
    tree.setSelection({ "/root/b" }, { "/root" }, Qt::UserRole);
    root->setData(0, Qt::UserRole, "/root");
    b->setData(0, Qt::UserRole, "/root/b");
    require(tree.isItemSelected(b) && !tree.isItemSelected(a), "path mode replaces pointer mode");
    require(tree.selectedItemCount() == 1, "path mode counts selected paths");
    tree.clearSelection();
    require(!tree.hasExternalSelection() && tree.selectedItemCount() == 0, "clearSelection exits external modes");
}

void
layerTreeMultiSelectionApi()
{
    auto* current = stageviz::session();
    require(current->newStage(), "new multi-layer selection fixture");
    const auto stage = current->stage();
    const auto root = stage->GetRootLayer();
    const auto first = SdfLayer::CreateAnonymous("first.usda");
    const auto second = SdfLayer::CreateAnonymous("second.usda");
    require(first->ImportFromString("#usda 1.0\ndef Xform \"First\" { }\ndef Xform \"Shared\" { }\n"),
            "first layer prims");
    require(second->ImportFromString("#usda 1.0\ndef Xform \"Second\" { }\nover \"Shared\" { }\n"),
            "second layer prims");
    root->SetSubLayerPaths({ first->GetIdentifier(), second->GetIdentifier() });
    stageviz::LayerDialog dialog;
    dialog.resize(600, 450);
    dialog.show();
    auto* tree = dialog.findChild<stageviz::LayerTree*>("layerTree");
    require(tree && tree->selectionMode() == QAbstractItemView::ExtendedSelection,
            "layer tree enables extended selection");
    const auto find = [&](const SdfLayerHandle& layer) -> QTreeWidgetItem* {
        QTreeWidgetItemIterator it(tree);
        while (*it) {
            if (static_cast<stageviz::LayerItem*>(*it)->identifier() == QString::fromStdString(layer->GetIdentifier()))
                return *it;
            ++it;
        }
        return nullptr;
    };
    auto* firstRow = find(first);
    auto* secondRow = find(second);
    require(firstRow && secondRow, "both layer rows present");
    tree->setCurrentItem(firstRow);
    secondRow->setSelected(true);
    require(tree->selectedItems().size() == 2, "two layers selected");
    require(current->setEditLayer(second), "switch edit target while multi-selected");
    tree->refresh();
    const auto iconImage = [](const QIcon& icon) { return icon.pixmap(24, 24).toImage(); };
    const auto* ui = stageviz::ui();
    require(!ui->icon(stageviz::UI::EditLayer).isNull(), "current edit-layer resource is available");
    require(iconImage(secondRow->icon(stageviz::LayerItem::Name))
                == iconImage(QIcon(ui->icon(stageviz::UI::EditLayer))),
            "active sublayer uses the edit-layer icon");
    require(iconImage(firstRow->icon(stageviz::LayerItem::Name)) == iconImage(QIcon(ui->icon(stageviz::UI::Layer))),
            "inactive layer retains the ordinary layer icon");
    require(iconImage(secondRow->icon(stageviz::LayerItem::Visibility))
                    == iconImage(QIcon(ui->icon(stageviz::UI::Visible, stageviz::UI::Medium, stageviz::UI::Disabled)))
                && iconImage(secondRow->icon(stageviz::LayerItem::Visibility))
                       != iconImage(firstRow->icon(stageviz::LayerItem::Visibility)),
            "active layer eye is visibly disabled while other layer eyes remain enabled");
    require(secondRow->toolTip(stageviz::LayerItem::Visibility).contains("cannot be muted"),
            "active eye explains why muting is unavailable");
    const QPoint eye(tree->header()->sectionViewportPosition(stageviz::LayerItem::Visibility)
                         + tree->columnWidth(stageviz::LayerItem::Visibility) / 2,
                     tree->visualItemRect(secondRow).center().y());
    QMouseEvent eyePress(QEvent::MouseButtonPress, QPointF(eye), QPointF(tree->viewport()->mapToGlobal(eye)),
                         Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(tree->viewport(), &eyePress);
    require(!stage->IsLayerMuted(second->GetIdentifier()), "disabled active-layer eye does not mute the layer");
    require(tree->selectedItems().size() == 2 && firstRow->isSelected() && secondRow->isSelected(),
            "layer refresh and edit target changes preserve multi-selection");
    require(current->setEditLayer(root), "restore edit target");
    tree->refresh();
    require(iconImage(tree->topLevelItem(0)->icon(stageviz::LayerItem::Name))
                    == iconImage(QIcon(ui->icon(stageviz::UI::EditLayer)))
                && iconImage(secondRow->icon(stageviz::LayerItem::Visibility))
                       == iconImage(firstRow->icon(stageviz::LayerItem::Visibility)),
            "edit icon follows the active root and previous layer eye becomes enabled");
    tree->selectCurrentLayer();
    const auto selectedPaths = current->selectionList()->paths();
    require(selectedPaths.size() == 3 && selectedPaths.contains(SdfPath("/First"))
                && selectedPaths.contains(SdfPath("/Second")) && selectedPaths.contains(SdfPath("/Shared")),
            "Select unions and deduplicates prim paths from all selected layers");
    const auto context = [&](const QString& actionName) {
        bool inspected = false;
        QTimer::singleShot(0, tree, [&]() {
            for (auto* widget : QApplication::topLevelWidgets()) {
                auto* menu = qobject_cast<QMenu*>(widget);
                if (!menu || !menu->isVisible())
                    continue;
                QAction* chosen = nullptr;
                QAction* previous = nullptr;
                for (auto* action : menu->actions()) {
                    if (action->objectName() == "layerSave") {
                        const auto actions = menu->actions();
                        const qsizetype index = actions.indexOf(action);
                        require(index >= 2 && actions[index - 1]->isSeparator()
                                    && actions[index - 2]->objectName() == "layerSetEdit",
                                "divider separates edit-layer selection from layer saves");
                    }
                    if (action->objectName() == "layerUpdate") {
                        require(previous && previous->objectName() == "layerSave", "Update layers follows Save layers");
                        require(action->text() == "Update layers" && !action->isEnabled(),
                                "anonymous selected layers cannot be updated from disk");
                    }
                    if (action->objectName() == "layerSetEdit")
                        require(!action->isEnabled(), "multiple selected layers cannot become one edit target");
                    if (action->objectName() == actionName)
                        chosen = action;
                    previous = action;
                }
                if (!chosen)
                    continue;
                require(tree->selectedItems().size() == 2, "right-click preserves existing multi-selection");
                require(chosen->isEnabled(), "batch action enabled");
                inspected = true;
                menu->setActiveAction(chosen);
                QKeyEvent key(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
                QApplication::sendEvent(menu, &key);
            }
        });
        const QPoint point = tree->visualItemRect(firstRow).center();
        QContextMenuEvent event(QContextMenuEvent::Mouse, point, tree->viewport()->mapToGlobal(point));
        QApplication::sendEvent(tree->viewport(), &event);
        require(inspected, "inspect and trigger layer batch action");
    };
    context("layerLock");
    require(!first->PermissionToEdit() && !second->PermissionToEdit(), "context action locks both selected layers");
    current->commandStack()->undo();
    require(first->PermissionToEdit() && second->PermissionToEdit(), "one undo restores both locks");
    context("layerMute");
    require(stage->IsLayerMuted(first->GetIdentifier()) && stage->IsLayerMuted(second->GetIdentifier()),
            "context action mutes both selected layers");
    require(tree->selectedItems().size() == 2, "muting retains selected rows");
    current->commandStack()->undo();
    require(!stage->IsLayerMuted(first->GetIdentifier()) && !stage->IsLayerMuted(second->GetIdentifier()),
            "one undo restores both mute states");
    require(current->newStage(), "replace multi-selected stage");
    tree->refresh();
    require(tree->selectedItems().size() == 1 && tree->selectedItems().first() == tree->topLevelItem(0),
            "new stage selects its root after old selected layers disappear");
}

void
mcpServerApi()
{
    const QByteArray previous = qgetenv("STAGEVIZ_TEST_MCP_PORT");
    qputenv("STAGEVIZ_TEST_MCP_PORT", "0");
    stageviz::McpServer server;
    require(server.start() && server.isRunning(), "MCP starts on an isolated loopback port");
    const QUrl url = server.url();
    require(url.host() == "127.0.0.1" && url.port() > 0 && url.path() == "/mcp",
            "MCP reports the actual assigned port");
    QNetworkAccessManager network;
    network.setProxy(QNetworkProxy(QNetworkProxy::NoProxy));
    const auto request = [&](const QByteArray& host, const QByteArray& origin) {
        QNetworkRequest request(url);
        request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        request.setRawHeader("Host", host);
        if (!origin.isEmpty())
            request.setRawHeader("Origin", origin);
        auto* reply = network.post(request, R"JSON({"jsonrpc":"2.0","id":1,"method":"tools/list","params":{}})JSON");
        QEventLoop loop;
        QTimer timer;
        timer.setSingleShot(true);
        QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
        QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        timer.start(5000);
        if (!reply->isFinished())
            loop.exec();
        require(reply->isFinished(), "MCP HTTP request completes");
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->readAll();
        reply->deleteLater();
        return std::make_pair(status, body);
    };
    const QByteArray host = "127.0.0.1:" + QByteArray::number(url.port());
    const auto valid = request(host, url.adjusted(QUrl::RemovePath).toEncoded());
    require(valid.first == 200 && valid.second.contains("stageviz_get_stage_info"),
            "isolated port accepts matching local Host and Origin and serves native tools");
    require(request("example.com", {}).first == 403, "MCP rejects non-local Host headers");
    const auto wrongPort = QByteArray::number(url.port() == 65535 ? 65534 : url.port() + 1);
    require(request("127.0.0.1:" + wrongPort, {}).first == 403, "MCP rejects a mismatched Host port");
    require(request(host, "http://127.0.0.1:" + wrongPort).first == 403, "MCP rejects a mismatched Origin port");
    server.stop();
    require(!server.isRunning(), "MCP listener stops");
    qputenv("STAGEVIZ_TEST_MCP_PORT", "65536");
    require(!server.start() && !server.errorString().isEmpty(), "invalid test ports fail explicitly");
    if (previous.isNull())
        qunsetenv("STAGEVIZ_TEST_MCP_PORT");
    else
        qputenv("STAGEVIZ_TEST_MCP_PORT", previous);
}

void
changesDialogApi()
{
    using Dialog = stageviz::ChangesDialog;
    const QList<Dialog::Entry> entries {
        { "root", "Untitled", Dialog::Type::RootLayer, "New layer", "No filename", "Choose filename on save", true },
        { "layer", "model.usda", Dialog::Type::Sublayer, "USD edits", "/example/model.usda", "Modified", true, "root" }
    };
    for (const auto result : { Dialog::Result::Save, Dialog::Result::Discard, Dialog::Result::Cancel }) {
        Dialog dialog;
        dialog.setDocumentName("Untitled");
        dialog.setEntries(entries);
        auto* tree = dialog.findChild<QTreeWidget*>("changesTree");
        require(tree && tree->columnCount() == 5 && tree->topLevelItemCount() == 1
                    && tree->topLevelItem(0)->childCount() == 1 && tree->topLevelItem(0)->isExpanded(),
                "changes table nests sublayers beneath their expanded root");
        const QStringList headers { "Name", "Type", "Changes", "Location", "Status" };
        for (int column = 0; column < headers.size(); ++column)
            require(tree->headerItem()->text(column) == headers[column], "changes table headers");
        require(tree->topLevelItem(0)->child(0)->text(3) == "model.usda"
                    && tree->topLevelItem(0)->child(0)->toolTip(3) == "/example/model.usda",
                "locations show filenames with full paths available in tooltips");
        require(tree->rootIsDecorated() && tree->uniformRowHeights(), "layer hierarchy uses uniform rows");
        QTimer::singleShot(0, &dialog, [&]() {
            auto* header = tree->header();
            require(header->stretchLastSection(), "Status fills remaining dialog width");
            const int statusWidth = header->sectionSize(4);
            dialog.resize(dialog.width() + 120, dialog.height());
            QCoreApplication::processEvents();
            require(header->sectionSize(4) > statusWidth, "Status expands when the dialog widens");
            for (int column = 0; column < 5; ++column) {
                require(header->sectionResizeMode(column) == QHeaderView::Interactive,
                        "every changes-table header remains resizable");
                const int width = header->sectionSize(column);
                header->resizeSection(column, width + 24);
                require(header->sectionSize(column) >= width + 24, "every changes-table column can grow");
            }
            const char* button = result == Dialog::Result::Save      ? "saveAllButton"
                                 : result == Dialog::Result::Discard ? "discardButton"
                                                                     : "cancelButton";
            dialog.findChild<QPushButton*>(button)->click();
        });
        dialog.exec();
        require(dialog.choice() == result, "explicit Save all, Don't save and Cancel results");
    }
    Dialog blocked;
    auto unavailable = entries;
    unavailable[1].canSave = false;
    unavailable[1].status = "Read-only";
    blocked.setEntries(unavailable);
    blocked.setDiscardAllowed(false);
    require(!blocked.findChild<QPushButton*>("saveAllButton")->isEnabled(),
            "known unavailable writes disable Save all");
    require(blocked.findChild<QPushButton*>("discardButton")->isHidden(), "confirmation can hide discard");
    QTimer::singleShot(0, &blocked, [&]() {
        QKeyEvent key(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(&blocked, &key);
    });
    blocked.exec();
    require(blocked.choice() == Dialog::Result::Cancel, "Escape cancels the changes dialog");
    QTemporaryDir files;
    const QString filename = files.filePath("model.usda");
    QFile file(filename);
    require(file.open(QIODevice::WriteOnly), "create reveal fixture");
    file.close();
    Dialog revealDialog;
    auto fileEntry = entries[1];
    fileEntry.location = filename;
    fileEntry.parentIdentifier.clear();
    revealDialog.setEntries({ fileEntry });
    revealDialog.show();
    QCoreApplication::processEvents();
    auto* revealTree = revealDialog.findChild<QTreeWidget*>("changesTree");
    bool revealInspected = false;
    QTimer::singleShot(0, &revealDialog, [&]() {
        for (auto* widget : QApplication::topLevelWidgets()) {
            if (auto* menu = qobject_cast<QMenu*>(widget); menu && menu->isVisible()) {
                for (auto* action : menu->actions()) {
                    if (action->objectName() == "changesReveal") {
                        require(action->isEnabled() && action->data().toString() == filename,
                                "Reveal context action uses the original full path");
                        revealInspected = true;
                        menu->close();
                    }
                }
            }
        }
    });
    revealTree->customContextMenuRequested(revealTree->visualItemRect(revealTree->topLevelItem(0)).center());
    require(revealInspected, "existing save-target files expose Reveal in the context menu");
    revealDialog.reject();
    QList<Dialog::Entry> many;
    for (int i = 0; i < 1000; ++i) {
        auto entry = entries[1];
        entry.identifier = QString::number(i);
        entry.name = QString("Layer %1").arg(i);
        many.append(entry);
    }
    Dialog scrollable;
    scrollable.setEntries(many);
    scrollable.show();
    QCoreApplication::processEvents();
    const auto* tree = scrollable.findChild<QTreeWidget*>("changesTree");
    require(tree->topLevelItemCount() == 1000 && tree->verticalScrollBar()->maximum() > 0,
            "large change lists scroll inside the dialog");
    scrollable.reject();
}

void
preserveStateMenuApi()
{
    QTemporaryDir dir;
    stageviz::Viewer viewer;
    auto* current = stageviz::session();
    const bool originalPreserve = viewer.findChild<QAction*>("filePreserveState")->isChecked();
    const auto drain = []() {
        for (int i = 0; i < 6; ++i) {
            QThreadPool::globalInstance()->waitForDone();
            QCoreApplication::sendPostedEvents(nullptr, 0);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
        }
    };
    require(current->newStage(), "new Save state menu fixture");
    current->setPreserveState(true);
    current->viewState()->viewCamera()->setCameraDistance(4);
    drain();
    require(!current->isStateDirty() && !viewer.findChild<QAction*>("fileStateSave")
                && !viewer.windowTitle().contains('*'),
            "untouched Untitled camera changes do not dirty its title or expose a separate state action");
    viewer.findChild<QAction*>("fileNew")->trigger();
    drain();
    require(!current->isStateDirty(), "New discards pristine view changes without a review dialog");
    current->stage()->DefinePrim(SdfPath("/World/Cube"), TfToken("Cube"));
    current->viewState()->viewCamera()->setCameraDistance(5);
    drain();
    bool anonymousReviewed = false;
    QTimer::singleShot(0, &viewer, [&]() {
        for (auto* widget : QApplication::topLevelWidgets()) {
            auto* dialog = qobject_cast<QDialog*>(widget);
            if (!dialog || !dialog->isVisible() || dialog->objectName() != "MessageDialog")
                continue;
            require(!dialog->findChild<QTreeWidget*>("changesTree")
                        && dialog->findChild<QPushButton*>("accept")->text() == "Save"
                        && dialog->findChild<QPushButton*>("reject")->isVisible(),
                    "one authored anonymous root uses the compact save question");
            anonymousReviewed = true;
            dialog->reject();
        }
    });
    viewer.findChild<QAction*>("fileNew")->trigger();
    require(anonymousReviewed, "prompt before closing one authored anonymous root");
    const QString filename = dir.filePath("root.usda");
    require(current->saveToFile(filename), "save root baseline");
    drain();
    require(!viewer.findChild<QAction*>("fileStateSave"), "Save state is not a separate action");
    auto* save = viewer.findChild<QAction*>("fileLayerSave");
    current->viewState()->viewCamera()->setCameraDistance(current->viewState()->viewCamera()->cameraDistance() + 2);
    drain();
    require(!save->isEnabled() && !viewer.windowTitle().contains('*'),
            "camera state does not enable root Save or dirty the document title");
    QFile sessionFile(filename + ".session");
    require(sessionFile.open(QIODevice::ReadOnly), "open baseline remembered state");
    const QByteArray baselineState = sessionFile.readAll();
    sessionFile.close();
    QEventLoop idleLoop;
    QTimer::singleShot(1100, &idleLoop, &QEventLoop::quit);
    idleLoop.exec();
    require(current->isStateDirty(), "remembered state stays dirty while the app is idle");
    require(sessionFile.open(QIODevice::ReadOnly) && sessionFile.readAll() == baselineState,
            "idle time does not rewrite the companion file");
    sessionFile.close();
    require(current->saveToFile(filename), "save the root stage and remembered state");
    drain();
    require(!current->isStateDirty(), "saving the stage clears remembered-state dirtiness");
    require(sessionFile.open(QIODevice::ReadOnly) && sessionFile.readAll() != baselineState,
            "stage Save updates the remembered-state companion");
    sessionFile.close();
    current->setPreserveState(false);
    current->viewState()->viewCamera()->setCameraDistance(current->viewState()->viewCamera()->cameraDistance() + 1);
    drain();
    require(!save->isEnabled() && !viewer.windowTitle().contains('*'),
            "preservation off ignores camera dirtiness in the save UI");
    current->setPreserveState(true);
    drain();
    require(!save->isEnabled() && !viewer.windowTitle().contains('*'),
            "enabling preservation keeps state changes out of the document save UI");
    current->viewState()->viewCamera()->setCameraDistance(current->viewState()->viewCamera()->cameraDistance() + 1);
    require(current->newStage(), "replace stage while remembered state is pending");
    require(!current->isStateDirty(), "stage replacement flushes remembered state without a document prompt");
    require(current->newStage(), "new anonymous root for first-save action refresh");
    current->stage()->DefinePrim(SdfPath("/World/FirstSave"), TfToken("Cube"));
    drain();
    require(current->stage()->GetRootLayer()->IsDirty(), "anonymous USD edits dirty the document");
    // Authored Untitled documents can track remembered view state, and viewport
    // updates may legitimately dirty it. Establish the clean-state baseline
    // explicitly to test first-save UI refresh without a state-dirty transition.
    require(current->saveState(dir.filePath("anonymous-baseline.session")) && !current->isStateDirty(),
            "establish clean remembered state before first root save");
    require(current->saveLayerAs(QString::fromStdString(current->stage()->GetRootLayer()->GetIdentifier()),
                                 dir.filePath("first-save.usda")),
            "save anonymous root without a preceding dirty-state transition");
    drain();
    require(QFileInfo::exists(dir.filePath("first-save.usda.session")) && !save->isEnabled()
                && !current->isStateDirty(),
            "first root save refreshes Save layer after writing a previously missing companion");
    const QString firstSaveSession = dir.filePath("first-save.usda.session");
    QFile firstSaveSessionFile(firstSaveSession);
    require(firstSaveSessionFile.open(QIODevice::ReadOnly), "read first-save remembered state");
    const QByteArray firstSaveState = firstSaveSessionFile.readAll();
    firstSaveSessionFile.close();
    current->viewState()->viewCamera()->setCameraDistance(current->viewState()->viewCamera()->cameraDistance() + 1);
    require(viewer.close(), "close the application with remembered state pending");
    require(!current->isStateDirty(), "app close clears remembered-state dirtiness after saving");
    require(firstSaveSessionFile.open(QIODevice::ReadOnly) && firstSaveSessionFile.readAll() != firstSaveState,
            "app close writes the latest remembered state to the companion");
    firstSaveSessionFile.close();
    current->setPreserveState(originalPreserve);
}

void
layerCreateReplaceDialogApi()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary layer editor replacement directory");
    const QString path = dir.filePath("replace.usda");
    const auto old = SdfLayer::CreateNew(path.toStdString());
    SdfCreatePrimInLayer(old, SdfPath("/Old"))->SetSpecifier(SdfSpecifierDef);
    require(old->Save(), "save existing layer editor destination");
    auto* current = stageviz::session();
    require(current->newStage(), "new layer editor replacement stage");
    const bool previousNative = QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, true);
    stageviz::LayerDialog editor;
    editor.show();
    auto* create = editor.findChild<QToolButton*>("newMaterial");
    require(create, "layer editor create control exists");
    bool saveSeen = false;
    bool replaceSeen = false;
    bool timedOut = false;
    QElapsedTimer elapsed;
    elapsed.start();
    QTimer driver;
    QObject::connect(&driver, &QTimer::timeout, &editor, [&]() {
        for (auto* widget : QApplication::topLevelWidgets()) {
            if (auto* message = qobject_cast<QMessageBox*>(widget); message && message->isVisible()) {
                replaceSeen = true;
                auto* replace = message->button(QMessageBox::Yes);
                require(replace, "overwrite confirmation has a Yes button");
                replace->click();
            }
            if (auto* chooser = qobject_cast<QFileDialog*>(widget); chooser && chooser->isVisible()) {
                if (elapsed.elapsed() > 10000) {
                    timedOut = true;
                    chooser->reject();
                }
                else if (!replaceSeen) {
                    saveSeen = true;
                    require(chooser->defaultSuffix() == stageviz::fileformats::defaultExtension(true),
                            "default extension participates in overwrite confirmation");
                    auto* filename = chooser->findChild<QLineEdit*>("fileNameEdit");
                    if (!filename)
                        continue;
                    chooser->setDirectory(dir.path());
                    filename->setText(path);
                    QMetaObject::invokeMethod(chooser, "accept", Qt::QueuedConnection);
                }
            }
        }
    });
    driver.start(25);
    create->click();
    driver.stop();
    const auto confirmation = "save chooser accepts explicit replacement confirmation (save=" + std::to_string(saveSeen)
                              + ", replace=" + std::to_string(replaceSeen) + ", timeout=" + std::to_string(timedOut)
                              + ")";
    require(saveSeen && replaceSeen && !timedOut, confirmation.c_str());
    require(current->stage()->HasLocalLayer(old) && !old->GetPrimAtPath(SdfPath("/Old")),
            "confirmed replacement creates and attaches the empty destination");
    require(SdfLayer::OpenAsAnonymous(path.toStdString())->GetRootPrims().empty(), "replacement reaches disk");
    current->commandStack()->undo();
    require(old->GetPrimAtPath(SdfPath("/Old")) && current->stage()->GetRootLayer()->GetSubLayerPaths().empty(),
            "one undo restores cached contents and removes the new arc");
    current->commandStack()->redo();
    require(current->stage()->HasLocalLayer(old) && old->GetRootPrims().empty(), "one redo recreates the empty layer");
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, previousNative);
}

void
layerTreeRootRowApi()
{
    stageviz::Session* currentSession = stageviz::session();
    require(currentSession, "application session is available");
    require(currentSession->newStage(), "create stage for layer tree");

    stageviz::LayerDialog dialog;
    stageviz::LayerTree* tree = dialog.findChild<stageviz::LayerTree*>(QStringLiteral("layerTree"));
    require(tree, "layer dialog contains its LayerTree");
    require(tree->topLevelItemCount() == 1, "new stage root layer is attached as a top-level row");

    QTreeWidgetItem* rootItem = tree->topLevelItem(0);
    require(rootItem && rootItem->text(0).contains(QStringLiteral("(Root)")),
            "new stage root layer row is labeled as the root");
    require(rootItem->text(0).contains(QStringLiteral("Untitled")), "anonymous root layer is displayed as Untitled");
    require(rootItem->isExpanded(), "layer tree keeps the root row expanded");
    rootItem->setExpanded(false);
    QCoreApplication::processEvents();
    require(rootItem->isExpanded(), "layer tree restores root expansion after a collapse request");
}

// Supply camera and stage services without initializing a GL render delegate.
class ViewportTestHost : public stageviz::ViewportHost {
public:
    ViewportTestHost()
    {
        auto* current = stageviz::session();
        editContext.setStageLock(current->stageLock());
        editContext.setCommandStack(current->commandStack());
        editContext.setSelectionList(current->selectionList());
        editContext.setViewState(current->viewState());
        viewport.resize(640, 480);
    }

    stageviz::ViewportWidget* widget() const override { return const_cast<stageviz::ViewportWidget*>(&viewport); }
    stageviz::ViewContext* context() const override { return const_cast<stageviz::ViewContext*>(&editContext); }
    UsdStageRefPtr stage() const override { return stageviz::session()->stageUnsafe(); }
    UsdTimeCode timeCode() const override { return time; }
    UsdStageRefPtr auxiliaryStage() const override { return auxiliary; }
    stageviz::RenderEngine* renderEngine() const override { return renderer.get(); }
    stageviz::ViewCamera* viewCamera() override { return viewState()->viewCamera(); }
    GfCamera viewportCamera() override { return viewCamera()->camera(); }
    stageviz::ViewState* viewState() override { return stageviz::session()->viewState(); }
    const QList<SdfPath>& selectedPaths() const override { return selected; }
    const QList<SdfPath>& maskPaths() const override { return mask; }
    bool pathMaskedIn(const SdfPath& path) const override { return selection->isPathMaskedIn(path); }
    QRectF cameraGateRect() override { return QRectF(0, 0, 640, 480); }
    GfVec4d widgetViewport() override { return GfVec4d(0, 0, 640, 480); }
    GfVec2i widgetSize() const override { return GfVec2i(640, 480); }
    bool projectWorldToScreen(const GfVec3d& world, QPointF& screen) override
    {
        screen = QPointF(320 + world[0] * 10, 240 - world[1] * 10);
        return true;
    }
    void updateOverlay() override {}
    void syncSelection(const QList<SdfPath>& paths) override
    {
        selected = paths;
        selection->invalidateVisibleSelection();
    }

    std::unique_ptr<stageviz::RenderEngine> renderer;
    UsdTimeCode time = UsdTimeCode::Default();
    stageviz::ViewportWidget viewport;
    stageviz::ViewContext editContext;
    UsdStageRefPtr auxiliary = UsdStage::CreateInMemory();
    QList<SdfPath> selected;
    QList<SdfPath> mask;
    stageviz::ViewportSelection* selection = nullptr;
};

void
viewportEvaluationTimeApi()
{
    auto* current = stageviz::session();
    require(current->newStage(), "new animated viewport stage");
    const auto stage = current->stage();
    const auto cube = UsdGeomCube::Define(stage, SdfPath("/Cube"));
    const auto translate = UsdGeomXformable(cube).AddTranslateOp();
    translate.Set(GfVec3d(0), UsdTimeCode(1));
    translate.Set(GfVec3d(100, 0, 0), UsdTimeCode(2));
    translate.Set(GfVec3d(0), UsdTimeCode(3));
    translate.Set(GfVec3d(0), UsdTimeCode(4));
    const auto visibility = cube.CreateVisibilityAttr();
    visibility.Set(UsdGeomTokens->inherited, UsdTimeCode(1));
    visibility.Set(UsdGeomTokens->invisible, UsdTimeCode(3));
    visibility.Set(UsdGeomTokens->inherited, UsdTimeCode(4));
    ViewportTestHost host;
    host.renderer = std::make_unique<stageviz::RenderEngine>();
    host.editContext.setViewState(current->viewState());
    host.editContext.setSelectionList(current->selectionList());
    host.viewport.setContext(&host.editContext);
    host.viewport.updateStage(stage);
    host.viewport.resize(640, 480);
    stageviz::ViewportSelection selection(host);
    host.selection = &selection;
    host.viewCamera()->setCameraView(stageviz::ViewCamera::FrontView);
    host.viewCamera()->setFocusPoint(GfVec3d(0));
    host.viewCamera()->setCameraDistance(10);
    host.viewCamera()->setAspectRatio(640. / 480.);
    host.viewport.show();
    QCoreApplication::processEvents();
    for (int frame : { 1, 2, 3, 4 }) {
        host.time = UsdTimeCode(frame);
        host.viewport.setTimeCode(frame);
        if (frame != 3) {
            const double expected = frame == 2 ? 100. : 0.;
            const auto bounds = host.viewport.framingBounds({ cube.GetPath() });
            require(std::abs(bounds.ComputeAlignedRange().GetMidpoint()[0] - expected) < 1e-8,
                    "viewport framing follows timeline");
            require(std::abs(host.viewport.framingBounds().ComputeAlignedRange().GetMidpoint()[0] - expected) < 1e-8,
                    "whole-stage framing follows timeline through USD aggregate bounds");
        }
        QMouseEvent event(QEvent::MouseButtonRelease, QPointF(640, 480), QPointF(640, 480), Qt::LeftButton,
                          Qt::NoButton, Qt::NoModifier);
        selection.sweep(QRect(0, 0, 640, 480), &event);
        require(host.selected.contains(cube.GetPath()) == (frame == 1 || frame == 4),
                "sweep follows time-sampled positions and visibility");
    }
    host.viewport.hide();
}

void
viewportAnimatedClippingApi()
{
    auto* current = stageviz::session();
    require(current->newStage(), "new animated clipping stage");
    const auto stage = current->stage();
    const auto parent = UsdGeomXform::Define(stage, SdfPath("/Animated"));
    const auto cube = UsdGeomCube::Define(stage, SdfPath("/Animated/Cube"));
    cube.GetSizeAttr().Set(0.2);
    const auto translate = parent.AddTranslateOp();
    translate.Set(GfVec3d(0));
    translate.Set(GfVec3d(0), UsdTimeCode(0));
    translate.Set(GfVec3d(0, 0, -100), UsdTimeCode(1));
    translate.Set(GfVec3d(0, 0, 9.75), UsdTimeCode(2));
    translate.Set(GfVec3d(0), UsdTimeCode(4));
    const auto visibility = parent.CreateVisibilityAttr();
    visibility.Set(UsdGeomTokens->inherited, UsdTimeCode(0));
    visibility.Set(UsdGeomTokens->invisible, UsdTimeCode(3));
    visibility.Set(UsdGeomTokens->inherited, UsdTimeCode(4));

    ViewportTestHost host;
    host.viewport.setContext(&host.editContext);
    host.viewport.updateStage(stage);
    auto* camera = host.viewCamera();
    camera->setCameraUp(stageviz::ViewCamera::Y);
    camera->setAxisYaw(0);
    camera->setAxisPitch(0);
    camera->setAxisRoll(0);
    camera->setFocusPoint(GfVec3d(0));
    camera->setCameraDistance(10);
    camera->setNearClipping(1);
    camera->setFarClipping(2000000);
    host.viewport.updateBoundingBox(host.viewport.framingBounds());
    const auto framing = camera->boundingBox();

    for (auto mode :
         { stageviz::ViewCamera::FieldOfView, stageviz::ViewCamera::Physical, stageviz::ViewCamera::Orthographic }) {
        camera->setProjectionMode(mode);
        const auto transform = camera->camera().GetTransform();
        // Include interpolated time, visibility changes, backward scrubbing and
        // the playback loop boundary. The near sample pierces the default plane.
        for (double frame : { 0., 1., 1.5, 2., 3., 4., 1., 0. }) {
            host.viewport.setTimeCode(frame);
            const auto bounds = host.viewport.framingBounds().ComputeAlignedRange();
            require(camera->clippingSceneRange() == bounds, "clipping bounds follow animation time and visibility");
            const auto evaluated = camera->camera();
            require(evaluated.GetTransform() == transform && camera->boundingBox() == framing,
                    "animated clipping preserves navigation and stored framing bounds");
            require(camera->focusPoint() == GfVec3d(0) && camera->cameraDistance() == 10,
                    "animated clipping preserves focus and distance");
            const auto clip = evaluated.GetClippingRange();
            require(clip.GetMin() > 0 && clip.GetMax() > clip.GetMin(), "animated clipping remains a valid range");
            if (!bounds.IsEmpty()) {
                const auto view = evaluated.GetFrustum().ComputeViewMatrix();
                for (size_t corner = 0; corner < 8; ++corner) {
                    const double depth = -view.Transform(bounds.GetCorner(corner))[2];
                    require(depth >= clip.GetMin() && depth <= clip.GetMax(),
                            "animated geometry stays between both clipping planes");
                }
            }
        }
    }
}

void
viewportSceneCameraApi()
{
    auto* current = stageviz::session();
    require(current->newStage(), "new camera stage");
    const auto stage = current->stage();
    const auto parent = UsdGeomXform::Define(stage, SdfPath("/Rig"));
    const auto translate = parent.AddTranslateOp();
    translate.Set(GfVec3d(1, 0, 0), UsdTimeCode(1));
    translate.Set(GfVec3d(3, 0, 0), UsdTimeCode(2));
    ViewportTestHost host;
    stageviz::ViewportSelection selection(host);
    host.selection = &selection;
    host.viewport.setContext(&host.editContext);
    host.viewport.updateStage(stage);
    host.viewport.setTimeCode(1);
    const auto free = host.viewport.viewportCamera();
    for (double aspect : { 9.0 / 16.0, 2.39 }) {
        host.viewCamera()->setAspectRatio(aspect);
        host.viewCamera()->setAspectRatioLocked(true);
        require(host.viewport.viewportCamera() == free, "framing presets preserve the free camera projection");
    }
    host.viewCamera()->setAspectRatioLocked(false);
    GfCamera initial = free;
    initial.SetHorizontalAperture(initial.GetVerticalAperture());
    initial.SetTransform(GfMatrix4d().SetTranslate(GfVec3d(5, 0, 8)));
    initial.SetFocusDistance(8);
    const SdfPath path("/Rig/Shot");
    auto create = stageviz::newCameraPath(parent.GetPath(), "Shot", initial, UsdTimeCode(1));
    auto drain = [] {
        for (int i = 0; i < 6; ++i) {
            QThreadPool::globalInstance()->waitForDone();
            QCoreApplication::sendPostedEvents();
            QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
        }
    };
    create.execute(current);
    drain();
    const auto camera = UsdGeomCamera::Get(stage, path);
    require(camera && camera.GetCamera(UsdTimeCode(1)).GetTransform() == initial.GetTransform(),
            "creation preserves the world view under an animated parent");
    QTreeWidget cameraTree;
    const stageviz::PrimItem item(&cameraTree, stage, path);
    const auto icon = qvariant_cast<QIcon>(item.data(stageviz::PrimItem::Name, Qt::DecorationRole));
    const auto expected = QIcon(stageviz::ui()->icon(stageviz::UI::IconRole::Camera)).pixmap(16, 16).toImage();
    require(!expected.isNull() && icon.pixmap(16, 16).toImage() == expected,
            "camera prims use the embedded Camera icon through the UI facade");
    stageviz::ViewportGuides guides(host);
    const QPointF guideCenter(370, 240);
    require(guides.pick(guideCenter) == path, "camera guide is pickable");
    require(guides.pathsInRect(QRectF(369, 233.5, 2, 1)).contains(path),
            "camera reel is pickable above the camera body's origin");
    const auto overscan = [&](GfCamera authored) {
        CameraUtilConformWindow(&authored, CameraUtilFit, double(host.viewport.width()) / host.viewport.height());
        return authored;
    };
    host.viewState()->setCameraPath(path);
    require(host.viewport.viewportCamera() == overscan(initial),
            "scene camera renders overscan outside the authored gate");
    host.viewCamera()->setLetterboxEnabled(false);
    require(host.viewport.viewportCamera() == overscan(initial), "letterbox only changes the overlay");
    require(guides.pick(guideCenter).IsEmpty(), "active camera guide is hidden");
    for (double aspect : { 9.0 / 16.0, 2.39 }) {
        host.viewCamera()->setAspectRatio(aspect);
        host.viewCamera()->setAspectRatioLocked(true);
        require(host.viewport.viewportCamera() == overscan(initial),
                "framing presets preserve the scene camera projection");
    }
    require(camera.GetCamera(UsdTimeCode(1)) == initial, "viewport framing preserves authored optics");
    host.viewCamera()->setAspectRatioLocked(false);
    host.viewport.setTimeCode(2);
    require(host.viewport.viewportCamera() == overscan(camera.GetCamera(UsdTimeCode(2))),
            "camera follows time and parent motion");
    const auto before = camera.GetCamera(UsdTimeCode(2));
    VtValue originalOps;
    camera.GetXformOpOrderAttr().Get(&originalOps);
    QString result;
    const auto observe = QObject::connect(current, &stageviz::Session::progressNotifyChanged, &host.viewport,
                                          [&](const stageviz::Session::Notify& notify) { result = notify.message; });
    // The fixture starts by looking down the stage's Z axis. Front rotates it.
    host.viewState()->setCameraView(stageviz::ViewCamera::FrontView);
    drain();
    QObject::disconnect(observe);
    const auto edited = camera.GetCamera(UsdTimeCode(2));
    if (edited.GetProjection() != GfCamera::Orthographic || edited.GetTransform() == before.GetTransform()) {
        std::ostringstream error;
        error << "camera preset did not reach USD: " << result.toStdString()
              << ", projection=" << edited.GetProjection() << ", before=" << before.GetTransform()
              << ", after=" << edited.GetTransform();
        throw std::runtime_error(error.str());
    }
    current->commandStack()->undo();
    drain();
    require(camera.GetCamera(UsdTimeCode(2)) == before, "undo restores authored camera");
    VtValue restoredOps;
    camera.GetXformOpOrderAttr().Get(&restoredOps);
    require(originalOps == restoredOps, "undo restores the exact xform op order");
    current->commandStack()->redo();
    drain();
    require(camera.GetCamera(UsdTimeCode(2)) == edited, "redo restores the edited camera");
    const TfToken offsetSuffix("stagevizCamera");
    const TfToken offsetName("xformOp:transform:stagevizCamera");
    VtValue editedOps;
    camera.GetXformOpOrderAttr().Get(&editedOps);
    require(editedOps == originalOps && !camera.GetPrim().HasAttribute(offsetName),
            "navigating a new camera updates its existing matrix without adding an op");
    host.viewState()->setCameraPath({});
    require(host.viewport.viewportCamera().GetTransform() == free.GetTransform(),
            "return restores the free camera pose");

    const auto editPose = [&](const UsdGeomCamera& target, const GfCamera& from, const GfCamera& to) {
        current->commandStack()->execute(
            new stageviz::Command(stageviz::editCamera(target.GetPath(), from, to, UsdTimeCode(2))));
        drain();
    };

    {
        stageviz::PropertyView properties;
        auto* tree = properties.findChild<stageviz::PropertyTree*>("propertyTree");
        auto* filter = properties.findChild<QLineEdit*>("filter");
        require(tree && filter, "find camera property editor");
        current->commandStack()->execute(new stageviz::Command(stageviz::selectPaths({ path })));
        drain();
        filter->setText("xformOp:transform");
        const auto matrix = tree->findItems("xformOp:transform", Qt::MatchExactly | Qt::MatchRecursive);
        require(matrix.size() == 1 && !matrix.first()->isHidden(), "filter shows the camera matrix");
        matrix.first()->setExpanded(true);
        const QPersistentModelIndex row(tree->model()->index(3, 1, tree->indexFromItem(matrix.first())));
        const QString previous = row.data().toString();
        auto moved = camera.GetCamera(UsdTimeCode(2));
        auto transform = moved.GetTransform();
        transform.SetTranslateOnly(transform.ExtractTranslation() + GfVec3d(1, 0, 0));
        moved.SetTransform(transform);
        editPose(camera, camera.GetCamera(UsdTimeCode(2)), moved);
        require(row.isValid() && row.data().toString() != previous && matrix.first()->isExpanded()
                    && !matrix.first()->isHidden(),
                "camera navigation refreshes the filtered matrix in place");
    }
    const auto legacyOffset = GfMatrix4d().SetTranslate(GfVec3d(0, 0, 2));
    require(camera.AddTransformOp(UsdGeomXformOp::PrecisionDouble, offsetSuffix).Set(legacyOffset),
            "author a legacy camera offset");
    const auto legacyCamera = camera.GetCamera(UsdTimeCode(2));
    editPose(camera, legacyCamera, before);
    VtValue foldedOps;
    camera.GetXformOpOrderAttr().Get(&foldedOps);
    require(!camera.GetPrim().HasAttribute(offsetName) && foldedOps == originalOps
                && GfIsClose(camera.GetCamera(UsdTimeCode(2)).GetTransform(), before.GetTransform(), 1e-8),
            "navigating a simple legacy camera folds its offset into the base matrix");
    current->commandStack()->undo();
    drain();
    GfMatrix4d restoredOffset;
    require(camera.GetTransformOp(offsetSuffix).Get(&restoredOffset) && restoredOffset == legacyOffset
                && camera.GetCamera(UsdTimeCode(2)) == legacyCamera,
            "undo restores the legacy offset and camera pose");
    current->commandStack()->redo();
    drain();
    require(!camera.GetPrim().HasAttribute(offsetName), "redo removes the folded offset again");

    for (bool animated : { true, false }) {
        const auto layeredCamera = UsdGeomCamera::Define(stage,
                                                         SdfPath(animated ? "/AnimatedCamera" : "/MultiOpCamera"));
        const auto base = layeredCamera.MakeMatrixXform();
        const auto baseMatrix = GfMatrix4d().SetTranslate(GfVec3d(0, 0, 4));
        require(base.Set(baseMatrix, animated ? UsdTimeCode(2) : UsdTimeCode::Default()), "author camera matrix");
        if (!animated)
            require(layeredCamera.AddRotateYOp().Set(30.f), "author a second camera transform op");
        const auto pose = layeredCamera.GetCamera(UsdTimeCode(2));
        editPose(layeredCamera, pose, initial);
        GfMatrix4d authoredMatrix;
        require(layeredCamera.GetTransformOp(offsetSuffix) && base.Get(&authoredMatrix, UsdTimeCode(2))
                    && authoredMatrix == baseMatrix && base.GetAttr().GetNumTimeSamples() == (animated ? 1u : 0u)
                    && GfIsClose(layeredCamera.GetCamera(UsdTimeCode(2)).GetTransform(), initial.GetTransform(), 1e-8),
                "animated and multi-op cameras keep their existing transforms and use a separate offset");
        require(stage->RemovePrim(layeredCamera.GetPath()), "remove the temporary camera fixture");
    }

    const auto animationLayer = SdfLayer::CreateAnonymous();
    const auto animationStage = UsdStage::Open(animationLayer);
    const SdfPath sampledPath("/SampledCamera");
    const auto sourceCamera = UsdGeomCamera::Define(animationStage, sampledPath);
    const auto sourceOffset = sourceCamera.AddTransformOp(UsdGeomXformOp::PrecisionDouble, offsetSuffix);
    const UsdTimeCode firstKey(1), playhead(2), lastKey(3);
    const auto firstMatrix = GfMatrix4d().SetTranslate(GfVec3d(0, 0, 4));
    const auto lastMatrix = GfMatrix4d().SetTranslate(GfVec3d(0, 0, 8));
    require(sourceOffset.Set(firstMatrix, firstKey) && sourceOffset.Set(lastMatrix, lastKey),
            "author animated offset in a weaker layer");
    const auto rootLayer = stage->GetRootLayer();
    rootLayer->InsertSubLayerPath(animationLayer->GetIdentifier());
    const auto sampledCamera = UsdGeomCamera::Get(stage, sampledPath);
    const auto sampledOffset = sampledCamera.GetTransformOp(offsetSuffix);
    const auto uneditedPose = sampledCamera.GetCamera(playhead);
    const auto verifyKeyedPose = [&](const GfCamera& targetPose) {
        GfMatrix4d first, last;
        std::vector<double> samples;
        require(sampledOffset.GetAttr().GetTimeSamples(&samples) && samples == std::vector<double> { 1, 2, 3 }
                    && sampledOffset.Get(&first, firstKey) && first == firstMatrix && sampledOffset.Get(&last, lastKey)
                    && last == lastMatrix
                    && GfIsClose(sampledCamera.GetCamera(playhead).GetTransform(), targetPose.GetTransform(), 1e-8),
                "camera navigation keys the playhead and preserves the surrounding samples");
    };
    editPose(sampledCamera, uneditedPose, initial);
    verifyKeyedPose(initial);
    current->commandStack()->undo();
    drain();
    require(!rootLayer->GetPropertyAtPath(sampledPath.AppendProperty(offsetName))
                && sampledCamera.GetCamera(playhead) == uneditedPose,
            "undo removes the local time samples and reveals the weaker animation");
    current->commandStack()->redo();
    drain();
    verifyKeyedPose(initial);
    editPose(sampledCamera, sampledCamera.GetCamera(playhead), uneditedPose);
    verifyKeyedPose(uneditedPose);
    current->commandStack()->undo();
    drain();
    verifyKeyedPose(initial);
    current->commandStack()->undo();
    drain();
    rootLayer->RemoveSubLayerPath(0);

    const auto view = host.viewport.viewportCamera();
    const SdfPath eyePath("/CameraFromView");
    auto createAtEye = stageviz::newCameraPath(SdfPath::AbsoluteRootPath(), "CameraFromView", view, UsdTimeCode(2));
    createAtEye.execute(current);
    drain();
    host.viewport.updatePrims({});
    require(!host.viewport.guidePathsInRect(host.viewport.rect()).contains(eyePath),
            "a camera at the free eye has no screen-space pick target");

    host.viewport.updateAuxiliary(host.auxiliary);
    host.viewState()->setGridEnabled(true);
    host.viewport.updateStageUp(UsdGeomTokens->y);
    const SdfPath gridPath("/GridCamera");
    auto gridCamera = UsdGeomCamera::Define(stage, gridPath);
    GfCamera gridView;
    gridView.SetTransform(GfMatrix4d().SetTranslate(GfVec3d(0, 3, 5)));
    const GfRange1f clip(1.0f, 4.0f);
    gridView.SetClippingRange(clip);
    gridView.SetFocusDistance(5000);
    gridCamera.SetFromCamera(gridView, UsdTimeCode::Default());
    host.viewport.updateBoundingBox({});
    host.viewState()->setCameraPath(gridPath);
    const auto previewClip = host.viewport.viewportCamera().GetClippingRange();
    require(previewClip.GetMin() == clip.GetMin() && previewClip.GetMax() > 17.0f,
            "an empty-stage camera viewport includes the far edge of the editor grid");
    require(gridCamera.GetCamera(UsdTimeCode(2)).GetClippingRange() == clip,
            "the editor grid does not author camera clipping");

    const SdfPath lightPath("/FrameLight");
    const SdfPath distantCameraPath("/FrameCamera");
    auto frameLight = stage->DefinePrim(lightPath, TfToken("RectLight"));
    UsdGeomXformable(frameLight).AddTranslateOp().Set(GfVec3d(4, 3, -40));
    auto frameCamera = UsdGeomCamera::Define(stage, distantCameraPath);
    frameCamera.AddTranslateOp().Set(GfVec3d(0, 3, -65));
    host.viewport.updatePrims({});
    const auto guidesOnly = host.viewport.framingBounds().ComputeAlignedRange();
    require(!guidesOnly.IsEmpty() && guidesOnly.GetMin()[2] < -65 && guidesOnly.GetMax()[2] >= -40,
            "Frame All includes camera and light guide shapes on a stage without geometry");
    const auto lightBounds = host.viewport.framingBounds({ lightPath }).ComputeAlignedRange();
    require(lightBounds.GetMin()[2] < -40 && lightBounds.GetMax()[2] == -40,
            "framing a selected light includes its guide");

    const SdfPath geometryPath("/Geometry");
    const auto geometry = UsdGeomCube::Define(stage, geometryPath);
    geometry.AddTranslateOp().Set(GfVec3d(19, 0, 0));
    drain();
    host.viewport.updateBoundingBox(host.viewport.framingBounds({ geometryPath }));
    const auto combined = host.viewport.framingBounds().ComputeAlignedRange();
    require(combined.GetMin()[2] < -65 && combined.GetMax()[2] >= 1, "Frame All combines geometry and guide bounds");
    require(host.viewport.viewportCamera().GetClippingRange() == clip,
            "a camera with scene geometry uses the authored clipping range");
    const auto visible = host.viewport.guidePathsInRect(host.viewport.rect());
    require(visible.contains(lightPath) && visible.contains(distantCameraPath),
            "light and camera guides remain visible beyond authored far clipping");
    const auto lightColumns = [&] {
        QList<int> columns;
        for (int x = 0; x < host.viewport.width(); x += 16) {
            if (host.viewport.guidePathsInRect(QRectF(x, 0, 16, host.viewport.height())).contains(lightPath))
                columns.append(x);
        }
        return columns;
    };
    const auto picked = lightColumns();
    require(!picked.isEmpty() && picked.front() > host.viewport.width() / 2, "the light guide is off-center");
    host.viewCamera()->setAspectRatio(9.0 / 16.0);
    host.viewCamera()->setAspectRatioLocked(true);
    require(lightColumns() == picked, "a framing crop preserves off-center viewport picking");
    host.viewCamera()->setAspectRatioLocked(false);

    host.viewport.updateBoundingBox({});
    const QPointF wheelPosition(120, 120);
    QWheelEvent wheel(wheelPosition, wheelPosition, QPoint(), QPoint(0, 120), Qt::NoButton, Qt::NoModifier,
                      Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(&host.viewport, &wheel);
    require(std::abs(host.viewport.viewportCamera().GetTransform().ExtractTranslation()[2] - 4.4) < 1e-6,
            "empty-stage dolly uses the stage origin depth with distant lens focus and guides");
    host.viewState()->setCameraPath({});

    host.viewport.updateBoundingBox(host.viewport.framingBounds({ geometryPath }));
    host.viewState()->setCameraPath(gridPath);
    const QPointF orbitStart(120, 120);
    const QPointF orbitEnd(120, 144);
    QMouseEvent press(QEvent::MouseButtonPress, orbitStart, orbitStart, Qt::LeftButton, Qt::LeftButton,
                      Qt::AltModifier);
    QMouseEvent move(QEvent::MouseMove, orbitEnd, orbitEnd, Qt::NoButton, Qt::LeftButton, Qt::AltModifier);
    QCoreApplication::sendEvent(&host.viewport, &press);
    QCoreApplication::sendEvent(&host.viewport, &move);
    const auto orbit = host.viewport.viewportCamera().GetTransform();
    const auto pitch = GfMatrix4d().SetRotate(GfRotation(GfVec3d::XAxis(), -6.0 * host.viewport.devicePixelRatioF()));
    require(GfIsClose(orbit, gridView.GetTransform() * pitch, 1e-8),
            "an off-axis camera orbits around the stage origin even with off-center geometry");
    QMouseEvent release(QEvent::MouseButtonRelease, orbitEnd, orbitEnd, Qt::LeftButton, Qt::NoButton, Qt::AltModifier);
    QCoreApplication::sendEvent(&host.viewport, &release);
    drain();

    const auto beforeReset = gridCamera.GetCamera(UsdTimeCode(2));
    const auto freeBeforeReset = host.viewCamera()->camera();
    host.viewport.updateBoundingBox({});
    host.viewState()->resetCamera();
    drain();
    stageviz::ViewCamera defaultView;
    defaultView.setCameraUp(host.viewCamera()->cameraUp());
    defaultView.resetView();
    auto expectedReset = beforeReset;
    expectedReset.SetTransform(defaultView.camera().GetTransform());
    require(host.viewState()->cameraPath() == gridPath && gridCamera.GetCamera(UsdTimeCode(2)) == expectedReset,
            "Reset moves the active camera to the default view even without scene geometry and preserves its optics");
    require(host.viewCamera()->camera() == freeBeforeReset, "Reset on a scene camera preserves the free view");
    current->commandStack()->undo();
    drain();
    require(gridCamera.GetCamera(UsdTimeCode(2)) == beforeReset, "undo restores the pose before Reset");
    host.viewState()->setCameraPath({});
}

void
viewportLightsApi()
{
    auto* current = stageviz::session();
    require(current->newStage(), "new light guide stage");
    const auto drainWorkers = []() {
        for (int i = 0; i < 6; ++i) {
            QThreadPool::globalInstance()->waitForDone();
            QCoreApplication::sendPostedEvents(nullptr, 0);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
        }
    };
    const stageviz::LightType types[] = { stageviz::LightType::Point,   stageviz::LightType::Spot,
                                          stageviz::LightType::Distant, stageviz::LightType::Rect,
                                          stageviz::LightType::Disk,    stageviz::LightType::Cylinder,
                                          stageviz::LightType::Dome };
    QList<SdfPath> paths;
    for (int i = 0; i < 7; ++i) {
        auto command = stageviz::newLightPath(SdfPath::AbsoluteRootPath(), QString("Light%1").arg(i), types[i]);
        command.execute(current);
        drainWorkers();
        const SdfPath path(std::string("/Light") + std::to_string(i));
        paths.append(path);
        UsdGeomXformable(current->stage()->GetPrimAtPath(path)).AddTranslateOp().Set(GfVec3d(i * 4 - 12, 0, 0));
    }
    ViewportTestHost host;
    stageviz::ViewportSelection selection(host);
    host.selection = &selection;
    stageviz::ViewportGuides guides(host);
    std::string before, after;
    current->stage()->GetRootLayer()->ExportToString(&before);
    QImage image(640, 480, QImage::Format_ARGB32);
    image.fill(Qt::black);
    {
        QPainter painter(&image);
        guides.draw(painter);
    }
    for (int i = 0; i < paths.size(); ++i) {
        const QPointF center(320 + (i * 4 - 12) * 10, 240);
        require(guides.pick(center) == paths[i], "light guide pick returns its USD path");
        require(guides.pathsInRect(QRectF(center - QPointF(1, 1), QSizeF(2, 2))).contains(paths[i]),
                "sweep hits light guide");
    }
    require(guides.pathsInRect(QRectF(0, 0, 640, 480)).size() == 7, "all standard light guides visible");
    host.mask = { paths.first() };
    require(guides.pathsInRect(QRectF(0, 0, 640, 480)) == host.mask, "light guides respect isolate masks");
    host.mask.clear();
    UsdGeomImageable(current->stage()->GetPrimAtPath(paths.first())).MakeInvisible();
    require(guides.pick(QPointF(200, 240)).IsEmpty(), "hidden light is not pickable");
    UsdGeomImageable(current->stage()->GetPrimAtPath(paths.first())).MakeVisible();
    current->stage()->GetRootLayer()->ExportToString(&after);
    require(before != after, "visibility fixture changed");
    // The guides themselves must never author helper geometry in the document.
    before = after;
    guides.invalidate();
    guides.pathsInRect(QRectF(0, 0, 640, 480));
    current->stage()->GetRootLayer()->ExportToString(&after);
    require(before == after, "light guide operations do not author document USD");
}

void
viewportComponentsApi()
{
    auto* current = stageviz::session();
    require(current->newStage(), "new viewport test stage");
    UsdGeomXform::Define(current->stage(), SdfPath("/World"));
    UsdGeomCube::Define(current->stage(), SdfPath("/World/Cube"));
    std::string documentBefore;
    current->stage()->GetRootLayer()->ExportToString(&documentBefore);

    ViewportTestHost host;
    stageviz::ViewportSelection selection(host);
    host.selection = &selection;
    host.selected = { SdfPath("/World"), SdfPath("/World/A/Child"), SdfPath("/World/B") };
    host.mask = { SdfPath("/World/A") };
    require(!selection.isPathMaskedIn(SdfPath("/World")) && selection.isPathMaskedIn(SdfPath("/World/A/Child")),
            "selection keeps ancestor highlighting separate from pick masks");
    require(selection.visiblePaths() == QList<SdfPath>({ SdfPath("/World"), SdfPath("/World/A/Child") }),
            "visible-selection cache includes ancestors and masked descendants");
    host.mask.clear();
    selection.invalidateVisibleSelection();
    require(selection.visiblePaths() == host.selected, "mask changes invalidate visible-selection cache");
    host.selected.clear();
    selection.reset();
    require(selection.visiblePaths().isEmpty(), "stage reset clears visible-selection cache");

    stageviz::ViewportAuxiliary auxiliary;
    auxiliary.setStage(host.auxiliary);
    auxiliary.ensureMaterials();
    host.viewState()->setGridEnabled(true);
    auxiliary.updateGrid(host.viewState());
    const SdfPath linesPath = stageviz::paths::auxiliary::grid.AppendChild(TfToken("Lines"));
    const auto gridPoints = [&]() {
        VtVec3fArray points;
        require(UsdGeomBasisCurves(host.auxiliary->GetPrimAtPath(linesPath)).GetPointsAttr().Get(&points),
                "auxiliary grid has authored points");
        return points;
    };
    for (const auto& point : gridPoints())
        require(point[1] == 0, "Y-up grid lies in the XZ plane");
    auxiliary.setUpAxis(UsdGeomTokens->z);
    auxiliary.updateGrid(host.viewState());
    for (const auto& point : gridPoints())
        require(point[2] == 0, "Z-up grid lies in the XY plane");
    host.viewState()->setGridEnabled(false);
    auxiliary.updateGrid(host.viewState());
    require(!host.auxiliary->GetPrimAtPath(stageviz::paths::auxiliary::grid),
            "disabling the grid removes auxiliary geometry");
    auxiliary.updateAxis(host.viewCamera()->camera(), true, 2.0);
    require(auxiliary.axisImage().size() == QSize(144, 144) && auxiliary.axisImage().devicePixelRatio() == 2.0,
            "camera-axis image preserves logical size on high-DPI displays");
    const GfMatrix4d axisView = host.viewCamera()->camera().GetFrustum().ComputeViewMatrix();
    const GfVec3d zDirection = axisView.TransformDir(GfVec3d::ZAxis());
    require(auxiliary.hitTestAxis(QPointF(36.0 + zDirection[0] * 22.0, 36.0 - zDirection[1] * 22.0),
                                  host.viewCamera()->camera())
                == 2,
            "camera-axis bubble hit testing follows the resized axis image");

    const int originalAxisSize = stageviz::ui()->axisSize(stageviz::UI::Medium);
    const GfCamera axisCamera;
    for (int size : { 36, 72, 144, 85 }) {
        stageviz::ui()->setAxisSize(stageviz::UI::Medium, size);
        for (qreal dpr : { 1.0, 2.0 }) {
            auxiliary.updateAxis(axisCamera, true, dpr);
            require(auxiliary.axisImage().size() == QSize(qRound(size * dpr), qRound(size * dpr))
                        && auxiliary.axisImage().devicePixelRatio() == dpr,
                    "UI axis size determines logical image extent independently of DPI");
            const qreal center = size / 2.0;
            const qreal radius = size * (11.0 / 36.0);
            const qreal hitRadius = size / 6.0;
            require(auxiliary.hitTestAxis(QPointF(center + radius, center), axisCamera) == 0,
                    "axis hit testing follows scaled X bubble");
            require(auxiliary.hitTestAxis(QPointF(center + radius + hitRadius * .9, center), axisCamera) == 0
                        && auxiliary.hitTestAxis(QPointF(center + radius + hitRadius + 1, center), axisCamera) == -1,
                    "axis hit padding scales with the drawn bubble");
        }
    }
    stageviz::ui()->setAxisSize(stageviz::UI::Medium, originalAxisSize);

    stageviz::ViewportGizmo gizmo(host);
    stageviz::ViewportGizmo::Frame frame;
    const std::string documentBeforeWarmup = [&]() {
        std::string text;
        host.stage()->GetRootLayer()->ExportToString(&text);
        return text;
    }();
    gizmo.update(frame);
    const SdfPath warmupRoot = stageviz::paths::auxiliary::transform;
    require(bool(host.auxiliary->GetPrimAtPath(warmupRoot.AppendChild(TfToken("Rotate")).AppendChild(TfToken("X"))))
                && UsdGeomImageable(host.auxiliary->GetPrimAtPath(warmupRoot)).ComputeVisibility()
                       == UsdGeomTokens->invisible,
            "disabled gizmo prepares hidden meshes before the first interaction");
    std::string preparedAuxiliary;
    host.auxiliary->GetRootLayer()->ExportToString(&preparedAuxiliary);
    gizmo.update(frame);
    std::string repeatedAuxiliary;
    host.auxiliary->GetRootLayer()->ExportToString(&repeatedAuxiliary);
    std::string documentAfterWarmup;
    host.stage()->GetRootLayer()->ExportToString(&documentAfterWarmup);
    require(preparedAuxiliary == repeatedAuxiliary && documentBeforeWarmup == documentAfterWarmup,
            "preparing handles is idempotent and leaves document USD unchanged");
    frame.enabled = true;
    frame.pivotValid = true;
    frame.orientationValid = true;
    frame.mode = stageviz::ViewportGizmo::Mode::Move;
    require(gizmo.worldPerPixel(frame.pivot) > 0, "gizmo uses a valid camera-space size");
    gizmo.update(frame);
    require(gizmo.hitTest(frame, QPointF(320, 240)) == 11, "move center maps to free translation");
    const SdfPath gizmoPath = stageviz::paths::auxiliary::transform;
    for (const char* mode : { "Move", "Rotate", "Scale" }) {
        for (const char* axis : { "X", "Y", "Z" }) {
            const UsdGeomMesh mesh(
                host.auxiliary->GetPrimAtPath(gizmoPath.AppendChild(TfToken(mode)).AppendChild(TfToken(axis))));
            TfToken scheme;
            require(mesh && mesh.GetSubdivisionSchemeAttr().Get(&scheme) && scheme == UsdGeomTokens->none,
                    "fully tessellated gizmo handles do not enter the subdivision rendering path");
        }
    }
    require(UsdGeomImageable(host.auxiliary->GetPrimAtPath(gizmoPath)).ComputeVisibility() == UsdGeomTokens->inherited,
            "gizmo geometry is visible after update");
    frame.mode = stageviz::ViewportGizmo::Mode::Rotate;
    gizmo.update(frame);
    require(gizmo.hitTest(frame, QPointF(320, 240)) == 10, "rotate center maps to free rotation");
    require(UsdGeomImageable(host.auxiliary->GetPrimAtPath(gizmoPath.AppendChild(TfToken("Move")))).ComputeVisibility()
                == UsdGeomTokens->invisible,
            "switching modes hides inactive handle geometry");
    frame.mode = stageviz::ViewportGizmo::Mode::Scale;
    gizmo.update(frame);
    require(gizmo.hitTest(frame, QPointF(320, 240)) == 12, "scale center maps to uniform scaling");
    gizmo.clear();
    require(UsdGeomImageable(host.auxiliary->GetPrimAtPath(gizmoPath)).ComputeVisibility() == UsdGeomTokens->invisible,
            "clearing selection hides handle geometry");
    host.auxiliary = UsdStage::CreateInMemory();
    gizmo.reset();
    gizmo.update(frame);
    require(bool(host.auxiliary->GetPrimAtPath(gizmoPath.AppendChild(TfToken("Scale")).AppendChild(TfToken("X")))),
            "auxiliary stage replacement rebuilds handle resources");

    host.viewport.setMoveEnabled(true);
    require(host.viewport.transformEnabled() && host.viewport.moveEnabled(), "widget forwards move mode to the tool");
    host.viewport.setRotateEnabled(true);
    require(host.viewport.rotateEnabled() && !host.viewport.moveEnabled(),
            "widget forwards mutually exclusive rotate mode");
    host.viewport.setPivotEnabled(true);
    require(host.viewport.pivotEnabled() && host.viewport.rotateEnabled(), "pivot toggle preserves the current tool");
    host.viewport.setPivotEnabled(false);
    require(!host.viewport.pivotEnabled(), "pivot toggle is independent of transform mode");
    host.viewport.setScaleEnabled(true);
    require(host.viewport.scaleEnabled() && !host.viewport.rotateEnabled(), "widget forwards scale mode to the tool");
    host.viewport.setTransformEnabled(false);
    require(!host.viewport.transformEnabled() && !host.viewport.scaleEnabled(),
            "widget disables manipulation through the tool");
    std::string documentAfter;
    current->stage()->GetRootLayer()->ExportToString(&documentAfter);
    require(documentBefore == documentAfter,
            "auxiliary presentation and mode changes never author into the document stage");
}

void
viewerToolsPanelApi()
{
    stageviz::Settings settings;
    settings.setValue("viewer/playbackVisible", false);
    const auto checkPagesHidden = [](QStackedWidget* panel) {
        for (int index : { 0, 1, 0 }) {
            panel->setCurrentIndex(index);
            QCoreApplication::processEvents();
            require(panel->isHidden() && !panel->isVisible(), "unchecked Tools hides either panel page");
        }
    };
    {
        stageviz::Viewer viewer;
        viewer.show();
        QCoreApplication::processEvents();
        auto* action = viewer.findChild<QAction*>("viewTools");
        auto* view = viewer.findChild<stageviz::RenderView*>();
        auto* panel = viewer.findChild<QStackedWidget*>("panelWidget");
        require(action && view && panel && action->text() == "Tools" && action->isCheckable(),
                "Tools action controls the shared playback and manipulator panel");
        require(!action->isChecked() && !viewer.findChild<QAction*>("viewPlayback"),
                "legacy Playback preference migrates to Tools");
        checkPagesHidden(panel);
        action->setChecked(true);
        require(panel->isVisible(), "checked Tools reveals the current page");
        panel->setCurrentIndex(1);
        require(panel->isVisible(), "checked Tools also reveals manipulator controls");
        view->setPanelVisible(false);
        require(panel->isHidden(), "outer panel suppression still wins");
        view->setPanelVisible(true);
        require(panel->isVisible(), "restoring outer panel preserves the Tools preference");
        action->setChecked(false);
        checkPagesHidden(panel);
        require(viewer.close(), "close viewer with Tools hidden");
    }
    require(!settings.value("viewer/toolsVisible", true).toBool(), "Tools visibility is saved under its own key");
    settings.setValue("viewer/playbackVisible", true);
    {
        stageviz::Viewer viewer;
        viewer.show();
        QCoreApplication::processEvents();
        auto* action = viewer.findChild<QAction*>("viewTools");
        auto* panel = viewer.findChild<QStackedWidget*>("panelWidget");
        require(action && panel && !action->isChecked(), "new Tools preference takes precedence on restart");
        checkPagesHidden(panel);
        action->setChecked(true);
        require(panel->isVisible() && viewer.close(), "Tools can be restored and saved");
    }
    require(settings.value("viewer/toolsVisible", false).toBool(), "shown Tools preference persists");
}

void
saveMaterialHandoffApi()
{
    QTemporaryDir directory;
    stageviz::Viewer viewer;
    viewer.resize(1000, 700);
    viewer.show();
    QCoreApplication::processEvents();
    auto* view = viewer.findChild<stageviz::RenderView*>();
    require(view, "viewer owns the save handoff viewport");
    auto* current = stageviz::session();
    current->setPreserveState(false);
    require(current->newStage(), "create first-save material stage");
    current->viewState()->setMaterialMode(stageviz::ViewState::All);
    current->viewState()->setSceneMaterialsEnabled(true);
    current->viewState()->setRenderMode(stageviz::ViewState::Shaded);
    current->viewState()->setGridEnabled(false);
    const auto stage = current->stage();
    for (int i = 0; i < 2; ++i) {
        const SdfPath materialPath("/Materials/Paint" + std::to_string(i));
        auto material = UsdShadeMaterial::Define(stage, materialPath);
        auto shader = UsdShadeShader::Define(stage, materialPath.AppendChild(TfToken("Surface")));
        shader.CreateIdAttr(VtValue(TfToken("ND_standard_surface_surfaceshader")));
        shader.CreateInput(TfToken("base"), SdfValueTypeNames->Float).Set(0.f);
        shader.CreateInput(TfToken("specular"), SdfValueTypeNames->Float).Set(0.f);
        shader.CreateInput(TfToken("emission"), SdfValueTypeNames->Float).Set(1.f);
        shader.CreateInput(TfToken("emission_color"), SdfValueTypeNames->Color3f)
            .Set(i ? GfVec3f(0, 0, 1) : GfVec3f(1, 0, 0));
        material.CreateSurfaceOutput(TfToken("mtlx"))
            .ConnectToSource(shader.CreateOutput(TfToken("out"), SdfValueTypeNames->Token));
        auto cube = UsdGeomCube::Define(stage, SdfPath("/World/Cube" + std::to_string(i)));
        cube.AddTranslateOp().Set(GfVec3d(i ? 1.5 : -1.5, 0, 0));
        UsdShadeMaterialBindingAPI::Apply(cube.GetPrim()).Bind(material);
    }
    auto* camera = current->viewState()->viewCamera();
    camera->setCameraUp(stageviz::ViewCamera::Y);
    camera->setAxisYaw(0);
    camera->setAxisPitch(0);
    camera->setAxisRoll(0);
    camera->frame(GfBBox3d(GfRange3d(GfVec3d(-3, -1, -1), GfVec3d(3, 1, 1))));
    auto* viewport = view->findChild<stageviz::ViewportWidget*>();
    int checkpoint = 0;
    const auto settle = [&]() {
        ++checkpoint;
        QElapsedTimer timer;
        timer.start();
        do {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
            viewport->repaint();
            QThread::msleep(5);
        } while ((!viewport->isValid() || !viewport->property("renderConverged").toBool()
                  || viewport->property("stageHandoffPending").toBool())
                 && timer.elapsed() < 30000);
        if (!viewport->property("renderConverged").toBool() || viewport->property("stageHandoffPending").toBool())
            std::cerr << "save checkpoint " << checkpoint << " valid=" << viewport->isValid()
                      << " converged=" << viewport->property("renderConverged").toBool()
                      << " pending=" << viewport->property("pendingMaterials").toULongLong()
                      << " handoff=" << viewport->property("stageHandoffPending").toBool()
                      << " navigating=" << viewport->property("interactiveNavigation").toBool() << std::endl;
        require(viewport->property("renderConverged").toBool() && !viewport->property("stageHandoffPending").toBool(),
                "saved viewport converges");
    };
    settle();
    const QImage reference = viewport->grabFramebuffer();
    int redPixels = 0, bluePixels = 0;
    for (int y = 0; y < reference.height(); ++y)
        for (int x = 0; x < reference.width(); ++x) {
            const auto color = reference.pixelColor(x, y);
            redPixels += color.red() > color.blue() + 80;
            bluePixels += color.blue() > color.red() + 80;
        }
    if (redPixels <= 50 || bluePixels <= 50) {
        directory.setAutoRemove(false);
        reference.save(directory.filePath("reference.png"));
        std::cerr << "save reference red=" << redPixels << " blue=" << bluePixels
                  << " image=" << directory.filePath("reference.png").toStdString() << std::endl;
    }
    require(redPixels > 50 && bluePixels > 50, "reference contains both visibly shaded MaterialX materials");
    const auto behavior = viewport->updateBehavior();
    bool recording = false, reading = false;
    int frames = 0;
    QObject::connect(viewport, &stageviz::ViewportWidget::renderReady, view, [&](qint64) {
        if (recording && !reading) {
            reading = true;
            require(viewport->property("pendingMaterials").toULongLong() == 0,
                    "equivalent saves do not prepare materials again");
            require(viewport->grabFramebuffer() == reference, "every save frame keeps existing shading");
            ++frames;
            reading = false;
        }
    });
    for (const auto& file : { directory.filePath("first.usda"), directory.filePath("second.usdc") }) {
        const int before = frames;
        recording = true;
        const auto root = current->stage()->GetRootLayer();
        const bool saved = root->IsAnonymous()
                               ? current->saveToFile(file)
                               : current->saveLayerAs(QString::fromStdString(root->GetIdentifier()), file);
        require(saved, "first save or root-layer Save As succeeds");
        require(camera->cameraUp() == stageviz::ViewCamera::Y, "saving preserves camera orientation");
        require(!viewport->property("stageHandoffPending").isValid(), "save has no temporary framebuffer handoff");
        require(viewport->grabFramebuffer() == reference, "existing shading survives stage replacement immediately");
        settle();
        require(frames > before, "normal presentation frames were exercised");
        recording = false;
        require(viewport->grabFramebuffer() == reference, "replacement presents identical material shading");
        require(viewport->updateBehavior() == behavior, "handoff restores Qt update behavior");
        require(current->saveToFile(file) && !viewport->property("stageHandoffPending").toBool(),
                "ordinary save leaves presentation live");
    }
    require(!current->saveToFile(QString()) && !viewport->property("stageHandoffPending").toBool(),
            "failed save never starts a handoff");
    current->viewState()->setRenderMode(stageviz::ViewState::Wireframe);
    settle();
    require(viewport->capturePaths(false).contains(SdfPath("/World/Cube0")),
            "post-save representation and capture pulls use the rebound scene data");
    current->viewState()->setRenderMode(stageviz::ViewState::Shaded);
    settle();
    auto emission = current->stage()
                        ->GetPrimAtPath(SdfPath("/Materials/Paint0/Surface"))
                        .GetAttribute(TfToken("inputs:emission_color"));
    require(emission.Set(GfVec3f(0, 1, 0)), "edit material after equivalent saves");
    settle();
    require(viewport->grabFramebuffer() != reference, "post-save material edits still invalidate rendering");

    const auto added = UsdGeomCube::Define(current->stage(), SdfPath("/World/BeforeSave"));
    added.AddTranslateOp().Set(GfVec3d(0, 0, 0));
    require(current->saveToFile(directory.filePath("close.usda")), "save before queued geometry is presented");
    settle();
    require(viewport->capturePaths(false).contains(SdfPath("/World/BeforeSave")),
            "authoring queued before Save As is not suppressed with save-only notices");
    require(current->close() && !viewport->property("stageHandoffPending").toBool(), "close cancels a pending handoff");
    require(viewport->updateBehavior() == behavior, "close restores Qt update behavior");
}

void
materialRenderStatusApi()
{
    stageviz::Viewer viewer;
    require(stageviz::session()->newStage(), "create render status stage");
    auto* view = viewer.findChild<stageviz::RenderView*>();
    auto* bar = viewer.findChild<QStatusBar*>("statusbar");
    require(view && bar && !viewer.findChild<QLabel*>("renderStatus"), "no permanent render-ready indicator");
    const auto wait = [](int ms) {
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec();
    };
    view->renderProgress(1, 5, false, 10);
    require(!bar->currentMessage().contains("Preparing materials"), "short preparation does not flash progress");
    wait(240);
    require(bar->currentMessage().trimmed() == "Preparing materials 4 / 5", "completed count uses normal status text");
    view->renderReady(1000);
    require(bar->currentMessage().contains("Preparing materials"), "intermediate slow frames never report completion");
    view->renderProgress(0, 5, false, 10);
    require(bar->currentMessage().trimmed() == "Preparing materials 5 / 5", "completion still waits for convergence");
    wait(300);
    view->renderProgress(0, 5, true, 10);
    require(bar->currentMessage().startsWith(" Render elapsed: ") && bar->currentMessage().endsWith(" ms"),
            "slow preparation reports elapsed time");
    view->renderProgress(1, 1, false, 10);
    view->renderProgress(0, 1, true, 10);
    wait(240);
    require(bar->currentMessage().trimmed() == "Ready", "fast completion restores idle without render-ready text");
    view->renderProgress(0, 0, true, 700);
    require(bar->currentMessage().trimmed() == "Render elapsed: 700 ms", "slow single frames report elapsed time");
    view->renderProgress(0, 0, true, 10);
    require(bar->currentMessage().trimmed() == "Render elapsed: 700 ms", "ordinary frames retain the transient timing");
    view->renderProgress(1, 5, false, 10, true);
    require(bar->currentMessage().trimmed() == "Preparing materials 0 / 1",
            "an assignment shows preparation immediately without a scene-wide count");
    view->renderProgress(0, 5, false, 10);
    require(bar->currentMessage().trimmed() == "Preparing materials 1 / 1",
            "assignment preparation stays visible until the viewport converges");
    view->renderProgress(0, 5, true, 10);
    require(bar->currentMessage().trimmed() == "Ready", "a finished assignment clears preparation status");
    stageviz::session()->notifyStatus(stageviz::Session::Notify::Status::Error, "Render status test error");
    const auto error = bar->currentMessage();
    const auto style = bar->styleSheet();
    view->renderProgress(1, 1, false, 10);
    wait(240);
    view->renderProgress(0, 1, true, 600);
    require(bar->currentMessage() == error && bar->styleSheet() == style, "progress and completion preserve errors");
    view->statusReady();
    view->renderProgress(1, 1, false, 10);
    require(stageviz::session()->close(), "close render status stage");
    wait(240);
    require(!bar->currentMessage().contains("Preparing materials") && !bar->currentMessage().contains("Render ready"),
            "stage close cancels delayed progress and stale completion");
}

void
viewportCapturePathsApi()
{
    auto* current = stageviz::session();
    stageviz::RenderView view;
    view.resize(640, 480);
    view.show();
    require(current->newStage(), "create visible path capture stage");
    const auto stage = current->stage();
    const auto source = UsdGeomXform::Define(stage, SdfPath("/World/Left"));
    source.AddTranslateOp().Set(GfVec3d(-2, 0, 0));
    UsdGeomCube::Define(stage, SdfPath("/World/Left/Body")).CreateSizeAttr(VtValue(1.0));
    const auto instance = UsdGeomXform::Define(stage, SdfPath("/World/Right"));
    instance.GetPrim().GetReferences().AddInternalReference(source.GetPath());
    instance.GetPrim().SetInstanceable(true);
    instance.GetPrim().GetAttribute(TfToken("xformOp:translate")).Set(GfVec3d(2, 0, 0));
    auto* camera = current->viewState()->viewCamera();
    camera->setCameraUp(stageviz::ViewCamera::CameraUp::Y);
    camera->setAxisYaw(0);
    camera->setAxisPitch(0);
    camera->setAxisRoll(0);
    camera->frame(GfBBox3d(GfRange3d(GfVec3d(-3, -1, -1), GfVec3d(3, 1, 1))));
    auto* viewport = view.findChild<stageviz::ViewportWidget*>();
    require(viewport, "render view owns the capture viewport");
    QElapsedTimer timer;
    timer.start();
    while (!viewport->isValid() && timer.elapsed() < 10000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
        QThread::msleep(5);
    }
    require(viewport->isValid(), "initialize on-screen capture viewport");
    int ready = 0;
    QObject::connect(&view, &stageviz::RenderView::captureReady, &view, [&ready](qint64) { ++ready; });
    std::string before;
    stage->GetRootLayer()->ExportToString(&before);
    const bool canUndo = current->commandStack()->canUndo();

    const SdfPath left("/World/Left/Body"), right("/World/Right/Body");
    QOpenGLContext* previousContext = QOpenGLContext::currentContext();
    const auto scan = view.capturePaths(false);
    require(QOpenGLContext::currentContext() == previousContext, "capture restores the caller's GL context");
    require(scan.size() == 2 && scan.contains(left) && scan.contains(right),
            "tiled scan resolves source and instance proxy");
    require(view.visibleCapturePaths().isEmpty(), "fresh scan leaves menu collection empty");
    current->setMask({ left });
    require(view.capturePaths() == QList<SdfPath> { left }, "capture immediately synchronizes the left mask");
    current->setMask({});
    const auto unmasked = view.capturePaths(false);
    require(unmasked.size() == 2 && unmasked.contains(left) && unmasked.contains(right),
            "fresh scan immediately synchronizes the cleared mask, including instance proxies");
    require(view.visibleCapturePaths() == QList<SdfPath> { left }, "fresh scan preserves earlier collection");
    view.captureVisible();  // Existing native callers delegate to the same implementation.
    require(view.visibleCapturePaths() == QList<SdfPath> { left, right }, "legacy capture shares ordered collection");
    require(view.capturePaths() == QList<SdfPath> { left, right }, "repeated capture suppresses duplicates");
    require(ready == 5, "both native entry points publish the capture completion signal");
    view.clearVisibleCapture();
    view.clearVisibleCapture();
    require(view.visibleCapturePaths().isEmpty(), "clearing the collection is idempotent");
    require(current->selectionList()->paths().isEmpty(), "path captures leave selection unchanged");
    require(current->commandStack()->canUndo() == canUndo, "path captures do not create command history");
    std::string after;
    stage->GetRootLayer()->ExportToString(&after);
    require(after == before, "path captures do not author USD");
    require(current->close(), "close captured stage");
    require(view.visibleCapturePaths().isEmpty() && view.capturePaths().isEmpty(), "closed stage has no captures");
}

void
transformOperationAppliedApi()
{
    auto* current = stageviz::session();
    require(current->newStage(), "new applied transform operation stage");
    const auto stage = current->stage();
    auto source = UsdGeomXform::Define(stage, SdfPath("/Source"));
    auto mesh = UsdGeomMesh::Define(stage, SdfPath("/Source/Mesh"));
    mesh.AddTranslateOp().Set(GfVec3d(2, 3, 4));
    UsdGeomSubset::CreateGeomSubset(mesh, TfToken("A"), UsdGeomTokens->face, VtIntArray { 0 });
    UsdGeomSubset::CreateGeomSubset(mesh, TfToken("B"), UsdGeomTokens->face, VtIntArray { 1 });
    auto instance = UsdGeomXform::Define(stage, SdfPath("/Instance"));
    instance.GetPrim().GetReferences().AddInternalReference(source.GetPath());
    instance.GetPrim().SetInstanceable(true);
    instance.AddTranslateOp().Set(GfVec3d(11, 7, 1));
    const QList<SdfPath> selected { SdfPath("/Instance/Mesh/A"), SdfPath("/Instance/Mesh/B") };
    current->selectionList()->updatePaths(selected);
    auto* stack = current->commandStack();
    stack->clear();
    const auto drain = []() {
        for (int i = 0; i < 6; ++i) {
            QThreadPool::globalInstance()->waitForDone();
            QCoreApplication::sendPostedEvents(nullptr, 0);
            QCoreApplication::processEvents();
        }
    };
    std::string original;
    stage->GetRootLayer()->ExportToString(&original);
    stageviz::TransformOperation operation;
    QString error;
    require(stageviz::beginTransformOperation(stage, selected, operation, error), "begin resolved Applied operation");
    require(operation.paths == QList<SdfPath> { SdfPath("/Instance") }, "proxy subsets share one instance target");
    QStringList errors;
    const auto prepared = stageviz::prepareTransforms(stage, operation.paths, operation.edit.before, &errors);
    const GfMatrix4d delta = GfMatrix4d(1).SetTranslate(GfVec3d(3, -2, 9));
    require(stageviz::applyTransformOperation(stage, operation, prepared, delta, &errors),
            "author interactive preview");
    std::string preview;
    stage->GetRootLayer()->ExportToString(&preview);
    require(preview != original, "preview authors a transform before history registration");
    stack->execute(new stageviz::Command(stageviz::setTransforms(operation)),
                   stageviz::CommandStack::ExecutionMode::Applied);
    drain();
    std::string registered;
    stage->GetRootLayer()->ExportToString(&registered);
    require(registered == preview && stack->canUndo(), "Applied records history without executing the transform twice");
    stack->undo();
    drain();
    std::string restored;
    stage->GetRootLayer()->ExportToString(&restored);
    require(restored == original && !stack->canUndo(), "one undo restores exact original opinions");
    require(current->selectionList()->paths() == selected, "Applied undo preserves original subset selection");
    stack->redo();
    drain();
    stage->GetRootLayer()->ExportToString(&registered);
    require(registered == preview, "Applied redo reproduces the preview exactly");
    require(current->selectionList()->paths() == selected, "Applied redo preserves original subset selection");
}

void
pivotOperationAppliedApi()
{
    auto* current = stageviz::session();
    require(current->newStage(), "new applied transform operation stage");
    const auto stage = current->stage();
    auto source = UsdGeomXform::Define(stage, SdfPath("/Source"));
    auto mesh = UsdGeomMesh::Define(stage, SdfPath("/Source/Mesh"));
    mesh.AddTranslateOp().Set(GfVec3d(2, 3, 4));
    UsdGeomSubset::CreateGeomSubset(mesh, TfToken("A"), UsdGeomTokens->face, VtIntArray { 0 });
    UsdGeomSubset::CreateGeomSubset(mesh, TfToken("B"), UsdGeomTokens->face, VtIntArray { 1 });
    auto instance = UsdGeomXform::Define(stage, SdfPath("/Instance"));
    instance.GetPrim().GetReferences().AddInternalReference(source.GetPath());
    instance.GetPrim().SetInstanceable(true);
    instance.AddTranslateOp().Set(GfVec3d(11, 7, 1));
    const QList<SdfPath> selected { SdfPath("/Instance/Mesh/A"), SdfPath("/Instance/Mesh/B") };
    current->selectionList()->updatePaths(selected);
    auto* stack = current->commandStack();
    stack->clear();
    const auto drain = []() {
        for (int i = 0; i < 6; ++i) {
            QThreadPool::globalInstance()->waitForDone();
            QCoreApplication::sendPostedEvents(nullptr, 0);
            QCoreApplication::processEvents();
        }
    };
    std::string original;
    stage->GetRootLayer()->ExportToString(&original);
    stageviz::PivotOperation operation;
    QString error;
    require(stageviz::beginPivotOperation(stage, selected, operation, error), "begin resolved Applied operation");
    require(operation.paths == QList<SdfPath> { SdfPath("/Instance") }, "proxy subsets share one instance target");
    QStringList errors;
    const GfMatrix4d delta = GfMatrix4d(1).SetTranslate(GfVec3d(3, -2, 9));
    require(stageviz::applyPivotOperation(stage, operation, delta, &errors), "author interactive preview");
    std::string preview;
    stage->GetRootLayer()->ExportToString(&preview);
    require(preview != original, "preview authors a transform before history registration");
    stack->execute(new stageviz::Command(stageviz::setPivotTransforms(operation)),
                   stageviz::CommandStack::ExecutionMode::Applied);
    drain();
    std::string registered;
    stage->GetRootLayer()->ExportToString(&registered);
    require(registered == preview && stack->canUndo(), "Applied records history without executing the transform twice");
    stack->undo();
    drain();
    std::string restored;
    stage->GetRootLayer()->ExportToString(&restored);
    require(restored == original && !stack->canUndo(), "one undo restores exact original opinions");
    require(current->selectionList()->paths() == selected, "Applied undo preserves original subset selection");
    stack->redo();
    drain();
    stage->GetRootLayer()->ExportToString(&registered);
    require(registered == preview, "Applied redo reproduces the preview exactly");
    require(current->selectionList()->paths() == selected, "Applied redo preserves original subset selection");
}

void
viewportTransformClippingApi()
{
    auto* current = stageviz::session();
    require(current->newStage(), "new live transform clipping stage");
    const SdfPath path("/World/Shape");
    const auto cube = UsdGeomCube::Define(current->stage(), path);
    const auto drain = []() {
        for (int i = 0; i < 6; ++i) {
            QThreadPool::globalInstance()->waitForDone();
            QCoreApplication::sendPostedEvents(nullptr, 0);
            QCoreApplication::processEvents();
        }
    };
    drain();
    ViewportTestHost host;
    stageviz::ViewportSelection selection(host);
    host.selection = &selection;
    host.selected = { path };
    stageviz::ViewportTransform transform(host);
    transform.setMode(stageviz::ViewportTransform::Mode::Move, true);
    auto* camera = host.viewCamera();
    const GfRange3d initial(GfVec3d(-1), GfVec3d(1));
    camera->setSceneRange(initial);
    camera->setFocusPoint(GfVec3d(0));
    camera->setCameraDistance(20);
    const auto before = camera->camera();
    const auto view = before.GetFrustum().ComputeViewMatrix();
    const auto world = before.GetTransform();
    const auto away = world.TransformDir(GfVec3d(0, 0, -1000));
    int boundsNotifications = 0;
    const auto connection = QObject::connect(current, &stageviz::Session::boundingBoxChanged,
                                             [&boundsNotifications](const GfBBox3d&) { ++boundsNotifications; });
    QString error;
    require(transform.beginNumericEdit(error), "begin deferred transform preview");
    for (int step = 1; step <= 20; ++step) {
        require(transform.updateNumericEdit(away * (step / 20.0), error), "advance live transform preview");
        const auto position = UsdGeomXformCache().GetLocalToWorldTransform(cube.GetPrim()).ExtractTranslation();
        const double depth = -view.Transform(position)[2];
        require(depth < camera->camera().GetClippingRange().GetMax(), "moving shape remains inside the live far clip");
        require(camera->camera().GetTransform() == before.GetTransform(), "clip expansion never moves the camera");
    }
    require(boundsNotifications == 0 && current->primsUpdate() == stageviz::Session::PrimsUpdate::Deferred,
            "preview does not trigger stage bounds scans or end the deferred batch");
    require(camera->camera().GetClippingRange().GetMax() > before.GetClippingRange().GetMax(),
            "live preview expands the stale rear clipping plane");
    transform.finishNumericEdit();
    drain();
    require(current->primsUpdate() == stageviz::Session::PrimsUpdate::Immediate && boundsNotifications > 0,
            "release refreshes stage bounds through the existing session path");
    camera->setSceneRange(initial);
    require(camera->camera().GetClippingRange() == before.GetClippingRange(), "release clears transient bounds");
    current->commandStack()->undo();
    drain();
    require(GfIsClose(UsdGeomXformCache().GetLocalToWorldTransform(cube.GetPrim()), GfMatrix4d(1), 1e-8),
            "one undo restores the pre-preview transform");
    current->commandStack()->redo();
    drain();
    require(GfIsClose(UsdGeomXformCache().GetLocalToWorldTransform(cube.GetPrim()).ExtractTranslation(), away, 1e-8),
            "redo restores the committed displacement");
    QObject::disconnect(connection);
    transform.close();
}

void
viewportTransformPivotApi()
{
    auto* current = stageviz::session();
    require(current->newStage(), "new stage for selection pivot cache regression");
    const SdfPath leftPath("/World/Left");
    const SdfPath rightPath("/World/Right");
    const auto left = UsdGeomCube::Define(current->stage(), leftPath);
    const auto right = UsdGeomCube::Define(current->stage(), rightPath);
    const auto leftTranslate = left.AddTranslateOp();
    const auto rightTranslate = right.AddTranslateOp();
    leftTranslate.Set(GfVec3d(-2, 0, 0));
    rightTranslate.Set(GfVec3d(2, 0, 0));
    stageviz::bbox::clear();
    {
        stageviz::bbox::CacheGuard cache;
        cache.ComputeWorldBound(left.GetPrim());
        cache.ComputeWorldBound(right.GetPrim());
    }
    // Fixture mutations deliberately leave the shared cache stale, as happens
    // when transform notices defer the expensive complete-stage bound refresh.
    leftTranslate.Set(GfVec3d(8, 0, 0));
    rightTranslate.Set(GfVec3d(12, 0, 0));
    ViewportTestHost host;
    stageviz::ViewportSelection selection(host);
    host.selection = &selection;
    host.selected = { leftPath, rightPath };
    stageviz::ViewportTransform transform(host);
    transform.setReferenceFrame(stageviz::ViewportTransform::ReferenceFrame::World);
    transform.setMode(stageviz::ViewportTransform::Mode::Rotate, true);
    // The active (last selected) object is freshly at (12, 0, 0),
    // projecting to (440, 240). Its stale cached bounds still place it at 2.
    std::string beforeNoMotion;
    current->stage()->GetRootLayer()->ExportToString(&beforeNoMotion);
    require(transform.beginDrag(QPointF(440, 240)), "rotation uses the fresh active object pivot");
    require(transform.dragging(), "fresh pivot starts the rotation gesture");
    transform.endDrag();
    require(!transform.dragging() && !transform.deferringUpdates(), "ending the gesture restores session updates");
    std::string afterNoMotion;
    current->stage()->GetRootLayer()->ExportToString(&afterNoMotion);
    require(afterNoMotion == beforeNoMotion, "zero-motion drag restores temporary transform normalization");
}

void
viewportTransformIsolatedParentApi()
{
    auto* current = stageviz::session();
    require(current->newStage(), "new isolated descendant fixture");
    const auto parent = UsdGeomXform::Define(current->stage(), SdfPath("/World/Parent"));
    UsdGeomXform::Define(current->stage(), SdfPath("/World/Parent/Nested"));
    const auto child = UsdGeomCube::Define(current->stage(), SdfPath("/World/Parent/Nested/Cube"));
    UsdGeomCube::Define(current->stage(), SdfPath("/World/Other"));
    parent.AddTranslateOp().Set(GfVec3d(3, 2, 1));
    ViewportTestHost host;
    stageviz::ViewportSelection selection(host);
    host.selection = &selection;
    host.mask = { child.GetPath() };
    stageviz::ViewportTransform transform(host);
    for (const auto mode : { stageviz::ViewportTransform::Mode::Move, stageviz::ViewportTransform::Mode::Rotate,
                             stageviz::ViewportTransform::Mode::Scale }) {
        transform.setMode(mode, true);
        for (const auto path : { parent.GetPath(), child.GetPath(), SdfPath("/World/Parent/Nested") }) {
            host.selected = { path };
            transform.selectionChanged(false);
            require(transform.hasActiveHandle(), "isolated descendant and its selected ancestors retain handles");
            transform.updateGeometry();
            const auto gizmo = host.auxiliary->GetPrimAtPath(stageviz::paths::auxiliary::transform);
            require(bool(gizmo), "selected ancestor creates gizmo geometry during isolation");
            require(GfIsClose(UsdGeomXformCache().GetLocalToWorldTransform(gizmo).ExtractTranslation(),
                              GfVec3d(3, 2, 1), 1e-6),
                    "isolated ancestor handle stays on the selected transform pivot");
        }
        host.selected = { SdfPath("/World/Other") };
        transform.selectionChanged(false);
        require(!transform.hasActiveHandle(), "unrelated isolated-out selection has no handle");
        host.selected = { parent.GetPath(), SdfPath("/World/Other") };
        transform.selectionChanged(false);
        require(transform.hasActiveHandle(), "unrelated selection does not suppress the selected ancestor");
    }
    parent.CreateVisibilityAttr().Set(UsdGeomTokens->invisible);
    transform.selectionChanged(false);
    require(!transform.hasActiveHandle(), "USD-invisible ancestors remain excluded from handles");
}

void
viewportGizmoAffineFrameApi()
{
    auto* current = stageviz::session();
    for (bool reflected : { false, true }) {
        for (bool onParent : { false, true }) {
            require(current->newStage(), "new projective matrix fixture");
            const auto parent = UsdGeomXform::Define(current->stage(), SdfPath("/Parent"));
            const auto cube = UsdGeomCube::Define(current->stage(), SdfPath("/Parent/Cube"));
            GfMatrix4d rotation(1.0);
            rotation.SetRotate(GfRotation(GfVec3d::ZAxis(), 31));
            GfMatrix4d matrix(1.0);
            matrix.SetScale(GfVec3d(reflected ? -14.95 : 14.95, 14.95, 14.95));
            matrix *= rotation;
            matrix[0][3] = -.87;
            matrix[1][3] = .25;
            matrix[2][3] = -.1;
            matrix[3][3] = .7;
            const auto target = onParent ? parent.GetPrim() : cube.GetPrim();
            UsdGeomXformable(target).MakeMatrixXform().Set(matrix);
            ViewportTestHost host;
            stageviz::ViewportSelection selection(host);
            host.selection = &selection;
            host.selected = { cube.GetPath() };
            stageviz::ViewportTransform transform(host);
            for (const auto reference : { stageviz::ViewportTransform::ReferenceFrame::Object,
                                          stageviz::ViewportTransform::ReferenceFrame::Parent,
                                          stageviz::ViewportTransform::ReferenceFrame::World }) {
                transform.setReferenceFrame(reference);
                for (const auto mode :
                     { stageviz::ViewportTransform::Mode::Move, stageviz::ViewportTransform::Mode::Rotate,
                       stageviz::ViewportTransform::Mode::Scale }) {
                    transform.setMode(mode, true);
                    transform.selectionChanged(false);
                    transform.updateGeometry();
                    const auto gizmo = host.auxiliary->GetPrimAtPath(stageviz::paths::auxiliary::transform);
                    require(bool(gizmo), "projective document matrix retains gizmo geometry");
                    const auto frame = UsdGeomXformCache().GetLocalToWorldTransform(gizmo);
                    for (int row = 0; row < 3; ++row)
                        require(std::abs(frame[row][3]) < 1e-12, "gizmo frame excludes projective matrix components");
                    require(std::abs(frame[3][3] - 1) < 1e-12, "gizmo frame keeps affine homogeneous coordinate");
                    GfMatrix4d expected(1.0);
                    if (reference == stageviz::ViewportTransform::ReferenceFrame::Object
                        || (onParent && reference == stageviz::ViewportTransform::ReferenceFrame::Parent)) {
                        expected.SetScale(GfVec3d(reflected ? -1 : 1, 1, 1));
                        expected *= rotation;
                    }
                    for (int row = 0; row < 3; ++row)
                        require(GfIsClose(frame.GetRow3(row).GetNormalized(), expected.GetRow3(row), 1e-6),
                                "gizmo preserves rotated and reflected axes without scale or perspective");
                    GfMatrix4d authored;
                    target.GetAttribute(TfToken("xformOp:transform")).Get(&authored);
                    require(authored == matrix, "gizmo sanitization never rewrites the document matrix");
                }
            }
        }
    }
}

void
viewportTransformLeadFrameApi()
{
    auto* current = stageviz::session();
    const auto drain = [] {
        QThreadPool::globalInstance()->waitForDone();
        QCoreApplication::processEvents();
    };
    for (const auto mode : { stageviz::ViewportTransform::Mode::Move, stageviz::ViewportTransform::Mode::Scale }) {
        for (const auto reference :
             { stageviz::ViewportTransform::ReferenceFrame::Object, stageviz::ViewportTransform::ReferenceFrame::Parent,
               stageviz::ViewportTransform::ReferenceFrame::World,
               stageviz::ViewportTransform::ReferenceFrame::Camera }) {
            for (bool reverse : { false, true }) {
                require(current->newStage(), "new lead frame stage");
                const SdfPath first("/First/Shape"), last("/Last/Shape");
                const auto parentA = UsdGeomXform::Define(current->stage(), first.GetParentPath());
                parentA.AddRotateXYZOp().Set(GfVec3f(13, 27, -9));
                const auto parentB = UsdGeomXform::Define(current->stage(), last.GetParentPath());
                GfMatrix4d reflected(1.0);
                reflected.SetScale(GfVec3d(-1, 1, 1));
                reflected *= GfMatrix4d(1.0).SetRotate(GfRotation(GfVec3d::ZAxis(), 90));
                parentB.MakeMatrixXform().Set(reflected);
                UsdGeomCube::Define(current->stage(), first);
                UsdGeomCube::Define(current->stage(), last);
                UsdGeomCube::Define(current->stage(), first.AppendChild(TfToken("Detail")));
                const SdfPath preservedPath("/UnselectedInstance");
                const auto preserved = UsdGeomXform::Define(current->stage(), preservedPath);
                preserved.GetPrim().GetReferences().AddInternalReference(first);
                preserved.GetPrim().SetInstanceable(true);
                preserved.AddTranslateOp().Set(GfVec3d(10, 0, 0));
                drain();
                const auto preservedBefore = UsdGeomXformCache().GetLocalToWorldTransform(preserved.GetPrim());
                ViewportTestHost host;
                stageviz::ViewportSelection selection(host);
                host.selection = &selection;
                host.selected = reverse ? QList<SdfPath> { last, first } : QList<SdfPath> { first, last };
                stageviz::TransformOperation captured;
                QString error;
                require(stageviz::beginTransformOperation(current->stage(), host.selected, captured, error)
                            && captured.targetCount == 2 && captured.paths.size() == 3
                            && captured.paths.last() == preservedPath,
                        "operation appends an unselected instance after the selected targets");
                stageviz::ViewportTransform transform(host);
                transform.setReferenceFrame(reference);
                transform.setMode(mode, true);
                const auto axes = [&] {
                    transform.updateGeometry();
                    const auto matrix = UsdGeomXformCache().GetLocalToWorldTransform(
                        host.auxiliary->GetPrimAtPath(stageviz::paths::auxiliary::transform));
                    GfMatrix4d result(1.0);
                    for (int row = 0; row < 3; ++row) {
                        const auto axis = matrix.GetRow3(row).GetNormalized();
                        for (int column = 0; column < 3; ++column)
                            result[row][column] = axis[column];
                    }
                    return result;
                };
                const auto beforeAxes = axes();
                const auto beforeFirst = UsdGeomXformCache().GetLocalToWorldTransform(
                    current->stage()->GetPrimAtPath(first));
                const auto beforeLast = UsdGeomXformCache().GetLocalToWorldTransform(
                    current->stage()->GetPrimAtPath(last));
                require(transform.beginDrag(QPointF(320, 240)), "start multi-object center drag");
                transform.updateDrag(QPointF(320, 240));
                require(GfIsClose(axes(), beforeAxes, 1e-6), "mouse down retains the active object's gizmo axes");
                transform.updateDrag(QPointF(338, 232));
                require(GfIsClose(axes(), beforeAxes, 1e-6),
                        "move and uniform scale retain the active reference frame");
                transform.endDrag();
                drain();
                require(GfIsClose(axes(), beforeAxes, 1e-6), "release keeps the same lead frame");
                require(GfIsClose(UsdGeomXformCache().GetLocalToWorldTransform(preserved.GetPrim()), preservedBefore,
                                  1e-6),
                        "unselected instance stays fixed during the lead-frame gesture");
                const auto afterFirst = UsdGeomXformCache().GetLocalToWorldTransform(
                    current->stage()->GetPrimAtPath(first));
                const auto afterLast = UsdGeomXformCache().GetLocalToWorldTransform(
                    current->stage()->GetPrimAtPath(last));
                current->commandStack()->undo();
                drain();
                require(GfIsClose(UsdGeomXformCache().GetLocalToWorldTransform(current->stage()->GetPrimAtPath(first)),
                                  beforeFirst, 1e-6)
                            && GfIsClose(UsdGeomXformCache().GetLocalToWorldTransform(
                                             current->stage()->GetPrimAtPath(last)),
                                         beforeLast, 1e-6),
                        "undo restores both selected transforms");
                current->commandStack()->redo();
                drain();
                require(GfIsClose(UsdGeomXformCache().GetLocalToWorldTransform(current->stage()->GetPrimAtPath(first)),
                                  afterFirst, 1e-6)
                            && GfIsClose(UsdGeomXformCache().GetLocalToWorldTransform(
                                             current->stage()->GetPrimAtPath(last)),
                                         afterLast, 1e-6),
                        "redo restores both selected transforms");
            }
        }
    }
}

void
viewportTransformIndividualRotationApi()
{
    auto* current = stageviz::session();
    require(current->newStage(), "new stage for individual rotation regression");
    const SdfPath leftPath("/Left");
    const SdfPath rightPath("/Right");
    const auto left = UsdGeomCube::Define(current->stage(), leftPath);
    const auto right = UsdGeomCube::Define(current->stage(), rightPath);
    left.AddTranslateOp().Set(GfVec3d(-2.0, 0.0, 0.0));
    right.AddTranslateOp().Set(GfVec3d(2.0, 0.0, 0.0));

    ViewportTestHost host;
    stageviz::ViewportSelection selection(host);
    host.selection = &selection;
    host.selected = { leftPath, rightPath };
    stageviz::ViewportTransform transform(host);
    transform.setReferenceFrame(stageviz::ViewportTransform::ReferenceFrame::World);
    transform.setMode(stageviz::ViewportTransform::Mode::Rotate, true);

    QString error;
    require(transform.applyNumeric(GfVec3d(0.0, 0.0, 90.0), error), "numeric rotation applies to each selected object");

    GfMatrix4d leftAfter(1.0);
    GfMatrix4d rightAfter(1.0);
    bool resetsStack = false;
    require(UsdGeomXformable(left.GetPrim()).GetLocalTransformation(&leftAfter, &resetsStack),
            "read left object transform after rotation");
    require(UsdGeomXformable(right.GetPrim()).GetLocalTransformation(&rightAfter, &resetsStack),
            "read right object transform after rotation");
    require(std::abs(leftAfter.ExtractTranslation()[0] + 2.0) < 1e-6
                && std::abs(rightAfter.ExtractTranslation()[0] - 2.0) < 1e-6,
            "each object keeps its own position instead of orbiting the lead object");
    require(std::abs(leftAfter[0][1]) > 0.9 && std::abs(rightAfter[0][1]) > 0.9,
            "each object receives the rotation delta independently");
}

void
viewportTransformPlanesApi()
{
    class ProjectedHost : public ViewportTestHost {
    public:
        bool projectWorldToScreen(const GfVec3d& world, QPointF& screen) override
        {
            return stageviz::gizmoprojection::project(viewCamera()->camera(), cameraGateRect(), world, screen);
        }
    };
    auto* current = stageviz::session();
    const auto drain = [] {
        QThreadPool::globalInstance()->waitForDone();
        QCoreApplication::processEvents();
    };
    for (bool scaling : { false, true }) {
        for (int normal = 1; normal <= 3; ++normal) {
            for (bool snap : { false, true }) {
                for (bool perspective : { false, true }) {
                    require(current->newStage(), "new plane gesture stage");
                    const SdfPath path("/Shape");
                    const auto cube = UsdGeomCube::Define(current->stage(), path);
                    GfMatrix4d orientation(1.0);
                    orientation.SetRotate(GfRotation(stageviz::ViewportGizmo::axisVector(normal), GfVec3d::ZAxis()));
                    cube.MakeMatrixXform().Set(orientation);
                    drain();
                    ProjectedHost host;
                    host.viewCamera()->setCameraUp(stageviz::ViewCamera::CameraUp::Y);
                    host.viewCamera()->setCameraView(stageviz::ViewCamera::FrontView);
                    host.viewCamera()->setFocusPoint(GfVec3d(0));
                    host.viewCamera()->setCameraDistance(20);
                    if (perspective) {
                        host.viewCamera()->setProjectionMode(stageviz::ViewCamera::FieldOfView);
                        host.viewCamera()->setAxisPitch(15);
                        host.viewCamera()->setAxisRoll(20);
                    }
                    stageviz::ViewportSelection selection(host);
                    host.selection = &selection;
                    host.selected = { path };
                    stageviz::ViewportTransform transform(host);
                    transform.setReferenceFrame(stageviz::ViewportTransform::ReferenceFrame::Object);
                    const auto mode = scaling ? stageviz::ViewportGizmo::Mode::Scale
                                              : stageviz::ViewportGizmo::Mode::Move;
                    transform.setMode(mode, true);
                    stageviz::ViewportGizmo gizmo(host);
                    stageviz::ViewportGizmo::Frame frame;
                    frame.enabled = frame.pivotValid = frame.orientationValid = true;
                    frame.mode = mode;
                    frame.orientation = orientation;
                    gizmo.update(frame);
                    const int first = normal % 3;
                    const int second = (normal + 1) % 3;
                    const auto diagonal = orientation.TransformDir(stageviz::ViewportGizmo::axisVector(first + 1)
                                                                   + stageviz::ViewportGizmo::axisVector(second + 1));
                    const double radius = gizmo.worldPerPixel(GfVec3d(0))
                                          * stageviz::ui()->gizmoSize(stageviz::UI::UIScale::Medium);
                    QPointF start, end;
                    require(host.projectWorldToScreen(diagonal * (radius * .4), start), "project plane center");
                    const int handle = normal + (scaling ? 15 : 12);
                    GfVec3d grab = diagonal * (radius * .4);
                    // A projected axis can cross a plane interior. Pick an
                    // unobstructed face point while preserving axis priority.
                    for (double u : { .34, .40, .46 }) {
                        for (double v : { .34, .40, .46 }) {
                            if (gizmo.hitTest(frame, start) == handle)
                                break;
                            grab = orientation.TransformDir(stageviz::ViewportGizmo::axisVector(first + 1) * u
                                                            + stageviz::ViewportGizmo::axisVector(second + 1) * v)
                                   * radius;
                            require(host.projectWorldToScreen(grab, start), "project plane interior");
                        }
                    }
                    require(gizmo.hitTest(frame, start) == handle, "plane interior selects its paired-axis handle");
                    const GfVec3d displacement = diagonal * 1.3;
                    require(host.projectWorldToScreen(grab + displacement, end), "project plane drag");
                    if (scaling) {
                        QPointF center;
                        require(host.projectWorldToScreen(GfVec3d(0), center), "project scale pivot");
                        const QPointF direction = start - center;
                        end = start + direction * (60.0 / std::hypot(direction.x(), direction.y()));
                    }
                    const auto before = UsdGeomXformCache().GetLocalToWorldTransform(cube.GetPrim());
                    require(transform.beginDrag(start), "start plane gesture");
                    transform.setSnap(snap);
                    transform.updateDrag(start);
                    if (!snap)
                        require(GfIsClose(UsdGeomXformCache().GetLocalToWorldTransform(cube.GetPrim()), before, 1e-6),
                                "plane gesture does not jump on mouse down");
                    transform.updateDrag(end);
                    transform.endDrag();
                    drain();
                    const auto after = UsdGeomXformCache().GetLocalToWorldTransform(cube.GetPrim());
                    require(!GfIsClose(after, before, 1e-6), "plane gesture changes transform");
                    if (scaling) {
                        const auto localDelta = after * before.GetInverse();
                        require(std::abs(localDelta[normal - 1][normal - 1] - 1.0) < 1e-6,
                                "plane scale preserves excluded component");
                        for (int component : { first, second }) {
                            require(localDelta[component][component] > 1.0,
                                    "plane scale grows both selected components");
                            if (snap)
                                require(std::abs(localDelta[component][component]
                                                 - std::round(localDelta[component][component]))
                                            < 1e-6,
                                        "plane scale snaps selected components");
                        }
                    }
                    else {
                        const auto local = orientation.GetInverse().TransformDir(after.ExtractTranslation());
                        require(std::abs(local[normal - 1]) < 1e-6, "plane move preserves excluded component");
                        require(GfIsClose(after.ExtractTranslation(), snap ? diagonal : displacement, 1e-6),
                                "plane move follows the cursor with constrained snapping");
                    }
                    current->commandStack()->undo();
                    drain();
                    require(GfIsClose(UsdGeomXformCache().GetLocalToWorldTransform(cube.GetPrim()), before, 1e-6),
                            "one undo restores plane gesture");
                    current->commandStack()->redo();
                    drain();
                    require(GfIsClose(UsdGeomXformCache().GetLocalToWorldTransform(cube.GetPrim()), after, 1e-6),
                            "redo restores plane gesture");
                    frame.pivotEditing = true;
                    require(gizmo.hitTest(frame, start) != handle, "pivot editing retains existing controls");
                }
            }
        }
    }
}

void
viewportTransformIndividualScaleApi()
{
    auto* current = stageviz::session();
    for (int gesture = 0; gesture < 5; ++gesture) {
        require(current->newStage(), "new stage for individual scale regression");
        const auto stage = current->stage();
        const SdfPath leftPath("/Left"), rightPath("/Right"), childPath("/Left/Child");
        const auto left = UsdGeomXform::Define(stage, leftPath);
        left.AddTranslateOp().Set(GfVec3d(-4, 0, 0));
        left.AddTranslateOp(UsdGeomXformOp::PrecisionDouble, TfToken("pivot")).Set(GfVec3d(1, 0, 0));
        left.AddScaleOp().Set(GfVec3f(1));
        left.AddTranslateOp(UsdGeomXformOp::PrecisionDouble, TfToken("pivot"), true);
        UsdGeomCube::Define(stage, rightPath).AddTranslateOp().Set(GfVec3d(2, 0, 0));
        UsdGeomCube::Define(stage, childPath).AddTranslateOp().Set(GfVec3d(0, 2, 0));
        ViewportTestHost host;
        host.viewCamera()->setCameraView(stageviz::ViewCamera::FrontView);
        host.viewCamera()->setFocusPoint(GfVec3d(0));
        host.viewCamera()->setCameraDistance(100);
        stageviz::ViewportSelection selection(host);
        host.selection = &selection;
        host.selected = { leftPath, childPath, rightPath };
        stageviz::ViewportTransform transform(host);
        transform.setReferenceFrame(stageviz::ViewportTransform::ReferenceFrame::World);
        transform.setMode(stageviz::ViewportTransform::Mode::Scale, true);
        const QList<SdfPath> paths { leftPath, rightPath, childPath };
        QList<GfMatrix4d> before;
        QList<GfVec3d> pivots;
        QString error;
        for (const auto& path : paths) {
            before.append(UsdGeomXformCache().GetLocalToWorldTransform(stage->GetPrimAtPath(path)));
            GfVec3d pivot;
            require(stageviz::stage::worldPivot(stage, path, pivot, error), "read original scale pivot");
            pivots.append(pivot);
        }
        GfVec3d factors(2, 3, 4);
        if (gesture == 0) {
            require(transform.applyNumeric(factors, error), "relative scale applies individually");
        }
        else if (gesture == 1) {
            require(transform.beginNumericEdit(error), "start individual numeric scale");
            require(transform.updateNumericEdit(GfVec3d(1.5), error), "first scale preview");
            require(transform.updateNumericEdit(factors, error), "scale preview uses original transforms");
            transform.finishNumericEdit();
        }
        else {
            // The lead object's pivot projects to (340, 240). Axis handles
            // start beyond the center hit area; the center is uniform scale.
            const bool axis = gesture == 3;
            QPointF start(340, 240);
            QPointF motion(40, 0);
            if (axis) {
                stageviz::ViewportGizmo probe(host);
                stageviz::ViewportGizmo::Frame frame;
                frame.enabled = frame.pivotValid = frame.orientationValid = true;
                frame.mode = stageviz::ViewportGizmo::Mode::Scale;
                frame.pivot = pivots[1];
                bool found = false;
                for (int x = 349; x < 640; ++x) {
                    if (probe.hitTest(frame, QPointF(x, 240)) == 7) {
                        start = QPointF(x, 240);
                        found = true;
                        break;
                    }
                }
                require(found, "find the projected X scale handle");
                motion = probe.axisDirection(frame, 1) * 40.0;
            }
            require(transform.beginDrag(start), "start multi-object scale gesture");
            if (gesture == 4)
                transform.setSnap(true);
            transform.updateDrag(start + motion * 0.5);
            transform.updateDrag(start + motion);
            transform.endDrag();
            const double factor = gesture == 4 ? 1.0 : std::exp(0.4);
            factors = axis ? GfVec3d(factor, 1, 1) : GfVec3d(factor);
        }
        QList<GfMatrix4d> after;
        for (qsizetype i = 0; i < paths.size(); ++i) {
            const qsizetype owner = i == 2 ? 0 : i;
            const GfMatrix4d delta = GfMatrix4d(1).SetTranslate(-pivots[owner]) * GfMatrix4d(1).SetScale(factors)
                                     * GfMatrix4d(1).SetTranslate(pivots[owner]);
            after.append(UsdGeomXformCache().GetLocalToWorldTransform(stage->GetPrimAtPath(paths[i])));
            if (!GfIsClose(after[i], before[i] * delta, 1e-6))
                std::cerr << "gesture " << gesture << " path " << paths[i] << " actual " << after[i] << " expected "
                          << before[i] * delta << std::endl;
            require(GfIsClose(after[i], before[i] * delta, 1e-6),
                    "each target scales about its own pivot and children inherit once");
        }
        if (gesture != 4) {
            current->commandStack()->undo();
            QThreadPool::globalInstance()->waitForDone();
            QCoreApplication::processEvents();
            for (qsizetype i = 0; i < paths.size(); ++i)
                require(GfIsClose(UsdGeomXformCache().GetLocalToWorldTransform(stage->GetPrimAtPath(paths[i])),
                                  before[i], 1e-6),
                        "undo restores individual scaling");
            current->commandStack()->redo();
            QThreadPool::globalInstance()->waitForDone();
            QCoreApplication::processEvents();
            for (qsizetype i = 0; i < paths.size(); ++i)
                require(GfIsClose(UsdGeomXformCache().GetLocalToWorldTransform(stage->GetPrimAtPath(paths[i])),
                                  after[i], 1e-6),
                        "redo restores individual scaling");
        }
    }
}

void
viewportTransformHierarchySyncApi()
{
    auto* current = stageviz::session();
    require(current->newStage(), "new hierarchy sync stage");
    const auto parent = UsdGeomXform::Define(current->stage(), SdfPath("/World"));
    parent.AddRotateXYZOp().Set(GfVec3f(17, 31, -12));
    parent.AddScaleOp().Set(GfVec3f(1.4, .8, 1.1));
    const auto child = UsdGeomCube::Define(current->stage(), SdfPath("/World/Cube"));
    child.AddRotateXYZOp().Set(GfVec3f(13, -21, 9));
    ViewportTestHost host;
    stageviz::ViewportSelection selection(host);
    host.selection = &selection;
    host.selected = { child.GetPath() };
    stageviz::ViewportTransform transform(host);
    GfVec3d shown(0.0);
    QObject::connect(&host.viewport, &stageviz::ViewportWidget::transformInputValuesChanged,
                     [&shown](const GfVec3d& value) { shown = value; });
    transform.setMode(stageviz::ViewportTransform::Mode::Rotate, true);
    const auto local = [&]() {
        GfMatrix4d matrix(1.0);
        bool reset = false;
        UsdGeomXformable(child.GetPrim()).GetLocalTransformation(&matrix, &reset);
        return matrix;
    };
    require(GfIsClose(shown, GfVec3d(13, -21, 9), 1e-6),
            "panel displays authored USD rotateXYZ angles under rotated scaled parent");
    const auto expectedStage = UsdStage::CreateInMemory();
    const auto expectedOp
        = UsdGeomXform::Define(expectedStage, SdfPath("/Expected")).AddRotateXYZOp(UsdGeomXformOp::PrecisionDouble);
    const auto eulerMatrix = [&](const GfVec3d& angles) {
        expectedOp.Set(angles);
        return expectedOp.GetOpTransform(UsdTimeCode::Default());
    };
    const auto drain = []() {
        for (int i = 0; i < 6; ++i) {
            QThreadPool::globalInstance()->waitForDone();
            QCoreApplication::sendPostedEvents(nullptr, 0);
            QCoreApplication::processEvents();
        }
    };
    auto* stack = current->commandStack();
    for (const auto frame :
         { stageviz::ViewportTransform::ReferenceFrame::World, stageviz::ViewportTransform::ReferenceFrame::Object,
           stageviz::ViewportTransform::ReferenceFrame::Parent }) {
        transform.setReferenceFrame(frame);
        transform.selectionChanged(false);
        for (const auto& requested : { GfVec3d(-60, 56, 70), GfVec3d(24, 89.99, -33), GfVec3d(24, 90.01, -33) }) {
            const auto before = local();
            stack->clear();
            QString error;
            require(transform.beginNumericEdit(error) && transform.updateNumericEdit(requested, error),
                    "absolute numeric rotation previews under a rotated scaled parent");
            const auto preview = local();
            require(GfIsClose(preview, eulerMatrix(requested), 1e-6),
                    "numeric values reproduce the displayed local Euler convention in every handle frame");
            transform.finishNumericEdit();
            drain();
            require(GfIsClose(local(), preview, 1e-6) && GfIsClose(shown, requested, 1e-6),
                    "Applied commit preserves preview and numeric values");
            stack->undo();
            drain();
            transform.invalidate();
            require(GfIsClose(local(), before, 1e-6) && GfIsClose(eulerMatrix(shown), before, 1e-6),
                    "undo restores both the local transform and displayed values");
            stack->redo();
            drain();
            transform.invalidate();
            require(GfIsClose(local(), preview, 1e-6) && GfIsClose(shown, requested, 1e-6),
                    "redo reproduces the preview and displayed values");
            stack->undo();
            drain();
        }
    }
    for (const auto mode : { stageviz::ViewportTransform::Mode::Move, stageviz::ViewportTransform::Mode::Scale }) {
        transform.setMode(mode, true);
        transform.selectionChanged(false);
        stack->clear();
        const auto before = local();
        QString error;
        const GfVec3d requested = mode == stageviz::ViewportTransform::Mode::Move ? GfVec3d(3, -2, 5)
                                                                                  : GfVec3d(1.5, .7, 2);
        require(transform.updateNumericEdit(requested, error), "local numeric move/scale previews in hierarchy");
        const auto preview = local();
        transform.finishNumericEdit();
        drain();
        require(GfIsClose(shown, requested, 1e-6) && GfIsClose(local(), preview, 1e-6),
                "move/scale commit retains absolute local values under rotated scaled parent");
        stack->undo();
        drain();
        require(GfIsClose(local(), before, 1e-6), "numeric move/scale undo restores hierarchy");
        stack->redo();
        drain();
        require(GfIsClose(local(), preview, 1e-6), "numeric move/scale redo reproduces preview");
        stack->undo();
        drain();
    }
    transform.setMode(stageviz::ViewportTransform::Mode::Rotate, true);
    // World Z ring: this test host projects the XY plane at ten pixels/unit.
    transform.setReferenceFrame(stageviz::ViewportTransform::ReferenceFrame::World);
    transform.invalidate();
    stack->clear();
    const auto before = local();
    stageviz::ViewportGizmo probe(host);
    const double radius = probe.worldPerPixel(GfVec3d(0)) * stageviz::ui()->gizmoSize(stageviz::UI::UIScale::Medium)
                          * 10;
    require(transform.beginDrag(QPointF(320 + radius * .8, 240 - radius * .6)), "begin hierarchy rotation ring drag");
    transform.updateDrag(QPointF(320 + radius * .6, 240 - radius * .8));
    const auto preview = local();
    const auto displayedPreview = shown;
    require(preview != before && displayedPreview != GfVec3d(0), "drag updates USD and absolute panel values");
    transform.endDrag();
    drain();
    require(GfIsClose(local(), preview, 1e-6) && GfIsClose(shown, displayedPreview, 1e-6),
            "ring release does not jump from a delta to absolute numeric values");
    stack->undo();
    drain();
    require(GfIsClose(local(), before, 1e-6), "ring drag undo restores hierarchy");
    stack->redo();
    drain();
    require(GfIsClose(local(), preview, 1e-6), "ring drag redo exactly reproduces preview");

    // An absolute world-Z snap must preserve the other XYZ components.
    parent.GetRotateXYZOp().Set(GfVec3f(0));
    parent.GetScaleOp().Set(GfVec3f(1));
    UsdGeomXformable(child.GetPrim()).MakeMatrixXform().Set(eulerMatrix(GfVec3d(-60, 56, 70)));
    drain();
    transform.selectionChanged(false);
    stack->clear();
    require(transform.beginDrag(QPointF(320 + radius * .8, 240 - radius * .6)), "begin compound XYZ snap drag");
    transform.setSnap(true);
    transform.updateDrag(QPointF(320 + radius * .6, 240 - radius * .8));
    const auto snapped = local();
    const auto snappedValues = shown;
    require(std::abs(shown[0] + 60) < 1e-6 && std::abs(shown[1] - 56) < 1e-6,
            "world Z ring preserves compound XYZ X and Y values");
    const double snap = stageviz::ui()->transformRotateSnap();
    require(std::abs(shown[2] / snap - std::round(shown[2] / snap)) < 1e-6,
            "rotation snapping uses the panel XYZ convention");
    transform.endDrag();
    drain();
    require(GfIsClose(shown, snappedValues, 1e-6) && GfIsClose(local(), snapped, 1e-6),
            "snapped XYZ values survive Applied registration");
    stack->undo();
    drain();
    require(GfIsClose(local(), eulerMatrix(GfVec3d(-60, 56, 70)), 1e-6), "snapped XYZ undo restores baseline");
    stack->redo();
    drain();
    require(GfIsClose(local(), snapped, 1e-6), "snapped XYZ redo reproduces preview");
}

void
viewportTransformSelectionRefreshApi()
{
    auto* current = stageviz::session();
    require(current->newStage(), "new selection refresh stage");
    const auto first = UsdGeomXform::Define(current->stage(), SdfPath("/World/First"));
    first.AddTranslateOp().Set(GfVec3d(1, 2, 3));
    const auto second = UsdGeomXform::Define(current->stage(), SdfPath("/World/Second"));
    second.AddTranslateOp().Set(GfVec3d(4, 5, 6));
    ViewportTestHost host;
    stageviz::ViewportSelection selection(host);
    host.selection = &selection;
    host.selected = { first.GetPath() };
    stageviz::ViewportTransform transform(host);
    GfVec3d shown(0);
    int refreshes = 0;
    QObject::connect(&host.viewport, &stageviz::ViewportWidget::transformInputValuesChanged,
                     [&shown, &refreshes](const GfVec3d& values) {
                         shown = values;
                         ++refreshes;
                     });
    transform.setMode(stageviz::ViewportTransform::Mode::Move, true);
    require(shown == GfVec3d(1, 2, 3), "enabling a tool resolves the current selection");
    host.selected = { first.GetPath(), second.GetPath() };
    refreshes = 0;
    transform.selectionChanged(false);
    require(refreshes == 1 && shown == GfVec3d(4, 5, 6), "selection refresh publishes the lead object's values once");
    host.selected = { second.GetPath(), first.GetPath() };
    refreshes = 0;
    transform.selectionChanged(false);
    require(refreshes == 1 && shown == GfVec3d(1, 2, 3), "reordering selection refreshes the new lead object once");
    host.selected.clear();
    refreshes = 0;
    transform.selectionChanged(true);
    require(refreshes == 1 && shown == GfVec3d(0), "clearing selection resets numeric values once");
    require(!transform.hasActiveHandle(), "clearing selection hides the handle");
    transform.setEnabled(false);
    host.selected = { second.GetPath() };
    transform.selectionChanged(false);
    transform.setMode(stageviz::ViewportTransform::Mode::Move, true);
    require(shown == GfVec3d(4, 5, 6) && transform.hasActiveHandle(),
            "enabling after a disabled-tool selection resolves fresh values and handle");
    second.GetTranslateOp().Set(GfVec3d(7, 8, 9));
    refreshes = 0;
    transform.invalidate();
    require(refreshes == 1 && shown == GfVec3d(7, 8, 9),
            "stage invalidation still refreshes numeric values without a selection change");
}

void
viewportGizmoClippingApi()
{
    const QRectF gate(10, 20, 640, 480);
    for (const auto projection : { GfCamera::Perspective, GfCamera::Orthographic }) {
        GfCamera document;
        document.SetProjection(projection);
        document.SetClippingRange(GfRange1f(5, 6));
        const auto original = document.GetClippingRange();
        for (double depth : { 0.05, 2.0, 12.0 }) {
            GfMatrix4d transform(1.0);
            transform.SetScale(depth * 0.02);
            transform.SetTranslateOnly(GfVec3d(0, 0, -depth));
            const auto gizmo = stageviz::gizmoprojection::camera(document, transform);
            require(document.GetClippingRange() == original, "gizmo projection leaves document clipping unchanged");
            require(gizmo.GetTransform() == document.GetTransform()
                        && gizmo.GetHorizontalAperture() == document.GetHorizontalAperture()
                        && gizmo.GetVerticalAperture() == document.GetVerticalAperture(),
                    "gizmo projection preserves the viewport view and field of view");
            for (int corner = 0; corner < 8; ++corner) {
                const GfVec3d local(corner & 1 ? 1.2 : -1.2, corner & 2 ? 1.2 : -1.2, corner & 4 ? 1.2 : -1.2);
                const auto world = transform.Transform(local);
                QPointF screen;
                require(stageviz::gizmoprojection::project(gizmo, gate, world, screen),
                        "all handle bounds remain projectable outside document clipping");
                const auto expected = document.GetFrustum().ComputeProjectionMatrix().Transform(world);
                require(std::abs(screen.x() - (gate.left() + (expected[0] * .5 + .5) * gate.width())) < 1e-6
                            && std::abs(screen.y() - (gate.top() + (.5 - expected[1] * .5) * gate.height())) < 1e-6,
                        "independent near/far planes do not move the projected handles");
            }
        }
    }
    GfCamera document;
    GfMatrix4d behind(1.0);
    behind.SetTranslateOnly(GfVec3d(0, 0, 2));
    QPointF screen;
    require(!stageviz::gizmoprojection::project(stageviz::gizmoprojection::camera(document, behind), gate,
                                                behind.ExtractTranslation(), screen),
            "perspective gizmos behind the eye remain unprojectable");
}

void
viewportLookThroughGizmoApi()
{
    auto* current = stageviz::session();
    require(current->newStage(), "new look-through gizmo stage");
    const auto camera = UsdGeomCamera::Define(current->stage(), SdfPath("/Camera"));
    const auto cube = UsdGeomCube::Define(current->stage(), SdfPath("/Cube"));
    ViewportTestHost host;
    stageviz::ViewportSelection selection(host);
    host.selection = &selection;
    stageviz::ViewportTransform transform(host);
    host.selected = { camera.GetPath() };
    transform.setMode(stageviz::ViewportTransform::Mode::Move, true);
    const auto visible = [&] {
        transform.updateGeometry();
        const UsdGeomImageable gizmo(host.auxiliary->GetPrimAtPath(stageviz::paths::auxiliary::transform));
        return gizmo && gizmo.ComputeVisibility() != UsdGeomTokens->invisible;
    };
    require(visible(), "selected camera has handles in the View camera");
    host.viewState()->setCameraPath(camera.GetPath());
    require(!visible(), "sole selected look-through camera hides the existing gizmo");
    require(transform.hasActiveHandle(), "camera numeric transform fields remain available");
    QImage overlay(640, 480, QImage::Format_ARGB32_Premultiplied);
    overlay.fill(Qt::transparent);
    const QImage empty = overlay;
    {
        QPainter painter(&overlay);
        transform.draw(painter);
    }
    require(overlay == empty, "look-through camera draws no transform overlay");

    host.selected.append(cube.GetPath());
    transform.selectionChanged(false);
    require(visible(), "mixed selection still has handles while looking through the camera");
    host.selected = { camera.GetPath() };
    transform.selectionChanged(false);
    require(!visible(), "returning to the camera-only selection hides the gizmo again");
    host.viewState()->setCameraPath({});
    require(visible(), "returning to the View camera restores handles without reselection");
}

void
viewportGizmoDefaultFrameApi()
{
    const stageviz::ViewportGizmo::Frame frame;
    require(frame.referenceFrame == stageviz::ViewportGizmo::ReferenceFrame::Object,
            "transform gizmo defaults to the object reference frame");
}

void
outlinerLayerMuteApi()
{
    QTemporaryDir dir;
    require(dir.isValid(), "temporary layer-mute directory");
    const QString layerPath = dir.filePath("front.usda");
    const auto front = UsdStage::CreateNew(layerPath.toStdString());
    for (int i = 0; i < 20; ++i)
        front->DefinePrim(SdfPath("/World/Delete" + std::to_string(i)), TfToken("Xform"));
    require(front->GetRootLayer()->Save(), "save front fixture");
    const QString rootPath = dir.filePath("root.usda");
    const auto root = UsdStage::CreateNew(rootPath.toStdString());
    root->DefinePrim(SdfPath("/World/Keep"), TfToken("Xform"));
    for (int i = 0; i < 500; ++i)
        root->DefinePrim(SdfPath("/World/Keep/Child" + std::to_string(i)), TfToken("Xform"));
    root->GetRootLayer()->SetSubLayerPaths({ layerPath.toStdString() });
    require(root->GetRootLayer()->Save(), "save root fixture");
    auto* session = stageviz::session();
    stageviz::OutlinerView view;
    require(session->loadFromFile(rootPath, stageviz::Session::None), "load layer-mute fixture");
    auto* tree = view.findChild<stageviz::OutlinerTree*>("outlinerTree");
    require(tree, "find mute-test Outliner");
    const auto drain = []() {
        for (int i = 0; i < 6; ++i) {
            QThreadPool::globalInstance()->waitForDone();
            QCoreApplication::sendPostedEvents(nullptr, 0);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        }
    };
    const auto find = [&](const QString& path) {
        QTreeWidgetItemIterator iterator(tree);
        while (*iterator) {
            if ((*iterator)->data(0, stageviz::PrimItem::Path).toString() == path)
                return *iterator;
            ++iterator;
        }
        return static_cast<QTreeWidgetItem*>(nullptr);
    };
    drain();
    auto* keep = find("/World/Keep");
    require(keep && find("/World/Delete0"), "initial front and surviving rows exist");
    keep->setExpanded(true);
    session->commandStack()->execute(new stageviz::Command(stageviz::setLayerMuted(layerPath, true)));
    drain();
    require(session->stage()->IsLayerMuted(layerPath.toStdString()) && !find("/World/Delete0"),
            "mute removes the front rows");
    require(find("/World/Keep") == keep && keep->isExpanded() && keep->childCount() == 500,
            "mute preserves surviving row identity, expansion and children");
    // Exercise the ordinary mixed delete path rather than the large,
    // delete-only fast path, including already absent Qt rows.
    stageviz::NoticeBatch mixed;
    for (int i = 0; i < 20; ++i) {
        stageviz::NoticeEntry entry;
        entry.path = SdfPath("/World/Delete" + std::to_string(i));
        entry.primResyncType = UsdNotice::ObjectsChanged::PrimResyncType::Delete;
        mixed.entries.append(entry);
    }
    stageviz::NoticeEntry info;
    info.path = SdfPath("/World/Keep.visibility");
    info.changedInfoOnly = true;
    mixed.entries.append(info);
    tree->updatePrims(mixed);
    require(find("/World/Keep") == keep && keep->childCount() == 500, "mixed deletes preserve surviving hierarchy");
    session->commandStack()->undo();
    drain();
    require(!session->stage()->IsLayerMuted(layerPath.toStdString()) && find("/World/Delete19"),
            "undo restores composed prims and Qt rows");
    session->commandStack()->redo();
    drain();
    require(session->stage()->IsLayerMuted(layerPath.toStdString()) && !find("/World/Delete19"),
            "redo removes composed prims and Qt rows");
}

void
richTooltipsApi()
{
    const QString rich = stageviz::qt::toolTip("Name <unsafe>",
                                               { { "Path", "/World/Thing" }, { "Value", "<b>plain text</b>" } });
    require(rich.startsWith("<qt>") && rich.contains("&lt;unsafe&gt;")
                && rich.contains("&lt;b&gt;plain text&lt;/b&gt;"),
            "tooltip headings and values are escaped, not interpreted as markup");
    const QString longPath = "/World/" + QString(150, 'A') + "/Shape";
    QTextDocument document;
    document.setHtml(stageviz::qt::toolTip("Long path", { { "Path", longPath } }));
    QString plain = document.toPlainText();
    plain.remove(QChar(0x200b));
    require(plain.contains(longPath), "wrapping retains the complete long path");

    stageviz::MaterialBrowser browser;
    stageviz::MaterialEntry entry;
    entry.materialPath = SdfPath("/Materials/Paint");
    entry.name = "Paint <blue>";
    entry.shaderId = "UsdPreviewSurface";
    browser.setEntries({ entry });
    auto* icons = browser.findChild<QListWidget*>("icons");
    auto* list = browser.findChild<QListWidget*>("list");
    auto* details = browser.findChild<QTreeWidget*>("details");
    require(icons && list && details, "material tooltip presentations available");
    const auto tooltip = icons->item(0)->toolTip();
    require(tooltip.startsWith("<qt>") && tooltip.contains("Paint &lt;blue&gt;") && tooltip.contains("Shader type")
                && tooltip.contains("USD Preview Surface") && tooltip.contains("/Materials/Paint"),
            "material tooltip includes formatted title, shader type and full USD path");
    require(tooltip == list->item(0)->toolTip() && tooltip == details->topLevelItem(0)->toolTip(0),
            "all material browser views share the same tooltip");
    entry.name = "Updated";
    browser.updateEntry(0, entry);
    require(icons->item(0)->toolTip().contains("Updated"), "material tooltip title follows entry updates");

    auto* current = stageviz::session();
    require(current->newStage(), "new override tooltip fixture");
    const auto stage = current->stage();
    const auto root = stage->GetRootLayer();
    UsdGeomXform::Define(stage, SdfPath("/World/Group"));
    UsdGeomCube::Define(stage, SdfPath("/World/Group/Shape"));
    const auto material = UsdShadeMaterial::Define(stage, SdfPath("/Materials/Paint"));
    const auto source = SdfLayer::CreateAnonymous("tooltip_base.usda");
    source->TransferContent(root);
    root->Clear();
    root->SetSubLayerPaths({ source->GetIdentifier() });
    const auto group = stage->GetPrimAtPath(SdfPath("/World/Group"));
    UsdShadeMaterialBindingAPI::Apply(group).Bind(UsdShadeMaterial(stage->GetPrimAtPath(SdfPath("/Materials/Paint"))),
                                                  UsdShadeTokens->strongerThanDescendants);
    group.CreateAttribute(TfToken("note"), SdfValueTypeNames->String, true).Set(std::string("<b>literal</b>"));
    group.CreateAttribute(TfToken("large"), SdfValueTypeNames->FloatArray, true).Set(VtFloatArray(1000, 1.0f));
    stage->GetPrimAtPath(SdfPath("/World/Group/Shape"))
        .GetAttribute(UsdGeomTokens->visibility)
        .Set(UsdGeomTokens->invisible);
    stageviz::OutlinerView view;
    view.show();
    auto* tree = view.findChild<stageviz::OutlinerTree*>("outlinerTree");
    require(tree, "override tooltip tree available");
    tree->updateStage(stage);
    auto* shape = tree->findItems("Shape", Qt::MatchExactly | Qt::MatchRecursive).value(0);
    require(shape, "tooltip shape row available");
    const auto name = shape->toolTip(stageviz::PrimItem::Name);
    require(name.startsWith("<qt>") && name.contains("<b>Shape</b>") && name.contains("Type") && name.contains("Cube")
                && name.contains("/World/Group/Shape"),
            "prim tooltip has clear name, type and path fields");
    const auto direct = tree->overrideToolTip(SdfPath("/World/Group"));
    require(direct.contains("This prim") && direct.contains("material:binding") && direct.contains("/Materials/Paint")
                && direct.contains("Stronger than descendants") && direct.contains("&lt;b&gt;literal&lt;/b&gt;")
                && direct.contains("Array (1000 values)") && direct.contains("Descendants (1)")
                && direct.contains("visibility") && direct.contains("invisible"),
            "override tooltip describes local properties and descendant opinions");
    const auto ancestor = tree->overrideToolTip(SdfPath::AbsoluteRootPath());
    require(ancestor.contains("Descendants (2)") && ancestor.contains("Layer") && ancestor.contains("Untitled (Root)"),
            "ancestor indicator describes affected descendant prims in the active layer");
    require(shape->toolTip(stageviz::PrimItem::Override).contains("visibility"),
            "override column uses formatted detail tooltip");
    current->commandStack()->execute(
        new stageviz::Command(stageviz::clearRelationships({ SdfPath("/World/Group.material:binding") })));
    for (int i = 0; i < 6; ++i) {
        QThreadPool::globalInstance()->waitForDone();
        QCoreApplication::sendPostedEvents(nullptr, 0);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
    }
    require(!tree->overrideToolTip(SdfPath("/World/Group")).contains("material:binding"),
            "tooltip refreshes after a binding opinion is cleared");
    require(current->setEditLayer(source), "switch tooltip edit layer");
    QCoreApplication::processEvents();
    require(tree->overrideToolTip(SdfPath("/World/Group")).isEmpty(), "override details track the current edit layer");
    require(current->setEditLayer(root), "restore tooltip edit layer");
    const auto ownership = stageviz::qt::toolTip("Ownership", stageviz::qt::primLayerToolTipFields(group));
    require(ownership.contains("tooltip_base.usda") && ownership.contains("Strongest opinion")
                && ownership.contains("Untitled (Root)"),
            "tooltip distinguishes defining and override layers");
    QTreeWidget layerTree;
    stageviz::LayerItem layerItem(&layerTree);
    stageviz::LayerItem::State state;
    state.identifier = "/tmp/look_layer.usda";
    state.name = "*look_layer.usda";
    state.editTarget = true;
    state.dirty = true;
    state.canReorder = true;
    state.primSpecCount = 3;
    layerItem.setState(state);
    const auto layerTip = layerItem.toolTip(stageviz::LayerItem::Name);
    require(layerTip.startsWith("<qt>") && layerTip.contains("<b>look_layer.usda</b>")
                && layerTip.contains("Current edit layer") && layerTip.contains("Unsaved changes")
                && layerTip.contains("/tmp/look_layer.usda"),
            "layer names use the shared structured tooltip");
    require(layerItem.toolTip(stageviz::LayerItem::Permission).contains("Permission")
                && layerItem.toolTip(stageviz::LayerItem::Opinions).contains("3 authored prim spec")
                && layerItem.toolTip(stageviz::LayerItem::Visibility).contains("Visibility"),
            "layer status icons include context and action information");
}

void
outlinerPurposeFilterApi()
{
    auto* current = stageviz::session();
    require(current->newStage(), "new Outliner purpose fixture");
    const auto stage = current->stage();
    UsdGeomXform::Define(stage, SdfPath("/World"));
    const auto render = UsdGeomXform::Define(stage, SdfPath("/World/Render"));
    render.CreatePurposeAttr().Set(UsdGeomTokens->render);
    UsdGeomCube::Define(stage, SdfPath("/World/Render/RenderCube"));
    const auto explicitDefault = UsdGeomCube::Define(stage, SdfPath("/World/Render/DefaultCube"));
    explicitDefault.CreatePurposeAttr().Set(UsdGeomTokens->default_);
    stage->DefinePrim(SdfPath("/World/Render/Bridge"));
    UsdGeomCube::Define(stage, SdfPath("/World/Render/Bridge/Child"));
    const auto guide = UsdGeomXform::Define(stage, SdfPath("/World/Guide"));
    guide.CreatePurposeAttr().Set(UsdGeomTokens->guide);
    UsdGeomCube::Define(stage, SdfPath("/World/Guide/Cube"));
    UsdGeomCube::Define(stage, SdfPath("/World/DefaultCube"));
    const auto source = UsdGeomXform::Define(stage, SdfPath("/Library/Source"));
    UsdGeomCube::Define(stage, SdfPath("/Library/Source/Cube"));
    const auto instance = UsdGeomXform::Define(stage, SdfPath("/World/Instance"));
    instance.GetPrim().GetReferences().AddInternalReference(source.GetPath());
    instance.GetPrim().SetInstanceable(true);
    instance.CreatePurposeAttr().Set(UsdGeomTokens->proxy);
    UsdShadeMaterial::Define(stage, SdfPath("/Looks/Material"));
    std::string original;
    stage->GetRootLayer()->ExportToString(&original);
    stageviz::OutlinerView view;
    view.resize(500, 600);
    view.show();
    const auto drain = []() {
        for (int i = 0; i < 6; ++i) {
            QThreadPool::globalInstance()->waitForDone();
            QCoreApplication::sendPostedEvents(nullptr, 0);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
        }
    };
    drain();
    auto* tree = view.findChild<stageviz::OutlinerTree*>("outlinerTree");
    auto* display = view.findChild<QToolButton*>("display");
    require(tree && display, "purpose controls available");
    tree->updateStage(stage);
    tree->setDisplayFilters({}, {}, true);
    require(display->isChecked(), "showing Untyped differs from the default display state");
    tree->setDisplayFilters({}, {}, false);
    require(!display->isChecked(), "default display state leaves Untyped hidden without a highlight");
    tree->setDisplayPurposes({ "default" });
    require(display->isChecked(), "purpose restrictions update the Outliner indicator immediately");
    tree->setDisplayPurposes({ "default", "render", "proxy", "guide" });
    require(!display->isChecked(), "restoring all purposes clears the Outliner indicator");
    bool contextFound = false;
    QTimer::singleShot(0, &view, [&]() {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        require(menu && display->isChecked(), "context-opened Outliner Display menu stays highlighted");
        contextFound = true;
        menu->close();
    });
    const QPoint point = display->rect().center();
    QContextMenuEvent context(QContextMenuEvent::Mouse, point, display->mapToGlobal(point));
    QApplication::sendEvent(display, &context);
    require(contextFound && !display->isChecked(), "closing the default Outliner menu clears its highlight");
    tree->setDisplayFilters({}, {}, true);
    require(display->isChecked(), "including Untyped highlights customized display settings");
    tree->setDisplayFilters({}, {}, false);
    require(!display->isChecked(), "restoring default Untyped exclusion clears the highlight");

    tree->setDisplayFilters({}, {}, true);

    const auto row = [&](const char* path) -> QTreeWidgetItem* {
        QTreeWidgetItemIterator it(tree);
        while (*it) {
            if ((*it)->data(0, stageviz::PrimItem::Path).toString() == QString::fromUtf8(path))
                return *it;
            ++it;
        }
        return nullptr;
    };
    const auto visible = [&](const char* path) {
        auto* item = row(path);
        require(item, (std::string("expected purpose row exists: ") + path).c_str());
        for (; item; item = item->parent())
            if (item->isHidden())
                return false;
        return true;
    };
    const QStringList all { "default", "render", "proxy", "guide" };
    require(tree->displayPurposes() == all, "all purposes are initially included");
    tree->setDisplayPurposes({ "render" });
    require(visible("/World"), "render filter retains World ancestor");
    require(visible("/World/Render/RenderCube"), "render filter includes inherited cube");
    require(visible("/World/Render/Bridge/Child"), "render inheritance crosses non-imageable prims");
    require(visible("/World/Render/Bridge"), "render filter retains untyped ancestor");
    require(!visible("/World/Render/DefaultCube") && !visible("/World/Guide/Cube") && !visible("/World/Instance/Cube"),
            "explicit default purpose overrides ancestor render purpose");
    tree->setDisplayPurposes({ "proxy" });
    require(visible("/World/Instance/Cube") && !visible("/World/Render/RenderCube"),
            "instance proxy children inherit purpose from their scene instance root");
    tree->setDisplayPurposes({});
    require(!visible("/World/DefaultCube") && !visible("/World/Instance/Cube") && visible("/Looks/Material"),
            "empty purpose selection hides all geometry without hiding non-imageable materials");
    tree->setDisplayPurposes({ "render" });
    tree->setDisplayFilters({}, {}, false, false, true);
    require(!visible("/World/Render/RenderCube"), "purpose and explicit empty type filters intersect");
    tree->setDisplayFilters({}, {});
    require(tree->displayPurposes() == QStringList { "render" } && visible("/World/Render/RenderCube"),
            "changing other display filters preserves purpose selection");
    tree->setFilter("RenderCube");
    require(visible("/World/Render/RenderCube") && !visible("/World/Render/Bridge/Child"),
            "text and purpose filters intersect");
    tree->setFilter({});
    auto* retained = row("/World/Render/RenderCube");
    current->commandStack()->execute(new stageviz::Command(
        stageviz::setAttributeValue(SdfPath("/World/Render.purpose"), VtValue(UsdGeomTokens->guide))));
    drain();
    require(!visible("/World/Render/RenderCube") && row("/World/Render/RenderCube") == retained,
            "purpose info-only changes update inherited descendants without rebuilding rows");
    current->commandStack()->undo();
    drain();
    require(visible("/World/Render/RenderCube"), "purpose undo restores inherited filtering");
    std::string restored;
    stage->GetRootLayer()->ExportToString(&restored);
    require(original == restored, "display filters do not author USD opinions");
    tree->setDisplayPurposes(all);
    bool inspected = false;
    QTimer::singleShot(0, &view, [&]() {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        require(menu, "purpose display menu opens");
        const auto actions = menu->actions();
        require(actions.size() >= 6 && actions[actions.size() - 6]->isSeparator()
                    && actions[actions.size() - 5]->text() == "Purpose" && !actions[actions.size() - 5]->isEnabled(),
                "Purpose is the final separated category");
        for (int i = 0; i < 4; ++i) {
            auto* action = actions[actions.size() - 4 + i];
            require(action->isCheckable() && action->isChecked() && action->data().toString() == "purpose:" + all[i],
                    "purpose choices use distinct stable keys and start checked");
            action->trigger();
        }
        require(tree->displayPurposes().isEmpty() && !visible("/World/DefaultCube"),
                "unchecking the final purpose retains explicit none");
        inspected = true;
        menu->close();
    });
    display->click();
    require(inspected, "purpose display menu inspected");
    tree->updateStage(stage);
    require(tree->displayPurposes().isEmpty() && !visible("/World/DefaultCube"), "none survives tree refresh");
}

void
outlinerDisplayMenuApi()
{
    auto* current = stageviz::session();
    stageviz::OutlinerView view;
    view.show();
    require(current->newStage(), "new Outliner display-filter fixture");
    const UsdStageRefPtr stage = current->stage();
    stage->DefinePrim(SdfPath("/World"), TfToken("Xform"));
    stage->DefinePrim(SdfPath("/World/Shape"), TfToken("Cube"));
    stage->DefinePrim(SdfPath("/World/Group"), TfToken("Scope"));
    stage->DefinePrim(SdfPath("/World/Untyped"));
    for (int i = 0; i < 4; ++i) {
        QThreadPool::globalInstance()->waitForDone();
        QCoreApplication::sendPostedEvents(nullptr, 0);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
    }

    auto* display = view.findChild<QToolButton*>("display");
    auto* tree = view.findChild<stageviz::OutlinerTree*>("outlinerTree");
    require(display && tree, "Outliner exposes Display button and tree");
    const auto find = [&](const QString& path) {
        QTreeWidgetItemIterator iterator(tree);
        while (*iterator) {
            if ((*iterator)->data(0, stageviz::PrimItem::Path).toString() == path)
                return *iterator;
            ++iterator;
        }
        return static_cast<QTreeWidgetItem*>(nullptr);
    };
    auto* untypedPrim = find("/World/Untyped");
    require(untypedPrim && untypedPrim->isHidden() && !tree->showUntyped(),
            "Untyped starts disabled and defined untyped prims are hidden by default");

    bool sectionsValid = false;
    bool cubeFilterApplied = false;
    bool untypedOptionFound = false;
    bool untypedFilterApplied = false;
    QTimer::singleShot(0, &view, [&]() {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (!menu)
            return;

        const QList<QAction*> actions = menu->actions();
        const int divider = [&]() {
            for (int index = 0; index < actions.size(); ++index) {
                if (actions[index]->isSeparator())
                    return index;
            }
            return -1;
        }();
        auto* sources = menu->findChild<QMenu*>("displaySourcesMenu");
        auto* layers = menu->findChild<QMenu*>("displayLayersMenu");
        sectionsValid = actions.size() > 7 && actions.first()->text() == "Sources" && sources && layers
                        && layers->actions().size() == 1 && layers->actions().front()->text() == "Untitled  (Root)"
                        && !menu->findChild<QMenu*>("displayReferencedAssetsMenu")
                        && !menu->findChild<QMenu*>("displayPackagesMenu") && divider == 1
                        && actions[divider + 1]->text() == "Prim types";

        for (QAction* action : actions) {
            if (action->text() == "Cube" && action->isCheckable()) {
                action->trigger();
                cubeFilterApplied = !tree->displayTypes().isEmpty() && !tree->displayTypes().contains("Cube")
                                    && tree->displayTypes().contains("Scope");
            }
            else if (action->text() == "Untyped" && action->isCheckable()) {
                untypedOptionFound = !action->isChecked();
                action->trigger();
                untypedFilterApplied = tree->showUntyped() && !find("/World/Untyped")->isHidden();
                action->trigger();
                untypedFilterApplied = untypedFilterApplied && !tree->showUntyped()
                                       && find("/World/Untyped")->isHidden();
            }
        }
        sectionsValid = sectionsValid && untypedOptionFound;
        menu->close();
    });
    display->click();

    require(sectionsValid, "Display menu separates layer and prim-type options");
    require(cubeFilterApplied, "prim-type menu option filters Outliner rows");
    require(untypedOptionFound && untypedFilterApplied, "Untyped starts unchecked and can show and hide untyped prims");

    const QSet<QString> typeIds { QStringLiteral("Cube"), QStringLiteral("Scope"), QStringLiteral("Xform") };
    const QString rootLayer = QString::fromStdString(stage->GetRootLayer()->GetIdentifier());
    const auto openMenu = [&](const std::function<void(const QList<QAction*>&)>& inspect) {
        bool found = false;
        QTimer::singleShot(0, &view, [&]() {
            auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
            if (!menu)
                return;
            found = true;
            QList<QAction*> actions;
            const auto collect = [&](auto&& self, QMenu* parent) -> void {
                for (auto* action : parent->actions()) {
                    actions.append(action);
                    if (action->menu())
                        self(self, action->menu());
                }
            };
            collect(collect, menu);
            inspect(actions);
            menu->close();
        });
        display->click();
        require(found, "open Outliner Display menu for all/none checks");
    };
    const auto setGroup = [&](const QSet<QString>& keys, bool checked) {
        openMenu([&](const QList<QAction*>& actions) {
            for (QAction* action : actions)
                if (action->isCheckable() && keys.contains(action->data().toString()) && action->isChecked() != checked)
                    action->trigger();
        });
    };
    const auto checkGroup = [&](const QSet<QString>& keys, bool checked) {
        openMenu([&](const QList<QAction*>& actions) {
            int count = 0;
            for (QAction* action : actions) {
                if (action->isCheckable() && keys.contains(action->data().toString())) {
                    ++count;
                    require(action->isChecked() == checked, "Outliner menu preserves explicit all/none selections");
                }
            }
            require(count == keys.size(), "Outliner keeps all available filter choices");
        });
    };
    const auto setUntyped = [&](bool checked) {
        openMenu([&](const QList<QAction*>& actions) {
            for (QAction* action : actions)
                if (action->text() == "Untyped" && action->isCheckable() && action->isChecked() != checked)
                    action->trigger();
        });
    };
    const auto checkEmpty = [&]() {
        QTreeWidgetItemIterator it(tree);
        while (*it) {
            require((*it)->isHidden(), "Outliner has no visible rows when its filter selection is empty");
            ++it;
        }
    };

    setUntyped(true);
    setGroup(typeIds, false);
    checkGroup(typeIds, false);
    require(tree->displayTypesFiltered() && tree->displayTypes().isEmpty(),
            "unchecking the last type retains an explicit empty type filter");
    require(find("/World/Shape")->isHidden() && find("/World/Group")->isHidden() && !find("/World/Untyped")->isHidden(),
            "untyped prims remain an independent display option");
    setUntyped(false);
    checkEmpty();
    tree->updateStage(stage);
    checkEmpty();
    checkGroup(typeIds, false);
    setUntyped(true);
    require(tree->displayTypesFiltered() && tree->displayTypes().isEmpty() && find("/World/Shape")->isHidden(),
            "changing Untyped does not reset an empty named-type selection");
    setUntyped(false);
    checkEmpty();
    setGroup({ QStringLiteral("Cube") }, true);
    require(!find("/World/Shape")->isHidden() && find("/World/Group")->isHidden(),
            "one type can be re-enabled from an empty Outliner filter");
    setGroup(typeIds, true);
    require(!tree->displayTypesFiltered(), "selecting every type restores the unfiltered state");

    setGroup({ rootLayer }, false);
    checkEmpty();
    checkGroup({ rootLayer }, false);
    require(tree->displayLayersFiltered() && tree->displayLayers().isEmpty(),
            "unchecking the only layer retains an explicit empty layer filter");
    setUntyped(true);
    checkEmpty();
    require(tree->displayLayersFiltered(), "changing Untyped preserves the layer filter");
    setGroup({ rootLayer }, true);
    require(!tree->displayLayersFiltered() && !find("/World/Shape")->isHidden() && !find("/World/Untyped")->isHidden(),
            "a layer can be re-enabled after all layers were unchecked");
}

}  // namespace

int
main(int argc, char** argv)
{
    std::unique_ptr<QTemporaryDir> selectionTrace;
    if (argc == 2
        && (std::string(argv[1]) == "render_coincident_selection_api" || std::string(argv[1]) == "material_handoff_api"
            || std::string(argv[1]) == "render_display_mode_warmup_api"
            || std::string(argv[1]) == "material_swatch_color_view_api"
            || std::string(argv[1]) == "material_preview_worker_api"
            || std::string(argv[1]) == "render_resource_sharing_api")) {
        selectionTrace = std::make_unique<QTemporaryDir>();
        require(selectionTrace->isValid(), "create selection warmup trace directory");
        qputenv("STAGEVIZ_PERF_LOG", (selectionTrace->path() + "/selection.jsonl").toUtf8());
    }
    QTemporaryDir testSettings;
    require(testSettings.isValid(), "create isolated native GUI settings");
    if (qEnvironmentVariableIsEmpty("STAGEVIZ_TEST_SETTINGS_DIR"))
        qputenv("STAGEVIZ_TEST_SETTINGS_DIR", testSettings.path().toUtf8());
    stageviz::Application app(argc, argv);
    // Release builds capture stderr in the application's console. Native test
    // assertions and timeout diagnostics must remain visible to CTest instead.
    app.console()->stop();
    const std::map<std::string, std::function<void()>> cases {
        { "outliner_layer_mute_api", outlinerLayerMuteApi },
        { "outliner_display_menu_api", outlinerDisplayMenuApi },
        { "outliner_purpose_filter_api", outlinerPurposeFilterApi },
        { "rich_tooltips_api", richTooltipsApi },
        { "viewport_components_api", viewportComponentsApi },
        { "viewport_capture_paths_api", viewportCapturePathsApi },
        { "material_render_status_api", materialRenderStatusApi },
        { "save_material_handoff_api", saveMaterialHandoffApi },
        { "viewer_tools_panel_api", viewerToolsPanelApi },
        { "viewport_lights_api", viewportLightsApi },
        { "viewport_scene_camera_api", viewportSceneCameraApi },
        { "viewport_evaluation_time_api", viewportEvaluationTimeApi },
        { "viewport_animated_clipping_api", viewportAnimatedClippingApi },
        { "viewport_transform_pivot_api", viewportTransformPivotApi },
        { "viewport_transform_lead_frame_api", viewportTransformLeadFrameApi },
        { "viewport_gizmo_affine_frame_api", viewportGizmoAffineFrameApi },
        { "viewport_transform_isolated_parent_api", viewportTransformIsolatedParentApi },
        { "property_matrix_summary_api", propertyMatrixSummaryApi },
        { "property_refresh_layout_api", propertyRefreshLayoutApi },
        { "viewer_multi_file_drop_api", viewerMultiFileDropApi },
        { "viewer_directory_drop_api", viewerDirectoryDropApi },
        { "composition_batch_python_api", compositionBatchPythonApi },
        { "import_options_persistence_api", importOptionsPersistenceApi },
        { "viewport_transform_clipping_api", viewportTransformClippingApi },
        { "viewport_transform_hierarchy_sync_api", viewportTransformHierarchySyncApi },
        { "viewport_transform_individual_rotation_api", viewportTransformIndividualRotationApi },
        { "viewport_transform_individual_scale_api", viewportTransformIndividualScaleApi },
        { "viewport_transform_planes_api", viewportTransformPlanesApi },
        { "viewport_gizmo_default_frame_api", viewportGizmoDefaultFrameApi },
        { "viewport_look_through_gizmo_api", viewportLookThroughGizmoApi },
        { "viewport_gizmo_clipping_api", viewportGizmoClippingApi },
        { "viewport_transform_selection_refresh_api", viewportTransformSelectionRefreshApi },
        { "transform_operation_applied_api", transformOperationAppliedApi },
        { "pivot_operation_applied_api", pivotOperationAppliedApi },
        { "settings_api", settingsApi },
        { "treewidget_selection_api", treeWidgetSelectionApi },
        { "indextree_selection_api", indexTreeSelectionApi },
        { "indextree_selection_modes_api", indexTreeSelectionModesApi },
        { "ui_api", uiApi },
        { "numeric_editor_api", numericEditorApi },
        { "property_numeric_entry_api", propertyNumericEntryApi },
        { "outliner_light_icon_api", outlinerLightIconApi },
        { "color_channel_menu_api", colorChannelMenuApi },
        { "property_preview_cancellation_api", propertyPreviewCancellationApi },
        { "renderengine_api", renderEngineApi },
        { "render_resource_sharing_api", renderResourceSharingApi },
        { "shader_function_cache_api", shaderFunctionCacheApi },
        { "material_handoff_api", materialHandoffApi },
        { "render_primitive_selection_api", renderPrimitiveSelectionApi },
        { "render_coincident_selection_api", renderCoincidentSelectionApi },
        { "render_display_mode_warmup_api", renderDisplayModeWarmupApi },
        { "render_color_management_api", []() { renderColorManagementApi(false); } },
        { "render_cpu_display_image_api", renderCpuDisplayImageApi },
        { "render_color_management_gl_api", []() { renderColorManagementApi(true); } },
        { "renderengine_hdri_api", renderEngineHdriApi },
        { "material_browser_api", materialBrowserApi },
        { "material_browser_display_menu_api", materialBrowserDisplayMenuApi },
        { "material_unknown_surface_context_api", materialUnknownSurfaceContextApi },
        { "material_select_multi_selection_api", materialSelectMultiSelectionApi },
        { "material_follow_selection_api", materialFollowSelectionApi },
        { "material_graph_disconnected_network_layout_api", materialGraphDisconnectedNetworkLayoutApi },
        { "material_graph_shared_branch_layout_api", materialGraphSharedBranchLayoutApi },
        { "material_dialog_refresh_after_layer_removal_api", materialDialogRefreshAfterLayerRemovalApi },
        { "property_reveal_file_api", propertyRevealFileApi },
        { "material_reveal_file_api", materialRevealFileApi },
        { "material_numeric_editor_api", materialNumericEditorApi },
        { "property_asset_editor_api", propertyAssetEditorApi },
        { "property_material_light_dropdown_api", propertyMaterialLightDropdownApi },
        { "material_swatch_alpha_api", materialSwatchAlphaApi },
        { "material_preview_worker_api", materialPreviewWorkerApi },
        { "material_raw_color_space_api", materialRawColorSpaceApi },
        { "material_swatch_color_view_api", materialSwatchColorViewApi },
        { "geometry_subset_gui_api", geometrySubsetGuiApi },
        { "outliner_clear_opinions_menu_api", outlinerClearOpinionsMenuApi },
        { "outliner_layer_colors_api", outlinerLayerColorsApi },
        { "outliner_edit_layer_font_api", outlinerEditLayerFontApi },
        { "outliner_defined_prims_api", outlinerDefinedPrimsApi },
        { "outliner_empty_group_checkbox_api", outlinerEmptyGroupCheckboxApi },
        { "outliner_instance_payload_resync_api", outlinerInstancePayloadResyncApi },
        { "outliner_payload_group_checkbox_api", []() { outlinerPayloadCheckboxApi(false); } },
        { "outliner_payload_queued_checkbox_api", []() { outlinerPayloadCheckboxApi(true); } },
        { "changes_dialog_api", changesDialogApi },
        { "mcp_server_api", mcpServerApi },
        { "preserve_state_menu_api", preserveStateMenuApi },
        { "layer_tree_root_row_api", layerTreeRootRowApi },
        { "layer_create_replace_dialog_api", layerCreateReplaceDialogApi },
        { "layer_tree_multi_selection_api", layerTreeMultiSelectionApi },
    };

    if (argc != 2 || !cases.count(argv[1])) {
        std::cerr << "Pass one registered GUI regression case name\n";
        return 2;
    }

    try {
        cases.at(argv[1])();
    } catch (const std::exception& error) {
        const QString log = qEnvironmentVariable("STAGEVIZ_TEST_FAILURE_LOG");
        if (!log.isEmpty())
            std::ofstream(log.toStdString(), std::ios::app) << argv[1] << ": " << error.what() << '\n';
        std::cerr << argv[1] << ": " << error.what() << '\n';
        return 1;
    } catch (...) {
        std::cerr << argv[1] << ": unknown exception\n";
        return 1;
    }

    return 0;
}
