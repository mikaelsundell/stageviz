# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 - present Mikael Sundell

"""Drag this script onto the Stageviz Python shelf to open a RenderMan RIS preview."""

import os
from pathlib import Path
import sys
from time import perf_counter
import traceback

import stageviz
from pxr import Plug, Sdf, Sdr, Usd, UsdGeom, UsdLux, UsdRender

try:
    from PySide6 import QtCore, QtGui, QtWidgets
except ImportError:
    from PyQt6 import QtCore, QtGui, QtWidgets


def _renderman_root(parent):
    executable = "prman.exe" if sys.platform == "win32" else "prman"
    configured = os.environ.get("RMANTREE")
    if configured:
        root = Path(configured).expanduser().resolve()
        if (root / "bin" / executable).is_file():
            return root

    start = Path.home()
    if sys.platform == "win32" and os.environ.get("ProgramFiles"):
        pixar = Path(os.environ["ProgramFiles"]) / "Pixar"
        if pixar.is_dir():
            start = pixar
    while True:
        selected = QtWidgets.QFileDialog.getExistingDirectory(
            parent, "Select RenderMan Pro Server Installation", str(start)
        )
        if not selected:
            return None
        root = Path(selected).resolve()
        if (root / "bin" / executable).is_file():
            return root
        QtWidgets.QMessageBox.warning(
            parent, "RenderMan Installation", f"Select the RenderMan Pro Server folder containing bin/{executable}."
        )
        start = root


def _configure_renderman(root, plugin_dir):
    os.environ["RMANTREE"] = root.as_posix()
    plugins = root / "lib" / "plugins"
    search_paths = {
        "RMAN_SHADERPATH": (root / "lib" / "shaders", plugin_dir / "resources" / "shaders"),
        "RMAN_RIXPLUGINPATH": (plugins,),
        "RMAN_TEXTUREPATH": (root / "lib" / "textures", plugins, plugin_dir),
        "RMAN_DISPLAYPATH": (plugins,),
        "RMAN_PROCEDURALPATH": (plugins,),
    }
    for variable, directories in search_paths.items():
        existing = os.environ.get(variable, "").split(os.pathsep)
        paths = (*filter(None, existing), *(directory.as_posix() for directory in directories))
        os.environ[variable] = os.pathsep.join(dict.fromkeys(paths))


def _discover_renderman_shaders():
    registry = Sdr.Registry()
    known = set(registry.GetShaderNodeIdentifiers())
    args = [(Path(path) / "Args").as_posix() for path in os.environ["RMAN_RIXPLUGINPATH"].split(os.pathsep)]
    shaders = os.environ["RMAN_SHADERPATH"].split(os.pathsep)
    source_types = {"args": "RmanCpp", "oso": "OSL"}
    # Sdr may have already run its discovery plugins before the shelf was opened.
    for node in Sdr.FsHelpersDiscoverShaderNodes(args + shaders, list(source_types)):
        if node.identifier not in known:
            registry.AddDiscoveryResult(Sdr.NodeDiscoveryResult(
                node.identifier, node.version, node.name, node.family, node.discoveryType,
                source_types[node.discoveryType], node.uri, node.resolvedUri,
            ))


class RenderManProperties(QtWidgets.QDialog):
    _camera_properties = ("focalLength", "horizontalAperture", "verticalAperture", "horizontalApertureOffset",
                          "verticalApertureOffset", "focusDistance", "fStop")

    def __init__(self, preview):
        super().__init__(preview, QtCore.Qt.WindowType.Tool)
        self.setObjectName("renderManProperties")
        self.setWindowTitle("RenderMan Attributes")
        self.resize(540, 450)
        self._preview = preview
        self._target = None
        self._prim_label = QtWidgets.QLabel()
        self._prim_label.setObjectName("renderManSelectedPrim")
        self._camera = QtWidgets.QPushButton("Render Through Selected Camera")
        self._camera.setObjectName("renderManUseCamera")
        self._camera.clicked.connect(self._use_camera)
        self._settings = QtWidgets.QPushButton("Render Using Selected Settings")
        self._settings.setObjectName("renderManUseSettings")
        self._settings.clicked.connect(self._use_settings)
        free_camera = QtWidgets.QPushButton("Use Viewport Camera")
        free_camera.clicked.connect(lambda: preview._set_camera(""))
        preview_settings = QtWidgets.QPushButton("Use Preview Settings")
        preview_settings.clicked.connect(lambda: preview._set_render_settings(""))
        self._schemas = QtWidgets.QComboBox()
        self._schemas.setObjectName("renderManSchema")
        self._schemas.currentTextChanged.connect(self._refresh_properties)
        self._apply = QtWidgets.QPushButton("Apply Schema")
        self._apply.setObjectName("renderManApplySchema")
        self._apply.clicked.connect(self._apply_schema)
        self._properties = QtWidgets.QTableWidget(0, 2)
        self._properties.setObjectName("renderManPropertiesTable")
        self._properties.setHorizontalHeaderLabels(["Property", "Value"])
        self._properties.horizontalHeader().setSectionResizeMode(0, QtWidgets.QHeaderView.ResizeMode.Stretch)
        self._properties.cellDoubleClicked.connect(self._edit_property)
        self._filter = QtWidgets.QLineEdit()
        self._filter.setPlaceholderText("Filter attributes…")
        self._filter.textChanged.connect(self._refresh_properties)
        self._status = QtWidgets.QLabel()
        self._status.setWordWrap(True)
        layout = QtWidgets.QVBoxLayout(self)
        layout.addWidget(self._prim_label)
        for controls in ((self._camera, free_camera), (self._settings, preview_settings), (self._schemas, self._apply)):
            row = QtWidgets.QHBoxLayout()
            for control in controls:
                row.addWidget(control)
            layout.addLayout(row)
        layout.addWidget(self._filter)
        layout.addWidget(self._properties)
        layout.addWidget(self._status)
        self._timer = QtCore.QTimer(self)
        self._timer.setInterval(200)
        self._timer.timeout.connect(self._refresh_selection)
        self._timer.start()
        self._refresh_selection()

    @staticmethod
    def _selected_prim():
        session = stageviz.session()
        if session.primsUpdate() != stageviz.PrimsImmediate:
            return None
        stage, paths = session.stage(), session.paths()
        return stage.GetPrimAtPath(Sdf.Path(paths[0]).GetPrimPath()) if stage and len(paths) == 1 else None

    def _refresh_selection(self):
        if not self.isVisible():
            return
        prim = self._selected_prim()
        target = (prim.GetStage().GetRootLayer().identifier, str(prim.GetPath()),
                  tuple(prim.GetAppliedSchemas())) if prim else None
        if target != self._target or self._schemas.count() == 0:
            self._target = target
            self._prim_label.setText(str(prim.GetPath()) if prim else "Select one prim in Stageviz.")
            self._camera.setEnabled(bool(prim and prim.IsA(UsdGeom.Camera)))
            self._settings.setEnabled(bool(prim and prim.IsA(UsdRender.Settings)))
            plugin = Plug.Registry().GetPluginWithName("usdRiPxr")
            previous = self._schemas.currentText()
            self._schemas.blockSignals(True)
            self._schemas.clear()
            if prim and prim.IsA(UsdGeom.Camera):
                self._schemas.addItem("USD Camera")
            if prim and plugin:
                schemas = sorted(info["schemaIdentifier"] for info in plugin.metadata.get("Types", {}).values()
                                 if info.get("schemaKind") == "singleApplyAPI"
                                 and prim.CanApplyAPI(info["schemaIdentifier"]))
                self._schemas.addItems(schemas)
                if previous in schemas:
                    self._schemas.setCurrentText(previous)
                elif prim.HasAPI(UsdLux.LightAPI) and "PxrAttributesAPI" in schemas:
                    self._schemas.setCurrentText("PxrAttributesAPI")
            self._schemas.blockSignals(False)
            self._status.setText("" if plugin else "The usdRiPxr schema plugin is unavailable.")
        self._refresh_properties()

    def _refresh_properties(self):
        prim = self._selected_prim()
        schema = self._schemas.currentText()
        applied = bool(prim and schema and schema != "USD Camera" and prim.HasAPI(schema))
        self._apply.setEnabled(bool(prim and schema and schema != "USD Camera" and not applied
                                    and not prim.IsInstanceProxy()))
        definition = Usd.SchemaRegistry().FindAppliedAPIPrimDefinition(schema) if applied else None
        names = (self._camera_properties if prim and schema == "USD Camera" else
                 definition.GetPropertyNames() if definition else [])
        query = self._filter.text().casefold()
        role = QtCore.Qt.ItemDataRole.UserRole
        rows = []
        for name in sorted(names):
            attr = prim.GetAttribute(name)
            if not attr:
                continue
            label = attr.GetDisplayName() or name
            if query in label.casefold() or query in name.casefold():
                rows.append((name, label, str(attr.Get())))
        if rows == [(self._properties.item(row, 0).data(role), self._properties.item(row, 0).text(),
                     self._properties.item(row, 1).text())
                    for row in range(self._properties.rowCount())]:
            return
        self._properties.setRowCount(len(rows))
        for row, (name, label, value) in enumerate(rows):
            for column, value in enumerate((label, value)):
                item = QtWidgets.QTableWidgetItem(value)
                item.setFlags(item.flags() & ~QtCore.Qt.ItemFlag.ItemIsEditable)
                item.setData(role, name)
                item.setToolTip(name)
                self._properties.setItem(row, column, item)

    def _apply_schema(self):
        prim = self._selected_prim()
        if (prim and self._target and self._apply.isEnabled()
                and (prim.GetStage().GetRootLayer().identifier, str(prim.GetPath())) == self._target[:2]):
            stageviz.command.apply_api_schema(str(prim.GetPath()), self._schemas.currentText())

    def _use_camera(self):
        prim = self._selected_prim()
        if prim and prim.IsA(UsdGeom.Camera):
            self._preview._set_camera(str(prim.GetPath()))

    def _use_settings(self):
        prim = self._selected_prim()
        if prim and prim.IsA(UsdRender.Settings):
            self._preview._set_render_settings(str(prim.GetPath()))

    def _edit_property(self, row, column):
        prim = self._selected_prim()
        if not prim or prim.IsInstanceProxy() or not self._target:
            return
        attr = prim.GetAttribute(self._properties.item(row, 0).data(QtCore.Qt.ItemDataRole.UserRole))
        target = (prim.GetStage().GetRootLayer().identifier, str(prim.GetPath()))
        if not attr or target != self._target[:2]:
            return
        path, type_name = str(attr.GetPath()), str(attr.GetTypeName())
        converters = {"bool": lambda value: {"true": True, "false": False, "1": True, "0": False}[value.lower()],
                      "int": int, "float": float, "double": float, "string": str}
        if type_name not in converters:
            self._status.setText(f"{type_name} is read-only in this dialog.")
            return
        value, accepted = QtWidgets.QInputDialog.getText(self, "RenderMan Property", attr.GetName(),
                                                        text=str(attr.Get()))
        current = self._selected_prim()
        if not accepted or not current or (current.GetStage().GetRootLayer().identifier, str(current.GetPath())) != target:
            return
        try:
            stageviz.command.set_attribute_value(path, converters[type_name](value))
            self._status.clear()
        except (KeyError, ValueError, TypeError) as error:
            self._status.setText(f"Enter a valid {type_name} value. {error}")


class _RenderSurface(QtWidgets.QLabel):
    def paintEvent(self, event):
        pixmap = self.pixmap()
        if pixmap is None or pixmap.isNull():
            super().paintEvent(event)
            return
        painter = QtGui.QPainter(self)
        painter.setRenderHint(QtGui.QPainter.RenderHint.SmoothPixmapTransform)
        painter.drawPixmap(self.rect(), pixmap)


class RenderManPreview(QtWidgets.QDialog):
    _zoom_levels = (25, 50, 75, 100, 125, 150, 200, 300, 400, 800)

    def __init__(self, parent, plugin, renderman_root, runtime):
        super().__init__(parent, QtCore.Qt.WindowType.Tool)
        self.setAttribute(QtCore.Qt.WidgetAttribute.WA_DeleteOnClose)
        self.setObjectName("stagevizRenderManPreview")
        self.setWindowTitle("RenderMan IPR")
        self.resize(800, 500)
        self._renderer_id = plugin["id"]
        self._renderman_root = renderman_root
        self._renderer = None
        self._dll_directories = []
        self._render_started = None
        self._ready_pixels = None
        self._pan_position = None
        self._selection_origin = None
        self._camera_path = None
        self._settings_path = ""
        self._properties_dialog = None

        self._image = _RenderSurface()
        self._image.setObjectName("renderManPreviewImage")
        self._image.setAlignment(QtCore.Qt.AlignmentFlag.AlignCenter)
        self._image.setStyleSheet("background-color: black;")
        self._surface = QtWidgets.QScrollArea()
        self._surface.setObjectName("renderManPreviewSurface")
        self._surface.setAlignment(QtCore.Qt.AlignmentFlag.AlignCenter)
        self._surface.setWidget(self._image)
        self._selection = QtWidgets.QRubberBand(QtWidgets.QRubberBand.Shape.Rectangle, self._surface.viewport())
        self._selection.setAttribute(QtCore.Qt.WidgetAttribute.WA_TransparentForMouseEvents)
        ui = stageviz.ui()
        background = QtGui.QColor(*ui.color(stageviz.UI.ColorRole.Render)).name()
        border = QtGui.QColor(*ui.color(stageviz.UI.ColorRole.BorderAlt)).name()
        self._surface.setStyleSheet(
            "QScrollArea#renderManPreviewSurface { "
            f"background-color: {background}; border: 1px solid {border}; }}"
        )
        self._image.setToolTip("Wheel or left-drag a rectangle to zoom. Middle-drag to pan. A to fit.")

        self._aov = QtWidgets.QComboBox()
        self._aov.setObjectName("renderManPreviewAov")
        self._aov.setAccessibleName("Render output")
        self._channel = QtWidgets.QComboBox()
        self._channel.setObjectName("renderManPreviewChannel")
        self._channel.setAccessibleName("Image channel")
        self._set_choices(self._aov, ["color"])
        self._set_choices(self._channel, ["rgb"])
        self._aov.currentIndexChanged.connect(self._set_resolution)
        self._channel.currentIndexChanged.connect(self._set_resolution)

        self._zoom = QtWidgets.QComboBox()
        self._zoom.setObjectName("renderManPreviewZoom")
        self._zoom.setAccessibleName("Preview zoom")
        self._zoom.addItem("Fit")
        for percent in self._zoom_levels:
            self._zoom.addItem(f"{percent}%", percent)
        self._zoom.setCurrentText("100%")
        self._zoom.currentIndexChanged.connect(self._set_zoom)

        self._width = QtWidgets.QSpinBox()
        self._width.setObjectName("renderManResolutionWidth")
        self._width.setAccessibleName("Render width")
        self._height = QtWidgets.QSpinBox()
        self._height.setObjectName("renderManResolutionHeight")
        self._height.setAccessibleName("Render height")
        for control, value in ((self._width, 640), (self._height, 360)):
            control.setRange(1, 2048)
            control.setKeyboardTracking(False)
            control.setFixedWidth(88)
            control.setValue(value)
            control.valueChanged.connect(self._set_resolution)
        controls = QtWidgets.QHBoxLayout()
        controls.setSpacing(4)
        controls.addWidget(QtWidgets.QLabel("AOV"))
        controls.addWidget(self._aov)
        controls.addWidget(QtWidgets.QLabel("Channel"))
        controls.addWidget(self._channel)
        controls.addWidget(QtWidgets.QLabel("Zoom"))
        controls.addWidget(self._zoom)
        controls.addStretch()
        controls.addWidget(QtWidgets.QLabel("Resolution"))
        controls.addWidget(self._width)
        controls.addWidget(QtWidgets.QLabel("×"))
        controls.addWidget(self._height)
        self._status = QtWidgets.QStatusBar()
        self._status.setObjectName("renderManPreviewStatus")
        self._status.setStyleSheet("QStatusBar#renderManPreviewStatus::item { border: none; }")
        self._save = QtWidgets.QPushButton("Save EXR")
        self._save.setObjectName("renderManSaveExr")
        self._save.setToolTip("Save the scene-linear Beauty framebuffer as full-float OpenEXR.")
        self._save.clicked.connect(self._save_exr)
        self._status.addPermanentWidget(self._save)
        properties = QtWidgets.QPushButton("Attributes")
        properties.setObjectName("renderManPropertiesButton")
        properties.clicked.connect(self._show_properties)
        self._status.addPermanentWidget(properties)
        build = QtWidgets.QToolButton()
        build.setObjectName("renderManPreviewBuild")
        build.setText("Runtime")
        build.setAccessibleName("RenderMan runtime details")
        usd_version = ".".join(map(str, runtime["usd_version"]))
        details = (
            f'Stageviz {runtime["configuration"]} • {runtime["runtime"]}\n'
            f'OpenUSD {usd_version} • Qt {runtime["qt_version"]}\n'
            f'Render delegate: {plugin["id"]}\n'
            f'Delegate library: {plugin["library_path"]}\n'
            f'RenderMan installation: {renderman_root}'
        )
        build.setToolTip(details)
        build.clicked.connect(lambda: QtWidgets.QMessageBox.information(self, "RenderMan Runtime", details))
        self._status.addPermanentWidget(build)
        self._set_resolution()

        layout = QtWidgets.QVBoxLayout(self)
        layout.setContentsMargins(4, 4, 4, 4)
        layout.setSpacing(4)
        layout.addLayout(controls)
        layout.addWidget(self._surface, 1)
        layout.addWidget(self._status)
        self._surface.installEventFilter(self)
        self._surface.viewport().installEventFilter(self)
        self._image.installEventFilter(self)
        self._surface.setFocus()

        self._timer = QtCore.QTimer(self)
        self._timer.setInterval(125)
        self._timer.timeout.connect(self._render)
        self._timer.start()

    def _set_resolution(self):
        self._save.setEnabled(False)
        self._render_started = None
        self._ready_pixels = None
        self._status.showMessage(" Rendering...")
        self._image.clear()
        self._resize_surface()

    @staticmethod
    def _set_choices(combo, values):
        labels = {
            "color": "Beauty", "depth": "Depth", "primId": "Prim ID", "normal": "Normal",
            "Neye": "Eye Normal", "primvars:st": "UV (st)", "value": "Value",
        }
        if [combo.itemData(index) for index in range(combo.count())] == values:
            return
        selected = combo.currentData()
        with QtCore.QSignalBlocker(combo):
            combo.clear()
            for value in values:
                combo.addItem(labels.get(value, value.upper()), value)
            combo.setCurrentIndex(max(0, combo.findData(selected)))

    def _set_zoom(self):
        policy = QtCore.Qt.ScrollBarPolicy.ScrollBarAsNeeded
        if self._zoom.currentData() is None:
            policy = QtCore.Qt.ScrollBarPolicy.ScrollBarAlwaysOff
        self._surface.setHorizontalScrollBarPolicy(policy)
        self._surface.setVerticalScrollBarPolicy(policy)
        self._resize_surface()

    def _resize_surface(self):
        pixmap = self._image.pixmap()
        resolution = (pixmap.size() if pixmap and not pixmap.isNull()
                      else QtCore.QSize(self._width.value(), self._height.value()))
        percent = self._zoom.currentData()
        if percent is None:
            size = resolution.scaled(self._surface.viewport().size(), QtCore.Qt.AspectRatioMode.KeepAspectRatio)
        else:
            size = resolution * (percent / 100)
        self._image.setFixedSize(size.expandedTo(QtCore.QSize(1, 1)))

    def _select_zoom(self, percent):
        index = self._zoom.findData(percent)
        if index < 0:
            with QtCore.QSignalBlocker(self._zoom):
                if self._zoom.count() > len(self._zoom_levels) + 1:
                    self._zoom.removeItem(self._zoom.count() - 1)
                self._zoom.addItem(f"{percent:g}%", percent)
            index = self._zoom.count() - 1
        self._zoom.setCurrentIndex(index)

    def _zoom_image(self, percent, position, destination=None):
        anchor = self._image.mapFromGlobal(position)
        u = min(1.0, max(0.0, anchor.x() / self._image.width()))
        v = min(1.0, max(0.0, anchor.y() / self._image.height()))
        self._select_zoom(percent)
        if destination is None:
            viewport = self._surface.viewport()
            destination = viewport.mapToGlobal(viewport.rect().center())
        anchor = QtCore.QPoint(round(u * self._image.width()), round(v * self._image.height()))
        offset = self._image.mapToGlobal(anchor) - destination
        for bar, distance in ((self._surface.horizontalScrollBar(), offset.x()),
                              (self._surface.verticalScrollBar(), offset.y())):
            bar.setValue(bar.value() + distance)

    def _zoom_at(self, position, zoom_in):
        scale = self._zoom.currentData()
        if scale is None:
            scale = 100 * self._image.width() / self._width.value()
        if zoom_in:
            target = next((level for level in self._zoom_levels if level > scale), scale)
        else:
            target = next((level for level in reversed(self._zoom_levels) if level < scale), scale)
        if target != scale:
            self._zoom_image(target, position, position)

    def _visible_image_rect(self):
        viewport = self._surface.viewport()
        image_rect = QtCore.QRect(self._image.mapTo(viewport, QtCore.QPoint()), self._image.size())
        return image_rect.intersected(viewport.rect())

    def _selection_rect(self, position):
        local = self._surface.viewport().mapFromGlobal(position)
        return QtCore.QRect(self._selection_origin, local).normalized().intersected(self._visible_image_rect())

    def _zoom_selection(self, rect):
        if rect.width() < 6 or rect.height() < 6:
            return
        viewport = self._surface.viewport()
        # Reserve space for scrollbars that can appear when leaving Fit.
        width = viewport.width()
        height = viewport.height()
        if not self._surface.verticalScrollBar().isVisible():
            width -= self._surface.verticalScrollBar().sizeHint().width()
        if not self._surface.horizontalScrollBar().isVisible():
            height -= self._surface.horizontalScrollBar().sizeHint().height()
        scale = 100 * self._image.width() / self._width.value()
        percent = min(self._zoom_levels[-1], int(scale * min(width / rect.width(), height / rect.height())))
        if percent > scale:
            self._zoom_image(percent, viewport.mapToGlobal(rect.center()))

    def eventFilter(self, watched, event):
        event_type = event.type()
        types = QtCore.QEvent.Type
        buttons = QtCore.Qt.MouseButton
        if event_type in (types.ShortcutOverride, types.KeyPress):
            if event.key() == QtCore.Qt.Key.Key_A and event.modifiers() == QtCore.Qt.KeyboardModifier.NoModifier:
                # The tool window shares its owner window's Frame All shortcut.
                event.accept()
                if event_type == types.KeyPress:
                    self._zoom.setCurrentText("Fit")
                return True
        if watched == self._surface.viewport() and event_type == types.Resize and self._zoom.currentData() is None:
            self._resize_surface()
        elif event_type == types.MouseButtonPress and event.button() == buttons.LeftButton:
            viewport = self._surface.viewport()
            origin = viewport.mapFromGlobal(event.globalPosition().toPoint())
            if self._pan_position is None and self._visible_image_rect().contains(origin):
                self._surface.setFocus(QtCore.Qt.FocusReason.MouseFocusReason)
                self._selection_origin = origin
                self._selection.setGeometry(QtCore.QRect(origin, QtCore.QSize()))
                self._selection.show()
                watched.grabMouse()
                return True
        elif event_type == types.MouseButtonPress and event.button() == buttons.MiddleButton:
            if self._selection_origin is None and (
                self._surface.horizontalScrollBar().maximum() or self._surface.verticalScrollBar().maximum()
            ):
                self._surface.setFocus(QtCore.Qt.FocusReason.MouseFocusReason)
                self._pan_position = event.globalPosition().toPoint()
                watched.grabMouse(QtGui.QCursor(QtCore.Qt.CursorShape.ClosedHandCursor))
                return True
        elif event_type == types.MouseMove and self._selection_origin is not None:
            self._selection.setGeometry(self._selection_rect(event.globalPosition().toPoint()))
            return True
        elif event_type == types.MouseMove and self._pan_position is not None:
            position = event.globalPosition().toPoint()
            delta = position - self._pan_position
            self._pan_position = position
            for bar, offset in ((self._surface.horizontalScrollBar(), delta.x()),
                                (self._surface.verticalScrollBar(), delta.y())):
                bar.setValue(bar.value() - offset)
            return True
        elif event_type == types.MouseButtonRelease and event.button() == buttons.LeftButton:
            if self._selection_origin is not None:
                rect = self._selection_rect(event.globalPosition().toPoint())
                self._selection_origin = None
                self._selection.hide()
                watched.releaseMouse()
                self._zoom_selection(rect)
                return True
        elif event_type == types.MouseButtonRelease and event.button() == buttons.MiddleButton:
            if self._pan_position is not None:
                self._pan_position = None
                watched.releaseMouse()
                return True
        elif event_type == types.UngrabMouse:
            self._pan_position = None
            self._selection_origin = None
            self._selection.hide()
        elif event_type == types.Wheel:
            delta = event.angleDelta().y() or event.pixelDelta().y()
            if delta:
                if self._selection_origin is None and self._pan_position is None:
                    self._surface.setFocus(QtCore.Qt.FocusReason.MouseFocusReason)
                    self._zoom_at(event.globalPosition().toPoint(), delta > 0)
                return True
        return super().eventFilter(watched, event)

    def _render(self):
        if not self.isVisible() or self.isMinimized():
            return
        started = perf_counter()
        try:
            if self._renderer is None:
                if sys.platform == "win32":
                    for directory in (self._renderman_root / "bin", self._renderman_root / "lib"):
                        if directory.is_dir():
                            self._dll_directories.append(os.add_dll_directory(str(directory)))
                _discover_renderman_shaders()
                self._renderer = stageviz.HydraRenderer(self._renderer_id)

            session = stageviz.session()
            if session.primsUpdate() != stageviz.PrimsImmediate:
                self._save.setEnabled(False)
                return
            stage = session.stage()
            if self._camera_path:
                if not stage or not UsdGeom.Camera(stage.GetPrimAtPath(self._camera_path)):
                    self._camera_path = None
            camera_path = self._camera_path or ""
            if self._settings_path:
                settings = UsdRender.Settings(stage.GetPrimAtPath(self._settings_path)) if stage else None
                if settings:
                    resolution = settings.GetResolutionAttr().Get()
                    # Preserve the authored aspect ratio within the IPR buffer limit.
                    if resolution and min(resolution) > 0:
                        scale = min(1.0, 2048 / max(resolution))
                        for control, value in zip((self._width, self._height), resolution):
                            control.setValue(max(1, round(value * scale)))
                    targets = settings.GetCameraRel().GetForwardedTargets()
                    if self._camera_path is None and targets and UsdGeom.Camera(stage.GetPrimAtPath(targets[0])):
                        camera_path = str(targets[0])
                else:
                    self._set_render_settings("")
            frame = self._renderer.render_frame(self._width.value(), self._height.value(), True, self._aov.currentData(),
                                                self._channel.currentData(), camera_path, self._settings_path)
            self._save.setEnabled(frame is not None and self._aov.currentData() == "color")
            self._set_choices(self._aov, self._renderer.available_aovs())
            if frame is None:
                self._ready_pixels = None
                self._image.clear()
                self._status.showMessage(" Waiting for a stage or render frame...")
                return
            self._set_choices(self._channel, self._renderer.available_channels())
            width, height, pixels, converged = frame
            image = QtGui.QImage(pixels, width, height, width * 4, QtGui.QImage.Format.Format_RGB32)
            previous = self._image.pixmap()
            self._image.setPixmap(QtGui.QPixmap.fromImage(image))
            if previous is None or previous.size() != image.size():
                self._resize_surface()
            if not converged:
                if self._render_started is None:
                    self._render_started = started
                self._status.showMessage(" Rendering...")
                return
            if self._render_started is not None or pixels != self._ready_pixels:
                elapsed = (perf_counter() - (self._render_started or started)) * 1000
                self._status.showMessage(f" Render finished in {elapsed:.0f} ms")
                self._ready_pixels = pixels
                self._render_started = None
        except Exception as error:
            traceback.print_exc()
            self._save.setEnabled(False)
            self._status.showMessage(f" Error: {error}")
            self._timer.stop()

    def _set_camera(self, path):
        self._camera_path = path
        self._set_resolution()

    def _set_render_settings(self, path):
        self._settings_path = path
        if path and self._camera_path == "":
            self._camera_path = None
        self._width.setEnabled(not path)
        self._height.setEnabled(not path)
        self._set_resolution()

    def _show_properties(self):
        if self._properties_dialog is None:
            self._properties_dialog = RenderManProperties(self)
        self._properties_dialog.show()
        self._properties_dialog.raise_()

    def _save_exr(self):
        if not self._save.isEnabled() or self._renderer is None:
            return
        self._timer.stop()
        try:
            filename, _ = QtWidgets.QFileDialog.getSaveFileName(self, "Save Linear Beauty", "beauty.exr", "OpenEXR (*.exr)")
            if filename:
                if not filename.lower().endswith(".exr"):
                    filename += ".exr"
                self._renderer.save_linear_exr(filename)
        except (RuntimeError, ValueError) as error:
            QtWidgets.QMessageBox.warning(self, "Save OpenEXR", str(error))
        finally:
            self._timer.start()

    def closeEvent(self, event):
        self._timer.stop()
        if self._renderer is not None:
            self._renderer.close()
            self._renderer = None
        for directory in self._dll_directories:
            directory.close()
        self._dll_directories.clear()
        super().closeEvent(event)


def show_renderman_preview():
    for window in QtWidgets.QApplication.topLevelWidgets():
        if window.objectName() == "stagevizRenderManPreview":
            window.showNormal()
            window.raise_()
            window.activateWindow()
            return window
    parent = stageviz.application().window()
    runtime = stageviz.HydraRenderer.runtime_info()
    if sys.platform == "win32" and runtime["runtime"] != "MSVC /MD":
        QtWidgets.QMessageBox.warning(
            parent, "RenderMan IPR",
            f'RenderMan requires the Windows Release runtime. This build uses {runtime["runtime"]}.\n'
            "Use build_app.bat release-debug to debug IPR with Release dependencies."
        )
        return None
    registered = {plugin["id"]: plugin for plugin in stageviz.HydraRenderer.available_renderers()}
    plugin = registered.get("HdPrmanLoaderRendererPlugin") or registered.get("HdPrmanRendererPlugin")
    if plugin is None:
        QtWidgets.QMessageBox.warning(
            parent, "RenderMan IPR", "Register hdPrman built for Stageviz's OpenUSD to open a RenderMan RIS preview."
        )
        return None

    root = _renderman_root(parent)
    if root is None:
        return None
    _configure_renderman(root, Path(plugin["library_path"]).parent)
    window = RenderManPreview(parent, plugin, root, runtime)
    window.show()
    return window


_stageviz_renderman_preview = show_renderman_preview()
