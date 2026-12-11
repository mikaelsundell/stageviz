// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
#include <any>
#include <functional>
#include <optional>
#include <pxr/usd/usd/stage.h>

namespace stageviz::fileformats {
/**
 * @brief Describes a native or language-adapted file converter.
 *
 * Options are opaque provider-owned data passed from settings to conversion.
 * A missing settings result cancels the operation; silent imports reuse the
 * last successful options. Loaders return USD stages; savers receive isolated USD stages
 * and write external files at the supplied destinations. Callbacks may throw
 * std::exception on failure. All registry operations run on the application thread.
 */
struct Format {
    using Options = std::any;
    using Load = std::function<pxr::UsdStageRefPtr(const QString&, const Options&)>;
    using Save = std::function<void(const pxr::UsdStageRefPtr&, const QString&, const Options&)>;
    using Settings = std::function<std::optional<Options>(const QString&, const QString&)>;
    QString name;
    QStringList extensions;
    /**
     * @brief
     * Overrides the shared extensions for reading; an empty list disables reading.
     */
    std::optional<QStringList> readExtensions;
    /**
     * @brief
     * Overrides the shared extensions for writing; an empty list disables writing.
     */
    std::optional<QStringList> writeExtensions;
    Load loader;
    Save saver;
    Settings settings;
    // Optional identity used to release only this provider's registrations.
    const void* provider = nullptr;
    // Optional persistence adapters; an empty encoding keeps options session-only.
    using EncodeOptions = std::function<std::optional<QByteArray>(const Options&)>;
    using DecodeOptions = std::function<Options(const QByteArray&)>;
    EncodeOptions encodeOptions;
    DecodeOptions decodeOptions;
};

/**
 * @brief
 * Returns a format's remembered import options, or an empty value for defaults.
 *
 * Options with persistence adapters are restored through the application settings.
 * The application thread must own all accesses to the converter registry.
 */
Format::Options
importOptions(const QString& name);

/**
 * @brief
 * Remembers import options for a registered format and persists supported values.
 *
 * @param name Registered converter name.
 * @param options Values to use for subsequent silent imports.
 */
void
setImportOptions(const QString& name, const Format::Options& options);

/**
 * @brief Registers a converter, rejecting invalid or conflicting names/extensions.
 */
void
registerFormat(Format format);

/**
 * @brief Removes a registration without invalidating existing imported USD stages.
 */
bool
unregisterFormat(const QString& name);

/**
 * @brief Releases registrations belonging to a non-null provider identity.
 */
void
unregisterProvider(const void* provider);

/**
 * @brief Returns metadata copies with callbacks omitted.
 */
struct Info {
    QString name;
    QStringList extensions;
    bool readable = false;
    bool writable = false;
    QStringList readExtensions;
    QStringList writeExtensions;
};

/**
 * @brief Lists registered converters in registration order.
 */
QList<Info>
formats();

/**
 * @brief Releases converter callbacks before providers such as Python shut down.
 */
void
clear();

/**
 * @brief Tests for a URI scheme while excluding single-letter Windows drive prefixes.
 */
bool
isRemoteIdentifier(const QString& identifier);

/**
 * @brief Preserves URI identifiers and makes filesystem paths absolute.
 */
QString
absoluteIdentifier(const QString& identifier);

/**
 * @brief Tests whether a filename uses an extension registered with OpenUSD.
 */
bool
isNative(const QString& filename);

/**
 * @brief Tests OpenUSD metadata and registered Stageviz converter capabilities.
 */
bool
supports(const QString& filename, bool writing = false);

/**
 * @brief Gets the default output extension from USD's registered format metadata.
 *
 * @param text Prefer USD's text format for newly created editable layers.
 */
QString
defaultExtension(bool text = false);

/**
 * @brief Builds file-dialog filters from OpenUSD and the Stageviz registry.
 *
 * @param writing Include only formats advertising write support; otherwise use read support.
 * @param nativeOnly Include only formats registered with OpenUSD.
 */
QString
filters(bool writing = false, bool nativeOnly = false);

/**
 * @brief
 * Identifies package destinations handled by the built-in USDZ exporter.
 */
bool
isPackageExport(const QString& filename);

/**
 * @brief
 * Builds export filters, including package exporters alongside writable plugins.
 */
QString
exportFilters();

/**
 * @brief Returns an isolated anonymous snapshot of the composed stage, entirely in memory.
 *
 * Includes session opinions and anchors resolved asset paths. Throws for an invalid stage.
 */
pxr::UsdStageRefPtr
snapshot(const pxr::UsdStageRefPtr& stage);
/**
 * @brief Imports an external file to an isolated anonymous USD stage, or returns null on cancellation.
 *
 * Native USD files open normally. Throws on conversion or validation failure.
 */
pxr::UsdStageRefPtr
read(const QString& filename, bool interactive = false, const QString& operation = QStringLiteral("open"));
/**
 * @brief Passes an isolated in-memory USD snapshot to a saver and atomically publishes its external file.
 *
 * Returns false on cancellation and throws on conversion or validation failure.
 */
bool
write(const pxr::UsdStageRefPtr& stage, const QString& filename, bool interactive = false);

/**
 * @brief Creates an isolated export snapshot only after settings are accepted.
 *
 * @param prepareSnapshot Returns an isolated, composed stage that the saver may edit.
 * The returned stage is passed directly to the saver without another snapshot.
 * Returns false on cancellation without invoking prepareSnapshot.
 */
bool
write(const std::function<pxr::UsdStageRefPtr()>& prepareSnapshot, const QString& filename, bool interactive = false);
}  // namespace stageviz::fileformats
