// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell
// https://github.com/mikaelsundell/stageviz

#include "pysession.h"
#include "commandlayer.h"
#include "commandstack.h"
#include "commandstage.h"
#include "pyselectionlist.h"
#include "pyutils.h"
#include "pyviewstate.h"
#include <QReadWriteLock>
#include <limits>
#include <pxr/base/tf/pyLock.h>

namespace stageviz::python {

static void
PySession_dealloc(PySessionObject* self)
{
    Py_TYPE(self)->tp_free(reinterpret_cast<PyObject*>(self));
}

static PyObject*
PySession_new(PyTypeObject* type, PyObject*, PyObject*)
{
    PySessionObject* self = reinterpret_cast<PySessionObject*>(type->tp_alloc(type, 0));
    if (self)
        self->session = currentSession();
    return reinterpret_cast<PyObject*>(self);
}

static PyObject*
PySession_beginProgressBlock(PySessionObject* self, PyObject* args, PyObject* kwargs)
{
    if (!checkSession(self->session))
        return nullptr;

    const char* name = nullptr;
    Py_ssize_t count = 0;

    static const char* keywords[] = { "name", "count", nullptr };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "s|n", const_cast<char**>(keywords), &name, &count))
        return nullptr;

    self->session->beginProgressBlock(QString::fromUtf8(name), static_cast<size_t>(count));
    Py_RETURN_NONE;
}

static PyObject*
PySession_updateProgressNotify(PySessionObject* self, PyObject* args, PyObject* kwargs)
{
    if (!checkSession(self->session))
        return nullptr;

    const char* message = nullptr;
    Py_ssize_t completed = 0;
    PyObject* pyPaths = Py_None;
    long status = 0;
    PyObject* pyDetails = Py_None;

    static const char* keywords[] = { "message", "completed", "paths", "status", "details", nullptr };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "sn|OlO", const_cast<char**>(keywords), &message, &completed,
                                     &pyPaths, &status, &pyDetails)) {
        return nullptr;
    }

    QList<SdfPath> paths;
    if (!pyToPathList(pyPaths, &paths))
        return nullptr;

    QVariantMap details;
    if (pyDetails && pyDetails != Py_None) {
        details = pyToVariantMap(pyDetails);
        if (PyErr_Occurred())
            return nullptr;
    }

    Session::Notify notify(QString::fromUtf8(message), paths, toNotifyStatus(status), details);
    self->session->updateProgressNotify(notify, static_cast<size_t>(completed));
    Py_RETURN_NONE;
}

static PyObject*
PySession_cancelProgressBlock(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;

    self->session->cancelProgressBlock();
    Py_RETURN_NONE;
}

static PyObject*
PySession_endProgressBlock(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;

    self->session->endProgressBlock();
    Py_RETURN_NONE;
}

static PyObject*
PySession_isProgressBlockCancelled(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;

    return PyBool_FromLong(self->session->isProgressBlockCancelled());
}

static PyObject*
PySession_newStage(PySessionObject* self, PyObject* args, PyObject* kwargs)
{
    if (!checkSession(self->session))
        return nullptr;

    long policy = static_cast<long>(Session::LoadPolicy::All);
    static const char* keywords[] = { "policy", nullptr };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|l", const_cast<char**>(keywords), &policy))
        return nullptr;

    return PyBool_FromLong(self->session->newStage(toLoadPolicy(policy)));
}

static PyObject*
PySession_load(PySessionObject* self, PyObject* args, PyObject* kwargs)
{
    if (!checkSession(self->session))
        return nullptr;

    const char* filename = nullptr;
    long policy = static_cast<long>(Session::LoadPolicy::All);

    int interactive = 0;
    static const char* keywords[] = { "filename", "policy", "interactive", nullptr };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "s|lp", const_cast<char**>(keywords), &filename, &policy,
                                     &interactive))
        return nullptr;

    return PyBool_FromLong(
        self->session->loadFromFile(QString::fromUtf8(filename), toLoadPolicy(policy), interactive != 0));
}

static PyObject*
PySession_save(PySessionObject* self, PyObject* args)
{
    if (!checkSession(self->session))
        return nullptr;

    const char* filename = nullptr;
    if (!PyArg_ParseTuple(args, "s", &filename))
        return nullptr;

    return PyBool_FromLong(self->session->saveToFile(QString::fromUtf8(filename)));
}

static PyObject*
PySession_saveLayer(PySessionObject* self, PyObject* args)
{
    if (!checkSession(self->session))
        return nullptr;

    const char* identifier = nullptr;
    if (!PyArg_ParseTuple(args, "s", &identifier))
        return nullptr;

    return PyBool_FromLong(self->session->saveLayer(QString::fromUtf8(identifier)));
}

static PyObject*
PySession_saveLayerAs(PySessionObject* self, PyObject* args)
{
    if (!checkSession(self->session))
        return nullptr;

    const char* identifier = nullptr;
    const char* filename = nullptr;
    if (!PyArg_ParseTuple(args, "ss", &identifier, &filename))
        return nullptr;

    return PyBool_FromLong(self->session->saveLayerAs(QString::fromUtf8(identifier), QString::fromUtf8(filename)));
}

static PyObject*
PySession_copyLayerToFile(PySessionObject* self, PyObject* args)
{
    if (!checkSession(self->session))
        return nullptr;

    const char* identifier = nullptr;
    const char* filename = nullptr;
    if (!PyArg_ParseTuple(args, "ss", &identifier, &filename))
        return nullptr;

    return PyBool_FromLong(self->session->copyLayerToFile(QString::fromUtf8(identifier), QString::fromUtf8(filename)));
}

static PyObject*
PySession_copy(PySessionObject* self, PyObject* args)
{
    if (!checkSession(self->session))
        return nullptr;

    const char* filename = nullptr;
    if (!PyArg_ParseTuple(args, "s", &filename))
        return nullptr;

    return PyBool_FromLong(self->session->copyToFile(QString::fromUtf8(filename)));
}

static PyObject*
PySession_snapshot(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;
    try {
        return wrapUsdStage(self->session->snapshot());
    } catch (const std::exception& error) {
        PyErr_SetString(PyExc_RuntimeError, error.what());
        return nullptr;
    }
}

static PyObject*
PySession_snapshotPaths(PySessionObject* self, PyObject* args)
{
    if (!checkSession(self->session))
        return nullptr;
    PyObject* paths = nullptr;
    if (!PyArg_ParseTuple(args, "O", &paths))
        return nullptr;
    QList<SdfPath> values;
    if (!pyToPathList(paths, &values))
        return nullptr;
    try {
        return wrapUsdStage(self->session->snapshotPaths(values));
    } catch (const std::exception& error) {
        PyErr_SetString(PyExc_RuntimeError, error.what());
        return nullptr;
    }
}

static PyObject*
PySession_flatten(PySessionObject* self, PyObject* args)
{
    if (!checkSession(self->session))
        return nullptr;

    const char* filename = nullptr;
    if (!PyArg_ParseTuple(args, "s", &filename))
        return nullptr;

    return PyBool_FromLong(self->session->flattenToFile(QString::fromUtf8(filename)));
}

static PyObject*
PySession_flattenPaths(PySessionObject* self, PyObject* args)
{
    if (!checkSession(self->session))
        return nullptr;

    PyObject* pyPaths = nullptr;
    const char* filename = nullptr;
    if (!PyArg_ParseTuple(args, "Os", &pyPaths, &filename))
        return nullptr;

    QList<SdfPath> paths;
    if (!pyToPathList(pyPaths, &paths))
        return nullptr;

    return PyBool_FromLong(self->session->flattenPathsToFile(paths, QString::fromUtf8(filename)));
}

static PyObject*
PySession_loadState(PySessionObject* self, PyObject* args)
{
    if (!checkSession(self->session))
        return nullptr;

    const char* filename = nullptr;
    if (!PyArg_ParseTuple(args, "s", &filename))
        return nullptr;

    return PyBool_FromLong(self->session->loadState(QString::fromUtf8(filename)));
}

static PyObject*
PySession_saveState(PySessionObject* self, PyObject* args)
{
    if (!checkSession(self->session))
        return nullptr;

    const char* filename = nullptr;
    if (!PyArg_ParseTuple(args, "s", &filename))
        return nullptr;

    return PyBool_FromLong(self->session->saveState(QString::fromUtf8(filename)));
}

static PyObject*
PySession_isStateDirty(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;

    return PyBool_FromLong(self->session->isStateDirty());
}

static PyObject*
PySession_setPreserveState(PySessionObject* self, PyObject* args)
{
    if (!checkSession(self->session))
        return nullptr;

    int enabled = 0;
    if (!PyArg_ParseTuple(args, "p", &enabled))
        return nullptr;

    self->session->setPreserveState(enabled != 0);
    Py_RETURN_NONE;
}

static PyObject*
PySession_reload(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;

    return PyBool_FromLong(self->session->reload());
}

static PyObject*
PySession_close(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;

    return PyBool_FromLong(self->session->close());
}

static PyObject*
PySession_isLoaded(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;

    return PyBool_FromLong(self->session->isLoaded());
}

static PyObject*
PySession_mask(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;

    return pathListToPyList(self->session->mask());
}

static PyObject*
PySession_setMask(PySessionObject* self, PyObject* args)
{
    if (!checkSession(self->session))
        return nullptr;

    PyObject* pyPaths = nullptr;
    if (!PyArg_ParseTuple(args, "O", &pyPaths))
        return nullptr;

    QList<SdfPath> paths;
    if (!pyToPathList(pyPaths, &paths))
        return nullptr;

    self->session->setMask(paths);
    Py_RETURN_NONE;
}

static PyObject*
PySession_stageUp(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;

    return PyLong_FromLong(static_cast<long>(self->session->stageUp()));
}

static PyObject*
PySession_setStageUp(PySessionObject* self, PyObject* args)
{
    if (!checkSession(self->session))
        return nullptr;

    long value = 0;
    if (!PyArg_ParseTuple(args, "l", &value))
        return nullptr;

    self->session->setStageUp(toStageUp(value));
    Py_RETURN_NONE;
}

static PyObject*
PySession_loadPolicy(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;

    return PyLong_FromLong(static_cast<long>(self->session->loadPolicy()));
}

static PyObject*
PySession_boundingBox(PySessionObject* self, PyObject* args, PyObject* kwargs)
{
    if (!checkSession(self->session))
        return nullptr;

    static const char* keywords[] = { "paths", nullptr };
    PyObject* pathsObject = Py_None;
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|O", const_cast<char**>(keywords), &pathsObject))
        return nullptr;

    if (pathsObject == Py_None)
        return bboxToPyTuple(self->session->boundingBox());

    QList<SdfPath> paths;
    if (!pyToPathList(pathsObject, &paths))
        return nullptr;

    return bboxToPyTuple(self->session->boundingBox(paths));
}

static PyObject*
PySession_httpCacheSettings(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;
    const auto settings = self->session->httpCacheSettings();
    return Py_BuildValue("{s:s,s:O,s:K,s:i,s:K,s:i}", "directory",
                         settings.value("directory").toString().toUtf8().constData(), "temporary",
                         settings.value("temporary").toBool() ? Py_True : Py_False, "maxBytes",
                         static_cast<unsigned long long>(settings.value("maxBytes").toULongLong()), "maxAgeSeconds",
                         settings.value("maxAgeSeconds").toInt(), "usedBytes",
                         static_cast<unsigned long long>(settings.value("usedBytes").toULongLong()), "files",
                         settings.value("files").toInt());
}

static PyObject*
PySession_setHttpCacheSettings(PySessionObject* self, PyObject* args, PyObject* kwargs)
{
    if (!checkSession(self->session))
        return nullptr;
    PyObject* directory = Py_None;
    PyObject* maximum = Py_None;
    PyObject* age = Py_None;
    static const char* keywords[] = { "directory", "maxBytes", "maxAgeSeconds", nullptr };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|OOO", const_cast<char**>(keywords), &directory, &maximum, &age))
        return nullptr;
    QVariantMap settings;
    if (directory != Py_None) {
        if (!PyUnicode_Check(directory)) {
            PyErr_SetString(PyExc_TypeError, "directory must be a string or None");
            return nullptr;
        }
        Py_ssize_t length = 0;
        const char* value = PyUnicode_AsUTF8AndSize(directory, &length);
        if (!value)
            return nullptr;
        const QString path = QString::fromUtf8(value, length);
        if (path.contains(QChar::Null)) {
            PyErr_SetString(PyExc_ValueError, "directory cannot contain NUL characters");
            return nullptr;
        }
        settings.insert("directory", path);
    }
    for (const auto& field : { std::pair<const char*, PyObject*>("maxBytes", maximum),
                               std::pair<const char*, PyObject*>("maxAgeSeconds", age) }) {
        if (field.second == Py_None)
            continue;
        if (!PyLong_Check(field.second)) {
            PyErr_Format(PyExc_TypeError, "%s must be an integer or None", field.first);
            return nullptr;
        }
        const long long value = PyLong_AsLongLong(field.second);
        if (PyErr_Occurred())
            return nullptr;
        if (value < 0 || (qstrcmp(field.first, "maxAgeSeconds") == 0 && value > std::numeric_limits<int>::max())) {
            PyErr_Format(PyExc_ValueError, "%s is out of range", field.first);
            return nullptr;
        }
        settings.insert(field.first, QVariant::fromValue<qlonglong>(value));
    }
    return PyBool_FromLong(self->session->setHttpCacheSettings(settings));
}

static PyObject*
PySession_clearHttpCache(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;
    return PyBool_FromLong(self->session->clearHttpCache());
}

static PyObject*
PySession_filename(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;

    const QString name = self->session->filename();
    return PyUnicode_FromString(name.toUtf8().constData());
}

static PyObject*
PySession_editLayer(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;

    QReadLocker locker(self->session->stageLock());
    const UsdStageRefPtr stage = self->session->stageUnsafe();
    if (!stage)
        Py_RETURN_NONE;

    const SdfLayerHandle layer = stage->GetEditTarget().GetLayer();
    if (!layer)
        Py_RETURN_NONE;

    return PyUnicode_FromString(layer->GetIdentifier().c_str());
}

static PyObject*
PySession_editLayers(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;

    std::vector<SdfLayerHandle> layers;
    {
        QReadLocker locker(self->session->stageLock());
        const UsdStageRefPtr stage = self->session->stageUnsafe();
        if (!stage)
            return PyList_New(0);
        layers = stage->GetLayerStack(false);
    }

    PyObject* list = PyList_New(static_cast<Py_ssize_t>(layers.size()));
    if (!list)
        return nullptr;

    for (Py_ssize_t i = 0; i < static_cast<Py_ssize_t>(layers.size()); ++i) {
        PyObject* value = PyUnicode_FromString(layers[static_cast<size_t>(i)]->GetIdentifier().c_str());
        if (!value) {
            Py_DECREF(list);
            return nullptr;
        }
        PyList_SET_ITEM(list, i, value);
    }
    return list;
}

static PyObject*
PySession_setEditLayer(PySessionObject* self, PyObject* args)
{
    if (!checkSession(self->session))
        return nullptr;

    const char* identifier = nullptr;
    if (!PyArg_ParseTuple(args, "s", &identifier))
        return nullptr;

    SdfLayerHandle match;
    {
        QReadLocker locker(self->session->stageLock());
        const UsdStageRefPtr stage = self->session->stageUnsafe();
        if (!stage) {
            PyErr_SetString(PyExc_RuntimeError, "stage is not loaded");
            return nullptr;
        }

        const std::string requested(identifier);
        for (const SdfLayerHandle& layer : stage->GetLayerStack(false)) {
            if (!layer)
                continue;
            if (layer->GetIdentifier() == requested || layer->GetRealPath() == requested) {
                match = layer;
                break;
            }
        }
    }

    if (!match) {
        PyErr_SetString(PyExc_ValueError, "edit layer must identify a layer in the local layer stack");
        return nullptr;
    }

    {
        QReadLocker locker(self->session->stageLock());
        const UsdStageRefPtr stage = self->session->stageUnsafe();
        if (stage && stage->GetEditTarget().GetLayer() == match)
            Py_RETURN_TRUE;
    }

    CommandStack* stack = self->session->commandStack();
    if (!stack) {
        PyErr_SetString(PyExc_RuntimeError, "Invalid stageviz.CommandStack");
        return nullptr;
    }

    const QString layerIdentifier = QString::fromStdString(match->GetIdentifier());
    stack->execute(new Command(stageviz::setEditLayer(layerIdentifier)));
    Py_RETURN_TRUE;
}

static PyObject*
PySession_auxiliary(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;

    return wrapUsdStage(self->session->auxiliary());
}

static PyObject*
PySession_auxiliaryUnsafe(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;

    return wrapUsdStage(self->session->auxiliaryUnsafe());
}

static PyObject*
PySession_auxiliaryLock(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;

    QReadWriteLock* lock = self->session->auxiliaryLock();
    if (!lock)
        Py_RETURN_NONE;

    return PyLong_FromVoidPtr(lock);
}

static PyObject*
PySession_stage(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;

    UsdStageRefPtr stage;
    {
        // A stage writer can deliver Python USD notices while holding the lock.
        pxr::TfPyEnsureGILUnlockedObj allowPythonThreads;
        stage = self->session->stage();
    }
    return wrapUsdStage(stage);
}

static PyObject*
PySession_stageUnsafe(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;

    return wrapUsdStage(self->session->stageUnsafe());
}

static PyObject*
PySession_stageLock(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;

    QReadWriteLock* lock = self->session->stageLock();
    if (!lock)
        Py_RETURN_NONE;

    return PyLong_FromVoidPtr(lock);
}

static PyObject*
PySession_primsUpdate(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;

    Session::PrimsUpdate update;
    {
        pxr::TfPyEnsureGILUnlockedObj allowPythonThreads;
        update = self->session->primsUpdate();
    }
    return PyLong_FromLong(static_cast<long>(update));
}

static PyObject*
PySession_setPrimsUpdate(PySessionObject* self, PyObject* args)
{
    if (!checkSession(self->session))
        return nullptr;

    long value = 0;
    if (!PyArg_ParseTuple(args, "l", &value))
        return nullptr;

    self->session->setPrimsUpdate(toPrimsUpdate(value));
    Py_RETURN_NONE;
}

static PyObject*
PySession_commandStack(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;

    CommandStack* stack = self->session->commandStack();
    if (!stack)
        Py_RETURN_NONE;

    return PyLong_FromVoidPtr(stack);
}

static PyObject*
PySession_selectionList(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;

    return createPySelectionList(self->session->selectionList());
}

static PyObject*
PySession_selection(PySessionObject* self, PyObject* unused)
{
    return PySession_selectionList(self, unused);
}

static PyObject*
PySession_paths(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;

    SelectionList* selection = self->session->selectionList();
    if (!checkSelectionList(selection))
        return nullptr;

    return pathListToPyList(selection->paths());
}

static PyObject*
PySession_viewState(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;

    return createPyViewState(self->session);
}

static PyObject*
PySession_notifyRedraw(PySessionObject* self, PyObject*)
{
    if (!checkSession(self->session))
        return nullptr;

    self->session->notifyRedraw();
    Py_RETURN_NONE;
}

static PyObject*
PySession_notifyStatus(PySessionObject* self, PyObject* args)
{
    if (!checkSession(self->session))
        return nullptr;

    long status = static_cast<long>(Session::Notify::Status::Success);
    const char* message = nullptr;
    const char* details = "";

    if (!PyArg_ParseTuple(args, "ls|s", &status, &message, &details))
        return nullptr;

    self->session->notifyStatus(toNotifyStatus(status), QString::fromUtf8(message), QString::fromUtf8(details));

    Py_RETURN_NONE;
}

static PyObject*
PySession_setStatus(PySessionObject* self, PyObject* args)
{
    if (!checkSession(self->session))
        return nullptr;

    const char* message = nullptr;
    const char* details = "";

    if (!PyArg_ParseTuple(args, "s|s", &message, &details))
        return nullptr;

    self->session->notifyStatus(Session::Notify::Status::Success, QString::fromUtf8(message),
                                QString::fromUtf8(details));

    Py_RETURN_NONE;
}

static PyMethodDef PySession_methods[] = {
    { "beginProgressBlock", reinterpret_cast<PyCFunction>(PySession_beginProgressBlock), METH_VARARGS | METH_KEYWORDS,
      "Begin a progress block" },
    { "updateProgressNotify", reinterpret_cast<PyCFunction>(PySession_updateProgressNotify),
      METH_VARARGS | METH_KEYWORDS, "Update progress with a notification" },
    { "cancelProgressBlock", reinterpret_cast<PyCFunction>(PySession_cancelProgressBlock), METH_NOARGS,
      "Cancel the current progress block" },
    { "endProgressBlock", reinterpret_cast<PyCFunction>(PySession_endProgressBlock), METH_NOARGS,
      "End the current progress block" },
    { "isProgressBlockCancelled", reinterpret_cast<PyCFunction>(PySession_isProgressBlockCancelled), METH_NOARGS,
      "Check whether the progress block was cancelled" },
    { "newStage", reinterpret_cast<PyCFunction>(PySession_newStage), METH_VARARGS | METH_KEYWORDS,
      "Create a new stage" },
    { "load", reinterpret_cast<PyCFunction>(PySession_load), METH_VARARGS | METH_KEYWORDS,
      "Load a USD stage from file" },
    { "loadFromFile", reinterpret_cast<PyCFunction>(PySession_load), METH_VARARGS | METH_KEYWORDS,
      "Load a USD stage from file" },
    { "save", reinterpret_cast<PyCFunction>(PySession_save), METH_VARARGS, "Save the current stage to file" },
    { "saveToFile", reinterpret_cast<PyCFunction>(PySession_save), METH_VARARGS, "Save the current stage to file" },
    { "saveLayer", reinterpret_cast<PyCFunction>(PySession_saveLayer), METH_VARARGS,
      "Save one local file-backed layer by identifier" },
    { "saveLayerAs", reinterpret_cast<PyCFunction>(PySession_saveLayerAs), METH_VARARGS,
      "Save one local layer to a new file and retarget the live stage" },
    { "copyLayerToFile", reinterpret_cast<PyCFunction>(PySession_copyLayerToFile), METH_VARARGS,
      "Export one local layer to a new file without changing the stage" },
    { "copy", reinterpret_cast<PyCFunction>(PySession_copy), METH_VARARGS, "Copy the current stage to file" },
    { "copyToFile", reinterpret_cast<PyCFunction>(PySession_copy), METH_VARARGS, "Copy the current stage to file" },
    { "snapshot", reinterpret_cast<PyCFunction>(PySession_snapshot), METH_NOARGS,
      "Snapshot the composed stage in memory" },
    { "snapshotPaths", reinterpret_cast<PyCFunction>(PySession_snapshotPaths), METH_VARARGS,
      "Snapshot selected hierarchies in memory" },
    { "flatten", reinterpret_cast<PyCFunction>(PySession_flatten), METH_VARARGS, "Flatten the stage to file" },
    { "flattenToFile", reinterpret_cast<PyCFunction>(PySession_flatten), METH_VARARGS, "Flatten the stage to file" },
    { "flattenPaths", reinterpret_cast<PyCFunction>(PySession_flattenPaths), METH_VARARGS,
      "Flatten specific paths to file" },
    { "flattenPathsToFile", reinterpret_cast<PyCFunction>(PySession_flattenPaths), METH_VARARGS,
      "Flatten specific paths to file" },
    { "loadState", reinterpret_cast<PyCFunction>(PySession_loadState), METH_VARARGS, "Load session state from file" },
    { "saveState", reinterpret_cast<PyCFunction>(PySession_saveState), METH_VARARGS, "Save session state to file" },
    { "isStateDirty", reinterpret_cast<PyCFunction>(PySession_isStateDirty), METH_NOARGS,
      "Check whether preserved session state has unsaved changes" },
    { "setPreserveState", reinterpret_cast<PyCFunction>(PySession_setPreserveState), METH_VARARGS,
      "Enable or disable state preservation" },
    { "reload", reinterpret_cast<PyCFunction>(PySession_reload), METH_NOARGS, "Reload the current stage" },
    { "close", reinterpret_cast<PyCFunction>(PySession_close), METH_NOARGS, "Close the current stage" },
    { "isLoaded", reinterpret_cast<PyCFunction>(PySession_isLoaded), METH_NOARGS, "Check if a stage is loaded" },

    { "mask", reinterpret_cast<PyCFunction>(PySession_mask), METH_NOARGS, "Get the current mask" },
    { "setMask", reinterpret_cast<PyCFunction>(PySession_setMask), METH_VARARGS, "Set the current mask" },
    { "stageUp", reinterpret_cast<PyCFunction>(PySession_stageUp), METH_NOARGS, "Get the stage up axis" },
    { "setStageUp", reinterpret_cast<PyCFunction>(PySession_setStageUp), METH_VARARGS, "Set the stage up axis" },
    { "loadPolicy", reinterpret_cast<PyCFunction>(PySession_loadPolicy), METH_NOARGS, "Get the current load policy" },
    { "boundingBox", reinterpret_cast<PyCFunction>(PySession_boundingBox), METH_VARARGS | METH_KEYWORDS,
      "Get the current bounding box, optionally for a sequence of prim paths" },
    { "httpCacheSettings", reinterpret_cast<PyCFunction>(PySession_httpCacheSettings), METH_NOARGS,
      "Return HTTP cache location, limits, and usage" },
    { "setHttpCacheSettings", reinterpret_cast<PyCFunction>(PySession_setHttpCacheSettings),
      METH_VARARGS | METH_KEYWORDS, "Configure HTTP cache directory, byte budget, and freshness" },
    { "clearHttpCache", reinterpret_cast<PyCFunction>(PySession_clearHttpCache), METH_NOARGS,
      "Remove unused HTTP cache files" },
    { "filename", reinterpret_cast<PyCFunction>(PySession_filename), METH_NOARGS, "Get the current filename" },
    { "editLayer", reinterpret_cast<PyCFunction>(PySession_editLayer), METH_NOARGS,
      "Get the active edit layer identifier" },
    { "editLayers", reinterpret_cast<PyCFunction>(PySession_editLayers), METH_NOARGS,
      "Get identifiers for layers in the local layer stack" },
    { "setEditLayer", reinterpret_cast<PyCFunction>(PySession_setEditLayer), METH_VARARGS,
      "Set the active edit layer through the undoable command stack" },

    { "auxiliary", reinterpret_cast<PyCFunction>(PySession_auxiliary), METH_NOARGS,
      "Get the Stageviz-owned auxiliary USD stage" },
    { "auxiliaryUnsafe", reinterpret_cast<PyCFunction>(PySession_auxiliaryUnsafe), METH_NOARGS,
      "Get the auxiliary USD stage without locking" },
    { "auxiliaryLock", reinterpret_cast<PyCFunction>(PySession_auxiliaryLock), METH_NOARGS,
      "Get the native auxiliary stage lock address" },

    { "stage", reinterpret_cast<PyCFunction>(PySession_stage), METH_NOARGS, "Get the native USD stage" },
    { "stageUnsafe", reinterpret_cast<PyCFunction>(PySession_stageUnsafe), METH_NOARGS,
      "Get the native USD stage without locking" },
    { "stageLock", reinterpret_cast<PyCFunction>(PySession_stageLock), METH_NOARGS,
      "Get the native stage lock address" },

    { "primsUpdate", reinterpret_cast<PyCFunction>(PySession_primsUpdate), METH_NOARGS, "Get the prim update policy" },
    { "setPrimsUpdate", reinterpret_cast<PyCFunction>(PySession_setPrimsUpdate), METH_VARARGS,
      "Set the prim update policy; switching to Immediate flushes buffered prim updates" },

    { "commandStack", reinterpret_cast<PyCFunction>(PySession_commandStack), METH_NOARGS,
      "Get the native command stack address" },

    { "selectionList", reinterpret_cast<PyCFunction>(PySession_selectionList), METH_NOARGS,
      "Get the selection list wrapper" },
    { "selection", reinterpret_cast<PyCFunction>(PySession_selection), METH_NOARGS, "Get the selection list wrapper" },
    { "paths", reinterpret_cast<PyCFunction>(PySession_paths), METH_NOARGS, "Get selected paths" },

    { "viewState", reinterpret_cast<PyCFunction>(PySession_viewState), METH_NOARGS, "Get the view state wrapper" },

    { "notifyRedraw", reinterpret_cast<PyCFunction>(PySession_notifyRedraw), METH_NOARGS,
      "Request a redraw of views connected to the session" },
    { "notifyStatus", reinterpret_cast<PyCFunction>(PySession_notifyStatus), METH_VARARGS,
      "Set the session status with severity" },
    { "setStatus", reinterpret_cast<PyCFunction>(PySession_setStatus), METH_VARARGS,
      "Set the session status string as success" },

    { nullptr }
};

PyTypeObject PySessionType = { PyVarObject_HEAD_INIT(nullptr, 0) };

bool
initPySessionType()
{
    PySessionType.tp_name = "stageviz.Session";
    PySessionType.tp_basicsize = sizeof(PySessionObject);
    PySessionType.tp_itemsize = 0;
    PySessionType.tp_flags = Py_TPFLAGS_DEFAULT;
    PySessionType.tp_new = PySession_new;
    PySessionType.tp_dealloc = reinterpret_cast<destructor>(PySession_dealloc);
    PySessionType.tp_methods = PySession_methods;
    return PyType_Ready(&PySessionType) >= 0;
}

int
addPySessionType(PyObject* module)
{
    Py_INCREF(&PySessionType);
    if (PyModule_AddObject(module, "Session", reinterpret_cast<PyObject*>(&PySessionType)) < 0) {
        Py_DECREF(&PySessionType);
        return -1;
    }
    return 0;
}

PyObject*
createPySession(Session* session)
{
    if (!session)
        Py_RETURN_NONE;

    PyObject* args = PyTuple_New(0);
    if (!args)
        return nullptr;

    PyObject* object = PyObject_CallObject(reinterpret_cast<PyObject*>(&PySessionType), args);
    Py_DECREF(args);

    if (!object)
        return nullptr;

    reinterpret_cast<PySessionObject*>(object)->session = session;
    return object;
}

}  // namespace stageviz::python
