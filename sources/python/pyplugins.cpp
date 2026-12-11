// SPDX-License-Identifier: BSD-3-Clause
#include "pyplugins.h"
#include "fileformats.h"
#include "pyutils.h"
#include <QDir>
#include <QFileInfo>
#include <memory>
#include <stdexcept>

namespace stageviz::python {
namespace {
    const char providerTag = 0;
    struct Gil {
        PyGILState_STATE state = PyGILState_Ensure();
        ~Gil() { PyGILState_Release(state); }
    };
    struct Ref {
        PyObject* value;
        explicit Ref(PyObject* object)
            : value(object)
        {}
        Ref(const Ref&) = delete;
        ~Ref()
        {
            if (value && Py_IsInitialized()) {
                Gil gil;
                Py_DECREF(value);
            }
        }
        PyObject* release()
        {
            PyObject* result = value;
            value = nullptr;
            return result;
        }
    };
    struct ExceptionState {
        PyObject* type = nullptr;
        PyObject* value = nullptr;
        PyObject* traceback = nullptr;
        QString message;
        ~ExceptionState()
        {
            if (Py_IsInitialized()) {
                Gil gil;
                Py_XDECREF(type);
                Py_XDECREF(value);
                Py_XDECREF(traceback);
            }
        }
    };
    std::shared_ptr<ExceptionState> captureError()
    {
        auto state = std::make_shared<ExceptionState>();
        PyErr_Fetch(&state->type, &state->value, &state->traceback);
        PyErr_NormalizeException(&state->type, &state->value, &state->traceback);
        Ref text(state->value ? PyObject_Str(state->value) : PyUnicode_FromString("Python callback failed"));
        if (text.value)
            state->message = QString::fromUtf8(PyUnicode_AsUTF8(text.value));
        Ref module(PyImport_ImportModule("traceback"));
        Ref lines(module.value
                      ? PyObject_CallMethod(module.value, "format_exception", "OOO",
                                            state->type ? state->type : Py_None, state->value ? state->value : Py_None,
                                            state->traceback ? state->traceback : Py_None)
                      : nullptr);
        Ref separator(PyUnicode_FromString(""));
        Ref details(lines.value ? PyUnicode_Join(separator.value, lines.value) : nullptr);
        if (details.value)
            state->message = QString::fromUtf8(PyUnicode_AsUTF8(details.value));
        PyErr_Clear();
        return state;
    }
    class PythonError : public std::runtime_error {
    public:
        PythonError()
            : PythonError(captureError())
        {}
        void restore() const
        {
            Py_XINCREF(state->type);
            Py_XINCREF(state->value);
            Py_XINCREF(state->traceback);
            PyErr_Restore(state->type, state->value, state->traceback);
        }

    private:
        explicit PythonError(std::shared_ptr<ExceptionState> value)
            : std::runtime_error(value->message.toStdString())
            , state(std::move(value))
        {}
        std::shared_ptr<ExceptionState> state;
    };
    PyObject* translateError()
    {
        try {
            throw;
        } catch (const PythonError& error) {
            error.restore();
        } catch (const std::invalid_argument& error) {
            PyErr_SetString(PyExc_ValueError, error.what());
        } catch (const std::exception& error) {
            PyErr_SetString(PyExc_RuntimeError, error.what());
        }
        return nullptr;
    }
    std::shared_ptr<Ref> retain(PyObject* object)
    {
        Py_INCREF(object);
        return std::make_shared<Ref>(object);
    }
    std::shared_ptr<Ref> settingsObject(const std::any& settings)
    {
        auto result = settings.has_value() ? std::any_cast<std::shared_ptr<Ref>>(settings)
                                           : std::make_shared<Ref>(PyDict_New());
        if (!result->value)
            throw PythonError();
        return result;
    }

    bool jsonTypesMatch(PyObject* source, PyObject* restored)
    {
        if (Py_TYPE(source) != Py_TYPE(restored))
            return false;
        if (PyDict_CheckExact(source)) {
            PyObject* key = nullptr;
            PyObject* value = nullptr;
            Py_ssize_t position = 0;
            while (PyDict_Next(source, &position, &key, &value)) {
                if (!PyUnicode_CheckExact(key))
                    return false;
                PyObject* other = PyDict_GetItem(restored, key);
                if (!other || !jsonTypesMatch(value, other))
                    return false;
            }
        }
        else if (PyList_CheckExact(source)) {
            if (PyList_GET_SIZE(source) != PyList_GET_SIZE(restored))
                return false;
            for (Py_ssize_t i = 0; i < PyList_GET_SIZE(source); ++i)
                if (!jsonTypesMatch(PyList_GET_ITEM(source, i), PyList_GET_ITEM(restored, i)))
                    return false;
        }
        return true;
    }

    std::optional<QByteArray> encodeImportOptions(const std::any& settings)
    {
        Gil gil;
        const auto options = settingsObject(settings);
        Ref json(PyImport_ImportModule("json"));
        Ref dumps(json.value ? PyObject_GetAttrString(json.value, "dumps") : nullptr);
        Ref args(PyTuple_Pack(1, options->value));
        Ref kwargs(Py_BuildValue("{s:O}", "allow_nan", Py_False));
        Ref encoded(dumps.value && args.value && kwargs.value ? PyObject_Call(dumps.value, args.value, kwargs.value)
                                                              : nullptr);
        if (!encoded.value) {
            if (PyErr_ExceptionMatches(PyExc_TypeError) || PyErr_ExceptionMatches(PyExc_ValueError)
                || PyErr_ExceptionMatches(PyExc_RecursionError)) {
                PyErr_Clear();
                return std::nullopt;
            }
            throw PythonError();
        }
        Ref restored(PyObject_CallMethod(json.value, "loads", "O", encoded.value));
        if (!restored.value)
            throw PythonError();
        // Tuples, non-string dictionary keys and opaque objects must retain
        // their original types. Such values can be reused within the session.
        const int equal = PyObject_RichCompareBool(options->value, restored.value, Py_EQ);
        if (equal < 0) {
            PyErr_Clear();
            return std::nullopt;
        }
        if (!equal || !jsonTypesMatch(options->value, restored.value))
            return std::nullopt;
        const char* text = PyUnicode_AsUTF8(encoded.value);
        if (!text)
            throw PythonError();
        return QByteArray(text);
    }

    std::any decodeImportOptions(const QByteArray& encoded)
    {
        Gil gil;
        Ref json(PyImport_ImportModule("json"));
        Ref text(PyUnicode_DecodeUTF8(encoded.constData(), encoded.size(), nullptr));
        Ref options(json.value && text.value ? PyObject_CallMethod(json.value, "loads", "O", text.value) : nullptr);
        if (!options.value)
            throw PythonError();
        return std::make_shared<Ref>(options.release());
    }
    fileformats::Format::Load loaderAdapter(const std::shared_ptr<Ref>& callback)
    {
        return [callback](const QString& source, const std::any& settings) {
            Gil gil;
            const auto options = settingsObject(settings);
            Ref result(PyObject_CallFunction(callback->value, "sO", source.toUtf8().constData(), options->value));
            if (!result.value)
                throw PythonError();
            UsdStageRefPtr stage;
            if (!pyToUsdStage(result.value, &stage))
                throw PythonError();
            return stage;
        };
    }
    fileformats::Format::Save saverAdapter(const std::shared_ptr<Ref>& callback)
    {
        return [callback](const UsdStageRefPtr& stage, const QString& destination, const std::any& settings) {
            Gil gil;
            const auto options = settingsObject(settings);
            Ref source(wrapUsdStage(stage));
            if (!source.value)
                throw PythonError();
            Ref result(PyObject_CallFunction(callback->value, "OsO", source.value, destination.toUtf8().constData(),
                                             options->value));
            if (!result.value)
                throw PythonError();
        };
    }
    bool pathFromPython(PyObject* object, QString* result)
    {
        Ref path(PyOS_FSPath(object));
        if (!path.value)
            return false;
        if (!PyUnicode_Check(path.value)) {
            PyErr_SetString(PyExc_TypeError, "File paths must be strings or text PathLike objects");
            return false;
        }
        const char* text = PyUnicode_AsUTF8(path.value);
        if (!text)
            return false;
        *result = QString::fromUtf8(text);
        if (result->startsWith("~/"))
            *result = QDir::home().filePath(result->mid(2));
        return true;
    }
    PyObject* registerFormat(PyObject*, PyObject* args, PyObject* kwargs)
    {
        const char* name = nullptr;
        PyObject* extensions = Py_None;
        PyObject* loader = Py_None;
        PyObject* saver = Py_None;
        PyObject* options = Py_None;
        PyObject* readExtensions = Py_None;
        PyObject* writeExtensions = Py_None;
        static const char* keywords[] = { "name",    "extensions",     "loader",          "saver",
                                          "options", "readExtensions", "writeExtensions", nullptr };
        if (!PyArg_ParseTupleAndKeywords(args, kwargs, "s|OOOOOO", const_cast<char**>(keywords), &name, &extensions,
                                         &loader, &saver, &options, &readExtensions, &writeExtensions))
            return nullptr;
        for (PyObject* callback : { loader, saver, options })
            if (callback != Py_None && !PyCallable_Check(callback)) {
                PyErr_SetString(PyExc_TypeError, "loader, saver and options must be callable or None");
                return nullptr;
            }
        fileformats::Format format;
        format.name = QString::fromUtf8(name);
        format.provider = &providerTag;
        format.encodeOptions = encodeImportOptions;
        format.decodeOptions = decodeImportOptions;
        auto parseExtensions = [](PyObject* value, QStringList& result) {
            if (PyUnicode_Check(value)) {
                PyErr_SetString(PyExc_TypeError, "extensions must be a sequence, not a string");
                return false;
            }
            Ref sequence(PySequence_Fast(value, "extensions must be a sequence"));
            if (!sequence.value)
                return false;
            for (Py_ssize_t i = 0; i < PySequence_Fast_GET_SIZE(sequence.value); ++i) {
                PyObject* item = PySequence_Fast_GET_ITEM(sequence.value, i);
                if (!PyUnicode_Check(item)) {
                    PyErr_SetString(PyExc_TypeError, "extensions must contain strings");
                    return false;
                }
                const char* text = PyUnicode_AsUTF8(item);
                if (!text)
                    return false;
                result.append(QString::fromUtf8(text));
            }
            return true;
        };
        if (extensions != Py_None && !parseExtensions(extensions, format.extensions))
            return nullptr;
        if (readExtensions != Py_None) {
            format.readExtensions.emplace();
            if (!parseExtensions(readExtensions, *format.readExtensions))
                return nullptr;
        }
        if (writeExtensions != Py_None) {
            format.writeExtensions.emplace();
            if (!parseExtensions(writeExtensions, *format.writeExtensions))
                return nullptr;
        }
        if (loader != Py_None)
            format.loader = loaderAdapter(retain(loader));
        if (saver != Py_None)
            format.saver = saverAdapter(retain(saver));
        if (options != Py_None) {
            const auto callback = retain(options);
            format.settings = [callback](const QString& path, const QString& operation) -> std::optional<std::any> {
                Gil gil;
                Ref module(PyImport_ImportModule("stageviz"));
                if (!module.value)
                    throw PythonError();
                Ref app(PyObject_CallMethod(module.value, "application", nullptr));
                if (!app.value)
                    throw PythonError();
                Ref parent(PyObject_CallMethod(app.value, "window", nullptr));
                if (!parent.value)
                    throw PythonError();
                Ref result(PyObject_CallFunction(callback->value, "ssO", path.toUtf8().constData(),
                                                 operation.toUtf8().constData(), parent.value));
                if (!result.value)
                    throw PythonError();
                if (result.value == Py_None)
                    return std::nullopt;
                if (!PyDict_Check(result.value)) {
                    PyErr_SetString(PyExc_TypeError, "options must return a dict, or None to cancel");
                    throw PythonError();
                }
                return std::any(std::make_shared<Ref>(result.release()));
            };
        }
        try {
            fileformats::registerFormat(std::move(format));
            Py_RETURN_NONE;
        } catch (...) {
            return translateError();
        }
    }
    PyObject* unregisterFormat(PyObject*, PyObject* args, PyObject* kwargs)
    {
        const char* name = nullptr;
        static const char* keywords[] = { "name", nullptr };
        if (!PyArg_ParseTupleAndKeywords(args, kwargs, "s", const_cast<char**>(keywords), &name))
            return nullptr;
        try {
            return PyBool_FromLong(fileformats::unregisterFormat(QString::fromUtf8(name)));
        } catch (...) {
            return translateError();
        }
    }
    PyObject* formats(PyObject*, PyObject*)
    {
        try {
            Ref result(PyList_New(0));
            for (const auto& format : fileformats::formats()) {
                auto extensionTuple = [](const QStringList& values) -> PyObject* {
                    Ref result(PyTuple_New(values.size()));
                    if (!result.value)
                        return nullptr;
                    for (qsizetype i = 0; i < values.size(); ++i) {
                        PyObject* value = PyUnicode_FromString(values[i].toUtf8().constData());
                        if (!value)
                            return nullptr;
                        PyTuple_SET_ITEM(result.value, i, value);
                    }
                    return result.release();
                };
                Ref extensions(extensionTuple(format.extensions));
                Ref readExtensions(extensionTuple(format.readExtensions));
                Ref writeExtensions(extensionTuple(format.writeExtensions));
                if (!extensions.value || !readExtensions.value || !writeExtensions.value)
                    return nullptr;
                Ref info(Py_BuildValue("{s:s,s:O,s:O,s:O,s:O,s:O}", "name", format.name.toUtf8().constData(),
                                       "extensions", extensions.value, "readable", format.readable ? Py_True : Py_False,
                                       "writable", format.writable ? Py_True : Py_False, "readExtensions",
                                       readExtensions.value, "writeExtensions", writeExtensions.value));
                if (!info.value || PyList_Append(result.value, info.value) != 0)
                    return nullptr;
            }
            return result.release();
        } catch (...) {
            return translateError();
        }
    }
    PyObject* read(PyObject*, PyObject* args, PyObject* kwargs)
    {
        PyObject* path = nullptr;
        const char* operation = "open";
        int interactive = 0;
        static const char* keywords[] = { "path", "interactive", "operation", nullptr };
        if (!PyArg_ParseTupleAndKeywords(args, kwargs, "O|ps", const_cast<char**>(keywords), &path, &interactive,
                                         &operation))
            return nullptr;
        QString filename;
        if (!pathFromPython(path, &filename))
            return nullptr;
        if (fileformats::isNative(filename)) {
            PyErr_SetString(PyExc_ValueError, "Use Session.load for native USD files");
            return nullptr;
        }
        const QFileInfo info(filename);
        if (info.isDir()) {
            PyErr_SetString(PyExc_IsADirectoryError, filename.toUtf8().constData());
            return nullptr;
        }
        if (!info.exists()) {
            PyErr_SetString(PyExc_FileNotFoundError, filename.toUtf8().constData());
            return nullptr;
        }
        if (!info.isFile()) {
            PyErr_SetString(PyExc_OSError, "Input path is not a regular file");
            return nullptr;
        }
        try {
            return wrapUsdStage(fileformats::read(filename, interactive != 0, QString::fromUtf8(operation)));
        } catch (...) {
            return translateError();
        }
    }

    PyObject* importOptions(PyObject*, PyObject* args, PyObject* kwargs)
    {
        const char* name = nullptr;
        static const char* keywords[] = { "name", nullptr };
        if (!PyArg_ParseTupleAndKeywords(args, kwargs, "s", const_cast<char**>(keywords), &name))
            return nullptr;
        try {
            auto options = settingsObject(fileformats::importOptions(QString::fromUtf8(name)));
            Py_INCREF(options->value);
            return options->value;
        } catch (...) {
            return translateError();
        }
    }

    PyObject* setImportOptions(PyObject*, PyObject* args, PyObject* kwargs)
    {
        const char* name = nullptr;
        PyObject* options = nullptr;
        static const char* keywords[] = { "name", "options", nullptr };
        if (!PyArg_ParseTupleAndKeywords(args, kwargs, "sO", const_cast<char**>(keywords), &name, &options))
            return nullptr;
        try {
            fileformats::setImportOptions(QString::fromUtf8(name), retain(options));
            Py_RETURN_NONE;
        } catch (...) {
            return translateError();
        }
    }
    PyObject* write(PyObject*, PyObject* args, PyObject* kwargs)
    {
        PyObject* source = nullptr;
        PyObject* path = nullptr;
        int interactive = 0;
        static const char* keywords[] = { "stage", "path", "interactive", nullptr };
        if (!PyArg_ParseTupleAndKeywords(args, kwargs, "OO|p", const_cast<char**>(keywords), &source, &path,
                                         &interactive))
            return nullptr;
        UsdStageRefPtr stage;
        QString filename;
        if (!pyToUsdStage(source, &stage) || !pathFromPython(path, &filename))
            return nullptr;
        try {
            return PyBool_FromLong(fileformats::write(stage, filename, interactive != 0));
        } catch (...) {
            return translateError();
        }
    }
    PyObject* filters(PyObject*, PyObject* args)
    {
        int writing = 0;
        if (!PyArg_ParseTuple(args, "|p", &writing))
            return nullptr;
        try {
            return PyUnicode_FromString(fileformats::filters(writing != 0).toUtf8().constData());
        } catch (...) {
            return translateError();
        }
    }
    PyMethodDef methods[]
        = { { "registerFileFormat", reinterpret_cast<PyCFunction>(registerFormat), METH_VARARGS | METH_KEYWORDS,
              "Register Python callbacks with the core file-format registry" },
            { "unregisterFileFormat", reinterpret_cast<PyCFunction>(unregisterFormat), METH_VARARGS | METH_KEYWORDS,
              "Remove a core registration" },
            { "fileFormats", formats, METH_NOARGS, "Return core registration metadata" },
            { "readFile", reinterpret_cast<PyCFunction>(read), METH_VARARGS | METH_KEYWORDS,
              "Load an external file as an in-memory USD stage" },
            { "importOptions", reinterpret_cast<PyCFunction>(importOptions), METH_VARARGS | METH_KEYWORDS,
              "Return remembered import settings for a registered format" },
            { "setImportOptions", reinterpret_cast<PyCFunction>(setImportOptions), METH_VARARGS | METH_KEYWORDS,
              "Set remembered import settings; JSON-compatible values persist across restarts" },
            { "writeFile", reinterpret_cast<PyCFunction>(write), METH_VARARGS | METH_KEYWORDS,
              "Export a USD stage through the core registry" },
            { "_filters", filters, METH_VARARGS, "Return core dialog filters for diagnostics" },
            { nullptr, nullptr, 0, nullptr } };
    PyModuleDef nativeModule = { PyModuleDef_HEAD_INIT, "stageviz.plugins", nullptr, -1, methods };
}  // namespace
void
releasePyPlugins()
{
    fileformats::unregisterProvider(&providerTag);
}
int
addPyPluginsModule(PyObject* module)
{
    Ref formats(PyModule_Create(&nativeModule));
    if (!formats.value)
        return -1;
    if (PyDict_SetItemString(PyImport_GetModuleDict(), "stageviz.plugins", formats.value) != 0)
        return -1;
    return PyModule_AddObject(module, "plugins", formats.release());
}
}  // namespace stageviz::python
