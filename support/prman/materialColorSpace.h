// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 - present Mikael Sundell
#pragma once

#include <MaterialXCore/Document.h>
#include <pxr/imaging/hd/materialNetworkInterface.h>
#include <pxr/imaging/hd/sceneIndex.h>

PXR_NAMESPACE_OPEN_SCOPE
namespace HdPrman_MaterialColorSpace {

/**
 * @brief
 * Resolves the selected USD RenderSettings color space from Hydra.
 */
TfToken
ActiveColorSpace(const HdSceneIndexBaseRefPtr& scene);

/**
 * @brief
 * Returns the SDK scene color space name for a supported USD token.
 */
const char*
NativeColorSpace(const TfToken& colorSpace);

/**
 * @brief
 * Returns the MaterialX shader target matching the RenderMan scene space.
 */
const char*
MaterialXTarget(const TfToken& colorSpace);

/**
 * @brief
 * Returns the built-in shader library with transforms into the selected target.
 */
MaterialX::DocumentPtr
MaterialXLibrary(const TfToken& colorSpace);

/**
 * @brief
 * Converts tagged color parameters sent directly to the RenderMan surface adapter.
 */
void
ConvertTerminalColors(HdMaterialNetworkInterface* network, const TfToken& terminal, const TfToken& colorSpace);

}  // namespace HdPrman_MaterialColorSpace
PXR_NAMESPACE_CLOSE_SCOPE
