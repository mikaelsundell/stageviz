// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 - present Mikael Sundell
#include "materialColorSpace.h"

#include <pxr/base/gf/color.h>
#include <pxr/base/gf/colorSpace.h>
#include <pxr/base/gf/matrix3f.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/gf/vec4f.h>
#include <pxr/base/tf/stringUtils.h>
#include <pxr/imaging/hd/renderSettingsSchema.h>
#include <pxr/imaging/hd/sceneGlobalsSchema.h>
#include <pxr/imaging/hdMtlx/hdMtlx.h>
#include <string_view>

PXR_NAMESPACE_OPEN_SCOPE
namespace HdPrman_MaterialColorSpace {
namespace mx = MaterialX;

TfToken
ActiveColorSpace(const HdSceneIndexBaseRefPtr& scene)
{
    const auto globals = HdSceneGlobalsSchema::GetFromParent(scene->GetPrim(SdfPath::AbsoluteRootPath()).dataSource);
    if (const auto path = globals.GetActiveRenderSettingsPrim()) {
        const auto settings = HdRenderSettingsSchema::GetFromParent(scene->GetPrim(path->GetTypedValue(0)).dataSource);
        if (const auto space = settings.GetRenderingColorSpace())
            return space->GetTypedValue(0);
    }
    return {};
}

const char*
NativeColorSpace(const TfToken& colorSpace)
{
    if (colorSpace == GfColorSpaceNames->LinearAP1 || colorSpace == TfToken("acescg"))
        return "ACEScg";
    if (colorSpace == GfColorSpaceNames->LinearRec709 || colorSpace == TfToken("lin_rec709"))
        return "Rec709";
    return nullptr;
}

const char*
MaterialXTarget(const TfToken& colorSpace)
{
    return colorSpace == GfColorSpaceNames->LinearAP1 || colorSpace == TfToken("acescg") ? "acescg" : "lin_rec709";
}

static mx::DocumentPtr
CreateAcesLibrary()
{
    // Reuse the built-in transfer curves and primaries conversions, then
    // convert their linear Rec.709 result to AP1. Alpha bypasses both steps.
    const auto library = mx::createDocument();
    const auto standard = HdMtlxStdLibraries();
    library->importLibrary(standard);
    // MaterialX's OSL transform uses row vectors. GfColorSpace uses column vectors.
    const auto matrix = GfColorSpace(GfColorSpaceNames->LinearAP1)
                            .GetRGBToRGB(GfColorSpace(GfColorSpaceNames->LinearRec709))
                            .GetTranspose();
    const mx::Matrix33 transform(matrix[0][0], matrix[0][1], matrix[0][2], matrix[1][0], matrix[1][1], matrix[1][2],
                                 matrix[2][0], matrix[2][1], matrix[2][2]);
    const std::string suffix = "_to_lin_rec709";

    auto addTransform = [&](const std::string& source, bool hasConversion) {
        const auto category = source + "_to_acescg";
        const auto name = "rendering_space_" + category;
        const auto def = library->addNodeDef(name + "_color3", "color3", category);
        def->addInput("in", "color3");
        const auto graph = library->addNodeGraph(name + "_graph3");
        graph->setNodeDefString(def->getName());
        const auto asVector = graph->addNode("convert", "asVector", "vector3");
        auto vectorInput = asVector->addInput("in", "color3");
        if (hasConversion) {
            const auto decode = graph->addNode(source + suffix, "decode", "color3");
            decode->addInput("in", "color3")->setInterfaceName("in");
            vectorInput->setConnectedNode(decode);
        }
        else
            vectorInput->setInterfaceName("in");
        const auto convert = graph->addNode("transformmatrix", "convertPrimaries", "vector3");
        convert->addInput("in", "vector3")->setConnectedNode(asVector);
        convert->setInputValue("mat", transform);
        const auto asColor = graph->addNode("convert", "asColor", "color3");
        asColor->addInput("in", "vector3")->setConnectedNode(convert);
        graph->addOutput("out", "color3")->setConnectedNode(asColor);

        const auto alphaDef = library->addNodeDef(name + "_color4", "color4", category);
        alphaDef->addInput("in", "color4");
        const auto alphaGraph = library->addNodeGraph(name + "_graph4");
        alphaGraph->setNodeDefString(alphaDef->getName());
        const auto rgb = alphaGraph->addNode("convert", "rgb", "color3");
        rgb->addInput("in", "color4")->setInterfaceName("in");
        const auto converted = alphaGraph->addNode(category, "converted", "color3");
        converted->addInput("in", "color3")->setConnectedNode(rgb);
        const auto alpha = alphaGraph->addNode("extract", "alpha", "float");
        alpha->addInput("in", "color4")->setInterfaceName("in");
        alpha->setInputValue("index", 3);
        const auto rgba = alphaGraph->addNode("combine2", "rgba", "color4");
        rgba->addInput("in1", "color3")->setConnectedNode(converted);
        rgba->addInput("in2", "float")->setConnectedNode(alpha);
        alphaGraph->addOutput("out", "color4")->setConnectedNode(rgba);
    };

    addTransform("lin_rec709", false);
    for (const auto& def : standard->getNodeDefs()) {
        const auto category = def->getNodeString();
        if (!TfStringEndsWith(category, suffix) || def->getType() != "color3" || category == "acescg" + suffix)
            continue;
        addTransform(category.substr(0, category.size() - suffix.size()), true);
    }
    return library;
}

mx::DocumentPtr
MaterialXLibrary(const TfToken& colorSpace)
{
    if (std::string_view(MaterialXTarget(colorSpace)) == "acescg") {
        static const auto library = CreateAcesLibrary();
        return library;
    }
    return HdMtlxStdLibraries();
}

void
ConvertTerminalColors(HdMaterialNetworkInterface* network, const TfToken& terminal, const TfToken& colorSpace)
{
    const auto target = GfColorSpace(std::string_view(MaterialXTarget(colorSpace)) == "acescg"
                                         ? GfColorSpaceNames->LinearAP1
                                         : GfColorSpaceNames->LinearRec709);
    for (const auto& name : network->GetAuthoredNodeParameterNames(terminal)) {
        const auto param = network->GetNodeParameterData(terminal, name);
        if (param.colorSpace.IsEmpty() || !GfColorSpace::IsValid(param.colorSpace))
            continue;
        const auto source = GfColorSpace(param.colorSpace);
        if (param.value.IsHolding<GfVec3f>()) {
            const auto rgb = target.Convert(source, param.value.UncheckedGet<GfVec3f>()).GetRGB();
            network->SetNodeParameterValue(terminal, name, VtValue(rgb));
        }
        else if (param.value.IsHolding<GfVec4f>()) {
            const auto rgba = param.value.UncheckedGet<GfVec4f>();
            const auto rgb = target.Convert(source, GfVec3f(rgba[0], rgba[1], rgba[2])).GetRGB();
            network->SetNodeParameterValue(terminal, name, VtValue(GfVec4f(rgb[0], rgb[1], rgb[2], rgba[3])));
        }
    }
}

}  // namespace HdPrman_MaterialColorSpace
PXR_NAMESPACE_CLOSE_SCOPE
