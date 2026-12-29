#pragma once

#include <filesystem>

namespace ConditionSystem::BarrelHeat
{
    constexpr float Intensity(float heat, float start) noexcept
    {
        if (!(heat > start)) return 0.f;
        if (heat >= 1.f) return 1.f;
        const float t = (heat - start) / (1.f - start);
        return t * (2.f - t);
    }

    struct Emission
    {
        float red, green, blue;
    };

    constexpr Emission Incandescence(float heat, float start = .06f, float scale = 1.f) noexcept
    {
        const float t = heat > start ? (heat < 1.f ? (heat - start) / (1.f - start) : 1.f) : 0.f;
        const float power = t * (.65f + 2.55f * t) * scale;
        return {power, power * (.008f + .19f * t * t), power * .012f * t * t};
    }

    void LoadVisuals(const std::filesystem::path& directory);
    void Configure(bool glow, bool haze, bool material, bool automatic);
    void ObserveOffhand(bool hot);
    void RequestFrame();
    void Reset();
}
