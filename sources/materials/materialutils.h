// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell
// https://github.com/mikaelsundell/stageviz

#pragma once

#include "stageviz.h"
#include <QHash>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/vt/value.h>
#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/sdf/path.h>
#include <pxr/usd/sdf/types.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usdShade/connectableAPI.h>
#include <pxr/usd/usdShade/material.h>
#include <pxr/usd/usdShade/output.h>
#include <pxr/usd/usdShade/shader.h>

PXR_NAMESPACE_USING_DIRECTIVE

namespace stageviz {

/**
 * @struct MaterialParameters
 * @brief Canonical material parameters used by Stageviz material editing and fallback rendering.
 *
 * The structure provides a common parameter set across supported preview and
 * MaterialX surface shaders. Values are initialized to neutral defaults.
 */
struct MaterialParameters {
    GfVec3f baseColor { 0.5f, 0.5f, 0.5f };
    float metalness = 0.0f;
    float roughness = 0.4f;
    float specular = 0.5f;
    float ior = 1.5f;
    float coat = 0.0f;
    float coatRoughness = 0.1f;
    float opacity = 1.0f;
    float transmission = 0.0f;
    GfVec3f transmissionColor { 1.0f, 1.0f, 1.0f };
};

/**
 * @struct MaterialInputInfo
 * @brief Describes one shader input exposed by the material inspector.
 *
 * The structure combines composed USD state with NodeDef metadata so the UI can
 * distinguish authored values, defaults, declared-but-unauthored inputs,
 * connections, and enum options.
 */
struct MaterialInputInfo {
    QString parameter;
    QString label;
    QString group;
    SdfPath inputPath;
    TfToken inputName;
    SdfValueTypeName typeName;
    VtValue value;
    bool hasValue = false;
    enum class TextureColorSpace { None, MaterialX, PreviewSurface };
    TextureColorSpace textureColorSpace = TextureColorSpace::None;
    QString colorSpace;
    QString localColorSpace;

    /**
     * @brief NodeDef-declared default kept separately from the effective value.
     */
    VtValue defaultValue;
    bool hasDefaultValue = false;

    /**
     * @brief True when the input has an authored or composed USD value opinion.
     */
    bool hasAuthoredValue = false;

    /**
     * @brief True when the input is declared by the shader definition.
     */
    bool declared = false;

    bool connected = false;
    SdfPath sourcePrimPath;
    TfToken sourceName;
    QString sourceShaderId;
    QStringList options;

    // Numeric editor metadata from MaterialX NodeDefs / Sdr shader properties.
    // Hard limits constrain authored values. Soft limits describe the preferred
    // interactive UI range without changing the valid authored domain.
    bool hasUiMin = false;
    bool hasUiMax = false;
    bool hasUiSoftMin = false;
    bool hasUiSoftMax = false;
    bool hasUiStep = false;
    double uiMin = 0.0;
    double uiMax = 0.0;
    double uiSoftMin = 0.0;
    double uiSoftMax = 0.0;
    double uiStep = 0.0;

    /**
     * @brief Returns true when the input type is float.
     */
    bool isFloat() const { return typeName == SdfValueTypeNames->Float; }

    /**
     * @brief Returns true when the input type is color3f.
     */
    bool isColor3() const { return typeName == SdfValueTypeNames->Color3f; }
};

/**
 * @struct MaterialNodeInfo
 * @brief Lightweight description of one node in a material network.
 */
struct MaterialNodeInfo {
    SdfPath path;
    QString name;
    QString shaderId;
    QString typeLabel;
    QList<MaterialInputInfo> inputs;
};

/**
 * @struct MaterialXPortDefinition
 * @brief Describes one input or output declared by a MaterialX NodeDef.
 */
struct MaterialXPortDefinition {
    QString name;
    QString type;
    QString value;
    QString label;
    QString group;
    QStringList enumValues;

    bool hasUiMin = false;
    bool hasUiMax = false;
    bool hasUiSoftMin = false;
    bool hasUiSoftMax = false;
    bool hasUiStep = false;
    double uiMin = 0.0;
    double uiMax = 0.0;
    double uiSoftMin = 0.0;
    double uiSoftMax = 0.0;
    double uiStep = 0.0;
};

/**
 * @struct MaterialXNodeDefinition
 * @brief MaterialX NodeDef discovered from the installed MaterialX libraries.
 */
struct MaterialXNodeDefinition {
    QString nodeDef;
    QString node;
    QString group;
    QString outputType;
    QList<MaterialXPortDefinition> inputs;
    QList<MaterialXPortDefinition> outputs;
};

/**
 * @struct ShaderNodeDefinition
 * @brief Curated built-in USD Preview Surface helper-node definition.
 */
struct ShaderNodeDefinition {
    QString shaderId;
    QString node;
    QString group;
    TfToken outputName;
    SdfValueTypeName outputType;
};

/**
 * @struct MaterialEntry
 * @brief Describes one material discovered on the current USD stage.
 *
 * The entry identifies the material and its connected surface shader, stores
 * canonical material parameters, and keeps resolved input metadata used by the
 * browser and property editor.
 */
struct MaterialEntry {
    SdfPath materialPath;
    SdfPath shaderPath;
    QString name;
    QString shaderId;
    QMap<QString, std::pair<SdfPath, QString>> surfaceOutputs;
    /**
     * @brief Identifiers of layers contributing opinions to the material prim.
     */
    QStringList layerIdentifiers;
    /**
     * @brief Layer containing the material definition, independent of stronger overrides.
     */
    QString definingLayerIdentifier;
    /**
     * @brief Source stage root used to describe layer provenance in the browser.
     */
    QString rootLayerIdentifier;

    MaterialParameters parameters;
    QHash<QString, MaterialInputInfo> inputs;
};

/**
 * @class MaterialUtils
 * @brief Shared USD, UsdShade, MaterialX, and material-network utilities.
 *
 * MaterialUtils centralizes material discovery, shader inspection, NodeDef
 * metadata, type/default conversion, node compatibility helpers, material
 * creation, and MaterialX import. The functions are stateless from the caller's
 * perspective; internal lookup caches may be used for static shader definitions.
 */
class MaterialUtils {
public:
    /**
     * @brief Returns the material's connected surface shader.
     * @param material Material to inspect.
     * @param shaderId Optional destination for the authored shader identifier.
     */
    static UsdShadeShader surfaceShader(const UsdShadeMaterial& material, QString* shaderId = nullptr);

    /**
     * @brief Reads canonical Stageviz material parameters from a shader.
     */
    static MaterialParameters readParameters(const UsdShadeShader& shader, const QString& shaderId);

    /**
     * @brief Collects materials available on a stage.
     */
    static QList<MaterialEntry> sceneMaterials(UsdStageRefPtr stage);

    /**
     * @brief Reads one material entry without traversing the complete stage.
     *
     * This is the incremental counterpart to sceneMaterials() and is intended
     * for notice-driven updates of already-known material paths.
     */
    static bool materialEntry(UsdStageRefPtr stage, const SdfPath& materialPath, MaterialEntry* entry);

    /**
     * @brief Builds a compact composed layer containing only one material network.
     *
     * The snapshot preserves the material, all descendant shader/node-graph prims,
     * and recursively connected upstream nodes. It intentionally excludes unrelated
     * scene geometry so swatch rendering never needs to flatten the complete stage.
     * Asset inputs are resolved to absolute paths when possible so anonymous preview
     * layers retain the same texture lookup behavior as the source stage.
     *
     * @param stage Source composed USD stage.
     * @param materialPath Material prim to capture.
     * @param error Receives a failure reason.
     * @return Anonymous layer containing the compact material network.
     */
    static SdfLayerRefPtr materialNetworkLayer(UsdStageRefPtr stage, const SdfPath& materialPath, QString& error);

    /**
     * @brief Returns a human-readable shader type label.
     */
    static QString shaderTypeLabel(const QString& shaderId);

    /**
     * @brief Returns whether a canonical parameter is supported by a material entry.
     */
    static bool isSupportedParameter(const MaterialEntry& entry, const QString& parameter);

    /**
     * @brief Returns the shader input name mapped to a canonical parameter.
     */
    static TfToken inputName(const MaterialEntry& entry, const QString& parameter);

    /**
     * @brief Returns the USD property path mapped to a canonical parameter.
     */
    static SdfPath inputPath(const MaterialEntry& entry, const QString& parameter);

    /**
     * @brief Returns metadata for a canonical material parameter.
     */
    static const MaterialInputInfo* inputInfo(const MaterialEntry& entry, const QString& parameter);

    /**
     * @brief Inspects any UsdShade connectable node.
     *
     * The result combines authored USD state with declared shader-definition
     * inputs so unauthored NodeDef inputs can still be displayed and edited.
     */
    static MaterialNodeInfo nodeInfo(UsdStageRefPtr stage, const SdfPath& nodePath);

    /**
     * @brief Returns authored enum values from USD or shader-definition metadata.
     *
     * Supports USD allowedTokens, Sdr options, and MaterialX input enums.
     *
     * @param attribute Attribute whose legal choices should be inspected.
     * @return Enum values, or an empty list for free-form inputs.
     */
    static QStringList inputOptions(const UsdAttribute& attribute);

    /**
     * @brief Returns the authored shader identifier for a UsdShadeShader prim.
     */
    static QString shaderId(const UsdPrim& prim);

    /**
     * @brief Resolves an input connection through intermediate node graphs.
     */
    static bool resolveSource(const UsdShadeInput& input, UsdShadeConnectableAPI* source, TfToken* sourceName,
                              UsdShadeAttributeType* sourceType);

    /**
     * @brief Resolves an output connection through intermediate node graphs.
     * @param depth Current recursion depth used to prevent unbounded traversal.
     */
    static bool resolveOutput(const UsdShadeOutput& output, UsdShadeConnectableAPI* source, TfToken* sourceName,
                              UsdShadeAttributeType* sourceType, int depth = 0);

    /**
     * @brief Converts a MaterialX type name to the corresponding USD value type.
     */
    static SdfValueTypeName sdfTypeForMaterialX(const QString& type);

    /**
     * @brief Converts a textual MaterialX default into a typed VtValue.
     */
    static VtValue materialXDefaultValue(const QString& type, const QString& text);

    /**
     * @brief Authors the known interface and defaults for a USD Preview helper node.
     */
    static void authorUsdNodeDefaults(UsdShadeShader& shader, const QString& shaderId);

    /**
     * @brief Ensures a declared shader input has a USD attribute.
     *
     * This is used before authoring a value or connection to a NodeDef-declared
     * input that does not yet exist in the stage.
     */
    static bool ensureShaderInput(UsdStageRefPtr stage, const SdfPath& inputPath);

    /**
     * @brief Returns a compact recursive description of the network feeding an input.
     */
    static QStringList networkDescription(UsdStageRefPtr stage, const SdfPath& inputPath, int maxDepth = 4);

    /**
     * @brief Returns MaterialX NodeDefs discovered from installed library search paths.
     */
    static QList<MaterialXNodeDefinition> materialXNodeDefinitions();

    /**
     * @brief Maps a legacy MaterialX source-space name to its canonical USD token.
     */
    static QString canonicalMaterialXColorSpace(const QString& source);

    /**
     * @brief Lists MaterialX texture source spaces with direct transforms into Linear Rec.709.
     */
    static const QMap<QString, QString>& materialXTextureColorSpaces();

    /**
     * @brief Resolves one canonical MaterialX NodeDef from the discovered catalogue.
     *
     * The returned definition uses MaterialX XML for discovery/UI metadata and
     * Sdr for the authoritative UsdShade port interface and USD storage types.
     */
    static bool materialXNodeDefinition(const QString& nodeDef, MaterialXNodeDefinition* definition);

    /**
     * @brief Returns the USD storage type for a MaterialX NodeDef input or output.
     */
    static SdfValueTypeName materialXPortType(const MaterialXNodeDefinition& definition, const QString& portName,
                                              bool output);

    /**
     * @brief Authors a complete MaterialX shader interface from a canonical NodeDef.
     */
    static bool authorMaterialXNodeInterface(UsdShadeShader& shader, const MaterialXNodeDefinition& definition,
                                             QString& error);

    /**
     * @brief Returns MaterialX NodeDefs whose outputs are compatible with a target type.
     */
    static QList<MaterialXNodeDefinition> compatibleMaterialXNodes(const SdfValueTypeName& targetType);

    /**
     * @brief Returns the curated built-in USD Preview Surface helper nodes.
     */
    static QList<ShaderNodeDefinition> usdShaderNodes();

    /**
     * @brief Returns USD Preview helper nodes compatible with a target input type.
     */
    static QList<ShaderNodeDefinition> compatibleUsdShaderNodes(const SdfValueTypeName& targetType);

    /**
     * @brief Returns a unique material path and defines its container in the current edit target.
     */
    static SdfPath uniqueMaterialPath(UsdStageRefPtr stage, const QString& baseName = QStringLiteral("Material"));

    /**
     * @brief Creates a USD Preview Surface material.
     * @return Path of the created material, or an empty path on failure.
     */
    static SdfPath createPreviewSurfaceMaterial(UsdStageRefPtr stage);

    /**
     * @brief Creates a MaterialX Standard Surface material.
     * @return Path of the created material, or an empty path on failure.
     */
    static SdfPath createStandardSurfaceMaterial(UsdStageRefPtr stage);

    /**
     * @brief Creates a MaterialX OpenPBR Surface material.
     * @return Path of the created material, or an empty path on failure.
     */
    static SdfPath createOpenPBRSurfaceMaterial(UsdStageRefPtr stage);

    /**
     * @brief Creates a MaterialX glTF PBR material.
     *
     * @return Path of the created material, or an empty path on failure.
     */
    static SdfPath createGltfPbrMaterial(UsdStageRefPtr stage);

    /**
     * @brief Imports materials from a MaterialX file into the stage.
     *
     * @param stage Destination stage.
     * @param filename MaterialX document to import.
     * @param createdPaths Receives paths of created materials that resolve to a usable surface shader.
     * @param error Receives a failure reason, including unusable imported material-shell details when available.
     * @return True when at least one usable material network is imported.
     */
    static bool importMaterialX(UsdStageRefPtr stage, const QString& filename, QList<SdfPath>& createdPaths,
                                QString& error);

    /**
     * @brief Exports one MaterialX material network to a .mtlx document.
     *
     * The material must resolve to a MaterialX surface shader (ND_*). The
     * connected upstream MaterialX shader network is serialized without
     * modifying the USD stage.
     *
     * @param stage Source stage.
     * @param materialPath Path to the UsdShadeMaterial to export.
     * @param filename Destination .mtlx filename.
     * @param error Receives a failure reason.
     * @return True when the document was written successfully.
     */
    static bool exportMaterialX(UsdStageRefPtr stage, const SdfPath& materialPath, const QString& filename,
                                QString& error);
};

}  // namespace stageviz
