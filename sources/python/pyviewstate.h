// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell
// https://github.com/mikaelsundell/stageviz

#pragma once

#include "viewstate.h"

#undef slots
#include <Python.h>
#define slots Q_SLOTS

namespace stageviz {
class Session;
}

namespace stageviz::python {

/**
 * @brief Python wrapper for @ref stageviz::ViewState.
 *
 * The pointers are non-owning. The session provides stage access for camera evaluation.
 */
typedef struct PyViewStateObject {
    PyObject_HEAD ViewState* viewState;
    Session* session;
} PyViewStateObject;

/**
 * @brief CPython type for `stageviz.ViewState`.
 */
extern PyTypeObject PyViewStateType;

/**
 * @brief Initialize the ViewState Python type.
 */
bool
initPyViewStateType();

/**
 * @brief Add the ViewState type to a Python module.
 */
int
addPyViewStateType(PyObject* module);

/**
 * @brief Create a Python wrapper for a ViewState.
 *
 * @return New reference or nullptr on failure.
 */
PyObject*
createPyViewState(Session* session);

}  // namespace stageviz::python
