// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 - present Mikael Sundell

#include "materialpurpose.h"
#include <pxr/usd/usdShade/tokens.h>

namespace stageviz {

QString
materialPurposeName(MaterialPurpose purpose)
{
    switch (purpose) {
    case MaterialPurpose::Default: return QStringLiteral("default");
    case MaterialPurpose::Preview: return QStringLiteral("preview");
    case MaterialPurpose::Full: return QStringLiteral("full");
    }
    return {};
}

std::optional<MaterialPurpose>
parseMaterialPurpose(const QString& name)
{
    for (const auto purpose : { MaterialPurpose::Default, MaterialPurpose::Preview, MaterialPurpose::Full }) {
        if (name == materialPurposeName(purpose))
            return purpose;
    }
    return std::nullopt;
}

pxr::TfToken
materialBindingPurpose(MaterialPurpose purpose)
{
    if (purpose == MaterialPurpose::Preview)
        return pxr::UsdShadeTokens->preview;
    if (purpose == MaterialPurpose::Full)
        return pxr::UsdShadeTokens->full;
    return pxr::UsdShadeTokens->allPurpose;
}

}  // namespace stageviz
