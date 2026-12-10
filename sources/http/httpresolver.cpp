// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell
// https://github.com/mikaelsundell/stageviz

#include "httpresolver.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QTimer>
#include <QUrl>
#include <QVariantMap>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <pxr/base/plug/plugin.h>
#include <pxr/base/plug/registry.h>
#include <pxr/usd/ar/defineResolver.h>
#include <pxr/usd/ar/filesystemAsset.h>
#include <pxr/usd/ar/resolver.h>
#include <pxr/usd/ar/timestamp.h>
#include <set>

PXR_NAMESPACE_USING_DIRECTIVE

namespace {
bool
isHttp(const QUrl& url)
{
    return url.isValid() && !url.host().isEmpty() && (url.scheme() == "http" || url.scheme() == "https");
}

struct Entry {
    std::mutex mutex;
    std::atomic<int> pins { 0 };
    quint64 generation = 0;
    QString filename;
    QString resolvedUri;
    QByteArray etag;
    QByteArray modified;
    QByteArray cacheControl;
    QByteArray digest;
    qint64 size = -1;
    QDateTime fileTime;
    bool noStore = false;
    bool loaded = false;
    bool valid = false;
    std::chrono::steady_clock::time_point checked;
    std::chrono::steady_clock::time_point expires;
};

struct Cache {
    QTemporaryDir directory { QDir::tempPath() + "/stageviz-http-XXXXXX" };
    QString fixedDirectory;
    quint64 generation = 0;
    std::atomic<quint64> maxBytes { 2ULL * 1024 * 1024 * 1024 };
    std::atomic<int> maxAge { 60 };
    std::mutex mutex;
    std::mutex trimMutex;
    std::map<QString, std::shared_ptr<Entry>> entries;
    QString path() const { return fixedDirectory.isEmpty() ? directory.path() : fixedDirectory; }
};

Cache&
cache()
{
    static Cache value;
    return value;
}

QByteArray
digestFile(const QString& path)
{
    QFile input(path);
    if (!input.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return hash.addData(&input) ? hash.result().toHex() : QByteArray();
}

void
loadMetadata(Entry& entry)
{
    entry.loaded = true;
    entry.valid = false;
    entry.etag.clear();
    entry.modified.clear();
    QFile metadata(entry.filename + ".json");
    if (!metadata.open(QIODevice::ReadOnly))
        return;
    const QJsonObject data = QJsonDocument::fromJson(metadata.readAll()).object();
    const QFileInfo file(entry.filename);
    const QByteArray digest = data.value("sha256").toString().toLatin1();
    if (data.value("version").toInt() != 1 || !file.isFile() || digest.size() != 64
        || data.value("size").toDouble(-1) != file.size() || digestFile(entry.filename) != digest)
        return;
    entry.digest = digest;
    entry.size = file.size();
    entry.fileTime = file.lastModified();
    entry.etag = data.value("etag").toString().toLatin1();
    entry.modified = data.value("modified").toString().toLatin1();
    entry.cacheControl = data.value("cacheControl").toString().toLatin1();
    entry.valid = true;
    // Disk hits start stale: validate the remote version before reuse.
}

void
saveMetadata(const Entry& entry)
{
    const QJsonObject data { { "version", 1 },
                             { "size", double(entry.size) },
                             { "sha256", QString::fromLatin1(entry.digest) },
                             { "etag", QString::fromLatin1(entry.etag) },
                             { "modified", QString::fromLatin1(entry.modified) },
                             { "cacheControl", QString::fromLatin1(entry.cacheControl) } };
    QSaveFile file(entry.filename + ".json");
    const QByteArray json = QJsonDocument(data).toJson(QJsonDocument::Compact);
    if (file.open(QIODevice::WriteOnly) && file.write(json) == json.size())
        file.commit();
}

std::shared_ptr<Entry>
entryFor(const QString& uri)
{
    auto& store = cache();
    std::lock_guard<std::mutex> guard(store.mutex);
    auto& entry = store.entries[uri];
    if (!entry) {
        entry = std::make_shared<Entry>();
        entry->generation = store.generation;
        const QString key = QString::fromLatin1(
            QCryptographicHash::hash(uri.toUtf8(), QCryptographicHash::Sha256).toHex());
        entry->filename = QDir(store.path()).filePath("stageviz-http-" + key);
    }
    return entry;
}

QFileInfoList
cacheFiles(const QString& directory)
{
    static const QRegularExpression key("^stageviz-http-[a-f0-9]{64}$");
    QFileInfoList result;
    for (const QFileInfo& file : QDir(directory).entryInfoList(QDir::Files | QDir::NoSymLinks))
        if (key.match(file.fileName()).hasMatch())
            result.append(file);
    return result;
}

bool
trimCache(bool clear = false)
{
    auto& store = cache();
    std::lock_guard<std::mutex> trimGuard(store.trimMutex);
    QString directory;
    {
        std::lock_guard<std::mutex> guard(store.mutex);
        directory = store.path();
    }
    const quint64 limit = store.maxBytes.load();
    if (!clear && limit == 0)
        return true;
    struct Candidate {
        QFileInfo file;
        QDateTime modified;
    };
    const auto bodies = cacheFiles(directory);
    QList<Candidate> files;
    files.reserve(bodies.size());
    quint64 total = 0;
    for (const auto& file : bodies) {
        total += file.size();
        const QFileInfo metadata(file.filePath() + ".json");
        files.append({ file, metadata.exists() ? metadata.lastModified() : file.lastModified() });
    }
    // Downloads can update metadata while eviction runs. Read timestamps once:
    // filesystem queries inside the comparator can change its ordering mid-sort.
    std::sort(files.begin(), files.end(), [](const Candidate& a, const Candidate& b) {
        return a.modified == b.modified ? a.file.filePath() < b.file.filePath() : a.modified < b.modified;
    });
    bool success = true;
    for (const auto& candidate : files) {
        const auto& file = candidate.file;
        if (!clear && total <= limit)
            break;
        // Never block on an entry while holding the map lock. Downloads take
        // these locks in the opposite order when adding redirect aliases.
        std::lock_guard<std::mutex> guard(store.mutex);
        if (store.path() != directory)
            break;
        std::shared_ptr<Entry> entry;
        for (const auto& item : store.entries)
            if (item.second->filename == file.filePath()) {
                entry = item.second;
                break;
            }
        std::unique_lock<std::mutex> entryGuard;
        if (entry) {
            entryGuard = std::unique_lock<std::mutex>(entry->mutex, std::try_to_lock);
            if (!entryGuard.owns_lock() || entry->pins.load() != 0)
                continue;
        }
        if (QFile::remove(file.filePath())) {
            QFile::remove(file.filePath() + ".json");
            total -= file.size();
            if (entry) {
                entry->valid = false;
                entry->expires = {};
                entry->etag.clear();
                entry->modified.clear();
            }
        }
        else if (QFileInfo::exists(file.filePath()))
            success = false;
    }
    return success;
}

struct Lease {
    explicit Lease(std::shared_ptr<Entry> value)
        : entry(std::move(value))
        , resolvedUri(entry->resolvedUri)
    {
        ++entry->pins;
    }
    ~Lease()
    {
        if (--entry->pins == 0) {
            std::lock_guard<std::mutex> guard(entry->mutex);
            if (entry->pins.load() == 0 && entry->noStore) {
                QFile::remove(entry->filename);
                QFile::remove(entry->filename + ".json");
                entry->valid = false;
                entry->expires = {};
            }
        }
    }
    std::shared_ptr<Entry> entry;
    QString resolvedUri;
};

class CachedAsset : public ArAsset {
public:
    CachedAsset(std::shared_ptr<ArFilesystemAsset> asset, std::shared_ptr<Lease> lease)
        : _lease(std::move(lease))
        , _asset(std::move(asset))
    {}
    size_t GetSize() const override { return _asset->GetSize(); }
    std::shared_ptr<const char> GetBuffer() const override
    {
        const auto buffer = _asset->GetBuffer();
        if (!buffer)
            return {};
        struct BufferLease {
            std::shared_ptr<Lease> lease;
            std::shared_ptr<const char> buffer;
        };
        const auto owner = std::make_shared<BufferLease>(BufferLease { _lease, buffer });
        return std::shared_ptr<const char>(owner, buffer.get());
    }
    size_t Read(void* buffer, size_t count, size_t offset) const override
    {
        return _asset->Read(buffer, count, offset);
    }
    std::pair<FILE*, size_t> GetFileUnsafe() const override { return _asset->GetFileUnsafe(); }

private:
    std::shared_ptr<Lease> _lease;
    std::shared_ptr<ArFilesystemAsset> _asset;
};

// This runs on a dedicated worker: never pump GUI events while a USD caller
// may hold stage locks or be in the middle of stage replacement.
bool
download(const QUrl& url, Entry& entry)
{
    QNetworkAccessManager manager;
    QNetworkRequest request(url);
    request.setRawHeader("User-Agent", "Stageviz-HttpResolver/1.0");
    request.setRawHeader("Accept-Encoding", "identity");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setMaximumRedirectsAllowed(5);
    request.setTransferTimeout(30000);
    if (entry.valid && !entry.noStore && QFileInfo::exists(entry.filename)) {
        if (!entry.etag.isEmpty())
            request.setRawHeader("If-None-Match", entry.etag);
        if (!entry.modified.isEmpty())
            request.setRawHeader("If-Modified-Since", entry.modified);
    }
    QSaveFile output(entry.filename);
    output.setDirectWriteFallback(false);
    if (!output.open(QIODevice::WriteOnly))
        return false;
    QCryptographicHash digest(QCryptographicHash::Sha256);
    QNetworkReply* reply = manager.get(request);
    QEventLoop loop;
    QTimer deadline;
    deadline.setSingleShot(true);
    QObject::connect(&deadline, &QTimer::timeout, reply, &QNetworkReply::abort);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    bool writeFailed = false;
    auto consume = [&]() {
        const QByteArray bytes = reply->readAll();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status >= 200 && status < 300) {
            digest.addData(bytes);
            if (output.write(bytes) != bytes.size()) {
                writeFailed = true;
                reply->abort();
            }
        }
    };
    QObject::connect(reply, &QIODevice::readyRead, &loop, consume);
    deadline.start(120000);
    if (!reply->isFinished())
        loop.exec();
    consume();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const bool notModified = status == 304 && entry.valid && !entry.noStore && QFileInfo::exists(entry.filename);
    const bool success = !writeFailed && reply->error() == QNetworkReply::NoError
                         && (notModified || (status >= 200 && status < 300 && status != 206));
    if (!success || (!notModified && !output.commit())) {
        output.cancelWriting();
        qWarning().noquote() << "[HTTP resolver] Could not fetch"
                             << url.adjusted(QUrl::RemoveUserInfo | QUrl::RemoveQuery | QUrl::RemoveFragment).toString()
                             << (writeFailed ? output.errorString() : reply->errorString());
        return false;
    }
    if (notModified)
        output.cancelWriting();
    else
        entry.digest = digest.result().toHex();

    const QFileInfo file(entry.filename);
    entry.size = file.size();
    entry.fileTime = file.lastModified();
    entry.valid = true;
    if (!notModified || !reply->rawHeader("ETag").isEmpty())
        entry.etag = reply->rawHeader("ETag");

    if (!notModified || !reply->rawHeader("Last-Modified").isEmpty())
        entry.modified = reply->rawHeader("Last-Modified");

    entry.resolvedUri = reply->url().toString(QUrl::FullyEncoded);
    int freshness = cache().maxAge.load();
    entry.noStore = false;
    if (!notModified || !reply->rawHeader("Cache-Control").isEmpty())
        entry.cacheControl = reply->rawHeader("Cache-Control");
    for (QByteArray directive : entry.cacheControl.toLower().split(',')) {
        directive = directive.trimmed();
        if (directive == "no-store" || directive == "no-cache") {
            entry.noStore = entry.noStore || directive == "no-store";
            freshness = 0;
            continue;
        }
        if (directive.startsWith("max-age=")) {
            bool valid = false;
            QByteArray delta = directive.mid(8).trimmed();
            if (delta.size() >= 2 && delta.startsWith('"') && delta.endsWith('"'))
                delta = delta.mid(1, delta.size() - 2);
            const int age = delta.toInt(&valid);
            if (valid)
                freshness = qBound(0, age, freshness);
        }
    }
    entry.checked = std::chrono::steady_clock::now();
    entry.expires = entry.checked + std::chrono::seconds(freshness);
    if (entry.noStore)
        QFile::remove(entry.filename + ".json");
    else
        saveMetadata(entry);
    return true;
}

std::shared_ptr<Lease>
fetch(const std::string& path, bool revalidate = false)
{
    const QString uri = QString::fromStdString(path);
    const QUrl url(uri);
    if (!isHttp(url))
        return {};
    const auto entry = entryFor(uri);
    std::shared_ptr<Lease> lease;
    {
        std::lock_guard<std::mutex> guard(entry->mutex);
        const QFileInfo file(entry->filename);
        if (!entry->loaded || file.size() != entry->size || file.lastModified() != entry->fileTime)
            loadMetadata(*entry);
        const auto now = std::chrono::steady_clock::now();
        if (!revalidate && entry->valid && now < entry->expires
            && now < entry->checked + std::chrono::seconds(cache().maxAge.load())) {
            QFile metadata(entry->filename + ".json");
            if (metadata.open(QIODevice::ReadWrite))
                metadata.setFileTime(QDateTime::currentDateTimeUtc(), QFileDevice::FileModificationTime);
            lease = std::make_shared<Lease>(entry);
        }
        else {
            try {
                if (std::async(std::launch::async, [&]() { return download(url, *entry); }).get()) {
                    auto& store = cache();
                    std::lock_guard<std::mutex> storeGuard(store.mutex);
                    if (entry->generation == store.generation)
                        store.entries.emplace(entry->resolvedUri, entry);
                    lease = std::make_shared<Lease>(entry);
                }
            } catch (const std::exception& error) {
                qWarning() << "[HTTP resolver]" << error.what();
            }
            if (!lease)
                entry->expires = {};
        }
    }
    trimCache();
    return lease;
}
}  // namespace

PXR_NAMESPACE_OPEN_SCOPE

class StagevizHttpResolver : public ArResolver {
protected:
    std::string _CreateIdentifier(const std::string& path, const ArResolvedPath& anchor) const override
    {
        const QUrl url(QString::fromStdString(path));
        if (isHttp(url))
            return path;
        const QUrl base(QString::fromStdString(anchor.GetPathString()));
        return isHttp(base) ? base.resolved(url).toString(QUrl::FullyEncoded).toStdString() : path;
    }

    std::string _CreateIdentifierForNewAsset(const std::string& path, const ArResolvedPath& anchor) const override
    {
        return _CreateIdentifier(path, anchor);
    }

    ArResolvedPath _Resolve(const std::string& path) const override
    {
        const auto lease = fetch(path);
        return lease ? ArResolvedPath(lease->resolvedUri.toStdString()) : ArResolvedPath();
    }

    ArResolvedPath _ResolveForNewAsset(const std::string&) const override { return {}; }

    std::string _GetExtension(const std::string& path) const override
    {
        return QFileInfo(QUrl(QString::fromStdString(path)).path()).suffix().toStdString();
    }

    ArTimestamp _GetModificationTimestamp(const std::string& path, const ArResolvedPath&) const override
    {
        const auto lease = fetch(path, true);
        return lease ? ArFilesystemAsset::GetModificationTimestamp(ArResolvedPath(lease->entry->filename.toStdString()))
                     : ArTimestamp();
    }

    std::shared_ptr<ArAsset> _OpenAsset(const ArResolvedPath& path) const override
    {
        const auto lease = fetch(path.GetPathString());
        if (!lease)
            return {};
        const auto asset = ArFilesystemAsset::Open(ArResolvedPath(lease->entry->filename.toStdString()));
        return asset ? std::make_shared<CachedAsset>(asset, lease) : nullptr;
    }

    bool _CanWriteAssetToPath(const ArResolvedPath&, std::string* whyNot) const override
    {
        if (whyNot)
            *whyNot = "HTTP assets are read-only; save to a local file";
        return false;
    }

    std::shared_ptr<ArWritableAsset> _OpenAssetForWrite(const ArResolvedPath&, WriteMode) const override { return {}; }
};

PXR_NAMESPACE_CLOSE_SCOPE

namespace stageviz::http {
QVariantMap
cacheSettings()
{
    auto& store = cache();
    QVariantMap result;
    QString directory;
    {
        std::lock_guard<std::mutex> guard(store.mutex);
        directory = store.path();
        result = { { "directory", directory },
                   { "temporary", store.fixedDirectory.isEmpty() },
                   { "maxBytes", QVariant::fromValue<qulonglong>(store.maxBytes.load()) },
                   { "maxAgeSeconds", store.maxAge.load() } };
    }
    quint64 size = 0;
    const auto files = cacheFiles(directory);
    for (const auto& file : files)
        size += file.size();
    result.insert("usedBytes", QVariant::fromValue<qulonglong>(size));
    result.insert("files", files.size());
    return result;
}

bool
setCacheSettings(const QVariantMap& settings)
{
    for (auto it = settings.cbegin(); it != settings.cend(); ++it)
        if (it.key() != "directory" && it.key() != "maxBytes" && it.key() != "maxAgeSeconds")
            return false;

    auto& store = cache();
    const auto current = cacheSettings();
    bool valid = false;
    const qlonglong maximum = settings.value("maxBytes", current.value("maxBytes")).toLongLong(&valid);
    if (!valid || maximum < 0)
        return false;
    const int age = settings.value("maxAgeSeconds", current.value("maxAgeSeconds")).toInt(&valid);
    if (!valid || age < 0)
        return false;

    QString directory;
    if (settings.contains("directory")) {
        directory = settings.value("directory").toString();
        if (!directory.isEmpty()) {
            if (directory.contains(QChar::Null) || directory.contains("://") || !QDir().mkpath(directory))
                return false;
            directory = QFileInfo(directory).canonicalFilePath();
            const QString temporary = QFileInfo(store.directory.path()).canonicalFilePath();
            if (directory == temporary || directory.startsWith(temporary + '/'))
                return false;
            QTemporaryFile probe(QDir(directory).filePath(".stageviz-http-probe-XXXXXX"));
            if (!probe.open())
                return false;
        }
    }
    {
        std::lock_guard<std::mutex> guard(store.mutex);
        if (settings.contains("directory") && directory != store.fixedDirectory) {
            store.fixedDirectory = directory;
            ++store.generation;
            store.entries.clear();
        }
        store.maxBytes.store(quint64(maximum));
        store.maxAge.store(age);
    }
    return trimCache();
}

bool
clearCache()
{
    return trimCache(true);
}

bool
registerResolver()
{
    static std::once_flag once;
    static bool registered = false;
    std::call_once(once, []() {
        auto& registry = PlugRegistry::GetInstance();
        std::set<TfType> types;
        registry.GetAllDerivedTypes(TfType::Find<ArResolver>(), &types);
        QStringList schemes { "http", "https" };
        for (const TfType& type : types) {
            const auto plugin = registry.GetPluginForType(type);
            if (!plugin)
                continue;
            const JsObject metadata = plugin->GetMetadataForType(type);
            const auto value = metadata.find("uriSchemes");
            if (value != metadata.end() && value->second.IsArrayOf<std::string>())
                for (const std::string& scheme : value->second.GetArrayOf<std::string>())
                    schemes.removeAll(QString::fromStdString(scheme).toLower());
        }
        if (schemes.isEmpty()) {
            registered = true;
            return;
        }
        if (!cache().directory.isValid())
            return;
        const QJsonObject type { { "bases", QJsonArray { "ArResolver" } },
                                 { "uriSchemes", QJsonArray::fromStringList(schemes) } };
        const QJsonObject plugin {
            { "Type", "library" },
            { "Name", "stageviz_http_resolver" },
            { "Root", "." },
            { "LibraryPath", "" },
            { "ResourcePath", "." },
            { "Info", QJsonObject { { "Types", QJsonObject { { "StagevizHttpResolver", type } } } } }
        };

        // USD's metadata registry accepts filesystem paths. The implementation
        // is linked into the executable; only its tiny descriptor needs a file.
        QFile descriptor(cache().directory.filePath("plugInfo.json"));
        const QByteArray json = QJsonDocument(QJsonObject { { "Plugins", QJsonArray { plugin } } }).toJson();
        if (!descriptor.open(QIODevice::WriteOnly) || descriptor.write(json) != json.size())
            return;
        descriptor.close();
        Ar_DefineResolver<StagevizHttpResolver, ArResolver>();
        registered = !registry.RegisterPlugins(descriptor.fileName().toStdString()).empty();
    });
    return registered;
}
}  // namespace stageviz::http
