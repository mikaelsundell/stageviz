# Color management in Stageviz

This walkthrough takes an ACEScg EXR through a MaterialX shader, a Linear
Rec.709 render, and an sRGB display. The swatches compare Storm, RenderMan RIS,
and RenderMan XPU using the same synthetic fixtures.

```text
Texture source space → scene-linear rendering space → OCIO view → display
                                     └───────────────→ float EXR
```

OpenUSD stores the source and rendering spaces separately. Source resolution
starts with `colorSpace` metadata on the attribute, then checks the prim's
`ColorSpaceAPI`, then walks up its ancestors. When no source opinion resolves,
OpenUSD's guide gives Linear Rec.709 as its default. In the Stageviz material
and light paths tested here, an untagged numeric RGB input is passed through
as working-space values. To keep the same source interpretation across working
spaces, tag texture filenames in the Material Editor and author numeric color
tags in USD. [OpenUSD 25.11 Color User's Guide](https://openusd.org/25.11/user_guides/color_user_guide.html#color-space-inheritance-and-resolution)

## 1. Set the stage's rendering space

Open **Render → Rendering space** and choose **Linear Rec.709** for
this walkthrough. New stages already use it. Stageviz saves the choice as
`renderingColorSpace` on the active USD RenderSettings prim. You can switch to
**ACEScg** later and undo the change. Authored shader numbers and source tags
stay as entered, so untagged colors can change appearance.
Save the USD file to keep the working-space choice. When reopened, the patched
Storm viewport and an IPR following the stage read it from the active
RenderSettings prim. With **File → Remember state** on, the companion session file records viewer state.
If the USD has no working-space opinion, Stageviz uses Linear Rec.709.
Deleting the active RenderSettings prim returns the viewport and an IPR
following the stage to Linear Rec.709. The viewport shows **Missing RenderSettings**
below the color readout, even with both color HUD options turned off. Prman IPR
shows the missing path above the image while Preview settings are in use.

Linear Rec.709 uses the primaries shared by Rec.709 and sRGB with a linear
transfer function. ACEScg uses wider AP1 primaries. Linear Rec.2020 and Linear
P3-D65 are other scene-linear spaces you may encounter. OpenUSD names them
`lin_rec2020_scene` and `lin_p3d65_scene`. Stageviz currently offers Linear
Rec.709 and ACEScg as rendering spaces. ACES2065-1 is the ACES interchange
and archival encoding. [OpenUSD canonical spaces](https://openusd.org/25.11/user_guides/color_user_guide.html#color-spaces-supported-by-openusd) · [ACES encodings](https://docs.acescentral.com/encodings/overview/)

## 2. Tell MaterialX what is in the image

1. Add a **MaterialX Standard Surface** material and assign it to a plane with
   UVs. Add an **Image** node and load the ACEScg EXR.
2. Select the Image node. Under **Filename**, set **Color space** to **ACEScg**.
   Stageviz authors the tag `lin_ap1_scene` on `inputs:file`. Choose a source
   tag based on how the image was exported. The `.exr` extension alone cannot
   distinguish ACEScg from Linear Rec.709.
3. For an ordinary surface, connect the image to **Base Color**. For a test
   swatch, connect it to **Emission Color**, set **Emission** to `1`, and set
   **Base** and **Specular** to `0`. This isolates the source conversion from
   lighting and reflection.

An ACEScg pixel of `(0.45, 0.30, 0.15)` should reach the Linear Rec.709 render
as approximately `(0.56825, 0.28204, 0.12345)`. An sRGB color PNG would use
the **sRGB** source tag. Data maps such as roughness, normals, and masks use
**Raw**. In the USD vocabulary, `data` marks inputs that should bypass color
conversion. **Inherit** clears the current layer's override and can expose a
weaker or inherited tag. USD Preview Surface's **UV Texture** node has a separate
`inputs:sourceColorSpace` control for its **Auto**, **sRGB**, and **Raw** modes.
The Material Editor's texture preview updates when the effective source tag
changes. It converts supported color tags to sRGB for the thumbnail and
displays **Raw** inputs without a color transform.

## 3. Compare a texture, a color slot, and a light

Duplicate the emissive swatch and disconnect the texture. Enter the same RGB
in the emission slot. An untagged slot uses the stage's working space, so it
renders at `(0.45, 0.30, 0.15)` in this stage. Author `colorSpace = "lin_ap1_scene"`
on the emission input in USD to reproduce the tagged texture's color. A source
tag makes the same numbers describe a color in AP1 before conversion.
The Material Editor's **Color space** dropdown is available for texture
filenames. To tag a numeric slot such as **Base Color** or **Emission Color**,
author the metadata in a USD layer or with `UsdAttribute.SetColorSpace()` in
Python. The RGB controls in the Material Editor and Property Editor edit the
value itself.

```usda
color3f inputs:emission_color = (0.45, 0.30, 0.15) (
    colorSpace = "lin_ap1_scene"
)
```

To check a light independently, light a neutral diffuse swatch with a distant
light. Author the same RGB and source tag on `inputs:color`. Compare it with a
control light whose RGB was converted to Linear Rec.709 before authoring. In
these renders, both lights matched within each renderer. An untagged light
tint uses the stage's working space. If Kelvin is enabled, the generated tint
is converted separately from Linear Rec.709 before it multiplies the light tint.

## 4. Check an HDRI separately

Assign an HDRI to a dome light and tag `inputs:texture:file` with its source
space in USD. Use a neutral sphere to see how the environment lights it.
Compare it with an otherwise identical dome using an EXR converted to the
rendering space in advance. Keep both inputs as floats so that values above
`1.0` survive.

Storm, RenderMan RIS, and RenderMan XPU each matched their preconverted
control in this fixture. The bundled hdPrman delegate passes the resolved
source tag and active rendering space to its OpenUSD texture reader, which
converts RGB while keeping the result in float. This applies to dome files
read through `RtxHioImage`, including EXRs. RIS also reads native `.tex` dome
pixels through RenderMan's texture interface and converts them in memory. The
source `.tex` stays intact. For XPU, use a tagged EXR or a `.tex` already in
the rendering space.

In the focused `.tex` comparison, the same ACEScg environment and a
preconverted Rec.709 control were stored as native float latitude-longitude
textures. In RIS the center pixels matched exactly. In XPU the unchanged
native rendering path differed from its control by `0.09457` in the largest
channel. The tagged EXR matched the Rec.709 control in both modes. The input
`.tex` checksums were unchanged.
With the patched OpenUSD 25.11 SDK, apply `ColorSpaceAPI` to the dome or an
ancestor and set `colorSpace:name` to the source space. The nearest applicable
prim opinion supplies the source when the texture attribute has no explicit
tag. To override that opinion for one file, tag `inputs:texture:file` directly.

```usda
asset inputs:texture:file = @./studio-acescg.exr@ (
    colorSpace = "lin_ap1_scene"
)
```

## 5. Choose the display view and inspect the render

Use **Render → View transform** to choose how the working space is
shown on your display. The viewport and IPR share that view and the exposure
and gamma controls. In the viewport, select **Sample** in the left toolbar
and drag over the image. The tools panel shows the scene-linear RGBA and
the display-transformed 8-bit RGB before editor overlays. Click the color
swatch to copy the coordinates and both sets of values. Right-click to exit
Sample or press Esc to return to Select. Prman IPR has the same two readouts
in its status bar.
Use a float EXR export to preserve the rendering space and values above `1.0`.
Use the 8-bit display export to keep the view you see on screen.

The viewport background picker edits an sRGB color. Its toolbar chip previews
that color through the same rendering space, exposure, view and gamma as the
viewport. Prman IPR's render background follows the same conversion. Its
viewer background colors the checkerboard and the surrounding UI.

**Render → Exposure → Use camera settings** applies the active scene camera's
USD exposure to both the viewport and Prman IPR. New cameras use the USD
exposure defaults of f/1, 1 second, and ISO 100. The separate `fStop` controls
depth of field in RenderMan and starts at `0` so new cameras render without
focus blur. To enable it, enter a positive `fStop` and Alt+Shift-double-click
the subject in the viewport to set focus distance. **View → Head-up display →
Camera settings** shows the lens, focus, motion shutter, and exposure values.

## Side-by-side results

![Rendered swatches for tagged MaterialX textures, tagged and untagged color slots, light tints, and an HDRI control in Storm, RIS, and XPU](rendering-space-swatches.png)

The middle of each MaterialX texture swatch was measured before the display
transform. Storm used OpenGL and the OpenUSD frame recorder for floating-point
readback. The sphere swatches use refinement level 4 (`complexity = 1.4`).
The Stageviz Storm viewport also returned `(145, 72, 31)` in **Raw**
at neutral exposure and gamma, the expected 8-bit quantization. RIS and XPU
were measured from their converged IPR Beauty buffers.

| Source or renderer | Emission RGB |
| --- | --- |
| ACEScg input EXR | `0.45000, 0.30000, 0.15000` |
| USD `GfColorSpace` reference in Linear Rec.709 | `0.56825, 0.28204, 0.12345` |
| Storm | `0.56787, 0.28198, 0.12341` |
| RenderMan RIS | `0.56825, 0.28204, 0.12345` |
| RenderMan XPU | `0.56825, 0.28204, 0.12345` |

The tagged emission slot matched the tagged EXR within `0.001` per channel in
each renderer. The untagged slot kept its authored numbers within the same
tolerance. The tagged HDRI and its preconverted control agreed within `0.00001`
per channel at the center pixel in all three renderers. The focused cases also
compare a dome-level API tag, a parent API tag, conflicting parent and dome
tags, and explicit texture overrides against that control. Compare each dome
render to its own renderer's control because the
surface shading also differs between renderers. The swatch image applies
the same ACES SDR view to all float renders and adds three display stops to
the light row for readability. The measurements use the original render values.

These focused checks ran on Windows Release with the patched OpenUSD 25.11
SDK and RenderMan 28. Separate Storm SDK checks covered both rendering spaces
on OpenGL and Vulkan. Metal verification for this workflow and the full app
regression run are pending. See the [test reference](../../CTest/README.md#viewport-color-management)
for the focused suites and the [Hydra renderer guide](../hydra-renderer.md)
for delegate setup and the IPR implementation.

## Current limits

- Changing a parent prim's `colorSpace:name` did not refresh an already
  running RIS or XPU render in the live test. Close and reopen Prman IPR to
  pick up that edit.
- The dome texture reader converts built-in OpenUSD source spaces it can resolve.
  A custom `ColorSpaceDefinitionAPI` prim does not register a transform in that
  reader. Convert custom-space HDRIs to a supported space before loading them.
- The native `.tex` color conversion is available in RIS. The XPU texture
  callback does not expose the native reader used by this path. XPU loads the
  original `.tex` and warns if its USD source tag requires conversion. The
  focused comparison used a float latitude-longitude texture in the legacy
  Pixar format. [RenderMan texture formats](https://renderman.atlassian.net/wiki/spaces/REN28/pages/1390239952/txmake)
- The bundled hdPrman delegate can fall back to gray for MaterialX OpenPBR
  Surface terminals. The shared MaterialX workflow in this tutorial uses
  Standard Surface.
