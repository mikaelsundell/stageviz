// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell
// https://github.com/mikaelsundell/stageviz

#include "pycommand.h"
#include "application.h"
#include "colormanagement.h"
#include "commandcomposition.h"
#include "commandlayer.h"
#include "commandlight.h"
#include "commandmaterial.h"
#include "commandmesh.h"
#include "commandpayload.h"
#include "commandpivot.h"
#include "commandprim.h"
#include "commandproperty.h"
#include "commandselection.h"
#include "commandstack.h"
#include "commandstage.h"
#include "commandtransform.h"
#include "commandvisibility.h"
#include "materialpurpose.h"
#include "pyutils.h"
#include "qtutils.h"
#include "session.h"
#include "tracelocks.h"
#include <cmath>
#include <cstdint>
#include <pxr/base/gf/vec2d.h>
#include <pxr/base/gf/vec3d.h>
#include <pxr/base/gf/vec4d.h>
#include <pxr/base/tf/token.h>
#include <pxr/pxr.h>
#include <pxr/usd/sdf/path.h>
#include <pxr/usd/sdf/schema.h>

PXR_NAMESPACE_USING_DIRECTIVE

namespace stageviz::python {

namespace {
    static bool checkApplication(Application* application)
    {
        if (application)
            return true;

        PyErr_SetString(PyExc_RuntimeError, "Invalid stageviz.Application");
        return false;
    }

    static bool checkPath(const SdfPath& path, const char* argumentName)
    {
        if (!path.IsEmpty())
            return true;

        PyErr_Format(PyExc_ValueError, "%s must be a valid non-empty SdfPath", argumentName);
        return false;
    }

    static bool parsePathArg(PyObject* object, const char* argumentName, SdfPath* out)
    {
        if (!out) {
            PyErr_SetString(PyExc_RuntimeError, "Invalid output path pointer");
            return false;
        }

        if (!PyUnicode_Check(object)) {
            PyErr_Format(PyExc_TypeError, "%s must be a string", argumentName);
            return false;
        }
        const char* text = PyUnicode_AsUTF8(object);
        if (!text)
            return false;

        *out = SdfPath(text);
        return checkPath(*out, argumentName);
    }

    static bool parsePathListArg(PyObject* object, const char* argumentName, QList<SdfPath>* out)
    {
        if (!out) {
            PyErr_SetString(PyExc_RuntimeError, "Invalid output path list pointer");
            return false;
        }
        if (!pyToPathList(object, out))
            return false;

        for (const SdfPath& path : *out) {
            if (!checkPath(path, argumentName))
                return false;
        }
        return true;
    }

    static bool parseLayerIdentifiers(PyObject* object, QStringList* identifiers)
    {
        if (PyUnicode_Check(object)) {
            const char* value = PyUnicode_AsUTF8(object);
            if (!value)
                return false;
            identifiers->append(QString::fromUtf8(value));
            return true;
        }
        PyObject* sequence = PySequence_Fast(object, "Expected a layer identifier or a sequence of identifiers");
        if (!sequence)
            return false;
        for (Py_ssize_t i = 0; i < PySequence_Fast_GET_SIZE(sequence); ++i) {
            const char* value = PyUnicode_AsUTF8(PySequence_Fast_GET_ITEM(sequence, i));
            if (!value) {
                Py_DECREF(sequence);
                return false;
            }
            identifiers->append(QString::fromUtf8(value));
        }
        Py_DECREF(sequence);
        return true;
    }

    static PyObject* runCommand(const Command& command)
    {
        Session* s = stageviz::session();
        if (!s) {
            PyErr_SetString(PyExc_RuntimeError, "Invalid stageviz.Session");
            return nullptr;
        }
        CommandStack* stack = s->commandStack();
        if (!stack) {
            PyErr_SetString(PyExc_RuntimeError, "Invalid stageviz.CommandStack");
            return nullptr;
        }
        stack->execute(new Command(command));
        Py_RETURN_NONE;
    }

    static CommandStack* commandStack()
    {
        Session* s = stageviz::session();
        if (!s) {
            PyErr_SetString(PyExc_RuntimeError, "Invalid stageviz.Session");
            return nullptr;
        }

        CommandStack* stack = s->commandStack();
        if (!stack) {
            PyErr_SetString(PyExc_RuntimeError, "Invalid stageviz.CommandStack");
            return nullptr;
        }

        return stack;
    }

    static bool pyToVtValueSimple(PyObject* object, VtValue* out)
    {
        if (!out) {
            PyErr_SetString(PyExc_RuntimeError, "Invalid output value pointer");
            return false;
        }

        if (PyBool_Check(object)) {
            *out = VtValue(object == Py_True);
            return true;
        }

        if (PyLong_Check(object)) {
            const long long value = PyLong_AsLongLong(object);
            if (PyErr_Occurred())
                return false;

            *out = VtValue(static_cast<int64_t>(value));
            return true;
        }

        if (PyFloat_Check(object)) {
            const double value = PyFloat_AsDouble(object);
            if (PyErr_Occurred())
                return false;

            *out = VtValue(value);
            return true;
        }

        if (PyUnicode_Check(object)) {
            const char* text = PyUnicode_AsUTF8(object);
            if (!text)
                return false;

            *out = VtValue(std::string(text));
            return true;
        }

        if (PyTuple_Check(object) || PyList_Check(object)) {
            PyObject* sequence = PySequence_Fast(object, "value must be a sequence");
            if (!sequence)
                return false;

            const Py_ssize_t size = PySequence_Fast_GET_SIZE(sequence);

            if (size == 2 || size == 3 || size == 4) {
                double values[4] = { 0.0, 0.0, 0.0, 0.0 };
                bool numeric = true;

                for (Py_ssize_t i = 0; i < size; ++i) {
                    PyObject* item = PySequence_Fast_GET_ITEM(sequence, i);
                    if (!PyFloat_Check(item) && !PyLong_Check(item)) {
                        numeric = false;
                        break;
                    }

                    values[i] = PyFloat_AsDouble(item);
                    if (PyErr_Occurred()) {
                        Py_DECREF(sequence);
                        return false;
                    }
                }

                if (numeric) {
                    if (size == 2)
                        *out = VtValue(GfVec2d(values[0], values[1]));
                    else if (size == 3)
                        *out = VtValue(GfVec3d(values[0], values[1], values[2]));
                    else
                        *out = VtValue(GfVec4d(values[0], values[1], values[2], values[3]));

                    Py_DECREF(sequence);
                    return true;
                }
            }

            Py_DECREF(sequence);
        }

        PyErr_SetString(PyExc_TypeError,
                        "value must be bool, int, float, string, or a numeric sequence of length 2, 3, or 4");
        return false;
    }
}  // namespace

static PyObject*
PyCommand_undo(PyObject*, PyObject*)
{
    CommandStack* stack = commandStack();
    if (!stack)
        return nullptr;

    stack->undo();
    Py_RETURN_NONE;
}

static PyObject*
PyCommand_redo(PyObject*, PyObject*)
{
    CommandStack* stack = commandStack();
    if (!stack)
        return nullptr;

    stack->redo();
    Py_RETURN_NONE;
}

static PyObject*
PyCommand_clear(PyObject*, PyObject*)
{
    CommandStack* stack = commandStack();
    if (!stack)
        return nullptr;

    stack->clear();
    Py_RETURN_NONE;
}

static PyObject*
PyCommand_canUndo(PyObject*, PyObject*)
{
    CommandStack* stack = commandStack();
    if (!stack)
        return nullptr;

    return PyBool_FromLong(stack->canUndo() ? 1 : 0);
}

static PyObject*
PyCommand_canRedo(PyObject*, PyObject*)
{
    CommandStack* stack = commandStack();
    if (!stack)
        return nullptr;

    return PyBool_FromLong(stack->canRedo() ? 1 : 0);
}

static PyObject*
PyCommand_canClear(PyObject*, PyObject*)
{
    CommandStack* stack = commandStack();
    if (!stack)
        return nullptr;
    return PyBool_FromLong(stack->canClear());
}


static bool
parseCompositionSources(PyObject* source, QList<CompositionSource>& sources)
{
    PyObject* sequence = PySequence_Fast(source, "Expected file or stage sources");
    if (!sequence)
        return false;
    for (Py_ssize_t i = 0; i < PySequence_Fast_GET_SIZE(sequence); ++i) {
        PyObject* item = PySequence_Fast_GET_ITEM(sequence, i);
        CompositionSource input;
        if (PyUnicode_Check(item)) {
            const char* text = PyUnicode_AsUTF8(item);
            if (!text || !*text) {
                Py_DECREF(sequence);
                if (!PyErr_Occurred())
                    PyErr_SetString(PyExc_ValueError, "source filenames must not be empty");
                return false;
            }
            input.filename = QString::fromUtf8(text);
        }
        else if (!pyToUsdStage(item, &input.stage)) {
            Py_DECREF(sequence);
            return false;
        }
        sources.append(input);
    }
    Py_DECREF(sequence);
    if (sources.isEmpty()) {
        PyErr_SetString(PyExc_ValueError, "sources must not be empty");
        return false;
    }
    return true;
}

static PyObject*
PyCommand_mergeStage(PyObject*, PyObject* args, PyObject* kwargs)
{
    PyObject* source = nullptr;
    int interactive = 0;
    static const char* keywords[] = { "source", "interactive", nullptr };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "O|p", const_cast<char**>(keywords), &source, &interactive))
        return nullptr;

    if (PyUnicode_Check(source)) {
        const char* filename = PyUnicode_AsUTF8(source);
        if (!filename)
            return nullptr;
        return runCommand(mergeStage(QString::fromUtf8(filename), interactive != 0));
    }
    if (PyList_Check(source) || PyTuple_Check(source)) {
        QList<CompositionSource> sources;
        if (!parseCompositionSources(source, sources))
            return nullptr;
        try {
            return runCommand(mergeStage(sources, interactive != 0));
        } catch (const std::exception& error) {
            PyErr_SetString(PyExc_RuntimeError, error.what());
            return nullptr;
        }
    }
    UsdStageRefPtr stage;
    if (!pyToUsdStage(source, &stage))
        return nullptr;
    try {
        return runCommand(mergeStage(stage));
    } catch (const std::exception& error) {
        PyErr_SetString(PyExc_RuntimeError, error.what());
        return nullptr;
    }
}

static PyObject*
PyCommand_mergeFlattenedStage(PyObject*, PyObject* args, PyObject* kwargs)
{
    PyObject* source = nullptr;
    int interactive = 0;
    static const char* keywords[] = { "source", "interactive", nullptr };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "O|p", const_cast<char**>(keywords), &source, &interactive))
        return nullptr;

    if (PyUnicode_Check(source)) {
        const char* filename = PyUnicode_AsUTF8(source);
        if (!filename)
            return nullptr;
        return runCommand(mergeFlattenedStage(QString::fromUtf8(filename), interactive != 0));
    }
    if (PyList_Check(source) || PyTuple_Check(source)) {
        QList<CompositionSource> sources;
        if (!parseCompositionSources(source, sources))
            return nullptr;
        try {
            return runCommand(mergeFlattenedStage(sources, interactive != 0));
        } catch (const std::exception& error) {
            PyErr_SetString(PyExc_RuntimeError, error.what());
            return nullptr;
        }
    }
    UsdStageRefPtr stage;
    if (!pyToUsdStage(source, &stage))
        return nullptr;
    try {
        return runCommand(mergeFlattenedStage(stage));
    } catch (const std::exception& error) {
        PyErr_SetString(PyExc_RuntimeError, error.what());
        return nullptr;
    }
}

static PyObject*
PyCommand_addSublayer(PyObject*, PyObject* args)
{
    const char* filename = nullptr;
    if (!PyArg_ParseTuple(args, "s", &filename))
        return nullptr;

    return runCommand(addSublayer(QString::fromUtf8(filename)));
}

static PyObject*
PyCommand_reorderSublayers(PyObject*, PyObject* args)
{
    const char* parentIdentifier = nullptr;
    const char* sourceIdentifier = nullptr;
    const char* targetIdentifier = nullptr;
    int afterTarget = 0;
    if (!PyArg_ParseTuple(args, "sssp", &parentIdentifier, &sourceIdentifier, &targetIdentifier, &afterTarget))
        return nullptr;

    return runCommand(reorderSublayers(QString::fromUtf8(parentIdentifier), QString::fromUtf8(sourceIdentifier),
                                       QString::fromUtf8(targetIdentifier), afterTarget != 0));
}

static PyObject*
PyCommand_updateLayer(PyObject*, PyObject* args)
{
    PyObject* object = nullptr;
    if (!PyArg_ParseTuple(args, "O", &object))
        return nullptr;
    QStringList identifiers;
    if (!parseLayerIdentifiers(object, &identifiers))
        return nullptr;
    return runCommand(updateLayers(identifiers));
}

static PyObject*
PyCommand_removeLayer(PyObject*, PyObject* args)
{
    PyObject* object = nullptr;
    if (!PyArg_ParseTuple(args, "O", &object))
        return nullptr;
    QStringList identifiers;
    if (!parseLayerIdentifiers(object, &identifiers))
        return nullptr;
    return runCommand(removeLayers(identifiers));
}

static PyObject*
PyCommand_setLayerMuted(PyObject*, PyObject* args)
{
    PyObject* object = nullptr;
    int muted = 0;
    if (!PyArg_ParseTuple(args, "Op", &object, &muted))
        return nullptr;
    QStringList identifiers;
    if (!parseLayerIdentifiers(object, &identifiers))
        return nullptr;
    return runCommand(setLayersMuted(identifiers, muted != 0));
}

static PyObject*
PyCommand_setLayerPermissionToEdit(PyObject*, PyObject* args)
{
    PyObject* object = nullptr;
    int editable = 0;
    if (!PyArg_ParseTuple(args, "Op", &object, &editable))
        return nullptr;
    QStringList identifiers;
    if (!parseLayerIdentifiers(object, &identifiers))
        return nullptr;
    return runCommand(setLayersPermissionToEdit(identifiers, editable != 0));
}

static PyObject*
PyCommand_addReference(PyObject*, PyObject* args)
{
    PyObject* files = nullptr;
    PyObject* pyTargetPath = nullptr;
    if (!PyArg_ParseTuple(args, "O|O", &files, &pyTargetPath))
        return nullptr;

    SdfPath targetPath;
    if (pyTargetPath && pyTargetPath != Py_None) {
        if (!parsePathArg(pyTargetPath, "target_path", &targetPath))
            return nullptr;
        if (!targetPath.IsAbsolutePath() || !targetPath.IsPrimPath()) {
            PyErr_SetString(PyExc_ValueError, "target_path must be an absolute USD prim path");
            return nullptr;
        }
    }
    QStringList filenames;
    if (!parseLayerIdentifiers(files, &filenames))
        return nullptr;
    if (filenames.isEmpty() || filenames.contains(QString())) {
        PyErr_SetString(PyExc_ValueError, "filenames must not be empty");
        return nullptr;
    }
    if (PyUnicode_Check(files) && !targetPath.IsEmpty())
        return runCommand(addReference(filenames.first(), targetPath));
    return runCommand(addReference(filenames, targetPath));
}

static PyObject*
PyCommand_addPayload(PyObject*, PyObject* args)
{
    PyObject* files = nullptr;
    PyObject* pyTargetPath = nullptr;
    if (!PyArg_ParseTuple(args, "O|O", &files, &pyTargetPath))
        return nullptr;

    SdfPath targetPath;
    if (pyTargetPath && pyTargetPath != Py_None) {
        if (!parsePathArg(pyTargetPath, "target_path", &targetPath))
            return nullptr;
        if (!targetPath.IsAbsolutePath() || !targetPath.IsPrimPath()) {
            PyErr_SetString(PyExc_ValueError, "target_path must be an absolute USD prim path");
            return nullptr;
        }
    }
    QStringList filenames;
    if (!parseLayerIdentifiers(files, &filenames))
        return nullptr;
    if (filenames.isEmpty() || filenames.contains(QString())) {
        PyErr_SetString(PyExc_ValueError, "filenames must not be empty");
        return nullptr;
    }
    if (PyUnicode_Check(files) && !targetPath.IsEmpty())
        return runCommand(addPayload(filenames.first(), targetPath));
    return runCommand(addPayload(filenames, targetPath));
}

static PyObject*
PyCommand_setTransforms(PyObject*, PyObject* args)
{
    PyObject* pyPaths = nullptr;
    PyObject* pyBefore = nullptr;
    PyObject* pyAfter = nullptr;
    if (!PyArg_ParseTuple(args, "OOO", &pyPaths, &pyBefore, &pyAfter))
        return nullptr;
    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "paths", &paths))
        return nullptr;

    auto parseMatrices = [&](PyObject* object, QList<GfMatrix4d>& matrices) {
        PyObject* sequence = PySequence_Fast(object, "Expected a sequence of 4x4 matrices");
        if (!sequence)
            return false;
        if (PySequence_Fast_GET_SIZE(sequence) != paths.size()) {
            Py_DECREF(sequence);
            PyErr_SetString(PyExc_ValueError, "paths, before and after must have equal lengths");
            return false;
        }
        for (Py_ssize_t i = 0; i < PySequence_Fast_GET_SIZE(sequence); ++i) {
            PyObject* rows = PySequence_Fast(PySequence_Fast_GET_ITEM(sequence, i), "Expected a 4x4 matrix");
            if (!rows) {
                Py_DECREF(sequence);
                return false;
            }
            bool valid = PySequence_Fast_GET_SIZE(rows) == 4;
            GfMatrix4d matrix(1.0);
            for (int row = 0; valid && row < 4; ++row) {
                PyObject* columns = PySequence_Fast(PySequence_Fast_GET_ITEM(rows, row), "Expected a matrix row");
                if (!columns) {
                    valid = false;
                    break;
                }
                valid = PySequence_Fast_GET_SIZE(columns) == 4;
                for (int column = 0; valid && column < 4; ++column) {
                    matrix[row][column] = PyFloat_AsDouble(PySequence_Fast_GET_ITEM(columns, column));
                    valid = !PyErr_Occurred();
                }
                Py_DECREF(columns);
            }
            Py_DECREF(rows);
            if (!valid) {
                Py_DECREF(sequence);
                if (!PyErr_Occurred())
                    PyErr_SetString(PyExc_ValueError, "Each matrix must have four rows of four numbers");
                return false;
            }
            matrices.append(matrix);
        }
        Py_DECREF(sequence);
        return true;
    };
    QList<GfMatrix4d> before, after;
    if (!parseMatrices(pyBefore, before) || !parseMatrices(pyAfter, after))
        return nullptr;

    XformEdit edit;
    edit.before = before;
    edit.after = after;
    return runCommand(setTransforms(paths, edit));
}

static PyObject*
PyCommand_transformPivots(PyObject*, PyObject* args)
{
    PyObject* pyPaths = nullptr;
    PyObject* pyMatrix = nullptr;
    if (!PyArg_ParseTuple(args, "OO", &pyPaths, &pyMatrix))
        return nullptr;
    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "paths", &paths))
        return nullptr;
    PyObject* rows = PySequence_Fast(pyMatrix, "Expected a 4x4 world-delta matrix");
    if (!rows)
        return nullptr;
    bool valid = PySequence_Fast_GET_SIZE(rows) == 4;
    GfMatrix4d matrix(1.0);
    for (int row = 0; valid && row < 4; ++row) {
        PyObject* columns = PySequence_Fast(PySequence_Fast_GET_ITEM(rows, row), "Expected a matrix row");
        if (!columns) {
            valid = false;
            break;
        }
        valid = PySequence_Fast_GET_SIZE(columns) == 4;
        for (int col = 0; valid && col < 4; ++col) {
            matrix[row][col] = PyFloat_AsDouble(PySequence_Fast_GET_ITEM(columns, col));
            valid = !PyErr_Occurred();
        }
        Py_DECREF(columns);
    }
    Py_DECREF(rows);
    if (!valid) {
        if (!PyErr_Occurred())
            PyErr_SetString(PyExc_ValueError, "Expected four rows of four numbers");
        return nullptr;
    }
    return runCommand(transformPivots(paths, matrix));
}

static PyObject*
PyCommand_copyTransforms(PyObject*, PyObject* args)
{
    PyObject* pyPaths = nullptr;
    PyObject* pyMatrix = nullptr;
    if (!PyArg_ParseTuple(args, "OO", &pyPaths, &pyMatrix))
        return nullptr;
    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "paths", &paths))
        return nullptr;
    PyObject* rows = PySequence_Fast(pyMatrix, "Expected a 4x4 world-delta matrix");
    if (!rows)
        return nullptr;
    bool valid = PySequence_Fast_GET_SIZE(rows) == 4;
    GfMatrix4d matrix(1.0);
    for (int row = 0; valid && row < 4; ++row) {
        PyObject* columns = PySequence_Fast(PySequence_Fast_GET_ITEM(rows, row), "Expected a matrix row");
        if (!columns) {
            valid = false;
            break;
        }
        valid = PySequence_Fast_GET_SIZE(columns) == 4;
        for (int col = 0; valid && col < 4; ++col) {
            matrix[row][col] = PyFloat_AsDouble(PySequence_Fast_GET_ITEM(columns, col));
            valid = !PyErr_Occurred();
        }
        Py_DECREF(columns);
    }
    Py_DECREF(rows);
    if (!valid) {
        if (!PyErr_Occurred())
            PyErr_SetString(PyExc_ValueError, "Expected four rows of four numbers");
        return nullptr;
    }
    return runCommand(copyTransforms(paths, matrix));
}


static PyObject*
PyCommand_clearOpinions(PyObject*, PyObject* args)
{
    PyObject* pyPaths = nullptr;
    const char* groupName = "all";
    if (!PyArg_ParseTuple(args, "O|s", &pyPaths, &groupName))
        return nullptr;

    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "paths", &paths))
        return nullptr;

    const QStringList names = { "all",      "transforms", "visibility", "materials", "geometry",
                                "primvars", "lights",     "cameras",    "other" };
    const qsizetype index = names.indexOf(QString::fromUtf8(groupName));
    if (index < 0) {
        PyErr_SetString(PyExc_ValueError, "unknown clear opinion group");
        return nullptr;
    }
    return runCommand(clearOpinions(paths, static_cast<OpinionGroup>(index)));
}

static PyObject*
PyCommand_selectPaths(PyObject*, PyObject* args)
{
    PyObject* pyPaths = nullptr;
    if (!PyArg_ParseTuple(args, "O", &pyPaths))
        return nullptr;

    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "paths", &paths))
        return nullptr;

    return runCommand(selectPaths(paths));
}

static PyObject*
PyCommand_selectAll(PyObject*, PyObject* args, PyObject* kwargs)
{
    int recursive = 0;
    static const char* keywords[] = { "recursive", nullptr };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|p", const_cast<char**>(keywords), &recursive))
        return nullptr;

    return runCommand(selectAll(recursive != 0));
}

static PyObject*
PyCommand_selectInvert(PyObject*, PyObject*)
{
    return runCommand(selectInvert());
}

static PyObject*
PyCommand_selectPayload(PyObject*, PyObject*)
{
    return runCommand(selectPayload());
}

static PyObject*
PyCommand_selectLayer(PyObject*, PyObject*)
{
    return runCommand(selectLayer());
}

static PyObject*
PyCommand_selectInvertInPayload(PyObject*, PyObject*)
{
    return runCommand(selectInvertInPayload());
}

static PyObject*
PyCommand_selectInvertInLayer(PyObject*, PyObject*)
{
    return runCommand(selectInvertInLayer());
}

static PyObject*
PyCommand_isolatePaths(PyObject*, PyObject* args)
{
    PyObject* pyPaths = nullptr;
    if (!PyArg_ParseTuple(args, "O", &pyPaths))
        return nullptr;

    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "paths", &paths))
        return nullptr;

    return runCommand(isolatePaths(paths));
}

static PyObject*
PyCommand_showPaths(PyObject*, PyObject* args, PyObject* kwargs)
{
    PyObject* pyPaths = nullptr;
    int recursive = 0;
    static const char* keywords[] = { "paths", "recursive", nullptr };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "O|p", const_cast<char**>(keywords), &pyPaths, &recursive))
        return nullptr;

    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "paths", &paths))
        return nullptr;

    return runCommand(showPaths(paths, recursive != 0));
}

static PyObject*
PyCommand_hidePaths(PyObject*, PyObject* args, PyObject* kwargs)
{
    PyObject* pyPaths = nullptr;
    int recursive = 0;
    static const char* keywords[] = { "paths", "recursive", nullptr };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "O|p", const_cast<char**>(keywords), &pyPaths, &recursive))
        return nullptr;

    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "paths", &paths))
        return nullptr;

    return runCommand(hidePaths(paths, recursive != 0));
}


static PyObject*
PyCommand_setVariantSelection(PyObject*, PyObject* args)
{
    PyObject* pyPaths = nullptr;
    const char* setName = nullptr;
    const char* value = nullptr;
    if (!PyArg_ParseTuple(args, "Oss", &pyPaths, &setName, &value))
        return nullptr;

    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "paths", &paths))
        return nullptr;

    return runCommand(setVariantSelection(paths, QString::fromUtf8(setName), QString::fromUtf8(value)));
}

static PyObject*
PyCommand_loadPayloads(PyObject*, PyObject* args, PyObject* kwargs)
{
    PyObject* pyPaths = nullptr;
    const char* variantSet = "";
    const char* variantValue = "";
    static const char* keywords[] = { "paths", "variant_set", "variant_value", nullptr };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "O|ss", const_cast<char**>(keywords), &pyPaths, &variantSet,
                                     &variantValue)) {
        return nullptr;
    }

    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "paths", &paths))
        return nullptr;

    return runCommand(loadPayloads(paths, QString::fromUtf8(variantSet), QString::fromUtf8(variantValue)));
}

static PyObject*
PyCommand_loadNeighborPayloads(PyObject*, PyObject* args)
{
    PyObject* pyPaths = nullptr;
    if (!PyArg_ParseTuple(args, "O", &pyPaths))
        return nullptr;

    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "paths", &paths))
        return nullptr;

    return runCommand(loadNeighborPayloads(paths));
}

static PyObject*
PyCommand_unloadPayloads(PyObject*, PyObject* args)
{
    PyObject* pyPaths = nullptr;
    if (!PyArg_ParseTuple(args, "O", &pyPaths))
        return nullptr;

    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "paths", &paths))
        return nullptr;

    return runCommand(unloadPayloads(paths));
}

static PyObject*
PyCommand_setEditLayer(PyObject*, PyObject* args)
{
    const char* layerIdentifier = nullptr;
    if (!PyArg_ParseTuple(args, "s", &layerIdentifier))
        return nullptr;

    return runCommand(setEditLayer(QString::fromUtf8(layerIdentifier)));
}

static PyObject*
PyCommand_setStageUp(PyObject*, PyObject* args)
{
    long value = 0;
    if (!PyArg_ParseTuple(args, "l", &value))
        return nullptr;

    return runCommand(stageUp(toStageUp(value)));
}

static PyObject*
PyCommand_setStageMetersPerUnit(PyObject*, PyObject* args)
{
    double value = 0.0;
    if (!PyArg_ParseTuple(args, "d:set_stage_meters_per_unit", &value))
        return nullptr;
    if (!std::isfinite(value) || value <= 0.0) {
        PyErr_SetString(PyExc_ValueError, "Meters per unit must be positive and finite");
        return nullptr;
    }
    return runCommand(setStageMetersPerUnit(value));
}

static PyObject*
PyCommand_setStageTimeCodesPerSecond(PyObject*, PyObject* args)
{
    double value = 0.0;
    if (!PyArg_ParseTuple(args, "d:set_stage_time_codes_per_second", &value))
        return nullptr;
    if (!std::isfinite(value) || value <= 0.0) {
        PyErr_SetString(PyExc_ValueError, "Time codes per second must be positive and finite");
        return nullptr;
    }
    return runCommand(setStageTimeCodesPerSecond(value));
}

static PyObject*
PyCommand_setStageTimeCodeRange(PyObject*, PyObject* args)
{
    double start = 0.0, end = 0.0;
    if (!PyArg_ParseTuple(args, "dd:set_stage_time_code_range", &start, &end))
        return nullptr;
    if (!std::isfinite(start) || !std::isfinite(end)) {
        PyErr_SetString(PyExc_ValueError, "Start and end time codes must be finite");
        return nullptr;
    }
    return runCommand(setStageTimeCodeRange(start, end));
}

static PyObject*
PyCommand_setRenderingColorSpace(PyObject*, PyObject* args)
{
    const char* value = nullptr;
    if (!PyArg_ParseTuple(args, "s:set_rendering_color_space", &value))
        return nullptr;

    const TfToken space(value);
    if (space != renderingSpaceToken(RenderingSpace::LinearRec709)
        && space != renderingSpaceToken(RenderingSpace::ACEScg)) {
        PyErr_SetString(PyExc_ValueError, "Expected lin_rec709_scene or lin_ap1_scene");
        return nullptr;
    }

    return runCommand(setStageRenderingColorSpace(space));
}

static PyObject*
PyCommand_setDefaultPrim(PyObject*, PyObject* args)
{
    PyObject* pyPath = nullptr;
    if (!PyArg_ParseTuple(args, "O", &pyPath))
        return nullptr;

    SdfPath path;
    if (!parsePathArg(pyPath, "path", &path))
        return nullptr;

    return runCommand(defaultPrimPath(path));
}

static PyObject*
PyCommand_clearDefaultPrim(PyObject*, PyObject*)
{
    return runCommand(clearDefaultPrim());
}

static PyObject*
PyCommand_deletePaths(PyObject*, PyObject* args)
{
    PyObject* pyPaths = nullptr;
    if (!PyArg_ParseTuple(args, "O", &pyPaths))
        return nullptr;

    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "paths", &paths))
        return nullptr;

    return runCommand(deletePaths(paths));
}

static PyObject*
PyCommand_copyPaths(PyObject*, PyObject* args)
{
    PyObject* pyPaths = nullptr;
    if (!PyArg_ParseTuple(args, "O", &pyPaths))
        return nullptr;

    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "paths", &paths))
        return nullptr;

    return runCommand(copyPaths(paths));
}

static PyObject*
PyCommand_instancePaths(PyObject*, PyObject* args)
{
    PyObject* pyPaths = nullptr;
    if (!PyArg_ParseTuple(args, "O", &pyPaths))
        return nullptr;

    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "paths", &paths))
        return nullptr;

    return runCommand(instancePaths(paths));
}

static PyObject*
PyCommand_makeEditablePaths(PyObject*, PyObject* args)
{
    PyObject* pyPaths = nullptr;
    if (!PyArg_ParseTuple(args, "O", &pyPaths))
        return nullptr;
    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "paths", &paths))
        return nullptr;
    return runCommand(makeEditablePaths(paths));
}

static PyObject*
PyCommand_convertToMesh(PyObject*, PyObject* args, PyObject* kwargs)
{
    PyObject* pyPaths = nullptr;
    int segments = 0;
    static const char* keys[] = { "paths", "segments", nullptr };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "O|i:convert_to_mesh", const_cast<char**>(keys), &pyPaths, &segments))
        return nullptr;
    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "paths", &paths))
        return nullptr;
    if (segments != 0 && (segments < 4 || segments > 256)) {
        PyErr_SetString(PyExc_ValueError, "segments must be 0 (viewport complexity) or between 4 and 256");
        return nullptr;
    }
    return runCommand(convertToMesh(paths, segments));
}

static PyObject*
PyCommand_newLight(PyObject*, PyObject* args, PyObject* kwargs)
{
    PyObject* parentObject = nullptr;
    const char* name = nullptr;
    const char* kind = "point";
    static const char* keys[] = { "parent_path", "name", "type", nullptr };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "Os|s:new_light", const_cast<char**>(keys), &parentObject, &name,
                                     &kind))
        return nullptr;
    SdfPath parent;
    if (!parsePathArg(parentObject, "parent_path", &parent))
        return nullptr;
    const QString type = QString::fromUtf8(kind).toLower();
    const QMap<QString, LightType> types { { "point", LightType::Point },     { "spot", LightType::Spot },
                                           { "distant", LightType::Distant }, { "rect", LightType::Rect },
                                           { "disk", LightType::Disk },       { "cylinder", LightType::Cylinder },
                                           { "dome", LightType::Dome } };
    if (!types.contains(type)) {
        PyErr_SetString(PyExc_ValueError, "Light type must be point, spot, distant, rect, disk, cylinder or dome");
        return nullptr;
    }
    return runCommand(newLightPath(parent, QString::fromUtf8(name), types.value(type)));
}

static PyObject*
PyCommand_newPrim(PyObject*, PyObject* args, PyObject* kwargs)
{
    PyObject* pyParentPath = nullptr;
    const char* name = nullptr;
    const char* typeName = "";

    static const char* keywords[] = { "parent_path", "name", "type_name", nullptr };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "Os|s", const_cast<char**>(keywords), &pyParentPath, &name,
                                     &typeName)) {
        return nullptr;
    }

    SdfPath parentPath;
    if (!parsePathArg(pyParentPath, "parent_path", &parentPath))
        return nullptr;

    return runCommand(newPrimPath(parentPath, QString::fromUtf8(name), TfToken(typeName)));
}

static PyObject*
PyCommand_newScope(PyObject*, PyObject* args)
{
    PyObject* pyParentPath = nullptr;
    const char* name = nullptr;
    if (!PyArg_ParseTuple(args, "Os", &pyParentPath, &name))
        return nullptr;

    SdfPath parentPath;
    if (!parsePathArg(pyParentPath, "parent_path", &parentPath))
        return nullptr;

    return runCommand(newScopePath(parentPath, QString::fromUtf8(name)));
}

static PyObject*
PyCommand_newMesh(PyObject*, PyObject* args)
{
    PyObject* pyParentPath = nullptr;
    const char* name = nullptr;
    if (!PyArg_ParseTuple(args, "Os", &pyParentPath, &name))
        return nullptr;
    SdfPath parentPath;
    if (!parsePathArg(pyParentPath, "parent_path", &parentPath))
        return nullptr;
    return runCommand(newMeshPath(parentPath, QString::fromUtf8(name)));
}

static PyObject*
PyCommand_newPoints(PyObject*, PyObject* args)
{
    PyObject* pyParentPath = nullptr;
    const char* name = nullptr;
    if (!PyArg_ParseTuple(args, "Os", &pyParentPath, &name))
        return nullptr;
    SdfPath parentPath;
    if (!parsePathArg(pyParentPath, "parent_path", &parentPath))
        return nullptr;
    return runCommand(newPointsPath(parentPath, QString::fromUtf8(name)));
}

static PyObject*
PyCommand_newBasisCurves(PyObject*, PyObject* args)
{
    PyObject* pyParentPath = nullptr;
    const char* name = nullptr;
    if (!PyArg_ParseTuple(args, "Os", &pyParentPath, &name))
        return nullptr;
    SdfPath parentPath;
    if (!parsePathArg(pyParentPath, "parent_path", &parentPath))
        return nullptr;
    return runCommand(newBasisCurvesPath(parentPath, QString::fromUtf8(name)));
}

static PyObject*
PyCommand_newNurbsCurves(PyObject*, PyObject* args)
{
    PyObject* pyParentPath = nullptr;
    const char* name = nullptr;
    if (!PyArg_ParseTuple(args, "Os", &pyParentPath, &name))
        return nullptr;
    SdfPath parentPath;
    if (!parsePathArg(pyParentPath, "parent_path", &parentPath))
        return nullptr;
    return runCommand(newNurbsCurvesPath(parentPath, QString::fromUtf8(name)));
}

static PyObject*
PyCommand_newNurbsPatch(PyObject*, PyObject* args)
{
    PyObject* pyParentPath = nullptr;
    const char* name = nullptr;
    if (!PyArg_ParseTuple(args, "Os", &pyParentPath, &name))
        return nullptr;
    SdfPath parentPath;
    if (!parsePathArg(pyParentPath, "parent_path", &parentPath))
        return nullptr;
    return runCommand(newNurbsPatchPath(parentPath, QString::fromUtf8(name)));
}

static PyObject*
PyCommand_newPointInstancer(PyObject*, PyObject* args)
{
    PyObject* pyParentPath = nullptr;
    const char* name = nullptr;
    if (!PyArg_ParseTuple(args, "Os", &pyParentPath, &name))
        return nullptr;
    SdfPath parentPath;
    if (!parsePathArg(pyParentPath, "parent_path", &parentPath))
        return nullptr;
    return runCommand(newPointInstancerPath(parentPath, QString::fromUtf8(name)));
}

static PyObject*
PyCommand_overridePaths(PyObject*, PyObject* args)
{
    PyObject* pyPaths = nullptr;
    if (!PyArg_ParseTuple(args, "O", &pyPaths))
        return nullptr;
    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "paths", &paths))
        return nullptr;
    return runCommand(overridePaths(paths));
}

static PyObject*
PyCommand_replaceMaterialNetwork(PyObject*, PyObject* args)
{
    PyObject* pyPaths = nullptr;
    const char* type = "preview_surface";
    if (!PyArg_ParseTuple(args, "O|s", &pyPaths, &type))
        return nullptr;
    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "paths", &paths))
        return nullptr;
    const QString name = QString::fromUtf8(type);
    MaterialType materialType;
    if (name == "preview_surface")
        materialType = MaterialType::PreviewSurface;
    else if (name == "standard_surface")
        materialType = MaterialType::StandardSurface;
    else if (name == "open_pbr_surface")
        materialType = MaterialType::OpenPBRSurface;
    else {
        PyErr_SetString(PyExc_ValueError, "type must be preview_surface, standard_surface or open_pbr_surface");
        return nullptr;
    }
    return runCommand(replaceMaterialNetwork(paths, materialType));
}

static PyObject*
PyCommand_newMaterial(PyObject*, PyObject* args)
{
    PyObject* pyParentPath = nullptr;
    const char* name = nullptr;
    if (!PyArg_ParseTuple(args, "Os", &pyParentPath, &name))
        return nullptr;

    SdfPath parentPath;
    if (!parsePathArg(pyParentPath, "parent_path", &parentPath))
        return nullptr;

    return runCommand(newMaterialPath(parentPath, QString::fromUtf8(name)));
}

static PyObject*
PyCommand_newReference(PyObject*, PyObject* args, PyObject* kwargs)
{
    PyObject* pyParentPath = nullptr;
    const char* name = nullptr;
    const char* assetPath = nullptr;
    const char* primPath = "";

    static const char* keywords[] = { "parent_path", "name", "asset_path", "prim_path", nullptr };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "Oss|s", const_cast<char**>(keywords), &pyParentPath, &name,
                                     &assetPath, &primPath)) {
        return nullptr;
    }

    SdfPath parentPath;
    if (!parsePathArg(pyParentPath, "parent_path", &parentPath))
        return nullptr;

    SdfPath targetPrimPath;
    if (primPath && primPath[0] != '\0') {
        targetPrimPath = SdfPath(primPath);
        if (!checkPath(targetPrimPath, "prim_path"))
            return nullptr;
    }

    return runCommand(
        newReferencePath(parentPath, QString::fromUtf8(name), QString::fromUtf8(assetPath), targetPrimPath));
}

static PyObject*
PyCommand_newPayload(PyObject*, PyObject* args, PyObject* kwargs)
{
    PyObject* pyParentPath = nullptr;
    const char* name = nullptr;
    const char* assetPath = nullptr;
    const char* primPath = "";

    static const char* keywords[] = { "parent_path", "name", "asset_path", "prim_path", nullptr };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "Oss|s", const_cast<char**>(keywords), &pyParentPath, &name,
                                     &assetPath, &primPath)) {
        return nullptr;
    }

    SdfPath parentPath;
    if (!parsePathArg(pyParentPath, "parent_path", &parentPath))
        return nullptr;

    SdfPath targetPrimPath;
    if (primPath && primPath[0] != '\0') {
        targetPrimPath = SdfPath(primPath);
        if (!checkPath(targetPrimPath, "prim_path"))
            return nullptr;
    }

    return runCommand(
        newPayloadPath(parentPath, QString::fromUtf8(name), QString::fromUtf8(assetPath), targetPrimPath));
}

static PyObject*
PyCommand_renamePath(PyObject*, PyObject* args)
{
    PyObject* pyPath = nullptr;
    const char* name = nullptr;
    if (!PyArg_ParseTuple(args, "Os", &pyPath, &name))
        return nullptr;

    SdfPath path;
    if (!parsePathArg(pyPath, "path", &path))
        return nullptr;

    return runCommand(renamePath(path, QString::fromUtf8(name)));
}

static PyObject*
PyCommand_newXform(PyObject*, PyObject* args)
{
    PyObject* pyParentPath = nullptr;
    const char* name = nullptr;
    if (!PyArg_ParseTuple(args, "Os", &pyParentPath, &name))
        return nullptr;

    SdfPath parentPath;
    if (!parsePathArg(pyParentPath, "parent_path", &parentPath))
        return nullptr;

    return runCommand(newXformPath(parentPath, QString::fromUtf8(name)));
}

static PyObject*
PyCommand_movePath(PyObject*, PyObject* args, PyObject* kwargs)
{
    PyObject* pyPaths = nullptr;
    PyObject* pyParentPath = nullptr;
    int insertIndex = -1;
    int preserveWorldTransform = 1;
    static const char* keywords[] = { "paths", "parent_path", "insert_index", "preserve_world_transform", nullptr };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "OO|ip", const_cast<char**>(keywords), &pyPaths, &pyParentPath,
                                     &insertIndex, &preserveWorldTransform)) {
        return nullptr;
    }

    QList<SdfPath> paths;
    SdfPath parentPath;
    if (!parsePathListArg(pyPaths, "paths", &paths))
        return nullptr;

    if (!parsePathArg(pyParentPath, "parent_path", &parentPath))
        return nullptr;

    return runCommand(movePath(paths, parentPath, insertIndex, preserveWorldTransform != 0));
}

static PyObject*
PyCommand_addAttributes(PyObject*, PyObject* args, PyObject* kwargs)
{
    PyObject* pyPaths = nullptr;
    const char* name = nullptr;
    const char* typeName = nullptr;
    int custom = 0;
    static const char* keywords[] = { "prim_paths", "name", "type_name", "custom", nullptr };
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "Oss|p", const_cast<char**>(keywords), &pyPaths, &name, &typeName,
                                     &custom))
        return nullptr;

    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "prim_paths", &paths))
        return nullptr;
    for (const SdfPath& path : paths) {
        if (!path.IsPrimPath() || path == SdfPath::AbsoluteRootPath()) {
            PyErr_SetString(PyExc_ValueError, "prim_paths must contain USD prim paths");
            return nullptr;
        }
    }
    if (!name[0] || !SdfPath::IsValidNamespacedIdentifier(name)) {
        PyErr_SetString(PyExc_ValueError, "name must be a valid USD property identifier");
        return nullptr;
    }
    const SdfValueTypeName type = SdfSchema::GetInstance().FindType(TfToken(typeName));
    if (!type) {
        PyErr_Format(PyExc_ValueError, "Unknown USD value type: %s", typeName);
        return nullptr;
    }
    return runCommand(addAttributes(paths, TfToken(name), type, custom != 0));
}

static PyObject*
PyCommand_applyApiSchema(PyObject*, PyObject* args)
{
    const char* path = nullptr;
    const char* schema = nullptr;
    if (!PyArg_ParseTuple(args, "ss:apply_api_schema", &path, &schema))
        return nullptr;
    const SdfPath primPath(path);
    if (!primPath.IsAbsolutePath() || !primPath.IsPrimPath() || !schema[0]) {
        PyErr_SetString(PyExc_ValueError, "Expected an absolute prim path and schema identifier");
        return nullptr;
    }
    return runCommand(applyApiSchema(primPath, TfToken(schema)));
}

static PyObject*
PyCommand_removeAttributes(PyObject*, PyObject* args)
{
    PyObject* pyPaths = nullptr;
    if (!PyArg_ParseTuple(args, "O", &pyPaths))
        return nullptr;
    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "attribute_paths", &paths))
        return nullptr;
    for (const SdfPath& path : paths) {
        if (!path.IsPropertyPath()) {
            PyErr_SetString(PyExc_ValueError, "attribute_paths must contain USD property paths");
            return nullptr;
        }
    }
    return runCommand(removeAttributes(paths));
}

static PyObject*
PyCommand_renameAttributes(PyObject*, PyObject* args)
{
    PyObject* pyPaths = nullptr;
    const char* name = nullptr;
    if (!PyArg_ParseTuple(args, "Os", &pyPaths, &name))
        return nullptr;
    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "attribute_paths", &paths))
        return nullptr;
    for (const SdfPath& path : paths) {
        if (!path.IsPropertyPath()) {
            PyErr_SetString(PyExc_ValueError, "attribute_paths must contain USD property paths");
            return nullptr;
        }
    }
    if (!name[0] || !SdfPath::IsValidNamespacedIdentifier(name)) {
        PyErr_SetString(PyExc_ValueError, "new_name must be a valid USD property identifier");
        return nullptr;
    }
    return runCommand(renameAttributes(paths, TfToken(name)));
}

static PyObject*
PyCommand_clearAttributeOpinion(PyObject*, PyObject* args)
{
    PyObject* pyAttributePath = nullptr;
    if (!PyArg_ParseTuple(args, "O", &pyAttributePath))
        return nullptr;

    SdfPath attributePath;
    if (!parsePathArg(pyAttributePath, "attribute_path", &attributePath))
        return nullptr;

    if (!attributePath.IsPropertyPath()) {
        PyErr_SetString(PyExc_ValueError, "attribute_path must be a USD property path");
        return nullptr;
    }

    return runCommand(clearAttributeOpinion(attributePath));
}

static PyObject*
PyCommand_clearAttributeOpinions(PyObject*, PyObject* args)
{
    PyObject* pyAttributePaths = nullptr;
    if (!PyArg_ParseTuple(args, "O", &pyAttributePaths))
        return nullptr;

    QList<SdfPath> attributePaths;
    if (!parsePathListArg(pyAttributePaths, "attribute_paths", &attributePaths))
        return nullptr;

    for (const SdfPath& path : attributePaths) {
        if (!path.IsPropertyPath()) {
            PyErr_SetString(PyExc_ValueError, "attribute_paths must contain USD property paths");
            return nullptr;
        }
    }

    return runCommand(clearAttributeOpinions(attributePaths));
}

static PyObject*
PyCommand_setAttributeValue(PyObject*, PyObject* args)
{
    PyObject* pyAttributePath = nullptr;
    PyObject* pyValue = nullptr;
    if (!PyArg_ParseTuple(args, "OO", &pyAttributePath, &pyValue))
        return nullptr;

    SdfPath attributePath;
    if (!parsePathArg(pyAttributePath, "attribute_path", &attributePath))
        return nullptr;

    if (!attributePath.IsPropertyPath()) {
        PyErr_SetString(PyExc_ValueError, "attribute_path must be a USD property path");
        return nullptr;
    }

    VtValue value;
    if (!pyToVtValueSimple(pyValue, &value))
        return nullptr;

    return runCommand(setAttributeValue(attributePath, value));
}

static PyObject*
PyCommand_setAttributeValues(PyObject*, PyObject* args)
{
    PyObject* pyAttributePaths = nullptr;
    PyObject* pyValue = nullptr;
    if (!PyArg_ParseTuple(args, "O|O", &pyAttributePaths, &pyValue))
        return nullptr;

    if (!pyValue) {
        if (!PyDict_Check(pyAttributePaths)) {
            PyErr_SetString(PyExc_TypeError,
                            "Expected attribute_paths and value, or a mapping of paths to full values");
            return nullptr;
        }
        auto* current = session();
        if (!current) {
            PyErr_SetString(PyExc_RuntimeError, "No active session");
            return nullptr;
        }
        std::map<SdfPath, VtValue> values;
        {
            READ_LOCKER(locker, current->stageLock(), "stageLock");
            const auto stage = current->stageUnsafe();
            Py_ssize_t position = 0;
            PyObject* key = nullptr;
            PyObject* item = nullptr;
            while (PyDict_Next(pyAttributePaths, &position, &key, &item)) {
                SdfPath path;
                if (!parsePathArg(key, "attribute_path", &path))
                    return nullptr;
                const auto attribute = stage ? stage->GetAttributeAtPath(path) : UsdAttribute();
                if (!path.IsPropertyPath() || !attribute) {
                    PyErr_SetString(PyExc_ValueError, "Mapping keys must identify existing USD attributes");
                    return nullptr;
                }
                VtValue value;
                if (!pyToVtValueSimple(item, &value))
                    return nullptr;
                value.CastToTypeOf(attribute.GetTypeName().GetDefaultValue());
                if (value.IsEmpty()) {
                    PyErr_SetString(PyExc_TypeError, "Value cannot be converted to the attribute's USD type");
                    return nullptr;
                }
                values[path] = std::move(value);
            }
        }
        return runCommand(setAttributeValues(values));
    }

    QList<SdfPath> attributePaths;
    if (!parsePathListArg(pyAttributePaths, "attribute_paths", &attributePaths))
        return nullptr;

    for (const SdfPath& path : attributePaths) {
        if (!path.IsPropertyPath()) {
            PyErr_SetString(PyExc_ValueError, "attribute_paths must contain USD property paths");
            return nullptr;
        }
    }

    VtValue value;
    if (!pyToVtValueSimple(pyValue, &value))
        return nullptr;

    return runCommand(setAttributeValues(attributePaths, value));
}

static PyObject*
PyCommand_clearAttributeValues(PyObject*, PyObject* args)
{
    PyObject* pyAttributePaths = nullptr;
    if (!PyArg_ParseTuple(args, "O", &pyAttributePaths))
        return nullptr;

    QList<SdfPath> attributePaths;
    if (!parsePathListArg(pyAttributePaths, "attribute_paths", &attributePaths))
        return nullptr;

    for (const SdfPath& path : attributePaths) {
        if (!path.IsPropertyPath()) {
            PyErr_SetString(PyExc_ValueError, "attribute_paths must contain USD property paths");
            return nullptr;
        }
    }

    return runCommand(clearAttributeValues(attributePaths));
}

static PyObject*
PyCommand_centerPivots(PyObject*, PyObject* args)
{
    PyObject* pyPaths = nullptr;
    if (!PyArg_ParseTuple(args, "O", &pyPaths))
        return nullptr;

    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "paths", &paths))
        return nullptr;

    return runCommand(centerPivots(paths));
}

static PyObject*
PyCommand_clearPivots(PyObject*, PyObject* args)
{
    PyObject* pyPaths = nullptr;
    if (!PyArg_ParseTuple(args, "O", &pyPaths))
        return nullptr;

    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "paths", &paths))
        return nullptr;

    return runCommand(clearPivots(paths));
}

static PyObject*
PyCommand_identityTransforms(PyObject*, PyObject* args)
{
    PyObject* pyPaths = nullptr;
    if (!PyArg_ParseTuple(args, "O", &pyPaths))
        return nullptr;

    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "paths", &paths))
        return nullptr;

    return runCommand(identityTransforms(paths));
}


static PyObject*
PyCommand_connectShaderInput(PyObject*, PyObject* args)
{
    PyObject* pyInputPath = nullptr;
    PyObject* pySourceOutputPath = nullptr;
    if (!PyArg_ParseTuple(args, "OO", &pyInputPath, &pySourceOutputPath))
        return nullptr;

    SdfPath inputPath;
    SdfPath sourceOutputPath;
    if (!parsePathArg(pyInputPath, "input_path", &inputPath))
        return nullptr;
    if (!parsePathArg(pySourceOutputPath, "source_output_path", &sourceOutputPath))
        return nullptr;

    if (!inputPath.IsPropertyPath() || !sourceOutputPath.IsPropertyPath()) {
        PyErr_SetString(PyExc_ValueError, "input_path and source_output_path must be USD property paths");
        return nullptr;
    }

    return runCommand(connectShaderInput(inputPath, sourceOutputPath));
}

static PyObject*
PyCommand_connectShaderNode(PyObject*, PyObject* args)
{
    PyObject* pyInputPath = nullptr;
    const char* shaderId = nullptr;
    const char* nodeName = nullptr;
    const char* outputName = nullptr;
    if (!PyArg_ParseTuple(args, "Osss", &pyInputPath, &shaderId, &nodeName, &outputName))
        return nullptr;

    SdfPath inputPath;
    if (!parsePathArg(pyInputPath, "input_path", &inputPath))
        return nullptr;
    if (!inputPath.IsPropertyPath()) {
        PyErr_SetString(PyExc_ValueError, "input_path must be a USD property path");
        return nullptr;
    }
    if (!shaderId || shaderId[0] == '\0') {
        PyErr_SetString(PyExc_ValueError, "shader_id must not be empty");
        return nullptr;
    }
    if (!outputName || outputName[0] == '\0') {
        PyErr_SetString(PyExc_ValueError, "output_name must not be empty");
        return nullptr;
    }

    return runCommand(
        connectShaderNode(inputPath, QString::fromUtf8(shaderId), QString::fromUtf8(nodeName), TfToken(outputName)));
}

static PyObject*
PyCommand_clearDependencies(PyObject*, PyObject* args)
{
    PyObject* pyPropertyPaths = nullptr;
    if (!PyArg_ParseTuple(args, "O", &pyPropertyPaths))
        return nullptr;

    QList<SdfPath> propertyPaths;
    if (!parsePathListArg(pyPropertyPaths, "property_paths", &propertyPaths))
        return nullptr;

    for (const SdfPath& path : propertyPaths) {
        if (!path.IsPropertyPath()) {
            PyErr_SetString(PyExc_ValueError, "property_paths must contain USD property paths");
            return nullptr;
        }
    }

    return runCommand(clearDependencies(propertyPaths));
}

static PyObject*
PyCommand_disconnectShaderInputs(PyObject*, PyObject* args)
{
    PyObject* pyPaths = nullptr;
    if (!PyArg_ParseTuple(args, "O", &pyPaths))
        return nullptr;

    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "input_paths", &paths))
        return nullptr;
    for (const SdfPath& path : paths) {
        if (!path.IsPropertyPath()) {
            PyErr_SetString(PyExc_ValueError, "input_paths must contain USD property paths");
            return nullptr;
        }
    }
    return runCommand(disconnectShaderInputs(paths));
}

static PyObject*
PyCommand_clearShaderInputs(PyObject*, PyObject* args)
{
    PyObject* pyPaths = nullptr;
    if (!PyArg_ParseTuple(args, "O", &pyPaths))
        return nullptr;

    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "input_paths", &paths))
        return nullptr;
    for (const SdfPath& path : paths) {
        if (!path.IsPropertyPath()) {
            PyErr_SetString(PyExc_ValueError, "input_paths must contain USD property paths");
            return nullptr;
        }
    }
    return runCommand(clearShaderInputs(paths));
}

static PyObject*
PyCommand_connectMaterialXNode(PyObject*, PyObject* args)
{
    PyObject* pyPath = nullptr;
    const char* nodeDef = nullptr;
    const char* nodeName = nullptr;
    if (!PyArg_ParseTuple(args, "Oss", &pyPath, &nodeDef, &nodeName))
        return nullptr;

    SdfPath path;
    if (!parsePathArg(pyPath, "input_path", &path))
        return nullptr;
    if (!path.IsPropertyPath()) {
        PyErr_SetString(PyExc_ValueError, "input_path must be a USD property path");
        return nullptr;
    }
    return runCommand(connectMaterialXNode(path, QString::fromUtf8(nodeDef), QString::fromUtf8(nodeName)));
}

static PyObject*
PyCommand_bindMaterial(PyObject*, PyObject* args)
{
    PyObject* pyPaths = nullptr;
    PyObject* pyMaterialPath = nullptr;
    if (!PyArg_ParseTuple(args, "OO", &pyPaths, &pyMaterialPath))
        return nullptr;

    QList<SdfPath> paths;
    SdfPath materialPath;
    if (!parsePathListArg(pyPaths, "paths", &paths))
        return nullptr;

    if (!parsePathArg(pyMaterialPath, "material_path", &materialPath))
        return nullptr;

    return runCommand(bindMaterial(paths, materialPath));
}

static PyObject*
PyCommand_assignMaterial(PyObject*, PyObject* args)
{
    PyObject* pyPaths = nullptr;
    PyObject* pyMaterialPath = nullptr;
    const char* purposeName = "default";
    if (!PyArg_ParseTuple(args, "OO|s:assign_material", &pyPaths, &pyMaterialPath, &purposeName))
        return nullptr;
    QList<SdfPath> paths;
    SdfPath materialPath;
    if (!parsePathListArg(pyPaths, "paths", &paths) || !parsePathArg(pyMaterialPath, "material_path", &materialPath))
        return nullptr;
    const auto purpose = parseMaterialPurpose(QString::fromUtf8(purposeName));
    if (!purpose) {
        PyErr_SetString(PyExc_ValueError, "Expected default, preview or full");
        return nullptr;
    }
    return runCommand(assignMaterial(paths, materialPath, materialBindingPurpose(*purpose)));
}

static PyObject*
PyCommand_clearMaterial(PyObject*, PyObject* args)
{
    PyObject* pyPaths = nullptr;
    if (!PyArg_ParseTuple(args, "O", &pyPaths))
        return nullptr;
    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "paths", &paths))
        return nullptr;
    return runCommand(clearMaterial(paths));
}

static PyObject*
PyCommand_clearRelationships(PyObject*, PyObject* args)
{
    PyObject* pyPaths = nullptr;
    if (!PyArg_ParseTuple(args, "O", &pyPaths))
        return nullptr;
    QList<SdfPath> paths;
    if (!parsePathListArg(pyPaths, "property_paths", &paths))
        return nullptr;
    return runCommand(clearRelationships(paths));
}

static PyMethodDef PyCommand_methods[] = {
    { "undo", reinterpret_cast<PyCFunction>(PyCommand_undo), METH_NOARGS, "Undo the most recent command." },
    { "redo", reinterpret_cast<PyCFunction>(PyCommand_redo), METH_NOARGS, "Redo the most recently undone command." },
    { "clear", reinterpret_cast<PyCFunction>(PyCommand_clear), METH_NOARGS, "Clear command history." },
    { "can_undo", reinterpret_cast<PyCFunction>(PyCommand_canUndo), METH_NOARGS, "Return whether undo is available." },
    { "can_redo", reinterpret_cast<PyCFunction>(PyCommand_canRedo), METH_NOARGS, "Return whether redo is available." },
    { "can_clear", reinterpret_cast<PyCFunction>(PyCommand_canClear), METH_NOARGS,
      "Return whether command history can be cleared." },
    { "merge_stage", reinterpret_cast<PyCFunction>(PyCommand_mergeStage), METH_VARARGS | METH_KEYWORDS,
      "Merge a filename, stage or non-empty list/tuple of sources; batches are one undo step." },
    { "merge_flattened_stage", reinterpret_cast<PyCFunction>(PyCommand_mergeFlattenedStage),
      METH_VARARGS | METH_KEYWORDS,
      "Flatten and merge a filename, stage or non-empty list/tuple of sources as one undo step." },
    { "add_sublayer", reinterpret_cast<PyCFunction>(PyCommand_addSublayer), METH_VARARGS,
      "Add a USD file as a sublayer of the current edit layer with undo support." },
    { "reorder_sublayers", reinterpret_cast<PyCFunction>(PyCommand_reorderSublayers), METH_VARARGS,
      "Reorder sibling USD sublayers: parent_identifier, source_identifier, target_identifier, after_target." },
    { "remove_layer", reinterpret_cast<PyCFunction>(PyCommand_removeLayer), METH_VARARGS,
      "Remove a USD layer from the stage while keeping its file on disk, with undo support." },
    { "update_layer", reinterpret_cast<PyCFunction>(PyCommand_updateLayer), METH_VARARGS,
      "Reload selected file-backed layers from disk with undo support; accepts an identifier or sequence." },
    { "set_layer_muted", reinterpret_cast<PyCFunction>(PyCommand_setLayerMuted), METH_VARARGS,
      "Mute or unmute a local USD layer with undo support." },
    { "set_layer_permission_to_edit", reinterpret_cast<PyCFunction>(PyCommand_setLayerPermissionToEdit), METH_VARARGS,
      "Set a local USD layer's edit permission with undo support." },
    { "add_reference", reinterpret_cast<PyCFunction>(PyCommand_addReference), METH_VARARGS,
      "Add one or several USD references as one undo step; omit target_path to create separate containers." },
    { "add_payload", reinterpret_cast<PyCFunction>(PyCommand_addPayload), METH_VARARGS,
      "Add one or several USD payloads as one undo step; omit target_path to create separate containers." },
    { "set_transforms", reinterpret_cast<PyCFunction>(PyCommand_setTransforms), METH_VARARGS,
      "Apply undoable world transforms: paths, before and after (sequences of 4x4 matrices)." },
    { "select_paths", reinterpret_cast<PyCFunction>(PyCommand_selectPaths), METH_VARARGS, "Select paths." },
    { "select_all", reinterpret_cast<PyCFunction>(PyCommand_selectAll), METH_VARARGS | METH_KEYWORDS,
      "Select prims. Optional keyword argument: recursive." },
    { "select_invert", reinterpret_cast<PyCFunction>(PyCommand_selectInvert), METH_NOARGS,
      "Invert the current selection." },
    { "select_payload", reinterpret_cast<PyCFunction>(PyCommand_selectPayload), METH_NOARGS,
      "Select the nearest payload containing the current selection." },
    { "select_layer", reinterpret_cast<PyCFunction>(PyCommand_selectLayer), METH_NOARGS,
      "Select the nearest payload authored in the active edit layer." },
    { "select_invert_in_payload", reinterpret_cast<PyCFunction>(PyCommand_selectInvertInPayload), METH_NOARGS,
      "Invert the selection within the nearest payload." },
    { "select_invert_in_layer", reinterpret_cast<PyCFunction>(PyCommand_selectInvertInLayer), METH_NOARGS,
      "Invert the payload selection within the active edit layer." },
    { "isolate_paths", reinterpret_cast<PyCFunction>(PyCommand_isolatePaths), METH_VARARGS, "Isolate paths." },
    { "show_paths", reinterpret_cast<PyCFunction>(PyCommand_showPaths), METH_VARARGS | METH_KEYWORDS, "Show paths." },
    { "hide_paths", reinterpret_cast<PyCFunction>(PyCommand_hidePaths), METH_VARARGS | METH_KEYWORDS, "Hide paths." },
    { "set_variant_selection", reinterpret_cast<PyCFunction>(PyCommand_setVariantSelection), METH_VARARGS,
      "Set a USD variant selection in the active edit layer." },
    { "load_payloads", reinterpret_cast<PyCFunction>(PyCommand_loadPayloads), METH_VARARGS | METH_KEYWORDS,
      "Load payloads. Optional keyword arguments: variant_set, variant_value." },
    { "load_neighbor_payloads", reinterpret_cast<PyCFunction>(PyCommand_loadNeighborPayloads), METH_VARARGS,
      "Load spatially neighboring payloads using extentsHint." },
    { "unload_payloads", reinterpret_cast<PyCFunction>(PyCommand_unloadPayloads), METH_VARARGS, "Unload payloads." },
    { "set_edit_layer", reinterpret_cast<PyCFunction>(PyCommand_setEditLayer), METH_VARARGS,
      "Set the active local edit layer by SdfLayer identifier with undo support." },
    { "set_stage_up", reinterpret_cast<PyCFunction>(PyCommand_setStageUp), METH_VARARGS, "Set the stage up axis." },
    { "set_stage_meters_per_unit", reinterpret_cast<PyCFunction>(PyCommand_setStageMetersPerUnit), METH_VARARGS,
      "Set the stage unit scale." },
    { "set_stage_time_codes_per_second", reinterpret_cast<PyCFunction>(PyCommand_setStageTimeCodesPerSecond),
      METH_VARARGS, "Set the stage time-code rate." },
    { "set_stage_time_code_range", reinterpret_cast<PyCFunction>(PyCommand_setStageTimeCodeRange), METH_VARARGS,
      "Set the start and end time codes together." },
    { "set_rendering_color_space", reinterpret_cast<PyCFunction>(PyCommand_setRenderingColorSpace), METH_VARARGS,
      "Set the active USD RenderSettings working color space with undo support." },
    { "set_default_prim", reinterpret_cast<PyCFunction>(PyCommand_setDefaultPrim), METH_VARARGS,
      "Set the default prim." },
    { "clear_default_prim", reinterpret_cast<PyCFunction>(PyCommand_clearDefaultPrim), METH_NOARGS,
      "Clear the default prim." },
    { "override_paths", reinterpret_cast<PyCFunction>(PyCommand_overridePaths), METH_VARARGS,
      "Author explicit over specs in the current edit layer without duplicating prims." },
    { "replace_material_network", reinterpret_cast<PyCFunction>(PyCommand_replaceMaterialNetwork), METH_VARARGS,
      "Replace material terminal networks with preview_surface, standard_surface or open_pbr_surface." },
    { "delete_paths", reinterpret_cast<PyCFunction>(PyCommand_deletePaths), METH_VARARGS, "Delete paths." },
    { "copy_transforms", reinterpret_cast<PyCFunction>(PyCommand_copyTransforms), METH_VARARGS,
      "Copy resolved objects as siblings with a world-space delta and select the copies." },
    { "copy_paths", reinterpret_cast<PyCFunction>(PyCommand_copyPaths), METH_VARARGS,
      "Copy one or more prim paths as sibling prims." },
    { "instance_paths", reinterpret_cast<PyCFunction>(PyCommand_instancePaths), METH_VARARGS,
      "Create instanceable sibling prims referencing one or more prim paths." },
    { "convert_to_mesh", reinterpret_cast<PyCFunction>(PyCommand_convertToMesh), METH_VARARGS | METH_KEYWORDS,
      "Convert supported shape prims to meshes in place with undo support." },
    { "make_editable_paths", reinterpret_cast<PyCFunction>(PyCommand_makeEditablePaths), METH_VARARGS,
      "Disable instancing on instance roots or the owners of proxy children, retaining references and selection." },
    { "new_light", reinterpret_cast<PyCFunction>(PyCommand_newLight), METH_VARARGS | METH_KEYWORDS,
      "Create a standard USD light: point, spot, distant, rect, disk, cylinder or dome." },
    { "new_prim", reinterpret_cast<PyCFunction>(PyCommand_newPrim), METH_VARARGS | METH_KEYWORDS,
      "Create a prim in the active edit layer. Optional keyword argument: type_name." },
    { "new_scope", reinterpret_cast<PyCFunction>(PyCommand_newScope), METH_VARARGS,
      "Create a Scope prim in the active edit layer." },
    { "new_mesh", reinterpret_cast<PyCFunction>(PyCommand_newMesh), METH_VARARGS,
      "Create a visible wavy Mesh prim in the active edit layer." },
    { "new_points", reinterpret_cast<PyCFunction>(PyCommand_newPoints), METH_VARARGS,
      "Create a visible particle-style Points prim." },
    { "new_basis_curves", reinterpret_cast<PyCFunction>(PyCommand_newBasisCurves), METH_VARARGS,
      "Create visible BasisCurves." },
    { "new_nurbs_curves", reinterpret_cast<PyCFunction>(PyCommand_newNurbsCurves), METH_VARARGS,
      "Create visible NURBS curves." },
    { "new_nurbs_patch", reinterpret_cast<PyCFunction>(PyCommand_newNurbsPatch), METH_VARARGS,
      "Create a visible NURBS patch." },
    { "new_point_instancer", reinterpret_cast<PyCFunction>(PyCommand_newPointInstancer), METH_VARARGS,
      "Create a PointInstancer with a Cube prototype." },
    { "new_material", reinterpret_cast<PyCFunction>(PyCommand_newMaterial), METH_VARARGS,
      "Create a material with a UsdPreviewSurface shader in the active edit layer." },
    { "new_reference", reinterpret_cast<PyCFunction>(PyCommand_newReference), METH_VARARGS | METH_KEYWORDS,
      "Create a prim with a reference arc. Optional keyword argument: prim_path." },
    { "new_payload", reinterpret_cast<PyCFunction>(PyCommand_newPayload), METH_VARARGS | METH_KEYWORDS,
      "Create a prim with a payload arc. Optional keyword argument: prim_path." },
    { "rename_path", reinterpret_cast<PyCFunction>(PyCommand_renamePath), METH_VARARGS, "Rename a path." },
    { "new_xform", reinterpret_cast<PyCFunction>(PyCommand_newXform), METH_VARARGS,
      "Create an Xform and group selected siblings under it, including a single selected sibling." },
    { "move_path", reinterpret_cast<PyCFunction>(PyCommand_movePath), METH_VARARGS | METH_KEYWORDS,
      "Move paths. Optional keyword arguments: insert_index, preserve_world_transform." },
    { "apply_api_schema", PyCommand_applyApiSchema, METH_VARARGS, "Apply a registered single-apply USD schema." },
    { "add_attributes", reinterpret_cast<PyCFunction>(PyCommand_addAttributes), METH_VARARGS | METH_KEYWORDS,
      "Add USD attributes to prim paths: prim_paths, name, type_name, custom=False." },
    { "remove_attributes", reinterpret_cast<PyCFunction>(PyCommand_removeAttributes), METH_VARARGS,
      "Remove authored USD attributes in the active edit layer, with undo support." },
    { "rename_attributes", reinterpret_cast<PyCFunction>(PyCommand_renameAttributes), METH_VARARGS,
      "Rename custom USD attributes: attribute_paths, new_name, with undo support." },
    { "set_attribute_value", reinterpret_cast<PyCFunction>(PyCommand_setAttributeValue), METH_VARARGS,
      "Set one USD attribute value in the active edit layer." },
    { "set_attribute_values", reinterpret_cast<PyCFunction>(PyCommand_setAttributeValues), METH_VARARGS,
      "Set one value on several USD attributes in the active edit layer." },
    { "clear_attribute_values", reinterpret_cast<PyCFunction>(PyCommand_clearAttributeValues), METH_VARARGS,
      "Clear authored default values from USD attributes in the active edit layer." },
    { "clear_attribute_opinion", reinterpret_cast<PyCFunction>(PyCommand_clearAttributeOpinion), METH_VARARGS,
      "Clear one USD attribute opinion in the active edit layer." },
    { "clear_attribute_opinions", reinterpret_cast<PyCFunction>(PyCommand_clearAttributeOpinions), METH_VARARGS,
      "Clear several USD attribute opinions in the active edit layer." },
    { "center_pivots", reinterpret_cast<PyCFunction>(PyCommand_centerPivots), METH_VARARGS,
      "Center transform pivots on prim bounds." },
    { "transform_pivots", reinterpret_cast<PyCFunction>(PyCommand_transformPivots), METH_VARARGS,
      "Apply a world-space delta to pivot frames while preserving geometry." },
    { "clear_pivots", reinterpret_cast<PyCFunction>(PyCommand_clearPivots), METH_VARARGS,
      "Clear Stageviz-authored pivots while preserving local transforms." },
    { "identity_transforms", reinterpret_cast<PyCFunction>(PyCommand_identityTransforms), METH_VARARGS,
      "Set local transforms to identity using edit-layer-aware transform clearing behavior." },
    { "clear_opinions", reinterpret_cast<PyCFunction>(PyCommand_clearOpinions), METH_VARARGS,
      "Clear property opinions in the active edit layer." },
    { "connect_shader_input", reinterpret_cast<PyCFunction>(PyCommand_connectShaderInput), METH_VARARGS,
      "Connect an existing shader output to an existing shader input with undo support." },
    { "connect_shader_node", reinterpret_cast<PyCFunction>(PyCommand_connectShaderNode), METH_VARARGS,
      "Create a shader node and connect one of its outputs to a shader input with undo support." },
    { "clear_relationships", reinterpret_cast<PyCFunction>(PyCommand_clearRelationships), METH_VARARGS,
      "Clear edit-layer relationship opinions with exact undo in the original edit target." },
    { "clear_dependencies", reinterpret_cast<PyCFunction>(PyCommand_clearDependencies), METH_VARARGS,
      "Clear authored relationship targets and attribute connections with undo support." },
    { "disconnect_shader_inputs", reinterpret_cast<PyCFunction>(PyCommand_disconnectShaderInputs), METH_VARARGS,
      "Disconnect incoming shader-input connections with undo support." },
    { "clear_shader_inputs", reinterpret_cast<PyCFunction>(PyCommand_clearShaderInputs), METH_VARARGS,
      "Reset edit-layer shader-input opinions with undo support." },
    { "connect_materialx_node", reinterpret_cast<PyCFunction>(PyCommand_connectMaterialXNode), METH_VARARGS,
      "Create a MaterialX node and connect it to a shader input with undo support." },
    { "clear_material", reinterpret_cast<PyCFunction>(PyCommand_clearMaterial), METH_VARARGS,
      "Clear current edit-layer material bindings, promoting proxy selections to their instance root." },
    { "assign_material", reinterpret_cast<PyCFunction>(PyCommand_assignMaterial), METH_VARARGS,
      "Assign a material to ordinary or instanced geometry with undo support." },
    { "bind_material", reinterpret_cast<PyCFunction>(PyCommand_bindMaterial), METH_VARARGS,
      "Bind an existing USD material to prims in the active edit layer." },
    { nullptr, nullptr, 0, nullptr }
};

static PyModuleDef PyCommandModule = { PyModuleDef_HEAD_INIT,
                                       "stageviz.command",
                                       "Stageviz command API.",
                                       -1,
                                       PyCommand_methods,
                                       nullptr,
                                       nullptr,
                                       nullptr,
                                       nullptr };
int
addPyCommandModule(PyObject* module)
{
    PyObject* commandModule = PyModule_Create(&PyCommandModule);
    if (!commandModule)
        return -1;
    if (PyModule_AddObject(module, "command", commandModule) < 0) {
        Py_DECREF(commandModule);
        return -1;
    }
    return 0;
}

}  // namespace stageviz::python
