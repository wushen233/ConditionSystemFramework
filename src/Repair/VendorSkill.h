#pragma once
#include "../ConditionMath.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <map>
#include <charconv>
#include <vector>
#include <stdexcept>
#include <nlohmann/json.hpp>

namespace ConditionSystem::VendorRepair {
    struct Fees {
        int rate{200};
        int minimum{1};
        int premium{};
        int barterBasis{10000};
        std::uint32_t serviceBasis{10000};
        bool operator==(const Fees&) const = default;
    };

    inline void ValidateLocalID(const std::string& key)
    {
        const auto bar = key.find('|');
        std::uint32_t local{};
        const auto* end = key.data() + key.size();
        if (!bar || bar == std::string::npos)
            throw std::invalid_argument("Expected plugin|hex ID: " + key);
        auto* start = key.data() + bar + 1;
        if (end - start >= 2 && start[0] == '0' && (start[1] == 'x' || start[1] == 'X')) start += 2;
        if (end - start > 8) throw std::invalid_argument("Invalid local ID: " + key);
        const auto parsed = std::from_chars(start, end, local, 16);
        if (parsed.ec != std::errc{} || parsed.ptr != end || !local || local > 0xFFFFFF)
            throw std::invalid_argument("Invalid local ID: " + key);
    }

    struct ItemFilter {
        std::vector<std::string> forms, keywords, categories;
        bool operator==(const ItemFilter&) const = default;
        bool empty() const { return forms.empty() && keywords.empty() && categories.empty(); }

        static ItemFilter Read(const nlohmann::json& json)
        {
            if (!json.is_object()) throw std::invalid_argument("Expected item filter object");
            ItemFilter result;
            for (const auto& [name, list] : json.items()) {
                auto values = list.get<std::vector<std::string>>();
                if (values.empty() || std::ranges::any_of(values, [](const auto& v) { return v.empty(); }))
                    throw std::invalid_argument("Empty item filter: " + name);
                if (name == "Forms") {
                    for (const auto& key : values) ValidateLocalID(key);
                    result.forms = std::move(values);
                } else if (name == "Keywords") result.keywords = std::move(values);
                else if (name == "Categories") result.categories = std::move(values);
                else throw std::invalid_argument("Unknown item filter: " + name);
            }
            return result;
        }

        template<class Form, class Keyword, class Category>
        bool matches(Form form, Keyword keyword, Category category) const
        {
            return std::ranges::any_of(forms, form) || std::ranges::any_of(keywords, keyword) ||
                std::ranges::any_of(categories, category);
        }
    };

    inline bool InServiceRange(float initial, float current)
    {
        return std::isfinite(initial) && std::isfinite(current) && initial >= 0 && current >= 0 && current <= initial + 128.0f;
    }

    struct Service {
        Fees fees;
        int skill{100};
        int pricePercent{100};
        bool enabled{true};
        bool weapons{true};
        bool armor{true};
        bool apparel{true};
        int reputationPercent{-1};
        ItemFilter allow, deny;

        template<class Form, class Keyword, class Category>
        bool accepts(Form form, Keyword keyword, Category category) const
        {
            return !deny.matches(form, keyword, category) && (allow.empty() || allow.matches(form, keyword, category));
        }

        bool operator==(const Service&) const = default;
        bool available() const { return enabled && (weapons || armor || apparel); }
    };

    using ServiceOverrides = std::map<std::string, std::map<std::uint32_t, nlohmann::json>, std::less<>>;

    inline void ApplyService(Service& rule, const nlohmann::json& entry)
    {
        const auto read = [](const nlohmann::json& value, int limit) {
            if (!value.is_number_integer() || value < 1 || value > limit)
                throw std::invalid_argument("Expected integer in 1.." + std::to_string(limit));
            return value.get<int>();
        };
        if (!entry.is_object()) {
            rule.skill = read(entry, 100);
            return;
        }
        for (const auto& [name, value] : entry.items()) {
            if (name == "Skill") rule.skill = read(value, 100);
            else if (name == "PricePercent") rule.pricePercent = read(value, 1000);
            else if (name == "Enabled") rule.enabled = value.get<bool>();
            else if (name == "Weapons") rule.weapons = value.get<bool>();
            else if (name == "Armor") rule.armor = value.get<bool>();
            else if (name == "Apparel") rule.apparel = value.get<bool>();
            else if (name == "Allow") rule.allow = ItemFilter::Read(value);
            else if (name == "Deny") rule.deny = ItemFilter::Read(value);
            else throw std::invalid_argument("Unknown service option: " + name);
        }
    }

    inline Service ResolveService(const nlohmann::json& config, std::uint32_t profession,
        std::uint32_t faction, std::uint32_t actor, std::uint32_t reference,
        std::uint32_t (*resolve)(const std::string&), const ServiceOverrides& overrides = {})
    {
        Service rule;
        if (!config.at("DefaultSkill").is_number_integer()) throw std::invalid_argument("Invalid default skill");
        ApplyService(rule, config.at("DefaultSkill"));
        const auto apply = [&](const nlohmann::json& entry) { ApplyService(rule, entry); };
        if (config.contains("Defaults")) apply(config.at("Defaults"));
        const auto match = [&](const char* group, std::uint32_t id) {
            if (!id) return;
            if (config.contains(group)) {
                const auto& entries = config.at(group);
                if (!entries.is_object()) throw std::invalid_argument(group);
                for (const auto& [key, value] : entries.items()) {
                    if (resolve(key) == id) apply(value);
                }
            }
            if (const auto level = overrides.find(group); level != overrides.end()) {
                const auto patch = level->second.find(id);
                if (patch != level->second.end()) apply(patch->second);
            }
        };
        match("Classes", profession);
        match("Factions", faction);
        match("Actors", actor);
        match("References", reference);
        return rule;
    }

    inline float RepairTarget(int skill)
    {
        return (200 + 3 * skill) / 500.0f;
    }

    inline std::int64_t Price(int value, float health, std::uint32_t count, const Service& rule)
    {
        const float target = RepairTarget(rule.skill);
        if (!rule.available() || !rule.fees.serviceBasis || !count || value <= 0 || !std::isfinite(health) || health < 0 || health >= target) return 0;
        const auto& fees = rule.fees;
        const double gain = value * (Math::ConditionValueMultiplier(target) - Math::ConditionValueMultiplier(health));
        const double factor = double(fees.rate) * rule.pricePercent * (10000 + fees.premium * rule.skill)
            * fees.barterBasis / 1e12;
        const double unit = std::max(double(fees.minimum), std::ceil(gain * factor * (double(fees.serviceBasis) / 10000)));
        if (unit > INT32_MAX / count) return 0;
        return static_cast<std::int64_t>(unit) * count;
    }
}
