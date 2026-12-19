// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell
// https://github.com/mikaelsundell/stageviz

#pragma once

#include "notice.h"
#include "stageviz.h"
#include <QColor>
#include <QExplicitlySharedDataPointer>
#include <QMap>
#include <QObject>
#include <QReadWriteLock>
#include <QStringList>
#include <QVariant>
#include <pxr/base/gf/bbox3d.h>
#include <pxr/usd/usd/stage.h>

PXR_NAMESPACE_USING_DIRECTIVE

namespace stageviz {

class CommandStack;
class SelectionList;
class ViewState;
class SessionPrivate;

/**
 * @class Session
 * @brief Central session managing the USD stage and scene state.
 *
 * Provides access to the currently loaded USD stage and maintains
 * application state such as progress notifications, scene masks,
 * bounding boxes, and status messages. The model acts as a shared
 * data source for viewer components like the stage tree, render
 * view, and property inspector.
 *
 * Session instances use implicit sharing and thread-safe access
 * to the underlying USD stage.
 */
class Session : public QObject {
    Q_OBJECT
public:
    /**
     * @brief Stage loading policy.
     */
    enum LoadPolicy {
        /**
         * @brief Fully load the stage, including payloads.
         */
        All,
        /**
         * @brief Open the stage without loading payloads.
         */
        None
    };

    /**
     * @brief Progress block state.
     */
    enum ProgressMode {
        /**
         * @brief No progress operation running.
         */
        Idle,
        /**
         * @brief Progress operation active.
         */
        Running
    };

    /**
     * @brief Controls how prim changes are propagated.
     */
    enum PrimsUpdate {
        /**
         * @brief Emit prim changes immediately.
         */
        Immediate,
        /**
         * @brief Buffer and emit changes on flush.
         */
        Deferred
    };

    /**
     * @brief Stage loading status.
     */
    enum StageStatus {
        /**
         * @brief Stage successfully loaded.
         */
        Loaded,
        /**
         * @brief Stage loading failed.
         */
        Failed,
        /**
         * @brief Stage has been closed.
         */
        Closed
    };

    /**
     * @brief Stage up axis.
     */
    enum StageUp {
        /**
         * @brief Y-up.
         */
        Y,
        /**
         * @brief Z-up.
         */
        Z,
    };

public:
    /**
     * @struct Notify
     * @brief Progress notification payload.
     *
     * Used to describe updates emitted during long-running
     * operations such as stage loading or export tasks.
     */
    struct Notify {
        enum class Status { Success, Progress, Warning, Error };

        /**
         * @brief Notification message.
         */
        QString message;
        /**
         * @brief Associated prim paths.
         */
        QList<SdfPath> paths;
        /**
         * @brief Additional metadata.
         */
        QVariantMap details;
        /**
         * @brief Notification severity.
         */
        Status status = Status::Success;

        Notify() = default;

        Notify(const QString& msg, const QList<SdfPath>& p = {}, Status s = Status::Success, const QVariantMap& d = {})
            : message(msg)
            , paths(p)
            , details(d)
            , status(s)
        {}
    };

public:
    /**
     * @brief Constructs an empty session.
     */
    Session();

    /**
     * @brief Constructs and loads a stage from file.
     *
     * @param filename USD file to load.
     * @param policy Stage loading policy.
     */
    Session(const QString& filename, LoadPolicy policy = LoadPolicy::All);

    /**
     * @brief Copy constructor.
     */
    Session(const Session& other);

    /**
     * @brief Destroys the Session instance.
     */
    ~Session();

    /**
     * @name Progress Reporting
     */
    /**
     * @{
     */

    /**
     * @brief Begins a progress block.
     *
     * @param name Name of the progress operation.
     * @param count Expected number of steps.
     */
    void beginProgressBlock(const QString& name, size_t count = 0);

    /**
     * @brief Updates progress with a notification.
     *
     * @param notify Notification payload.
     * @param completed Number of completed steps.
     */
    void updateProgressNotify(const Notify& notify, size_t completed);

    /**
     * @brief Cancels the active progress block.
     */
    void cancelProgressBlock();

    /**
     * @brief Ends the current progress block.
     */
    void endProgressBlock();

    /**
     * @brief Returns whether the progress block has been cancelled.
     */
    bool isProgressBlockCancelled() const;

    /**
     * @}
     */

    /**
     * @name Stage Operations
     */
    /**
     * @{
     */

    /**
     * @brief Creates a new empty USD stage in memory.
     *
     * Clears any existing stage and initializes a fresh one.
     *
     * @param policy Initial payload loading policy.
     * @return True if creation succeeded.
     */
    bool newStage(LoadPolicy policy = LoadPolicy::All);

    /**
     * @brief Loads USD or imports a registered external format as an anonymous USD document.
     *
     * @param filename File to load.
     * @param policy Stage loading policy.
     * @param interactive Allow a plugin settings dialog for this single file.
     *
     * @return True if loading succeeded.
     */
    bool loadFromFile(const QString& filename, LoadPolicy policy = LoadPolicy::All, bool interactive = false);

    /**
     * @brief Saves the root document and modified file-backed local sublayers.
     *
     * Backing layers use USD's save path and retain a recovery export on write
     * failure. Earlier successful layer writes are not rolled back. Save As
     * anchors root-layer asset paths to their original location. Anonymous
     * sublayers require a filename first. An unchanged root file is not rewritten.
     * Remembered state is saved alongside the root when preservation is enabled.
     *
     * @param filename Destination root-layer filename.
     * @return True if all required layer and optional session-state writes succeed.
     */
    bool saveToFile(const QString& filename);

    /**
     * @brief Saves one file-backed local layer in the current stage.
     *
     * Anonymous layers cannot be saved individually until they have a file
     * backing path. Saving a named root layer also saves its companion state
     * when preservation is enabled; saving a sublayer does not.
     *
     * @param identifier Identifier of a layer in the current local layer stack.
     * @return True if the layer was saved successfully.
     */
    bool saveLayer(const QString& identifier);

    /**
     * @brief Saves one local layer to a new file and retargets the live stage to it.
     *
     * For a sublayer, parent sublayer references are updated in memory. Those
     * parent layers become dirty and must be saved separately to persist the
     * new references. Saving the root layer does not save its sublayers.
     *
     * @param identifier Identifier of a layer in the current local layer stack.
     * @param filename Destination filename.
     * @return True if the layer was saved and retargeted successfully.
     */
    bool saveLayerAs(const QString& identifier, const QString& filename);

    /**
     * @brief Exports one local layer to a new file without changing the stage.
     *
     * Asset paths retain their original anchors.
     * @param identifier Identifier of a layer in the current local layer stack.
     * @param filename Destination filename.
     * @return True if the layer copy was exported successfully.
     */
    bool copyLayerToFile(const QString& identifier, const QString& filename);

    /**
     * @brief Exports a root-layer copy without changing the current filename.
     *
     * Asset paths retain their original anchors. Dirty sublayers are not saved.
     * @param filename Destination for the root-layer copy.
     * @return True if the copy and optional session-state write succeed.
     */
    bool copyToFile(const QString& filename);

    /**
     * @brief Returns an isolated, composed in-memory snapshot under the stage read lock.
     *
     * @return Anonymous USD stage, or null when no stage is loaded.
     */
    UsdStageRefPtr snapshot() const;

    /**
     * @brief Snapshots selected prim hierarchies and their dependencies entirely in memory.
     *
     * Preserves session opinions, muted layers, resolver context and payload load rules.
     * Removes metadata references to omitted roots without modifying the source.
     *
     * @param paths Root prim paths to include.
     * @return Anonymous USD stage, or null for an empty selection or unavailable stage.
     */
    UsdStageRefPtr snapshotPaths(const QList<SdfPath>& paths) const;

    /**
     * @brief Flattens the entire stage to a file.
     */
    bool flattenToFile(const QString& filename);

    /**
     * @brief Exports the composed content of selected prim hierarchies.
     *
     * The export preserves session-layer opinions, muted layers, resolver
     * context, and payload load rules. Population expands to include dependencies.
     * An omitted default prim and missing root-order names are removed from the
     * exported metadata without modifying the source stage.
     *
     * @param paths Root prim paths to include; an empty selection fails.
     * @param filename Destination flattened USD file.
     * @return True if export succeeds.
     */
    bool flattenPathsToFile(const QList<SdfPath>& paths, const QString& filename);

    /**
     * @brief Loads Stageviz state from a companion session file.
     *
     * Restores view settings, payload load rules, layer muting, locks and edit target
     * without changing the authored USD layer files.
     */
    bool loadState(const QString& filename);

    /**
     * @brief Saves Stageviz state to a companion session file.
     *
     * Stores view settings, payload load rules, layer muting, locks and edit target
     * separately from the authored USD layer files.
     */
    bool saveState(const QString& filename);

    /**
     * @brief Returns whether Stageviz session state has changed since it was saved.
     *
     * Camera/view settings, payload load rules, layer muting, locks, edit target and colors
     * belong to the root-stage companion file, independently of the edit layer.
     */
    bool isStateDirty() const;

    /**
     * @brief Enables saving and restoring the companion Stageviz session file.
     *
     * The file stores application state, including muted layers; USD stage files
     * do not persist the stage's mute list.
     */
    void setPreserveState(bool enabled);

    /**
     * @brief Reloads the currently opened stage.
     */
    bool reload();

    /**
     * @brief Closes the current stage.
     */
    bool close();

    /**
     * @brief Returns whether a stage is currently loaded.
     */
    bool isLoaded() const;

    /**
     * @}
     */

    /**
     * @name Auxiliary Stage
     */
    /**
     * @{
     */

    /**
     * @brief Returns the Stageviz-owned auxiliary USD stage.
     *
     * The auxiliary stage is an in-memory stage kept separate from the
     * primary document stage returned by stage(). It is intended for
     * Stageviz-owned scene content such as override materials, guides,
     * helpers, diagnostics, manipulators, and other non-document data.
     *
     * Content on the auxiliary stage is not part of the document layer stack
     * and is therefore not included in normal document save, export, outliner,
     * bounding-box, or change-tracking operations.
     */
    UsdStageRefPtr auxiliary() const;

    /**
     * @brief Returns the auxiliary USD stage without acquiring the auxiliary lock.
     *
     * The caller must already hold auxiliaryLock().
     */
    UsdStageRefPtr auxiliaryUnsafe() const;

    /**
     * @brief Returns the lock used for thread-safe access to the auxiliary stage.
     */
    QReadWriteLock* auxiliaryLock() const;

    /**
     * @}
     */

    /**
     * @name Scene State
     */
    /**
     * @{
     */

    /**
     * @brief Returns the current mask.
     */
    QList<SdfPath> mask() const;

    /**
     * @brief Sets the active prim mask.
     */
    void setMask(const QList<SdfPath>& paths);

    /**
     * @brief Returns the current stage up axis.
     */
    StageUp stageUp();

    /**
     * @brief Sets the stage up axis.
     */
    void setStageUp(StageUp stageUp);

    /**
     * @brief Returns the current loading policy.
     */
    LoadPolicy loadPolicy() const;

    /**
     * @brief Returns the scene bounding box.
     */
    GfBBox3d boundingBox();

    /**
     * @brief Returns the combined bounding box for the specified prim paths.
     */
    GfBBox3d boundingBox(const QList<SdfPath>& paths);

    /**
     * @brief Returns the application's HTTP cache directory, limits, and current usage.
     *
     * The resolver is shared by sessions in this process. Directory is the active
     * absolute path; temporary indicates whether it is removed on exit.
     */
    QVariantMap httpCacheSettings() const;

    /**
     * @brief Configures the shared HTTP cache without modifying USD or undo history.
     *
     * @param settings Optional directory, maxBytes, and maxAgeSeconds fields.
     * An empty directory restores temporary storage. A zero size limit is unlimited.
     * @return Whether the directory and settings were accepted and eviction succeeded.
     */
    bool setHttpCacheSettings(const QVariantMap& settings);

    /**
     * @brief Clears unused HTTP downloads, retaining files still leased by USD.
     *
     * @return Whether all attempted cache-file removals succeeded.
     */
    bool clearHttpCache();

    /**
     * @brief Returns the current stage filename.
     */
    QString filename() const;

    /**
     * @brief Returns the active USD stage.
     */
    UsdStageRefPtr stage() const;

    /**
     * @brief Returns the active USD stage without acquiring the stage lock.
     *
     * The caller must already hold stageLock().
     */
    UsdStageRefPtr stageUnsafe() const;

    /**
 * @brief Sets the active edit layer.
 *
 * @param layer Local layer to use for authoring.
 * @return True if the edit layer was set successfully.
 */
    bool setEditLayer(const SdfLayerHandle& layer);

    /**
     * @brief Returns a layer's session-only display color, or an invalid color.
     *
     * @param identifier USD layer identifier.
     */
    QColor layerColor(const QString& identifier) const;

    /**
     * @brief Sets a layer's display color without modifying USD data.
     *
     * Colors are persisted in session state. An invalid color clears the choice.
     * @param identifier USD layer identifier.
     * @param color Display color, or an invalid color to clear it.
     */
    void setLayerColor(const QString& identifier, const QColor& color);


    /**
     * @brief Returns the stage lock used for thread-safe access.
     */
    QReadWriteLock* stageLock() const;

    /**
     * @}
     */

    /**
     * @brief Returns the current prim update behavior.
     */
    PrimsUpdate primsUpdate() const;

    /**
     * @brief Sets how prim changes are propagated.
     *
     * Deferred buffers changes. Switching to Immediate flushes pending
     * changes.
     */
    void setPrimsUpdate(PrimsUpdate policy);

    /**
     * @name Command State
     */
    /**
     * @{
     */

    /**
     * @brief Returns the command stack used for undo and redo.
     */
    CommandStack* commandStack() const;

    /**
     * @}
     */

    /**
     * @name View State
     */
    /**
     * @{
     */

    /**
     * @brief Returns the shared selection state.
     */
    SelectionList* selectionList() const;

    /**
     * @brief Returns the shared viewport state.
     */
    ViewState* viewState() const;

    /**
     * @}
     */

    /**
     * @brief Requests a redraw of views connected to this session.
     */
    void notifyRedraw();

    /**
     * @brief Records an undoable command's layer permission change in session state.
     *
     * Retains locked layers while muted. Command-stack notifications refresh the UI.
     */
    void notifyLayerPermissionChanged(const SdfLayerHandle& layer);

    /**
     * @brief Sets a textual status message.
     */
    void notifyStatus(Notify::Status status, const QString& message, const QString& details = QString());

Q_SIGNALS:
    /**
     * @brief Emitted when a progress block begins or ends.
     */
    void progressBlockChanged(const QString& name, ProgressMode mode);

    /**
     * @brief Emitted when progress updates occur.
     */
    void progressNotifyChanged(const Notify& notify, size_t completed, size_t expected);

    /**
     * @brief Emitted when the scene bounding box changes.
     */
    void boundingBoxChanged(const GfBBox3d& bbox);

    /**
     * @brief Emitted when the prim mask changes.
     */
    void maskChanged(const QList<SdfPath>& paths);

    /**
     * @brief Emitted when prims are modified using a structured USD notice batch.
     */
    void primsChanged(const NoticeBatch& batch);

    /**
     * @brief
     * Emitted when the stage changes.
     */
    void stageChanged(UsdStageRefPtr stage, LoadPolicy policy, StageStatus status);

    /**
     * @brief
     * Replaces stageChanged after first save or Save As to preserve UI state.
     */
    void stageRetargeted(UsdStageRefPtr stage);

    /**
     * @brief
     * Brackets a USD update while retaining render resources.
     *
     * Runs on the session thread with the stage locked; listeners must not
     * acquire that lock or process Qt events.
     *
     * @param stage Source on begin; committed on end.
     * @param begin Starts or ends the update.
     * @param equivalent Whether rendered composition is unchanged.
     */
    void stageRetargeting(UsdStageRefPtr stage, bool begin, bool equivalent);

    /**
     * @brief Emitted when the active Stageviz edit layer changes.
     *
     * Changing the edit layer changes where future authoring is written but
     * does not itself modify the composed USD stage.
     */
    void editLayerChanged(SdfLayerHandle layer);

    /**
     * @brief Emitted when session layer display colors change.
     */
    void colorsChanged();

    /**
     * @brief Emitted when layer editing permissions are restored from state.
     */
    void layerPermissionsChanged();

    /**
     * @brief Emitted when the companion-state dirty flag changes.
     *
     * Notifications are queued and coalesced across repeated camera changes.
     */
    void stateDirtyChanged(bool dirty);

    /**
     * @brief Emitted after remembered state is saved, even if its dirty flag was already clear.
     */
    void stateSaved();

    /**
     * @brief Emitted when layers are muted or unmuted on the current stage.
     */
    void layerMutingChanged(const QStringList& mutedLayers, const QStringList& unmutedLayers);

    /**
     * @brief Emitted when the Stageviz-owned auxiliary USD stage changes.
     */
    void auxiliaryChanged(UsdStageRefPtr auxiliary);

    /**
     * @brief Emitted when the stage up axis changes.
     */
    void stageUpChanged(StageUp stageUp);

    /**
     * @brief Emitted preservation of state changes.
     */
    void preserveStateChanged(bool enabled);

    /**
     * @brief Emitted when a redraw is requested.
     */
    void redrawRequested();

    /**
     * @brief Emitted when the status message changes.
     */
    void notifyStatusChanged(Notify::Status status, const QString& message, const QString& details);

private:
    QExplicitlySharedDataPointer<SessionPrivate> p;
};

}  // namespace stageviz
