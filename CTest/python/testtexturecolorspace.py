# SPDX-License-Identifier: BSD-3-Clause
"""Verify texture input color-space authoring and undo in the Material Editor."""

from pathlib import Path
import sys
import tempfile

import OpenImageIO as oiio
import stageviz
from pxr import Gf, Sdf, Usd, UsdShade
from PySide6 import QtCore, QtGui, QtWidgets

sys.path.insert(0, str(Path(__file__).resolve().parent))
import testbench as tb


def run(disposable=False):
    assert disposable
    directory = Path(tempfile.mkdtemp(prefix="stageviz-texture-colorspace-"))
    image = QtGui.QImage(4, 4, QtGui.QImage.Format.Format_RGB32)
    rgb = (128, 80, 40)
    image.fill(QtGui.QColor(*rgb))
    texture_file = directory / "color.png"
    assert image.save(str(texture_file))
    exr_file = directory / "linear-rec709.exr"
    exr_spec = oiio.ImageSpec(4, 4, 3, oiio.FLOAT)
    exr_spec.attribute("oiio:ColorSpace", "lin_rec709_scene")
    exr = oiio.ImageBuf(exr_spec)
    assert oiio.ImageBufAlgo.fill(exr, [value / 255.0 for value in rgb])
    assert exr.write(str(exr_file))
    backing = Usd.Stage.CreateNew(str(directory / "materials.usda"))
    for name, shader_id, context, surface_input, output_name, output_type in (
        ("Paint", "ND_image_color3", "mtlx", "base_color", "out", Sdf.ValueTypeNames.Color3f),
        ("Preview", "UsdUVTexture", "", "diffuseColor", "rgb", Sdf.ValueTypeNames.Float3),
    ):
        material = UsdShade.Material.Define(backing, f"/Materials/{name}")
        surface = UsdShade.Shader.Define(backing, f"/Materials/{name}/Surface")
        surface.CreateIdAttr("ND_standard_surface_surfaceshader" if context else "UsdPreviewSurface")
        texture = UsdShade.Shader.Define(backing, f"/Materials/{name}/Texture")
        texture.CreateIdAttr(shader_id)
        file_input = texture.CreateInput("file", Sdf.ValueTypeNames.Asset)
        file_input.Set(Sdf.AssetPath(str(texture_file if context else exr_file)))
        if context:
            file_input.GetAttr().SetColorSpace("lin_rec709")
            scalar = UsdShade.Shader.Define(backing, f"/Materials/{name}/ScalarTexture")
            scalar.CreateIdAttr("ND_image_float")
            surface.CreateInput("specular_roughness", Sdf.ValueTypeNames.Float).ConnectToSource(
                scalar.CreateOutput("out", Sdf.ValueTypeNames.Float))
        surface.CreateInput(surface_input, Sdf.ValueTypeNames.Color3f).ConnectToSource(
            texture.CreateOutput(output_name, output_type))
        material.CreateSurfaceOutput(context).ConnectToSource(
            surface.CreateOutput("out" if context else "surface", Sdf.ValueTypeNames.Token))
    backing.GetRootLayer().Save()
    root = Usd.Stage.CreateNew(str(directory / "test.usda"))
    root.GetRootLayer().subLayerPaths = ["materials.usda"]
    root.GetRootLayer().Save()
    del root, backing, material, surface, texture, scalar, file_input
    session = stageviz.session()
    assert session.load(str(directory / "test.usda")) and tb.wait_for_commands()
    if not tb.action_info("materialEditor")["checked"]:
        assert tb.trigger_action("materialEditor")
    editor = tb.find_widget("materialDialog")
    assert editor and tb.wait_until(editor.isVisible)
    qt_roots = list(QtWidgets.QApplication.allWidgets())
    tabs = next(w for w in editor.findChildren(QtWidgets.QTabWidget)
                if w.parentWidget().objectName() == "graphWidget")
    browser = editor.findChild(QtWidgets.QWidget, "browserWidget")
    listing = browser.findChild(QtWidgets.QListWidget, "list")
    assert tb.wait_until(lambda: listing.count() == 2)

    def select_texture(material_name, node_name):
        names = [listing.item(i).text() for i in range(listing.count())]
        listing.doubleClicked.emit(listing.model().index(names.index(material_name), 0))
        assert tb.wait_until(lambda: tabs.currentWidget() and tabs.tabText(tabs.currentIndex()) == material_name)
        view = tabs.currentWidget().findChild(QtWidgets.QGraphicsView)
        view.scene().clearSelection()
        node = next(item for item in view.scene().items()
                    if isinstance(item, QtWidgets.QGraphicsSimpleTextItem) and item.text() == node_name)
        node = node.parentItem()
        labels = {item.text() for item in node.childItems()
                  if isinstance(item, QtWidgets.QGraphicsSimpleTextItem)}
        node.setSelected(True)
        assert tb.wait_until(lambda: combo() is not None)
        return labels

    def combo():
        return next((widget for widget in editor.findChildren(QtWidgets.QComboBox, "materialTextureColorSpace")
                     if widget.isVisible()), None)

    def choose(text):
        control = combo()
        index = control.findText(text)
        assert index >= 0, text
        control.setCurrentIndex(index)
        control.activated.emit(index)
        assert tb.wait_for_commands()

    def thumbnail_rgb():
        swatch = editor.findChild(QtWidgets.QWidget, "swatch")
        image = swatch.grab().toImage()
        return image.pixelColor(image.width() // 2, image.height() // 2).getRgb()[:3]

    def assert_thumbnail(expected):
        assert tb.wait_until(lambda: all(abs(a - b) <= 2 for a, b in zip(thumbnail_rgb(), expected))), (
            thumbnail_rgb(), expected
        )

    def srgb_pixels(source):
        color = Gf.Vec3f(*(value / 255.0 for value in rgb))
        converted = Gf.ColorSpace("srgb_rec709_scene").Convert(Gf.ColorSpace(source), color).GetRGB()
        return tuple(round(255 * min(1.0, max(0.0, value))) for value in converted)

    stage = session.stage()
    select_texture("Paint", "Texture")
    options = [combo().itemData(i) for i in range(combo().count())]
    assert len(options) == len(set(options))
    assert {"lin_ap1_scene", "g22_adobergb_scene", "g18_rec709_scene", "g22_ap1_scene", "g22_rec709_scene",
            "lin_adobergb_scene", "lin_p3d65_scene", "lin_rec709_scene", "none", "rec709_display",
            "srgb_p3d65_scene", "srgb_rec709_scene"} <= set(options)
    path = "/Materials/Paint/Texture.inputs:file"
    filename = stage.GetAttributeAtPath(path)
    assert combo().currentText() == "Inherit" and filename.GetColorSpace() == "lin_rec709"
    linear_rec709_rgb = srgb_pixels("lin_rec709_scene")
    assert_thumbnail(linear_rec709_rgb)
    swatch = editor.findChild(QtWidgets.QWidget, "swatch")
    image = swatch.grab().toImage()
    inset = round(3 * image.devicePixelRatio())
    assert image.pixelColor(inset, inset).getRgb()[:3] == tuple(stageviz.ui().color(stageviz.UI.ColorRole.ItemAlt)[:3])
    choose("ACEScg")
    assert filename.GetColorSpace() == "lin_ap1_scene"
    assert_thumbnail(srgb_pixels("lin_ap1_scene"))
    choose("Linear Rec.709")
    assert filename.GetColorSpace() == "lin_rec709_scene"
    assert_thumbnail(linear_rec709_rgb)
    choose("sRGB")
    assert filename.GetColorSpace() == "srgb_rec709_scene"
    assert_thumbnail(rgb)
    choose("Raw")
    assert filename.GetColorSpace() == "none"
    assert_thumbnail(rgb)
    choose("Inherit")
    assert filename.GetColorSpace() == "lin_rec709"
    assert_thumbnail(linear_rec709_rgb)
    stageviz.command.undo()
    assert tb.wait_for_commands()
    assert filename.GetColorSpace() == "none" and combo().currentText() == "Raw"
    assert_thumbnail(rgb)
    stageviz.command.redo()
    assert tb.wait_for_commands()
    assert filename.GetColorSpace() == "lin_rec709" and combo().currentText() == "Inherit"
    assert_thumbnail(linear_rec709_rgb)
    assert Path(filename.Get().path) == texture_file
    choose("sRGB")
    assert editor.grab().save(str(directory / "texture-color-space.png"))
    tb.snapshot_qt_state("texture-color-space", root=editor)

    select_texture("Paint", "ScalarTexture")
    scalar_path = "/Materials/Paint/ScalarTexture.inputs:file"
    assert not stage.GetAttributeAtPath(scalar_path)
    choose("Raw")
    assert stage.GetAttributeAtPath(scalar_path).GetColorSpace() == "none"
    stageviz.command.undo()
    assert tb.wait_for_commands()
    assert not stage.GetAttributeAtPath(scalar_path)

    graph_labels = select_texture("Preview", "Texture")
    assert {"scale", "bias"} <= graph_labels, graph_labels
    assert [combo().itemText(i) for i in range(combo().count())] == ["Inherit", "Auto", "sRGB", "Raw"]
    scale_path = "/Materials/Preview/Texture.inputs:scale"
    bias_path = "/Materials/Preview/Texture.inputs:bias"

    def components(input_path):
        inspector = editor.findChild(QtWidgets.QTreeWidget, "tree")
        iterator = QtWidgets.QTreeWidgetItemIterator(inspector)
        while iterator.value():
            row = iterator.value()
            if row.childCount() and row.data(0, QtCore.Qt.ItemDataRole.UserRole) == input_path:
                return [inspector.itemWidget(row.child(i), 1) for i in range(row.childCount())]
            iterator += 1
        raise AssertionError(f"Missing inspector row for {input_path}")

    assert not stage.GetAttributeAtPath(scale_path) and not stage.GetAttributeAtPath(bias_path)
    assert [control.value() for control in components(scale_path)] == [1, 1, 1, 1]
    assert [control.value() for control in components(bias_path)] == [0, 0, 0, 0]
    assert editor.grab().save(str(directory / "unauthored-uv-texture-inputs.png"))
    control = components(scale_path)[0]
    control.setValue(2)
    control.editingFinished.emit()
    assert tb.wait_for_commands()
    assert tuple(stage.GetAttributeAtPath(scale_path).Get()) == (2, 1, 1, 1)
    stageviz.command.undo()
    assert tb.wait_for_commands()
    assert not stage.GetAttributeAtPath(scale_path)
    assert tb.wait_until(lambda: components(scale_path)[0].value() == 1)
    stageviz.command.redo()
    assert tb.wait_for_commands()
    assert tuple(stage.GetAttributeAtPath(scale_path).Get()) == (2, 1, 1, 1)
    assert not stage.GetAttributeAtPath(bias_path)
    preview_path = "/Materials/Preview/Texture.inputs:sourceColorSpace"
    choose("Auto")
    assert stage.GetAttributeAtPath(preview_path).Get() == "auto"
    assert_thumbnail(linear_rec709_rgb)
    choose("sRGB")
    assert stage.GetAttributeAtPath(preview_path).Get() == "sRGB"
    assert_thumbnail(rgb)
    assert not stage.GetAttributeAtPath("/Materials/Preview/Texture.inputs:file").HasColorSpace()
    choose("Raw")
    assert stage.GetAttributeAtPath(preview_path).Get() == "raw"
    assert_thumbnail(rgb)
    choose("Auto")
    assert stage.GetAttributeAtPath(preview_path).Get() == "auto"
    assert_thumbnail(linear_rec709_rgb)
    original = directory / "test.usda"
    assert session.saveToFile(str(original))
    saved_layer = Sdf.Layer.OpenAsAnonymous(str(original))
    assert saved_layer.GetAttributeAtPath(preview_path).default == "auto"
    assert saved_layer.GetAttributeAtPath(path).colorSpace == "srgb_rec709_scene"
    assert qt_roots
    print("PASS texture color spaces, declared shader defaults, undo/redo and USD save", directory)
