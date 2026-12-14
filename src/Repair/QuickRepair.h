#pragma once

#include <string_view>

namespace ConditionSystem::Repair
{
    enum class JuryMenuAction { Show, AtLimit, NoMaterials, Close };

    constexpr JuryMenuAction ResolveJuryMenu(bool opening, bool hasChoices, float before, float limit)
    {
        if (hasChoices) return JuryMenuAction::Show;
        if (!opening) return JuryMenuAction::Close;
        return before >= limit ? JuryMenuAction::AtLimit : JuryMenuAction::NoMaterials;
    }

    constexpr bool SimplifiedChinese(std::string_view language)
    {
        return language == "zhhans" || language == "cn" || language == "zh-cn";
    }
}
