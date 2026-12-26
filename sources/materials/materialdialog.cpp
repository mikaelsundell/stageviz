// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell
// https://github.com/mikaelsundell/stageviz

#include "materialdialog.h"
#include "application.h"
#include "colormanagement.h"
#include "commandmaterial.h"
#include "commandprim.h"
#include "commandproperty.h"
#include "commandstack.h"
#include "materialbrowser.h"
#include "materialgraph.h"
#include "materialrenderer.h"
#include "materialtree.h"
#include "materialutils.h"
#include "mime.h"
#include "notice.h"
#include "perfscope.h"
#include "qtutils.h"
#include "selectionlist.h"
#include "session.h"
#include "settings.h"
#include "tabwidget.h"
#include "tracelocks.h"
#include "ui.h"
#include "usdutils.h"
#include "viewstate.h"
#include <OpenImageIO/imagebuf.h>
#include <OpenImageIO/imagebufalgo.h>
#include <QAction>
#include <QCursor>
#include <QDateTime>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QHash>
#include <QLayout>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QPalette>
#include <QPen>
#include <QPixmap>
#include <QPointer>
#include <QSet>
#include <QSizePolicy>
#include <QSplitter>
#include <QStringList>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <optional>
#include <pxr/base/gf/colorSpace.h>
#include <pxr/base/gf/matrix3f.h>
#include <pxr/base/vt/value.h>
#include <pxr/usd/ar/resolver.h>
#include <pxr/usd/ar/resolverContextBinder.h>
#include <pxr/usd/sdf/assetPath.h>
#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/sdf/layerUtils.h>
#include <pxr/usd/sdf/schema.h>
#include <pxr/usd/usd/primRange.h>
#include <pxr/usd/usd/tokens.h>
#include <pxr/usd/usdShade/materialBindingAPI.h>
#include <set>
#include <vector>

// generated files
#include "ui_materialdialog.h"

PXR_NAMESPACE_USING_DIRECTIVE

namespace stageviz {


class MaterialDialogPrivate : public QObject {
public:
    class GridGraphScene;

    explicit MaterialDialogPrivate(MaterialDialog* dialog);
    ~MaterialDialogPrivate() override;

    void init();
    void refresh(bool followSelection = true);
    void updatePrims(const NoticeBatch& batch);
    void updateSelection();
    void updatePropertySwatch();
    QImage imageNodePreview(const MaterialNodeInfo& node);
    void updateNodeHeader(const SdfPath& path, const QString& name, const QString& type, const QString& shaderId);
    void revealMaterialNetwork();
    void openMaterialGraph(const SdfPath& materialPath);
    void closeMaterialGraph(int index);
    void refreshGraphs();
    MaterialGraph* currentGraph() const;
    void selectGraphNode(const SdfPath& path);
    void connectGraphSockets(const SdfPath& inputPath, const SdfPath& sourceOutputPath);
    SdfLayerRefPtr swatchNetwork(const SdfPath& materialPath, bool force = false);
    void requestSwatch(int row);
    void updateSwatch(const QString& materialPath, const QImage& image);
    void previewFloat(const QString& parameter, double value);
    void previewColor(const QString& parameter, const QColor& value);
    void previewFloatInputs(const QList<SdfPath>& inputPaths, double value);
    void previewColorInputs(const QList<SdfPath>& inputPaths, const QColor& value);
    void editFloat(const QString& parameter, double value);
    void editColor(const QString& parameter, const QColor& value);
    void editFloatInputs(const QList<SdfPath>& inputPaths, double value);
    void editColorInputs(const QList<SdfPath>& inputPaths, const QColor& value);
    bool ensureInputs(const QList<SdfPath>& inputPaths);
    void disconnectInputs(const QList<SdfPath>& inputPaths);
    void clearInputs(const QList<SdfPath>& inputPaths);
    void connectShaderNode(const SdfPath& inputPath, const QString& shaderId, const QString& nodeName,
                           const TfToken& outputName);
    void connectMaterialXNode(const SdfPath& inputPath, const QString& nodeDef, const QString& nodeName);
    void showNewMaterialMenu(QWidget* anchor, const QPoint& globalPosition = QPoint());
    void createPreviewSurface();
    void createStandardSurface();
    void createOpenPBRSurface();
    void createGltfPbr();
    void loadMaterialX();
    void applyToSelection();
    void selectFromStage(bool materialsOnly = false);
    void deleteMaterials();
    void renameMaterial(const SdfPath& path, const QString& name);
    void setStatus(const QString& text);
    bool eventFilter(QObject* object, QEvent* event) override;

    static bool usesNativeSurfacePreview(const QString& shaderId);
    static QString oiioColorSpace(const OIIO::ImageSpec& spec);
    static QString automaticTextureColorSpace(const OIIO::ImageSpec& spec);
    static int namedChannel(const OIIO::ImageSpec& spec, const QStringList& names);
    static QImage loadTextureWithOpenImageIO(const QString& filename, const QString& taggedColorSpace);

    struct Data {
        QHash<QString, QPointer<MaterialGraph>> graphs;
        QHash<QString, SdfLayerRefPtr> swatchNetworks;
        bool graphTopologyDirty = true;
        bool documentRetargeted = false;
        bool layoutInitialized = false;
        bool followSelectionPending = false;
        SdfPath previewNode;
        MaterialNodeInfo previewNodeInfo;
        QHash<QString, QImage> texturePreviewCache;
        QStringList texturePreviewCacheOrder;
        QTimer* refreshTimer = nullptr;
        SdfPath pendingMaterialSelection;
        SdfPath pendingRenameSource;
        SdfPath pendingRenameDestination;
        QScopedPointer<Ui_MaterialDialog> ui;
        QScopedPointer<GridGraphScene> graphScene;
        QPointer<TabWidget> tabs;
        QPointer<QGraphicsView> graphView;
        QPointer<MaterialRenderer> renderer;
        QPointer<MaterialDialog> dialog;
    };

    Data d;
};

class MaterialDialogPrivate::GridGraphScene : public QGraphicsScene {
public:
    using QGraphicsScene::QGraphicsScene;

protected:
    void drawBackground(QPainter* painter, const QRectF& rect) override;
};

MaterialDialogPrivate::MaterialDialogPrivate(MaterialDialog* dialog)
{
    d.dialog = dialog;
    init();
}

MaterialDialogPrivate::~MaterialDialogPrivate() = default;

void
MaterialDialogPrivate::GridGraphScene::drawBackground(QPainter* painter, const QRectF& rect)
{
    if (!painter)
        return;

    painter->fillRect(rect, stageviz::ui()->color(UI::ColorRole::Graph));

    constexpr qreal spacing = 24.0;
    const qreal left = std::floor(rect.left() / spacing) * spacing;
    const qreal top = std::floor(rect.top() / spacing) * spacing;

    QColor grid = stageviz::ui()->color(UI::ColorRole::Grid);
    grid.setAlpha(72);

    QPen gridPen(grid, 1.0);
    gridPen.setCosmetic(true);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);
    painter->setPen(gridPen);

    for (qreal x = left; x <= rect.right(); x += spacing)
        painter->drawLine(QPointF(x, rect.top()), QPointF(x, rect.bottom()));
    for (qreal y = top; y <= rect.bottom(); y += spacing)
        painter->drawLine(QPointF(rect.left(), y), QPointF(rect.right(), y));

    painter->restore();
}

bool
MaterialDialogPrivate::usesNativeSurfacePreview(const QString& shaderId)
{
    return shaderId == QStringLiteral("UsdPreviewSurface")
           || shaderId == QStringLiteral("ND_UsdPreviewSurface_surfaceshader")
           || shaderId == QStringLiteral("ND_standard_surface_surfaceshader")
           || shaderId == QStringLiteral("ND_open_pbr_surface_surfaceshader")
           || shaderId == QStringLiteral("ND_gltf_pbr_surfaceshader");
}

QString
MaterialDialogPrivate::oiioColorSpace(const OIIO::ImageSpec& spec)
{
    QString value = QString::fromStdString(spec.get_string_attribute("oiio:ColorSpace"));
    if (value.isEmpty())
        value = QString::fromStdString(spec.get_string_attribute("ColorSpace"));
    return value.trimmed();
}

QString
MaterialDialogPrivate::automaticTextureColorSpace(const OIIO::ImageSpec& spec)
{
    const QString tagged = oiioColorSpace(spec);
    if (!tagged.isEmpty())
        return tagged;

    if (spec.format.basetype == OIIO::TypeDesc::HALF || spec.format.basetype == OIIO::TypeDesc::FLOAT
        || spec.format.basetype == OIIO::TypeDesc::DOUBLE) {
        return QStringLiteral("linear");
    }
    return QStringLiteral("sRGB");
}

int
MaterialDialogPrivate::namedChannel(const OIIO::ImageSpec& spec, const QStringList& names)
{
    for (int channel = 0; channel < spec.nchannels; ++channel) {
        const QString name = QString::fromStdString(spec.channelnames[channel]).toLower();
        for (const QString& candidate : names) {
            if (name == candidate)
                return channel;
        }
    }
    return -1;
}

QImage
MaterialDialogPrivate::loadTextureWithOpenImageIO(const QString& filename, const QString& taggedColorSpace)
{
    OIIO::ImageBuf source(filename.toStdString());
    if (!source.read(0, 0, true, OIIO::TypeDesc::FLOAT))
        return {};

    const OIIO::ImageSpec& spec = source.spec();
    if (spec.width <= 0 || spec.height <= 0 || spec.nchannels <= 0)
        return {};

    const QString sourceColorSpace = taggedColorSpace.isEmpty() ? automaticTextureColorSpace(spec) : taggedColorSpace;
    const QString canonical = MaterialUtils::canonicalMaterialXColorSpace(sourceColorSpace.toLower());
    const TfToken token(canonical.toStdString());
    const GfColorSpace srgb(GfColorSpaceNames->SRGBRec709);
    const bool bypass = token == GfColorSpaceNames->SRGBRec709 || token == GfColorSpaceNames->Raw
                        || token == GfColorSpaceNames->Data || token == GfColorSpaceNames->Identity
                        || canonical == QStringLiteral("none") || canonical == QStringLiteral("srgb")
                        || canonical == QStringLiteral("s-rgb");
    std::optional<GfColorSpace> managedSource;
    if (!bypass) {
        const GfColorSpace linearRec709(GfColorSpaceNames->LinearRec709);
        if (token == GfColorSpaceNames->LinearRec709 || canonical == QStringLiteral("linear"))
            managedSource = linearRec709;
        // The bundled MaterialX rec709_display transform uses a 2.4 power curve.
        else if (canonical == QStringLiteral("rec709_display"))
            managedSource.emplace(token, linearRec709.GetRGBToXYZ(), 2.4f, 0.0f);
        else if (GfColorSpace::IsValid(token) && token != GfColorSpaceNames->Unknown)
            managedSource.emplace(token);
    }

    OIIO::ImageBuf converted;
    const OIIO::ImageBuf* display = &source;
    if (!bypass && !managedSource
        && OIIO::ImageBufAlgo::colorconvert(converted, source, sourceColorSpace.toStdString(), "sRGB"))
        display = &converted;

    const OIIO::ImageSpec& displaySpec = display->spec();
    const int width = displaySpec.width;
    const int height = displaySpec.height;
    const int channels = displaySpec.nchannels;

    std::vector<float> pixels(static_cast<size_t>(width) * static_cast<size_t>(height) * static_cast<size_t>(channels));
    const OIIO::ROI roi(displaySpec.x, displaySpec.x + width, displaySpec.y, displaySpec.y + height, displaySpec.z,
                        displaySpec.z + 1, 0, channels);
    if (!display->get_pixels(roi, OIIO::TypeDesc::FLOAT, pixels.data()))
        return {};

    int red = namedChannel(displaySpec, { QStringLiteral("r"), QStringLiteral("red") });
    int green = namedChannel(displaySpec, { QStringLiteral("g"), QStringLiteral("green") });
    int blue = namedChannel(displaySpec, { QStringLiteral("b"), QStringLiteral("blue") });
    const int luminance = namedChannel(displaySpec,
                                       { QStringLiteral("y"), QStringLiteral("l"), QStringLiteral("luminance"),
                                         QStringLiteral("gray"), QStringLiteral("grey") });

    if (channels == 1 || (red < 0 && green < 0 && blue < 0 && luminance >= 0)) {
        const int gray = luminance >= 0 ? luminance : 0;
        red = green = blue = gray;
    }
    else {
        if (red < 0)
            red = 0;
        if (green < 0)
            green = channels > 1 ? 1 : red;
        if (blue < 0)
            blue = channels > 2 ? 2 : red;
    }

    QImage image(width, height, QImage::Format_RGB888);
    if (image.isNull())
        return {};

    const bool manualLinearToSrgb = !bypass && !managedSource && display == &source;
    std::vector<float> row(static_cast<size_t>(width) * 3);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const size_t base = (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x))
                                * static_cast<size_t>(channels);
            const auto offset = static_cast<size_t>(x) * 3;
            row[offset] = pixels[base + static_cast<size_t>(red)];
            row[offset + 1] = pixels[base + static_cast<size_t>(green)];
            row[offset + 2] = pixels[base + static_cast<size_t>(blue)];
        }
        if (managedSource)
            managedSource->ConvertRGBSpan(srgb, TfSpan<float>(row.data(), row.size()));
        uchar* dst = image.scanLine(y);
        for (float value : row) {
            if (!std::isfinite(value))
                value = 0.0f;
            if (manualLinearToSrgb)
                value = linearToSrgb(value);
            *dst++ = static_cast<uchar>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
        }
    }

    return image;
}

void
MaterialDialogPrivate::init()
{
    d.ui.reset(new Ui_MaterialDialog());
    d.ui->setupUi(d.dialog.data());
    d.dialog->installEventFilter(this);

    d.renderer = new MaterialRenderer(this);

    d.ui->newMaterial->setIcon(ui()->icon(UI::IconRole::New));
    d.ui->load->setIcon(ui()->icon(UI::IconRole::Open));
    d.ui->select->setIcon(ui()->icon(UI::IconRole::Select));

    d.ui->newMaterial->setText(QString());
    d.ui->load->setText(QString());
    d.ui->select->setText(QString());

    d.ui->newMaterial->setContextMenuPolicy(Qt::CustomContextMenu);

    d.ui->splitter->setChildrenCollapsible(true);
    d.ui->splitter->setCollapsible(0, false);
    d.ui->splitter->setCollapsible(1, true);
    d.ui->splitter->setStretchFactor(0, 1);
    d.ui->splitter->setStretchFactor(1, 0);

    d.ui->browserSplitter->setChildrenCollapsible(true);
    d.ui->browserSplitter->setCollapsible(0, false);
    d.ui->browserSplitter->setCollapsible(1, true);
    d.ui->browserSplitter->setStretchFactor(0, 0);
    d.ui->browserSplitter->setStretchFactor(1, 1);

    d.ui->materialSplitter->setChildrenCollapsible(false);
    d.ui->materialSplitter->setCollapsible(0, false);
    d.ui->materialSplitter->setCollapsible(1, false);
    d.ui->materialSplitter->setStretchFactor(0, 0);
    d.ui->materialSplitter->setStretchFactor(1, 1);

    d.tabs = new TabWidget(d.ui->graphWidget);
    d.tabs->setAttribute(Qt::WA_DeleteOnClose, false);
    d.tabs->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    d.tabs->setAcceptDrops(true);
    d.tabs->installEventFilter(this);

    d.graphScene.reset(new GridGraphScene(this));
    d.graphView = new QGraphicsView(d.ui->graphWidget);
    d.graphView->setScene(d.graphScene.data());
    d.graphScene->setSceneRect(QRectF(-50000.0, -50000.0, 100000.0, 100000.0));
    d.graphView->setBackgroundBrush(Qt::NoBrush);
    d.graphView->setFrameShape(QFrame::NoFrame);
    d.graphView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    d.graphView->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    d.graphView->setInteractive(false);
    d.graphView->setFocusPolicy(Qt::NoFocus);
    d.graphView->setAcceptDrops(true);
    d.graphView->installEventFilter(this);
    d.graphView->viewport()->setAcceptDrops(true);
    d.graphView->viewport()->installEventFilter(this);

    auto* graphLayout = qobject_cast<QVBoxLayout*>(d.ui->graphWidget->layout());
    graphLayout->addWidget(d.graphView, 1);
    graphLayout->addWidget(d.tabs, 1);

    d.tabs->hide();
    d.graphView->show();

    d.tabs->setTabsClosable(false);
    d.tabs->setMovable(true);
    d.tabs->setUsesScrollButtons(true);
    d.tabs->setElideMode(Qt::ElideNone);

    d.ui->graphWidget->setAcceptDrops(true);
    d.ui->graphWidget->installEventFilter(this);

    if (QTabBar* bar = d.tabs->tabBar()) {
        bar->setContextMenuPolicy(Qt::CustomContextMenu);
        bar->setExpanding(false);
        bar->setUsesScrollButtons(true);
        bar->setElideMode(Qt::ElideNone);
        bar->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        bar->setAcceptDrops(true);
        bar->installEventFilter(this);

        connect(bar, &QWidget::customContextMenuRequested, this, [this, bar](const QPoint& pos) {
            const int index = bar->tabAt(pos);
            if (index < 0)
                return;

            QMenu menu(bar);
            QAction* closeAction = menu.addAction(tr("Close"));

            if (menu.exec(bar->mapToGlobal(pos)) == closeAction) {
                closeMaterialGraph(index);
            }
        });
    }

    d.ui->graphWidget->show();
    d.ui->name->setWordWrap(true);
    d.ui->name->setVisible(false);
    d.ui->name->setMinimumHeight(38);
    d.ui->name->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);

    d.refreshTimer = new QTimer(this);
    d.refreshTimer->setSingleShot(true);
    d.refreshTimer->setInterval(160);

    // connect
    connect(d.refreshTimer, &QTimer::timeout, this, [this]() { refresh(); });
    connect(d.ui->browserWidget, &MaterialBrowser::selectionChanged, this, [this]() { updateSelection(); });
    connect(d.ui->browserWidget, &MaterialBrowser::followChanged, this, [this](bool enabled) {
        if (enabled) {
            if (d.dialog->isVisible())
                selectFromStage(true);
            else
                d.followSelectionPending = true;
        }
    });
    connect(session()->selectionList(), &SelectionList::selectionChanged, this, [this](const QList<SdfPath>&) {
        if (d.ui->browserWidget->followEnabled()) {
            if (d.dialog->isVisible())
                selectFromStage(true);
            else
                d.followSelectionPending = true;
        }
    });
    connect(session()->viewState(), &ViewState::purposesChanged, this, [this] {
        if (d.ui->browserWidget->followEnabled() && d.dialog->isVisible())
            selectFromStage(true);
    });

    connect(d.ui->browserWidget, &MaterialBrowser::materialActivated, this,
            [this](const SdfPath& path) { openMaterialGraph(path); });
    connect(d.ui->browserWidget, &MaterialBrowser::materialDragStarted, this,
            &MaterialDialogPrivate::revealMaterialNetwork);
    connect(d.tabs, &TabWidget::currentChanged, this, [this](int) {
        MaterialGraph* graph = currentGraph();
        if (!graph)
            return;

        const int row = d.ui->browserWidget->rowForMaterialPath(graph->materialPath());
        const QList<MaterialEntry> selected = d.ui->browserWidget->selectedEntries();
        if (row >= 0 && (selected.size() != 1 || selected.first().materialPath != graph->materialPath())) {
            d.ui->browserWidget->selectRow(row);
        }
        const SdfPath path = graph->selectedNodePath().IsEmpty() ? graph->material().shaderPath
                                                                 : graph->selectedNodePath();
        if (!path.IsEmpty())
            d.ui->tree->navigateToNode(path);
    });
    connect(d.ui->browserWidget, &MaterialBrowser::swatchRequestsChanged, this, [this](const QList<int>& rows) {
        QList<SdfPath> paths;
        for (const int row : rows) {
            if (const auto* entry = d.ui->browserWidget->entry(row))
                paths.append(entry->materialPath);
        }
        d.renderer->retainRequests(paths);
    });
    connect(d.ui->browserWidget, &MaterialBrowser::swatchRequested, this, [this](int row) { requestSwatch(row); });
    connect(d.ui->browserWidget, &MaterialBrowser::assignRequested, this, [this]() { applyToSelection(); });
    connect(d.ui->browserWidget, &MaterialBrowser::newMaterialRequested, this,
            [this](const QPoint& globalPosition) { showNewMaterialMenu(d.ui->browserWidget, globalPosition); });
    connect(d.ui->browserWidget, &MaterialBrowser::createMaterialRequested, this, [this](const QString& type) {
        if (type == QStringLiteral("UsdPreviewSurface"))
            createPreviewSurface();
        else if (type == QStringLiteral("MaterialXStandardSurface"))
            createStandardSurface();
        else if (type == QStringLiteral("MaterialXOpenPBRSurface"))
            createOpenPBRSurface();
        else if (type == QStringLiteral("MaterialXGltfPbr"))
            createGltfPbr();
        else if (type == QStringLiteral("MaterialXFile"))
            loadMaterialX();
    });
    connect(d.ui->browserWidget, &MaterialBrowser::deleteRequested, this, [this]() { deleteMaterials(); });
    connect(d.ui->browserWidget, &MaterialBrowser::renameRequested, this,
            [this](const SdfPath& path, const QString& name) { renameMaterial(path, name); });
    connect(d.ui->tree, &MaterialTree::floatPreviewChanged, this,
            [this](const QString& parameter, double value) { previewFloat(parameter, value); });
    connect(d.ui->tree, &MaterialTree::colorPreviewChanged, this,
            [this](const QString& parameter, const QColor& value) { previewColor(parameter, value); });
    connect(d.ui->tree, &MaterialTree::floatChanged, this,
            [this](const QString& parameter, double value) { editFloat(parameter, value); });
    connect(d.ui->tree, &MaterialTree::colorChanged, this,
            [this](const QString& parameter, const QColor& value) { editColor(parameter, value); });
    connect(d.ui->tree, &MaterialTree::floatInputsPreviewChanged, this,
            [this](const QList<SdfPath>& paths, double value) { previewFloatInputs(paths, value); });
    connect(d.ui->tree, &MaterialTree::colorInputsPreviewChanged, this,
            [this](const QList<SdfPath>& paths, const QColor& value) { previewColorInputs(paths, value); });
    connect(d.ui->tree, &MaterialTree::floatInputsChanged, this,
            [this](const QList<SdfPath>& paths, double value) { editFloatInputs(paths, value); });
    connect(d.ui->tree, &MaterialTree::colorInputsChanged, this,
            [this](const QList<SdfPath>& paths, const QColor& value) { editColorInputs(paths, value); });
    connect(d.ui->tree, &MaterialTree::disconnectInputsRequested, this,
            [this](const QList<SdfPath>& paths) { disconnectInputs(paths); });
    connect(d.ui->tree, &MaterialTree::clearInputsRequested, this,
            [this](const QList<SdfPath>& paths) { clearInputs(paths); });
    connect(d.ui->tree, &MaterialTree::connectShaderNodeRequested, this,
            [this](const SdfPath& path, const QString& shaderId, const QString& nodeName, const TfToken& outputName) {
                connectShaderNode(path, shaderId, nodeName, outputName);
            });
    connect(d.ui->tree, &MaterialTree::connectMaterialXNodeRequested, this,
            [this](const SdfPath& path, const QString& nodeDef, const QString& nodeName) {
                connectMaterialXNode(path, nodeDef, nodeName);
            });
    connect(d.ui->tree, &MaterialTree::currentNodeChanged, this,
            [this](const SdfPath& path, const QString& name, const QString& type, const QString& shaderId) {
                d.previewNode = path;
                d.previewNodeInfo = {};

                // Resolve the preview data from the path that actually changed.
                // Do not retain currentNodeInfo() from the previously inspected Image
                // node when switching back to the surface shader.
                {
                    READ_LOCKER(locker, session()->stageLock(), "stageLock");
                    const UsdStageRefPtr stage = session()->stageUnsafe();
                    if (stage)
                        d.previewNodeInfo = MaterialUtils::nodeInfo(stage, path);
                }

                updateNodeHeader(path, name, type, shaderId);
                updatePropertySwatch();
            });
    connect(d.renderer, &MaterialRenderer::colorViewChanged, this, [this]() {
        const auto count = d.ui->browserWidget->entries().size();
        for (int row = 0; row < count; ++row)
            d.ui->browserWidget->invalidateSwatch(row);
        if (!d.dialog->isVisible())
            return;
        d.ui->browserWidget->refreshVisibleSwatches();
        const QList<int> selected = d.ui->browserWidget->selectedRows();
        if (selected.size() == 1)
            requestSwatch(selected.first());
    });
    connect(d.renderer, &MaterialRenderer::rendered, this,
            [this](const QString& path, const QImage& image) { updateSwatch(path, image); });

    connect(d.renderer, &MaterialRenderer::error, this,
            [this](const QString&, const QString& message) { setStatus(message); });
    connect(d.ui->newMaterial, &QToolButton::clicked, this, [this]() { showNewMaterialMenu(d.ui->newMaterial); });

    connect(d.ui->newMaterial, &QWidget::customContextMenuRequested, this,
            [this](const QPoint&) { showNewMaterialMenu(d.ui->newMaterial); });
    connect(d.ui->load, &QToolButton::clicked, this, [this]() { loadMaterialX(); });
    connect(d.ui->select, &QToolButton::clicked, this, [this]() { selectFromStage(); });
    connect(session(), &Session::stageChanged, this, [this](UsdStageRefPtr, Session::LoadPolicy, Session::StageStatus) {
        d.swatchNetworks.clear();
        d.graphTopologyDirty = true;
        d.previewNode = {};
        d.previewNodeInfo = {};
        d.texturePreviewCache.clear();
        d.texturePreviewCacheOrder.clear();

        d.renderer->clear();

        while (d.tabs->count() > 0)
            closeMaterialGraph(0);

        // A new document can reuse material paths and parameters with a different network.
        d.ui->browserWidget->setEntries({});
        d.refreshTimer->start(0);
    });
    connect(session(), &Session::stageRetargeted, this, [this](UsdStageRefPtr) {
        d.documentRetargeted = true;
        d.graphTopologyDirty = true;
        d.refreshTimer->start(0);
    });
    connect(session(), &Session::primsChanged, this, [this](const NoticeBatch& batch) {
        if (d.dialog->isVisible())
            updatePrims(batch);
    });
    refresh();
}

bool
MaterialDialogPrivate::eventFilter(QObject* object, QEvent* event)
{
    if (object == d.dialog && event && event->type() == QEvent::Show) {
        const bool firstShow = !d.layoutInitialized;
        // Modal file dialogs temporarily hide tool windows. Showing the same
        // editor again must preserve collapsed panes and the browsing position.
        const bool followSelection = firstShow || d.followSelectionPending;
        d.followSelectionPending = false;
        refresh(followSelection);

        // A floating dock can receive Show before Qt and the window manager
        // finish sizing it. Initialize the splitters before scrolling to selection.
        if (followSelection) {
            QTimer::singleShot(0, this, [this]() {
                if (!d.dialog || !d.dialog->isVisible())
                    return;
                if (!d.layoutInitialized) {
                    if (d.dialog->layout())
                        d.dialog->layout()->activate();

                    constexpr int panelSize = 200;
                    d.ui->splitter->setSizes({ std::max(1, d.ui->splitter->width() - panelSize), panelSize });
                    d.ui->materialSplitter->setSizes(
                        { panelSize, std::max(1, d.ui->materialSplitter->height() - panelSize) });
                    d.ui->browserSplitter->setSizes({ d.ui->browserSplitter->height(), 0 });
                    d.layoutInitialized = true;
                }
                if (d.ui->browserWidget->followEnabled())
                    selectFromStage(true);
            });
        }
    }

    const bool graphDropTarget = object == d.tabs || object == d.ui->graphWidget || object == d.graphView
                                 || (d.graphView && object == d.graphView->viewport())
                                 || (d.tabs && object == d.tabs->tabBar()) || qobject_cast<MaterialGraph*>(object)
                                 || (object && qobject_cast<MaterialGraph*>(object->parent()));

    if (graphDropTarget && event) {
        if (event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove) {
            auto* drag = static_cast<QDragMoveEvent*>(event);
            if (drag->mimeData() && drag->mimeData()->hasFormat(mime::material)) {
                drag->setDropAction(Qt::CopyAction);
                drag->accept();
                return true;
            }
        }
        else if (event->type() == QEvent::Drop) {
            auto* drop = static_cast<QDropEvent*>(event);
            if (drop->mimeData() && drop->mimeData()->hasFormat(mime::material)) {
                const QString text = QString::fromUtf8(drop->mimeData()->data(mime::material)).trimmed();
                const SdfPath materialPath(text.toStdString());
                if (!materialPath.IsEmpty() && materialPath.IsAbsolutePath() && materialPath.IsPrimPath()) {
                    openMaterialGraph(materialPath);
                    drop->setDropAction(Qt::CopyAction);
                    drop->accept();
                    return true;
                }
            }
        }
    }

    return QObject::eventFilter(object, event);
}

void
MaterialDialogPrivate::setStatus(const QString& text)
{
    d.ui->name->setToolTip(text);
}

void
MaterialDialogPrivate::showNewMaterialMenu(QWidget* anchor, const QPoint& globalPosition)
{
    if (!anchor)
        return;

    QMenu menu(anchor);
    QAction* previewSurface = menu.addAction(tr("USD Preview Surface"));
    menu.addSeparator();
    QAction* standardSurface = menu.addAction(tr("MaterialX Standard Surface"));
    QAction* openPBRSurface = menu.addAction(tr("MaterialX OpenPBR Surface"));
    QAction* gltfPbr = menu.addAction(tr("MaterialX glTF PBR"));
    menu.addSeparator();
    QAction* materialXFile = menu.addAction(tr("MaterialX file..."));

    const QPoint position = globalPosition.isNull() ? anchor->mapToGlobal(QPoint(0, anchor->height())) : globalPosition;
    QAction* selected = menu.exec(position);

    if (selected == previewSurface)
        createPreviewSurface();
    else if (selected == standardSurface)
        createStandardSurface();
    else if (selected == openPBRSurface)
        createOpenPBRSurface();
    else if (selected == gltfPbr)
        createGltfPbr();
    else if (selected == materialXFile)
        loadMaterialX();
}

void
MaterialDialogPrivate::refresh(bool followSelection)
{
    PerfScope perfScope("ui.material_refresh");
    // A synchronous show refresh also services any pending save/notice refresh.
    // Do not run it again later with the default Follow behavior.
    d.refreshTimer->stop();
    QList<MaterialEntry> entries;
    {
        READ_LOCKER(locker, session()->stageLock(), "stageLock");
        entries = MaterialUtils::sceneMaterials(session()->stageUnsafe());
    }

    // Namespace edits change both the material path and every shader path below it.
    // Keep the browser and any already-open graph tab attached to the renamed
    // material instead of leaving the tab indexed by the old USD path.
    const SdfPath renamedSource = d.pendingRenameSource;
    const SdfPath renamedDestination = d.pendingRenameDestination;
    if (!renamedSource.IsEmpty() && !renamedDestination.IsEmpty())
        d.ui->browserWidget->remapEntryPath(renamedSource, renamedDestination);

    d.ui->browserWidget->setEntries(entries);

    if (!renamedSource.IsEmpty() && !renamedDestination.IsEmpty()) {
        const QString oldKey = QString::fromStdString(renamedSource.GetString());
        const QString newKey = QString::fromStdString(renamedDestination.GetString());

        if (MaterialGraph* graph = d.graphs.take(oldKey)) {
            const int row = d.ui->browserWidget->rowForMaterialPath(renamedDestination);
            const MaterialEntry* entry = d.ui->browserWidget->entry(row);
            if (entry) {
                // setMaterial() updates the graph's material/shader paths to the
                // renamed namespace before the regular graph refresh runs.
                graph->setMaterial(*entry);
                d.graphs.insert(newKey, graph);

                const int tabIndex = d.tabs ? d.tabs->indexOf(graph) : -1;
                if (tabIndex >= 0)
                    d.tabs->setTabText(tabIndex, entry->name);
            }
            else {
                // Keep the graph reachable if the composed stage has not caught
                // up yet; a subsequent structural refresh can resolve it.
                d.graphs.insert(oldKey, graph);
            }
        }

        d.pendingRenameSource = SdfPath();
        d.pendingRenameDestination = SdfPath();
    }

    if (d.graphTopologyDirty) {
        refreshGraphs();
        d.graphTopologyDirty = false;
    }

    if (!d.pendingMaterialSelection.IsEmpty()) {
        const int row = d.ui->browserWidget->rowForMaterialPath(d.pendingMaterialSelection);
        if (row >= 0) {
            d.ui->browserWidget->selectRow(row);
            d.pendingMaterialSelection = SdfPath();
            return;
        }
    }

    const bool retargeted = d.documentRetargeted;
    d.documentRetargeted = false;
    if (followSelection && !retargeted && d.dialog->isVisible() && d.ui->browserWidget->followEnabled())
        selectFromStage(true);
    else
        updateSelection();
}

void
MaterialDialogPrivate::updatePrims(const NoticeBatch& batch)
{
    if (batch.entries.isEmpty())
        return;

    QSet<QString> dirtyMaterials;
    QList<SdfPath> dirtyProperties;
    QSet<QString> refreshNetworks;
    bool structuralChange = false;
    bool ancestorResync = false;
    bool previewColorSpaceChanged = false;

    auto knownMaterialForPath = [this](SdfPath path) -> SdfPath {
        if (path.IsPropertyPath())
            path = path.GetPrimPath();

        while (!path.IsEmpty() && path != SdfPath::AbsoluteRootPath()) {
            if (d.ui->browserWidget->rowForMaterialPath(path) >= 0)
                return path;
            path = path.GetParentPath();
        }
        return {};
    };

    for (const NoticeEntry& entry : batch.entries) {
        if (entry.path.IsEmpty())
            continue;

        const bool primColorSpaceChanged = entry.path.IsPropertyPath()
                                           && entry.path.GetNameToken() == UsdTokens->colorSpaceName;
        previewColorSpaceChanged |= primColorSpaceChanged && !d.previewNode.IsEmpty()
                                    && d.previewNode.HasPrefix(entry.path.GetPrimPath());
        const SdfPath known = knownMaterialForPath(entry.path);
        const bool resync = entry.resolvedAssetPathsResynced
                            || (!entry.changedInfoOnly && entry.path.IsAbsoluteRootOrPrimPath());

        if (resync) {
            const SdfPath changedPrim = entry.path.IsPropertyPath() ? entry.path.GetPrimPath() : entry.path;

            if (!known.IsEmpty()) {
                // Existing material topology changed. Only that material's
                // cached swatch is stale; unrelated materials remain valid.
                dirtyMaterials.insert(QString::fromStdString(known.GetString()));
                structuralChange = true;
                continue;
            }

            // Ancestor resyncs can change a material's composed network while its path,
            // chosen surface shader and scalar parameters remain unchanged. Compare only
            // previously requested compact networks, retaining unrelated swatch caches.
            bool containsKnownMaterial = false;
            for (const MaterialEntry& previous : d.ui->browserWidget->entries()) {
                if (!previous.materialPath.HasPrefix(changedPrim))
                    continue;
                containsKnownMaterial = true;
                const QString key = QString::fromStdString(previous.materialPath.GetString());
                const auto cached = d.swatchNetworks.value(key);
                bool unchanged = false;
                if (cached) {
                    READ_LOCKER(locker, session()->stageLock(), "stageLock");
                    QString error;
                    const auto current = MaterialUtils::materialNetworkLayer(session()->stageUnsafe(),
                                                                             previous.materialPath, error);
                    if (current) {
                        std::string before, after;
                        cached->ExportToString(&before);
                        current->ExportToString(&after);
                        unchanged = before == after;
                    }
                }
                if (!unchanged)
                    dirtyMaterials.insert(key);
            }
            if (containsKnownMaterial) {
                structuralChange = true;
                ancestorResync = true;
                continue;
            }

            READ_LOCKER(locker, session()->stageLock(), "stageLock");
            const UsdStageRefPtr stage = session()->stageUnsafe();
            if (stage) {
                const UsdPrim prim = stage->GetPrimAtPath(changedPrim);
                if (prim) {
                    if (prim.IsA<UsdShadeMaterial>()) {
                        // New material: structural refresh is required, but no
                        // existing swatch needs to be invalidated.
                        structuralChange = true;
                    }
                    else {
                        for (const UsdPrim& descendant : UsdPrimRange(prim)) {
                            if (descendant.IsA<UsdShadeMaterial>()) {
                                structuralChange = true;
                                break;
                            }
                        }
                    }
                }
            }

            if (structuralChange)
                ancestorResync = true;
            continue;
        }

        if (!known.IsEmpty()) {
            const auto key = QString::fromStdString(known.GetString());
            dirtyMaterials.insert(key);
            if (primColorSpaceChanged
                || std::find(entry.changedFields.begin(), entry.changedFields.end(), SdfFieldKeys->ColorSpace)
                       != entry.changedFields.end())
                refreshNetworks.insert(key);
            else if (entry.path.IsPropertyPath())
                dirtyProperties.append(entry.path);
        }
    }

    // Connection edits are often reported by USD as property-value notices rather
    // than prim resyncs. The view marks graphTopologyDirty before dispatching an
    // asynchronous connection command; keep that intent until the corresponding
    // USD notice arrives, then process the notice as a structural material change.
    // This avoids rebuilding a material-network snapshot before the worker has
    // actually authored the connection.
    if (!structuralChange && d.graphTopologyDirty && !dirtyMaterials.isEmpty())
        structuralChange = true;

    if (structuralChange) {
        // Existing materials whose own topology changed can stay entirely on a
        // per-material fast path. Rebuilding the complete material list here was
        // needlessly traversing the whole stage and calling setEntries() for all
        // browser rows after every node/connection edit.
        //
        // Keep the full refresh only for material-list changes such as create,
        // delete or rename, where the affected material can no longer be resolved
        // from the browser's current rows.
        if (!dirtyMaterials.isEmpty() && !ancestorResync) {
            QList<QPair<QString, MaterialEntry>> updatedEntries;
            bool requiresFullRefresh = false;
            {
                READ_LOCKER(locker, session()->stageLock(), "stageLock");
                const UsdStageRefPtr stage = session()->stageUnsafe();

                if (!stage) {
                    requiresFullRefresh = true;
                }
                else {
                    for (const QString& pathString : std::as_const(dirtyMaterials)) {
                        const SdfPath materialPath(pathString.toStdString());
                        const int row = d.ui->browserWidget->rowForMaterialPath(materialPath);
                        if (row < 0) {
                            requiresFullRefresh = true;
                            break;
                        }

                        MaterialEntry updated;
                        if (!MaterialUtils::materialEntry(stage, materialPath, &updated)) {
                            requiresFullRefresh = true;
                            break;
                        }

                        updatedEntries.append(qMakePair(pathString, updated));
                    }
                }
            }

            if (!requiresFullRefresh) {
                for (const auto& pair : std::as_const(updatedEntries)) {
                    const QString& pathString = pair.first;
                    const MaterialEntry& updated = pair.second;
                    const SdfPath materialPath(pathString.toStdString());
                    const int row = d.ui->browserWidget->rowForMaterialPath(materialPath);
                    if (row < 0) {
                        requiresFullRefresh = true;
                        break;
                    }

                    d.ui->browserWidget->updateEntry(row, updated);
                    d.ui->browserWidget->invalidateSwatch(row);
                    d.swatchNetworks.remove(pathString);
                    d.renderer->invalidateNetwork(materialPath);
                }


                if (!requiresFullRefresh) {
                    // Rebuild only open graphs whose material topology changed.
                    // Unrelated graph tabs stay untouched.
                    for (const auto& pair : std::as_const(updatedEntries)) {
                        const QString& pathString = pair.first;
                        const MaterialEntry& updated = pair.second;

                        MaterialGraph* graph = d.graphs.value(pathString);
                        if (!graph)
                            continue;

                        graph->setMaterial(updated);

                        const int tabIndex = d.tabs ? d.tabs->indexOf(graph) : -1;
                        if (tabIndex >= 0)
                            d.tabs->setTabText(tabIndex, updated.name);
                    }


                    d.graphTopologyDirty = false;
                    updateSelection();
                    d.ui->browserWidget->refreshVisibleSwatches();

                    return;
                }
            }
        }



        d.graphTopologyDirty = true;

        // Material-list changes still require sceneMaterials()+setEntries() so
        // rows can be inserted, removed or remapped correctly.
        for (const QString& pathString : std::as_const(dirtyMaterials)) {
            const SdfPath materialPath(pathString.toStdString());
            const int row = d.ui->browserWidget->rowForMaterialPath(materialPath);
            if (row >= 0)
                d.ui->browserWidget->invalidateSwatch(row);
            d.swatchNetworks.remove(pathString);
            d.renderer->invalidateNetwork(materialPath, ancestorResync);
        }

        d.refreshTimer->start();
        return;
    }

    if (dirtyMaterials.isEmpty()) {
        if (previewColorSpaceChanged)
            updateSelection();
        return;
    }

    // Ordinary authored value edits stay on the fast path. Mirror their composed
    // values into the persistent preview stages instead of flattening the entire
    // application stage again. Connections/node topology are marked dirty by the
    // explicit structural edit paths below and rebuild only the affected material.
    QList<QPair<SdfPath, VtValue>> valueUpdates;
    {
        READ_LOCKER(locker, session()->stageLock(), "stageLock");
        const UsdStageRefPtr stage = session()->stageUnsafe();
        if (!stage)
            return;

        for (const SdfPath& propertyPath : std::as_const(dirtyProperties)) {
            const UsdAttribute attribute = stage->GetAttributeAtPath(propertyPath);
            VtValue value;
            if (attribute && attribute.Get(&value) && !value.IsEmpty()) {
                valueUpdates.append(qMakePair(propertyPath, value));
                continue;
            }

            // A cleared value may expose a weaker opinion or remove the value
            // completely. Incremental overrides cannot represent "clear", so
            // rebuild only this material's compact network on the next request.
            const SdfPath materialPath = knownMaterialForPath(propertyPath);
            if (!materialPath.IsEmpty())
                refreshNetworks.insert(QString::fromStdString(materialPath.GetString()));
        }

        for (const QString& pathString : std::as_const(dirtyMaterials)) {
            const SdfPath materialPath(pathString.toStdString());
            const int row = d.ui->browserWidget->rowForMaterialPath(materialPath);
            if (row < 0)
                continue;

            // The notice already identifies the dirty material. Avoid a complete
            // stage traversal for an ordinary value edit; rebuild only this row.
            MaterialEntry updated;
            if (!MaterialUtils::materialEntry(stage, materialPath, &updated)) {
                structuralChange = true;
                break;
            }
            d.ui->browserWidget->updateEntry(row, updated);
            d.ui->browserWidget->invalidateSwatch(row);
            d.renderer->invalidate(materialPath);
        }
    }

    for (const QString& pathString : std::as_const(refreshNetworks)) {
        d.swatchNetworks.remove(pathString);
        d.renderer->invalidateNetwork(SdfPath(pathString.toStdString()));
    }

    if (structuralChange) {
        d.graphTopologyDirty = true;
        for (const QString& pathString : std::as_const(dirtyMaterials)) {
            d.swatchNetworks.remove(pathString);
            d.renderer->invalidateNetwork(SdfPath(pathString.toStdString()));
        }
        d.refreshTimer->start();
        return;
    }

    for (const auto& update : std::as_const(valueUpdates))
        d.renderer->syncAttribute(update.first, update.second);

    // Value-only edits do not change graph topology. Rebuilding every open
    // MaterialGraph here was doing a complete node-interface walk for no visual
    // benefit. Keep the graph objects untouched and refresh only the property
    // inspector and swatches. Structural notices still go through refresh(),
    // which calls refreshGraphs().
    updateSelection();
    d.ui->browserWidget->refreshVisibleSwatches();
}


void
MaterialDialogPrivate::revealMaterialNetwork()
{
    auto* splitter = d.ui->browserSplitter;
    if (splitter->sizes().value(1) > 0)
        return;
    const int total = std::max(2, splitter->height() - splitter->handleWidth());
    const int browserHeight = qRound(total * 0.60);
    splitter->setSizes({ browserHeight, total - browserHeight });
}

void
MaterialDialogPrivate::openMaterialGraph(const SdfPath& materialPath)
{
    if (materialPath.IsEmpty())
        return;

    const QString key = QString::fromStdString(materialPath.GetString());
    if (MaterialGraph* existing = d.graphs.value(key)) {
        revealMaterialNetwork();
        if (d.graphView)
            d.graphView->hide();
        if (d.tabs)
            d.tabs->show();
        const int index = d.tabs->indexOf(existing);
        if (index >= 0)
            d.tabs->setCurrentIndex(index);
        return;
    }

    const int row = d.ui->browserWidget->rowForMaterialPath(materialPath);
    const MaterialEntry* entry = d.ui->browserWidget->entry(row);
    if (!entry)
        return;

    revealMaterialNetwork();
    const QList<MaterialEntry> selected = d.ui->browserWidget->selectedEntries();
    if (selected.size() != 1 || selected.first().materialPath != materialPath)
        d.ui->browserWidget->selectRow(row);

    auto* graph = new MaterialGraph(d.tabs);
    graph->setAcceptDrops(true);
    graph->installEventFilter(this);
    if (graph->viewport()) {
        graph->viewport()->setAcceptDrops(true);
        graph->viewport()->installEventFilter(this);
    }
    graph->setMaterial(*entry);
    d.graphs.insert(key, graph);
    // connect
    connect(graph, &MaterialGraph::nodeSelected, this, [this](const SdfPath& path) { selectGraphNode(path); });
    connect(graph, &MaterialGraph::connectionRequested, this,
            [this](const SdfPath& input, const SdfPath& output) { connectGraphSockets(input, output); });
    connect(graph, &MaterialGraph::disconnectRequested, this,
            [this](const SdfPath& input) { disconnectInputs({ input }); });
    connect(graph, &MaterialGraph::connectShaderNodeRequested, this,
            [this](const SdfPath& input, const QString& shaderId, const QString& nodeName, const TfToken& outputName) {
                connectShaderNode(input, shaderId, nodeName, outputName);
            });
    connect(graph, &MaterialGraph::connectMaterialXNodeRequested, this,
            [this](const SdfPath& input, const QString& nodeDef, const QString& nodeName) {
                connectMaterialXNode(input, nodeDef, nodeName);
            });
    if (d.graphView)
        d.graphView->hide();
    d.tabs->show();

    const int index = d.tabs->addTab(graph, entry->name);
    d.tabs->setCurrentIndex(index);

    selectGraphNode(entry->shaderPath);
}

void
MaterialDialogPrivate::closeMaterialGraph(int index)
{
    if (index < 0 || index >= d.tabs->count())
        return;

    QWidget* page = d.tabs->widget(index);
    if (!page)
        return;

    auto* graph = qobject_cast<MaterialGraph*>(page);
    if (!graph)
        return;

    const QString key = QString::fromStdString(graph->materialPath().GetString());

    d.graphs.remove(key);

    d.tabs->removeTab(index);
    graph->deleteLater();

    if (d.tabs->count() == 0) {
        d.tabs->hide();
        if (d.graphView)
            d.graphView->show();
        d.graphView->show();
    }
}

MaterialGraph*
MaterialDialogPrivate::currentGraph() const
{
    return d.tabs ? qobject_cast<MaterialGraph*>(d.tabs->currentWidget()) : nullptr;
}

void
MaterialDialogPrivate::refreshGraphs()
{
    if (!d.tabs)
        return;

    // Walk tabs backwards because closeMaterialGraph() removes the tab and the
    // corresponding entry from d.graphs. A material deleted from the stage must
    // never leave an orphaned graph tab behind.
    for (int index = d.tabs->count() - 1; index >= 0; --index) {
        auto* graph = qobject_cast<MaterialGraph*>(d.tabs->widget(index));
        if (!graph)
            continue;

        const int row = d.ui->browserWidget->rowForMaterialPath(graph->materialPath());
        const MaterialEntry* entry = d.ui->browserWidget->entry(row);

        if (!entry) {
            closeMaterialGraph(index);
            continue;
        }

        graph->setMaterial(*entry);
        d.tabs->setTabText(index, entry->name);
    }

    // Keep the lookup clean if a graph QObject was destroyed independently of
    // its tab for any reason.
    for (auto it = d.graphs.begin(); it != d.graphs.end();) {
        if (!it.value())
            it = d.graphs.erase(it);
        else
            ++it;
    }
}

void
MaterialDialogPrivate::selectGraphNode(const SdfPath& path)
{
    if (path.IsEmpty())
        return;


    if (MaterialGraph* graph = currentGraph()) {
        const int row = d.ui->browserWidget->rowForMaterialPath(graph->materialPath());
        const QList<MaterialEntry> selected = d.ui->browserWidget->selectedEntries();
        if (row >= 0 && (selected.size() != 1 || selected.first().materialPath != graph->materialPath()))
            d.ui->browserWidget->selectRow(row);
    }

    // Graph selection is authoritative for the large preview. Resolve the new
    // node immediately so an Image-node preview can never leak into the next
    // selected surface/helper node while MaterialTree is rebuilding.
    d.previewNode = path;
    d.previewNodeInfo = {};

    {
        READ_LOCKER(locker, session()->stageLock(), "stageLock");
        const UsdStageRefPtr stage = session()->stageUnsafe();
        if (stage)
            d.previewNodeInfo = MaterialUtils::nodeInfo(stage, path);
    }

    if (!d.previewNodeInfo.path.IsEmpty()) {
        updateNodeHeader(d.previewNodeInfo.path, d.previewNodeInfo.name,
                         d.previewNodeInfo.typeLabel.isEmpty() ? QStringLiteral("UsdShade node")
                                                               : d.previewNodeInfo.typeLabel,
                         d.previewNodeInfo.shaderId);
    }

    updatePropertySwatch();

    d.ui->tree->navigateToNode(path);
}


void
MaterialDialogPrivate::connectGraphSockets(const SdfPath& inputPath, const SdfPath& sourceOutputPath)
{
    if (inputPath.IsEmpty() || sourceOutputPath.IsEmpty() || !ensureInputs({ inputPath }))
        return;
    d.graphTopologyDirty = true;
    // Do not refresh immediately here. connectShaderInput() runs asynchronously;
    // an immediate refresh can capture the material before the connection exists
    // and leave the swatch rendering an old network. updatePrims() will receive
    // the authored USD notice and perform the structural refresh at that point.
    session()->commandStack()->execute(new Command(connectShaderInput(inputPath, sourceOutputPath)));
}

void
MaterialDialogPrivate::updateNodeHeader(const SdfPath& path, const QString& name, const QString& type,
                                        const QString& shaderId)
{
    Q_UNUSED(path);

    QString title = name;
    if (title.isEmpty())
        title = QStringLiteral("Material");

    const QString typeText = type.isEmpty() ? shaderId : type;
    const QColor textAlt = ui()->color(UI::ColorRole::TextAlt);

    d.ui->name->setText(QStringLiteral("<b>%1</b><br><span style='color:%2'>%3</span>")
                            .arg(title.toHtmlEscaped(), textAlt.name(QColor::HexRgb), typeText.toHtmlEscaped()));
    d.ui->name->setVisible(true);
    d.ui->name->setToolTip(QStringLiteral("%1\n%2").arg(typeText, shaderId));
}

void
MaterialDialogPrivate::updateSelection()
{
    const QList<MaterialEntry> entries = d.ui->browserWidget->selectedEntries();

    if (entries.isEmpty()) {
        d.previewNode = {};
        d.previewNodeInfo = {};
        d.ui->name->clear();
        d.ui->name->setToolTip(QString());
        d.ui->name->setVisible(false);
        d.ui->tree->clearMaterials();
        updatePropertySwatch();
        return;
    }

    d.ui->name->setVisible(true);
    d.ui->tree->setMaterials(entries);

    if (entries.size() == 1) {
        const MaterialEntry& entry = entries.first();

        // If the active graph belongs to this material, preserve its selected
        // node as the property-preview target across material refreshes. The
        // browser refresh path must not silently replace an Image-node preview
        // with the master material swatch/header.
        bool restoredGraphNode = false;
        if (MaterialGraph* graph = currentGraph()) {
            if (graph->materialPath() == entry.materialPath && !d.previewNode.IsEmpty()
                && d.previewNode.GetPrimPath().HasPrefix(entry.materialPath)) {
                const MaterialNodeInfo node = d.ui->tree->currentNodeInfo();
                if (node.path == d.previewNode) {
                    d.previewNodeInfo = node;
                    updateNodeHeader(node.path, node.name,
                                     node.typeLabel.isEmpty() ? QStringLiteral("UsdShade node") : node.typeLabel,
                                     node.shaderId);
                    restoredGraphNode = true;
                }
            }
        }

        if (!restoredGraphNode) {
            d.previewNode = entry.shaderPath;
            const MaterialNodeInfo node = d.ui->tree->currentNodeInfo();
            d.previewNodeInfo = node.path == entry.shaderPath ? node : MaterialNodeInfo();
            const QString type = MaterialUtils::shaderTypeLabel(entry.shaderId);
            const QColor textAlt = ui()->color(UI::ColorRole::TextAlt);
            const QString typeText = type.isEmpty() ? entry.shaderId : type;

            d.ui->name->setText(
                QStringLiteral("<b>%1</b><br><span style='color:%2'>%3</span>")
                    .arg(entry.name.toHtmlEscaped(), textAlt.name(QColor::HexRgb), typeText.toHtmlEscaped()));
            d.ui->name->setToolTip(
                QStringLiteral("%1\n%2").arg(typeText, QString::fromStdString(entry.materialPath.GetString())));
        }

        // Single-click is property inspection only. Graph tabs are opened by
        // double-clicking a material in the browser.
    }
    else {
        d.previewNode = {};
        d.previewNodeInfo = {};
        const QColor textAlt = ui()->color(UI::ColorRole::TextAlt);

        d.ui->name->setText(
            QStringLiteral("<b>%1 materials</b><br><span style='color:%2'>Common editable properties</span>")
                .arg(entries.size())
                .arg(textAlt.name(QColor::HexRgb)));

        d.ui->name->setToolTip(QStringLiteral("Editing common supported values"));
    }
    updatePropertySwatch();
}

QImage
MaterialDialogPrivate::imageNodePreview(const MaterialNodeInfo& node)
{
    if (node.path.IsEmpty())
        return {};

    QString filename;
    QString unresolvedFilename;
    QString taggedColorSpace;
    {
        READ_LOCKER(locker, session()->stageLock(), "stageLock");
        const UsdStageRefPtr stage = session()->stageUnsafe();
        if (!stage)
            return {};

        // Only known texture-producing shader nodes get a standalone 2D
        // preview. Do not classify a node merely because it happens to expose a
        // filename/asset parameter: many MaterialX utility nodes can carry file
        // references that are not image data. Keep this identity based so the
        // preview contract is explicit and predictable.
        const QString shaderId = node.shaderId;
        const bool materialXImage = shaderId.startsWith(QStringLiteral("ND_image_"))
                                    || shaderId.startsWith(QStringLiteral("ND_tiledimage_"));
        const bool usdPreviewImage = shaderId == QStringLiteral("UsdUVTexture");
        if (!materialXImage && !usdPreviewImage)
            return {};

        // Once the node itself is known to be a texture node, locate its source
        // file robustly. OpenUSD/MaterialX versions can expose this slot as
        // `file`, `filename`, an Asset, String or Token; the UI label may also be
        // localized/humanized (for example "Filename").
        const MaterialInputInfo* fileInput = nullptr;
        for (const MaterialInputInfo& input : node.inputs) {
            const QString inputName = QString::fromStdString(input.inputName.GetString()).toLower();
            const QString parameter = input.parameter.toLower();
            const QString label = input.label.toLower();
            const bool nameMatches = inputName == QStringLiteral("file") || inputName == QStringLiteral("filename")
                                     || parameter == QStringLiteral("file") || parameter == QStringLiteral("filename")
                                     || label == QStringLiteral("file") || label == QStringLiteral("filename");
            const bool typeMatches = input.typeName == SdfValueTypeNames->Asset
                                     || input.typeName == SdfValueTypeNames->String
                                     || input.typeName == SdfValueTypeNames->Token;
            if (nameMatches && typeMatches) {
                fileInput = &input;
                break;
            }
        }

        if (fileInput && fileInput->hasValue && !fileInput->value.IsEmpty()) {
            const MaterialInputInfo& input = *fileInput;
            if (!usdPreviewImage || input.colorSpace != QStringLiteral("auto"))
                taggedColorSpace = input.colorSpace;
            std::string assetPath;
            if (input.value.IsHolding<SdfAssetPath>()) {
                const SdfAssetPath asset = input.value.UncheckedGet<SdfAssetPath>();
                if (!asset.GetResolvedPath().empty())
                    filename = QString::fromStdString(asset.GetResolvedPath());
                assetPath = asset.GetAssetPath();
            }
            else if (input.value.IsHolding<std::string>()) {
                assetPath = input.value.UncheckedGet<std::string>();
            }
            else if (input.value.IsHolding<TfToken>()) {
                assetPath = input.value.UncheckedGet<TfToken>().GetString();
            }

            if (!assetPath.empty()) {
                unresolvedFilename = QString::fromStdString(assetPath);
                if (filename.isEmpty()) {
                    ArResolverContextBinder binder(stage->GetPathResolverContext());
                    const auto resolved = ArGetResolver().Resolve(assetPath);
                    if (!resolved.empty())
                        filename = QString::fromStdString(resolved.GetPathString());
                }

                // A composed asset value can still have an empty resolved path
                // when the authored path is relative. Anchor it against the
                // layer that actually authored the input before falling back to
                // the raw string. This is the USD-correct fallback for sublayers,
                // references and saved stages.
                if (filename.isEmpty() && input.inputPath.IsPropertyPath()) {
                    const UsdAttribute attribute = stage->GetAttributeAtPath(input.inputPath);
                    if (attribute) {
                        for (const SdfPropertySpecHandle& spec : attribute.GetPropertyStack()) {
                            if (!spec || !spec->GetLayer())
                                continue;
                            const std::string anchored = SdfComputeAssetPathRelativeToLayer(spec->GetLayer(),
                                                                                            assetPath);
                            if (anchored.empty())
                                continue;
                            ArResolverContextBinder binder(stage->GetPathResolverContext());
                            const auto resolved = ArGetResolver().Resolve(anchored);
                            if (!resolved.empty()) {
                                filename = QString::fromStdString(resolved.GetPathString());
                                break;
                            }
                            const QString candidate = QString::fromStdString(anchored);
                            if (QFileInfo::exists(candidate)) {
                                filename = candidate;
                                break;
                            }
                        }
                    }
                }

                if (filename.isEmpty())
                    filename = unresolvedFilename;
            }
        }
    }

    if (filename.isEmpty())
        return {};

    QSize canvasSize = d.ui && d.ui->swatch ? d.ui->swatch->size() : QSize(512, 320);
    if (canvasSize.width() < 64 || canvasSize.height() < 64)
        canvasSize = QSize(512, 320);

    const QFileInfo fileInfo(filename);
    const QString cacheKey = QStringLiteral("%1|%2|%3|%4x%5|%6")
                                 .arg(fileInfo.absoluteFilePath())
                                 .arg(fileInfo.size())
                                 .arg(fileInfo.lastModified().toMSecsSinceEpoch())
                                 .arg(canvasSize.width())
                                 .arg(canvasSize.height())
                                 .arg(taggedColorSpace);

    if (const auto found = d.texturePreviewCache.constFind(cacheKey); found != d.texturePreviewCache.cend()) {
        d.texturePreviewCacheOrder.removeAll(cacheKey);
        d.texturePreviewCacheOrder.append(cacheKey);
        return found.value();
    }

    const QImage source = loadTextureWithOpenImageIO(filename, taggedColorSpace);
    if (source.isNull())
        return {};

    QImage result(canvasSize, QImage::Format_RGBA8888);
    result.fill(Qt::transparent);

    constexpr int margin = 16;
    const QSize available(std::max(1, canvasSize.width() - margin * 2), std::max(1, canvasSize.height() - margin * 2));
    const QImage scaled = source.scaled(available, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    const QPoint topLeft((canvasSize.width() - scaled.width()) / 2, (canvasSize.height() - scaled.height()) / 2);

    QPainter painter(&result);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.drawImage(topLeft, scaled);
    painter.end();

    d.texturePreviewCache.insert(cacheKey, result);
    d.texturePreviewCacheOrder.removeAll(cacheKey);
    d.texturePreviewCacheOrder.append(cacheKey);
    while (d.texturePreviewCacheOrder.size() > 32)
        d.texturePreviewCache.remove(d.texturePreviewCacheOrder.takeFirst());

    return result;
}

void
MaterialDialogPrivate::updatePropertySwatch()
{
    const QList<MaterialEntry> entries = d.ui->browserWidget->selectedEntries();
    if (entries.size() != 1) {
        d.ui->swatch->clear();
        d.ui->swatch->setMaterialPath(QString());
        d.ui->swatch->setToolTip(QString());
        return;
    }

    const MaterialEntry& entry = entries.first();
    const QString materialPath = QString::fromStdString(entry.materialPath.GetString());

    // Texture-producing nodes get a standalone 2D preview. Utility nodes such
    // as texcoord/place2d/math nodes keep the complete rendered material swatch
    // visible while the property editor inspects the selected node.
    const QImage texturePreview = imageNodePreview(d.previewNodeInfo);
    if (!texturePreview.isNull()) {
        d.ui->swatch->setToolTip(QString::fromStdString(d.previewNode.GetString()));
        d.ui->swatch->setMaterial(texturePreview, materialPath);
        return;
    }

    // Surface nodes and all non-image utility nodes fall back to the material's
    // rendered browser swatch. Keep the material path attached so drag/drop
    // always represents the currently displayed material.
    const int row = d.ui->browserWidget->rowForMaterialPath(entry.materialPath);
    const QImage image = row >= 0 ? d.ui->browserWidget->swatch(row) : QImage();

    d.ui->swatch->setToolTip(materialPath);
    if (image.isNull()) {
        d.ui->swatch->clear();
        d.ui->swatch->setMaterialPath(materialPath);
        return;
    }

    d.ui->swatch->setMaterial(image, materialPath);
}

SdfLayerRefPtr
MaterialDialogPrivate::swatchNetwork(const SdfPath& materialPath, bool force)
{
    if (materialPath.IsEmpty())
        return {};

    const QString key = QString::fromStdString(materialPath.GetString());
    if (!force) {
        const auto cached = d.swatchNetworks.constFind(key);
        if (cached != d.swatchNetworks.cend() && cached.value())
            return cached.value();
    }

    SdfLayerRefPtr network;
    QString error;
    {
        READ_LOCKER(locker, session()->stageLock(), "stageLock");
        const UsdStageRefPtr stage = session()->stageUnsafe();
        if (stage)
            network = MaterialUtils::materialNetworkLayer(stage, materialPath, error);
    }

    if (!network) {
        if (!error.isEmpty())
            setStatus(error);
        return {};
    }

    d.swatchNetworks.insert(key, network);
    return network;
}

void
MaterialDialogPrivate::requestSwatch(int row)
{
    const MaterialEntry* entry = d.ui->browserWidget->entry(row);
    if (!entry)
        return;

    if (!usesNativeSurfacePreview(entry->shaderId)) {
        d.renderer->requestPlaceholder(entry->materialPath);
        return;
    }

    const SdfLayerRefPtr network = swatchNetwork(entry->materialPath);
    if (!network)
        return;

    // Swatches always represent the complete authored network, but the layer passed
    // to MaterialRenderer now contains only this material and its connected nodes.
    d.renderer->request(entry->materialPath, network);
}


void
MaterialDialogPrivate::updateSwatch(const QString& materialPath, const QImage& image)
{
    const int row = d.ui->browserWidget->rowForMaterialPath(SdfPath(materialPath.toStdString()));
    if (row >= 0) {
        d.ui->browserWidget->setSwatch(row, image);
        updatePropertySwatch();
    }
}

void
MaterialDialogPrivate::previewFloat(const QString& parameter, double value)
{
    const QList<int> rows = d.ui->browserWidget->selectedRows();
    for (int row : rows) {
        const MaterialEntry* entry = d.ui->browserWidget->entry(row);
        if (!entry || !MaterialUtils::isSupportedParameter(*entry, parameter))
            continue;

        const SdfPath inputPath = MaterialUtils::inputPath(*entry, parameter);
        if (inputPath.IsEmpty())
            continue;

        VtValue authored;
        if (parameter == QStringLiteral("opacity")
            && entry->shaderId == QStringLiteral("ND_standard_surface_surfaceshader")) {
            authored = VtValue(GfVec3f(static_cast<float>(value)));
        }
        else {
            authored = VtValue(static_cast<float>(value));
        }

        // Interactive rendering uses the same complete UsdShade/MaterialX graph
        // as the final swatch, only at a smaller render target. No fallback shader
        // or currently-selected-node preview is involved.
        const SdfLayerRefPtr network = swatchNetwork(entry->materialPath);
        if (network)
            d.renderer->preview(entry->materialPath, network, inputPath, authored);
    }
}

void
MaterialDialogPrivate::previewColor(const QString& parameter, const QColor& value)
{
    const QList<int> rows = d.ui->browserWidget->selectedRows();
    const VtValue authored(GfVec3f(value.redF(), value.greenF(), value.blueF()));

    for (int row : rows) {
        const MaterialEntry* entry = d.ui->browserWidget->entry(row);
        if (!entry || !MaterialUtils::isSupportedParameter(*entry, parameter))
            continue;

        const SdfPath inputPath = MaterialUtils::inputPath(*entry, parameter);
        if (!inputPath.IsEmpty()) {
            const SdfLayerRefPtr network = swatchNetwork(entry->materialPath);
            if (network)
                d.renderer->preview(entry->materialPath, network, inputPath, authored);
        }
    }
}


void
MaterialDialogPrivate::previewFloatInputs(const QList<SdfPath>& inputPaths, double value)
{
    if (inputPaths.isEmpty())
        return;

    const QList<MaterialEntry>& entries = d.ui->browserWidget->entries();
    for (const SdfPath& inputPath : inputPaths) {
        if (inputPath.IsEmpty())
            continue;

        const SdfPath primPath = inputPath.GetPrimPath();
        const MaterialEntry* material = nullptr;
        for (const MaterialEntry& entry : entries) {
            if (primPath.HasPrefix(entry.materialPath)) {
                material = &entry;
                break;
            }
        }
        if (!material)
            continue;

        const SdfLayerRefPtr network = swatchNetwork(material->materialPath);
        if (network)
            d.renderer->preview(material->materialPath, network, inputPath, VtValue(static_cast<float>(value)));
    }
}

void
MaterialDialogPrivate::previewColorInputs(const QList<SdfPath>& inputPaths, const QColor& value)
{
    if (inputPaths.isEmpty())
        return;

    const VtValue authored(GfVec3f(value.redF(), value.greenF(), value.blueF()));
    const QList<MaterialEntry>& entries = d.ui->browserWidget->entries();
    for (const SdfPath& inputPath : inputPaths) {
        if (inputPath.IsEmpty())
            continue;

        const SdfPath primPath = inputPath.GetPrimPath();
        const MaterialEntry* material = nullptr;
        for (const MaterialEntry& entry : entries) {
            if (primPath.HasPrefix(entry.materialPath)) {
                material = &entry;
                break;
            }
        }
        if (!material)
            continue;

        const SdfLayerRefPtr network = swatchNetwork(material->materialPath);
        if (network)
            d.renderer->preview(material->materialPath, network, inputPath, authored);
    }
}

void
MaterialDialogPrivate::editFloat(const QString& parameter, double value)
{
    const QList<MaterialEntry> entries = d.ui->browserWidget->selectedEntries();
    QList<SdfPath> paths;

    for (const MaterialEntry& entry : entries) {
        if (!MaterialUtils::isSupportedParameter(entry, parameter))
            continue;

        const SdfPath path = MaterialUtils::inputPath(entry, parameter);
        if (!path.IsEmpty())
            paths.append(path);
    }

    if (paths.isEmpty())
        return;

    VtValue authored;
    if (parameter == "opacity") {
        const bool standardOnly = std::all_of(entries.cbegin(), entries.cend(), [](const MaterialEntry& entry) {
            return entry.shaderId == "ND_standard_surface_surfaceshader";
        });

        authored = standardOnly ? VtValue(GfVec3f(static_cast<float>(value))) : VtValue(static_cast<float>(value));
    }
    else {
        authored = VtValue(static_cast<float>(value));
    }

    session()->commandStack()->execute(new Command(setAttributeValues(paths, authored)));
}

void
MaterialDialogPrivate::editColor(const QString& parameter, const QColor& value)
{
    const QList<MaterialEntry> entries = d.ui->browserWidget->selectedEntries();
    QList<SdfPath> paths;

    for (const MaterialEntry& entry : entries) {
        if (!MaterialUtils::isSupportedParameter(entry, parameter))
            continue;

        const SdfPath path = MaterialUtils::inputPath(entry, parameter);
        if (!path.IsEmpty())
            paths.append(path);
    }

    if (paths.isEmpty())
        return;

    const GfVec3f color(value.redF(), value.greenF(), value.blueF());
    session()->commandStack()->execute(new Command(setAttributeValues(paths, VtValue(color))));
}

bool
MaterialDialogPrivate::ensureInputs(const QList<SdfPath>& inputPaths)
{
    if (inputPaths.isEmpty())
        return false;

    WRITE_LOCKER(locker, session()->stageLock(), "stageLock");
    const UsdStageRefPtr stage = session()->stageUnsafe();
    if (!stage)
        return false;

    for (const SdfPath& path : inputPaths) {
        if (!stage->GetAttributeAtPath(path) && !MaterialUtils::ensureShaderInput(stage, path))
            return false;
    }
    return true;
}

void
MaterialDialogPrivate::editFloatInputs(const QList<SdfPath>& inputPaths, double value)
{
    session()->commandStack()->execute(
        new Command(setShaderInputValues(inputPaths, VtValue(static_cast<float>(value)))));
}

void
MaterialDialogPrivate::editColorInputs(const QList<SdfPath>& inputPaths, const QColor& value)
{
    const GfVec3f color(value.redF(), value.greenF(), value.blueF());
    session()->commandStack()->execute(new Command(setShaderInputValues(inputPaths, VtValue(color))));
}

void
MaterialDialogPrivate::disconnectInputs(const QList<SdfPath>& inputPaths)
{
    if (!inputPaths.isEmpty()) {
        d.graphTopologyDirty = true;
        // The disconnect command is asynchronous. Wait for its USD notice before
        // rebuilding the graph/material-network snapshot so it cannot capture the
        // pre-disconnect network.
        session()->commandStack()->execute(new Command(disconnectShaderInputs(inputPaths)));
    }
}

void
MaterialDialogPrivate::clearInputs(const QList<SdfPath>& inputPaths)
{
    if (!inputPaths.isEmpty()) {
        // Clearing may reveal a weaker opinion/default. updatePrims() detects that
        // the property no longer has a value and refreshes only this material's
        // compact network snapshot.
        // Clear the authored value only. Do not remove the UsdShade input
        // property: NodeDef/schema-defined slots must remain part of the node
        // interface after clearing. This matches PropertyTree's Clear Value
        // semantics.
        session()->commandStack()->execute(new Command(clearAttributeValues(inputPaths)));
    }
}

void
MaterialDialogPrivate::connectShaderNode(const SdfPath& inputPath, const QString& shaderId, const QString& nodeName,
                                         const TfToken& outputName)
{
    if (!inputPath.IsEmpty() && !shaderId.isEmpty() && !outputName.IsEmpty() && ensureInputs({ inputPath })) {
        d.graphTopologyDirty = true;
        // The command authors topology asynchronously; updatePrims() performs the
        // refresh when the resulting USD notice arrives.
        session()->commandStack()->execute(
            new Command(stageviz::connectShaderNode(inputPath, shaderId, nodeName, outputName)));
    }
}

void
MaterialDialogPrivate::connectMaterialXNode(const SdfPath& inputPath, const QString& nodeDef, const QString& nodeName)
{
    if (!inputPath.IsEmpty() && !nodeDef.isEmpty() && ensureInputs({ inputPath })) {
        d.graphTopologyDirty = true;
        // The command authors topology asynchronously; updatePrims() performs the
        // refresh when the resulting USD notice arrives.
        session()->commandStack()->execute(new Command(stageviz::connectMaterialXNode(inputPath, nodeDef, nodeName)));
    }
}

void
MaterialDialogPrivate::createPreviewSurface()
{
    d.graphTopologyDirty = true;
    session()->commandStack()->execute(new Command(stageviz::newMaterial(MaterialType::PreviewSurface)));
}

void
MaterialDialogPrivate::createStandardSurface()
{
    d.graphTopologyDirty = true;
    session()->commandStack()->execute(new Command(stageviz::newMaterial(MaterialType::StandardSurface)));
}

void
MaterialDialogPrivate::createOpenPBRSurface()
{
    d.graphTopologyDirty = true;
    session()->commandStack()->execute(new Command(stageviz::newMaterial(MaterialType::OpenPBRSurface)));
}

void
MaterialDialogPrivate::createGltfPbr()
{
    d.graphTopologyDirty = true;
    session()->commandStack()->execute(new Command(stageviz::newMaterial(MaterialType::GltfPbr)));
}

void
MaterialDialogPrivate::loadMaterialX()
{
    const QString directory = settings()->value("materialXDir", QDir::homePath()).toString();

    // Use the platform's normal file picker. QFileDialog::getOpenFileName()
    // uses the native dialog when Qt/platform integration provides one.
    const QString filename = QFileDialog::getOpenFileName(d.dialog, tr("Load MaterialX"), directory,
                                                          tr("MaterialX (*.mtlx);;All Files (*)"));

    if (filename.isEmpty())
        return;
    QList<SdfPath> created;
    QString error;

    {
        WRITE_LOCKER(locker, session()->stageLock(), "stageLock");
        if (!MaterialUtils::importMaterialX(session()->stageUnsafe(), filename, created, error)) {
            setStatus(error);
            return;
        }
    }

    settings()->setValue("materialXDir", QFileInfo(filename).absolutePath());
    d.refreshTimer->start(0);
}

void
MaterialDialogPrivate::applyToSelection()
{
    const QList<MaterialEntry> materials = d.ui->browserWidget->selectedEntries();
    if (materials.size() != 1)
        return;

    const QList<SdfPath> selectedPaths = session()->selectionList()->paths();
    if (selectedPaths.isEmpty())
        return;

    QList<SdfPath> paths;
    path::PathCollector collector(paths);

    {
        READ_LOCKER(locker, session()->stageLock(), "stageLock");
        const UsdStageRefPtr stage = session()->stageUnsafe();
        if (!stage)
            return;

        for (const SdfPath& selectedPath : selectedPaths) {
            const SdfPath primPath = selectedPath.IsPropertyPath() ? selectedPath.GetPrimPath() : selectedPath;

            if (primPath.IsEmpty() || primPath == SdfPath::AbsoluteRootPath())
                continue;

            const UsdPrim prim = stage->GetPrimAtPath(primPath);
            if (!prim || !prim.IsValid())
                continue;

            collector.append(primPath);
        }
    }

    if (!paths.isEmpty())
        session()->commandStack()->execute(new Command(assignMaterial(paths, materials.first().materialPath)));
}

void
MaterialDialogPrivate::selectFromStage(bool materialsOnly)
{
    const QList<SdfPath> paths = session()->selectionList()->paths();
    if (paths.isEmpty()) {
        if (!materialsOnly)
            d.ui->browserWidget->selectRows({});
        return;
    }

    QSet<SdfPath> materialPaths;
    const auto purpose = materialBindingPurpose(session()->viewState()->materialPurpose());
    {
        READ_LOCKER(locker, session()->stageLock(), "stageLock");
        const UsdStageRefPtr stage = session()->stageUnsafe();
        if (!stage) {
            if (!materialsOnly)
                d.ui->browserWidget->selectRows({});
            return;
        }

        UsdShadeMaterialBindingAPI::BindingsCache bindings;
        UsdShadeMaterialBindingAPI::CollectionQueryCache collections;
        std::set<SdfPath> inspected;
        for (const SdfPath& path : paths) {
            const UsdPrim root = stage->GetPrimAtPath(path.IsPropertyPath() ? path.GetPrimPath() : path);
            if (!root)
                continue;
            if (root.IsA<UsdShadeMaterial>()) {
                materialPaths.insert(root.GetPath());
                continue;
            }
            if (materialsOnly)
                continue;
            for (const UsdPrim& prim : UsdPrimRange(root, UsdTraverseInstanceProxies())) {
                if (!inspected.insert(prim.GetPath()).second)
                    continue;
                const UsdShadeMaterial bound
                    = UsdShadeMaterialBindingAPI(prim).ComputeBoundMaterial(&bindings, &collections, purpose);
                if (bound)
                    materialPaths.insert(bound.GetPath());
            }
        }
    }

    QList<int> rows;
    for (const SdfPath& path : materialPaths) {
        const int row = d.ui->browserWidget->rowForMaterialPath(path);
        if (row >= 0)
            rows.append(row);
    }

    std::sort(rows.begin(), rows.end());
    if (!materialsOnly || !rows.isEmpty())
        d.ui->browserWidget->selectRows(rows);
}

void
MaterialDialogPrivate::deleteMaterials()
{
    const QList<MaterialEntry> materials = d.ui->browserWidget->selectedEntries();
    if (materials.isEmpty())
        return;

    QList<SdfPath> paths;
    paths.reserve(materials.size());

    for (const MaterialEntry& material : materials)
        paths.append(material.materialPath);

    // Deleting a material changes graph topology. Mark it dirty before the
    // command runs so the next structural refresh also prunes any open tab for
    // the removed material.
    d.graphTopologyDirty = true;
    session()->commandStack()->execute(new Command(deletePaths(paths)));
}

void
MaterialDialogPrivate::renameMaterial(const SdfPath& path, const QString& name)
{
    const QString trimmed = name.trimmed();
    if (path.IsEmpty() || trimmed.isEmpty())
        return;

    SdfPath destination;
    {
        READ_LOCKER(locker, session()->stageLock(), "stageLock");
        const UsdStageRefPtr usdStage = session()->stageUnsafe();
        if (!usdStage)
            return;

        QString error;
        destination = stage::buildRenamePath(usdStage, path, trimmed, error);
    }

    if (destination.IsEmpty() || destination == path)
        return;

    d.pendingRenameSource = path;
    d.pendingRenameDestination = destination;
    d.pendingMaterialSelection = destination;

    session()->commandStack()->execute(new Command(renamePath(path, trimmed)));
}

MaterialDialog::MaterialDialog(QWidget* parent)
    : QWidget(parent)
    , p(new MaterialDialogPrivate(this))
{}

MaterialDialog::~MaterialDialog() = default;

}  // namespace stageviz
