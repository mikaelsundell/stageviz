// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 - present Mikael Sundell
#include "colormanagement.h"
#include "perfscope.h"
#include <OpenColorIO/OpenColorIO.h>
#include <QDebug>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <algorithm>
#include <cmath>
#include <pxr/imaging/hdx/fullscreenShader.h>
#include <pxr/imaging/hgi/hgi.h>
#include <pxr/imaging/hgi/sampler.h>
#include <pxr/imaging/hgi/shaderFunctionDesc.h>
#include <pxr/imaging/hgi/tokens.h>
#include <pxr/usd/usdGeom/camera.h>
#include <string>
#include <vector>

namespace OCIO = OCIO_NAMESPACE;

namespace stageviz {

namespace {
    const char* ocioRenderingSpace(RenderingSpace space)
    {
        return space == RenderingSpace::ACEScg ? "ACEScg" : "Linear Rec.709 (sRGB)";
    }
}  // namespace

TfToken
renderingSpaceToken(RenderingSpace space)
{
    return space == RenderingSpace::ACEScg ? TfToken("lin_ap1_scene") : TfToken("lin_rec709_scene");
}

std::optional<RenderingSpace>
parseRenderingSpace(const TfToken& token)
{
    if (token.IsEmpty() || token == renderingSpaceToken(RenderingSpace::LinearRec709) || token == TfToken("lin_rec709"))
        return RenderingSpace::LinearRec709;
    if (token == renderingSpaceToken(RenderingSpace::ACEScg) || token == TfToken("acescg"))
        return RenderingSpace::ACEScg;
    return std::nullopt;
}

std::array<float, 8>
renderingSpaceChromaticities(RenderingSpace space)
{
    // Keep the original AP1 primaries and ACES white point. OpenUSD 25.11's GfColorSpace uses D65-adapted AP1.
    constexpr std::array<float, 8> acesCg { 0.713f, 0.293f, 0.165f, 0.830f, 0.128f, 0.044f, 0.32168f, 0.33767f };
    constexpr std::array<float, 8> rec709 { 0.640f, 0.330f, 0.300f, 0.600f, 0.150f, 0.060f, 0.3127f, 0.3290f };
    return space == RenderingSpace::ACEScg ? acesCg : rec709;
}

float
srgbToLinear(float value)
{
    return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
}

float
linearToSrgb(float value)
{
    return value <= 0.0031308f ? value * 12.92f : 1.055f * std::pow(value, 1.0f / 2.4f) - 0.055f;
}

float
cameraExposureScale(const UsdGeomCamera& camera, UsdTimeCode time)
{
    const float scale = camera ? camera.ComputeLinearExposureScale(time) : 1.0f;
    return std::isfinite(scale) && scale >= 0.0f ? scale : 1.0f;
}

class ColorTransformPrivate {
public:
    explicit ColorTransformPrivate(Hgi* hgi);
    ~ColorTransformPrivate();
    void clear();
    void addTexture(HgiShaderFunctionDesc& fragment, std::string& code, std::string& arguments, const char* textureName,
                    const char* samplerName, const float* values, const GfVec3i& size, int dimensions, int channels,
                    OCIO::Interpolation interpolation);

    static void replaceAll(std::string& text, const std::string& from, const std::string& to);

    static OCIO::ConstConfigRcPtr config();
    static QString configName();
    static QStringList views();
    static OCIO::DisplayViewTransformRcPtr displayTransform(const ColorManagementSettings& settings);
    static OCIO::ConstCPUProcessorRcPtr displayProcessor(const ColorManagementSettings& settings);
    static QImage displayImage(const QImage& linear, const ColorManagementSettings& settings);

    struct Data {
        Hgi* hgi = nullptr;
        std::unique_ptr<HdxFullscreenShader> shader;
        HgiTextureHandleVector textures;
        HgiSamplerHandleVector samplers;
        QString view;
        RenderingSpace renderingSpace = RenderingSpace::LinearRec709;
        HgiFormat format = HgiFormatInvalid;
        bool valid = false;
    } d;
};

ColorTransformPrivate::ColorTransformPrivate(Hgi* hgi) { d.hgi = hgi; }

ColorTransformPrivate::~ColorTransformPrivate() { clear(); }

void
ColorTransformPrivate::clear()
{
    d.shader.reset();
    for (auto& texture : d.textures)
        d.hgi->DestroyTexture(&texture);
    for (auto& sampler : d.samplers)
        d.hgi->DestroySampler(&sampler);
    d.textures.clear();
    d.samplers.clear();
}

void
ColorTransformPrivate::addTexture(HgiShaderFunctionDesc& fragment, std::string& code, std::string& arguments,
                                  const char* textureName, const char* samplerName, const float* values,
                                  const GfVec3i& size, int dimensions, int channels, OCIO::Interpolation interpolation)
{
    const size_t pixels = size_t(size[0]) * size[1] * size[2];
    std::vector<float> rgba;
    if (channels == 3) {
        rgba.resize(pixels * 4);
        for (size_t i = 0; i < pixels; ++i) {
            for (int c = 0; c < 3; ++c)
                rgba[i * 4 + c] = values[i * 3 + c];
            rgba[i * 4 + 3] = 1.0f;
        }
        values = rgba.data();
        channels = 4;
    }
    HgiTextureDesc texture;
    texture.debugName = textureName;
    texture.type = dimensions == 3 ? HgiTextureType3D : dimensions == 1 ? HgiTextureType1D : HgiTextureType2D;
    texture.dimensions = size;
    texture.format = channels == 1 ? HgiFormatFloat32 : HgiFormatFloat32Vec4;
    texture.usage = HgiTextureUsageBitsShaderRead;
    texture.initialData = values;
    texture.pixelsByteSize = pixels * channels * sizeof(float);
    d.textures.push_back(d.hgi->CreateTexture(texture));
    HgiSamplerDesc sampler;
    sampler.debugName = samplerName;
    sampler.magFilter = sampler.minFilter = interpolation == OCIO::INTERP_NEAREST ? HgiSamplerFilterNearest
                                                                                  : HgiSamplerFilterLinear;
    sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = HgiSamplerAddressModeClampToEdge;
    d.samplers.push_back(d.hgi->CreateSampler(sampler));
    HgiShaderFunctionAddTexture(&fragment, textureName, uint32_t(d.textures.size()), dimensions, texture.format);
    if (d.hgi->GetAPIName() == HgiTokens->Metal) {
        arguments += "textureBind_" + std::string(textureName) + ", samplerBind_" + textureName + ", ";
    }
    else {
        // OCIO declares unbound samplers; Hgi supplies declarations with explicit bindings.
        const auto at = code.find(samplerName);
        if (at != std::string::npos) {
            const auto begin = code.rfind('\n', at);
            const auto end = code.find('\n', at);
            code.erase(begin == std::string::npos ? 0 : begin,
                       (end == std::string::npos ? code.size() : end) - (begin == std::string::npos ? 0 : begin));
        }
        replaceAll(code, samplerName, textureName);
    }
}


OCIO::ConstConfigRcPtr
ColorTransformPrivate::config()
{
    static const auto value = OCIO::Config::CreateFromBuiltinConfig(configName().toUtf8().constData());
    return value;
}

QString
ColorTransformPrivate::configName()
{
    return QStringLiteral("studio-config-v2.2.0_aces-v1.3_ocio-v2.4");
}

GfVec4f
renderingColorFromSrgb(const QColor& color, RenderingSpace space)
{
    GfVec4f result(srgbToLinear(color.redF()), srgbToLinear(color.greenF()), srgbToLinear(color.blueF()),
                   color.alphaF());
    if (space == RenderingSpace::ACEScg) {
        static const auto processor = ColorTransformPrivate::config()
                                          ->getProcessor(ocioRenderingSpace(RenderingSpace::LinearRec709),
                                                         ocioRenderingSpace(space))
                                          ->getDefaultCPUProcessor();
        processor->applyRGB(result.data());
    }
    return result;
}

QColor
displayColorFromSrgb(const QColor& color, const ColorManagementSettings& settings)
{
    if (!color.isValid())
        return {};

    // Preview the straight color even when the background carries coverage.
    // A one-pixel image uses the same exposure, view, gamma, and byte encoding as IPR.
    QImage linear(1, 1, QImage::Format_RGBA32FPx4_Premultiplied);
    if (linear.isNull())
        return {};
    const auto scene = renderingColorFromSrgb(color, settings.renderingSpace);
    auto* rgba = reinterpret_cast<float*>(linear.bits());
    rgba[0] = scene[0];
    rgba[1] = scene[1];
    rgba[2] = scene[2];
    rgba[3] = 1.0f;
    const auto display = colorManagementImage(linear, settings);
    if (display.isNull())
        return {};
    QColor result = display.pixelColor(0, 0);
    result.setAlphaF(color.alphaF());
    return result;
}

QStringList
ColorTransformPrivate::views()
{
    QStringList result;
    const auto value = config();
    for (int i = 0; i < value->getNumViews("sRGB - Display"); ++i)
        result.append(QString::fromUtf8(value->getView("sRGB - Display", i)));
    return result;
}

void
ColorTransformPrivate::replaceAll(std::string& text, const std::string& from, const std::string& to)
{
    size_t offset = 0;
    while ((offset = text.find(from, offset)) != std::string::npos) {
        text.replace(offset, from.size(), to);
        offset += to.size();
    }
}

OCIO::DisplayViewTransformRcPtr
ColorTransformPrivate::displayTransform(const ColorManagementSettings& settings)
{
    const auto transform = OCIO::DisplayViewTransform::Create();
    transform->setSrc(ocioRenderingSpace(settings.renderingSpace));
    transform->setDisplay("sRGB - Display");
    transform->setView(settings.view.toUtf8().constData());
    return transform;
}

OCIO::ConstCPUProcessorRcPtr
ColorTransformPrivate::displayProcessor(const ColorManagementSettings& settings)
{
    // Share the four immutable view processors across material renderers. OCIO's
    // CPU optimization/LUT setup must not repeat for every visible shaderball.
    static QMutex mutex;
    static QHash<QString, OCIO::ConstCPUProcessorRcPtr> processors;
    QMutexLocker lock(&mutex);
    const auto space = ocioRenderingSpace(settings.renderingSpace);
    const QString key = QString::fromLatin1(space) + QLatin1Char('/') + settings.view;
    const auto cached = processors.constFind(key);
    if (cached != processors.cend())
        return cached.value();
    const auto processor = config()->getProcessor(displayTransform(settings))->getDefaultCPUProcessor();
    processors.insert(key, processor);
    return processor;
}

QImage
ColorTransformPrivate::displayImage(const QImage& linear, const ColorManagementSettings& settings)
{
    if (linear.isNull() || linear.format() != QImage::Format_RGBA32FPx4_Premultiplied)
        return {};
    PerfScope scope("color_management.cpu_display_transform");
    try {
        const float exposure = settings.cameraExposure * std::exp2(settings.exposure);
        const float inverseGamma = 1.0f / settings.gamma;
        QImage image = linear.copy();
        if (image.isNull())
            return {};
        for (int y = 0; y < image.height(); ++y) {
            auto* row = reinterpret_cast<float*>(image.scanLine(y));
            for (int x = 0; x < image.width(); ++x) {
                float* pixel = row + x * 4;
                for (int c = 0; c < 3; ++c)
                    pixel[c] = pixel[3] > 0.0f ? (pixel[c] / pixel[3]) * exposure : 0.0f;
            }
        }
        if (settings.view != QStringLiteral("Raw")) {
            const auto processor = displayProcessor(settings);
            OCIO::PackedImageDesc pixels(image.bits(), image.width(), image.height(), 4, OCIO::BIT_DEPTH_F32,
                                         sizeof(float), 4 * sizeof(float), image.bytesPerLine());
            processor->apply(pixels);
        }
        QImage display(image.size(), QImage::Format_RGBA8888_Premultiplied);
        if (display.isNull())
            return {};
        const auto encode = [](float value) {
            return uchar(qRound(255.0f * std::clamp(std::isnan(value) ? 0.0f : value, 0.0f, 1.0f)));
        };
        for (int y = 0; y < image.height(); ++y) {
            const auto* row = reinterpret_cast<const float*>(image.constScanLine(y));
            auto* output = display.scanLine(y);
            for (int x = 0; x < image.width(); ++x) {
                const auto* pixel = row + x * 4;
                for (int c = 0; c < 3; ++c) {
                    float value = pixel[c];
                    if (inverseGamma != 1.0f)
                        value = std::copysign(std::pow(std::abs(value), inverseGamma), value);
                    output[x * 4 + c] = std::min(encode(value * pixel[3]), encode(pixel[3]));
                }
                output[x * 4 + 3] = encode(pixel[3]);
            }
        }
        return display;
    } catch (const std::exception& error) {
        qWarning() << "CPU OCIO display transform failed:" << error.what();
        return {};
    }
}

QImage
colorManagementImage(const QImage& linear, const QString& view)
{
    return colorManagementImage(linear, ColorManagementSettings { 0.0f, 1.0f, view });
}

QImage
colorManagementImage(const QImage& linear, const ColorManagementSettings& settings)
{
    return ColorTransformPrivate::displayImage(linear, settings);
}

QString
colorManagementConfig()
{
    return ColorTransformPrivate::configName();
}

QStringList
colorManagementViews()
{
    return ColorTransformPrivate::views();
}

ColorTransform::ColorTransform(Hgi* hgi)
    : p(new ColorTransformPrivate(hgi))
{}
ColorTransform::~ColorTransform() = default;

bool
ColorTransform::prepare(const ColorManagementSettings& settings, HgiFormat format)
{
    if (p->d.view == settings.view && p->d.renderingSpace == settings.renderingSpace && p->d.format == format)
        return p->d.valid;
    PerfScope scope("color_management.program.create");
    p->clear();
    p->d.view = settings.view;
    p->d.renderingSpace = settings.renderingSpace;
    p->d.format = format;
    p->d.valid = false;
    try {
        HgiShaderFunctionDesc fragment;
        fragment.debugName = "Stageviz OCIO Display";
        fragment.shaderStage = HgiShaderStageFragment;
        HgiShaderFunctionAddStageInput(&fragment, "uvOut", "vec2");
        HgiShaderFunctionAddStageOutput(&fragment, "hd_FragColor", "vec4");
        HgiShaderFunctionAddTexture(&fragment, "colorIn", 0, 2, format);
        HgiShaderFunctionAddConstantParam(&fragment, "uExposureScale", "float");
        HgiShaderFunctionAddConstantParam(&fragment, "uInverseGamma", "float");
        std::string code;
        std::string arguments;
        if (settings.view != QStringLiteral("Raw")) {
            const auto processor = p->config()->getProcessor(p->displayTransform(settings))->getDefaultGPUProcessor();
            auto desc = OCIO::GpuShaderDesc::CreateShaderDesc();
            desc->setFunctionName("stagevizDisplay");
            desc->setResourcePrefix("stagevizOcio");
            desc->setLanguage(p->d.hgi->GetAPIName() == HgiTokens->Metal ? OCIO::GPU_LANGUAGE_MSL_2_0
                                                                         : OCIO::GPU_LANGUAGE_GLSL_4_0);
            processor->extractGpuShaderInfo(desc);
            // The pinned built-in views contain static transforms. Exposure/gamma
            // are separate shader constants so adjusting them never recompiles OCIO.
            if (desc->getNumUniforms() != 0)
                throw OCIO::Exception("Unexpected dynamic uniforms in bundled OCIO view");
            code = desc->getShaderText();
            for (unsigned i = 0; i < desc->getNum3DTextures(); ++i) {
                const char *name, *sampler;
                unsigned edge;
                OCIO::Interpolation interpolation;
                const float* values;
                desc->get3DTexture(i, name, sampler, edge, interpolation);
                desc->get3DTextureValues(i, values);
                p->addTexture(fragment, code, arguments, name, sampler, values, GfVec3i(edge), 3, 3, interpolation);
            }
            for (unsigned i = 0; i < desc->getNumTextures(); ++i) {
                const char *name, *sampler;
                unsigned width, height;
                OCIO::GpuShaderCreator::TextureType channels;
                OCIO::GpuShaderCreator::TextureDimensions dimensions;
                OCIO::Interpolation interpolation;
                const float* values;
                desc->getTexture(i, name, sampler, width, height, channels, dimensions, interpolation);
                desc->getTextureValues(i, values);
                p->addTexture(fragment, code, arguments, name, sampler, values, GfVec3i(width, height, 1),
                              dimensions == OCIO::GpuShaderCreator::TEXTURE_1D ? 1 : 2,
                              channels == OCIO::GpuShaderCreator::TEXTURE_RED_CHANNEL ? 1 : 3, interpolation);
            }
        }
        code += "\nvoid main() {\nvec4 color = HgiGet_colorIn(uvOut);\nfloat alpha = color.a;\n";
        // Hydra resolves coverage into premultiplied RGBA. Transform straight
        // RGB, then restore coverage so transparent surfaces do not get dark rims.
        code += "if (alpha > 0.0) { color.rgb /= alpha; }\ncolor.rgb *= uExposureScale;\n";
        if (settings.view != QStringLiteral("Raw"))
            code += "color = stagevizDisplay(" + arguments + "color);\n";
        code
            += "if (uInverseGamma != 1.0) { color.rgb = sign(color.rgb) * pow(abs(color.rgb), vec3(uInverseGamma)); }\n";
        code += "hd_FragColor = vec4(color.rgb * alpha, alpha);\n}\n";
        fragment.shaderCode = code.c_str();
        p->d.shader = std::make_unique<HdxFullscreenShader>(p->d.hgi, "Stageviz OCIO Display");
        HgiDepthStencilState depth;
        depth.depthTestEnabled = depth.depthWriteEnabled = false;
        p->d.shader->SetDepthState(depth);
        p->d.shader->SetProgram(fragment);
        p->d.valid = true;
    } catch (const std::exception& error) {
        qWarning() << "Viewport OCIO transform failed:" << error.what();
    }
    return p->d.valid;
}

void
ColorTransform::draw(const HgiTextureHandle& input, const HgiTextureHandle& output,
                     const ColorManagementSettings& settings)
{
    const float constants[] = { settings.cameraExposure * std::exp2(settings.exposure), 1.0f / settings.gamma };
    HgiTextureHandleVector textures { input };
    textures.insert(textures.end(), p->d.textures.begin(), p->d.textures.end());
    HgiSamplerHandleVector samplers(1);
    samplers.insert(samplers.end(), p->d.samplers.begin(), p->d.samplers.end());
    p->d.shader->BindTextures(textures, samplers);
    p->d.shader->SetShaderConstants(sizeof(constants), constants);
    p->d.shader->Draw(output, HgiTextureHandle());
}
}  // namespace stageviz
