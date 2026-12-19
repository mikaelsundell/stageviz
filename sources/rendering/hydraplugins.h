// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 - present Mikael Sundell

#pragma once

#include <QString>

namespace stageviz {

/**
 * @brief Prepares the runtime environment for packaged Hydra renderer plugins.
 *
 * @param pluginDir Application-local USD plugin directory.
 */
void
initHydraPlugins(const QString& pluginDir);

}  // namespace stageviz
