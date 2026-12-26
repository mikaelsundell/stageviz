// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell
// https://github.com/mikaelsundell/stageviz

#include "propertytree.h"
#include "application.h"
#include "commandproperty.h"
#include "commandselection.h"
#include "commandstack.h"
#include "commandstage.h"
#include "materialutils.h"
#include "messagedialog.h"
#include "notice.h"
#include "os.h"
#include "perfscope.h"
#include "propertyitem.h"
#include "qtutils.h"
#include "selectionlist.h"
#include "settings.h"
#include "signalguard.h"
#include "spinbox.h"
#include "threadutils.h"
#include "tracelocks.h"
#include "ui.h"
#include "usdedit.h"
#include "usdutils.h"
#include "viewcontext.h"
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDir>
#include <QDoubleValidator>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QIcon>
#include <QLineEdit>
#include <QMap>
#include <QMenu>
#include <QPointer>
#include <QScopeGuard>
#include <QScrollBar>
#include <QSet>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTimer>
#include <QTreeWidgetItemIterator>
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <pxr/base/gf/matrix2d.h>
#include <pxr/base/gf/matrix3d.h>
#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/quatd.h>
#include <pxr/base/gf/quatf.h>
#include <pxr/base/gf/vec2d.h>
#include <pxr/base/gf/vec2f.h>
#include <pxr/base/gf/vec2i.h>
#include <pxr/base/gf/vec3d.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/gf/vec3i.h>
#include <pxr/base/gf/vec4d.h>
#include <pxr/base/gf/vec4f.h>
#include <pxr/base/gf/vec4i.h>
#include <pxr/base/tf/token.h>
#include <pxr/base/vt/array.h>
#include <pxr/base/vt/dictionary.h>
#include <pxr/base/vt/value.h>
#include <pxr/usd/ar/resolver.h>
#include <pxr/usd/ar/resolverContextBinder.h>
#include <pxr/usd/sdf/assetPath.h>
#include <pxr/usd/sdf/layerUtils.h>
#include <pxr/usd/sdf/listOp.h>
#include <pxr/usd/sdf/payload.h>
#include <pxr/usd/sdf/primSpec.h>
#include <pxr/usd/sdf/reference.h>
#include <pxr/usd/sdf/schema.h>
#include <pxr/usd/usd/attribute.h>
#include <pxr/usd/usd/modelAPI.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usd/primFlags.h>
#include <pxr/usd/usd/relationship.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usd/variantSets.h>
#include <pxr/usd/usdGeom/gprim.h>
#include <pxr/usd/usdGeom/metrics.h>
#include <pxr/usd/usdGeom/subset.h>
#include <pxr/usd/usdShade/materialBindingAPI.h>
#include <set>
#include <sstream>
#include <thread>
#include <tuple>
#include <type_traits>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE

namespace stageviz {

namespace {

    template<class Arc> QString compositionFilePath(const UsdPrim& prim, const Arc& arc, const TfToken& field)
    {
        if (arc.GetAssetPath().empty())
            return {};
        ArResolverContextBinder binder(prim.GetStage()->GetPathResolverContext());
        for (const SdfPrimSpecHandle& spec : prim.GetPrimStack()) {
            const VtValue value = spec->GetInfo(field);
            if (!value.IsHolding<SdfListOp<Arc>>())
                continue;
            const auto& list = value.UncheckedGet<SdfListOp<Arc>>();
            const auto contains = [&](const auto& entries) {
                return std::find(entries.begin(), entries.end(), arc) != entries.end();
            };
            if (contains(list.GetExplicitItems()) || contains(list.GetPrependedItems())
                || contains(list.GetAppendedItems()) || contains(list.GetAddedItems())) {
                const std::string anchored = SdfComputeAssetPathRelativeToLayer(spec->GetLayer(), arc.GetAssetPath());
                return QString::fromStdString(ArGetResolver().Resolve(anchored).GetPathString());
            }
        }
        // Composed metadata may already contain an anchored asset path.
        if (QFileInfo(QString::fromStdString(arc.GetAssetPath())).isAbsolute())
            return QString::fromStdString(ArGetResolver().Resolve(arc.GetAssetPath()).GetPathString());
        return {};
    }

    enum ComponentRole {
        ComponentKindRole = Qt::UserRole + 200,
        ComponentIndexRole,
        ComponentColumnRole,
        LazyArrayRole,
        GeometrySubsetPathRole
    };

    enum ComponentKind { NoComponent = 0, VectorComponent, ArrayVectorComponent, MatrixComponent };

}  // namespace

class PropertyTreePrivate : public QObject, public SignalGuard {
public:
    ~PropertyTreePrivate() override { cancelComponentPreview(); }
    void cancelComponentPreview();
    void init();
    void close();
    void updateStage(UsdStageRefPtr stage);
    void updatePrims(const NoticeBatch& batch);
    bool refreshAttributeValues(const QSet<SdfPath>& changedPaths);
    void setFilter(const QString& filter);
    void applyFilter();
    SpinBox* focusedNumericEditor() const;
    bool refreshNumericEditor(SpinBox* spin);
    void flushPendingRefresh();
    void updateSelection(const QList<SdfPath>& paths);

    template<typename T> static QString streamText(const T& value);
    static QString valueText(const bool& value);
    static QString valueText(const std::string& value);
    static QString valueText(const TfToken& value);
    static QString valueText(const SdfAssetPath& value);

    template<typename T> static QString valueText(const T& value);
    static QString valueText(const GfQuatf& value);
    static QString valueText(const GfQuatd& value);

    static QString cleanNumericText(QString text);
    static QStringList numericTokens(const QString& text);

    template<typename T> static bool parseIntegral(const QString& text, T& result, QString& error);
    template<typename T> static bool parseFloating(const QString& text, T& result, QString& error);

    static bool parseValue(const QString& text, bool& result, QString& error);
    static bool parseValue(const QString& text, int& result, QString& error);
    static bool parseValue(const QString& text, unsigned int& result, QString& error);
    static bool parseValue(const QString& text, int64_t& result, QString& error);
    static bool parseValue(const QString& text, uint64_t& result, QString& error);
    static bool parseValue(const QString& text, float& result, QString& error);
    static bool parseValue(const QString& text, double& result, QString& error);
    static bool parseValue(const QString& text, std::string& result, QString& error);
    static bool parseValue(const QString& text, TfToken& result, QString& error);
    static bool parseValue(const QString& text, SdfAssetPath& result, QString& error);

    template<typename T, int N> static bool parseVector(const QString& text, T& result, QString& error);
    static bool parseValue(const QString& text, GfVec2i& result, QString& error);
    static bool parseValue(const QString& text, GfVec3i& result, QString& error);
    static bool parseValue(const QString& text, GfVec4i& result, QString& error);
    static bool parseValue(const QString& text, GfVec2f& result, QString& error);
    static bool parseValue(const QString& text, GfVec3f& result, QString& error);
    static bool parseValue(const QString& text, GfVec4f& result, QString& error);
    static bool parseValue(const QString& text, GfVec2d& result, QString& error);
    static bool parseValue(const QString& text, GfVec3d& result, QString& error);
    static bool parseValue(const QString& text, GfVec4d& result, QString& error);
    static bool parseValue(const QString& text, GfQuatf& result, QString& error);
    static bool parseValue(const QString& text, GfQuatd& result, QString& error);

    template<typename T, int N> static bool parseMatrix(const QString& text, T& result, QString& error);
    static bool parseValue(const QString& text, GfMatrix2d& result, QString& error);
    static bool parseValue(const QString& text, GfMatrix3d& result, QString& error);
    static bool parseValue(const QString& text, GfMatrix4d& result, QString& error);

    template<typename T>
    static bool tryScalarParse(const VtValue& current, const QString& text, VtValue& result, QString& error);
    static bool parseScalar(const VtValue& current, const QString& text, VtValue& result, QString& error);

    template<typename T>
    static bool replaceArrayElementTyped(const VtValue& current, int index, const QString& text, VtValue& result,
                                         QString& error);
    static bool replaceArrayElement(const VtValue& current, int index, const QString& text, VtValue& result,
                                    QString& error);

    template<typename T> static bool arrayInfoTyped(const VtValue& value, int& size);
    static bool arrayInfo(const VtValue& value, int& size);

    template<typename T> static bool arrayElementTextTyped(const VtValue& value, int index, QString& text);
    static bool arrayElementText(const VtValue& value, int index, QString& text);
    static QString scalarText(const VtValue& value);
    static bool scalarEditable(const VtValue& value);

    static bool matrixInfo(const VtValue& value, int& size);
    static bool matrixRowText(const VtValue& value, int row, QString& text);
    static bool replaceMatrixRow(const VtValue& current, int row, const QString& text, VtValue& result, QString& error);

    static bool vectorInfo(const VtValue& value, int& size, bool& integral);
    static bool vectorComponentText(const VtValue& value, int component, QString& text);
    static bool replaceVectorComponent(const VtValue& current, int component, const QString& text, VtValue& result,
                                       QString& error);
    static bool arrayElementValue(const VtValue& value, int index, VtValue& result);
    static bool replaceArrayVectorComponent(const VtValue& current, int arrayIndex, int component, const QString& text,
                                            VtValue& result, QString& error);
    static bool matrixComponentText(const VtValue& value, int row, int column, QString& text);
    static bool replaceMatrixComponent(const VtValue& current, int row, int column, const QString& text,
                                       VtValue& result, QString& error);

    void addVectorComponents(PropertyItem* parent, const SdfPath& propertyPath, const VtValue& value,
                             int arrayIndex = -1);
    void addMatrixRows(PropertyItem* parent, const SdfPath& propertyPath, const VtValue& value);
    void installComponentEditor(PropertyItem* item, double value, bool integral);
    bool componentValue(PropertyItem* item, double value, VtValue& result, QString& error) const;
    bool applyComponentPreview(PropertyItem* item, double value, edit::AttributePreview& preview);

    static QString attributeBaseName(const UsdAttribute& attr);
    static QStringList tokenOptions(const UsdAttribute& attr);
    static PropertyItem::Editor editorForValue(const UsdAttribute& attr, const VtValue& value);
    static void configureEditor(PropertyItem* item, const UsdAttribute& attr, const VtValue& value);
    static bool hasUnderlyingPrimOpinion(const UsdPrim& prim, const SdfLayerHandle& rootLayer);
    bool isOverrideItem(const PropertyItem* item) const;
    bool hasClearableValue(const PropertyItem* item) const;
    bool hasClearableDependency(const PropertyItem* item) const;
    bool isMaterialBindingItem(const PropertyItem* item) const;
    SdfPath selectableValuePath(const PropertyItem* item) const;

    struct TreeState {
        QString current;
        int currentColumn = 0;
        int verticalScroll = 0;
        int horizontalScroll = 0;
        QMap<QString, bool> expanded;
    };

    QString itemKey(const PropertyItem* item) const;
    TreeState captureTreeState() const;
    void restoreTreeState(const TreeState& state);
    void restoreExpansionState();

    PropertyItem* addSection(const QString& name, const QString& value = QString());
    PropertyItem* addInfo(PropertyItem* parent, const QString& name, const QString& value,
                          const QString& toolTip = QString());
    PropertyItem* addPathInfo(PropertyItem* parent, const QString& name, const SdfPath& path,
                              const QString& toolTip = QString());
    void setReadOnlyValueStyle(PropertyItem* item, bool readOnly = true);
    void addPrimSection(const UsdPrim& prim);
    void addMultiPrimSection(const QList<UsdPrim>& prims);
    void addCompositionSection(const UsdPrim& prim);
    void addMetadataSection(const UsdPrim& prim);
    void addDictionaryEntries(PropertyItem* parent, const VtDictionary& dictionary);
    void addAttributesSection(const UsdPrim& prim);
    void addGeometrySubsetsSection(const QList<UsdPrim>& prims);
    void populateGeometrySubsetsSection(const QList<UsdPrim>& prims);
    void addMultiAttributesSection(const QList<UsdPrim>& prims);
    void populateMultiAttributesSection(const QList<UsdPrim>& prims);
    void addRelationshipsSection(const UsdPrim& prim);
    void addMultiRelationshipsSection(const QList<UsdPrim>& prims);
    void populateMultiRelationshipsSection(const QList<UsdPrim>& prims);
    QString payloadAncestorPath(const UsdPrim& prim) const;
    QString referenceAncestorPath(const UsdPrim& prim) const;
    static QString metadataText(const VtValue& value);

    void addAttribute(PropertyItem* parent, const UsdAttribute& attr);
    void addArrayElements(PropertyItem* parent, const SdfPath& propertyPath, const VtValue& value, int start,
                          int count);
    void populateArrayAttribute(PropertyItem* item);
    void populateChunk(PropertyItem* item);
    void itemChanged(QTreeWidgetItem* item, int column);
    void browseAsset(PropertyItem* item);
    void itemExpanded(QTreeWidgetItem* item);
    void itemCollapsed(QTreeWidgetItem* item);
    static bool itemValueText(const PropertyItem* item, const QList<VtValue>& values, QString& text, bool& mixed);
    void restoreItemText(PropertyItem* item);
    bool currentAttributeValue(const SdfPath& propertyPath, VtValue& value) const;
    bool currentAttributeValues(const QList<SdfPath>& propertyPaths, QList<VtValue>& values) const;

public:
    class PropertyDelegate : public TreeWidget::ItemDelegate {
    public:
        explicit PropertyDelegate(QObject* parent = nullptr)
            : TreeWidget::ItemDelegate(parent)
        {}
        ~PropertyDelegate() override = default;

        QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& option,
                              const QModelIndex& index) const override
        {
            if (!index.isValid())
                return nullptr;
            if (index.column() == PropertyItem::Name)
                return new QLineEdit(parent);
            if (index.column() != PropertyItem::Value)
                return nullptr;

            const PropertyItem::Editor editorType = PropertyItem::Editor(index.data(PropertyItem::EditorRole).toInt());
            const bool mixed = index.data(PropertyItem::MixedValueRole).toBool();

            if (mixed && (editorType == PropertyItem::IntegerEditor || editorType == PropertyItem::FloatingEditor)) {
                auto* line = new QLineEdit(parent);
                line->setPlaceholderText("<mixed>");
                return line;
            }
            switch (editorType) {
            case PropertyItem::BoolEditor: {
                auto* combo = new QComboBox(parent);
                combo->addItem("false");
                combo->addItem("true");
                combo->setEditable(false);
                return combo;
            }
            case PropertyItem::TokenEditor: {
                const QStringList options = index.data(PropertyItem::EditorOptionsRole).toStringList();
                if (options.isEmpty())
                    break;

                auto* combo = new QComboBox(parent);
                combo->addItems(options);
                combo->setEditable(false);
                return combo;
            }
            case PropertyItem::IntegerEditor: {
                auto* spin = new QSpinBox(parent);
                const double minimum = index.data(PropertyItem::EditorMinimumRole).toDouble();
                const double maximum = index.data(PropertyItem::EditorMaximumRole).toDouble();
                spin->setRange(int(qMax(double(INT_MIN), minimum)), int(qMin(double(INT_MAX), maximum)));
                return spin;
            }
            case PropertyItem::FloatingEditor: {
                auto* spin = new SpinBox(parent);
                spin->setRange(index.data(PropertyItem::EditorMinimumRole).toDouble(),
                               index.data(PropertyItem::EditorMaximumRole).toDouble());
                spin->setDecimals(index.data(PropertyItem::EditorDecimalsRole).toInt());
                spin->setSingleStep(0.1);
                connect(spin, &QDoubleSpinBox::editingFinished, spin,
                        [this, spin]() { Q_EMIT const_cast<PropertyDelegate*>(this)->commitData(spin); });
                connect(spin, &SpinBox::scrubFinished, spin,
                        [this, spin](double) { Q_EMIT const_cast<PropertyDelegate*>(this)->commitData(spin); });
                return spin;
            }
            case PropertyItem::TextEditor: return new QLineEdit(parent);
            case PropertyItem::NoEditor:
            default: break;
            }
            return TreeWidget::ItemDelegate::createEditor(parent, option, index);
        }

        void setEditorData(QWidget* editor, const QModelIndex& index) const override
        {
            const QString text = index.data(Qt::EditRole).toString();
            const bool mixed = index.data(PropertyItem::MixedValueRole).toBool();

            if (auto* combo = qobject_cast<QComboBox*>(editor)) {
                if (mixed) {
                    combo->setCurrentIndex(-1);
                    combo->setPlaceholderText("<mixed>");
                    return;
                }

                int i = combo->findText(text);
                if (i < 0)
                    i = combo->findText(text, Qt::MatchFixedString);
                if (i < 0 && !text.isEmpty()) {
                    combo->addItem(text);
                    i = combo->count() - 1;
                }
                if (i >= 0)
                    combo->setCurrentIndex(i);
                return;
            }

            if (auto* spin = qobject_cast<QSpinBox*>(editor)) {
                bool ok = false;
                const int value = text.toInt(&ok);
                if (ok)
                    spin->setValue(value);
                return;
            }

            if (auto* spin = qobject_cast<QDoubleSpinBox*>(editor)) {
                bool ok = false;
                const double value = text.toDouble(&ok);
                if (ok)
                    spin->setValue(value);
                return;
            }

            if (auto* line = qobject_cast<QLineEdit*>(editor)) {
                if (mixed) {
                    line->clear();
                    line->setPlaceholderText("<mixed>");
                }
                else {
                    line->setText(text);
                    line->selectAll();
                }
                return;
            }

            TreeWidget::ItemDelegate::setEditorData(editor, index);
        }

        void setModelData(QWidget* editor, QAbstractItemModel* model, const QModelIndex& index) const override
        {
            if (auto* combo = qobject_cast<QComboBox*>(editor)) {
                model->setData(index, combo->currentText(), Qt::EditRole);
                return;
            }

            if (auto* spin = qobject_cast<QSpinBox*>(editor)) {
                model->setData(index, QString::number(spin->value()), Qt::EditRole);
                return;
            }

            if (auto* spin = qobject_cast<QDoubleSpinBox*>(editor)) {
                model->setData(index, QString::number(spin->value(), 'g', 12), Qt::EditRole);
                return;
            }

            if (auto* line = qobject_cast<QLineEdit*>(editor)) {
                model->setData(index, line->text(), Qt::EditRole);
                return;
            }

            TreeWidget::ItemDelegate::setModelData(editor, model, index);
        }
    };
    struct Data {
        int chunkSize = 256;
        bool update = false;
        SdfPath path;
        QList<SdfPath> paths;
        QMap<QString, bool> expansionState;
        QString filter;
        UsdStageRefPtr stage;
        QPointer<ViewContext> context;
        QPointer<PropertyTree> tree;
        bool componentScrubbing = false;
        std::function<void()> cancelPreview;
        bool pendingEditorRefresh = false;
        bool pendingMultiAttributes = false;
        bool pendingMultiRelationships = false;
        bool pendingGeometrySubsets = false;
    };
    Data d;
};


template<typename T>
QString
PropertyTreePrivate::streamText(const T& value)
{
    std::ostringstream ss;
    ss << value;
    return QString::fromStdString(ss.str());
}

QString
PropertyTreePrivate::valueText(const bool& value)
{
    return value ? QStringLiteral("true") : QStringLiteral("false");
}

QString
PropertyTreePrivate::valueText(const std::string& value)
{
    return QString::fromStdString(value);
}

QString
PropertyTreePrivate::valueText(const TfToken& value)
{
    return QString::fromStdString(value.GetString());
}

QString
PropertyTreePrivate::valueText(const SdfAssetPath& value)
{
    return QString::fromStdString(value.GetAssetPath());
}

template<typename T>
QString
PropertyTreePrivate::valueText(const T& value)
{
    return streamText(value);
}

QString
PropertyTreePrivate::cleanNumericText(QString text)
{
    text = text.trimmed();
    text.remove('(');
    text.remove(')');
    text.remove('[');
    text.remove(']');
    text.replace(',', ' ');
    text.replace(';', ' ');
    return text.simplified();
}

QStringList
PropertyTreePrivate::numericTokens(const QString& text)
{
    return cleanNumericText(text).split(' ', Qt::SkipEmptyParts);
}

template<typename T>
bool
PropertyTreePrivate::parseIntegral(const QString& text, T& result, QString& error)
{
    bool ok = false;

    if constexpr (std::is_signed_v<T>) {
        const qlonglong value = text.trimmed().toLongLong(&ok);
        if (ok && value >= static_cast<qlonglong>(std::numeric_limits<T>::min())
            && value <= static_cast<qlonglong>(std::numeric_limits<T>::max())) {
            result = static_cast<T>(value);
            return true;
        }
    }
    else {
        const qulonglong value = text.trimmed().toULongLong(&ok);
        if (ok && value <= static_cast<qulonglong>(std::numeric_limits<T>::max())) {
            result = static_cast<T>(value);
            return true;
        }
    }

    error = QStringLiteral("Expected an integer value");
    return false;
}

template<typename T>
bool
PropertyTreePrivate::parseFloating(const QString& text, T& result, QString& error)
{
    bool ok = false;
    const double value = text.trimmed().toDouble(&ok);
    if (!ok) {
        error = QStringLiteral("Expected a numeric value");
        return false;
    }
    result = static_cast<T>(value);
    return true;
}

bool
PropertyTreePrivate::parseValue(const QString& text, bool& result, QString& error)
{
    const QString value = text.trimmed().toLower();
    if (value == "true" || value == "1" || value == "yes" || value == "on") {
        result = true;
        return true;
    }
    if (value == "false" || value == "0" || value == "no" || value == "off") {
        result = false;
        return true;
    }
    error = QStringLiteral("Expected true or false");
    return false;
}

bool
PropertyTreePrivate::parseValue(const QString& text, int& result, QString& error)
{
    return parseIntegral(text, result, error);
}

bool
PropertyTreePrivate::parseValue(const QString& text, unsigned int& result, QString& error)
{
    return parseIntegral(text, result, error);
}

bool
PropertyTreePrivate::parseValue(const QString& text, int64_t& result, QString& error)
{
    return parseIntegral(text, result, error);
}

bool
PropertyTreePrivate::parseValue(const QString& text, uint64_t& result, QString& error)
{
    return parseIntegral(text, result, error);
}

bool
PropertyTreePrivate::parseValue(const QString& text, float& result, QString& error)
{
    return parseFloating(text, result, error);
}

bool
PropertyTreePrivate::parseValue(const QString& text, double& result, QString& error)
{
    return parseFloating(text, result, error);
}

bool
PropertyTreePrivate::parseValue(const QString& text, std::string& result, QString&)
{
    result = text.toStdString();
    return true;
}

bool
PropertyTreePrivate::parseValue(const QString& text, TfToken& result, QString&)
{
    result = TfToken(text.trimmed().toStdString());
    return true;
}

bool
PropertyTreePrivate::parseValue(const QString& text, SdfAssetPath& result, QString&)
{
    result = SdfAssetPath(text.trimmed().toStdString());
    return true;
}

template<typename T, int N>
bool
PropertyTreePrivate::parseVector(const QString& text, T& result, QString& error)
{
    const QStringList parts = numericTokens(text);
    if (parts.size() != N) {
        error = QString("Expected %1 components").arg(N);
        return false;
    }

    using Scalar = typename T::ScalarType;
    for (int i = 0; i < N; ++i) {
        Scalar value {};
        if constexpr (std::is_integral_v<Scalar>) {
            if (!parseIntegral(parts[i], value, error))
                return false;
        }
        else {
            if (!parseFloating(parts[i], value, error))
                return false;
        }
        result[i] = value;
    }
    return true;
}

bool
PropertyTreePrivate::parseValue(const QString& text, GfVec2i& result, QString& error)
{
    return parseVector<GfVec2i, 2>(text, result, error);
}
bool
PropertyTreePrivate::parseValue(const QString& text, GfVec3i& result, QString& error)
{
    return parseVector<GfVec3i, 3>(text, result, error);
}
bool
PropertyTreePrivate::parseValue(const QString& text, GfVec4i& result, QString& error)
{
    return parseVector<GfVec4i, 4>(text, result, error);
}
bool
PropertyTreePrivate::parseValue(const QString& text, GfVec2f& result, QString& error)
{
    return parseVector<GfVec2f, 2>(text, result, error);
}
bool
PropertyTreePrivate::parseValue(const QString& text, GfVec3f& result, QString& error)
{
    return parseVector<GfVec3f, 3>(text, result, error);
}
bool
PropertyTreePrivate::parseValue(const QString& text, GfVec4f& result, QString& error)
{
    return parseVector<GfVec4f, 4>(text, result, error);
}
bool
PropertyTreePrivate::parseValue(const QString& text, GfVec2d& result, QString& error)
{
    return parseVector<GfVec2d, 2>(text, result, error);
}
bool
PropertyTreePrivate::parseValue(const QString& text, GfVec3d& result, QString& error)
{
    return parseVector<GfVec3d, 3>(text, result, error);
}
bool
PropertyTreePrivate::parseValue(const QString& text, GfVec4d& result, QString& error)
{
    return parseVector<GfVec4d, 4>(text, result, error);
}

bool
PropertyTreePrivate::parseValue(const QString& text, GfQuatf& result, QString& error)
{
    GfVec4f values;
    if (!parseVector<GfVec4f, 4>(text, values, error))
        return false;
    result = GfQuatf(values[0], GfVec3f(values[1], values[2], values[3]));
    return true;
}

bool
PropertyTreePrivate::parseValue(const QString& text, GfQuatd& result, QString& error)
{
    GfVec4d values;
    if (!parseVector<GfVec4d, 4>(text, values, error))
        return false;
    result = GfQuatd(values[0], GfVec3d(values[1], values[2], values[3]));
    return true;
}

QString
PropertyTreePrivate::valueText(const GfQuatf& value)
{
    const GfVec3f i = value.GetImaginary();
    return QString("(%1, %2, %3, %4)").arg(value.GetReal()).arg(i[0]).arg(i[1]).arg(i[2]);
}

QString
PropertyTreePrivate::valueText(const GfQuatd& value)
{
    const GfVec3d i = value.GetImaginary();
    return QString("(%1, %2, %3, %4)").arg(value.GetReal()).arg(i[0]).arg(i[1]).arg(i[2]);
}

template<typename T, int N>
bool
PropertyTreePrivate::parseMatrix(const QString& text, T& result, QString& error)
{
    const QStringList parts = numericTokens(text);
    if (parts.size() != N * N) {
        error = QString("Expected %1 matrix values").arg(N * N);
        return false;
    }

    int index = 0;
    for (int r = 0; r < N; ++r) {
        for (int c = 0; c < N; ++c) {
            bool ok = false;
            const double value = parts[index++].toDouble(&ok);
            if (!ok) {
                error = QStringLiteral("Expected numeric matrix values");
                return false;
            }
            result[r][c] = value;
        }
    }
    return true;
}

bool
PropertyTreePrivate::parseValue(const QString& text, GfMatrix2d& result, QString& error)
{
    return parseMatrix<GfMatrix2d, 2>(text, result, error);
}
bool
PropertyTreePrivate::parseValue(const QString& text, GfMatrix3d& result, QString& error)
{
    return parseMatrix<GfMatrix3d, 3>(text, result, error);
}
bool
PropertyTreePrivate::parseValue(const QString& text, GfMatrix4d& result, QString& error)
{
    return parseMatrix<GfMatrix4d, 4>(text, result, error);
}

template<typename T>
bool
PropertyTreePrivate::tryScalarParse(const VtValue& current, const QString& text, VtValue& result, QString& error)
{
    if (!current.IsHolding<T>())
        return false;

    T value {};
    if (!parseValue(text, value, error))
        return true;  // Type matched; result remains empty to report parse failure.

    result = VtValue(value);
    return true;
}

bool
PropertyTreePrivate::parseScalar(const VtValue& current, const QString& text, VtValue& result, QString& error)
{
    if (tryScalarParse<bool>(current, text, result, error))
        return !result.IsEmpty();
    if (tryScalarParse<int>(current, text, result, error))
        return !result.IsEmpty();
    if (tryScalarParse<unsigned int>(current, text, result, error))
        return !result.IsEmpty();
    if (tryScalarParse<int64_t>(current, text, result, error))
        return !result.IsEmpty();
    if (tryScalarParse<uint64_t>(current, text, result, error))
        return !result.IsEmpty();
    if (tryScalarParse<float>(current, text, result, error))
        return !result.IsEmpty();
    if (tryScalarParse<double>(current, text, result, error))
        return !result.IsEmpty();
    if (tryScalarParse<std::string>(current, text, result, error))
        return !result.IsEmpty();
    if (tryScalarParse<TfToken>(current, text, result, error))
        return !result.IsEmpty();
    if (tryScalarParse<SdfAssetPath>(current, text, result, error))
        return !result.IsEmpty();
    if (tryScalarParse<GfVec2i>(current, text, result, error))
        return !result.IsEmpty();
    if (tryScalarParse<GfVec3i>(current, text, result, error))
        return !result.IsEmpty();
    if (tryScalarParse<GfVec4i>(current, text, result, error))
        return !result.IsEmpty();
    if (tryScalarParse<GfVec2f>(current, text, result, error))
        return !result.IsEmpty();
    if (tryScalarParse<GfVec3f>(current, text, result, error))
        return !result.IsEmpty();
    if (tryScalarParse<GfVec4f>(current, text, result, error))
        return !result.IsEmpty();
    if (tryScalarParse<GfVec2d>(current, text, result, error))
        return !result.IsEmpty();
    if (tryScalarParse<GfVec3d>(current, text, result, error))
        return !result.IsEmpty();
    if (tryScalarParse<GfVec4d>(current, text, result, error))
        return !result.IsEmpty();
    if (tryScalarParse<GfQuatf>(current, text, result, error))
        return !result.IsEmpty();
    if (tryScalarParse<GfQuatd>(current, text, result, error))
        return !result.IsEmpty();
    if (tryScalarParse<GfMatrix2d>(current, text, result, error))
        return !result.IsEmpty();
    if (tryScalarParse<GfMatrix3d>(current, text, result, error))
        return !result.IsEmpty();
    if (tryScalarParse<GfMatrix4d>(current, text, result, error))
        return !result.IsEmpty();

    error = QString("Unsupported editable type: %1").arg(QString::fromStdString(current.GetTypeName()));
    return false;
}

template<typename T>
bool
PropertyTreePrivate::replaceArrayElementTyped(const VtValue& current, int index, const QString& text, VtValue& result,
                                              QString& error)
{
    if (!current.IsHolding<VtArray<T>>())
        return false;

    VtArray<T> array = current.UncheckedGet<VtArray<T>>();
    if (index < 0 || index >= static_cast<int>(array.size())) {
        error = QStringLiteral("Array index is out of range");
        return true;
    }

    T value {};
    if (!parseValue(text, value, error))
        return true;  // Array type matched; result remains empty to report parse failure.

    array[index] = value;
    result = VtValue(array);
    return true;
}

bool
PropertyTreePrivate::replaceArrayElement(const VtValue& current, int index, const QString& text, VtValue& result,
                                         QString& error)
{
    if (replaceArrayElementTyped<bool>(current, index, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayElementTyped<int>(current, index, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayElementTyped<unsigned int>(current, index, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayElementTyped<int64_t>(current, index, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayElementTyped<uint64_t>(current, index, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayElementTyped<float>(current, index, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayElementTyped<double>(current, index, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayElementTyped<std::string>(current, index, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayElementTyped<TfToken>(current, index, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayElementTyped<SdfAssetPath>(current, index, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayElementTyped<GfVec2i>(current, index, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayElementTyped<GfVec3i>(current, index, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayElementTyped<GfVec4i>(current, index, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayElementTyped<GfVec2f>(current, index, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayElementTyped<GfVec3f>(current, index, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayElementTyped<GfVec4f>(current, index, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayElementTyped<GfVec2d>(current, index, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayElementTyped<GfVec3d>(current, index, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayElementTyped<GfVec4d>(current, index, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayElementTyped<GfQuatf>(current, index, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayElementTyped<GfQuatd>(current, index, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayElementTyped<GfMatrix2d>(current, index, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayElementTyped<GfMatrix3d>(current, index, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayElementTyped<GfMatrix4d>(current, index, text, result, error))
        return !result.IsEmpty();

    error = QString("Unsupported array type: %1").arg(QString::fromStdString(current.GetTypeName()));
    return false;
}

template<typename T>
bool
PropertyTreePrivate::arrayInfoTyped(const VtValue& value, int& size)
{
    if (!value.IsHolding<VtArray<T>>())
        return false;
    size = static_cast<int>(value.UncheckedGet<VtArray<T>>().size());
    return true;
}

bool
PropertyTreePrivate::arrayInfo(const VtValue& value, int& size)
{
    return arrayInfoTyped<bool>(value, size) || arrayInfoTyped<int>(value, size)
           || arrayInfoTyped<unsigned int>(value, size) || arrayInfoTyped<int64_t>(value, size)
           || arrayInfoTyped<uint64_t>(value, size) || arrayInfoTyped<float>(value, size)
           || arrayInfoTyped<double>(value, size) || arrayInfoTyped<std::string>(value, size)
           || arrayInfoTyped<TfToken>(value, size) || arrayInfoTyped<SdfAssetPath>(value, size)
           || arrayInfoTyped<GfVec2i>(value, size) || arrayInfoTyped<GfVec3i>(value, size)
           || arrayInfoTyped<GfVec4i>(value, size) || arrayInfoTyped<GfVec2f>(value, size)
           || arrayInfoTyped<GfVec3f>(value, size) || arrayInfoTyped<GfVec4f>(value, size)
           || arrayInfoTyped<GfVec2d>(value, size) || arrayInfoTyped<GfVec3d>(value, size)
           || arrayInfoTyped<GfVec4d>(value, size) || arrayInfoTyped<GfQuatf>(value, size)
           || arrayInfoTyped<GfQuatd>(value, size) || arrayInfoTyped<GfMatrix2d>(value, size)
           || arrayInfoTyped<GfMatrix3d>(value, size) || arrayInfoTyped<GfMatrix4d>(value, size);
}

template<typename T>
bool
PropertyTreePrivate::arrayElementTextTyped(const VtValue& value, int index, QString& text)
{
    if (!value.IsHolding<VtArray<T>>())
        return false;

    const VtArray<T>& array = value.UncheckedGet<VtArray<T>>();
    if (index < 0 || index >= static_cast<int>(array.size()))
        return false;

    text = valueText(array[index]);
    return true;
}

bool
PropertyTreePrivate::arrayElementText(const VtValue& value, int index, QString& text)
{
    return arrayElementTextTyped<bool>(value, index, text) || arrayElementTextTyped<int>(value, index, text)
           || arrayElementTextTyped<unsigned int>(value, index, text)
           || arrayElementTextTyped<int64_t>(value, index, text) || arrayElementTextTyped<uint64_t>(value, index, text)
           || arrayElementTextTyped<float>(value, index, text) || arrayElementTextTyped<double>(value, index, text)
           || arrayElementTextTyped<std::string>(value, index, text)
           || arrayElementTextTyped<TfToken>(value, index, text)
           || arrayElementTextTyped<SdfAssetPath>(value, index, text)
           || arrayElementTextTyped<GfVec2i>(value, index, text) || arrayElementTextTyped<GfVec3i>(value, index, text)
           || arrayElementTextTyped<GfVec4i>(value, index, text) || arrayElementTextTyped<GfVec2f>(value, index, text)
           || arrayElementTextTyped<GfVec3f>(value, index, text) || arrayElementTextTyped<GfVec4f>(value, index, text)
           || arrayElementTextTyped<GfVec2d>(value, index, text) || arrayElementTextTyped<GfVec3d>(value, index, text)
           || arrayElementTextTyped<GfVec4d>(value, index, text) || arrayElementTextTyped<GfQuatf>(value, index, text)
           || arrayElementTextTyped<GfQuatd>(value, index, text)
           || arrayElementTextTyped<GfMatrix2d>(value, index, text)
           || arrayElementTextTyped<GfMatrix3d>(value, index, text)
           || arrayElementTextTyped<GfMatrix4d>(value, index, text);
}

QString
PropertyTreePrivate::scalarText(const VtValue& value)
{
    if (value.IsHolding<bool>())
        return valueText(value.UncheckedGet<bool>());
    if (value.IsHolding<int>())
        return valueText(value.UncheckedGet<int>());
    if (value.IsHolding<unsigned int>())
        return valueText(value.UncheckedGet<unsigned int>());
    if (value.IsHolding<int64_t>())
        return valueText(value.UncheckedGet<int64_t>());
    if (value.IsHolding<uint64_t>())
        return valueText(value.UncheckedGet<uint64_t>());
    if (value.IsHolding<float>())
        return valueText(value.UncheckedGet<float>());
    if (value.IsHolding<double>())
        return valueText(value.UncheckedGet<double>());
    if (value.IsHolding<std::string>())
        return valueText(value.UncheckedGet<std::string>());
    if (value.IsHolding<TfToken>())
        return valueText(value.UncheckedGet<TfToken>());
    if (value.IsHolding<SdfAssetPath>())
        return valueText(value.UncheckedGet<SdfAssetPath>());
    if (value.IsHolding<GfVec2i>())
        return valueText(value.UncheckedGet<GfVec2i>());
    if (value.IsHolding<GfVec3i>())
        return valueText(value.UncheckedGet<GfVec3i>());
    if (value.IsHolding<GfVec4i>())
        return valueText(value.UncheckedGet<GfVec4i>());
    if (value.IsHolding<GfVec2f>())
        return valueText(value.UncheckedGet<GfVec2f>());
    if (value.IsHolding<GfVec3f>())
        return valueText(value.UncheckedGet<GfVec3f>());
    if (value.IsHolding<GfVec4f>())
        return valueText(value.UncheckedGet<GfVec4f>());
    if (value.IsHolding<GfVec2d>())
        return valueText(value.UncheckedGet<GfVec2d>());
    if (value.IsHolding<GfVec3d>())
        return valueText(value.UncheckedGet<GfVec3d>());
    if (value.IsHolding<GfVec4d>())
        return valueText(value.UncheckedGet<GfVec4d>());
    if (value.IsHolding<GfQuatf>())
        return valueText(value.UncheckedGet<GfQuatf>());
    if (value.IsHolding<GfQuatd>())
        return valueText(value.UncheckedGet<GfQuatd>());
    if (value.IsHolding<GfMatrix2d>())
        return valueText(value.UncheckedGet<GfMatrix2d>());
    if (value.IsHolding<GfMatrix3d>())
        return valueText(value.UncheckedGet<GfMatrix3d>());
    if (value.IsHolding<GfMatrix4d>())
        return valueText(value.UncheckedGet<GfMatrix4d>());

    return QString::fromStdString(value.GetTypeName());
}

bool
PropertyTreePrivate::scalarEditable(const VtValue& value)
{
    return value.IsHolding<bool>() || value.IsHolding<int>() || value.IsHolding<unsigned int>()
           || value.IsHolding<int64_t>() || value.IsHolding<uint64_t>() || value.IsHolding<float>()
           || value.IsHolding<double>() || value.IsHolding<std::string>() || value.IsHolding<TfToken>()
           || value.IsHolding<SdfAssetPath>() || value.IsHolding<GfVec2i>() || value.IsHolding<GfVec3i>()
           || value.IsHolding<GfVec4i>() || value.IsHolding<GfVec2f>() || value.IsHolding<GfVec3f>()
           || value.IsHolding<GfVec4f>() || value.IsHolding<GfVec2d>() || value.IsHolding<GfVec3d>()
           || value.IsHolding<GfVec4d>() || value.IsHolding<GfQuatf>() || value.IsHolding<GfQuatd>()
           || value.IsHolding<GfMatrix2d>() || value.IsHolding<GfMatrix3d>() || value.IsHolding<GfMatrix4d>();
}


template<typename T, int N>
static bool
vectorInfoTyped(const VtValue& value, int& size, bool& integral)
{
    if (!value.IsHolding<T>())
        return false;

    size = N;
    integral = std::is_integral_v<typename T::ScalarType>;
    return true;
}

bool
PropertyTreePrivate::vectorInfo(const VtValue& value, int& size, bool& integral)
{
    return vectorInfoTyped<GfVec2i, 2>(value, size, integral) || vectorInfoTyped<GfVec3i, 3>(value, size, integral)
           || vectorInfoTyped<GfVec4i, 4>(value, size, integral) || vectorInfoTyped<GfVec2f, 2>(value, size, integral)
           || vectorInfoTyped<GfVec3f, 3>(value, size, integral) || vectorInfoTyped<GfVec4f, 4>(value, size, integral)
           || vectorInfoTyped<GfVec2d, 2>(value, size, integral) || vectorInfoTyped<GfVec3d, 3>(value, size, integral)
           || vectorInfoTyped<GfVec4d, 4>(value, size, integral);
}

template<typename T, int N>
static bool
vectorComponentTextTyped(const VtValue& value, int component, QString& text)
{
    if (!value.IsHolding<T>() || component < 0 || component >= N)
        return false;

    const T& vector = value.UncheckedGet<T>();
    if constexpr (std::is_integral_v<typename T::ScalarType>)
        text = QString::number(vector[component]);
    else
        text = QString::number(vector[component], 'g', 12);
    return true;
}

bool
PropertyTreePrivate::vectorComponentText(const VtValue& value, int component, QString& text)
{
    return vectorComponentTextTyped<GfVec2i, 2>(value, component, text)
           || vectorComponentTextTyped<GfVec3i, 3>(value, component, text)
           || vectorComponentTextTyped<GfVec4i, 4>(value, component, text)
           || vectorComponentTextTyped<GfVec2f, 2>(value, component, text)
           || vectorComponentTextTyped<GfVec3f, 3>(value, component, text)
           || vectorComponentTextTyped<GfVec4f, 4>(value, component, text)
           || vectorComponentTextTyped<GfVec2d, 2>(value, component, text)
           || vectorComponentTextTyped<GfVec3d, 3>(value, component, text)
           || vectorComponentTextTyped<GfVec4d, 4>(value, component, text);
}

template<typename T, int N>
static bool
replaceVectorComponentTyped(const VtValue& current, int component, const QString& text, VtValue& result, QString& error)
{
    if (!current.IsHolding<T>())
        return false;

    if (component < 0 || component >= N) {
        error = QStringLiteral("Vector component is out of range");
        return true;
    }

    using Scalar = typename T::ScalarType;
    Scalar value {};
    if constexpr (std::is_integral_v<Scalar>) {
        if (!PropertyTreePrivate::parseIntegral(text, value, error))
            return true;
    }
    else {
        if (!PropertyTreePrivate::parseFloating(text, value, error))
            return true;
    }

    T vector = current.UncheckedGet<T>();
    vector[component] = value;
    result = VtValue(vector);
    return true;
}

bool
PropertyTreePrivate::replaceVectorComponent(const VtValue& current, int component, const QString& text, VtValue& result,
                                            QString& error)
{
    if (replaceVectorComponentTyped<GfVec2i, 2>(current, component, text, result, error))
        return !result.IsEmpty();
    if (replaceVectorComponentTyped<GfVec3i, 3>(current, component, text, result, error))
        return !result.IsEmpty();
    if (replaceVectorComponentTyped<GfVec4i, 4>(current, component, text, result, error))
        return !result.IsEmpty();
    if (replaceVectorComponentTyped<GfVec2f, 2>(current, component, text, result, error))
        return !result.IsEmpty();
    if (replaceVectorComponentTyped<GfVec3f, 3>(current, component, text, result, error))
        return !result.IsEmpty();
    if (replaceVectorComponentTyped<GfVec4f, 4>(current, component, text, result, error))
        return !result.IsEmpty();
    if (replaceVectorComponentTyped<GfVec2d, 2>(current, component, text, result, error))
        return !result.IsEmpty();
    if (replaceVectorComponentTyped<GfVec3d, 3>(current, component, text, result, error))
        return !result.IsEmpty();
    if (replaceVectorComponentTyped<GfVec4d, 4>(current, component, text, result, error))
        return !result.IsEmpty();

    error = QStringLiteral("Value is not a supported vector type");
    return false;
}

template<typename T>
static bool
arrayElementValueTyped(const VtValue& value, int index, VtValue& result)
{
    if (!value.IsHolding<VtArray<T>>())
        return false;

    const VtArray<T>& array = value.UncheckedGet<VtArray<T>>();
    if (index < 0 || index >= static_cast<int>(array.size()))
        return true;

    result = VtValue(array[index]);
    return true;
}

bool
PropertyTreePrivate::arrayElementValue(const VtValue& value, int index, VtValue& result)
{
    result = VtValue();
    return arrayElementValueTyped<GfVec2i>(value, index, result)
           || arrayElementValueTyped<GfVec3i>(value, index, result)
           || arrayElementValueTyped<GfVec4i>(value, index, result)
           || arrayElementValueTyped<GfVec2f>(value, index, result)
           || arrayElementValueTyped<GfVec3f>(value, index, result)
           || arrayElementValueTyped<GfVec4f>(value, index, result)
           || arrayElementValueTyped<GfVec2d>(value, index, result)
           || arrayElementValueTyped<GfVec3d>(value, index, result)
           || arrayElementValueTyped<GfVec4d>(value, index, result);
}

template<typename T, int N>
static bool
replaceArrayVectorComponentTyped(const VtValue& current, int arrayIndex, int component, const QString& text,
                                 VtValue& result, QString& error)
{
    if (!current.IsHolding<VtArray<T>>())
        return false;

    VtArray<T> array = current.UncheckedGet<VtArray<T>>();
    if (arrayIndex < 0 || arrayIndex >= static_cast<int>(array.size())) {
        error = QStringLiteral("Array index is out of range");
        return true;
    }
    if (component < 0 || component >= N) {
        error = QStringLiteral("Vector component is out of range");
        return true;
    }

    using Scalar = typename T::ScalarType;
    Scalar value {};
    if constexpr (std::is_integral_v<Scalar>) {
        if (!PropertyTreePrivate::parseIntegral(text, value, error))
            return true;
    }
    else {
        if (!PropertyTreePrivate::parseFloating(text, value, error))
            return true;
    }

    array[arrayIndex][component] = value;
    result = VtValue(array);
    return true;
}

bool
PropertyTreePrivate::replaceArrayVectorComponent(const VtValue& current, int arrayIndex, int component,
                                                 const QString& text, VtValue& result, QString& error)
{
    if (replaceArrayVectorComponentTyped<GfVec2i, 2>(current, arrayIndex, component, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayVectorComponentTyped<GfVec3i, 3>(current, arrayIndex, component, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayVectorComponentTyped<GfVec4i, 4>(current, arrayIndex, component, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayVectorComponentTyped<GfVec2f, 2>(current, arrayIndex, component, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayVectorComponentTyped<GfVec3f, 3>(current, arrayIndex, component, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayVectorComponentTyped<GfVec4f, 4>(current, arrayIndex, component, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayVectorComponentTyped<GfVec2d, 2>(current, arrayIndex, component, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayVectorComponentTyped<GfVec3d, 3>(current, arrayIndex, component, text, result, error))
        return !result.IsEmpty();
    if (replaceArrayVectorComponentTyped<GfVec4d, 4>(current, arrayIndex, component, text, result, error))
        return !result.IsEmpty();

    error = QStringLiteral("Array element is not a supported vector type");
    return false;
}

template<typename T, int N>
static bool
matrixComponentTextTyped(const VtValue& value, int row, int column, QString& text)
{
    if (!value.IsHolding<T>() || row < 0 || row >= N || column < 0 || column >= N)
        return false;

    const T& matrix = value.UncheckedGet<T>();
    text = QString::number(matrix[row][column], 'g', 12);
    return true;
}

bool
PropertyTreePrivate::matrixComponentText(const VtValue& value, int row, int column, QString& text)
{
    return matrixComponentTextTyped<GfMatrix2d, 2>(value, row, column, text)
           || matrixComponentTextTyped<GfMatrix3d, 3>(value, row, column, text)
           || matrixComponentTextTyped<GfMatrix4d, 4>(value, row, column, text);
}

template<typename T, int N>
static bool
replaceMatrixComponentTyped(const VtValue& current, int row, int column, const QString& text, VtValue& result,
                            QString& error)
{
    if (!current.IsHolding<T>())
        return false;

    if (row < 0 || row >= N || column < 0 || column >= N) {
        error = QStringLiteral("Matrix component is out of range");
        return true;
    }

    double value = 0.0;
    if (!PropertyTreePrivate::parseFloating(text, value, error))
        return true;

    T matrix = current.UncheckedGet<T>();
    matrix[row][column] = value;
    result = VtValue(matrix);
    return true;
}

bool
PropertyTreePrivate::replaceMatrixComponent(const VtValue& current, int row, int column, const QString& text,
                                            VtValue& result, QString& error)
{
    if (replaceMatrixComponentTyped<GfMatrix2d, 2>(current, row, column, text, result, error))
        return !result.IsEmpty();
    if (replaceMatrixComponentTyped<GfMatrix3d, 3>(current, row, column, text, result, error))
        return !result.IsEmpty();
    if (replaceMatrixComponentTyped<GfMatrix4d, 4>(current, row, column, text, result, error))
        return !result.IsEmpty();

    error = QStringLiteral("Value is not a supported matrix type");
    return false;
}

bool
PropertyTreePrivate::componentValue(PropertyItem* item, double value, VtValue& result, QString& error) const
{
    result = VtValue();

    if (!item || item->propertyPath().IsEmpty()) {
        error = QStringLiteral("Property component is invalid");
        return false;
    }

    const QList<SdfPath> propertyPaths = item->propertyPaths();
    if (propertyPaths.size() != 1) {
        error = QStringLiteral("Interactive component editing requires a single property");
        return false;
    }

    QList<VtValue> currentValues;
    if (!currentAttributeValues(propertyPaths, currentValues) || currentValues.isEmpty()) {
        error = QStringLiteral("Could not read the current property value");
        return false;
    }

    const QString text = QString::number(value, 'g', 17);
    const int componentKind = item->data(PropertyItem::Value, ComponentKindRole).toInt();
    const int component = item->data(PropertyItem::Value, ComponentIndexRole).toInt();
    const int componentColumn = item->data(PropertyItem::Value, ComponentColumnRole).toInt();

    if (componentKind == VectorComponent)
        return replaceVectorComponent(currentValues.first(), component, text, result, error);

    if (componentKind == ArrayVectorComponent)
        return replaceArrayVectorComponent(currentValues.first(), item->arrayIndex(), component, text, result, error);

    if (componentKind == MatrixComponent)
        return replaceMatrixComponent(currentValues.first(), component, componentColumn, text, result, error);

    if (item->kind() == PropertyItem::Attribute)
        return parseScalar(currentValues.first(), text, result, error);

    error = QStringLiteral("Property is not a numeric component");
    return false;
}

bool
PropertyTreePrivate::applyComponentPreview(PropertyItem* item, double value, edit::AttributePreview& preview)
{
    if (!item || !d.stage || d.update)
        return false;

    if (item->propertyPath().GetNameToken() == TfToken("xformOp:translate:pivot")
        || item->propertyPath().GetNameToken() == TfToken("xformOp:transform:pivot"))
        return false;

    VtValue updated;
    QString error;
    if (!componentValue(item, value, updated, error) || updated.IsEmpty())
        return false;

    WRITE_LOCKER(locker, d.context ? d.context->stageLock() : session()->stageLock(), "stageLock");

    return preview.matches(d.stage) && preview.set(updated);
}

void
PropertyTreePrivate::installComponentEditor(PropertyItem* item, double value, bool integral)
{
    if (!item || !d.tree)
        return;

    auto commitItemText = [this, item](const QString& text) {
        if (d.update || !d.tree)
            return;

        {
            const QSignalBlocker blocker(d.tree.data());
            item->setText(PropertyItem::Value, text);
        }

        itemChanged(item, PropertyItem::Value);
    };

    if (integral) {
        auto* spin = new QSpinBox(d.tree.data());
        spin->setRange(
            int(qMax(double(INT_MIN), item->data(PropertyItem::Value, PropertyItem::EditorMinimumRole).toDouble())),
            int(qMin(double(INT_MAX), item->data(PropertyItem::Value, PropertyItem::EditorMaximumRole).toDouble())));
        spin->setValue(static_cast<int>(std::llround(value)));
        spin->setAutoFillBackground(false);
        spin->setAttribute(Qt::WA_TranslucentBackground, true);

        connect(spin, &QSpinBox::editingFinished, d.tree.data(), [this, commitItemText, spin]() {
            if (d.update)
                return;
            commitItemText(QString::number(spin->value()));
        });

        d.tree->setItemWidget(item, PropertyItem::Value, spin);
        spin->show();
        item->setSizeHint(PropertyItem::Value, QSize(0, 30));
        return;
    }

    auto* spin = new SpinBox(d.tree.data());
    spin->setRange(item->data(PropertyItem::Value, PropertyItem::EditorMinimumRole).toDouble(),
                   item->data(PropertyItem::Value, PropertyItem::EditorMaximumRole).toDouble());
    spin->setDecimals(item->data(PropertyItem::Value, PropertyItem::EditorDecimalsRole).toInt());
    spin->setSingleStep(0.1);
    spin->setValue(value);
    spin->setAutoFillBackground(false);
    spin->setAttribute(Qt::WA_TranslucentBackground, true);

    struct ScrubState {
        bool active = false;
        bool live = false;
        bool ignoreNextEditingFinished = false;
        edit::AttributePreview preview;
    };
    const auto scrub = std::make_shared<ScrubState>();
    connect(spin, &QObject::destroyed, this, [this, scrub]() {
        if (scrub->active)
            cancelComponentPreview();
    });
    connect(spin, &SpinBox::scrubStarted, this, [this, item, spin, scrub]() {
        if (d.update || !d.stage || !item)
            return;
        cancelComponentPreview();
        {
            READ_LOCKER(locker, d.context ? d.context->stageLock() : session()->stageLock(), "stageLock");
            if (!scrub->preview.begin(d.stage, item->propertyPath()))
                return;
        }
        scrub->active = true;
        scrub->live = item->propertyPath().GetNameToken() != TfToken("xformOp:translate:pivot")
                      && item->propertyPath().GetNameToken() != TfToken("xformOp:transform:pivot");
        d.componentScrubbing = true;
        d.cancelPreview = [this, scrub, editor = QPointer<SpinBox>(spin)]() {
            WRITE_LOCKER(locker, d.context ? d.context->stageLock() : session()->stageLock(), "stageLock");
            scrub->active = false;
            scrub->ignoreNextEditingFinished = true;
            scrub->preview.restore();
            if (editor)
                QTimer::singleShot(0, editor, [scrub]() { scrub->ignoreNextEditingFinished = false; });
        };
    });
    connect(spin, &SpinBox::scrubbed, this, [this, item, scrub](double next) {
        if (!scrub->active || !scrub->live || d.update)
            return;
        if (!applyComponentPreview(item, next, scrub->preview))
            cancelComponentPreview();
    });
    connect(spin, &SpinBox::scrubFinished, this, [this, item, scrub, commitItemText](double finalValue) {
        if (!scrub->active)
            return;
        VtValue final;
        QString error;
        const bool validValue = !scrub->live || (componentValue(item, finalValue, final, error) && !final.IsEmpty());
        bool sameTarget = false;
        {
            READ_LOCKER(locker, d.context ? d.context->stageLock() : session()->stageLock(), "stageLock");
            sameTarget = scrub->preview.matches(d.stage);
        }
        cancelComponentPreview();
        if (!validValue || !sameTarget) {
            restoreItemText(item);
            return;
        }
        if (!scrub->live)
            commitItemText(QString::number(finalValue, 'g', 12));
        else
            session()->commandStack()->execute(new Command(setAttributeValues(item->propertyPaths(), final)));
    });

    connect(spin, &QDoubleSpinBox::editingFinished, d.tree.data(), [this, commitItemText, spin, scrub]() {
        if (d.update || scrub->active || scrub->ignoreNextEditingFinished)
            return;

        commitItemText(QString::number(spin->value(), 'g', 12));
    });

    d.tree->setItemWidget(item, PropertyItem::Value, spin);
    spin->show();
    item->setSizeHint(PropertyItem::Value, QSize(0, 30));
}

void
PropertyTreePrivate::addVectorComponents(PropertyItem* parent, const SdfPath& propertyPath, const VtValue& value,
                                         int arrayIndex)
{
    if (!parent)
        return;

    int size = 0;
    bool integral = false;
    if (!vectorInfo(value, size, integral))
        return;

    static const char* componentNames[] = { "X", "Y", "Z", "W" };
    static const char* colorNames[] = { "R", "G", "B", "A" };
    const auto attribute = d.stage ? d.stage->GetAttributeAtPath(propertyPath) : UsdAttribute();
    const bool color = attribute && attribute.GetTypeName().GetRole() == SdfValueRoleNames->Color;

    for (int component = 0; component < size; ++component) {
        QString text;
        if (!vectorComponentText(value, component, text))
            continue;

        PropertyItem* child = new PropertyItem(parent);
        child->setKind(arrayIndex >= 0 ? PropertyItem::ArrayElement : PropertyItem::Attribute);
        child->setPropertyPath(propertyPath);
        child->setArrayIndex(arrayIndex);
        child->setText(PropertyItem::Name,
                       QString::fromLatin1(color ? colorNames[component] : componentNames[component]));
        child->setText(PropertyItem::Value, text);
        child->setValueEditable(true);
        child->setEditor(integral ? PropertyItem::IntegerEditor : PropertyItem::FloatingEditor);
        child->setNumericRange(integral ? double(INT_MIN) : -1.0e12, integral ? double(INT_MAX) : 1.0e12);
        if (!integral)
            child->setEditorDecimals(8);
        child->setData(PropertyItem::Value, ComponentKindRole,
                       arrayIndex >= 0 ? ArrayVectorComponent : VectorComponent);
        child->setData(PropertyItem::Value, ComponentIndexRole, component);
        setReadOnlyValueStyle(child, false);

        bool ok = false;
        const double componentValue = text.toDouble(&ok);
        if (ok)
            installComponentEditor(child, componentValue, integral);
    }
}

bool
PropertyTreePrivate::matrixInfo(const VtValue& value, int& size)
{
    if (value.IsHolding<GfMatrix2d>()) {
        size = 2;
        return true;
    }

    if (value.IsHolding<GfMatrix3d>()) {
        size = 3;
        return true;
    }

    if (value.IsHolding<GfMatrix4d>()) {
        size = 4;
        return true;
    }

    size = 0;
    return false;
}

template<typename T, int N>
static bool
matrixRowTextTyped(const VtValue& value, int row, QString& text)
{
    if (!value.IsHolding<T>() || row < 0 || row >= N)
        return false;

    const T& matrix = value.UncheckedGet<T>();
    QStringList values;
    values.reserve(N);

    for (int column = 0; column < N; ++column) {
        // Match the component editors' eight decimal places without padding
        // every summary element. Keep formatting separate from authored data.
        QString component = QString::number(matrix[row][column], 'f', 8);
        while (component.endsWith('0'))
            component.chop(1);
        if (component.endsWith('.'))
            component.chop(1);
        if (component == "-0")
            component = "0";
        values.append(component);
    }

    text = QString("(%1)").arg(values.join(", "));
    return true;
}

bool
PropertyTreePrivate::matrixRowText(const VtValue& value, int row, QString& text)
{
    return matrixRowTextTyped<GfMatrix2d, 2>(value, row, text) || matrixRowTextTyped<GfMatrix3d, 3>(value, row, text)
           || matrixRowTextTyped<GfMatrix4d, 4>(value, row, text);
}

template<typename T, int N>
static bool
replaceMatrixRowTyped(const VtValue& current, int row, const QString& text, VtValue& result, QString& error)
{
    if (!current.IsHolding<T>())
        return false;

    if (row < 0 || row >= N) {
        error = QStringLiteral("Matrix row is out of range");
        return true;
    }

    const QStringList parts = PropertyTreePrivate::numericTokens(text);
    if (parts.size() != N) {
        error = QString("Expected %1 matrix row values").arg(N);
        return true;
    }

    T matrix = current.UncheckedGet<T>();

    for (int column = 0; column < N; ++column) {
        bool ok = false;
        const double value = parts[column].toDouble(&ok);

        if (!ok) {
            error = QStringLiteral("Expected numeric matrix row values");
            return true;
        }

        matrix[row][column] = value;
    }

    result = VtValue(matrix);
    return true;
}

bool
PropertyTreePrivate::replaceMatrixRow(const VtValue& current, int row, const QString& text, VtValue& result,
                                      QString& error)
{
    if (replaceMatrixRowTyped<GfMatrix2d, 2>(current, row, text, result, error))
        return !result.IsEmpty();

    if (replaceMatrixRowTyped<GfMatrix3d, 3>(current, row, text, result, error))
        return !result.IsEmpty();

    if (replaceMatrixRowTyped<GfMatrix4d, 4>(current, row, text, result, error))
        return !result.IsEmpty();

    error = QStringLiteral("Value is not a supported matrix type");
    return false;
}

void
PropertyTreePrivate::addMatrixRows(PropertyItem* parent, const SdfPath& propertyPath, const VtValue& value)
{
    if (!parent)
        return;

    int size = 0;
    if (!matrixInfo(value, size))
        return;

    for (int row = 0; row < size; ++row) {
        QString text;
        if (!matrixRowText(value, row, text))
            continue;

        PropertyItem* child = new PropertyItem(parent);
        child->setKind(PropertyItem::Attribute);
        child->setPropertyPath(propertyPath);
        child->setArrayIndex(row);
        child->setText(PropertyItem::Name, QString("[%1]").arg(row));
        child->setText(PropertyItem::Value, text);
        child->setValueEditable(true);
        child->setEditor(PropertyItem::TextEditor);
        child->setToolTip(PropertyItem::Value, QString("Matrix row %1").arg(row));
        setReadOnlyValueStyle(child, false);

        for (int column = 0; column < size; ++column) {
            QString componentText;
            if (!matrixComponentText(value, row, column, componentText))
                continue;

            PropertyItem* componentItem = new PropertyItem(child);
            componentItem->setKind(PropertyItem::Attribute);
            componentItem->setPropertyPath(propertyPath);
            componentItem->setArrayIndex(row);
            componentItem->setText(PropertyItem::Name, QString("[%1]").arg(column));
            componentItem->setText(PropertyItem::Value, componentText);
            componentItem->setValueEditable(true);
            componentItem->setEditor(PropertyItem::FloatingEditor);
            componentItem->setNumericRange(-1.0e12, 1.0e12);
            componentItem->setEditorDecimals(8);
            componentItem->setData(PropertyItem::Value, ComponentKindRole, MatrixComponent);
            componentItem->setData(PropertyItem::Value, ComponentIndexRole, row);
            componentItem->setData(PropertyItem::Value, ComponentColumnRole, column);
            setReadOnlyValueStyle(componentItem, false);

            bool ok = false;
            const double componentValue = componentText.toDouble(&ok);
            if (ok)
                installComponentEditor(componentItem, componentValue, false);
        }
    }
}

QString
PropertyTreePrivate::itemKey(const PropertyItem* item) const
{
    if (!item)
        return {};

    QString subsetScope;
    for (const QTreeWidgetItem* ancestor = item; ancestor; ancestor = ancestor->parent()) {
        const QString path = ancestor->data(PropertyItem::Name, GeometrySubsetPathRole).toString();
        if (!path.isEmpty()) {
            subsetScope = "subset:" + path + "/";
            break;
        }
    }

    const int componentKind = item->data(PropertyItem::Value, ComponentKindRole).toInt();
    if (componentKind != NoComponent) {
        const int component = item->data(PropertyItem::Value, ComponentIndexRole).toInt();
        const int column = item->data(PropertyItem::Value, ComponentColumnRole).toInt();
        const QString parentKey = item->parent() ? itemKey(dynamic_cast<const PropertyItem*>(item->parent()))
                                                 : QStringLiteral("component");

        if (componentKind == MatrixComponent)
            return subsetScope + QString("%1/matrix:%2:%3").arg(parentKey).arg(component).arg(column);

        return subsetScope + QString("%1/vector:%2").arg(parentKey).arg(component);
    }

    switch (item->kind()) {
    case PropertyItem::Attribute:
        if (item->arrayIndex() >= 0)
            return subsetScope
                   + QString("matrix-row:%1:%2")
                         .arg(item->parent() ? item->parent()->text(PropertyItem::Name)
                                             : item->text(PropertyItem::Name))
                         .arg(item->arrayIndex());
        return subsetScope + QString("attribute:%1").arg(item->text(PropertyItem::Name));

    case PropertyItem::ArrayChunk: {
        const QString parentName = item->parent() ? item->parent()->text(PropertyItem::Name) : QString();
        return subsetScope + QString("chunk:%1:%2").arg(parentName).arg(item->chunkStart());
    }

    case PropertyItem::ArrayElement: {
        QString parentName;
        if (item->parent()) {
            QTreeWidgetItem* parent = item->parent();
            if (auto* parentProperty = dynamic_cast<PropertyItem*>(parent)) {
                if (parentProperty->kind() == PropertyItem::ArrayChunk && parentProperty->parent())
                    parentName = parentProperty->parent()->text(PropertyItem::Name);
                else
                    parentName = parentProperty->text(PropertyItem::Name);
            }
        }
        return subsetScope + QString("element:%1:%2").arg(parentName).arg(item->arrayIndex());
    }

    case PropertyItem::Group:
    default: {
        const QString own = QString("group:%1").arg(item->text(PropertyItem::Name));
        if (auto* parent = dynamic_cast<PropertyItem*>(item->parent()))
            return subsetScope + QString("%1/%2").arg(itemKey(parent), own);
        return subsetScope + QString("root:%1").arg(own);
    }
    }
}

PropertyTreePrivate::TreeState
PropertyTreePrivate::captureTreeState() const
{
    TreeState state;

    if (!d.tree)
        return state;

    state.verticalScroll = d.tree->verticalScrollBar()->value();
    state.horizontalScroll = d.tree->horizontalScrollBar()->value();
    state.currentColumn = d.tree->currentColumn();

    if (auto* current = dynamic_cast<PropertyItem*>(d.tree->currentItem()))
        state.current = itemKey(current);

    // Capture the live expansion state for the current tree. This is used only
    // when rebuilding the same semantic selection after a USD notice, so an
    // attribute edit cannot collapse rows the user currently has open.
    std::function<void(QTreeWidgetItem*)> capture = [&](QTreeWidgetItem* parent) {
        if (!parent)
            return;

        for (int i = 0; i < parent->childCount(); ++i) {
            QTreeWidgetItem* child = parent->child(i);
            auto* item = dynamic_cast<PropertyItem*>(child);

            if (!item) {
                capture(child);
                continue;
            }

            state.expanded.insert(itemKey(item), item->isExpanded());
            capture(item);
        }
    };

    capture(d.tree->invisibleRootItem());

    return state;
}

void
PropertyTreePrivate::restoreTreeState(const TreeState& state)
{
    if (!d.tree)
        return;

    PropertyItem* currentItem = nullptr;

    std::function<void(QTreeWidgetItem*)> restore = [&](QTreeWidgetItem* parent) {
        if (!parent)
            return;

        for (int i = 0; i < parent->childCount(); ++i) {
            QTreeWidgetItem* child = parent->child(i);
            auto* item = dynamic_cast<PropertyItem*>(child);

            if (!item) {
                restore(child);
                continue;
            }

            const QString key = itemKey(item);

            const auto expanded = state.expanded.constFind(key);
            if (expanded != state.expanded.constEnd()) {
                const bool isExpanded = expanded.value();

                // Lazy arrays/chunks need their children reconstructed before
                // descending into them, but only when they were already open.
                if (isExpanded) {
                    populateArrayAttribute(item);
                    populateChunk(item);
                }

                item->setExpanded(isExpanded);
            }

            if (!state.current.isEmpty() && key == state.current)
                currentItem = item;

            restore(item);
        }
    };

    restore(d.tree->invisibleRootItem());

    if (!d.filter.isEmpty())
        applyFilter();
    if (currentItem)
        d.tree->setCurrentItem(currentItem, state.currentColumn);

    d.tree->doItemsLayout();
    d.tree->verticalScrollBar()->setValue(state.verticalScroll);
    d.tree->horizontalScrollBar()->setValue(state.horizontalScroll);
}

void
PropertyTreePrivate::restoreExpansionState()
{
    if (!d.tree)
        return;

    std::function<void(QTreeWidgetItem*)> restore = [&](QTreeWidgetItem* parent) {
        if (!parent)
            return;

        for (int i = 0; i < parent->childCount(); ++i) {
            QTreeWidgetItem* child = parent->child(i);
            auto* item = dynamic_cast<PropertyItem*>(child);

            if (!item) {
                restore(child);
                continue;
            }

            const QString key = itemKey(item);
            const auto found = d.expansionState.constFind(key);

            if (found != d.expansionState.constEnd()) {
                const bool expanded = found.value();

                if (expanded && item->kind() == PropertyItem::Group) {
                    const QString name = item->text(PropertyItem::Name);
                    const bool attributes = !item->parent() && name == QStringLiteral("Attributes")
                                            && d.pendingMultiAttributes;
                    const bool relationships = !item->parent() && name == QStringLiteral("Relationships")
                                               && d.pendingMultiRelationships;
                    const bool subsets = item->parent()
                                         && item->parent()->text(PropertyItem::Name) == QStringLiteral("Attributes")
                                         && name == QStringLiteral("subsets") && d.pendingGeometrySubsets;
                    if (attributes || relationships || subsets) {
                        QList<UsdPrim> prims;
                        prims.reserve(d.paths.size());
                        READ_LOCKER(locker, d.context ? d.context->stageLock() : session()->stageLock(), "stageLock");
                        for (const SdfPath& path : d.paths) {
                            const UsdPrim prim = d.stage->GetPrimAtPath(path.IsPropertyPath() ? path.GetPrimPath()
                                                                                              : path);
                            if (prim && prim.IsValid())
                                prims.append(prim);
                        }
                        const QSignalBlocker blocker(d.tree.data());
                        if (attributes) {
                            d.pendingMultiAttributes = false;
                            populateMultiAttributesSection(prims);
                        }
                        else if (relationships) {
                            d.pendingMultiRelationships = false;
                            populateMultiRelationshipsSection(prims);
                        }
                        else {
                            d.pendingGeometrySubsets = false;
                            populateGeometrySubsetsSection(prims);
                        }
                    }
                }

                if (expanded) {
                    populateArrayAttribute(item);
                    populateChunk(item);
                }

                item->setExpanded(expanded);
            }

            restore(item);
        }
    };

    restore(d.tree->invisibleRootItem());
}


QString
PropertyTreePrivate::metadataText(const VtValue& value)
{
    if (value.IsEmpty())
        return {};

    std::ostringstream stream;
    stream << value;
    return QString::fromStdString(stream.str()).trimmed();
}

void
PropertyTreePrivate::addDictionaryEntries(PropertyItem* parent, const VtDictionary& dictionary)
{
    if (!parent)
        return;

    for (const auto& entry : dictionary) {
        const QString name = StringToQString(entry.first);
        const VtValue& value = entry.second;

        if (value.IsHolding<VtDictionary>()) {
            const VtDictionary& childDictionary = value.UncheckedGet<VtDictionary>();
            PropertyItem* item = addInfo(parent, name, QString("%1 entries").arg(childDictionary.size()));
            addDictionaryEntries(item, childDictionary);
            continue;
        }

        const QString text = scalarEditable(value) ? scalarText(value) : metadataText(value);
        PropertyItem* item = addInfo(parent, name, text, QString::fromStdString(value.GetTypeName()));
        if (item)
            item->setExpanded(false);
    }
}

void
PropertyTreePrivate::addMetadataSection(const UsdPrim& prim)
{
    const VtDictionary customData = prim.GetCustomData();
    if (customData.empty())
        return;

    PropertyItem* section = addSection("Metadata");
    PropertyItem* customDataItem = addInfo(section, "Custom Data", QString("%1 entries").arg(customData.size()));
    addDictionaryEntries(customDataItem, customData);
}

QString
PropertyTreePrivate::attributeBaseName(const UsdAttribute& attr)
{
    QString name = StringToQString(attr.GetName().GetString());
    qsizetype colon = name.lastIndexOf(':');
    if (colon >= 0)
        name = name.mid(colon + 1);
    return name;
}

QStringList
PropertyTreePrivate::tokenOptions(const UsdAttribute& attr)
{
    const QStringList options = MaterialUtils::inputOptions(attr);
    if (!options.isEmpty())
        return options;
    if (attr.GetTypeName() != SdfValueTypeNames->Token)
        return {};
    const QString name = attributeBaseName(attr);

    if (name == "visibility")
        return { "inherited", "invisible" };

    if (name == "orientation")
        return { "rightHanded", "leftHanded" };

    if (name == "purpose")
        return { "default", "render", "proxy", "guide" };

    if (name == "projection")
        return { "perspective", "orthographic" };

    if (name == "subdivisionScheme")
        return { "catmullClark", "loop", "bilinear", "none" };

    if (name == "interpolateBoundary")
        return { "none", "edgeAndCorner", "edgeOnly" };

    if (name == "faceVaryingLinearInterpolation")
        return { "all", "none", "cornersOnly", "cornersPlus1", "cornersPlus2", "boundaries", "edgeAndCorner" };

    if (name == "familyType")
        return { "nonOverlapping", "unrestricted", "partition" };

    if (name == "specifier")
        return { "def", "over", "class" };

    if (name == "kind")
        return { "model", "group", "assembly", "component", "subcomponent" };

    return {};
}

PropertyItem::Editor
PropertyTreePrivate::editorForValue(const UsdAttribute& attr, const VtValue& value)
{
    if (value.IsHolding<bool>())
        return PropertyItem::BoolEditor;

    if (value.IsHolding<TfToken>() || value.IsHolding<std::string>()) {
        if (!tokenOptions(attr).isEmpty())
            return PropertyItem::TokenEditor;
        return PropertyItem::TextEditor;
    }

    if (value.IsHolding<int>() || value.IsHolding<unsigned int>())
        return PropertyItem::IntegerEditor;

    if (value.IsHolding<float>() || value.IsHolding<double>())
        return PropertyItem::FloatingEditor;

    if (value.IsHolding<SdfAssetPath>())
        return PropertyItem::TextEditor;

    if (scalarEditable(value))
        return PropertyItem::TextEditor;

    return PropertyItem::NoEditor;
}

void
PropertyTreePrivate::configureEditor(PropertyItem* item, const UsdAttribute& attr, const VtValue& value)
{
    if (!item)
        return;

    const PropertyItem::Editor editor = editorForValue(attr, value);
    item->setEditor(editor);

    if (value.IsHolding<SdfAssetPath>() && item->valueEditable() && (item->flags() & Qt::ItemIsEditable)) {
        item->setIcon(PropertyItem::Browse, ui()->icon(UI::IconRole::Open, UI::UIScale::Small));
        item->setToolTip(PropertyItem::Browse, QStringLiteral("Choose file"));
    }

    if (editor == PropertyItem::TokenEditor)
        item->setEditorOptions(tokenOptions(attr));

    if (editor == PropertyItem::IntegerEditor)
        item->setNumericRange(double(INT_MIN), double(INT_MAX));

    if (editor == PropertyItem::FloatingEditor) {
        item->setNumericRange(-1.0e12, 1.0e12);
        item->setEditorDecimals(2);

        const QString name = attributeBaseName(attr);
        if (name == "opacity" || name == "metallic" || name == "roughness")
            item->setNumericRange(0.0, 1.0);
    }
}

bool
PropertyTreePrivate::hasUnderlyingPrimOpinion(const UsdPrim& prim, const SdfLayerHandle& rootLayer)
{
    if (!prim || !prim.IsValid() || !rootLayer)
        return false;

    for (const SdfPrimSpecHandle& primSpec : prim.GetPrimStack()) {
        if (!primSpec)
            continue;

        const SdfLayerHandle layer = primSpec->GetLayer();
        if (layer && layer != rootLayer)
            return true;
    }

    return false;
}

bool
PropertyTreePrivate::isOverrideItem(const PropertyItem* item) const
{
    if (!item || !d.stage || item->propertyPaths().isEmpty())
        return false;

    const SdfLayerHandle editLayer = d.stage->GetEditTarget().GetLayer();
    if (!editLayer)
        return false;

    for (const SdfPath& propertyPath : item->propertyPaths()) {
        if (propertyPath.IsEmpty() || !propertyPath.IsPropertyPath())
            continue;

        const UsdPrim prim = d.stage->GetPrimAtPath(propertyPath.GetPrimPath());
        if (editLayer->GetPropertyAtPath(propertyPath) && hasUnderlyingPrimOpinion(prim, editLayer))
            return true;
    }

    return false;
}

bool
PropertyTreePrivate::hasClearableValue(const PropertyItem* item) const
{
    if (!item || item->kind() != PropertyItem::Attribute || !d.stage)
        return false;

    const SdfLayerHandle editLayer = d.stage->GetEditTarget().GetLayer();
    if (!editLayer)
        return false;

    for (const SdfPath& propertyPath : item->propertyPaths()) {
        if (editLayer->HasField(propertyPath, SdfFieldKeys->Default))
            return true;
    }

    return false;
}

bool
PropertyTreePrivate::hasClearableDependency(const PropertyItem* item) const
{
    if (!item || !d.stage || item->propertyPaths().isEmpty())
        return false;

    const SdfLayerHandle editLayer = d.stage->GetEditTarget().GetLayer();
    if (!editLayer)
        return false;

    for (const SdfPath& propertyPath : item->propertyPaths()) {
        if (propertyPath.IsEmpty() || !propertyPath.IsPropertyPath())
            continue;

        if (!editLayer->GetPropertyAtPath(propertyPath))
            continue;

        if (editLayer->HasField(propertyPath, SdfFieldKeys->TargetPaths)
            || editLayer->HasField(propertyPath, SdfFieldKeys->ConnectionPaths)) {
            return true;
        }
    }

    return false;
}

bool
PropertyTreePrivate::isMaterialBindingItem(const PropertyItem* item) const
{
    if (!item)
        return false;

    for (const SdfPath& propertyPath : item->propertyPaths()) {
        if (!propertyPath.IsPropertyPath())
            continue;

        const std::string name = propertyPath.GetName();
        if (name == "material:binding" || name.rfind("material:binding:", 0) == 0)
            return true;
    }

    return false;
}

SdfPath
PropertyTreePrivate::selectableValuePath(const PropertyItem* item) const
{
    if (!item || !d.stage)
        return SdfPath();

    SdfPath path = item->valuePath();
    if (path.IsEmpty())
        return SdfPath();

    if (path.IsPropertyPath())
        path = path.GetPrimPath();

    if (!path.IsAbsolutePath() || !path.IsPrimPath())
        return SdfPath();

    const UsdPrim prim = d.stage->GetPrimAtPath(path);
    return prim && prim.IsValid() ? path : SdfPath();
}

void
PropertyTreePrivate::setReadOnlyValueStyle(PropertyItem* item, bool readOnly)
{
    if (!item)
        return;

    QFont font = item->font(PropertyItem::Value);
    font.setItalic(readOnly);
    item->setFont(PropertyItem::Value, font);
}

PropertyItem*
PropertyTreePrivate::addSection(const QString& name, const QString& value)
{
    PropertyItem* item = new PropertyItem(d.tree.data());
    item->setKind(PropertyItem::Group);
    item->setText(PropertyItem::Name, name);
    item->setText(PropertyItem::Value, value);

    QFont font = item->font(PropertyItem::Name);
    font.setBold(true);
    item->setFont(PropertyItem::Name, font);

    setReadOnlyValueStyle(item);
    item->setExpanded(true);
    return item;
}

PropertyItem*
PropertyTreePrivate::addInfo(PropertyItem* parent, const QString& name, const QString& value, const QString& toolTip)
{
    if (!parent)
        return nullptr;

    PropertyItem* item = new PropertyItem(parent);
    item->setKind(PropertyItem::Group);
    item->setText(PropertyItem::Name, name);
    item->setText(PropertyItem::Value, value);
    setReadOnlyValueStyle(item);
    item->setExpanded(true);

    if (!toolTip.isEmpty()) {
        item->setToolTip(PropertyItem::Name, toolTip);
        item->setToolTip(PropertyItem::Value, toolTip);
    }

    return item;
}

PropertyItem*
PropertyTreePrivate::addPathInfo(PropertyItem* parent, const QString& name, const SdfPath& path, const QString& toolTip)
{
    PropertyItem* item = addInfo(parent, name, qt::SdfPathToQString(path), toolTip);
    if (item)
        item->setValuePath(path);
    return item;
}

QString
PropertyTreePrivate::payloadAncestorPath(const UsdPrim& prim) const
{
    for (UsdPrim ancestor = prim.GetParent(); ancestor && !ancestor.IsPseudoRoot(); ancestor = ancestor.GetParent()) {
        if (ancestor.HasPayload())
            return qt::SdfPathToQString(ancestor.GetPath());
    }

    return {};
}

QString
PropertyTreePrivate::referenceAncestorPath(const UsdPrim& prim) const
{
    for (UsdPrim ancestor = prim.GetParent(); ancestor && !ancestor.IsPseudoRoot(); ancestor = ancestor.GetParent()) {
        if (ancestor.HasAuthoredReferences())
            return qt::SdfPathToQString(ancestor.GetPath());
    }

    return {};
}

void
PropertyTreePrivate::addPrimSection(const UsdPrim& prim)
{
    PropertyItem* section = addSection("Prim");

    const QString name = StringToQString(prim.GetName().GetString());
    const QString type = prim.GetTypeName().IsEmpty() ? QStringLiteral("<untyped>")
                                                      : StringToQString(prim.GetTypeName().GetString());

    addInfo(section, "Name", name);
    addInfo(section, "Type", type);
    addPathInfo(section, "Path", prim.GetPath());
    addInfo(section, "Active", prim.IsActive() ? "true" : "false");
    addInfo(section, "Defined", prim.IsDefined() ? "true" : "false");
    addInfo(section, "Loaded", prim.IsLoaded() ? "true" : "false");
    addInfo(section, "Instanceable", prim.IsInstanceable() ? "true" : "false");
    addInfo(section, "Instance", prim.IsInstance() ? "true" : "false");
    addInfo(section, "Instance proxy", prim.IsInstanceProxy() ? "true" : "false");

    TfToken kind;
    if (UsdModelAPI(prim).GetKind(&kind) && !kind.IsEmpty())
        addInfo(section, "Kind", StringToQString(kind.GetString()));
}


void
PropertyTreePrivate::addMultiPrimSection(const QList<UsdPrim>& prims)
{
    PerfScope perfScope("ui.property_summary");
    if (prims.isEmpty())
        return;

    PropertyItem* section = addSection("Prim", QString("%1 selected").arg(prims.size()));

    auto commonText = [&](const std::function<QString(const UsdPrim&)>& value) {
        const QString first = value(prims.first());
        for (int i = 1; i < prims.size(); ++i) {
            if (value(prims.at(i)) != first)
                return QStringLiteral("<mixed>");
        }
        return first;
    };

    addInfo(section, "Type", commonText([](const UsdPrim& prim) {
                return prim.GetTypeName().IsEmpty() ? QStringLiteral("<untyped>")
                                                    : StringToQString(prim.GetTypeName().GetString());
            }));
    addInfo(section, "Active", commonText([](const UsdPrim& prim) {
                return prim.IsActive() ? QStringLiteral("true") : QStringLiteral("false");
            }));
    addInfo(section, "Defined", commonText([](const UsdPrim& prim) {
                return prim.IsDefined() ? QStringLiteral("true") : QStringLiteral("false");
            }));
    addInfo(section, "Loaded", commonText([](const UsdPrim& prim) {
                return prim.IsLoaded() ? QStringLiteral("true") : QStringLiteral("false");
            }));
    addInfo(section, "Instanceable", commonText([](const UsdPrim& prim) {
                return prim.IsInstanceable() ? QStringLiteral("true") : QStringLiteral("false");
            }));
    addInfo(section, "Instance", commonText([](const UsdPrim& prim) {
                return prim.IsInstance() ? QStringLiteral("true") : QStringLiteral("false");
            }));
}


void
PropertyTreePrivate::addCompositionSection(const UsdPrim& prim)
{
    PropertyItem* section = addSection("Composition");
    bool hasComposition = false;

    const SdfLayerHandle rootLayer = d.stage ? d.stage->GetEditTarget().GetLayer() : SdfLayerHandle();
    const auto rootSpec = rootLayer ? rootLayer->GetPrimAtPath(prim.GetPath()) : SdfPrimSpecHandle();
    const auto primStack = prim.GetPrimStack();
    const SdfLayerHandle strongestLayer = (!primStack.empty() && primStack.front()) ? primStack.front()->GetLayer()
                                                                                    : SdfLayerHandle();

    const QString payloadAncestor = payloadAncestorPath(prim);
    const QString referenceAncestor = referenceAncestorPath(prim);

    QString editSource = QStringLiteral("Composed");
    QString sourceToolTip;

    if (strongestLayer && rootLayer && strongestLayer == rootLayer) {
        editSource = QStringLiteral("Edit layer");
    }
    else if (!payloadAncestor.isEmpty()) {
        editSource = QStringLiteral("Payload");
    }
    else if (!referenceAncestor.isEmpty() || prim.HasAuthoredReferences()) {
        editSource = QStringLiteral("Reference");
    }

    if (strongestLayer) {
        const QString realPath = qt::StringToQString(strongestLayer->GetRealPath());
        const QString identifier = qt::StringToQString(strongestLayer->GetIdentifier());
        sourceToolTip = !realPath.isEmpty() ? realPath : identifier;

        const QString display = !realPath.isEmpty() ? QFileInfo(realPath).fileName() : identifier;
        auto* source = addInfo(section, "Strongest Layer", display.isEmpty() ? QStringLiteral("<anonymous>") : display,
                               sourceToolTip);
        source->setData(PropertyItem::Value, PropertyItem::FilePathRole,
                        QString::fromStdString(strongestLayer->GetRealPath()));
    }

    addInfo(section, "Edit Source", editSource, sourceToolTip);

    const bool composedOutsideRoot = strongestLayer && rootLayer && strongestLayer != rootLayer;
    addInfo(section, "Overrides", composedOutsideRoot ? QStringLiteral("Root layer") : QStringLiteral("Direct"),
            composedOutsideRoot ? QStringLiteral(
                "Property, visibility, and transform edits are authored as stronger opinions in the opened root layer.")
                                : QStringLiteral("Edits are authored directly in the opened root layer."));

    if (rootSpec && composedOutsideRoot) {
        addInfo(section, "Root Override", "Yes",
                QStringLiteral("This prim already has an authored spec in the opened root layer."));
    }

    if (prim.HasPayload()) {
        struct PayloadEntry {
            QString operation;
            SdfPayload payload;
        };

        QList<PayloadEntry> payloadEntries;
        SdfPayloadListOp payloadList;

        if (prim.GetMetadata(SdfFieldKeys->Payload, &payloadList)) {
            auto appendPayloads = [&](const QString& operation, const SdfPayloadVector& payloads) {
                for (const SdfPayload& value : payloads)
                    payloadEntries.append({ operation, value });
            };

            appendPayloads(QStringLiteral("Explicit"), payloadList.GetExplicitItems());
            appendPayloads(QStringLiteral("Prepend"), payloadList.GetPrependedItems());
            appendPayloads(QStringLiteral("Append"), payloadList.GetAppendedItems());
        }

        PropertyItem* payload = addInfo(section, "Payload",
                                        payloadEntries.size() > 1 ? QString("%1 arcs").arg(payloadEntries.size())
                                                                  : QStringLiteral("Yes"));
        hasComposition = true;

        auto addPayloadEntry = [&](PropertyItem* parent, const PayloadEntry& entry) {
            const QString assetPath = qt::StringToQString(entry.payload.GetAssetPath());
            const SdfPath primPath = entry.payload.GetPrimPath();

            auto* asset = addInfo(parent, "Asset", assetPath.isEmpty() ? QStringLiteral("<current layer>") : assetPath,
                                  assetPath);
            asset->setData(PropertyItem::Value, PropertyItem::FilePathRole,
                           compositionFilePath(prim, entry.payload, SdfFieldKeys->Payload));

            if (primPath.IsEmpty()) {
                addInfo(parent, "Prim Path", "<defaultPrim>", QStringLiteral("Uses the payload layer's defaultPrim."));
            }
            else {
                addInfo(parent, "Prim Path", qt::SdfPathToQString(primPath));
            }

            addInfo(parent, "List Operation", entry.operation);
        };

        if (payloadEntries.size() == 1) {
            addPayloadEntry(payload, payloadEntries.first());
        }
        else {
            for (int index = 0; index < payloadEntries.size(); ++index) {
                PropertyItem* entry = addInfo(payload, QString("[%1]").arg(index), payloadEntries[index].operation);
                addPayloadEntry(entry, payloadEntries[index]);
            }
        }
    }

    if (!payloadAncestor.isEmpty()) {
        addPathInfo(section, "Composed via Payload", SdfPath(qt::QStringToString(payloadAncestor)));
        hasComposition = true;
    }

    if (prim.HasAuthoredReferences()) {
        struct ReferenceEntry {
            QString operation;
            SdfReference reference;
        };

        QList<ReferenceEntry> referenceEntries;
        SdfReferenceListOp referenceList;

        if (prim.GetMetadata(SdfFieldKeys->References, &referenceList)) {
            auto appendReferences = [&](const QString& operation, const SdfReferenceVector& references) {
                for (const SdfReference& value : references)
                    referenceEntries.append({ operation, value });
            };

            appendReferences(QStringLiteral("Explicit"), referenceList.GetExplicitItems());
            appendReferences(QStringLiteral("Prepend"), referenceList.GetPrependedItems());
            appendReferences(QStringLiteral("Append"), referenceList.GetAppendedItems());
        }

        PropertyItem* references = addInfo(section, "References",
                                           referenceEntries.size() > 1 ? QString("%1 arcs").arg(referenceEntries.size())
                                                                       : QStringLiteral("Yes"));
        references->setExpanded(true);
        hasComposition = true;

        auto addReferenceEntry = [&](PropertyItem* parent, const ReferenceEntry& entry) {
            const QString assetPath = qt::StringToQString(entry.reference.GetAssetPath());
            const SdfPath primPath = entry.reference.GetPrimPath();

            auto* asset = addInfo(parent, "Asset", assetPath.isEmpty() ? QStringLiteral("<current layer>") : assetPath,
                                  assetPath);
            asset->setData(PropertyItem::Value, PropertyItem::FilePathRole,
                           compositionFilePath(prim, entry.reference, SdfFieldKeys->References));

            if (primPath.IsEmpty()) {
                addInfo(parent, "Prim Path", "<defaultPrim>",
                        QStringLiteral("Uses the referenced layer's defaultPrim."));
            }
            else {
                addInfo(parent, "Prim Path", qt::SdfPathToQString(primPath));
            }

            addInfo(parent, "List Operation", entry.operation);
        };

        if (referenceEntries.size() == 1) {
            addReferenceEntry(references, referenceEntries.first());
        }
        else {
            for (int index = 0; index < referenceEntries.size(); ++index) {
                PropertyItem* entry = addInfo(references, QString("[%1]").arg(index),
                                              referenceEntries[index].operation);
                addReferenceEntry(entry, referenceEntries[index]);
            }
        }
    }

    if (!referenceAncestor.isEmpty()) {
        addPathInfo(section, "Composed via Reference", SdfPath(qt::QStringToString(referenceAncestor)));
        hasComposition = true;
    }

    UsdVariantSets variantSets = prim.GetVariantSets();
    const std::vector<std::string> names = variantSets.GetNames();
    if (!names.empty()) {
        PropertyItem* variants = addInfo(section, "Variant Sets", QString::number(names.size()));
        variants->setExpanded(true);

        for (const std::string& name : names) {
            UsdVariantSet variantSet = prim.GetVariantSet(name);
            const QString selection = StringToQString(variantSet.GetVariantSelection());
            const std::vector<std::string> values = variantSet.GetVariantNames();

            PropertyItem* variant = addInfo(variants, StringToQString(name),
                                            selection.isEmpty() ? QStringLiteral("<none>") : selection);
            variant->setExpanded(true);

            for (const std::string& value : values) {
                const QString valueName = StringToQString(value);
                const bool selected = !selection.isEmpty() && valueName == selection;
                PropertyItem* valueItem = addInfo(variant, valueName,
                                                  selected ? QStringLiteral("Selected") : QString());

                if (selected && valueItem) {
                    QFont font = valueItem->font(PropertyItem::Name);
                    font.setBold(true);
                    valueItem->setFont(PropertyItem::Name, font);
                    valueItem->setToolTip(PropertyItem::Name, QStringLiteral("Current variant selection"));
                    valueItem->setToolTip(PropertyItem::Value, QStringLiteral("Current variant selection"));
                }
            }
        }

        hasComposition = true;
    }

    if (!hasComposition && !composedOutsideRoot)
        addInfo(section, "Status", "No payloads, references, or variants");
}

void
PropertyTreePrivate::addAttributesSection(const UsdPrim& prim)
{
    const std::vector<UsdAttribute> attributes = prim.GetAttributes();
    PropertyItem* section = addSection("Attributes", QString::number(attributes.size()));

    for (const UsdAttribute& attr : attributes)
        addAttribute(section, attr);
}


void
PropertyTreePrivate::populateMultiAttributesSection(const QList<UsdPrim>& prims)
{
    if (prims.isEmpty())
        return;

    struct SharedAttribute {
        UsdAttribute reference;
        QList<SdfPath> paths;
        QList<VtValue> values;
        bool anyOverride = false;
    };

    QMap<QString, SharedAttribute> shared;

    for (const UsdAttribute& attr : prims.first().GetAttributes()) {
        VtValue value;
        int arraySize = 0;

        if (!attr.Get(&value) || arrayInfo(value, arraySize) || !scalarEditable(value))
            continue;

        SharedAttribute entry;
        entry.reference = attr;
        entry.paths.append(attr.GetPath());
        entry.values.append(value);
        shared.insert(StringToQString(attr.GetName().GetString()), entry);
    }

    for (int primIndex = 1; primIndex < prims.size() && !shared.isEmpty(); ++primIndex) {
        const UsdPrim& prim = prims.at(primIndex);

        for (auto it = shared.begin(); it != shared.end();) {
            const TfToken name(qt::QStringToString(it.key()));
            const UsdAttribute attr = prim.GetAttribute(name);
            const bool compatible = attr && attr.GetTypeName() == it->reference.GetTypeName();
            VtValue value;
            int arraySize = 0;
            const bool valid = compatible && attr.Get(&value) && !arrayInfo(value, arraySize) && scalarEditable(value);
            if (!valid) {
                it = shared.erase(it);
                continue;
            }

            it->paths.append(attr.GetPath());
            it->values.append(value);
            ++it;
        }
    }

    PropertyItem* section = nullptr;
    for (int i = 0; i < d.tree->topLevelItemCount(); ++i) {
        auto* candidate = dynamic_cast<PropertyItem*>(d.tree->topLevelItem(i));
        if (candidate && candidate->text(PropertyItem::Name) == QStringLiteral("Attributes")) {
            section = candidate;
            break;
        }
    }
    PropertyItem* subsets = nullptr;
    if (section) {
        for (int i = 0; i < section->childCount(); ++i) {
            auto* child = dynamic_cast<PropertyItem*>(section->child(i));
            if (child && child->text(PropertyItem::Name) == QStringLiteral("subsets")) {
                subsets = dynamic_cast<PropertyItem*>(section->takeChild(i));
                break;
            }
        }
        qDeleteAll(section->takeChildren());
        section->setText(PropertyItem::Value, QString::number(shared.size()));
    }
    else
        section = addSection("Attributes", QString::number(shared.size()));
    const SdfLayerHandle editLayer = d.stage ? d.stage->GetEditTarget().GetLayer() : SdfLayerHandle();

    for (auto it = shared.cbegin(); it != shared.cend(); ++it) {
        const SharedAttribute& entry = it.value();
        if (entry.paths.size() != prims.size() || entry.values.isEmpty())
            continue;

        PropertyItem* item = new PropertyItem(section);
        item->setKind(PropertyItem::Attribute);
        item->setPropertyPaths(entry.paths);
        item->setText(PropertyItem::Name, it.key());
        item->setFlags(item->flags() | Qt::ItemIsEditable);

        bool mixed = false;
        const VtValue& firstValue = entry.values.first();
        for (int i = 1; i < entry.values.size(); ++i) {
            if (entry.values.at(i) != firstValue) {
                mixed = true;
                break;
            }
        }

        item->setMixedValue(mixed);
        item->setText(PropertyItem::Value, mixed ? QStringLiteral("<mixed>") : scalarText(firstValue));
        item->setValueEditable(true);
        configureEditor(item, entry.reference, firstValue);
        setReadOnlyValueStyle(item, false);

        QStringList toolTips;
        toolTips.append(
            QString("Type: %1").arg(QString::fromStdString(entry.reference.GetTypeName().GetAsToken().GetString())));
        toolTips.append(QString("%1 selected prims").arg(prims.size()));

        bool anyOverride = false;
        if (editLayer) {
            for (const SdfPath& propertyPath : entry.paths) {
                const UsdPrim prim = d.stage->GetPrimAtPath(propertyPath.GetPrimPath());
                if (editLayer->GetPropertyAtPath(propertyPath) && hasUnderlyingPrimOpinion(prim, editLayer)) {
                    anyOverride = true;
                    break;
                }
            }
        }

        if (anyOverride) {
            toolTips.append(QStringLiteral("One or more edit-layer overrides"));
            item->setIcon(PropertyItem::Name, QIcon(ui()->icon(UI::Override, UI::UIScale::Small)));
            QFont nameFont = item->font(PropertyItem::Name);
            nameFont.setBold(true);
            item->setFont(PropertyItem::Name, nameFont);
        }

        item->setToolTip(PropertyItem::Name, toolTips.join('\n'));
        item->setToolTip(PropertyItem::Value, mixed ? QStringLiteral("Selected prims have different composed values")
                                                    : QString::fromStdString(firstValue.GetTypeName()));
    }
    if (subsets)
        section->addChild(subsets);
}


void
PropertyTreePrivate::addMultiAttributesSection(const QList<UsdPrim>& prims)
{
    PerfScope perfScope("ui.property_attribute_discovery");
    if (prims.isEmpty())
        return;

    // Capture the candidate schema on the UI thread. Workers only read USD
    // prims and their own independent result arrays; they never access Qt UI.
    std::vector<std::pair<TfToken, SdfValueTypeName>> candidates;
    for (const UsdAttribute& attr : prims.first().GetAttributes())
        candidates.emplace_back(attr.GetName(), attr.GetTypeName());

    struct Result {
        std::vector<unsigned char> present;
    };

    // Discovery runs synchronously under updateSelection()'s stage read lock.
    // Each worker owns its result mask; Qt widgets are only touched after joining.
    const std::size_t remaining = static_cast<std::size_t>(prims.size() - 1);
    const unsigned workers = threadutils::workerCount(remaining, 256);
    std::vector<Result> results(workers);
    threadutils::parallelForRanges(remaining, workers, [&](unsigned worker, std::size_t begin, std::size_t end) {
        Result& result = results[worker];
        result.present.assign(candidates.size(), 1);
        for (std::size_t index = begin; index < end; ++index) {
            const UsdPrim& prim = prims.at(static_cast<qsizetype>(index + 1));
            for (std::size_t j = 0; j < candidates.size(); ++j) {
                if (!result.present[j])
                    continue;
                const UsdAttribute attr = prim.GetAttribute(candidates[j].first);
                if (!attr || attr.GetTypeName() != candidates[j].second)
                    result.present[j] = 0;
            }
        }
    });
    std::vector<unsigned char> selected(candidates.size(), 1);
    for (const Result& result : results) {
        for (std::size_t j = 0; j < selected.size(); ++j)
            selected[j] = static_cast<unsigned char>(selected[j] && result.present[j]);
    }

    const int commonCount = static_cast<int>(
        std::count(selected.begin(), selected.end(), static_cast<unsigned char>(1)));
    PropertyItem* section = addSection("Attributes", QString::number(commonCount));
    addInfo(section, "Expand to inspect", "Values and mixed state resolved on demand");
    d.pendingMultiAttributes = true;
    section->setExpanded(d.expansionState.value(itemKey(section), false));
}

void
PropertyTreePrivate::addGeometrySubsetsSection(const QList<UsdPrim>& prims)
{
    if (prims.size() == 1) {
        populateGeometrySubsetsSection(prims);
        return;
    }
    PropertyItem* attributes = nullptr;
    for (int i = 0; i < d.tree->topLevelItemCount(); ++i) {
        auto* candidate = dynamic_cast<PropertyItem*>(d.tree->topLevelItem(i));
        if (candidate && candidate->text(PropertyItem::Name) == QStringLiteral("Attributes")) {
            attributes = candidate;
            break;
        }
    }
    if (!attributes)
        return;
    PropertyItem* section = addInfo(attributes, "subsets", "Expand to inspect");
    addInfo(section, "Expand to inspect", "Subset indices and material bindings");
    d.pendingGeometrySubsets = true;
    section->setExpanded(d.expansionState.value(itemKey(section), false));
}

void
PropertyTreePrivate::populateGeometrySubsetsSection(const QList<UsdPrim>& prims)
{
    PropertyItem* attributes = nullptr;
    for (int i = 0; i < d.tree->topLevelItemCount(); ++i) {
        auto* candidate = dynamic_cast<PropertyItem*>(d.tree->topLevelItem(i));
        if (candidate && candidate->text(PropertyItem::Name) == QStringLiteral("Attributes")) {
            attributes = candidate;
            break;
        }
    }
    PropertyItem* section = nullptr;
    if (attributes) {
        for (int i = 0; i < attributes->childCount(); ++i) {
            auto* candidate = dynamic_cast<PropertyItem*>(attributes->child(i));
            if (candidate && candidate->text(PropertyItem::Name) == QStringLiteral("subsets")) {
                section = candidate;
                qDeleteAll(section->takeChildren());
                break;
            }
        }
    }
    size_t total = 0;
    for (const UsdPrim& prim : prims) {
        QList<UsdGeomSubset> subsets;
        for (const UsdPrim& child : prim.GetFilteredChildren(UsdTraverseInstanceProxies(UsdPrimAllPrimsPredicate))) {
            const UsdGeomSubset subset(child);
            if (subset)
                subsets.append(subset);
        }
        if (subsets.isEmpty())
            continue;
        if (!section) {
            if (!attributes)
                continue;
            section = addInfo(attributes, "subsets", QString());
        }
        total += subsets.size();
        PropertyItem* parent = section;
        if (prims.size() > 1)
            parent = addInfo(section, qt::SdfPathToQString(prim.GetPath()), QString::number(subsets.size()));
        for (const UsdGeomSubset& subset : subsets) {
            const UsdPrim subsetPrim = subset.GetPrim();
            PropertyItem* group = addInfo(parent, qt::StringToQString(subsetPrim.GetName().GetString()), QString(),
                                          qt::SdfPathToQString(subset.GetPath()));
            group->setData(PropertyItem::Name, GeometrySubsetPathRole, qt::SdfPathToQString(subset.GetPath()));
            group->setValuePath(subset.GetPath());
            addAttribute(group, subset.GetElementTypeAttr());
            addAttribute(group, subset.GetFamilyNameAttr());
            addAttribute(group, subset.GetIndicesAttr());

            UsdRelationship binding;
            const UsdShadeMaterial material
                = UsdShadeMaterialBindingAPI(subsetPrim).ComputeBoundMaterial(UsdShadeTokens->allPurpose, &binding);
            group->setText(PropertyItem::Value,
                           material ? qt::SdfPathToQString(material.GetPath()) : QStringLiteral("<unbound>"));
            PropertyItem* materialItem = material ? addPathInfo(group, "material:binding", material.GetPath())
                                                  : addInfo(group, "material:binding", "<unbound>");
            if (binding) {
                materialItem->setToolTip(PropertyItem::Value, qt::SdfPathToQString(binding.GetPath()));
                // Only a local subset binding belongs to this property group.
                // Inherited bindings are displayed without a reset action here.
                if (binding.GetPrim() == subsetPrim)
                    materialItem->setPropertyPath(binding.GetPath());
            }
        }
    }
    if (section) {
        section->setText(PropertyItem::Value, QStringLiteral("%1 values").arg(static_cast<qulonglong>(total)));
        section->setExpanded(d.expansionState.value(itemKey(section), false));
    }
}

void
PropertyTreePrivate::addRelationshipsSection(const UsdPrim& prim)
{
    const std::vector<UsdRelationship> relationships = prim.GetRelationships();
    PropertyItem* section = addSection("Relationships", QString::number(relationships.size()));
    const SdfLayerHandle editLayer = d.stage ? d.stage->GetEditTarget().GetLayer() : SdfLayerHandle();

    for (const UsdRelationship& relationship : relationships) {
        SdfPathVector targets;
        relationship.GetTargets(&targets);

        PropertyItem* item = nullptr;

        if (targets.size() == 1) {
            item = addPathInfo(section, StringToQString(relationship.GetName().GetString()), targets.front());
        }
        else {
            item = addInfo(section, StringToQString(relationship.GetName().GetString()),
                           targets.empty() ? QStringLiteral("<no targets>")
                                           : QString("%1 targets").arg(targets.size()));
        }

        if (!item)
            continue;

        // Relationships are Sdf properties just like attributes. Keep the
        // property path on the row so edit-layer override detection and Clear >
        // Override work for material:binding and any other relationship.
        item->setPropertyPath(relationship.GetPath());

        QStringList toolTips;
        toolTips.append(QStringLiteral("Type: Relationship"));

        const auto propertyStack = relationship.GetPropertyStack();
        if (!propertyStack.empty() && propertyStack.front() && propertyStack.front()->GetLayer()) {
            const SdfLayerHandle layer = propertyStack.front()->GetLayer();
            const QString realPath = qt::StringToQString(layer->GetRealPath());
            const QString identifier = qt::StringToQString(layer->GetIdentifier());
            toolTips.append(QString("Strongest opinion: %1").arg(!realPath.isEmpty() ? realPath : identifier));
        }

        const bool editLayerOverride = editLayer && bool(editLayer->GetPropertyAtPath(relationship.GetPath()))
                                       && hasUnderlyingPrimOpinion(prim, editLayer);

        if (editLayerOverride) {
            toolTips.append(QStringLiteral("Edit-layer override"));
            item->setIcon(PropertyItem::Name, QIcon(ui()->icon(UI::Override, UI::UIScale::Small)));

            QFont nameFont = item->font(PropertyItem::Name);
            nameFont.setBold(true);
            item->setFont(PropertyItem::Name, nameFont);
        }

        item->setToolTip(PropertyItem::Name, toolTips.join('\n'));

        QString valueToolTip;
        if (targets.empty())
            valueToolTip = QStringLiteral("No relationship targets");
        else if (targets.size() == 1)
            valueToolTip = qt::SdfPathToQString(targets.front());
        else
            valueToolTip = QString("%1 relationship targets").arg(targets.size());

        if (editLayerOverride)
            valueToolTip += QStringLiteral("\nEdit-layer override");

        item->setToolTip(PropertyItem::Value, valueToolTip);

        if (targets.size() > 1) {
            for (size_t index = 0; index < targets.size(); ++index)
                addPathInfo(item, QString("[%1]").arg(index), targets[index]);
        }
    }
}


void
PropertyTreePrivate::populateMultiRelationshipsSection(const QList<UsdPrim>& prims)
{
    if (prims.isEmpty())
        return;

    struct SharedRelationship {
        TfToken name;
        QList<SdfPath> propertyPaths;
        QList<SdfPathVector> targets;
    };

    QMap<QString, SharedRelationship> shared;

    // Seed from the first prim.
    for (const UsdRelationship& relationship : prims.first().GetRelationships()) {
        SharedRelationship entry;
        entry.name = relationship.GetName();
        entry.propertyPaths.append(relationship.GetPath());

        SdfPathVector targets;
        relationship.GetTargets(&targets);
        entry.targets.append(targets);

        shared.insert(StringToQString(entry.name.GetString()), entry);
    }

    // Keep only relationships present on every selected prim.
    for (int primIndex = 1; primIndex < prims.size() && !shared.isEmpty(); ++primIndex) {
        const UsdPrim& prim = prims.at(primIndex);

        for (auto it = shared.begin(); it != shared.end();) {
            const UsdRelationship relationship = prim.GetRelationship(it->name);
            if (!relationship) {
                it = shared.erase(it);
                continue;
            }

            SdfPathVector targets;
            relationship.GetTargets(&targets);
            it->propertyPaths.append(relationship.GetPath());
            it->targets.append(targets);
            ++it;
        }
    }

    PropertyItem* section = nullptr;
    for (int i = 0; i < d.tree->topLevelItemCount(); ++i) {
        auto* candidate = dynamic_cast<PropertyItem*>(d.tree->topLevelItem(i));
        if (candidate && candidate->text(PropertyItem::Name) == QStringLiteral("Relationships")) {
            section = candidate;
            break;
        }
    }
    if (section) {
        qDeleteAll(section->takeChildren());
        section->setText(PropertyItem::Value, QString::number(shared.size()));
    }
    else
        section = addSection("Relationships", QString::number(shared.size()));
    const SdfLayerHandle editLayer = d.stage ? d.stage->GetEditTarget().GetLayer() : SdfLayerHandle();

    for (auto it = shared.cbegin(); it != shared.cend(); ++it) {
        const SharedRelationship& entry = it.value();
        if (entry.propertyPaths.size() != prims.size() || entry.targets.size() != prims.size())
            continue;

        const SdfPathVector& firstTargets = entry.targets.first();

        bool mixed = false;
        for (int i = 1; i < entry.targets.size(); ++i) {
            if (entry.targets.at(i) != firstTargets) {
                mixed = true;
                break;
            }
        }

        QString value;
        if (mixed) {
            value = QStringLiteral("<mixed>");
        }
        else if (firstTargets.empty()) {
            value = QStringLiteral("<no targets>");
        }
        else if (firstTargets.size() == 1) {
            value = qt::SdfPathToQString(firstTargets.front());
        }
        else {
            value = QString("%1 targets").arg(firstTargets.size());
        }

        PropertyItem* item = addInfo(section, it.key(), value);
        if (!item)
            continue;

        item->setPropertyPaths(entry.propertyPaths);
        item->setMixedValue(mixed);

        // If every selected prim points to the same single target, allow
        // semantic Select from the shared relationship row.
        if (!mixed && firstTargets.size() == 1)
            item->setValuePath(firstTargets.front());

        QStringList toolTips;
        toolTips.append(QStringLiteral("Type: Relationship"));
        toolTips.append(QString("%1 selected prims").arg(prims.size()));

        bool anyEditLayerOpinion = false;
        bool allEditLayerOpinions = true;

        if (editLayer) {
            for (const SdfPath& propertyPath : entry.propertyPaths) {
                const bool authored = bool(editLayer->GetPropertyAtPath(propertyPath));
                anyEditLayerOpinion = anyEditLayerOpinion || authored;
                allEditLayerOpinions = allEditLayerOpinions && authored;
            }
        }
        else {
            allEditLayerOpinions = false;
        }

        if (anyEditLayerOpinion) {
            toolTips.append(allEditLayerOpinions ? QStringLiteral("Edit-layer opinions on all selected prims")
                                                 : QStringLiteral("Edit-layer opinion on some selected prims"));

            item->setIcon(PropertyItem::Name, QIcon(ui()->icon(UI::Override, UI::UIScale::Small)));

            QFont nameFont = item->font(PropertyItem::Name);
            nameFont.setBold(true);
            item->setFont(PropertyItem::Name, nameFont);
        }

        item->setToolTip(PropertyItem::Name, toolTips.join('\n'));

        QString valueToolTip;
        if (mixed) {
            valueToolTip = QStringLiteral("Selected prims have different relationship targets");
        }
        else if (firstTargets.empty()) {
            valueToolTip = QStringLiteral("No relationship targets");
        }
        else if (firstTargets.size() == 1) {
            valueToolTip = qt::SdfPathToQString(firstTargets.front());
        }
        else {
            valueToolTip = QString("%1 relationship targets").arg(firstTargets.size());
        }

        if (anyEditLayerOpinion)
            valueToolTip += allEditLayerOpinions ? QStringLiteral("\nEdit-layer opinions on all selected prims")
                                                 : QStringLiteral("\nEdit-layer opinion on some selected prims");

        item->setToolTip(PropertyItem::Value, valueToolTip);

        if (!mixed && firstTargets.size() > 1) {
            for (size_t targetIndex = 0; targetIndex < firstTargets.size(); ++targetIndex)
                addPathInfo(item, QString("[%1]").arg(targetIndex), firstTargets[targetIndex]);
        }
    }
}

void
PropertyTreePrivate::addMultiRelationshipsSection(const QList<UsdPrim>& prims)
{
    PerfScope perfScope("ui.property_relationship_discovery");
    if (prims.isEmpty())
        return;

    std::set<TfToken> common;
    for (const UsdRelationship& rel : prims.first().GetRelationships())
        common.insert(rel.GetName());

    for (int i = 1; i < prims.size() && !common.empty(); ++i) {
        for (auto it = common.begin(); it != common.end();) {
            if (!prims.at(i).GetRelationship(*it))
                it = common.erase(it);
            else
                ++it;
        }
    }

    PropertyItem* section = addSection("Relationships", QString::number(common.size()));
    addInfo(section, "Expand to inspect", "Targets and mixed state resolved on demand");
    d.pendingMultiRelationships = true;
    section->setExpanded(d.expansionState.value(itemKey(section), false));
}

void
PropertyTreePrivate::init()
{
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget*) {
        if (d.pendingEditorRefresh && !d.update)
            QTimer::singleShot(0, this, [this]() { flushPendingRefresh(); });
    });
    attach(d.tree);

    connect(d.tree.data(), &QTreeWidget::itemChanged, this, &PropertyTreePrivate::itemChanged);
    connect(d.tree.data(), &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int column) {
        if (column == PropertyItem::Browse)
            browseAsset(dynamic_cast<PropertyItem*>(item));
    });
    connect(d.tree.data(), &QTreeWidget::itemExpanded, this, &PropertyTreePrivate::itemExpanded);
    connect(d.tree.data(), &QTreeWidget::itemCollapsed, this, &PropertyTreePrivate::itemCollapsed);
    connect(session(), &Session::editLayerChanged, this, [this](SdfLayerHandle) {
        if (!d.stage)
            return;

        if (!d.paths.isEmpty())
            updateSelection(d.paths);
        else
            updateStage(d.stage);
    });
}

void
PropertyTreePrivate::cancelComponentPreview()
{
    // Clear the callback first: restoring USD may synchronously notify observers.
    auto cancel = std::move(d.cancelPreview);
    d.cancelPreview = {};
    if (cancel)
        cancel();
    d.componentScrubbing = false;
}

void
PropertyTreePrivate::close()
{
    cancelComponentPreview();
    d.pendingEditorRefresh = false;
    QSignalBlocker blocker(d.tree.data());
    d.update = true;
    d.stage = nullptr;
    d.path = SdfPath();
    d.paths.clear();
    d.tree->clear();
    d.update = false;
}

void
PropertyTreePrivate::updateStage(UsdStageRefPtr stage)
{
    cancelComponentPreview();
    QSignalBlocker blocker(d.tree.data());
    d.update = true;

    d.tree->clear();
    d.stage = stage;
    d.path = SdfPath();
    d.paths.clear();

    if (!stage) {
        d.update = false;
        return;
    }

    PropertyItem* stageItem = new PropertyItem(d.tree.data());
    stageItem->setKind(PropertyItem::Group);
    stageItem->setText(PropertyItem::Name, "Stage");

    QFont font = stageItem->font(PropertyItem::Name);
    font.setBold(true);
    stageItem->setFont(PropertyItem::Name, font);

    stageItem->setExpanded(true);

    auto addChild = [&](const QString& name, const QString& value) {
        PropertyItem* item = new PropertyItem(stageItem);
        item->setKind(PropertyItem::Group);
        item->setText(PropertyItem::Name, name);
        item->setText(PropertyItem::Value, value);
        return item;
    };

    const auto root = stage->GetRootLayer();
    const bool editable = root->PermissionToEdit();
    auto addEditor = [&](const TfToken& field, const QString& value, QWidget* editor) {
        auto* item = addChild(StringToQString(field.GetString()), value);
        if (editable) {
            editor->setObjectName(QStringLiteral("stageMetadata_") + item->text(PropertyItem::Name));
            d.tree->setItemWidget(item, PropertyItem::Value, editor);
        }
        else {
            delete editor;
        }
    };
    auto addNumber = [&](const TfToken& field, double value, auto command, bool positive = false) {
        const QLocale locale;
        const auto text = locale.toString(value, 'g', QLocale::FloatingPointShortest);
        auto* editor = new QLineEdit(text);
        editor->setValidator(new QDoubleValidator(editor));
        connect(editor, &QLineEdit::editingFinished, this, [this, editor, command, positive, value, text, locale]() {
            if (d.update)
                return;
            bool ok = false;
            const double number = locale.toDouble(editor->text(), &ok);
            if (!ok || !std::isfinite(number) || (positive && number <= 0.0)) {
                editor->setText(text);
                return;
            }
            if (value != number)
                session()->commandStack()->execute(new Command(command(number)));
        });
        addEditor(field, text, editor);
    };
    addNumber(UsdGeomTokens->metersPerUnit, UsdGeomGetStageMetersPerUnit(stage), setStageMetersPerUnit, true);

    const auto axis = StringToQString(UsdGeomGetStageUpAxis(stage).GetString());
    auto* axes = new QComboBox;
    axes->addItems({ QStringLiteral("Y"), QStringLiteral("Z") });
    axes->setCurrentText(axis);
    connect(axes, &QComboBox::textActivated, this, [axis](const QString& text) {
        if (text != axis)
            session()->commandStack()->execute(new Command(stageUp(text == "Y" ? Session::Y : Session::Z)));
    });
    addEditor(UsdGeomTokens->upAxis, axis, axes);
    addNumber(SdfFieldKeys->TimeCodesPerSecond, stage->GetTimeCodesPerSecond(), setStageTimeCodesPerSecond, true);
    addNumber(SdfFieldKeys->StartTimeCode, stage->GetStartTimeCode(),
              [](double value) { return setStageTimeCodeRange(value, std::nullopt); });
    addNumber(SdfFieldKeys->EndTimeCode, stage->GetEndTimeCode(),
              [](double value) { return setStageTimeCodeRange(std::nullopt, value); });

    const std::string comment = root->GetComment();
    if (!comment.empty())
        addChild("comment", StringToQString(comment));

    const std::string filePath = root->GetRealPath();
    addChild("filePath", QFileInfo(StringToQString(filePath)).fileName())
        ->setData(PropertyItem::Value, PropertyItem::FilePathRole, StringToQString(filePath));

    restoreExpansionState();
    if (!d.filter.isEmpty())
        applyFilter();

    d.update = false;
}

SpinBox*
PropertyTreePrivate::focusedNumericEditor() const
{
    for (auto* widget = QApplication::focusWidget(); widget; widget = widget->parentWidget()) {
        if (auto* spin = qobject_cast<SpinBox*>(widget))
            return d.tree && d.tree->isAncestorOf(spin) ? spin : nullptr;
    }
    return nullptr;
}

bool
PropertyTreePrivate::refreshNumericEditor(SpinBox* spin)
{
    if (!spin || !d.tree)
        return false;
    const QPoint pos = d.tree->viewport()->mapFromGlobal(spin->mapToGlobal(spin->rect().center()));
    auto* item = dynamic_cast<PropertyItem*>(d.tree->itemAt(pos));
    if (!item || item->propertyPath().IsEmpty())
        return false;
    QList<VtValue> values;
    if (!currentAttributeValues(item->propertyPaths(), values) || values.isEmpty())
        return false;
    // Keep partially typed text and live previews intact. External edits such
    // as undo still refresh a focused editor when it is back in scrub mode.
    if (spin->isTextEditing() || spin->isScrubbing())
        return true;
    for (const auto& value : values)
        if (value != values.first())
            return false;
    QString text;
    const auto& value = values.first();
    const int kind = item->data(PropertyItem::Value, ComponentKindRole).toInt();
    const int component = item->data(PropertyItem::Value, ComponentIndexRole).toInt();
    if (kind == VectorComponent)
        vectorComponentText(value, component, text);
    else if (kind == MatrixComponent)
        matrixComponentText(value, component, item->data(PropertyItem::Value, ComponentColumnRole).toInt(), text);
    else if (kind == ArrayVectorComponent) {
        VtValue element;
        if (arrayElementValue(value, item->arrayIndex(), element))
            vectorComponentText(element, component, text);
    }
    else if (item->kind() == PropertyItem::ArrayElement)
        arrayElementText(value, item->arrayIndex(), text);
    else if (value.IsHolding<double>())
        text = QString::number(value.UncheckedGet<double>(), 'g', 17);
    else if (value.IsHolding<float>())
        text = QString::number(value.UncheckedGet<float>(), 'g', 9);
    else
        text = streamText(value);
    bool valid = false;
    const double number = text.toDouble(&valid);
    if (!valid)
        return false;
    const QSignalBlocker treeBlocker(d.tree.data());
    const QSignalBlocker spinBlocker(spin);
    item->setText(PropertyItem::Value, text);
    if (spin->value() != number)
        spin->setValue(number);
    return true;
}

void
PropertyTreePrivate::flushPendingRefresh()
{
    if (!d.pendingEditorRefresh || d.componentScrubbing || focusedNumericEditor())
        return;
    d.pendingEditorRefresh = false;
    updateSelection(d.paths);
}

void
PropertyTreePrivate::setFilter(const QString& filter)
{
    const auto text = filter.trimmed();
    if (text == d.filter)
        return;
    d.filter = text;
    applyFilter();
}

void
PropertyTreePrivate::applyFilter()
{
    const std::function<bool(QTreeWidgetItem*, bool)> visit = [&](QTreeWidgetItem* item, bool keepDescendants) {
        bool matches = d.filter.isEmpty();
        for (int column = 0; !matches && column < d.tree->columnCount(); ++column)
            matches = item->text(column).contains(d.filter, Qt::CaseInsensitive);

        const auto* property = dynamic_cast<PropertyItem*>(item);
        const bool keepChildren = keepDescendants || (matches && property && property->kind() != PropertyItem::Group);
        bool show = keepDescendants || matches;
        for (int i = 0; i < item->childCount(); ++i)
            show |= visit(item->child(i), keepChildren);
        item->setHidden(!show);
        return show;
    };
    for (int i = 0; i < d.tree->topLevelItemCount(); ++i)
        visit(d.tree->topLevelItem(i), false);
}

bool
PropertyTreePrivate::refreshAttributeValues(const QSet<SdfPath>& changedPaths)
{
    if (!d.stage)
        return false;

    struct RowUpdate {
        PropertyItem* item;
        QString text;
        bool mixed;
    };
    QList<RowUpdate> updates;
    {
        READ_LOCKER(locker, d.context ? d.context->stageLock() : session()->stageLock(), "stageLock");
        QHash<SdfPath, VtValue> cache;
        for (QTreeWidgetItemIterator it(d.tree.data()); *it; ++it) {
            auto* item = dynamic_cast<PropertyItem*>(*it);
            if (!item || (item->kind() != PropertyItem::Attribute && item->kind() != PropertyItem::ArrayElement))
                continue;
            const auto paths = item->propertyPaths();
            if (std::none_of(paths.cbegin(), paths.cend(),
                             [&](const auto& path) { return changedPaths.contains(path); }))
                continue;

            QList<VtValue> values;
            for (const auto& path : paths) {
                auto cached = cache.constFind(path);
                if (cached == cache.cend()) {
                    const auto attr = d.stage->GetAttributeAtPath(path);
                    VtValue value;
                    if (!attr || !attr.Get(&value))
                        return false;
                    cache.insert(path, std::move(value));
                    cached = cache.constFind(path);
                }
                values.append(*cached);
            }

            const auto previous = item->text(PropertyItem::Value);
            if (previous == QStringLiteral("<no default>"))
                return false;
            int arraySize = 0;
            if (item->kind() == PropertyItem::Attribute && item->arrayIndex() < 0
                && arrayInfo(values.first(), arraySize)) {
                // A different array length changes the children or chunk ranges.
                if (previous != QStringLiteral("%1 values").arg(arraySize))
                    return false;
                continue;
            }
            QString text;
            bool mixed = false;
            if (!itemValueText(item, values, text, mixed))
                return false;
            if (text != previous || mixed != item->mixedValue())
                updates.append({ item, std::move(text), mixed });
        }
    }

    const QSignalBlocker blocker(d.tree.data());
    bool filterChanged = false;
    for (const auto& update : updates) {
        auto* item = update.item;
        if (!d.filter.isEmpty())
            filterChanged |= item->text(PropertyItem::Value).contains(d.filter, Qt::CaseInsensitive)
                             != update.text.contains(d.filter, Qt::CaseInsensitive);
        item->setMixedValue(update.mixed);
        item->setText(PropertyItem::Value, update.text);
        if (auto* editor = qobject_cast<QAbstractSpinBox*>(d.tree->itemWidget(item, PropertyItem::Value))) {
            const QSignalBlocker editorBlocker(editor);
            if (auto* floating = qobject_cast<QDoubleSpinBox*>(editor))
                floating->setValue(update.text.toDouble());
            else if (auto* integral = qobject_cast<QSpinBox*>(editor))
                integral->setValue(update.text.toInt());
        }
    }
    if (filterChanged)
        applyFilter();
    return true;
}

void
PropertyTreePrivate::updatePrims(const NoticeBatch& batch)
{
    PerfScope perfScope("ui.property_prims");
    // Live component scrubbing authors directly to USD so the viewport and other
    // consumers update continuously. Rebuilding this tree from those notices
    // would destroy the editor underneath the active mouse drag.
    if (d.componentScrubbing)
        return;

    if (batch.entries.isEmpty())
        return;
    if (d.paths.isEmpty()) {
        if (d.stage && std::any_of(batch.entries.begin(), batch.entries.end(), [](const auto& entry) {
                return entry.path.IsAbsoluteRootPath();
            }))
            updateStage(d.stage);
        return;
    }

    const path::PathRelations selectionRelations(d.paths);
    auto affectsSelection = [&](const SdfPath& inputPath) {
        if (inputPath.IsEmpty())
            return false;

        const SdfPath entryPath = inputPath.IsPropertyPath() ? inputPath.GetPrimPath() : inputPath;

        return selectionRelations.intersects(entryPath);
    };

    QSet<SdfPath> changedPaths;
    bool rebuild = false;
    for (const auto& entry : batch.entries) {
        if (!affectsSelection(entry.path) && !affectsSelection(entry.associatedPath))
            continue;
        if (!entry.changedInfoOnly || !entry.associatedPath.IsEmpty() || entry.resolvedAssetPathsResynced
            || !entry.path.IsPropertyPath() || entry.changedFields != TfTokenVector { SdfFieldKeys->Default }
            || entry.path.GetNameToken() == UsdShadeTokens->infoId
            || std::none_of(d.paths.cbegin(), d.paths.cend(),
                            [&](const auto& selected) { return selected.GetPrimPath() == entry.path.GetPrimPath(); })) {
            rebuild = true;
            break;
        }
        changedPaths.insert(entry.path);
    }
    if (!rebuild && changedPaths.isEmpty())
        return;

    auto* spin = focusedNumericEditor();
    if (!rebuild && !(spin && (spin->isTextEditing() || spin->isScrubbing())) && refreshAttributeValues(changedPaths))
        return;

    if (spin && refreshNumericEditor(spin)) {
        d.pendingEditorRefresh = true;
        return;
    }
    updateSelection(d.paths);
}

void
PropertyTreePrivate::addArrayElements(PropertyItem* parent, const SdfPath& propertyPath, const VtValue& value,
                                      int start, int count)
{
    const UsdPrim prim = d.stage ? d.stage->GetPrimAtPath(propertyPath.GetPrimPath()) : UsdPrim();
    const bool editable = prim && !prim.IsInstanceProxy();
    const int end = start + count;
    for (int index = start; index < end; ++index) {
        QString text;
        if (!arrayElementText(value, index, text))
            continue;

        PropertyItem* child = new PropertyItem(parent);
        child->setKind(PropertyItem::ArrayElement);
        child->setPropertyPath(propertyPath);
        child->setArrayIndex(index);
        child->setText(PropertyItem::Name, QString("[%1]").arg(index));
        child->setText(PropertyItem::Value, text);
        child->setValueEditable(editable);
        child->setEditor(editable ? PropertyItem::TextEditor : PropertyItem::NoEditor);
        setReadOnlyValueStyle(child, !editable);

        VtValue elementValue;
        if (arrayElementValue(value, index, elementValue) && !elementValue.IsEmpty())
            addVectorComponents(child, propertyPath, elementValue, index);
    }
}

void
PropertyTreePrivate::addAttribute(PropertyItem* parent, const UsdAttribute& attr)
{
    PropertyItem* item = new PropertyItem(parent);
    item->setKind(PropertyItem::Attribute);
    item->setPropertyPath(attr.GetPath());
    item->setText(PropertyItem::Name, StringToQString(attr.GetName().GetString()));
    const UsdPrim prim = attr.GetPrim();
    if (!prim.IsInstanceProxy())
        item->setFlags(item->flags() | Qt::ItemIsEditable);

    const SdfLayerHandle rootLayer = d.stage ? d.stage->GetEditTarget().GetLayer() : SdfLayerHandle();
    const bool rootOverride = rootLayer && bool(rootLayer->GetPropertyAtPath(attr.GetPath()))
                              && hasUnderlyingPrimOpinion(prim, rootLayer);

    QStringList toolTips;
    toolTips.append(QString("Type: %1").arg(QString::fromStdString(attr.GetTypeName().GetAsToken().GetString())));

    const auto propertyStack = attr.GetPropertyStack();
    if (!propertyStack.empty() && propertyStack.front() && propertyStack.front()->GetLayer()) {
        const SdfLayerHandle layer = propertyStack.front()->GetLayer();
        const QString realPath = qt::StringToQString(layer->GetRealPath());
        const QString identifier = qt::StringToQString(layer->GetIdentifier());
        toolTips.append(QString("Strongest opinion: %1").arg(!realPath.isEmpty() ? realPath : identifier));
    }

    if (rootOverride) {
        toolTips.append(QStringLiteral("Edit-layer override"));
        item->setIcon(PropertyItem::Name, QIcon(ui()->icon(UI::Override, UI::UIScale::Small)));
        QFont nameFont = item->font(PropertyItem::Name);
        nameFont.setBold(true);
        item->setFont(PropertyItem::Name, nameFont);
    }

    item->setToolTip(PropertyItem::Name, toolTips.join('\n'));

    // Keep array contents lazy, but resolve the array value once so the row can
    // show its element count immediately. The old performance problem came
    // primarily from eagerly constructing hundreds/thousands of element/chunk
    // rows for large mesh arrays. VtArray values are cheap to retain/copy, so
    // reading the composed value here gives us the count without populating any
    // children. Actual element/chunk rows are still created only on expansion.
    if (attr.GetTypeName().IsArray()) {
        VtValue arrayValue;
        int arraySize = 0;

        if (attr.Get(&arrayValue) && arrayInfo(arrayValue, arraySize)) {
            item->setText(PropertyItem::Value, QString("%1 values").arg(arraySize));
            item->setData(PropertyItem::Value, LazyArrayRole, true);

            QString valueToolTip = QString::fromStdString(arrayValue.GetTypeName());
            valueToolTip += QStringLiteral("\nExpand to load values");
            if (rootOverride)
                valueToolTip += QStringLiteral("\nEdit-layer override");
            item->setToolTip(PropertyItem::Value, valueToolTip);
            setReadOnlyValueStyle(item);

            // A single dummy child provides the expansion arrow. It is replaced
            // by chunks/elements only when the user expands this attribute.
            PropertyItem* dummy = new PropertyItem(item);
            dummy->setKind(PropertyItem::Group);
            dummy->setText(PropertyItem::Name, "...");
            return;
        }

        item->setText(PropertyItem::Value, QStringLiteral("<no default>"));
        QString valueToolTip = QStringLiteral("No composed default value");
        if (rootOverride)
            valueToolTip += QStringLiteral("\nEdit-layer override");
        item->setToolTip(PropertyItem::Value, valueToolTip);
        setReadOnlyValueStyle(item);
        return;
    }

    VtValue value;
    if (!attr.Get(&value)) {
        item->setText(PropertyItem::Value, "<no default>");
        QString valueToolTip = QStringLiteral("No composed default value");
        if (rootOverride)
            valueToolTip += QStringLiteral("\nRoot-layer override");
        item->setToolTip(PropertyItem::Value, valueToolTip);
        setReadOnlyValueStyle(item);
        return;
    }

    int arraySize = 0;
    if (arrayInfo(value, arraySize)) {
        item->setText(PropertyItem::Value, QString("%1 values").arg(arraySize));
        QString valueToolTip = QString::fromStdString(value.GetTypeName());
        if (rootOverride)
            valueToolTip += QStringLiteral("\nRoot-layer override");
        item->setToolTip(PropertyItem::Value, valueToolTip);
        setReadOnlyValueStyle(item);

        if (arraySize <= d.chunkSize) {
            addArrayElements(item, attr.GetPath(), value, 0, arraySize);
        }
        else {
            for (int start = 0; start < arraySize; start += d.chunkSize) {
                const int count = std::min(d.chunkSize, arraySize - start);
                PropertyItem* chunk = new PropertyItem(item);
                chunk->setKind(PropertyItem::ArrayChunk);
                chunk->setPropertyPath(attr.GetPath());
                chunk->setChunkRange(start, count);
                chunk->setText(PropertyItem::Name, QString("[%1..%2]").arg(start).arg(start + count - 1));
                chunk->setText(PropertyItem::Value, QString("%1 values").arg(count));
                setReadOnlyValueStyle(chunk);

                // Dummy child gives the chunk an expansion arrow. It is replaced lazily.
                PropertyItem* dummy = new PropertyItem(chunk);
                dummy->setKind(PropertyItem::Group);
                dummy->setText(PropertyItem::Name, "...");
            }
        }
        return;
    }

    int matrixSize = 0;
    if (matrixInfo(value, matrixSize)) {
        item->setText(PropertyItem::Value, QString("%1 x %1 values").arg(matrixSize));
        QString valueToolTip = QString::fromStdString(value.GetTypeName());
        if (rootOverride)
            valueToolTip += QStringLiteral("\nEdit-layer override");
        item->setToolTip(PropertyItem::Value, valueToolTip);
        item->setValueEditable(false);
        setReadOnlyValueStyle(item);
        addMatrixRows(item, attr.GetPath(), value);
        return;
    }

    item->setText(PropertyItem::Value, scalarText(value));
    QString valueToolTip = QString::fromStdString(value.GetTypeName());
    if (rootOverride)
        valueToolTip += QStringLiteral("\nEdit-layer override");
    item->setToolTip(PropertyItem::Value, valueToolTip);

    const bool editable = !prim.IsInstanceProxy() && scalarEditable(value);
    item->setValueEditable(editable);
    configureEditor(item, attr, value);
    setReadOnlyValueStyle(item, !editable);

    if (editable && (value.IsHolding<float>() || value.IsHolding<double>()))
        installComponentEditor(item,
                               value.IsHolding<float>() ? double(value.UncheckedGet<float>())
                                                        : value.UncheckedGet<double>(),
                               false);
    else if (editable && value.IsHolding<int>())
        installComponentEditor(item, double(value.UncheckedGet<int>()), true);

    int vectorSize = 0;
    bool integralVector = false;
    if (vectorInfo(value, vectorSize, integralVector))
        addVectorComponents(item, attr.GetPath(), value);
}

void
PropertyTreePrivate::updateSelection(const QList<SdfPath>& paths)
{
    cancelComponentPreview();
    PerfScope perfScope("ui.property_selection");
    d.pendingEditorRefresh = false;
    auto normalizedPrimPaths = [](const QList<SdfPath>& input) {
        QList<SdfPath> result;
        result.reserve(input.size());

        for (const SdfPath& path : input)
            result.append(path.IsPropertyPath() ? path.GetPrimPath() : path);

        std::sort(result.begin(), result.end());
        return result;
    };

    const bool sameSelection = !d.paths.isEmpty() && d.paths.size() == paths.size()
                               && (d.paths == paths || normalizedPrimPaths(d.paths) == normalizedPrimPaths(paths));
    const TreeState treeState = sameSelection ? captureTreeState() : TreeState();
    const bool updatesEnabled = d.tree->updatesEnabled();
    if (sameSelection)
        d.tree->setUpdatesEnabled(false);
    const auto restoreUpdates = qScopeGuard([&]() {
        if (sameSelection)
            d.tree->setUpdatesEnabled(updatesEnabled);
    });

    // Expansion state is shared across selections, including expanded
    // attribute and array rows. Lazy values are repopulated for the new prim
    // when their saved expansion state is restored below.

    QSignalBlocker blocker(d.tree.data());
    d.update = true;
    d.tree->clear();
    d.pendingMultiAttributes = false;
    d.pendingMultiRelationships = false;
    d.pendingGeometrySubsets = false;
    d.paths = paths;
    d.path = paths.size() == 1 ? paths.first() : SdfPath();

    if (!paths.isEmpty()) {
        if (!d.stage) {
            d.update = false;
            return;
        }

        QList<UsdPrim> prims;
        prims.reserve(paths.size());

        {
            READ_LOCKER(locker, d.context ? d.context->stageLock() : session()->stageLock(), "stageLock");

            for (const SdfPath& path : paths) {
                const SdfPath primPath = path.IsPropertyPath() ? path.GetPrimPath() : path;
                const UsdPrim prim = d.stage->GetPrimAtPath(primPath);

                if (prim && prim.IsValid())
                    prims.append(prim);
            }

            if (prims.size() == 1) {
                const UsdPrim& prim = prims.first();
                addPrimSection(prim);
                addCompositionSection(prim);
                addMetadataSection(prim);
                addAttributesSection(prim);
                addGeometrySubsetsSection(prims);
                addRelationshipsSection(prim);
            }
            else if (!prims.isEmpty()) {
                addMultiPrimSection(prims);
                addMultiAttributesSection(prims);
                addGeometrySubsetsSection(prims);
                addMultiRelationshipsSection(prims);
            }
            // Keep an already-inspected multi-selection live across descendant
            // notices without eagerly resolving subsets for a new selection.
            if (d.pendingGeometrySubsets
                && treeState.expanded.value(QStringLiteral("root:group:Attributes/group:subsets"), false)) {
                d.pendingGeometrySubsets = false;
                populateGeometrySubsetsSection(prims);
            }
        }

        restoreExpansionState();
        if (d.pendingMultiAttributes || d.pendingMultiRelationships || d.pendingGeometrySubsets) {
            for (int i = 0; i < d.tree->topLevelItemCount(); ++i) {
                auto* section = dynamic_cast<PropertyItem*>(d.tree->topLevelItem(i));
                if (!section)
                    continue;
                const QString name = section->text(PropertyItem::Name);
                if ((name == QStringLiteral("Attributes") && d.pendingMultiAttributes)
                    || (name == QStringLiteral("Relationships") && d.pendingMultiRelationships))
                    section->setExpanded(false);
            }
        }

        if (sameSelection)
            restoreTreeState(treeState);
        else if (!d.filter.isEmpty())
            applyFilter();

        d.update = false;
        return;
    }

    d.update = false;

    if (d.stage)
        updateStage(d.stage);
}

bool
PropertyTreePrivate::currentAttributeValue(const SdfPath& propertyPath, VtValue& value) const
{
    if (!d.stage || propertyPath.IsEmpty())
        return false;

    READ_LOCKER(locker, d.context ? d.context->stageLock() : session()->stageLock(), "stageLock");

    const UsdAttribute attr = d.stage->GetAttributeAtPath(propertyPath);
    if (!attr)
        return false;

    return attr.Get(&value);
}


bool
PropertyTreePrivate::currentAttributeValues(const QList<SdfPath>& propertyPaths, QList<VtValue>& values) const
{
    values.clear();

    if (!d.stage || propertyPaths.isEmpty())
        return false;

    READ_LOCKER(locker, d.context ? d.context->stageLock() : session()->stageLock(), "stageLock");

    for (const SdfPath& propertyPath : propertyPaths) {
        const UsdAttribute attr = d.stage->GetAttributeAtPath(propertyPath);
        VtValue value;

        if (!attr || !attr.Get(&value)) {
            values.clear();
            return false;
        }

        values.append(value);
    }

    return !values.isEmpty();
}


void
PropertyTreePrivate::populateArrayAttribute(PropertyItem* item)
{
    if (!item || item->kind() != PropertyItem::Attribute || item->propertyPath().IsEmpty())
        return;

    // Only array rows marked lazy during addAttribute() should populate here.
    // The value column already contains the element count, so do not use its
    // display text as the lazy-state marker.
    if (!item->data(PropertyItem::Value, LazyArrayRole).toBool())
        return;

    VtValue value;
    if (!currentAttributeValue(item->propertyPath(), value))
        return;

    int arraySize = 0;
    if (!arrayInfo(value, arraySize))
        return;

    QSignalBlocker blocker(d.tree.data());
    const bool previousUpdate = d.update;
    d.update = true;

    while (item->childCount() > 0)
        delete item->takeChild(0);

    item->setText(PropertyItem::Value, QString("%1 values").arg(arraySize));
    item->setData(PropertyItem::Value, LazyArrayRole, false);

    if (arraySize <= d.chunkSize) {
        addArrayElements(item, item->propertyPath(), value, 0, arraySize);
    }
    else {
        for (int start = 0; start < arraySize; start += d.chunkSize) {
            const int count = std::min(d.chunkSize, arraySize - start);
            PropertyItem* chunk = new PropertyItem(item);
            chunk->setKind(PropertyItem::ArrayChunk);
            chunk->setPropertyPath(item->propertyPath());
            chunk->setChunkRange(start, count);
            chunk->setText(PropertyItem::Name, QString("[%1..%2]").arg(start).arg(start + count - 1));
            chunk->setText(PropertyItem::Value, QString("%1 values").arg(count));
            setReadOnlyValueStyle(chunk);

            PropertyItem* dummy = new PropertyItem(chunk);
            dummy->setKind(PropertyItem::Group);
            dummy->setText(PropertyItem::Name, "...");
        }
    }

    d.update = previousUpdate;
}

void
PropertyTreePrivate::populateChunk(PropertyItem* item)
{
    if (!item || item->kind() != PropertyItem::ArrayChunk || item->chunkPopulated())
        return;

    VtValue value;
    if (!currentAttributeValue(item->propertyPath(), value))
        return;

    QSignalBlocker blocker(d.tree.data());
    const bool previousUpdate = d.update;
    d.update = true;

    while (item->childCount() > 0)
        delete item->takeChild(0);

    addArrayElements(item, item->propertyPath(), value, item->chunkStart(), item->chunkCount());
    item->setChunkPopulated(true);

    d.update = previousUpdate;
}

void
PropertyTreePrivate::itemExpanded(QTreeWidgetItem* baseItem)
{
    if (d.update)
        return;

    auto* item = dynamic_cast<PropertyItem*>(baseItem);
    if (!item)
        return;

    d.expansionState[itemKey(item)] = true;
    const QString sectionName = item->text(PropertyItem::Name);
    const bool attributes = !item->parent() && sectionName == QStringLiteral("Attributes") && d.pendingMultiAttributes;
    const bool relationships = !item->parent() && sectionName == QStringLiteral("Relationships")
                               && d.pendingMultiRelationships;
    const bool subsets = item->parent() && item->parent()->text(PropertyItem::Name) == QStringLiteral("Attributes")
                         && sectionName == QStringLiteral("subsets") && d.pendingGeometrySubsets;
    if (attributes || relationships || subsets) {
        QList<UsdPrim> prims;
        prims.reserve(d.paths.size());
        READ_LOCKER(locker, d.context ? d.context->stageLock() : session()->stageLock(), "stageLock");
        for (const SdfPath& path : d.paths) {
            const UsdPrim prim = d.stage->GetPrimAtPath(path.IsPropertyPath() ? path.GetPrimPath() : path);
            if (prim && prim.IsValid())
                prims.append(prim);
        }
        const QSignalBlocker blocker(d.tree.data());
        const bool previousUpdate = d.update;
        d.update = true;
        if (attributes) {
            d.pendingMultiAttributes = false;
            populateMultiAttributesSection(prims);
        }
        else if (relationships) {
            d.pendingMultiRelationships = false;
            populateMultiRelationshipsSection(prims);
        }
        else {
            d.pendingGeometrySubsets = false;
            populateGeometrySubsetsSection(prims);
        }
        d.update = previousUpdate;
        if (!d.filter.isEmpty())
            applyFilter();
        return;
    }
    populateArrayAttribute(item);
    populateChunk(item);
    if (!d.filter.isEmpty())
        applyFilter();
}

void
PropertyTreePrivate::itemCollapsed(QTreeWidgetItem* baseItem)
{
    if (d.update)
        return;

    auto* item = dynamic_cast<PropertyItem*>(baseItem);
    if (!item)
        return;

    d.expansionState[itemKey(item)] = false;
}

bool
PropertyTreePrivate::itemValueText(const PropertyItem* item, const QList<VtValue>& values, QString& text, bool& mixed)
{
    const int componentKind = item->data(PropertyItem::Value, ComponentKindRole).toInt();
    const int component = item->data(PropertyItem::Value, ComponentIndexRole).toInt();
    const int componentColumn = item->data(PropertyItem::Value, ComponentColumnRole).toInt();

    if (componentKind == VectorComponent) {
        return vectorComponentText(values.first(), component, text);
    }
    else if (componentKind == ArrayVectorComponent) {
        VtValue elementValue;
        return arrayElementValue(values.first(), item->arrayIndex(), elementValue)
               && vectorComponentText(elementValue, component, text);
    }
    else if (componentKind == MatrixComponent) {
        return matrixComponentText(values.first(), component, componentColumn, text);
    }
    else if (item->kind() == PropertyItem::ArrayElement) {
        return arrayElementText(values.first(), item->arrayIndex(), text);
    }
    else if (item->kind() == PropertyItem::Attribute && item->arrayIndex() >= 0) {
        return matrixRowText(values.first(), item->arrayIndex(), text);
    }

    int matrixSize = 0;
    if (matrixInfo(values.first(), matrixSize)) {
        text = QStringLiteral("%1 x %1 values").arg(matrixSize);
        return true;
    }

    mixed = std::any_of(values.cbegin() + 1, values.cend(), [&](const auto& value) { return value != values.first(); });
    text = mixed ? QStringLiteral("<mixed>") : scalarText(values.first());
    return true;
}

void
PropertyTreePrivate::restoreItemText(PropertyItem* item)
{
    QList<VtValue> values;
    QString text;
    bool mixed = false;
    if (!item || !currentAttributeValues(item->propertyPaths(), values) || !itemValueText(item, values, text, mixed))
        return;

    const QSignalBlocker blocker(d.tree.data());
    item->setMixedValue(mixed);
    item->setText(PropertyItem::Value, text);
}

void
PropertyTreePrivate::browseAsset(PropertyItem* item)
{
    if (!item || item->icon(PropertyItem::Browse).isNull() || !item->valueEditable() || !d.stage)
        return;
    const auto paths = item->propertyPaths();
    const auto stage = d.stage;
    QString initial = settings()->value("assetDir", QDir::homePath()).toString();
    if (!paths.isEmpty()) {
        const auto attr = stage->GetAttributeAtPath(paths.first());
        SdfAssetPath asset;
        if (attr && attr.Get(&asset)) {
            std::string path = asset.GetResolvedPath();
            const auto stack = attr.GetPropertyStack();
            if (path.empty() && !asset.GetAssetPath().empty() && !stack.empty())
                path = SdfComputeAssetPathRelativeToLayer(stack.front()->GetLayer(), asset.GetAssetPath());
            if (!path.empty())
                initial = QString::fromStdString(path);
            else if (!stage->GetRootLayer()->GetRealPath().empty())
                initial = QFileInfo(QString::fromStdString(stage->GetRootLayer()->GetRealPath())).absolutePath();
        }
    }
    const QString filename = QFileDialog::getOpenFileName(d.tree.data(), tr("Choose texture or asset"), initial);
    if (filename.isEmpty())
        return;
    settings()->setValue("assetDir", QFileInfo(filename).absolutePath());
    if (d.stage != stage || paths.isEmpty())
        return;
    auto command = new Command(setAttributeValues(paths, VtValue(SdfAssetPath(filename.toStdString()))));
    if (d.context)
        d.context->execute(command);
    else
        session()->commandStack()->execute(command);
}

void
PropertyTreePrivate::itemChanged(QTreeWidgetItem* baseItem, int column)
{
    if (d.update)
        return;

    auto* item = dynamic_cast<PropertyItem*>(baseItem);
    if (column == PropertyItem::Name && item && item->kind() == PropertyItem::Attribute) {
        const QString name = item->text(PropertyItem::Name).trimmed();
        const QList<SdfPath> paths = item->propertyPaths();
        if (paths.isEmpty())
            return;

        const QString original = QString::fromStdString(paths.first().GetName());
        if (name == original)
            return;

        const QStringList components = name.split(QLatin1Char(':'), Qt::KeepEmptyParts);
        bool valid = !components.isEmpty();
        for (const QString& component : components)
            valid = valid && SdfPath::IsValidIdentifier(component.toStdString());

        QString error;
        if (!valid) {
            error = tr("'%1' is not a valid USD property name.").arg(name);
        }
        else if (d.stage) {
            READ_LOCKER(locker, d.context ? d.context->stageLock() : session()->stageLock(), "stageLock");
            const TfToken newName(name.toStdString());
            for (const SdfPath& path : paths) {
                const UsdPrim prim = d.stage->GetPrimAtPath(path.GetPrimPath());
                if (!prim) {
                    error = tr("The prim for '%1' no longer exists.").arg(QString::fromStdString(path.GetString()));
                    break;
                }
                if (prim.GetPrimDefinition().GetAttributeDefinition(path.GetNameToken())) {
                    error = tr("Schema-defined attributes cannot be renamed: %1")
                                .arg(QString::fromStdString(path.GetString()));
                    break;
                }
                if (prim.HasProperty(newName)) {
                    error = tr("A property named '%1' already exists on %2.")
                                .arg(name, QString::fromStdString(path.GetPrimPath().GetString()));
                    break;
                }
            }
        }
        if (!error.isEmpty()) {
            QSignalBlocker blocker(d.tree.data());
            item->setText(PropertyItem::Name, original);
            MessageDialog::warning(d.tree.data(), tr("Cannot rename attribute"), error);
            return;
        }
        session()->commandStack()->execute(new Command(renameAttributes(paths, TfToken(name.toStdString()))));
        return;
    }
    if (column != PropertyItem::Value)
        return;
    if (!item || !item->valueEditable() || item->propertyPath().IsEmpty())
        return;

    const QList<SdfPath> propertyPaths = item->propertyPaths();
    QList<VtValue> currentValues;

    if (!currentAttributeValues(propertyPaths, currentValues)) {
        restoreItemText(item);
        return;
    }

    VtValue updated;
    QString error;
    bool parsed = false;

    const int componentKind = item->data(PropertyItem::Value, ComponentKindRole).toInt();
    const int component = item->data(PropertyItem::Value, ComponentIndexRole).toInt();
    const int componentColumn = item->data(PropertyItem::Value, ComponentColumnRole).toInt();

    if (componentKind != NoComponent && propertyPaths.size() != 1) {
        restoreItemText(item);
        return;
    }

    if (componentKind == VectorComponent) {
        parsed = replaceVectorComponent(currentValues.first(), component, item->text(PropertyItem::Value), updated,
                                        error);
    }
    else if (componentKind == ArrayVectorComponent) {
        parsed = replaceArrayVectorComponent(currentValues.first(), item->arrayIndex(), component,
                                             item->text(PropertyItem::Value), updated, error);
    }
    else if (componentKind == MatrixComponent) {
        parsed = replaceMatrixComponent(currentValues.first(), component, componentColumn,
                                        item->text(PropertyItem::Value), updated, error);
    }
    else if (item->kind() == PropertyItem::ArrayElement) {
        if (propertyPaths.size() != 1) {
            restoreItemText(item);
            return;
        }

        parsed = replaceArrayElement(currentValues.first(), item->arrayIndex(), item->text(PropertyItem::Value),
                                     updated, error);
    }
    else if (item->kind() == PropertyItem::Attribute && item->arrayIndex() >= 0) {
        if (propertyPaths.size() != 1) {
            restoreItemText(item);
            return;
        }

        parsed = replaceMatrixRow(currentValues.first(), item->arrayIndex(), item->text(PropertyItem::Value), updated,
                                  error);
    }
    else if (item->kind() == PropertyItem::Attribute) {
        parsed = parseScalar(currentValues.first(), item->text(PropertyItem::Value), updated, error);
    }

    if (!parsed || updated.IsEmpty()) {
        restoreItemText(item);
        MessageDialog::warning(d.tree.data(), tr("Invalid property value"),
                               error.isEmpty() ? tr("The value could not be converted to the USD attribute type.")
                                               : error);
        return;
    }

    {
        // Updating presentation roles must not re-enter itemChanged and enqueue
        // the same edit twice; one undo should restore the previous value.
        const QSignalBlocker blocker(d.tree.data());
        item->setMixedValue(false);
    }
    session()->commandStack()->execute(new Command(setAttributeValues(propertyPaths, updated)));
}

PropertyTree::PropertyTree(QWidget* parent)
    : TreeWidget(parent)
    , p(new PropertyTreePrivate())
{
    p->d.tree = this;
    p->init();

    setColumnCount(3);
    setHeaderLabels({ "Name", "Value", "" });
    header()->setStretchLastSection(false);
    header()->setSectionResizeMode(PropertyItem::Value, QHeaderView::Stretch);
    header()->setSectionResizeMode(PropertyItem::Browse, QHeaderView::Fixed);
    setColumnWidth(PropertyItem::Browse, 32);

    setItemDelegate(new PropertyTreePrivate::PropertyDelegate(this));

    setColumnSelectable(PropertyItem::Name, true, true);
    setColumnSelectable(PropertyItem::Value, true, true);

    setSelectionBehavior(QAbstractItemView::SelectRows);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
}

PropertyTree::~PropertyTree() = default;

ViewContext*
PropertyTree::context() const
{
    return p->d.context;
}

void
PropertyTree::setContext(ViewContext* context)
{
    p->d.context = context;
}

void
PropertyTree::contextMenuEvent(QContextMenuEvent* event)
{
    if (!event)
        return;

    auto* item = dynamic_cast<PropertyItem*>(itemAt(event->pos()));
    auto runCommand = [this](Command command) {
        if (ViewContext* viewContext = context())
            viewContext->execute(new Command(command));
        else
            session()->commandStack()->execute(new Command(command));
    };

    QMap<QString, SdfValueTypeName> candidates;
    QList<SdfPath> primPaths;
    path::PathCollector primCollector(primPaths);
    if (p->d.stage) {
        READ_LOCKER(locker, p->d.context ? p->d.context->stageLock() : session()->stageLock(), "stageLock");
        for (const SdfPath& selected : p->d.paths) {
            const SdfPath primPath = selected.IsPropertyPath() ? selected.GetPrimPath() : selected;
            const UsdPrim prim = p->d.stage->GetPrimAtPath(primPath);
            if (!prim || prim.IsInstanceProxy())
                continue;
            primCollector.append(primPath);
            const UsdPrimDefinition& definition = prim.GetPrimDefinition();
            for (const TfToken& name : definition.GetPropertyNames()) {
                const auto declared = definition.GetAttributeDefinition(name);
                if (!declared || prim.HasProperty(name))
                    continue;
                const QString label = QString::fromStdString(name.GetString());
                if (!candidates.contains(label))
                    candidates.insert(label, declared.GetTypeName());
            }
        }
    }

    if (!item) {
        if (primPaths.isEmpty())
            return;
        QMenu menu(this);
        QMenu* addMenu = candidates.isEmpty() ? &menu : menu.addMenu("Add attribute");
        QMap<QAction*, QString> schemaActions;
        for (auto it = candidates.cbegin(); it != candidates.cend(); ++it)
            schemaActions.insert(addMenu->addAction(it.key()), it.key());
        if (!candidates.isEmpty())
            addMenu->addSeparator();
        QMenu* customMenu = addMenu->addMenu("Custom attribute");
        QMap<QAction*, SdfValueTypeName> customActions;
        const QList<QPair<QString, SdfValueTypeName>> types
            = { { "Bool", SdfValueTypeNames->Bool },     { "Int", SdfValueTypeNames->Int },
                { "Float", SdfValueTypeNames->Float },   { "Double", SdfValueTypeNames->Double },
                { "String", SdfValueTypeNames->String }, { "Token", SdfValueTypeNames->Token },
                { "Float2", SdfValueTypeNames->Float2 }, { "Float3", SdfValueTypeNames->Float3 },
                { "Float4", SdfValueTypeNames->Float4 }, { "Color3f", SdfValueTypeNames->Color3f },
                { "Asset", SdfValueTypeNames->Asset } };
        for (const auto& entry : types)
            customActions.insert(customMenu->addAction(entry.first), entry.second);
        QAction* chosen = menu.exec(event->globalPos());
        if (!chosen)
            return;
        if (customActions.contains(chosen)) {
            // Generate a name that is absent on every selected prim. Rename it in the tree.
            QString name = QStringLiteral("customAttribute");
            {
                READ_LOCKER(locker, p->d.context ? p->d.context->stageLock() : session()->stageLock(), "stageLock");
                int suffix = 1;
                auto exists = [&](const QString& candidate) {
                    for (const SdfPath& path : primPaths) {
                        const UsdPrim prim = p->d.stage->GetPrimAtPath(path);
                        if (prim && prim.HasProperty(TfToken(candidate.toStdString())))
                            return true;
                    }
                    return false;
                };
                while (exists(name))
                    name = QStringLiteral("customAttribute%1").arg(suffix++);
            }
            runCommand(addAttributes(primPaths, TfToken(name.toStdString()), customActions.value(chosen), true));
        }
        else if (schemaActions.contains(chosen)) {
            const QString name = schemaActions.value(chosen);
            runCommand(addAttributes(primPaths, TfToken(name.toStdString()), candidates.value(name), false));
        }
        return;
    }

    QMenu menu(this);
    QAction* selectAction = nullptr;
    QAction* copyNameAction = nullptr;
    QAction* copyValueAction = nullptr;
    QAction* clearValueAction = nullptr;
    QAction* resetChannelAction = nullptr;
    QAction* clearOpinionAction = nullptr;
    QAction* clearDependencyAction = nullptr;
    QAction* removeAttributeAction = nullptr;
    QAction* revealAction = nullptr;
    QString revealPath = item->data(PropertyItem::Value, PropertyItem::FilePathRole).toString();
    if (revealPath.isEmpty() && p->d.stage && !item->propertyPath().IsEmpty()) {
        READ_LOCKER(locker, p->d.context ? p->d.context->stageLock() : session()->stageLock(), "stageLock");
        const UsdAttribute attr = p->d.stage->GetAttributeAtPath(item->propertyPath());
        VtValue value;
        SdfAssetPath asset;
        if (attr && attr.Get(&value)) {
            if (value.IsHolding<SdfAssetPath>())
                asset = value.UncheckedGet<SdfAssetPath>();
            else if (value.IsHolding<VtArray<SdfAssetPath>>() && item->kind() == PropertyItem::ArrayElement) {
                const auto& paths = value.UncheckedGet<VtArray<SdfAssetPath>>();
                if (item->arrayIndex() >= 0 && size_t(item->arrayIndex()) < paths.size())
                    asset = paths[item->arrayIndex()];
            }
            revealPath = QString::fromStdString(asset.GetResolvedPath());
            if (revealPath.isEmpty() && QFileInfo(QString::fromStdString(asset.GetAssetPath())).isAbsolute())
                revealPath = QString::fromStdString(asset.GetAssetPath());
        }
    }


    const SdfPath selectPath = p->selectableValuePath(item);
    if (!selectPath.IsEmpty()) {
        selectAction = menu.addAction("Select");
        menu.addSeparator();
    }

    if (!item->text(PropertyItem::Name).isEmpty())
        copyNameAction = menu.addAction("Copy name");

    if (!item->text(PropertyItem::Value).isEmpty())
        copyValueAction = menu.addAction("Copy value");

    const bool component = item->data(PropertyItem::Value, ComponentKindRole).toInt() != NoComponent;
    const int channel = item->data(PropertyItem::Value, ComponentIndexRole).toInt();
    bool colorChannel = false;
    if (component && p->d.stage && item->data(PropertyItem::Value, ComponentKindRole).toInt() == VectorComponent) {
        READ_LOCKER(locker, p->d.context ? p->d.context->stageLock() : session()->stageLock(), "stageLock");
        const auto attr = p->d.stage->GetAttributeAtPath(item->propertyPath());
        colorChannel = attr && attr.GetTypeName().GetRole() == SdfValueRoleNames->Color;
    }
    if (colorChannel && item->valueEditable())
        resetChannelAction = menu.addAction(QStringLiteral("Reset %1").arg(item->text(PropertyItem::Name)));
    const bool clearValue = !component && p->hasClearableValue(item);
    const bool clearDependency = !component && p->hasClearableDependency(item);
    const bool clearOpinion = !component && p->isOverrideItem(item) && !clearDependency;

    if (clearValue || clearOpinion || clearDependency) {
        menu.addSeparator();
        QMenu* clearMenu = menu.addMenu("Clear");

        if (clearValue)
            clearValueAction = clearMenu->addAction("Value");

        if (clearDependency)
            clearDependencyAction = clearMenu->addAction(p->isMaterialBindingItem(item) ? "Binding" : "Dependency");

        if (clearOpinion)
            clearOpinionAction = clearMenu->addAction("Opinion");
    }

    if (!component && item->kind() == PropertyItem::Attribute && !item->propertyPaths().isEmpty()) {
        menu.addSeparator();
        removeAttributeAction = menu.addAction("Remove attribute");
    }

    if (QFileInfo(revealPath).isFile()) {
        revealPath = QFileInfo(revealPath).absoluteFilePath();
        menu.addSeparator();
#ifdef Q_OS_MAC
        revealAction = menu.addAction(tr("Reveal in Finder"));
#elif defined(Q_OS_WIN)
        revealAction = menu.addAction(tr("Reveal in Explorer"));
#else
        revealAction = menu.addAction(tr("Reveal in folder"));
#endif
        revealAction->setObjectName("propertyRevealFile");
        revealAction->setData(revealPath);
        revealAction->setToolTip(revealPath);
    }

    if (menu.actions().isEmpty()) {
        TreeWidget::contextMenuEvent(event);
        return;
    }

    QAction* chosen = menu.exec(event->globalPos());
    if (!chosen)
        return;

    if (chosen == revealAction) {
        if (!os::revealFileInFolder(revealPath))
            session()->notifyStatus(Session::Notify::Status::Warning,
                                    tr("Could not reveal file in the file browser: %1").arg(revealPath));
        return;
    }

    if (chosen == removeAttributeAction) {
        runCommand(removeAttributes(item->propertyPaths()));
        return;
    }

    if (chosen == selectAction) {
        runCommand(selectPaths({ selectPath }));
        return;
    }

    if (chosen == copyNameAction) {
        QApplication::clipboard()->setText(item->text(PropertyItem::Name));
        return;
    }

    if (chosen == copyValueAction) {
        QApplication::clipboard()->setText(item->text(PropertyItem::Value));
        return;
    }

    if (chosen == resetChannelAction) {
        std::map<SdfPath, VtValue> values;
        {
            READ_LOCKER(locker, p->d.context ? p->d.context->stageLock() : session()->stageLock(), "stageLock");
            for (const auto& path : item->propertyPaths()) {
                const auto attribute = p->d.stage ? p->d.stage->GetAttributeAtPath(path) : UsdAttribute();
                VtValue value;
                if (!attribute || !attribute.Get(&value))
                    continue;
                const auto defaults = edit::attributeDefaultValue(p->d.stage, attribute);
                auto modified = edit::withValueComponent(value, channel, edit::valueComponent(defaults, channel));
                if (!modified.IsEmpty())
                    values[path] = std::move(modified);
            }
        }
        if (!values.empty())
            runCommand(setAttributeValues(values));
        return;
    }

    if (chosen == clearValueAction) {
        runCommand(clearAttributeValues(item->propertyPaths()));
        return;
    }

    if (chosen == clearDependencyAction) {
        runCommand(clearDependencies(item->propertyPaths()));
        return;
    }

    if (chosen == clearOpinionAction)
        runCommand(clearAttributeOpinions(item->propertyPaths()));
}

void
PropertyTree::close()
{
    p->close();
}

void
PropertyTree::updateStage(UsdStageRefPtr stage)
{
    p->updateStage(stage);
}

void
PropertyTree::updatePrims(const NoticeBatch& batch)
{
    p->updatePrims(batch);
}

void
PropertyTree::setFilter(const QString& filter)
{
    p->setFilter(filter);
}

void
PropertyTree::updateSelection(const QList<SdfPath>& paths)
{
    p->updateSelection(paths);
}

}  // namespace stageviz
