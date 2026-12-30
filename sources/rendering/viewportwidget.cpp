// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell
// https://github.com/mikaelsundell/stageviz

#include "viewportwidget.h"
#include "application.h"
#include "bboxutils.h"
#include "cameranavigation.h"
#include "commandcamera.h"
#include "commandmaterial.h"
#include "contextmenu.h"
#include "mime.h"
#include "notice.h"
#include "os.h"
#include "paths.h"
#include "perfscope.h"
#include "primutils.h"
#include "qtutils.h"
#include "renderengine.h"
#include "session.h"
#include "signalguard.h"
#include "tracelocks.h"
#include "ui.h"
#include "usdutils.h"
#include "viewcamera.h"
#include "viewcontext.h"
#include "viewportauxiliary.h"
#include "viewportguides.h"
#include "viewporthost.h"
#include "viewportselection.h"
#include "viewporttransform.h"
#include "viewstate.h"
#include <QApplication>
#include <QColorSpace>
#include <QContextMenuEvent>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QFontDatabase>
#include <QHelpEvent>
#include <QInputDevice>
#include <QKeyEvent>
#include <QLocale>
#include <QMimeData>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QOpenGLContext>
#include <QPaintEvent>
#include <QPainter>
#include <QPointer>
#include <QPolygonF>
#include <QResizeEvent>
#include <QScopeGuard>
#include <QScreen>
#include <QSet>
#include <QThread>
#include <QTimer>
#include <QToolTip>
#include <QWindow>
#include <algorithm>
#include <cmath>
#include <deque>
#include <optional>
#include <pxr/base/gf/frustum.h>
#include <pxr/base/gf/rotation.h>
#include <pxr/base/tf/error.h>
#include <pxr/imaging/cameraUtil/conformWindow.h>
#include <pxr/usd/usd/primRange.h>
#include <pxr/usd/usdGeom/camera.h>
#include <pxr/usd/usdGeom/imageable.h>
#include <pxr/usd/usdGeom/mesh.h>
#include <pxr/usd/usdGeom/metrics.h>
#include <pxr/usd/usdGeom/primvarsAPI.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdRender/settings.h>
#include <pxr/usd/usdRender/tokens.h>
#include <pxr/usd/usdShade/material.h>

PXR_NAMESPACE_USING_DIRECTIVE

namespace stageviz {


struct ViewportSceneCounts {
    size_t prims = 0;
    size_t meshes = 0;
    size_t materials = 0;
    size_t xforms = 0;
    size_t payloads = 0;
    size_t instances = 0;
    size_t vertices = 0;
    size_t normals = 0;
    size_t faces = 0;
};

class ViewportWidgetPrivate : public QObject, public SignalGuard, public ViewportHost {
public:
    void init();
    void initGL();
    void initContext();
    SelectionList* selectionList();
    ViewCamera* viewCamera() override;
    GfCamera viewportCamera() override;
    GfCamera currentCamera();
    ViewState* viewState() override;
    void refreshSceneCamera();
    QString cameraNameLabel(bool fullPath = false);
    QStringList cameraSettingsLabels();
    void setCameraView(ViewCamera::CameraView preset);
    void resetCamera();
    void frameCamera(const GfBBox3d& bounds);
    void navigateCamera(ViewCamera::CameraMode mode, double x, double y = 0.0);
    double cameraNavigationDistance(const GfCamera& camera) const;
    void submitCameraEdit(const GfCamera& camera);
    void finishCameraNavigation();
    void close();
    void paintGL(bool viewportPaint = false);
    void warmDisplayModes();
    void paintOverlay(QPainter& painter);
    void updateOverlay() override;
    void focusEvent(QMouseEvent* event);
    void contextMenuEvent(QContextMenuEvent* event);
    void dragEnterEvent(QDragEnterEvent* event);
    void dragMoveEvent(QDragMoveEvent* event);
    void dropEvent(QDropEvent* event);
    void mouseDoubleClickEvent(QMouseEvent* event);
    void mousePressEvent(QMouseEvent* event);
    void mouseMoveEvent(QMouseEvent* event);
    void mouseReleaseEvent(QMouseEvent* event);
    void requestColorSample(const QPointF& position);
    void wheelEvent(QWheelEvent* event);
    bool eventFilter(QObject* object, QEvent* event) override;
    void updateStage(UsdStageRefPtr stage);
    void updateAuxiliary(UsdStageRefPtr auxiliary);
    void updateStageUp(const TfToken& upAxis);
    void updateBoundingBox(const GfBBox3d& bbox);
    GfBBox3d sceneBounds() const;
    void updateMask(const QList<SdfPath>& paths);
    void updatePrims(const NoticeBatch& batch);
    QList<SdfPath> capturePaths(bool accumulate);
    void clearVisibleCapture();

public Q_SLOTS:
    void updateCamera(const GfCamera& camera);
    void updateSelection(const QList<SdfPath>& paths);

public:
    void updateRenderEngineSettings();
    ColorManagementSettings colorManagementSettings();
    void updateDisplayBackground();
    void navigationIdle();

    bool projectWorldToScreen(const GfVec3d& world, QPointF& screen) override;
    bool projectGuideToScreen(const GfVec3d& world, QPointF& screen) override;
    bool projectToScreen(const GfVec3d& world, QPointF& screen, bool clipToCamera);
    QPoint deviceRatio(QPoint value) const;
    double deviceRatio(double value) const;
    double widgetAspectRatio() const;
    GfVec2i widgetSize() const override;
    QRectF cameraGateRect() override;
    QRectF framingRect();
    GfVec4d widgetViewport() override;
    void drawLetterbox(QPainter& painter);
    void drawBorder(QPainter& painter);
    void updateRenderSettingsWarning();
    void updateSceneStats();
    void updatePerformanceStats();
    void watchDisplay();
    void watchScreen(QScreen* screen);
    void refreshDisplay();
    void recordFramePresentation();
    void resetFrameRate();

public:
    static constexpr int frameRateWindowMs = 1000;

    class OverlayWidget : public QWidget {
    public:
        explicit OverlayWidget(ViewportWidgetPrivate* owner, QWidget* parent)
            : QWidget(parent)
            , owner(owner)
        {
            setObjectName(QStringLiteral("viewportOverlay"));
            setAttribute(Qt::WA_TransparentForMouseEvents);
            setAttribute(Qt::WA_TranslucentBackground);
            setAttribute(Qt::WA_NoSystemBackground);
            setFocusPolicy(Qt::NoFocus);
        }

    protected:
        void paintEvent(QPaintEvent*) override
        {
            QPainter painter(this);
            painter.setRenderHint(QPainter::Antialiasing, true);
            owner->paintOverlay(painter);
        }

    private:
        ViewportWidgetPrivate* owner;
    };
    ViewportWidget* widget() const override { return d.glwidget; }
    ViewContext* context() const override { return d.context; }
    UsdStageRefPtr stage() const override { return d.stage; }
    UsdTimeCode timeCode() const override { return UsdTimeCode(d.timeCode); }
    UsdStageRefPtr auxiliaryStage() const override { return d.auxiliary->stage(); }
    RenderEngine* renderEngine() const override { return d.renderEngine.data(); }
    const QList<SdfPath>& selectedPaths() const override { return d.selection; }
    const QList<SdfPath>& maskPaths() const override { return d.mask; }
    bool pathMaskedIn(const SdfPath& path) const override { return d.selectionTool->isPathMaskedIn(path); }
    void syncSelection(const QList<SdfPath>& paths) override
    {
        d.selection = paths;
        d.selectedTotalsDirty = true;
        d.selectionTool->invalidateVisibleSelection();
    }
    const QList<SdfPath>& cachedVisibleSelection() { return d.selectionTool->visiblePaths(); }
    void updateAuxiliaryGrid()
    {
        d.auxiliary->updateGrid(viewState());
        if (ViewCamera* camera = viewCamera())
            camera->setAuxiliaryRange(d.auxiliary->gridRange(viewState()));
    }
    void ensureAuxiliaryMaterials() { d.auxiliary->ensureMaterials(); }
    void updateAxis() { d.auxiliary->updateAxis(viewportCamera(), bool(d.stage), d.glwidget->devicePixelRatioF()); }

    struct Data {
        size_t count;
        qint64 frame;
        double renderPerformanceMs;
        QElapsedTimer framePresentationClock;
        QTimer frameRateIdleTimer;
        std::deque<qint64> framePresentations;
        bool frameAwaitingPresentation = false;
        double timeCode;
        float defaultAmbient;
        float defaultSpecular;
        float defaultShininess;
        bool drag;
        bool navigating;
        std::optional<GfCamera> lastCamera;
        std::optional<GfCamera> sceneCamera;
        double cameraMetersPerUnit = 0.01;
        double sceneCameraShutterAngle = 0.0;
        struct {
            float time = 1.0f;
            float fStop = 1.0f;
            float iso = 100.0f;
            float compensation = 0.0f;
            float responsivity = 1.0f;
        } sceneCameraExposureDetails;
        float sceneCameraExposure = 1.0f;
        std::optional<GfCamera> navigationCamera;
        std::optional<GfVec3d> sceneOrbitTarget;
        bool suppressContextMenu;
        QPoint mousepos;
        QTimer navigationTimer;
        QTimer cameraScrollTimer;
        QTimer displayModeWarmupTimer;
        QTimer materialStatusPaintTimer;
        bool warmupWaitingForSwap = false;
        bool renderDeviceRetryScheduled = false;
        bool hasPresentedStage = false;
        bool showingMaterialStatus = false;
        ViewportSceneCounts cachedSceneTotals;
        ViewportSceneCounts cachedSelectedTotals;
        bool selectedTotalsDirty = true;
        bool sceneTotalsDirty = true;
        QImage sceneStats;
        QRect cameraStatsRect;
        QImage performanceStats;
        QPointer<QWindow> displayWindow;
        QMetaObject::Connection screenDpiConnection;
        QTimer displayRefreshTimer;
        QString graphicsRenderer;
        QString renderSettingsWarning;
        GfBBox3d selectionBBox;
        UsdStageRefPtr stage;
        QScopedPointer<ViewportAuxiliary> auxiliary;
        QScopedPointer<ViewportSelection> selectionTool;
        QScopedPointer<ViewportGuides> guides;
        QScopedPointer<ViewportTransform> transform;
        GfBBox3d bbox;
        QList<SdfPath> mask;
        QList<SdfPath> selection;
        QList<SdfPath> visibleCapture;
        bool sampleToolEnabled = false;
        QPoint colorSamplePixel = QPoint(-1, -1);
        QColor backgroundInput;
        QColor displayBackground;
        ColorManagementSettings backgroundSettings;
        QSet<SdfPath> visibleCaptureSet;
        QScopedPointer<RenderEngine> renderEngine;
        QPointer<ViewContext> context;
        QPointer<ViewportWidget> glwidget;
        QPointer<OverlayWidget> overlay;
    };
    Data d;
};

void
ViewportWidgetPrivate::init()
{
    d.auxiliary.reset(new ViewportAuxiliary());
    d.selectionTool.reset(new ViewportSelection(*this));
    d.guides.reset(new ViewportGuides(*this));
    d.transform.reset(new ViewportTransform(*this));
    attach(d.glwidget);
    d.navigationTimer.setSingleShot(true);
    d.navigationTimer.setInterval(150);
    connect(&d.navigationTimer, &QTimer::timeout, this, &ViewportWidgetPrivate::navigationIdle);
    QSurfaceFormat format;
    format.setSamples(4);
    format.setDepthBufferSize(24);
    format.setStencilBufferSize(8);
    format.setAlphaBufferSize(8);
    format.setColorSpace(QColorSpace::SRgb);
    d.glwidget->setFormat(format);
    d.glwidget->setAcceptDrops(true);
    d.glwidget->setFocusPolicy(Qt::StrongFocus);
    d.overlay = new OverlayWidget(this, d.glwidget);
    d.overlay->setGeometry(d.glwidget->rect());
    d.overlay->show();
    d.overlay->raise();
    d.glwidget->installEventFilter(this);
    d.displayRefreshTimer.setSingleShot(true);
    connect(&d.displayRefreshTimer, &QTimer::timeout, this, &ViewportWidgetPrivate::refreshDisplay);
    connect(d.glwidget, &QOpenGLWidget::frameSwapped, this, &ViewportWidgetPrivate::recordFramePresentation);
    connect(d.glwidget, &QOpenGLWidget::frameSwapped, d.overlay, qOverload<>(&QWidget::update));
    d.frameRateIdleTimer.setSingleShot(true);
    d.frameRateIdleTimer.setInterval(frameRateWindowMs);
    connect(&d.frameRateIdleTimer, &QTimer::timeout, this, [this]() {
        resetFrameRate();
        updatePerformanceStats();
        updateOverlay();
    });
    d.displayModeWarmupTimer.setSingleShot(true);
    d.displayModeWarmupTimer.setInterval(120);
    connect(d.glwidget, &QOpenGLWidget::frameSwapped, this, [this]() {
        if (!d.warmupWaitingForSwap)
            return;
        d.warmupWaitingForSwap = false;
        if (!d.displayModeWarmupTimer.isActive())
            d.displayModeWarmupTimer.start();
    });
    connect(&d.displayModeWarmupTimer, &QTimer::timeout, this, &ViewportWidgetPrivate::warmDisplayModes);
    d.materialStatusPaintTimer.setSingleShot(true);
    d.materialStatusPaintTimer.setInterval(32);
    connect(&d.materialStatusPaintTimer, &QTimer::timeout, d.glwidget, qOverload<>(&QWidget::update));
    if (QApplication* application = qApp)
        application->installEventFilter(this);
    d.count = 0;
    d.frame = 0;
    d.renderPerformanceMs = 0.0;
    d.timeCode = 0.0;
    d.defaultAmbient = 0.4f;
    d.defaultSpecular = 0.5f;
    d.defaultShininess = 32.0f;
    d.drag = false;
    d.selectionTool->cancel();
    d.navigating = false;
    d.suppressContextMenu = false;
    d.context = nullptr;
}

void
ViewportWidgetPrivate::initGL()
{
    if (d.renderEngine && d.renderEngine->isInitialized())
        return;

    if (!QOpenGLContext::currentContext()) {
        return;
    }

    if (!d.renderEngine)
        d.renderEngine.reset(new RenderEngine(RenderEngine::ContextMode::Current));

    d.transform->updateGeometry();
    d.renderEngine->setStage(d.stage);
    d.renderEngine->setAuxiliaryStage(d.auxiliary->stage());


    d.renderEngine->setSelected(cachedVisibleSelection());
    d.renderEngine->setSelectionColor(ui()->color(UI::ColorRole::Selection));
    d.renderEngine->setSecondarySelectionColor(ui()->color(UI::ColorRole::SelectionAlt));
    updateRenderEngineSettings();

    if (!d.renderEngine->initialize()) {
        d.sceneStats = QImage();
        d.performanceStats = QImage();
        d.auxiliary->clearAxis();
    }
}

void
ViewportWidgetPrivate::initContext()
{
    viewCamera()->setViewportAspectRatio(widgetAspectRatio());
    connect(selectionList(), &SelectionList::selectionChanged, this, &ViewportWidgetPrivate::updateSelection);
    connect(viewCamera(), &ViewCamera::cameraChanged, this, [this] {
        updateCamera(viewportCamera());
        updateOverlay();
    });
    connect(viewState(), &ViewState::cameraPathChanged, this, [this] {
        d.cameraScrollTimer.stop();
        d.navigationCamera.reset();
        d.sceneOrbitTarget.reset();
        refreshSceneCamera();
        if (viewState()->sceneStatsEnabled())
            updateSceneStats();
    });
    connect(viewState(), &ViewState::frameCameraRequested, this, &ViewportWidgetPrivate::frameCamera);
    connect(viewState(), &ViewState::cameraViewRequested, this, &ViewportWidgetPrivate::setCameraView);
    connect(viewState(), &ViewState::cameraResetRequested, this, &ViewportWidgetPrivate::resetCamera);
    d.cameraScrollTimer.setSingleShot(true);
    d.cameraScrollTimer.setInterval(140);
    connect(&d.cameraScrollTimer, &QTimer::timeout, this, &ViewportWidgetPrivate::finishCameraNavigation);
    connect(viewState(), &ViewState::backgroundColorChanged, this, [this](const QColor&) {
        updateRenderEngineSettings();
        updateDisplayBackground();
        d.glwidget->update();
    });
    connect(viewState(), &ViewState::gridColorChanged, this, [this](const QColor&) {
        updateAuxiliaryGrid();
        if (d.renderEngine)
            d.renderEngine->refreshAuxiliaryStage();
        d.glwidget->update();
    });
    connect(viewState(), &ViewState::gridEnabledChanged, this, [this](bool) {
        updateAuxiliaryGrid();
        if (d.renderEngine)
            d.renderEngine->refreshAuxiliaryStage();
        d.glwidget->update();
    });
    connect(viewState(), &ViewState::materialModeChanged, this, [this](ViewState::MaterialMode) {
        updateRenderEngineSettings();
        d.glwidget->update();
    });
    connect(viewState(), &ViewState::overrideMaterialChanged, this, [this](const SdfPath&) {
        if (d.renderEngine)
            d.renderEngine->refreshAuxiliaryStage();
        updateRenderEngineSettings();
        d.glwidget->update();
    });
    connect(viewState(), &ViewState::purposesChanged, this, [this]() {
        d.selectionTool->invalidateVisibleSelection();
        updateRenderEngineSettings();
        d.glwidget->update();
    });
    connect(viewState(), &ViewState::sceneMaterialsEnabledChanged, this, [this](bool) {
        updateRenderEngineSettings();
        d.glwidget->update();
    });
    connect(viewState(), &ViewState::doubleSidedModeChanged, this, [this](ViewState::DoubleSidedMode) {
        updateRenderEngineSettings();
        d.glwidget->update();
    });
    connect(viewState(), &ViewState::defaultCameraLightEnabledChanged, this, [this](bool) {
        updateRenderEngineSettings();
        d.glwidget->update();
    });
    connect(viewState(), &ViewState::defaultDomeLightEnabledChanged, this, [this](bool) {
        updateRenderEngineSettings();
        d.glwidget->update();
    });
    connect(viewState(), &ViewState::domeLightTextureChanged, this, [this](const QString&) {
        updateRenderEngineSettings();
        d.glwidget->update();
    });
    connect(viewState(), &ViewState::domeLightCameraVisibilityChanged, this, [this](bool) {
        updateRenderEngineSettings();
        d.glwidget->update();
    });
    connect(viewState(), &ViewState::colorManagementChanged, this, [this]() {
        updateRenderEngineSettings();
        updateDisplayBackground();
        d.glwidget->update();
        updateOverlay();
    });
    connect(viewState(), &ViewState::ambientOcclusionEnabledChanged, this, [this](bool) {
        updateRenderEngineSettings();
        d.glwidget->update();
    });
    connect(viewState(), &ViewState::ambientOcclusionContactAmountChanged, this, [this](float) {
        updateRenderEngineSettings();
        d.glwidget->update();
    });
    connect(viewState(), &ViewState::ambientOcclusionContactRadiusChanged, this, [this](float) {
        updateRenderEngineSettings();
        d.glwidget->update();
    });
    connect(viewState(), &ViewState::ambientOcclusionBroadAmountChanged, this, [this](float) {
        updateRenderEngineSettings();
        d.glwidget->update();
    });
    connect(viewState(), &ViewState::ambientOcclusionBroadRadiusChanged, this, [this](float) {
        updateRenderEngineSettings();
        d.glwidget->update();
    });
    connect(viewState(), &ViewState::ambientOcclusionNormalBiasChanged, this, [this](float) {
        updateRenderEngineSettings();
        d.glwidget->update();
    });
    connect(viewState(), &ViewState::ambientOcclusionFalloffChanged, this, [this](float) {
        updateRenderEngineSettings();
        d.glwidget->update();
    });
    connect(viewState(), &ViewState::ambientOcclusionContrastChanged, this, [this](float) {
        updateRenderEngineSettings();
        d.glwidget->update();
    });
    connect(viewState(), &ViewState::ambientOcclusionEdgeSharpnessChanged, this, [this](float) {
        updateRenderEngineSettings();
        d.glwidget->update();
    });
    connect(viewState(), &ViewState::ambientOcclusionBlurEnabledChanged, this, [this](bool) {
        updateRenderEngineSettings();
        d.glwidget->update();
    });
    connect(viewState(), &ViewState::ambientOcclusionBlurRadiusChanged, this, [this](float) {
        updateRenderEngineSettings();
        d.glwidget->update();
    });
    connect(viewState(), &ViewState::ambientOcclusionQualityChanged, this, [this](ViewState::AmbientOcclusionQuality) {
        updateRenderEngineSettings();
        d.glwidget->update();
    });
    connect(viewState(), &ViewState::ambientOcclusionDebugModeChanged, this,
            [this](ViewState::AmbientOcclusionDebugMode) {
                updateRenderEngineSettings();
                d.glwidget->update();
            });
    connect(viewState(), &ViewState::sceneLightsEnabledChanged, this, [this](bool) {
        updateRenderEngineSettings();
        d.glwidget->update();
    });
    connect(viewState(), &ViewState::renderModeChanged, d.glwidget, qOverload<>(&QWidget::update));
    connect(viewState(), &ViewState::complexityLevelChanged, d.glwidget, qOverload<>(&QWidget::update));
    connect(viewState(), &ViewState::rendererAovChanged, d.glwidget, qOverload<>(&QWidget::update));
    connect(viewState(), &ViewState::sceneStatsEnabledChanged, this, [this](bool enabled) {
        if (enabled)
            updateSceneStats();
        else
            d.sceneStats = QImage();
        updateOverlay();
    });
    connect(viewState(), &ViewState::performanceStatsEnabledChanged, this, [this](bool enabled) {
        resetFrameRate();
        if (enabled)
            updatePerformanceStats();
        else
            d.performanceStats = QImage();
        updateOverlay();
    });
    connect(ui(), &UI::axisSizeChanged, this, [this](UI::UIScale scale) {
        if (scale == UI::UIScale::Medium && viewState()->cameraAxisEnabled()) {
            updateAxis();
            updateOverlay();
        }
    });
    connect(viewState(), &ViewState::cameraAxisEnabledChanged, this, [this](bool enabled) {
        if (enabled)
            updateAxis();
        else
            d.auxiliary->clearAxis();
        updateOverlay();
    });
    connect(viewState(), &ViewState::cameraNameEnabledChanged, this, &ViewportWidgetPrivate::updateOverlay);
    connect(viewState(), &ViewState::renderingSpaceVisibleChanged, this, &ViewportWidgetPrivate::updateOverlay);
    connect(viewState(), &ViewState::viewTransformVisibleChanged, this, &ViewportWidgetPrivate::updateOverlay);
    connect(viewState(), &ViewState::cameraFilmbackLensEnabledChanged, this, &ViewportWidgetPrivate::updateOverlay);
    connect(viewState(), &ViewState::cameraExposureEnabledChanged, this, &ViewportWidgetPrivate::updateOverlay);
    ensureAuxiliaryMaterials();
    updateRenderEngineSettings();
}

SelectionList*
ViewportWidgetPrivate::selectionList()
{
    return d.context->selectionList();
}

ViewCamera*
ViewportWidgetPrivate::viewCamera()
{
    auto* state = viewState();
    return state ? state->viewCamera() : nullptr;
}

ViewState*
ViewportWidgetPrivate::viewState()
{
    return d.context ? d.context->viewState() : nullptr;
}

GfCamera
ViewportWidgetPrivate::viewportCamera()
{
    auto camera = currentCamera();
    if (d.sceneCamera) {
        const bool orthographic = camera.GetProjection() == GfCamera::Orthographic;
        const bool emptyStage = d.bbox.GetRange().IsEmpty();
        auto bounds = d.auxiliary->gridRange(viewState());
        if (orthographic && !emptyStage) {
            bounds.UnionWith(viewCamera()->clippingSceneRange());
            bounds.UnionWith(viewCamera()->clippingPreviewRange());
        }
        if ((orthographic || emptyStage) && !bounds.IsEmpty()) {
            const auto frustum = camera.GetFrustum();
            const auto forward = frustum.ComputeViewDirection();
            double minDepth = std::numeric_limits<double>::infinity();
            double maxDepth = -minDepth;
            for (size_t corner = 0; corner < 8; ++corner) {
                const double depth = GfDot(bounds.GetCorner(corner) - frustum.GetPosition(), forward);
                minDepth = std::min(minDepth, depth);
                maxDepth = std::max(maxDepth, depth);
            }
            const auto size = bounds.GetSize();
            const double margin = std::max(1e-6, std::max({ size[0], size[1], size[2] }) * .05);
            const float boundedFar = static_cast<float>(maxDepth + margin);
            const auto clip = camera.GetClippingRange();
            if (orthographic) {
                // Fit the linear depth buffer to the visible bounds. Preserve
                // authored clipping where it intersects document geometry.
                const float nearClip = std::max(clip.GetMin(), static_cast<float>(minDepth - margin));
                const float farClip = emptyStage ? boundedFar : std::min(clip.GetMax(), boundedFar);
                if (std::isfinite(nearClip) && std::isfinite(farClip) && farClip > nearClip)
                    camera.SetClippingRange(GfRange1f(nearClip, farClip));
            }
            else if (maxDepth > 0.0 && std::isfinite(boundedFar) && boundedFar > clip.GetMax()) {
                // Keep the editor grid visible on an empty stage.
                camera.SetClippingRange(GfRange1f(clip.GetMin(), boundedFar));
            }
        }
        // Fit adds overscan on the wider axis while preserving the projection
        // inside the authored gate. The gate itself is drawn as an overlay.
        CameraUtilConformWindow(&camera, CameraUtilFit, widgetAspectRatio());
    }
    return camera;
}

GfCamera
ViewportWidgetPrivate::currentCamera()
{
    if (d.navigationCamera)
        return *d.navigationCamera;
    return d.sceneCamera ? *d.sceneCamera : viewCamera()->camera();
}

void
ViewportWidgetPrivate::refreshSceneCamera()
{
    if (!viewState())
        return;
    const auto path = viewState()->cameraPath();
    float exposure = 1.0f;
    d.sceneCamera.reset();
    // The session restores the camera path before publishing the replacement stage.
    if (!d.stage && !path.IsEmpty())
        return;
    if (!path.IsEmpty()) {
        {
            READ_LOCKER(locker, d.context->stageLock(), "stageLock");
            const UsdGeomCamera camera(d.stage ? d.stage->GetPrimAtPath(path) : UsdPrim());
            if (camera) {
                d.sceneCamera = camera.GetCamera(timeCode());
                exposure = cameraExposureScale(camera, timeCode());
                auto& details = d.sceneCameraExposureDetails;
                details = {};
                camera.GetExposureTimeAttr().Get(&details.time, timeCode());
                camera.GetExposureFStopAttr().Get(&details.fStop, timeCode());
                camera.GetExposureIsoAttr().Get(&details.iso, timeCode());
                camera.GetExposureAttr().Get(&details.compensation, timeCode());
                camera.GetExposureResponsivityAttr().Get(&details.responsivity, timeCode());
                double open = 0.0;
                double close = 0.0;
                camera.GetShutterOpenAttr().Get(&open, timeCode());
                camera.GetShutterCloseAttr().Get(&close, timeCode());
                d.sceneCameraShutterAngle = 360.0 * std::max(0.0, close - open) * d.stage->GetFramesPerSecond()
                                            / d.stage->GetTimeCodesPerSecond();
            }
        }
        if (!d.sceneCamera) {
            viewState()->setCameraPath({});
            return;
        }
    }
    if (d.sceneCameraExposure != exposure) {
        d.sceneCameraExposure = exposure;
        if (viewState()->cameraSettingsEnabled())
            updateRenderEngineSettings();
    }
    updateCamera(viewportCamera());
    updateOverlay();
}

QString
ViewportWidgetPrivate::cameraNameLabel(bool fullPath)
{
    if (!d.sceneCamera)
        return QStringLiteral("Default");
    const auto path = viewState()->cameraPath();
    return QString::fromStdString(fullPath ? path.GetString() : path.GetName());
}

QStringList
ViewportWidgetPrivate::cameraSettingsLabels()
{
    if (!d.sceneCamera)
        return {};
    const bool showLens = viewState()->cameraFilmbackLensEnabled();
    const auto camera = currentCamera();
    const QLocale locale;
    const auto focus = locale.toString(camera.GetFocusDistance() * d.cameraMetersPerUnit, 'f', 2);
    const double millimeters = GfCamera::APERTURE_UNIT * d.cameraMetersPerUnit * 1000.0;
    const double focalLength = camera.GetFocalLength() * GfCamera::FOCAL_LENGTH_UNIT * d.cameraMetersPerUnit * 1000.0;
    const auto aperture = QStringLiteral("%1 × %2 mm")
                              .arg(locale.toString(camera.GetHorizontalAperture() * millimeters, 'g', 5),
                                   locale.toString(camera.GetVerticalAperture() * millimeters, 'g', 5));
    const auto fStop = camera.GetFStop() > 0.0 ? QStringLiteral("f/%1").arg(locale.toString(camera.GetFStop(), 'g', 4))
                                               : QStringLiteral("DOF off");
    const auto optics = QStringLiteral("%1  ·  %2 mm  ·  %3  ·  %4°  ·  f %5 m")
                            .arg(aperture, locale.toString(focalLength, 'g', 5), fStop,
                                 locale.toString(d.sceneCameraShutterAngle, 'g', 4), focus);
    const auto& details = d.sceneCameraExposureDetails;
    const double seconds = details.time;
    const auto speed = seconds > 0.0 && seconds < 1.0
                           ? QStringLiteral("1/%1 s").arg(locale.toString(1.0 / seconds, 'g', 5))
                           : QStringLiteral("%1 s").arg(locale.toString(seconds, 'g', 5));
    const auto exposure = QStringLiteral("f/%1  ·  %2  ·  ISO %3  ·  %4 EV  ·  Sensor ×%5")
                              .arg(locale.toString(details.fStop, 'g', 4), speed, locale.toString(details.iso, 'g', 5),
                                   locale.toString(details.compensation, 'g', 4),
                                   locale.toString(details.responsivity, 'g', 4));
    QStringList labels;
    if (showLens)
        labels.append(optics);
    if (viewState()->cameraExposureEnabled())
        labels.append(exposure);
    return labels;
}

double
ViewportWidgetPrivate::cameraNavigationDistance(const GfCamera& camera) const
{
    const auto frustum = camera.GetFrustum();
    const auto offset = d.sceneOrbitTarget.value_or(GfVec3d(0.0)) - frustum.GetPosition();
    const double depth = GfDot(offset, frustum.ComputeViewDirection());
    if (std::isfinite(depth) && depth >= 0.01)
        return depth;
    // Panning and dollying need a usable scale even when the eye is at the pivot.
    const double distance = offset.GetLength();
    return std::isfinite(distance) && distance >= 0.01 ? distance : 1.0;
}

void
ViewportWidgetPrivate::submitCameraEdit(const GfCamera& camera)
{
    if (d.sceneCamera && *d.sceneCamera != camera)
        d.context->execute(new Command(editCamera(viewState()->cameraPath(), *d.sceneCamera, camera, timeCode())));
}

void
ViewportWidgetPrivate::finishCameraNavigation()
{
    d.cameraScrollTimer.stop();
    if (!d.navigationCamera)
        return;
    const auto camera = *d.navigationCamera;
    d.navigationCamera.reset();
    submitCameraEdit(camera);
}

void
ViewportWidgetPrivate::setCameraView(ViewCamera::CameraView preset)
{
    if (!d.sceneCamera) {
        viewCamera()->setCameraView(preset);
        return;
    }
    auto camera = *d.sceneCamera;
    const double distance = cameraNavigationDistance(camera);
    const auto focus = d.sceneOrbitTarget.value_or(GfVec3d(0.0));
    d.sceneOrbitTarget = focus;
    ViewCamera orientation;
    orientation.setCameraUp(viewCamera()->cameraUp());
    orientation.setCameraView(preset);
    const auto view = orientation.camera().GetFrustum();
    auto transform = orientation.camera().GetTransform();
    transform.SetTranslateOnly(focus - view.ComputeViewDirection() * distance);
    camera.SetTransform(transform);
    ViewCamera::conformProjection(camera,
                                  preset == ViewCamera::PerspectiveView ? GfCamera::Perspective
                                                                        : GfCamera::Orthographic,
                                  distance);
    submitCameraEdit(camera);
}

void
ViewportWidgetPrivate::resetCamera()
{
    if (!d.sceneCamera) {
        viewCamera()->resetView();
        return;
    }

    d.cameraScrollTimer.stop();
    d.navigationCamera.reset();
    d.sceneOrbitTarget.reset();
    const auto cameraUp = viewCamera()->cameraUp();
    ViewCamera resetView;
    resetView.setCameraUp(cameraUp);
    resetView.resetView();
    auto camera = *d.sceneCamera;
    camera.SetTransform(resetView.camera().GetTransform());
    updateCamera(viewportCamera());
    submitCameraEdit(camera);
}

void
ViewportWidgetPrivate::frameCamera(const GfBBox3d& bounds)
{
    if (bounds.GetRange().IsEmpty())
        return;
    if (!d.sceneCamera) {
        viewCamera()->frame(bounds);
        return;
    }
    auto camera = *d.sceneCamera;
    const auto range = bounds.ComputeAlignedRange();
    const auto displayed = currentCamera();
    const auto frustum = displayed.GetFrustum();
    const double fit = viewCamera()->fit();
    double distance = cameraNavigationDistance(camera);
    if (camera.GetProjection() == GfCamera::Orthographic) {
        const auto size = range.GetSize();
        const auto window = frustum.GetWindow().GetSize();
        const double gate = std::max(0.001, std::min(window[0], window[1]));
        const double scale = fit * std::max({ size[0], size[1], size[2] }) / gate;
        if (scale <= 0.0)
            return;
        camera.SetHorizontalAperture(static_cast<float>(camera.GetHorizontalAperture() * scale));
        camera.SetVerticalAperture(static_cast<float>(camera.GetVerticalAperture() * scale));
    }
    else {
        distance = cameraNavigation::frameDistance(range, displayed.GetFieldOfView(GfCamera::FOVVertical), fit,
                                                   camera.GetClippingRange().GetMin());
        if (distance <= 0.0)
            return;
    }
    auto transform = camera.GetTransform();
    const auto center = range.GetMidpoint();
    transform.SetTranslateOnly(center - frustum.ComputeViewDirection() * distance);
    d.sceneOrbitTarget = center;
    camera.SetTransform(transform);
    submitCameraEdit(camera);
}

void
ViewportWidgetPrivate::navigateCamera(ViewCamera::CameraMode mode, double x, double y)
{
    if (!d.sceneCamera) {
        if (mode == ViewCamera::Truck) {
            const double factor = viewCamera()->mapToFrustumHeight(widgetSize()[1]);
            viewCamera()->truck(x * factor, y * factor);
        }
        else if (mode == ViewCamera::Tumble)
            viewCamera()->tumble(x, y);
        else if (mode == ViewCamera::Zoom)
            viewCamera()->distance(x);
        return;
    }
    auto camera = currentCamera();
    const auto frustum = camera.GetFrustum();
    const auto up = frustum.ComputeUpVector();
    const auto forward = frustum.ComputeViewDirection();
    const auto right = GfCross(forward, up);
    const double distance = cameraNavigationDistance(camera);
    auto target = d.sceneOrbitTarget.value_or(GfVec3d(0.0));
    const bool orthographic = camera.GetProjection() == GfCamera::Orthographic;
    auto transform = camera.GetTransform();
    if (mode == ViewCamera::Truck) {
        const double factor = cameraNavigation::panScale(viewportCamera(), distance, widgetSize()[1]);
        const auto delta = (right * x + up * y) * factor;
        transform.SetTranslateOnly(frustum.GetPosition() + delta);
        target += delta;
    }
    else if (mode == ViewCamera::Tumble && (x != 0.0 || y != 0.0)) {
        const bool zUp = viewCamera()->cameraUp() == ViewCamera::Z;
        const auto yaw = GfRotation(zUp ? GfVec3d::ZAxis() : GfVec3d::YAxis(), -x);
        const auto pitch = GfRotation(yaw.TransformDir(right), -y);
        const auto rotation = GfMatrix4d().SetRotate(yaw) * GfMatrix4d().SetRotate(pitch);
        transform *= GfMatrix4d().SetTranslate(-target) * rotation * GfMatrix4d().SetTranslate(target);
    }
    else if (mode == ViewCamera::Zoom && x > 0.0) {
        const double nextDistance = cameraNavigation::dollyDistance(distance, x, d.bbox.ComputeAlignedRange());
        if (orthographic) {
            const double scale = nextDistance / distance;
            camera.SetHorizontalAperture(static_cast<float>(camera.GetHorizontalAperture() * scale));
            camera.SetVerticalAperture(static_cast<float>(camera.GetVerticalAperture() * scale));
        }
        else {
            transform.SetTranslateOnly(frustum.GetPosition() + forward * (distance - nextDistance));
        }
    }
    camera.SetTransform(transform);
    d.sceneOrbitTarget = target;
    d.navigationCamera = camera;
    updateCamera(viewportCamera());
    if (!d.drag)
        d.cameraScrollTimer.start();
}

void
ViewportWidgetPrivate::close()
{
    d.glwidget->setSampleToolEnabled(false);
    d.displayModeWarmupTimer.stop();
    d.materialStatusPaintTimer.stop();
    d.hasPresentedStage = false;
    d.showingMaterialStatus = false;
    d.warmupWaitingForSwap = false;
    d.selectionTool->reset();

    d.mask.clear();
    d.selectionTool->invalidateVisibleSelection();
    d.selection.clear();
    d.selectionTool->invalidateVisibleSelection();
    d.visibleCapture.clear();
    d.visibleCaptureSet.clear();
    d.stage = nullptr;
    d.guides->invalidate();
    d.cachedSceneTotals = {};
    d.cachedSelectedTotals = {};
    d.selectedTotalsDirty = true;
    d.sceneTotalsDirty = true;
    d.sceneStats = QImage();
    d.performanceStats = QImage();
    d.renderPerformanceMs = 0.0;
    resetFrameRate();
    d.bbox = GfBBox3d();
    d.selectionBBox = GfBBox3d();
    d.drag = false;
    d.selectionTool->cancel();
    d.suppressContextMenu = false;

    if (d.renderEngine)
        d.renderEngine->setStage(nullptr);
    updateDisplayBackground();

    if (viewState() && viewState()->sceneStatsEnabled())
        updateSceneStats();

    if (viewState() && viewState()->performanceStatsEnabled())
        updatePerformanceStats();

    d.glwidget->update();
}

void
ViewportWidgetPrivate::paintGL(bool viewportPaint)
{
    PerfScope perfScope("viewport.paint");
    if (viewportPaint)
        d.frameAwaitingPresentation = false;
    d.warmupWaitingForSwap = false;
    QElapsedTimer timer;
    timer.start();
    if (!d.renderEngine || !d.renderEngine->isInitialized())
        initGL();

    if (!d.stage || !d.renderEngine || !d.renderEngine->isInitialized())
        return;

    viewCamera()->setViewportAspectRatio(widgetAspectRatio());

    d.transform->updateGeometry();
    d.renderEngine->setStage(d.stage);
    d.renderEngine->setAuxiliaryStage(d.auxiliary->stage());
    d.renderEngine->setCamera(viewportCamera());
    d.renderEngine->setInteractiveNavigation(d.navigating);
    d.renderEngine->setProgressiveMaterialsEnabled(true);
    d.renderEngine->setSize(widgetSize());
    d.renderEngine->setDevicePixelRatio(d.glwidget->devicePixelRatioF());
    d.renderEngine->setViewport(widgetViewport());
    d.renderEngine->setMask(d.mask);


    d.renderEngine->setSelected(cachedVisibleSelection());
    d.renderEngine->setSelectionColor(ui()->color(UI::ColorRole::Selection));
    d.renderEngine->setSecondarySelectionColor(ui()->color(UI::ColorRole::SelectionAlt));
    updateRenderEngineSettings();

    QElapsedTimer renderTimer;
    renderTimer.start();
    TfErrorMark mark;
    bool rendered = false;
    const QPoint samplePixel = viewportPaint && d.sampleToolEnabled ? d.colorSamplePixel : QPoint(-1, -1);
    d.renderEngine->setColorSamplePixel(GfVec2i(samplePixel.x(), samplePixel.y()));
    {
        READ_LOCKER(locker, d.context->stageLock(), "stageLock");
        if (d.stage)
            rendered = d.renderEngine->renderToCurrentFramebuffer(true);
    }
    const auto sample = d.renderEngine->takeColorSample();
    d.renderEngine->setColorSamplePixel(GfVec2i(-1));
    if (samplePixel.x() >= 0)
        Q_EMIT d.glwidget->colorSampleChanged(samplePixel, sample);
    if (!mark.IsClean())
        mark.Clear();
    if (!rendered)
        return;
    if (viewportPaint)
        updateDisplayBackground();

    d.warmupWaitingForSwap = !d.navigating && d.renderEngine->hasDeferredDisplayModeWarmup();
    d.renderPerformanceMs = renderTimer.nsecsElapsed() / 1e6;
    const bool converged = d.renderEngine->isConverged();
    const auto pending = qulonglong(d.renderEngine->pendingMaterialCount());
    const bool showBeforeNextDraw = viewportPaint && pending && d.hasPresentedStage && !d.showingMaterialStatus;
    if (showBeforeNextDraw) {
        d.showingMaterialStatus = true;
        // Give the status bar a chance to paint before a cold link blocks this thread.
        d.materialStatusPaintTimer.start();
    }
    if (converged && viewportPaint) {
        d.hasPresentedStage = true;
        d.showingMaterialStatus = false;
    }
    d.glwidget->setProperty("renderConverged", converged);
    d.glwidget->setProperty("pendingMaterials", pending);
    Q_EMIT d.glwidget->renderProgress(pending, qulonglong(d.renderEngine->materialCount()), converged, timer.elapsed(),
                                      showBeforeNextDraw);
    if (!converged && !d.materialStatusPaintTimer.isActive())
        d.glwidget->update();
    d.count++;

    if (viewportPaint && viewState() && viewState()->performanceStatsEnabled())
        d.frameAwaitingPresentation = true;
    Q_EMIT d.glwidget->renderReady(timer.elapsed());
}

void
ViewportWidgetPrivate::recordFramePresentation()
{
    if (!d.frameAwaitingPresentation)
        return;

    // A top-level swap can reuse the viewport texture without rendering it again.
    d.frameAwaitingPresentation = false;
    if (!d.framePresentationClock.isValid())
        d.framePresentationClock.start();
    const auto now = d.framePresentationClock.nsecsElapsed();
    auto& frames = d.framePresentations;
    frames.push_back(now);
    constexpr qint64 windowNs = frameRateWindowMs * 1'000'000LL;
    // Keep the interval that crosses the window boundary, including a slow frame.
    while (frames.size() > 2 && now - frames[1] >= windowNs)
        frames.pop_front();
    d.frameRateIdleTimer.start();
    updatePerformanceStats();
}

void
ViewportWidgetPrivate::resetFrameRate()
{
    d.frameRateIdleTimer.stop();
    d.framePresentationClock.invalidate();
    d.framePresentations.clear();
    d.frameAwaitingPresentation = false;
}

void
ViewportWidgetPrivate::warmDisplayModes()
{
    if (d.warmupWaitingForSwap || d.navigating || !d.stage || !d.context || !d.renderEngine || !d.glwidget
        || !d.glwidget->isVisible() || !d.glwidget->isValid() || !d.renderEngine->hasDeferredDisplayModeWarmup())
        return;

    QOpenGLContext* previous = QOpenGLContext::currentContext();
    QSurface* surface = previous ? previous->surface() : nullptr;
    d.glwidget->makeCurrent();
    auto restore = qScopeGuard([&]() {
        d.glwidget->doneCurrent();
        if (previous && surface)
            previous->makeCurrent(surface);
    });
    if (QOpenGLContext::currentContext() != d.glwidget->QOpenGLWidget::context())
        return;

    TfErrorMark mark;
    READ_LOCKER(locker, d.context->stageLock(), "stageLock");
    d.renderEngine->warmDeferredDisplayModes();
    if (d.renderEngine->hasDeferredDisplayModeWarmup())
        d.displayModeWarmupTimer.start();
    mark.Clear();
}

void
ViewportWidgetPrivate::updateOverlay()
{
    if (d.overlay)
        d.overlay->update();
}

void
ViewportWidgetPrivate::updateRenderSettingsWarning()
{
    std::string path;
    if (d.stage && d.stage->GetMetadata(UsdRenderTokens->renderSettingsPrimPath, &path) && !path.empty()
        && (!SdfPath::IsValidPathString(path) || !UsdRenderSettings::GetStageRenderSettings(d.stage)))
        d.renderSettingsWarning = tr("Missing RenderSettings · %1").arg(qt::StringToQString(path));
    else
        d.renderSettingsWarning.clear();
    if (d.overlay)
        d.overlay->setAccessibleDescription(d.renderSettingsWarning);
}

void
ViewportWidgetPrivate::paintOverlay(QPainter& painter)
{
    PerfScope scope("viewport.overlay_paint");
    if (!d.stage) {
        painter.fillRect(d.glwidget->rect(), d.displayBackground.isValid() ? d.displayBackground : QColor(Qt::black));
    }

    drawLetterbox(painter);

    d.selectionTool->draw(painter);

    d.guides->draw(painter);

    d.transform->draw(painter);

    if (viewState() && viewState()->sceneStatsEnabled()) {
        painter.drawImage(QPoint(0, 0), d.sceneStats);
    }

    const bool showPerformance = viewState() && viewState()->performanceStatsEnabled();
    if (showPerformance) {
        QPoint pos(d.glwidget->width() - d.performanceStats.width() / d.performanceStats.devicePixelRatio(), 0);
        painter.drawImage(pos, d.performanceStats);
    }

    const int axisSize = ui()->axisSize(UI::UIScale::Medium);
    const int axisMargin = qRound(axisSize / 9.0);
    const QImage& axis = d.auxiliary->axisImage();
    const int axisHeight = axis.isNull() ? axisSize : qRound(axis.height() / axis.devicePixelRatio());
    const int axisTop = d.glwidget->height() - axisMargin - axisHeight;
    const bool showAxis = viewState() && viewState()->cameraAxisEnabled() && !axis.isNull();
    if (showAxis)
        painter.drawImage(QPoint(axisMargin, axisTop), axis);

    const int rightMargin = 18;
    const int textLeft = showAxis ? axisMargin + qRound(axis.width() / axis.devicePixelRatio()) + axisMargin
                                  : rightMargin;
    const QRect textRect(textLeft, axisTop, d.glwidget->width() - textLeft - rightMargin, axisHeight);
    const bool showCameraName = viewState() && viewState()->cameraNameEnabled();
    const auto cameraSettings = viewState() ? cameraSettingsLabels() : QStringList();
    const bool showCameraSettings = !cameraSettings.isEmpty();
    const bool showRenderingSpace = d.stage && viewState() && viewState()->renderingSpaceVisible();
    const auto view = viewState() ? viewState()->colorView() : QString();
    const bool showViewTransform = d.stage && viewState() && viewState()->viewTransformVisible() && view != "Raw"
                                   && !view.isEmpty();
    const bool showSettingsWarning = !d.renderSettingsWarning.isEmpty();
    d.cameraStatsRect = QRect();
    if (showCameraName || showCameraSettings || showRenderingSpace || showViewTransform || showSettingsWarning
        || (showPerformance && !d.graphicsRenderer.isEmpty() && textRect.isValid())) {
        painter.save();
        QFont font = d.glwidget->font();
        font.setPixelSize(ui()->fontSize(UI::UIScale::Small));
        font.setLetterSpacing(QFont::AbsoluteSpacing, 0.5);
        painter.setFont(font);
        const auto drawLabel = [&](const QRect& rect, int alignment, const QString& text,
                                   UI::UIState state = UI::UIState::Normal, UI::ColorRole role = UI::ColorRole::Text) {
            const auto label = painter.fontMetrics().elidedText(text, Qt::ElideRight, rect.width());
            painter.setPen(QColor(0, 0, 0, 160));
            painter.drawText(rect.translated(1, 1), alignment, label);
            painter.setPen(ui()->color(role, state));
            painter.drawText(rect, alignment, label);
        };
        const int center = d.glwidget->width() / 2;
        const int lineHeight = painter.fontMetrics().lineSpacing();
        const int midline = axisTop + axisHeight / 2;
        const int rowCount = static_cast<int>(cameraSettings.size()) + (showCameraName ? 1 : 0);
        const int rowGap = 4;
        const int rowStep = lineHeight + rowGap;
        if (showRenderingSpace || showViewTransform || showSettingsWarning) {
            const auto occupiedWidth = [](const QImage& image) {
                return static_cast<int>(std::ceil(image.width() / image.devicePixelRatio()));
            };
            const int statsWidth = viewState()->sceneStatsEnabled() ? occupiedWidth(d.sceneStats) : 0;
            const int perfWidth = showPerformance ? occupiedWidth(d.performanceStats) : 0;
            const int left = statsWidth + rightMargin;
            const int right = d.glwidget->width() - perfWidth - rightMargin;
            if (left < right) {
                const auto colorLabelRect = [&](const QString& label, int top) {
                    const int width = std::min(painter.fontMetrics().horizontalAdvance(label) + 2, right - left);
                    const int x = std::clamp(center - width / 2, left, right - width);
                    return QRect(x, top, width, lineHeight);
                };
                QStringList labels;
                if (showRenderingSpace) {
                    const auto space = d.renderEngine ? d.renderEngine->renderingSpace() : RenderingSpace::LinearRec709;
                    labels.append(space == RenderingSpace::ACEScg ? tr("ACEScg") : tr("Linear Rec.709"));
                }
                if (showViewTransform)
                    labels.append(view);
                int top = rightMargin;
                if (!labels.isEmpty()) {
                    const auto label = labels.join(QStringLiteral(" · "));
                    drawLabel(colorLabelRect(label, top), Qt::AlignCenter, label);
                    top += rowStep;
                    const float exposure = viewState()->exposure();
                    const float gamma = viewState()->gamma();
                    if (exposure != 0.0f || gamma != 1.0f) {
                        const QLocale locale;
                        const auto compensation = tr("EV ×%1 · Gamma %2")
                                                      .arg(locale.toString(std::exp2(exposure), 'g', 5),
                                                           locale.toString(gamma, 'g', 5));
                        drawLabel(colorLabelRect(compensation, top), Qt::AlignCenter, compensation);
                        top += rowStep;
                    }
                }
                if (showSettingsWarning)
                    drawLabel(colorLabelRect(d.renderSettingsWarning, top), Qt::AlignCenter, d.renderSettingsWarning,
                              UI::UIState::Normal, UI::ColorRole::Error);
            }
        }
        const int lastRowTop = rowCount > 1 ? midline + rowGap / 2 : midline - lineHeight / 2;
        const int firstRowTop = lastRowTop - std::max(0, rowCount - 1) * rowStep;
        int rowTop = firstRowTop;
        if (showCameraName) {
            const auto name = cameraNameLabel();
            const int width = std::min(painter.fontMetrics().horizontalAdvance(name) + 4, d.glwidget->width() / 3);
            const QRect nameRect(center - width / 2, rowTop, width, lineHeight);
            d.cameraStatsRect = nameRect;
            drawLabel(nameRect, Qt::AlignCenter, name);
            rowTop += rowStep;
        }
        const bool dimExposure = viewState()->cameraExposureEnabled() && !viewState()->cameraSettingsEnabled();
        for (qsizetype i = 0; i < cameraSettings.size(); ++i) {
            const auto& label = cameraSettings.at(i);
            const int width = std::min(painter.fontMetrics().horizontalAdvance(label) + 4,
                                       d.glwidget->width() - 2 * textLeft);
            const QRect labelRect(center - width / 2, rowTop, width, lineHeight);
            if (labelRect.isValid()) {
                const bool disabled = dimExposure && i == cameraSettings.size() - 1;
                drawLabel(labelRect, Qt::AlignCenter, label, disabled ? UI::UIState::Disabled : UI::UIState::Normal);
                d.cameraStatsRect = d.cameraStatsRect.united(labelRect);
            }
            rowTop += rowStep;
        }
        if (showPerformance && !d.graphicsRenderer.isEmpty() && textRect.isValid()) {
            const int left = showCameraName ? std::max(textRect.left(), center + d.glwidget->width() / 6 + rightMargin)
                                            : textRect.left();
            auto rendererRect = textRect.adjusted(left - textRect.left(), 0, 0, 0);
            if (showCameraSettings) {
                rendererRect.setTop(showCameraName ? firstRowTop : firstRowTop - rowStep);
                rendererRect.setHeight(lineHeight);
            }
            if (rendererRect.isValid())
                drawLabel(rendererRect, Qt::AlignRight | Qt::AlignVCenter, d.graphicsRenderer);
        }
        painter.restore();
    }

    drawBorder(painter);
}

void
ViewportWidgetPrivate::focusEvent(QMouseEvent* event)
{
    const bool focusDistanceOnly = event->modifiers() & Qt::ShiftModifier;
    if (!d.stage || !d.renderEngine || !viewCamera() || !d.glwidget->isValid() || (focusDistanceOnly && !d.sceneCamera))
        return;

    const QPoint devicePos = deviceRatio(event->pos());
    const GfVec2i framebufferSize = widgetSize();
    const GfVec2i pixel(devicePos.x(), framebufferSize[1] - 1 - devicePos.y());
    if (pixel[0] < 0 || pixel[1] < 0 || pixel[0] >= framebufferSize[0] || pixel[1] >= framebufferSize[1])
        return;

    auto* previous = QOpenGLContext::currentContext();
    auto* surface = previous ? previous->surface() : nullptr;
    d.glwidget->makeCurrent();
    const auto restore = qScopeGuard([&]() {
        d.glwidget->doneCurrent();
        if (previous && surface)
            previous->makeCurrent(surface);
    });
    if (QOpenGLContext::currentContext() != d.glwidget->QOpenGLWidget::context())
        return;

    GpuPickResult pick;
    {
        READ_LOCKER(locker, d.context->stageLock(), "stageLock");
        if (!d.stage)
            return;
        pick = d.renderEngine->gpuPickAt(pixel, {});
    }
    if (pick.path.IsEmpty() || !d.selectionTool->isPathMaskedIn(pick.path) || !std::isfinite(pick.depth)
        || pick.depth < 0.0f || pick.depth >= 1.0f)
        return;

    const GfFrustum frustum = viewportCamera().GetFrustum();
    const GfMatrix4d inverseViewProjection
        = (frustum.ComputeViewMatrix() * frustum.ComputeProjectionMatrix()).GetInverse();
    const GfVec4d viewport = widgetViewport();
    if (viewport[2] <= 0.0 || viewport[3] <= 0.0)
        return;

    // Pixel centers in framebuffer coordinates (origin at bottom left).
    const double ndcX = 2.0 * (double(pixel[0]) + 0.5 - viewport[0]) / viewport[2] - 1.0;
    const double ndcY = 2.0 * (double(pixel[1]) + 0.5 - viewport[1]) / viewport[3] - 1.0;
    const double ndcZ = 2.0 * double(pick.depth) - 1.0;
    const GfVec4d world = GfVec4d(ndcX, ndcY, ndcZ, 1.0) * inverseViewProjection;
    if (std::abs(world[3]) <= 1e-12)
        return;
    const GfVec3d hit(world[0] / world[3], world[1] / world[3], world[2] / world[3]);
    if (d.sceneCamera) {
        auto camera = currentCamera();
        const auto forward = frustum.ComputeViewDirection();
        const auto offset = hit - frustum.GetPosition();
        if (focusDistanceOnly) {
            const double depth = GfDot(offset, forward);
            if (!std::isfinite(depth) || depth <= 0.0)
                return;
            camera.SetFocusDistance(static_cast<float>(depth));
        }
        else {
            auto transform = camera.GetTransform();
            transform.SetTranslateOnly(hit - forward * offset.GetLength());
            camera.SetTransform(transform);
            d.sceneOrbitTarget = hit;
        }
        if (d.navigationCamera)
            d.navigationCamera = camera;
        else
            submitCameraEdit(camera);
    }
    else {
        viewCamera()->setFocusPoint(hit);
    }
    d.glwidget->update();
}

void
ViewportWidgetPrivate::dragEnterEvent(QDragEnterEvent* event)
{
    if (!event || !event->mimeData() || !event->mimeData()->hasFormat(mime::material)) {
        if (event)
            event->ignore();
        return;
    }

    event->setDropAction(Qt::CopyAction);
    event->accept();
}

void
ViewportWidgetPrivate::dragMoveEvent(QDragMoveEvent* event)
{
    if (!event || !event->mimeData() || !event->mimeData()->hasFormat(mime::material)) {
        if (event)
            event->ignore();
        return;
    }

    // Windows queries drag-over synchronously. A cold Hydra intersection can
    // stall that handshake. Validate the actual hit once, when dropping.
    if (!d.stage || !d.context || !d.glwidget->isValid()) {
        event->ignore();
        return;
    }

    event->setDropAction(Qt::CopyAction);
    event->accept();
}

void
ViewportWidgetPrivate::dropEvent(QDropEvent* event)
{
    if (!event || !event->mimeData() || !event->mimeData()->hasFormat(mime::material) || !d.context || !d.stage) {
        if (event)
            event->ignore();
        return;
    }

    const QString materialText = QString::fromUtf8(event->mimeData()->data(mime::material)).trimmed();
    const SdfPath materialPath(materialText.toStdString());
    if (materialPath.IsEmpty() || !materialPath.IsAbsolutePath() || !materialPath.IsPrimPath()) {
        event->ignore();
        return;
    }
    {
        READ_LOCKER(locker, d.context->stageLock(), "stageLock");
        if (!d.stage) {
            event->ignore();
            return;
        }

        const UsdPrim materialPrim = d.stage->GetPrimAtPath(materialPath);
        if (!materialPrim || !materialPrim.IsA<UsdShadeMaterial>()) {
            event->ignore();
            return;
        }
    }

    const QPoint dropPosition = event->position().toPoint();
    const SdfPath targetPath = d.selectionTool->pickNearestPath(dropPosition);
    if (targetPath.IsEmpty()) {
        event->ignore();
        return;
    }

    d.context->execute(new Command(assignMaterial({ targetPath }, materialPath)));

    event->setDropAction(Qt::CopyAction);
    event->accept();
    d.glwidget->update();
}

void
ViewportWidgetPrivate::contextMenuEvent(QContextMenuEvent* event)
{
    if (!event || !d.stage || !d.context)
        return;

    if (d.suppressContextMenu || d.sampleToolEnabled) {
        d.suppressContextMenu = false;
        event->accept();
        return;
    }

    const QList<SdfPath> paths = d.selection;

    SdfPath createParentPath = SdfPath::AbsoluteRootPath();
    if (paths.size() == 1)
        createParentPath = paths.first();
    else if (paths.size() > 1)
        createParentPath = paths.first().GetParentPath();

    ContextMenu::exec(d.glwidget, d.context, d.stage, event->globalPos(), paths, d.mask, createParentPath);
    event->accept();
}

void
ViewportWidgetPrivate::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (d.sampleToolEnabled) {
        mousePressEvent(event);
        return;
    }
    if (event->button() == Qt::LeftButton && (event->modifiers() & (Qt::AltModifier | Qt::MetaModifier))) {
        focusEvent(event);
    }
}

void
ViewportWidgetPrivate::mousePressEvent(QMouseEvent* event)
{
    if (!d.stage)
        return;

    d.suppressContextMenu = false;
    if (d.sampleToolEnabled) {
        if (event->button() == Qt::RightButton) {
            d.suppressContextMenu = true;
            d.glwidget->setSampleToolEnabled(false);
        }
        else if (event->button() == Qt::LeftButton) {
            requestColorSample(event->position());
        }
        event->accept();
        return;
    }

    if (event->button() == Qt::LeftButton && viewState() && viewState()->cameraAxisEnabled()
        && !d.auxiliary->axisImage().isNull()) {
        const int margin = qRound(ui()->axisSize(UI::UIScale::Medium) / 9.0);
        const int axisHeight = qRound(d.auxiliary->axisImage().height() / d.auxiliary->axisImage().devicePixelRatio());
        const QPointF local = event->position() - QPointF(margin, d.glwidget->height() - margin - axisHeight);
        const int axis = d.auxiliary->hitTestAxis(local, viewportCamera());
        if (axis >= 0) {
            d.drag = false;
            d.selectionTool->cancel();
            d.mousepos = event->pos();
            // Use the shared camera directly; the stage-up convention is
            // already represented by ViewCamera::cameraUp().
            ViewCamera* camera = viewCamera();
            if (camera) {
                const bool zUp = camera->cameraUp() == ViewCamera::Z;
                ViewCamera::CameraView view;
                switch (axis) {
                case 0: view = ViewCamera::SideView; break;
                case 1: view = zUp ? ViewCamera::FrontView : ViewCamera::TopView; break;
                case 2: view = zUp ? ViewCamera::TopView : ViewCamera::FrontView; break;
                default: return;
                }
                viewState()->setCameraView(view);
            }
            event->accept();
            return;
        }
    }

    if (event->button() == Qt::MiddleButton) {
        d.cameraScrollTimer.stop();
        d.drag = true;
        d.selectionTool->cancel();
        d.transform->endDrag();
        viewCamera()->setCameraMode(ViewCamera::Truck);
    }
    else if (event->button() == Qt::LeftButton) {
        // Shift at press starts a Move copy gesture. Other tools keep Shift snapping.
        d.transform->setSnap(bool(event->modifiers() & Qt::ShiftModifier));
        // Navigation modifiers take precedence even over a gizmo handle.
        if (event->modifiers() & (Qt::AltModifier | Qt::MetaModifier)) {
            d.cameraScrollTimer.stop();
            d.drag = true;
            d.selectionTool->cancel();
            d.transform->endDrag();
            viewCamera()->setCameraMode(ViewCamera::Tumble);
        }
        else if (d.transform->beginDrag(event->position(), bool(event->modifiers() & Qt::ShiftModifier))) {
            d.drag = false;
            d.selectionTool->cancel();
            d.glwidget->setFocus(Qt::MouseFocusReason);
        }
        else {
            d.drag = false;
            d.selectionTool->begin(event->pos());
        }
    }
    else if (event->modifiers() & (Qt::AltModifier | Qt::MetaModifier)) {
        d.cameraScrollTimer.stop();
        d.drag = true;
        d.selectionTool->cancel();
        d.transform->endDrag();
        if (event->button() == Qt::RightButton)
            viewCamera()->setCameraMode(ViewCamera::Zoom);
    }
    else if (event->button() == Qt::RightButton) {
        // Plain right mouse is reserved for the context menu. It must not
        // behave like a viewport click, start a sweep, or alter selection.
        d.drag = false;
        d.selectionTool->cancel();
        d.transform->endDrag();
    }
    d.mousepos = event->pos();
}

void
ViewportWidgetPrivate::mouseMoveEvent(QMouseEvent* event)
{
    if (!d.stage)
        return;

    if (d.sampleToolEnabled) {
        if (event->buttons() & Qt::LeftButton)
            requestColorSample(event->position());
        event->accept();
        return;
    }

    const QPoint pos = event->pos();
    if (d.drag) {
        QPoint delta = deviceRatio(pos) - deviceRatio(d.mousepos);
        if (viewCamera()->cameraMode() == ViewCamera::Truck) {
            navigateCamera(ViewCamera::Truck, -delta.x(), delta.y());
        }
        else if (viewCamera()->cameraMode() == ViewCamera::Tumble) {
            if (!delta.isNull())
                navigateCamera(ViewCamera::Tumble, 0.25 * delta.x(), 0.25 * delta.y());
        }
        else if (viewCamera()->cameraMode() == ViewCamera::Zoom) {
            double factor = -.002 * (delta.x() + delta.y());
            navigateCamera(ViewCamera::Zoom, 1 + factor);
        }
        d.glwidget->update();
    }
    else if (d.transform->dragging()) {
        const Qt::KeyboardModifiers mouseMods = event->modifiers();
        d.transform->setSnap(bool(mouseMods & Qt::ShiftModifier));
        d.transform->updateDrag(event->position());
    }
    else if (d.selectionTool->active()) {
        d.selectionTool->update(event->pos());
    }
    else {
        d.transform->updateHover(event->position());
    }
    d.mousepos = event->pos();
}

void
ViewportWidgetPrivate::mouseReleaseEvent(QMouseEvent* event)
{
    if (!d.stage)
        return;

    if (d.sampleToolEnabled) {
        if (event->button() == Qt::LeftButton)
            requestColorSample(event->position());
        event->accept();
        return;
    }

    if (d.drag) {
        d.suppressContextMenu = event->button() == Qt::RightButton;
        d.drag = false;
        finishCameraNavigation();
        viewCamera()->setCameraMode(ViewCamera::None);
        d.glwidget->update();
    }
    else if (d.transform->dragging()) {
        d.transform->setSnap(bool(event->modifiers() & Qt::ShiftModifier));
        d.transform->updateDrag(event->position());
        d.transform->endDrag();
    }
    else if (d.selectionTool->active()) {
        d.selectionTool->end(event);
    }
}

bool
ViewportWidgetPrivate::eventFilter(QObject* object, QEvent* event)
{
    if (object == d.glwidget && event && (event->type() == QEvent::Show || event->type() == QEvent::WinIdChange))
        watchDisplay();
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    if ((object == d.glwidget || object == d.displayWindow) && event && event->type() == QEvent::DevicePixelRatioChange)
        d.displayRefreshTimer.start();
#endif
    if (object == d.glwidget && event && event->type() == QEvent::Resize && d.overlay) {
        d.overlay->setGeometry(d.glwidget->rect());
        d.overlay->raise();
        if (auto* camera = viewCamera())
            camera->setViewportAspectRatio(widgetAspectRatio());
    }
    if (object == d.glwidget && event && event->type() == QEvent::ToolTip && viewState()) {
        const auto* help = static_cast<QHelpEvent*>(event);
        if (d.cameraStatsRect.contains(help->pos())) {
            QStringList lines;
            if (viewState()->cameraNameEnabled())
                lines << cameraNameLabel(true);
            lines << cameraSettingsLabels();
            if (!lines.isEmpty()) {
                QToolTip::showText(help->globalPos(), lines.join(QLatin1Char('\n')), d.glwidget, d.cameraStatsRect);
                return true;
            }
        }
    }

    if (event && d.transform->dragging()
        && (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease
            || event->type() == QEvent::ShortcutOverride)) {
        auto* keyEvent = static_cast<QKeyEvent*>(event);
        if ((event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease)
            && keyEvent->key() == Qt::Key_Shift && !keyEvent->isAutoRepeat()) {
            d.transform->setSnap(event->type() == QEvent::KeyPress);
            d.transform->updateDrag(QPointF(d.mousepos));
        }
    }
#ifdef Q_OS_MAC
    if (object == d.glwidget && event && event->type() == QEvent::NativeGesture) {
        auto* gesture = static_cast<QNativeGestureEvent*>(event);

        if (gesture->gestureType() == Qt::ZoomNativeGesture) {
            if (!viewCamera())
                return false;

            // macOS trackpad pinch:
            // pinch inward  -> zoom out
            // pinch outward -> zoom in
            const double delta = std::clamp(gesture->value(), -0.5, 0.5);
            navigateCamera(ViewCamera::Zoom, 1.0 - delta);

            event->accept();
            d.glwidget->update();
            return true;
        }
    }
#else
    Q_UNUSED(object);
    Q_UNUSED(event);
#endif

    return QObject::eventFilter(object, event);
}

void
ViewportWidgetPrivate::wheelEvent(QWheelEvent* event)
{
    if (!event || !viewCamera())
        return;

    const QPoint pixelDelta = event->pixelDelta();
    const QPoint angleDelta = event->angleDelta();

    const QPointingDevice* device = event->pointingDevice();
    const bool isTrackpad = device && device->type() == QInputDevice::DeviceType::TouchPad;

    if (isTrackpad && !pixelDelta.isNull()) {
        if (event->modifiers() & Qt::ShiftModifier) {
            const double delta = static_cast<double>(pixelDelta.y()) / 300.0;
            const double clamped = std::clamp(delta, -0.5, 0.5);
            navigateCamera(ViewCamera::Zoom, 1.0 - clamped);
        }
        else {
            navigateCamera(ViewCamera::Truck, -static_cast<double>(pixelDelta.x()), pixelDelta.y());
        }

        event->accept();
        d.glwidget->update();
        return;
    }

    QPoint zoomDelta = angleDelta;
    double scale = 1000.0;

    if (zoomDelta.isNull() && !pixelDelta.isNull()) {
        zoomDelta = pixelDelta;
        scale = 300.0;
    }

    if (zoomDelta.isNull()) {
        event->ignore();
        return;
    }

    const double delta = static_cast<double>(zoomDelta.y()) / scale;
    const double clamped = std::clamp(delta, -0.5, 0.5);
    navigateCamera(ViewCamera::Zoom, 1.0 - clamped);

    event->accept();
    d.glwidget->update();
}

void
ViewportWidgetPrivate::updateStage(UsdStageRefPtr stage)
{
    SignalGuard::Scope guard(this);
    const bool replacing = d.stage != stage;
    if (replacing) {
        d.materialStatusPaintTimer.stop();
        d.hasPresentedStage = false;
        d.showingMaterialStatus = false;
        d.renderPerformanceMs = 0.0;
        resetFrameRate();
    }
    d.stage = stage;
    {
        READ_LOCKER(locker, d.context->stageLock(), "stageLock");
        d.cameraMetersPerUnit = stage ? UsdGeomGetStageMetersPerUnit(stage) : 0.01;
        updateRenderSettingsWarning();
    }
    d.guides->invalidate();
    d.sceneTotalsDirty = true;
    d.cachedSceneTotals = {};
    d.cachedSelectedTotals = {};
    d.selectedTotalsDirty = true;
    d.selectionTool->reset();
    d.selectionTool->invalidateVisibleSelection();
    d.transform->invalidate();
    d.visibleCapture.clear();
    d.visibleCaptureSet.clear();
    if (d.renderEngine)
        d.renderEngine->setStage(stage);
    if (replacing)
        refreshSceneCamera();

    ensureAuxiliaryMaterials();
    if (viewState() && viewState()->sceneStatsEnabled()) {
        updateSceneStats();
    }
    if (viewState() && viewState()->performanceStatsEnabled())
        updatePerformanceStats();

    updateAuxiliaryGrid();
    d.glwidget->update();
    updateAxis();
}

void
ViewportWidgetPrivate::updateAuxiliary(UsdStageRefPtr auxiliary)
{
    SignalGuard::Scope guard(this);
    if (auxiliary == d.auxiliary->stage())
        return;

    d.auxiliary->setStage(auxiliary);
    d.transform->auxiliaryChanged();
    d.transform->invalidate();
    ensureAuxiliaryMaterials();
    updateAuxiliaryGrid();
    if (d.renderEngine)
        d.renderEngine->setAuxiliaryStage(auxiliary);

    d.glwidget->update();
}

void
ViewportWidgetPrivate::updateStageUp(const TfToken& upAxis)
{
    const TfToken normalizedAxis = (upAxis == UsdGeomTokens->z) ? UsdGeomTokens->z : UsdGeomTokens->y;
    if (d.auxiliary->upAxis() == normalizedAxis)
        return;

    d.auxiliary->setUpAxis(normalizedAxis);
    updateAuxiliaryGrid();
    if (d.renderEngine)
        d.renderEngine->refreshAuxiliaryStage();

    d.glwidget->update();
}

GfBBox3d
ViewportWidgetPrivate::sceneBounds() const
{
    if (!d.context || !d.stage)
        return {};
    READ_LOCKER(locker, d.context->stageLock(), "stageLock");
    bbox::CacheGuard cache(bbox::CacheGuard::Purposes::Geometry, timeCode());
    if (d.mask.isEmpty())
        return cache.ComputeWorldBound(d.stage->GetPseudoRoot());
    GfBBox3d result;
    for (const auto& path : d.mask)
        result = GfBBox3d::Combine(result, cache.ComputeWorldBound(d.stage->GetPrimAtPath(path)));
    return result;
}

void
ViewportWidgetPrivate::updateBoundingBox(const GfBBox3d& bbox)
{
    SignalGuard::Scope guard(this);
    d.bbox = bbox;
    if (viewCamera())
        viewCamera()->setSceneRange(bbox.ComputeAlignedRange());
    d.glwidget->update();
}

void
ViewportWidgetPrivate::updateMask(const QList<SdfPath>& paths)
{
    SignalGuard::Scope guard(this);
    if (d.transform->dragging())
        d.transform->endDrag();
    d.transform->invalidate();
    d.transform->clearHover();
    d.mask = paths;
    d.selectionTool->invalidateVisibleSelection();

    if (d.renderEngine) {
        d.renderEngine->setMask(d.mask);
        d.renderEngine->setSelected(cachedVisibleSelection());
    }

    d.glwidget->update();
}

void
ViewportWidgetPrivate::updatePrims(const NoticeBatch& batch)
{
    if (d.stage && std::any_of(batch.entries.begin(), batch.entries.end(), [](const NoticeEntry& entry) {
            return entry.path.IsAbsoluteRootPath();
        })) {
        READ_LOCKER(locker, d.context->stageLock(), "stageLock");
        d.cameraMetersPerUnit = UsdGeomGetStageMetersPerUnit(d.stage);
    }
    if (d.stage
        && (batch.entries.isEmpty()
            || std::any_of(batch.entries.begin(), batch.entries.end(),
                           [](const NoticeEntry& entry) { return !entry.path.IsPropertyPath(); }))) {
        READ_LOCKER(locker, d.context->stageLock(), "stageLock");
        updateRenderSettingsWarning();
        updateOverlay();
    }
    if (d.sceneCamera)
        refreshSceneCamera();
    if (batch.entries.isEmpty())
        d.guides->invalidate();
    for (const auto& entry : batch.entries) {
        if ((!entry.changedInfoOnly && !entry.path.IsPropertyPath())
            || std::find(entry.changedFields.begin(), entry.changedFields.end(), TfToken("typeName"))
                   != entry.changedFields.end()
            || std::find(entry.changedFields.begin(), entry.changedFields.end(), TfToken("apiSchemas"))
                   != entry.changedFields.end()) {
            d.guides->invalidate();
            break;
        }
    }
    // Counts depend on topology/composition, not the transform stack. Preserve
    // totals for ordinary drag updates; any unknown change remains conservative.
    const bool countsChanged = !notice::onlyTransformProperties(batch);
    d.sceneTotalsDirty = d.sceneTotalsDirty || countsChanged;
    d.selectedTotalsDirty = d.selectedTotalsDirty || countsChanged;
    d.selectionTool->invalidateVisibleSelection();
    d.selectionTool->invalidateStage();
    {
        SignalGuard::Scope guard(this);
        if (d.renderEngine)
            d.renderEngine->updatePrims(batch);
    }

    // A transform changed outside the active gizmo operation (for example Undo
    // or Redo), so the cached manipulation pivot may no longer match the stage.
    // Keep it stable while flushing this gizmo's own deferred notices to avoid
    // recomputing the lead object's pivot midway through an interactive edit.
    const bool invalidatePivot = !d.transform->dragging() && !d.transform->deferringUpdates();
    if (invalidatePivot) {
        d.transform->invalidate();
    }

    if (viewState() && viewState()->sceneStatsEnabled()) {
        updateSceneStats();
    }
    d.glwidget->update();
}

QList<SdfPath>
ViewportWidgetPrivate::capturePaths(bool accumulate)
{
    QElapsedTimer timer;
    timer.start();

    if (!d.stage || !d.renderEngine)
        return {};

#ifdef WIN32
    glDepthMask(GL_TRUE);
#endif

    // Visible capture shares the Stageviz scene-ID pass used by selection
    // outlines. RenderEngine performs a tiled high-coverage primId scan and
    // returns the unique front-most document prim paths from the current view.
    QList<SdfPath> captured;
    {
        READ_LOCKER(locker, d.context->stageLock(), "stageLock");
        captured = d.renderEngine->captureVisiblePaths(4);
    }

    bool changed = false;
    if (accumulate) {
        for (const SdfPath& path : captured) {
            if (!d.visibleCaptureSet.contains(path)) {
                d.visibleCaptureSet.insert(path);
                d.visibleCapture.append(path);
                changed = true;
            }
        }
    }

    if (changed && viewState() && viewState()->sceneStatsEnabled())
        updateSceneStats();

    if (changed)
        d.glwidget->update();

    Q_EMIT d.glwidget->captureReady(timer.elapsed());
    return accumulate ? d.visibleCapture : captured;
}

void
ViewportWidgetPrivate::clearVisibleCapture()
{
    if (d.visibleCapture.isEmpty())
        return;

    d.visibleCapture.clear();
    d.visibleCaptureSet.clear();
    if (viewState() && viewState()->sceneStatsEnabled())
        updateSceneStats();
    d.glwidget->update();
}

void
ViewportWidgetPrivate::navigationIdle()
{
    d.navigating = false;
    if (d.glwidget) {
        d.glwidget->setProperty("interactiveNavigation", false);
        d.glwidget->update();
    }
}

void
ViewportWidgetPrivate::updateCamera(const GfCamera& camera)
{
    // Scene population changes update automatic clipping without moving the
    // camera. Do not pause material preparation for the navigation debounce
    // when only that clipping range changed.
    if (d.lastCamera)
        d.lastCamera->SetClippingRange(camera.GetClippingRange());
    if (!d.lastCamera || *d.lastCamera != camera) {
        d.navigating = true;
        d.navigationTimer.start();
    }
    d.lastCamera = camera;
    d.glwidget->setProperty("interactiveNavigation", d.navigating);
    d.selectionTool->resetPickCycle();
    d.glwidget->update();
    updateAxis();
}

void
ViewportWidgetPrivate::updateSelection(const QList<SdfPath>& paths)
{
    PerfScope perfScope("ui.viewport_selection");
    {
        SignalGuard::Scope guard(this);
        d.selection = paths;
        d.selectedTotalsDirty = true;
        d.selectionTool->invalidateVisibleSelection();
    }
    // The guard blocks signals on the GL widget. Notify the transform after
    // it has been released so the gizmo panel receives the refreshed TRS for
    // the new selection as well as the selection-state notifications below.
    d.transform->selectionChanged(paths.isEmpty());
    Q_EMIT d.glwidget->transformStateChanged();
    Q_EMIT d.glwidget->transformSelectionChanged();

    if (d.renderEngine) {
        const QList<SdfPath>& visible = cachedVisibleSelection();
        d.renderEngine->setSelected(visible);
    }
    d.glwidget->update();
    if (viewState() && viewState()->sceneStatsEnabled()) {
        QTimer::singleShot(16, this, [this]() {
            if (!viewState() || !viewState()->sceneStatsEnabled())
                return;
            updateSceneStats();
            d.glwidget->update();
        });
    }
}

void
ViewportWidgetPrivate::updateRenderEngineSettings()
{
    if (!d.renderEngine)
        return;

    ViewState* state = viewState();
    if (!state)
        return;

    RenderEngine::Settings settings = d.renderEngine->settings();
    settings.timeCode = d.timeCode;
    settings.clearColor = state->backgroundColor().isValid() ? state->backgroundColor() : QColor(Qt::black);
    settings.aov = QStringToTfToken(state->rendererAov().isEmpty() ? QStringLiteral("color") : state->rendererAov());
    settings.drawMode = state->renderMode() == ViewState::Wireframe ? UsdImagingGLDrawMode::DRAW_WIREFRAME_ON_SURFACE
                                                                    : UsdImagingGLDrawMode::DRAW_SHADED_SMOOTH;
    switch (state->complexityLevel()) {
    case ViewState::Low: settings.complexity = 1.0; break;
    case ViewState::Medium: settings.complexity = 1.1; break;
    case ViewState::High: settings.complexity = 1.2; break;
    case ViewState::VeryHigh: settings.complexity = 1.3; break;
    }

    switch (state->doubleSidedMode()) {
    case ViewState::Primitive: settings.doubleSidedMode = RenderEngine::DoubleSidedMode::Primitive; break;
    case ViewState::SingleSided: settings.doubleSidedMode = RenderEngine::DoubleSidedMode::SingleSided; break;
    case ViewState::DoubleSided:
    default: settings.doubleSidedMode = RenderEngine::DoubleSidedMode::DoubleSided; break;
    }

    switch (state->materialMode()) {
    case ViewState::Clay: settings.materialMode = RenderEngine::MaterialMode::Clay; break;
    case ViewState::Override: settings.materialMode = RenderEngine::MaterialMode::Override; break;
    case ViewState::All:
    default: settings.materialMode = RenderEngine::MaterialMode::Scene; break;
    }

    settings.overrideMaterial = state->overrideMaterial();
    settings.sceneLightsEnabled = state->sceneLightsEnabled();
    settings.sceneMaterialsEnabled = state->sceneMaterialsEnabled();
    settings.showGuides = state->showGuides();
    settings.showProxy = state->showProxy();
    settings.showRender = state->showRender();
    settings.materialPurpose = state->materialPurpose();
    settings.defaultCameraLightEnabled = state->defaultCameraLightEnabled();
    settings.defaultDomeLightEnabled = state->defaultDomeLightEnabled();
    settings.domeLightTexture = state->domeLightTexture();
    settings.domeLightCameraVisibility = state->domeLightCameraVisibility();
    // Copy the canonical AO state as one unit so renderer defaults and viewport
    // controls cannot drift apart as new look controls are added.
    settings.ambientOcclusion = state->ambientOcclusionSettings();
    settings.colorManagement = colorManagementSettings();
    settings.defaultAmbient = d.defaultAmbient;
    settings.defaultSpecular = d.defaultSpecular;
    settings.defaultShininess = d.defaultShininess;
    d.renderEngine->setSettings(settings);
}

ColorManagementSettings
ViewportWidgetPrivate::colorManagementSettings()
{
    const auto* state = viewState();
    if (!state)
        return {};

    auto settings = state->colorManagementSettings();
    if (d.stage && state->cameraSettingsEnabled())
        settings.cameraExposure = d.sceneCameraExposure;
    return settings;
}

void
ViewportWidgetPrivate::updateDisplayBackground()
{
    const auto* state = viewState();
    if (!state)
        return;

    const QColor color = state->backgroundColor().isValid() ? state->backgroundColor() : QColor(Qt::black);
    auto settings = colorManagementSettings();
    if (d.stage && d.renderEngine)
        settings.renderingSpace = d.renderEngine->renderingSpace();
    if (color == d.backgroundInput && settings == d.backgroundSettings)
        return;

    d.backgroundInput = color;
    d.backgroundSettings = settings;
    const auto display = displayColorFromSrgb(color, settings);
    const auto next = display.isValid() ? display : color;
    if (next != d.displayBackground) {
        d.displayBackground = next;
        Q_EMIT d.glwidget->displayBackgroundChanged(next);
    }
}

bool
ViewportWidgetPrivate::projectWorldToScreen(const GfVec3d& world, QPointF& screen)
{
    return projectToScreen(world, screen, true);
}

bool
ViewportWidgetPrivate::projectGuideToScreen(const GfVec3d& world, QPointF& screen)
{
    return projectToScreen(world, screen, false);
}

bool
ViewportWidgetPrivate::projectToScreen(const GfVec3d& world, QPointF& screen, bool clipToCamera)
{
    if (!d.context || !viewCamera())
        return false;

    const GfCamera camera = viewportCamera();
    const GfFrustum frustum = camera.GetFrustum();
    const GfMatrix4d view = frustum.ComputeViewMatrix();
    const GfMatrix4d projection = frustum.ComputeProjectionMatrix();
    const GfVec3d cameraPoint = view.Transform(world);

    // GfCamera looks down -Z. Editor guides stay visible beyond render clipping.
    const double depth = -cameraPoint[2];
    const GfRange1f clippingRange = camera.GetClippingRange();
    const double nearClip = clipToCamera && camera.GetProjection() == GfCamera::Orthographic
                                ? static_cast<double>(clippingRange.GetMin())
                            : clipToCamera ? std::max(1e-8, static_cast<double>(clippingRange.GetMin()))
                                           : 1e-8;
    const double farClip = clippingRange.GetMax();

    if (!std::isfinite(depth) || depth <= nearClip)
        return false;

    if (clipToCamera && std::isfinite(farClip) && farClip > nearClip && depth >= farClip)
        return false;

    const GfVec3d ndc = projection.Transform(cameraPoint);
    if (!std::isfinite(ndc[0]) || !std::isfinite(ndc[1]) || !std::isfinite(ndc[2]))
        return false;

    const QRectF gate = cameraGateRect();
    screen.setX(gate.left() + (ndc[0] * 0.5 + 0.5) * gate.width());
    screen.setY(gate.top() + (1.0 - (ndc[1] * 0.5 + 0.5)) * gate.height());

    return std::isfinite(screen.x()) && std::isfinite(screen.y());
}

QPoint
ViewportWidgetPrivate::deviceRatio(QPoint value) const
{
    return QPoint(deviceRatio(value.x()), deviceRatio(value.y()));
}

double
ViewportWidgetPrivate::deviceRatio(double value) const
{
    return value * d.glwidget->devicePixelRatio();
}

double
ViewportWidgetPrivate::widgetAspectRatio() const
{
    GfVec2i size = widgetSize();
    double width = static_cast<double>(size[0]);
    double height = static_cast<double>(size[1]);
    return width / std::max(1.0, height);
}

GfVec2i
ViewportWidgetPrivate::widgetSize() const
{
    int w = deviceRatio(d.glwidget->width());
    int h = deviceRatio(d.glwidget->height());
    return GfVec2i(w, h);
}

static QRectF
fitAspect(const QRectF& rect, double aspect)
{
    if (!std::isfinite(aspect) || aspect <= 0.0 || rect.isEmpty())
        return rect;

    const double widgetAspect = rect.width() / rect.height();
    if (std::abs(widgetAspect - aspect) < 1e-8)
        return rect;

    if (widgetAspect > aspect) {
        const double width = rect.height() * aspect;
        return QRectF(rect.center().x() - width * 0.5, rect.top(), width, rect.height());
    }

    const double height = rect.width() / aspect;
    return QRectF(rect.left(), rect.center().y() - height * 0.5, rect.width(), height);
}

QRectF
ViewportWidgetPrivate::cameraGateRect()
{
    const QRectF rect = d.glwidget->rect();
    return rect;
}

QRectF
ViewportWidgetPrivate::framingRect()
{
    const QRectF rect = cameraGateRect();
    const QRectF gate = d.sceneCamera ? fitAspect(rect, currentCamera().GetAspectRatio()) : rect;
    return viewCamera() && viewCamera()->aspectRatioLocked() ? fitAspect(gate, viewCamera()->aspectRatio()) : gate;
}

GfVec4d
ViewportWidgetPrivate::widgetViewport()
{
    const auto size = widgetSize();
    return GfVec4d(0, 0, size[0], size[1]);
}

void
ViewportWidgetPrivate::drawLetterbox(QPainter& painter)
{
    const QRectF gate = framingRect();
    const QRectF widgetRect = d.glwidget->rect();
    if (gate == widgetRect)
        return;

    painter.save();
    painter.setPen(Qt::NoPen);

    if (viewCamera()->letterboxEnabled()) {
        const int alpha = qRound(std::clamp(viewCamera()->letterboxOpacity(), 0.0, 1.0) * 255.0);
        painter.setBrush(QColor(0, 0, 0, alpha));

        if (gate.left() > widgetRect.left())
            painter.drawRect(
                QRectF(widgetRect.left(), widgetRect.top(), gate.left() - widgetRect.left(), widgetRect.height()));
        if (gate.right() < widgetRect.right())
            painter.drawRect(
                QRectF(gate.right(), widgetRect.top(), widgetRect.right() - gate.right(), widgetRect.height()));
        if (gate.top() > widgetRect.top())
            painter.drawRect(QRectF(gate.left(), widgetRect.top(), gate.width(), gate.top() - widgetRect.top()));
        if (gate.bottom() < widgetRect.bottom())
            painter.drawRect(QRectF(gate.left(), gate.bottom(), gate.width(), widgetRect.bottom() - gate.bottom()));
    }

    // Inset the frame so all four edges stay visible at the widget boundary.
    constexpr qreal guideInset = 3.0;
    constexpr qreal guideWidth = 1.5;
    const QRectF guideRect = gate.adjusted(guideInset, guideInset, -guideInset, -guideInset);

    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(ui()->color(UI::ColorRole::Guide), guideWidth));
    painter.drawRect(guideRect);
    painter.restore();
}

void
ViewportWidgetPrivate::drawBorder(QPainter& painter)
{
    const int w = 1;
    painter.setPen(QPen(ui()->color(UI::ColorRole::Border), w));
    painter.setBrush(Qt::NoBrush);
    QRect r = d.glwidget->rect().adjusted(w / 1, w / 1, -w / 1, -w / 1);
    painter.drawRect(r);
}

void
ViewportWidgetPrivate::watchDisplay()
{
    auto* window = d.glwidget->window()->windowHandle();
    if (d.displayWindow == window)
        return;
    if (d.displayWindow)
        disconnect(d.displayWindow, &QWindow::screenChanged, this, &ViewportWidgetPrivate::watchScreen);
    d.displayWindow = window;
    if (window)
        connect(window, &QWindow::screenChanged, this, &ViewportWidgetPrivate::watchScreen);
    watchScreen(window ? window->screen() : nullptr);
}

void
ViewportWidgetPrivate::watchScreen(QScreen* screen)
{
    disconnect(d.screenDpiConnection);
    if (screen)
        d.screenDpiConnection = connect(screen, &QScreen::logicalDotsPerInchChanged, this,
                                        [this] { d.displayRefreshTimer.start(); });
    d.displayRefreshTimer.start();
}

void
ViewportWidgetPrivate::refreshDisplay()
{
    if (auto* state = viewState()) {
        if (state->sceneStatsEnabled())
            updateSceneStats();
        if (state->performanceStatsEnabled())
            updatePerformanceStats();
        if (state->cameraAxisEnabled())
            updateAxis();
    }
    updateOverlay();
    d.glwidget->update();
}

void
ViewportWidgetPrivate::updateSceneStats()
{
    PerfScope perfScope("ui.scene_statistics");
    auto accumulate = [&](const UsdPrim& prim, ViewportSceneCounts& s) {
        if (!prim.IsActive() || !prim.IsLoaded())
            return;
        s.prims++;

        if (prim.IsA<UsdGeomXform>())
            s.xforms++;
        if (prim.IsA<UsdShadeMaterial>())
            s.materials++;

        if (prim.IsA<UsdGeomMesh>()) {
            s.meshes++;
            UsdGeomMesh mesh(prim);
            VtArray<GfVec3f> points;
            mesh.GetPointsAttr().Get(&points);
            s.vertices += points.size();
            VtArray<int> faceCounts;
            mesh.GetFaceVertexCountsAttr().Get(&faceCounts);
            s.faces += faceCounts.size();
            VtArray<GfVec3f> meshNormals;
            UsdGeomPrimvarsAPI pvAPI(prim);
            UsdGeomPrimvar normalsPv = pvAPI.GetPrimvar(TfToken("normals"));

            bool hasNormals = false;
            if (normalsPv && normalsPv.HasValue()) {
                normalsPv.Get(&meshNormals);
                hasNormals = true;
            }
            if (!hasNormals) {
                mesh.GetNormalsAttr().Get(&meshNormals);
            }
            s.normals += meshNormals.size();
        }
        if (prim.HasPayload())
            s.payloads++;

        if (prim.IsInstanceable())
            s.instances++;
    };
    ViewportSceneCounts selected = d.cachedSelectedTotals;
    if (d.stage) {
        READ_LOCKER(locker, d.context->stageLock(), "stageLock");
        if (d.sceneTotalsDirty) {
            ViewportSceneCounts totals;
            for (const UsdPrim& prim : d.stage->Traverse(UsdTraverseInstanceProxies())) {
                accumulate(prim, totals);
            }
            d.cachedSceneTotals = totals;
            d.sceneTotalsDirty = false;
        }
        if (d.selectedTotalsDirty) {
            selected = {};
            const QList<SdfPath> roots = path::sortedRootPaths(d.selection);
            for (const SdfPath& path : roots) {
                UsdPrim root = d.stage->GetPrimAtPath(path);
                if (!root)
                    continue;

                for (const UsdPrim& prim : UsdPrimRange(root, UsdTraverseInstanceProxies())) {
                    accumulate(prim, selected);
                }
            }
        }
    }
    d.cachedSelectedTotals = selected;
    d.selectedTotalsDirty = false;
    const ViewportSceneCounts& total = d.cachedSceneTotals;
    QLocale locale = QLocale::system();
    auto fmt = [&](size_t v) { return locale.toString((qlonglong)v); };
    const bool hasSelection = !d.selection.isEmpty();
    auto fmtPair = [&](size_t totalValue, size_t selectedValue) {
        if (hasSelection && selectedValue > 0)
            return QString("%1 (%2)").arg(fmt(totalValue), fmt(selectedValue));

        return fmt(totalValue);
    };

    struct Row {
        QString label;
        QString value;
    };
    QVector<Row> rows { { "Prims", fmtPair(total.prims, selected.prims) },
                        { "Meshes", fmtPair(total.meshes, selected.meshes) },
                        { "Materials", fmtPair(total.materials, selected.materials) },
                        { "Xforms", fmtPair(total.xforms, selected.xforms) },
                        { "Payloads", fmtPair(total.payloads, selected.payloads) },
                        { "Instances", fmtPair(total.instances, selected.instances) },
                        { "Vertices", fmtPair(total.vertices, selected.vertices) },
                        { "Normals", fmtPair(total.normals, selected.normals) },
                        { "Faces", fmtPair(total.faces, selected.faces) } };
    if (!d.visibleCapture.isEmpty()) {
        rows.append({ "Captures", fmt(d.visibleCapture.size()) });
    }
    double dpr = d.glwidget->devicePixelRatioF();
    QFont font = d.glwidget->font();
    font.setPixelSize(ui()->fontSize(UI::UIScale::Small));
    font.setLetterSpacing(QFont::AbsoluteSpacing, 0.5);

    QFontMetrics fm(font);
    int rowHeight = fm.lineSpacing() + 2;
    int marginLeft = 18;
    int marginTop = 16;
    int columnSpacing = 20;
    int labelWidth = 0;
    int valueWidth = 0;
    for (const auto& r : rows) {
        labelWidth = std::max(labelWidth, fm.horizontalAdvance(r.label));
        valueWidth = std::max(valueWidth, fm.horizontalAdvance(r.value));
    }
    qsizetype width = labelWidth + columnSpacing + valueWidth + marginLeft;
    qsizetype height = rows.size() * rowHeight + marginTop;
    d.sceneStats = QImage(qRound(width * dpr), qRound(height * dpr), QImage::Format_ARGB32_Premultiplied);
    d.sceneStats.setDevicePixelRatio(dpr);
    d.sceneStats.fill(Qt::transparent);
    QPainter p(&d.sceneStats);
    p.setRenderHint(QPainter::TextAntialiasing);
    p.setFont(font);
    QColor textColor;
    if (d.stage) {
        textColor = ui()->color(UI::ColorRole::Text, UI::UIState::Normal);
    }
    else {
        textColor = ui()->color(UI::ColorRole::Text, UI::UIState::Disabled);
    }
    const QColor shadowColor(0, 0, 0, 160);
    int y = marginTop + fm.ascent();
    int labelX = marginLeft;
    int valueX = marginLeft + labelWidth + columnSpacing;
    for (const auto& r : rows) {
        p.setPen(shadowColor);
        p.drawText(labelX + 1, y + 1, r.label);
        p.drawText(valueX + 1, y + 1, r.value);
        p.setPen(textColor);
        p.drawText(labelX, y, r.label);
        p.drawText(valueX, y, r.value);
        y += rowHeight;
    }
}

void
ViewportWidgetPrivate::updatePerformanceStats()
{
    const bool hasEngine = d.renderEngine && d.renderEngine->isInitialized() && d.stage;
    VtDictionary stats;

    if (d.renderEngine)
        stats = d.renderEngine->renderStats();

    auto fmtMB = [](uint64_t bytes) {
        return QString::number(static_cast<double>(bytes) / (1024.0 * 1024.0), 'f', 2) + " MB";
    };
    auto statBytes = [&](const TfToken& key, uint64_t& bytes) -> bool {
        bytes = 0;
        const auto it = stats.find(key);
        if (it == stats.end())
            return false;
        const VtValue& value = it->second;
        if (value.IsHolding<unsigned long>()) {
            bytes = static_cast<uint64_t>(value.UncheckedGet<unsigned long>());
            return true;
        }
        if (value.IsHolding<unsigned long long>()) {
            bytes = static_cast<uint64_t>(value.UncheckedGet<unsigned long long>());
            return true;
        }
        if (value.IsHolding<unsigned int>()) {
            bytes = static_cast<uint64_t>(value.UncheckedGet<unsigned int>());
            return true;
        }
        if (value.IsHolding<unsigned short>()) {
            bytes = static_cast<uint64_t>(value.UncheckedGet<unsigned short>());
            return true;
        }
        if (value.IsHolding<long>()) {
            const long v = value.UncheckedGet<long>();
            if (v >= 0) {
                bytes = static_cast<uint64_t>(v);
                return true;
            }
            return false;
        }
        if (value.IsHolding<long long>()) {
            const long long v = value.UncheckedGet<long long>();
            if (v >= 0) {
                bytes = static_cast<uint64_t>(v);
                return true;
            }
            return false;
        }
        if (value.IsHolding<int>()) {
            const int v = value.UncheckedGet<int>();
            if (v >= 0) {
                bytes = static_cast<uint64_t>(v);
                return true;
            }
            return false;
        }
        if (value.IsHolding<short>()) {
            const short v = value.UncheckedGet<short>();
            if (v >= 0) {
                bytes = static_cast<uint64_t>(v);
                return true;
            }
            return false;
        }
        return false;
    };
    struct Row {
        QString label;
        QString value;
    };
    QVector<Row> rows;
    if (d.renderEngine && !d.renderEngine->hgiApiName().isEmpty())
        rows.append({ "Hgi", d.renderEngine->hgiApiName() });
    else
        rows.append({ "Hgi", QStringLiteral("-") });
    QString renderTiming = QStringLiteral("-");
    QString renderFps = QStringLiteral("-");
    if (hasEngine && d.renderPerformanceMs > 0.0)
        renderTiming = QString::number(d.renderPerformanceMs, 'f', 2) + " ms";
    const auto& frames = d.framePresentations;
    if (hasEngine && frames.size() > 1 && frames.back() > frames.front()) {
        const double fps = (frames.size() - 1) * 1e9 / (frames.back() - frames.front());
        renderFps = QString::number(fps, 'f', 2);
    }
    rows.append({ "Render", renderTiming });
    rows.append({ "FPS", renderFps });
    if (hasEngine) {
        uint64_t bytes = 0;
        if (statBytes(TfToken("gpuMemoryUsed"), bytes)) {
            rows.append({ "GPU mem", fmtMB(bytes) });
        }
        if (statBytes(TfToken("primvar"), bytes)) {
            rows.append({ "primvar", fmtMB(bytes) });
        }
        if (statBytes(TfToken("topology"), bytes)) {
            rows.append({ "topology", fmtMB(bytes) });
        }
        if (statBytes(TfToken("drawingShader"), bytes)) {
            rows.append({ "shader", fmtMB(bytes) });
        }
        if (statBytes(TfToken("textureMemory"), bytes)) {
            rows.append({ "texture", fmtMB(bytes) });
        }
    }
    const double dpr = d.glwidget->devicePixelRatioF();
    QFont font = d.glwidget->font();
    font.setPixelSize(ui()->fontSize(UI::UIScale::Small));
    font.setLetterSpacing(QFont::AbsoluteSpacing, 0.5);
    QFontMetrics fm(font);
    const int rowHeight = fm.lineSpacing() + 2;
    const int marginLeft = 18;
    const int marginRight = 18;
    const int marginTop = 16;
    const int columnSpacing = 24;
    int labelWidth = 0;
    int valueWidth = 0;
    for (const Row& row : rows) {
        labelWidth = std::max(labelWidth, fm.horizontalAdvance(row.label));
        valueWidth = std::max(valueWidth, fm.horizontalAdvance(row.value));
    }
    const int width = marginLeft + labelWidth + columnSpacing + valueWidth + marginRight;
    const int height = static_cast<int>(rows.size()) * rowHeight + marginTop;
    d.performanceStats = QImage(qRound(width * dpr), qRound(height * dpr), QImage::Format_ARGB32_Premultiplied);
    d.performanceStats.setDevicePixelRatio(dpr);
    d.performanceStats.fill(Qt::transparent);
    QPainter painter(&d.performanceStats);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.setFont(font);
    const QColor textColor = d.stage ? ui()->color(UI::ColorRole::Text, UI::UIState::Normal)
                                     : ui()->color(UI::ColorRole::Text, UI::UIState::Disabled);
    const QColor shadowColor(0, 0, 0, 160);
    int y = marginTop + fm.ascent();
    const int labelX = marginLeft;
    const int valueRight = width - marginRight;
    for (const Row& row : rows) {
        const QRect labelRect(labelX, y - fm.ascent(), labelWidth, rowHeight);
        const QRect valueRect(valueRight - valueWidth, y - fm.ascent(), valueWidth, rowHeight);
        painter.setPen(shadowColor);
        painter.drawText(labelRect.translated(1, 1), Qt::AlignLeft | Qt::AlignVCenter, row.label);
        painter.drawText(valueRect.translated(1, 1), Qt::AlignRight | Qt::AlignVCenter, row.value);
        painter.setPen(textColor);
        painter.drawText(labelRect, Qt::AlignLeft | Qt::AlignVCenter, row.label);
        painter.drawText(valueRect, Qt::AlignRight | Qt::AlignVCenter, row.value);
        y += rowHeight;
    }
}

ViewportWidget::ViewportWidget(QWidget* parent)
    : QOpenGLWidget(parent)
    , p(new ViewportWidgetPrivate())
{
    p->d.glwidget = this;
    p->init();
}

ViewportWidget::~ViewportWidget() = default;

ViewContext*
ViewportWidget::context() const
{
    return p->d.context;
}

void
ViewportWidget::setContext(ViewContext* context)
{
    if (p->d.context != context) {
        p->d.context = context;
        p->initContext();
    }
}

QImage
ViewportWidget::captureImage()
{
    return QOpenGLWidget::grabFramebuffer();
}

QJsonObject
ViewportWidget::inspectPrim(const SdfPath& path, QString& error)
{
    if (QThread::currentThread() != thread()) {
        error = QStringLiteral("Viewport diagnostics must run on the GUI thread");
        return {};
    }
    if (!p->d.stage || !p->d.renderEngine) {
        error = QStringLiteral("No rendered USD stage is available in the viewport");
        return {};
    }
    READ_LOCKER(locker, p->d.context->stageLock(), "stageLock");
    return p->d.renderEngine->inspectPrim(path, error);
}

ViewportCapture
ViewportWidget::captureViewport(QString& error)
{
    if (QThread::currentThread() != thread()) {
        error = QStringLiteral("Viewport capture must run on the GUI thread");
        return {};
    }
    if (!p->d.stage || !isValid()) {
        error = QStringLiteral("No rendered USD stage is available in the viewport");
        return {};
    }
    QOpenGLContext* previous = QOpenGLContext::currentContext();
    QSurface* surface = previous ? previous->surface() : nullptr;
    makeCurrent();
    auto restore = qScopeGuard([&]() {
        doneCurrent();
        if (previous && surface)
            previous->makeCurrent(surface);
    });
    if (QOpenGLContext::currentContext() != QOpenGLWidget::context()) {
        error = QStringLiteral("Could not make the viewport GL context current");
        return {};
    }
    // Synchronize camera, gate, masks, materials and display settings exactly
    // as a regular frame before taking the clean document-only capture.
    p->paintGL();
    if (!p->d.stage || !p->d.renderEngine) {
        error = QStringLiteral("The viewport stage closed during capture");
        return {};
    }
    READ_LOCKER(locker, p->d.context->stageLock(), "stageLock");
    return p->d.renderEngine->captureViewport(error);
}

bool
ViewportWidget::transformEnabled() const
{
    return p->d.transform->enabled();
}

bool
ViewportWidget::transformHandleAvailable()
{
    return p->d.transform->hasActiveHandle();
}

void
ViewportWidget::setTransformEnabled(bool enabled)
{
    p->d.transform->setEnabled(enabled);
    Q_EMIT transformStateChanged();
}

bool
ViewportWidget::pivotEnabled() const
{
    return p->d.transform->pivotEnabled();
}

void
ViewportWidget::setPivotEnabled(bool enabled)
{
    p->d.transform->setPivotEnabled(enabled);
    Q_EMIT transformStateChanged();
}

ViewportGizmo::ReferenceFrame
ViewportWidget::transformReferenceFrame() const
{
    return p->d.transform->referenceFrame();
}

void
ViewportWidget::setTransformReferenceFrame(ViewportGizmo::ReferenceFrame frame)
{
    p->d.transform->setReferenceFrame(frame);
    Q_EMIT transformStateChanged();
}

bool
ViewportWidget::applyNumericTransform(const GfVec3d& values, QString& error)
{
    return p->d.transform->applyNumeric(values, error);
}

bool
ViewportWidget::beginNumericTransform(QString& error)
{
    return p->d.transform->beginNumericEdit(error);
}

bool
ViewportWidget::updateNumericTransform(const GfVec3d& values, QString& error)
{
    return p->d.transform->updateNumericEdit(values, error);
}

void
ViewportWidget::finishNumericTransform()
{
    p->d.transform->finishNumericEdit();
}

bool
ViewportWidget::moveEnabled() const
{
    return p->d.transform->mode() == ViewportTransform::Mode::Move;
}

void
ViewportWidget::setMoveEnabled(bool enabled)
{
    p->d.transform->setMode(ViewportTransform::Mode::Move, enabled);
    Q_EMIT transformStateChanged();
}

bool
ViewportWidget::rotateEnabled() const
{
    return p->d.transform->mode() == ViewportTransform::Mode::Rotate;
}

void
ViewportWidget::setRotateEnabled(bool enabled)
{
    p->d.transform->setMode(ViewportTransform::Mode::Rotate, enabled);
    Q_EMIT transformStateChanged();
}

bool
ViewportWidget::scaleEnabled() const
{
    return p->d.transform->mode() == ViewportTransform::Mode::Scale;
}

void
ViewportWidget::setScaleEnabled(bool enabled)
{
    p->d.transform->setMode(ViewportTransform::Mode::Scale, enabled);
    Q_EMIT transformStateChanged();
}

void
ViewportWidgetPrivate::requestColorSample(const QPointF& position)
{
    if (!QRectF(d.glwidget->rect()).contains(position))
        return;
    const auto size = widgetSize();
    const QPoint pixel(std::clamp(int(deviceRatio(position.x())), 0, size[0] - 1),
                       std::clamp(int(deviceRatio(position.y())), 0, size[1] - 1));
    d.colorSamplePixel = pixel;
    d.glwidget->update();
}

void
ViewportWidget::setSampleToolEnabled(bool enabled)
{
    enabled = enabled && bool(p->d.stage);
    if (p->d.sampleToolEnabled == enabled)
        return;

    p->d.sampleToolEnabled = enabled;
    p->d.colorSamplePixel = QPoint(-1, -1);
    if (enabled) {
        setFocus(Qt::OtherFocusReason);
        setCursor(Qt::CrossCursor);
    }
    else {
        unsetCursor();
    }
    Q_EMIT sampleToolEnabledChanged(enabled);
}

void
ViewportWidget::close()
{
    p->close();
}

QList<QString>
ViewportWidget::rendererAovs() const
{
    if (!p->d.renderEngine)
        return {};
    return p->d.renderEngine->rendererAovs();
}

QList<SdfPath>
ViewportWidget::capturePaths(bool accumulate)
{
    if (QThread::currentThread() != thread() || !p->d.stage || !isValid())
        return {};

    QOpenGLContext* previous = QOpenGLContext::currentContext();
    QSurface* surface = previous ? previous->surface() : nullptr;
    makeCurrent();
    auto restore = qScopeGuard([&]() {
        doneCurrent();
        if (previous && surface)
            previous->makeCurrent(surface);
    });
    if (QOpenGLContext::currentContext() != QOpenGLWidget::context())
        return {};

    // Menu and Python captures synchronize the same camera, mask and display
    // settings before scanning, including immediately after Python setters.
    p->paintGL();
    return p->capturePaths(accumulate);
}

void
ViewportWidget::captureVisible()
{
    capturePaths();
}

void
ViewportWidget::clearVisibleCapture()
{
    p->clearVisibleCapture();
}

QList<SdfPath>
ViewportWidget::visibleCapturePaths() const
{
    return p->d.visibleCapture;
}

void
ViewportWidget::retargetStage(UsdStageRefPtr stage, bool begin, bool equivalent)
{
    if (!p->d.renderEngine)
        return;
    if (begin)
        p->d.renderEngine->beginStageRetarget();
    else
        p->d.renderEngine->endStageRetarget(stage, equivalent);
}

void
ViewportWidget::updateStage(UsdStageRefPtr stage)
{
    if (stage != p->d.stage)
        setSampleToolEnabled(false);
    p->updateStage(stage);
}

SdfPath
ViewportWidget::pickGuide(const QPointF& pos)
{
    return p->d.guides->pick(pos);
}

GfCamera
ViewportWidget::viewportCamera() const
{
    return p->viewportCamera();
}

QList<SdfPath>
ViewportWidget::guidePathsInRect(const QRectF& rect)
{
    return p->d.guides->pathsInRect(rect);
}

GfBBox3d
ViewportWidget::framingBounds(const QList<SdfPath>& paths) const
{
    GfBBox3d bounds;
    if (paths.isEmpty())
        bounds = p->sceneBounds();
    else if (p->d.context) {
        READ_LOCKER(locker, p->d.context->stageLock(), "stageLock");
        bounds = stage::geometryBounds(p->d.stage, paths, p->timeCode());
    }
    const auto guides = p->d.guides->framingRange(paths);
    if (guides.IsEmpty())
        return bounds;
    if (bounds.GetRange().IsEmpty())
        return GfBBox3d(guides);
    return GfBBox3d::Combine(bounds, GfBBox3d(guides));
}

void
ViewportWidget::setTimeCode(double timeCode)
{
    if (qFuzzyCompare(p->d.timeCode + 1.0, timeCode + 1.0))
        return;

    if (p->d.transform->dragging())
        p->d.transform->endDrag();
    p->d.timeCode = timeCode;
    if (p->viewState())
        p->viewState()->setViewportTime(timeCode);
    p->d.selectionTool->invalidateStage();
    p->d.selectionTool->resetPickCycle();
    p->d.transform->invalidate();
    p->d.guides->setTimeCode(timeCode);
    if (p->d.sceneCamera) {
        p->d.cameraScrollTimer.stop();
        p->d.navigationCamera.reset();
        p->d.sceneOrbitTarget.reset();
        p->refreshSceneCamera();
    }
    // Keep adaptive clipping at the same time as the rendered geometry. The
    // shared USD cache retains static bounds between numbered frames; this
    // updates animated transforms and aggregates without reframing the view.
    p->updateBoundingBox(p->sceneBounds());
    p->updateRenderEngineSettings();
    update();
}

double
ViewportWidget::timeCode() const
{
    return p->d.timeCode;
}

void
ViewportWidget::updateAuxiliary(UsdStageRefPtr auxiliary)
{
    p->updateAuxiliary(auxiliary);
}

void
ViewportWidget::updateStageUp(const TfToken& upAxis)
{
    p->updateStageUp(upAxis);
}

void
ViewportWidget::updateBoundingBox(const GfBBox3d& bbox)
{
    p->updateBoundingBox(bbox);
}

void
ViewportWidget::updateMask(const QList<SdfPath>& paths)
{
    p->updateMask(paths);
}

void
ViewportWidget::updatePrims(const NoticeBatch& batch)
{
    p->updatePrims(batch);
}

void
ViewportWidget::initializeGL()
{
    initializeOpenGLFunctions();
    p->watchDisplay();
    const GLubyte* renderer = glGetString(GL_RENDERER);
    p->d.graphicsRenderer = renderer ? QString::fromUtf8(reinterpret_cast<const char*>(renderer)) : QString();
    p->updateOverlay();
    p->initGL();
}

void
ViewportWidget::paintGL()
{
    p->paintGL(true);
}

void
ViewportWidget::paintEvent(QPaintEvent* event)
{
    if (p->d.materialStatusPaintTimer.isActive())
        return;
    if (!p->d.renderEngine || p->d.renderEngine->tryWithRenderDevice(QOpenGLWidget::context(), [this, event]() {
            QOpenGLWidget::paintEvent(event);
        }))
        return;
    // Keep the existing FBO while a preview compiles. Skipping before Qt begins
    // painting avoids invalidating the old image or waiting on the UI thread.
    if (!p->d.renderDeviceRetryScheduled) {
        p->d.renderDeviceRetryScheduled = true;
        QTimer::singleShot(16, this, [this]() {
            p->d.renderDeviceRetryScheduled = false;
            update();
        });
    }
}

void
ViewportWidget::dragEnterEvent(QDragEnterEvent* event)
{
    p->dragEnterEvent(event);
}

void
ViewportWidget::dragMoveEvent(QDragMoveEvent* event)
{
    p->dragMoveEvent(event);
}

void
ViewportWidget::dropEvent(QDropEvent* event)
{
    p->dropEvent(event);
}

void
ViewportWidget::contextMenuEvent(QContextMenuEvent* event)
{
    p->contextMenuEvent(event);
}

void
ViewportWidget::mouseDoubleClickEvent(QMouseEvent* event)
{
    p->mouseDoubleClickEvent(event);
}

void
ViewportWidget::mousePressEvent(QMouseEvent* event)
{
    p->mousePressEvent(event);
}

void
ViewportWidget::mouseMoveEvent(QMouseEvent* event)
{
    p->mouseMoveEvent(event);
}

void
ViewportWidget::mouseReleaseEvent(QMouseEvent* event)
{
    p->mouseReleaseEvent(event);
}

void
ViewportWidget::wheelEvent(QWheelEvent* event)
{
    p->wheelEvent(event);
}
}  // namespace stageviz
