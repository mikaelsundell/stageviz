// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2022 - present Mikael Sundell.
// https://github.com/mikaelsundell/stageviz

#include "application.h"
#include "console.h"
#include "httpresolver.h"
#include "hydraplugins.h"
#include "mcp/mcpserver.h"
#include "os.h"
#include "pythoninterpreter.h"
#include "qtutils.h"
#include "session.h"
#include "settings.h"
#include "ui.h"
#include <QApplication>
#include <QDir>
#include <QFileOpenEvent>
#include <QIcon>
#include <QPointer>
#include <QSettings>
#include <QStandardPaths>
#include <pxr/base/plug/plugin.h>
#include <pxr/base/plug/registry.h>
#include <pxr/base/tf/setenv.h>
#include <pxr/usd/usd/schemaRegistry.h>

PXR_NAMESPACE_USING_DIRECTIVE

namespace stageviz {

class ApplicationPrivate {
public:
    ApplicationPrivate();
    ~ApplicationPrivate();
    void init();
    static int& initAttributes(int& argc);

public:
    struct Data {
        QScopedPointer<Console> console;
        QScopedPointer<PythonInterpreter> pythonInterpreter;
        QScopedPointer<Session> session;
        QScopedPointer<UI> ui;
        QScopedPointer<Settings> settings;
        QScopedPointer<McpServer> mcpServer;
    };
    Data d;
};

ApplicationPrivate::ApplicationPrivate() {}

ApplicationPrivate::~ApplicationPrivate() {}

int&
ApplicationPrivate::initAttributes(int& argc)
{
    QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
    return argc;
}

void
ApplicationPrivate::init()
{
    const QString testSettings = qEnvironmentVariable("STAGEVIZ_TEST_SETTINGS_DIR");
    if (!testSettings.isEmpty()) {
        const QString path = QDir(testSettings).absoluteFilePath(QString::number(QCoreApplication::applicationPid()));
        if (!QDir().mkpath(path))
            qFatal("Could not create isolated Stageviz test settings directory");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, path);
    }
    QStringList pluginDirs;
#if DEPLOY_BUILD && defined(__APPLE__)
    const QString pluginUsdDir = os::getApplicationPath() + "/PlugIns/usd";
#elif DEPLOY_BUILD || defined(Q_OS_WIN)
    const QString pluginUsdDir = os::getApplicationPath() + "/plugin/usd";
#endif
#if DEPLOY_BUILD || defined(Q_OS_WIN)
    const auto rendererPluginDir = initHydraPlugins(QDir(pluginUsdDir + "/..").absolutePath());
    if (!rendererPluginDir.isEmpty())
        pluginDirs << rendererPluginDir;
    if (QDir(pluginUsdDir).exists())
        pluginDirs << pluginUsdDir << pluginUsdDir + "/*/plugInfo.json";
#endif
#if DEPLOY_BUILD
#    ifdef __APPLE__
    const QString usdDir = os::getApplicationPath() + "/Frameworks/usd";
#    else
    const QString usdDir = os::getApplicationPath() + "/usd";
#    endif
    if (QDir(usdDir).exists())
        pluginDirs << usdDir;

#endif
    auto appendPluginDirectory = [&pluginDirs](const QString& path) {
        const QString directory = QDir(path).absolutePath();
        pluginDirs << directory << directory + "/**/plugInfo.json";
    };
    const QString userPlugins = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/plugins/usd";
    if (QDir(userPlugins).exists())
        appendPluginDirectory(userPlugins);
    for (const QString& path :
         qEnvironmentVariable("STAGEVIZ_PLUGIN_PATH").split(QDir::listSeparator(), Qt::SkipEmptyParts))
        appendPluginDirectory(path);
    if (!pluginDirs.isEmpty()) {
#if DEPLOY_BUILD
        const bool hadSearchPolicy = qEnvironmentVariableIsSet("PXR_DISABLE_STANDARD_PLUG_SEARCH_PATH");
        const QByteArray searchPolicy = qgetenv("PXR_DISABLE_STANDARD_PLUG_SEARCH_PATH");
        TfSetenv("PXR_DISABLE_STANDARD_PLUG_SEARCH_PATH", "1");
#endif
        std::vector<std::string> pluginPaths;
        pluginPaths.reserve(pluginDirs.size());
        for (const QString& dir : pluginDirs)
            pluginPaths.push_back(qt::QStringToString(dir));

        PlugRegistry& registry = PlugRegistry::GetInstance();
        registry.RegisterPlugins(pluginPaths);
        // Force USD's one-time standard-path discovery while the release
        // search policy is still scoped to this initialization.
        registry.GetAllPlugins();
#if DEPLOY_BUILD
        // The registry consumes this policy at initialization. Do not change
        // the environment inherited by subsequently launched tools.
        if (hadSearchPolicy)
            qputenv("PXR_DISABLE_STANDARD_PLUG_SEARCH_PATH", searchPolicy);
        else
            TfUnsetenv("PXR_DISABLE_STANDARD_PLUG_SEARCH_PATH");
#endif
    }
    if (!http::registerResolver())
        qWarning() << "Could not register Stageviz HTTP resolver";
    d.console.reset(new Console());
#ifdef NDEBUG
    d.console->start();
#endif
    d.session.reset(new Session());
    d.settings.reset(new Settings());
    d.ui.reset(new UI());
    QApplication::setWindowIcon(QIcon(d.ui->iconPath(UI::IconRole::Application)));
    d.pythonInterpreter.reset(new PythonInterpreter());
    d.mcpServer.reset(new McpServer());
}

Application::Application(int& argc, char** argv)
    : QApplication(ApplicationPrivate::initAttributes(argc), argv)
    , p(new ApplicationPrivate())
{
    p->init();
}

Application::~Application() {}

bool
Application::event(QEvent* event)
{
    if (event && event->type() == QEvent::FileOpen) {
        auto* fileEvent = static_cast<QFileOpenEvent*>(event);

        const QString filename = fileEvent->url().isLocalFile() ? fileEvent->file()
                                                                : fileEvent->url().toString(QUrl::FullyEncoded);
        if (!filename.isEmpty()) {
            Q_EMIT fileOpenRequested(filename);
            return true;
        }
    }
    return QApplication::event(event);
}

Console*
Application::console() const
{
    return p->d.console.data();
}

PythonInterpreter*
Application::pythonInterpreter() const
{
    return p->d.pythonInterpreter.data();
}

McpServer*
Application::mcpServer() const
{
    return p->d.mcpServer.data();
}

Session*
Application::session() const
{
    return p->d.session.data();
}

Settings*
Application::settings() const
{
    return p->d.settings.data();
}

UI*
Application::ui() const
{
    return p->d.ui.data();
}

QWidget*
Application::window() const
{
    for (QWidget* widget : QApplication::topLevelWidgets()) {
        if (qobject_cast<QMainWindow*>(widget))
            return widget;
    }
    return nullptr;
}

Application*
Application::instance()
{
    auto* app = qobject_cast<Application*>(QCoreApplication::instance());
    if (!app) {
        qFatal("Fatal Error in [Application::instance()]:\n"
               "The global application instance is missing or is not a core::Application. "
               "Ensure you have instantiated stageviz::Application in your main() function.");
    }
    return app;
}
}  // namespace stageviz
