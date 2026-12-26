// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 - present Mikael Sundell

#include "hydraplugins.h"
#include "settings.h"
#include <QStringList>

#ifdef Q_OS_WIN
#    include <QDir>
#    include <QFile>
#    include <QRegularExpression>
#    include <cstdlib>
#endif

namespace stageviz {

namespace {
    const QStringList renderManVersions { QStringLiteral("28.0"), QStringLiteral("27.3") };
    const auto preferenceKey = QStringLiteral("renderMan/preferredVersion");
    const auto autoVersion = QStringLiteral("auto");
    HydraPluginRuntime runtime;

#ifdef Q_OS_WIN
    QString renderManRoot(const QString& version)
    {
        static const QRegularExpression major(R"(^#define\s+_PRMANAPI_VERSION_MAJOR_\s+(\d+))",
                                              QRegularExpression::MultilineOption);
        static const QRegularExpression minor(R"(^#define\s+_PRMANAPI_VERSION_MINOR_\s+(\d+))",
                                              QRegularExpression::MultilineOption);
        const QString programFiles = qEnvironmentVariable("ProgramFiles");
        const QString standardRoot = programFiles.isEmpty() ? QString()
                                                            : programFiles + "/Pixar/RenderManProServer-" + version;
        for (const QString& candidate :
             { qEnvironmentVariable("RENDERMAN_LOCATION"), qEnvironmentVariable("RMANTREE"), standardRoot }) {
            if (candidate.isEmpty())
                continue;
            const QDir root(candidate);
            QFile header(root.filePath("include/prmanapi.h"));
            if (!root.exists("bin/prman.exe") || !root.exists("lib/libprman.dll") || !header.open(QIODevice::ReadOnly))
                continue;
            const QString content = QString::fromLatin1(header.readAll());
            if (major.match(content).captured(1) + "." + minor.match(content).captured(1) == version)
                return root.absolutePath();
        }
        return {};
    }
#endif
}  // namespace

QString
initHydraPlugins(const QString& pluginDir)
{
#ifdef Q_OS_WIN
    const QDir bundles(pluginDir + "/hdprman");
    QStringList available;
    for (const auto& version : renderManVersions) {
        const QDir bundle(bundles.filePath(version));
        QFile marker(bundle.filePath("stageviz-renderman-version.txt"));
        if (bundle.exists("plugInfo.json") && bundle.exists("hdPrmanLoader.dll") && marker.open(QIODevice::ReadOnly)
            && QString::fromLatin1(marker.readAll()).trimmed() == version)
            available.append(version);
    }
    if (available.isEmpty())
        return {};

    runtime.packagedRenderMan = true;
    runtime.renderManStartupPreference = preferredRenderManVersion();
    for (const auto& version : available) {
        if (runtime.renderManStartupPreference != autoVersion && runtime.renderManStartupPreference != version)
            continue;
        const auto root = renderManRoot(version);
        if (!root.isEmpty()) {
            runtime.renderManRoot = root;
            runtime.renderManVersion = version;
            // Update both the Windows process environment and the CRT used by Python and RenderMan.
            _wputenv_s(L"RMANTREE", root.toStdWString().c_str());
            return bundles.absoluteFilePath(version);
        }
    }
    // Keep an inherited runtime for another SDK out of USD shader discovery.
    _wputenv_s(L"RMANTREE", L"");
#else
    Q_UNUSED(pluginDir);
#endif
    return {};
}

const HydraPluginRuntime&
hydraPluginRuntime()
{
    return runtime;
}

QString
preferredRenderManVersion()
{
    Settings settings;
    const auto version = settings.value(preferenceKey, autoVersion).toString();
    return renderManVersions.contains(version) ? version : autoVersion;
}

bool
setPreferredRenderManVersion(const QString& version)
{
    if (version != autoVersion && !renderManVersions.contains(version))
        return false;
    Settings settings;
    settings.setValue(preferenceKey, version);
    return true;
}

}  // namespace stageviz
