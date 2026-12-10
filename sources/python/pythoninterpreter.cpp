// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell

#include "pythoninterpreter.h"
#include "application.h"
#include "commandstack.h"
#include "config.h"
#include "os.h"
#include "pyplugins.h"
#include "session.h"

#include <QDir>
#include <QFile>
#include <QPointer>
#include <QStringList>

#ifdef Q_OS_WIN
#    include <windows.h>
#endif

#undef slots
#include <Python.h>
#define slots Q_SLOTS

extern "C" PyObject*
PyInit_stageviz_wrapper();

extern "C" PyObject*
PyInit__stageviz_native_wrapper();

namespace stageviz {

namespace {
    void reportPythonError()
    {
        // PyErr_Print handles SystemExit by terminating the host application.
        PyObject* type = nullptr;
        PyObject* value = nullptr;
        PyObject* traceback = nullptr;
        PyErr_Fetch(&type, &value, &traceback);
        PyErr_NormalizeException(&type, &value, &traceback);
        if (type)
            PyErr_Display(type, value, traceback);
        Py_XDECREF(type);
        Py_XDECREF(value);
        Py_XDECREF(traceback);
        PyErr_Clear();
    }
}  // namespace

class PythonInterpreterPrivate {
public:
    PythonInterpreterPrivate();
    ~PythonInterpreterPrivate();
    void init();
    void release();
    void configure();
    void configureModulePaths();
    void configureRuntimeLibraryPaths();
    QString executeScript(const QString& script);
    QString executeScriptWithOutput(const QString& script);
    QString pythonError() const;

public:
    bool injectFactoryInstance(PyObject* module, const char* factoryName, const char* globalName);
    struct Data {
        QPointer<PythonInterpreter> interpreter;
        PyObject* globals = nullptr;
        PyObject* locals = nullptr;
        PyThreadState* mainThreadState = nullptr;
        bool initialized = false;
    };
    Data d;
};

PythonInterpreterPrivate::PythonInterpreterPrivate() {}

PythonInterpreterPrivate::~PythonInterpreterPrivate() { release(); }

void
PythonInterpreterPrivate::configureModulePaths()
{
    QStringList pythonModulePaths;
#if DEPLOY_BUILD
#    ifdef Q_OS_MAC
    pythonModulePaths << QDir::cleanPath(os::getApplicationPath() + "/Frameworks/site-packages");
#    else
    pythonModulePaths << QDir::cleanPath(os::getApplicationPath() + "/site-packages");
#    endif
#else
    pythonModulePaths = QString::fromUtf8(PYTHON_MODULE_PATHS).split(';', Qt::SkipEmptyParts);
#endif
    PyObject* sysPath = PySys_GetObject("path");  // borrowed reference
    if (!sysPath || !PyList_Check(sysPath))
        return;

    for (auto it = pythonModulePaths.crbegin(); it != pythonModulePaths.crend(); ++it) {
        const QString cleanDir = QDir::cleanPath(*it);
        if (!QDir(cleanDir).exists())
            continue;

        PyObject* path = PyUnicode_FromString(cleanDir.toUtf8().constData());
        if (!path)
            continue;

        if (PySequence_Contains(sysPath, path) == 0)
            PyList_Insert(sysPath, 0, path);

        Py_DECREF(path);
    }
}

void
PythonInterpreterPrivate::configureRuntimeLibraryPaths()
{
    QStringList runtimeLibraryPaths;
#if DEPLOY_BUILD
#    ifdef Q_OS_MAC
    runtimeLibraryPaths << QDir::cleanPath(os::getApplicationPath() + "/Frameworks");
#    elif defined(Q_OS_WIN)
    runtimeLibraryPaths << QDir::cleanPath(os::getApplicationPath());
#    else
    runtimeLibraryPaths << QDir::cleanPath(os::getApplicationPath());
#    endif
#else
    runtimeLibraryPaths = QString::fromUtf8(PYTHON_RUNTIME_LIBRARY_PATHS).split(';', Qt::SkipEmptyParts);
#endif
#ifdef Q_OS_WIN
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS | LOAD_LIBRARY_SEARCH_USER_DIRS);

    for (const QString& dir : runtimeLibraryPaths) {
        const QString cleanDir = QDir::cleanPath(dir);
        if (!QDir(cleanDir).exists())
            continue;

        const std::wstring widePath = cleanDir.toStdWString();
        if (!AddDllDirectory(widePath.c_str()))
            qWarning() << "[Python] Failed to add DLL directory:" << cleanDir;
    }
#else
    Q_UNUSED(runtimeLibraryPaths);
#endif
}

void
PythonInterpreterPrivate::init()
{
    if (d.initialized)
        return;

    if (PyImport_AppendInittab("stageviz", PyInit_stageviz_wrapper) == -1) {
        qWarning("Failed to add stageviz module");
        return;
    }

    Py_Initialize();

    configureRuntimeLibraryPaths();
    configureModulePaths();
    configure();

    PyObject* mainModule = PyImport_AddModule("__main__");
    if (!mainModule) {
        PyErr_Print();
        qWarning() << "[Python] Failed to get __main__ module";
        return;
    }

    PyObject* mainDict = PyModule_GetDict(mainModule);
    if (!mainDict) {
        PyErr_Print();
        qWarning() << "[Python] Failed to get __main__.__dict__";
        return;
    }

    d.globals = mainDict;
    Py_INCREF(d.globals);

    d.locals = d.globals;
    Py_INCREF(d.locals);

    PyObject* module = PyImport_ImportModule("stageviz");
    if (!module) {
        PyErr_Print();
        qWarning() << "[Python] Failed to import stageviz module";
        return;
    }

    if (PyDict_SetItemString(d.globals, "stageviz", module) != 0) {
        PyErr_Print();
        qWarning() << "[Python] Failed to inject stageviz module";
        Py_DECREF(module);
        return;
    }

    if (!injectFactoryInstance(module, "application", "application")
        || !injectFactoryInstance(module, "session", "session") || !injectFactoryInstance(module, "ui", "ui")) {
        Py_DECREF(module);
        return;
    }

    Py_DECREF(module);

    d.initialized = true;
    // Native Qt work and USD plugin loading on workers must be able to acquire
    // the GIL while the interpreter is idle. Script entry points acquire it.
    d.mainThreadState = PyEval_SaveThread();
}

void
PythonInterpreterPrivate::configure()
{
    const char* code = "import sys\n"
                       "for _stream_name in ('stdout', 'stderr'):\n"
                       "    _stream = getattr(sys, _stream_name, None)\n"
                       "    if _stream is None:\n"
                       "        continue\n"
                       "    _reconfigure = getattr(_stream, 'reconfigure', None)\n"
                       "    if callable(_reconfigure):\n"
                       "        try:\n"
                       "            _reconfigure(line_buffering=True, write_through=True)\n"
                       "        except TypeError:\n"
                       "            try:\n"
                       "                _reconfigure(line_buffering=True)\n"
                       "            except Exception:\n"
                       "                pass\n"
                       "        except Exception:\n"
                       "            pass\n"
                       "    try:\n"
                       "        _stream.flush()\n"
                       "    except Exception:\n"
                       "        pass\n";

    if (PyRun_SimpleString(code) != 0) {
        PyErr_Clear();
        qWarning() << "[Python] Failed to configure stdout/stderr buffering";
    }
}

void
PythonInterpreterPrivate::release()
{
    if (!d.initialized)
        return;

    PyEval_RestoreThread(d.mainThreadState);
    d.mainThreadState = nullptr;

    python::releasePyPlugins();
    Py_XDECREF(d.globals);
    Py_XDECREF(d.locals);

    d.globals = nullptr;
    d.locals = nullptr;

    Py_Finalize();

    d.initialized = false;
}

QString
PythonInterpreterPrivate::executeScript(const QString& script)
{
    if (!d.initialized) {
        const QString error = QStringLiteral("Python not initialized");
        session()->notifyStatus(Session::Notify::Status::Error,
                                QStringLiteral("Python script failed. Check the Python log for details."));
        return error;
    }

    // Arbitrary Python can author directly through pxr, outside Stageviz's
    // command model. Treat every script execution as an explicit history
    // boundary. Commands executed by the script can then build a fresh
    // undo/redo history from this point forward.
    if (Session* current = session()) {
        if (CommandStack* stack = current->commandStack())
            stack->clear();
    }

    QString output;
    PyGILState_STATE gil = PyGILState_Ensure();

    try {
        QByteArray scriptBytes = script.toUtf8();
        const char* code = scriptBytes.constData();
        PyObject* result = PyRun_String(code, Py_file_input, d.globals, d.locals);
        if (result) {
            if (result != Py_None) {
                PyObject* str = PyObject_Str(result);
                if (str) {
                    output = QString::fromUtf8(PyUnicode_AsUTF8(str));
                    Py_DECREF(str);
                }
            }
            Py_DECREF(result);
        }
        else {
            output = pythonError();
            qWarning().noquote() << "[Python]" << output;
            session()->notifyStatus(Session::Notify::Status::Error,
                                    QStringLiteral("Python script failed. Check the Python log for details."));
        }
    } catch (const std::exception& e) {
        output = QStringLiteral("[C++ exception] ") + QString::fromUtf8(e.what());
        qWarning().noquote() << output;
        session()->notifyStatus(Session::Notify::Status::Error,
                                QStringLiteral("Python script failed. Check the Python log for details."));
    } catch (...) {
        output = QStringLiteral("[C++ exception] Unknown error");
        qWarning().noquote() << output;
        session()->notifyStatus(Session::Notify::Status::Error,
                                QStringLiteral("Python script failed. Check the Python log for details."));
    }

    PyGILState_Release(gil);
    return output;
}

QString
PythonInterpreterPrivate::executeScriptWithOutput(const QString& script)
{
    if (!d.initialized) {
        const QString error = QStringLiteral("Python not initialized");
        session()->notifyStatus(Session::Notify::Status::Error,
                                QStringLiteral("Python script failed. Check the Python log for details."));
        return error;
    }

    // Match executeScript(): arbitrary Python may edit USD outside the native
    // command model, so it starts a new undo/redo history segment.
    if (Session* current = session()) {
        if (CommandStack* stack = current->commandStack())
            stack->clear();
    }

    QString output;
    const QByteArray scriptBytes = script.toUtf8();
    PyGILState_STATE gil = PyGILState_Ensure();
    PyObject* source = PyUnicode_FromStringAndSize(scriptBytes.constData(), scriptBytes.size());
    if (!source || PyDict_SetItemString(d.globals, "_stageviz_mcp_source", source) != 0) {
        Py_XDECREF(source);
        output = pythonError();
        PyGILState_Release(gil);
        return output;
    }
    Py_DECREF(source);

    static const char* wrapper
        = "import contextlib as _stageviz_mcp_contextlib\n"
          "import io as _stageviz_mcp_io\n"
          "_stageviz_mcp_capture = _stageviz_mcp_io.StringIO()\n"
          "with _stageviz_mcp_contextlib.redirect_stdout(_stageviz_mcp_capture), "
          "_stageviz_mcp_contextlib.redirect_stderr(_stageviz_mcp_capture):\n"
          "    exec(compile(_stageviz_mcp_source, '<stageviz-mcp>', 'exec'), globals(), locals())\n";

    PyObject* result = PyRun_String(wrapper, Py_file_input, d.globals, d.locals);
    QString executionError;
    if (!result) {
        executionError = pythonError();
        qWarning().noquote() << "[Python]" << executionError;
        session()->notifyStatus(Session::Notify::Status::Error,
                                QStringLiteral("Python script failed. Check the Python log for details."));
    }
    else {
        Py_DECREF(result);
    }

    PyObject* captured = PyRun_String("_stageviz_mcp_capture.getvalue()", Py_eval_input, d.globals, d.locals);
    if (captured) {
        if (PyUnicode_Check(captured)) {
            const char* text = PyUnicode_AsUTF8(captured);
            if (text)
                output = QString::fromUtf8(text);
        }
        Py_DECREF(captured);
    }
    else {
        PyErr_Clear();
    }

    if (!executionError.isEmpty()) {
        if (!output.isEmpty())
            output += QLatin1Char('\n');
        output += executionError;
    }

    PyDict_DelItemString(d.globals, "_stageviz_mcp_source");
    PyErr_Clear();
    PyDict_DelItemString(d.globals, "_stageviz_mcp_capture");
    PyErr_Clear();
    PyGILState_Release(gil);
    return output;
}

QString
PythonInterpreterPrivate::pythonError() const
{
    PyObject *type = nullptr, *value = nullptr, *traceback = nullptr;

    PyErr_Fetch(&type, &value, &traceback);
    PyErr_NormalizeException(&type, &value, &traceback);

    QString msg;
    if (type) {
        PyObject* s = PyObject_Str(type);
        if (s) {
            msg += QString::fromUtf8(PyUnicode_AsUTF8(s));
            Py_DECREF(s);
        }
        Py_DECREF(type);
    }

    if (value) {
        msg += ": ";
        PyObject* s = PyObject_Str(value);
        if (s) {
            msg += QString::fromUtf8(PyUnicode_AsUTF8(s));
            Py_DECREF(s);
        }
        Py_DECREF(value);
    }

    if (traceback) {
        msg += "\nTraceback:\n";

        PyObject* tbModule = PyImport_ImportModule("traceback");
        if (tbModule) {
            PyObject* fmt = PyObject_GetAttrString(tbModule, "format_tb");
            if (fmt && PyCallable_Check(fmt)) {
                PyObject* list = PyObject_CallFunctionObjArgs(fmt, traceback, nullptr);
                if (list) {
                    PyObject* sep = PyUnicode_FromString("");
                    PyObject* str = PyUnicode_Join(sep, list);
                    Py_DECREF(sep);
                    if (str) {
                        msg += QString::fromUtf8(PyUnicode_AsUTF8(str));
                        Py_DECREF(str);
                    }
                    Py_DECREF(list);
                }
            }
            Py_XDECREF(fmt);
            Py_DECREF(tbModule);
        }

        Py_DECREF(traceback);
    }

    return msg;
}

bool
PythonInterpreterPrivate::injectFactoryInstance(PyObject* module, const char* factoryName, const char* globalName)
{
    PyObject* factory = PyObject_GetAttrString(module, factoryName);
    if (!factory || !PyCallable_Check(factory)) {
        PyErr_Print();
        qWarning() << "[Python] Failed to get stageviz." << factoryName << "factory";
        Py_XDECREF(factory);
        return false;
    }

    PyObject* instance = PyObject_CallObject(factory, nullptr);
    if (!instance) {
        PyErr_Print();
        qWarning() << "[Python] Failed to create stageviz" << factoryName << "instance";
        Py_DECREF(factory);
        return false;
    }

    if (PyDict_SetItemString(d.globals, globalName, instance) != 0) {
        PyErr_Print();
        qWarning() << "[Python] Failed to inject" << globalName << "instance";
        Py_DECREF(instance);
        Py_DECREF(factory);
        return false;
    }

    Py_DECREF(instance);
    Py_DECREF(factory);
    return true;
}

PythonInterpreter::PythonInterpreter(QObject* parent)
    : QObject(parent)
    , p(new PythonInterpreterPrivate())
{
    p->d.interpreter = this;
    p->init();
}

PythonInterpreter::~PythonInterpreter() = default;

QString
PythonInterpreter::executeScript(const QString& script)
{
    return p->executeScript(script);
}

QString
PythonInterpreter::executeScriptWithOutput(const QString& script)
{
    return p->executeScriptWithOutput(script);
}

void
PythonInterpreter::runStartupScripts()
{
    if (!p->d.initialized)
        return;
    const auto gil = PyGILState_Ensure();
    // Disposable sessions use a private settings directory. Keep their
    // startup scripts separate from the platform's user profile as well.
    const QString testSettings = qEnvironmentVariable("STAGEVIZ_TEST_SETTINGS_DIR");
    const QDir userStartupDir = testSettings.isEmpty() ? QDir::home() : QDir(testSettings);
    QStringList paths { QDir(QCoreApplication::applicationDirPath()).filePath("stageviz.py"),
                        userStartupDir.filePath("stageviz.py") };
    paths.removeDuplicates();
    for (const QString& path : paths) {
        QFile file(path);
        if (!file.exists())
            continue;
        if (!file.open(QIODevice::ReadOnly)) {
            qWarning() << "Could not read startup script:" << path;
            continue;
        }
        // Separate globals preserve each script's __file__ in installed callbacks.
        PyObject* globals = PyDict_New();
        PyDict_SetItemString(globals, "__builtins__", PyEval_GetBuiltins());
        PyObject* name = PyUnicode_FromString("__stageviz_startup__");
        PyObject* filename = PyUnicode_FromString(path.toUtf8().constData());
        PyDict_SetItemString(globals, "__name__", name);
        PyDict_SetItemString(globals, "__file__", filename);
        Py_DECREF(name);
        Py_DECREF(filename);
        PyObject* code = Py_CompileString(file.readAll().constData(), path.toUtf8().constData(), Py_file_input);
        PyObject* result = code ? PyEval_EvalCode(code, globals, globals) : nullptr;
        if (!result) {
            reportPythonError();
            qWarning() << "Startup script failed:" << path;
        }
        Py_XDECREF(result);
        Py_XDECREF(code);
        Py_DECREF(globals);
    }
    PyGILState_Release(gil);
}

}  // namespace stageviz
