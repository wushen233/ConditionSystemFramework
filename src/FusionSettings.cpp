#include "pch.h"
#include "FusionSettings.h"
#include "ConditionUI.h"
#include <fusionframework/Translations.h>
#include <fusionframework/Task.h>
#include <fusionframework/Paths.h>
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

        struct Row {
            Option spec;
            std::string group, label, help, first, second;
        };

        std::string Translate(const char* key)
        {
            return key && *key ? fusionframework::translations::Text(key, key) : std::string{};
        }

        class Page final : public fusionui::Client
        {
        public:
            std::vector<Row> rows;
            std::string error;
            std::uint32_t generation{};

            void Refresh()
            {
                const auto current = fusionframework::translations::detail::FrameworkGeneration();
                if (!rows.empty() && generation == current) return;
                generation = current;
                error = Translate("$CSF_SaveFailed");
                rows.clear();
                for (const auto& o : options)
                    rows.push_back({o, Translate(o.group), Translate(o.label), Translate(o.help), Translate(o.first), Translate(o.second)});
            }
            std::string_view active;
            bool scrollTop{};

            void DrawSettingsNavigation(const fusionui::FrameContext&) override
            {
                Refresh();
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

            void Apply(bool reset)
            {
                if (!reset && !pending) return;
                const bool saved = Store().Update([&](cfg::Document& doc) {
                    doc.Overlay(reset ? Defaults() : edits);
                });
                REX::INFO("[CSF][ConfigAudit] R51 action={} saved={}", reset ? "reset" : "edit", saved);
                failed = !saved;
                edits = {};
                pending = false;
                if (saved) {
                    if (auto* tasks = F4SE::GetTaskInterface())
                        tasks->AddTask([] { SettingsManager::GetSingleton()->Load(); });
                }
            }

            void Draw(const fusionui::FrameContext&) override
            {
                Refresh();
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
                if (pending && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) Apply(false);
            }
            void OnFocusChanged(bool focused) override { if (!focused) Apply(false); }
        };
        Page page;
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
        page.Refresh();
        if (!fusionui::Register(page, {.name = "CSFSettings", .settings = true, .settingsLabel = "$CSF_ModName",
                .settingsCategory = "Fusion", .settingsVersion = "2.0.0", .settingsReset = [] { page.Apply(true); }})) {
            REX::ERROR("[CSF] Fusion settings registration failed");
            return;
        }
        static std::atomic_uint32_t indexed{};
        const auto rebuild = [] {
            const auto current = fusionframework::translations::detail::FrameworkGeneration();
            std::vector<fusionui::SettingsEntry> index;
            index.push_back({Translate("$CSF_ModName"), {}, {}, {}});
            for (const auto& o : options)
                index.push_back({Translate(o.label), Translate(o.group), Translate(o.help), std::string("@") + o.group});
            fusionui::SetSettingsIndex(page, index);
            indexed.store(current);
            REX::INFO("[CSF] Fusion settings indexed: language={} generation={} rows={}",
                fusionframework::translations::ActiveLanguage(), current, index.size() - 1);
        };
        rebuild();
        // Global search can run while another mod owns the settings window.
        fusionframework::task::Every(std::chrono::milliseconds{250}, [] {
            return indexed.load() != fusionframework::translations::detail::FrameworkGeneration();
        }, rebuild);
    }
}
