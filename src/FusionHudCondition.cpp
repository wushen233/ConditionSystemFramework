#include "pch.h"
#include <RE/C/ControlMap.h>
#pragma comment(lib, "user32.lib")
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
#include <fusionframework/InputHandlers.h>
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
        constexpr auto kJuryRiggingKey = RE::BS_BUTTON_CODE::kJ;
        constexpr char kJuryRiggingKeyLabel[] = "J";

        bool RepairSelection(const FUSIONHUD_Api& host, FUSIONHUD_PipboySelection& selection)
        {
            if (!g_mcmSettings.enablePipboyJuryRepair.load() || !host.pipboySelection(&selection)) return false;
            auto* object = static_cast<RE::TESBoundObject*>(const_cast<void*>(selection.object));
            return object && GetItemFlags(object).enableDurabilitySystem;
        }

        void RepairHotkeys(void*, FUSIONHUD_PipboyHotkeySink* sink)
        {
            if (!sink || !sink->add) return;
            const auto* host = fusionhud::FindHost();
            FUSIONHUD_PipboySelection selection{ sizeof(selection) };
            if (!host || !host->pipboySelection || !host->pipboySelection(&selection)) return;
            auto* object = static_cast<RE::TESBoundObject*>(const_cast<void*>(selection.object));
            if (!object || !GetItemFlags(object).enableDurabilitySystem) return;

            if (g_mcmSettings.enablePipboyJuryRepair.load()) {
                const auto label = LOC("$CSF_MCM_SectionJuryMenu");
                const FUSIONHUD_PipboyHotkey hint{ sizeof(hint), kJuryRigging.data(), kJuryRiggingKeyLabel, label.c_str(), 1,
                    FUSIONHUD_HOTKEY_PAD, static_cast<std::uint32_t>(kJuryRiggingKey), static_cast<std::uint32_t>(RE::BS_BUTTON_CODE::kYButton), 0.0f };
                sink->add(sink->host, &hint);
            }
        }

        void RepairHotkey(void*, const char* id)
        {
            if (!id || id != kJuryRigging) return;
            const auto* host = fusionhud::FindHost();
            FUSIONHUD_PipboySelection selection{ sizeof(selection) };
            if (!host || !RepairSelection(*host, selection)) return;
            Repair::OpenFusionJuryRigging(*host,
                static_cast<RE::TESBoundObject*>(const_cast<void*>(selection.object)),
                static_cast<const RE::ExtraDataList*>(selection.extra), selection.stackIndex);
        }

        class JuryRiggingInput final : public RE::BSInputEventUser
        {
        public:
            bool ShouldHandleEvent(const RE::InputEvent* event) override
            {
                return event && event->eventType == RE::INPUT_EVENT_TYPE::kButton &&
                    event->device == RE::INPUT_DEVICE::kKeyboard;
            }

            void OnButtonEvent(const RE::ButtonEvent* event) override
            {
                if (!event || !event->QJustPressed()) return;
                if (Workbench::IsExamineMenuOpen()) {
                    auto* menus = RE::UI::GetSingleton();
                    auto examine = menus ? menus->GetMenu<RE::ExamineMenu>() : nullptr;
                    if (!examine || !examine->inspectMode || event->GetBSButtonCode() != RE::BS_BUTTON_CODE::kT ||
                        !g_mcmSettings.enableRepairKits.load()) return;
                    REX::INFO("[CSF-WB] Inspect T pressed disabled={} busy={}", bool(event->disabled), g_isRepairMenuOpen.load());
                    if (!event->disabled && !g_isRepairMenuOpen.load()) Workbench::RequestFusionWorkbench(0, 0);
                    return;
                }
                if (event->GetBSButtonCode() != kJuryRiggingKey || event->disabled || g_isRepairMenuOpen.load()) return;
                if (!g_mcmSettings.enablePipboyJuryRepair.load()) return;

                auto* ui = RE::UI::GetSingleton();
                auto* tasks = F4SE::GetTaskInterface();
                if (!ui || !ui->GetMenuOpen("PipboyMenu") || !tasks) return;

                // The host resolves the selection on its UI thread and rejects text entry or a modal.
                tasks->AddUITask([] { RepairHotkey(nullptr, kJuryRigging.data()); });
            }
        };

        JuryRiggingInput juryRiggingInput;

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

        void RepairFrame(void*, const FUSIONHUD_InspectSubject* subject, FUSIONHUD_InspectFrame*,
            FUSIONHUD_InspectHintSink* sink)
        {
            if (!subject || !FUSIONHUD_HAS(FUSIONHUD_InspectSubject, subject, workbench) || !subject->menu) return;
            auto* menu = static_cast<RE::ExamineMenu*>(const_cast<void*>(subject->menu));
            if (subject->workbench) {
                static bool down{};
                static bool announced{};
                if (!announced) {
                    announced = true;
                    REX::INFO("[CSF-R6] Workbench frame active");
                }
                const bool pressed = (GetAsyncKeyState('J') & 0x8000) != 0;
                const bool edge = pressed && !down;
                down = pressed;
                if (!edge) return;
                DWORD pid{};
                GetWindowThreadProcessId(GetForegroundWindow(), &pid);
                auto* controls = RE::ControlMap::GetSingleton();
                auto* ui = RE::UI::GetSingleton();
                if (pid != GetCurrentProcessId() || !ui || !controls || controls->byTextEntryCount ||
                    menu->textEntry || menu->virtualKeyboardPendingEvt || !menu->inputEventHandlingEnabled ||
                    menu->queueHide || menu->hiding || g_isRepairMenuOpen.load() ||
                    ui->GetMenuOpen("FUSIONUI_PauseCursorMenu") || ui->GetMenuOpen("Console") ||
                    ui->GetMenuOpen("PauseMenu") || ui->GetMenuOpen("MessageBoxMenu") || ui->GetMenuOpen("ExamineConfirmMenu")) {
                    REX::INFO("[CSF-R6] J blocked by focus, input or modal");
                    return;
                }
                Scaleform::GFx::Value level;
                if (!subject->object || !menu->workbenchRef || menu->inspectMode || !menu->menuObj.IsObject() ||
                    !menu->menuObj.GetMember("inventoryLevel", &level) || !level.IsBoolean() || !level.GetBoolean() ||
                    menu->inventorySource.get().get() != RE::PlayerCharacter::GetSingleton()) {
                    REX::INFO("[CSF-R6] J outside player equipment list");
                    return;
                }
                REX::INFO("[CSF-R6] J queued");
                Workbench::RequestFusionWorkbench(reinterpret_cast<std::uintptr_t>(subject->object),
                    reinterpret_cast<std::uintptr_t>(subject->extra));
                return;
            }
            if (!subject->object || !sink || !sink->add || g_isRepairMenuOpen.load()) return;
            if (menu->textEntry || menu->virtualKeyboardPendingEvt || !menu->inputEventHandlingEnabled ||
                menu->inventorySource.get().get() != RE::PlayerCharacter::GetSingleton()) return;
            if (!g_mcmSettings.enableRepairKits.load()) return;
            const auto condition = SubjectCondition(*subject);
            if (!condition) return;
            const int count = Workbench::InspectKitCount(reinterpret_cast<std::uintptr_t>(subject->object),
                reinterpret_cast<std::uintptr_t>(subject->extra), *condition);
            if (count < 0) return;
            static const auto prefix = LOC("$CSF_InspectRepairTools");
            const auto label = prefix + " (" + std::to_string(count) + ")";
            const FUSIONHUD_InspectHint hint{sizeof(hint), "csf.repair", "T", "", label.c_str(), count > 0};
            sink->add(sink->host, &hint);
        }

        void RepairHint(void*, const char* id)
        {
            if (id && std::string_view(id) == "csf.repair" && !g_isRepairMenuOpen.load())
                Workbench::RequestFusionWorkbench(0, 0);
        }

        void Inspect(void*, const FUSIONHUD_InspectSubject* subject, FUSIONHUD_InspectItem* out, FUSIONHUD_InspectEffectSink*)
        {
            if (!subject || !out || !FUSIONHUD_HAS(FUSIONHUD_InspectSubject, subject, extra) ||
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

    void OpenPipboyRepair()
    {
        if (auto* tasks = F4SE::GetTaskInterface())
            tasks->AddUITask([] { RepairHotkey(nullptr, kJuryRigging.data()); });
    }

    void Register()
    {
        const auto language = fusionframework::translations::ActiveLanguage();
        fusionframework::translations::Load("CSF_Fusion", language == "zhhans" ? "cn" : language);
        REX::INFO("[CSF] Fusion repair language={} label={}", language, LOC("$CSF_MCM_SectionJuryMenu"));
        const auto* host = fusionhud::FindHost();
        if (!host || !host->registerProvider) {
            REX::WARN("[CSF] Fusion HUD provider API unavailable or incompatible. Condition cards and HUD repair controls disabled.");
            return;
        }
        REX::INFO("[CSF] Fusion HUD ABI={} bytes={} pipboySelection={} repair={}", host->abiVersion, host->size,
            host->pipboySelection != nullptr, host->repairShow && host->repairHide);
        if (!host->pipboySelection)
            REX::WARN("[CSF] Fusion HUD has no Pip-Boy selection API. Jury repair tab disabled.");
        if (!host->repairShow || !host->repairHide)
            REX::WARN("[CSF] Fusion HUD repair API unavailable. Vendor and quick repair controls disabled.");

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
            provider.pipboyHotkeys = RepairHotkeys;
            provider.pipboyHotkey = RepairHotkey;
        }
        if (FUSIONHUD_HAS(FUSIONHUD_Api, host, repairHide) && host->repairShow && host->repairHide) provider.repairAction = RepairAction;
        if (provider.repairAction) {
            provider.advance = [](void*, const FUSIONHUD_Tick*, FUSIONHUD_Overlays*) { VendorRepair::AdvanceSwitch(); };
            provider.vendorServiceLabel = VendorRepair::ServiceLabel;
            provider.openVendorService = VendorRepair::OpenService;
            provider.repairCheckout = VendorRepair::Pay;
            provider.rolloverHints = VendorRepair::Hint;
            provider.inspectFrame = RepairFrame;
            provider.inspectHint = RepairHint;
        }
        if (host->registerProvider(&provider)) {
            if (provider.pipboyHotkeys || provider.repairAction) {
                fusionframework::input::Register(&juryRiggingInput);
                REX::INFO("[CSF-R4] Menu input appended, inspect hints={}", provider.inspectFrame != nullptr);
            }
            if (provider.repairAction) {
                VendorRepair::Register(*host);
                const auto label = fusionframework::translations::Text("$CSF_QuickRepairHotkey",
                    Repair::SimplifiedChinese(language) ? "直接打开混修菜单" : "Open jury rigging directly");
                const auto title = LOC("$CSF_ModName");
                const bool registered = fusionui::keys::RegisterHotkey(kProviderName, title.c_str(),
                    {"RepairEquipped", label, 0, 0}, [host] { Repair::OpenEquippedRepair(*host); });
                REX::INFO("[CSF][QuickRepair] R48 registered={} label={}", registered, label);
            }
            REX::INFO("[CSF] Fusion HUD condition provider registered.");
        } else {
            REX::WARN("[CSF] Fusion HUD condition provider registration failed.");
        }
    }
}
