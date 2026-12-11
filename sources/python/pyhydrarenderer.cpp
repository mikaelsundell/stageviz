// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 - present Mikael Sundell

#include "pyhydrarenderer.h"
#include "application.h"
#include "hydrarenderer.h"
#include <QThread>
#include <exception>
#include <new>
#include <pxr/pxr.h>
#include <stdexcept>

namespace stageviz::python {
namespace {
    struct RendererObject {
        PyObject_HEAD HydraRenderer* renderer;
    };

    PyTypeObject hydraRendererType = { PyVarObject_HEAD_INIT(nullptr, 0) };

    PyObject* createRenderer(PyTypeObject* type, PyObject* args, PyObject* keywords)
    {
        const char* rendererId;
        if (keywords && PyDict_Size(keywords)) {
            PyErr_SetString(PyExc_TypeError, "HydraRenderer accepts a positional renderer ID");
            return nullptr;
        }
        if (!PyArg_ParseTuple(args, "s:HydraRenderer", &rendererId))
            return nullptr;
        auto* self = reinterpret_cast<RendererObject*>(type->tp_alloc(type, 0));
        if (!self)
            return nullptr;
        try {
            self->renderer = new HydraRenderer(QString::fromUtf8(rendererId));
            return reinterpret_cast<PyObject*>(self);
        } catch (const std::bad_alloc&) {
            PyErr_NoMemory();
        } catch (const std::exception& error) {
            PyErr_SetString(PyExc_RuntimeError, error.what());
        }
        Py_DECREF(self);
        return nullptr;
    }

    void destroyRenderer(RendererObject* self)
    {
        delete self->renderer;
        Py_TYPE(self)->tp_free(reinterpret_cast<PyObject*>(self));
    }

    PyObject* closeRenderer(RendererObject* self, PyObject*)
    {
        if (self->renderer && QThread::currentThread() != QCoreApplication::instance()->thread()) {
            PyErr_SetString(PyExc_RuntimeError, "Close the Hydra preview on the Stageviz application thread");
            return nullptr;
        }
        delete self->renderer;
        self->renderer = nullptr;
        Py_RETURN_NONE;
    }

    PyObject* renderFrame(RendererObject* self, PyObject* args)
    {
        int width, height;
        int fitResolution = 0;
        const char* output = "color";
        const char* channel = "rgb";
        const char* cameraPath = "";
        const char* settingsPath = "";
        if (!PyArg_ParseTuple(args, "ii|pssss:render_frame", &width, &height, &fitResolution, &output, &channel,
                              &cameraPath, &settingsPath))
            return nullptr;
        if (!self->renderer) {
            PyErr_SetString(PyExc_RuntimeError, "The Hydra renderer is closed");
            return nullptr;
        }
        try {
            auto* application = stageviz::app();
            if (!application || QThread::currentThread() != application->thread())
                throw std::runtime_error("Hydra preview frames require the Stageviz application thread");
            const auto frame = self->renderer->renderFrame(*application->session(), width, height, fitResolution,
                                                           QString::fromUtf8(output), QString::fromUtf8(channel),
                                                           QString::fromUtf8(cameraPath),
                                                           QString::fromUtf8(settingsPath));
            if (frame.image.isNull())
                Py_RETURN_NONE;
            auto* pixels = PyBytes_FromStringAndSize(reinterpret_cast<const char*>(frame.image.constBits()),
                                                     frame.image.sizeInBytes());
            if (!pixels)
                return nullptr;
            return Py_BuildValue("(iiNO)", frame.image.width(), frame.image.height(), pixels,
                                 frame.converged ? Py_True : Py_False);
        } catch (const std::bad_alloc&) {
            return PyErr_NoMemory();
        } catch (const std::invalid_argument& error) {
            PyErr_SetString(PyExc_ValueError, error.what());
        } catch (const std::exception& error) {
            PyErr_SetString(PyExc_RuntimeError, error.what());
        }
        return nullptr;
    }

    PyObject* saveLinearExr(RendererObject* self, PyObject* args)
    {
        const char* filename;
        if (!PyArg_ParseTuple(args, "s:save_linear_exr", &filename))
            return nullptr;
        if (!self->renderer || QThread::currentThread() != QCoreApplication::instance()->thread()) {
            PyErr_SetString(PyExc_RuntimeError, "EXR export requires an open renderer on the application thread");
            return nullptr;
        }
        try {
            self->renderer->saveLinearExr(QString::fromUtf8(filename));
            Py_RETURN_NONE;
        } catch (const std::invalid_argument& error) {
            PyErr_SetString(PyExc_ValueError, error.what());
        } catch (const std::exception& error) {
            PyErr_SetString(PyExc_RuntimeError, error.what());
        }
        return nullptr;
    }

    template<QStringList (HydraRenderer::*getter)() const> PyObject* previewOptions(RendererObject* self, PyObject*)
    {
        if (!self->renderer || QThread::currentThread() != QCoreApplication::instance()->thread()) {
            PyErr_SetString(PyExc_RuntimeError, "Preview options require an open renderer on the application thread");
            return nullptr;
        }
        try {
            const auto options = (self->renderer->*getter)();
            auto* result = PyList_New(options.size());
            if (!result)
                return nullptr;
            for (qsizetype i = 0; i < options.size(); ++i) {
                auto* item = PyUnicode_FromString(options.at(i).toUtf8().constData());
                if (!item) {
                    Py_DECREF(result);
                    return nullptr;
                }
                PyList_SET_ITEM(result, i, item);
            }
            return result;
        } catch (const std::bad_alloc&) {
            return PyErr_NoMemory();
        }
    }

    PyObject* runtimeInfo(PyObject*, PyObject*)
    {
#if defined(_MSC_VER) && defined(_DLL) && defined(_DEBUG)
        const char* runtime = "MSVC /MDd";
#elif defined(_MSC_VER) && defined(_DLL)
        const char* runtime = "MSVC /MD";
#elif defined(_MSC_VER)
        const char* runtime = "MSVC static CRT";
#else
        const char* runtime = "platform default";
#endif
        return Py_BuildValue("{s:s,s:s,s:s,s:(iii)}", "configuration", PROJECT_CONFIG, "runtime", runtime, "qt_version",
                             qVersion(), "usd_version", PXR_MAJOR_VERSION, PXR_MINOR_VERSION, PXR_PATCH_VERSION);
    }

    PyObject* availableAovs(RendererObject* self, PyObject* args)
    {
        return previewOptions<&HydraRenderer::availableAovs>(self, args);
    }

    PyObject* availableChannels(RendererObject* self, PyObject* args)
    {
        return previewOptions<&HydraRenderer::availableChannels>(self, args);
    }

    PyObject* availableRenderers(PyObject*, PyObject*)
    {
        try {
            const auto plugins = HydraRenderer::availableRenderers();
            PyObject* result = PyList_New(plugins.size());
            if (!result)
                return nullptr;
            for (qsizetype i = 0; i < plugins.size(); ++i) {
                const auto& plugin = plugins.at(i);
                PyObject* item = Py_BuildValue("{s:s,s:s,s:s,s:i,s:O}", "id", plugin.id.toUtf8().constData(),
                                               "display_name", plugin.displayName.toUtf8().constData(), "library_path",
                                               plugin.libraryPath.toUtf8().constData(), "priority", plugin.priority,
                                               "loaded", plugin.loaded ? Py_True : Py_False);
                if (!item) {
                    Py_DECREF(result);
                    return nullptr;
                }
                PyList_SET_ITEM(result, i, item);
            }
            return result;
        } catch (const std::bad_alloc&) {
            return PyErr_NoMemory();
        } catch (const std::exception& error) {
            PyErr_SetString(PyExc_RuntimeError, error.what());
        } catch (...) {
            PyErr_SetString(PyExc_RuntimeError, "Hydra renderer discovery failed");
        }
        return nullptr;
    }

    PyMethodDef methods[] = { { "available_renderers", availableRenderers, METH_NOARGS | METH_STATIC,
                                "Return registered renderer metadata without loading plugin libraries. "
                                "Registration does not guarantee compatibility or runtime availability." },
                              { "render_frame", reinterpret_cast<PyCFunction>(renderFrame), METH_VARARGS,
                                "Advance the live preview and return an owned RGB32 frame if available." },
                              { "save_linear_exr", reinterpret_cast<PyCFunction>(saveLinearExr), METH_VARARGS,
                                "Save the latest floating-point Beauty output as scene-linear OpenEXR." },
                              { "available_aovs", reinterpret_cast<PyCFunction>(availableAovs), METH_NOARGS,
                                "Return the delegate's advertised preview outputs." },
                              { "available_channels", reinterpret_cast<PyCFunction>(availableChannels), METH_NOARGS,
                                "Return the channels of the last available output buffer." },
                              { "runtime_info", runtimeInfo, METH_NOARGS | METH_STATIC,
                                "Return Stageviz build and runtime details for the preview host." },
                              { "close", reinterpret_cast<PyCFunction>(closeRenderer), METH_NOARGS,
                                "Release the delegate and close this preview." },
                              { nullptr, nullptr, 0, nullptr } };
}  // namespace

bool
initPyHydraRendererType()
{
    hydraRendererType.tp_name = "stageviz.HydraRenderer";
    hydraRendererType.tp_basicsize = sizeof(RendererObject);
    hydraRendererType.tp_flags = Py_TPFLAGS_DEFAULT;
    hydraRendererType.tp_methods = methods;
    hydraRendererType.tp_doc = "Hydra renderer discovery and independent live CPU previews.";
    hydraRendererType.tp_new = createRenderer;
    hydraRendererType.tp_dealloc = reinterpret_cast<destructor>(destroyRenderer);
    return PyType_Ready(&hydraRendererType) >= 0;
}

int
addPyHydraRendererType(PyObject* module)
{
    Py_INCREF(&hydraRendererType);
    if (PyModule_AddObject(module, "HydraRenderer", reinterpret_cast<PyObject*>(&hydraRendererType)) < 0) {
        Py_DECREF(&hydraRendererType);
        return -1;
    }
    return 0;
}

}  // namespace stageviz::python
