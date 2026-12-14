#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

namespace ConditionSystem::Math
{
    inline float WeaponWear(float rate, float attachment, float ammo, float skill,
        float attachmentFlat, float skillFlat, float global)
    {
        if (attachment <= 0.0f) return 0.0f;
        const float cost = rate * attachment * ammo * skill + attachmentFlat + skillFlat;
        return cost > 0.0f && global > 0.0f ? cost * global : 0.0f;
    }

    inline float ImpactWear(float damage, float hardness, float ammo)
    {
        return damage / hardness * ammo;
    }

    inline float ArmorWear(float base, float attachment, float skill,
        float attachmentFlat, float skillFlat, float global)
    {
        if (attachment <= 0.0f || global <= 0.0f) return 0.0f;
        const float cost = base * attachment * skill + attachmentFlat + skillFlat;
        if (!std::isfinite(cost) || cost <= 0.0f) return 0.0f;
        return (std::max)(0.01f, cost) * global;
    }

    inline std::uint64_t HitThrottleKey(std::uint32_t attacker, std::uint32_t source, int projectiles, bool continuous)
    {
        if (continuous || projectiles != 1) return attacker;
        return (static_cast<std::uint64_t>(source) << 32) | attacker;
    }

    inline bool WearableHit(float physical, bool energy, bool explosion)
    {
        return std::isfinite(physical) && (physical > 0.0f || energy || explosion);
    }

    inline float ChannelDamage(float physical, float typed, float resistedTyped)
    {
        const float raw = physical + typed;
        if (!std::isfinite(raw) || physical < 0 || typed <= 0 ||
            !(resistedTyped >= 0 && resistedTyped <= typed)) return 0;
        return raw;
    }

    // Restore only the fraction of observed mitigation lost with the regional armor.
    inline float AdjustRetained(float raw, float retained, float modeled, float regional)
    {
        if (modeled <= 0.0f || retained <= 0.0f) return retained;
        if (regional <= modeled) return retained * (regional / modeled);
        const float ceiling = raw * 0.99f;
        if (modeled >= ceiling || retained >= ceiling) return retained;
        const float loss = std::clamp((regional - modeled) / (ceiling - modeled), 0.0f, 1.0f);
        return retained + (ceiling - retained) * loss;
    }

    struct WearBasis
    {
        float raw;
        float absorbed;
    };

    inline std::optional<WearBasis> RegionalWear(float physical, float remainingPhysical,
        float typed, float remainingTyped)
    {
        const float raw = physical + typed;
        if (!std::isfinite(raw) || raw <= 0 || physical < 0 || typed < 0 ||
            !std::isfinite(remainingPhysical) || !std::isfinite(remainingTyped)) return std::nullopt;
        const float absorbed = std::clamp(physical - remainingPhysical, 0.0f, physical) +
            std::clamp(typed - remainingTyped, 0.0f, typed);
        return WearBasis{ raw, absorbed };
    }

    inline std::optional<WearBasis> ObservedWear(float total, float physical, float typed,
        float resistedTyped, float absorbed, float health)
    {
        if (!std::isfinite(absorbed) || absorbed < 0) return std::nullopt;
        // Pure explosions can carry physical values from a different damage scale.
        const float channels = ChannelDamage(physical, typed, resistedTyped);
        float raw = channels > 0 ? channels : total;
        if (!std::isfinite(raw) || raw <= 0) raw = health + absorbed;
        if (!std::isfinite(raw) || raw <= 0) return std::nullopt;
        return WearBasis{ raw, (std::min)(absorbed, raw) };
    }
}
