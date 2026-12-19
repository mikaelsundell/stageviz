# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 - present Mikael Sundell

"""Open the selection-aware RenderMan attribute editor from the Stageviz shelf."""

from ast import literal_eval
from time import monotonic

import stageviz
from pxr import Plug, Sdf, Usd, UsdGeom, UsdRender

try:
    from PySide6 import QtCore, QtWidgets
except ImportError:
    from PyQt6 import QtCore, QtWidgets


class RenderManAttributes(QtWidgets.QDialog):
    _role = QtCore.Qt.ItemDataRole.UserRole
    _camera = "USD Camera"
    _usd_schemas = {_camera: UsdGeom.Camera, "USD Render settings": UsdRender.Settings,
                    "USD Render product": UsdRender.Product, "USD Render variable": UsdRender.Var}
    _converters = {"bool": lambda value: {"true": True, "false": False, "1": True, "0": False}[value.lower()],
                   "int": int, "float": float, "double": float, "string": str, "token": str,
                   **dict.fromkeys(("int2", "int3", "float2", "float3", "float4", "double2", "double3", "double4",
                                    "color3f", "color4f"), literal_eval)}

    def __init__(self, parent):
        super().__init__(parent, QtCore.Qt.WindowType.Tool)
        self.setAttribute(QtCore.Qt.WidgetAttribute.WA_DeleteOnClose)
        self.setObjectName("renderManProperties")
        self.setWindowTitle("Prman Attributes")
        self.resize(540, 450)
        self._target = None
        self._pending = None
        self._rows = []
        self._prim_label = QtWidgets.QLabel()
        self._prim_label.setObjectName("renderManSelectedPrim")
        self._schemas = QtWidgets.QComboBox()
        self._schemas.setObjectName("renderManSchema")
        self._schemas.currentTextChanged.connect(self._refresh_properties)
        self._apply = QtWidgets.QPushButton("Apply Schema")
        self._apply.setObjectName("renderManApplySchema")
        self._apply.clicked.connect(self._apply_schema)
        self._filter = QtWidgets.QLineEdit()
        self._filter.setPlaceholderText("Filter attributes…")
        self._filter.textChanged.connect(self._refresh_properties)
        self._properties = QtWidgets.QTableWidget(0, 3)
        self._properties.setObjectName("renderManPropertiesTable")
        self._properties.setHorizontalHeaderLabels(["Property", "Value", "Source"])
        self._properties.horizontalHeader().setSectionResizeMode(0, QtWidgets.QHeaderView.ResizeMode.Stretch)
        self._properties.cellDoubleClicked.connect(self._edit_property)
        self._properties.itemSelectionChanged.connect(self._update_clear)
        self._clear = QtWidgets.QPushButton("Clear value")
        self._clear.setObjectName("renderManClearValue")
        self._clear.setToolTip("Clear the selected attribute’s default value in the active edit layer.")
        self._clear.clicked.connect(self._clear_property)
        self._status = QtWidgets.QLabel()
        self._status.setWordWrap(True)
        header = QtWidgets.QHBoxLayout()
        header.addWidget(self._schemas, 1)
        header.addWidget(self._apply)
        header.addWidget(self._clear)
        layout = QtWidgets.QVBoxLayout(self)
        layout.addWidget(self._prim_label)
        layout.addLayout(header)
        layout.addWidget(self._filter)
        layout.addWidget(self._properties)
        layout.addWidget(self._status)
        self._timer = QtCore.QTimer(self)
        self._timer.setInterval(125)
        self._timer.timeout.connect(self._refresh_selection)
        self._timer.start()

    @staticmethod
    def _selected_prim():
        session = stageviz.session()
        stage, paths = session.stage(), session.paths()
        return stage.GetPrimAtPath(Sdf.Path(paths[0]).GetPrimPath()) if stage and len(paths) == 1 else None

    @staticmethod
    def _key(prim):
        return (prim.GetStage().GetRootLayer().identifier, str(prim.GetPath())) if prim else None

    def _refresh_selection(self):
        if stageviz.session().primsUpdate() != stageviz.PrimsImmediate:
            return
        prim = self._selected_prim()
        plugin = Plug.Registry().GetPluginWithName("usdRiPxr")
        target = (self._key(prim), prim.GetTypeName(), tuple(prim.GetAppliedSchemas()), bool(plugin)) if prim else None
        if target != self._target or self._schemas.count() == 0:
            same_prim = self._target and target and self._target[0] == target[0]
            previous = self._schemas.currentText() if same_prim else ""
            self._target = target
            self._prim_label.setText(str(prim.GetPath()) if prim else "Select one prim in Stageviz.")
            if not self._pending:
                self._status.setText("" if plugin else "Register the usdRiPxr schema plugin to see RenderMan attributes.")
            with QtCore.QSignalBlocker(self._schemas):
                self._schemas.clear()
                usd_schemas = [label for label, schema in self._usd_schemas.items() if prim and prim.IsA(schema)]
                self._schemas.addItems(usd_schemas)
                if prim and plugin:
                    schemas = sorted(info["schemaIdentifier"] for info in plugin.metadata.get("Types", {}).values()
                                     if info.get("schemaKind") == "singleApplyAPI"
                                     and prim.CanApplyAPI(info["schemaIdentifier"]))
                    self._schemas.addItems(schemas)
                    if previous in schemas or previous in usd_schemas:
                        self._schemas.setCurrentText(previous)
                    elif not usd_schemas and "PxrAttributesAPI" in schemas:
                        self._schemas.setCurrentText("PxrAttributesAPI")
        self._finish_schema_edit()
        self._refresh_properties()

    def _refresh_properties(self):
        if stageviz.session().primsUpdate() != stageviz.PrimsImmediate:
            return
        prim = self._selected_prim()
        schema = self._schemas.currentText()
        editable = bool(prim and not prim.IsInstanceProxy() and not prim.IsInPrototype() and not self._pending)
        usd_schema = self._usd_schemas.get(schema)
        self._apply.setEnabled(editable and bool(schema) and not usd_schema and not prim.HasAPI(schema))
        definition = Usd.SchemaRegistry().FindAppliedAPIPrimDefinition(schema) if prim and not usd_schema else None
        names = (usd_schema.GetSchemaAttributeNames() if prim and usd_schema
                 else definition.GetPropertyNames() if definition else [])
        query = self._filter.text().casefold()
        rows = []
        for name in sorted(names):
            attr = prim.GetAttribute(name)
            spec = definition.GetSchemaAttributeSpec(name) if not attr and definition else None
            if not attr and not spec:
                continue
            label = (attr.GetDisplayName() if attr else spec.GetInfo("displayName")) or name
            if query in label.casefold() or query in name.casefold():
                value = attr.Get() if attr else spec.default
                source = "Edit layer" if attr and self._has_local_value(attr) else (
                    "Composed" if attr and attr.HasAuthoredValueOpinion() else "Default")
                rows.append((name, label, str(value) if value is not None else "",
                             str(attr.GetTypeName() if attr else spec.typeName), source))
        self._update_clear()
        if rows == self._rows:
            return
        self._rows = rows
        self._properties.setRowCount(len(rows))
        for row, (name, label, value, _, source) in enumerate(rows):
            for column, text in enumerate((label, value, source)):
                item = QtWidgets.QTableWidgetItem(text)
                item.setFlags(item.flags() & ~QtCore.Qt.ItemFlag.ItemIsEditable)
                item.setData(self._role, name)
                item.setToolTip(name)
                self._properties.setItem(row, column, item)
        self._update_clear()

    @staticmethod
    def _has_local_value(attr):
        target = attr.GetPrim().GetStage().GetEditTarget()
        spec = target.GetLayer().GetAttributeAtPath(target.MapToSpecPath(attr.GetPath()))
        return bool(spec and spec.HasInfo("default"))

    def _clearable_attribute(self):
        prim = self._current_prim()
        row = self._properties.currentRow()
        attr = prim.GetAttribute(self._rows[row][0]) if prim and 0 <= row < len(self._rows) else None
        return attr if attr and self._has_local_value(attr) else None

    def _update_clear(self):
        self._clear.setEnabled(bool(self._clearable_attribute()))

    def _clear_property(self):
        attr = self._clearable_attribute()
        if attr:
            stageviz.command.clear_attribute_values([str(attr.GetPath())])

    def _current_prim(self):
        if not self._target or self._pending or stageviz.session().primsUpdate() != stageviz.PrimsImmediate:
            return None
        prim = self._selected_prim()
        if (prim and self._key(prim) == self._target[0] and not prim.IsInstanceProxy() and not prim.IsInPrototype()
                and prim.GetStage().GetEditTarget().GetLayer().permissionToEdit):
            return prim
        return None

    def _apply_schema(self):
        prim = self._current_prim()
        if prim and self._apply.isEnabled():
            stageviz.command.apply_api_schema(str(prim.GetPath()), self._schemas.currentText())

    def _edit_property(self, row, _column):
        prim = self._current_prim()
        if not prim:
            return
        target = self._key(prim)
        schema = self._schemas.currentText()
        name, _, original, type_name, _ = self._rows[row]
        converter = self._converters.get(type_name)
        if converter is None:
            self._status.setText(f"{type_name} is read-only in this dialog.")
            return
        value, accepted = QtWidgets.QInputDialog.getText(self, "RenderMan Property", name, text=original)
        prim = self._current_prim()
        if not accepted or self._key(prim) != target:
            return
        try:
            value = converter(value.strip() if type_name != "string" else value)
            self._status.clear()
            if schema in self._usd_schemas or prim.HasAPI(schema):
                stageviz.command.set_attribute_value(str(prim.GetPath().AppendProperty(name)), value)
            else:
                stageviz.command.apply_api_schema(target[1], schema)
                self._pending = (target, schema, name, value, monotonic() + 5.0)
        except (KeyError, ValueError, TypeError, RuntimeError) as error:
            self._status.setText(str(error))

    def _finish_schema_edit(self):
        if not self._pending:
            return
        target, schema, name, value, deadline = self._pending
        stage = stageviz.session().stage()
        if not stage or stage.GetRootLayer().identifier != target[0]:
            self._pending = None
            return
        prim = stage.GetPrimAtPath(target[1])
        if prim and prim.HasAPI(schema) and prim.GetAttribute(name):
            self._pending = None
            try:
                stageviz.command.set_attribute_value(str(prim.GetPath().AppendProperty(name)), value)
            except (ValueError, TypeError, RuntimeError) as error:
                self._status.setText(str(error))
        elif monotonic() >= deadline:
            self._pending = None
            self._status.setText(f"Could not apply {schema}.")


def show_renderman_attributes():
    for window in QtWidgets.QApplication.topLevelWidgets():
        if window.objectName() == "renderManProperties":
            window.showNormal()
            window.raise_()
            window.activateWindow()
            return window
    window = RenderManAttributes(stageviz.application().window())
    window.show()
    window._refresh_selection()
    return window


_stageviz_renderman_attributes = show_renderman_attributes()
