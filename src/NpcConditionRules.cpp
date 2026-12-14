#include "pch.h"
#include "ConditionCore.h"
#include "ProfileManager.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <shared_mutex>

namespace ConditionSystem {
    namespace {
        using Json = nlohmann::json;
        struct Range { float low, high; };
        struct Rule {
            std::string name;
            int priority;
            RE::TESFaction* faction;
            RE::BGSKeyword* keyword;
            RE::TESNPC* base;
            int minLevel, maxLevel;
            std::optional<Range> weapon, armor;
        };

        std::shared_mutex rulesMutex;
        std::vector<Rule> rules;

        template<class T>
        T* Resolve(const Json& row, const char* key)
        {
            if (!row.contains(key)) return nullptr;
            const auto id = row.at(key).get<std::string>();
            const auto split = id.find('|');
            if (split != std::string::npos) {
                const auto hex = id.substr(split + 1);
                const auto start = hex.starts_with("0x") || hex.starts_with("0X") ? 2u : 0u;
                if (!split || hex.size() <= start || hex.size() > start + 8 ||
                    hex.find_first_not_of("0123456789abcdefABCDEF", start) != std::string::npos)
                    throw std::runtime_error("invalid identifier " + id);
            }
            const auto form = id.empty() ? 0 : ParseFormID(id);
            auto* value = form ? RE::TESForm::GetFormByID<T>(form) : nullptr;
            if (!value) throw std::runtime_error("missing or wrong form type " + id);
            return value;
        }

        std::optional<Range> ReadRange(const Json& row, const char* key)
        {
            if (!row.contains(key)) return std::nullopt;
            const auto& pair = row.at(key);
            if (!pair.is_array() || pair.size() != 2 || !pair[0].is_number() || !pair[1].is_number())
                throw std::runtime_error("expected [min, max]");
            Range range{ pair[0].get<float>(), pair[1].get<float>() };
            if (!(0.0f <= range.low && range.low <= range.high && range.high <= 1.0f))
                throw std::runtime_error("expected 0 <= min <= max <= 1");
            return range;
        }

        Rule ParseRule(const Json& row)
        {
            for (const auto& [key, value] : row.items()) {
                if (key != "name" && key != "priority" && key != "faction" && key != "keyword" &&
                    key != "npc" && key != "minLevel" && key != "maxLevel" && key != "weapon" && key != "armor")
                    throw std::runtime_error("unknown field " + key);
                if ((key == "priority" || key == "minLevel" || key == "maxLevel") &&
                    (!value.is_number_integer() || value.get<double>() < -2147483648.0 || value.get<double>() > 2147483647.0))
                    throw std::runtime_error("invalid integer " + key);
            }
            Rule rule{ row.at("name").get<std::string>(), row.value("priority", 0),
                Resolve<RE::TESFaction>(row, "faction"), Resolve<RE::BGSKeyword>(row, "keyword"),
                Resolve<RE::TESNPC>(row, "npc"), row.value("minLevel", 0), row.value("maxLevel", 32767),
                ReadRange(row, "weapon"), ReadRange(row, "armor") };
            if (rule.name.empty() || (!rule.weapon && !rule.armor) || rule.minLevel < 0 ||
                rule.maxLevel > 32767 || rule.maxLevel < rule.minLevel ||
                (!rule.faction && !rule.keyword && !rule.base && !row.contains("minLevel") && !row.contains("maxLevel")))
                throw std::runtime_error("invalid name, selectors, level bounds or ranges");
            return rule;
        }
    }

    void LoadNpcConditionRules()
    {
        namespace fs = std::filesystem;
        const fs::path dir = "Data/F4SE/Plugins/ConditionSystemFramework/Loot/InitialCondition";
        std::vector<fs::path> paths;
        std::error_code ec;
        for (fs::directory_iterator it(dir, ec); !ec && it != fs::directory_iterator{}; it.increment(ec)) {
            if (it->path().extension() == ".json" && it->is_regular_file(ec)) paths.push_back(it->path());
            if (ec) break;
        }
        if (ec && ec != std::errc::no_such_file_or_directory)
            REX::WARN("[CSF][NpcRules] directory error={}", ec.value());
        std::ranges::sort(paths);
        std::vector<Rule> loaded;
        std::size_t inactive = 0;
        for (const auto& path : paths) {
            try {
                std::ifstream input(path);
                const auto doc = Json::parse(input, nullptr, true, true);
                if (doc.at("schema") != 1 || !doc.at("rules").is_array()) throw std::runtime_error("expected schema 1 and rules array");
                if (doc.contains("requiresPlugin")) {
                    const auto plugin = doc.at("requiresPlugin").get<std::string>();
                    if (plugin.empty()) throw std::runtime_error("empty requiresPlugin");
                    if (!FindLoadedPlugin(plugin)) {
                        ++inactive;
                        continue;
                    }
                }
                std::size_t index = 0;
                for (const auto& row : doc.at("rules")) {
                    try {
                        loaded.push_back(ParseRule(row));
                    } catch (const std::exception& e) {
                        REX::WARN("[CSF][NpcRules] file={} index={} skipped: {}", path.filename().string(), index, e.what());
                    }
                    ++index;
                }
            } catch (const std::exception& e) {
                REX::WARN("[CSF][NpcRules] file={} skipped: {}", path.filename().string(), e.what());
            }
        }
        std::stable_sort(loaded.begin(), loaded.end(), [](const Rule& a, const Rule& b) { return a.priority > b.priority; });
        REX::INFO("[CSF][NpcRules] files={} loaded={} inactive={}", paths.size(), loaded.size(), inactive);
        std::unique_lock lock(rulesMutex);
        rules.swap(loaded);
    }

    void ApplyNpcConditionRule(RE::TESObjectREFR& owner, bool weapon, float& low, float& high)
    {
        auto* actor = owner.As<RE::Actor>();
        if (!actor || actor->IsPlayerRef()) return;
        std::shared_lock lock(rulesMutex);
        const char* name = "global";
        int level = -1;
        for (const auto& rule : rules) {
            const auto& range = weapon ? rule.weapon : rule.armor;
            if (!range || (rule.base && actor->GetObjectReference() != rule.base)) continue;
            if (rule.faction && !actor->IsInFaction(rule.faction)) continue;
            if (rule.keyword && !actor->HasKeywordHelper(rule.keyword, nullptr)) continue;
            if (rule.minLevel || rule.maxLevel != 32767) {
                if (level < 0) level = actor->GetLevel();
                if (level < rule.minLevel || level > rule.maxLevel) continue;
            }
            low = range->low;
            high = range->high;
            name = rule.name.c_str();
            break;
        }
        if (g_mcmSettings.enableLogging.load())
            REX::INFO("[CSF][NpcRule] actor={:08X} type={} rule={} min={:.3f} max={:.3f}",
                owner.GetFormID(), weapon ? "weapon" : "armor", name, low, high);
    }
}
