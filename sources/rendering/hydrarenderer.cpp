// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 - present Mikael Sundell

#include "hydrarenderer.h"
#include "renderresources.h"
#include "session.h"
#include "viewcamera.h"
#include "viewstate.h"
#include <QCoreApplication>
#include <QScopeGuard>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <optional>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/plug/plugin.h>
#include <pxr/base/plug/registry.h>
#include <pxr/base/tf/type.h>
#include <pxr/imaging/cameraUtil/conformWindow.h>
#include <pxr/imaging/glf/simpleLight.h>
#include <pxr/imaging/glf/simpleMaterial.h>
#include <pxr/imaging/hd/renderBuffer.h>
#include <pxr/imaging/hd/rendererPluginRegistry.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usdGeom/metrics.h>
#include <pxr/usd/usdGeom/tokens.h>
#include <pxr/usdImaging/usdImagingGL/engine.h>
#include <stdexcept>
#include <tbb/parallel_for.h>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE

namespace stageviz {

namespace {
    GlfSimpleLightVector previewLights(const ViewState& state, const UsdStageRefPtr& stage, const GfCamera& camera)
    {
        GlfSimpleLightVector lights;
        if (state.defaultCameraLightEnabled()) {
            GlfSimpleLight light;
            const auto transform = camera.GetTransform();
            const auto position = transform.ExtractTranslation();
            light.SetAmbient(GfVec4f(0));
            light.SetPosition(GfVec4f(position[0], position[1], position[2], 1));
            light.SetTransform(transform);
            lights.push_back(light);
        }
        if (state.defaultDomeLightEnabled()) {
            GlfSimpleLight light;
            light.SetAmbient(GfVec4f(0));
            light.SetPosition(GfVec4f(0, 0, 1, 0));
            light.SetIsDomeLight(true);
            if (UsdGeomGetStageUpAxis(stage) == UsdGeomTokens->z)
                light.SetTransform(GfMatrix4d(1).SetRotate(GfRotation(GfVec3d::XAxis(), 90)));
            QString texture = state.domeLightTexture();
            if (texture.isEmpty())
                texture = renderresources::defaultDomeTexture();
            if (!texture.isEmpty()) {
                const auto filename = texture.toStdString();
                light.SetDomeLightTextureFile(SdfAssetPath(filename, filename));
            }
            lights.push_back(light);
        }
        return lights;
    }

    uchar displayChannel(float value)
    {
        const float linear = std::clamp(std::isnan(value) ? 0.0f : value, 0.0f, 1.0f);
        const float srgb = linear <= 0.0031308f ? 12.92f * linear : 1.055f * std::pow(linear, 1.0f / 2.4f) - 0.055f;
        return static_cast<uchar>(std::lround(srgb * 255.0f));
    }

    QImage readColor(HdRenderBuffer& buffer)
    {
        const int width = static_cast<int>(buffer.GetWidth());
        const int height = static_cast<int>(buffer.GetHeight());
        if (width <= 0 || height <= 0)
            return {};
        const auto format = buffer.GetFormat();
        if (format != HdFormatFloat32Vec4 && format != HdFormatUNorm8Vec4)
            throw std::runtime_error("The renderer did not supply a supported RGBA color buffer");

        buffer.Resolve();
        const void* pixels = buffer.Map();
        if (!pixels)
            return {};
        const auto unmap = qScopeGuard([&buffer]() { buffer.Unmap(); });

        QImage image(width, height, QImage::Format_RGB32);
        if (image.isNull())
            return {};
        for (int y = 0; y < height; ++y) {
            QRgb* destination = reinterpret_cast<QRgb*>(image.scanLine(height - y - 1));
            const qsizetype start = 4 * qsizetype(y) * width;
            for (int x = 0; x < width; ++x) {
                const qsizetype offset = start + 4 * x;
                if (format == HdFormatFloat32Vec4) {
                    const auto* source = static_cast<const float*>(pixels) + offset;
                    destination[x] = qRgb(displayChannel(source[0]), displayChannel(source[1]),
                                          displayChannel(source[2]));
                }
                else {
                    const auto* source = static_cast<const uchar*>(pixels) + offset;
                    destination[x] = qRgb(source[0], source[1], source[2]);
                }
            }
        }
        return image;
    }

    void applyPreviewOcclusion(QImage& image, HdRenderBuffer& buffer, const GfMatrix4d& projection,
                               const ViewState::AmbientOcclusionSettings& settings)
    {
        const int width = image.width();
        const int height = image.height();
        if (buffer.GetFormat() != HdFormatFloat32 || int(buffer.GetWidth()) != width
            || int(buffer.GetHeight()) != height)
            return;
        buffer.Resolve();
        const auto* depth = static_cast<const float*>(buffer.Map());
        if (!depth)
            return;
        const auto unmap = qScopeGuard([&buffer]() { buffer.Unmap(); });

        // Bound the CPU sampling pass independently of the requested render size.
        const int stride = std::max(1, (std::max(width, height) + 383) / 384);
        const int columns = (width + stride - 1) / stride;
        const int rows = (height + stride - 1) / stride;
        const auto inverseProjection = projection.GetInverse();
        std::vector<GfVec3f> positions(columns * rows, GfVec3f(0));
        tbb::parallel_for(0, rows, [&](int row) {
            const int y = std::min(height - 1, row * stride + stride / 2);
            for (int column = 0; column < columns; ++column) {
                const int x = std::min(width - 1, column * stride + stride / 2);
                const float z = depth[y * width + x];
                if (z >= 0.0f && z < 1.0f) {
                    positions[row * columns + column] = GfVec3f(inverseProjection.Transform(
                        GfVec3d(2.0 * (x + 0.5) / width - 1.0, 2.0 * (y + 0.5) / height - 1.0, 2.0 * z - 1.0)));
                }
            }
        });

        constexpr int counts[] = { 8, 16, 24, 32 };
        const int count = counts[std::clamp(int(settings.quality), 0, 3)];
        const float maxRadius = std::max(1.0f, 0.25f * std::max(width, height));
        const float contactRadius = std::clamp(settings.contactRadius, 1.0f, maxRadius);
        const float broadRadius = std::clamp(settings.broadRadius, 1.0f, maxRadius);
        auto sampleOffsets = [&](float radius) {
            std::vector<GfVec2i> offsets;
            for (int i = 0; i < count; ++i) {
                const float angle = 2.39996323f * i;
                const float distance = std::sqrt((i + 0.5f) / count) * radius / stride;
                offsets.emplace_back(qRound(std::cos(angle) * distance), qRound(std::sin(angle) * distance));
            }
            return offsets;
        };
        const auto contactOffsets = sampleOffsets(contactRadius);
        const auto broadOffsets = sampleOffsets(broadRadius);
        const bool perspective = projection[2][3] != 0.0;
        const float pixelScale = float(2.0 / (width * std::abs(projection[0][0])));
        const float falloff = std::max(0.1f, settings.falloff);
        const float contrast = std::max(0.1f, settings.contrast);
        std::vector<GfVec2f> occlusion(columns * rows, GfVec2f(1));
        auto positionAt = [&](int x, int y) -> const GfVec3f& {
            return positions[std::clamp(y, 0, rows - 1) * columns + std::clamp(x, 0, columns - 1)];
        };
        tbb::parallel_for(0, rows, [&](int y) {
            for (int x = 0; x < columns; ++x) {
                const auto& center = positionAt(x, y);
                if (center[2] == 0)
                    continue;
                auto direction = [&](int dx, int dy) {
                    const auto forward = positionAt(x + dx, y + dy) - center;
                    const auto backward = center - positionAt(x - dx, y - dy);
                    return std::abs(forward[2]) < std::abs(backward[2]) ? forward : backward;
                };
                const auto normal = GfCross(direction(1, 0), direction(0, 1)).GetNormalized();
                const float worldPerPixel = pixelScale * (perspective ? std::abs(center[2]) : 1.0f);
                auto visibility = [&](const std::vector<GfVec2i>& offsets, float radius, float strength) {
                    float obscurance = 0.0f;
                    for (const auto& offset : offsets) {
                        const auto& sample = positionAt(x + offset[0], y + offset[1]);
                        if (sample[2] == 0)
                            continue;
                        const auto delta = sample - center;
                        const float length = std::max(1e-6f, delta.GetLength());
                        const float weight = std::max(0.0f, 1.0f - length / std::max(1e-6f, radius * worldPerPixel));
                        obscurance += std::max(0.0f, GfDot(normal, delta) / length - settings.normalBias)
                                      * std::pow(weight, falloff);
                    }
                    return std::pow(std::clamp(1.0f - strength * 10.0f * obscurance / count, 0.0f, 1.0f), contrast);
                };
                occlusion[y * columns + x] = { visibility(contactOffsets, contactRadius, settings.contactAmount),
                                               visibility(broadOffsets, broadRadius, settings.broadAmount) };
            }
        });

        if (settings.blurEnabled) {
            auto filtered = occlusion;
            const int blurStep = std::max(1, qRound(std::clamp(settings.blurRadius, 1.0f, maxRadius) / stride));
            const GfVec2i offsets[] = { { -blurStep, 0 }, { blurStep, 0 }, { 0, -blurStep }, { 0, blurStep } };
            tbb::parallel_for(0, rows, [&](int row) {
                for (int column = 0; column < columns; ++column) {
                    const float centerZ = positionAt(column, row)[2];
                    if (centerZ == 0)
                        continue;
                    auto visibility = occlusion[row * columns + column];
                    float weightSum = 1.0f;
                    for (const auto& offset : offsets) {
                        const int sx = std::clamp(column + offset[0], 0, columns - 1);
                        const int sy = std::clamp(row + offset[1], 0, rows - 1);
                        const float delta = std::abs(positionAt(sx, sy)[2] - centerZ) / std::abs(centerZ);
                        const float weight = 0.5f * std::exp(-delta * 100.0f * settings.edgeSharpness);
                        visibility += occlusion[sy * columns + sx] * weight;
                        weightSum += weight;
                    }
                    filtered[row * columns + column] = visibility / weightSum;
                }
            });
            occlusion.swap(filtered);
        }

        auto* output = reinterpret_cast<QRgb*>(image.bits());
        tbb::parallel_for(0, height, [&](int y) {
            const int row = (height - 1 - y) / stride;
            for (int x = 0; x < width; ++x) {
                const auto visibility = occlusion[row * columns + x / stride];
                const float combined = visibility[0] * visibility[1];
                auto& pixel = output[y * width + x];
                if (settings.debugMode == ViewState::AmbientOcclusionComposite) {
                    pixel = qRgb(qRound(qRed(pixel) * combined), qRound(qGreen(pixel) * combined),
                                 qRound(qBlue(pixel) * combined));
                }
                else {
                    const float value = settings.debugMode == ViewState::AmbientOcclusionContact ? visibility[0]
                                        : settings.debugMode == ViewState::AmbientOcclusionBroad ? visibility[1]
                                                                                                 : combined;
                    const int gray = qRound(255 * value);
                    pixel = qRgb(gray, gray, gray);
                }
            }
        });
    }
}  // namespace

class HydraRenderer::Private {
public:
    struct Data {
        TfToken rendererId;
        UsdStageRefPtr stage;
        std::unique_ptr<UsdImagingGLEngine> engine;
        std::optional<GlfSimpleLightVector> lights;
        std::optional<bool> domeBackground;
        bool depthEnabled = false;
        bool depthSupported = false;
        GfMatrix4d view;
        GfMatrix4d projection;
        QSize size;
    };
    Data d;
};

HydraRenderer::HydraRenderer(const QString& rendererId)
    : p(std::make_unique<Private>())
{
    const auto plugins = availableRenderers();
    const auto registered = [&rendererId](const Plugin& plugin) { return plugin.id == rendererId; };
    if (std::none_of(plugins.begin(), plugins.end(), registered))
        throw std::runtime_error(QStringLiteral("Hydra renderer '%1' is not registered").arg(rendererId).toStdString());
    p->d.rendererId = TfToken(rendererId.toStdString());
}

HydraRenderer::~HydraRenderer() = default;

HydraRenderer::Frame
HydraRenderer::renderFrame(Session& session, int width, int height, bool fitResolution)
{
    auto* application = QCoreApplication::instance();
    if (!application || QThread::currentThread() != application->thread())
        throw std::runtime_error("Hydra preview frames must be requested on the Stageviz application thread");
    if (width <= 0 || height <= 0 || width > 2048 || height > 2048)
        throw std::invalid_argument("Preview dimensions must be between 1 and 2048 pixels");
    auto* lock = session.stageLock();
    if (!lock->tryLockForRead())
        return {};
    const auto unlock = qScopeGuard([lock]() { lock->unlock(); });

    const auto stage = session.stageUnsafe();
    if (p->d.stage != stage) {
        // A stage replacement needs a clean render index, including when both
        // documents use the same USD paths for different objects.
        p->d.engine.reset();
        p->d.stage.Reset();
    }
    if (!stage)
        return {};

    const auto* viewState = session.viewState();
    auto camera = viewState->camera()->camera();
    QSize size(width, height);
    const double aspect = camera.GetAspectRatio();
    if (fitResolution) {
        CameraUtilConformWindow(&camera, CameraUtilFit, double(width) / height);
    }
    else if (std::isfinite(aspect) && aspect > 0.0) {
        if (aspect >= double(width) / height)
            size.setHeight(std::max(1, qRound(width / aspect)));
        else
            size.setWidth(std::max(1, qRound(height * aspect)));
    }
    const auto frustum = camera.GetFrustum();
    const auto view = frustum.ComputeViewMatrix();
    const auto projection = frustum.ComputeProjectionMatrix();

    if (!p->d.engine) {
        UsdImagingGLEngine::Parameters params;
        params.rendererPluginId = p->d.rendererId;
        params.gpuEnabled = false;
        params.enableUsdDrawModes = false;
        auto engine = std::make_unique<UsdImagingGLEngine>(params);
        if (engine->GetCurrentRendererId() != p->d.rendererId || !engine->SetRendererAov(HdAovTokens->color))
            throw std::runtime_error(
                "Could not start the Hydra renderer or configure its color buffer. See the Stageviz console.");
        engine->SetEnablePresentation(false);
        p->d.engine = std::move(engine);
        p->d.stage = stage;
        p->d.size = {};
        p->d.lights.reset();
        p->d.domeBackground.reset();
        p->d.depthEnabled = false;
        const auto aovs = p->d.engine->GetRendererAovs();
        p->d.depthSupported = std::find(aovs.begin(), aovs.end(), HdAovTokens->depth) != aovs.end();
    }

    auto& engine = *p->d.engine;
    if (size != p->d.size) {
        const GfVec2i dimensions(size.width(), size.height());
        engine.SetRenderBufferSize(dimensions);
        engine.SetFraming(CameraUtilFraming(GfRect2i(GfVec2i(0), dimensions - GfVec2i(1))));
    }
    if (size != p->d.size || view != p->d.view || projection != p->d.projection) {
        engine.SetCameraState(view, projection);
        p->d.size = size;
        p->d.view = view;
        p->d.projection = projection;
    }

    UsdImagingGLRenderParams params;
    params.frame = UsdTimeCode(0.0);
    params.showGuides = viewState->showGuides();
    params.showProxy = viewState->showProxy();
    params.showRender = viewState->showRender();
    params.enableUsdDrawModes = false;
    params.gammaCorrectColors = false;
    params.enableLighting = true;
    params.enableSceneLights = viewState->sceneLightsEnabled();
    auto lights = previewLights(*viewState, stage, camera);
    if (p->d.lights != lights) {
        engine.SetLightingState(lights, GlfSimpleMaterial(), GfVec4f(0));
        p->d.lights = std::move(lights);
    }
    const bool domeBackground = viewState->domeLightCameraVisibility();
    if (p->d.domeBackground != domeBackground) {
        engine.SetRendererSetting(HdRenderSettingsTokens->domeLightCameraVisibility, VtValue(domeBackground));
        p->d.domeBackground = domeBackground;
    }
    const auto& occlusion = viewState->ambientOcclusionSettings();
    const bool depthEnabled = p->d.depthSupported && occlusion.enabled;
    if (depthEnabled != p->d.depthEnabled) {
        engine.SetRendererAovs(depthEnabled ? TfTokenVector { HdAovTokens->color, HdAovTokens->depth }
                                            : TfTokenVector { HdAovTokens->color });
        p->d.depthEnabled = depthEnabled;
    }
    engine.Render(stage->GetPseudoRoot(), params);
    auto* buffer = engine.GetAovRenderBuffer(HdAovTokens->color);
    auto image = buffer ? readColor(*buffer) : QImage();
    if (p->d.depthEnabled && !image.isNull()) {
        if (auto* depth = engine.GetAovRenderBuffer(HdAovTokens->depth))
            applyPreviewOcclusion(image, *depth, projection, occlusion);
    }
    return { std::move(image), engine.IsConverged() };
}

QList<HydraRenderer::Plugin>
HydraRenderer::availableRenderers()
{
    HfPluginDescVector descriptions;
    HdRendererPluginRegistry::GetInstance().GetPluginDescs(&descriptions);
    QList<Plugin> result;
    result.reserve(static_cast<qsizetype>(descriptions.size()));
    for (const HfPluginDesc& description : descriptions) {
        Plugin item;
        item.id = QString::fromStdString(description.id.GetString());
        item.displayName = QString::fromStdString(description.displayName);
        item.priority = description.priority;
        const PlugPluginPtr plugin = PlugRegistry::GetInstance().GetPluginForType(
            TfType::FindByName(description.id.GetString()));
        if (plugin) {
            item.libraryPath = QString::fromStdString(plugin->GetPath());
            item.loaded = plugin->IsLoaded();
        }
        result.append(item);
    }
    return result;
}

}  // namespace stageviz
