// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <QVariantMap>

namespace stageviz::http {
/**
 * @brief Registers the built-in read-only HTTP/HTTPS resolver before OpenUSD's first resolver use.
 *
 * Already registered third-party resolvers retain their URI schemes. Registration is process-local; downloads use the configured cache.
 *
 * @return Whether registration succeeded or all schemes already have a provider.
 */
bool
registerResolver();

/**
 * @brief Returns the active cache directory, limits, and disk usage.
 */

QVariantMap
cacheSettings();
/**
 * @brief Updates the shared cache settings; omitted keys retain their values.
 *
 * @param settings Optional directory, maxBytes, and maxAgeSeconds fields.
 * An empty directory selects temporary storage; zero maxBytes disables the limit.
 * @return False for invalid settings, an unwritable directory, or eviction failures.
 */
bool
setCacheSettings(const QVariantMap& settings);

/**
 * @brief Removes unused cache files while retaining currently leased assets.
 *
 * @return Whether all attempted removals succeeded.
 */
bool
clearCache();
}  // namespace stageviz::http
