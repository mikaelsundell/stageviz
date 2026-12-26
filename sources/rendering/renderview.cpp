// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell
// https://github.com/mikaelsundell/stageviz

#include "renderview.h"
#include "application.h"
#include "gizmowidget.h"
#include "notice.h"
#include "selectionlist.h"
#include "timelinewidget.h"
#include "ui.h"
#include "viewcontext.h"
#include <QClipboard>
#include <QEvent>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QLocale>
#include <QPixmap>
#include <QPointer>
#include <cmath>
#include <pxr/usd/usdGeom/tokens.h>

// generated files
#include "ui_renderview.h"

namespace stageviz {

namespace {
    constexpr int samplePrecision = 8;
    constexpr int sampleCellHeight = 28;
    constexpr int sampleCellInsets = 10;
}  // namespace

class RenderViewPrivate : public QObject {
public:
    void init();
    ViewportWidget* viewportWidget();
    void updatePanelVisibility();
    void updatePanelPage();
    void updateColorSample(const QPoint& pixel, const ViewportColorSample& sample);
    void updateColorSampleLayout();
    bool eventFilter(QObject* object, QEvent* event) override;

public Q_SLOTS:
    void updateBoundingBox(const GfBBox3d& bbox);
    void updateMask(const QList<SdfPath>& paths);
    void updatePrims(const NoticeBatch& batch);
    void updateSelection(const QList<SdfPath>& paths);
    void updateStage(UsdStageRefPtr stage, Session::LoadPolicy policy, Session::StageStatus status);
    void updateAuxiliary(UsdStageRefPtr auxiliary);
    void updateStageUp(Session::StageUp stageUp);

public:
    struct Data {
        QScopedPointer<ViewContext> context;
        QScopedPointer<Ui_RenderView> ui;
        QPointer<RenderView> view;
        QPointer<GizmoWidget> gizmoWidget;
        QList<QLabel*> linearSamples;
        QColor sampledDisplayColor;
        int defaultToolsHeight = 0;
        bool panelVisible = true;
        bool toolsVisible = true;
        bool sampleToolEnabled = false;
        bool compactColorSample = false;
    };
    Data d;
};

void
RenderViewPrivate::init()
{
    d.ui.reset(new Ui_RenderView());
    d.ui->setupUi(d.view.data());
    d.defaultToolsHeight = d.ui->panelWidget->minimumHeight();
    d.linearSamples = { d.ui->viewportSampleLinearR, d.ui->viewportSampleLinearG, d.ui->viewportSampleLinearB,
                        d.ui->viewportSampleLinearA };
    const auto setupSampleCells = [](const QList<QLabel*>& cells, const QString& widthText, int extraPadding) {
        for (auto* cell : cells) {
            cell->setProperty("SampleValue", true);
            cell->setAlignment(Qt::AlignCenter);
            cell->ensurePolished();
            cell->setFixedSize(cell->fontMetrics().horizontalAdvance(widthText) + sampleCellInsets + extraPadding,
                               sampleCellHeight);
        }
    };
    const QLocale locale;
    setupSampleCells(d.linearSamples, locale.toString(-9.99999999, 'f', samplePrecision), 4);
    setupSampleCells({ d.ui->viewportSampleDisplayR, d.ui->viewportSampleDisplayG, d.ui->viewportSampleDisplayB },
                     QStringLiteral("255"), 12);
    d.ui->viewportSamplePosition->ensurePolished();
    d.ui->viewportSamplePosition->setFixedWidth(
        d.ui->viewportSamplePosition->fontMetrics().horizontalAdvance(QStringLiteral("99999, 99999")));
    d.ui->viewportSamplePosition->setAlignment(Qt::AlignCenter);
    d.ui->sampleToolPage->installEventFilter(this);
    d.context.reset(new ViewContext(d.view.data()));
    d.context->setStageLock(session()->stageLock());
    d.context->setCommandStack(session()->commandStack());
    d.context->setSelectionList(session()->selectionList());
    d.context->setViewState(session()->viewState());
    viewportWidget()->setContext(d.context.data());
    d.gizmoWidget = new GizmoWidget(viewportWidget(), d.view.data());
    d.ui->gizmoWidgetLayout->addWidget(d.gizmoWidget);
    TimelineWidget* timelineWidget = new TimelineWidget(d.view.data());
    timelineWidget->setObjectName("timelineControls");
    timelineWidget->setAttribute(Qt::WA_DeleteOnClose, false);
    d.ui->timelineControlsLayout->addWidget(timelineWidget);

    // connect
    connect(viewportWidget(), &ViewportWidget::captureReady, d.view, &RenderView::captureReady);
    connect(viewportWidget(), &ViewportWidget::renderReady, d.view, &RenderView::renderReady);
    connect(viewportWidget(), &ViewportWidget::displayBackgroundChanged, d.view, &RenderView::displayBackgroundChanged);
    connect(viewportWidget(), &ViewportWidget::renderProgress, d.view, &RenderView::renderProgress);
    connect(viewportWidget(), &ViewportWidget::statusMessage, d.view, &RenderView::statusMessage);
    connect(viewportWidget(), &ViewportWidget::statusReady, d.view, &RenderView::statusReady);
    connect(timelineWidget, &TimelineWidget::timeCodeChanged, d.view, &RenderView::setTimeCode);
    connect(d.ui->panelWidget, &QStackedWidget::currentChanged, this, [this](int) { updatePanelVisibility(); });
    connect(d.gizmoWidget, &GizmoWidget::activeChanged, this, &RenderViewPrivate::updatePanelPage);
    connect(viewportWidget(), &ViewportWidget::colorSampleChanged, this, &RenderViewPrivate::updateColorSample);
    connect(d.ui->viewportSampleSwatch, &QToolButton::clicked, this, [this]() {
        if (d.sampledDisplayColor.isValid()) {
            const auto text = tr("%1   Linear   R %2   G %3   B %4   A %5   ·   Display   R %6   G %7   B %8")
                                  .arg(d.ui->viewportSamplePosition->text(), d.ui->viewportSampleLinearR->text(),
                                       d.ui->viewportSampleLinearG->text(), d.ui->viewportSampleLinearB->text(),
                                       d.ui->viewportSampleLinearA->text(), d.ui->viewportSampleDisplayR->text(),
                                       d.ui->viewportSampleDisplayG->text(), d.ui->viewportSampleDisplayB->text());
            QGuiApplication::clipboard()->setText(text);
            viewportWidget()->setFocus(Qt::OtherFocusReason);
        }
    });
    connect(viewportWidget(), &ViewportWidget::sampleToolEnabledChanged, this, [this](bool enabled) {
        d.sampleToolEnabled = enabled;
        updateColorSample({}, {});
        updatePanelPage();
        Q_EMIT d.view->sampleToolEnabledChanged(enabled);
    });
    connect(d.gizmoWidget, &GizmoWidget::statusMessage, d.view, &RenderView::statusMessage);
    connect(session(), &Session::boundingBoxChanged, this, &RenderViewPrivate::updateBoundingBox);
    connect(session(), &Session::maskChanged, this, &RenderViewPrivate::updateMask);
    connect(session(), &Session::primsChanged, this, &RenderViewPrivate::updatePrims);
    connect(session(), &Session::redrawRequested, viewportWidget(), QOverload<>::of(&QWidget::update));
    connect(session(), &Session::stageChanged, this, &RenderViewPrivate::updateStage);
    connect(session(), &Session::stageRetargeting, viewportWidget(), &ViewportWidget::retargetStage);
    connect(session(), &Session::stageRetargeted, this, [this](const UsdStageRefPtr& stage) {
        if (stage == session()->stage())
            viewportWidget()->updateStage(stage);
    });
    connect(session(), &Session::stageUpChanged, this, &RenderViewPrivate::updateStageUp);
    updatePanelPage();
}

void
RenderViewPrivate::updatePanelVisibility()
{
    const int height = d.sampleToolEnabled && d.compactColorSample
                           ? 2 * sampleCellHeight + d.ui->viewportSampleReadoutLayout->verticalSpacing() + 8
                           : d.defaultToolsHeight;
    d.ui->panelWidget->setFixedHeight(height);
    d.ui->panelWidget->setVisible(d.panelVisible && (d.toolsVisible || d.sampleToolEnabled));
}

void
RenderViewPrivate::updatePanelPage()
{
    auto* normalPage = d.gizmoWidget->isActive() ? d.ui->gizmoPage : d.ui->timelinePage;
    d.ui->panelWidget->setCurrentWidget(d.sampleToolEnabled ? d.ui->sampleToolPage : normalPage);
    updateColorSampleLayout();
    updatePanelVisibility();
}

void
RenderViewPrivate::updateColorSample(const QPoint& pixel, const ViewportColorSample& sample)
{
    const bool valid = sample.display.isValid();
    if (valid && sample.display != d.sampledDisplayColor) {
        QPixmap swatch(d.ui->viewportSampleSwatch->iconSize());
        swatch.fill(sample.display);
        d.ui->viewportSampleSwatch->setIcon(QIcon(swatch));
    }
    d.sampledDisplayColor = sample.display;
    d.ui->viewportSampleHint->setVisible(!valid);
    d.ui->viewportSampleReadout->setVisible(valid);
    if (!valid)
        return;

    d.ui->viewportSamplePosition->setText(QStringLiteral("%1, %2").arg(pixel.x()).arg(pixel.y()));
    QLocale locale;
    locale.setNumberOptions(QLocale::OmitGroupSeparator);
    for (int channel = 0; channel < d.linearSamples.size(); ++channel) {
        const float value = sample.linear[channel];
        const float magnitude = std::abs(value);
        const bool scientific = magnitude >= 1000.0f || (magnitude > 0.0f && magnitude < 0.0001f);
        const auto text = locale.toString(value, scientific ? 'e' : 'f', samplePrecision);
        auto* cell = d.linearSamples[channel];
        if (cell->text() == text)
            continue;

        // Keep the cell fixed while fitting the full scientific form when needed.
        auto font = cell->font();
        font.setStretch(QFont::Unstretched);
        const int textWidth = QFontMetrics(font, cell).horizontalAdvance(text);
        const int availableWidth = cell->width() - sampleCellInsets;
        if (textWidth > availableWidth)
            font.setStretch(qMax(1, 100 * availableWidth / textWidth));
        if (cell->font().stretch() != font.stretch())
            cell->setFont(font);
        cell->setText(text);
    }
    d.ui->viewportSampleDisplayR->setNum(sample.display.red());
    d.ui->viewportSampleDisplayG->setNum(sample.display.green());
    d.ui->viewportSampleDisplayB->setNum(sample.display.blue());
    updateColorSampleLayout();
}

void
RenderViewPrivate::updateColorSampleLayout()
{
    if (!d.sampleToolEnabled)
        return;

    const auto margins = d.ui->colorSamplerLayout->contentsMargins();
    auto* layout = d.ui->viewportSampleReadoutLayout;
    const int width = margins.left() + margins.right() + 2 * layout->horizontalSpacing()
                      + d.ui->viewportSampleLocation->sizeHint().width()
                      + d.ui->viewportSampleLinear->sizeHint().width()
                      + d.ui->viewportSampleDisplay->sizeHint().width();
    const bool compact = width > d.ui->sampleToolPage->width();
    if (compact == d.compactColorSample)
        return;

    d.compactColorSample = compact;
    layout->removeWidget(d.ui->viewportSampleLocation);
    layout->removeWidget(d.ui->viewportSampleLinear);
    layout->removeWidget(d.ui->viewportSampleDisplay);
    if (compact) {
        layout->addWidget(d.ui->viewportSampleLinear, 0, 0, 1, 2, Qt::AlignHCenter);
        layout->addWidget(d.ui->viewportSampleLocation, 1, 0, Qt::AlignRight);
        layout->addWidget(d.ui->viewportSampleDisplay, 1, 1, Qt::AlignLeft);
    }
    else {
        layout->addWidget(d.ui->viewportSampleLocation, 0, 0);
        layout->addWidget(d.ui->viewportSampleLinear, 0, 1);
        layout->addWidget(d.ui->viewportSampleDisplay, 0, 2);
    }
    updatePanelVisibility();
}

bool
RenderViewPrivate::eventFilter(QObject* object, QEvent* event)
{
    if (object == d.ui->sampleToolPage && event->type() == QEvent::Resize)
        updateColorSampleLayout();
    return QObject::eventFilter(object, event);
}

ViewportWidget*
RenderViewPrivate::viewportWidget()
{
    return d.ui->imagingGLWidget;
}

void
RenderViewPrivate::updateBoundingBox(const GfBBox3d& bbox)
{
    viewportWidget()->updateBoundingBox(bbox);
}

void
RenderViewPrivate::updateMask(const QList<SdfPath>& paths)
{
    viewportWidget()->updateMask(paths);
}

void
RenderViewPrivate::updatePrims(const NoticeBatch& batch)
{
    viewportWidget()->updatePrims(batch);
}

void
RenderViewPrivate::updateStage(UsdStageRefPtr stage, Session::LoadPolicy policy, Session::StageStatus status)
{
    Q_UNUSED(stage);
    Q_UNUSED(policy);

    if (status == Session::StageStatus::Loaded) {
        const TfToken stageUp = session()->stageUp() == Session::StageUp::Z ? UsdGeomTokens->z : UsdGeomTokens->y;

        viewportWidget()->updateStageUp(stageUp);
        viewportWidget()->updateStage(session()->stage());
        viewportWidget()->updateBoundingBox(session()->boundingBox());
    }
    else {
        viewportWidget()->close();
    }
    if (d.gizmoWidget)
        d.gizmoWidget->refresh();
}

void
RenderViewPrivate::updateAuxiliary(UsdStageRefPtr auxiliary)
{
    viewportWidget()->updateAuxiliary(auxiliary);
}

void
RenderViewPrivate::updateStageUp(Session::StageUp stageUp)
{
    const TfToken token = stageUp == Session::StageUp::Z ? UsdGeomTokens->z : UsdGeomTokens->y;

    viewportWidget()->updateStageUp(token);
}

RenderView::RenderView(QWidget* parent)
    : QWidget(parent)
    , p(new RenderViewPrivate())
{
    p->d.view = this;
    p->init();
}

RenderView::~RenderView() = default;

QImage
RenderView::captureImage()
{
    return p->viewportWidget()->captureImage();
}

ViewportCapture
RenderView::captureViewport(QString& error)
{
    return p->viewportWidget()->captureViewport(error);
}

QJsonObject
RenderView::inspectPrim(const SdfPath& path, QString& error)
{
    return p->viewportWidget()->inspectPrim(path, error);
}

QList<SdfPath>
RenderView::capturePaths(bool accumulate)
{
    return p->viewportWidget()->capturePaths(accumulate);
}

void
RenderView::captureVisible()
{
    capturePaths();
}

void
RenderView::clearVisibleCapture()
{
    p->viewportWidget()->clearVisibleCapture();
}

QList<SdfPath>
RenderView::visibleCapturePaths() const
{
    return p->viewportWidget()->visibleCapturePaths();
}

bool
RenderView::transformEnabled() const
{
    return p->viewportWidget()->transformEnabled();
}

void
RenderView::setTransformEnabled(bool enabled)
{
    p->viewportWidget()->setTransformEnabled(enabled);
}

bool
RenderView::pivotEnabled() const
{
    return p->viewportWidget()->pivotEnabled();
}

void
RenderView::setPivotEnabled(bool enabled)
{
    p->viewportWidget()->setPivotEnabled(enabled);
}

bool
RenderView::moveEnabled() const
{
    return p->viewportWidget()->moveEnabled();
}

void
RenderView::setMoveEnabled(bool enabled)
{
    p->viewportWidget()->setMoveEnabled(enabled);
}

bool
RenderView::rotateEnabled() const
{
    return p->viewportWidget()->rotateEnabled();
}

void
RenderView::setRotateEnabled(bool enabled)
{
    p->viewportWidget()->setRotateEnabled(enabled);
}

bool
RenderView::scaleEnabled() const
{
    return p->viewportWidget()->scaleEnabled();
}

void
RenderView::setScaleEnabled(bool enabled)
{
    p->viewportWidget()->setScaleEnabled(enabled);
}

void
RenderView::setPanelVisible(bool visible)
{
    p->d.panelVisible = visible;
    p->updatePanelVisibility();
}

void
RenderView::setSampleToolEnabled(bool enabled)
{
    p->viewportWidget()->setSampleToolEnabled(enabled);
}

void
RenderView::setToolsVisible(bool visible)
{
    p->d.toolsVisible = visible;
    p->updatePanelVisibility();
}

GfBBox3d
RenderView::framingBounds(const QList<SdfPath>& paths) const
{
    return p->viewportWidget()->framingBounds(paths);
}

void
RenderView::setTimeCode(double timeCode)
{
    p->viewportWidget()->setTimeCode(timeCode);
}

double
RenderView::timeCode() const
{
    return p->viewportWidget()->timeCode();
}

void
RenderView::updateAuxiliary(UsdStageRefPtr auxiliary)
{
    p->updateAuxiliary(auxiliary);
}

}  // namespace stageviz
