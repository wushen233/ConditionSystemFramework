#pragma once

#include "ProfileManager.h"
#include <algorithm>

namespace ConditionSystem::DurabilityProfiles
{
    inline bool ExactExclusion(const auto& profiles, std::uint32_t id)
    {
        return id != 0 && std::any_of(profiles.begin(), profiles.end(), [id](const auto& entry) {
            return entry.isExcluded && std::find(entry.formIDs.begin(), entry.formIDs.end(), id) != entry.formIDs.end();
        });
    }

    inline bool HasPredicate(const CategoryPredicate& predicate)
    {
        return !predicate.all.empty() || !predicate.any.empty() || !predicate.none.empty();
    }

    inline bool LegacyArmorRule(const ArmorProfile& profile, std::string_view name, std::string_view keyword)
    {
        return profile.name == name && profile.formIDs.empty() && !HasPredicate(profile.appliesTo) &&
            profile.keywords.size() == 1 && profile.keywords.front().size() == 1 &&
            profile.keywords.front().front() == keyword;
    }

    inline bool MaterialBase(const ArmorProfile& profile)
    {
        const auto& rule = profile.appliesTo;
        return rule.all.size() == 1 && rule.all.front().starts_with("Armor.Material.") &&
            rule.any.empty() && rule.none.empty() && !profile.isExcluded;
    }

    struct Modifiers
    {
        float maximum{ 1.0f };
        float multiplier{ 1.0f };
        float flat{};

        void Add(const DurabilityCategoryModifier& modifier)
        {
            maximum *= modifier.maxDurabilityMult;
            multiplier *= modifier.degradeMult;
            flat += modifier.degradeRateFlat;
        }

        void Apply(auto& profile) const
        {
            profile.maxDurability *= maximum;
            profile.degradeRate = profile.degradeRate * multiplier + flat;
        }
    };
}
