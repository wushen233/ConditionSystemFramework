#if !defined(CSF_FAULT_CONTROLLER_REGRESSION)
#include "pch.h"
#endif
#include "HeatVisualConfig.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cwctype>
#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string_view>

namespace ConditionSystem::BarrelHeat
{
    namespace
    {
        using Json = nlohmann::json;

        std::string Name(const Json& value)
        {
            auto name = value.get<std::string>();
            if (name.empty() || name.size() > 255 || name.find('\0') != std::string::npos ||
                name.find_first_not_of(" \t\r\n") == std::string::npos)
                throw std::runtime_error("invalid or empty name");
            return name;
        }

        Names List(const Json& value, const std::string& key)
        {
            const auto& entries = value.at(key);
            if (!entries.is_array() || (key != "formIDs" && entries.size() > 64))
                throw std::runtime_error("invalid list: " + key);
            Names result;
            for (const auto& entry : entries) {
                auto name = Name(entry);
                if (std::ranges::find(result, name) == result.end()) result.push_back(std::move(name));
            }
            return result;
        }

        bool ValidID(std::string_view id)
        {
            const auto sep = id.find('|');
            if (!sep || sep == id.npos) return false;
            id.remove_prefix(sep + 1);
            if (id.starts_with("0x") || id.starts_with("0X")) id.remove_prefix(2);
            if (id.empty() || id.size() > 8) return false;
            std::uint32_t local{};
            const auto end = id.data() + id.size();
            const auto parsed = std::from_chars(id.data(), end, local, 16);
            return parsed.ec == std::errc{} && parsed.ptr == end && local > 0 && local <= 0xFFFFFFu;
        }

        VisualProfile ParseProfile(const Json& row)
        {
            VisualProfile p;
            p.name = Name(row.at("name"));
            if (row.contains("priority")) {
                const auto& rank = row.at("priority");
                if (!rank.is_number_integer() || rank.get<double>() < -2147483648. || rank.get<double>() > 2147483647.)
                    throw std::runtime_error("invalid priority");
                p.priority = rank.get<int>();
            }
            p.formIDs = List(row, "formIDs");
            if (p.formIDs.empty() || !std::ranges::all_of(p.formIDs, ValidID))
                throw std::runtime_error("expected plugin|localFormID");
            if (row.contains("meshes")) p.meshes = List(row, "meshes");
            if (row.contains("firstPersonMeshes")) p.firstPersonMeshes = List(row, "firstPersonMeshes");
            if (row.contains("thirdPersonMeshes")) p.thirdPersonMeshes = List(row, "thirdPersonMeshes");
            if (row.contains("muzzleNodes")) p.muzzleNodes = List(row, "muzzleNodes");
            p.autoDetect = row.value("autoDetect", false);
            const bool listed = row.contains("meshes") || p.firstPersonMeshes || p.thirdPersonMeshes;
            if (listed == p.autoDetect)
                throw std::runtime_error("provide mesh lists or autoDetect=true, exclusively");
            auto read = [&](const char* key, float& target) {
                if (!row.contains(key)) return;
                const auto& value = row.at(key);
                if (!value.is_number()) throw std::runtime_error(std::string("expected number: ") + key);
                const auto number = value.get<double>();
                if (!std::isfinite(number) || number < 0 || number > 4)
                    throw std::runtime_error(std::string("out of range: ") + key);
                target = static_cast<float>(number);
            };
            read("emissionStart", p.emissionStart);
            if (p.emissionStart >= 1.f) throw std::runtime_error("emissionStart must be below 1");
            read("emissionScale", p.emissionScale);
            read("lightScale", p.lightScale);
            read("hazeScale", p.hazeScale);
            return p;
        }
    }

    VisualConfig ReadVisuals(const std::filesystem::path& directory)
    {
        VisualConfig config;
        std::vector<std::filesystem::path> files;
        try {
            if (!std::filesystem::exists(directory)) return config;
            for (const auto& f : std::filesystem::directory_iterator(directory)) {
                auto ext = f.path().extension().wstring();
                std::ranges::transform(ext, ext.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
                if (ext == L".json" && f.is_regular_file()) files.push_back(f.path());
            }
        } catch (const std::filesystem::filesystem_error& error) {
            config.issues.emplace_back(error.what());
        }
        std::ranges::sort(files);
        for (const auto& file : files) {
            const auto utf8 = file.filename().u8string();
            const std::string source(utf8.begin(), utf8.end());
            try {
                std::ifstream input(file);
                if (!input) throw std::runtime_error("cannot open file");
                const auto doc = Json::parse(input, nullptr, true, true);
                if (doc.at("schemaVersion") != 1 || !doc.at("profiles").is_array())
                    throw std::runtime_error("expected schemaVersion 1 and profiles array");
                std::size_t index = 0;
                for (const auto& row : doc.at("profiles")) {
                    ++index;
                    try {
                        auto profile = ParseProfile(row);
                        profile.source = source;
                        config.profiles.push_back(std::move(profile));
                    } catch (const std::exception& error) {
                        config.issues.push_back(source + " #" + std::to_string(index) + ": " + error.what());
                    }
                }
            } catch (const std::exception& error) {
                config.issues.push_back(source + ": " + error.what());
            }
        }
        // The first resolved entry wins, including ties in filename and array order.
        std::stable_sort(config.profiles.begin(), config.profiles.end(),
            [](const auto& a, const auto& b) { return a.priority > b.priority; });
        return config;
    }
}
