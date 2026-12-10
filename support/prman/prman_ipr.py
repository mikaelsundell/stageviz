# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 - present Mikael Sundell

"""Drag this script onto the Stageviz Python shelf to open a RenderMan RIS preview."""

import os
from pathlib import Path
import sys
from time import perf_counter
import traceback

import stageviz
from pxr import Sdr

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
    def __init__(self, parent, renderer_id, renderman_root):
        super().__init__(parent, QtCore.Qt.WindowType.Tool)
        self.setAttribute(QtCore.Qt.WidgetAttribute.WA_DeleteOnClose)
        self.setObjectName("stagevizRenderManPreview")
        self.setWindowTitle("RenderMan IPR")
        self.resize(800, 500)
        self._renderer_id = renderer_id
        self._renderman_root = renderman_root
        self._renderer = None
        self._dll_directories = []
        self._render_started = None
        self._ready_pixels = None

        self._image = _RenderSurface()
        self._image.setObjectName("renderManPreviewImage")
        self._image.setAlignment(QtCore.Qt.AlignmentFlag.AlignCenter)
        self._image.setStyleSheet("background-color: black;")
        self._surface = QtWidgets.QScrollArea()
        self._surface.setObjectName("renderManPreviewSurface")
        self._surface.setAlignment(QtCore.Qt.AlignmentFlag.AlignCenter)
        self._surface.setWidget(self._image)
        ui = stageviz.ui()
        background = QtGui.QColor(*ui.color(stageviz.UI.ColorRole.Render)).name()
        border = QtGui.QColor(*ui.color(stageviz.UI.ColorRole.BorderAlt)).name()
        self._surface.setStyleSheet(
            "QScrollArea#renderManPreviewSurface { "
            f"background-color: {background}; border: 1px solid {border}; }}"
        )

        self._zoom = QtWidgets.QComboBox()
        self._zoom.setObjectName("renderManPreviewZoom")
        self._zoom.setAccessibleName("Preview zoom")
        self._zoom.addItem("Fit")
        for percent in (25, 50, 75, 100, 125, 150, 200):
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
        controls.addWidget(QtWidgets.QLabel("Zoom"))
        controls.addWidget(self._zoom)
        controls.addStretch()
        controls.addWidget(QtWidgets.QLabel("Resolution"))
        controls.addWidget(self._width)
        controls.addWidget(QtWidgets.QLabel("×"))
        controls.addWidget(self._height)
        self._status = QtWidgets.QStatusBar()
        self._status.setObjectName("renderManPreviewStatus")
        self._timing = QtWidgets.QLabel()
        self._timing.setObjectName("renderManPreviewTime")
        self._status.addPermanentWidget(self._timing, 0)
        self._set_resolution()

        layout = QtWidgets.QVBoxLayout(self)
        layout.setContentsMargins(4, 4, 4, 4)
        layout.setSpacing(4)
        layout.addLayout(controls)
        layout.addWidget(self._surface, 1)
        layout.addWidget(self._status)
        self._surface.viewport().installEventFilter(self)

        self._timer = QtCore.QTimer(self)
        self._timer.setInterval(125)
        self._timer.timeout.connect(self._render)
        self._timer.start()

    def _set_resolution(self):
        self._render_started = None
        self._ready_pixels = None
        self._timing.clear()
        self._status.showMessage(" Rendering...")
        self._image.clear()
        self._resize_surface()

    def _set_zoom(self):
        policy = QtCore.Qt.ScrollBarPolicy.ScrollBarAsNeeded
        if self._zoom.currentData() is None:
            policy = QtCore.Qt.ScrollBarPolicy.ScrollBarAlwaysOff
        self._surface.setHorizontalScrollBarPolicy(policy)
        self._surface.setVerticalScrollBarPolicy(policy)
        self._resize_surface()

    def _resize_surface(self):
        resolution = QtCore.QSize(self._width.value(), self._height.value())
        percent = self._zoom.currentData()
        if percent is None:
            size = resolution.scaled(self._surface.viewport().size(), QtCore.Qt.AspectRatioMode.KeepAspectRatio)
        else:
            size = resolution * (percent / 100)
        self._image.setFixedSize(size.expandedTo(QtCore.QSize(1, 1)))

    def eventFilter(self, watched, event):
        if event.type() == QtCore.QEvent.Type.Resize and self._zoom.currentData() is None:
            self._resize_surface()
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

            frame = self._renderer.render_frame(self._width.value(), self._height.value(), True)
            if frame is None:
                self._image.clear()
                self._status.showMessage(" Waiting for a stage or render frame...")
                return
            width, height, pixels, converged = frame
            image = QtGui.QImage(pixels, width, height, width * 4, QtGui.QImage.Format.Format_RGB32)
            self._image.setPixmap(QtGui.QPixmap.fromImage(image))
            if not converged:
                if self._render_started is None:
                    self._render_started = started
                self._status.showMessage(" Rendering...")
                return
            if self._render_started is not None or pixels != self._ready_pixels:
                elapsed = (perf_counter() - (self._render_started or started)) * 1000
                self._timing.setText(f"Render finished in {elapsed:.0f} ms")
                self._ready_pixels = pixels
                self._render_started = None
            self._status.showMessage(" Ready")
        except Exception as error:
            traceback.print_exc()
            self._status.showMessage(f" Error: {error}")
            self._timer.stop()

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
    window = RenderManPreview(parent, plugin["id"], root)
    window.show()
    return window


_stageviz_renderman_preview = show_renderman_preview()
