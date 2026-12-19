// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 - present Mikael Sundell

#include "hydraplugins.h"

#ifdef Q_OS_WIN
#    include <QDir>
#    include <QFile>
#    include <QRegularExpression>
#    include <QStringList>
#    include <cstdlib>
#endif

namespace stageviz {

#ifdef Q_OS_WIN
namespace {

    void configurePackagedRenderMan(const QString& pluginDir)
    {
        QFile marker(pluginDir + "/hdprman/stageviz-renderman-version.txt");
        if (!marker.open(QIODevice::ReadOnly))
            return;
        const QString version = QString::fromLatin1(marker.readAll()).trimmed();
        const QStringList parts = version.split('.');
        if (parts.size() != 2)
            return;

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
            if (major.match(content).captured(1) == parts[0] && minor.match(content).captured(1) == parts[1]) {
                // Update both the Windows process environment and the CRT used by Python and RenderMan.
                _wputenv_s(L"RMANTREE", root.absolutePath().toStdWString().c_str());
                return;
            }
        }
        // Keep an inherited runtime for another SDK out of USD shader discovery.
        _wputenv_s(L"RMANTREE", L"");
    }

}  // namespace
#endif

void
initHydraPlugins(const QString& pluginDir)
{
#ifdef Q_OS_WIN
    configurePackagedRenderMan(pluginDir);
#else
    Q_UNUSED(pluginDir);
#endif
}

}  // namespace stageviz
