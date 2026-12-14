#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace ConditionSystem::Math
{
    inline double ConditionValueMultiplier(float condition)
    {
        if (!std::isfinite(condition)) return 1.0;
        if (condition > 1.0f) return 1.0 + 0.2 * (std::min)(double(condition) - 1.0, 1.0);
        const double c = (std::max)(0.0, double(condition));
        return c * std::sqrt(c);
    }

    inline std::int32_t ConditionValue(std::int32_t base, float condition)
    {
        const double adjusted = base * ConditionValueMultiplier(condition);
        return static_cast<std::int32_t>(std::clamp(adjusted, base > 0 ? 1.0 : 0.0,
            double((std::numeric_limits<std::int32_t>::max)())));
    }

    enum class ArmorWearPhase { Scratch, Normal, Glance };
    enum class WeaponDegradationMode : int { NewVegas = 0, Fallout76 = 1 };

    inline float FiniteClamped(float value, float fallback, float minimum, float maximum)
    {
        return std::isfinite(value) ? (std::clamp)(value, minimum, maximum) : fallback;
    }

    inline float RepairLimit(float value, bool overrepair)
    {
        if (!std::isfinite(value) || value < 0.0f) return 1.0f;
        return (std::min)(value, overrepair ? 2.0f : 1.0f);
    }

    inline int ClampedInteger(int value, int minimum, int maximum)
    {
        return (std::clamp)(value, minimum, maximum);
    }

    inline void NormalizeRangePair(float& minimum, float& maximum, float fallbackMinimum, float fallbackMaximum,
        float allowedMinimum, float allowedMaximum)
    {
        if (!std::isfinite(minimum)) minimum = fallbackMinimum;
        if (!std::isfinite(maximum)) maximum = fallbackMaximum;
        minimum = (std::clamp)(minimum, allowedMinimum, allowedMaximum);
        maximum = (std::clamp)(maximum, allowedMinimum, allowedMaximum);
        if (minimum > maximum) std::swap(minimum, maximum);
    }

    inline float WeaponDegradationMultiplier(
        WeaponDegradationMode mode,
        float durabilityPercent,
        float penaltyThreshold,
        float penaltyMultMid,
        float penaltyMultLow,
        float linearMinMult)
    {
        if (!std::isfinite(durabilityPercent)) return 1.0f;
        const float durability = (std::clamp)(durabilityPercent, 0.0f, 1.0f);

        if (mode == WeaponDegradationMode::Fallout76) {
            const float minimum = std::isfinite(linearMinMult) ? (std::clamp)(linearMinMult, 0.0f, 1.0f) : 0.5f;
            return minimum + (1.0f - minimum) * durability;
        }

        const float threshold = std::isfinite(penaltyThreshold) ? (std::clamp)(penaltyThreshold, 0.0f, 1.0f) : 0.75f;
        if (durability >= threshold) return 1.0f;

        const float mid = std::isfinite(penaltyMultMid) ? (std::clamp)(penaltyMultMid, 0.0f, 1.0f) : 0.75f;
        const float low = std::isfinite(penaltyMultLow) ? (std::clamp)(penaltyMultLow, 0.0f, 1.0f) : 0.5f;
        if (durability >= threshold * 0.5f) return mid;
        return low;
    }

    inline float WeaponOverRepairMultiplier(float durabilityPercent)
    {
        if (!std::isfinite(durabilityPercent) || durabilityPercent <= 1.0f) return 1.0f;
        return 1.0f + 0.2f * (durabilityPercent - 1.0f);
    }

    inline float WeaponDamageMultiplier(
        WeaponDegradationMode mode,
        float durabilityPercent,
        float penaltyThreshold,
        float penaltyMultMid,
        float penaltyMultLow,
        float linearMinMult)
    {
        if (durabilityPercent > 1.0f) return WeaponOverRepairMultiplier(durabilityPercent);
        return WeaponDegradationMultiplier(mode, durabilityPercent, penaltyThreshold, penaltyMultMid, penaltyMultLow, linearMinMult);
    }

    inline float WeaponDegradationThreshold(WeaponDegradationMode mode, float penaltyThreshold)
    {
        if (mode == WeaponDegradationMode::Fallout76) return 1.0f;
        return std::isfinite(penaltyThreshold) ? (std::clamp)(penaltyThreshold, 0.0f, 1.0f) : 0.75f;
    }

    inline void NormalizePhaseThresholds(float& glance, float& scratch)
    {
        if (!std::isfinite(glance) || !std::isfinite(scratch)) {
            glance = 0.7f;
            scratch = 0.3f;
            return;
        }
        glance = (std::clamp)(glance, 0.0f, 1.0f);
        scratch = (std::clamp)(scratch, 0.0f, 1.0f);
        if (scratch > glance) std::swap(scratch, glance);
        if (scratch == glance) {
            glance = 0.7f;
            scratch = 0.3f;
        }
    }

    inline ArmorWearPhase SelectArmorWearPhase(float blocked, float glance, float scratch)
    {
        NormalizePhaseThresholds(glance, scratch);
        if (blocked >= glance) return ArmorWearPhase::Glance;
        if (blocked <= scratch) return ArmorWearPhase::Scratch;
        return ArmorWearPhase::Normal;
    }

    inline float ValidMaximum(float value, float fallback)
    {
        return std::isfinite(value) && value > 0.0f ? value : fallback;
    }

    template<class Thresholds>
    auto SelectSkillThreshold(const Thresholds& thresholds, float skillValue)
        -> const typename Thresholds::value_type*
    {
        if (!std::isfinite(skillValue)) return nullptr;
        const typename Thresholds::value_type* selected = nullptr;
        for (const auto& tier : thresholds) {
            if (skillValue >= tier.threshold && (!selected || tier.threshold > selected->threshold))
                selected = &tier;
        }
        return selected;
    }
}
