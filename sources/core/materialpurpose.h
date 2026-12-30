// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 - present Mikael Sundell

#pragma once

#include <QString>
#include <optional>
#include <pxr/base/tf/token.h>

namespace stageviz {

/**
 * @brief Selects the material binding a view requests.
 */
enum class MaterialPurpose { Default, Preview, Full };

/**
 * @brief Returns the stable name used by settings and Python.
 */
QString
materialPurposeName(MaterialPurpose purpose);

/**
 * @brief Parses a supported material purpose name.
 */
std::optional<MaterialPurpose>
parseMaterialPurpose(const QString& name);

/**
 * @brief Returns the USD binding token for an explicitly selected purpose.
 */
pxr::TfToken
materialBindingPurpose(MaterialPurpose purpose);

}  // namespace stageviz
