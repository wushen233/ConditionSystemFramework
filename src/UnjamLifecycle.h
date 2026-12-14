#pragma once

#include <algorithm>
#include <cmath>

namespace ConditionSystem
{
    inline float UnjamDuration(float seconds)
    {
        return std::isfinite(seconds) ? std::clamp(seconds, 0.1f, 5.0f) : 1.5f;
    }

    struct UnjamTimer
    {
        float duration;
        float elapsed{};

        float Advance(float delta, bool paused)
        {
            if (!paused && std::isfinite(delta))
                elapsed = std::min(duration, elapsed + std::clamp(delta, 0.0f, 0.1f));
            return elapsed / duration;
        }
    };
}
