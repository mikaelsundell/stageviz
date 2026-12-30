// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell
// https\://github.com/mikaelsundell/stageviz

#include "viewer.h"
#include "application.h"
#include "changesdialog.h"
#include "colormanagement.h"
#include "commandcamera.h"
#include "commandcomposition.h"
#include "commandlight.h"
#include "commandpayload.h"
#include "commandprim.h"
#include "commandselection.h"
#include "commandstack.h"
#include "commandstage.h"
#include "commandvisibility.h"
#include "consoledialog.h"
#include "fileformats.h"
#include "githubclient.h"
#include "layerdialog.h"
#include "materialdialog.h"
#include "messagedialog.h"
#include "mouseevent.h"
#include "notice.h"
#include "os.h"
#include "outlinerview.h"
#include "perfscope.h"
#include "primutils.h"
#include "progressdialog.h"
#include "propertyview.h"
#include "pythondialog.h"
#include "pythonshelf.h"
#include "qtutils.h"
#include "renderview.h"
#include "selectionlist.h"
#include "session.h"
#include "settings.h"
#include "signalguard.h"
#include "tracelocks.h"
#include "ui.h"
#include "usdutils.h"
#include "viewcamera.h"
#include "viewportwidget.h"
#include "viewstate.h"
#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QColorDialog>
#include <QDesktopServices>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QEasingCurve>
#include <QElapsedTimer>
#include <QEvent>
#include <QEventLoop>
#include <QFileDialog>
#include <QHash>
#include <QImageWriter>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QObject>
#include <QParallelAnimationGroup>
#include <QPointer>
#include <QPropertyAnimation>
#include <QRegularExpression>
#include <QScopedValueRollback>
#include <QSet>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QStatusBar>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindow>
#include <algorithm>
#include <functional>
#include <pxr/base/gf/rotation.h>
#include <pxr/base/tf/pyLock.h>
#include <pxr/usd/usdGeom/metrics.h>
#include <pxr/usd/usdGeom/modelAPI.h>
#include <pxr/usd/usdGeom/scope.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdRender/settings.h>
#include <utility>

// generated files
#include "ui_viewer.h"

namespace stageviz {

namespace {
    constexpr int kRenderStatusDelayMs = 200;
    constexpr qint64 kRenderElapsedThresholdMs = 500;
    constexpr int kRenderStatusTimeoutMs = 2000;
    constexpr int kStatusMessageTimeoutMs = 4000;
    constexpr int kErrorMessageTimeoutMs = 8000;
    constexpr int kToolOpacityAnimationDurationMs = 140;

    constexpr int kDefaultSidePanelWidth = 280;
    constexpr int kMinimumCenterPanelWidth = 400;
    constexpr int kMinimumLocationDialogWidth = 440;
}  // namespace

class ViewerPrivate : public QObject, public SignalGuard {
    Q_OBJECT
public:
    ViewerPrivate();
    void init();
    void initDocks();
    void initRecentFiles();
    void initSettings();
    bool loadFile(const QString& fileName);
    bool exportFile(const QString& filename, const QList<SdfPath>* paths = nullptr);
    enum class ImportMode { Stage, Flattened, Reference, Payload };
    void importFiles(const QStringList& filenames, ImportMode mode, const SdfPath& targetPath = SdfPath());
    QStringList selectImportFiles(const QString& title, bool usdOnly = false);
    QString selectExportFile(const QString& title, const QString& path);
    SdfPath compositionTarget() const;
    OutlinerView* outlinerView();
    PropertyView* propertyView();
    ConsoleDialog* consoleDialog();
    RenderView* renderView();
    void showDialog(QDialog* window);
    bool eventFilter(QObject* object, QEvent* event);
    void enable(bool enable);
    void newPrim(const TfToken& typeName);
    void newLight(LightType type, const QString& name);
    void newCamera();
    SdfPath schemaPrimParent();

public Q_SLOTS:
    void newFile();
    TfToken stageRenderingColorSpace() const;
    void open();
    void openLocation();
    void openLayers();
    void merge();
    void mergeFlattened();
    void mergeReference();
    void mergePayload();
    void save();
    void saveAs();
    void saveCopy();
    void saveAllLayers();
    void revealInFolder();
    void preserveState();
    void exportAll();
    void exportSelected();
    void exportVisible();
    void exportImage();
    void reload();
    void close();
    void saveSettings();
    void exit();
    void undo();
    void redo();
    void clear();
    void copyImage();
    void selectInDomain(SelectionDomain domain, bool invert);
    void populateSelectionTypes(QMenu* menu, bool invert);
    void selectParent();
    void showSelected();
    void showRecursive();
    void hideSelected();
    void hideRecursive();
    void selectVisibleCapture();
    void selectVisibleSelect();
    void selectVisibleClear();
    void stageUpY();
    void stageUpZ();
    void payloadLoad();
    void payloadUnload();
    void payloadLoadNeighbors();
    void payloadSelect();
    void layerSelect();
    void payloadInvert();
    void layerInvert();
    void newXform();
    void copySelected();
    void instanceSelected();
    void deleteSelected();
    void isolate(bool checked);
    void frameAll();
    void frameSelected();
    void resetView();
    void select(bool checked);
    void move(bool checked);
    void rotate(bool checked);
    void scale(bool checked);
    void cameraLight(bool checked);
    void domeLight(bool checked);
    void domeBackground(bool checked);
    void ambientOcclusion(bool checked);
    void loadDomeTexture();
    void clearDomeTexture();
    void useDefaultDomeTexture();
    void sceneLights(bool checked);
    void useSceneShaders(bool checked);
    void materialScene();
    void materialChrome();
    void materialGlossy();
    void materialReflection();
    void togglePanels();
    void grid(bool checked);
    void renderWireframe();
    void renderShaded();
    void renderClay(bool checked);
    void complexityLow();
    void complexityMedium();
    void complexityHigh();
    void complexityVeryHigh();
    void toggleConsole(bool checked);
    void openAbout();
    void checkUpdates();
    void openDocumentation();
    void openPythonApiReference();
    void openPythonDialogsReference();
    void openAgentSkill();
    void openMcpServer();
    void reportIssue();
    void backgroundColor();
    void updateMask(const QList<SdfPath>& paths);
    void updatePrims(const NoticeBatch& batch);
    void updateStage(UsdStageRefPtr stage, Session::LoadPolicy policy, Session::StageStatus status);
    void updateEditLayer(SdfLayerHandle layer);
    void updateLayerState();
    void updateAuxiliary(UsdStageRefPtr auxiliary);
    void updateStageUp(Session::StageUp stageUp);
    void updateSelection(const QList<SdfPath>& paths);
    void refreshPayloadMenu();
    void showDisplayMenu();
    void updateDisplayButton();
    void updatePreserveState(bool enabled);
    void updateMaterialMode(ViewState::MaterialMode mode);
    void captureReady(qint64 elapsed);
    void renderProgress(qulonglong pending, qulonglong total, bool ready, qint64 elapsed, bool showImmediately);
    void showRenderStatus(const QString& message, int timeout = 0);
    void updateRenderStatus();
    void resetRenderStatus();
    void statusMessage(const QString& message);
    void statusReady();
    void notifyStatusChanged(Session::Notify::Status status, const QString& message, const QString& details);

public:
    void updateToolsModal();
    void updateToolsSuppressed(bool suppressed, bool animated = false);
    void updateDockAction(QAction* action, bool checked);
    void updateStageChanged(bool stageChanged);
    void updateRecentFiles(const QString& filename);
    void refreshModifiedFromLayers();
    QStringList importLocations(const QMimeData* mimeData) const;
    QStringList saveTargets(const QString& rootFilename = QString(), bool includeRoot = true,
                            bool includeAnonymous = false) const;
    QList<ChangesDialog::Entry> changesEntries() const;
    bool needsChangesDialog() const;
    bool confirmSaveAll() const;
    void updateSaveActions();
    void updateWindowTitle();
    bool saveFile();
    void saveStageAs();
    bool saveChanges();
    void clearChanges();
    bool hasChanges() const;
    struct ToolWidget {
        QPointer<QWidget> widget;
        qreal opacity = 1.0;
        bool enabled = true;
        QByteArray geometry;
    };
    struct Data {
        Session::LoadPolicy loadPolicy;
        bool stageChanged;
        bool rootChanged;
        quint64 statusRevision = 0;
        QTimer renderStatusDelay;
        QElapsedTimer renderStatusClock;
        qint64 renderFirstFrameMs = 0;
        quint64 renderStatusRevision = 0;
        qulonglong pendingMaterials = 0;
        qulonglong totalMaterials = 0;
        bool renderCompiling = false;
        bool showMaterialAssignmentStatus = false;
        bool statusPriority = false;
        QStringList arguments;
        QStringList recentFiles;
        QList<int> panelSplitterSizes;
        bool panelsHidden = false;
        bool toolsSuppressed = false;
        bool viewportDisplayMenuOpen = false;
        QList<ToolWidget> toolWidgets;
        QScopedPointer<MouseEvent> backgroundColorFilter;
        QScopedPointer<Ui_Viewer> ui;
        QPointer<Viewer> viewer;
        QPointer<OutlinerView> outlinerView;
        QPointer<PropertyView> propertyView;
        QPointer<PythonShelf> pythonShelf;
        QPointer<QDockWidget> progressDialog;
        QPointer<QDockWidget> pythonDialog;
        QPointer<ConsoleDialog> consoleDialog;
        QPointer<QDockWidget> materialDialog;
        QPointer<LayerDialog> layerDialog;
        bool importing = false;
    };
    Data d;
};

ViewerPrivate::ViewerPrivate()
{
    d.loadPolicy = Session::LoadPolicy::All;
    d.stageChanged = false;
    d.rootChanged = false;
}

void
ViewerPrivate::init()
{
    d.ui.reset(new Ui_Viewer());
    d.ui->setupUi(d.viewer.data());
    d.renderStatusDelay.setSingleShot(true);
    d.renderStatusDelay.setInterval(kRenderStatusDelayMs);
    connect(&d.renderStatusDelay, &QTimer::timeout, this, &ViewerPrivate::updateRenderStatus);

#ifdef Q_OS_MAC
    d.ui->fileRevealInFolder->setText("Reveal in Finder");
#elif defined(Q_OS_WIN)
    d.ui->fileRevealInFolder->setText("Reveal in Explorer");
#else
    d.ui->fileRevealInFolder->setText("Reveal in folder");
#endif
    d.ui->fileRevealInFolder->setEnabled(false);
    attach(d.ui->displayIsolate);
    initDocks();
    ViewState* viewState = session()->viewState();
    const QColor backgroundColor(settings()->value("backgroundColor", ui()->color(UI::ColorRole::Render)).toString());
    viewState->setBackgroundColor(backgroundColor);
    viewState->setGridColor(ui()->color(UI::ColorRole::Grid));
    const auto displayBackground = displayColorFromSrgb(backgroundColor, viewState->colorManagementSettings());
    d.ui->backgroundColor->setStyleSheet(
        "background-color: " + (displayBackground.isValid() ? displayBackground : backgroundColor).name() + ";");
    d.backgroundColorFilter.reset(new MouseEvent);
    d.ui->backgroundColor->installEventFilter(d.backgroundColorFilter.data());
    d.viewer->installEventFilter(this);
    qApp->installEventFilter(this);
    d.ui->fileNew->setIcon(ui()->icon(UI::IconRole::New));
    d.ui->fileOpen->setIcon(ui()->icon(UI::IconRole::Open));
    d.ui->fileOpenLocation->setIcon(ui()->icon(UI::IconRole::Open));
    d.ui->fileExportAll->setIcon(ui()->icon(UI::IconRole::Export));
    d.ui->fileExportImage->setIcon(ui()->icon(UI::IconRole::ExportImage));
    d.ui->editUndo->setIcon(ui()->icon(UI::IconRole::Undo));
    d.ui->editRedo->setIcon(ui()->icon(UI::IconRole::Redo));
    d.ui->displayFrameAll->setIcon(ui()->icon(UI::IconRole::FrameAll));
    d.ui->displayRenderWireframe->setIcon(ui()->icon(UI::IconRole::Wireframe));
    d.ui->displayRenderShaded->setIcon(ui()->icon(UI::IconRole::Shaded));
    d.ui->displaySelect->setIcon(ui()->icon(UI::IconRole::Arrow));
    d.ui->displaySelect->setCheckable(true);
    d.ui->displaySelect->setChecked(false);
    d.ui->displayMove->setIcon(ui()->icon(UI::IconRole::Move));
    d.ui->displayMove->setCheckable(true);
    d.ui->displayMove->setChecked(false);
    d.ui->displayRotate->setIcon(ui()->icon(UI::IconRole::Rotate));
    d.ui->displayRotate->setCheckable(true);
    d.ui->displayRotate->setChecked(false);
    d.ui->displayPivot->setIcon(ui()->icon(UI::IconRole::Pivot));
    d.ui->displayScale->setIcon(ui()->icon(UI::IconRole::Scale));
    d.ui->displayScale->setCheckable(true);
    d.ui->displayScale->setChecked(false);
    {
        QActionGroup* actions = new QActionGroup(this);
        actions->setExclusive(true);
        actions->addAction(d.ui->displaySelect);
        actions->addAction(d.ui->displayMove);
        actions->addAction(d.ui->displayRotate);
        actions->addAction(d.ui->displayScale);
    }
    // connect
    connect(d.ui->policyAll, &QAction::triggered, this, [this]() {
        d.loadPolicy = Session::LoadPolicy::All;
        settings()->setValue("loadType", "all");
    });
    connect(d.ui->policyPayload, &QAction::triggered, this, [this]() {
        d.loadPolicy = Session::LoadPolicy::None;
        settings()->setValue("loadType", "payload");
    });
    {
        QActionGroup* actions = new QActionGroup(this);
        actions->setExclusive(true);
        actions->addAction(d.ui->policyAll);
        actions->addAction(d.ui->policyPayload);
    }
    connect(d.ui->fileNew, &QAction::triggered, this, &ViewerPrivate::newFile);
    connect(d.ui->fileOpen, &QAction::triggered, this, &ViewerPrivate::open);
    connect(d.ui->fileOpenLocation, &QAction::triggered, this, &ViewerPrivate::openLocation);
    connect(d.ui->fileMergeStage, &QAction::triggered, this, &ViewerPrivate::merge);
    connect(d.ui->fileMergeFlattened, &QAction::triggered, this, &ViewerPrivate::mergeFlattened);
    connect(d.ui->fileMergeReference, &QAction::triggered, this, &ViewerPrivate::mergeReference);
    connect(d.ui->fileMergePayload, &QAction::triggered, this, &ViewerPrivate::mergePayload);
    connect(d.ui->fileLayers, &QAction::triggered, this, &ViewerPrivate::openLayers);
    connect(d.ui->menuPayloads, &QMenu::aboutToShow, this, &ViewerPrivate::refreshPayloadMenu);
    connect(d.ui->fileLayerSave, &QAction::triggered, this, &ViewerPrivate::save);
    connect(d.ui->fileLayerSaveAs, &QAction::triggered, this, &ViewerPrivate::saveAs);
    connect(d.ui->fileLayerSaveCopyAs, &QAction::triggered, this, &ViewerPrivate::saveCopy);
    connect(d.ui->fileLayerSaveAll, &QAction::triggered, this, &ViewerPrivate::saveAllLayers);
    connect(d.ui->fileRevealInFolder, &QAction::triggered, this, &ViewerPrivate::revealInFolder);
    connect(d.ui->filePreserveState, &QAction::triggered, this, &ViewerPrivate::preserveState);
    connect(d.ui->fileExportAll, &QAction::triggered, this, &ViewerPrivate::exportAll);
    connect(d.ui->fileExportSelected, &QAction::triggered, this, &ViewerPrivate::exportSelected);
    connect(d.ui->fileExportVisible, &QAction::triggered, this, &ViewerPrivate::exportVisible);
    connect(d.ui->fileExportImage, &QAction::triggered, this, &ViewerPrivate::exportImage);
    connect(d.ui->fileReload, &QAction::triggered, this, &ViewerPrivate::reload);
    connect(d.ui->fileClose, &QAction::triggered, this, &ViewerPrivate::close);
    connect(d.ui->fileSaveSettings, &QAction::triggered, this, &ViewerPrivate::saveSettings);
    connect(d.ui->fileExit, &QAction::triggered, this, &ViewerPrivate::exit);
    connect(d.ui->editUndo, &QAction::triggered, this, &ViewerPrivate::undo);
    connect(d.ui->editRedo, &QAction::triggered, this, &ViewerPrivate::redo);
    connect(d.ui->editClear, &QAction::triggered, this, &ViewerPrivate::clear);
    connect(d.ui->editCopyImage, &QAction::triggered, this, &ViewerPrivate::copyImage);
    connect(d.ui->editSelectAll, &QAction::triggered, this, [this]() { selectInDomain({}, false); });
    connect(d.ui->editSelectInvert, &QAction::triggered, this, [this]() { selectInDomain({}, true); });
    connect(d.ui->editSelectAllGeometry, &QAction::triggered, this, [this]() {
        selectInDomain({ SelectionDomain::Kind::Geometry, {}, UsdTimeCode(renderView()->timeCode()) }, false);
    });
    connect(d.ui->editSelectInvertGeometry, &QAction::triggered, this, [this]() {
        selectInDomain({ SelectionDomain::Kind::Geometry, {}, UsdTimeCode(renderView()->timeCode()) }, true);
    });
    connect(d.ui->editSelectAllMenu, &QMenu::aboutToShow, this,
            [this]() { populateSelectionTypes(d.ui->editSelectAllMenu, false); });
    connect(d.ui->editSelectInvertMenu, &QMenu::aboutToShow, this,
            [this]() { populateSelectionTypes(d.ui->editSelectInvertMenu, true); });
    connect(d.ui->editSelectParent, &QAction::triggered, this, &ViewerPrivate::selectParent);
    connect(d.ui->editSelectVisibleCapture, &QAction::triggered, this, &ViewerPrivate::selectVisibleCapture);
    connect(d.ui->editSelectVisibleClear, &QAction::triggered, this, &ViewerPrivate::selectVisibleClear);
    connect(d.ui->editSelectVisibleSelect, &QAction::triggered, this, &ViewerPrivate::selectVisibleSelect);
    connect(d.ui->editShowSelected, &QAction::triggered, this, &ViewerPrivate::showSelected);
    connect(d.ui->editShowRecursive, &QAction::triggered, this, &ViewerPrivate::showRecursive);
    connect(d.ui->editHideSelected, &QAction::triggered, this, &ViewerPrivate::hideSelected);
    connect(d.ui->editHideRecursive, &QAction::triggered, this, &ViewerPrivate::hideRecursive);
    connect(d.ui->editStageUpY, &QAction::triggered, this, &ViewerPrivate::stageUpY);
    connect(d.ui->editStageUpZ, &QAction::triggered, this, &ViewerPrivate::stageUpZ);
    {
        QActionGroup* actions = new QActionGroup(this);
        actions->setExclusive(true);
        actions->addAction(d.ui->editStageUpY);
        actions->addAction(d.ui->editStageUpZ);
    }
    connect(d.ui->editPayloadLoad, &QAction::triggered, this, &ViewerPrivate::payloadLoad);
    connect(d.ui->editPayloadUnload, &QAction::triggered, this, &ViewerPrivate::payloadUnload);
    connect(d.ui->editPayloadLoadNeighbors, &QAction::triggered, this, &ViewerPrivate::payloadLoadNeighbors);
    connect(d.ui->editPayloadSelect, &QAction::triggered, this, &ViewerPrivate::payloadSelect);
    connect(d.ui->editLayerSelect, &QAction::triggered, this, &ViewerPrivate::layerSelect);
    connect(d.ui->editPayloadInvert, &QAction::triggered, this, &ViewerPrivate::payloadInvert);
    connect(d.ui->editLayerInvert, &QAction::triggered, this, &ViewerPrivate::layerInvert);
    connect(d.ui->createXform, &QAction::triggered, this, [this]() { newPrim(TfToken("Xform")); });
    connect(d.ui->parentXform, &QAction::triggered, this, &ViewerPrivate::newXform);
    connect(d.ui->createScope, &QAction::triggered, this, [this]() { newPrim(TfToken("Scope")); });
    connect(d.ui->createMesh, &QAction::triggered, this, [this]() { newPrim(TfToken("Mesh")); });
    connect(d.ui->createPoints, &QAction::triggered, this, [this]() { newPrim(TfToken("Points")); });
    connect(d.ui->createBasisCurves, &QAction::triggered, this, [this]() { newPrim(TfToken("BasisCurves")); });
    connect(d.ui->createNurbsCurves, &QAction::triggered, this, [this]() { newPrim(TfToken("NurbsCurves")); });
    connect(d.ui->createNurbsPatch, &QAction::triggered, this, [this]() { newPrim(TfToken("NurbsPatch")); });
    connect(d.ui->createPointInstancer, &QAction::triggered, this, [this]() { newPrim(TfToken("PointInstancer")); });
    connect(d.ui->createCube, &QAction::triggered, this, [this]() { newPrim(TfToken("Cube")); });
    connect(d.ui->createSphere, &QAction::triggered, this, [this]() { newPrim(TfToken("Sphere")); });
    connect(d.ui->createCylinder, &QAction::triggered, this, [this]() { newPrim(TfToken("Cylinder")); });
    connect(d.ui->createCone, &QAction::triggered, this, [this]() { newPrim(TfToken("Cone")); });
    connect(d.ui->createCapsule, &QAction::triggered, this, [this]() { newPrim(TfToken("Capsule")); });
    connect(d.ui->createPlane, &QAction::triggered, this, [this]() { newPrim(TfToken("Plane")); });
    connect(d.ui->createPointLight, &QAction::triggered, this,
            [this]() { newLight(LightType::Point, QStringLiteral("PointLight")); });
    connect(d.ui->createSpotLight, &QAction::triggered, this,
            [this]() { newLight(LightType::Spot, QStringLiteral("SpotLight")); });
    connect(d.ui->createDistantLight, &QAction::triggered, this,
            [this]() { newLight(LightType::Distant, QStringLiteral("DistantLight")); });
    connect(d.ui->createRectLight, &QAction::triggered, this,
            [this]() { newLight(LightType::Rect, QStringLiteral("RectLight")); });
    connect(d.ui->createDiskLight, &QAction::triggered, this,
            [this]() { newLight(LightType::Disk, QStringLiteral("DiskLight")); });
    connect(d.ui->createCylinderLight, &QAction::triggered, this,
            [this]() { newLight(LightType::Cylinder, QStringLiteral("CylinderLight")); });
    connect(d.ui->createDomeLight, &QAction::triggered, this,
            [this]() { newLight(LightType::Dome, QStringLiteral("DomeLight")); });
    connect(d.ui->createCamera, &QAction::triggered, this, &ViewerPrivate::newCamera);
    connect(d.ui->editCopySelected, &QAction::triggered, this, &ViewerPrivate::copySelected);
    connect(d.ui->editInstanceSelected, &QAction::triggered, this, &ViewerPrivate::instanceSelected);
    connect(d.ui->editDeleteSelected, &QAction::triggered, this, &ViewerPrivate::deleteSelected);
    connect(d.ui->displayIsolate, &QAction::toggled, this, &ViewerPrivate::isolate);
    connect(d.ui->displayCameraLight, &QAction::toggled, this, &ViewerPrivate::cameraLight);
    connect(d.ui->displayDomeLight, &QAction::toggled, this, &ViewerPrivate::domeLight);
    connect(d.ui->displayDomeBackground, &QAction::toggled, this, &ViewerPrivate::domeBackground);
    connect(d.ui->displayAmbientOcclusion, &QAction::toggled, this, &ViewerPrivate::ambientOcclusion);
    connect(d.ui->lightLoadDomeTexture, &QAction::triggered, this, &ViewerPrivate::loadDomeTexture);
    connect(d.ui->lightClearDomeTexture, &QAction::triggered, this, &ViewerPrivate::clearDomeTexture);
    connect(d.ui->lightUseDefaultDomeTexture, &QAction::triggered, this, &ViewerPrivate::useDefaultDomeTexture);
    connect(d.ui->displaySceneLights, &QAction::toggled, this, &ViewerPrivate::sceneLights);
    connect(d.ui->useSceneShaders, &QAction::toggled, this, &ViewerPrivate::useSceneShaders);
    connect(d.ui->materialScene, &QAction::triggered, this, &ViewerPrivate::materialScene);
    connect(d.ui->materialChrome, &QAction::triggered, this, &ViewerPrivate::materialChrome);
    connect(d.ui->materialGlossy, &QAction::triggered, this, &ViewerPrivate::materialGlossy);
    connect(d.ui->materialReflection, &QAction::triggered, this, &ViewerPrivate::materialReflection);
    connect(d.ui->viewTogglePanels, &QAction::triggered, this, &ViewerPrivate::togglePanels);
    connect(d.ui->displayGrid, &QAction::toggled, this, &ViewerPrivate::grid);
    {
        ViewState* state = session()->viewState();
        auto* cameraExposure = d.ui->displayUseCameraExposure;
        cameraExposure->setChecked(state->cameraSettingsEnabled());
        connect(cameraExposure, &QAction::triggered, state, &ViewState::setCameraSettingsEnabled);
        connect(state, &ViewState::colorManagementChanged, cameraExposure,
                [state, cameraExposure] { cameraExposure->setChecked(state->cameraSettingsEnabled()); });
        auto adjustment = [this, state](bool exposure, const QList<QAction*>& actions, const QList<float>& values,
                                        QAction* increase, QAction* decrease) {
            auto* presets = new QActionGroup(this);
            presets->setExclusive(true);
            for (int i = 0; i < actions.size(); ++i) {
                QAction* action = actions[i];
                const float value = values[i];
                action->setData(value);
                action->setChecked((exposure ? state->exposure() : state->gamma()) == value);
                presets->addAction(action);
                connect(action, &QAction::triggered, this, [state, exposure, value]() {
                    if (exposure)
                        state->setExposure(value);
                    else
                        state->setGamma(value);
                });
                connect(state, &ViewState::colorManagementChanged, action, [state, exposure, action, value]() {
                    action->setChecked((exposure ? state->exposure() : state->gamma()) == value);
                });
            }
            const auto step = [state, exposure, values](bool increasing) {
                const float current = exposure ? state->exposure() : state->gamma();
                float next = current;
                // Presets are ordered from highest to lowest, like their menus.
                for (float value : values) {
                    if (increasing && value > current)
                        next = value;
                    else if (!increasing && value < current) {
                        next = value;
                        break;
                    }
                }
                if (exposure)
                    state->setExposure(next);
                else
                    state->setGamma(next);
            };
            connect(increase, &QAction::triggered, this, [step]() { step(true); });
            connect(decrease, &QAction::triggered, this, [step]() { step(false); });
        };
        // On layouts where + requires Shift, the unshifted = key increases exposure.
        d.ui->colorExposureIncrease->setShortcuts({ QKeySequence(Qt::Key_Plus), QKeySequence(Qt::Key_Equal) });
        d.ui->colorExposureDecrease->setShortcut(QKeySequence(Qt::Key_Minus));
        d.ui->colorGammaIncrease->setShortcuts(
            { QKeySequence(Qt::SHIFT | Qt::Key_Plus), QKeySequence(Qt::SHIFT | Qt::Key_Equal) });
        d.ui->colorGammaDecrease->setShortcuts(
            { QKeySequence(Qt::SHIFT | Qt::Key_Minus), QKeySequence(Qt::SHIFT | Qt::Key_Underscore) });
        adjustment(true,
                   { d.ui->colorExposurePlus3, d.ui->colorExposurePlus2, d.ui->colorExposurePlus1,
                     d.ui->colorExposureZero, d.ui->colorExposureMinus1, d.ui->colorExposureMinus2,
                     d.ui->colorExposureMinus3 },
                   { 3, 2, 1, 0, -1, -2, -3 }, d.ui->colorExposureIncrease, d.ui->colorExposureDecrease);
        adjustment(false,
                   { d.ui->colorGamma20, d.ui->colorGamma15, d.ui->colorGamma12, d.ui->colorGamma10, d.ui->colorGamma08,
                     d.ui->colorGamma06, d.ui->colorGamma05 },
                   { 2.0f, 1.5f, 1.2f, 1.0f, 0.8f, 0.6f, 0.5f }, d.ui->colorGammaIncrease, d.ui->colorGammaDecrease);
        auto* group = new QActionGroup(this);
        group->setExclusive(true);
        for (const QString& view : state->colorViews()) {
            auto* action = d.ui->displayColorView->addAction(view);
            action->setCheckable(true);
            action->setChecked(view == state->colorView());
            action->setData(view);
            group->addAction(action);
            connect(action, &QAction::triggered, this, [state, view]() { state->setColorView(view); });
            connect(state, &ViewState::colorManagementChanged, action,
                    [state, action, view]() { action->setChecked(view == state->colorView()); });
        }
    }
    connect(d.ui->displayRenderShaded, &QAction::triggered, this, &ViewerPrivate::renderShaded);
    connect(d.ui->displayRenderWireframe, &QAction::triggered, this, &ViewerPrivate::renderWireframe);
    connect(d.ui->displayRenderClay, &QAction::toggled, this, &ViewerPrivate::renderClay);
    {
        QActionGroup* actions = new QActionGroup(this);
        actions->setExclusive(true);
        actions->addAction(d.ui->displayRenderShaded);
        actions->addAction(d.ui->displayRenderWireframe);
    }
    {
        QActionGroup* actions = new QActionGroup(this);
        actions->setExclusive(true);
        actions->addAction(d.ui->materialScene);
        actions->addAction(d.ui->displayRenderClay);
        actions->addAction(d.ui->materialChrome);
        actions->addAction(d.ui->materialGlossy);
        actions->addAction(d.ui->materialReflection);
    }
    connect(d.ui->displayComplexityLow, &QAction::triggered, this, &ViewerPrivate::complexityLow);
    connect(d.ui->displayComplexityMedium, &QAction::triggered, this, &ViewerPrivate::complexityMedium);
    connect(d.ui->displayComplexityHigh, &QAction::triggered, this, &ViewerPrivate::complexityHigh);
    connect(d.ui->displayComplexityVeryHigh, &QAction::triggered, this, &ViewerPrivate::complexityVeryHigh);
    {
        QActionGroup* actions = new QActionGroup(this);
        actions->setExclusive(true);
        actions->addAction(d.ui->displayComplexityLow);
        actions->addAction(d.ui->displayComplexityMedium);
        actions->addAction(d.ui->displayComplexityHigh);
        actions->addAction(d.ui->displayComplexityVeryHigh);
    }
    {
        QActionGroup* actions = new QActionGroup(this);
        actions->setExclusive(true);
        actions->addAction(d.ui->displayCameraPerspective);
        actions->addAction(d.ui->displayCameraTop);
        actions->addAction(d.ui->displayCameraFront);
        actions->addAction(d.ui->displayCameraSide);
        d.ui->displayCameraPerspective->setChecked(true);
        auto cameraView = [](ViewCamera::CameraView preset) { session()->viewState()->setCameraView(preset); };
        connect(d.ui->displayCameraPerspective, &QAction::triggered, this,
                [cameraView]() { cameraView(ViewCamera::PerspectiveView); });
        connect(d.ui->displayCameraTop, &QAction::triggered, this, [cameraView]() { cameraView(ViewCamera::TopView); });
        connect(d.ui->displayCameraFront, &QAction::triggered, this,
                [cameraView]() { cameraView(ViewCamera::FrontView); });
        connect(d.ui->displayCameraSide, &QAction::triggered, this,
                [cameraView]() { cameraView(ViewCamera::SideView); });
    }
    connect(d.ui->displayReturnToViewCamera, &QAction::triggered, this,
            [] { session()->viewState()->setCameraPath({}); });
    auto* aspectActions = new QActionGroup(this);
    auto* camera = session()->viewState()->viewCamera();
    const QList<std::pair<QAction*, double>> aspects {
        { d.ui->displayCameraAspectAutomatic, 0.0 },       { d.ui->displayCameraAspectSquare, 1.0 },
        { d.ui->displayCameraAspectClassic, 4.0 / 3.0 },   { d.ui->displayCameraAspectWide, 16.0 / 9.0 },
        { d.ui->displayCameraAspectVertical, 9.0 / 16.0 }, { d.ui->displayCameraAspectScope, 2.39 }
    };
    for (const auto& [action, aspect] : aspects) {
        aspectActions->addAction(action);
        connect(action, &QAction::triggered, camera, [camera, aspect] {
            if (aspect > 0.0)
                camera->setAspectRatio(aspect);
            camera->setAspectRatioLocked(aspect > 0.0);
        });
    }
    connect(d.ui->displayCameraLetterbox, &QAction::toggled, camera, &ViewCamera::setLetterboxEnabled);
    const auto syncFramingActions = [this, camera, aspectActions, aspects] {
        const auto ratio = camera->aspectRatioLocked() ? camera->aspectRatio() : 0.0;
        const auto entry = std::find_if(aspects.cbegin(), aspects.cend(), [ratio](const auto& preset) {
            return qFuzzyCompare(1.0 + ratio, 1.0 + preset.second);
        });
        if (entry != aspects.cend())
            entry->first->setChecked(true);
        else if (auto* checked = aspectActions->checkedAction())
            checked->setChecked(false);
        const QSignalBlocker block(d.ui->displayCameraLetterbox);
        d.ui->displayCameraLetterbox->setChecked(camera->letterboxEnabled());
    };
    connect(camera, &ViewCamera::cameraChanged, this, syncFramingActions);
    syncFramingActions();
    connect(session()->viewState(), &ViewState::cameraPathChanged, this, [this] {
        const auto* view = session()->viewState();
        const bool free = view->cameraPath().IsEmpty();
        d.ui->displayUseCameraExposure->setEnabled(!free);
        d.ui->displayReturnToViewCamera->setEnabled(!free);
        d.ui->hudCameraInfo->setEnabled(!free);
        const QList<QAction*> actions { d.ui->displayCameraPerspective, d.ui->displayCameraTop,
                                        d.ui->displayCameraFront, d.ui->displayCameraSide };
        for (auto* action : actions)
            action->setCheckable(free);
        if (free)
            actions.at(static_cast<int>(view->viewCamera()->cameraView()))->setChecked(true);
    });
    connect(d.ui->displayFrameAll, &QAction::triggered, this, &ViewerPrivate::frameAll);
    connect(d.ui->displayFrameSelected, &QAction::triggered, this, &ViewerPrivate::frameSelected);
    connect(d.ui->displayResetView, &QAction::triggered, this, &ViewerPrivate::resetView);
    connect(d.ui->displaySelect, &QAction::toggled, this, &ViewerPrivate::select);
    connect(d.ui->displayMove, &QAction::toggled, this, &ViewerPrivate::move);
    connect(d.ui->displayRotate, &QAction::toggled, this, &ViewerPrivate::rotate);
    connect(d.ui->displayScale, &QAction::toggled, this, &ViewerPrivate::scale);
    connect(d.ui->displayPivot, &QAction::toggled, this, [this](bool enabled) {
        renderView()->setPivotEnabled(enabled);
        if (enabled && !renderView()->transformEnabled())
            d.ui->displayMove->setChecked(true);
    });
    connect(d.ui->helpAbout, &QAction::triggered, this, &ViewerPrivate::openAbout);
    connect(d.ui->helpCheckUpdates, &QAction::triggered, this, &ViewerPrivate::checkUpdates);
    connect(d.ui->helpDocumentation, &QAction::triggered, this, &ViewerPrivate::openDocumentation);
    connect(d.ui->helpPythonApiReference, &QAction::triggered, this, &ViewerPrivate::openPythonApiReference);
    connect(d.ui->helpPythonDialogReference, &QAction::triggered, this, &ViewerPrivate::openPythonDialogsReference);
    connect(d.ui->helpAgentSkill, &QAction::triggered, this, &ViewerPrivate::openAgentSkill);
    connect(d.ui->helpMcpServer, &QAction::triggered, this, &ViewerPrivate::openMcpServer);
    connect(d.ui->helpReportIssue, &QAction::triggered, this, &ViewerPrivate::reportIssue);
    {
        d.ui->newStage->setDefaultAction(d.ui->fileNew);
        d.ui->open->setDefaultAction(d.ui->fileOpen);
        d.ui->viewportSampleTool->setIcon(ui()->icon(UI::IconRole::Pick));
        connect(d.ui->viewportSampleTool, &QToolButton::toggled, renderView(), &RenderView::setSampleToolEnabled);
        connect(renderView(), &RenderView::sampleToolEnabledChanged, d.ui->viewportSampleTool,
                &QToolButton::setChecked);
        auto* sampleShortcut = new QShortcut(QKeySequence(Qt::Key_S), d.ui->renderWidget);
        sampleShortcut->setContext(Qt::WidgetWithChildrenShortcut);
        sampleShortcut->setAutoRepeat(false);
        connect(sampleShortcut, &QShortcut::activated, d.ui->viewportSampleTool, &QToolButton::click);
        auto* selectShortcut = new QShortcut(QKeySequence(Qt::Key_Escape), d.ui->renderWidget);
        selectShortcut->setContext(Qt::WidgetWithChildrenShortcut);
        selectShortcut->setAutoRepeat(false);
        connect(selectShortcut, &QShortcut::activated, this, [this]() {
            if (!d.ui->displaySelect->isEnabled())
                return;
            d.ui->viewportSampleTool->setChecked(false);
            d.ui->displayPivot->setChecked(false);
            d.ui->displaySelect->setChecked(true);
        });
        for (auto* action :
             { d.ui->displaySelect, d.ui->displayMove, d.ui->displayRotate, d.ui->displayScale, d.ui->displayPivot }) {
            connect(action, &QAction::triggered, d.ui->viewportSampleTool,
                    [button = d.ui->viewportSampleTool]() { button->setChecked(false); });
        }
        d.ui->exportAll->setDefaultAction(d.ui->fileExportAll);
        d.ui->frameAll->setDefaultAction(d.ui->displayFrameAll);
        d.ui->redo->setDefaultAction(d.ui->editRedo);
        d.ui->undo->setDefaultAction(d.ui->editUndo);
        d.ui->wireframe->setDefaultAction(d.ui->displayRenderWireframe);
        d.ui->viewportDisplay->setIcon(ui()->icon(UI::IconRole::Display));
        connect(d.ui->viewportDisplay, &QToolButton::clicked, this, &ViewerPrivate::showDisplayMenu);
        connect(d.ui->viewportDisplay, &QWidget::customContextMenuRequested, this,
                [this](const QPoint&) { showDisplayMenu(); });
        connect(session()->viewState(), &ViewState::purposesChanged, this, &ViewerPrivate::updateDisplayButton);
        updateDisplayButton();
        d.ui->shaded->setDefaultAction(d.ui->displayRenderShaded);
        d.ui->select->setDefaultAction(d.ui->displaySelect);
        d.ui->move->setDefaultAction(d.ui->displayMove);
        d.ui->rotate->setDefaultAction(d.ui->displayRotate);
        d.ui->scale->setDefaultAction(d.ui->displayScale);
        d.ui->pivot->setDefaultAction(d.ui->displayPivot);
    }
    connect(d.backgroundColorFilter.data(), &MouseEvent::pressed, this, &ViewerPrivate::backgroundColor);
    connect(session(), &Session::maskChanged, this, &ViewerPrivate::updateMask);
    connect(session(), &Session::primsChanged, this, &ViewerPrivate::updatePrims);
    connect(session(), &Session::stageChanged, this, &ViewerPrivate::updateStage);
    connect(session(), &Session::stageRetargeted, this, [this](UsdStageRefPtr) {
        d.rootChanged = false;
        refreshModifiedFromLayers();
        updateWindowTitle();
        updateSaveActions();
    });
    connect(session(), &Session::editLayerChanged, this, &ViewerPrivate::updateEditLayer);
    connect(session(), &Session::layerMutingChanged, this, &ViewerPrivate::updateLayerState);
    connect(session(), &Session::colorsChanged, this, &ViewerPrivate::updateLayerState);
    connect(session(), &Session::stateDirtyChanged, this, &ViewerPrivate::updateLayerState);
    connect(session(), &Session::stateSaved, this, &ViewerPrivate::updateLayerState);
    connect(session(), &Session::auxiliaryChanged, this, &ViewerPrivate::updateAuxiliary);
    connect(session(), &Session::stageUpChanged, this, &ViewerPrivate::updateStageUp);
    connect(session(), &Session::preserveStateChanged, this, &ViewerPrivate::updatePreserveState);
    connect(session(), &Session::notifyStatusChanged, this, &ViewerPrivate::notifyStatusChanged);
    connect(renderView(), &RenderView::captureReady, this, &ViewerPrivate::captureReady);
    connect(renderView(), &RenderView::renderProgress, this, &ViewerPrivate::renderProgress);
    const auto refreshRenderingSpace = [this](const TfToken& space) {
        d.ui->renderingSpaceRec709->setChecked(space == renderingSpaceToken(RenderingSpace::LinearRec709));
        d.ui->renderingSpaceAcescg->setChecked(space == renderingSpaceToken(RenderingSpace::ACEScg));
    };
    connect(d.ui->displayRenderingSpace, &QMenu::aboutToShow, this,
            [this, refreshRenderingSpace]() { refreshRenderingSpace(stageRenderingColorSpace()); });
    const auto selectRenderingSpace = [this, refreshRenderingSpace](RenderingSpace space) {
        const auto current = stageRenderingColorSpace();
        refreshRenderingSpace(current);
        if (session()->primsUpdate() != Session::PrimsUpdate::Immediate)
            return;
        const auto token = renderingSpaceToken(space);
        if (!current.IsEmpty() && current != token)
            session()->commandStack()->execute(new Command(setStageRenderingColorSpace(token)));
    };
    connect(d.ui->renderingSpaceRec709, &QAction::triggered, this,
            [selectRenderingSpace]() { selectRenderingSpace(RenderingSpace::LinearRec709); });
    connect(d.ui->renderingSpaceAcescg, &QAction::triggered, this,
            [selectRenderingSpace]() { selectRenderingSpace(RenderingSpace::ACEScg); });
    connect(renderView(), &RenderView::statusMessage, this, &ViewerPrivate::statusMessage);
    connect(renderView(), &RenderView::statusReady, this, &ViewerPrivate::statusReady);
    connect(session()->selectionList(), &SelectionList::selectionChanged, this, &ViewerPrivate::updateSelection);
    connect(session()->commandStack(), &CommandStack::canUndoChanged, d.ui->editUndo, &QAction::setEnabled);
    connect(session()->commandStack(), &CommandStack::canRedoChanged, d.ui->editRedo, &QAction::setEnabled);
    connect(session()->commandStack(), &CommandStack::canClearChanged, d.ui->editClear, &QAction::setEnabled);
    connect(session()->commandStack(), &CommandStack::changed, this, &ViewerPrivate::updateLayerState);
    connect(d.ui->hudSceneStats, &QAction::toggled, viewState, &ViewState::setSceneStatsEnabled);
    connect(d.ui->hudPerformanceStats, &QAction::toggled, viewState, &ViewState::setPerformanceStatsEnabled);
    connect(d.ui->hudCameraAxis, &QAction::toggled, viewState, &ViewState::setCameraAxisEnabled);
    connect(d.ui->hudRenderingSpace, &QAction::toggled, viewState, &ViewState::setRenderingSpaceVisible);
    connect(d.ui->hudViewTransform, &QAction::toggled, viewState, &ViewState::setViewTransformVisible);
    connect(d.ui->hudCameraName, &QAction::toggled, viewState, &ViewState::setCameraNameEnabled);
    connect(d.ui->hudCameraInfo, &QAction::toggled, viewState, [viewState](bool enabled) {
        viewState->setCameraFilmbackLensEnabled(enabled);
        viewState->setCameraExposureEnabled(enabled);
    });
    connect(d.ui->viewShelves, &QAction::toggled, d.ui->pythonShelfWidget, &QWidget::setVisible);
    connect(d.ui->viewTools, &QAction::toggled, renderView(), &RenderView::setToolsVisible);
    connect(d.ui->viewConsole, &QAction::triggered, this, [this]() {
        if (!d.consoleDialog)
            return;

        if (!d.consoleDialog->isVisible() || d.consoleDialog->isMinimized() || !d.consoleDialog->isActiveWindow()) {
            showDialog(d.consoleDialog);
        }
        else {
            d.consoleDialog->hide();
        }
    });
    connect(viewState->viewCamera(), &ViewCamera::cameraChanged, this, [this](const GfCamera&) {
        const auto* state = session()->viewState();
        if (!state->cameraPath().IsEmpty())
            return;
        const auto view = state->viewCamera()->cameraView();
        d.ui->displayCameraPerspective->setChecked(view == ViewCamera::PerspectiveView);
        d.ui->displayCameraTop->setChecked(view == ViewCamera::TopView);
        d.ui->displayCameraFront->setChecked(view == ViewCamera::FrontView);
        d.ui->displayCameraSide->setChecked(view == ViewCamera::SideView);
    });
    connect(viewState, &ViewState::materialModeChanged, this, &ViewerPrivate::updateMaterialMode);
    connect(viewState, &ViewState::overrideMaterialChanged, this,
            [this](const SdfPath&) { updateMaterialMode(session()->viewState()->materialMode()); });
    connect(renderView(), &RenderView::displayBackgroundChanged, this, [this](const QColor& color) {
        d.ui->backgroundColor->setStyleSheet("background-color: " + color.name() + ";");
    });
    connect(viewState, &ViewState::defaultCameraLightEnabledChanged, this,
            [this](bool enabled) { updateDockAction(d.ui->displayCameraLight, enabled); });
    connect(viewState, &ViewState::defaultDomeLightEnabledChanged, this, [this](bool enabled) {
        updateDockAction(d.ui->displayDomeLight, enabled);
        const ViewState* state = session()->viewState();
        updateDockAction(d.ui->lightUseDefaultDomeTexture, enabled && state && state->domeLightTexture().isEmpty());
    });
    connect(viewState, &ViewState::domeLightCameraVisibilityChanged, this,
            [this](bool visible) { updateDockAction(d.ui->displayDomeBackground, visible); });
    connect(viewState, &ViewState::ambientOcclusionEnabledChanged, this,
            [this](bool enabled) { updateDockAction(d.ui->displayAmbientOcclusion, enabled); });
    connect(viewState, &ViewState::domeLightTextureChanged, this, [this](const QString& filename) {
        d.ui->lightClearDomeTexture->setEnabled(!filename.isEmpty());
        const ViewState* state = session()->viewState();
        updateDockAction(d.ui->lightUseDefaultDomeTexture,
                         filename.isEmpty() && state && state->defaultDomeLightEnabled());
    });
    connect(viewState, &ViewState::sceneLightsEnabledChanged, this,
            [this](bool enabled) { updateDockAction(d.ui->displaySceneLights, enabled); });
    connect(viewState, &ViewState::sceneMaterialsEnabledChanged, this,
            [this](bool enabled) { updateDockAction(d.ui->useSceneShaders, enabled); });
    connect(viewState, &ViewState::gridEnabledChanged, this,
            [this](bool enabled) { updateDockAction(d.ui->displayGrid, enabled); });
    connect(viewState, &ViewState::renderModeChanged, this, [this](ViewState::RenderMode mode) {
        updateDockAction(d.ui->displayRenderShaded, mode == ViewState::Shaded);
        updateDockAction(d.ui->displayRenderWireframe, mode == ViewState::Wireframe);
    });
    connect(viewState, &ViewState::complexityLevelChanged, this, [this](ViewState::ComplexityLevel level) {
        updateDockAction(d.ui->displayComplexityLow, level == ViewState::Low);
        updateDockAction(d.ui->displayComplexityMedium, level == ViewState::Medium);
        updateDockAction(d.ui->displayComplexityHigh, level == ViewState::High);
        updateDockAction(d.ui->displayComplexityVeryHigh, level == ViewState::VeryHigh);
    });
    connect(viewState, &ViewState::sceneStatsEnabledChanged, this,
            [this](bool enabled) { updateDockAction(d.ui->hudSceneStats, enabled); });
    connect(viewState, &ViewState::performanceStatsEnabledChanged, this,
            [this](bool enabled) { updateDockAction(d.ui->hudPerformanceStats, enabled); });
    connect(viewState, &ViewState::cameraAxisEnabledChanged, this,
            [this](bool enabled) { updateDockAction(d.ui->hudCameraAxis, enabled); });
    connect(viewState, &ViewState::renderingSpaceVisibleChanged, this,
            [this](bool visible) { updateDockAction(d.ui->hudRenderingSpace, visible); });
    connect(viewState, &ViewState::viewTransformVisibleChanged, this,
            [this](bool visible) { updateDockAction(d.ui->hudViewTransform, visible); });
    connect(viewState, &ViewState::cameraNameEnabledChanged, this,
            [this](bool enabled) { updateDockAction(d.ui->hudCameraName, enabled); });
    const auto updateCameraInfo = [this, viewState]() {
        updateDockAction(d.ui->hudCameraInfo,
                         viewState->cameraFilmbackLensEnabled() || viewState->cameraExposureEnabled());
    };
    connect(viewState, &ViewState::cameraFilmbackLensEnabledChanged, this, updateCameraInfo);
    connect(viewState, &ViewState::cameraExposureEnabledChanged, this, updateCameraInfo);
    updateCameraInfo();

    updateMaterialMode(viewState->materialMode());
    updateDockAction(d.ui->displayRenderShaded, viewState->renderMode() == ViewState::Shaded);
    updateDockAction(d.ui->displayRenderWireframe, viewState->renderMode() == ViewState::Wireframe);
    updateDockAction(d.ui->displayComplexityLow, viewState->complexityLevel() == ViewState::Low);
    updateDockAction(d.ui->displayComplexityMedium, viewState->complexityLevel() == ViewState::Medium);
    updateDockAction(d.ui->displayComplexityHigh, viewState->complexityLevel() == ViewState::High);
    updateDockAction(d.ui->displayComplexityVeryHigh, viewState->complexityLevel() == ViewState::VeryHigh);
    viewState->setDefaultCameraLightEnabled(d.ui->displayCameraLight->isChecked());
    viewState->setDefaultDomeLightEnabled(d.ui->displayDomeLight->isChecked());
    viewState->setDomeLightCameraVisibility(d.ui->displayDomeBackground->isChecked());
    viewState->setSceneLightsEnabled(d.ui->displaySceneLights->isChecked());
    viewState->setSceneMaterialsEnabled(d.ui->useSceneShaders->isChecked());
    viewState->setAmbientOcclusionEnabled(settings()->value("ambientOcclusionEnabled", false).toBool());
    updateDockAction(d.ui->displayAmbientOcclusion, viewState->ambientOcclusionEnabled());
    d.ui->lightClearDomeTexture->setEnabled(!viewState->domeLightTexture().isEmpty());
    updateDockAction(d.ui->lightUseDefaultDomeTexture,
                     viewState->defaultDomeLightEnabled() && viewState->domeLightTexture().isEmpty());
    renderView()->setFocus();
    initSettings();
    updateAuxiliary(session()->auxiliary());
    newFile();
}

void
ViewerPrivate::initDocks()
{
    auto addPanelView = [](QWidget* panel, QWidget* view, const QMargins& margins) {
        auto* layout = qobject_cast<QVBoxLayout*>(panel->layout());
        if (!layout) {
            layout = new QVBoxLayout(panel);
            layout->setSpacing(0);
            layout->setContentsMargins(margins);
        }
        view->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        layout->addWidget(view, 1);
    };
    d.outlinerView = new OutlinerView(d.ui->outlinerWidget);
    d.outlinerView->setObjectName("outlinerView");
    d.outlinerView->setAttribute(Qt::WA_DeleteOnClose, false);
    addPanelView(d.ui->outlinerWidget, d.outlinerView, QMargins(0, 0, 0, 0));

    d.propertyView = new PropertyView(d.ui->propertyWidget);
    d.propertyView->setObjectName("propertyView");
    d.propertyView->setAttribute(Qt::WA_DeleteOnClose, false);
    addPanelView(d.ui->propertyWidget, d.propertyView, QMargins(0, 0, 0, 0));

    d.pythonShelf = new PythonShelf(d.ui->pythonShelfWidget);
    d.pythonShelf->setObjectName("pythonShelf");
    d.pythonShelf->setAttribute(Qt::WA_DeleteOnClose, false);
    addPanelView(d.ui->pythonShelfWidget, d.pythonShelf, QMargins(0, 0, 0, 0));

    d.ui->splitter->setChildrenCollapsible(false);
    d.ui->splitter->setCollapsible(0, true);
    d.ui->splitter->setCollapsible(1, false);
    d.ui->splitter->setCollapsible(2, true);
    d.ui->splitter->setStretchFactor(0, 0);
    d.ui->splitter->setStretchFactor(1, 1);
    d.ui->splitter->setStretchFactor(2, 0);

    const int left = kDefaultSidePanelWidth;
    const int right = kDefaultSidePanelWidth;
    const int total = d.ui->splitter->width() > 0 ? d.ui->splitter->width() : d.viewer->width();
    const int center = std::max(kMinimumCenterPanelWidth, total - left - right);
    d.ui->splitter->setSizes({ left, center, right });
    d.panelSplitterSizes = { left, center, right };
    d.panelsHidden = false;

    auto addTool = [this](QWidget* content, const char* name, const QString& title, QAction* action) {
        auto* dock = new QDockWidget(title, d.viewer.data());
        dock->setObjectName(QString::fromLatin1(name));
        dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
        dock->installEventFilter(this);
        const QSize initialSize = content->size();
        dock->setWidget(content);
        d.viewer->addDockWidget(Qt::RightDockWidgetArea, dock);
        dock->setFloating(true);
        dock->resize(initialSize);
        dock->hide();
        connect(action, &QAction::triggered, dock, [dock](bool visible) {
            if (visible && dock->isFloating() && dock->isMinimized())
                dock->showNormal();
            else
                dock->setVisible(visible);
            if (visible) {
                dock->raise();
                if (dock->isFloating())
                    dock->activateWindow();
            }
        });
        connect(dock, &QDockWidget::visibilityChanged, this,
                [this, action](bool visible) { updateDockAction(action, visible); });
        return dock;
    };

    d.progressDialog = addTool(new ProgressDialog(d.viewer.data()), "progressDialog", "Progress", d.ui->viewProgress);
    d.pythonDialog = addTool(new PythonDialog(d.viewer.data()), "pythonDialog", "Python", d.ui->viewPython);
    d.materialDialog = addTool(new MaterialDialog(d.viewer.data()), "materialDialog", "Material Editor",
                               d.ui->materialEditor);

    d.layerDialog = new LayerDialog(d.viewer.data());
    d.layerDialog->setObjectName("layerDialog");
    d.layerDialog->setAttribute(Qt::WA_DeleteOnClose, false);
    d.layerDialog->setWindowFlags(Qt::Tool | Qt::WindowTitleHint | Qt::WindowCloseButtonHint);
#ifdef Q_OS_MAC
    d.layerDialog->setAttribute(Qt::WA_MacAlwaysShowToolWindow, true);
#endif
    d.layerDialog->installEventFilter(this);
    d.layerDialog->hide();
    connect(d.layerDialog, &LayerDialog::layerSaved, this, &ViewerPrivate::refreshModifiedFromLayers);

    d.consoleDialog = new ConsoleDialog(d.viewer.data());
    d.consoleDialog->setWindowFlags(Qt::Tool | Qt::WindowTitleHint | Qt::WindowCloseButtonHint
                                    | Qt::WindowMinMaxButtonsHint);
#ifdef Q_OS_MAC
    d.consoleDialog->setAttribute(Qt::WA_MacAlwaysShowToolWindow, true);
#endif
    d.consoleDialog->setAttribute(Qt::WA_DeleteOnClose, false);
    d.consoleDialog->setWindowTitle("Console");
    d.consoleDialog->installEventFilter(this);
    d.consoleDialog->hide();

    connect(d.consoleDialog, &ConsoleDialog::visibilityChanged, this,
            [this](bool visible) { updateDockAction(d.ui->viewConsole, visible); });

    d.ui->outlinerWidget->show();
    d.ui->propertyWidget->show();

    updateDockAction(d.ui->viewProgress, false);
    updateDockAction(d.ui->viewPython, false);
    updateDockAction(d.ui->viewConsole, false);
}

void
ViewerPrivate::initRecentFiles()
{
    QMenu* recentMenu = d.ui->fileRecent;
    if (!recentMenu)
        return;

    recentMenu->clear();
    if (d.recentFiles.isEmpty()) {
        QAction* emptyAction = new QAction("No recent files", recentMenu);
        emptyAction->setEnabled(false);
        recentMenu->addAction(emptyAction);
        return;
    }

    for (const QString& file : d.recentFiles) {
        QString fileName = QFileInfo(file).fileName();
        QAction* action = new QAction(fileName, recentMenu);
        action->setToolTip(file);
        action->setData(file);
        connect(action, &QAction::triggered, this, [this, file]() {
            const QFileInfo fileInfo(file);

            if (!fileformats::isRemoteIdentifier(file) && (!fileInfo.exists() || !fileInfo.isFile())) {
                session()->notifyStatus(Session::Notify::Status::Error, QString("File does not exist: %1").arg(file));
                return;
            }

            if (!fileformats::supports(file)) {
                session()->notifyStatus(Session::Notify::Status::Error,
                                        QString("Unsupported file format: %1").arg(fileInfo.suffix()));
                return;
            }

            if (!saveChanges())
                return;

            loadFile(file);
        });
        recentMenu->addAction(action);
    }

    recentMenu->addSeparator();
    QAction* clearAction = new QAction("Clear", recentMenu);
    connect(clearAction, &QAction::triggered, this, [this]() {
        d.recentFiles.clear();
        settings()->setValue("recentFiles", QStringList());
        initRecentFiles();
    });
    recentMenu->addAction(clearAction);
}

void
ViewerPrivate::initSettings()
{
    QString loadType = settings()->value("loadType", "all").toString();
    if (loadType == "all") {
        d.loadPolicy = Session::LoadPolicy::All;
        d.ui->policyAll->setChecked(true);
    }
    else {
        d.loadPolicy = Session::LoadPolicy::None;
        d.ui->policyPayload->setChecked(true);
    }

    const bool preserveState = settings()->value("preserveState", true).toBool();
    d.ui->filePreserveState->setChecked(preserveState);
    session()->setPreserveState(preserveState);

    bool sceneStats = settings()->value("sceneStats", true).toBool();
    d.ui->hudSceneStats->setChecked(sceneStats);
    session()->viewState()->setSceneStatsEnabled(sceneStats);

    bool performanceStats = settings()->value("performanceStats", false).toBool();
    d.ui->hudPerformanceStats->setChecked(performanceStats);
    session()->viewState()->setPerformanceStatsEnabled(performanceStats);

    session()->viewState()->setRenderingSpaceVisible(settings()->value("renderingSpaceVisible", false).toBool());
    session()->viewState()->setViewTransformVisible(settings()->value("viewTransformVisible", false).toBool());

    bool cameraAxis = settings()->value("cameraAxis", true).toBool();
    d.ui->hudCameraAxis->setChecked(cameraAxis);
    session()->viewState()->setCameraAxisEnabled(cameraAxis);
    const bool cameraName = settings()->value("cameraName", true).toBool();
    d.ui->hudCameraName->setChecked(cameraName);
    session()->viewState()->setCameraNameEnabled(cameraName);
    const bool cameraDetails = settings()->value("cameraDetails", cameraName).toBool();
    session()->viewState()->setCameraFilmbackLensEnabled(cameraDetails);
    session()->viewState()->setCameraExposureEnabled(settings()->value("cameraExposureHud", cameraDetails).toBool());

    const bool shelvesVisible = settings()->value("viewer/shelvesVisible", true).toBool();
    d.ui->viewShelves->setChecked(shelvesVisible);
    d.ui->pythonShelfWidget->setVisible(shelvesVisible);
    const bool toolsVisible
        = settings()->value("viewer/toolsVisible", settings()->value("viewer/playbackVisible", true)).toBool();
    d.ui->viewTools->setChecked(toolsVisible);
    renderView()->setToolsVisible(toolsVisible);

    const bool grid = settings()->value("grid", true).toBool();
    d.ui->displayGrid->setChecked(grid);
    session()->viewState()->setGridEnabled(grid);

    const bool sceneShaders = settings()->value("sceneShaders", true).toBool();
    d.ui->useSceneShaders->setChecked(sceneShaders);
    session()->viewState()->setSceneMaterialsEnabled(sceneShaders);

    d.recentFiles = settings()->value("recentFiles", QStringList()).toStringList();
    initRecentFiles();

    const QByteArray geometry = settings()->value("viewer/windowGeometry").toByteArray();
    if (!geometry.isEmpty())
        d.viewer->restoreGeometry(geometry);

    if (d.ui->splitter) {
        const QByteArray splitterState = settings()->value("viewer/splitterState").toByteArray();
        if (!splitterState.isEmpty())
            d.ui->splitter->restoreState(splitterState);
    }

    const QByteArray dockState = settings()->value("viewer/dockState").toByteArray();
    if (!dockState.isEmpty())
        d.viewer->restoreState(dockState);

    const Qt::WindowStates windowState = Qt::WindowStates(
                                             settings()->value("viewer/windowState", int(Qt::WindowNoState)).toInt())
                                         & ~Qt::WindowMinimized;

    if (windowState != Qt::WindowNoState)
        QTimer::singleShot(0, d.viewer, [viewer = d.viewer, windowState]() {
            if (viewer)
                viewer->setWindowState(windowState);
        });
}

bool
ViewerPrivate::loadFile(const QString& fileName)
{
    QFileInfo fileInfo(fileName);
    if (!fileformats::isRemoteIdentifier(fileName) && fileInfo.isDir()) {
        session()->notifyStatus(Session::Notify::Status::Error, QString("Input path is a directory: %1").arg(fileName));
        return false;
    }
    if (!fileformats::supports(fileName)) {
        session()->notifyStatus(Session::Notify::Status::Error,
                                QString("Unsupported file format: %1").arg(fileInfo.suffix()));
        return false;
    }

    QElapsedTimer timer;
    timer.start();

    if (!session()->loadFromFile(fileName, d.loadPolicy, true)) {
        if (fileformats::isNative(fileName))
            session()->notifyStatus(Session::Notify::Status::Error, QString("Failed to load file: %1").arg(fileName));
        return false;
    }

    const double elapsedSec = timer.elapsed() / 1000.0;

    if (!fileformats::isRemoteIdentifier(fileName))
        settings()->setValue("openDir", fileInfo.absolutePath());
    session()->notifyStatus(Session::Notify::Status::Success,
                            QString("Loaded %1 in %2 seconds").arg(fileName).arg(QString::number(elapsedSec, 'f', 2)));
    updateWindowTitle();
    updateRecentFiles(fileformats::absoluteIdentifier(fileName));
    clearChanges();
    return true;
}

bool
ViewerPrivate::exportFile(const QString& filename, const QList<SdfPath>* paths)
{
    if (fileformats::isNative(filename) && !fileformats::isPackageExport(filename)) {
        if (!fileformats::supports(filename, true)) {
            session()->notifyStatus(Session::Notify::Status::Error, "USD file format does not support writing");
            return false;
        }
        return paths ? session()->flattenPathsToFile(*paths, filename) : session()->flattenToFile(filename);
    }
    try {
        return fileformats::write([paths]() { return paths ? session()->snapshotPaths(*paths) : session()->snapshot(); },
                                  filename, true);
    } catch (const std::exception& error) {
        qWarning().noquote() << "[File formats]" << error.what();
        session()->notifyStatus(Session::Notify::Status::Error, "File export failed", QString::fromUtf8(error.what()));
        return false;
    }
}

QStringList
ViewerPrivate::importLocations(const QMimeData* mimeData) const
{
    if (!mimeData || !mimeData->hasUrls())
        return {};
    QStringList filenames;
    for (const QUrl& url : mimeData->urls()) {
        const QString filename = url.isLocalFile() ? url.toLocalFile() : url.toString(QUrl::FullyEncoded);
        if (filename.isEmpty() || (url.isLocalFile() && !QFileInfo(filename).isFile())
            || !fileformats::supports(filename))
            return {};
        filenames.append(filename);
    }
    return filenames;
}

QStringList
ViewerPrivate::selectImportFiles(const QString& title, bool usdOnly)
{
    const QString openDir = settings()->value("openDir", QDir::homePath()).toString();

    const QString filter = fileformats::filters(false, usdOnly);
    return QFileDialog::getOpenFileNames(d.viewer.data(), title, openDir, filter);
}

void
ViewerPrivate::importFiles(const QStringList& filenames, ImportMode mode, const SdfPath& targetPath)
{
    if (filenames.isEmpty())
        return;
    if (d.importing || session()->primsUpdate() != Session::PrimsUpdate::Immediate) {
        session()->notifyStatus(Session::Notify::Status::Warning, "An operation is already running");
        return;
    }
    QScopedValueRollback<bool> importing(d.importing, true);
    UsdStageRefPtr stage;
    UsdEditTarget editTarget;
    {
        READ_LOCKER(locker, session()->stageLock(), "stageLock");
        stage = session()->stageUnsafe();
        if (!stage)
            return;
        editTarget = stage->GetEditTarget();
    }
    const bool arcs = mode == ImportMode::Reference || mode == ImportMode::Payload;
    QList<CompositionSource> sources;
    QStringList assets;
    QString directory;
    for (const auto& filename : filenames) {
        if (!fileformats::supports(filename) || (arcs && !fileformats::isNative(filename))) {
            session()->notifyStatus(Session::Notify::Status::Error,
                                    QString("Unsupported file format: %1").arg(filename));
            continue;
        }
        if (arcs)
            assets.append(filename);
        else {
            UsdStageRefPtr converted;
            if (!fileformats::isNative(filename)) {
                try {
                    converted = fileformats::read(filename, filenames.size() == 1, "merge");
                } catch (const std::exception& error) {
                    session()->notifyStatus(Session::Notify::Status::Error, "File import failed",
                                            QString::fromUtf8(error.what()));
                    continue;
                }
                if (!converted)
                    continue;
            }
            sources.append({ filename, converted });
        }
        if (!fileformats::isRemoteIdentifier(filename))
            directory = QFileInfo(filename).absolutePath();
    }
    if ((arcs && assets.isEmpty()) || (!arcs && sources.isEmpty()))
        return;
    {
        READ_LOCKER(locker, session()->stageLock(), "stageLock");
        if (session()->stageUnsafe() != stage || stage->GetEditTarget() != editTarget)
            return;
    }
    // Dialogs and conversion options belong to the viewer. The command owns
    // ordered authoring, progress, cancellation and the complete undo result.
    Command command = mode == ImportMode::Stage       ? mergeStage(sources)
                      : mode == ImportMode::Flattened ? mergeFlattenedStage(sources)
                      : mode == ImportMode::Reference ? addReference(assets, targetPath)
                                                      : addPayload(assets, targetPath);
    session()->commandStack()->execute(new Command(std::move(command)));
    if (!directory.isEmpty())
        settings()->setValue("openDir", directory);
}

QString
ViewerPrivate::selectExportFile(const QString& title, const QString& path)
{
    QString selectedFilter;
    QString filename = QFileDialog::getSaveFileName(d.viewer.data(), title, path, fileformats::exportFilters(),
                                                    &selectedFilter);
    if (!filename.isEmpty() && QFileInfo(filename).suffix().isEmpty()) {
        const qsizetype start = selectedFilter.indexOf("*.");
        const qsizetype end = selectedFilter.indexOf(QRegularExpression("[ )]"), start + 2);
        filename += start >= 0 && end > start ? selectedFilter.mid(start + 1, end - start - 1)
                                              : ("." + fileformats::defaultExtension());
    }
    return filename;
}

SdfPath
ViewerPrivate::compositionTarget() const
{
    const QList<SdfPath> paths = session()->selectionList()->paths();
    if (paths.size() != 1)
        return {};

    const SdfPath path = paths.first();
    return path.IsPropertyPath() ? path.GetPrimPath() : path;
}

OutlinerView*
ViewerPrivate::outlinerView()
{
    return d.outlinerView.data();
}

PropertyView*
ViewerPrivate::propertyView()
{
    return d.propertyView.data();
}

ConsoleDialog*
ViewerPrivate::consoleDialog()
{
    return d.consoleDialog.data();
}

RenderView*
ViewerPrivate::renderView()
{
    return d.ui->renderView;
}

void
ViewerPrivate::showDialog(QDialog* dialog)
{
    if (!dialog)
        return;

    if (dialog->isMinimized())
        dialog->showNormal();
    else if (!dialog->isVisible())
        dialog->show();

    dialog->raise();
    dialog->activateWindow();
}

bool
ViewerPrivate::eventFilter(QObject* object, QEvent* event)
{
    if (auto* dock = qobject_cast<QDockWidget*>(object);
        dock && (dock == d.materialDialog || dock == d.progressDialog || dock == d.pythonDialog)) {
        if (event->type() == QEvent::NonClientAreaMouseButtonDblClick && dock->isFloating()
            && static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
#ifndef Q_OS_WIN
            if (dock->isMaximized())
                dock->showNormal();
            else
                dock->showMaximized();
#endif
            // Windows already handles the native caption double-click.
            event->accept();
            return true;
        }
        if (event->type() == QEvent::MouseButtonDblClick && !dock->isFloating() && dock->widget()) {
            auto* mouse = static_cast<QMouseEvent*>(event);
            if (mouse->button() == Qt::LeftButton && mouse->position().y() < dock->widget()->geometry().top()) {
                event->accept();
                return true;
            }
        }
    }
    if (event->type() == QEvent::Show) {
        auto* dock = qobject_cast<QDockWidget*>(object);
        auto* tool = dock && dock->isFloating() ? static_cast<QWidget*>(dock) : nullptr;
#ifdef Q_OS_WIN
        if (object == d.consoleDialog)
            tool = d.consoleDialog.data();
#endif
        if (tool && tool->windowHandle()) {
            auto* window = tool->windowHandle();
            auto flags = window->flags() | Qt::WindowMinMaxButtonsHint;
#ifdef Q_OS_WIN
            // Windows hides both caption buttons on native utility windows.
            // Keep the Qt tool and its owner, and use an owned dialog caption.
            flags = (flags & ~Qt::WindowFlags(Qt::WindowType_Mask)) | Qt::Dialog;
#endif
            window->setFlags(flags);
        }
    }
    if (qobject_cast<QDialog*>(object)) {
        switch (event->type()) {
        case QEvent::Show:
        case QEvent::Hide:
        case QEvent::Close: QTimer::singleShot(0, this, [this]() { updateToolsModal(); }); break;
        default: break;
        }
    }

    if (object == d.consoleDialog) {
        switch (event->type()) {
        case QEvent::Show: updateDockAction(d.ui->viewConsole, true); break;
        case QEvent::Hide: updateDockAction(d.ui->viewConsole, false); break;
        default: break;
        }
    }
    if (object == d.viewer
        && (event->type() == QEvent::WindowStateChange || event->type() == QEvent::ActivationChange)) {
        const Qt::WindowStates state = d.viewer->windowState();
        if (!(state & Qt::WindowMinimized) && d.viewer->isActiveWindow()) {
            QTimer::singleShot(0, d.viewer, [this]() {
                if (d.toolsSuppressed || QApplication::activeModalWidget())
                    return;
                if (d.ui->viewConsole->isChecked() && d.consoleDialog && !d.consoleDialog->isMinimized()) {
                    d.consoleDialog->show();
                    d.consoleDialog->raise();
                }
            });
        }
    }

    return QObject::eventFilter(object, event);
}

void
ViewerPrivate::enable(bool enable)
{
    d.ui->displayRenderingSpace->setEnabled(enable);
    d.ui->viewportSampleTool->setEnabled(enable);
    QList<QAction*> actions = { d.ui->fileMergeStage,
                                d.ui->fileMergeFlattened,
                                d.ui->fileMergeReference,
                                d.ui->fileMergePayload,
                                d.ui->fileReload,
                                d.ui->fileClose,
                                d.ui->fileLayerSave,
                                d.ui->fileLayerSaveAs,
                                d.ui->fileLayerSaveCopyAs,
                                d.ui->fileLayerSaveAll,
                                d.ui->fileLayers,
                                d.ui->filePreserveState,
                                d.ui->fileExportAll,
                                d.ui->fileExportSelected,
                                d.ui->fileExportVisible,
                                d.ui->fileExportImage,
                                d.ui->editCopyImage,
                                d.ui->editSelectAll,
                                d.ui->editSelectAllGeometry,
                                d.ui->editSelectParent,
                                d.ui->editShowSelected,
                                d.ui->editShowRecursive,
                                d.ui->editHideSelected,
                                d.ui->editHideRecursive,
                                d.ui->editSelectVisibleCapture,
                                d.ui->editSelectVisibleClear,
                                d.ui->editSelectVisibleSelect,
                                d.ui->editStageUpY,
                                d.ui->editStageUpZ,
                                d.ui->editPayloadLoad,
                                d.ui->editPayloadUnload,
                                d.ui->editPayloadLoadNeighbors,
                                d.ui->editPayloadSelect,
                                d.ui->editLayerSelect,
                                d.ui->editPayloadInvert,
                                d.ui->editLayerInvert,
                                d.ui->createXform,
                                d.ui->createScope,
                                d.ui->createMesh,
                                d.ui->createPoints,
                                d.ui->createBasisCurves,
                                d.ui->createNurbsCurves,
                                d.ui->createNurbsPatch,
                                d.ui->createPointInstancer,
                                d.ui->createCube,
                                d.ui->createSphere,
                                d.ui->createCylinder,
                                d.ui->createCone,
                                d.ui->createCapsule,
                                d.ui->createPlane,
                                d.ui->createPointLight,
                                d.ui->createSpotLight,
                                d.ui->createDistantLight,
                                d.ui->createRectLight,
                                d.ui->createDiskLight,
                                d.ui->createCylinderLight,
                                d.ui->createDomeLight,
                                d.ui->createCamera,
                                d.ui->editCopySelected,
                                d.ui->editInstanceSelected,
                                d.ui->editDeleteSelected,
                                d.ui->displayIsolate,
                                d.ui->displayCameraLight,
                                d.ui->displayDomeLight,
                                d.ui->displayDomeBackground,
                                d.ui->displayAmbientOcclusion,
                                d.ui->lightLoadDomeTexture,
                                d.ui->lightUseDefaultDomeTexture,
                                d.ui->displaySceneLights,
                                d.ui->useSceneShaders,
                                d.ui->materialEditor,
                                d.ui->materialScene,
                                d.ui->materialChrome,
                                d.ui->materialGlossy,
                                d.ui->materialReflection,
                                d.ui->displayGrid,
                                d.ui->displayFrameAll,
                                d.ui->displayFrameSelected,
                                d.ui->displayResetView,
                                d.ui->displaySelect,
                                d.ui->displayMove,
                                d.ui->displayRotate,
                                d.ui->displayScale,
                                d.ui->displayPivot,
                                d.ui->displayRenderShaded,
                                d.ui->displayRenderWireframe,
                                d.ui->displayRenderClay,
                                d.ui->displayComplexityLow,
                                d.ui->displayComplexityMedium,
                                d.ui->displayComplexityHigh,
                                d.ui->displayComplexityVeryHigh,
                                d.ui->displayCameraPerspective,
                                d.ui->displayCameraTop,
                                d.ui->displayCameraFront,
                                d.ui->displayCameraSide };
    for (QAction* action : actions) {
        if (action)
            action->setEnabled(enable);
    }

    const QList<SdfPath> xformPaths = path::minimalRootPaths(session()->selectionList()->paths());
    d.ui->parentXform->setEnabled(enable && !xformPaths.isEmpty() && !xformPaths.contains(SdfPath::AbsoluteRootPath()));

    const ViewState* state = session()->viewState();
    d.ui->lightClearDomeTexture->setEnabled(enable && state && !state->domeLightTexture().isEmpty());

    d.ui->editShow->setEnabled(enable);
    d.ui->editHide->setEnabled(enable);
    d.ui->backgroundColor->setEnabled(enable);
    if (enable)
        updateSaveActions();
    else {
        d.ui->fileLayerSave->setEnabled(false);
        d.ui->fileLayerSaveAs->setEnabled(false);
        d.ui->fileLayerSaveCopyAs->setEnabled(false);
        d.ui->fileLayerSaveAll->setEnabled(false);
    }

    if (enable)
        updateSelection(session()->selectionList()->paths());
}

void
ViewerPrivate::newFile()
{
    if (!saveChanges())
        return;

    if (!session()->newStage(d.loadPolicy)) {
        session()->notifyStatus(Session::Notify::Status::Error, "Failed to create new stage");
        return;
    }

    updateWindowTitle();
    clearChanges();
    enable(true);
}

TfToken
ViewerPrivate::stageRenderingColorSpace() const
{
    pxr::TfPyEnsureGILUnlockedObj allowPythonThreads;
    READ_LOCKER(locker, session()->stageLock(), "stageLock");
    const auto stage = session()->stageUnsafe();
    if (!stage)
        return {};
    const auto settings = UsdRenderSettings::GetStageRenderSettings(stage);
    TfToken token;
    if (settings)
        settings.GetRenderingColorSpaceAttr().Get(&token);
    if (const auto space = parseRenderingSpace(token))
        return renderingSpaceToken(*space);
    return token;
}

void
ViewerPrivate::open()
{
    QString openDir = settings()->value("openDir", QDir::homePath()).toString();
    QString filename = QFileDialog::getOpenFileName(d.viewer.data(), "Open File", openDir, fileformats::filters());
    if (filename.isEmpty())
        return;

    const QFileInfo fileInfo(filename);
    if (!fileformats::isRemoteIdentifier(filename) && (!fileInfo.exists() || !fileInfo.isFile()))
        return;

    if (!fileformats::supports(filename))
        return;

    if (!saveChanges())
        return;

    loadFile(filename);
}

void
ViewerPrivate::openLocation()
{
    class LocationDialog : public QInputDialog {
    public:
        using QInputDialog::QInputDialog;

        QSize sizeHint() const override
        {
            return QInputDialog::sizeHint().expandedTo(QSize(kMinimumLocationDialogWidth, 0));
        }
    };

    LocationDialog dialog(d.viewer.data());
    dialog.setObjectName("openLocationDialog");
    dialog.setWindowTitle(tr("Open location"));
    dialog.setLabelText(tr("Location:"));
    dialog.setInputMode(QInputDialog::TextInput);
    dialog.setTextValue(QString());
    if (auto* editor = dialog.findChild<QLineEdit*>())
        editor->setPlaceholderText(tr("https://example.com/scene.usd"));
    if (dialog.exec() == QDialog::Accepted) {
        const QString identifier = dialog.textValue().trimmed();
        if (!identifier.isEmpty())
            d.viewer->openFile(identifier);
    }
}

void
ViewerPrivate::openLayers()
{
    if (d.layerDialog)
        showDialog(d.layerDialog);
}

void
ViewerPrivate::merge()
{
    const QStringList filenames = selectImportFiles("Merge into Stage");
    importFiles(filenames, ImportMode::Stage);
}

void
ViewerPrivate::mergeFlattened()
{
    const QStringList filenames = selectImportFiles("Merge Flattened");
    importFiles(filenames, ImportMode::Flattened);
}

void
ViewerPrivate::mergeReference()
{
    const SdfPath targetPath = compositionTarget();
    if (targetPath.IsEmpty()) {
        session()->notifyStatus(Session::Notify::Status::Warning, "Select exactly one prim before merging a reference");
        return;
    }

    const QStringList filenames = selectImportFiles("Merge Reference", true);
    importFiles(filenames, ImportMode::Reference, targetPath);
}

void
ViewerPrivate::mergePayload()
{
    const SdfPath targetPath = compositionTarget();
    if (targetPath.IsEmpty()) {
        session()->notifyStatus(Session::Notify::Status::Warning, "Select exactly one prim before merging a payload");
        return;
    }

    const QStringList filenames = selectImportFiles("Merge Payload", true);
    importFiles(filenames, ImportMode::Payload, targetPath);
}

void
ViewerPrivate::save()
{
    SdfLayerHandle layer;
    {
        READ_LOCKER(locker, session()->stageLock(), "stageLock");
        const UsdStageRefPtr stage = session()->stageUnsafe();
        if (stage)
            layer = stage->GetEditTarget().GetLayer();
    }
    if (!layer)
        return;
    if (layer->IsAnonymous() || fileformats::isRemoteIdentifier(QString::fromStdString(layer->GetIdentifier()))) {
        saveAs();
        return;
    }

    QElapsedTimer timer;
    timer.start();
    const QString identifier = QString::fromStdString(layer->GetIdentifier());
    if (session()->saveLayer(identifier)) {
        d.layerDialog->refreshLayers();
        refreshModifiedFromLayers();
        updateSaveActions();
        const QString name = QString::fromStdString(layer->GetDisplayName());
        const QString path = QString::fromStdString(layer->GetRealPath());
        session()->notifyStatus(Session::Notify::Status::Success,
                                tr("Saved layer %1 to %2 in %3 seconds")
                                    .arg(name.isEmpty() ? path : name, path,
                                         QString::number(timer.elapsed() / 1000.0, 'f', 2)),
                                path);
    }
}

void
ViewerPrivate::saveAs()
{
    SdfLayerHandle layer;
    {
        READ_LOCKER(locker, session()->stageLock(), "stageLock");
        const UsdStageRefPtr stage = session()->stageUnsafe();
        if (stage)
            layer = stage->GetEditTarget().GetLayer();
    }
    if (!layer)
        return;

    QString saveDir = settings()->value("saveDir", QDir::homePath()).toString();
    QString defaultName = QString::fromStdString(layer->GetDisplayName());
    const QString layerIdentifier = QString::fromStdString(layer->GetIdentifier());
    if (fileformats::isRemoteIdentifier(layerIdentifier))
        defaultName = QFileInfo(QUrl(layerIdentifier).path()).fileName();
    const QString realPath = QString::fromStdString(layer->GetRealPath());
    bool rootLayer = false;
    {
        READ_LOCKER(locker, session()->stageLock(), "stageLock");
        const UsdStageRefPtr stage = session()->stageUnsafe();
        rootLayer = stage && layer == stage->GetRootLayer();
    }
    if (!realPath.isEmpty() && !fileformats::isRemoteIdentifier(realPath)
        && !fileformats::isRemoteIdentifier(QString::fromStdString(layer->GetIdentifier()))) {
        const QFileInfo info(realPath);
        defaultName = info.fileName();
        saveDir = info.absolutePath();
    }
    else if (rootLayer && session()->filename().isEmpty()) {
        defaultName = QStringLiteral("Untitled.%1").arg(fileformats::defaultExtension());
    }
    else if (defaultName.isEmpty()) {
        defaultName = QStringLiteral("Layer.%1").arg(fileformats::defaultExtension());
    }

    const QString filter = fileformats::filters(true, true);
    QString filename = QFileDialog::getSaveFileName(d.viewer.data(), tr("Save Layer As"),
                                                    QDir(saveDir).filePath(defaultName), filter);
    if (filename.isEmpty())
        return;
    if (QFileInfo(filename).suffix().isEmpty())
        filename += "." + fileformats::defaultExtension();

    QElapsedTimer timer;
    timer.start();
    const QString oldIdentifier = QString::fromStdString(layer->GetIdentifier());
    if (session()->saveLayerAs(oldIdentifier, filename)) {
        settings()->setValue("saveDir", QFileInfo(filename).absolutePath());
        if (rootLayer)
            updateRecentFiles(QFileInfo(filename).absoluteFilePath());
        d.layerDialog->refreshLayers();
        refreshModifiedFromLayers();
        updateSaveActions();
        updateWindowTitle();
        const QString details
            = rootLayer ? QString()
                        : tr("Parent layer references may now be dirty and need to be saved with Save All Layers.");
        session()->notifyStatus(Session::Notify::Status::Success,
                                tr("Saved layer %1 as %2 in %3 seconds")
                                    .arg(QFileInfo(filename).fileName(), filename,
                                         QString::number(timer.elapsed() / 1000.0, 'f', 2)),
                                details);
    }
}

void
ViewerPrivate::saveStageAs()
{
    QString saveDir = settings()->value("saveDir", QDir::homePath()).toString();
    QString currentFile = session()->filename();
    QString defaultName;

    if (!currentFile.isEmpty() && !fileformats::isRemoteIdentifier(currentFile)) {
        QFileInfo info(currentFile);
        defaultName = info.fileName();
        saveDir = info.absolutePath();
    }
    else {
        defaultName = QString("Untitled.%1").arg(fileformats::defaultExtension());
    }

    const QString filter = fileformats::filters(true, true);
    QString filename = QFileDialog::getSaveFileName(d.viewer.data(), "Save USD File As",
                                                    QDir(saveDir).filePath(defaultName), filter);

    if (filename.isEmpty())
        return;

    if (QFileInfo(filename).suffix().isEmpty())
        filename += "." + fileformats::defaultExtension();

    const QStringList targets = saveTargets(filename);
    QElapsedTimer timer;
    timer.start();

    if (session()->saveToFile(filename)) {
        settings()->setValue("saveDir", QFileInfo(filename).absolutePath());
        updateWindowTitle();
        updateRecentFiles(QFileInfo(filename).absoluteFilePath());
        d.layerDialog->refreshLayers();
        refreshModifiedFromLayers();
        updateSaveActions();
        session()->notifyStatus(Session::Notify::Status::Success,
                                tr("Saved all layers for %1 (%2 file(s)) in %3 seconds")
                                    .arg(filename)
                                    .arg(targets.size())
                                    .arg(timer.elapsed() / 1000.0, 0, 'f', 2),
                                targets.join(QLatin1Char('\n')));
    }
    else {
        session()->notifyStatus(Session::Notify::Status::Error, QString("Failed to save file: %1").arg(filename));
    }
}

void
ViewerPrivate::saveCopy()
{
    SdfLayerHandle layer;
    {
        READ_LOCKER(locker, session()->stageLock(), "stageLock");
        const UsdStageRefPtr stage = session()->stageUnsafe();
        if (stage)
            layer = stage->GetEditTarget().GetLayer();
    }
    if (!layer)
        return;

    QString copyDir = settings()->value("copyDir", QDir::homePath()).toString();
    const QString sourcePath = QString::fromStdString(layer->GetRealPath());
    const QFileInfo sourceInfo(sourcePath);
    QString defaultName = sourceInfo.completeBaseName().isEmpty() ? QString::fromStdString(layer->GetDisplayName())
                                                                  : sourceInfo.completeBaseName();
    if (defaultName.isEmpty())
        defaultName = QStringLiteral("Layer");
    defaultName += QStringLiteral(" (Copy).%1")
                       .arg(sourceInfo.suffix().isEmpty() ? fileformats::defaultExtension() : sourceInfo.suffix());
    if (sourceInfo.exists())
        copyDir = sourceInfo.absolutePath();

    const QString filter = fileformats::filters(true, true);
    QString filename = QFileDialog::getSaveFileName(d.viewer.data(), tr("Save Layer Copy As"),
                                                    QDir(copyDir).filePath(defaultName), filter);

    if (filename.isEmpty())
        return;

    if (QFileInfo(filename).suffix().isEmpty())
        filename += "." + fileformats::defaultExtension();

    QElapsedTimer timer;
    timer.start();
    if (session()->copyLayerToFile(QString::fromStdString(layer->GetIdentifier()), filename)) {
        settings()->setValue("copyDir", QFileInfo(filename).absolutePath());
        session()->notifyStatus(
            Session::Notify::Status::Success,
            tr("Saved layer copy %1 in %2 seconds").arg(filename, QString::number(timer.elapsed() / 1000.0, 'f', 2)),
            sourcePath);
    }
}

void
ViewerPrivate::saveAllLayers()
{
    refreshModifiedFromLayers();
    if (hasChanges() && !confirmSaveAll())
        return;
    saveFile();
}

void
ViewerPrivate::revealInFolder()
{
    const QString filename = session()->filename();
    if (filename.isEmpty())
        return;

    const QFileInfo fileInfo(filename);
    if (!fileInfo.exists()) {
        session()->notifyStatus(Session::Notify::Status::Error, QString("File does not exist: %1").arg(filename));
        return;
    }

    const QString absoluteFilePath = fileInfo.absoluteFilePath();

    if (!os::revealFileInFolder(absoluteFilePath)) {
        session()->notifyStatus(Session::Notify::Status::Warning,
                                QString("Could not reveal file in the file browser: %1").arg(absoluteFilePath));
    }
}

void
ViewerPrivate::preserveState()
{
    session()->setPreserveState(d.ui->filePreserveState->isChecked());
}

void
ViewerPrivate::exportAll()
{
    QString exportDir = settings()->value("exportAllDir", QDir::homePath()).toString();
    QString currentFile = session()->filename();
    QString defaultName;

    if (!currentFile.isEmpty() && !fileformats::isRemoteIdentifier(currentFile)) {
        QFileInfo info(currentFile);
        defaultName = QString("%1 (Export all).%2").arg(info.completeBaseName(), info.suffix());
        exportDir = info.absolutePath();
    }
    else {
        defaultName = QString("Untitled.%1").arg(fileformats::defaultExtension());
    }

    QString fileName = selectExportFile("Export All", QDir(exportDir).filePath(defaultName));

    if (fileName.isEmpty())
        return;

    if (QFileInfo(fileName).suffix().isEmpty())
        fileName += "." + fileformats::defaultExtension();

    QElapsedTimer timer;
    timer.start();

    if (exportFile(fileName)) {
        const double elapsedSec = timer.elapsed() / 1000.0;
        settings()->setValue("exportAllDir", QFileInfo(fileName).absolutePath());
        session()->notifyStatus(
            Session::Notify::Status::Success,
            QString("Exported all to %1 in %2 seconds").arg(fileName).arg(QString::number(elapsedSec, 'f', 2)));
    }
    else if (fileformats::isNative(fileName) && !fileformats::isPackageExport(fileName)) {
        session()->notifyStatus(Session::Notify::Status::Error, QString("Failed to export all: %1").arg(fileName));
    }
}

void
ViewerPrivate::exportSelected()
{
    const QList<SdfPath> selectedPaths = session()->selectionList()->paths();
    if (selectedPaths.isEmpty()) {
        session()->notifyStatus(Session::Notify::Status::Error, "Export Selected: No objects selected.");
        return;
    }

    QString exportDir = settings()->value("exportSelectedDir", QDir::homePath()).toString();
    QString currentFile = session()->filename();
    QString defaultName;

    if (!currentFile.isEmpty() && !fileformats::isRemoteIdentifier(currentFile)) {
        QFileInfo info(currentFile);
        defaultName = QString("%1 (Export selected).%2").arg(info.completeBaseName(), info.suffix());
        exportDir = info.absolutePath();
    }
    else {
        defaultName = QString("Untitled.%1").arg(fileformats::defaultExtension());
    }

    QString fileName = selectExportFile("Export Selected", QDir(exportDir).filePath(defaultName));

    if (fileName.isEmpty())
        return;

    if (QFileInfo(fileName).suffix().isEmpty())
        fileName += "." + fileformats::defaultExtension();

    QElapsedTimer timer;
    timer.start();

    if (exportFile(fileName, &selectedPaths)) {
        const double elapsedSec = timer.elapsed() / 1000.0;
        settings()->setValue("exportSelectedDir", QFileInfo(fileName).absolutePath());
        session()->notifyStatus(
            Session::Notify::Status::Success,
            QString("Exported selected to %1 in %2 seconds").arg(fileName).arg(QString::number(elapsedSec, 'f', 2)));
    }
    else if (fileformats::isNative(fileName) && !fileformats::isPackageExport(fileName)) {
        session()->notifyStatus(Session::Notify::Status::Error, QString("Failed to export selected: %1").arg(fileName));
    }
}

void
ViewerPrivate::exportVisible()
{
    QString exportDir = settings()->value("exportVisibleDir", QDir::homePath()).toString();
    QString currentFile = session()->filename();
    QString defaultName;

    if (!currentFile.isEmpty() && !fileformats::isRemoteIdentifier(currentFile)) {
        QFileInfo info(currentFile);
        defaultName = QString("%1 (Export visible).%2").arg(info.completeBaseName(), info.suffix());
        exportDir = info.absolutePath();
    }
    else {
        defaultName = QString("Untitled.%1").arg(fileformats::defaultExtension());
    }


    QString fileName = selectExportFile("Export Visible", QDir(exportDir).filePath(defaultName));

    if (fileName.isEmpty())
        return;

    if (QFileInfo(fileName).suffix().isEmpty())
        fileName += "." + fileformats::defaultExtension();

    QList<SdfPath> visiblePaths;
    {
        READ_LOCKER(locker, session()->stageLock(), "stageLock");

        const UsdStageRefPtr stage = session()->stageUnsafe();
        if (!stage)
            return;

        visiblePaths = stage::visiblePaths(stage);
    }

    QElapsedTimer timer;
    timer.start();

    if (exportFile(fileName, &visiblePaths)) {
        const double elapsedSec = timer.elapsed() / 1000.0;
        settings()->setValue("exportVisibleDir", QFileInfo(fileName).absolutePath());
        session()->notifyStatus(
            Session::Notify::Status::Success,
            QString("Exported visible to %1 in %2 seconds").arg(fileName).arg(QString::number(elapsedSec, 'f', 2)));
    }
    else if (fileformats::isNative(fileName) && !fileformats::isPackageExport(fileName)) {
        session()->notifyStatus(Session::Notify::Status::Error, QString("Failed to export visible: %1").arg(fileName));
    }
}

void
ViewerPrivate::exportImage()
{
    QString exportImageDir = settings()->value("exportImageDir", QDir::homePath()).toString();
    QImage image = renderView()->captureImage();

    QStringList filters;
    QList<QByteArray> formats = QImageWriter::supportedImageFormats();
    QString defaultFormat = "png";
    filters.append("PNG Files (*.png)");
    for (const QByteArray& format : formats) {
        QString ext = QString(format).toLower();
        if (ext != defaultFormat)
            filters.append(QString("%1 Files (*.%2)").arg(ext.toUpper(), ext));
    }
    filters.append("All Files (*)");

    QString filename = QFileDialog::getSaveFileName(d.viewer.data(), "Export Image",
                                                    exportImageDir + "/image." + defaultFormat, filters.join(";;"));

    if (filename.isEmpty())
        return;

    QString extension = QFileInfo(filename).suffix().toLower();
    if (extension.isEmpty()) {
        filename += "." + defaultFormat;
        extension = defaultFormat;
    }

    if (!formats.contains(extension.toUtf8())) {
        qWarning() << "unsupported file format: " << extension;
        filename = QFileInfo(filename).completeBaseName() + ".png";
        extension = defaultFormat;
    }

    if (image.save(filename, extension.toUtf8().constData()))
        settings()->setValue("exportImageDir", QFileInfo(filename).absolutePath());
    else
        qWarning() << "failed to save image: " << filename;
}

void
ViewerPrivate::reload()
{
    if (!session()->isLoaded())
        return;
    if (!saveChanges())
        return;

    QElapsedTimer timer;
    timer.start();

    if (!session()->reload()) {
        session()->notifyStatus(Session::Notify::Status::Error, "Failed to reload stage");
        return;
    }

    const double elapsedSec = timer.elapsed() / 1000.0;
    session()->commandStack()->clear();
    session()->notifyStatus(Session::Notify::Status::Success,
                            QString("Reloaded stage in %1 seconds").arg(QString::number(elapsedSec, 'f', 2)));
    clearChanges();
}

void
ViewerPrivate::close()
{
    if (!session()->isLoaded())
        return;
    if (!saveChanges())
        return;

    session()->commandStack()->clear();
    if (!session()->close())
        return;
    updateWindowTitle();
    clearChanges();
    enable(false);
}

void
ViewerPrivate::undo()
{
    session()->commandStack()->undo();
}

void
ViewerPrivate::redo()
{
    session()->commandStack()->redo();
}

void
ViewerPrivate::clear()
{
    session()->commandStack()->clear();
}

void
ViewerPrivate::copyImage()
{
    QImage image = renderView()->captureImage();
    QClipboard* clipboard = QGuiApplication::clipboard();
    clipboard->setImage(image);
}

void
ViewerPrivate::selectInDomain(SelectionDomain domain, bool invert)
{
    session()->commandStack()->execute(
        new Command(invert ? stageviz::selectInvert(domain) : stageviz::selectAll(domain)));
}

void
ViewerPrivate::populateSelectionTypes(QMenu* menu, bool invert)
{
    for (QAction* action : menu->actions()) {
        if (action->data().isValid())
            delete action;
    }

    QStringList types;
    {
        READ_LOCKER(locker, session()->stageLock(), "stageLock");
        const auto stage = session()->stageUnsafe();
        if (!stage)
            return;
        types = stage::primTypeNames(stage);
    }

    const QString prefix = invert ? QStringLiteral("editSelectInvert") : QStringLiteral("editSelectAll");
    auto addType = [this, menu, invert, &prefix](const QString& label, const QString& name, const TfToken& type) {
        QAction* action = menu->addAction(label);
        action->setData(true);
        action->setObjectName(prefix + name);
        connect(action, &QAction::triggered, this, [this, invert, type]() {
            selectInDomain({ SelectionDomain::Kind::PrimType, type }, invert);
        });
    };
    for (const QString& type : types)
        addType(type, QStringLiteral("Type_") + type, TfToken(type.toStdString()));
    menu->addSeparator()->setData(true);
    addType(tr("Untyped"), QStringLiteral("Untyped"), {});
}

void
ViewerPrivate::selectParent()
{
    const QList<SdfPath> paths = session()->selectionList()->paths();
    if (paths.size() != 1)
        return;

    SdfPath parentPath;
    {
        READ_LOCKER(locker, session()->stageLock(), "stageLock");

        const UsdStageRefPtr stage = session()->stageUnsafe();
        if (!stage)
            return;

        const SdfPath selectedPath = paths.first().IsPropertyPath() ? paths.first().GetPrimPath() : paths.first();
        if (selectedPath.IsEmpty() || selectedPath == SdfPath::AbsoluteRootPath())
            return;

        const UsdPrim prim = stage->GetPrimAtPath(selectedPath);
        if (!prim)
            return;

        const UsdPrim parent = prim.GetParent();
        if (!parent)
            return;

        parentPath = parent.GetPath();
    }

    if (!parentPath.IsEmpty())
        session()->commandStack()->execute(new Command(selectPaths(QList<SdfPath> { parentPath })));
}

void
ViewerPrivate::saveSettings()
{
    Qt::WindowStates windowState = d.viewer->windowState();
    windowState &= ~Qt::WindowMinimized;
    settings()->setValue("recentFiles", d.recentFiles);
    settings()->setValue("sceneStats", d.ui->hudSceneStats->isChecked());
    settings()->setValue("performanceStats", d.ui->hudPerformanceStats->isChecked());
    settings()->setValue("cameraAxis", d.ui->hudCameraAxis->isChecked());
    settings()->setValue("renderingSpaceVisible", d.ui->hudRenderingSpace->isChecked());
    settings()->setValue("viewTransformVisible", d.ui->hudViewTransform->isChecked());
    settings()->setValue("cameraName", d.ui->hudCameraName->isChecked());
    settings()->setValue("cameraDetails", session()->viewState()->cameraFilmbackLensEnabled());
    settings()->setValue("cameraExposureHud", session()->viewState()->cameraExposureEnabled());
    settings()->setValue("grid", d.ui->displayGrid->isChecked());
    settings()->setValue("sceneShaders", d.ui->useSceneShaders->isChecked());
    settings()->setValue("viewer/shelvesVisible", d.ui->viewShelves->isChecked());
    settings()->setValue("viewer/toolsVisible", d.ui->viewTools->isChecked());
    settings()->setValue("viewer/windowGeometry", d.viewer->saveGeometry());
    settings()->setValue("viewer/windowState", int(windowState));
    settings()->setValue("viewer/dockState", d.viewer->saveState());

    // Space temporarily maximizes the viewport. Do not persist that temporary
    // collapsed state as the user's normal splitter layout.
    if (d.ui->splitter && d.panelsHidden && d.panelSplitterSizes.size() == 3) {
        const QList<int> hiddenSizes = d.ui->splitter->sizes();
        d.ui->splitter->setSizes(d.panelSplitterSizes);
        settings()->setValue("viewer/splitterState", d.ui->splitter->saveState());
        d.ui->splitter->setSizes(hiddenSizes);
    }
    else if (d.ui->splitter) {
        settings()->setValue("viewer/splitterState", d.ui->splitter->saveState());
    }
}

void
ViewerPrivate::exit()
{
    d.viewer->close();
}

void
ViewerPrivate::showSelected()
{
    QList<SdfPath> paths = session()->selectionList()->paths();
    if (paths.size())
        session()->commandStack()->execute(new Command(showPaths(paths, false)));
}

void
ViewerPrivate::showRecursive()
{
    QList<SdfPath> paths = session()->selectionList()->paths();
    if (paths.size())
        session()->commandStack()->execute(new Command(showPaths(paths, true)));
}

void
ViewerPrivate::hideSelected()
{
    QList<SdfPath> paths = session()->selectionList()->paths();
    if (paths.size())
        session()->commandStack()->execute(new Command(hidePaths(paths, false)));
}

void
ViewerPrivate::hideRecursive()
{
    QList<SdfPath> paths = session()->selectionList()->paths();
    if (paths.size())
        session()->commandStack()->execute(new Command(hidePaths(paths, true)));
}

void
ViewerPrivate::selectVisibleCapture()
{
    renderView()->capturePaths();
}

void
ViewerPrivate::selectVisibleSelect()
{
    QList<SdfPath> paths = renderView()->visibleCapturePaths();
    if (!paths.isEmpty())
        session()->commandStack()->execute(new Command(selectPaths(paths)));
}

void
ViewerPrivate::selectVisibleClear()
{
    renderView()->clearVisibleCapture();
}

void
ViewerPrivate::stageUpY()
{
    session()->commandStack()->execute(new Command(stageUp(Session::StageUp::Y)));
}

void
ViewerPrivate::stageUpZ()
{
    session()->commandStack()->execute(new Command(stageUp(Session::StageUp::Z)));
}

void
ViewerPrivate::payloadLoad()
{
    const QList<SdfPath> selectedPaths = session()->selectionList()->paths();
    if (selectedPaths.isEmpty())
        return;

    QList<SdfPath> payloadPaths;
    {
        READ_LOCKER(locker, session()->stageLock(), "stageLock");
        const UsdStageRefPtr stage = session()->stageUnsafe();
        if (!stage)
            return;
        payloadPaths = stage::resolvePayloadPaths(stage, selectedPaths);
    }

    if (!payloadPaths.isEmpty()) {
        session()->commandStack()->execute(new Command(loadPayloads(payloadPaths)));
        updateSelection(session()->selectionList()->paths());
    }
}

void
ViewerPrivate::payloadUnload()
{
    const QList<SdfPath> selectedPaths = session()->selectionList()->paths();
    if (selectedPaths.isEmpty())
        return;

    QList<SdfPath> payloadPaths;
    {
        READ_LOCKER(locker, session()->stageLock(), "stageLock");
        const UsdStageRefPtr stage = session()->stageUnsafe();
        if (!stage)
            return;
        payloadPaths = stage::resolvePayloadPaths(stage, selectedPaths);
    }

    if (!payloadPaths.isEmpty()) {
        session()->commandStack()->execute(new Command(unloadPayloads(payloadPaths)));
        updateSelection(session()->selectionList()->paths());
    }
}

void
ViewerPrivate::payloadLoadNeighbors()
{
    const QList<SdfPath> paths = session()->selectionList()->paths();
    if (!paths.isEmpty()) {
        session()->commandStack()->execute(new Command(loadNeighborPayloads(paths)));
        updateSelection(session()->selectionList()->paths());
    }
}

void
ViewerPrivate::payloadSelect()
{
    if (!session()->selectionList()->paths().isEmpty())
        session()->commandStack()->execute(new Command(selectPayload()));
}

void
ViewerPrivate::layerSelect()
{
    if (!session()->selectionList()->paths().isEmpty())
        session()->commandStack()->execute(new Command(selectLayer()));
}

void
ViewerPrivate::payloadInvert()
{
    if (!session()->selectionList()->paths().isEmpty())
        session()->commandStack()->execute(new Command(selectInvertInPayload()));
}

void
ViewerPrivate::layerInvert()
{
    if (!session()->selectionList()->paths().isEmpty())
        session()->commandStack()->execute(new Command(selectInvertInLayer()));
}

void
ViewerPrivate::newPrim(const TfToken& typeName)
{
    if (typeName.IsEmpty())
        return;

    SdfPath parentPath = SdfPath::AbsoluteRootPath();
    const QList<SdfPath> paths = session()->selectionList()->paths();

    if (paths.size() == 1)
        parentPath = paths.first().IsPropertyPath() ? paths.first().GetPrimPath() : paths.first();
    else if (paths.size() > 1)
        parentPath = paths.first().GetParentPath();

    if (parentPath.IsEmpty())
        return;

    const QString name = QString::fromStdString(typeName.GetString());

    constexpr bool selectCreated = false;
    Command command = typeName == TfToken("Mesh")             ? newMeshPath(parentPath, name, selectCreated)
                      : typeName == TfToken("Points")         ? newPointsPath(parentPath, name, selectCreated)
                      : typeName == TfToken("BasisCurves")    ? newBasisCurvesPath(parentPath, name, selectCreated)
                      : typeName == TfToken("NurbsCurves")    ? newNurbsCurvesPath(parentPath, name, selectCreated)
                      : typeName == TfToken("NurbsPatch")     ? newNurbsPatchPath(parentPath, name, selectCreated)
                      : typeName == TfToken("PointInstancer") ? newPointInstancerPath(parentPath, name, selectCreated)
                                                              : newPrimPath(parentPath, name, typeName, selectCreated);

    session()->commandStack()->execute(new Command(std::move(command)));
}

void
ViewerPrivate::newLight(LightType type, const QString& name)
{
    session()->commandStack()->execute(new Command(newLightPath(schemaPrimParent(), name, type)));
}

void
ViewerPrivate::newCamera()
{
    double metersPerUnit;
    {
        READ_LOCKER(locker, session()->stageLock(), "stageLock");
        const auto stage = session()->stageUnsafe();
        if (!stage)
            return;
        metersPerUnit = UsdGeomGetStageMetersPerUnit(stage);
    }
    GfCamera camera;
    const double millimetersToStageUnits = 0.001 / metersPerUnit;
    camera.SetHorizontalAperture(static_cast<float>(36.0 * millimetersToStageUnits / GfCamera::APERTURE_UNIT));
    camera.SetVerticalAperture(static_cast<float>(24.0 * millimetersToStageUnits / GfCamera::APERTURE_UNIT));
    camera.SetFocalLength(static_cast<float>(50.0 * millimetersToStageUnits / GfCamera::FOCAL_LENGTH_UNIT));
    camera.SetFStop(0.0f);
    const auto* viewCamera = session()->viewState()->viewCamera();
    GfMatrix4d transform(1.0);
    // USD cameras are Y-up and look down local -Z.
    if (session()->stageUp() == Session::StageUp::Z)
        transform.SetRotate(GfRotation(GfVec3d::XAxis(), 90.0));
    camera.SetTransform(transform);
    camera.SetClippingRange(
        GfRange1f(static_cast<float>(viewCamera->nearClipping()), static_cast<float>(viewCamera->farClipping())));
    camera.SetFocusDistance(static_cast<float>(viewCamera->cameraDistance()));
    const auto time = UsdTimeCode(renderView()->timeCode());
    session()->commandStack()->execute(
        new Command(newCameraPath(schemaPrimParent(), QStringLiteral("Camera"), camera, time)));
}

SdfPath
ViewerPrivate::schemaPrimParent()
{
    SdfPath parent = SdfPath::AbsoluteRootPath();
    {
        READ_LOCKER(locker, session()->stageLock(), "stageLock");
        const auto paths = stage::objectPaths(session()->stageUnsafe(), session()->selectionList()->paths());
        if (!paths.isEmpty()) {
            parent = paths.size() == 1 ? paths.first().GetPrimPath() : paths.first().GetParentPath();
            auto prim = session()->stageUnsafe()->GetPrimAtPath(parent);
            if (paths.size() == 1 && prim && !prim.IsA<UsdGeomXform>() && !prim.IsA<UsdGeomScope>()) {
                parent = parent.GetParentPath();
                prim = session()->stageUnsafe()->GetPrimAtPath(parent);
            }
            while (prim && (prim.IsInstanceProxy() || prim.IsInstance())) {
                parent = parent.GetParentPath();
                prim = session()->stageUnsafe()->GetPrimAtPath(parent);
            }
        }
    }
    return parent;
}

void
ViewerPrivate::newXform()
{
    SdfPath parentPath = SdfPath::AbsoluteRootPath();
    const QList<SdfPath> paths = path::minimalRootPaths(session()->selectionList()->paths());

    if (paths.isEmpty() || paths.contains(SdfPath::AbsoluteRootPath()))
        return;

    parentPath = paths.first().GetParentPath();

    if (!parentPath.IsEmpty())
        session()->commandStack()->execute(new Command(newXformPath(parentPath, "Xform")));
}

void
ViewerPrivate::copySelected()
{
    const QList<SdfPath> paths = session()->selectionList()->paths();
    if (paths.isEmpty())
        return;

    session()->commandStack()->execute(new Command(copyPaths(paths)));
}

void
ViewerPrivate::instanceSelected()
{
    const QList<SdfPath> paths = session()->selectionList()->paths();
    if (paths.isEmpty())
        return;

    session()->commandStack()->execute(new Command(instancePaths(paths)));
}

void
ViewerPrivate::deleteSelected()
{
    session()->commandStack()->execute(new Command(deletePaths(session()->selectionList()->paths())));
}

void
ViewerPrivate::isolate(bool checked)
{
    const QList<SdfPath> paths = (checked && !session()->selectionList()->paths().isEmpty())
                                     ? session()->selectionList()->paths()
                                     : QList<SdfPath>();
    session()->commandStack()->execute(new Command(isolatePaths(paths)));
}

void
ViewerPrivate::frameAll()
{
    if (!session()->isLoaded())
        return;

    const GfBBox3d bbox = renderView()->framingBounds();
    if (bbox.GetRange().IsEmpty())
        return;

    session()->viewState()->frameCamera(bbox);
}

void
ViewerPrivate::frameSelected()
{
    const QList<SdfPath> paths = session()->selectionList()->paths();
    if (paths.isEmpty())
        return;

    const GfBBox3d bbox = renderView()->framingBounds(paths);
    if (bbox.GetRange().IsEmpty())
        return;

    session()->viewState()->frameCamera(bbox);
}

void
ViewerPrivate::resetView()
{
    if (session()->isLoaded())
        session()->viewState()->resetCamera();
}

void
ViewerPrivate::select(bool checked)
{
    Q_UNUSED(checked);

    renderView()->setMoveEnabled(false);
    renderView()->setRotateEnabled(false);
    renderView()->setScaleEnabled(false);
}

void
ViewerPrivate::move(bool checked)
{
    renderView()->setMoveEnabled(checked);
}

void
ViewerPrivate::rotate(bool checked)
{
    renderView()->setRotateEnabled(checked);
}

void
ViewerPrivate::scale(bool checked)
{
    renderView()->setScaleEnabled(checked);
}

void
ViewerPrivate::cameraLight(bool checked)
{
    session()->viewState()->setDefaultCameraLightEnabled(checked);
}

void
ViewerPrivate::domeLight(bool checked)
{
    session()->viewState()->setDefaultDomeLightEnabled(checked);
}

void
ViewerPrivate::domeBackground(bool checked)
{
    session()->viewState()->setDomeLightCameraVisibility(checked);
}

void
ViewerPrivate::ambientOcclusion(bool checked)
{
    settings()->setValue("ambientOcclusionEnabled", checked);
    session()->viewState()->setAmbientOcclusionEnabled(checked);
}

void
ViewerPrivate::loadDomeTexture()
{
    ViewState* state = session()->viewState();
    if (!state)
        return;

    const QString current = state->domeLightTexture();
    const QString directory = current.isEmpty() ? settings()->value("domeLightDir", QDir::homePath()).toString()
                                                : QFileInfo(current).absolutePath();
    const QString filename = QFileDialog::getOpenFileName(d.viewer.data(), "Load HDRI", directory,
                                                          "HDR Images (*.hdr *.exr);;All Files (*)");

    if (filename.isEmpty())
        return;

    settings()->setValue("domeLightDir", QFileInfo(filename).absolutePath());
    state->setDomeLightTexture(QFileInfo(filename).absoluteFilePath());
    state->setDefaultDomeLightEnabled(true);
}

void
ViewerPrivate::clearDomeTexture()
{
    ViewState* state = session()->viewState();
    if (!state)
        return;

    state->setDomeLightTexture(QString());
    state->setDefaultDomeLightEnabled(false);
}

void
ViewerPrivate::useDefaultDomeTexture()
{
    ViewState* state = session()->viewState();
    if (!state)
        return;

    state->setDomeLightTexture(QString());
    state->setDefaultDomeLightEnabled(true);
    updateDockAction(d.ui->lightUseDefaultDomeTexture, true);
}

void
ViewerPrivate::sceneLights(bool checked)
{
    session()->viewState()->setSceneLightsEnabled(checked);
}

void
ViewerPrivate::useSceneShaders(bool checked)
{
    session()->viewState()->setSceneMaterialsEnabled(checked);
}

void
ViewerPrivate::materialScene()
{
    ViewState* state = session()->viewState();
    state->setOverrideMaterial(SdfPath());
    state->setMaterialMode(ViewState::All);
}

void
ViewerPrivate::materialChrome()
{
    session()->viewState()->setOverrideMaterial(SdfPath("/Materials/Chrome"));
}

void
ViewerPrivate::materialGlossy()
{
    session()->viewState()->setOverrideMaterial(SdfPath("/Materials/Glossy"));
}

void
ViewerPrivate::materialReflection()
{
    session()->viewState()->setOverrideMaterial(SdfPath("/Materials/Reflection"));
}

void
ViewerPrivate::togglePanels()
{
    if (!d.ui->splitter)
        return;

    if (!d.panelsHidden) {
        const QList<int> sizes = d.ui->splitter->sizes();
        if (sizes.size() == 3 && (sizes[0] > 0 || sizes[2] > 0))
            d.panelSplitterSizes = sizes;

        const int total = std::max(1, d.ui->splitter->width());
        d.ui->splitter->setSizes({ 0, total, 0 });
        d.panelsHidden = true;
    }
    else {
        QList<int> sizes = d.panelSplitterSizes;
        if (sizes.size() != 3 || (sizes[0] <= 0 && sizes[2] <= 0)) {
            const int left = kDefaultSidePanelWidth;
            const int right = kDefaultSidePanelWidth;
            const int total = std::max(1, d.ui->splitter->width());
            sizes = { left, std::max(kMinimumCenterPanelWidth, total - left - right), right };
        }

        d.ui->splitter->setSizes(sizes);
        d.panelsHidden = false;
    }

    renderView()->setFocus();
}

void
ViewerPrivate::grid(bool checked)
{
    session()->viewState()->setGridEnabled(checked);
}

void
ViewerPrivate::renderShaded()
{
    session()->viewState()->setRenderMode(ViewState::Shaded);
}

void
ViewerPrivate::updateDisplayButton()
{
    const auto state = session()->viewState();
    d.ui->viewportDisplay->setChecked(d.viewportDisplayMenuOpen || !state->showGuides() || !state->showProxy()
                                      || !state->showRender() || state->materialPurpose() != MaterialPurpose::Preview);
}

void
ViewerPrivate::showDisplayMenu()
{
    QMenu menu(d.ui->viewportDisplay);
    menu.setObjectName("viewportDisplayMenu");
    menu.addAction(tr("Purposes"))->setEnabled(false);
    auto* defaultPurpose = menu.addAction(tr("Default"));
    defaultPurpose->setObjectName("viewportPurposeDefault");
    defaultPurpose->setCheckable(true);
    defaultPurpose->setChecked(true);
    defaultPurpose->setEnabled(false);
    defaultPurpose->setToolTip(tr("USD always includes geometry with default purpose."));
    const auto state = session()->viewState();
    const auto addPurpose = [&](const QString& label, const QString& name, auto getter, auto setter) {
        auto* action = menu.addAction(label);
        action->setObjectName(name);
        action->setCheckable(true);
        action->setChecked((state->*getter)());
        connect(action, &QAction::toggled, &menu, [state, setter](bool checked) { (state->*setter)(checked); });
        connect(state, &ViewState::purposesChanged, &menu,
                [state, action, getter]() { action->setChecked((state->*getter)()); });
    };
    addPurpose(tr("Render"), "viewportPurposeRender", &ViewState::showRender, &ViewState::setShowRender);
    addPurpose(tr("Proxy"), "viewportPurposeProxy", &ViewState::showProxy, &ViewState::setShowProxy);
    addPurpose(tr("Guide"), "viewportPurposeGuide", &ViewState::showGuides, &ViewState::setShowGuides);
    menu.addSeparator();
    menu.addAction(tr("Material purposes"))->setEnabled(false);
    auto* choices = new QActionGroup(&menu);
    const QList<std::pair<MaterialPurpose, QString>> purposes { { MaterialPurpose::Default, tr("Default") },
                                                                { MaterialPurpose::Preview, tr("Preview") },
                                                                { MaterialPurpose::Full, tr("Full") } };
    for (const auto& [purpose, title] : purposes) {
        auto* action = menu.addAction(title);
        action->setObjectName(QStringLiteral("viewportMaterialPurpose_") + materialPurposeName(purpose));
        action->setCheckable(true);
        choices->addAction(action);
        action->setChecked(state->materialPurpose() == purpose);
        connect(action, &QAction::triggered, &menu, [state, purpose] { state->setMaterialPurpose(purpose); });
    }
    d.viewportDisplayMenuOpen = true;
    updateDisplayButton();
    menu.exec(d.ui->viewportDisplay->mapToGlobal(QPoint(0, d.ui->viewportDisplay->height())));
    d.viewportDisplayMenuOpen = false;
    updateDisplayButton();
}

void
ViewerPrivate::renderWireframe()
{
    session()->viewState()->setRenderMode(ViewState::Wireframe);
}

void
ViewerPrivate::renderClay(bool checked)
{
    ViewState* state = session()->viewState();
    if (checked) {
        state->setMaterialMode(ViewState::Clay);
    }
    else if (state->materialMode() == ViewState::Clay) {
        state->setMaterialMode(ViewState::All);
    }
}

void
ViewerPrivate::complexityLow()
{
    session()->viewState()->setComplexityLevel(ViewState::Low);
}

void
ViewerPrivate::complexityMedium()
{
    session()->viewState()->setComplexityLevel(ViewState::Medium);
}

void
ViewerPrivate::complexityHigh()
{
    session()->viewState()->setComplexityLevel(ViewState::High);
}

void
ViewerPrivate::complexityVeryHigh()
{
    session()->viewState()->setComplexityLevel(ViewState::VeryHigh);
}

void
ViewerPrivate::toggleConsole(bool checked)
{
    if (!d.consoleDialog)
        return;

    if (checked)
        showDialog(d.consoleDialog);
    else
        d.consoleDialog->hide();
}

void
ViewerPrivate::openAbout()
{
    QFile file(":/text/resources/Copyright.txt");
    QString details;
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        qWarning() << "failed to open copyright resource:" << file.errorString();
    }
    else {
        QTextStream in(&file);
        details = in.readAll();
    }
    updateToolsSuppressed(true, true);

    MessageDialog::about(d.viewer.data(), QString("%1 %2").arg(PROJECT_NAME).arg(PROJECT_VERSION), PROJECT_COPYRIGHT,
                         details, GITHUB_URL);

    updateToolsSuppressed(false, true);
}

void
ViewerPrivate::checkUpdates()
{
    auto compareVersion = [](const QString& version, const QString& other) {
        auto parseVersion = [](QString value) {
            value.remove(QRegularExpression(QStringLiteral("^[^0-9]*")));

            QVector<int> parts;
            const QStringList tokens = value.split('.', Qt::SkipEmptyParts);
            for (const QString& token : tokens) {
                bool ok = false;
                const int number = token.toInt(&ok);
                parts.append(ok ? number : 0);
            }
            return parts;
        };

        const QVector<int> a = parseVersion(version);
        const QVector<int> b = parseVersion(other);
        const qsizetype n = std::max(a.size(), b.size());

        for (qsizetype i = 0; i < n; ++i) {
            const int ai = (i < a.size()) ? a[i] : 0;
            const int bi = (i < b.size()) ? b[i] : 0;
            if (ai < bi)
                return -1;
            if (ai > bi)
                return 1;
        }

        return 0;
    };

    auto* github = new GithubClient(this);

    connect(github, &GithubClient::releasesReceived, this,
            [this, github, compareVersion](const QList<Github::Release>& releases) {
                github->deleteLater();

                if (releases.isEmpty()) {
                    qWarning() << "no github releases found";
                    return;
                }

                const Github::Release& latest = releases.first();

                if (compareVersion(PROJECT_VERSION, latest.tag) < 0) {
                    const QString skipTag = settings()->value("skipTag", QString()).toString();

                    if (skipTag == latest.tag)
                        return;

                    if (latest.assets.isEmpty()) {
                        qWarning() << "no github release assets found";
                        return;
                    }

                    const QString title = QString("There is a new version of %1 available").arg(PROJECT_NAME);
                    const QString heading = tr("What's new in version %1").arg(latest.tag);
                    const QString details = latest.notes;

                    const bool download = MessageDialog::update(d.viewer.data(), title, heading, details,
                                                                latest.url.toString());

                    if (download) {
                        const Github::Asset& asset = latest.assets.first();
                        QDesktopServices::openUrl(asset.url);
                    }
                    else {
                        settings()->setValue("skipTag", latest.tag);
                    }

                    return;
                }

                MessageDialog::information(
                    d.viewer.data(), QString("%1 is up to date").arg(PROJECT_NAME),
                    tr("You are running the latest version of %1 %2.").arg(PROJECT_NAME).arg(PROJECT_VERSION));
            });

    connect(github, &GithubClient::errorOccurred, this, [github](const QString& error) {
        qWarning() << "github error:" << error;
        github->deleteLater();
    });

    github->setUrl(GITHUB_URL);
}

void
ViewerPrivate::openDocumentation()
{
    QDesktopServices::openUrl(QUrl(QStringLiteral(GITHUB_URL "/blob/master/README.md")));
}

void
ViewerPrivate::openPythonApiReference()
{
    QDesktopServices::openUrl(QUrl(QStringLiteral(GITHUB_URL "/blob/master/skills/references/python-api.md")));
}

void
ViewerPrivate::openPythonDialogsReference()
{
    QDesktopServices::openUrl(QUrl(QStringLiteral(GITHUB_URL "/blob/master/skills/references/python-dialogs.md")));
}

void
ViewerPrivate::openAgentSkill()
{
    QDesktopServices::openUrl(QUrl(QStringLiteral(GITHUB_URL "/blob/master/skills/SKILL.md")));
}

void
ViewerPrivate::openMcpServer()
{
    QDesktopServices::openUrl(QUrl(QStringLiteral(GITHUB_URL "/blob/master/docs/MCP.md")));
}

void
ViewerPrivate::reportIssue()
{
    QDesktopServices::openUrl(QUrl(QStringLiteral(GITHUB_URL "/issues")));
}

void
ViewerPrivate::backgroundColor()
{
    ViewState* state = session()->viewState();
    if (!state)
        return;

    QColor color = QColorDialog::getColor(state->backgroundColor(), d.viewer.data(), "Select color");
    if (!color.isValid())
        return;

    state->setBackgroundColor(color);
    settings()->setValue("backgroundColor", color.name());
}

void
ViewerPrivate::updateSelection(const QList<SdfPath>& paths)
{
    PerfScope perfScope("ui.selection_actions");
    const bool hasSelection = !paths.isEmpty();
    d.ui->editSelectInvert->setEnabled(hasSelection);
    d.ui->editSelectInvertGeometry->setEnabled(hasSelection);
    d.ui->editSelectInvertMenu->menuAction()->setEnabled(hasSelection);
    d.ui->editCopySelected->setEnabled(hasSelection);
    const QList<SdfPath> xformPaths = path::minimalRootPaths(paths);
    d.ui->parentXform->setEnabled(session()->isLoaded() && !xformPaths.isEmpty()
                                  && !xformPaths.contains(SdfPath::AbsoluteRootPath()));
    bool canInstance = hasSelection;

    bool canSelectParent = false;
    if (hasSelection) {
        READ_LOCKER(locker, session()->stageLock(), "stageLock");

        const UsdStageRefPtr stage = session()->stageUnsafe();
        if (stage) {
            // Eligibility depends on root coverage, not depth/lexical ordering.
            for (const SdfPath& selectedPath : path::stableRootPaths(paths)) {
                const SdfPath primPath = selectedPath.IsPropertyPath() ? selectedPath.GetPrimPath() : selectedPath;
                if (!stage::canUseAsNativeInstanceRoot(stage->GetPrimAtPath(primPath))) {
                    canInstance = false;
                    break;
                }
            }

            if (paths.size() == 1) {
                const SdfPath selectedPath = paths.first().IsPropertyPath() ? paths.first().GetPrimPath()
                                                                            : paths.first();
                if (!selectedPath.IsEmpty() && selectedPath != SdfPath::AbsoluteRootPath()) {
                    const UsdPrim prim = stage->GetPrimAtPath(selectedPath);
                    canSelectParent = prim && bool(prim.GetParent());
                }
            }
        }
        else {
            canInstance = false;
        }
    }
    d.ui->editInstanceSelected->setEnabled(canInstance);
    d.ui->editSelectParent->setEnabled(canSelectParent);

    d.ui->menuPayloads->setProperty("selectionMenuDirty", true);
    // Old variant shortcuts must not act on the previous selection.
    for (QAction* action : d.ui->menuPayloads->actions()) {
        if (!action || !action->property("variantMenu").toBool() || !action->menu())
            continue;
        for (QAction* setAction : action->menu()->actions()) {
            if (!setAction || !setAction->menu())
                continue;
            for (QAction* valueAction : setAction->menu()->actions())
                valueAction->setShortcut(QKeySequence());
        }
    }
}

void
ViewerPrivate::refreshPayloadMenu()
{
    if (!d.ui->menuPayloads->property("selectionMenuDirty").toBool())
        return;

    d.ui->menuPayloads->setProperty("selectionMenuDirty", false);
    const QList<SdfPath> paths = session()->selectionList()->paths();
    QList<QAction*> staleActions;
    for (QAction* action : d.ui->menuPayloads->actions()) {
        if (action && action->property("variantMenu").toBool())
            staleActions.append(action);
    }

    for (QAction* action : staleActions) {
        if (QMenu* menu = action->menu()) {
            for (QAction* childAction : menu->actions()) {
                if (QMenu* childMenu = childAction->menu()) {
                    for (QAction* valueAction : childMenu->actions())
                        valueAction->setShortcut(QKeySequence());
                }

                childAction->setShortcut(QKeySequence());
            }

            d.ui->menuPayloads->removeAction(action);
            menu->deleteLater();
        }
        else {
            action->setShortcut(QKeySequence());
            d.ui->menuPayloads->removeAction(action);
            action->deleteLater();
        }
    }

    d.ui->editPayloadLoad->setEnabled(false);
    d.ui->editPayloadUnload->setEnabled(false);
    d.ui->editPayloadLoadNeighbors->setEnabled(false);
    d.ui->editPayloadSelect->setEnabled(false);
    d.ui->editLayerSelect->setEnabled(false);
    d.ui->editPayloadInvert->setEnabled(false);
    d.ui->editLayerInvert->setEnabled(false);

    if (paths.isEmpty())
        return;

    QList<SdfPath> payloadPaths;
    QList<SdfPath> nearestPayloadPaths;
    QList<SdfPath> layerPayloadPaths;
    payload::PayloadVariantTargets variantTargets;
    bool canLoadSelected = false;
    bool canUnloadSelected = false;

    {
        READ_LOCKER(locker, session()->stageLock(), "stageLock");

        const UsdStageRefPtr stage = session()->stageUnsafe();
        if (!stage)
            return;

        payloadPaths = stage::resolvePayloadPaths(stage, paths);
        nearestPayloadPaths = stage::nearestPayloadPaths(stage, paths);

        const SdfLayerHandle editLayer = stage->GetEditTarget().GetLayer();
        if (editLayer)
            layerPayloadPaths = stage::nearestLayerPayloadPaths(stage, editLayer, paths);

        variantTargets = payload::payloadVariantTargets(stage, paths);

        for (const SdfPath& payloadPath : payloadPaths) {
            if (!stage::isPayload(stage, payloadPath))
                continue;

            if (stage::isLoaded(stage, payloadPath))
                canUnloadSelected = true;
            else
                canLoadSelected = true;

            if (canLoadSelected && canUnloadSelected)
                break;
        }
    }

    const bool hasNearestPayloadSelection = !nearestPayloadPaths.isEmpty();
    const bool hasLayerPayloadSelection = !layerPayloadPaths.isEmpty();

    d.ui->editPayloadLoad->setEnabled(canLoadSelected);
    d.ui->editPayloadUnload->setEnabled(canUnloadSelected);
    d.ui->editPayloadLoadNeighbors->setEnabled(hasNearestPayloadSelection);
    d.ui->editPayloadSelect->setEnabled(hasNearestPayloadSelection);
    d.ui->editLayerSelect->setEnabled(hasLayerPayloadSelection);
    d.ui->editPayloadInvert->setEnabled(hasNearestPayloadSelection);
    d.ui->editLayerInvert->setEnabled(hasLayerPayloadSelection);

    if (variantTargets.isEmpty())
        return;

    QAction* separator = d.ui->menuPayloads->addSeparator();
    separator->setProperty("variantMenu", true);

    QMenu* variantMenu = d.ui->menuPayloads->addMenu("Variant");
    variantMenu->menuAction()->setProperty("variantMenu", true);

    int index = 0;

    for (auto setIt = variantTargets.cbegin(); setIt != variantTargets.cend(); ++setIt) {
        const QString& setName = setIt.key();

        QMenu* setMenu = variantMenu->addMenu(setName);

        for (auto valueIt = setIt.value().cbegin(); valueIt != setIt.value().cend(); ++valueIt) {
            const QString& value = valueIt.key();
            const QList<SdfPath> targets = valueIt.value();

            QAction* action = setMenu->addAction(value);

            if (index < 9) {
                const int key = Qt::Key_1 + index;

                action->setShortcut(QKeySequence(Qt::SHIFT | key));
                action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
                action->setAutoRepeat(false);

                d.viewer->addAction(action);
            }

            QObject::connect(action, &QAction::triggered, d.viewer, [this, targets, setName, value]() {
                if (targets.isEmpty())
                    return;

                session()->commandStack()->execute(new Command(loadPayloads(targets, setName, value)));
                d.ui->menuPayloads->setProperty("selectionMenuDirty", true);
            });

            ++index;
        }
    }
}
void
ViewerPrivate::updatePreserveState(bool enabled)
{
    d.ui->filePreserveState->blockSignals(true);
    d.ui->filePreserveState->setChecked(enabled);
    d.ui->filePreserveState->blockSignals(false);
    settings()->setValue("preserveState", enabled);
    updateLayerState();
}

void
ViewerPrivate::updateMaterialMode(ViewState::MaterialMode mode)
{
    const SdfPath overridePath = session()->viewState()->overrideMaterial();

    updateDockAction(d.ui->materialScene, mode == ViewState::All);
    updateDockAction(d.ui->displayRenderClay, mode == ViewState::Clay);
    updateDockAction(d.ui->materialChrome, mode == ViewState::Override && overridePath == SdfPath("/Materials/Chrome"));
    updateDockAction(d.ui->materialGlossy, mode == ViewState::Override && overridePath == SdfPath("/Materials/Glossy"));
    updateDockAction(d.ui->materialReflection,
                     mode == ViewState::Override && overridePath == SdfPath("/Materials/Reflection"));
}

void
ViewerPrivate::updateMask(const QList<SdfPath>& paths)
{
    SignalGuard::Scope guard(this);
    d.ui->displayIsolate->setChecked(!paths.isEmpty());
}

void
ViewerPrivate::updatePrims(const NoticeBatch& batch)
{
    d.ui->menuPayloads->setProperty("selectionMenuDirty", true);
    if (!batch.entries.isEmpty()) {
        {
            READ_LOCKER(locker, session()->stageLock(), "stageLock");
            const UsdStageRefPtr stage = session()->stageUnsafe();
            if (stage && stage->GetRootLayer() && stage->GetEditTarget().GetLayer() == stage->GetRootLayer())
                d.rootChanged = true;
        }
        refreshModifiedFromLayers();
    }
    updateSaveActions();
}

void
ViewerPrivate::updateStage(UsdStageRefPtr stage, Session::LoadPolicy policy, Session::StageStatus status)
{
    if (!stage || status == Session::StageStatus::Loaded)
        resetRenderStatus();
    d.ui->menuPayloads->setProperty("selectionMenuDirty", true);
    if (!stage || status == Session::StageStatus::Loaded)
        d.rootChanged = false;

    d.loadPolicy = policy;
    d.ui->policyAll->setChecked(policy == Session::LoadPolicy::All);
    d.ui->policyPayload->setChecked(policy == Session::LoadPolicy::None);

    settings()->setValue("loadType", policy == Session::LoadPolicy::All ? "all" : "payload");

    if (status == Session::StageStatus::Loaded)
        enable(true);
    updateSaveActions();
}

void
ViewerPrivate::updateEditLayer(SdfLayerHandle layer)
{
    Q_UNUSED(layer);
    refreshModifiedFromLayers();
    updateWindowTitle();
    updateSaveActions();
}

void
ViewerPrivate::updateAuxiliary(UsdStageRefPtr auxiliary)
{
    renderView()->updateAuxiliary(auxiliary);
}

void
ViewerPrivate::updateStageUp(Session::StageUp stageUp)
{
    d.ui->editStageUpY->setChecked(stageUp == Session::StageUp::Y);
    d.ui->editStageUpZ->setChecked(stageUp == Session::StageUp::Z);
}

void
ViewerPrivate::captureReady(qint64 elapsed)
{
    session()->notifyStatus(Session::Notify::Status::Success, QStringLiteral("Capture finished in %1 ms").arg(elapsed));
}

void
ViewerPrivate::renderProgress(qulonglong pending, qulonglong total, bool ready, qint64 elapsed, bool showImmediately)
{
    if (!session()->stage()) {
        resetRenderStatus();
        return;
    }
    if (pending) {
        if (!d.renderCompiling) {
            if (d.renderStatusRevision && d.renderStatusRevision == d.statusRevision)
                statusReady();
            d.renderCompiling = true;
            d.renderStatusClock.start();
            d.renderFirstFrameMs = elapsed;
            d.totalMaterials = 0;
            d.renderStatusDelay.start();
        }
        d.pendingMaterials = pending;
        if (showImmediately) {
            d.showMaterialAssignmentStatus = true;
            d.totalMaterials = pending;
            d.renderStatusDelay.stop();
        }
        if (d.showMaterialAssignmentStatus)
            d.totalMaterials = std::max(d.totalMaterials, pending);
        else
            d.totalMaterials = std::max({ d.totalMaterials, total, pending });
        if (!d.renderStatusDelay.isActive())
            updateRenderStatus();
    }
    else if (ready) {
        const bool preparing = d.renderCompiling;
        const qint64 duration = preparing ? d.renderStatusClock.elapsed() + d.renderFirstFrameMs : elapsed;
        d.renderStatusDelay.stop();
        d.renderCompiling = false;
        d.showMaterialAssignmentStatus = false;
        if (duration >= kRenderElapsedThresholdMs)
            showRenderStatus(QStringLiteral("Render elapsed: %1 ms").arg(duration), kRenderStatusTimeoutMs);
        else if (preparing && d.renderStatusRevision && d.renderStatusRevision == d.statusRevision)
            statusReady();
    }
    else if (d.renderCompiling) {
        d.pendingMaterials = 0;
        if (!d.renderStatusDelay.isActive())
            updateRenderStatus();
    }
}

void
ViewerPrivate::showRenderStatus(const QString& message, int timeout)
{
    if (d.statusPriority)
        return;
    const quint64 revision = ++d.statusRevision;
    d.renderStatusRevision = revision;
    d.ui->statusbar->setStyleSheet(QString());
    d.ui->statusbar->showMessage(QStringLiteral(" %1").arg(message));
    if (timeout) {
        QTimer::singleShot(timeout, this, [this, revision]() {
            if (revision == d.statusRevision)
                statusReady();
        });
    }
}

void
ViewerPrivate::updateRenderStatus()
{
    if (d.renderCompiling)
        showRenderStatus(QStringLiteral("Preparing materials %1 / %2")
                             .arg(d.totalMaterials - d.pendingMaterials)
                             .arg(d.totalMaterials));
}

void
ViewerPrivate::resetRenderStatus()
{
    d.renderStatusDelay.stop();
    d.renderCompiling = false;
    d.showMaterialAssignmentStatus = false;
    d.pendingMaterials = 0;
    d.totalMaterials = 0;
    if (d.renderStatusRevision && d.renderStatusRevision == d.statusRevision)
        statusReady();
    d.renderStatusRevision = 0;
}

void
ViewerPrivate::statusMessage(const QString& message)
{
    QStatusBar* bar = d.ui->statusbar;
    if (!bar || message.isEmpty())
        return;

    d.statusPriority = true;
    ++d.statusRevision;
    bar->setStyleSheet(QString());
    bar->showMessage(QStringLiteral(" %1").arg(message));
}

void
ViewerPrivate::statusReady()
{
    QStatusBar* bar = d.ui->statusbar;
    if (!bar)
        return;

    ++d.statusRevision;
    bar->setStyleSheet(QString());
    d.statusPriority = false;
    bar->showMessage(QStringLiteral(" Ready"));
    if (d.renderCompiling && !d.renderStatusDelay.isActive())
        updateRenderStatus();
}

void
ViewerPrivate::notifyStatusChanged(Session::Notify::Status status, const QString& message, const QString& details)
{
    QStatusBar* bar = d.ui->statusbar;
    if (!bar)
        return;

    const bool hasError = (status == Session::Notify::Status::Error);
    const bool hasWarning = (status == Session::Notify::Status::Warning);
    d.statusPriority = hasError || hasWarning;

    const char* level = hasError ? "Error" : hasWarning ? "Warning" : "Info";

    QString logText = QString("[%1] %2").arg(QString::fromLatin1(level), message);
    if (!details.isEmpty())
        logText += QString("\n%1").arg(details);

    if (hasError || hasWarning) {
        std::fprintf(stderr, "%s\n", logText.toUtf8().constData());
        std::fflush(stderr);
    }
    else {
        std::fprintf(stdout, "%s\n", logText.toUtf8().constData());
        std::fflush(stdout);
    }

    const QString text = hasError     ? QString(" Error: %1").arg(message)
                         : hasWarning ? QString(" Warning: %1").arg(message)
                                      : QString(" %1").arg(message);
    const int timeoutMs = hasError ? kErrorMessageTimeoutMs : kStatusMessageTimeoutMs;

    if (hasError || hasWarning) {
        const UI::ColorRole role = hasError ? UI::ColorRole::Error : UI::ColorRole::Warning;
        const QColor color = ui()->color(role);
        bar->setStyleSheet(QStringLiteral("QStatusBar { background-color: rgba(%1, %2, %3, %4); }"
                                          "QStatusBar::item { border: none; }")
                               .arg(color.red())
                               .arg(color.green())
                               .arg(color.blue())
                               .arg(color.alpha()));
    }
    else {
        bar->setStyleSheet(QString());
    }

    const quint64 revision = ++d.statusRevision;
    bar->showMessage(text, timeoutMs);

    QTimer::singleShot(timeoutMs, this, [this, revision]() {
        if (revision != d.statusRevision)
            return;
        statusReady();
    });
}

void
ViewerPrivate::updateToolsModal()
{
    const QWidget* modal = QApplication::activeModalWidget();
    updateToolsSuppressed(modal != nullptr);
}

void
ViewerPrivate::updateToolsSuppressed(bool suppressed, bool animated)
{
    if (d.toolsSuppressed == suppressed)
        return;

    d.toolsSuppressed = suppressed;

    if (suppressed) {
        d.toolWidgets.clear();

        const QWidget* modal = QApplication::activeModalWidget();

        for (QWidget* widget : QApplication::topLevelWidgets()) {
            bool ownsModal = false;
            for (const QWidget* owner = modal; owner; owner = owner->parentWidget())
                ownsModal |= owner == widget;
            if (!widget || ownsModal || !widget->isVisible())
                continue;

            if (!(widget->windowFlags() & Qt::Tool))
                continue;

            QWidget* parent = widget->parentWidget();
            while (parent && parent != d.viewer)
                parent = parent->parentWidget();

            if (parent != d.viewer)
                continue;

            ToolWidget state;
            state.widget = widget;
            state.opacity = widget->windowOpacity();
            state.enabled = widget->isEnabled();
            state.geometry = widget->saveGeometry();
            d.toolWidgets.append(state);

            widget->setEnabled(false);
        }

        if (animated && !d.toolWidgets.isEmpty()) {
            QParallelAnimationGroup group;

            for (const ToolWidget& state : std::as_const(d.toolWidgets)) {
                if (!state.widget)
                    continue;

                auto* animation = new QPropertyAnimation(state.widget, "windowOpacity", &group);
                animation->setDuration(kToolOpacityAnimationDurationMs);
                animation->setStartValue(state.widget->windowOpacity());
                animation->setEndValue(0.0);
                animation->setEasingCurve(QEasingCurve::InOutQuad);
                group.addAnimation(animation);
            }

            if (group.animationCount() > 0) {
                QEventLoop loop;
                connect(&group, &QParallelAnimationGroup::finished, &loop, &QEventLoop::quit);
                group.start();
                loop.exec();
            }
        }
        else {
            for (const ToolWidget& state : std::as_const(d.toolWidgets)) {
                if (state.widget)
                    state.widget->setWindowOpacity(0.0);
            }
        }

        for (const ToolWidget& state : std::as_const(d.toolWidgets)) {
            if (state.widget)
                state.widget->hide();
        }

        return;
    }

    const QList<ToolWidget> widgets = d.toolWidgets;
    d.toolWidgets.clear();

    for (const ToolWidget& state : widgets) {
        if (!state.widget)
            continue;

        state.widget->setWindowOpacity(0.0);
        state.widget->show();

        if (!state.geometry.isEmpty())
            state.widget->restoreGeometry(state.geometry);

        state.widget->raise();
    }

    if (animated && !widgets.isEmpty()) {
        QParallelAnimationGroup group;

        for (const ToolWidget& state : widgets) {
            if (!state.widget)
                continue;

            auto* animation = new QPropertyAnimation(state.widget, "windowOpacity", &group);
            animation->setDuration(kToolOpacityAnimationDurationMs);
            animation->setStartValue(0.0);
            animation->setEndValue(state.opacity);
            animation->setEasingCurve(QEasingCurve::InOutQuad);
            group.addAnimation(animation);
        }

        if (group.animationCount() > 0) {
            QEventLoop loop;
            connect(&group, &QParallelAnimationGroup::finished, &loop, &QEventLoop::quit);
            group.start();
            loop.exec();
        }
    }
    else {
        for (const ToolWidget& state : widgets) {
            if (state.widget)
                state.widget->setWindowOpacity(state.opacity);
        }
    }

    for (const ToolWidget& state : widgets) {
        if (state.widget)
            state.widget->setEnabled(state.enabled);
    }
}

void
ViewerPrivate::updateDockAction(QAction* action, bool checked)
{
    if (!action)
        return;
    action->blockSignals(true);
    action->setChecked(checked);
    action->blockSignals(false);
}

void
ViewerPrivate::updateStageChanged(bool stageChanged)
{
    d.stageChanged = stageChanged;
    // The active layer can become clean or dirty while the document stays dirty.
    updateWindowTitle();
}

void
ViewerPrivate::refreshModifiedFromLayers()
{
    bool anyLayerModified = false;
    bool sessionLayerDirty = false;
    // filename() takes the stage read lock itself. Re-entering that lock while
    // a command worker is waiting to write can deadlock both threads.
    const bool anonymousDocument = session()->filename().isEmpty();
    {
        READ_LOCKER(locker, session()->stageLock(), "stageLock");
        const UsdStageRefPtr stage = session()->stageUnsafe();
        if (stage) {
            sessionLayerDirty = stage->GetSessionLayer() && stage->GetSessionLayer()->IsDirty();
            const SdfLayerHandle rootLayer = stage->GetRootLayer();
            const SdfLayerHandle editLayer = stage->GetEditTarget().GetLayer();
            for (const SdfLayerHandle& layer : stage->GetLayerStack(false)) {
                if (layer) {
                    const bool anonymousRoot = layer == rootLayer && layer->IsAnonymous() && anonymousDocument
                                               && !d.rootChanged && layer->GetSubLayerPaths().empty();
                    if (anonymousRoot) {
                        continue;
                    }
                    if (layer->IsDirty()) {
                        anyLayerModified = true;
                    }
                }
            }
        }
    }
    const bool stageChanged = anyLayerModified || sessionLayerDirty;
    updateStageChanged(stageChanged);
}

void
ViewerPrivate::updateLayerState()
{
    refreshModifiedFromLayers();
    updateSaveActions();
}

QStringList
ViewerPrivate::saveTargets(const QString& rootFilename, bool includeRoot, bool includeAnonymous) const
{
    QStringList result;
    READ_LOCKER(locker, session()->stageLock(), "stageLock");
    const UsdStageRefPtr stage = session()->stageUnsafe();
    if (!stage)
        return result;

    const SdfLayerHandle rootLayer = stage->GetRootLayer();
    for (const SdfLayerHandle& layer : stage->GetLayerStack(false)) {
        if (!layer || (layer == rootLayer && !includeRoot)
            || (layer != rootLayer && !layer->IsDirty() && !(includeAnonymous && layer->IsAnonymous())))
            continue;

        QString path;
        if (layer == rootLayer && !rootFilename.isEmpty())
            path = QFileInfo(rootFilename).absoluteFilePath();
        else if (layer->IsAnonymous())
            path = tr("anonymous layer");
        else
            path = QString::fromStdString(layer->GetRealPath());

        QString name = QString::fromStdString(layer->GetDisplayName());
        if (name.isEmpty())
            name = layer == rootLayer ? tr("Root layer") : tr("Layer");
        result.append(QStringLiteral("%1 — %2").arg(name, path));
    }
    return result;
}

QList<ChangesDialog::Entry>
ViewerPrivate::changesEntries() const
{
    QList<ChangesDialog::Entry> entries;
    const QString currentFilename = session()->filename();
    const QString targetRoot = currentFilename;
    READ_LOCKER(locker, session()->stageLock(), "stageLock");
    const auto stage = session()->stageUnsafe();
    if (!stage)
        return entries;
    const auto root = stage->GetRootLayer();
    {
        const auto stack = stage->GetLayerStack(false);
        QSet<QString> local;
        QSet<QString> included;
        for (const auto& layer : stack) {
            const auto id = QString::fromStdString(layer->GetIdentifier());
            local.insert(id);
            if (layer == root || layer->IsDirty() || layer->IsAnonymous())
                included.insert(id);
        }
        QList<SdfLayerHandle> ordered;
        QHash<QString, QString> parents;
        std::function<void(const SdfLayerHandle&, const QString&)> visit = [&](const auto& layer, const auto& parent) {
            if (!layer)
                return;
            const auto id = QString::fromStdString(layer->GetIdentifier());
            if (!local.contains(id) || parents.contains(id))
                return;
            parents.insert(id, parent);
            ordered.append(layer);
            for (const auto& path : layer->GetSubLayerPaths())
                visit(SdfLayer::FindRelativeToLayer(layer, path), id);
        };
        visit(root, QString());
        // Include unchanged ancestors as context for nested changed layers.
        for (const auto& id : QSet<QString>(included)) {
            auto parent = parents.value(id);
            while (!parent.isEmpty() && !included.contains(parent)) {
                included.insert(parent);
                parent = parents.value(parent);
            }
        }
        for (const auto& layer : ordered) {
            const bool isRoot = layer == root;
            const auto id = QString::fromStdString(layer->GetIdentifier());
            if (!included.contains(id))
                continue;
            ChangesDialog::Entry entry;
            entry.identifier = id;
            entry.parentIdentifier = parents.value(id);
            entry.type = isRoot ? ChangesDialog::Type::RootLayer : ChangesDialog::Type::Sublayer;
            entry.name = isRoot && !targetRoot.isEmpty()       ? QFileInfo(targetRoot).fileName()
                         : isRoot && currentFilename.isEmpty() ? tr("Untitled")
                                                               : QString::fromStdString(layer->GetDisplayName());
            entry.changes = layer->IsAnonymous() ? tr("New layer")
                            : layer->IsDirty()   ? tr("USD edits")
                                                 : tr("No USD edits");
            entry.location = isRoot && !targetRoot.isEmpty() ? targetRoot
                             : layer->IsAnonymous()          ? tr("No filename")
                                                             : QString::fromStdString(layer->GetRealPath());
            const bool anonymousSublayer = !isRoot && layer->IsAnonymous();
            const bool writable = layer->IsAnonymous() ? layer->PermissionToEdit() : layer->PermissionToSave();
            const bool writesLayer = layer->IsDirty() || layer->IsAnonymous()
                                     || (isRoot && !QFileInfo::exists(targetRoot));
            entry.canSave = !anonymousSublayer && (!writesLayer || writable);
            entry.status = !writesLayer                     ? tr("Unchanged")
                           : anonymousSublayer              ? tr("Save layer as first")
                           : !writable                      ? tr("Read-only")
                           : isRoot && targetRoot.isEmpty() ? tr("Choose filename on save")
                           : layer->IsDirty()               ? tr("Modified")
                           : isRoot                         ? tr("Saved with stage")
                                                            : tr("Unchanged");
            entries.append(entry);
        }
    }
    if (const auto layer = stage->GetSessionLayer(); layer && layer->IsDirty()) {
        ChangesDialog::Entry entry;
        entry.identifier = QString::fromStdString(layer->GetIdentifier());
        entry.name = tr("USD session layer");
        entry.type = ChangesDialog::Type::SessionLayer;
        entry.changes = tr("Temporary USD opinions");
        entry.location = tr("In memory");
        entry.status = tr("Not saved by this operation");
        entry.canSave = false;
        entries.append(entry);
    }
    return entries;
}

bool
ViewerPrivate::needsChangesDialog() const
{
    // Keep actionable diagnostics for layers that cannot be saved by this operation.
    for (const auto& entry : changesEntries()) {
        if (!entry.canSave)
            return true;
    }
    READ_LOCKER(locker, session()->stageLock(), "stageLock");
    const auto stage = session()->stageUnsafe();
    if (!stage)
        return false;
    for (const auto& layer : stage->GetLayerStack(false)) {
        if (layer && layer != stage->GetRootLayer() && layer->IsDirty())
            return true;
    }
    return false;
}

bool
ViewerPrivate::confirmSaveAll() const
{
    if (!needsChangesDialog())
        return true;
    const QString filename = session()->filename();
    ChangesDialog dialog(d.viewer.data());
    dialog.setWindowTitle(tr("Save all layers"));
    dialog.setDocumentName(filename.isEmpty() ? tr("Untitled") : QFileInfo(filename).fileName());
    dialog.setEntries(changesEntries());
    dialog.setDiscardAllowed(false);
    dialog.exec();
    return dialog.choice() == ChangesDialog::Result::Save;
}

void
ViewerPrivate::updateRecentFiles(const QString& filename)
{
    d.recentFiles.removeAll(filename);
    d.recentFiles.prepend(filename);
    const int maxRecent = 10;
    while (d.recentFiles.size() > maxRecent)
        d.recentFiles.removeLast();
    settings()->setValue("recentFiles", d.recentFiles);
    initRecentFiles();
}

void
ViewerPrivate::updateWindowTitle()
{
    const QString currentFilename = session()->filename();
    d.ui->fileRevealInFolder->setEnabled(!currentFilename.isEmpty() && QFileInfo::exists(currentFilename));

#ifdef QT_DEBUG
    const QString title = QStringLiteral("%1 %2 (%3 %4)")
                              .arg(QStringLiteral(PROJECT_NAME), QStringLiteral(PROJECT_VERSION),
                                   QStringLiteral(PROJECT_CONFIG), QStringLiteral(PROJECT_DATE));
#else
    const QString title = QStringLiteral("%1 %2").arg(QStringLiteral(PROJECT_NAME), QStringLiteral(PROJECT_VERSION));
#endif

    if (!session()->isLoaded()) {
        d.viewer->setWindowTitle(title);
        return;
    }

    const QString filename = session()->filename();
    QString name = filename.isEmpty() ? QStringLiteral("Untitled") : QFileInfo(filename).fileName();
    QString activeLayerName;
    {
        READ_LOCKER(locker, session()->stageLock(), "stageLock");
        const UsdStageRefPtr stage = session()->stageUnsafe();
        if (stage) {
            const SdfLayerHandle rootLayer = stage->GetRootLayer();
            const SdfLayerHandle editLayer = stage->GetEditTarget().GetLayer();
            if (editLayer && editLayer != rootLayer) {
                const std::string realPath = editLayer->GetRealPath();
                activeLayerName = realPath.empty() ? QString::fromStdString(editLayer->GetDisplayName())
                                                   : QFileInfo(QString::fromStdString(realPath)).fileName();
                if (activeLayerName.isEmpty())
                    activeLayerName = QString::fromStdString(editLayer->GetIdentifier());
                if (editLayer->IsDirty())
                    activeLayerName.prepend(QLatin1Char('*'));
            }
        }
    }
    if (d.stageChanged)
        name.prepend(QLatin1Char('*'));
    if (!activeLayerName.isEmpty())
        name += QStringLiteral(" (%1)").arg(activeLayerName);

    d.viewer->setWindowTitle(QStringLiteral("%1: %2").arg(title, name));
}

void
ViewerPrivate::updateSaveActions()
{
    bool loaded = false;
    bool canSaveActive = false;
    bool hasEditLayer = false;
    {
        READ_LOCKER(locker, session()->stageLock(), "stageLock");
        const UsdStageRefPtr stage = session()->stageUnsafe();
        if (stage) {
            loaded = true;
            const SdfLayerHandle layer = stage->GetEditTarget().GetLayer();
            hasEditLayer = bool(layer);
            canSaveActive = layer && layer->IsDirty()
                            && ((layer->IsAnonymous()
                                 || fileformats::isRemoteIdentifier(QString::fromStdString(layer->GetIdentifier())))
                                    ? layer->PermissionToEdit()
                                    : layer->PermissionToSave()
                                          && !QString::fromStdString(layer->GetRealPath()).isEmpty());
            if (layer && layer->IsAnonymous() && !layer->PermissionToEdit()) {
                d.ui->fileLayerSave->setToolTip(tr("The active anonymous layer is locked."));
            }
            else if (layer && layer->IsAnonymous()) {
                d.ui->fileLayerSave->setToolTip(tr("Save the active anonymous layer to a file."));
            }
            else if (layer && !layer->PermissionToSave()) {
                d.ui->fileLayerSave->setToolTip(tr("The active edit layer is not writable."));
            }
            else if (layer && !layer->IsDirty()) {
                d.ui->fileLayerSave->setToolTip(tr("The active edit layer has no unsaved changes."));
            }
            else {
                d.ui->fileLayerSave->setToolTip(tr("Save the active edit layer."));
            }
        }
    }
    d.ui->fileLayerSave->setEnabled(canSaveActive);
    d.ui->fileLayerSaveAs->setEnabled(loaded && hasEditLayer);
    d.ui->fileLayerSaveCopyAs->setEnabled(loaded && hasEditLayer);
    d.ui->fileLayerSaveAll->setEnabled(loaded);
}

bool
ViewerPrivate::saveFile()
{
    const QString filename = session()->filename();
    if (filename.isEmpty() || fileformats::isRemoteIdentifier(filename)) {
        saveStageAs();
        return !hasChanges();
    }

    const QStringList targets = saveTargets();
    QElapsedTimer timer;
    timer.start();

    if (session()->saveToFile(filename)) {
        const double elapsedSec = timer.elapsed() / 1000.0;
        d.layerDialog->refreshLayers();
        refreshModifiedFromLayers();
        updateSaveActions();
        session()->notifyStatus(Session::Notify::Status::Success,
                                tr("Saved all layers for %1 (%2 file(s)) in %3 seconds")
                                    .arg(filename)
                                    .arg(targets.size())
                                    .arg(elapsedSec, 0, 'f', 2),
                                targets.join(QLatin1Char('\n')));
        return true;
    }
    session()->notifyStatus(Session::Notify::Status::Error, QString("Failed to save file: %1").arg(filename));
    return false;
}

bool
ViewerPrivate::saveChanges()
{
    refreshModifiedFromLayers();
    if (!hasChanges())
        return true;
    const QString name = session()->filename().isEmpty() ? "Untitled" : QFileInfo(session()->filename()).fileName();

    updateToolsSuppressed(true, true);

    d.viewer->raise();
    d.viewer->activateWindow();
    d.viewer->setFocus();

    ChangesDialog::Result result = ChangesDialog::Result::Cancel;
    if (needsChangesDialog()) {
        ChangesDialog dialog(d.viewer.data());
        dialog.setDocumentName(name);
        dialog.setEntries(changesEntries());
        dialog.exec();
        result = dialog.choice();
    }
    else {
        const auto choice = MessageDialog::saveQuestion(d.viewer.data(), tr("Save changes?"),
                                                        tr("Save changes to %1 before closing?").arg(name));
        if (choice == MessageDialog::SaveResult::Save)
            result = ChangesDialog::Result::Save;
        else if (choice == MessageDialog::SaveResult::DontSave)
            result = ChangesDialog::Result::Discard;
    }

    updateToolsSuppressed(false, true);

    switch (result) {
    case ChangesDialog::Result::Save: return saveFile();

    case ChangesDialog::Result::Discard: return true;

    case ChangesDialog::Result::Cancel:
    default: return false;
    }
}

void
ViewerPrivate::clearChanges()
{
    updateStageChanged(false);
}

bool
ViewerPrivate::hasChanges() const
{
    return d.stageChanged;
}

Viewer::Viewer(QWidget* parent)
    : QMainWindow(parent)
    , p(new ViewerPrivate())
{
    p->d.viewer = this;
    p->init();
}

Viewer::~Viewer() = default;

void
Viewer::setArguments(const QStringList& arguments)
{
    p->d.arguments = arguments;

    for (int i = 0; i < arguments.size(); ++i) {
        if (arguments[i] == "--open" && i + 1 < arguments.size()) {
            const QString filename = arguments[i + 1];
            if (!filename.isEmpty()) {
                openFile(filename);
                return;
            }
        }
    }

    if (arguments.size() == 2) {
        QString arg = arguments[1];
        const QString protocolPrefix = "stageviz://";
        if (arg.startsWith(protocolPrefix, Qt::CaseInsensitive)) {
            QString pathEncoded = arg.mid(protocolPrefix.length());
            QString decodedPath = QUrl::fromPercentEncoding(pathEncoded.toUtf8());
#ifdef Q_OS_WIN
            decodedPath = QDir::fromNativeSeparators(decodedPath);
#endif
            openFile(decodedPath);
            return;
        }
        openFile(arg);
    }
}

void
Viewer::openFile(const QString& filename)
{
    if (filename.isEmpty())
        return;

    const QFileInfo fileInfo(filename);

    if (!fileformats::isRemoteIdentifier(filename) && (!fileInfo.exists() || !fileInfo.isFile())) {
        session()->notifyStatus(Session::Notify::Status::Error, QString("File does not exist: %1").arg(filename));
        return;
    }

    if (!fileformats::supports(filename)) {
        session()->notifyStatus(Session::Notify::Status::Error,
                                QString("Unsupported file format: %1").arg(fileInfo.suffix()));
        return;
    }

    if (!p->saveChanges())
        return;

    p->loadFile(filename);
}

void
Viewer::closeEvent(QCloseEvent* event)
{
    if (!p->saveChanges()) {
        event->ignore();
        return;
    }

    const QString filename = session()->filename();
    if (p->d.ui->filePreserveState->isChecked() && session()->isStateDirty() && !filename.isEmpty()
        && !fileformats::isRemoteIdentifier(filename)
        && !session()->saveState(QFileInfo(filename + ".session").absoluteFilePath())) {
        session()->notifyStatus(Session::Notify::Status::Error, tr("Could not save state for %1").arg(filename));
        event->ignore();
        return;
    }

    p->saveSettings();

    if (p->d.progressDialog) {
        p->d.progressDialog->hide();
        p->d.progressDialog->close();
    }

    if (p->d.pythonDialog) {
        p->d.pythonDialog->hide();
        p->d.pythonDialog->close();
    }

    if (p->d.consoleDialog) {
        p->d.consoleDialog->hide();
        p->d.consoleDialog->close();
    }

    if (p->d.materialDialog) {
        p->d.materialDialog->hide();
        p->d.materialDialog->close();
    }

    if (p->d.layerDialog) {
        p->d.layerDialog->hide();
        p->d.layerDialog->close();
    }

    event->accept();
}

void
Viewer::dragEnterEvent(QDragEnterEvent* event)
{
    if (!p->importLocations(event->mimeData()).isEmpty())
        event->acceptProposedAction();
    else
        event->ignore();
}

void
Viewer::dropEvent(QDropEvent* event)
{
    if (!event)
        return;
    const QStringList filenames = p->importLocations(event->mimeData());
    if (filenames.isEmpty()) {
        event->ignore();
        return;
    }

    QMenu menu(this);
    menu.setObjectName("fileDropMenu");

    QAction* openAction = menu.addAction("Open");
    openAction->setObjectName("dropOpen");
    openAction->setEnabled(filenames.size() == 1);

    menu.addSeparator();

    QAction* mergeAction = menu.addAction("Merge into stage");
    QAction* mergeFlattenedAction = menu.addAction("Merge flattened");
    mergeAction->setObjectName("dropMergeStage");
    mergeFlattenedAction->setObjectName("dropMergeFlattened");

    menu.addSeparator();

    QAction* mergeReferenceAction = menu.addAction("Merge as reference");
    QAction* mergePayloadAction = menu.addAction("Merge as payload");
    mergeReferenceAction->setObjectName("dropMergeReference");
    mergePayloadAction->setObjectName("dropMergePayload");
    const bool nativeOnly = std::all_of(filenames.cbegin(), filenames.cend(), fileformats::isNative);
    mergeReferenceAction->setEnabled(nativeOnly);
    mergePayloadAction->setEnabled(nativeOnly);

    QAction* selected = menu.exec(mapToGlobal(event->position().toPoint()));

    if (!selected) {
        event->ignore();
        return;
    }

    if (selected == openAction) {
        if (!p->saveChanges()) {
            event->ignore();
            return;
        }

        p->loadFile(filenames.first());
    }
    else {
        // Commands may change selection; retain the user's original target
        // for every composition arc in this drop.
        const auto mode = selected == mergeAction            ? ViewerPrivate::ImportMode::Stage
                          : selected == mergeFlattenedAction ? ViewerPrivate::ImportMode::Flattened
                          : selected == mergeReferenceAction ? ViewerPrivate::ImportMode::Reference
                                                             : ViewerPrivate::ImportMode::Payload;
        p->importFiles(filenames, mode, p->compositionTarget());
    }

    event->acceptProposedAction();
}

}  // namespace stageviz

#include "viewer.moc"
