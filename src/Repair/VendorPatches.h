#pragma once
#include "VendorSkill.h"
#include <charconv>
#include <fstream>
#include <map>

namespace ConditionSystem::VendorRepair {
    struct VendorPatches {
        using Json = nlohmann::json;
        using Resolver = std::uint32_t (*)(const std::string&);
        ServiceOverrides rules;
        std::map<std::string, std::map<std::uint32_t, std::string>> affiliations;

        void Append(const Json& patch, const Json& groups, Resolver resolve)
        {
            if (!patch.is_object() || patch.empty()) throw std::invalid_argument("Expected vendor rules");
            auto next = *this;
            for (const auto& [scope, entries] : patch.items()) {
                if ((scope != "Classes" && scope != "Factions" && scope != "Actors" && scope != "References") || !entries.is_object())
                    throw std::invalid_argument("Invalid vendor scope " + scope);
                for (const auto& [key, entry] : entries.items()) {
                    ValidateLocalID(key);
                    if (!entry.is_object() || entry.empty()) throw std::invalid_argument("Expected options for " + key);
                    auto fields = entry;
                    const auto id = resolve(key);
                    if (fields.contains("Reputation")) {
                        const auto name = fields.at("Reputation").get<std::string>();
                        if (!name.empty() && !groups.contains(name)) throw std::invalid_argument("Unknown reputation " + name);
                        if (id) next.affiliations[scope][id] = name;
                        fields.erase("Reputation");
                    }
                    Service check;
                    ApplyService(check, fields);
                    if (id && !fields.empty()) next.rules[scope][id].update(fields);
                }
            }
            *this = std::move(next);
        }

        template<class Report>
        void Load(const std::filesystem::path& directory, const Json& groups, Resolver resolve, Report report)
        {
            std::vector<std::filesystem::path> files;
            if (!std::filesystem::exists(directory)) return;
            for (const auto& file : std::filesystem::directory_iterator(directory)) {
                if (file.is_regular_file() && file.path().extension() == ".json") files.push_back(file.path());
            }
            std::sort(files.begin(), files.end());
            for (const auto& path : files) {
                try {
                    std::ifstream input(path);
                    Append(Json::parse(input, nullptr, true, true), groups, resolve);
                } catch (const std::exception& e) {
                    report(path, e.what());
                    continue;
                }
                report(path, nullptr);
            }
        }
    };
}
