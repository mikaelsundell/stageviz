// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 - present Mikael Sundell

#pragma once

#include <QString>

namespace stageviz {

struct HydraPluginRuntime {
    QString renderManVersion;
    QString renderManRoot;
    QString renderManStartupPreference;
    bool packagedRenderMan = false;
};

/**
 * @brief Selects and prepares the application-local Hydra renderer plugins.
 *
 * @param pluginDir Application-local plugin directory.
 * @return Additional USD plugin directory to register, if available.
 */
QString
initHydraPlugins(const QString& pluginDir);

/**
 * @brief Returns the renderer runtime selected at startup.
 */
const HydraPluginRuntime&
hydraPluginRuntime();

/**
 * @brief Returns the preferred RenderMan version for the next launch.
 */
QString
preferredRenderManVersion();

/**
 * @brief Saves Auto, 28.0 or 27.3 as the preference for the next launch.
 *
 * @return True if the version was recognized.
 */
bool
setPreferredRenderManVersion(const QString& version);

}  // namespace stageviz
