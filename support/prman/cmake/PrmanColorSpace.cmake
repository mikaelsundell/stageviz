# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 - present Mikael Sundell

# Adapt the pinned OpenUSD sources without modifying the dependency checkout.
function(stageviz_patch_hdprman_color sources_var)
    set(sources "${${sources_var}}")
    foreach(file IN ITEMS matfiltMaterialX.cpp matfiltMaterialX.h matfiltSceneIndexPlugins.cpp
            renderSettings.cpp renderDelegate.cpp)
        set(original "${CMAKE_CURRENT_SOURCE_DIR}/${file}")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${original}")
        file(READ "${original}" contents)
        if(file STREQUAL "matfiltMaterialX.cpp")
            stageviz_prman_replace(contents "#include \"hdPrman/matfiltMaterialX.h\""
                "#include \"matfiltMaterialX.h\"\n#include \"materialColorSpace.h\"")
            stageviz_prman_replace(contents "std::string const &mxNodeGraphName)\n{\n    // Initialize"
                "std::string const &mxNodeGraphName, const TfToken& colorSpace)\n{\n    // Initialize")
            stageviz_prman_replace(contents "cms->loadLibrary(HdMtlxStdLibraries());"
                "cms->loadLibrary(HdPrman_MaterialColorSpace::MaterialXLibrary(colorSpace));")
            stageviz_prman_replace(contents "targetColorSpaceOverride = \"lin_rec709\";"
                "targetColorSpaceOverride = HdPrman_MaterialColorSpace::MaterialXTarget(colorSpace);")
            stageviz_prman_replace(contents "std::set<TfToken> nodesToRemove)\n{"
                "std::set<TfToken> nodesToRemove, const TfToken& colorSpace)\n{")
            stageviz_prman_replace(contents "searchPath, nodesToKeep, nodesToRemove);"
                "searchPath, nodesToKeep, nodesToRemove, colorSpace);")
            stageviz_prman_replace(contents "shaderName, mxNodeName, mxNodeGraphName);"
                "shaderName, mxNodeName, mxNodeGraphName, colorSpace);")
            stageviz_prman_replace(contents "std::vector<std::string> *outputErrorMessages)"
                "std::vector<std::string> *outputErrorMessages, const TfToken& colorSpace)")
            stageviz_prman_replace(contents "nodesToKeep, nodesToRemove);\n        }"
                "nodesToKeep, nodesToRemove, colorSpace);\n        }")
            stageviz_prman_replace(contents "_TransformTerminalNode(netInterface, terminalNodeName);"
                "HdPrman_MaterialColorSpace::ConvertTerminalColors(netInterface, terminalNodeName, colorSpace);\n        _TransformTerminalNode(netInterface, terminalNodeName);")
        elseif(file STREQUAL "matfiltMaterialX.h")
            stageviz_prman_replace(contents "std::vector<std::string> *outputErrorMessages);"
                "std::vector<std::string> *outputErrorMessages, const TfToken& colorSpace);")
        elseif(file STREQUAL "matfiltSceneIndexPlugins.cpp")
            stageviz_prman_replace(contents "#include \"hdPrman/matfiltMaterialX.h\""
                "#include \"matfiltMaterialX.h\"\n#include \"materialColorSpace.h\"")
            stageviz_prman_replace(contents "_TransformMaterialXNetwork(\n    HdMaterialNetworkInterface *networkInterface)"
                "_TransformMaterialXNetwork(\n    HdMaterialNetworkInterface *networkInterface, const TfToken& colorSpace)")
            stageviz_prman_replace(contents "MatfiltMaterialX(networkInterface, &errors);"
                "MatfiltMaterialX(networkInterface, &errors, colorSpace);")
            stageviz_prman_replace(contents "return _TransformMaterialXNetwork;"
                [=[const auto input = _GetInputSceneIndex();
        return [input](HdMaterialNetworkInterface* network) {
            _TransformMaterialXNetwork(network, HdPrman_MaterialColorSpace::ActiveColorSpace(input));
        };]=])
        elseif(file STREQUAL "renderSettings.cpp")
            stageviz_prman_replace(contents "#include \"hdPrman/renderSettings.h\""
                "#include \"hdPrman/renderSettings.h\"\n#include \"materialColorSpace.h\"")
            stageviz_prman_replace(contents "if (*dirtyBits & HdRenderSettings::DirtyNamespacedSettings) {\n        // Note:"
                "if (*dirtyBits & (HdRenderSettings::DirtyNamespacedSettings | HdRenderSettings::DirtyRenderingColorSpace)) {\n        // Note:")
            stageviz_prman_replace(contents "_settingsOptions = _GenerateParamList(namespacedSettings);"
                [=[_settingsOptions = _GenerateParamList(namespacedSettings);
        if (const char* native = HdPrman_MaterialColorSpace::NativeColorSpace(GetRenderingColorSpace())) {
            _settingsOptions.SetString(RtUString("user:scenecolorspace"), RtUString(native));
        }]=])
            stageviz_prman_replace(contents "*dirtyBits & HdRenderSettings::DirtyNamespacedSettings) {\n        if (GetShutterInterval"
                "*dirtyBits & (HdRenderSettings::DirtyNamespacedSettings | HdRenderSettings::DirtyRenderingColorSpace)) {\n        if (GetShutterInterval")
            stageviz_prman_replace(contents "*dirtyBits & HdRenderSettings::DirtyFrameNumber) {"
                "*dirtyBits & HdRenderSettings::DirtyFrameNumber ||\n            *dirtyBits & HdRenderSettings::DirtyRenderingColorSpace) {")
        elseif(file STREQUAL "renderDelegate.cpp")
            stageviz_prman_replace(contents "_PopulateDefaultSettings(_settingDescriptors);"
                [=[_settingDescriptors.push_back({
        "USD rendering color space",
        TfToken("supportsUsdRenderingColorSpace"),
        VtValue(true)
    });
    _PopulateDefaultSettings(_settingDescriptors);]=])
        endif()
        set(patched "${CMAKE_CURRENT_BINARY_DIR}/${file}")
        file(CONFIGURE OUTPUT "${patched}" CONTENT "@contents@" @ONLY)
        list(REMOVE_ITEM sources "${file}")
        list(APPEND sources "${patched}")
    endforeach()
    # Both files that include the modified private declaration use the copy above.
    set(${sources_var} "${sources}" PARENT_SCOPE)
endfunction()

function(stageviz_prman_replace variable original replacement)
    string(FIND "${${variable}}" "${original}" offset)
    if(offset EQUAL -1)
        message(FATAL_ERROR "Unrecognized hdPrman source while matching ${original}")
    endif()
    string(REPLACE "${original}" "${replacement}" changed "${${variable}}")
    set(${variable} "${changed}" PARENT_SCOPE)
endfunction()

function(stageviz_patch_hdprman_dome_color variable)
    set(light "${${variable}}")
    if(NOT light MATCHES "#include [^\n]*materialColorSpace.h")
        string(PREPEND light "#include \"materialColorSpace.h\"\n#include \"pxr/imaging/hd/materialNetwork2Interface.h\"\n")
    endif()
    string(PREPEND light "#include \"pxr/base/arch/library.h\"\n#include \"pxr/base/gf/colorSpace.h\"\n")
    stageviz_prman_replace(light "    static const RtUString us_PxrEnvDayLight(\"PxrEnvDayLight\");\n    if (result->back().name"
        [=[    // The light parameter already contains the resolved RtxHioImage URI.
    // Include both spaces in RenderMan's texture key. Only wrap a native
    // texture when a conversion is needed.
    auto& terminal = result->back();
    if (terminal.name == RtUString("PxrDomeLight")) {
        HdMaterialNetwork2Interface network(id, &matNetwork2);
        const auto source = network.GetNodeParameterData(nodePath.GetToken(), HdLightTokens->textureFile).colorSpace;
        auto target = HdPrman_MaterialColorSpace::ActiveColorSpace(
            sceneDelegate->GetRenderIndex().GetTerminalSceneIndex());
        if (target.IsEmpty() || target == TfToken("lin_rec709"))
            target = GfColorSpaceNames->LinearRec709;
        else if (target == TfToken("acescg"))
            target = GfColorSpaceNames->LinearAP1;

        const RtUString mapName("lightColorMap");
        RtUString map;
        if (terminal.params.GetString(mapName, map) && !map.Empty()) {
            auto path = std::string(map.CStr());
            const bool convert = !source.IsEmpty() && source != GfColorSpaceNames->Data
                && source != GfColorSpaceNames->Raw && source != GfColorSpaceNames->Identity
                && source != GfColorSpaceNames->Unknown
                && GfColorSpace::IsValid(source) && GfColorSpace::IsValid(target);
            if (convert && source != target && !TfStringStartsWith(path, "rtxplugin:")
                && TfStringToLower(ArGetResolver().GetExtension(path)) == "tex") {
                const auto* param = static_cast<const HdPrman_RenderParam*>(
                    sceneDelegate->GetRenderIndex().GetRenderDelegate()->GetRenderParam());
                if (param && !param->IsXpu()) {
                    path = "rtxplugin:RtxHioImage" ARCH_LIBRARY_SUFFIX "?filename=" + path + "&nativeTexture=true";
                } else if (param && param->IsXpu()) {
                    TF_WARN("XPU cannot convert the native dome texture on <%s> from '%s' to '%s'. "
                            "Use a tagged EXR or a .tex in the rendering space.", id.GetText(),
                            source.GetText(), target.GetText());
                }
            }
            if (TfStringStartsWith(path, "rtxplugin:RtxHioImage") && !source.IsEmpty()) {
                if (source == GfColorSpaceNames->Data || source == GfColorSpaceNames->Raw
                    || source == GfColorSpaceNames->Identity) {
                    path += "&sourceColorSpace=raw";
                } else if (convert) {
                    path += "&sourceColorSpace=raw&usdSourceColorSpace=" + source.GetString()
                         + "&usdRenderingColorSpace=" + target.GetString();
                }
                terminal.params.SetString(mapName, RtUString(path.c_str()));
            }
        }
    }

    static const RtUString us_PxrEnvDayLight("PxrEnvDayLight");
    if (result->back().name]=])
    set(${variable} "${light}" PARENT_SCOPE)
endfunction()

function(stageviz_patch_rtx_hio_color sources_var)
    set(original "${CMAKE_CURRENT_SOURCE_DIR}/main.cpp")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${original}")
    file(READ "${original}" texture)
    string(PREPEND texture "#include \"pxr/base/gf/colorSpace.h\"\n#include <algorithm>\n")
    stageviz_prman_replace(texture "    bool flipped;\n" [=[    bool flipped;
    TfToken usdSourceColorSpace;
    TfToken usdRenderingColorSpace;
    std::string nativePath;
]=])
    stageviz_prman_replace(texture "    RixMessages* m_msgHandler;"
        [=[    RixMessages* m_msgHandler;
    RixTexture* m_nativeTexture;]=])
    stageviz_prman_replace(texture "(RixMessages *)rixCtx->GetRixInterface(k_RixMessages) : nullptr)"
        [=[(RixMessages *)rixCtx->GetRixInterface(k_RixMessages) : nullptr),
    m_nativeTexture(rixCtx ? static_cast<RixTexture*>(rixCtx->GetRixInterface(k_RixTexture)) : nullptr)]=])
    stageviz_prman_replace(texture "    HioImage::SourceColorSpace sourceColorSpace = HioImage::Auto;" [=[    HioImage::SourceColorSpace sourceColorSpace = HioImage::Auto;
    TfToken usdSource, usdTarget;
    bool nativeTexture = false;]=])
    stageviz_prman_replace(texture "        } else if (strcmp(tCtx.argv[i], \"sourceColorSpace\") == 0) {" [=[        } else if (strcmp(tCtx.argv[i], "usdSourceColorSpace") == 0) {
            usdSource = TfToken(tCtx.argv[i + 1]);
        } else if (strcmp(tCtx.argv[i], "usdRenderingColorSpace") == 0) {
            usdTarget = TfToken(tCtx.argv[i + 1]);
        } else if (strcmp(tCtx.argv[i], "nativeTexture") == 0) {
            nativeTexture = strcmp(tCtx.argv[i + 1], "true") == 0;
        } else if (strcmp(tCtx.argv[i], "sourceColorSpace") == 0) {]=])
    stageviz_prman_replace(texture "    // Open HioImage."
        [=[    if (nativeTexture) {
        if (!m_nativeTexture || filename.empty() || !GfColorSpace::IsValid(usdSource)
            || !GfColorSpace::IsValid(usdTarget))
            return 1;

        RixTexture::TxProperties properties;
        if (m_nativeTexture->AcquireTexture(RtUString(filename.c_str()), RixTexture::AtlasNone, properties))
            return 1;
        m_nativeTexture->ReleaseTexture(properties);
        if ((properties.nchannels != 3 && properties.nchannels != 4)
            || properties.width <= 0 || properties.height <= 0
            || (properties.type != RixTexture::TxProperties::texture
                && properties.type != RixTexture::TxProperties::latlong))
            return 1;

        tCtx.isLocked = false;
        tCtx.retryOnError = true;
        tCtx.numLayers = 1;
        tCtx.pyramidType = TextureCtx::k_MIP;
        tCtx.minRes = {1, 1};
        tCtx.maxRes = {properties.width, properties.height};
        tCtx.numChannels = properties.nchannels;
        tCtx.dataType = TextureCtx::k_Float;
        tCtx.sWrap = TextureCtx::k_Periodic;
        tCtx.tWrap = TextureCtx::k_Clamp;

        auto* data = new RtxHioImagePluginUserData();
        data->nativePath = filename;
        data->usdSourceColorSpace = usdSource;
        data->usdRenderingColorSpace = usdTarget;
        data->flipped = false;
        tCtx.userData = data;
        return 0;
    }

    // Open HioImage.]=])
    stageviz_prman_replace(texture "    // Wrapping mode.\n" [=[    const bool convert = !usdSource.IsEmpty() && !usdTarget.IsEmpty()
        && GfColorSpace::IsValid(usdSource) && GfColorSpace::IsValid(usdTarget)
        && (tCtx.numChannels == 3 || tCtx.numChannels == 4);
    if (convert)
        tCtx.dataType = TextureCtx::k_Float;

    // Wrapping mode.
]=])
    stageviz_prman_replace(texture "    data->image = image;" [=[    data->image = image;
    if (convert) {
        data->usdSourceColorSpace = usdSource;
        data->usdRenderingColorSpace = usdTarget;
    }]=])
    stageviz_prman_replace(texture "            level.depth = data->image->GetBytesPerPixel();\n            level.format = data->image->GetFormat();"
        [=[            if (data->image) {
                level.depth = data->image->GetBytesPerPixel();
                level.format = data->image->GetFormat();
            }
            if (!data->usdRenderingColorSpace.IsEmpty()) {
                level.format = HioGetFormat(tCtx.numChannels, HioTypeFloat, false);
                level.depth = sizeof(float) * tCtx.numChannels;
            }]=])
    stageviz_prman_replace(texture "            data->image->Read(level);\n            data->mipLevels.push_back(level);" [=[            bool read = false;
            if (data->image) {
                read = data->image->Read(level);
            } else {
                int mip = 0;
                auto size = tCtx.maxRes;
                while (size.X > level.width || size.Y > level.height) {
                    size.X = std::max(1, size.X / 2);
                    size.Y = std::max(1, size.Y / 2);
                    ++mip;
                }
                if (size.X == level.width && size.Y == level.height) {
                    RixTexture::TxProperties properties;
                    if (!m_nativeTexture->AcquireTexture(RtUString(data->nativePath.c_str()),
                                                        RixTexture::AtlasNone, properties)) {
                        if (properties.width == tCtx.maxRes.X && properties.height == tCtx.maxRes.Y
                            && properties.nchannels == tCtx.numChannels) {
                            RixTexture::TxParams params;
                            params.nchannels = tCtx.numChannels;
                            read = m_nativeTexture->TextureData(properties, params, mip, 0, level.data) == 0;
                        }
                        m_nativeTexture->ReleaseTexture(properties);
                    }
                }
            }
            if (!read) {
                delete[] static_cast<char*>(level.data);
                return 1;
            }
            if (!data->usdRenderingColorSpace.IsEmpty()) {
                const GfColorSpace source(data->usdSourceColorSpace);
                const GfColorSpace target(data->usdRenderingColorSpace);
                TfSpan<float> pixels(static_cast<float*>(level.data),
                    size_t(level.width) * level.height * tCtx.numChannels);
                // In OpenUSD 25.11 the span methods take the destination.
                if (tCtx.numChannels == 4)
                    source.ConvertRGBASpan(target, pixels);
                else
                    source.ConvertRGBSpan(target, pixels);
            }
            data->mipLevels.push_back(level);]=])
    stageviz_prman_replace(texture "const int numBytes = level.width * level.height * level.depth;"
        "const size_t numBytes = size_t(level.width) * level.height * level.depth;")
    stageviz_prman_replace(texture "const HioType channelType = HioGetHioType(data->image->GetFormat());"
        "const HioType channelType = HioGetHioType(level.format);")
    stageviz_prman_replace(texture "if (data->image->IsColorSpaceSRGB()) {"
        "if (data->image && data->usdRenderingColorSpace.IsEmpty() && data->image->IsColorSpaceSRGB()) {")
    set(patched "${CMAKE_CURRENT_BINARY_DIR}/main.cpp")
    file(CONFIGURE OUTPUT "${patched}" CONTENT "@texture@" @ONLY)
    set(${sources_var} "${patched}" PARENT_SCOPE)
endfunction()
