// SPDX-License-Identifier: BSD-3-Clause
// Synthetic URI resolver used only by the isolated startup regression.
#include <QDir>
#include <QFileInfo>
#include <QUrl>
#include <pxr/usd/ar/defaultResolver.h>
#include <pxr/usd/ar/defineResolver.h>

PXR_NAMESPACE_OPEN_SCOPE

class StagevizTestUriResolver : public ArDefaultResolver {
protected:
    std::string _CreateIdentifier(const std::string& path, const ArResolvedPath& anchor) const override
    {
        const QUrl url(QString::fromStdString(path));
        if (url.scheme() == "svtest")
            return path;
        if (QString::fromStdString(anchor.GetPathString()).startsWith("svtest://"))
            return QUrl(QString::fromStdString(anchor.GetPathString())).resolved(url).toString().toStdString();
        return ArDefaultResolver::_CreateIdentifier(path, anchor);
    }

    ArResolvedPath _Resolve(const std::string& path) const override
    {
        const QUrl url(QString::fromStdString(path));
        if (url.scheme() != "svtest")
            return {};
        const QString filename = QDir(qEnvironmentVariable("STAGEVIZ_TEST_URI_ROOT")).filePath(url.path().mid(1));
        return QFileInfo(filename).isFile() ? ArResolvedPath(path) : ArResolvedPath();
    }

    std::shared_ptr<ArAsset> _OpenAsset(const ArResolvedPath& path) const override
    {
        const QUrl url(QString::fromStdString(path.GetPathString()));
        const QString filename = QDir(qEnvironmentVariable("STAGEVIZ_TEST_URI_ROOT")).filePath(url.path().mid(1));
        return ArDefaultResolver::_OpenAsset(ArResolvedPath(filename.toStdString()));
    }

    std::string _GetExtension(const std::string& path) const override
    {
        return QFileInfo(QUrl(QString::fromStdString(path)).path()).suffix().toStdString();
    }
};

AR_DEFINE_RESOLVER(StagevizTestUriResolver, ArDefaultResolver);

PXR_NAMESPACE_CLOSE_SCOPE
