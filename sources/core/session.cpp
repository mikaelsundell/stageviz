// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell
// https://github.com/mikaelsundell/stageviz

#include "session.h"
#include "bboxutils.h"
#include "commandstack.h"
#include "fileformats.h"
#include "httpresolver.h"
#include "perfscope.h"
#include "qtutils.h"
#include "selectionlist.h"
#include "tracelocks.h"
#include "usdutils.h"
#include "viewcamera.h"
#include "viewstate.h"
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaEnum>
#include <QMetaObject>
#include <QMutex>
#include <QMutexLocker>
#include <QPointer>
#include <QSaveFile>
#include <QScopeGuard>
#include <QSet>
#include <QTemporaryDir>
#include <QThread>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <pxr/base/tf/weakBase.h>
#include <pxr/base/vt/dictionary.h>
#include <pxr/usd/ar/defaultResolver.h>
#include <pxr/usd/ar/defaultResolverContext.h>
#include <pxr/usd/ar/resolver.h>
#include <pxr/usd/ar/resolverContextBinder.h>
#include <pxr/usd/sdf/copyUtils.h>
#include <pxr/usd/sdf/fileFormat.h>
#include <pxr/usd/sdf/layerUtils.h>
#include <pxr/usd/sdf/types.h>
#include <pxr/usd/sdf/usdFileFormat.h>
#include <pxr/usd/usd/editTarget.h>
#include <pxr/usd/usd/notice.h>
#include <pxr/usd/usd/payloads.h>
#include <pxr/usd/usd/primRange.h>
#include <pxr/usd/usd/stageLoadRules.h>
#include <pxr/usd/usdGeom/bboxCache.h>
#include <pxr/usd/usdGeom/camera.h>
#include <pxr/usd/usdGeom/imageable.h>
#include <pxr/usd/usdGeom/metrics.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdUtils/dependencies.h>
#include <set>

namespace stageviz {

class SessionPrivate : public QSharedData {
public:
    SessionPrivate();
    ~SessionPrivate();
    void init();
    void initStage();
    void beginProgressBlock(const QString& name, size_t count);
    void updateProgressNotify(const Session::Notify& notify, size_t completed);
    void cancelProgressBlock();
    void endProgressBlock();
    bool isProgressBlockCancelled() const;
    bool newStage(Session::LoadPolicy policy);
    bool loadFromFile(const QString& filename, Session::LoadPolicy loadPolicy, bool interactive = false);
    bool exportLayer(const SdfLayerHandle& layer, const QString& filename, QString& error);
    SdfLayerRefPtr relocatedCopy(const SdfLayerHandle& layer);
    bool saveSublayers(const UsdStageRefPtr& stage, QString& error);
    bool saveResolverContextCompatible(const UsdStageRefPtr& stage, const QString& filename) const;
    bool canRetargetStage(const UsdStageRefPtr& stage, const QString& filename) const;
    bool saveToFile(const QString& filename, bool saveSublayers = true);
    bool saveLayer(const QString& identifier);
    bool saveLayerAs(const QString& identifier, const QString& filename);
    bool copyLayerToFile(const QString& identifier, const QString& filename);
    bool copyToFile(const QString& filename);
    UsdStageRefPtr snapshotPaths(const QList<SdfPath>& paths) const;
    bool loadState(const QString& filename);
    bool saveState(const QString& filename, bool markSaved = true, const QString& stageFilenameOverride = QString());
    void markStateDirty();
    void setStateDirty(bool dirty);
    bool close();
    bool reload();
    bool isLoaded() const;
    void setMask(const QList<SdfPath>& paths);
    void setPayloads(const QList<SdfPath>& paths, bool loaded);
    void setPreserveState(bool enabled);
    Session::StageUp stageUp();
    void setStageUp(Session::StageUp stageUp);
    void syncStageUp();
    void syncStageMetadata(const NoticeBatch& batch);
    GfBBox3d boundingBox();
    GfBBox3d boundingBox(const QList<SdfPath>& paths);
    bool needsBoundingBoxUpdate(const NoticeBatch& batch) const;
    void updatePrims(const NoticeBatch& batch);
    void flushPrims();
    void updateStage(bool documentRetargeted = false);

public:
    class StageWatcher : public TfWeakBase {
    public:
        explicit StageWatcher(SessionPrivate* parent) { d.parent = parent; }
        void init()
        {
            bbox::invalidate();
            if (d.objectsKey.IsValid())
                TfNotice::Revoke(d.objectsKey);
            if (d.layerMutingKey.IsValid())
                TfNotice::Revoke(d.layerMutingKey);
            d.stage = nullptr;
            QMutexLocker locker(&d.pendingMutex);
            d.pending.entries.clear();
            d.dispatchQueued = false;
        }
        void watch(const UsdStageRefPtr& stage)
        {
            init();
            d.stage = stage;
            if (stage) {
                rememberLoadRules(stage->GetLoadRules());
                const TfWeakPtr<StageWatcher> listener(this);
                d.objectsKey = TfNotice::Register(listener, &StageWatcher::objectsChanged, stage);
                d.layerMutingKey = TfNotice::Register(listener, &StageWatcher::layerMutingChanged, stage);
            }
        }
        NoticeBatch takePending()
        {
            QMutexLocker locker(&d.pendingMutex);
            const NoticeBatch batch = d.pending;
            d.pending.entries.clear();
            d.dispatchQueued = false;
            return batch;
        }
        void dispatchPending()
        {
            const NoticeBatch batch = takePending();
            if (!batch.entries.isEmpty())
                d.parent->updatePrims(batch);
        }
        void objectsChanged(const UsdNotice::ObjectsChanged& notice, const UsdStageWeakPtr& sender)
        {
            // Invalidate synchronously, before deferred Qt delivery and even
            // while notifications are suppressed during a stage transaction.
            bbox::invalidate();
            d.parent->d.bboxDirty.store(true);
            if (d.suppress.load())
                return;

            UsdStageRefPtr senderStage = sender;
            if (!d.stage || !senderStage || d.stage != senderStage)
                return;

            NoticeBatch batch;

            for (const SdfPath& path : notice.GetChangedInfoOnlyPaths()) {
                NoticeEntry entry;
                entry.path = path;
                entry.changedInfoOnly = true;
                entry.changedFields = notice.GetChangedFields(path);
                batch.entries.append(entry);
            }

            for (const SdfPath& path : notice.GetResolvedAssetPathsResyncedPaths()) {
                NoticeEntry entry;
                entry.path = path;
                entry.resolvedAssetPathsResynced = true;
                batch.entries.append(entry);
            }

            for (const SdfPath& path : notice.GetResyncedPaths()) {
                NoticeEntry entry;
                entry.path = path;

                if (path.IsPrimPath())
                    entry.primResyncType = notice.GetPrimResyncType(path, &entry.associatedPath);

                batch.entries.append(entry);
            }

            if (!notice.GetResyncedPaths().empty() && !d.parent->d.sessionStateDirty.load()) {
                QMutexLocker locker(&d.loadRulesMutex);
                if (senderStage->GetLoadRules() != d.savedLoadRules)
                    d.parent->markStateDirty();
            }
            if (batch.entries.isEmpty())
                return;

            if (!d.parent->d.stateTrackingBlocked.load() && d.parent->d.stateTrackingReady.load()
                && (!notice.GetChangedInfoOnlyPaths().empty() || !notice.GetResyncedPaths().empty()))
                d.parent->d.stateDocumentEstablished.store(true);

            bool queueDispatch = false;
            {
                QMutexLocker locker(&d.pendingMutex);
                d.pending.entries.append(batch.entries);
                if (!d.dispatchQueued) {
                    d.dispatchQueued = true;
                    queueDispatch = true;
                }
            }

            if (!queueDispatch || !d.parent->d.session)
                return;

            QMetaObject::invokeMethod(
                d.parent->d.session, [this]() { dispatchPending(); }, Qt::QueuedConnection);
        }
        void layerMutingChanged(const UsdNotice::LayerMutingChanged& notice, const UsdStageWeakPtr& sender)
        {
            if (d.suppress.load())
                return;

            const UsdStageRefPtr senderStage = sender;
            if (!d.stage || !senderStage || d.stage != senderStage || !d.parent->d.session)
                return;

            QStringList muted;
            QStringList unmuted;
            for (const std::string& identifier : notice.GetMutedLayers())
                muted.append(QString::fromStdString(identifier));
            for (const std::string& identifier : notice.GetUnmutedLayers())
                unmuted.append(QString::fromStdString(identifier));

            if (!muted.isEmpty() || !unmuted.isEmpty())
                d.parent->markStateDirty();

            Session* session = d.parent->d.session;
            const UsdStageRefPtr sourceStage = sender;
            QMetaObject::invokeMethod(
                session,
                [session, sourceStage, muted, unmuted]() {
                    if (session && session->stage() == sourceStage)
                        Q_EMIT session->layerMutingChanged(muted, unmuted);
                },
                Qt::QueuedConnection);
        }
        void rememberLoadRules(const UsdStageLoadRules& rules)
        {
            QMutexLocker locker(&d.loadRulesMutex);
            d.savedLoadRules = rules;
        }
        void blockSignals(bool block) { d.suppress.store(block); }
        bool signalsBlocked() const { return d.suppress.load(); }
        struct Data {
            std::atomic<bool> suppress { false };
            TfNotice::Key objectsKey;
            TfNotice::Key layerMutingKey;
            SessionPrivate* parent = nullptr;
            UsdStageRefPtr stage;
            QMutex pendingMutex;
            QMutex loadRulesMutex;
            UsdStageLoadRules savedLoadRules;
            NoticeBatch pending;
            bool dispatchQueued = false;
        };
        Data d;
    };
    class StageBlocker {
    public:
        explicit StageBlocker(StageWatcher* w)
            : watcher(w)
        {
            if (watcher)
                watcher->blockSignals(true);
        }
        ~StageBlocker()
        {
            if (watcher)
                watcher->blockSignals(false);
        }

    private:
        StageWatcher* watcher = nullptr;
    };
    class StateTrackingBlocker {
    public:
        explicit StateTrackingBlocker(std::atomic<bool>& flag)
            : flag(flag)
            , previous(flag.exchange(true))
        {}
        ~StateTrackingBlocker() { flag.store(previous); }

    private:
        std::atomic<bool>& flag;
        bool previous;
    };
    struct Data {
        UsdStageRefPtr stage;
        UsdStageRefPtr auxiliary;
        Session::LoadPolicy loadPolicy = Session::LoadPolicy::All;
        Session::PrimsUpdate primsUpdate = Session::PrimsUpdate::Immediate;
        Session::StageStatus stageStatus = Session::StageStatus::Closed;
        Session::StageUp publishedStageUp = Session::StageUp::Z;
        bool preserveState = true;
        NoticeBatch pendingNotices;
        QString filename;
        QString changeName;
        size_t changeDepth = 0;
        size_t expectedChanges = 0;
        size_t completedChanges = 0;
        std::atomic<bool> changeCancelled { false };
        std::atomic<bool> sessionStateDirty { false };
        std::atomic<bool> stateTrackingBlocked { false };
        std::atomic<bool> stateTrackingReady { false };
        std::atomic<bool> stateDocumentEstablished { false };
        std::atomic<quint64> stateRevision { 0 };
        QHash<QString, QColor> stateColors;
        // Muting releases the stage's layer references, but edit permissions
        // live on the layer object and must survive until it is unmuted.
        QHash<QString, SdfLayerRefPtr> stateLockedLayers;
        GfBBox3d bbox;
        std::atomic<bool> bboxDirty { true };
        QList<SdfPath> mask;
        mutable QReadWriteLock stageLock;
        mutable QReadWriteLock auxiliaryLock;
        QScopedPointer<CommandStack> commandStack;
        QScopedPointer<SelectionList> selectionList;
        QScopedPointer<ViewState> viewState;
        QScopedPointer<StageWatcher> stageWatcher;
        QPointer<Session> session;
    };
    Data d;
};

SessionPrivate::SessionPrivate() { d.stageWatcher.reset(new StageWatcher(this)); }
SessionPrivate::~SessionPrivate() = default;

void
SessionPrivate::init()
{
    qRegisterMetaType<NoticeEntry>("stageviz::NoticeEntry");
    qRegisterMetaType<NoticeBatch>("stageviz::NoticeBatch");
    d.commandStack.reset(new CommandStack());
    d.selectionList.reset(new SelectionList());
    d.viewState.reset(new ViewState());
    QObject::connect(d.viewState->viewCamera(), &ViewCamera::cameraChanged, d.session, [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::cameraPathChanged, d.session, [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::backgroundColorChanged, d.session, [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::gridColorChanged, d.session, [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::gridEnabledChanged, d.session, [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::materialModeChanged, d.session, [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::overrideMaterialChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::defaultCameraLightEnabledChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::defaultDomeLightEnabledChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::domeLightTextureChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::domeLightCameraVisibilityChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::sceneLightsEnabledChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::purposesChanged, d.session, [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::iprMaterialPurposeChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::sceneMaterialsEnabledChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::doubleSidedModeChanged, d.session, [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::renderModeChanged, d.session, [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::complexityLevelChanged, d.session, [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::colorManagementChanged, d.session, [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::rendererAovChanged, d.session, [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::sceneStatsEnabledChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::performanceStatsEnabledChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::cameraAxisEnabledChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::renderingSpaceVisibleChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::viewTransformVisibleChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::cameraNameEnabledChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::cameraFilmbackLensEnabledChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::cameraExposureEnabledChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::ambientOcclusionEnabledChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::ambientOcclusionContactAmountChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::ambientOcclusionContactRadiusChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::ambientOcclusionBroadAmountChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::ambientOcclusionBroadRadiusChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::ambientOcclusionNormalBiasChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::ambientOcclusionFalloffChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::ambientOcclusionContrastChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::ambientOcclusionEdgeSharpnessChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::ambientOcclusionBlurEnabledChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::ambientOcclusionBlurRadiusChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::ambientOcclusionQualityChanged, d.session,
                     [this]() { markStateDirty(); });
    QObject::connect(d.viewState.data(), &ViewState::ambientOcclusionDebugModeChanged, d.session,
                     [this]() { markStateDirty(); });
    d.auxiliary = UsdStage::CreateInMemory("stageviz_auxiliary.usda");
}

void
SessionPrivate::initStage()
{
    PerfScope perfScope("session.init_stage");
    UsdStageRefPtr stage;
    const GfBBox3d bbox = boundingBox();
    Session::StageUp up = Session::StageUp::Z;
    {
        READ_LOCKER(locker, &d.stageLock, "stageLock");
        stage = d.stage;
        if (stage) {
            const TfToken upAxis = UsdGeomGetStageUpAxis(stage);
            up = (upAxis == UsdGeomTokens->y) ? Session::StageUp::Y : Session::StageUp::Z;
        }
    }
    {
        WRITE_LOCKER(locker, &d.stageLock, "stageLock");
        d.stageStatus = Session::StageStatus::Loaded;
        d.bbox = bbox;
        d.pendingNotices.entries.clear();
    }
    if (d.viewState && d.viewState->viewCamera()) {
        ViewCamera* camera = d.viewState->viewCamera();
        camera->setBoundingBox(bbox);
        camera->setCameraUp(up == Session::StageUp::Y ? ViewCamera::Y : ViewCamera::Z);
        camera->resetView();
    }
    d.stageWatcher->watch(stage);
    d.stateTrackingReady.store(true);
}

void
SessionPrivate::beginProgressBlock(const QString& name, size_t count)
{
    d.changeCancelled.store(false);
    d.changeName = name;
    d.changeDepth++;
    if (d.changeDepth == 1) {
        d.expectedChanges = count;
        d.completedChanges = 0;
        Q_EMIT d.session->progressBlockChanged(name, Session::ProgressMode::Running);
    }
}

void
SessionPrivate::updateProgressNotify(const Session::Notify& notify, size_t completed)
{
    d.completedChanges = completed;
    Q_EMIT d.session->progressNotifyChanged(notify, completed, d.expectedChanges);
}

void
SessionPrivate::cancelProgressBlock()
{
    d.changeCancelled.store(true);
}

void
SessionPrivate::endProgressBlock()
{
    if (d.changeDepth == 0)
        return;
    d.changeDepth--;
    if (d.changeDepth > 0)
        return;
    const bool cancelled = d.changeCancelled.load();
    d.changeCancelled.store(false);
    Q_EMIT d.session->progressBlockChanged(d.changeName, Session::ProgressMode::Idle);
    d.changeName.clear();
    if (cancelled) {
        d.pendingNotices.entries.clear();
        if (d.stageWatcher)
            d.stageWatcher->takePending();
        return;
    }
    flushPrims();
}

bool
SessionPrivate::isProgressBlockCancelled() const
{
    return d.changeCancelled.load();
}

bool
SessionPrivate::newStage(Session::LoadPolicy policy)
{
    StateTrackingBlocker stateBlocker(d.stateTrackingBlocked);
    if (!close())
        return false;
    beginProgressBlock("New stage", 1);
    QList<SdfPath> mask;
    bool created = false;
    {
        WRITE_LOCKER(locker, &d.stageLock, "stageLock");
        StageBlocker blocker(d.stageWatcher.data());
        d.stageWatcher->init();
        UsdStageRefPtr stage = UsdStage::CreateInMemory("Untitled.usd");
        if (!stage) {
            endProgressBlock();
            return false;
        }
        d.stage = stage;
        d.stage->SetLoadRules(policy == Session::LoadPolicy::All ? UsdStageLoadRules::LoadAll()
                                                                 : UsdStageLoadRules::LoadNone());
        d.stage->SetEditTarget(UsdEditTarget(d.stage->GetRootLayer()));
        UsdGeomSetStageMetersPerUnit(d.stage, UsdGeomLinearUnits::millimeters);
        UsdGeomSetStageUpAxis(d.stage, UsdGeomTokens->z);
        UsdGeomXform root = UsdGeomXform::Define(d.stage, SdfPath("/World"));
        d.stage->SetDefaultPrim(root.GetPrim());
        d.filename.clear();
        d.loadPolicy = policy;
        d.mask.clear();
        d.pendingNotices.entries.clear();
        d.bboxDirty.store(true);
        mask = d.mask;
        created = true;
    }
    d.commandStack->clear();
    d.selectionList->clear();
    if (created)
        initStage();
    endProgressBlock();
    setMask(mask);
    updateStage();
    return true;
}

bool
SessionPrivate::loadFromFile(const QString& filename, Session::LoadPolicy policy, bool interactive)
{
    StateTrackingBlocker stateBlocker(d.stateTrackingBlocked);
    PerfScope perfScope("session.load_file");
    const QString absFilename = fileformats::absoluteIdentifier(filename);
    if (!fileformats::isRemoteIdentifier(absFilename) && QFileInfo(absFilename).isDir()) {
        d.session->notifyStatus(Session::Notify::Status::Error,
                                QString("Input path is a directory: %1").arg(absFilename));
        return false;
    }
    const bool imported = !fileformats::isNative(filename);
    UsdStageRefPtr openedStage;
    try {
        if (imported) {
            openedStage = fileformats::read(filename, interactive);
        }
        else {
            const std::string identifier = QStringToString(absFilename);
            if (SdfLayerHandle existingLayer = SdfLayer::Find(identifier))
                existingLayer->Reload(true);
            openedStage = UsdStage::Open(identifier,
                                         policy == Session::LoadPolicy::All ? UsdStage::LoadAll : UsdStage::LoadNone);
        }
    } catch (const std::exception& error) {
        qWarning().noquote() << "[File formats]" << error.what();
        d.session->notifyStatus(Session::Notify::Status::Error, "File conversion failed",
                                QString::fromUtf8(error.what()));
        return false;
    }
    if (!openedStage)
        return false;
    if (!close())
        return false;
    QList<SdfPath> mask;
    bool loaded = false;
    bool preserveState = false;
    QString stateFilename;
    {
        WRITE_LOCKER(locker, &d.stageLock, "stageLock");
        StageBlocker blocker(d.stageWatcher.data());
        d.stageWatcher->init();
        d.stage = openedStage;
        d.loadPolicy = policy;
        d.mask.clear();
        d.pendingNotices.entries.clear();
        d.bboxDirty.store(true);
        if (d.stage) {
            d.stage->SetEditTarget(UsdEditTarget(d.stage->GetRootLayer()));
            d.filename = imported ? QString() : absFilename;
            d.stateDocumentEstablished.store(true);
            loaded = true;
            preserveState = d.preserveState && !imported && !fileformats::isRemoteIdentifier(d.filename);
            stateFilename = preserveState ? d.filename + ".session" : QString();
        }
        mask = d.mask;
    }
    if (!loaded) {
        newStage(policy);
        return false;
    }
    d.commandStack->clear();
    d.selectionList->clear();
    const bool hasStateFile = preserveState && QFileInfo::exists(stateFilename);
    initStage();
    if (hasStateFile && !loadState(stateFilename)) {
        qWarning() << "[Session] could not restore session state from:" << stateFilename;
        // Optional view state must never prevent opening a valid USD stage.
        QMetaObject::invokeMethod(
            d.session,
            [session = d.session, stateFilename]() {
                if (session)
                    session->notifyStatus(
                        Session::Notify::Status::Warning,
                        QString("Opened stage, but could not restore session state: %1").arg(stateFilename));
            },
            Qt::QueuedConnection);
    }
    else if (!hasStateFile) {}
    setMask(mask);
    updateStage();
    return true;
}

bool
SessionPrivate::exportLayer(const SdfLayerHandle& layer, const QString& filename, QString& error)
{
    if (!layer || filename.isEmpty() || fileformats::isRemoteIdentifier(filename)) {
        error = QStringLiteral("Missing layer or destination filename");
        return false;
    }

    const QFileInfo destination(filename);
    QTemporaryDir temporary(destination.absolutePath() + "/.stageviz-save-XXXXXX");
    if (!temporary.isValid()) {
        error = QStringLiteral("Cannot create temporary save directory beside %1").arg(filename);
        return false;
    }

    // Build the recovery file as a real file-backed layer using the requested
    // destination extension. This is required for .usdc, whose file format
    // cannot save a USDA-backed anonymous layer as Crate data.
    const QString recoveryPath = temporary.filePath(destination.fileName());
    const SdfLayerRefPtr recoveryLayer = SdfLayer::CreateNew(QStringToString(recoveryPath));
    if (!recoveryLayer) {
        error = QStringLiteral("Cannot create recovery layer %1").arg(recoveryPath);
        return false;
    }
    recoveryLayer->TransferContent(layer);
    if (!recoveryLayer->Save(true)) {
        temporary.setAutoRemove(false);
        error = QStringLiteral("Cannot save recovery layer %1").arg(recoveryPath);
        return false;
    }

    if (!layer->IsAnonymous()
        && QFileInfo(QString::fromStdString(layer->GetRealPath())).absoluteFilePath()
               == destination.absoluteFilePath()) {
        // Save the actual backing layer when the file format already matches.
        // This clears USD's dirty state and keeps its normal save bookkeeping.
        const std::string extension = destination.suffix().toLower().toStdString();
        const bool sameFormat = layer->GetFileFormat()->IsSupportedExtension(extension)
                                || (layer->GetFileFormat()->GetFormatId() == TfToken("usd")
                                    && SdfUsdFileFormat::GetUnderlyingFormatForLayer(*layer) == TfToken(extension));
        if (sameFormat) {
            if (!layer->Save(true)) {
                temporary.setAutoRemove(false);
                error = QStringLiteral("Cannot save layer to %1. Recovery file: %2").arg(filename, recoveryPath);
                return false;
            }
            return true;
        }
    }

    QFile source(recoveryPath);
    QSaveFile output(destination.absoluteFilePath());
    output.setDirectWriteFallback(false);
    auto failed = [&](const QString& reason) {
        output.cancelWriting();
        temporary.setAutoRemove(false);
        error = QStringLiteral("%1. Recovery file: %2").arg(reason, recoveryPath);
        return false;
    };
    if (!source.open(QIODevice::ReadOnly))
        return failed(source.errorString());
    if (!output.open(QIODevice::WriteOnly))
        return failed(output.errorString());

    while (!source.atEnd()) {
        const QByteArray bytes = source.read(1024 * 1024);
        if (source.error() != QFileDevice::NoError)
            return failed(source.errorString());
        if (output.write(bytes) != bytes.size())
            return failed(output.errorString());
    }
    if (!output.commit())
        return failed(output.errorString());
    return true;
}

SdfLayerRefPtr
SessionPrivate::relocatedCopy(const SdfLayerHandle& layer)
{
    if (!layer)
        return {};
    const auto copy = SdfLayer::CreateAnonymous("stageviz-save.usda");
    if (!copy)
        return {};
    copy->TransferContent(layer);
    UsdUtilsModifyAssetPaths(
        copy,
        [&](const std::string& path) {
            if (path.empty() || SdfLayer::IsAnonymousLayerIdentifier(path))
                return path;
            const std::string anchored = SdfComputeAssetPathRelativeToLayer(layer, path);
            // Unresolved relative paths (including texture patterns) must keep
            // their original filesystem anchor as well.
            const QString value = QString::fromStdString(anchored);
            if (!value.contains(':') && QDir::isRelativePath(value)) {
                const QString realPath = QString::fromStdString(layer->GetRealPath());
                const QDir anchor = realPath.isEmpty() ? QDir::current() : QFileInfo(realPath).absoluteDir();
                return anchor.absoluteFilePath(value).toStdString();
            }
            return anchored;
        },
        true);
    return copy;
}

bool
SessionPrivate::saveSublayers(const UsdStageRefPtr& stage, QString& error)
{
    if (!stage)
        return false;
    const auto layers = stage->GetLayerStack(false);
    // Preflight every layer before writing any of them. Anonymous layers
    // need an explicit filename and cannot silently count as saved.
    for (const auto& layer : layers) {
        if (layer == stage->GetRootLayer())
            continue;
        if (layer->IsDirty()
            && (layer->IsAnonymous() || !layer->PermissionToSave()
                || fileformats::isRemoteIdentifier(QString::fromStdString(layer->GetIdentifier())))) {
            error = QStringLiteral("Sublayer needs a writable file before saving: %1")
                        .arg(QString::fromStdString(layer->GetIdentifier()));
            return false;
        }
    }
    for (const auto& layer : layers) {
        if (layer != stage->GetRootLayer() && layer->IsDirty()
            && !exportLayer(layer, QString::fromStdString(layer->GetRealPath()), error))
            return false;
    }
    return true;
}

bool
SessionPrivate::saveLayer(const QString& identifier)
{
    if (identifier.isEmpty())
        return false;

    WRITE_LOCKER(locker, &d.stageLock, "stageLock");
    if (!d.stage)
        return false;

    SdfLayerHandle target;
    for (const SdfLayerHandle& layer : d.stage->GetLayerStack(false)) {
        if (layer && QString::fromStdString(layer->GetIdentifier()) == identifier) {
            target = layer;
            break;
        }
    }

    QString error;
    if (!target) {
        error = QStringLiteral("Layer is not part of the current stage: %1").arg(identifier);
    }
    else if (target->IsAnonymous() || fileformats::isRemoteIdentifier(identifier)) {
        error = QStringLiteral("Layer needs a local Save As destination: %1")
                    .arg(QString::fromStdString(target->GetDisplayName()));
    }
    else if (!target->PermissionToSave()
             && (target != d.stage->GetRootLayer() || target->IsDirty()
                 || !QFileInfo::exists(QString::fromStdString(target->GetRealPath())))) {
        error = QStringLiteral("Layer is not writable: %1").arg(QString::fromStdString(target->GetRealPath()));
    }
    else {
        const QString filename = QString::fromStdString(target->GetRealPath());
        if (filename.isEmpty())
            error = QStringLiteral("Layer has no file path: %1").arg(identifier);
        else if (target == d.stage->GetRootLayer()) {
            locker.unlock();
            return saveToFile(filename, false);
        }
        else if (exportLayer(target, filename, error))
            return true;
    }

    QMetaObject::invokeMethod(
        d.session,
        [session = d.session, error]() {
            if (session)
                session->notifyStatus(Session::Notify::Status::Error, error);
        },
        Qt::QueuedConnection);
    return false;
}

// Identifier changes keep the existing file-format object and resolver context.
// Restrict reuse to native readers and contexts whose meaning stays unchanged.
bool
SessionPrivate::saveResolverContextCompatible(const UsdStageRefPtr& stage, const QString& filename) const
{
    if (!dynamic_cast<ArDefaultResolver*>(&ArGetUnderlyingResolver()))
        return false;
    const auto& original = stage->GetPathResolverContext();
    const auto* defaults = original.Get<ArDefaultResolverContext>();
    if (!original.IsEmpty() && (!defaults || original != ArResolverContext(*defaults)))
        return false;
    const auto destination = ArGetResolver().CreateDefaultContextForAsset(filename.toStdString());
    if (original == destination)
        return true;

    PerfScope scope("session.save_asset_equivalence");
    // Inspect native layer values without copying or authoring layers. Work
    // scales with layer fields and unique asset paths, not a time budget.
    for (const auto& layer : stage->GetUsedLayers()) {
        if (layer == stage->GetRootLayer() || layer->IsEmpty())
            continue;

        const auto format = layer->GetFileFormat()->GetFormatId();
        if (!layer->GetFileFormatArguments().empty()
            || (format != TfToken("usd") && format != TfToken("usda") && format != TfToken("usdc"))
            || (layer->IsAnonymous() && layer != stage->GetSessionLayer())
            || fileformats::isRemoteIdentifier(QString::fromStdString(layer->GetIdentifier())))
            return false;

        bool compatible = true;
        std::set<std::string> checked;
        const auto resolve = [&](const ArResolverContext& context, const std::string& path) {
            ArResolverContextBinder binder(context);
            const auto anchored = SdfComputeAssetPathRelativeToLayer(layer, path);
            return std::make_pair(anchored, ArGetResolver().Resolve(anchored).GetPathString());
        };
        const auto checkPath = [&](const std::string& path) {
            if (!compatible || path.empty() || !checked.insert(path).second
                || SdfLayer::IsAnonymousLayerIdentifier(path))
                return;

            if (fileformats::isRemoteIdentifier(QString::fromStdString(path))) {
                compatible = false;
                return;
            }
            // Absolute paths are independent of default resolver search
            // contexts. Layer-relative paths may become absolute on anchoring.
            if (!ArGetResolver().IsContextDependentPath(path))
                return;

            std::string anchored;
            {
                ArResolverContextBinder binder(original);
                anchored = SdfComputeAssetPathRelativeToLayer(layer, path);
            }
            if (ArGetResolver().IsContextDependentPath(anchored)
                && resolve(original, path) != resolve(destination, path))
                compatible = false;
        };
        for (const auto& path : layer->GetCompositionAssetDependencies())
            checkPath(path);

        std::function<void(const VtValue&)> checkValue;
        checkValue = [&](const VtValue& value) {
            if (!compatible)
                return;
            if (value.IsHolding<SdfAssetPath>())
                checkPath(value.UncheckedGet<SdfAssetPath>().GetAssetPath());
            else if (value.IsHolding<VtArray<SdfAssetPath>>()) {
                for (const auto& path : value.UncheckedGet<VtArray<SdfAssetPath>>())
                    checkPath(path.GetAssetPath());
            }
            else if (value.IsHolding<VtDictionary>()) {
                for (const auto& entry : value.UncheckedGet<VtDictionary>())
                    checkValue(entry.second);
            }
            else if (value.IsHolding<SdfTimeSampleMap>()) {
                for (const auto& entry : value.UncheckedGet<SdfTimeSampleMap>())
                    checkValue(entry.second);
            }
        };
        layer->Traverse(SdfPath::AbsoluteRootPath(), [&](const SdfPath& path) {
            if (!compatible)
                return;
            for (const auto& field : layer->ListFields(path))
                checkValue(layer->GetField(path, field));
        });
        if (!compatible)
            return false;
    }
    return true;
}

bool
SessionPrivate::canRetargetStage(const UsdStageRefPtr& stage, const QString& filename) const
{
    const auto root = stage->GetRootLayer();
    const auto format = root->GetFileFormat()->GetFormatId();
    const auto extension = QFileInfo(filename).suffix().toLower().toStdString();
    if (!root->PermissionToEdit() || (!root->IsAnonymous() && !root->PermissionToSave())
        || !root->GetFileFormatArguments().empty() || (extension != "usd" && extension != "usda" && extension != "usdc")
        || (format != TfToken("usd") && format != TfToken(extension)))
        return false;
    if (fileformats::isRemoteIdentifier(QString::fromStdString(root->GetIdentifier()))
        || !dynamic_cast<ArDefaultResolver*>(&ArGetUnderlyingResolver()))
        return false;
    const auto& context = stage->GetPathResolverContext();
    const auto destination = ArGetResolver().CreateDefaultContextForAsset(filename.toStdString());
    if (context == destination)
        return true;
    // A stage cannot replace its resolver context. Retain the default
    // context only for a self-contained root with no latent composition arcs.
    return context == ArGetResolver().CreateDefaultContext() && stage->GetUsedLayers().size() <= 2
           && stage->GetSessionLayer()->IsEmpty() && root->GetCompositionAssetDependencies().empty();
}

bool
SessionPrivate::saveToFile(const QString& filename, bool saveSublayersFirst)
{
    if (filename.isEmpty() || fileformats::isRemoteIdentifier(filename))
        return false;

    QString stageFilename;
    bool preserveState = false;
    bool stageRetargeted = false;

    {
        WRITE_LOCKER(locker, &d.stageLock, "stageLock");
        try {
            if (!d.stage)
                return false;

            const UsdStageRefPtr oldStage = d.stage;
            const SdfLayerHandle rootLayer = oldStage->GetRootLayer();
            if (!rootLayer)
                return false;

            stageFilename = QFileInfo(filename).absoluteFilePath();
            preserveState = d.preserveState;
            const bool retarget = rootLayer->IsAnonymous() || d.filename != stageFilename;

            const bool writesRoot = retarget || rootLayer->IsDirty() || !QFileInfo::exists(stageFilename);
            if (!retarget && writesRoot && !rootLayer->PermissionToSave())
                return false;

            if (retarget) {
                const SdfLayerHandle existing = SdfLayer::Find(QStringToString(stageFilename));
                if (existing && existing != rootLayer)
                    return false;
            }

            QString error;
            if (saveSublayersFirst && !saveSublayers(oldStage, error)) {
                QMetaObject::invokeMethod(
                    d.session,
                    [session = d.session, error]() {
                        if (session)
                            session->notifyStatus(Session::Notify::Status::Error, error);
                    },
                    Qt::QueuedConnection);
                return false;
            }

            if (!retarget) {
                if (writesRoot && !exportLayer(rootLayer, stageFilename, error)) {
                    QMetaObject::invokeMethod(
                        d.session,
                        [session = d.session, error]() {
                            if (session)
                                session->notifyStatus(Session::Notify::Status::Error, error);
                        },
                        Qt::QueuedConnection);
                    return false;
                }
                d.filename = stageFilename;
                d.stateDocumentEstablished.store(true);
            }
            else {
                ArResolverContextBinder resolverContext(oldStage->GetPathResolverContext());
                const SdfLayerRefPtr relocated = relocatedCopy(rootLayer);
                if (!relocated)
                    return false;

                if (!exportLayer(relocated, stageFilename, error)) {
                    QMetaObject::invokeMethod(
                        d.session,
                        [session = d.session, error]() {
                            if (session)
                                session->notifyStatus(Session::Notify::Status::Error, error);
                        },
                        Qt::QueuedConnection);
                    return false;
                }

                const bool retainStage = canRetargetStage(oldStage, stageFilename);
                const auto sourceFormat = rootLayer->GetFileFormat()->GetFormatId();
                const QString extension = QFileInfo(stageFilename).suffix().toLower();
                const bool native = (sourceFormat == TfToken("usd") || sourceFormat == TfToken("usda")
                                     || sourceFormat == TfToken("usdc"))
                                    && (extension == "usd" || extension == "usda" || extension == "usdc")
                                    && rootLayer->GetFileFormatArguments().empty();
                const bool preserveRendering
                    = QThread::currentThread() == d.session->thread()
                      && (retainStage || (native && saveResolverContextCompatible(oldStage, stageFilename)));
                bool equivalent = false;
                if (preserveRendering)
                    Q_EMIT d.session->stageRetargeting(oldStage, true, true);
                auto finishRetarget = qScopeGuard([&]() {
                    if (preserveRendering)
                        Q_EMIT d.session->stageRetargeting(d.stage, false, equivalent);
                });
                bool retained = false;
                if (retainStage) {
                    StageBlocker blocker(d.stageWatcher.data());
                    const std::string originalIdentifier = rootLayer->GetIdentifier();
                    // Reload is essential: a Crate backend must release offsets into
                    // its old backing file before the next save. A generic USD root
                    // can also switch between the native ASCII and Crate readers.
                    SdfChangeBlock changes;
                    rootLayer->SetIdentifier(QStringToString(stageFilename));
                    retained = rootLayer->GetIdentifier() == QStringToString(stageFilename) && rootLayer->Reload(true);
                    if (!retained)
                        rootLayer->SetIdentifier(originalIdentifier);
                }
                if (!retained) {
                    // A USD stage cannot change its root layer object in place, and a
                    // USDA-backed anonymous layer cannot be converted into a Crate-backed
                    // layer merely by changing its identifier. Reopen the successfully
                    // written file and replace the live stage while preserving session
                    // opinions, load rules, muted layers, and the active local edit layer.
                    const UsdStageLoadRules loadRules = oldStage->GetLoadRules();
                    const std::vector<std::string> mutedLayers = oldStage->GetMutedLayers();
                    const SdfLayerHandle oldEditLayer = oldStage->GetEditTarget().GetLayer();
                    const bool editWasRoot = oldEditLayer == rootLayer;
                    const std::string editIdentifier = oldEditLayer ? oldEditLayer->GetIdentifier() : std::string();

                    const SdfLayerRefPtr sessionLayer = SdfLayer::CreateAnonymous("stageviz-session.usda");
                    if (!sessionLayer)
                        return false;
                    sessionLayer->TransferContent(oldStage->GetSessionLayer());

                    const SdfLayerRefPtr newRoot = SdfLayer::FindOrOpen(QStringToString(stageFilename));
                    if (!newRoot)
                        return false;

                    UsdStageRefPtr replacement
                        = UsdStage::Open(newRoot, sessionLayer,
                                         ArGetResolver().CreateDefaultContextForAsset(stageFilename.toStdString()),
                                         UsdStage::LoadNone);
                    if (!replacement)
                        return false;

                    replacement->SetLoadRules(loadRules);
                    if (!mutedLayers.empty())
                        replacement->MuteAndUnmuteLayers(mutedLayers, {});

                    SdfLayerHandle replacementEditLayer;
                    if (editWasRoot) {
                        replacementEditLayer = replacement->GetRootLayer();
                    }
                    else if (!editIdentifier.empty()) {
                        for (const SdfLayerHandle& layer : replacement->GetLayerStack(false)) {
                            if (layer && layer->GetIdentifier() == editIdentifier) {
                                replacementEditLayer = layer;
                                break;
                            }
                        }
                    }

                    if (!replacementEditLayer)
                        replacementEditLayer = replacement->GetRootLayer();

                    replacement->SetEditTarget(replacement->GetEditTargetForLocalLayer(replacementEditLayer));

                    d.stageWatcher->init();
                    d.stage = replacement;
                    d.stageWatcher->watch(d.stage);
                }
                d.filename = stageFilename;
                d.stateDocumentEstablished.store(true);
                d.pendingNotices.entries.clear();
                stageRetargeted = true;
                equivalent = true;
            }
        } catch (const std::exception&) {
            return false;
        }
    }

    if (stageRetargeted) {
        d.bboxDirty.store(true);
        boundingBox();
        updateStage(true);
    }

    if (preserveState) {
        const QString stateFilename = QFileInfo(stageFilename + ".session").absoluteFilePath();
        if (!saveState(stateFilename)) {
            qWarning() << "[Session] failed to save preserve-state sidecar:" << stateFilename;
            return false;
        }
    }
    return true;
}

bool
SessionPrivate::saveLayerAs(const QString& identifier, const QString& filename)
{
    if (identifier.isEmpty() || filename.isEmpty() || fileformats::isRemoteIdentifier(filename))
        return false;

    SdfLayerHandle target;
    SdfLayerHandle root;
    {
        READ_LOCKER(locker, &d.stageLock, "stageLock");
        if (!d.stage)
            return false;
        root = d.stage->GetRootLayer();
        for (const SdfLayerHandle& layer : d.stage->GetLayerStack(false)) {
            if (layer && QString::fromStdString(layer->GetIdentifier()) == identifier) {
                target = layer;
                break;
            }
        }
    }

    if (!target)
        return false;
    if (target == root)
        return saveToFile(filename, false);

    QString error;
    const QString destination = QFileInfo(filename).absoluteFilePath();
    if (!target->PermissionToEdit())
        error = QStringLiteral("Layer is locked and cannot be retargeted: %1")
                    .arg(QString::fromStdString(target->GetDisplayName()));
    else if (!target->IsAnonymous()
             && QFileInfo(QString::fromStdString(target->GetRealPath())).absoluteFilePath() == destination)
        return saveLayer(identifier);
    else if (SdfLayer::Find(QStringToString(destination)))
        error = QStringLiteral("A USD layer is already open for the destination: %1").arg(destination);

    SdfLayerRefPtr relocated;
    if (error.isEmpty()) {
        relocated = relocatedCopy(target);
        if (!relocated)
            error = QStringLiteral("Could not prepare layer for saving: %1").arg(identifier);
        else if (!exportLayer(relocated, destination, error)) {
            // exportLayer owns the destination write and reports a recoverable
            // error; no live stage state has been changed yet.
        }
    }

    SdfLayerHandle changedEditLayer;
    if (error.isEmpty()) {
        WRITE_LOCKER(locker, &d.stageLock, "stageLock");
        const auto currentLayers = d.stage ? d.stage->GetLayerStack(false) : std::vector<SdfLayerHandle>();
        if (!d.stage || std::find(currentLayers.begin(), currentLayers.end(), target) == currentLayers.end()) {
            error = QStringLiteral("Layer changed while Save Layer As was in progress");
        }
        else {
            const SdfLayerHandle activeEditLayer = d.stage->GetEditTarget().GetLayer();
            const std::string targetIdentifier = target->GetIdentifier();
            const bool wasEditTarget = activeEditLayer
                                       && (activeEditLayer == target
                                           || activeEditLayer->GetIdentifier() == targetIdentifier);
            struct ParentState {
                SdfLayerHandle layer;
                std::vector<std::string> paths;
                std::vector<std::string> updated;
            };
            std::vector<ParentState> parents;
            bool referenced = false;
            for (const SdfLayerHandle& parent : d.stage->GetLayerStack(false)) {
                if (!parent)
                    continue;
                const std::vector<std::string> paths = parent->GetSubLayerPaths();
                std::vector<std::string> updated = paths;
                bool changed = false;
                for (size_t i = 0; i < paths.size(); ++i) {
                    if (SdfLayer::FindRelativeToLayer(parent, paths[i]) == target) {
                        referenced = true;
                        if (!parent->PermissionToEdit()) {
                            error = QStringLiteral("Parent layer is not editable: %1")
                                        .arg(QString::fromStdString(parent->GetDisplayName()));
                            break;
                        }
                        updated[i] = stage::compositionAssetPath(parent, destination);
                        changed = true;
                    }
                }
                if (!error.isEmpty())
                    break;
                if (changed)
                    parents.push_back({ parent, paths, updated });
            }
            if (error.isEmpty() && !referenced)
                error = QStringLiteral("Layer is not referenced by a parent in the current stage");

            if (error.isEmpty()) {
                for (const ParentState& parent : parents)
                    parent.layer->SetSubLayerPaths(parent.updated);

                SdfLayerHandle savedLayer;
                for (const SdfLayerHandle& layer : d.stage->GetLayerStack(false)) {
                    if (layer && QString::fromStdString(layer->GetIdentifier()) == destination) {
                        savedLayer = layer;
                        break;
                    }
                }

                if (!savedLayer) {
                    for (const ParentState& parent : parents)
                        parent.layer->SetSubLayerPaths(parent.paths);
                    error = QStringLiteral("Saved layer %1 was not composed into the current stage").arg(destination);
                }
                else if (wasEditTarget) {
                    const UsdEditTarget editTarget = d.stage->GetEditTargetForLocalLayer(savedLayer);
                    if (!editTarget.GetLayer()) {
                        for (const ParentState& parent : parents)
                            parent.layer->SetSubLayerPaths(parent.paths);
                        error = QStringLiteral("Could not retarget the edit layer after saving to %1").arg(destination);
                    }
                    else {
                        d.stage->SetEditTarget(editTarget);
                        changedEditLayer = editTarget.GetLayer();
                    }
                }
            }
        }
    }

    if (!error.isEmpty()) {
        QMetaObject::invokeMethod(
            d.session,
            [session = d.session, error]() {
                if (session)
                    session->notifyStatus(Session::Notify::Status::Error, error);
            },
            Qt::QueuedConnection);
        return false;
    }
    {
        WRITE_LOCKER(locker, &d.stageLock, "stageLock");
        if (d.stateColors.contains(identifier))
            d.stateColors.insert(QFileInfo(filename).absoluteFilePath(), d.stateColors.take(identifier));
    }
    Q_EMIT d.session->colorsChanged();
    if (changedEditLayer)
        Q_EMIT d.session->editLayerChanged(changedEditLayer);
    return true;
}

bool
SessionPrivate::copyLayerToFile(const QString& identifier, const QString& filename)
{
    if (identifier.isEmpty() || filename.isEmpty() || fileformats::isRemoteIdentifier(filename))
        return false;

    SdfLayerHandle target;
    {
        READ_LOCKER(locker, &d.stageLock, "stageLock");
        if (!d.stage)
            return false;
        for (const SdfLayerHandle& layer : d.stage->GetLayerStack(false)) {
            if (layer && QString::fromStdString(layer->GetIdentifier()) == identifier) {
                target = layer;
                break;
            }
        }
    }

    QString error;
    const QString destination = QFileInfo(filename).absoluteFilePath();
    if (!target)
        error = QStringLiteral("Layer is not part of the current stage: %1").arg(identifier);
    else if (SdfLayer::Find(QStringToString(destination)))
        error = QStringLiteral("A USD layer is already open for the destination: %1").arg(destination);
    else {
        const SdfLayerRefPtr copy = relocatedCopy(target);
        if (!copy)
            error = QStringLiteral("Could not prepare layer copy: %1").arg(identifier);
        else
            exportLayer(copy, destination, error);
    }

    if (!error.isEmpty()) {
        QMetaObject::invokeMethod(
            d.session,
            [session = d.session, error]() {
                if (session)
                    session->notifyStatus(Session::Notify::Status::Error, error);
            },
            Qt::QueuedConnection);
        return false;
    }
    return true;
}

bool
SessionPrivate::copyToFile(const QString& filename)
{
    if (filename.isEmpty() || fileformats::isRemoteIdentifier(filename))
        return false;
    QString stageFilename;
    bool preserveState = false;
    {
        READ_LOCKER(locker, &d.stageLock, "stageLock");
        try {
            if (!d.stage)
                return false;

            const SdfLayerHandle rootLayer = d.stage->GetRootLayer();
            if (!rootLayer)
                return false;

            stageFilename = QFileInfo(filename).absoluteFilePath();
            QString error;
            if (!exportLayer(relocatedCopy(rootLayer), stageFilename, error))
                return false;

            preserveState = d.preserveState;
        } catch (const std::exception&) {
            return false;
        }
    }
    if (preserveState) {
        const QString stateFilename = QFileInfo(stageFilename + ".session").absoluteFilePath();
        if (!saveState(stateFilename, false, stageFilename))
            return false;
    }
    return true;
}

UsdStageRefPtr
SessionPrivate::snapshotPaths(const QList<SdfPath>& paths) const
{
    READ_LOCKER(locker, &d.stageLock, "stageLock");
    if (!d.stage)
        return {};

    UsdStagePopulationMask mask;
    const QList<SdfPath> roots = path::topLevelPaths(paths);
    for (const SdfPath& path : roots)
        mask.Add(path);

    if (mask.GetPaths().empty())
        return {};

    UsdStageRefPtr maskedStage = UsdStage::OpenMasked(d.stage->GetRootLayer(), d.stage->GetSessionLayer(),
                                                      d.stage->GetPathResolverContext(), mask, UsdStage::LoadNone);
    if (!maskedStage)
        return {};

    maskedStage->MuteAndUnmuteLayers(d.stage->GetMutedLayers(), {});
    maskedStage->SetLoadRules(d.stage->GetLoadRules());
    // Dependencies such as material bindings may be authored on instance proxy
    // children, which the default traversal does not visit.
    maskedStage->ExpandPopulationMask(UsdTraverseInstanceProxies());
    const SdfLayerRefPtr flattened = maskedStage->Flatten();
    if (!flattened)
        return {};

    // USD preserves stage metadata when flattening a population mask. Remove
    // references to omitted roots on the export layer, never the source layer.
    const SdfPath defaultPrim = flattened->GetDefaultPrimAsPath();
    if (flattened->HasDefaultPrim() && (defaultPrim.IsEmpty() || !flattened->GetPrimAtPath(defaultPrim)))
        flattened->ClearDefaultPrim();

    const auto originalOrder = flattened->GetRootPrimOrder();
    TfTokenVector order;
    order.reserve(originalOrder.size());
    for (const TfToken& name : originalOrder) {
        if (SdfPath::IsValidIdentifier(name.GetString())
            && flattened->GetPrimAtPath(SdfPath::AbsoluteRootPath().AppendChild(name)))
            order.push_back(name);
    }
    if (order.size() != originalOrder.size())
        flattened->SetRootPrimOrder(order);

    return UsdStage::Open(flattened, d.stage->GetPathResolverContext());
}

bool
SessionPrivate::loadState(const QString& filename)
{
    StateTrackingBlocker stateBlocker(d.stateTrackingBlocked);
    const QString stateFilename = QFileInfo(filename).absoluteFilePath();
    QFile file(stateFilename);
    if (!file.exists()) {
        return true;
    }

    if (!file.open(QIODevice::ReadOnly)) {
        qWarning() << "[Session] cannot read session state:" << stateFilename << file.errorString();
        return false;
    }

    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject()) {
        qWarning() << "[Session] session state is not a JSON object:" << stateFilename;
        return false;
    }

    const QJsonObject root = doc.object();
    const QJsonObject cameraObject = root.value("viewCamera").toObject();
    const QJsonObject viewStateObject = root.value("viewState").toObject();
    const QJsonArray payloads = root.value("loadedPayloads").toArray();
    QHash<QString, QColor> layerColors;
    if (root.contains("layerColors")) {
        if (!root.value("layerColors").isObject())
            return false;
        const QJsonObject colors = root.value("layerColors").toObject();
        for (auto it = colors.begin(); it != colors.end(); ++it) {
            const QColor color(it.value().toString());
            if (it.key().isEmpty() || !it.value().isString() || !color.isValid())
                return false;
            layerColors.insert(it.key(), color);
        }
    }

    QStringList mutedLayerIdentifiers;
    if (root.contains("mutedLayers")) {
        if (!root.value("mutedLayers").isArray()) {
            qWarning() << "[Session] mutedLayers is not an array in:" << stateFilename;
            return false;
        }
        QSet<QString> seenIdentifiers;
        for (const QJsonValue& value : root.value("mutedLayers").toArray()) {
            if (!value.isString() || value.toString().isEmpty()) {
                qWarning() << "[Session] invalid muted-layer identifier in:" << stateFilename;
                return false;
            }
            const QString identifier = value.toString();
            if (!seenIdentifiers.contains(identifier)) {
                seenIdentifiers.insert(identifier);
                mutedLayerIdentifiers.append(identifier);
            }
        }
    }
    QSet<QString> lockedLayerIdentifiers;
    if (root.contains("lockedLayers")) {
        if (!root.value("lockedLayers").isArray())
            return false;
        for (const QJsonValue& value : root.value("lockedLayers").toArray()) {
            if (!value.isString() || value.toString().isEmpty())
                return false;
            lockedLayerIdentifiers.insert(value.toString());
        }
    }
    if (root.contains("editLayer")
        && (!root.value("editLayer").isString() || root.value("editLayer").toString().isEmpty()))
        return false;
    const bool restoreLoadRules = root.contains("loadRules") || root.contains("loadedPayloads");
    UsdStageLoadRules loadRules = UsdStageLoadRules::LoadNone();
    if (root.contains("loadRules")) {
        if (!root.value("loadRules").isArray())
            return false;
        // An empty rule set means load all in USD.
        loadRules = UsdStageLoadRules::LoadAll();
        QSet<QString> seenPaths;
        for (const QJsonValue& value : root.value("loadRules").toArray()) {
            if (!value.isObject())
                return false;
            const QJsonObject object = value.toObject();
            const QString pathString = object.value("path").toString();
            if (!SdfPath::IsValidPathString(qt::QStringToString(pathString)) || seenPaths.contains(pathString))
                return false;
            const SdfPath path(qt::QStringToString(pathString));
            if (!path.IsAbsolutePath() || !path.IsAbsoluteRootOrPrimPath())
                return false;
            seenPaths.insert(pathString);
            const QString rule = object.value("rule").toString();
            if (rule == "all")
                loadRules.AddRule(path, UsdStageLoadRules::AllRule);
            else if (rule == "only")
                loadRules.AddRule(path, UsdStageLoadRules::OnlyRule);
            else if (rule == "none")
                loadRules.AddRule(path, UsdStageLoadRules::NoneRule);
            else
                return false;
        }
    }
    else if (root.contains("loadedPayloads")) {
        if (!root.value("loadedPayloads").isArray())
            return false;
        // Legacy state lists all loaded payloads. Load each without implicitly
        // loading its descendants; omitted payloads remain unloaded.
        for (const QJsonValue& value : payloads) {
            if (!value.isString() || !SdfPath::IsValidPathString(qt::QStringToString(value.toString())))
                return false;
            const SdfPath path(qt::QStringToString(value.toString()));
            if (!path.IsAbsolutePath() || !path.IsPrimPath())
                return false;
            loadRules.AddRule(path, UsdStageLoadRules::OnlyRule);
        }
    }
    QStringList newlyMutedLayers;
    QStringList newlyUnmutedLayers;
    SdfLayerHandle restoredEditLayer;
    {
        WRITE_LOCKER(locker, &d.stageLock, "stageLock");
        if (!d.stage)
            return false;

        d.stateColors = layerColors;
        StageBlocker blocker(d.stageWatcher.data());
        if (restoreLoadRules)
            d.stage->SetLoadRules(loadRules);

        if (root.contains("lockedLayers")) {
            auto candidates = d.stateLockedLayers;
            for (const auto& layer : d.stage->GetLayerStack(false))
                candidates.insert(QString::fromStdString(layer->GetIdentifier()), SdfLayerRefPtr(layer));
            for (const QString& identifier : lockedLayerIdentifiers) {
                const auto layer = SdfLayer::FindOrOpen(identifier.toStdString());
                if (layer)
                    candidates.insert(identifier, layer);
            }
            d.stateLockedLayers.clear();
            for (auto it = candidates.cbegin(); it != candidates.cend(); ++it) {
                if (it.value() == d.stage->GetRootLayer())
                    continue;
                const bool locked = lockedLayerIdentifiers.contains(it.key());
                it.value()->SetPermissionToEdit(!locked);
                if (locked)
                    d.stateLockedLayers.insert(it.key(), it.value());
            }
        }

        if (root.contains("mutedLayers")) {
            const std::vector<std::string> currentMuted = d.stage->GetMutedLayers();
            QSet<QString> currentIdentifiers;
            for (const std::string& identifier : currentMuted)
                currentIdentifiers.insert(QString::fromStdString(identifier));

            QSet<QString> desiredIdentifiers;
            const SdfLayerHandle rootLayer = d.stage->GetRootLayer();
            const QString rootIdentifier = rootLayer ? QString::fromStdString(rootLayer->GetIdentifier()) : QString();
            std::vector<std::string> toMute;
            for (const QString& identifier : mutedLayerIdentifiers) {
                // USD does not allow muting a stage's root layer. Ignore a stale or
                // malformed entry rather than making the whole state file fail.
                if (identifier == rootIdentifier)
                    continue;
                desiredIdentifiers.insert(identifier);
                if (!currentIdentifiers.contains(identifier)) {
                    toMute.push_back(identifier.toStdString());
                    newlyMutedLayers.append(identifier);
                }
            }

            std::vector<std::string> toUnmute;
            for (const std::string& identifier : currentMuted) {
                const QString qIdentifier = QString::fromStdString(identifier);
                if (!desiredIdentifiers.contains(qIdentifier)) {
                    toUnmute.push_back(identifier);
                    newlyUnmutedLayers.append(qIdentifier);
                }
            }
            if (!toMute.empty() || !toUnmute.empty())
                d.stage->MuteAndUnmuteLayers(toMute, toUnmute);
        }
        if (root.contains("editLayer")) {
            const QString identifier = root.value("editLayer").toString();
            SdfLayerHandle layer = identifier == QStringLiteral("$root") ? d.stage->GetRootLayer()
                                                                         : SdfLayer::Find(identifier.toStdString());
            if (!layer || !d.stage->HasLocalLayer(layer) || !layer->PermissionToEdit())
                layer = d.stage->GetRootLayer();
            d.stage->SetEditTarget(d.stage->GetEditTargetForLocalLayer(layer));
            restoredEditLayer = layer;
        }
    }
    {
        READ_LOCKER(locker, &d.stageLock, "stageLock");
        d.stageWatcher->rememberLoadRules(d.stage->GetLoadRules());
    }
    setStateDirty(false);
    Q_EMIT d.session->colorsChanged();
    if (root.contains("lockedLayers"))
        Q_EMIT d.session->layerPermissionsChanged();
    if (restoredEditLayer)
        Q_EMIT d.session->editLayerChanged(restoredEditLayer);
    if (!newlyMutedLayers.isEmpty() || !newlyUnmutedLayers.isEmpty())
        Q_EMIT d.session->layerMutingChanged(newlyMutedLayers, newlyUnmutedLayers);
    d.bboxDirty.store(true);
    const GfBBox3d bbox = boundingBox();
    if (d.viewState && d.viewState->viewCamera()) {
        ViewCamera* camera = d.viewState->viewCamera();
        camera->setBoundingBox(bbox);
        if (!cameraObject.isEmpty()) {
            if (cameraObject.contains("aspectRatio"))
                camera->setAspectRatio(cameraObject.value("aspectRatio").toDouble(camera->aspectRatio()));
            if (cameraObject.contains("aspectRatioLocked"))
                camera->setAspectRatioLocked(
                    cameraObject.value("aspectRatioLocked").toBool(camera->aspectRatioLocked()));
            if (cameraObject.contains("letterboxEnabled"))
                camera->setLetterboxEnabled(cameraObject.value("letterboxEnabled").toBool(camera->letterboxEnabled()));
            if (cameraObject.contains("letterboxOpacity"))
                camera->setLetterboxOpacity(
                    cameraObject.value("letterboxOpacity").toDouble(camera->letterboxOpacity()));
            if (cameraObject.contains("projectionMode")) {
                const QString value = cameraObject.value("projectionMode").toString();
                if (value == "FieldOfView")
                    camera->setProjectionMode(ViewCamera::FieldOfView);
                else if (value == "Physical")
                    camera->setProjectionMode(ViewCamera::Physical);
            }
            if (cameraObject.contains("fov"))
                camera->setFov(cameraObject.value("fov").toDouble(camera->fov()));
            if (cameraObject.contains("fovDirection")) {
                const QString value = cameraObject.value("fovDirection").toString();
                if (value == "Horizontal")
                    camera->setFovDirection(ViewCamera::Horizontal);
                else if (value == "Vertical")
                    camera->setFovDirection(ViewCamera::Vertical);
            }
            if (cameraObject.contains("focalLength"))
                camera->setFocalLength(cameraObject.value("focalLength").toDouble(camera->focalLength()));
            if (cameraObject.contains("sensorWidth"))
                camera->setSensorWidth(cameraObject.value("sensorWidth").toDouble(camera->sensorWidth()));
            if (cameraObject.contains("sensorHeight"))
                camera->setSensorHeight(cameraObject.value("sensorHeight").toDouble(camera->sensorHeight()));
            if (cameraObject.contains("nearClipping"))
                camera->setNearClipping(cameraObject.value("nearClipping").toDouble(camera->nearClipping()));
            if (cameraObject.contains("farClipping"))
                camera->setFarClipping(cameraObject.value("farClipping").toDouble(camera->farClipping()));
            if (cameraObject.contains("fit"))
                camera->setFit(cameraObject.value("fit").toDouble(camera->fit()));
            if (cameraObject.contains("cameraMode")) {
                const QString value = cameraObject.value("cameraMode").toString();
                if (value == "None")
                    camera->setCameraMode(ViewCamera::None);
                else if (value == "Truck")
                    camera->setCameraMode(ViewCamera::Truck);
                else if (value == "Tumble")
                    camera->setCameraMode(ViewCamera::Tumble);
                else if (value == "Zoom")
                    camera->setCameraMode(ViewCamera::Zoom);
                else if (value == "Pick")
                    camera->setCameraMode(ViewCamera::Pick);
            }
            if (cameraObject.contains("cameraUp")) {
                const QString value = cameraObject.value("cameraUp").toString();
                if (value == "X")
                    camera->setCameraUp(ViewCamera::X);
                else if (value == "Y")
                    camera->setCameraUp(ViewCamera::Y);
                else if (value == "Z")
                    camera->setCameraUp(ViewCamera::Z);
            }
            const QJsonArray focusPoint = cameraObject.value("focusPoint").toArray();
            if (focusPoint.size() == 3) {
                camera->setFocusPoint(
                    GfVec3d(focusPoint.at(0).toDouble(), focusPoint.at(1).toDouble(), focusPoint.at(2).toDouble()));
            }
            if (cameraObject.contains("axisYaw"))
                camera->setAxisYaw(cameraObject.value("axisYaw").toDouble(camera->axisYaw()));
            if (cameraObject.contains("axisPitch"))
                camera->setAxisPitch(cameraObject.value("axisPitch").toDouble(camera->axisPitch()));
            if (cameraObject.contains("axisRoll"))
                camera->setAxisRoll(cameraObject.value("axisRoll").toDouble(camera->axisRoll()));
            if (cameraObject.contains("cameraDistance"))
                camera->setCameraDistance(cameraObject.value("cameraDistance").toDouble(camera->cameraDistance()));
            if (cameraObject.value("projectionMode").toString() == "Orthographic") {
                const double distance = camera->cameraDistance();
                camera->setProjectionMode(ViewCamera::Orthographic);
                const double height = cameraObject.value("orthographicHeight").toDouble(0.0);
                const double currentHeight = camera->camera().GetVerticalAperture() / 10.0;
                if (std::isfinite(height) && height > 0.0 && currentHeight > 0.0)
                    camera->distance(height / currentHeight);
                camera->setCameraDistance(distance);
            }
        }
        if (!viewStateObject.isEmpty()) {
            if (viewStateObject.contains("ambientOcclusionEnabled"))
                d.viewState->setAmbientOcclusionEnabled(
                    viewStateObject.value("ambientOcclusionEnabled").toBool(d.viewState->ambientOcclusionEnabled()));
            if (viewStateObject.contains("ambientOcclusionContactAmount"))
                d.viewState->setAmbientOcclusionContactAmount(
                    static_cast<float>(viewStateObject.value("ambientOcclusionContactAmount")
                                           .toDouble(d.viewState->ambientOcclusionContactAmount())));
            if (viewStateObject.contains("ambientOcclusionContactRadius"))
                d.viewState->setAmbientOcclusionContactRadius(
                    static_cast<float>(viewStateObject.value("ambientOcclusionContactRadius")
                                           .toDouble(d.viewState->ambientOcclusionContactRadius())));
            if (viewStateObject.contains("ambientOcclusionBroadAmount"))
                d.viewState->setAmbientOcclusionBroadAmount(
                    static_cast<float>(viewStateObject.value("ambientOcclusionBroadAmount")
                                           .toDouble(d.viewState->ambientOcclusionBroadAmount())));
            if (viewStateObject.contains("ambientOcclusionBroadRadius"))
                d.viewState->setAmbientOcclusionBroadRadius(
                    static_cast<float>(viewStateObject.value("ambientOcclusionBroadRadius")
                                           .toDouble(d.viewState->ambientOcclusionBroadRadius())));
            if (viewStateObject.contains("ambientOcclusionNormalBias"))
                d.viewState->setAmbientOcclusionNormalBias(
                    static_cast<float>(viewStateObject.value("ambientOcclusionNormalBias")
                                           .toDouble(d.viewState->ambientOcclusionNormalBias())));
            if (viewStateObject.contains("ambientOcclusionFalloff"))
                d.viewState->setAmbientOcclusionFalloff(static_cast<float>(
                    viewStateObject.value("ambientOcclusionFalloff").toDouble(d.viewState->ambientOcclusionFalloff())));
            if (viewStateObject.contains("ambientOcclusionContrast"))
                d.viewState->setAmbientOcclusionContrast(
                    static_cast<float>(viewStateObject.value("ambientOcclusionContrast")
                                           .toDouble(d.viewState->ambientOcclusionContrast())));
            if (viewStateObject.contains("ambientOcclusionEdgeSharpness"))
                d.viewState->setAmbientOcclusionEdgeSharpness(
                    static_cast<float>(viewStateObject.value("ambientOcclusionEdgeSharpness")
                                           .toDouble(d.viewState->ambientOcclusionEdgeSharpness())));
            if (viewStateObject.contains("ambientOcclusionBlurEnabled"))
                d.viewState->setAmbientOcclusionBlurEnabled(viewStateObject.value("ambientOcclusionBlurEnabled")
                                                                .toBool(d.viewState->ambientOcclusionBlurEnabled()));
            if (viewStateObject.contains("ambientOcclusionBlurRadius"))
                d.viewState->setAmbientOcclusionBlurRadius(
                    static_cast<float>(viewStateObject.value("ambientOcclusionBlurRadius")
                                           .toDouble(d.viewState->ambientOcclusionBlurRadius())));
            if (viewStateObject.contains("ambientOcclusionQuality")) {
                const int value = QMetaEnum::fromType<ViewState::AmbientOcclusionQuality>().keyToValue(
                    viewStateObject.value("ambientOcclusionQuality").toString().toLatin1().constData());
                if (value >= 0)
                    d.viewState->setAmbientOcclusionQuality(static_cast<ViewState::AmbientOcclusionQuality>(value));
            }
            if (viewStateObject.contains("ambientOcclusionDebugMode")) {
                const int value = QMetaEnum::fromType<ViewState::AmbientOcclusionDebugMode>().keyToValue(
                    viewStateObject.value("ambientOcclusionDebugMode").toString().toLatin1().constData());
                if (value >= 0)
                    d.viewState->setAmbientOcclusionDebugMode(static_cast<ViewState::AmbientOcclusionDebugMode>(value));
            }

            if (viewStateObject.contains("backgroundColor")) {
                const QColor color(viewStateObject.value("backgroundColor").toString());
                if (color.isValid())
                    d.viewState->setBackgroundColor(color);
            }
            if (viewStateObject.contains("gridColor")) {
                const QColor color(viewStateObject.value("gridColor").toString());
                if (color.isValid())
                    d.viewState->setGridColor(color);
            }
            if (viewStateObject.contains("gridEnabled"))
                d.viewState->setGridEnabled(viewStateObject.value("gridEnabled").toBool(d.viewState->gridEnabled()));
            if (viewStateObject.contains("materialMode")) {
                const QString value = viewStateObject.value("materialMode").toString();
                if (value == "All")
                    d.viewState->setMaterialMode(ViewState::All);
                else if (value == "Clay")
                    d.viewState->setMaterialMode(ViewState::Clay);
                else if (value == "Override")
                    d.viewState->setMaterialMode(ViewState::Override);
            }
            if (viewStateObject.contains("overrideMaterial")) {
                const QString value = viewStateObject.value("overrideMaterial").toString();
                d.viewState->setOverrideMaterial(value.isEmpty() ? SdfPath() : SdfPath(qt::QStringToString(value)));
            }
            if (viewStateObject.contains("defaultCameraLightEnabled"))
                d.viewState->setDefaultCameraLightEnabled(
                    viewStateObject.value("defaultCameraLightEnabled").toBool(d.viewState->defaultCameraLightEnabled()));
            if (viewStateObject.contains("defaultDomeLightEnabled"))
                d.viewState->setDefaultDomeLightEnabled(
                    viewStateObject.value("defaultDomeLightEnabled").toBool(d.viewState->defaultDomeLightEnabled()));
            if (viewStateObject.contains("domeLightTexture"))
                d.viewState->setDomeLightTexture(viewStateObject.value("domeLightTexture").toString());
            if (viewStateObject.contains("domeLightCameraVisibility"))
                d.viewState->setDomeLightCameraVisibility(
                    viewStateObject.value("domeLightCameraVisibility").toBool(d.viewState->domeLightCameraVisibility()));
            if (viewStateObject.contains("sceneLightsEnabled"))
                d.viewState->setSceneLightsEnabled(
                    viewStateObject.value("sceneLightsEnabled").toBool(d.viewState->sceneLightsEnabled()));
            if (viewStateObject.contains("showGuides"))
                d.viewState->setShowGuides(viewStateObject.value("showGuides").toBool(d.viewState->showGuides()));
            if (viewStateObject.contains("showProxy"))
                d.viewState->setShowProxy(viewStateObject.value("showProxy").toBool(d.viewState->showProxy()));
            if (viewStateObject.contains("showRender"))
                d.viewState->setShowRender(viewStateObject.value("showRender").toBool(d.viewState->showRender()));
            if (viewStateObject.contains("sceneMaterialsEnabled"))
                d.viewState->setSceneMaterialsEnabled(
                    viewStateObject.value("sceneMaterialsEnabled").toBool(d.viewState->sceneMaterialsEnabled()));
            if (viewStateObject.contains("doubleSidedMode")) {
                const QString value = viewStateObject.value("doubleSidedMode").toString();
                if (value == "Primitive")
                    d.viewState->setDoubleSidedMode(ViewState::Primitive);
                else if (value == "DoubleSided")
                    d.viewState->setDoubleSidedMode(ViewState::DoubleSided);
                else if (value == "SingleSided")
                    d.viewState->setDoubleSidedMode(ViewState::SingleSided);
            }
            if (viewStateObject.contains("renderMode")) {
                const QString value = viewStateObject.value("renderMode").toString();
                if (value == "Shaded")
                    d.viewState->setRenderMode(ViewState::Shaded);
                else if (value == "Wireframe")
                    d.viewState->setRenderMode(ViewState::Wireframe);
            }
            if (viewStateObject.contains("complexityLevel")) {
                const QString value = viewStateObject.value("complexityLevel").toString();
                if (value == "Low")
                    d.viewState->setComplexityLevel(ViewState::Low);
                else if (value == "Medium")
                    d.viewState->setComplexityLevel(ViewState::Medium);
                else if (value == "High")
                    d.viewState->setComplexityLevel(ViewState::High);
                else if (value == "VeryHigh")
                    d.viewState->setComplexityLevel(ViewState::VeryHigh);
            }
            d.viewState->setExposure(float(viewStateObject.value("exposure").toDouble(0.0)));
            if (viewStateObject.contains("cameraSettingsEnabled")) {
                d.viewState->setCameraSettingsEnabled(viewStateObject.value("cameraSettingsEnabled").toBool());
                d.viewState->setCameraExposureEnabled(
                    viewStateObject.value("cameraExposureEnabled").toBool(d.viewState->cameraExposureEnabled()));
            }
            else {
                // Older files used this key for applying exposure.
                d.viewState->setCameraSettingsEnabled(viewStateObject.value("cameraExposureEnabled").toBool());
            }
            d.viewState->setGamma(float(viewStateObject.value("gamma").toDouble(1.0)));
            d.viewState->setColorView(viewStateObject.value("colorView").toString(QStringLiteral("Un-tone-mapped")));
            if (viewStateObject.contains("rendererAov"))
                d.viewState->setRendererAov(viewStateObject.value("rendererAov").toString(d.viewState->rendererAov()));
            if (viewStateObject.contains("sceneStatsEnabled"))
                d.viewState->setSceneStatsEnabled(
                    viewStateObject.value("sceneStatsEnabled").toBool(d.viewState->sceneStatsEnabled()));
            if (viewStateObject.contains("performanceStatsEnabled"))
                d.viewState->setPerformanceStatsEnabled(
                    viewStateObject.value("performanceStatsEnabled").toBool(d.viewState->performanceStatsEnabled()));
            if (viewStateObject.contains("cameraAxisEnabled"))
                d.viewState->setCameraAxisEnabled(
                    viewStateObject.value("cameraAxisEnabled").toBool(d.viewState->cameraAxisEnabled()));
            if (viewStateObject.contains("renderingSpaceVisible"))
                d.viewState->setRenderingSpaceVisible(
                    viewStateObject.value("renderingSpaceVisible").toBool(d.viewState->renderingSpaceVisible()));
            if (viewStateObject.contains("viewTransformVisible"))
                d.viewState->setViewTransformVisible(
                    viewStateObject.value("viewTransformVisible").toBool(d.viewState->viewTransformVisible()));
            if (viewStateObject.contains("cameraNameEnabled"))
                d.viewState->setCameraNameEnabled(
                    viewStateObject.value("cameraNameEnabled").toBool(d.viewState->cameraNameEnabled()));
            if (viewStateObject.contains("cameraDetailsEnabled") || viewStateObject.contains("cameraNameEnabled"))
                d.viewState->setCameraFilmbackLensEnabled(
                    viewStateObject.value("cameraDetailsEnabled").toBool(d.viewState->cameraNameEnabled()));
        }
    }
    if (d.viewState) {
        SdfPath cameraPath;
        const auto text = qt::QStringToString(viewStateObject.value("cameraPath").toString());
        if (!text.empty() && SdfPath::IsValidPathString(text)) {
            const SdfPath path(text);
            READ_LOCKER(locker, &d.stageLock, "stageLock");
            if (path.IsAbsolutePath() && path.IsPrimPath() && d.stage) {
                const auto prim = d.stage->GetPrimAtPath(path);
                if (prim && prim.IsA<UsdGeomCamera>())
                    cameraPath = path;
            }
        }
        d.viewState->setCameraPath(cameraPath);
        d.viewState->setMaterialPurpose(parseMaterialPurpose(viewStateObject.value("materialPurpose").toString())
                                            .value_or(MaterialPurpose::Preview));
        d.viewState->setIprMaterialPurpose(parseMaterialPurpose(viewStateObject.value("iprMaterialPurpose").toString())
                                               .value_or(MaterialPurpose::Full));
    }
    Q_EMIT d.session->boundingBoxChanged(bbox);
    return true;
}

void
SessionPrivate::setStateDirty(bool dirty)
{
    if (d.sessionStateDirty.exchange(dirty) == dirty)
        return;
    QMetaObject::invokeMethod(
        d.session, [session = d.session]() { Q_EMIT session->stateDirtyChanged(session->isStateDirty()); },
        Qt::QueuedConnection);
}

void
SessionPrivate::markStateDirty()
{
    if (d.stateTrackingBlocked.load() || !d.stateTrackingReady.load() || !d.stateDocumentEstablished.load())
        return;
    d.stateRevision.fetch_add(1);
    setStateDirty(true);
}

bool
SessionPrivate::saveState(const QString& filename, bool markSaved, const QString& stageFilenameOverride)
{
    if (filename.isEmpty() || fileformats::isRemoteIdentifier(filename))
        return false;
    const quint64 revision = d.stateRevision.load();
    UsdStageLoadRules savedRules;
    const QString stateFilename = QFileInfo(filename).absoluteFilePath();
    QString stageFilename;
    QJsonArray payloads;
    QJsonArray loadRules;
    QJsonArray mutedLayers;
    QJsonArray lockedLayers;
    QString editLayer;
    QJsonObject layerColors;
    {
        READ_LOCKER(locker, &d.stageLock, "stageLock");
        if (!d.stage)
            return false;

        for (auto it = d.stateColors.cbegin(); it != d.stateColors.cend(); ++it)
            layerColors.insert(it.key(), it.value().name(QColor::HexArgb));

        stageFilename = stageFilenameOverride.isEmpty() ? fileformats::absoluteIdentifier(d.filename)
                                                        : stageFilenameOverride;
        savedRules = d.stage->GetLoadRules();
        for (const auto& rule : d.stage->GetLoadRules().GetRules()) {
            QJsonObject object;
            object["path"] = qt::SdfPathToQString(rule.first);
            object["rule"] = rule.second == UsdStageLoadRules::AllRule    ? "all"
                             : rule.second == UsdStageLoadRules::OnlyRule ? "only"
                                                                          : "none";
            loadRules.append(object);
        }
        for (const std::string& identifier : d.stage->GetMutedLayers())
            mutedLayers.append(QString::fromStdString(identifier));
        auto candidates = d.stateLockedLayers;
        for (const auto& layer : d.stage->GetLayerStack(false))
            candidates.insert(QString::fromStdString(layer->GetIdentifier()), SdfLayerRefPtr(layer));
        for (const auto& identifier : d.stage->GetMutedLayers()) {
            if (const auto layer = SdfLayer::Find(identifier))
                candidates.insert(QString::fromStdString(identifier), SdfLayerRefPtr(layer));
        }
        QStringList lockedIdentifiers;
        for (auto it = candidates.cbegin(); it != candidates.cend(); ++it) {
            if (it.value() != d.stage->GetRootLayer() && !it.value()->PermissionToEdit())
                lockedIdentifiers.append(it.key());
        }
        lockedIdentifiers.sort();
        for (const QString& identifier : lockedIdentifiers)
            lockedLayers.append(identifier);
        const auto target = d.stage->GetEditTarget().GetLayer();
        editLayer = target == d.stage->GetRootLayer() ? QStringLiteral("$root")
                                                      : QString::fromStdString(target->GetIdentifier());
        for (const UsdPrim& prim : d.stage->TraverseAll()) {
            if (!prim || !prim.IsValid())
                continue;

            if (stage::isPayload(d.stage, prim.GetPath()) && prim.IsLoaded())
                payloads.append(qt::SdfPathToQString(prim.GetPath()));
        }
    }
    QJsonObject root;
    root["version"] = 8;
    root["layerColors"] = layerColors;
    root["stageFile"] = stageFilename;
    root["loadedPayloads"] = payloads;
    root["loadRules"] = loadRules;
    root["mutedLayers"] = mutedLayers;
    root["lockedLayers"] = lockedLayers;
    root["editLayer"] = editLayer;
    if (d.viewState && d.viewState->viewCamera()) {
        ViewCamera* camera = d.viewState->viewCamera();
        auto cameraUp = [](ViewCamera::CameraUp value) {
            switch (value) {
            case ViewCamera::X: return QStringLiteral("X");
            case ViewCamera::Y: return QStringLiteral("Y");
            case ViewCamera::Z: return QStringLiteral("Z");
            }
            return QStringLiteral("Y");
        };
        auto cameraMode = [](ViewCamera::CameraMode value) {
            switch (value) {
            case ViewCamera::None: return QStringLiteral("None");
            case ViewCamera::Truck: return QStringLiteral("Truck");
            case ViewCamera::Tumble: return QStringLiteral("Tumble");
            case ViewCamera::Zoom: return QStringLiteral("Zoom");
            case ViewCamera::Pick: return QStringLiteral("Pick");
            }
            return QStringLiteral("None");
        };
        auto fovDirection = [](ViewCamera::FovDirection value) {
            switch (value) {
            case ViewCamera::Horizontal: return QStringLiteral("Horizontal");
            case ViewCamera::Vertical: return QStringLiteral("Vertical");
            }
            return QStringLiteral("Vertical");
        };
        auto projectionMode = [](ViewCamera::ProjectionMode value) {
            switch (value) {
            case ViewCamera::FieldOfView: return QStringLiteral("FieldOfView");
            case ViewCamera::Physical: return QStringLiteral("Physical");
            case ViewCamera::Orthographic: return QStringLiteral("Orthographic");
            }
            return QStringLiteral("FieldOfView");
        };
        auto materialMode = [](ViewState::MaterialMode value) {
            switch (value) {
            case ViewState::All: return QStringLiteral("All");
            case ViewState::Clay: return QStringLiteral("Clay");
            case ViewState::Override: return QStringLiteral("Override");
            }
            return QStringLiteral("All");
        };
        auto doubleSidedMode = [](ViewState::DoubleSidedMode value) {
            switch (value) {
            case ViewState::Primitive: return QStringLiteral("Primitive");
            case ViewState::DoubleSided: return QStringLiteral("DoubleSided");
            case ViewState::SingleSided: return QStringLiteral("SingleSided");
            }
            return QStringLiteral("Primitive");
        };
        auto renderMode = [](ViewState::RenderMode value) {
            switch (value) {
            case ViewState::Shaded: return QStringLiteral("Shaded");
            case ViewState::Wireframe: return QStringLiteral("Wireframe");
            }
            return QStringLiteral("Shaded");
        };
        auto complexityLevel = [](ViewState::ComplexityLevel value) {
            switch (value) {
            case ViewState::Low: return QStringLiteral("Low");
            case ViewState::Medium: return QStringLiteral("Medium");
            case ViewState::High: return QStringLiteral("High");
            case ViewState::VeryHigh: return QStringLiteral("VeryHigh");
            }
            return QStringLiteral("Low");
        };
        const GfVec3d focusPoint = camera->focusPoint();
        QJsonArray focusPointArray;
        focusPointArray.append(focusPoint[0]);
        focusPointArray.append(focusPoint[1]);
        focusPointArray.append(focusPoint[2]);
        QJsonObject cameraObject;
        cameraObject["aspectRatio"] = camera->aspectRatio();
        cameraObject["aspectRatioLocked"] = camera->aspectRatioLocked();
        cameraObject["letterboxEnabled"] = camera->letterboxEnabled();
        cameraObject["letterboxOpacity"] = camera->letterboxOpacity();
        cameraObject["projectionMode"] = projectionMode(camera->projectionMode());
        cameraObject["fov"] = camera->fov();
        cameraObject["fovDirection"] = fovDirection(camera->fovDirection());
        cameraObject["focalLength"] = camera->focalLength();
        cameraObject["sensorWidth"] = camera->sensorWidth();
        cameraObject["sensorHeight"] = camera->sensorHeight();
        cameraObject["nearClipping"] = camera->nearClipping();
        cameraObject["farClipping"] = camera->farClipping();
        cameraObject["fit"] = camera->fit();
        cameraObject["cameraMode"] = cameraMode(camera->cameraMode());
        cameraObject["cameraUp"] = cameraUp(camera->cameraUp());
        cameraObject["focusPoint"] = focusPointArray;
        cameraObject["axisYaw"] = camera->axisYaw();
        cameraObject["axisPitch"] = camera->axisPitch();
        cameraObject["axisRoll"] = camera->axisRoll();
        cameraObject["cameraDistance"] = camera->cameraDistance();
        if (camera->projectionMode() == ViewCamera::Orthographic)
            cameraObject["orthographicHeight"] = camera->camera().GetVerticalAperture() / 10.0;
        root["viewCamera"] = cameraObject;
        QJsonObject viewStateObject;
        viewStateObject["cameraPath"] = qt::SdfPathToQString(d.viewState->cameraPath());
        viewStateObject["backgroundColor"] = d.viewState->backgroundColor().name(QColor::HexArgb);
        viewStateObject["gridColor"] = d.viewState->gridColor().name(QColor::HexArgb);
        viewStateObject["gridEnabled"] = d.viewState->gridEnabled();
        viewStateObject["materialMode"] = materialMode(d.viewState->materialMode());
        viewStateObject["overrideMaterial"] = qt::SdfPathToQString(d.viewState->overrideMaterial());
        viewStateObject["defaultCameraLightEnabled"] = d.viewState->defaultCameraLightEnabled();
        viewStateObject["defaultDomeLightEnabled"] = d.viewState->defaultDomeLightEnabled();
        viewStateObject["domeLightTexture"] = d.viewState->domeLightTexture();
        viewStateObject["domeLightCameraVisibility"] = d.viewState->domeLightCameraVisibility();
        viewStateObject["sceneLightsEnabled"] = d.viewState->sceneLightsEnabled();
        viewStateObject["sceneMaterialsEnabled"] = d.viewState->sceneMaterialsEnabled();
        viewStateObject["showGuides"] = d.viewState->showGuides();
        viewStateObject["showProxy"] = d.viewState->showProxy();
        viewStateObject["showRender"] = d.viewState->showRender();
        viewStateObject["materialPurpose"] = materialPurposeName(d.viewState->materialPurpose());
        viewStateObject["iprMaterialPurpose"] = materialPurposeName(d.viewState->iprMaterialPurpose());
        viewStateObject["doubleSidedMode"] = doubleSidedMode(d.viewState->doubleSidedMode());
        viewStateObject["renderMode"] = renderMode(d.viewState->renderMode());
        viewStateObject["complexityLevel"] = complexityLevel(d.viewState->complexityLevel());
        viewStateObject["rendererAov"] = d.viewState->rendererAov();
        viewStateObject["sceneStatsEnabled"] = d.viewState->sceneStatsEnabled();
        viewStateObject["performanceStatsEnabled"] = d.viewState->performanceStatsEnabled();
        viewStateObject["exposure"] = d.viewState->exposure();
        viewStateObject["cameraSettingsEnabled"] = d.viewState->cameraSettingsEnabled();
        viewStateObject["cameraExposureEnabled"] = d.viewState->cameraExposureEnabled();
        viewStateObject["gamma"] = d.viewState->gamma();
        viewStateObject["colorView"] = d.viewState->colorView();
        viewStateObject["cameraAxisEnabled"] = d.viewState->cameraAxisEnabled();
        viewStateObject["renderingSpaceVisible"] = d.viewState->renderingSpaceVisible();
        viewStateObject["viewTransformVisible"] = d.viewState->viewTransformVisible();
        viewStateObject["cameraNameEnabled"] = d.viewState->cameraNameEnabled();
        viewStateObject["cameraDetailsEnabled"] = d.viewState->cameraFilmbackLensEnabled();
        viewStateObject["ambientOcclusionEnabled"] = d.viewState->ambientOcclusionEnabled();
        viewStateObject["ambientOcclusionContactAmount"] = d.viewState->ambientOcclusionContactAmount();
        viewStateObject["ambientOcclusionContactRadius"] = d.viewState->ambientOcclusionContactRadius();
        viewStateObject["ambientOcclusionBroadAmount"] = d.viewState->ambientOcclusionBroadAmount();
        viewStateObject["ambientOcclusionBroadRadius"] = d.viewState->ambientOcclusionBroadRadius();
        viewStateObject["ambientOcclusionNormalBias"] = d.viewState->ambientOcclusionNormalBias();
        viewStateObject["ambientOcclusionFalloff"] = d.viewState->ambientOcclusionFalloff();
        viewStateObject["ambientOcclusionContrast"] = d.viewState->ambientOcclusionContrast();
        viewStateObject["ambientOcclusionEdgeSharpness"] = d.viewState->ambientOcclusionEdgeSharpness();
        viewStateObject["ambientOcclusionBlurEnabled"] = d.viewState->ambientOcclusionBlurEnabled();
        viewStateObject["ambientOcclusionBlurRadius"] = d.viewState->ambientOcclusionBlurRadius();
        viewStateObject["ambientOcclusionQuality"] = QString::fromLatin1(
            QMetaEnum::fromType<ViewState::AmbientOcclusionQuality>().valueToKey(
                d.viewState->ambientOcclusionQuality()));
        viewStateObject["ambientOcclusionDebugMode"] = QString::fromLatin1(
            QMetaEnum::fromType<ViewState::AmbientOcclusionDebugMode>().valueToKey(
                d.viewState->ambientOcclusionDebugMode()));
        root["viewState"] = viewStateObject;
    }
    QSaveFile file(stateFilename);
    // macOS can grant write access to a user-selected companion file without
    // granting directory access to create QSaveFile's temporary replacement.
    // In that case QSaveFile can still update the existing state file directly.
    file.setDirectWriteFallback(true);
    if (!file.open(QIODevice::WriteOnly)) {
        qWarning() << "[Session] cannot write session state:" << stateFilename << file.errorString();
        return false;
    }

    const QJsonDocument doc(root);
    const QByteArray bytes = doc.toJson(QJsonDocument::Indented);
    const bool saved = file.write(bytes) == bytes.size() && file.commit();
    if (saved && markSaved) {
        d.stageWatcher->rememberLoadRules(savedRules);
        setStateDirty(false);
        if (d.stateRevision.load() != revision)
            setStateDirty(true);
        Q_EMIT d.session->stateSaved();
    }
    else if (!saved)
        qWarning() << "[Session] failed to commit session state:" << stateFilename << file.errorString();
    return saved;
}

bool
SessionPrivate::close()
{
    QString stateFilename;
    bool saveRememberedState = false;
    {
        READ_LOCKER(locker, &d.stageLock, "stageLock");
        saveRememberedState = d.stage && d.preserveState && d.sessionStateDirty.load() && !d.filename.isEmpty()
                              && !fileformats::isRemoteIdentifier(d.filename);
        if (saveRememberedState)
            stateFilename = QFileInfo(d.filename + ".session").absoluteFilePath();
    }
    if (saveRememberedState && !saveState(stateFilename)) {
        const QString message = QStringLiteral("Could not save remembered state for %1")
                                    .arg(stateFilename.left(stateFilename.size() - QStringLiteral(".session").size()));
        qWarning() << "[Session]" << message;
        d.session->notifyStatus(Session::Notify::Status::Error, message);
        return false;
    }

    d.stateTrackingReady.store(false);
    d.stateDocumentEstablished.store(false);
    {
        WRITE_LOCKER(locker, &d.stageLock, "stageLock");
        StageBlocker blocker(d.stageWatcher.data());
        d.stageWatcher->init();
        d.stage = nullptr;
        d.stageStatus = Session::StageStatus::Closed;
        d.pendingNotices.entries.clear();
        d.bbox = GfBBox3d();
        d.bboxDirty.store(true);

        d.changeDepth = 0;
        d.expectedChanges = 0;
        d.completedChanges = 0;
        d.changeName.clear();
        d.changeCancelled.store(false);
        setStateDirty(false);
        d.filename.clear();
        d.stateColors.clear();
        d.stateLockedLayers.clear();
        bbox::clear();
    }
    d.commandStack->clear();
    d.selectionList->clear();
    if (d.viewState) {
        d.viewState->setCameraPath({});
        d.viewState->setMaterialPurpose(MaterialPurpose::Preview);
        d.viewState->setIprMaterialPurpose(MaterialPurpose::Full);
    }
    updateStage();
    return true;
}

bool
SessionPrivate::reload()
{
    QString filename;
    Session::LoadPolicy loadPolicy;
    {
        READ_LOCKER(locker, &d.stageLock, "stageLock");
        if (!d.stage)
            return false;

        filename = d.filename;
        loadPolicy = d.loadPolicy;
    }
    if (filename.isEmpty())
        return false;

    return loadFromFile(filename, loadPolicy);
}

bool
SessionPrivate::isLoaded() const
{
    READ_LOCKER(locker, &d.stageLock, "stageLock");
    return d.stage != nullptr;
}

void
SessionPrivate::setMask(const QList<SdfPath>& paths)
{
    bool changed = false;
    {
        WRITE_LOCKER(locker, &d.stageLock, "stageLock");
        if (d.mask != paths) {
            d.mask = paths;
            d.bboxDirty.store(true);
            changed = true;
        }
    }
    if (changed)
        Q_EMIT d.session->maskChanged(paths);
}

void
SessionPrivate::setPayloads(const QList<SdfPath>& paths, bool loaded)
{
    bool changed = false;
    {
        WRITE_LOCKER(locker, &d.stageLock, "stageLock");
        if (!d.stage)
            return;

        StageBlocker blocker(d.stageWatcher.data());
        for (const SdfPath& path : paths) {
            const SdfPath primPath = path.IsPropertyPath() ? path.GetPrimPath() : path;
            UsdPrim prim = d.stage->GetPrimAtPath(primPath);
            if (!prim || !prim.IsValid())
                continue;

            if (!stage::isPayload(d.stage, primPath))
                continue;

            if (loaded) {
                if (!prim.IsLoaded()) {
                    prim.Load();
                    changed = true;
                }
            }
            else {
                if (prim.IsLoaded()) {
                    prim.Unload();
                    changed = true;
                }
            }
        }
    }
    if (!changed)
        return;
    markStateDirty();
    d.bboxDirty.store(true);
    const GfBBox3d bbox = boundingBox();
    if (d.viewState && d.viewState->viewCamera())
        d.viewState->viewCamera()->setBoundingBox(bbox);

    Q_EMIT d.session->boundingBoxChanged(bbox);
}

void
SessionPrivate::setPreserveState(bool enabled)
{
    bool changed = false;
    {
        WRITE_LOCKER(locker, &d.stageLock, "stageLock");
        changed = d.preserveState != enabled;
        d.preserveState = enabled;
    }
    if (changed)
        Q_EMIT d.session->preserveStateChanged(enabled);
}

Session::StageUp
SessionPrivate::stageUp()
{
    READ_LOCKER(locker, &d.stageLock, "stageLock");
    if (!d.stage)
        return Session::StageUp::Z;

    const TfToken upAxis = UsdGeomGetStageUpAxis(d.stage);
    return (upAxis == UsdGeomTokens->y) ? Session::StageUp::Y : Session::StageUp::Z;
}

void
SessionPrivate::setStageUp(Session::StageUp stageUp)
{
    GfBBox3d bbox;
    {
        WRITE_LOCKER(locker, &d.stageLock, "stageLock");
        if (!d.stage)
            return;

        const TfToken upAxis = (stageUp == Session::StageUp::Y) ? UsdGeomTokens->y : UsdGeomTokens->z;
        if (UsdGeomGetStageUpAxis(d.stage) != upAxis && !UsdGeomSetStageUpAxis(d.stage, upAxis))
            return;
    }
    bbox = boundingBox();
    {
        WRITE_LOCKER(locker, &d.stageLock, "stageLock");
        d.bbox = bbox;
    }
    if (d.viewState && d.viewState->viewCamera()) {
        ViewCamera* camera = d.viewState->viewCamera();
        camera->setBoundingBox(bbox);
    }
    syncStageUp();
    Q_EMIT d.session->boundingBoxChanged(bbox);
}

void
SessionPrivate::syncStageUp()
{
    const Session::StageUp up = stageUp();
    d.publishedStageUp = up;
    if (d.viewState && d.viewState->viewCamera())
        d.viewState->viewCamera()->setCameraUp(up == Session::StageUp::Y ? ViewCamera::Y : ViewCamera::Z);
    Q_EMIT d.session->stageUpChanged(up);
}

void
SessionPrivate::syncStageMetadata(const NoticeBatch& batch)
{
    for (const NoticeEntry& entry : batch.entries) {
        if (entry.path == SdfPath::AbsoluteRootPath()) {
            // Root ordering and other metadata also resync '/'. Preserve the
            // user's camera orientation unless the authored axis really changed.
            if (stageUp() != d.publishedStageUp)
                syncStageUp();
            return;
        }
    }
}

GfBBox3d
SessionPrivate::boundingBox()
{
    PerfScope perfScope("session.bounding_box");
    WRITE_LOCKER(locker, &d.stageLock, "stageLock");

    if (!d.stage)
        return GfBBox3d();

    if (!d.bboxDirty.load())
        return d.bbox;

    // StageWatcher invalidates synchronously on USD changes. CacheGuard clears
    // only stale entries, retaining valid bounds already computed by a caller.
    if (d.mask.isEmpty()) {
        bbox::CacheGuard cache;
        d.bbox = cache.ComputeWorldBound(d.stage->GetPseudoRoot());
    }
    else {
        // stage::boundingBox also uses the shared bbox cache.
        d.bbox = stage::boundingBox(d.stage, d.mask);
    }
    d.bboxDirty.store(false);
    return d.bbox;
}

GfBBox3d
SessionPrivate::boundingBox(const QList<SdfPath>& paths)
{
    READ_LOCKER(locker, &d.stageLock, "stageLock");
    if (!d.stage || paths.isEmpty())
        return GfBBox3d();

    return stage::geometryBounds(d.stage, paths);
}

bool
SessionPrivate::needsBoundingBoxUpdate(const NoticeBatch& batch) const
{
    for (const NoticeEntry& entry : batch.entries) {
        if (entry.resolvedAssetPathsResynced)
            return true;

        using ResyncType = UsdNotice::ObjectsChanged::PrimResyncType;
        switch (entry.primResyncType) {
        case ResyncType::Invalid: break;
        case ResyncType::RenameSource:
        case ResyncType::RenameDestination:
            // A pure rename changes namespace paths, not world-space bounds.
            break;
        default: return true;
        }

        if (entry.changedInfoOnly && !entry.path.IsPropertyPath())
            return true;
        if (entry.path.IsPropertyPath()) {
            const auto& name = entry.path.GetName();
            if (name.rfind("xformOp:", 0) == 0 || name == "xformOpOrder" || name == "points" || name == "extent"
                || name == "extentsHint" || name == "visibility" || name == "purpose" || name == "radius"
                || name == "height" || name == "size" || name == "widths" || name == "axis" || name == "positions"
                || name == "orientations" || name == "scales" || name == "protoIndices")
                return true;
        }
    }
    return false;
}

void
SessionPrivate::updatePrims(const NoticeBatch& batch)
{
    PerfScope perfScope("session.update_prims");
    if (batch.entries.isEmpty())
        return;

    d.bboxDirty.store(true);

    if (d.changeDepth > 0 || d.primsUpdate == Session::PrimsUpdate::Deferred) {
        d.pendingNotices.entries.append(batch.entries);
        return;
    }
    const bool updateBBox = needsBoundingBoxUpdate(batch);
    syncStageMetadata(batch);
    if (updateBBox) {
        const GfBBox3d bbox = boundingBox();
        Q_EMIT d.session->primsChanged(batch);
        Q_EMIT d.session->boundingBoxChanged(bbox);
    }
    else {
        Q_EMIT d.session->primsChanged(batch);
    }
}


void
SessionPrivate::flushPrims()
{
    PerfScope perfScope("session.flush_prims");
    if (d.stageWatcher) {
        const NoticeBatch watcherBatch = d.stageWatcher->takePending();
        if (!watcherBatch.entries.isEmpty())
            d.pendingNotices.entries.append(watcherBatch.entries);
    }
    if (d.pendingNotices.entries.isEmpty())
        return;

    NoticeBatch batch;
    if (d.pendingNotices.entries.size() < 2) {
        batch = d.pendingNotices;
    }
    else {
        batch.entries.reserve(d.pendingNotices.entries.size());
        QHash<SdfPath, qsizetype> infoOnlyIndexByPath;

        for (const NoticeEntry& entry : d.pendingNotices.entries) {
            const bool mergeOnly = entry.changedInfoOnly && !entry.path.IsEmpty() && entry.associatedPath.IsEmpty()
                                   && !entry.resolvedAssetPathsResynced
                                   && entry.primResyncType == UsdNotice::ObjectsChanged::PrimResyncType::Invalid;

            if (!mergeOnly) {
                infoOnlyIndexByPath.clear();
                batch.entries.append(entry);
                continue;
            }

            const auto existing = infoOnlyIndexByPath.constFind(entry.path);
            if (existing == infoOnlyIndexByPath.cend()) {
                infoOnlyIndexByPath.insert(entry.path, batch.entries.size());
                batch.entries.append(entry);
                continue;
            }

            NoticeEntry& merged = batch.entries[*existing];
            for (const TfToken& field : entry.changedFields) {
                if (std::find(merged.changedFields.begin(), merged.changedFields.end(), field)
                    == merged.changedFields.end())
                    merged.changedFields.push_back(field);
            }
        }
    }
    d.pendingNotices.entries.clear();
    d.bboxDirty.store(true);
    syncStageMetadata(batch);
    const bool updateBBox = needsBoundingBoxUpdate(batch);
    if (updateBBox) {
        const GfBBox3d bbox = boundingBox();
        Q_EMIT d.session->primsChanged(batch);
        Q_EMIT d.session->boundingBoxChanged(bbox);
    }
    else {
        Q_EMIT d.session->primsChanged(batch);
    }
}

void
SessionPrivate::updateStage(bool documentRetargeted)
{
    PerfScope perfScope("session.publish_stage");
    UsdStageRefPtr stage;
    Session::LoadPolicy loadPolicy;
    Session::StageStatus stageStatus;
    SdfLayerHandle editLayer;
    GfBBox3d bbox;
    {
        READ_LOCKER(locker, &d.stageLock, "stageLock");
        stage = d.stage;
        loadPolicy = d.loadPolicy;
        stageStatus = d.stageStatus;
        editLayer = d.stage ? d.stage->GetEditTarget().GetLayer() : SdfLayerHandle();
        bbox = d.bbox;
    }
    if (documentRetargeted)
        Q_EMIT d.session->stageRetargeted(stage);
    else
        Q_EMIT d.session->stageChanged(stage, loadPolicy, stageStatus);
    Q_EMIT d.session->editLayerChanged(editLayer);
    if (documentRetargeted)
        Q_EMIT d.session->stageUpChanged(stageUp());
    else
        syncStageUp();
    Q_EMIT d.session->boundingBoxChanged(bbox);
}

Session::Session()
    : p(new SessionPrivate())
{
    p->d.session = this;
    p->init();
}

Session::Session(const QString& filename, Session::LoadPolicy loadPolicy)
    : p(new SessionPrivate())
{
    p->d.session = this;
    p->init();
    loadFromFile(filename, loadPolicy);
}

Session::Session(const Session& other)
    : p(other.p)
{}

Session::~Session() = default;

void
Session::beginProgressBlock(const QString& name, size_t count)
{
    p->beginProgressBlock(name, count);
}

void
Session::updateProgressNotify(const Notify& notify, size_t completed)
{
    p->updateProgressNotify(notify, completed);
}

void
Session::cancelProgressBlock()
{
    p->cancelProgressBlock();
}

void
Session::endProgressBlock()
{
    p->endProgressBlock();
}

bool
Session::isProgressBlockCancelled() const
{
    return p->isProgressBlockCancelled();
}

bool
Session::newStage(Session::LoadPolicy policy)
{
    return p->newStage(policy);
}


bool
Session::loadFromFile(const QString& filename, Session::LoadPolicy loadPolicy, bool interactive)
{
    return p->loadFromFile(filename, loadPolicy, interactive);
}

bool
Session::saveToFile(const QString& filename)
{
    return p->saveToFile(filename);
}

bool
Session::saveLayer(const QString& identifier)
{
    return p->saveLayer(identifier);
}

bool
Session::saveLayerAs(const QString& identifier, const QString& filename)
{
    return p->saveLayerAs(identifier, filename);
}

bool
Session::copyLayerToFile(const QString& identifier, const QString& filename)
{
    return p->copyLayerToFile(identifier, filename);
}

bool
Session::copyToFile(const QString& filename)
{
    return p->copyToFile(filename);
}

UsdStageRefPtr
Session::snapshot() const
{
    READ_LOCKER(locker, stageLock(), "stageLock");
    return p->d.stage ? fileformats::snapshot(p->d.stage) : UsdStageRefPtr();
}

UsdStageRefPtr
Session::snapshotPaths(const QList<SdfPath>& paths) const
{
    return p->snapshotPaths(paths);
}

bool
Session::flattenToFile(const QString& filename)
{
    READ_LOCKER(locker, stageLock(), "stageLock");
    if (!p->d.stage || filename.isEmpty() || fileformats::isRemoteIdentifier(filename))
        return false;
    try {
        if (fileformats::isPackageExport(filename))
            return fileformats::write(p->d.stage, filename);
        return p->d.stage->Export(QStringToString(QFileInfo(filename).absoluteFilePath()));
    } catch (const std::exception&) {
        return false;
    }
}

bool
Session::flattenPathsToFile(const QList<SdfPath>& paths, const QString& filename)
{
    if (filename.isEmpty() || fileformats::isRemoteIdentifier(filename))
        return false;
    try {
        const auto stage = p->snapshotPaths(paths);
        if (stage && fileformats::isPackageExport(filename))
            return fileformats::write([&stage]() { return stage; }, filename);
        return stage && stage->GetRootLayer()->Export(QStringToString(QFileInfo(filename).absoluteFilePath()));
    } catch (const std::exception&) {
        return false;
    }
}

bool
Session::loadState(const QString& filename)
{
    return p->loadState(filename);
}

bool
Session::saveState(const QString& filename)
{
    return p->saveState(filename);
}

QColor
Session::layerColor(const QString& identifier) const
{
    READ_LOCKER(locker, stageLock(), "stageLock");
    if (!p->d.stage || identifier.isEmpty())
        return {};
    const QString root = QString::fromStdString(p->d.stage->GetRootLayer()->GetIdentifier());
    return p->d.stateColors.value(identifier == root ? QStringLiteral("$root") : identifier);
}

void
Session::setLayerColor(const QString& identifier, const QColor& color)
{
    {
        WRITE_LOCKER(locker, stageLock(), "stageLock");
        if (!p->d.stage || identifier.isEmpty())
            return;
        const QString root = QString::fromStdString(p->d.stage->GetRootLayer()->GetIdentifier());
        const QString key = identifier == root ? QStringLiteral("$root") : identifier;
        const QColor opaque = color.isValid() ? QColor(color.red(), color.green(), color.blue()) : QColor();
        if (p->d.stateColors.value(key) == opaque)
            return;
        if (opaque.isValid())
            p->d.stateColors.insert(key, opaque);
        else
            p->d.stateColors.remove(key);
        p->markStateDirty();
    }
    Q_EMIT colorsChanged();
}

void
Session::notifyLayerPermissionChanged(const SdfLayerHandle& layer)
{
    {
        WRITE_LOCKER(locker, stageLock(), "stageLock");
        if (!p->d.stage || !layer)
            return;
        const QString identifier = QString::fromStdString(layer->GetIdentifier());
        if (layer->PermissionToEdit())
            p->d.stateLockedLayers.remove(identifier);
        else
            p->d.stateLockedLayers.insert(identifier, SdfLayerRefPtr(layer));
        p->markStateDirty();
    }
}

bool
Session::isStateDirty() const
{
    return p->d.sessionStateDirty.load();
}

void
Session::setPreserveState(bool enabled)
{
    p->setPreserveState(enabled);
}

bool
Session::reload()
{
    return p->reload();
}

bool
Session::close()
{
    return p->close();
}

bool
Session::isLoaded() const
{
    return p->isLoaded();
}

Session::StageUp
Session::stageUp()
{
    return p->stageUp();
}


void
Session::setStageUp(Session::StageUp stageUp)
{
    p->setStageUp(stageUp);
}

QList<SdfPath>
Session::mask() const
{
    READ_LOCKER(locker, stageLock(), "stageLock");
    return p->d.mask;
}

void
Session::setMask(const QList<SdfPath>& paths)
{
    p->setMask(paths);
}

void
Session::notifyRedraw()
{
    Q_EMIT redrawRequested();
}

void
Session::notifyStatus(Notify::Status status, const QString& message, const QString& details)
{
    Q_EMIT notifyStatusChanged(status, message, details);
}

GfBBox3d
Session::boundingBox()
{
    return p->boundingBox();
}

GfBBox3d
Session::boundingBox(const QList<SdfPath>& paths)
{
    return p->boundingBox(paths);
}

Session::LoadPolicy
Session::loadPolicy() const
{
    READ_LOCKER(locker, stageLock(), "stageLock");
    return p->d.loadPolicy;
}

QVariantMap
Session::httpCacheSettings() const
{
    return http::cacheSettings();
}

bool
Session::setHttpCacheSettings(const QVariantMap& settings)
{
    return http::setCacheSettings(settings);
}

bool
Session::clearHttpCache()
{
    return http::clearCache();
}

QString
Session::filename() const
{
    READ_LOCKER(locker, stageLock(), "stageLock");
    return p->d.filename;
}

UsdStageRefPtr
Session::auxiliary() const
{
    READ_LOCKER(locker, auxiliaryLock(), "auxiliaryLock");
    return p->d.auxiliary;
}


UsdStageRefPtr
Session::auxiliaryUnsafe() const
{
    return p->d.auxiliary;
}

QReadWriteLock*
Session::auxiliaryLock() const
{
    return &p->d.auxiliaryLock;
}

UsdStageRefPtr
Session::stage() const
{
    READ_LOCKER(locker, stageLock(), "stageLock");
    return p->d.stage;
}

UsdStageRefPtr
Session::stageUnsafe() const
{
    return p->d.stage;
}

bool
Session::setEditLayer(const SdfLayerHandle& layer)
{
    SdfLayerHandle changedLayer;
    {
        WRITE_LOCKER(locker, stageLock(), "stageLock");
        if (!p->d.stage || !layer || !p->d.stage->HasLocalLayer(layer))
            return false;

        const UsdEditTarget target = p->d.stage->GetEditTargetForLocalLayer(layer);
        if (!target.GetLayer())
            return false;

        if (p->d.stage->GetEditTarget().GetLayer() == target.GetLayer())
            return true;

        p->d.stage->SetEditTarget(target);
        changedLayer = target.GetLayer();
        p->markStateDirty();
    }

    Q_EMIT editLayerChanged(changedLayer);
    return true;
}

QReadWriteLock*
Session::stageLock() const
{
    return &p->d.stageLock;
}

CommandStack*
Session::commandStack() const
{
    return p->d.commandStack.data();
}

SelectionList*
Session::selectionList() const
{
    return p->d.selectionList.data();
}

ViewState*
Session::viewState() const
{
    return p->d.viewState.data();
}

Session::PrimsUpdate
Session::primsUpdate() const
{
    READ_LOCKER(locker, stageLock(), "stageLock");
    return p->d.primsUpdate;
}

void
Session::setPrimsUpdate(PrimsUpdate update)
{
    bool flush = false;
    {
        WRITE_LOCKER(locker, stageLock(), "stageLock");
        if (p->d.primsUpdate == update)
            return;
        p->d.primsUpdate = update;
        flush = update == Session::PrimsUpdate::Immediate;
    }
    if (flush)
        p->flushPrims();
}

}  // namespace stageviz
