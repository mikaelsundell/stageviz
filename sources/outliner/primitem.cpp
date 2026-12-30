// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell
// https://github.com/mikaelsundell/stageviz

#include "primitem.h"
#include "application.h"
#include "command.h"
#include "indextree.h"
#include "outlinertree.h"
#include "qtutils.h"
#include "tracelocks.h"
#include "ui.h"
#include "usdutils.h"
#include "viewcontext.h"
#include <QBrush>
#include <QFont>
#include <QIcon>
#include <QItemSelectionModel>
#include <QPixmap>
#include <QPointer>
#include <QSet>
#include <QStringList>
#include <algorithm>
#include <pxr/usd/sdf/primSpec.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usdGeom/camera.h>
#include <pxr/usd/usdGeom/gprim.h>
#include <pxr/usd/usdGeom/imageable.h>
#include <pxr/usd/usdGeom/scope.h>
#include <pxr/usd/usdGeom/tokens.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdLux/lightAPI.h>
#include <pxr/usd/usdLux/lightFilter.h>

PXR_NAMESPACE_USING_DIRECTIVE

namespace stageviz {

class PrimItemPrivate {
public:
    void init();
    void updateCache();

    struct Data {
        UsdStageRefPtr stage;
        SdfPath path;
        PrimItem* item = nullptr;
        bool dirty = true;
        quint64 payloadCheckRevision = 0;
        int payloadCheckState = -1;
        bool visible = true;
        bool active = true;
        bool hasPayload = false;
        bool isAuthoredInEditTarget = true;
        bool isRoot = false;
        bool isGprim = false;
        bool isLight = false;
        bool isCamera = false;
        bool isGroup = false;
        bool isInstance = false;
        bool isInstanceProxy = false;
        bool supportsVisibility = false;
        bool isDefaultPrim = false;
        bool hasDirectOverride = false;
        bool hasDescendantOverride = false;
        QStringList compositionLayers;
        bool compositionLayersCached = false;
        QString editName;
        QString name;
        QString typeName;
    };

    Data d;
};

void
PrimItemPrivate::init()
{
    d.item->setFlags(d.item->flags() | Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable
                     | Qt::ItemIsEditable);
    d.item->setCheckState(0, Qt::Unchecked);
}

void
PrimItemPrivate::updateCache()
{
    if (!d.dirty)
        return;

    d.visible = true;
    d.active = false;
    d.hasPayload = false;
    d.isAuthoredInEditTarget = true;
    d.isRoot = false;
    d.isGprim = false;
    d.isLight = false;
    d.isCamera = false;
    d.isGroup = false;
    d.isInstance = false;
    d.isInstanceProxy = false;
    d.supportsVisibility = false;
    d.isDefaultPrim = false;
    d.compositionLayers.clear();
    d.compositionLayersCached = false;
    d.name.clear();
    d.typeName.clear();

    if (!d.stage) {
        d.dirty = false;
        return;
    }

    const UsdPrim prim = d.stage->GetPrimAtPath(d.path);
    d.isRoot = prim == d.stage->GetPseudoRoot();

    if (prim) {
        d.active = prim.IsActive();
        d.hasPayload = prim.HasPayload();
        d.name = StringToQString(prim.GetName().GetString());
        d.typeName = StringToQString(prim.GetTypeName().GetString());
        const SdfLayerHandle editLayer = d.stage->GetEditTarget().GetLayer();
        d.isAuthoredInEditTarget = editLayer && stage::isAuthoredInLayer(d.stage, editLayer, d.path);
        d.isGprim = prim.IsA<UsdGeomGprim>();
        d.isLight = prim.HasAPI<UsdLuxLightAPI>() || prim.IsA<UsdLuxLightFilter>();
        d.isCamera = prim.IsA<UsdGeomCamera>();
        d.isGroup = d.isRoot || d.typeName.isEmpty() || prim.IsA<UsdGeomXform>() || prim.IsA<UsdGeomScope>();
        d.isInstance = prim.IsInstance();
        d.isInstanceProxy = prim.IsInstanceProxy();
        d.supportsVisibility = !d.isInstanceProxy && prim.IsA<UsdGeomImageable>()
                               && d.typeName != QStringLiteral("GeomSet");

        const UsdPrim defaultPrim = d.stage->GetDefaultPrim();
        d.isDefaultPrim = defaultPrim && defaultPrim == prim;

        if (d.active && prim != d.stage->GetPseudoRoot())
            d.visible = stage::isVisible(d.stage, d.path);
    }
    else {
        d.name = StringToQString(d.path.GetName());
    }

    d.dirty = false;
}

PrimItem::PrimItem(QTreeWidget* parent, const UsdStageRefPtr& stage, const SdfPath& path)
    : TreeItem(parent)
    , p(new PrimItemPrivate())
{
    p->d.item = this;
    p->d.stage = stage;
    p->d.path = path;
    p->init();
}

PrimItem::PrimItem(QTreeWidgetItem* parent, const UsdStageRefPtr& stage, const SdfPath& path)
    : TreeItem(parent)
    , p(new PrimItemPrivate())
{
    p->d.item = this;
    p->d.stage = stage;
    p->d.path = path;
    p->init();
}

PrimItem::~PrimItem() = default;

QVariant
PrimItem::data(int column, int role) const
{
    p->updateCache();
    const SdfPath path = p->d.path;

    if (role == PrimItem::TypeName)
        return p->d.typeName;

    if (role == PrimItem::StrongestLayer || role == PrimItem::CompositionLayers) {
        if (!p->d.compositionLayersCached) {
            if (p->d.stage && !p->d.isRoot) {
                const UsdPrim prim = p->d.stage->GetPrimAtPath(path);
                if (prim) {
                    const auto stack = prim.GetPrimStack();
                    QSet<QString> seen;
                    seen.reserve(int(stack.size()));
                    for (const auto& spec : stack) {
                        const QString identifier = QString::fromStdString(spec->GetLayer()->GetIdentifier());
                        if (!seen.contains(identifier)) {
                            seen.insert(identifier);
                            p->d.compositionLayers.append(identifier);
                        }
                    }
                    std::reverse(p->d.compositionLayers.begin(), p->d.compositionLayers.end());
                }
            }
            p->d.compositionLayersCached = true;
        }
        if (role == PrimItem::CompositionLayers)
            return p->d.compositionLayers;
        return p->d.compositionLayers.isEmpty() ? QString() : p->d.compositionLayers.constLast();
    }


    if (role == Qt::FontRole && !p->d.isRoot && !p->d.isAuthoredInEditTarget) {
        const QVariant base = TreeItem::data(column, role);
        QFont font = base.isValid() ? base.value<QFont>() : treeWidget() ? treeWidget()->font() : QFont();
        font.setItalic(true);
        return font;
    }

    if (column == Name && role == Qt::CheckStateRole && (flags() & Qt::ItemIsAutoTristate)) {
        const auto* tree = dynamic_cast<const OutlinerTree*>(treeWidget());
        const int state = payloadCheckState(tree ? tree->payloadCheckRevision() : 0);
        return state < 0 ? int(Qt::Unchecked) : state;
    }

    bool selected = false;
    if (const QTreeWidget* tree = treeWidget()) {
        if (const auto* indexTree = dynamic_cast<const IndexTree*>(tree))
            selected = indexTree->isItemSelected(this);
        else if (tree->selectionModel())
            selected = tree->selectionModel()->isSelected(tree->indexFromItem(this, column));
    }

    if (role == Qt::ForegroundRole && p->d.visible && (p->d.isInstance || p->d.isInstanceProxy) && !selected) {
        return QBrush(ui()->color(UI::ColorRole::Readonly));
    }

    if (column == Name) {
        if (role == Qt::DisplayRole)
            return p->d.name;

        if (role == Qt::EditRole)
            return p->d.editName.isEmpty() ? p->d.name : p->d.editName;

        if (role == PrimItem::EditName)
            return p->d.editName;
    }

    if (role == Qt::DisplayRole || role == Qt::EditRole) {
        switch (column) {
        case Override:
        case Visibility: return QString();
        default: break;
        }
    }

    if (role == Qt::ToolTipRole) {
        if (column == Override) {
            if (const auto* tree = dynamic_cast<const OutlinerTree*>(treeWidget()))
                return tree->overrideToolTip(path);
            return QVariant();
        }

        if (p->d.name.isEmpty())
            return QVariant();

        QList<QPair<QString, QString>> fields { { QStringLiteral("Type"), p->d.isRoot ? QStringLiteral("Stage root")
                                                                          : p->d.typeName.isEmpty()
                                                                              ? QStringLiteral("Untyped")
                                                                              : p->d.typeName },
                                                { QStringLiteral("Path"), StringToQString(path.GetString()) } };
        if (p->d.stage) {
            const auto* tree = dynamic_cast<const OutlinerTree*>(treeWidget());
            const auto* context = tree ? tree->context() : nullptr;
            READ_LOCKER(locker, context ? context->stageLock() : nullptr, "stageLock");
            fields.append(qt::primLayerToolTipFields(p->d.stage->GetPrimAtPath(path)));
        }
        if (p->d.isInstanceProxy)
            fields.append({ QStringLiteral("Instance"), QStringLiteral("Proxy (read-only)") });
        else if (p->d.isInstance)
            fields.append({ QStringLiteral("Instance"), QStringLiteral("Instance root") });
        return qt::toolTip(p->d.name, fields);
    }

    if (role == Qt::DecorationRole && column == Name) {
        UI::IconRole iconRole = UI::IconRole::Prim;

        if (p->d.typeName == "Material" || p->d.typeName == "Shader")
            iconRole = UI::IconRole::Material;
        else if (p->d.isLight)
            iconRole = UI::IconRole::Light;
        else if (p->d.isCamera)
            iconRole = UI::IconRole::Camera;
        else if (p->d.isGprim)
            iconRole = UI::IconRole::Geometry;

        if (p->d.hasPayload)
            iconRole = UI::IconRole::Payload;

        if (p->d.isInstance && !p->d.isInstanceProxy)
            iconRole = UI::IconRole::Instance;
        else if (p->d.isInstanceProxy && p->d.isGroup && iconRole == UI::IconRole::Prim)
            iconRole = UI::IconRole::Proxy;

        if (p->d.isDefaultPrim)
            iconRole = UI::IconRole::DefaultPrim;

        return QIcon(ui()->icon(iconRole, UI::UIScale::Medium));
    }

    if (role == Qt::DecorationRole && column == Override) {
        if (p->d.hasDirectOverride)
            return ui()->icon(UI::IconRole::Override, UI::UIScale::Medium);

        if (p->d.hasDescendantOverride)
            return ui()->icon(UI::IconRole::Over, UI::UIScale::Medium);

        return QVariant();
    }

    if (role == Qt::DecorationRole && column == Visibility) {
        if (!p->d.active || p->d.isRoot || !p->d.supportsVisibility)
            return QVariant();

        return ui()->icon(p->d.visible ? UI::IconRole::Visible : UI::IconRole::Hidden, UI::UIScale::Medium);
    }

    if (role == PrimItem::Path)
        return StringToQString(path.GetString());

    return TreeItem::data(column, role);
}

void
PrimItem::setData(int column, int role, const QVariant& value)
{
    if (column == Name && role == Qt::CheckStateRole) {
        // Qt emits itemChanged before later model dataChanged connections run.
        // Invalidate first so checkbox commands observe the newly stored state.
        if (auto* tree = dynamic_cast<OutlinerTree*>(treeWidget()))
            tree->invalidatePayloadChecks();
        p->d.payloadCheckRevision = 0;
    }

    if (column == Name && (role == Qt::EditRole || role == PrimItem::EditName)) {
        const QString newName = value.toString().trimmed();

        p->updateCache();

        if (newName.isEmpty() || newName == p->d.name) {
            p->d.editName.clear();
            TreeItem::setData(column, PrimItem::EditName, QString());
            return;
        }

        p->d.editName = newName;
        TreeItem::setData(column, PrimItem::EditName, newName);
        return;
    }

    TreeItem::setData(column, role, value);
}

int
PrimItem::payloadCheckState(quint64 revision) const
{
    if (revision && p->d.payloadCheckRevision == revision)
        return p->d.payloadCheckState;

    p->updateCache();
    int state = -1;
    if (!(QTreeWidgetItem::flags() & Qt::ItemIsUserCheckable)) {
        // Instance proxies and other non-checkable rows do not contribute.
    }
    else if (p->d.hasPayload) {
        const QVariant value = TreeItem::data(Name, Qt::CheckStateRole);
        if (value.isValid())
            state = value.toInt();
    }
    else {
        for (int i = 0; i < childCount(); ++i) {
            const auto* item = static_cast<const PrimItem*>(child(i));
            const int childState = item->payloadCheckState(revision);
            if (childState < 0)
                continue;
            if (childState == Qt::PartiallyChecked || (state >= 0 && state != childState)) {
                state = Qt::PartiallyChecked;
                break;
            }
            state = childState;
        }
        if (state < 0 && childCount() == 0 && p->d.isGroup)
            state = Qt::Unchecked;
    }

    p->d.payloadCheckState = state;
    p->d.payloadCheckRevision = revision;
    return state;
}

bool
PrimItem::supportsVisibility() const
{
    p->updateCache();
    return p->d.active && !p->d.isRoot && p->d.supportsVisibility;
}

SdfPath
PrimItem::path() const
{
    return p->d.path;
}

void
PrimItem::setPath(const SdfPath& path)
{
    if (p->d.path == path)
        return;

    p->d.path = path;
    invalidate();
}

void
PrimItem::invalidate()
{
    p->d.dirty = true;
    p->d.editName.clear();
    if (auto* tree = dynamic_cast<OutlinerTree*>(treeWidget()))
        tree->invalidatePayloadChecks();
}

void
PrimItem::setOverrideState(bool direct, bool descendant)
{
    if (p->d.hasDirectOverride == direct && p->d.hasDescendantOverride == descendant)
        return;

    p->d.hasDirectOverride = direct;
    p->d.hasDescendantOverride = descendant;
}

TreeItem::ItemStates
PrimItem::itemStates() const
{
    p->updateCache();

    ItemStates states = None;

    if (!p->d.active)
        return states;

    if (p->d.visible)
        states |= Visible;

    if (!p->d.isAuthoredInEditTarget || p->d.isInstanceProxy)
        states |= ReadOnly;

    return states;
}

}  // namespace stageviz
