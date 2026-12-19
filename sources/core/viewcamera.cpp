// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2025 - present Mikael Sundell
// https://github.com/mikaelsundell/stageviz

#include "viewcamera.h"
#include "cameranavigation.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <pxr/base/gf/frustum.h>
#include <pxr/base/gf/math.h>
#include <pxr/base/gf/range1d.h>
#include <pxr/base/gf/range3d.h>
#include <pxr/base/gf/rotation.h>
#include <pxr/imaging/cameraUtil/conformWindow.h>
#include <pxr/usd/usdGeom/bboxCache.h>

namespace stageviz {

class ViewCameraPrivate {
public:
    void init();
    void frame(const GfRange3d& range);
    void tumble(double x, double y);
    void truck(double right, double up);
    void distance(double factor);
    double mapToFrustumHeight(int height);
    GfMatrix4d mapToCameraUp();
    GfCamera camera();
    GfRange1f clippingRange() const;
    GfMatrix4d rotateAxis(const GfVec3d& value, double angle);
    double effectiveFov() const;
    void reset();

public:
    struct Data {
        double aspectRatio;
        double viewportAspectRatio = 0.0;
        double fov;
        double focalLength;
        double sensorWidth;
        double sensorHeight;
        double nearClipping;
        double farClipping;
        double fit;
        double distance;
        double orthographicHeight = 1.0;
        GfMatrix4d inverseUp;
        GfBBox3d boundingBox;
        GfVec3d center;
        GfVec3d focusPoint;
        GfRange3d range;
        std::optional<GfRange3d> sceneRange;
        GfRange3d clippingPreviewRange;
        GfRange3d auxiliaryRange;
        ViewCamera::CameraUp cameraUp;
        ViewCamera::CameraMode cameraMode;
        ViewCamera::FovDirection direction;
        ViewCamera::ProjectionMode projectionMode;
        ViewCamera::ProjectionMode perspectiveMode = ViewCamera::FieldOfView;
        ViewCamera::CameraView cameraView = ViewCamera::PerspectiveView;
        bool aspectRatioLocked;
        bool letterboxEnabled;
        double letterboxOpacity;
        double axisyaw;
        double axispitch;
        double axisroll;
        GfCamera camera;
        bool valid = false;
        bool identity = true;
    };

    Data d;
};

void
ViewCameraPrivate::init()
{
    d.aspectRatio = 1.0;
    d.fov = 40.0;
    d.focalLength = 50.0;
    d.sensorWidth = 36.0;
    d.sensorHeight = 24.0;
    d.nearClipping = 1.0;
    d.farClipping = 2000000.0;
    d.fit = 1.25;
    d.distance = 1.0;
    d.inverseUp = GfMatrix4d(1.0);
    d.boundingBox = GfBBox3d();
    d.center = GfVec3d(0.0);
    d.focusPoint = d.center;
    d.range = GfRange3d();
    d.auxiliaryRange = GfRange3d();
    d.cameraUp = ViewCamera::Y;
    d.cameraMode = ViewCamera::None;
    d.direction = ViewCamera::Vertical;
    d.projectionMode = ViewCamera::FieldOfView;
    d.aspectRatioLocked = false;
    d.letterboxEnabled = false;
    d.letterboxOpacity = 140.0 / 255.0;
    d.axisyaw = 0.0;
    d.axispitch = 0.0;
    d.axisroll = 0.0;
    d.inverseUp = mapToCameraUp();
    d.valid = false;
    d.identity = true;
}

void
ViewCameraPrivate::frame(const GfRange3d& range)
{
    if (range.IsEmpty())
        return;

    double nearClipping = d.nearClipping;
    if (!d.range.IsEmpty()) {
        const GfVec3d sceneSize = d.range.GetSize();
        const double sceneScale = std::max(sceneSize[0], std::max(sceneSize[1], sceneSize[2]));
        if (std::isfinite(sceneScale) && sceneScale > 0.0)
            nearClipping = std::min(nearClipping, sceneScale * 1e-3);
    }

    const double fov = effectiveFov();
    const double distance = cameraNavigation::frameDistance(range, fov, d.fit, nearClipping);
    if (distance <= 0.0)
        return;

    d.distance = distance;
    if (d.projectionMode == ViewCamera::Orthographic) {
        const double halfAngle = std::isfinite(fov) && fov > 0.0 ? fov * 0.5 : 0.5;
        d.orthographicHeight = 2.0 * distance * std::tan(GfDegreesToRadians(halfAngle));
    }
    d.center = range.GetMidpoint();
    d.focusPoint = d.center;
    d.valid = false;
}

void
ViewCameraPrivate::tumble(double x, double y)
{
    d.axisroll += x;
    d.axispitch += y;
    d.valid = false;
    d.identity = false;
}

void
ViewCameraPrivate::truck(double right, double up)
{
    const GfFrustum frustum = camera().GetFrustum();
    const GfVec3d cameraUp = frustum.ComputeUpVector();
    const GfVec3d cameraRight = GfCross(frustum.ComputeViewDirection(), cameraUp);
    const GfVec3d delta = right * cameraRight + up * cameraUp;

    d.center += delta;
    d.focusPoint += delta;
    d.valid = false;
    d.identity = false;
}

void
ViewCameraPrivate::distance(double factor)
{
    if (!std::isfinite(factor) || factor <= 0.0)
        return;

    const double oldDistance = d.distance;
    d.distance = cameraNavigation::dollyDistance(oldDistance, factor, d.range);
    if (d.projectionMode == ViewCamera::Orthographic && oldDistance > 0.0)
        d.orthographicHeight *= d.distance / oldDistance;
    d.valid = false;
    d.identity = false;
}

double
ViewCameraPrivate::mapToFrustumHeight(int height)
{
    return cameraNavigation::panScale(camera(), d.distance, height);
}

GfMatrix4d
ViewCameraPrivate::mapToCameraUp()
{
    GfMatrix4d matrix(1.0);

    if (d.cameraUp == ViewCamera::Z) {
        matrix.SetRotate(GfRotation(GfVec3d::XAxis(), -90.0));
    }
    else if (d.cameraUp == ViewCamera::X) {
        matrix.SetRotate(GfRotation(GfVec3d::YAxis(), -90.0));
    }

    return matrix.GetInverse();
}

double
ViewCameraPrivate::effectiveFov() const
{
    if (d.projectionMode != ViewCamera::Physical)
        return d.fov;

    const double aperture = d.direction == ViewCamera::Horizontal ? d.sensorWidth : d.sensorHeight;
    if (!std::isfinite(aperture) || aperture <= 0.0 || !std::isfinite(d.focalLength) || d.focalLength <= 0.0)
        return d.fov;

    return 2.0 * std::atan(aperture / (2.0 * d.focalLength)) * 180.0 / M_PI;
}

GfCamera
ViewCameraPrivate::camera()
{
    if (!d.valid) {
        GfMatrix4d matrix = GfMatrix4d().SetTranslate(GfVec3d().ZAxis() * d.distance);
        matrix *= rotateAxis(GfVec3d().ZAxis(), -d.axisyaw);
        matrix *= rotateAxis(GfVec3d().XAxis(), -d.axispitch);
        matrix *= rotateAxis(GfVec3d().YAxis(), -d.axisroll);
        matrix *= d.inverseUp;
        matrix *= GfMatrix4d().SetTranslate(d.focusPoint);

        d.camera.SetTransform(matrix);
        d.camera.SetFocusDistance(d.distance);

        const GfCamera::FOVDirection direction = d.direction == ViewCamera::Horizontal ? GfCamera::FOVHorizontal
                                                                                       : GfCamera::FOVVertical;
        const double aspect = d.viewportAspectRatio > 0.0 ? d.viewportAspectRatio : d.aspectRatio;

        if (d.projectionMode == ViewCamera::Orthographic) {
            d.camera.SetProjection(GfCamera::Orthographic);
            d.camera.SetVerticalAperture(d.orthographicHeight * 10.0);
            d.camera.SetHorizontalAperture(d.orthographicHeight * aspect * 10.0);
        }
        else if (d.projectionMode == ViewCamera::Physical) {
            d.camera.SetHorizontalAperture(d.sensorWidth);
            d.camera.SetVerticalAperture(d.sensorHeight);
            d.camera.SetFocalLength(d.focalLength);

            CameraUtilConformWindowPolicy policy = CameraUtilConformWindowPolicy::CameraUtilFit;
            CameraUtilConformWindow(&d.camera, policy, aspect);
        }
        else {
            d.camera.SetPerspectiveFromAspectRatioAndFieldOfView(aspect, d.fov, direction);
        }

        d.camera.SetClippingRange(clippingRange());

        d.valid = true;
    }

    return d.camera;
}

GfRange1f
ViewCameraPrivate::clippingRange() const
{
    double nearClip = d.nearClipping;
    double farClip = d.farClipping;
    GfRange3d sceneRange = d.sceneRange.value_or(d.range);
    sceneRange.UnionWith(d.clippingPreviewRange);
    GfRange3d viewportRange = sceneRange;
    if (!d.auxiliaryRange.IsEmpty())
        viewportRange.UnionWith(d.auxiliaryRange);

    if (!viewportRange.IsEmpty()) {
        const GfMatrix4d view = d.camera.GetFrustum().ComputeViewMatrix();
        double minDepth = std::numeric_limits<double>::infinity();
        double documentMaxDepth = 0.0;
        double viewportMaxDepth = 0.0;

        if (!sceneRange.IsEmpty()) {
            for (size_t corner = 0; corner < 8; ++corner) {
                const double depth = -view.Transform(sceneRange.GetCorner(corner))[2];
                if (!std::isfinite(depth))
                    continue;
                minDepth = std::min(minDepth, depth);
                documentMaxDepth = std::max(documentMaxDepth, depth);
            }
        }

        auto includeViewportDepth = [&](const GfRange3d& range) {
            if (range.IsEmpty())
                return;
            for (size_t corner = 0; corner < 8; ++corner) {
                const double depth = -view.Transform(range.GetCorner(corner))[2];
                if (std::isfinite(depth))
                    viewportMaxDepth = std::max(viewportMaxDepth, depth);
            }
        };
        includeViewportDepth(sceneRange);
        includeViewportDepth(d.auxiliaryRange);

        if (std::isfinite(minDepth) && std::isfinite(documentMaxDepth) && documentMaxDepth > 0.0) {
            const GfVec3d sceneSize = sceneRange.GetSize();
            const double sceneScale = std::max(sceneSize[0], std::max(sceneSize[1], sceneSize[2]));
            const double precisionFloor = std::max(1e-6, sceneScale * 1e-7);
            const double insideBoundsNear = std::max(precisionFloor,
                                                     std::min(d.distance * 0.01, viewportMaxDepth * 0.001));
            const double safeNear = minDepth > precisionFloor ? minDepth * 0.5
                                    : minDepth < 0.0          ? insideBoundsNear
                                                              : precisionFloor;
            nearClip = std::max(precisionFloor, std::min(nearClip, safeNear));
        }

        const GfVec3d viewportSize = sceneRange.IsEmpty() ? GfVec3d(0.0) : sceneRange.GetSize();
        const GfVec3d gridSize = d.auxiliaryRange.IsEmpty() ? GfVec3d(0.0) : d.auxiliaryRange.GetSize();
        const double viewportScale = std::max(std::max(viewportSize[0], std::max(viewportSize[1], viewportSize[2])),
                                              std::max(gridSize[0], std::max(gridSize[1], gridSize[2])));
        const double farMargin = std::max(1e-6, viewportScale * 0.05);
        if (viewportMaxDepth > 0.0)
            farClip = std::min(farClip, viewportMaxDepth + farMargin);
    }

    return GfRange1f(static_cast<float>(nearClip), static_cast<float>(farClip));
}

GfMatrix4d
ViewCameraPrivate::rotateAxis(const GfVec3d& value, double angle)
{
    return GfMatrix4d(1.0).SetRotate(GfRotation(value, angle));
}

void
ViewCameraPrivate::reset()
{
    d.clippingPreviewRange.SetEmpty();
    d.cameraMode = ViewCamera::None;
    d.axisyaw = 0.0;
    d.axispitch = 30.0;
    d.axisroll = -45.0;
    d.inverseUp = mapToCameraUp();
    d.center = GfVec3d(0.0);
    d.focusPoint = d.center;
    d.distance = 60.0;
    d.valid = false;
    d.identity = true;
}

ViewCamera::ViewCamera(QObject* parent)
    : QObject(parent)
    , p(new ViewCameraPrivate())
{
    p->init();
}

ViewCamera::ViewCamera(double aspectratio, double fov, ViewCamera::FovDirection direction)
    : QObject(nullptr)
    , p(new ViewCameraPrivate())
{
    p->init();
    p->d.aspectRatio = aspectratio;
    p->d.fov = fov;
    p->d.direction = direction;
    p->d.valid = false;
    p->d.identity = false;
}

ViewCamera::~ViewCamera() = default;

bool
ViewCamera::isIdentity() const
{
    return p->d.identity;
}

void
ViewCamera::frame(const GfBBox3d& bbox)
{
    p->frame(bbox.ComputeAlignedRange());
    p->d.identity = false;
    Q_EMIT cameraChanged(camera());
}

void
ViewCamera::resetView()
{
    p->reset();
    Q_EMIT cameraChanged(camera());
}

void
ViewCamera::tumble(double x, double y)
{
    if (x == 0.0 && y == 0.0)
        return;
    if (p->d.projectionMode == Orthographic)
        setCameraView(PerspectiveView);
    p->tumble(x, y);
    Q_EMIT cameraChanged(camera());
}

void
ViewCamera::truck(double right, double up)
{
    p->truck(right, up);
    Q_EMIT cameraChanged(camera());
}

void
ViewCamera::distance(double factor)
{
    p->distance(factor);
    Q_EMIT cameraChanged(camera());
}

double
ViewCamera::mapToFrustumHeight(int height)
{
    return p->mapToFrustumHeight(height);
}

GfCamera
ViewCamera::camera() const
{
    return p->camera();
}

void
ViewCamera::conformProjection(GfCamera& camera, GfCamera::Projection projection, double focusDistance)
{
    if (camera.GetProjection() == projection)
        return;
    const double ratio = 10.0 * std::max(0.01, focusDistance) / std::max(0.01f, camera.GetFocalLength());
    const float scale = static_cast<float>(projection == GfCamera::Orthographic ? ratio : 1.0 / ratio);
    camera.SetHorizontalAperture(camera.GetHorizontalAperture() * scale);
    camera.SetVerticalAperture(camera.GetVerticalAperture() * scale);
    camera.SetHorizontalApertureOffset(camera.GetHorizontalApertureOffset() * scale);
    camera.SetVerticalApertureOffset(camera.GetVerticalApertureOffset() * scale);
    camera.SetProjection(projection);
}

double
ViewCamera::aspectRatio() const
{
    if (!p->d.aspectRatioLocked && p->d.viewportAspectRatio > 0.0)
        return p->d.viewportAspectRatio;
    return p->d.aspectRatio;
}

void
ViewCamera::setAspectRatio(double aspectRatio)
{
    if (p->d.aspectRatio == aspectRatio)
        return;

    p->d.aspectRatio = aspectRatio;
    if (p->d.viewportAspectRatio <= 0.0) {
        p->d.valid = false;
        p->d.identity = false;
    }
    Q_EMIT cameraChanged(camera());
}

void
ViewCamera::setViewportAspectRatio(double aspectRatio)
{
    if (p->d.viewportAspectRatio == aspectRatio || !std::isfinite(aspectRatio) || aspectRatio <= 0.0)
        return;

    p->d.viewportAspectRatio = aspectRatio;
    p->d.valid = false;
    Q_EMIT cameraChanged(camera());
}

bool
ViewCamera::aspectRatioLocked() const
{
    return p->d.aspectRatioLocked;
}

void
ViewCamera::setAspectRatioLocked(bool locked)
{
    if (p->d.aspectRatioLocked == locked)
        return;

    p->d.aspectRatioLocked = locked;
    Q_EMIT cameraChanged(camera());
}

bool
ViewCamera::letterboxEnabled() const
{
    return p->d.letterboxEnabled;
}

void
ViewCamera::setLetterboxEnabled(bool enabled)
{
    if (p->d.letterboxEnabled == enabled)
        return;

    p->d.letterboxEnabled = enabled;
    Q_EMIT cameraChanged(camera());
}

double
ViewCamera::letterboxOpacity() const
{
    return p->d.letterboxOpacity;
}

void
ViewCamera::setLetterboxOpacity(double opacity)
{
    opacity = std::clamp(opacity, 0.0, 1.0);
    if (p->d.letterboxOpacity == opacity)
        return;

    p->d.letterboxOpacity = opacity;
    Q_EMIT cameraChanged(camera());
}

void
ViewCamera::setCameraView(ViewCamera::CameraView preset)
{
    p->d.cameraView = preset;
    // Keep the world-space focus point unchanged when switching view axes.
    // Convert projection scale using the actual vertical frustum extent so
    // horizontal FOV and physical-camera modes round-trip consistently.
    const bool ortho = preset != PerspectiveView;
    if (ortho && p->d.projectionMode != Orthographic) {
        const GfFrustum frustum = p->camera().GetFrustum();
        const double nearDistance = frustum.GetNearFar().GetMin();
        const double windowHeight = frustum.GetWindow().GetSize()[1];
        if (std::isfinite(nearDistance) && nearDistance > 0.0 && std::isfinite(windowHeight) && windowHeight > 0.0) {
            p->d.orthographicHeight = p->d.distance * windowHeight / nearDistance;
        }
        p->d.perspectiveMode = p->d.projectionMode;
    }
    else if (!ortho && p->d.projectionMode == Orthographic) {
        p->d.projectionMode = p->d.perspectiveMode;
        p->d.valid = false;
        const GfFrustum frustum = p->camera().GetFrustum();
        const double nearDistance = frustum.GetNearFar().GetMin();
        const double windowHeight = frustum.GetWindow().GetSize()[1];
        if (std::isfinite(nearDistance) && nearDistance > 0.0 && std::isfinite(windowHeight) && windowHeight > 0.0) {
            const double distance = p->d.orthographicHeight * nearDistance / windowHeight;
            if (std::isfinite(distance) && distance > 0.0)
                p->d.distance = distance;
        }
    }
    if (ortho)
        p->d.projectionMode = Orthographic;

    // Use the same Euler rotation chain as interactive tumbling. The angles
    // below produce fixed, right-handed stage-aligned camera orientations;
    // there is no separate preset matrix that can conflict with tumble().
    // Each tuple is (yaw, pitch, roll) in the existing ViewCamera convention.
    if (preset != PerspectiveView) {
        p->d.axisyaw = 0.0;
        if (p->d.cameraUp == Z) {
            switch (preset) {
            case TopView:
                p->d.axispitch = 90.0;
                p->d.axisroll = 0.0;
                break;
            case FrontView:
                p->d.axispitch = 0.0;
                p->d.axisroll = 180.0;
                break;
            case SideView:
                p->d.axispitch = 0.0;
                p->d.axisroll = -90.0;
                break;
            default: break;
            }
        }
        else if (p->d.cameraUp == Y) {
            switch (preset) {
            case TopView:
                p->d.axispitch = -90.0;
                p->d.axisroll = 0.0;
                break;
            case FrontView:
                p->d.axisyaw = 180.0;
                p->d.axispitch = 0.0;
                p->d.axisroll = 0.0;
                break;
            case SideView:
                p->d.axisyaw = 180.0;
                p->d.axispitch = 0.0;
                p->d.axisroll = -90.0;
                break;
            default: break;
            }
        }
        else {  // X-up
            switch (preset) {
            case TopView:
                p->d.axispitch = 0.0;
                p->d.axisroll = 180.0;
                break;
            case FrontView:
                p->d.axispitch = 90.0;
                p->d.axisroll = 0.0;
                break;
            case SideView:
                p->d.axisyaw = -90.0;
                p->d.axispitch = 0.0;
                p->d.axisroll = 90.0;
                break;
            default: break;
            }
        }
    }
    p->d.valid = false;
    p->d.identity = false;
    Q_EMIT cameraChanged(camera());
}

ViewCamera::CameraView
ViewCamera::cameraView() const
{
    return p->d.projectionMode == Orthographic ? p->d.cameraView : PerspectiveView;
}

ViewCamera::ProjectionMode
ViewCamera::projectionMode() const
{
    return p->d.projectionMode;
}

void
ViewCamera::setProjectionMode(ViewCamera::ProjectionMode mode)
{
    if (p->d.projectionMode == mode)
        return;

    if (mode == Orthographic) {
        p->d.perspectiveMode = p->d.projectionMode;
        const double fov = p->effectiveFov() * M_PI / 180.0;
        p->d.orthographicHeight = 2.0 * p->d.distance * std::tan(fov * 0.5);
    }
    else if (p->d.projectionMode == Orthographic) {
        const double fov = mode == Physical ? 2.0 * std::atan(p->d.sensorHeight / (2.0 * p->d.focalLength))
                                            : p->d.fov * M_PI / 180.0;
        const double tangent = std::tan(fov * 0.5);
        if (tangent > 0.0)
            p->d.distance = p->d.orthographicHeight / (2.0 * tangent);
    }
    p->d.projectionMode = mode;
    p->d.valid = false;
    p->d.identity = false;
    Q_EMIT cameraChanged(camera());
}

double
ViewCamera::fov() const
{
    return p->d.fov;
}

void
ViewCamera::setFov(double fov)
{
    if (p->d.fov == fov)
        return;

    p->d.fov = fov;
    p->d.valid = false;
    p->d.identity = false;
    Q_EMIT cameraChanged(camera());
}

ViewCamera::FovDirection
ViewCamera::fovDirection() const
{
    return p->d.direction;
}

void
ViewCamera::setFovDirection(ViewCamera::FovDirection direction)
{
    if (p->d.direction == direction)
        return;

    p->d.direction = direction;
    p->d.valid = false;
    p->d.identity = false;
    Q_EMIT cameraChanged(camera());
}

double
ViewCamera::focalLength() const
{
    return p->d.focalLength;
}

void
ViewCamera::setFocalLength(double focalLength)
{
    if (!std::isfinite(focalLength) || focalLength <= 0.0 || p->d.focalLength == focalLength)
        return;

    p->d.focalLength = focalLength;
    p->d.valid = false;
    p->d.identity = false;
    Q_EMIT cameraChanged(camera());
}

double
ViewCamera::sensorWidth() const
{
    return p->d.sensorWidth;
}

void
ViewCamera::setSensorWidth(double width)
{
    if (!std::isfinite(width) || width <= 0.0 || p->d.sensorWidth == width)
        return;

    p->d.sensorWidth = width;
    p->d.valid = false;
    p->d.identity = false;
    Q_EMIT cameraChanged(camera());
}

double
ViewCamera::sensorHeight() const
{
    return p->d.sensorHeight;
}

void
ViewCamera::setSensorHeight(double height)
{
    if (!std::isfinite(height) || height <= 0.0 || p->d.sensorHeight == height)
        return;

    p->d.sensorHeight = height;
    p->d.valid = false;
    p->d.identity = false;
    Q_EMIT cameraChanged(camera());
}

GfVec3d
ViewCamera::focusPoint() const
{
    return p->d.focusPoint;
}

void
ViewCamera::setFocusPoint(const GfVec3d& point)
{
    if (p->d.focusPoint == point)
        return;

    const GfCamera cam = p->camera();
    const GfVec3d camPos = cam.GetTransform().ExtractTranslation();

    p->d.focusPoint = point;
    p->d.center = point;
    p->d.distance = (camPos - point).GetLength();
    p->d.valid = false;
    p->d.identity = false;
    Q_EMIT cameraChanged(camera());
}

GfBBox3d
ViewCamera::boundingBox() const
{
    return p->d.boundingBox;
}

void
ViewCamera::setBoundingBox(const GfBBox3d& boundingBox)
{
    if (p->d.boundingBox == boundingBox)
        return;

    p->d.boundingBox = boundingBox;
    p->d.center = boundingBox.ComputeCentroid();
    p->d.focusPoint = p->d.center;
    p->d.range = boundingBox.ComputeAlignedRange();
    p->d.valid = false;
    p->d.identity = false;

    Q_EMIT cameraChanged(camera());
}

void
ViewCamera::setSceneRange(const GfRange3d& range)
{
    if (p->d.sceneRange && *p->d.sceneRange == range)
        return;
    p->d.sceneRange = range;
    p->d.valid = false;
    Q_EMIT cameraChanged(camera());
}

GfRange3d
ViewCamera::clippingSceneRange() const
{
    return p->d.sceneRange.value_or(p->d.range);
}

GfRange3d
ViewCamera::clippingPreviewRange() const
{
    return p->d.clippingPreviewRange;
}

void
ViewCamera::setClippingPreviewRange(const GfRange3d& range)
{
    if (p->d.clippingPreviewRange == range)
        return;
    p->d.clippingPreviewRange = range;
    p->d.valid = false;
}

void
ViewCamera::setAuxiliaryRange(const GfRange3d& range)
{
    if (p->d.auxiliaryRange == range)
        return;

    p->d.auxiliaryRange = range;
    p->d.valid = false;
    Q_EMIT cameraChanged(camera());
}

double
ViewCamera::fit() const
{
    return p->d.fit;
}

void
ViewCamera::setFit(double fit)
{
    if (p->d.fit == fit)
        return;

    p->d.fit = fit;
    p->d.valid = false;
    p->d.identity = false;
    Q_EMIT cameraChanged(camera());
}

ViewCamera::CameraUp
ViewCamera::cameraUp() const
{
    return p->d.cameraUp;
}

void
ViewCamera::setCameraUp(ViewCamera::CameraUp cameraUp)
{
    if (p->d.cameraUp == cameraUp)
        return;

    p->d.cameraUp = cameraUp;
    p->d.inverseUp = p->mapToCameraUp();
    p->d.valid = false;
    p->d.identity = false;
    Q_EMIT cameraChanged(camera());
}

double
ViewCamera::axisYaw() const
{
    return p->d.axisyaw;
}

void
ViewCamera::setAxisYaw(double yaw)
{
    if (p->d.axisyaw == yaw)
        return;

    p->d.axisyaw = yaw;
    p->d.valid = false;
    p->d.identity = false;
    Q_EMIT cameraChanged(camera());
}

double
ViewCamera::axisPitch() const
{
    return p->d.axispitch;
}

void
ViewCamera::setAxisPitch(double pitch)
{
    if (p->d.axispitch == pitch)
        return;

    p->d.axispitch = pitch;
    p->d.valid = false;
    p->d.identity = false;
    Q_EMIT cameraChanged(camera());
}

double
ViewCamera::axisRoll() const
{
    return p->d.axisroll;
}

void
ViewCamera::setAxisRoll(double roll)
{
    if (p->d.axisroll == roll)
        return;

    p->d.axisroll = roll;
    p->d.valid = false;
    p->d.identity = false;
    Q_EMIT cameraChanged(camera());
}

ViewCamera::CameraMode
ViewCamera::cameraMode() const
{
    return p->d.cameraMode;
}

void
ViewCamera::setCameraMode(ViewCamera::CameraMode cameraMode)
{
    if (p->d.cameraMode == cameraMode)
        return;

    p->d.cameraMode = cameraMode;
    p->d.valid = false;
    p->d.identity = false;
    Q_EMIT cameraChanged(camera());
}

double
ViewCamera::nearClipping() const
{
    return p->d.nearClipping;
}

void
ViewCamera::setNearClipping(double nearClipping)
{
    if (p->d.nearClipping == nearClipping)
        return;

    p->d.nearClipping = nearClipping;
    p->d.valid = false;
    p->d.identity = false;
    Q_EMIT cameraChanged(camera());
}

double
ViewCamera::farClipping() const
{
    return p->d.farClipping;
}

void
ViewCamera::setFarClipping(double farClipping)
{
    if (p->d.farClipping == farClipping)
        return;

    p->d.farClipping = farClipping;
    p->d.valid = false;
    p->d.identity = false;
    Q_EMIT cameraChanged(camera());
}

double
ViewCamera::cameraDistance() const
{
    return p->d.distance;
}

void
ViewCamera::setCameraDistance(double distance)
{
    if (p->d.distance == distance)
        return;

    p->d.distance = distance;
    p->d.valid = false;
    p->d.identity = false;
    Q_EMIT cameraChanged(camera());
}

void
ViewCamera::reset()
{
    resetView();
}

}  // namespace stageviz
