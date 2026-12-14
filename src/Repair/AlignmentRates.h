#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <nlohmann/json.hpp>

namespace ConditionSystem::VendorRepair {
    struct ReputationOptions {
        bool enabled{true};
        bool refuseVilified{};
        std::uint8_t discount{100};
        std::uint8_t surcharge{100};

        int Percent(float alignment, int base) const noexcept
        {
            if (!enabled || !std::isfinite(alignment) || alignment < 0 || alignment >= 16 || std::trunc(alignment) != alignment)
                return -1;
            if (!base || (refuseVilified && alignment == 12)) return 0;
            const auto scale = base < 100 ? discount : surcharge;
            const int change = (std::abs(base - 100) * scale + 50) / 100;
            return std::clamp(base < 100 ? 100 - change : 100 + change, 1, 300);
        }
    };

    template<std::size_t N>
    struct AlignmentRates {
        std::array<std::uint32_t, N> percent{};

        explicit AlignmentRates(const nlohmann::json& values)
        {
            if (!values.is_array() || values.size() != N) throw std::invalid_argument("Incorrect alignment count");
            for (std::size_t i = 0; i < N; ++i) {
                const auto& v = values.at(i);
                if (!v.is_number_integer() || v < 0 || v > 300) throw std::invalid_argument("Expected alignment rate 0..300");
                percent[i] = v.get<std::uint32_t>();
            }
        }

        std::uint32_t Rate(float index) const noexcept
        {
            if (!std::isfinite(index) || index < 0 || index >= N || std::trunc(index) != index) return 100;
            return percent[static_cast<std::size_t>(index)];
        }
    };
}
