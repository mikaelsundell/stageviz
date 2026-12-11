// SPDX-License-Identifier: BSD-3-Clause
#include "fileformats.h"
#include "application.h"
#include "settings.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QTemporaryDir>
#include <QThread>
#include <QUrl>
#include <pxr/usd/ar/resolver.h>
#include <pxr/usd/ar/resolverContextBinder.h>
#include <pxr/usd/sdf/fileFormat.h>
#include <pxr/usd/sdf/usdFileFormat.h>
#include <pxr/usd/sdf/usdaFileFormat.h>
#include <pxr/usd/sdf/usdzFileFormat.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usdUtils/dependencies.h>
#include <pxr/usd/usdUtils/usdzPackage.h>
#include <stdexcept>

namespace stageviz::fileformats {
namespace {
    struct Registry {
        QList<Format> formats;
        QMap<QString, Format::Options> importOptions;
        bool busy = false;
    };

    Registry& registry()
    {
        static Registry value;
        return value;
    }

    void requireThread()
    {
        if (QCoreApplication::instance() && QThread::currentThread() != QCoreApplication::instance()->thread())
            throw std::runtime_error("File-format registry requires the application thread");
    }

    QStringList nativeExtensions(bool writing)
    {
        QStringList result;
        for (const std::string& extension : pxr::SdfFileFormat::FindAllFileFormatExtensions()) {
            const bool supported = writing ? pxr::SdfFileFormat::FormatSupportsWriting(extension)
                                           : pxr::SdfFileFormat::FormatSupportsReading(extension);
            if (supported)
                result.append(QString::fromStdString(extension));
        }
        // USD remains the default output while other registered formats are discovered.
        const QString preferred = defaultExtension();
        if (result.removeOne(preferred))
            result.prepend(preferred);
        return result;
    }

    QString extensionFor(const QString& path)
    {
        QString extension = QString::fromStdString(pxr::ArGetResolver().GetExtension(path.toStdString()));
        // Resolvers may use query parameters themselves. Fall back to the URL
        // path only if their extension still includes URL delimiters.
        if (isRemoteIdentifier(path) && (extension.contains('?') || extension.contains('#')))
            extension = QFileInfo(QUrl(path).path()).suffix();
        return extension.toLower();
    }

    Format packageFormat()
    {
        Format format;
        format.name = QStringLiteral("USDZ Package");
        const auto usd = pxr::SdfFileFormat::FindById(pxr::SdfUsdzFileFormatTokens->Id);

        if (usd)
            for (const auto& extension : usd->GetFileExtensions())
                format.extensions.append(QString::fromStdString(extension));

        format.saver = [](const pxr::UsdStageRefPtr& stage, const QString& destination, const Format::Options&) {
            pxr::ArResolverContextBinder binder(stage->GetPathResolverContext());
            QTemporaryDir working;
            if (!working.isValid())
                throw std::runtime_error("Could not create USDZ staging directory");
            const auto root = working.filePath(QStringLiteral("scene.") + defaultExtension()).toStdString();
            if (!stage->GetRootLayer()->Export(root))
                throw std::runtime_error("Could not prepare USDZ root layer");

            std::vector<pxr::SdfLayerRefPtr> layers;
            std::vector<std::string> assets, unresolved;
            const pxr::SdfAssetPath source(root);
            if (!pxr::UsdUtilsComputeAllDependencies(source, &layers, &assets, &unresolved))
                throw std::runtime_error("Could not inspect USDZ export dependencies");

            if (!unresolved.empty()) {
                QStringList missing;
                for (const auto& path : unresolved)
                    missing.append(QString::fromStdString(path));

                missing.removeDuplicates();
                qWarning().noquote() << "[USDZ] Skipping missing or unresolvable assets:\n" + missing.join('\n');
                // Only edit the serialized export copy. Leaving unresolved
                // references in it makes the package builder attempt to add
                // nonexistent files and fail the whole archive.
                const auto staging = pxr::SdfLayer::FindOrOpen(root);
                if (!staging)
                    throw std::runtime_error("Could not open USDZ staging layer");

                pxr::UsdUtilsModifyAssetPaths(staging, [&](const std::string& path) {
                    return missing.contains(QString::fromStdString(path)) ? std::string() : path;
                });
                if (!staging->Save())
                    throw std::runtime_error("Could not save USDZ staging layer");
            }
            if (!pxr::UsdUtilsCreateNewUsdzPackage(source, destination.toStdString()))
                throw std::runtime_error("Could not package USDZ assets");
        };
        return format;
    }

    Format find(const QString& path, bool writing)
    {
        const QString extension = extensionFor(path);
        for (const Format& format : registry().formats)
            if ((writing ? *format.writeExtensions : *format.readExtensions).contains(extension))
                return format;
        throw std::invalid_argument(
            (QString(writing ? "No saver registered for " : "No loader registered for ") + path).toStdString());
    }

    void requireIdle()
    {
        requireThread();
        if (registry().busy)
            throw std::runtime_error("Recursive file-format conversion is not supported");
    }

    QString absolutePath(const QString& path)
    {
        if (isRemoteIdentifier(path))
            return path;
        const QString expanded = path.startsWith("~/") ? QDir::home().filePath(path.mid(2)) : path;
        const QFileInfo info(expanded);
        return info.exists() ? info.canonicalFilePath() : info.absoluteFilePath();
    }

    Format namedFormat(const QString& name)
    {
        for (const auto& format : registry().formats)
            if (format.name == name)
                return format;
        throw std::invalid_argument("Unknown file format: " + name.toStdString());
    }

    QString optionsKey(const Format& format)
    {
        auto extensions = format.extensions;
        extensions.sort();
        const auto identity = (format.name + '\n' + extensions.join(';')).toUtf8();
        return "fileFormats/importOptions/" + QCryptographicHash::hash(identity, QCryptographicHash::Sha256).toHex();
    }

    Format::Options copyOptions(const Format& format, const Format::Options& options)
    {
        if (format.encodeOptions && format.decodeOptions) {
            const auto encoded = format.encodeOptions(options);
            if (encoded)
                return format.decodeOptions(*encoded);
        }
        return options;
    }

    Settings* optionSettings()
    {
        return qobject_cast<Application*>(QCoreApplication::instance()) ? stageviz::settings() : nullptr;
    }

    std::optional<Format::Options> settings(const Format& format, const QString& path, const QString& operation,
                                            bool interactive)
    {
        if (interactive && format.settings)
            return format.settings(path, operation);
        return operation == "export" ? Format::Options() : importOptions(format.name);
    }
}  // namespace

Format::Options
importOptions(const QString& name)
{
    requireThread();
    const auto format = namedFormat(name);
    auto& remembered = registry().importOptions;
    if (!remembered.contains(name)) {
        Format::Options options;
        if (auto* stored = optionSettings(); stored && format.decodeOptions) {
            const auto value = stored->value(optionsKey(format));
            if (value.isValid()) {
                try {
                    options = format.decodeOptions(value.toByteArray());
                } catch (const std::exception&) {
                    // Outdated or malformed preferences fall back to defaults.
                    stored->setValue(optionsKey(format), QVariant());
                }
            }
        }
        remembered.insert(name, options);
    }
    return copyOptions(format, remembered.value(name));
}

void
setImportOptions(const QString& name, const Format::Options& options)
{
    requireThread();
    const auto format = namedFormat(name);
    registry().importOptions.insert(name, copyOptions(format, options));
    if (auto* stored = optionSettings(); stored && format.encodeOptions && format.decodeOptions) {
        const auto encoded = format.encodeOptions(options);
        stored->setValue(optionsKey(format), encoded ? QVariant(*encoded) : QVariant());
    }
}

void
registerFormat(Format format)
{
    requireThread();
    if (format.name.trimmed().isEmpty() || format.name.contains(QRegularExpression("[();*?\\r\\n]")))
        throw std::invalid_argument("A nonempty file-format name without filter punctuation is required");
    auto normalize = [](const QStringList& values) {
        QStringList result;
        for (QString extension : values) {
            extension = extension.toLower();
            while (extension.startsWith('.'))
                extension.remove(0, 1);
            if (!QRegularExpression("^[a-z0-9][a-z0-9_-]*$").match(extension).hasMatch())
                throw std::invalid_argument("Use simple file extensions without wildcards");
            if (pxr::SdfFileFormat::FindAllFileFormatExtensions().count(extension.toStdString()))
                throw std::invalid_argument("Registered USD file-format extensions cannot be replaced");
            if (!result.contains(extension))
                result.append(extension);
        }
        return result;
    };
    const auto shared = normalize(format.extensions);
    auto capabilities = [&](const std::optional<QStringList>& values, bool callback) {
        const auto result = values ? normalize(*values) : (callback ? shared : QStringList());
        if (!result.isEmpty() && !callback)
            throw std::invalid_argument("Read/write extensions require a matching loader/saver");
        return result;
    };
    format.readExtensions = capabilities(format.readExtensions, bool(format.loader));
    format.writeExtensions = capabilities(format.writeExtensions, bool(format.saver));
    QStringList extensions = *format.readExtensions;
    for (const auto& extension : *format.writeExtensions)
        if (!extensions.contains(extension))
            extensions.append(extension);
    if (extensions.isEmpty())
        throw std::invalid_argument("File formats require readable or writable extensions and a matching callback");
    for (const Format& existing : registry().formats) {
        if (existing.name == format.name)
            throw std::invalid_argument("File-format name is already registered");
        for (const QString& extension : extensions)
            if (existing.extensions.contains(extension))
                throw std::invalid_argument("File-format extension is already registered");
    }
    format.extensions = extensions;
    registry().formats.append(std::move(format));
}

bool
unregisterFormat(const QString& name)
{
    requireThread();
    auto& entries = registry().formats;
    for (qsizetype i = 0; i < entries.size(); ++i)
        if (entries[i].name == name) {
            registry().importOptions.remove(name);
            entries.removeAt(i);
            return true;
        }
    return false;
}

void
unregisterProvider(const void* provider)
{
    requireThread();
    if (!provider)
        return;
    auto& entries = registry().formats;
    for (qsizetype i = entries.size(); i > 0; --i)
        if (entries[i - 1].provider == provider) {
            registry().importOptions.remove(entries[i - 1].name);
            entries.removeAt(i - 1);
        }
}

QList<Info>
formats()
{
    requireThread();
    QList<Info> result;
    for (const Format& format : registry().formats)
        result.append({ format.name, format.extensions, !format.readExtensions->isEmpty(),
                        !format.writeExtensions->isEmpty(), *format.readExtensions, *format.writeExtensions });
    return result;
}

void
clear()
{
    requireThread();
    registry().importOptions.clear();
    registry().formats.clear();
}

bool
isRemoteIdentifier(const QString& identifier)
{
    static const QRegularExpression scheme("^[A-Za-z][A-Za-z0-9+.-]+://");
    return scheme.match(identifier).hasMatch();
}

QString
absoluteIdentifier(const QString& identifier)
{
    return isRemoteIdentifier(identifier) ? identifier : QFileInfo(identifier).absoluteFilePath();
}

bool
isNative(const QString& filename)
{
    return pxr::SdfFileFormat::FindAllFileFormatExtensions().count(extensionFor(filename).toStdString()) != 0;
}

bool
supports(const QString& filename, bool writing)
{
    requireThread();
    if (writing && isRemoteIdentifier(filename))
        return false;

    if (isNative(filename)) {
        const std::string extension = extensionFor(filename).toStdString();
        return writing ? pxr::SdfFileFormat::FormatSupportsWriting(extension)
                       : pxr::SdfFileFormat::FormatSupportsReading(extension);
    }
    const QString extension = extensionFor(filename);
    for (const Format& format : registry().formats)
        if ((writing ? *format.writeExtensions : *format.readExtensions).contains(extension))
            return true;
    return false;
}

QString
defaultExtension(bool text)
{
    const auto format = pxr::SdfFileFormat::FindById(text ? pxr::SdfUsdaFileFormatTokens->Id
                                                          : pxr::SdfUsdFileFormatTokens->Id);
    if (format && format->SupportsWriting())
        return QString::fromStdString(format->GetPrimaryFileExtension());
    for (const auto& extension : pxr::SdfFileFormat::FindAllFileFormatExtensions())
        if (pxr::SdfFileFormat::FormatSupportsWriting(extension))
            return QString::fromStdString(extension);
    return {};
}

QString
filters(bool writing, bool nativeOnly)
{
    requireThread();
    QStringList result;
    QStringList patterns;
    auto append = [&](const QString& name, const QStringList& extensions) {
        QStringList entry;
        for (const QString& extension : extensions)
            entry.append("*." + extension);
        patterns.append(entry);
        result.append(QString("%1 (%2)").arg(name, entry.join(' ')));
    };
    const QStringList extensions = nativeExtensions(writing);
    if (!extensions.isEmpty())
        append("USD Files", extensions);
    if (!nativeOnly)
        for (const Format& format : registry().formats)
            if (const auto& supported = writing ? *format.writeExtensions : *format.readExtensions;
                !supported.isEmpty())
                append(format.name, supported);
    if (!writing && result.size() > 1)
        result.prepend(QString("All Supported Files (%1)").arg(patterns.join(' ')));
    return result.join(";;");
}

bool
isPackageExport(const QString& filename)
{
    const auto format = pxr::SdfFileFormat::FindByExtension(extensionFor(filename).toStdString());
    return format && format->GetFormatId() == pxr::SdfUsdzFileFormatTokens->Id;
}

QString
exportFilters()
{
    QString result = filters(true);
    const auto package = packageFormat();
    if (!package.extensions.isEmpty()) {
        QStringList patterns;
        for (const auto& extension : package.extensions)
            patterns.append("*." + extension);
        if (!result.isEmpty())
            result += ";;";
        result += QString("%1 (%2)").arg(package.name, patterns.join(' '));
    }
    return result;
}

pxr::UsdStageRefPtr
snapshot(const pxr::UsdStageRefPtr& source)
{
    if (!source)
        throw std::invalid_argument("A valid USD stage is required");
    const auto layer = source->Flatten();
    if (!layer)
        throw std::runtime_error("Could not snapshot USD stage");
    const auto stage = pxr::UsdStage::Open(layer, source->GetPathResolverContext());
    if (!stage)
        throw std::runtime_error("Could not open in-memory USD snapshot");
    return stage;
}

pxr::UsdStageRefPtr
read(const QString& filename, bool interactive, const QString& operation)
{
    requireIdle();
    const QString source = absolutePath(filename);
    const QFileInfo info(source);
    if (!isRemoteIdentifier(source) && info.isDir())
        throw std::runtime_error("Input path is a directory: " + source.toStdString());
    if (isNative(filename)) {
        if (!supports(filename))
            throw std::invalid_argument("USD file format does not support reading");
        return pxr::UsdStage::Open(source.toStdString());
    }
    const Format format = find(source, false);
    if (!info.exists())
        throw std::runtime_error("Input file does not exist: " + source.toStdString());
    if (!info.isFile())
        throw std::runtime_error("Input path is not a regular file: " + source.toStdString());
    QScopedValueRollback<bool> busy(registry().busy, true);
    const auto options = settings(format, source, operation, interactive);
    if (!options)
        return {};
    const auto remembered = copyOptions(format, *options);
    const auto loaded = format.loader(source, *options);
    if (!loaded)
        throw std::invalid_argument("Loader must return a valid USD stage");
    const auto result = snapshot(loaded);
    if (interactive && format.settings)
        setImportOptions(format.name, remembered);
    return result;
}

bool
write(const pxr::UsdStageRefPtr& source, const QString& filename, bool interactive)
{
    return write([&source]() { return snapshot(source); }, filename, interactive);
}

bool
write(const std::function<pxr::UsdStageRefPtr()>& prepareSnapshot, const QString& filename, bool interactive)
{
    requireIdle();
    if (isRemoteIdentifier(filename))
        throw std::invalid_argument("Saving requires a local file destination");

    const QString destination = absolutePath(filename);
    const Format format = isPackageExport(destination) ? packageFormat() : find(destination, true);
    QScopedValueRollback<bool> busy(registry().busy, true);
    const auto options = settings(format, destination, "export", interactive);
    if (!options)
        return false;
    const auto isolated = prepareSnapshot();
    if (!isolated)
        throw std::runtime_error("Could not prepare in-memory USD snapshot for export");

    QTemporaryDir directory(QFileInfo(destination).absolutePath() + "/.stageviz-XXXXXX");
    if (!directory.isValid())
        throw std::runtime_error("Could not create saver working directory");

    const QString output = directory.filePath(QFileInfo(destination).fileName());
    format.saver(isolated, output, *options);

    if (!QFileInfo(output).isFile())
        throw std::runtime_error("Saver did not produce its output file");

    const QStringList entries
        = QDir(directory.path()).entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);

    if (entries != QStringList { QFileInfo(output).fileName() })
        throw std::invalid_argument("Savers must produce a single self-contained file");

    QFile converted(output);
    QSaveFile published(destination);
    if (!converted.open(QIODevice::ReadOnly) || !published.open(QIODevice::WriteOnly))
        throw std::runtime_error("Could not open converter output or destination");

    while (!converted.atEnd()) {
        const QByteArray block = converted.read(1024 * 1024);
        if (converted.error() != QFile::NoError || published.write(block) != block.size())
            throw std::runtime_error("Could not publish converter output");
    }
    if (!published.commit())
        throw std::runtime_error("Could not commit converter output");
    return true;
}
}  // namespace stageviz::fileformats
