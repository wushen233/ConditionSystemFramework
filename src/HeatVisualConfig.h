#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace ConditionSystem::BarrelHeat
{
    using Names = std::vector<std::string>;

    struct VisualProfile
    {
        std::string source;
        std::string name;
        int priority{};
        Names formIDs;
        bool autoDetect{};
        Names meshes;
        std::optional<Names> firstPersonMeshes;
        std::optional<Names> thirdPersonMeshes;
        Names muzzleNodes;
        float emissionStart{ .06f };
        float emissionScale{ 1.f };
        float lightScale{ 1.f };
        float hazeScale{ 1.f };

        const Names& Meshes(bool first) const noexcept
        {
            const auto& names = first ? firstPersonMeshes : thirdPersonMeshes;
            return names ? *names : meshes;
        }
    };

    struct VisualConfig
    {
        std::vector<VisualProfile> profiles;
        Names issues;
    };

    VisualConfig ReadVisuals(const std::filesystem::path& directory);
}
