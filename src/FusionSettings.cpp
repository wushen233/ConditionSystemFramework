#include "pch.h"
#include "FusionSettings.h"
#include "ProfileManager.h"
#include "ConditionMath.h"
#include "WeaponFaultController.h"
#include <array>
#include <format>
#include "ConditionUI.h"
#include "Translation.h"
#include <fusionframework/Paths.h>
#include <fusionframework/SettingsBackup.h>
#include <vector>
#include <fusionui/Settings.h>
#include <fusionui/modern/Widgets.h>
#include <cmath>
#include <atomic>
#include <algorithm>

namespace ConditionSystem::FusionSettings
{
    namespace
    {
        namespace cfg = fusionframework::config;
        std::atomic<VendorRepair::ReputationOptions> reputation{VendorRepair::ReputationOptions{}};

        void UpdateReputation(const cfg::Document& doc)
        {
            const auto scale = [&](const char* key) {
                return static_cast<std::uint8_t>(std::clamp<std::int64_t>(doc.GetInt("Mechanics", key, 100), 0, 200));
            };
            reputation.store(VendorRepair::ReputationOptions{
                doc.GetBool("Mechanics", "bVendorReputation", true),
                doc.GetBool("Mechanics", "bVendorRefuseVilified", false),
                scale("iVendorDiscountScale"), scale("iVendorSurchargeScale")});
        }
        namespace w = fusionui::modern::w;
        struct Option {
            const char *table, *key, *group, *label, *help, *first, *second;
            double low, high, step;
        };
        #include "FusionOptions.inl"

        struct HeatField {
            const char* table;
            const char* key;
            const char* label;
            float HeatParameters::*member;
            float maximum, step;
        };
        constexpr HeatField heatFields[] = {
            {"WeaponHeat.PerShot", "fOverheatHeatPerShot", "$CSF_WeaponShot", &HeatParameters::perShot, 1.f, .005f},
            {"WeaponHeat.CooldownRate", "fOverheatCooldownRate", "$CSF_WeaponRate", &HeatParameters::cooldownRate, 5.f, .05f},
            {"WeaponHeat.CooldownDelay", "fOverheatCooldownDelay", "$CSF_WeaponDelay", &HeatParameters::cooldownDelay, 10.f, .05f}
        };
        constexpr auto heatGroup = "$CSF_MCM_SectionOverheat";
        std::atomic<std::shared_ptr<const WeaponHeatConfig>> heatConfig{std::make_shared<WeaponHeatConfig>()};

        float ReadHeatValue(const cfg::Document& doc, const HeatField& field, std::string_view table,
            std::string_view key, float fallback)
        {
            return Math::FiniteClamped(float(doc.GetFloat(table, key, fallback)), fallback, 0.f, field.maximum);
        }

        void LoadHeatConfig(const cfg::Document& doc)
        {
            auto config = std::make_shared<WeaponHeatConfig>();
            auto& base = config->defaults;
            for (const auto& field : heatFields)
                base.*field.member = ReadHeatValue(doc, field, "Mechanics", field.key, base.*field.member);
            for (const auto& field : heatFields) {
                const auto* table = doc.Table(field.table);
                if (!table) continue;
                for (const auto& entry : table->as_table()) {
                    const auto& key = entry.first;
                    if (key.find('|') == std::string::npos) continue;
                    const auto id = ParseFormID(key);
                    if (!id) continue;
                    auto& params = config->weapons.try_emplace(id, base).first->second;
                    params.*field.member = ReadHeatValue(doc, field, field.table, key, base.*field.member);
                }
            }
            REX::INFO("[CSF][HeatConfig] shot={} rate={} delay={} weapons={}",
                base.perShot, base.cooldownRate, base.cooldownDelay, config->weapons.size());
            heatConfig.store(std::move(config));
        }

        struct HeatWeapon {
            std::uint32_t id{};
            std::string key, name;
        };
        using HeatWeapons = std::array<HeatWeapon, 2>;
        std::atomic<std::shared_ptr<const HeatWeapons>> equippedHeat{std::make_shared<HeatWeapons>()};

        HeatWeapon DescribeWeapon(RE::TESObjectWEAP* weapon)
        {
            if (!weapon) return {};
            HeatWeapon result{weapon->GetFormID(), {}, {}};
            const auto* file = weapon->GetFile(0);
            if (!file || (result.id >> 24) == 0xFF) return result;
            const auto local = result.id & (file->IsLight() ? 0xFFFu : 0xFFFFFFu);
            result.key = std::format("{}|0x{:08X}", file->GetFilename(), local);
            if (const auto* name = weapon->As<RE::TESFullName>(); name && name->GetFullName())
                result.name = name->GetFullName();
            if (result.name.empty()) result.name = result.key;
            return result;
        }

        const cfg::Document& Defaults()
        {
            static const auto doc = cfg::Document::Parse(defaults);
            return doc;
        }

        cfg::Store& Store()
        {
            static const auto path = fusionframework::paths::GameRoot() / "Data/F4SE/Plugins/ConditionSystemFramework.toml";
            static cfg::Store store(path, defaults);
            return store;
        }

        void QueueReload()
        {
            if (auto* tasks = F4SE::GetTaskInterface())
                tasks->AddTask([] { SettingsManager::GetSingleton()->Load(); });
        }

        void RegisterBackup()
        {
            namespace backup = fusionframework::backup;
            std::vector<backup::Label> labels{
                {"General", "bEnable", "$CSF_Backup_bEnable"},
                {"General", "fWidgetScale", "$CSF_Backup_fWidgetScale"},
                {"General", "fWidgetX", "$CSF_Backup_fWidgetX"},
                {"General", "fWidgetY", "$CSF_Backup_fWidgetY"},
                {"General", "iSwfCndStyle", "$CSF_Backup_iSwfCndStyle"},
                {"General", "iWidgetType", "$CSF_Backup_iWidgetType"},
                {"Mechanics", "fLinearMinMult", "$CSF_Backup_fLinearMinMult"},
                {"Mechanics", "fPenaltyMultLow", "$CSF_Backup_fPenaltyMultLow"},
                {"Mechanics", "fPenaltyMultMid", "$CSF_Backup_fPenaltyMultMid"},
                {"Mechanics", "fPenaltyThreshold", "$CSF_Backup_fPenaltyThreshold"},
                {"Mechanics", "iVendorRate", "$CSF_Backup_iVendorRate"},
                {"UI", "bShowItemCardCND", "$CSF_Backup_bShowItemCardCND"},
                {"UI", "bShowWidgetText", "$CSF_Backup_bShowWidgetText"},
                {"UI", "bUseCustomColor", "$CSF_Backup_bUseCustomColor"},
                {"UI", "fHeatWidgetScale", "$CSF_Backup_fHeatWidgetScale"},
                {"UI", "fHeatWidgetX", "$CSF_Backup_fHeatWidgetX"},
                {"UI", "fHeatWidgetY", "$CSF_Backup_fHeatWidgetY"},
                {"UI", "fJuryStatsOffsetX", "$CSF_Backup_fJuryStatsOffsetX"},
                {"UI", "fJuryStatsOffsetY", "$CSF_Backup_fJuryStatsOffsetY"},
                {"UI", "fJuryStatsRowSpacing", "$CSF_Backup_fJuryStatsRowSpacing"},
                {"UI", "fUnjamScale", "$CSF_Backup_fUnjamScale"},
                {"UI", "fUnjamX", "$CSF_Backup_fUnjamX"},
                {"UI", "fUnjamY", "$CSF_Backup_fUnjamY"},
                {"UI", "iCndColorMode", "$CSF_Backup_iCndColorMode"},
                {"UI", "iHeatColorMode", "$CSF_Backup_iHeatColorMode"},
                {"UI", "iHeatWidgetType", "$CSF_Backup_iHeatWidgetType"},
                {"UI", "iItemCardCNDPosition", "$CSF_Backup_iItemCardCNDPosition"},
                {"UI", "iJuryStatsColorMode", "$CSF_Backup_iJuryStatsColorMode"},
                {"UI", "iUnjamColorMode", "$CSF_Backup_iUnjamColorMode"},
                {"UI", "iUnjamWidgetType", "$CSF_Backup_iUnjamWidgetType"},
                {"UI", "sCustomColor", "$CSF_Backup_sCustomColor"},
            };
            for (const auto& o : options) labels.push_back({o.table, o.key, o.label});
            const auto result = backup::Register({sizeof(backup::FileV1), "ConditionSystemFramework", "$CSF_ModName",
                labels.data(), static_cast<std::uint32_t>(labels.size()), QueueReload});
            if (result == backup::Result::Registered)
                REX::INFO("[CSF] Fusion backup v1 registered file=ConditionSystemFramework.toml labels={}", labels.size());
            else if (result == backup::Result::Unavailable)
                REX::WARN("[CSF] Fusion backup v1 unavailable. Settings remain local. Install a Framework build with third-party backups.");
            else
                REX::ERROR("[CSF] Fusion backup v1 registration rejected for ConditionSystemFramework.toml");
        }

        struct Row {
            Option spec;
            std::string group, label, help, first, second;
        };

        class Page final : public fusionui::Client
        {
        public:
            std::vector<Row> rows;
            std::string error, title;
            std::string_view active;
            bool scrollTop{};

            void DrawSettingsNavigation(const fusionui::FrameContext&) override
            {
                std::string_view previous;
                for (const auto& row : rows) {
                    const std::string_view key = row.spec.group;
                    if (key == previous) continue;
                    previous = key;
                    if (w::NavigationItem(row.spec.group, row.group.c_str(), nullptr, active == key)) {
                        active = key;
                        scrollTop = true;
                    }
                }
            }
            bool failed{};
            bool pending{};
            cfg::Document edits;
            std::string removeTable, removeWeapon;

            void DrawWeaponHeat(const cfg::Document& doc)
            {
                const auto weapons = equippedHeat.load();
                const auto help = L10n::T("$CSF_WeaponHeatHelp");
                bool available = false;
                for (const auto& weapon : *weapons) {
                    if (weapon.key.empty()) continue;
                    available = true;
                    bool heading = false;
                    ImGui::PushID(weapon.key.c_str());
                    for (const auto& field : heatFields) {
                        const auto label = L10n::T(field.label);
                        if (!fusionui::SettingsMatches(label, help)) continue;
                        if (!heading) {
                            w::Heading(L10n::T("$CSF_WeaponHeat") + "  " + weapon.name);
                            heading = true;
                        }
                        const float base = ReadHeatValue(doc, field, "Mechanics", field.key, HeatParameters{}.*field.member);
                        float value = ReadHeatValue(doc, field, field.table, weapon.key, base);
                        const bool custom = doc.Has(field.table, weapon.key);
                        ImGui::PushID(field.table);
                        w::BeginRow(label, custom);
                        if (w::RowReset(custom, L10n::T("$CSF_HeatInherit").c_str())) {
                            removeTable = field.table;
                            removeWeapon = weapon.key;
                            pending = true;
                        }
                        if (w::SliderFloat("##number", value, 0.f, field.maximum, field.step < .01f ? "%.3f" : "%.2f")) {
                            edits.Set(field.table, weapon.key,
                                std::clamp(std::round(value / field.step) * field.step, 0.f, field.maximum));
                            pending = true;
                        }
                        w::EndRow(help);
                        ImGui::PopID();
                    }
                    ImGui::PopID();
                }
                if (!available && fusionui::SettingsMatches(L10n::T("$CSF_WeaponHeat"), help))
                    w::Callout(L10n::T("$CSF_HeatEquip"));
            }

            void Apply(bool reset)
            {
                if (!reset && !pending) return;
                const bool saved = Store().Update([&](cfg::Document& doc) {
                    doc.Overlay(reset ? Defaults() : edits);
                    if (reset) doc.Remove("", "WeaponHeat");
                    else if (!removeTable.empty()) doc.Remove(removeTable, removeWeapon);
                });
                REX::INFO("[CSF][ConfigAudit] R51 action={} saved={}", reset ? "reset" : "edit", saved);
                failed = !saved;
                edits = {};
                removeTable.clear();
                removeWeapon.clear();
                pending = false;
                if (saved) QueueReload();
            }

            void Draw(const fusionui::FrameContext&) override
            {
                if (const auto jump = fusionui::TakeSettingsJump(*this)) {
                    for (const auto& row : rows) {
                        if (jump->page == std::string("@") + row.spec.group) {
                            active = row.spec.group;
                            scrollTop = false;
                            break;
                        }
                    }
                }
                if (std::exchange(scrollTop, false)) ImGui::SetScrollY(0);
                const bool searching = !fusionui::SettingsSearch().empty();
                const auto snapshot = Store().LoadShared();
                cfg::Document draft;
                if (pending) { draft = *snapshot; draft.Overlay(edits); }
                const auto& doc = pending ? draft : *snapshot;
                if (failed) w::Callout(error, w::Tone::Error);
                std::string_view heading;
                for (const auto& row : rows) {
                    if (!searching && active != row.spec.group) continue;
                    if (!fusionui::SettingsMatches(row.label, row.help)) continue;
                    if (heading != row.group) {
                        heading = row.group;
                        w::Heading(heading);
                    }
                    const auto& [table, key, group, label, help, first, second, low, high, step] = row.spec;
                    const auto& base = Defaults();
                    const auto* original = base.Find(table, key);
                    const auto* current = doc.Find(table, key);
                    const bool changed = current && *current != *original;
                    ImGui::PushID(key);
                    w::BeginRow(row.label, changed);
                    if (w::RowReset(changed)) {
                        if (*key == 'b') edits.Set(table, key, original->as_boolean());
                        else if (*key == 'i') edits.Set(table, key, original->as_integer());
                        else if (*key == 's') edits.Set(table, key, std::string(original->as_string()));
                        else edits.Set(table, key, original->as_floating());
                        pending = true;
                    }
                    if (*first) {
                        const char* choices[]{row.first.c_str(), row.second.c_str()};
                        const int selected = *key == 'b' ? int(doc.GetBool(table, key, base.GetBool(table, key, false))) :
                            int(doc.GetInt(table, key, base.GetInt(table, key, 0)));
                        const auto picked = w::Segmented("##choice", choices, std::clamp(selected, 0, 1));
                        if (picked >= 0 && picked != selected) {
                            if (*key == 'b') edits.Set(table, key, picked != 0);
                            else edits.Set(table, key, picked);
                            pending = true;
                        }
                    } else if (*key == 'b') {
                        const bool on = doc.GetBool(table, key, base.GetBool(table, key, false));
                        if (w::Switch("##enabled", on)) {
                            edits.Set(table, key, !on);
                            pending = true;
                        }
                    } else if (*key == 'i') {
                        int value = int(doc.GetInt(table, key, base.GetInt(table, key, 0)));
                        if (w::SliderInt("##integer", value, int(low), int(high))) {
                            edits.Set(table, key, value);
                            pending = true;
                        }
                    } else {
                        float value = float(doc.GetFloat(table, key, base.GetFloat(table, key, 0)));
                        if (w::SliderFloat("##number", value, float(low), float(high), step < .01 ? "%.3f" : step < 1 ? "%.2f" : "%.0f")) {
                            edits.Set(table, key, float(std::clamp(std::round(value / step) * step, low, high)));
                            pending = true;
                        }
                    }
                    w::EndRow(row.help);
                    ImGui::PopID();
                }
                if (searching || active == heatGroup) DrawWeaponHeat(doc);
                if (pending && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) Apply(false);
            }
            void OnFocusChanged(bool focused) override { if (!focused) Apply(false); }
        };
        Page page;
    }

    std::shared_ptr<const WeaponHeatConfig> HeatConfig() { return heatConfig.load(); }

    void ObserveHeatWeapons(RE::TESObjectWEAP* main, RE::TESObjectWEAP* offhand)
    {
        if (main && offhand && main->GetFormID() == offhand->GetFormID()) offhand = nullptr;
        const auto previous = equippedHeat.load();
        if ((*previous)[0].id == (main ? main->GetFormID() : 0) &&
            (*previous)[1].id == (offhand ? offhand->GetFormID() : 0)) return;
        // Transfer owned text only. The settings renderer must not walk the player's inventory.
        equippedHeat.store(std::make_shared<HeatWeapons>(HeatWeapons{DescribeWeapon(main), DescribeWeapon(offhand)}));
    }

    VendorRepair::ReputationOptions Reputation() noexcept { return reputation.load(); }

    std::shared_ptr<const cfg::Document> Snapshot()
    {
        return Store().LoadShared();
    }

    std::shared_ptr<const cfg::Document> Load()
    {
        auto doc = Store().LoadShared();
        UpdateReputation(*doc);
        LoadHeatConfig(*doc);
        REX::INFO("[CSF][ConfigAudit] R51 legacyImport=disabled juryCap={} workbenchCap={} logging={}",
            doc->GetFloat("Mechanics", "fJuryRepairCap", 1.0),
            doc->GetFloat("Mechanics", "fWorkbenchRepairCap", 2.0),
            doc->GetBool("Debug", "bEnableLogging", false));
        return doc;
    }

    void Register()
    {
        if (!page.rows.empty()) return;
        UpdateReputation(*Store().LoadShared());
        page.active = options[0].group;
        page.title = LOC("$CSF_ModName");
        if (page.title.empty() || page.title.starts_with('$')) page.title = "Condition System Framework";
        page.error = LOC("$CSF_SaveFailed");
        std::vector<fusionui::SettingsEntry> index;
        for (const auto& o : options) {
            auto& row = page.rows.emplace_back(Row{o, LOC(o.group), LOC(o.label), LOC(o.help), LOC(o.first), LOC(o.second)});
            index.push_back({row.label, row.group, row.help, std::string("@") + o.group});
        }
        if (!fusionui::Register(page, {.name = "CSFSettings", .settings = true, .settingsLabel = page.title.c_str(),
                .settingsCategory = "wushen", .settingsVersion = "2.0.0", .settingsReset = [] { page.Apply(true); }})) {
            REX::ERROR("[CSF] Fusion settings registration failed");
            return;
        }
        RegisterBackup();
        for (const auto& field : heatFields)
            index.push_back({LOC(field.label), LOC(heatGroup), LOC("$CSF_WeaponHeatHelp"), std::string("@") + heatGroup});
        fusionui::SetSettingsIndex(page, index);
        REX::INFO("[CSF] Fusion settings registered: {} rows", index.size());
    }
}
