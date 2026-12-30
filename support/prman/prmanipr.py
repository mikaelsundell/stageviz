# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 - present Mikael Sundell

"""Drag this script onto the Stageviz Python shelf to open a RenderMan preview."""

import os
from pathlib import Path
import re
import shutil
import sys
from tempfile import TemporaryDirectory
from time import perf_counter
import traceback

import stageviz
from pxr import Gf, Sdf, Sdr, Usd, UsdGeom, UsdRender

try:
    from PySide6 import QtCore, QtGui, QtWidgets
except ImportError:
    from PyQt6 import QtCore, QtGui, QtWidgets


def _format_duration(seconds):
    minutes, centiseconds = divmod(round(seconds * 100), 6000)
    remainder = f"{centiseconds / 100:.2f} s"
    return f"{minutes} min {remainder}" if minutes else remainder


def _renderman_version(root):
    try:
        header = (root / "include" / "prmanapi.h").read_text(encoding="ascii", errors="replace")
    except OSError:
        return None
    parts = [re.search(rf"^#define\s+_PRMANAPI_VERSION_{part}_\s+(\d+)", header, re.MULTILINE)
             for part in ("MAJOR", "MINOR")]
    return ".".join(part[1] for part in parts) if all(parts) else None


def _runtime_page(details, runtime):
    page = QtWidgets.QWidget()
    layout = QtWidgets.QVBoxLayout(page)
    preference = None
    if runtime.get("packaged_renderman"):
        form = QtWidgets.QFormLayout()
        preference = QtWidgets.QComboBox()
        preference.setObjectName("renderManVersionPreference")
        for label, value in (("Auto (prefer 28.0)", "auto"), ("28.0", "28.0"), ("27.3", "27.3")):
            preference.addItem(label, value)
        preference.setCurrentIndex(preference.findData(runtime["renderman_preference"]))
        form.addRow("Preferred version", preference)
        layout.addLayout(form)
        restart = QtWidgets.QLabel()
        restart.setObjectName("renderManRestartNotice")
        restart.setWordWrap(True)
        layout.addWidget(restart)

        def update_notice():
            pending = preference.currentData()
            if pending == runtime["renderman_startup_preference"]:
                message = ""
            elif pending == "auto":
                message = "Restart Stageviz to select the RenderMan version automatically."
            else:
                message = f"Restart Stageviz to apply the RenderMan {pending} preference."
            restart.setText(message)
            restart.setVisible(bool(message))

        preference.currentIndexChanged.connect(update_notice)
        update_notice()

    def save_preference():
        if preference is not None:
            stageviz.HydraRenderer.set_renderman_preference(preference.currentData())

    text = QtWidgets.QPlainTextEdit(details)
    text.setObjectName("renderManRuntimeDetails")
    text.setAccessibleName("RenderMan runtime details")
    text.setReadOnly(True)
    text.setTabChangesFocus(True)
    layout.addWidget(text)
    return page, save_preference


def _show_unavailable_runtime(parent, runtime):
    dialog = QtWidgets.QDialog(parent)
    dialog.setObjectName("renderManSettings")
    dialog.setWindowTitle("Prman IPR Settings")
    dialog.resize(510, 300)
    layout = QtWidgets.QVBoxLayout(dialog)
    preferred = runtime["renderman_startup_preference"]
    details = ("No matching RenderMan Pro Server installation was found for a packaged delegate."
               if preferred == "auto" else
               f"RenderMan Pro Server {preferred} or its matching delegate is unavailable.")
    page, save_preference = _runtime_page(details, runtime)
    tabs = QtWidgets.QTabWidget()
    tabs.setObjectName("renderManSettingsTabs")
    tabs.addTab(page, "Runtime")
    layout.addWidget(tabs)
    buttons = QtWidgets.QDialogButtonBox(QtWidgets.QDialogButtonBox.StandardButton.Ok
                                         | QtWidgets.QDialogButtonBox.StandardButton.Cancel)
    buttons.accepted.connect(dialog.accept)
    buttons.rejected.connect(dialog.reject)
    layout.addWidget(buttons)
    if dialog.exec() == QtWidgets.QDialog.DialogCode.Accepted:
        save_preference()
    dialog.deleteLater()


def _renderman_root(parent, plugin_dir):
    executable = "prman.exe" if sys.platform == "win32" else "prman"
    marker = plugin_dir / "stageviz-renderman-version.txt"
    version = marker.read_text(encoding="ascii").strip() if marker.is_file() else None

    def matches(root):
        return (root / "bin" / executable).is_file() and (
            not version or ((root / "lib" / "libprman.dll").is_file() and _renderman_version(root) == version)
        )

    start = Path.home()
    candidates = [os.environ.get("RENDERMAN_LOCATION"), os.environ.get("RMANTREE")]
    if sys.platform == "win32" and os.environ.get("ProgramFiles"):
        pixar = Path(os.environ["ProgramFiles"]) / "Pixar"
        if pixar.is_dir():
            start = pixar
        candidates.extend(pixar / f"RenderManProServer-{release}" for release in ([version] if version else ["28.0", "27.3"]))
    for candidate in filter(None, candidates):
        root = Path(candidate).expanduser().resolve()
        if matches(root):
            return root

    product = f"RenderMan Pro Server {version}" if version else "RenderMan Pro Server"
    while True:
        selected = QtWidgets.QFileDialog.getExistingDirectory(
            parent, f"Select {product} Installation", str(start)
        )
        if not selected:
            return None
        root = Path(selected).resolve()
        if matches(root):
            return root
        QtWidgets.QMessageBox.warning(
            parent, "RenderMan Installation", f"Select the {product} folder containing bin/{executable}."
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
        paths = (*(directory.as_posix() for directory in directories), *filter(None, existing))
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


def _output_snapshot(stage, settings_path, camera_path, output, aovs, variance, deep=False, precision="float",
                     compression="zips", authored_product=""):
    snapshot = Usd.Stage.Open(stage.Flatten())
    settings = UsdRender.Settings.Get(snapshot, settings_path)
    settings.CreateCameraRel().SetTargets([camera_path])
    if authored_product:
        product = UsdRender.Product.Get(snapshot, authored_product)
        product.CreateProductNameAttr(str(output))
        product.CreateCameraRel().SetTargets([camera_path])
        settings.CreateProductsRel().SetTargets([product.GetPath()])
        return snapshot
    product_path = settings.GetPath().AppendChild("StagevizOutput")
    while snapshot.GetPrimAtPath(product_path):
        product_path = product_path.GetParentPath().AppendChild(product_path.name + "_")
    product = UsdRender.Product.Define(snapshot, product_path)
    product.CreateProductNameAttr(str(output))
    product.CreateProductTypeAttr("deepRaster" if deep else "raster")
    product_prim = product.GetPrim()
    product_prim.CreateAttribute("ri:displayDriver:type" if deep else "ri:displayDriver:exrpixeltype",
                                 Sdf.ValueTypeNames.Token).Set(precision)
    product_prim.CreateAttribute("ri:displayDriver:compression", Sdf.ValueTypeNames.Token).Set(compression)
    settings.CreateProductsRel().SetTargets([product.GetPath()])
    channels = {"Ci": ("color3f", "raw", "Ci", False), "a": ("float", "raw", "a", False)}
    channels.update(aovs)
    if variance:
        channels["sampleCount"] = ("float", "raw", "sampleCount", False)
        channels["mse"] = ("color3f", "raw", "Ci", True)
        for name, kind, expression in (
            ("albedo", "color3f", "nothruput;noinfinitecheck;noclamp;unoccluded;overwrite;C<.S'passthru'>*((U2L)|O)"),
            ("diffuse", "color3f", "C(D[DS]*[LO])|[LO]"),
            ("specular", "color3f", "CS[DS]*[LO]"),
            ("normal", "normal3f", "nothruput;noinfinitecheck;noclamp;unoccluded;overwrite;CU6L"),
        ):
            channels[name] = (kind, "lpe", expression, False)
            channels[f"{name}_mse"] = (kind, "lpe", expression, True)
    paths = []
    for name, (kind, source_type, source, mse) in channels.items():
        variable = UsdRender.Var.Define(snapshot, product_path.AppendChild(name))
        variable.CreateDataTypeAttr(kind)
        variable.CreateSourceTypeAttr(source_type)
        variable.CreateSourceNameAttr(source)
        if mse:
            variable.GetPrim().CreateAttribute("ri:displayChannel:statistics", Sdf.ValueTypeNames.String).Set("mse")
        paths.append(variable.GetPath())
    product.CreateOrderedVarsRel().SetTargets(paths)
    return snapshot


class _RenderSurface(QtWidgets.QLabel):
    aspect = None
    letterbox = True

    def paintEvent(self, event):
        pixmap = self.pixmap()
        if pixmap is None or pixmap.isNull():
            super().paintEvent(event)
            return
        painter = QtGui.QPainter(self)
        painter.setRenderHint(QtGui.QPainter.RenderHint.SmoothPixmapTransform)
        painter.drawPixmap(self.rect(), pixmap)
        if not self.aspect:
            return
        image = QtCore.QRectF(self.rect())
        width = min(image.width(), image.height() * self.aspect)
        height = width / self.aspect
        frame = QtCore.QRectF(0, 0, width, height)
        frame.moveCenter(image.center())
        if self.letterbox:
            shade = QtGui.QPainterPath()
            shade.addRect(image)
            shade.addRect(frame)
            painter.fillPath(shade, QtGui.QColor(0, 0, 0, 140))
        guide = QtGui.QColor(*stageviz.ui().color(stageviz.UI.ColorRole.Guide))
        painter.setPen(QtGui.QPen(guide, 1.0))
        painter.drawRect(frame.adjusted(1, 1, -1, -1))


class _PreviewControls(QtWidgets.QWidget):
    def __init__(self):
        super().__init__()
        self.setObjectName("renderManPreviewControls")
        self._labels = []
        self.setStyleSheet(
            "QComboBox { padding-left: 5px; padding-right: 17px; }"
            "QComboBox::drop-down { width: 14px; }"
            "QSpinBox { padding-left: 5px; padding-right: 16px; }"
        )
        layout = QtWidgets.QHBoxLayout(self)
        layout.setSizeConstraint(QtWidgets.QLayout.SizeConstraint.SetNoConstraint)
        layout.setContentsMargins(2, 0, 0, 0)
        layout.setSpacing(4)

    def add_control(self, control, title=None, compact_text=None):
        if title:
            label = QtWidgets.QLabel(title)
            label.setBuddy(control)
            self._labels.append(label)
            self.layout().addWidget(label)
        self.layout().addWidget(control)
        if compact_text:
            control.ensurePolished()
            control.setMinimumWidth(control.fontMetrics().horizontalAdvance(compact_text) + 38)

    def _required_width(self, show_labels):
        layout = self.layout()
        widgets = [layout.itemAt(i).widget() for i in range(layout.count())]
        widths = [widget.minimumWidth() or widget.minimumSizeHint().width()
                  for widget in widgets if widget and (show_labels or widget not in self._labels)]
        margins = layout.contentsMargins()
        return margins.left() + margins.right() + sum(widths) + layout.spacing() * (len(widths) - 1)

    def minimumSizeHint(self):
        return QtCore.QSize(self._required_width(False), super().minimumSizeHint().height())

    def resizeEvent(self, event):
        super().resizeEvent(event)
        show_labels = event.size().width() >= self._required_width(True)
        for label in self._labels:
            label.setVisible(show_labels)


class _PreviewScrollArea(QtWidgets.QScrollArea):
    def __init__(self, image):
        super().__init__()
        self.background_brush = QtGui.QBrush()
        self._image = image
        self._pan = QtCore.QPoint()
        self._canvas = QtWidgets.QWidget()
        self._image.setParent(self._canvas)
        self.setWidget(self._canvas)
        self._canvas.setAutoFillBackground(False)
        self._canvas.installEventFilter(self)
        self.setWidgetResizable(True)

    def eventFilter(self, watched, event):
        if watched == self._canvas:
            if event.type() == QtCore.QEvent.Type.Resize:
                self._position_image()
            elif event.type() == QtCore.QEvent.Type.Paint:
                painter = QtGui.QPainter(self._canvas)
                painter.setBrushOrigin(-self._canvas.pos())
                painter.fillRect(event.rect(), self.background_brush)
                return True
        return super().eventFilter(watched, event)

    def resize_image(self, size):
        self._image.setFixedSize(size)
        self._canvas.setMinimumSize(size)
        self._position_image()

    def reset_pan(self):
        self._pan = QtCore.QPoint()
        self._position_image()

    def pan(self, delta):
        horizontal, vertical = self.horizontalScrollBar(), self.verticalScrollBar()
        horizontal.setValue(horizontal.value() - delta.x())
        vertical.setValue(vertical.value() - delta.y())
        self._pan += QtCore.QPoint(0 if horizontal.maximum() else delta.x(),
                                   0 if vertical.maximum() else delta.y())
        self._position_image()

    def _position_image(self):
        def place(canvas_size, viewport_size, image_size, offset):
            if image_size > viewport_size:
                return 0, 0
            centered = (canvas_size - image_size) // 2
            # Keep the image center reachable even when panning at Fit.
            origin = min(max(centered + offset, -(image_size // 2)), canvas_size - image_size // 2)
            return origin, origin - centered

        viewport = self.viewport()
        x, dx = place(self._canvas.width(), viewport.width(), self._image.width(), self._pan.x())
        y, dy = place(self._canvas.height(), viewport.height(), self._image.height(), self._pan.y())
        self._pan = QtCore.QPoint(dx, dy)
        self._image.move(x, y)


class RenderManPreview(QtWidgets.QDockWidget):
    _zoom_levels = (25, 50, 75, 100, 125, 150, 200, 300, 400, 800)
    _aspect_ratios = (("1:1", 1.0), ("4:3", 4 / 3), ("16:9", 16 / 9), ("9:16", 9 / 16), ("2.39:1", 2.39))

    def __init__(self, parent, plugins, renderman_root, runtime):
        super().__init__("Prman IPR", parent)
        self.setObjectName("stagevizRenderManPreview")
        self.setAllowedAreas(QtCore.Qt.DockWidgetArea.LeftDockWidgetArea | QtCore.Qt.DockWidgetArea.RightDockWidgetArea)
        self._plugins = plugins
        self._backend = "RIS"
        self._runtime = runtime
        self._resolution_limit = runtime.get("max_preview_dimension", 2048)
        self._renderman_root = renderman_root
        self._renderer = None
        self._dll_directories = []
        self._render_started = None
        self._ready_pixels = None
        self._pan_position = None
        self._selection_origin = None
        self._settings_path = ""
        state = stageviz.session().viewState()
        self._geometry_purposes = [state.showGuides(), state.showProxy(), state.showRender()]
        self._manual_resolution = (640, 360)
        self._samples = (0, 0)
        self._quality = {}
        self._denoise = {}
        self._background = QtGui.QColor(*stageviz.ui().color(stageviz.UI.ColorRole.Render))
        self._render_background = QtGui.QColor(0, 0, 0)
        self._checkerboard = True
        self._render_message = " Ready"
        self._paused = False
        self._pending_refresh = False
        self._picked_pixel = None
        self._pixel_swatch_color = None
        self._zoom_anchor = None
        self._zoom_anchor_timer = QtCore.QTimer(self)
        self._zoom_anchor_timer.setSingleShot(True)
        self._zoom_anchor_timer.timeout.connect(self._apply_zoom_anchor)

        self._image = _RenderSurface()
        self._image.setObjectName("renderManPreviewImage")
        self._image.setAlignment(QtCore.Qt.AlignmentFlag.AlignCenter)
        self._image.setStyleSheet("background-color: black;")
        self._surface = _PreviewScrollArea(self._image)
        self._surface.setObjectName("renderManPreviewSurface")
        self._selection = QtWidgets.QRubberBand(QtWidgets.QRubberBand.Shape.Rectangle, self._surface.viewport())
        self._selection.setAttribute(QtCore.Qt.WidgetAttribute.WA_TransparentForMouseEvents)
        self._surface.setFrameShape(QtWidgets.QFrame.Shape.NoFrame)
        self._update_background()
        self._image.setToolTip("Wheel or left-drag a rectangle to zoom. Middle-drag to pan. A to fit.")

        self._aov = QtWidgets.QComboBox()
        self._aov.setObjectName("renderManPreviewAov")
        self._aov.setAccessibleName("Render output")
        self._aov.setToolTip("AOV: Select the render output.")
        self._aov.setSizeAdjustPolicy(QtWidgets.QComboBox.SizeAdjustPolicy.AdjustToMinimumContentsLengthWithIcon)
        self._aov.setMinimumContentsLength(5)
        self._channel = QtWidgets.QComboBox()
        self._channel.setObjectName("renderManPreviewChannel")
        self._channel.setAccessibleName("Image channel")
        self._channel.setToolTip("Channel: Select the displayed image channel.")
        self._set_choices(self._aov, ["color"])
        self._set_choices(self._channel, ["rgb"])
        self._aov.currentIndexChanged.connect(self._set_resolution)
        self._channel.currentIndexChanged.connect(self._set_resolution)

        self._zoom = QtWidgets.QComboBox()
        self._zoom.setObjectName("renderManPreviewZoom")
        self._zoom.setAccessibleName("Preview zoom")
        self._zoom.setToolTip("Zoom: Choose the image scale.")
        self._zoom.addItem("Fit")
        for percent in self._zoom_levels:
            self._zoom.addItem(f"{percent}%", percent)
        self._zoom.setCurrentText("100%")
        self._zoom.currentIndexChanged.connect(self._set_zoom)

        self._width = QtWidgets.QSpinBox()
        self._width.setObjectName("renderManResolutionWidth")
        self._width.setAccessibleName("Render width")
        self._width.setToolTip("Resolution: Render width in pixels.")
        self._height = QtWidgets.QSpinBox()
        self._height.setObjectName("renderManResolutionHeight")
        self._height.setAccessibleName("Render height")
        self._height.setToolTip("Resolution: Render height in pixels.")
        for control, value in ((self._width, 640), (self._height, 360)):
            control.setRange(1, self._resolution_limit)
            control.setKeyboardTracking(False)
            control.setMaximumWidth(88)
            control.setValue(value)
        self._aspect = QtWidgets.QComboBox()
        self._aspect.setObjectName("renderManPreviewAspect")
        self._aspect.setAccessibleName("Framing aspect ratio")
        self._aspect.setToolTip("Aspect ratio: Preview a centered frame over the current render.")
        self._aspect.addItem("Auto")
        for label, ratio in self._aspect_ratios:
            self._aspect.addItem(label, ratio)
        self._aspect.currentIndexChanged.connect(self._set_framing)
        self._width.valueChanged.connect(self._set_resolution)
        self._height.valueChanged.connect(self._set_resolution)
        controls = _PreviewControls()
        controls.add_control(self._aov, "AOV", "Beauty")
        controls.add_control(self._channel, "Channel", "RGBA")
        controls.add_control(self._zoom, "Zoom", "800%")
        controls.layout().addStretch()
        controls.add_control(self._width, "Resolution", str(self._resolution_limit))
        controls.add_control(QtWidgets.QLabel("×"))
        controls.add_control(self._height, compact_text=str(self._resolution_limit))
        controls.add_control(self._aspect, "Aspect ratio", "2.39:1")
        self._status = QtWidgets.QStatusBar()
        self._status.setObjectName("renderManPreviewStatus")
        self._status.setStyleSheet("QStatusBar#renderManPreviewStatus::item { border: none; }")
        self._pixel_readout = QtWidgets.QWidget()
        readout = QtWidgets.QHBoxLayout(self._pixel_readout)
        readout.setContentsMargins(controls.layout().contentsMargins().left(), 0, 0, 0)
        self._pixel_swatch = QtWidgets.QLabel()
        self._pixel_swatch.setObjectName("renderManPixelSwatch")
        self._pixel_swatch.setFixedSize(16, 16)
        self._pixel_swatch.setFrameShape(QtWidgets.QFrame.Shape.Box)
        self._pixel_swatch.setAlignment(QtCore.Qt.AlignmentFlag.AlignCenter)
        self._pixel_label = QtWidgets.QLabel()
        self._pixel_label.setObjectName("renderManPixelValues")
        self._pixel_label.setTextFormat(QtCore.Qt.TextFormat.PlainText)
        self._pixel_label.setSizePolicy(QtWidgets.QSizePolicy.Policy.Ignored, QtWidgets.QSizePolicy.Policy.Preferred)
        self._pixel_label.setWordWrap(True)
        readout.addWidget(self._pixel_swatch)
        readout.addWidget(self._pixel_label, 1)
        self._pixel_readout.hide()
        tools = QtWidgets.QVBoxLayout()
        tools.setContentsMargins(0, 0, 6, 0)
        self._save = QtWidgets.QToolButton()
        self._save.setObjectName("renderManSaveImage")
        self._save.setAccessibleName("Save image")
        self._save.setIcon(QtGui.QIcon(stageviz.ui().iconPath(stageviz.UI.IconRole.Export)))
        self._save.setToolTip("Save float AOVs or the 8-bit display image.")
        self._save.clicked.connect(self._save_image)
        tools.addWidget(self._save)
        self._pick = QtWidgets.QToolButton()
        self._pick.setObjectName("renderManPickPixel")
        self._pick.setAccessibleName("Sample pixel")
        self._pick.setIcon(QtGui.QIcon(stageviz.ui().iconPath(stageviz.UI.IconRole.Pick)))
        self._pick.setToolTip("Drag to sample a pixel. Right-click to exit.")
        self._pick.setCheckable(True)
        self._pick.toggled.connect(self._set_pixel_picker)
        tools.addWidget(self._pick)
        self._play_icon = QtGui.QIcon(stageviz.ui().iconPath(stageviz.UI.IconRole.Play))
        self._pause_icon = QtGui.QIcon(stageviz.ui().iconPath(stageviz.UI.IconRole.Pause))
        self._pause_action = QtGui.QAction(self._pause_icon, "Pause render", self)
        self._pause_action.setObjectName("renderManPauseAction")
        self._pause_action.setCheckable(True)
        self._pause_action.toggled.connect(self._set_paused)
        playback = QtWidgets.QToolButton()
        playback.setObjectName("renderManPlayback")
        playback.setDefaultAction(self._pause_action)
        tools.addWidget(playback)
        tools.addStretch()
        settings = QtWidgets.QPushButton("Settings")
        settings.setObjectName("renderManSettingsButton")
        settings.clicked.connect(self._show_settings)
        self._purposes = QtWidgets.QToolButton()
        self._purposes.setObjectName("renderManPurposes")
        self._purposes.setToolTip("Purposes")
        self._purposes.setCheckable(True)
        self._purposes.setIcon(QtGui.QIcon(stageviz.ui().iconPath(stageviz.UI.IconRole.Display)))
        self._purposes.setPopupMode(QtWidgets.QToolButton.ToolButtonPopupMode.InstantPopup)
        self._setup_purposes()
        self._settings_warning = QtWidgets.QLabel()
        self._settings_warning.setObjectName("renderManMissingSettings")
        self._settings_warning.setAlignment(QtCore.Qt.AlignmentFlag.AlignCenter)
        self._settings_warning.setTextFormat(QtCore.Qt.TextFormat.PlainText)
        self._settings_warning.setSizePolicy(QtWidgets.QSizePolicy.Policy.Ignored, QtWidgets.QSizePolicy.Policy.Preferred)
        warning_palette = self._settings_warning.palette()
        warning_color = QtGui.QColor(*stageviz.ui().color(stageviz.UI.ColorRole.Error))
        warning_palette.setColor(QtGui.QPalette.ColorRole.WindowText, warning_color)
        self._settings_warning.setPalette(warning_palette)
        self._settings_warning.setStyleSheet(f"QLabel#renderManMissingSettings {{ color: {warning_color.name()}; }}")
        self._settings_warning.hide()
        self._status.addPermanentWidget(self._purposes)
        self._status.addPermanentWidget(settings)
        self._set_resolution()

        panel = QtWidgets.QWidget(self)
        layout = QtWidgets.QHBoxLayout(panel)
        layout.setContentsMargins(4, 4, 4, 4)
        layout.setSpacing(4)
        content = QtWidgets.QVBoxLayout()
        content.setSpacing(4)
        content.addWidget(controls)
        content.addWidget(self._settings_warning)
        content.addWidget(self._surface, 1)
        content.addWidget(self._pixel_readout)
        content.addWidget(self._status)
        layout.addLayout(tools)
        layout.addLayout(content, 1)
        self.setWidget(panel)
        self._surface.installEventFilter(self)
        self._surface.viewport().installEventFilter(self)
        self._surface.widget().installEventFilter(self)
        self._image.installEventFilter(self)
        self._surface.setFocus()

        self._timer = QtCore.QTimer(self)
        self._timer.setInterval(125)
        self._timer.timeout.connect(self._render)
        self._paused_settings_timer = QtCore.QTimer(self)
        self._paused_settings_timer.setInterval(250)
        self._paused_settings_timer.timeout.connect(self._update_settings_warning)
        self._paused_settings_timer.timeout.connect(self._update_purpose_button)
        self.visibilityChanged.connect(self._sync_timer)
        QtWidgets.QApplication.instance().aboutToQuit.connect(self._release_renderer)

    def event(self, event):
        types = QtCore.QEvent.Type
        if event.type() == types.NonClientAreaMouseButtonDblClick and self.isFloating():
            if event.button() == QtCore.Qt.MouseButton.LeftButton:
                if sys.platform != "win32":
                    if self.isMaximized():
                        self.showNormal()
                    else:
                        self.showMaximized()
                event.accept()
                return True
        if event.type() == types.MouseButtonDblClick and not self.isFloating() and self.widget() is not None:
            if event.button() == QtCore.Qt.MouseButton.LeftButton and event.position().y() < self.widget().geometry().top():
                event.accept()
                return True
        return super().event(event)

    def showEvent(self, event):
        super().showEvent(event)
        if self.isFloating():
            window = self.windowHandle()
            if window is not None:
                types = QtCore.Qt.WindowType
                flags = window.flags() | types.WindowMinMaxButtonsHint
                if sys.platform == "win32":
                    # Keep the dock's owner while using a Windows dialog caption.
                    flags = (flags & ~types.WindowType_Mask) | types.Dialog
                window.setFlags(flags)

    def _sync_timer(self):
        if self.isVisible() and not self._paused:
            self._timer.start()
        else:
            self._timer.stop()
        if self.isVisible() and self._paused:
            self._update_settings_warning()
            self._paused_settings_timer.start()
        else:
            self._paused_settings_timer.stop()

    def _dock_at(self, area):
        self.parentWidget().addDockWidget(area, self)
        self.setFloating(False)
        self.show()
        self.raise_()

    def _runtime_details(self):
        plugin = self._plugins[self._backend]
        runtime = self._runtime
        version = runtime.get("renderman_version") or _renderman_version(self._renderman_root)
        usd_version = ".".join(map(str, runtime["usd_version"]))
        return (
            f'Stageviz {runtime["configuration"]} • {runtime["runtime"]}\n'
            f'OpenUSD {usd_version} • Qt {runtime["qt_version"]}\n'
            f'RenderMan Pro Server {version or "version unavailable"}\n'
            f'Renderer: {self._backend}\n'
            f'Render delegate: {plugin["id"]}\n'
            f'Delegate library: {plugin["library_path"]}\n'
            f'RenderMan installation: {self._renderman_root}'
        )

    def _set_backend(self, backend):
        if backend == self._backend or not self._plugins.get(backend):
            return
        self._release_renderer()
        self._backend = backend
        self._set_choices(self._aov, ["color"])
        self._set_choices(self._channel, ["rgb"])
        self._set_resolution()
        self._sync_timer()

    def _set_paused(self, paused):
        if self._renderer is not None:
            self._renderer.set_paused(paused)
        self._paused = paused
        self._pause_action.setIcon(self._play_icon if paused else self._pause_icon)
        self._pause_action.setText("Resume render" if paused else "Pause render")
        self._sync_timer()
        if not paused and self._pending_refresh:
            self._pending_refresh = False
            self._set_resolution()
        elif not self._pick.isChecked():
            self._status.showMessage(" Paused" if paused else self._render_message)

    def _set_dimensions(self, width, height):
        with QtCore.QSignalBlocker(self._width), QtCore.QSignalBlocker(self._height):
            self._width.setValue(width)
            self._height.setValue(height)

    def _set_framing(self):
        self._image.aspect = self._aspect.currentData()
        self._image.update()

    def _update_background(self):
        brush = QtGui.QBrush(self._background)
        if self._checkerboard:
            tile = QtGui.QPixmap(24, 24)
            tile.fill(self._background)
            painter = QtGui.QPainter(tile)
            shade = QtGui.QColor(255, 255, 255, 9) if self._background.lightness() < 128 else QtGui.QColor(0, 0, 0, 9)
            painter.fillRect(0, 0, 12, 12, shade)
            painter.fillRect(12, 12, 12, 12, shade)
            painter.end()
            brush = QtGui.QBrush(tile)
        self._surface.background_brush = brush
        self._surface.widget().update()

    def _set_resolution(self):
        self._save.setEnabled(False)
        if self._paused:
            self._pending_refresh = True
            return
        self._render_started = None
        self._ready_pixels = None
        self._set_render_status(" Rendering...")
        self._image.clear()
        if self._pick.isChecked():
            self._clear_pixel()
        self._resize_surface()

    def _set_render_status(self, message):
        self._render_message = message
        if not self._pick.isChecked() and not self._paused:
            self._status.showMessage(message)

    def _set_pixel_picker(self, enabled):
        if enabled:
            self._status.clearMessage()
            self._pixel_readout.show()
            self._clear_pixel()
            self._image.setCursor(QtCore.Qt.CursorShape.CrossCursor)
        else:
            self._picked_pixel = None
            self._pixel_readout.hide()
            self._image.unsetCursor()
            self._status.showMessage(" Paused" if self._paused else self._render_message)

    def _clear_pixel(self):
        self._picked_pixel = None
        self._pixel_swatch.hide()
        self._pixel_label.setText("Drag over the image to sample a pixel")
        self._pixel_label.setToolTip("")

    def _pick_at(self, global_position):
        position = global_position.toPoint()
        viewport_position = self._surface.viewport().mapFromGlobal(position)
        if not self._visible_image_rect().contains(viewport_position):
            return
        pixmap = self._image.pixmap()
        if not pixmap or pixmap.isNull():
            return
        point = self._image.mapFromGlobal(position)
        self._picked_pixel = (
            point.x() * pixmap.width() // self._image.width(),
            point.y() * pixmap.height() // self._image.height(),
        )
        self._refresh_pixel()

    def _refresh_pixel(self):
        if self._picked_pixel is None or self._renderer is None:
            return
        x, y = self._picked_pixel
        sample = self._renderer.sample_pixel(x, y)
        if sample is None:
            return
        values, display_rgb = sample
        names = ("Value",) if len(values) == 1 else ("R", "G", "B", "A")
        components = "   ".join(f"{name} {value:.6g}" for name, value in zip(names, values))
        source = "Linear" if self._aov.currentData() == "color" else self._aov.currentText()
        display = "   ".join(f"{name} {value}" for name, value in zip("RGB", display_rgb))
        readout = f"{x}, {y}   {source}   {components}   ·   Display   {display}"
        self._pixel_label.setText(readout)
        self._pixel_label.setToolTip(readout)
        if display_rgb != self._pixel_swatch_color:
            swatch = QtGui.QPixmap(14, 14)
            swatch.fill(QtGui.QColor(*display_rgb))
            self._pixel_swatch.setPixmap(swatch)
            self._pixel_swatch_color = display_rgb
        self._pixel_swatch.show()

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
        self._zoom_anchor_timer.stop()
        self._zoom_anchor = None
        self._surface.reset_pan()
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
        self._surface.resize_image(size.expandedTo(QtCore.QSize(1, 1)))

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
        self._zoom_anchor = (u, v, destination)
        self._apply_zoom_anchor()
        # Scrollbars can change the viewport size after the image is resized.
        self._zoom_anchor_timer.start(0)

    def _apply_zoom_anchor(self):
        if self._zoom_anchor is None:
            return
        u, v, destination = self._zoom_anchor
        if destination is None:
            viewport = self._surface.viewport()
            destination = viewport.mapToGlobal(viewport.rect().center())
        anchor = QtCore.QPoint(round(u * self._image.width()), round(v * self._image.height()))
        self._surface.pan(destination - self._image.mapToGlobal(anchor))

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
                    if self._zoom.currentData() is None:
                        self._set_zoom()
                    else:
                        self._zoom.setCurrentText("Fit")
                return True
        if self._pick.isChecked():
            if event_type == types.MouseButtonPress and event.button() == buttons.RightButton:
                self._pick.setChecked(False)
                return True
            if event_type in (types.MouseButtonPress, types.MouseButtonRelease) and event.button() == buttons.LeftButton:
                self._pick_at(event.globalPosition())
                return True
            if event_type == types.MouseMove and event.buttons() & buttons.LeftButton:
                self._pick_at(event.globalPosition())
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
            if self._selection_origin is None and self._pan_position is None:
                self._surface.setFocus(QtCore.Qt.FocusReason.MouseFocusReason)
                self._zoom_anchor_timer.stop()
                self._zoom_anchor = None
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
            self._surface.pan(delta)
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
                if self._selection_origin is None:
                    self._surface.setFocus(QtCore.Qt.FocusReason.MouseFocusReason)
                    self._zoom_at(event.globalPosition().toPoint(), delta > 0)
                return True
        return super().eventFilter(watched, event)

    def _update_settings_warning(self):
        session = stageviz.session()
        if session.primsUpdate() != stageviz.PrimsImmediate:
            return None
        stage = session.stage()
        path = self._settings_path or (stage.GetMetadata("renderSettingsPrimPath") if stage else "")
        settings = (UsdRender.Settings(stage.GetPrimAtPath(path))
                    if stage and path and Sdf.Path.IsValidPathString(path) else None)
        missing_path = path if stage and path and not settings else ""
        self._settings_warning.setText(f"Missing RenderSettings · {missing_path}" if missing_path else "")
        self._settings_warning.setToolTip(f"Missing RenderSettings prim {missing_path}. Preview settings are used."
                                          if missing_path else "")
        self._settings_warning.setVisible(bool(missing_path))
        return settings

    def _render(self):
        if self._paused or not self.isVisible() or self.isMinimized():
            return
        started = perf_counter()
        try:
            if self._renderer is None:
                plugin = self._plugins[self._backend]
                _configure_renderman(self._renderman_root, Path(plugin["library_path"]).parent)
                if sys.platform == "win32":
                    for directory in (self._renderman_root / "bin", self._renderman_root / "lib"):
                        if directory.is_dir():
                            self._dll_directories.append(os.add_dll_directory(str(directory)))
                _discover_renderman_shaders()
                self._renderer = stageviz.HydraRenderer(plugin["id"])

            session = stageviz.session()
            if session.primsUpdate() != stageviz.PrimsImmediate:
                self._save.setEnabled(False)
                if self._render_started is None:
                    self._render_started = started
                self._set_render_status(" Rendering...")
                return
            render_settings_path = self._settings_path
            requested_settings = self._update_settings_warning()
            if self._settings_path:
                if requested_settings:
                    resolution = requested_settings.GetResolutionAttr().Get()
                    # Preserve the authored aspect ratio within the IPR buffer limit.
                    if resolution and min(resolution) > 0:
                        scale = min(1.0, self._resolution_limit / max(resolution))
                        dimensions = tuple(max(1, round(value * scale)) for value in resolution)
                        if dimensions != (self._width.value(), self._height.value()):
                            self._set_dimensions(*dimensions)
                            self._set_resolution()
                else:
                    render_settings_path = ""
                    if (self._width.value(), self._height.value()) != self._manual_resolution:
                        self._set_dimensions(*self._manual_resolution)
                        self._set_resolution()
            quality = {} if render_settings_path else self._quality
            self._renderer.set_renderer_settings({**quality, **self._denoise})
            self._renderer.set_purposes(self._update_purpose_button(), *self._geometry_purposes)
            try:
                frame = self._renderer.render_frame(self._width.value(), self._height.value(), True,
                                                    self._aov.currentData(), self._channel.currentData(), "",
                                                    render_settings_path, *self._samples, True,
                                                    self._render_background.getRgb()[:3])
            except ValueError as error:
                # Stage and preview settings can change while this request is invalid.
                self._save.setEnabled(False)
                self._render_started = None
                self._ready_pixels = None
                self._image.clear()
                if self._pick.isChecked():
                    self._clear_pixel()
                self._set_render_status(f" Error ({self._backend}): {error}")
                return
            self._save.setEnabled(frame is not None)
            self._set_choices(self._aov, self._renderer.available_aovs())
            if frame is None:
                self._ready_pixels = None
                self._image.clear()
                self._set_render_status(" Waiting for a stage or render frame...")
                if self._pick.isChecked():
                    self._clear_pixel()
                return
            self._set_choices(self._channel, self._renderer.available_channels())
            width, height, pixels, converged = frame
            image = QtGui.QImage(pixels, width, height, width * 4, QtGui.QImage.Format.Format_RGB32)
            previous = self._image.pixmap()
            self._image.setPixmap(QtGui.QPixmap.fromImage(image))
            if previous is None or previous.size() != image.size():
                self._resize_surface()
            if self._pick.isChecked():
                self._refresh_pixel()
            if not converged:
                if self._render_started is None:
                    self._render_started = started
                self._set_render_status(" Rendering...")
                return
            if self._render_started is not None or pixels != self._ready_pixels:
                elapsed = perf_counter() - (self._render_started or started)
                self._set_render_status(f" Render finished in {_format_duration(elapsed)}")
                self._ready_pixels = pixels
                self._render_started = None
        except Exception as error:
            traceback.print_exc()
            self._save.setEnabled(False)
            self._set_render_status(f" Error ({self._backend}): {error}")
            self._timer.stop()

    def _set_render_settings(self, path):
        if self._settings_path == path:
            return
        if not self._settings_path:
            self._manual_resolution = (self._width.value(), self._height.value())
        self._settings_path = path
        self._width.setEnabled(not path)
        self._height.setEnabled(not path)
        if not path:
            self._set_dimensions(*self._manual_resolution)
        self._set_resolution()

    def _setup_purposes(self):
        menu = QtWidgets.QMenu(self._purposes)
        menu.setObjectName("renderManPurposesMenu")
        header = menu.addAction("Purposes")
        header.setEnabled(False)
        default = menu.addAction("Default")
        default.setCheckable(True)
        default.setChecked(True)
        default.setEnabled(False)
        for index, title in ((2, "Render"), (1, "Proxy"), (0, "Guide")):
            action = menu.addAction(title)
            action.setObjectName(f"renderManGeometryPurpose_{title.lower()}")
            action.setCheckable(True)
            action.setChecked(self._geometry_purposes[index])
            action.toggled.connect(lambda checked, i=index: self._set_geometry_purpose(i, checked))
        menu.addSeparator()
        menu.addAction("Material purposes").setEnabled(False)
        self._material_purpose_group = QtGui.QActionGroup(menu)
        for title, purpose in (("Default", "default"), ("Preview", "preview"), ("Full", "full")):
            action = QtGui.QAction(title, menu)
            action.setObjectName(f"renderManMaterialPurpose_{purpose}")
            action.setCheckable(True)
            action.setData(purpose)
            self._material_purpose_group.addAction(action)
            menu.addAction(action)
            action.triggered.connect(lambda checked, value=purpose: self._set_material_purpose(value))
        self._purposes.setMenu(menu)
        menu.aboutToShow.connect(self._sync_material_purpose)
        self._sync_material_purpose()

    def _sync_material_purpose(self):
        purpose = self._update_purpose_button()
        for action in self._material_purpose_group.actions():
            action.setChecked(action.data() == purpose)

    def _update_purpose_button(self):
        purpose = stageviz.session().viewState().iprMaterialPurpose()
        self._purposes.setChecked(not all(self._geometry_purposes) or purpose != "full")
        return purpose

    def _set_geometry_purpose(self, index, enabled):
        self._geometry_purposes[index] = enabled
        self._update_purpose_button()
        self._set_resolution()

    def _set_material_purpose(self, purpose):
        state = stageviz.session().viewState()
        if state.iprMaterialPurpose() != purpose:
            state.setIprMaterialPurpose(purpose)
            self._update_purpose_button()
            self._set_resolution()

    def _show_settings(self):
        dialog = QtWidgets.QDialog(self)
        dialog.setObjectName("renderManSettings")
        dialog.setWindowTitle("Prman IPR Settings")
        dialog.resize(510, 570)
        layout = QtWidgets.QVBoxLayout(dialog)
        tabs = QtWidgets.QTabWidget()
        tabs.setObjectName("renderManSettingsTabs")
        options = QtWidgets.QWidget()
        form = QtWidgets.QFormLayout(options)
        scroll = QtWidgets.QScrollArea()
        scroll.setWidgetResizable(True)
        scroll.setWidget(options)
        tabs.addTab(scroll, "Options")
        runtime, save_preference = _runtime_page(self._runtime_details(), stageviz.HydraRenderer.runtime_info())
        tabs.addTab(runtime, "Runtime")
        layout.addWidget(tabs)
        backend = QtWidgets.QComboBox()
        backend.setObjectName("renderManSettingsBackend")
        backend.addItems(("RIS", "XPU"))
        backend.setCurrentText(self._backend)
        if not self._plugins["XPU"]:
            item = backend.model().item(1)
            item.setEnabled(False)
            item.setToolTip("The RenderMan XPU delegate is unavailable on this installation.")
        form.addRow("Renderer", backend)
        source = QtWidgets.QComboBox()
        source.setObjectName("renderManSettingsSource")
        source.addItem("Preview", "")
        session = stageviz.session()
        initial_stage = session.stage() if session.primsUpdate() == stageviz.PrimsImmediate else None
        initial_target = initial_stage.GetEditTarget() if initial_stage else None
        def settings_paths():
            stage = session.stage() if session.primsUpdate() == stageviz.PrimsImmediate else None
            return [str(prim.GetPath()) for prim in stage.Traverse() if prim.IsA(UsdRender.Settings)] if stage else []

        def populate_settings(path):
            with QtCore.QSignalBlocker(source):
                source.clear()
                source.addItem("Preview", "")
                for candidate in settings_paths():
                    source.addItem(candidate, candidate)
                if path and source.findData(path) < 0:
                    source.addItem(f"{path} (missing)", path)
                    source.setItemData(source.count() - 1, QtGui.QBrush(self._settings_warning.palette().color(
                        QtGui.QPalette.ColorRole.WindowText)), QtCore.Qt.ItemDataRole.ForegroundRole)
                source.setCurrentIndex(max(0, source.findData(path)))

        populate_settings(self._settings_path)
        source_row = QtWidgets.QHBoxLayout()
        source_row.addWidget(source, 1)
        new_settings = QtWidgets.QPushButton("New")
        new_settings.setObjectName("renderManNewSettings")
        duplicate_settings = QtWidgets.QPushButton("Duplicate")
        duplicate_settings.setObjectName("renderManDuplicateSettings")
        source_row.addWidget(new_settings)
        source_row.addWidget(duplicate_settings)
        form.addRow("Render settings", source_row)
        minimum, maximum = QtWidgets.QSpinBox(), QtWidgets.QSpinBox()
        for control, name, value in ((minimum, "Minimum", self._samples[0]), (maximum, "Maximum", self._samples[1])):
            control.setObjectName(f"renderMan{name}Samples")
            control.setRange(0, 65536)
            control.setSpecialValueText("Automatic")
            control.setValue(value)
            form.addRow(f"{name} samples", control)

        def update_sampling_controls():
            path = source.currentData()
            stage = session.stage() if session.primsUpdate() == stageviz.PrimsImmediate else None
            settings = UsdRender.Settings(stage.GetPrimAtPath(path)) if stage and path else None
            editable = bool(settings and stage.GetEditTarget().GetLayer().permissionToEdit)
            baseline.clear()
            for control, name, fallback, read, write in settings_controls:
                attr = settings.GetPrim().GetAttribute(name) if settings else None
                value = attr.Get() if attr else fallback
                write(value if value is not None else fallback)
                control.setEnabled(not path or (editable and bool(attr)))
                if attr:
                    baseline[name] = read()
            new_settings.setEnabled(bool(stage))
            duplicate_settings.setEnabled(bool(settings))

        def create_settings(duplicate=False):
            stage = session.stage() if session.primsUpdate() == stageviz.PrimsImmediate else None
            if not stage:
                return
            before = set(settings_paths())
            layer = stage.GetRootLayer().identifier
            if duplicate:
                stageviz.command.copy_paths([source.currentData()])
            else:
                setup = Usd.Stage.CreateInMemory()
                usd_settings = UsdRender.Settings.Define(setup, "/RenderSettings")
                usd_settings.CreateResolutionAttr(Gf.Vec2i(self._width.value(), self._height.value()))
                for name, value in zip(("ri:hider:minsamples", "ri:hider:maxsamples"), self._samples):
                    if value:
                        usd_settings.GetPrim().CreateAttribute(name, Sdf.ValueTypeNames.Int, custom=False).Set(value)
                stageviz.command.merge_stage(setup)
            source.setEnabled(False)
            new_settings.setEnabled(False)
            duplicate_settings.setEnabled(False)
            deadline = perf_counter() + 10

            def finish():
                if session.primsUpdate() != stageviz.PrimsImmediate and perf_counter() < deadline:
                    return
                watcher.stop()
                current = session.stage()
                paths = sorted(set(settings_paths()) - before) if current and current.GetRootLayer().identifier == layer else []
                if len(paths) == 1:
                    populate_settings(paths[0])
                source.setEnabled(True)
                update_sampling_controls()
                watcher.deleteLater()

            watcher = QtCore.QTimer(dialog)
            watcher.timeout.connect(finish)
            watcher.start(25)

        new_settings.clicked.connect(lambda: create_settings())
        duplicate_settings.clicked.connect(lambda: create_settings(True))

        variance = QtWidgets.QDoubleSpinBox()
        variance.setObjectName("renderManNoiseThreshold")
        variance.setDecimals(5)
        variance.setRange(0, 1)
        variance.setSingleStep(.001)
        variance.setSpecialValueText("Automatic")
        variance.setValue(self._quality.get("convergedVariance", 0))
        form.addRow("Noise threshold", variance)
        integrator = QtWidgets.QComboBox()
        integrator.setObjectName("renderManIntegrator")
        pixel_filter = QtWidgets.QComboBox()
        pixel_filter.setObjectName("renderManPixelFilter")
        for control, key, label, entries in (
            (integrator, "ri:integrator:name", "Integrator", ("PxrPathTracer", "PxrDirectLighting")),
            (pixel_filter, "ri:Ri:PixelFilterName", "Pixel filter",
             ("gaussian", "box", "triangle", "mitchell", "catmull-rom", "lanczos")),
        ):
            control.addItem("Automatic", "")
            for entry in entries:
                control.addItem(entry, entry)
            control.setCurrentIndex(max(0, control.findData(self._quality.get(key, ""))))
            form.addRow(label, control)
        filter_width = QtWidgets.QWidget()
        filter_layout = QtWidgets.QHBoxLayout(filter_width)
        filter_layout.setContentsMargins(0, 0, 0, 0)
        filter_x, filter_y = QtWidgets.QDoubleSpinBox(), QtWidgets.QDoubleSpinBox()
        for control, axis in ((filter_x, "X"), (filter_y, "Y")):
            control.setObjectName(f"renderManPixelFilterWidth{axis}")
            control.setAccessibleName(f"Pixel filter width {axis}")
            control.setRange(0, 64)
            control.setSpecialValueText("Automatic")
            filter_layout.addWidget(control)
        form.addRow("Pixel filter width", filter_width)

        def filter_size():
            return filter_x.value(), filter_y.value()

        def set_filter_size(value):
            filter_x.setValue(value[0])
            filter_y.setValue(value[1])

        motion_blur = QtWidgets.QCheckBox("Disable motion blur")
        depth_of_field = QtWidgets.QCheckBox("Disable depth of field")
        for control, name, key in ((motion_blur, "renderManDisableMotionBlur", "disableMotionBlur"),
                                   (depth_of_field, "renderManDisableDepthOfField", "disableDepthOfField")):
            control.setObjectName(name)
            control.setChecked(self._quality.get(key, False))
            form.addRow("", control)
        def combo_value(control):
            def set_value(value):
                index = control.findData(value)
                if index < 0 and value:
                    control.addItem(value, value)
                    index = control.count() - 1
                control.setCurrentIndex(max(0, index))
            return set_value

        settings_controls = (
            (minimum, "ri:hider:minsamples", self._samples[0], minimum.value, lambda value: minimum.setValue(max(0, value))),
            (maximum, "ri:hider:maxsamples", self._samples[1], maximum.value, lambda value: maximum.setValue(max(0, value))),
            (variance, "ri:Ri:PixelVariance", self._quality.get("convergedVariance", 0), variance.value, variance.setValue),
            (integrator, "ri:integrator:name", self._quality.get("ri:integrator:name", ""), integrator.currentData, combo_value(integrator)),
            (pixel_filter, "ri:Ri:PixelFilterName", self._quality.get("ri:Ri:PixelFilterName", ""), pixel_filter.currentData, combo_value(pixel_filter)),
            (filter_width, "ri:Ri:PixelFilterWidth", self._quality.get("ri:Ri:PixelFilterWidth", (0., 0.)), filter_size, set_filter_size),
            (motion_blur, "disableMotionBlur", self._quality.get("disableMotionBlur", False), motion_blur.isChecked, motion_blur.setChecked),
            (depth_of_field, "disableDepthOfField", self._quality.get("disableDepthOfField", False), depth_of_field.isChecked, depth_of_field.setChecked),
        )
        baseline = {}

        denoise = QtWidgets.QCheckBox("Denoise Beauty")
        denoise.setObjectName("renderManDenoise")
        denoise.setChecked(self._denoise.get("rmanEnableQNDenoise", False))
        denoise.setEnabled(any((self._renderman_root / "lib" / "plugins").glob("d_quicklyNoiseless.*")))
        denoise.setToolTip("Use RenderMan’s interactive denoiser. Float export uses the buffers returned by RenderMan.")
        form.addRow("", denoise)
        denoise_samples, denoise_interval = QtWidgets.QSpinBox(), QtWidgets.QSpinBox()
        for control, name, label, key, limit, default in (
            (denoise_samples, "renderManDenoiseSamples", "Denoise start samples", "rmanQNMinSamples", 65536, 2),
            (denoise_interval, "renderManDenoiseInterval", "Denoise interval (s)", "rmanQNInterval", 600, 4),
        ):
            control.setObjectName(name)
            control.setRange(1, limit)
            control.setValue(self._denoise.get(key, default))
            control.setEnabled(denoise.isChecked())
            denoise.toggled.connect(control.setEnabled)
            form.addRow(label, control)
        cheap_pass = QtWidgets.QCheckBox("Fast first denoise pass")
        cheap_pass.setChecked(self._denoise.get("rmanQNCheapPass", False))
        cheap_pass.setEnabled(denoise.isChecked())
        denoise.toggled.connect(cheap_pass.setEnabled)
        form.addRow("", cheap_pass)

        source.currentIndexChanged.connect(update_sampling_controls)
        update_sampling_controls()
        def background_button(label, name, color):
            button = QtWidgets.QPushButton(color.name())
            button.setObjectName(name)
            button.setProperty("color", color)

            def pick_color():
                selected = QtWidgets.QColorDialog.getColor(button.property("color"), dialog, label)
                if selected.isValid():
                    button.setProperty("color", selected)
                    button.setText(selected.name())

            button.clicked.connect(pick_color)
            form.addRow(label, button)
            return button

        render_background = background_button("Render background", "renderManRenderBackground", self._render_background)
        viewer_background = background_button("Viewer background", "renderManBackgroundColor", self._background)
        view_state = session.viewState()
        initial_exposure = view_state.cameraSettingsEnabled()
        camera_exposure = QtWidgets.QCheckBox("Physical Exposure")
        camera_exposure.setObjectName("renderManUseCameraExposure")
        camera_exposure.setChecked(initial_exposure)
        camera_exposure.setEnabled(bool(view_state.cameraPath()))
        camera_exposure.setToolTip("Apply the active scene camera's exposure in the viewport and Prman IPR.")
        form.addRow("", camera_exposure)
        checkerboard = QtWidgets.QCheckBox("Checkerboard")
        checkerboard.setChecked(self._checkerboard)
        form.addRow("", checkerboard)
        letterbox = QtWidgets.QCheckBox("Letterbox")
        letterbox.setObjectName("renderManLetterbox")
        letterbox.setChecked(self._image.letterbox)
        form.addRow("", letterbox)
        buttons = QtWidgets.QDialogButtonBox(QtWidgets.QDialogButtonBox.StandardButton.Ok
                                             | QtWidgets.QDialogButtonBox.StandardButton.Cancel)
        buttons.rejected.connect(dialog.reject)

        def accept():
            if maximum.value() and minimum.value() > maximum.value():
                QtWidgets.QMessageBox.warning(dialog, "Prman IPR Settings", "Minimum samples must not exceed maximum samples.")
                return
            width_x, width_y = filter_size()
            if bool(width_x) != bool(width_y):
                QtWidgets.QMessageBox.warning(dialog, "Prman IPR Settings", "Set both filter dimensions or leave both automatic.")
                return
            dialog.accept()

        buttons.accepted.connect(accept)
        layout.addWidget(buttons)
        if dialog.exec() == QtWidgets.QDialog.DialogCode.Accepted:
            save_preference()
            if view_state.cameraPath() and initial_exposure != camera_exposure.isChecked():
                view_state.setCameraSettingsEnabled(camera_exposure.isChecked())
            path = source.currentData()
            if not path:
                samples = (minimum.value(), maximum.value())
                if samples != self._samples:
                    self._samples = samples
                    self._set_resolution()
                quality = {key: value for key, value in (
                    ("convergedVariance", variance.value()), ("ri:integrator:name", integrator.currentData()),
                    ("ri:Ri:PixelFilterName", pixel_filter.currentData()),
                    ("ri:Ri:PixelFilterWidth", filter_size() if filter_x.value() else None),
                    ("disableMotionBlur", motion_blur.isChecked()),
                    ("disableDepthOfField", depth_of_field.isChecked()),
                ) if value}
                if quality != self._quality:
                    self._quality = quality
                    self._set_resolution()
            elif session.primsUpdate() == stageviz.PrimsImmediate:
                stage = session.stage()
                settings = UsdRender.Settings.Get(stage, path) if stage else None
                edit_target = stage.GetEditTarget() if settings else None
                changes = {}
                for control, name, _, read, _ in settings_controls:
                    if control.isEnabled() and name in baseline and read() != baseline[name]:
                        value = read()
                        if name == "ri:hider:minsamples" and value == 0:
                            value = -1
                        if name == "ri:Ri:PixelFilterWidth" and value == (0., 0.):
                            value = (2., 2.)
                        changes[f"{path}.{name}"] = value
                if (changes and stage == initial_stage and edit_target and edit_target == initial_target
                        and edit_target.GetLayer().permissionToEdit):
                    stageviz.command.set_attribute_values(changes)
            denoiser = {"rmanEnableQNDenoise": True, "rmanQNMinSamples": denoise_samples.value(),
                        "rmanQNInterval": denoise_interval.value(),
                        "rmanQNCheapPass": cheap_pass.isChecked()} if denoise.isChecked() else {}
            if denoiser != self._denoise:
                self._denoise = denoiser
                self._set_resolution()
            self._set_render_settings(source.currentData())
            self._set_backend(backend.currentText())
            self._render_background = render_background.property("color")
            self._background = viewer_background.property("color")
            self._checkerboard = checkerboard.isChecked()
            self._image.letterbox = letterbox.isChecked()
            self._update_background()
            self._image.update()
        dialog.deleteLater()

    def _start_output_job(self, title, program, arguments, directory, temporary=None, expected=None):
        dialog = QtWidgets.QDialog(stageviz.application().window())
        dialog.setWindowTitle(title)
        dialog.resize(640, 380)
        log = QtWidgets.QPlainTextEdit(readOnly=True)
        log.setMaximumBlockCount(4000)
        layout = QtWidgets.QVBoxLayout(dialog)
        layout.addWidget(log)
        controls = QtWidgets.QDialogButtonBox()
        stop = controls.addButton("Cancel", QtWidgets.QDialogButtonBox.ButtonRole.ActionRole)
        close = controls.addButton(QtWidgets.QDialogButtonBox.StandardButton.Close)
        close.setEnabled(False)
        close.clicked.connect(dialog.reject)
        layout.addWidget(controls)
        process = QtCore.QProcess(dialog)
        process.setWorkingDirectory(str(directory))
        process.setProcessChannelMode(QtCore.QProcess.ProcessChannelMode.MergedChannels)
        environment = QtCore.QProcessEnvironment.systemEnvironment()
        plugin_dir = Path(self._plugins[self._backend]["library_path"]).parent
        root = self._renderman_root
        environment.insert("RMANTREE", str(root))
        if expected is not None:
            environment.insert("HD_PRMAN_RENDER_SETTINGS_DRIVE_RENDER_PASS", "1")
        for key, paths in {
            "PATH": (root / "bin", root / "lib", plugin_dir),
            "PXR_PLUGINPATH_NAME": (plugin_dir,),
            "RMAN_SHADERPATH": (root / "lib" / "shaders", plugin_dir / "resources" / "shaders"),
            "RMAN_RIXPLUGINPATH": (root / "lib" / "plugins",),
        }.items():
            existing = environment.value(key)
            environment.insert(key, os.pathsep.join([*(str(path) for path in paths), *([existing] if existing else [])]))
        process.setProcessEnvironment(environment)
        previous_output = expected.stat().st_mtime_ns if expected is not None and expected.is_file() else None

        def append_output():
            data = bytes(process.readAllStandardOutput()).decode(errors="replace").rstrip()
            if data:
                log.appendPlainText(data)

        def finish(message):
            if temporary is not None:
                temporary.cleanup()
            log.appendPlainText(message)
            stop.setEnabled(False)
            close.setEnabled(True)
            if not dialog.isVisible():
                dialog.deleteLater()

        def completed(code, status):
            append_output()
            output_written = (expected is not None and expected.is_file()
                              and expected.stat().st_mtime_ns != previous_output)
            contents = log.toPlainText()
            errors = [line for line in contents.splitlines() if "Error in '" in line]
            # usdrecord can report the projection adapter diagnostic after a successful RenderProduct write.
            projection_only = (code == 1 and status == QtCore.QProcess.ExitStatus.NormalExit and expected is not None
                               and output_written and "generated from RenderProduct" in contents and errors
                               and all("Expected usd attribute 'ri:projection'" in line for line in errors)
                               and "Runtime Error" not in contents)
            if projection_only:
                finish("Finished with an OpenUSD camera diagnostic.")
            elif code != 0 or status != QtCore.QProcess.ExitStatus.NormalExit:
                finish(f"Process ended with exit code {code}.")
            elif expected is not None and not output_written:
                finish(f"The renderer did not write {expected.name}.")
            else:
                finish("Finished.")

        def close_job():
            if process.state() != QtCore.QProcess.ProcessState.NotRunning:
                process.kill()
            else:
                dialog.deleteLater()

        process.readyReadStandardOutput.connect(append_output)
        process.finished.connect(completed)
        process.errorOccurred.connect(lambda error: finish(process.errorString())
                                      if error == QtCore.QProcess.ProcessError.FailedToStart else None)
        stop.clicked.connect(process.kill)
        dialog.finished.connect(close_job)
        dialog.show()
        process.start(str(program), arguments)

    def _render_output(self):
        session = stageviz.session()
        stage = session.stage() if session.primsUpdate() == stageviz.PrimsImmediate else None
        settings = UsdRender.Settings.Get(stage, self._settings_path) if stage and self._settings_path else None
        if not settings:
            QtWidgets.QMessageBox.information(self, "Render output", "Select a USD RenderSettings prim in Settings.")
            return
        recorder = shutil.which("usdrecord.cmd" if sys.platform == "win32" else "usdrecord")
        python = shutil.which("python.exe") if sys.platform == "win32" else None
        if not recorder or (sys.platform == "win32" and not python):
            QtWidgets.QMessageBox.warning(self, "Render output", "Put usdrecord and its matching OpenUSD Python runtime on PATH.")
            return
        dialog = QtWidgets.QDialog(self)
        dialog.setWindowTitle("Render output")
        form = QtWidgets.QFormLayout(dialog)
        camera = QtWidgets.QComboBox()
        cameras = [str(prim.GetPath()) for prim in stage.Traverse() if prim.IsA(UsdGeom.Camera)]
        camera.addItems(cameras)
        targets = settings.GetCameraRel().GetForwardedTargets()
        if targets and str(targets[0]) in cameras:
            camera.setCurrentText(str(targets[0]))
        form.addRow("Camera", camera)
        frame = QtWidgets.QDoubleSpinBox()
        frame.setRange(-1000000, 1000000)
        frame.setDecimals(3)
        frame.setValue(stage.GetStartTimeCode())
        form.addRow("Frame", frame)
        products = QtWidgets.QComboBox()
        products.addItem("New EXR", "")
        for path in settings.GetProductsRel().GetForwardedTargets():
            product = UsdRender.Product.Get(stage, path)
            if product and Path(product.GetProductNameAttr().Get() or "").suffix.lower() == ".exr":
                products.addItem(str(path), str(path))
        form.addRow("Render product", products)
        depth, normal, variance = (QtWidgets.QCheckBox(text) for text in ("Depth", "Normals", "Denoiser variance channels"))
        for control in (depth, normal, variance):
            form.addRow("", control)
        deep = QtWidgets.QCheckBox("Deep EXR")
        deep.toggled.connect(lambda checked: variance.setEnabled(not checked))
        deep.toggled.connect(lambda checked: depth.setEnabled(not checked))
        form.addRow("", deep)
        precision = QtWidgets.QComboBox()
        precision.addItems(("float", "half"))
        form.addRow("EXR precision", precision)
        compression = QtWidgets.QComboBox()
        compression.addItems(("zips", "rle", "none"))
        form.addRow("EXR compression", compression)
        lpe_name, lpe = QtWidgets.QLineEdit(), QtWidgets.QLineEdit()
        form.addRow("Custom AOV name", lpe_name)
        form.addRow("Light path expression", lpe)
        def update_product_controls():
            custom = not products.currentData()
            for control in (normal, deep, precision, compression, lpe_name, lpe):
                control.setEnabled(custom)
            depth.setEnabled(custom and not deep.isChecked())
            variance.setEnabled(custom and not deep.isChecked())

        products.currentIndexChanged.connect(update_product_controls)
        buttons = QtWidgets.QDialogButtonBox(QtWidgets.QDialogButtonBox.StandardButton.Ok
                                             | QtWidgets.QDialogButtonBox.StandardButton.Cancel)
        buttons.button(QtWidgets.QDialogButtonBox.StandardButton.Ok).setEnabled(bool(cameras))
        buttons.accepted.connect(dialog.accept)
        buttons.rejected.connect(dialog.reject)
        form.addRow(buttons)
        if dialog.exec() != QtWidgets.QDialog.DialogCode.Accepted:
            dialog.deleteLater()
            return
        aovs = {}
        authored_product = products.currentData()
        if not authored_product and depth.isChecked() and not deep.isChecked():
            aovs["Z"] = ("float", "raw", "z", False)
        if not authored_product and normal.isChecked():
            aovs["Nn"] = ("normal3f", "raw", "Nn", False)
        name, expression = lpe_name.text().strip(), lpe.text().strip()
        if not authored_product and (name or expression):
            reserved = {"Ci", "a", "Z", "Nn", "sampleCount", "mse", "albedo", "diffuse", "specular", "normal"}
            if not Sdf.Path.IsValidIdentifier(name) or not expression or name in reserved or name.endswith("_mse"):
                dialog.deleteLater()
                QtWidgets.QMessageBox.warning(self, "Render output", "Enter a unique USD identifier and a light path expression.")
                return
            aovs[name] = ("color3f", "lpe", expression.removeprefix("lpe:"), False)
        camera_path, write_deep = camera.currentText(), deep.isChecked()
        time_code = frame.value()
        write_variance = variance.isChecked() and not write_deep
        file_precision, file_compression = precision.currentText(), compression.currentText()
        dialog.deleteLater()
        preferences = QtCore.QSettings()
        initial = Path(session.filename()).parent if session.filename() else Path.home()
        directory = Path(preferences.value("prman/renderOutputDir", str(initial)))
        filename, _ = QtWidgets.QFileDialog.getSaveFileName(
            self, "Render OpenEXR", str(directory / "render.0001.exr"), "OpenEXR (*.exr)")
        if not filename or session.stage() != stage:
            return
        chosen = Path(filename).resolve()
        output = chosen.with_suffix(".exr") if chosen.suffix.lower() != ".exr" else chosen
        if output != chosen and output.exists():
            answer = QtWidgets.QMessageBox.question(self, "Replace OpenEXR", f"Replace {output.name}?")
            if answer != QtWidgets.QMessageBox.StandardButton.Yes:
                return
        preferences.setValue("prman/renderOutputDir", str(output.parent))
        temporary = TemporaryDirectory(prefix="stageviz-render-")
        snapshot_file = Path(temporary.name) / "scene.usdc"
        try:
            snapshot = _output_snapshot(stage, str(settings.GetPath()), camera_path, output.as_posix(), aovs,
                                        write_variance, write_deep, file_precision, file_compression, authored_product)
            if not snapshot.GetRootLayer().Export(str(snapshot_file)):
                raise RuntimeError("Could not write the render snapshot.")
        except (RuntimeError, ValueError) as error:
            temporary.cleanup()
            QtWidgets.QMessageBox.warning(self, "Render output", str(error))
            return
        command = []
        if python:
            script = Path(recorder).with_name("usdrecord")
            bootstrap = (
                "import os, runpy, sys; from pathlib import Path; "
                "script = Path(sys.argv.pop(1)); prefix = script.resolve().parents[1]; "
                "dlls = [os.add_dll_directory(str(prefix / subdir)) for subdir in ('bin', 'lib')]; "
                "sys.path.insert(0, str(prefix / 'lib' / 'python')); runpy.run_path(str(script), run_name='__main__')"
            )
            command = ["-c", bootstrap, str(script)]
        args = ["--disableGpu", "--disableCameraLight", "--colorCorrectionMode", "disabled",
                "--renderer", self._plugins[self._backend]["id"],
                "--renderSettingsPrimPath", str(settings.GetPath()), "--camera", camera_path, f"--frames={time_code:g}",
                str(snapshot_file), str(Path(temporary.name) / "preview.####.exr")]
        self._start_output_job("Render output", python or recorder, command + args, output.parent, temporary, output)

    def _denoise_output(self):
        files, _ = QtWidgets.QFileDialog.getOpenFileNames(self, "Select RenderMan variance frames", "", "OpenEXR (*.exr)")
        if not files:
            return
        dialog = QtWidgets.QDialog(self)
        dialog.setWindowTitle("Denoise output")
        layout = QtWidgets.QVBoxLayout(dialog)
        crossframe = QtWidgets.QCheckBox("Cross-frame denoising")
        crossframe.setEnabled(len(files) > 1)
        layout.addWidget(crossframe)
        buttons = QtWidgets.QDialogButtonBox(QtWidgets.QDialogButtonBox.StandardButton.Ok
                                             | QtWidgets.QDialogButtonBox.StandardButton.Cancel)
        buttons.accepted.connect(dialog.accept)
        buttons.rejected.connect(dialog.reject)
        layout.addWidget(buttons)
        accepted = dialog.exec() == QtWidgets.QDialog.DialogCode.Accepted
        use_crossframe = crossframe.isChecked()
        dialog.deleteLater()
        if not accepted:
            return
        directory = QtWidgets.QFileDialog.getExistingDirectory(self, "Denoised output directory", str(Path(files[0]).parent))
        if not directory:
            return
        if any(Path(file).resolve().parent == Path(directory).resolve() for file in files):
            QtWidgets.QMessageBox.warning(self, "Denoise output", "Choose a different output directory to keep the variance files.")
            return
        executable = self._renderman_root / "bin" / ("denoise_batch.exe" if sys.platform == "win32" else "denoise_batch")
        args = ["--output", directory, *(["--crossframe"] if use_crossframe else []), *sorted(files)]
        self._start_output_job("Denoise output", executable, args, directory)

    def _save_image(self):
        if not self._save.isEnabled() or self._renderer is None:
            return
        self._timer.stop()
        try:
            dialog = QtWidgets.QDialog(self)
            dialog.setWindowTitle("Save Image")
            form = QtWidgets.QFormLayout(dialog)
            formats = QtWidgets.QComboBox()
            formats.setObjectName("renderManSaveOutput")
            formats.addItem("All AOVs (float)", "")
            for index in range(self._aov.count()):
                formats.addItem(f"{self._aov.itemText(index)} (float)", self._aov.itemData(index))
            formats.insertSeparator(formats.count())
            formats.addItem("Display image (8-bit)")
            form.addRow("Output", formats)
            buttons = QtWidgets.QDialogButtonBox(QtWidgets.QDialogButtonBox.StandardButton.Ok
                                                 | QtWidgets.QDialogButtonBox.StandardButton.Cancel)
            buttons.accepted.connect(dialog.accept)
            buttons.rejected.connect(dialog.reject)
            form.addRow(buttons)
            accepted = dialog.exec() == QtWidgets.QDialog.DialogCode.Accepted
            aov = formats.currentData()
            dialog.deleteLater()
            if not accepted:
                return
            filters = ["OpenEXR (*.exr)"]
            if aov in (None, "color"):
                filters += ["TIFF (*.tif *.tiff)"]
            if aov is None:
                filters += ["PNG (*.png)", "JPEG (*.jpg *.jpeg)"]
            basename = "display" if aov is None else "beauty" if aov == "color" else aov.replace(":", "_") or "aovs"
            filename, selected = QtWidgets.QFileDialog.getSaveFileName(
                self, "Save Image", f"{basename}.exr", ";;".join(filters))
            if filename:
                extensions = {"OpenEXR": (".exr",), "TIFF": (".tif", ".tiff"),
                              "PNG": (".png",), "JPEG": (".jpg", ".jpeg")}
                path = Path(filename)
                suffixes = extensions.get(selected.partition(" ")[0])
                if suffixes and path.suffix.lower() not in suffixes:
                    path = path.with_suffix(suffixes[0])
                elif not path.suffix:
                    path = path.with_suffix(".exr")
                if aov is None:
                    self._renderer.save_image(str(path), True)
                else:
                    self._renderer.save_aovs(str(path), aov)
        except (RuntimeError, ValueError) as error:
            QtWidgets.QMessageBox.warning(self, "Save Image", str(error))
        finally:
            self._sync_timer()

    def closeEvent(self, event):
        self._release_renderer()
        super().closeEvent(event)
        if self._pause_action.isChecked():
            self._pause_action.setChecked(False)
        self._set_resolution()

    def _release_renderer(self):
        self._timer.stop()
        self._paused_settings_timer.stop()
        if self._renderer is not None:
            self._renderer.close()
            self._renderer = None
        for directory in self._dll_directories:
            directory.close()
        self._dll_directories.clear()


def show_renderman_preview():
    parent = stageviz.application().window()
    if not isinstance(parent, QtWidgets.QMainWindow):
        raise RuntimeError("Stageviz main window is unavailable for docking.")
    existing = parent.findChild(QtWidgets.QDockWidget, "stagevizRenderManPreview")
    if existing is not None:
        existing.showNormal() if existing.isFloating() else existing.show()
        existing.raise_()
        return existing
    runtime = stageviz.HydraRenderer.runtime_info()
    if sys.platform == "win32" and runtime["runtime"] != "MSVC /MD":
        QtWidgets.QMessageBox.warning(
            parent, "Prman IPR",
            f'RenderMan requires the Windows Release runtime. This build uses {runtime["runtime"]}.\n'
            "Use build_app.bat release-debug to debug IPR with Release dependencies."
        )
        return None
    if runtime.get("packaged_renderman") and not runtime["renderman_version"]:
        _show_unavailable_runtime(parent, runtime)
        return None
    registered = {plugin["id"]: plugin for plugin in stageviz.HydraRenderer.available_renderers()}
    plugins = {
        "RIS": registered.get("HdPrmanLoaderRendererPlugin") or registered.get("HdPrmanRendererPlugin"),
        "XPU": registered.get("HdPrmanXpuLoaderRendererPlugin") if sys.platform in ("win32", "linux") else None,
    }
    if runtime.get("packaged_renderman"):
        bundle = (Path(QtCore.QCoreApplication.applicationDirPath()) / "plugin" / "hdprman"
                  / runtime["renderman_version"]).resolve()
        plugins = {backend: plugin if plugin and Path(plugin["library_path"]).resolve().parent == bundle else None
                   for backend, plugin in plugins.items()}
    if plugins["RIS"] is None:
        QtWidgets.QMessageBox.warning(
            parent, "Prman IPR", "Register hdPrman built for Stageviz's OpenUSD to open a RenderMan RIS preview."
        )
        return None

    plugin_dir = Path(plugins["RIS"]["library_path"]).parent
    root = Path(runtime["renderman_root"]) if runtime.get("packaged_renderman") else _renderman_root(parent, plugin_dir)
    if root is None:
        return None
    _configure_renderman(root, plugin_dir)
    window = RenderManPreview(parent, plugins, root, runtime)
    if not parent.restoreDockWidget(window):
        parent.addDockWidget(QtCore.Qt.DockWidgetArea.RightDockWidgetArea, window)
        window.setFloating(True)
        window.resize(800, 500)
    view_menu = parent.findChild(QtWidgets.QMenu, "menuView")
    if view_menu is not None:
        menu = view_menu.addMenu("Prman IPR")
        menu.setObjectName("renderManIprMenu")
        menu.addAction(window.toggleViewAction())
        areas = QtCore.Qt.DockWidgetArea
        for label, name, area in (("Dock left", "prmanDockLeft", areas.LeftDockWidgetArea),
                                  ("Dock right", "prmanDockRight", areas.RightDockWidgetArea)):
            action = menu.addAction(label)
            action.setObjectName(name)
            action.triggered.connect(lambda checked=False, target=area: window._dock_at(target))
        menu.addSeparator()
        menu.addAction("Render output…", window._render_output)
        menu.addAction("Denoise output…", window._denoise_output)
        menu.addSeparator()
        menu.addAction(window._pause_action)
    window.show()
    return window


_stageviz_renderman_preview = show_renderman_preview()
