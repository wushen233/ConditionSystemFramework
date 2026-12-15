#include "pch.h"
#include "PapyrusEvents.h"
#include "FusionHudCondition.h"
#include "ConditionUI.h"

#include "ConditionCore.h"
#include "ConditionMarker.h"
#include <RE/E/ExamineMenu.h>
#include "ConditionWorkbench.h"
#include "InspectRepair.h"
#include "ProfileManager.h"
#include "Repair/RepairSystem.h"
#include "Repair/QuickRepair.h"
#include "Repair/VendorRepair.h"
#include "Translation.h"
#include <fusionframework/Condition.h>
#include <fusionui/Keybindings.h>
#include <fusionframework/Translations.h>
#include <fusionhud/Provider.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string_view>

namespace ConditionSystem::FusionHudCondition
{
    namespace
    {
        constexpr auto kProviderName = "ConditionSystemFramework";
        constexpr std::string_view kJuryRigging = "csf.jury-rigging";
        constexpr auto kJuryRiggingKey = RE::BS_BUTTON_CODE::kB;
        constexpr char kJuryRiggingKeyLabel[] = "B";

        std::optional<float> DisplayCondition(RE::TESBoundObject*, const RE::ExtraDataList*);

        bool CanJuryRepair(RE::TESBoundObject* object, const void* data)
        {
            auto* extra = static_cast<RE::ExtraDataList*>(const_cast<void*>(data));
            const float condition = DisplayCondition(object, extra).value_or(1.0f);
            return !g_isRepairMenuOpen.load() && condition < 1.0f && condition < GetJuryRepairLimit(object, extra);
        }

        void RepairHotkeys(void*, FUSIONHUD_PipboyHotkeySink* sink)
        {
            if (!sink || !sink->add) return;
            const auto* host = fusionhud::FindHost();
            FUSIONHUD_PipboySelection selection{ sizeof(selection) };
            if (!host || !host->pipboySelection || !host->pipboySelection(&selection)) return;
            auto* object = static_cast<RE::TESBoundObject*>(const_cast<void*>(selection.object));
            if (!object || !GetItemFlags(object).enableDurabilitySystem) return;

            if (!g_isRepairMenuOpen.load() && g_mcmSettings.enablePipboyJuryRepair.load()) {
                const auto label = LOC("$CSF_JuryAction");
                const FUSIONHUD_PipboyHotkey hint{ sizeof(hint), kJuryRigging.data(), kJuryRiggingKeyLabel, label.c_str(), CanJuryRepair(object, selection.extra),
                    FUSIONHUD_HOTKEY_PAD | FUSIONHUD_HOTKEY_KEYBOARD, static_cast<std::uint32_t>(kJuryRiggingKey), static_cast<std::uint32_t>(RE::BS_BUTTON_CODE::kYButton), 0.0f };
                sink->add(sink->host, &hint);
            }
        }

        bool PipboyRepair(bool open)
        {
            const auto* host = fusionhud::FindHost();
            FUSIONHUD_PipboySelection selection{ sizeof(selection) };
            if (!host || !host->pipboySelection || !g_mcmSettings.enablePipboyJuryRepair.load() ||
                !host->pipboySelection(&selection)) return false;
            auto* object = static_cast<RE::TESBoundObject*>(const_cast<void*>(selection.object));
            if (!object || !GetItemFlags(object).enableDurabilitySystem || !CanJuryRepair(object, selection.extra)) return false;
            if (open) Repair::OpenFusionJuryRigging(*host,
                static_cast<RE::TESBoundObject*>(const_cast<void*>(selection.object)),
                static_cast<const RE::ExtraDataList*>(selection.extra), selection.stackIndex);
            return true;
        }

        void RepairHotkey(void*, const char* id)
        {
            if (id && id == kJuryRigging) PipboyRepair(true);
        }

        void RepairAction(void*, std::uint64_t revision, const char* action, std::uint32_t row)
        {
            if (action && !VendorRepair::Action(revision, action) && !Workbench::FusionWorkbenchAction(revision, action, row)) Repair::FusionJuryRiggingAction(revision, action, row);
        }

        std::optional<float> DisplayCondition(RE::TESBoundObject* object, const RE::ExtraDataList* extra)
        {
            if (!object || !extra) return std::nullopt;
            const auto flags = GetItemFlags(object);
            if (!flags.enableDurabilitySystem || !flags.showDurabilityUI) return std::nullopt;

            float encoded;
            {
                RE::BSAutoReadLock lock{ extra->extraRWLock };
                const auto* health = static_cast<const RE::ExtraHealth*>(extra->extraData.GetByType(RE::ExtraHealth::TYPE));
                if (!health) return std::nullopt;
                encoded = health->health;
            }
            if (!std::isfinite(encoded) || encoded < 0.0f || encoded > 2.0f) {
                return std::nullopt;
            }
            return std::min(NormalizeCondition(object, encoded), 2.0f);
        }

        template <class Record>
        std::optional<float> EquippedCondition(RE::PlayerCharacter& player, std::uint32_t hand, Record& output)
        {
            if (!player.currentProcess) return std::nullopt;
            RE::BGSObjectInstance equipped{ nullptr, nullptr };
            player.GetEquippedItem(&equipped, RE::BGSEquipIndex{ hand });
            const auto selected = fusionframework::condition::SelectEquippedWeapon(player, equipped, hand);
            if (!selected) return std::nullopt;

            RE::BSTSmartPointer<RE::ExtraDataList> extra;
            {
                RE::BSAutoReadLock lock{ player.inventoryList->rwLock };
                extra = selected->stack->extra;
            }
            const auto value = DisplayCondition(selected->object, extra.get());
            if (!value) return std::nullopt;
            if (hand == 0) {
                SetConditionMarker(output, selected->object);
            } else if constexpr (requires { output.leftConditionThreshold; }) {
                if (FUSIONHUD_HAS(Record, &output, leftConditionThreshold))
                    output.leftConditionThreshold = ConditionMarkerThreshold(selected->object);
            }
            return value;
        }

        void Weapon(void*, FUSIONHUD_Weapon* out)
        {
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (!player) return;
            if (const auto condition = EquippedCondition(*player, 0, *out);
                condition && FUSIONHUD_HAS(FUSIONHUD_Weapon, out, condition)) {
                fusionhud::Claim(out, FUSIONHUD_WEAPON_CONDITION, &FUSIONHUD_Weapon::condition, *condition);
            }
            if (FUSIONHUD_HAS(FUSIONHUD_Weapon, out, leftCondition)) {
                if (const auto condition = EquippedCondition(*player, 1, *out)) {
                    fusionhud::Claim(out, FUSIONHUD_WEAPON_LEFT_CONDITION, &FUSIONHUD_Weapon::leftCondition, *condition);
                }
            }
        }

        template <class Subject>
        std::optional<float> SubjectCondition(const Subject& subject)
        {
            return DisplayCondition(
                static_cast<RE::TESBoundObject*>(const_cast<void*>(subject.object)),
                static_cast<const RE::ExtraDataList*>(subject.extra));
        }

        std::uintptr_t benchObject{}, benchExtra{};

        void RepairFrame(void*, const FUSIONHUD_InspectSubject* subject, FUSIONHUD_InspectFrame* frame,
            FUSIONHUD_InspectHintSink* sink)
        {
            benchObject = benchExtra = 0;
            if (!subject || !FUSIONHUD_HAS(FUSIONHUD_InspectSubject, subject, workbench) ||
                !subject->menu || !subject->object || !sink || !sink->add || g_isRepairMenuOpen.load()) return;
            auto* menu = static_cast<RE::ExamineMenu*>(const_cast<void*>(subject->menu));
            if (menu->textEntry || menu->virtualKeyboardPendingEvt || !menu->inputEventHandlingEnabled ||
                menu->queueHide || menu->hiding || menu->inventorySource.get().get() != RE::PlayerCharacter::GetSingleton()) return;
            const bool bench = subject->workbench != 0;
            if (bench) {
                Scaleform::GFx::Value level;
                if (!menu->workbenchRef || menu->inspectMode || !menu->menuObj.IsObject() ||
                    !menu->menuObj.GetMember("inventoryLevel", &level) || !level.IsBoolean() || !level.GetBoolean() ||
                    (!g_mcmSettings.enableWorkbenchMaterialRepair.load() && !g_mcmSettings.enableRepairKits.load())) return;
            } else if (!menu->inspectMode || !g_mcmSettings.enableRepairKits.load()) return;
            const auto object = reinterpret_cast<std::uintptr_t>(subject->object);
            const auto extra = reinterpret_cast<std::uintptr_t>(subject->extra);
            const bool supported = bench && frame && FUSIONHUD_HAS(FUSIONHUD_InspectFrame, frame, bench);
            if (supported) Workbench::ConsumeEntry(menu->workbenchRef->GetFormID());
            const bool active = supported && Workbench::RepairMode();
            benchObject = object;
            benchExtra = extra;
            if (supported) {
                const auto label = active ? LOC("$CSF_BenchModify") : LOC("$CSF_BenchRepair");
                const FUSIONHUD_InspectHint toggle{sizeof(toggle), "csf.mode", "B", "", label.c_str(), 1, 1,
                    static_cast<std::uint32_t>(kJuryRiggingKey)};
                sink->add(sink->host, &toggle);
                if (!active) return;
            }
            const auto& view = Workbench::RepairPreview(object, extra, SubjectCondition(*subject).value_or(1.0f), bench);
            const auto tools = LOC("$CSF_InspectRepairTools") + " (" + std::to_string(view.tools) + ")";
            if (active) {
                static FUSIONHUD_BenchMode mode{};
                static std::vector<FUSIONHUD_RepairCost> costs;
                static std::vector<std::int32_t> tagged;
                static std::string title, header, secondary;
                title = LOC("$CSF_FusionRepair");
                header = LOC("$CSF_BenchRequires");
                secondary = tools;
                costs.clear();
                tagged.clear();
                for (const auto& line : view.lines) {
                    costs.push_back({sizeof(FUSIONHUD_RepairCost), line.name.c_str(), line.need, line.have});
                    tagged.push_back(line.tagged);
                }
                mode = {title.c_str(), header.c_str(), title.c_str(), secondary.c_str(), view.available, view.tools > 0,
                        static_cast<std::uint32_t>(costs.size()), costs.data(), tagged.data()};
                frame->bench = &mode;
                const auto label = view.untag ? LOC("$CSF_UntagMissing") : LOC("$CSF_TagMissing");
                const FUSIONHUD_InspectHint tag{sizeof(tag), view.untag ? "csf.untag" : "csf.tag", "Q", "", label.c_str(),
                    view.missing, 1, static_cast<std::uint32_t>(RE::BS_BUTTON_CODE::kQ)};
                sink->add(sink->host, &tag);
                return;
            }
            const auto label = bench ? LOC("$CSF_FusionRepair") : tools;
            const FUSIONHUD_InspectHint hint{sizeof(hint), bench ? "csf.bench" : "csf.repair",
                bench ? kJuryRiggingKeyLabel : "T", "", label.c_str(), view.tools > 0 || (bench && !view.lines.empty()), bench,
                static_cast<std::uint32_t>(bench ? kJuryRiggingKey : RE::BS_BUTTON_CODE::kT)};
            sink->add(sink->host, &hint);
        }

        void RepairHint(void*, const char* id)
        {
            if (!id || g_isRepairMenuOpen.load()) return;
            const std::string_view action(id);
            if (action == "csf.repair" && g_mcmSettings.enableRepairKits.load())
                Workbench::RequestFusionWorkbench(0, 0);
            else if (benchObject && action == "csf.mode") Workbench::ToggleMode();
            else if (benchObject && action == "csf.bench") Workbench::RequestFusionWorkbench(benchObject, benchExtra);
            else if (benchObject && Workbench::RepairMode()) {
                const bool tag = action == "csf.tag" || action == "csf.untag";
                if (tag || action == "bench.primary" || action == "bench.secondary")
                    Workbench::RequestFusionWorkbench(benchObject, benchExtra, action == "bench.secondary", tag, action == "csf.untag");
            }
        }

        void Inspect(void*, const FUSIONHUD_InspectSubject* subject, FUSIONHUD_InspectItem* out, FUSIONHUD_InspectEffectSink*)
        {
            if (!FUSIONHUD_HAS(FUSIONHUD_InspectSubject, subject, extra) ||
                !FUSIONHUD_HAS(FUSIONHUD_InspectItem, out, condition)) return;
            if (const auto condition = SubjectCondition(*subject)) {
                fusionhud::Claim(out, FUSIONHUD_INSPECT_CONDITION, &FUSIONHUD_InspectItem::condition, *condition);
                SetConditionMarker(*out, static_cast<RE::TESBoundObject*>(const_cast<void*>(subject->object)));
            }
        }

        void ItemRow(void*, const FUSIONHUD_ItemSubject* subject, FUSIONHUD_ItemRow* out)
        {
            if (!FUSIONHUD_HAS(FUSIONHUD_ItemSubject, subject, extra) ||
                !FUSIONHUD_HAS(FUSIONHUD_ItemRow, out, condition)) return;
            if (const auto condition = SubjectCondition(*subject)) {
                fusionhud::Claim(out, FUSIONHUD_ITEM_CONDITION, &FUSIONHUD_ItemRow::condition, *condition);
                SetConditionMarker(*out, static_cast<RE::TESBoundObject*>(const_cast<void*>(subject->object)));
            }
        }

        void FavoritesSlot(void*, const FUSIONHUD_FavoritesSubject* subject, FUSIONHUD_FavoritesSlot* out)
        {
            if (!FUSIONHUD_HAS(FUSIONHUD_FavoritesSubject, subject, extra) ||
                !FUSIONHUD_HAS(FUSIONHUD_FavoritesSlot, out, condition)) return;
            if (const auto condition = SubjectCondition(*subject)) {
                fusionhud::Claim(out, FUSIONHUD_FAVORITES_CONDITION, &FUSIONHUD_FavoritesSlot::condition, *condition);
                SetConditionMarker(*out, static_cast<RE::TESBoundObject*>(const_cast<void*>(subject->object)));
            }
        }
    }

    bool CanOpenPipboyRepair() { return PipboyRepair(false); }

    void OpenPipboyRepair()
    {
        if (auto* tasks = F4SE::GetTaskInterface())
            tasks->AddUITask([] { RepairHotkey(nullptr, kJuryRigging.data()); });
    }

    void Register()
    {
        const auto language = fusionframework::translations::ActiveLanguage();
        fusionframework::translations::Load("CSF_Fusion", language == "zhhans" ? "cn" : language);
        REX::INFO("[CSF] Fusion repair language={} label={}", language, LOC("$CSF_JuryAction"));
        const auto* host = fusionhud::FindHost();
        if (!host || !host->registerProvider) return;

        FUSIONHUD_Provider provider{};
        provider.size = sizeof(provider);
        provider.name = kProviderName;
        provider.weapon = Weapon;
        if (ConditionUI::RegisterOverlay()) provider.drawing = ConditionUI::HudDrawing;
        else REX::ERROR("[CSF] Fusion UI overlay registration failed");
        provider.lootContainer = [](void*, const void* container, const void* corpse, std::int32_t opened) {
            // Direct targets already use quickLootUpdate and the container menu event.
            if (opened || !corpse || !container || !g_mcmSettings.randomLootDurability.load()) return;
            auto* actor = const_cast<RE::Actor*>(static_cast<const RE::Actor*>(corpse));
            if (actor->IsPlayerRef() || !actor->IsDead(false) || !actor->inventoryList) return;
            if (g_mcmSettings.enableLogging.load()) {
                static std::uint32_t logged{};
                if (logged++ < 24)
                    REX::INFO("[CSF][Loot] R56c source=nearby corpse={:08X}", actor->GetFormID());
            }
            RandomizeInventoryDurability(actor);
        };
        provider.quickLootUpdate = [](void*, void*, const void* target, std::int32_t phase) {
            if (phase != 1 || !target || !g_mcmSettings.randomLootDurability.load()) return;
            auto ref = static_cast<const RE::ObjectRefHandle*>(target)->get();
            if (ref && ref.get() != RE::PlayerCharacter::GetSingleton())
                RandomizeInventoryDurability(ref.get());
        };
        provider.inspectItem = Inspect;
        provider.itemRow = ItemRow;
        provider.favoritesSlot = FavoritesSlot;
        if (host->pipboySelection) {
            provider.pipboyTab = Repair::JuryPage;
            provider.pipboyTabAction = Repair::JuryInput;
            provider.pipboyHotkeys = RepairHotkeys;
            provider.pipboyHotkey = RepairHotkey;
        }
        if (FUSIONHUD_HAS(FUSIONHUD_Api, host, repairHide) && host->repairShow && host->repairHide) provider.repairAction = RepairAction;
        if (provider.repairAction) {
            provider.advance = [](void*, const FUSIONHUD_Tick*, FUSIONHUD_Overlays*) { VendorRepair::AdvanceSwitch(); ScriptEvents::Advance(); };
            provider.vendorServiceLabel = VendorRepair::ServiceLabel;
            provider.openVendorService = VendorRepair::OpenService;
            provider.repairCheckout = VendorRepair::Pay;
            provider.rolloverHints = VendorRepair::Hint;
            provider.inspectFrame = RepairFrame;
            provider.inspectHint = RepairHint;
        }
        if (host->registerProvider(&provider)) {
            if (provider.repairAction) {
                VendorRepair::Register(*host);
                const bool registered = fusionui::keys::RegisterHotkey(kProviderName, "$CSF_ModName",
                    {"RepairEquipped", "$CSF_QuickRepairHotkey", 0, 0}, [host] { Repair::OpenEquippedRepair(*host); });
                REX::INFO("[CSF][QuickRepair] registered={}", registered);
            }
            REX::INFO("[CSF] Fusion HUD condition provider registered.");
        } else {
            REX::WARN("[CSF] Fusion HUD condition provider registration failed.");
        }
    }
}
