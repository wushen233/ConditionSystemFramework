#pragma once

#include <string_view>

namespace ConditionSystem::Repair
{
    enum class MaterialAction { Block, Ask, Consume, Refresh };

    struct MaterialProtection {
        bool locked, equipped, favorite, legendary;
        constexpr bool operator==(const MaterialProtection&) const = default;

        constexpr MaterialAction Action(bool warnFavorite, bool warnLegendary, const MaterialProtection* approved) const
        {
            if (locked) return MaterialAction::Block;
            if (approved) return *this == *approved ? MaterialAction::Consume : MaterialAction::Refresh;
            if (equipped || (favorite && warnFavorite) || (legendary && warnLegendary)) return MaterialAction::Ask;
            return MaterialAction::Consume;
        }
    };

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
