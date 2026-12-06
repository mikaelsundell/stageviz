// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell
// https://github.com/mikaelsundell/stageviz

#include "treewidget.h"
#include "application.h"
#include "mime.h"
#include "treeitem.h"
#include "ui.h"
#include <QAbstractSpinBox>
#include <QApplication>
#include <QEvent>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QPersistentModelIndex>
#include <QPointer>
#include <QSet>
#include <QSignalBlocker>
#include <QStyledItemDelegate>
#include <QTreeWidgetItemIterator>

namespace stageviz {


TreeWidget::ItemDelegate::ItemDelegate(QObject* parent)
    : QStyledItemDelegate(parent)
{}

TreeWidget::ItemDelegate::~ItemDelegate() = default;

TreeWidget::ItemDelegate::Layout
TreeWidget::ItemDelegate::layout(const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    QStyleOptionViewItem opt(option);
    initStyleOption(&opt, index);

    const int leftMargin = 8;
    const int rightMargin = 8;
    const int iconSpacing = 6;
    const int textSpacing = 8;
    const int iconSize = stageviz::ui()->iconSize(UI::UIScale::Small);
    const int xOffset = 10;
    const int yOffset = 2;

    Layout l;
    l.contentRect = opt.rect.adjusted(leftMargin, 0, -rightMargin, 0);
    l.hasDecoration = !opt.icon.isNull();

    if (index.column() == 0) {
        int x = l.contentRect.left() + xOffset;

        l.isCheckable = (index.flags() & Qt::ItemIsUserCheckable) && index.data(Qt::CheckStateRole).isValid();

        if (l.isCheckable) {
            l.checkRect = QRect(x, l.contentRect.center().y() - iconSize / 2 + yOffset, iconSize, iconSize);
            l.checkHitRect = l.checkRect;
            x = l.checkRect.right() + 1 + iconSpacing;
        }

        if (l.hasDecoration) {
            l.iconRect = QRect(x, l.contentRect.center().y() - iconSize / 2 + yOffset, iconSize, iconSize);
            l.iconHitRect = l.iconRect;
            x = l.iconRect.right() + 1 + textSpacing;
        }

        l.textRect = l.contentRect;
        l.textRect.setLeft(x);
        return l;
    }

    const bool hasText = !opt.text.isEmpty();

    if (l.hasDecoration && hasText) {
        int x = l.contentRect.left();

        l.iconRect = QRect(x, l.contentRect.center().y() - iconSize / 2 + yOffset, iconSize, iconSize);
        l.iconHitRect = l.iconRect;

        l.textRect = l.contentRect;
        l.textRect.setLeft(l.iconRect.right() + 1 + textSpacing);
    }
    else if (l.hasDecoration) {
        const int x = l.contentRect.center().x() - iconSize / 2;
        const int y = l.contentRect.center().y() - iconSize / 2 + yOffset;

        l.iconRect = QRect(x, y, iconSize, iconSize);
        l.iconHitRect = l.iconRect;
        l.textRect = QRect();
    }
    else {
        l.textRect = l.contentRect;
    }

    return l;
}

bool
TreeWidget::ItemDelegate::hitCheckbox(const QStyleOptionViewItem& option, const QModelIndex& index,
                                      const QPoint& pos) const
{
    const Layout l = layout(option, index);
    return l.isCheckable && l.checkHitRect.contains(pos);
}

bool
TreeWidget::ItemDelegate::editorEvent(QEvent* event, QAbstractItemModel* model, const QStyleOptionViewItem& option,
                                      const QModelIndex& index)
{
    const bool isCheckable = index.column() == 0 && (index.flags() & Qt::ItemIsUserCheckable)
                             && index.data(Qt::CheckStateRole).isValid();

    if (!isCheckable)
        return QStyledItemDelegate::editorEvent(event, model, option, index);

    if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonRelease) {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() == Qt::LeftButton && hitCheckbox(option, index, mouse->pos()))
            return true;
        return false;
    }

    if (event->type() == QEvent::MouseButtonDblClick) {
        auto* mouse = static_cast<QMouseEvent*>(event);
        const Layout l = layout(option, index);
        if (!l.textRect.contains(mouse->pos()))
            return true;
    }

    return QStyledItemDelegate::editorEvent(event, model, option, index);
}

void
TreeWidget::ItemDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    QStyleOptionViewItem opt(option);
    initStyleOption(&opt, index);
    opt.features &= ~QStyleOptionViewItem::HasCheckIndicator;
    opt.backgroundBrush = Qt::NoBrush;
    opt.state &= ~QStyle::State_HasFocus;

    const Layout l = layout(option, index);
    const int iconSize = stageviz::ui()->iconSize(UI::UIScale::Small);

    painter->save();

    if (index.column() == 0 && l.isCheckable) {
        painter->setBrush(stageviz::ui()->color(UI::ColorRole::BaseAlt));
        painter->setPen(stageviz::ui()->color(UI::ColorRole::BorderAlt));
        painter->drawRect(l.checkRect.adjusted(0, 0, -1, -1));

        const Qt::CheckState state = static_cast<Qt::CheckState>(index.data(Qt::CheckStateRole).toInt());

        if (state == Qt::Checked) {
            const QIcon checked = stageviz::ui()->icon(UI::IconRole::Checked, UI::UIScale::Small);
            painter->drawPixmap(l.checkRect.topLeft(), checked.pixmap(iconSize, iconSize));
        }
        else if (state == Qt::PartiallyChecked) {
            const QIcon partial = stageviz::ui()->icon(UI::IconRole::PartiallyChecked, UI::UIScale::Small);
            painter->drawPixmap(l.checkRect.topLeft(), partial.pixmap(iconSize, iconSize));
        }
    }

    if (!l.iconRect.isNull()) {
        opt.icon.paint(painter, l.iconRect, Qt::AlignCenter,
                       (opt.state & QStyle::State_Enabled) ? QIcon::Normal : QIcon::Disabled);
    }

    if (!l.textRect.isNull() && !opt.text.isEmpty()) {
        painter->setPen(opt.palette.color(QPalette::Text));
        painter->setFont(opt.font);
        painter->drawText(l.textRect, opt.displayAlignment | Qt::AlignVCenter,
                          opt.fontMetrics.elidedText(opt.text, Qt::ElideRight, l.textRect.width()));
    }

#ifdef STAGEVIZ_DEBUG_TREE_HITREGIONS
    painter->setBrush(Qt::NoBrush);

    if (!l.checkRect.isNull()) {
        QPen checkRectPen(Qt::yellow);
        checkRectPen.setWidth(1);
        painter->setPen(checkRectPen);
        painter->drawRect(l.checkRect.adjusted(0, 0, -1, -1));
    }

    if (!l.checkHitRect.isNull()) {
        QPen checkHitPen(Qt::cyan);
        checkHitPen.setWidth(1);
        painter->setPen(checkHitPen);
        painter->drawRect(l.checkHitRect.adjusted(0, 0, -1, -1));
    }

    if (!l.iconRect.isNull()) {
        QPen iconRectPen(Qt::red);
        iconRectPen.setWidth(1);
        painter->setPen(iconRectPen);
        painter->drawRect(l.iconRect.adjusted(0, 0, -1, -1));
    }

    if (!l.iconHitRect.isNull()) {
        QPen iconHitPen(Qt::magenta);
        iconHitPen.setWidth(1);
        painter->setPen(iconHitPen);
        painter->drawRect(l.iconHitRect.adjusted(0, 0, -1, -1));
    }

    QPen textPen(Qt::green);
    textPen.setWidth(1);
    painter->setPen(textPen);
    painter->drawRect(l.textRect.adjusted(0, 0, -1, -1));
#endif

    painter->restore();
}

class TreeWidgetPrivate : public QObject {
    Q_OBJECT
public:
    TreeWidgetPrivate();
    void init();
    bool eventFilter(QObject* watched, QEvent* event);
    void clearHit();
    void rebuildSelectionAncestors(bool repaint = true);
    void invalidateSelectionAncestors();
    void clearExternalSelection() noexcept;
    bool hasSelectedChildren(QTreeWidgetItem* item) const;
    bool isSelected(const QTreeWidgetItem* item) const;
    int visualRowIndex(const QModelIndex& index) const;
    int indexDepth(const QModelIndex& index) const;
    QModelIndex indexAtPosition(const QPoint& pos) const;
    QRect branchRect(const QRect& rect, const QModelIndex& index) const;
    QRect branchHitRect(const QRect& rect, const QModelIndex& index) const;
    bool hitBranch(const QPoint& pos, QModelIndex* outIndex = nullptr) const;
    bool hitCheckbox(const QPoint& pos, QModelIndex* outIndex = nullptr) const;
    bool hitSelectableContent(const QPoint& pos, QModelIndex* outIndex = nullptr) const;
    void drawBranches(QPainter* painter, const QRect& rect, const QModelIndex& index) const;
    void drawColumn(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const;
    QRect drawRow(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const;

public:
    enum DropMode { DropNone = 0, DropAboveItem = 1, DropOnItem = 2, DropBelowItem = 3 };

    struct Data {
        bool suppressSelection = false;
        bool branchExpanded = false;
        QSet<int> selectableColumns { 0 };
        QSet<int> backgroundSelectableColumns;
        QPersistentModelIndex branchIndex;
        QPersistentModelIndex checkboxIndex;
        QPointer<TreeWidget::ItemDelegate> delegate;
        QPointer<TreeWidget> tree;
        QSet<QTreeWidgetItem*> selectedAncestors;
    };

    Data d;
};

TreeWidgetPrivate::TreeWidgetPrivate() {}

void
TreeWidgetPrivate::init()
{
    d.delegate = new TreeWidget::ItemDelegate(d.tree.data());
    d.tree->setItemDelegate(d.delegate);
    d.tree->viewport()->installEventFilter(this);
    if (QItemSelectionModel* selection = d.tree->selectionModel()) {
        QObject::connect(selection, &QItemSelectionModel::selectionChanged, d.tree,
                         [this](const QItemSelection& selected, const QItemSelection& deselected) {
                             if (d.tree->hasExternalSelection())
                                 return;
                             rebuildSelectionAncestors();
                         });
    }
    QObject::connect(d.tree->model(), &QAbstractItemModel::modelReset, d.tree,
                     [this]() { rebuildSelectionAncestors(); });
    QObject::connect(d.tree->model(), &QAbstractItemModel::rowsAboutToBeRemoved, d.tree, [this]() {
        // The model can emit this while QTreeWidget is being destroyed.
        // Never call QAbstractItemView methods from model teardown signals.
        clearExternalSelection();
    });
    QObject::connect(d.tree->model(), &QAbstractItemModel::rowsRemoved, d.tree,
                     [this]() { rebuildSelectionAncestors(); });
    QObject::connect(d.tree->model(), &QAbstractItemModel::rowsInserted, d.tree,
                     [this]() { rebuildSelectionAncestors(); });
    QObject::connect(d.tree->model(), &QAbstractItemModel::rowsAboutToBeMoved, d.tree,
                     [this]() { invalidateSelectionAncestors(); });
    QObject::connect(d.tree->model(), &QAbstractItemModel::rowsMoved, d.tree,
                     [this]() { rebuildSelectionAncestors(); });
    QObject::connect(d.tree->model(), &QAbstractItemModel::layoutAboutToBeChanged, d.tree,
                     [this]() { invalidateSelectionAncestors(); });
    QObject::connect(d.tree->model(), &QAbstractItemModel::layoutChanged, d.tree,
                     [this]() { rebuildSelectionAncestors(); });
    QObject::connect(d.tree->model(), &QAbstractItemModel::modelAboutToBeReset, d.tree, [this]() {
        // The model can emit this while QTreeWidget is being destroyed.
        // Never call QAbstractItemView methods from model teardown signals.
        clearExternalSelection();
    });
}

bool
TreeWidgetPrivate::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == d.tree->viewport()) {
        // Derived trees can block selection-model signals during batched updates.
        // Synchronize the ancestor cache before Qt paints the viewport.
        if (event->type() == QEvent::Paint && !d.tree->hasExternalSelection()) {
            rebuildSelectionAncestors(false);
        }

        switch (event->type()) {
        case QEvent::MouseButtonPress: {
            auto* mouse = static_cast<QMouseEvent*>(event);
            if (mouse->button() != Qt::LeftButton)
                break;

            if (!d.tree->itemAt(mouse->pos())) {
                if (d.tree->hasExternalSelection())
                    break;
                d.tree->clearSelection();
                d.tree->setCurrentItem(nullptr);
                Q_EMIT d.tree->itemSelectionChanged();
                d.tree->viewport()->update();
                clearHit();
                return true;
            }

            QModelIndex index;
            if (hitBranch(mouse->pos(), &index)) {
                d.suppressSelection = true;
                d.branchIndex = index;
                d.branchExpanded = d.tree->isExpanded(index);
                d.checkboxIndex = QModelIndex();
                return true;
            }

            if (hitCheckbox(mouse->pos(), &index)) {
                d.suppressSelection = true;
                d.checkboxIndex = index;
                d.branchIndex = QModelIndex();
                d.branchExpanded = false;
                return true;
            }

            clearHit();
            break;
        }

        case QEvent::MouseButtonRelease: {
            auto* mouse = static_cast<QMouseEvent*>(event);
            if (mouse->button() != Qt::LeftButton)
                break;

            QModelIndex index;
            if (d.branchIndex.isValid()) {
                const bool releaseOnBranch = hitBranch(mouse->pos(), &index);
                const bool sameBranch = releaseOnBranch && index == d.branchIndex;
                if (sameBranch && d.tree->model()->hasChildren(index)) {
                    const bool targetExpanded = !d.branchExpanded;
                    d.tree->setExpanded(index, targetExpanded);
                }

                clearHit();
                return true;
            }

            if (d.checkboxIndex.isValid()) {
                const bool releaseOnCheckbox = hitCheckbox(mouse->pos(), &index);
                const bool sameCheckbox = releaseOnCheckbox && index == d.checkboxIndex;

                if (sameCheckbox) {
                    Qt::CheckState state = static_cast<Qt::CheckState>(index.data(Qt::CheckStateRole).toInt());
                    switch (state) {
                    case Qt::Unchecked: state = Qt::Checked; break;
                    case Qt::Checked:
                    case Qt::PartiallyChecked: state = Qt::Unchecked; break;
                    }

                    d.tree->model()->setData(index, state, Qt::CheckStateRole);
                }

                clearHit();
                return true;
            }

            break;
        }

        case QEvent::MouseButtonDblClick: {
            auto* mouse = static_cast<QMouseEvent*>(event);
            if (mouse->button() != Qt::LeftButton)
                break;

            if (hitBranch(mouse->pos()))
                return true;

            if (hitCheckbox(mouse->pos()))
                return true;

            break;
        }

        default: break;
        }
    }

    return QObject::eventFilter(watched, event);
}

void
TreeWidgetPrivate::clearHit()
{
    d.suppressSelection = false;
    d.branchIndex = QModelIndex();
    d.branchExpanded = false;
    d.checkboxIndex = QModelIndex();
}

void
TreeWidgetPrivate::clearExternalSelection() noexcept
{
    // Only invalidate our non-owning caches. In particular, do not call
    // QTreeWidget::clearSelection() while the model is removing its items:
    // Qt's view private data may already be in destruction.
    d.selectedAncestors.clear();
}

void
TreeWidgetPrivate::invalidateSelectionAncestors()
{
    d.selectedAncestors.clear();
}

void
TreeWidgetPrivate::rebuildSelectionAncestors(bool repaint)
{
    if (!d.tree || !d.tree->selectionModel()) {
        invalidateSelectionAncestors();
        return;
    }

    if (d.tree->hasExternalSelection())
        return;
    QSet<QTreeWidgetItem*> ancestors;
    QModelIndexList indexes;
    {
        indexes = d.tree->selectionModel()->selectedIndexes();
    }

    {
        for (const QModelIndex& index : indexes) {
            if (index.column() != 0)
                continue;
            QTreeWidgetItem* item = d.tree->itemFromIndex(index);
            for (QTreeWidgetItem* parent = item ? item->parent() : nullptr; parent; parent = parent->parent()) {
                if (ancestors.contains(parent))
                    break;
                ancestors.insert(parent);
            }
        }
    }

    if (ancestors == d.selectedAncestors)
        return;

    d.selectedAncestors.swap(ancestors);
    if (repaint)
        d.tree->viewport()->update();
}

bool
TreeWidgetPrivate::isSelected(const QTreeWidgetItem* item) const
{
    if (!item)
        return false;
    return item->isSelected();
}

bool
TreeWidgetPrivate::hasSelectedChildren(QTreeWidgetItem* item) const
{
    if (!item)
        return false;
    return d.selectedAncestors.contains(item);
}

int
TreeWidgetPrivate::visualRowIndex(const QModelIndex& index) const
{
    // Preserve stable, absolute visible-row parity across scrolling and
    // expanded/collapsed branches. Viewport-relative coordinates do not
    // provide a stable row number in QTreeWidget.
    int row = 0;
    QModelIndex current = index.siblingAtColumn(0);
    while (true) {
        const QModelIndex above = d.tree->indexAbove(current);
        if (!above.isValid())
            break;
        current = above;
        ++row;
    }
    return row;
}

int
TreeWidgetPrivate::indexDepth(const QModelIndex& index) const
{
    int depth = 0;
    QModelIndex parent = index.parent();

    while (parent.isValid()) {
        ++depth;
        parent = parent.parent();
    }

    return depth;
}

QModelIndex
TreeWidgetPrivate::indexAtPosition(const QPoint& pos) const
{
    QModelIndex index = d.tree->indexAt(pos);
    if (index.isValid())
        return index;

    index = d.tree->indexAt(QPoint(d.tree->indentation() + 20, pos.y()));
    if (index.isValid())
        return index;

    return d.tree->indexAt(QPoint(d.tree->viewport()->width() - 1, pos.y()));
}

QRect
TreeWidgetPrivate::branchRect(const QRect& rect, const QModelIndex& index) const
{
    const int size = ui()->iconSize(UI::UIScale::Small);
    const int x = 6 + indexDepth(index) * d.tree->indentation();
    const int y = rect.center().y() - size / 2 + 1;
    return QRect(x, y, size, size);
}

QRect
TreeWidgetPrivate::branchHitRect(const QRect& rect, const QModelIndex& index) const
{
    const QRect r = branchRect(rect, index);
    const int padLeft = 2;
    const int padRight = 2;
    const int padTop = 2;
    const int padBottom = 2;
    return r.adjusted(-padLeft, -padTop, padRight, padBottom);
}

bool
TreeWidgetPrivate::hitBranch(const QPoint& pos, QModelIndex* outIndex) const
{
    QModelIndex index = indexAtPosition(pos);
    if (!index.isValid())
        return false;

    index = index.siblingAtColumn(0);

    const QRect vr = d.tree->visualRect(index);
    const QRect br = branchHitRect(vr, index);

    if (!br.contains(pos))
        return false;

    if (outIndex)
        *outIndex = index;

    return true;
}

bool
TreeWidgetPrivate::hitCheckbox(const QPoint& pos, QModelIndex* outIndex) const
{
    QModelIndex index = indexAtPosition(pos);
    if (!index.isValid() || !d.delegate)
        return false;

    index = index.siblingAtColumn(0);

    const QRect vr = d.tree->visualRect(index);
    const QRect br = branchHitRect(vr, index);
    if (br.contains(pos))
        return false;

    const QStyleOptionViewItem opt = d.tree->itemViewOption(index);
    if (!d.delegate->hitCheckbox(opt, index, pos))
        return false;

    if (outIndex)
        *outIndex = index;

    return true;
}

bool
TreeWidgetPrivate::hitSelectableContent(const QPoint& pos, QModelIndex* outIndex) const
{
    const QModelIndex index = indexAtPosition(pos);
    if (!index.isValid() || !d.delegate)
        return false;

    if (index.column() == 0) {
        const QRect vr = d.tree->visualRect(index);
        const QRect br = branchHitRect(vr, index);
        if (br.contains(pos))
            return false;
    }

    const QStyleOptionViewItem opt = d.tree->itemViewOption(index);
    const auto layout = d.delegate->layout(opt, index);

    if (layout.isCheckable && layout.checkHitRect.contains(pos))
        return false;

    const bool selectableColumn = d.selectableColumns.contains(index.column());

    const bool inIcon = selectableColumn && !layout.iconHitRect.isNull() && layout.iconHitRect.contains(pos);
    const bool inText = selectableColumn && !layout.textRect.isNull() && layout.textRect.contains(pos);

    const bool inBackground = selectableColumn && d.backgroundSelectableColumns.contains(index.column())
                              && opt.rect.contains(pos);
    if (!inIcon && !inText && !inBackground)
        return false;

    if (outIndex)
        *outIndex = index;

    return true;
}

void
TreeWidgetPrivate::drawBranches(QPainter* painter, const QRect& rect, const QModelIndex& index) const
{
    Q_UNUSED(rect);

    const bool hasChildren = d.tree->model()->hasChildren(index);
    if (!hasChildren)
        return;

    const bool expanded = d.tree->isExpanded(index);
    const QRect vr = d.tree->visualRect(index);
    const QRect r = branchRect(vr, index);
    const QRect hr = branchHitRect(vr, index);

    const QIcon icon = expanded ? app()->ui()->icon(UI::IconRole::BranchOpen, UI::UIScale::Small)
                                : app()->ui()->icon(UI::IconRole::BranchClosed, UI::UIScale::Small);

    icon.paint(painter, r, Qt::AlignCenter);

#ifdef STAGEVIZ_DEBUG_TREE_HITREGIONS
    painter->save();
    painter->setBrush(Qt::NoBrush);

    QPen branchRectPen(Qt::blue);
    branchRectPen.setWidth(1);
    painter->setPen(branchRectPen);
    painter->drawRect(r.adjusted(0, 0, -1, -1));

    QPen branchHitPen(Qt::cyan);
    branchHitPen.setWidth(1);
    painter->setPen(branchHitPen);
    painter->drawRect(hr.adjusted(0, 0, -1, -1));

    painter->restore();
#endif
}

void
TreeWidgetPrivate::drawColumn(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    QStyleOptionViewItem opt(option);
    opt.rect = d.tree->visualRect(index);
    opt.features &= ~QStyleOptionViewItem::Alternate;
    opt.backgroundBrush = Qt::NoBrush;
    opt.state &= ~QStyle::State_HasFocus;

    QTreeWidgetItem* item = d.tree->itemFromIndex(index);
    if (d.tree->isItemSelected(item))
        opt.state |= QStyle::State_Selected;
    else
        opt.state &= ~QStyle::State_Selected;

    if (QAbstractItemDelegate* delegate = d.tree->itemDelegateForIndex(index))
        delegate->paint(painter, opt, index);
}

QRect
TreeWidgetPrivate::drawRow(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    QStyleOptionViewItem opt(option);
    opt.features &= ~QStyleOptionViewItem::Alternate;
    opt.backgroundBrush = Qt::NoBrush;

    QRect rowRect = d.tree->visualRect(index.siblingAtColumn(0));
    rowRect.setLeft(0);
    rowRect.setRight(d.tree->viewport()->width());

    QTreeWidgetItem* item = d.tree->itemFromIndex(index);

    const bool alternatingRow = visualRowIndex(index) % 2 == 1;
    const QColor bg = alternatingRow ? app()->ui()->color(UI::ColorRole::ItemAlt)
                                     : app()->ui()->color(UI::ColorRole::Item);

    const QBrush background = item ? item->background(0) : QBrush();
    if (background.style() != Qt::NoBrush && background.color().isValid())
        painter->fillRect(rowRect, background);
    else
        painter->fillRect(rowRect, bg);

    const bool selected = d.tree->isItemSelected(item);

    if (selected) {
        painter->fillRect(rowRect, app()->ui()->color(UI::ColorRole::Highlight));
    }
    else if (item && d.tree->hasSelectedDescendants(item)) {
        painter->fillRect(rowRect, app()->ui()->color(UI::ColorRole::HighlightAlt));
    }

    const qulonglong dropItemPtr = d.tree->property(mime::dropItemPtrProperty).toULongLong();
    const int dropMode = d.tree->property(mime::dropModeProperty).toInt();

    if (item && dropItemPtr != 0 && reinterpret_cast<qulonglong>(item) == dropItemPtr) {
        painter->save();

        QPen pen(app()->ui()->color(UI::ColorRole::Highlight));
        pen.setWidth(2);

        painter->setPen(pen);
        painter->setBrush(Qt::NoBrush);

        switch (dropMode) {
        case TreeWidgetPrivate::DropAboveItem:
            painter->drawLine(rowRect.left(), rowRect.top(), rowRect.right(), rowRect.top());
            break;
        case TreeWidgetPrivate::DropBelowItem:
            painter->drawLine(rowRect.left(), rowRect.bottom(), rowRect.right(), rowRect.bottom());
            break;
        case TreeWidgetPrivate::DropOnItem: painter->drawRect(rowRect.adjusted(1, 1, -2, -2)); break;
        default: break;
        }

        painter->restore();
    }

    return rowRect;
}

TreeWidget::TreeWidget(QWidget* parent)
    : QTreeWidget(parent)
    , p(new TreeWidgetPrivate())
{
    p->d.tree = this;
    p->init();
    setIndentation(12);
    setUniformRowHeights(true);

    QPalette treePalette = palette();
    treePalette.setColor(QPalette::Base, app()->ui()->color(UI::ColorRole::Item));
    setPalette(treePalette);

    QPalette viewportPalette = viewport()->palette();
    viewportPalette.setColor(QPalette::Base, app()->ui()->color(UI::ColorRole::Item));
    viewport()->setPalette(viewportPalette);
    viewport()->setAutoFillBackground(true);
}

TreeWidget::~TreeWidget()
{
    // Disconnect model notifications before QTreeWidget destroys its model.
    // Connections use this as their context, but QObject's automatic
    // disconnection happens too late (after derived destruction).
    if (model())
        QObject::disconnect(model(), nullptr, this, nullptr);
    if (selectionModel())
        QObject::disconnect(selectionModel(), nullptr, this, nullptr);
    if (viewport())
        viewport()->removeEventFilter(p.get());
}

void
TreeWidget::setColumnSelectable(int column, bool selectable, bool background)
{
    if (selectable)
        p->d.selectableColumns.insert(column);
    else
        p->d.selectableColumns.remove(column);
    if (selectable && background)
        p->d.backgroundSelectableColumns.insert(column);
    else
        p->d.backgroundSelectableColumns.remove(column);
}

bool
TreeWidget::columnSelectable(int column) const
{
    return p->d.selectableColumns.contains(column);
}

QStyleOptionViewItem
TreeWidget::itemViewOption(const QModelIndex& index) const
{
    QStyleOptionViewItem opt;
    initViewItemOption(&opt);
    opt.rect = visualRect(index);
    return opt;
}

bool
TreeWidget::viewportEvent(QEvent* event)
{
    if (event->type() == QEvent::DragLeave) {
        setProperty(mime::dropItemPtrProperty, QVariant::fromValue<qulonglong>(0));
        setProperty(mime::dropModeProperty, TreeWidgetPrivate::DropNone);
        viewport()->update();
    }

    return QTreeWidget::viewportEvent(event);
}

bool
TreeWidget::event(QEvent* event)
{
    if (event->type() == QEvent::FocusOut) {
        for (auto* widget = QApplication::focusWidget(); widget && widget != this; widget = widget->parentWidget()) {
            if (qobject_cast<QAbstractSpinBox*>(widget) && isAncestorOf(widget)) {
                // QAbstractItemView follows persistent editor focus here as
                // well as in eventFilter(). Keep the row chosen by a click.
                return QAbstractScrollArea::event(event);
            }
        }
    }
    return QTreeWidget::event(event);
}

bool
TreeWidget::eventFilter(QObject* watched, QEvent* event)
{
    // QAbstractItemView follows embedded editor focus by changing its current
    // row. Numeric fields own keyboard focus without changing the clicked row.
    if (event->type() == QEvent::FocusIn) {
        for (auto* widget = qobject_cast<QWidget*>(watched); widget && widget != viewport();
             widget = widget->parentWidget()) {
            if (qobject_cast<QAbstractSpinBox*>(widget) && isAncestorOf(widget))
                return false;
        }
    }
    return QTreeWidget::eventFilter(watched, event);
}

QItemSelectionModel::SelectionFlags
TreeWidget::selectionCommand(const QModelIndex& index, const QEvent* event) const
{
    if (p->d.suppressSelection) {
        return QItemSelectionModel::NoUpdate;
    }

    if (!event)
        return QTreeWidget::selectionCommand(index, event);

    switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    case QEvent::MouseButtonDblClick:
    case QEvent::MouseMove: {
        const auto* mouse = static_cast<const QMouseEvent*>(event);

        if (p->hitBranch(mouse->pos())) {
            return QItemSelectionModel::NoUpdate;
        }

        if (p->hitCheckbox(mouse->pos())) {
            return QItemSelectionModel::NoUpdate;
        }

        if (mouse->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier | Qt::MetaModifier)) {
            return QTreeWidget::selectionCommand(index, event);
        }

        QModelIndex contentIndex;
        if (p->hitSelectableContent(mouse->pos(), &contentIndex)) {
            return QTreeWidget::selectionCommand(index, event);
        }

        return QItemSelectionModel::NoUpdate;
    }

    default: break;
    }

    return QTreeWidget::selectionCommand(index, event);
}

void
TreeWidget::drawRow(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    const QRect rowRect = p->drawRow(painter, option, index);

    p->drawBranches(painter, rowRect, index);

    for (int column = 0; column < model()->columnCount(index.parent()); ++column) {
        const QModelIndex columnIndex = index.sibling(index.row(), column);
        if (!columnIndex.isValid())
            continue;

        QStyleOptionViewItem itemOpt;
        initViewItemOption(&itemOpt);
        itemOpt.rect = visualRect(columnIndex);

        p->drawColumn(painter, itemOpt, columnIndex);
    }
}

bool
TreeWidget::hasExternalSelection() const
{
    return false;
}

bool
TreeWidget::isItemSelected(const QTreeWidgetItem* item) const
{
    return item && item->isSelected();
}

bool
TreeWidget::hasSelectedDescendants(const QTreeWidgetItem* item) const
{
    return p->hasSelectedChildren(const_cast<QTreeWidgetItem*>(item));
}

}  // namespace stageviz

#include "treewidget.moc"
