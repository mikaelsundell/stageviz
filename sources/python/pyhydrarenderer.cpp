// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 - present Mikael Sundell

#include "pyhydrarenderer.h"
#include "application.h"
#include "hydraplugins.h"
#include "hydrarenderer.h"
#include <QThread>
#include <cmath>
#include <exception>
#include <limits>
#include <new>
#include <pxr/base/gf/vec2f.h>
#include <pxr/base/tf/token.h>
#include <pxr/pxr.h>
#include <stdexcept>

namespace stageviz::python {
namespace {
    PXR_NAMESPACE_USING_DIRECTIVE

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
        int minSamples = 0, maxSamples = 0, allAovs = 0;
        int red = 0, green = 0, blue = 0;
        if (!PyArg_ParseTuple(args, "ii|pssssiip(iii):render_frame", &width, &height, &fitResolution, &output, &channel,
                              &cameraPath, &settingsPath, &minSamples, &maxSamples, &allAovs, &red, &green, &blue))
            return nullptr;
        if (red < 0 || red > 255 || green < 0 || green > 255 || blue < 0 || blue > 255) {
            PyErr_SetString(PyExc_ValueError, "Render background channels must be integers from 0 to 255");
            return nullptr;
        }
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
                                                           QString::fromUtf8(settingsPath), minSamples, maxSamples,
                                                           allAovs != 0, qRgb(red, green, blue));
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

    PyObject* saveImageFile(RendererObject* self, const char* filename, bool display, bool linearExr)
    {
        if (!self->renderer || QThread::currentThread() != QCoreApplication::instance()->thread()) {
            PyErr_SetString(PyExc_RuntimeError, "Image export requires an open renderer on the application thread");
            return nullptr;
        }
        try {
            if (linearExr)
                self->renderer->saveLinearExr(QString::fromUtf8(filename));
            else
                self->renderer->saveImage(QString::fromUtf8(filename), display);
            Py_RETURN_NONE;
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
        return saveImageFile(self, filename, false, true);
    }

    PyObject* saveImage(RendererObject* self, PyObject* args)
    {
        const char* filename;
        int display = 0;
        if (!PyArg_ParseTuple(args, "s|p:save_image", &filename, &display))
            return nullptr;
        return saveImageFile(self, filename, display != 0, false);
    }

    PyObject* saveAovs(RendererObject* self, PyObject* args)
    {
        const char* filename;
        const char* aov = "";
        if (!PyArg_ParseTuple(args, "s|s:save_aovs", &filename, &aov))
            return nullptr;
        if (!self->renderer || QThread::currentThread() != QCoreApplication::instance()->thread()) {
            PyErr_SetString(PyExc_RuntimeError, "AOV export requires an open renderer on the application thread");
            return nullptr;
        }
        try {
            self->renderer->saveAovs(QString::fromUtf8(filename), QString::fromUtf8(aov));
            Py_RETURN_NONE;
        } catch (const std::invalid_argument& error) {
            PyErr_SetString(PyExc_ValueError, error.what());
        } catch (const std::exception& error) {
            PyErr_SetString(PyExc_RuntimeError, error.what());
        }
        return nullptr;
    }

    PyObject* samplePixel(RendererObject* self, PyObject* args)
    {
        int x, y;
        if (!PyArg_ParseTuple(args, "ii:sample_pixel", &x, &y))
            return nullptr;
        if (!self->renderer || QThread::currentThread() != QCoreApplication::instance()->thread()) {
            PyErr_SetString(PyExc_RuntimeError, "Pixel sampling requires an open renderer on the application thread");
            return nullptr;
        }
        try {
            const auto sample = self->renderer->samplePixel(x, y);
            if (!sample)
                Py_RETURN_NONE;
            auto* values = PyTuple_New(sample->values.size());
            if (!values)
                return nullptr;
            for (qsizetype i = 0; i < sample->values.size(); ++i) {
                auto* component = PyFloat_FromDouble(sample->values[i]);
                if (!component) {
                    Py_DECREF(values);
                    return nullptr;
                }
                PyTuple_SET_ITEM(values, i, component);
            }
            return Py_BuildValue("(N(iii))", values, qRed(sample->displayColor), qGreen(sample->displayColor),
                                 qBlue(sample->displayColor));
        } catch (const std::bad_alloc&) {
            return PyErr_NoMemory();
        }
    }

    PyObject* setPaused(RendererObject* self, PyObject* args)
    {
        int paused;
        if (!PyArg_ParseTuple(args, "p:set_paused", &paused))
            return nullptr;
        if (!self->renderer || QThread::currentThread() != QCoreApplication::instance()->thread()) {
            PyErr_SetString(PyExc_RuntimeError, "Pausing requires an open renderer on the application thread");
            return nullptr;
        }
        try {
            return PyBool_FromLong(self->renderer->setPaused(paused != 0));
        } catch (const std::exception& error) {
            PyErr_SetString(PyExc_RuntimeError, error.what());
            return nullptr;
        }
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

    VtValue settingValue(PyObject* value)
    {
        if (PyBool_Check(value))
            return VtValue(value == Py_True);
        if (PyLong_Check(value)) {
            const auto number = PyLong_AsLong(value);
            if (!PyErr_Occurred() && number >= std::numeric_limits<int>::min()
                && number <= std::numeric_limits<int>::max())
                return VtValue(static_cast<int>(number));
            if (!PyErr_Occurred())
                PyErr_SetString(PyExc_OverflowError, "Renderer setting integers must fit in a signed 32-bit value");
            return {};
        }
        if (PyFloat_Check(value)) {
            const auto number = PyFloat_AsDouble(value);
            if (std::isfinite(number) && std::abs(number) <= std::numeric_limits<float>::max())
                return VtValue(static_cast<float>(number));
            PyErr_SetString(PyExc_ValueError, "Renderer setting floats must be finite and fit in a 32-bit float");
            return {};
        }
        if (PyUnicode_Check(value)) {
            Py_ssize_t length;
            if (const char* text = PyUnicode_AsUTF8AndSize(value, &length))
                return VtValue(std::string(text, length));
            return {};
        }
        if (PyTuple_Check(value) && PyTuple_Size(value) == 2) {
            GfVec2f vector;
            for (int i = 0; i < 2; ++i) {
                const double number = PyFloat_AsDouble(PyTuple_GET_ITEM(value, i));
                if (PyErr_Occurred())
                    return {};
                if (!std::isfinite(number) || std::abs(number) > std::numeric_limits<float>::max()) {
                    PyErr_SetString(PyExc_ValueError, "Renderer setting vectors must contain two finite 32-bit floats");
                    return {};
                }
                vector[i] = static_cast<float>(number);
            }
            return VtValue(vector);
        }
        PyErr_SetString(PyExc_TypeError, "Renderer settings accept bool, int, float, str or a two-number tuple");
        return {};
    }

    PyObject* setPurposes(RendererObject* self, PyObject* args)
    {
        const char* name;
        int guides, proxy, render;
        if (!PyArg_ParseTuple(args, "sppp:set_purposes", &name, &guides, &proxy, &render))
            return nullptr;
        const auto purpose = parseMaterialPurpose(QString::fromUtf8(name));
        if (!purpose) {
            PyErr_SetString(PyExc_ValueError, "Expected default, preview or full");
            return nullptr;
        }
        if (!self->renderer || QThread::currentThread() != QCoreApplication::instance()->thread()) {
            PyErr_SetString(PyExc_RuntimeError, "Purpose settings require an open renderer on the application thread");
            return nullptr;
        }
        self->renderer->setPurposes(*purpose, guides != 0, proxy != 0, render != 0);
        Py_RETURN_NONE;
    }

    PyObject* setRendererSettings(RendererObject* self, PyObject* args)
    {
        PyObject* values;
        if (!PyArg_ParseTuple(args, "O:set_renderer_settings", &values))
            return nullptr;
        if (!PyDict_Check(values)) {
            PyErr_SetString(PyExc_TypeError, "Renderer settings must be a dict");
            return nullptr;
        }
        if (!self->renderer || QThread::currentThread() != QCoreApplication::instance()->thread()) {
            PyErr_SetString(PyExc_RuntimeError, "Renderer settings require an open renderer on the application thread");
            return nullptr;
        }
        try {
            VtDictionary settings;
            Py_ssize_t position = 0;
            PyObject *key, *value;
            while (PyDict_Next(values, &position, &key, &value)) {
                Py_ssize_t length;
                const char* text = PyUnicode_AsUTF8AndSize(key, &length);
                if (!text)
                    return nullptr;
                const std::string name(text, length);
                if (name.empty() || name.find('\0') != std::string::npos) {
                    PyErr_SetString(PyExc_ValueError, "Renderer setting names must be nonempty and contain no NUL");
                    return nullptr;
                }
                auto converted = settingValue(value);
                if (converted.IsEmpty())
                    return nullptr;
                settings[name] = std::move(converted);
            }
            self->renderer->setRendererSettings(settings);
            Py_RETURN_NONE;
        } catch (const std::bad_alloc&) {
            return PyErr_NoMemory();
        } catch (const std::exception& error) {
            PyErr_SetString(PyExc_RuntimeError, error.what());
            return nullptr;
        }
    }

    PyObject* rendererSettings(RendererObject* self, PyObject*)
    {
        if (!self->renderer || QThread::currentThread() != QCoreApplication::instance()->thread()) {
            PyErr_SetString(PyExc_RuntimeError, "Renderer settings require an open renderer on the application thread");
            return nullptr;
        }
        try {
            const auto settings = self->renderer->rendererSettings();
            auto* result = PyDict_New();
            if (!result)
                return nullptr;
            for (const auto& [key, value] : settings) {
                PyObject* item = nullptr;
                if (value.IsHolding<bool>())
                    item = PyBool_FromLong(value.UncheckedGet<bool>());
                else if (value.IsHolding<int>())
                    item = PyLong_FromLong(value.UncheckedGet<int>());
                else if (value.IsHolding<float>())
                    item = PyFloat_FromDouble(value.UncheckedGet<float>());
                else if (value.IsHolding<double>())
                    item = PyFloat_FromDouble(value.UncheckedGet<double>());
                else if (value.IsHolding<std::string>()) {
                    const auto& text = value.UncheckedGet<std::string>();
                    item = PyUnicode_FromStringAndSize(text.data(), text.size());
                }
                else if (value.IsHolding<TfToken>())
                    item = PyUnicode_FromString(value.UncheckedGet<TfToken>().GetText());
                else if (value.IsHolding<GfVec2f>()) {
                    const auto& vector = value.UncheckedGet<GfVec2f>();
                    item = Py_BuildValue("(ff)", vector[0], vector[1]);
                }
                else
                    continue;
                const int inserted = item ? PyDict_SetItemString(result, key.c_str(), item) : -1;
                Py_XDECREF(item);
                if (inserted < 0) {
                    Py_DECREF(result);
                    return nullptr;
                }
            }
            return result;
        } catch (const std::bad_alloc&) {
            return PyErr_NoMemory();
        } catch (const std::exception& error) {
            PyErr_SetString(PyExc_RuntimeError, error.what());
            return nullptr;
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
        const auto& plugins = hydraPluginRuntime();
        return Py_BuildValue("{s:s,s:s,s:s,s:(iii),s:i,s:O,s:s,s:s,s:s,s:s}", "configuration", PROJECT_CONFIG,
                             "runtime", runtime, "qt_version", qVersion(), "usd_version", PXR_MAJOR_VERSION,
                             PXR_MINOR_VERSION, PXR_PATCH_VERSION, "max_preview_dimension",
                             HydraRenderer::maxPreviewDimension, "packaged_renderman",
                             plugins.packagedRenderMan ? Py_True : Py_False, "renderman_version",
                             plugins.renderManVersion.toUtf8().constData(), "renderman_root",
                             plugins.renderManRoot.toUtf8().constData(), "renderman_startup_preference",
                             plugins.renderManStartupPreference.toUtf8().constData(), "renderman_preference",
                             preferredRenderManVersion().toUtf8().constData());
    }

    PyObject* setRenderManPreference(PyObject*, PyObject* args)
    {
        const char* version;
        if (!PyArg_ParseTuple(args, "s:set_renderman_preference", &version))
            return nullptr;
        if (!setPreferredRenderManVersion(QString::fromUtf8(version))) {
            PyErr_SetString(PyExc_ValueError, "Expected auto, 28.0 or 27.3");
            return nullptr;
        }
        Py_RETURN_NONE;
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
                              { "save_image", reinterpret_cast<PyCFunction>(saveImage), METH_VARARGS,
                                "Save linear Beauty or selected display pixels without display overlays." },
                              { "save_aovs", reinterpret_cast<PyCFunction>(saveAovs), METH_VARARGS,
                                "Save one or all active AOVs to a full-float OpenEXR." },
                              { "sample_pixel", reinterpret_cast<PyCFunction>(samplePixel), METH_VARARGS,
                                "Return original pixel components and the corresponding display RGB." },
                              { "set_paused", reinterpret_cast<PyCFunction>(setPaused), METH_VARARGS,
                                "Pause or resume the delegate's background rendering." },
                              { "set_purposes", reinterpret_cast<PyCFunction>(setPurposes), METH_VARARGS,
                                "Set material and geometry purposes independently of the viewport." },
                              { "set_renderer_settings", reinterpret_cast<PyCFunction>(setRendererSettings),
                                METH_VARARGS, "Replace typed delegate setting overrides for the next preview." },
                              { "renderer_settings", reinterpret_cast<PyCFunction>(rendererSettings), METH_NOARGS,
                                "Return advertised settings and explicit overrides for this delegate." },
                              { "available_aovs", reinterpret_cast<PyCFunction>(availableAovs), METH_NOARGS,
                                "Return the delegate's advertised preview outputs." },
                              { "available_channels", reinterpret_cast<PyCFunction>(availableChannels), METH_NOARGS,
                                "Return the channels of the last available output buffer." },
                              { "runtime_info", runtimeInfo, METH_NOARGS | METH_STATIC,
                                "Return Stageviz build and runtime details for the preview host." },
                              { "set_renderman_preference", setRenderManPreference, METH_VARARGS | METH_STATIC,
                                "Select the preferred packaged RenderMan version for the next launch." },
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
