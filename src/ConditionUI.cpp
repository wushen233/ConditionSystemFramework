#include "pch.h"
#include "BarrelHeat.h"
#include "UnjamLifecycle.h"
#include "ConditionUI.h"
#include "Translation.h"
#include <fusionui/HudElements.h>
#include "FusionSettings.h"
#include "ConditionCore.h"
#include "ConditionMath.h"
#include "ProfileManager.h" // 确保能拿到最新的声明
#include <fusionui/FusionUI.h>
#include <fusionui/fo4/Hud.h>
#include <fusionui/fo76/Theme.h>
#include <fusionui/screens/HudPalette.h>

#include <cfloat>
#include <cmath>
#include <format>
namespace ConditionSystem {
    namespace {
        std::atomic_bool g_unjamVisible{ false };
        std::atomic_bool hudDrawing{};
        struct Heat { float fraction; bool overheated; };
        std::atomic<Heat> heatState{Heat{-1.f, false}};

        std::atomic<Heat> leftHeat{Heat{-1.f, false}};
        std::atomic_bool dualActive{}, leftFault{}, rightFault{};

        namespace fo = fusionui::fo4;
        class StatusOverlay final : public fusionui::Client
        {
            FUSIONUI_HudElementId heatId{}, gearId{};
            bool reportedHeat{};
            double warningTimes[2]{-1.0, -1.0};

            void DrawHeatWarning(ImU32 color, const FUSIONUI_HudPlacement& at, double& warningStart)
            {
                const double now = ImGui::GetTime();
                if (warningStart < 0.0) warningStart = now;
                const double age = now - warningStart;
                const float pulse = 0.66f + 0.34f * static_cast<float>(std::cos(age * 6.283185307179586));
                const auto fade = [color](float opacity) {
                    const auto alpha = static_cast<ImU32>(((color & IM_COL32_A_MASK) >> IM_COL32_A_SHIFT) * opacity);
                    return (color & ~IM_COL32_A_MASK) | (alpha << IM_COL32_A_SHIFT);
                };
                Label(at, "!", 28, fade(pulse));
                if (age < 0.35) {
                    const float t = static_cast<float>(age / 0.35);
                    const float pad = 2.f + 4.f * t;
                    ImGui::GetBackgroundDrawList()->AddRect(Point(at, 70 - pad, 12 - pad),
                        Point(at, 294 + pad, 22 + pad), fade((1.f - t) * (1.f - t)),
                        0.f, 0, std::max(1.f, 2.f * at.scale));
                }
            }

            void OnContextCreated(const fusionui::FrameContext&) override { fo::InitContext(); }

        public:
            static ImVec2 Point(const FUSIONUI_HudPlacement& at, float x, float y)
            {
                return {at.x + x * at.scale, at.y + y * at.scale};
            }

            static void Label(const FUSIONUI_HudPlacement& at, const std::string& text, float size, ImU32 color)
            {
                auto* font = ImGui::GetFont();
                const float px = size * at.scale;
                const float width = font->CalcTextSizeA(px, FLT_MAX, 0, text.c_str()).x;
                const float x = at.x + 58 * at.scale - width;
                const float y = at.y + (31 * at.scale - px) * .5f;
                auto* list = ImGui::GetBackgroundDrawList();
                list->AddText(font, px, {x + at.scale, y + at.scale}, color & IM_COL32_A_MASK, text.c_str());
                list->AddText(font, px, {x, y}, color, text.c_str());
            }

            void HeatMeter(bool preview, FUSIONUI_HudElementId id, bool left = false)
            {
                const auto heat = preview ? Heat{0.65f, false} : (left ? leftHeat : heatState).load();
                auto& warningStart = warningTimes[left];
                if (!preview && (heat.fraction < 0 || !heat.overheated)) warningStart = -1.0;
                FUSIONUI_HudPlacement at{sizeof(at)};
                if (!id || !FUSIONUI_HudElements()->place(id, 0, 0, &at)) return;
                if (!preview && dualActive.load()) {
                    if (left) at.y += (at.y >= 32.f * at.scale ? -32.f : 32.f) * at.scale;
                    const bool fault = (left ? leftFault : rightFault).load();
                    if (fault || heat.fraction >= 0)
                        ImGui::GetBackgroundDrawList()->AddText(Point(at, fault ? 70.f : 298.f, 6), at.color,
                            left ? (fault ? "L !" : "L") : (fault ? "R !" : "R"));
                }
                namespace palette = fusionui::screens::hud;
                const auto ink = at.color;
                if (heat.fraction >= 0) {
                    const bool hot = heat.overheated;
                    const float fill = heat.fraction;
                    const auto color = hot ? palette::WarningInk(palette::Recolored({}, fusionui::colorblind::Current())) : ink;
                    if (!preview && !reportedHeat) {
                        reportedHeat = true;
                        REX::INFO("[CSF-HUD] Heat draw submitted, fraction={} overheated={}", fill, hot);
                    }
                    auto* list = ImGui::GetBackgroundDrawList();
                    const auto black = IM_COL32(0, 0, 0, static_cast<int>(90 * at.alpha));
                    list->AddRectFilled(Point(at, 70, 12), Point(at, 294, 22), black);
                    list->AddRect(Point(at, 70, 12), Point(at, 294, 22), color, 0, 0, std::max(1.f, at.scale));
                    const float end = 71.5f + 221 * std::clamp(fill, 0.f, 1.f);
                    for (int i = 0; i < 10; ++i) {
                        const float x = 71.5f + i * 22.1f;
                        if (end <= x) break;
                        list->AddRectFilled(Point(at, x, 13.5f), Point(at, std::min(end, x + 21.1f), 20.5f), color);
                    }
                    if (hot) DrawHeatWarning(color, at, warningStart);
                    else Label(at, std::format("{:.0f}%", fill * 100.f), 22, color);
                }
            }

            void Gear(bool preview, FUSIONUI_HudElementId id)
            {
                FUSIONUI_HudPlacement at{sizeof(at)};
                if (!id || !FUSIONUI_HudElements()->place(id, 0, 0, &at)) return;
                const auto ink = at.color;
                if (preview || (g_unjamVisible.load() && g_isUnjamming.load())) {
                    auto* list = ImGui::GetBackgroundDrawList();
                    const auto c = Point(at, 45, 45);
                    const float p = preview ? static_cast<float>(std::fmod(ImGui::GetTime() * 0.5, 1.0)) : std::clamp(g_unjamProgress.load(), 0.f, 1.f);
                    const float r = 34 * at.scale;
                    list->AddCircle(c, r, IM_COL32(0, 0, 0, static_cast<int>(180 * at.alpha)), 64, 7 * at.scale);
                    for (int i = 0; i < 12; ++i) {
                        const float a = (i / 6.f - p) * 3.14159265f;
                        const float x = std::cos(a) * r, y = std::sin(a) * r;
                        list->AddLine({c.x + x, c.y + y}, {c.x + x * 1.22f, c.y + y * 1.22f}, ink, 6 * at.scale);
                    }
                    if (p > 0) {
                        list->PathArcTo(c, r, -1.5707963f, -1.5707963f + p * 6.2831853f, 64);
                        list->PathStroke(ink, 0, 5 * at.scale);
                    }
                }
            }

            bool AddElements()
            {
                const auto heat = LOC("$CSF_LayoutHeat"), gear = LOC("$CSF_LayoutGear");
                const FUSIONUI_HudElementDesc heatDesc{
                    .size = sizeof(heatDesc), .id = "CSF.heat", .label = heat.starts_with('$') ? "CSF Heat" : heat.c_str(),
                    .box = {FUSIONUI_HUD_ANCHOR_BOTTOM_RIGHT, -110, -284, 300, 31}, .user = this,
                    .preview = [](void* user, FUSIONUI_HudElementId id) { static_cast<StatusOverlay*>(user)->HeatMeter(true, id); }};
                const FUSIONUI_HudElementDesc gearDesc{
                    .size = sizeof(gearDesc), .id = "CSF.unjam", .label = gear.starts_with('$') ? "CSF Unjam" : gear.c_str(),
                    .box = {FUSIONUI_HUD_ANCHOR_CENTRE, 0, 0, 90, 90}, .user = this,
                    .preview = [](void* user, FUSIONUI_HudElementId id) { static_cast<StatusOverlay*>(user)->Gear(true, id); }};
                const auto* api = FUSIONUI_HudElements();
                if (!FUSIONUI_HUD_ELEMENTS_HAS(api, place) || !api->add) return false;
                heatId = api->add(&heatDesc);
                gearId = api->add(&gearDesc);
                REX::INFO("[CSF-HUD] Fusion elements heat={} unjam={}", heatId, gearId);
                return heatId || gearId;
            }

            void Draw(const fusionui::FrameContext&) override
            {
                if (!hudDrawing.load()) return;
                fusionui::DrawsHud();
                HeatMeter(false, heatId);
                if (dualActive.load()) HeatMeter(false, heatId, true);
                Gear(false, gearId);
            }
        } overlay;
    }

    bool ConditionUI::RegisterOverlay()
    {
        static const bool registered = fusionui::Register(overlay, {.name = "CSFStatus", .modal = false}) && overlay.AddElements();
        return registered;
    }

    void ConditionUI::HudDrawing(void*, std::int32_t frame, std::int32_t)
    {
        hudDrawing.store(frame != 0);
        if (frame && !fusionui::IsOpen(overlay)) fusionui::Open(overlay);
    }

    void ConditionUI::UpdateOffhand(bool dual, float heat, bool hot, bool fault)
    {
        leftHeat.store({heat, hot});
        leftFault.store(fault);
        rightFault.store(dual && (IsCurrentWeaponJammed() || IsCurrentWeaponEnergyFault()));
        dualActive.store(dual);
    }

    void ConditionUI::UpdateHeat(float a_heat, bool a_overheated, bool a_visible) {
        heatState.store({a_visible ? std::clamp(a_heat, 0.f, 1.f) : -1.f, a_overheated});
    }

    void ConditionUI::ShowUnjammingUI(bool a_show) {
        g_unjamVisible = a_show;
    }



    // =========================================================================
    // 模块 4：Fusion 设置管理器与自动热更
    // =========================================================================

    SettingsManager* SettingsManager::GetSingleton() {
        static SettingsManager singleton;
        return &singleton;
    }

    void SettingsManager::InstallHook() {
        static bool bRegistered = false;
        if (bRegistered) return;
        if (auto UI = RE::UI::GetSingleton()) {
            UI->RegisterSink<RE::MenuOpenCloseEvent>(this);
            bRegistered = true;
        }
    }

    RE::BSEventNotifyControl SettingsManager::ProcessEvent(const RE::MenuOpenCloseEvent& a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) {
        if (a_event.menuName == "PauseMenu" && !a_event.opening) {
            Load();
        }

        if (a_event.menuName == "PipboyHolotapeMenu" && !a_event.opening) {
            auto renderer = RE::Interface3D::Renderer::GetByName("Pipboy3D");
            if (renderer) renderer->Enable(true); 
        }

        return RE::BSEventNotifyControl::kContinue;
    }

    void SettingsManager::Load() {
        
        
        const auto config = FusionSettings::Load();
        #define GET_BOOL(section, key, fallback) config->GetBool(section, key, fallback)
        #define GET_FLOAT(section, key, fallback) static_cast<float>(config->GetFloat(section, key, fallback))
        #define GET_INT(section, key, fallback) static_cast<int>(config->GetInt(section, key, fallback))

        bool bRandomLoot   = GET_BOOL("Mechanics", "bRandomLootDurability", 1);
        bool bEnableWeaponCondition = GET_BOOL("Mechanics", "bEnableWeaponCondition", 1);
        bool bEnableArmorCondition = GET_BOOL("Mechanics", "bEnableArmorCondition", 1);
        bool bEnableOverCondition = GET_BOOL("Mechanics", "bEnableOverCondition", 1);
        bool bDialogueFull = GET_BOOL("Mechanics", "bDialogueFullDurability", 1);
        float fNpcWeaponMin = GET_FLOAT("Mechanics", "fNpcWeaponMin", 0.40f);
        float fNpcWeaponMax = GET_FLOAT("Mechanics", "fNpcWeaponMax", 1.00f);
        float fNpcArmorMin = GET_FLOAT("Mechanics", "fNpcArmorMin", 0.50f);
        float fNpcArmorMax = GET_FLOAT("Mechanics", "fNpcArmorMax", 1.00f);
        float fWeapLootMin = GET_FLOAT("Mechanics", "fWeaponLootDurabilityMin", 0.25f);
        float fWeapLootMax = GET_FLOAT("Mechanics", "fWeaponLootDurabilityMax", 0.80f);
        float fArmorLootMin= GET_FLOAT("Mechanics", "fArmorLootDurabilityMin", 0.35f);
        float fArmorLootMax= GET_FLOAT("Mechanics", "fArmorLootDurabilityMax", 0.90f);
        float fJamThreshold= GET_FLOAT("Mechanics", "fJamThreshold", 0.50f);
        float fMaxJamChance= GET_FLOAT("Mechanics", "fMaxJamChance", 0.15f);
        bool bEnableEnergyFault = GET_BOOL("Mechanics", "bEnableEnergyFault", 1);
        float fEnergyFaultChanceMultiplier = GET_FLOAT("Mechanics", "fEnergyFaultChanceMultiplier", 0.50f);
        float fEnergyReloadFaultChanceMultiplier = GET_FLOAT("Mechanics", "fEnergyReloadFaultChanceMultiplier", 0.25f);
        float fEnergyFaultDuration = GET_FLOAT("Mechanics", "fEnergyFaultDuration", 0.80f);
        bool bEnableWeaponOverheat = GET_BOOL("Mechanics", "bEnableWeaponOverheat", 1);
        float fOverheatRecoveryThreshold = GET_FLOAT("Mechanics", "fOverheatRecoveryThreshold", 0.15f);
        float fOverheatWearMultiplier = GET_FLOAT("Mechanics", "fOverheatWearMultiplier", 2.0f);
        float fWeaponWearMultiplier = GET_FLOAT("Mechanics", "fWeaponWearMultiplier", 1.0f);
        float fArmorWearMultiplier = GET_FLOAT("Mechanics", "fArmorWearMultiplier", 1.0f);
        float fRepairMaterialCostMultiplier = GET_FLOAT("Mechanics", "fRepairMaterialCostMultiplier", 1.0f);
        int iJammingPhase = GET_INT("Mechanics", "iJammingPhase", 0);
        const auto unjamSeconds = ConditionSystem::UnjamDuration(GET_FLOAT("Mechanics", "fFullUnjamDuration", 1.5f));
        bool bNpcWear = GET_BOOL("Mechanics", "bNpcWear", 0);
        bool bNpcFaults = GET_BOOL("Mechanics", "bNpcFaults", 0);
        bool bQuickUnjam   = GET_BOOL("Mechanics", "bQuickUnjam", 0);
        int iDegradationMode = GET_INT("Mechanics", "iDegradationMode", 0);
        float fPenaltyThreshold = GET_FLOAT("Mechanics", "fPenaltyThreshold", 0.75f);
        float fPenaltyMultMid   = GET_FLOAT("Mechanics", "fPenaltyMultMid", 0.75f);
        float fPenaltyMultLow   = GET_FLOAT("Mechanics", "fPenaltyMultLow", 0.50f);
        float fLinearMinMult    = GET_FLOAT("Mechanics", "fLinearMinMult", 0.50f);
        bool bWeaponConditionAffectsDamage = GET_BOOL("Mechanics", "bWeaponConditionAffectsDamage", 1);
        bool bWeaponConditionAffectsValue = GET_BOOL("Mechanics", "bWeaponConditionAffectsValue", 1);
        bool bArmorConditionAffectsResistance = GET_BOOL("Mechanics", "bArmorConditionAffectsResistance", 1);
        bool bArmorConditionAffectsValue = GET_BOOL("Mechanics", "bArmorConditionAffectsValue", 1);
        int iRepairMaterialMode = GET_INT("Mechanics", "iRepairMaterialMode", 0);
        bool bDynamicRepairMaterialCost = GET_BOOL("Mechanics", "bDynamicRepairMaterialCost", 1);
        bool bEnablePipboyJuryRepair = GET_BOOL("Mechanics", "bEnablePipboyJuryRepair", 1);
        bool bEnableWorkbenchMaterialRepair = GET_BOOL("Mechanics", "bEnableWorkbenchMaterialRepair", 1);
        bool bEnableRepairKits = GET_BOOL("Mechanics", "bEnableRepairKits", 1);
        bool bConfirmConsumeFavoriteMaterial = GET_BOOL("Mechanics", "bConfirmConsumeFavoriteMaterial", 1);
        bool bConfirmConsumeLegendaryMaterial = GET_BOOL("Mechanics", "bConfirmConsumeLegendaryMaterial", 1);
        float fJuryRepairCap = GET_FLOAT("Mechanics", "fJuryRepairCap", 1.0f);
        float fWorkbenchRepairCap = GET_FLOAT("Mechanics", "fWorkbenchRepairCap", 2.0f);

        bool bEnableLog    = GET_BOOL("Debug", "bEnableLogging", 0);

        #undef GET_BOOL
        #undef GET_FLOAT
        #undef GET_INT

        const auto clampIniFloat = [](float value, float fallback, float minimum, float maximum, const char* key) {
            const float normalized = Math::FiniteClamped(value, fallback, minimum, maximum);
            if (!std::isfinite(value) || normalized != value) {
                REX::WARN("[CSFConfig] Normalized TOML setting '{}' from {} to {}.", key, value, normalized);
            }
            return normalized;
        };
        const auto clampIniInt = [](int value, int minimum, int maximum, const char* key) {
            const int normalized = Math::ClampedInteger(value, minimum, maximum);
            if (normalized != value) {
                REX::WARN("[CSFConfig] Normalized TOML enum '{}' from {} to {} (allowed {}..{}).",
                    key, value, normalized, minimum, maximum);
            }
            return normalized;
        };

        Math::NormalizeRangePair(fNpcWeaponMin, fNpcWeaponMax, 0.40f, 1.00f, 0.0f, 1.0f);
        Math::NormalizeRangePair(fNpcArmorMin, fNpcArmorMax, 0.50f, 1.00f, 0.0f, 1.0f);
        const float oldWeapLootMin = fWeapLootMin, oldWeapLootMax = fWeapLootMax;
        Math::NormalizeRangePair(fWeapLootMin, fWeapLootMax, 0.25f, 0.80f, 0.0f, 1.0f);
        if (oldWeapLootMin != fWeapLootMin || oldWeapLootMax != fWeapLootMax)
            REX::WARN("[CSFConfig] Normalized weapon loot durability range from {}..{} to {}..{}.",
                oldWeapLootMin, oldWeapLootMax, fWeapLootMin, fWeapLootMax);
        const float oldArmorLootMin = fArmorLootMin, oldArmorLootMax = fArmorLootMax;
        Math::NormalizeRangePair(fArmorLootMin, fArmorLootMax, 0.35f, 0.90f, 0.0f, 1.0f);
        if (oldArmorLootMin != fArmorLootMin || oldArmorLootMax != fArmorLootMax)
            REX::WARN("[CSFConfig] Normalized armor loot durability range from {}..{} to {}..{}.",
                oldArmorLootMin, oldArmorLootMax, fArmorLootMin, fArmorLootMax);

        fJamThreshold = clampIniFloat(fJamThreshold, 0.50f, 0.0f, 1.0f, "fJamThreshold");
        fMaxJamChance = clampIniFloat(fMaxJamChance, 0.15f, 0.0f, 1.0f, "fMaxJamChance");
        iJammingPhase = clampIniInt(iJammingPhase, 0, 1, "Mechanics.iJammingPhase");
        iDegradationMode = clampIniInt(iDegradationMode, 0, 1, "Mechanics.iDegradationMode");
        iRepairMaterialMode = clampIniInt(iRepairMaterialMode, 0, 1, "Mechanics.iRepairMaterialMode");
        fPenaltyThreshold = clampIniFloat(fPenaltyThreshold, 0.75f, 0.0f, 1.0f, "fPenaltyThreshold");
        fPenaltyMultMid = clampIniFloat(fPenaltyMultMid, 0.75f, 0.0f, 1.0f, "fPenaltyMultMid");
        fPenaltyMultLow = clampIniFloat(fPenaltyMultLow, 0.50f, 0.0f, 1.0f, "fPenaltyMultLow");
        fLinearMinMult = clampIniFloat(fLinearMinMult, 0.50f, 0.0f, 1.0f, "fLinearMinMult");
        fEnergyFaultChanceMultiplier = clampIniFloat(fEnergyFaultChanceMultiplier, 0.50f, 0.0f, 5.0f, "fEnergyFaultChanceMultiplier");
        fEnergyReloadFaultChanceMultiplier = clampIniFloat(fEnergyReloadFaultChanceMultiplier, 0.25f, 0.0f, 5.0f, "fEnergyReloadFaultChanceMultiplier");
        fEnergyFaultDuration = clampIniFloat(fEnergyFaultDuration, 0.80f, 0.1f, 5.0f, "fEnergyFaultDuration");
        fOverheatRecoveryThreshold = clampIniFloat(fOverheatRecoveryThreshold, 0.15f, 0.0f, 1.0f, "fOverheatRecoveryThreshold");
        fOverheatWearMultiplier = clampIniFloat(fOverheatWearMultiplier, 2.0f, 1.0f, 10.0f, "fOverheatWearMultiplier");
        fWeaponWearMultiplier = clampIniFloat(fWeaponWearMultiplier, 1.0f, 0.0f, 5.0f, "fWeaponWearMultiplier");
        fArmorWearMultiplier = clampIniFloat(fArmorWearMultiplier, 1.0f, 0.0f, 5.0f, "fArmorWearMultiplier");
        fRepairMaterialCostMultiplier = clampIniFloat(fRepairMaterialCostMultiplier, 1.0f, 0.0f, 5.0f, "fRepairMaterialCostMultiplier");
        fJuryRepairCap = clampIniFloat(fJuryRepairCap, 1.0f, 0.0f, 2.0f, "fJuryRepairCap");
        fWorkbenchRepairCap = clampIniFloat(fWorkbenchRepairCap, 2.0f, 0.0f, 2.0f, "fWorkbenchRepairCap");

        const bool armorConditionSettingChanged =
            ConditionSystem::g_mcmSettings.enableArmorCondition.load() != bEnableArmorCondition;
        const bool armorResistanceSettingChanged =
            ConditionSystem::g_mcmSettings.armorConditionAffectsResistance.load() != bArmorConditionAffectsResistance;


        ConditionSystem::g_mcmSettings.randomLootDurability.store(bRandomLoot);
        ConditionSystem::g_mcmSettings.enableWeaponCondition.store(bEnableWeaponCondition);
        ConditionSystem::g_mcmSettings.enableArmorCondition.store(bEnableArmorCondition);
        ConditionSystem::g_mcmSettings.enableOverCondition.store(bEnableOverCondition);
        ConditionSystem::g_mcmSettings.dialogueFullDurability.store(bDialogueFull);
        ConditionSystem::g_mcmSettings.npcWeaponMin.store(fNpcWeaponMin);
        ConditionSystem::g_mcmSettings.npcWeaponMax.store(fNpcWeaponMax);
        ConditionSystem::g_mcmSettings.npcArmorMin.store(fNpcArmorMin);
        ConditionSystem::g_mcmSettings.npcArmorMax.store(fNpcArmorMax);
        ConditionSystem::g_mcmSettings.weaponLootDurabilityMin.store(fWeapLootMin);
        ConditionSystem::g_mcmSettings.weaponLootDurabilityMax.store(fWeapLootMax);
        ConditionSystem::g_mcmSettings.armorLootDurabilityMin.store(fArmorLootMin);
        ConditionSystem::g_mcmSettings.armorLootDurabilityMax.store(fArmorLootMax);
        ConditionSystem::g_mcmSettings.jamThreshold.store(fJamThreshold);
        ConditionSystem::g_mcmSettings.maxJamChance.store(fMaxJamChance);
        ConditionSystem::g_mcmSettings.enableEnergyFault.store(bEnableEnergyFault);
        ConditionSystem::g_mcmSettings.energyFaultChanceMultiplier.store(fEnergyFaultChanceMultiplier);
        ConditionSystem::g_mcmSettings.energyReloadFaultChanceMultiplier.store(fEnergyReloadFaultChanceMultiplier);
        ConditionSystem::g_mcmSettings.energyFaultDuration.store(fEnergyFaultDuration);
        ConditionSystem::g_mcmSettings.enableWeaponOverheat.store(bEnableWeaponOverheat);
        ConditionSystem::BarrelHeat::Configure(config->GetBool("Mechanics", "bBarrelGlow", true),
            config->GetBool("Mechanics", "bMuzzleHeatHaze", true),
            config->GetBool("Mechanics", "bBarrelIncandescence", true),
            config->GetBool("Mechanics", "bAutoDetectHeatMeshes", true));
        ConditionSystem::g_mcmSettings.overheatRecoveryThreshold.store(fOverheatRecoveryThreshold);
        ConditionSystem::g_mcmSettings.overheatWearMultiplier.store(fOverheatWearMultiplier);
        ConditionSystem::g_mcmSettings.weaponWearMultiplier.store(fWeaponWearMultiplier);
        ConditionSystem::g_mcmSettings.armorWearMultiplier.store(fArmorWearMultiplier);
        ConditionSystem::g_mcmSettings.repairMaterialCostMultiplier.store(fRepairMaterialCostMultiplier);
        ConditionSystem::g_mcmSettings.iJammingPhase.store(iJammingPhase);
        ConditionSystem::g_mcmSettings.npcWear.store(bNpcWear);
        ConditionSystem::g_mcmSettings.npcFaults.store(bNpcFaults);
        ConditionSystem::g_mcmSettings.quickUnjam.store(bQuickUnjam);
        ConditionSystem::g_mcmSettings.fullUnjamDuration.store(unjamSeconds);
        ConditionSystem::g_mcmSettings.degradationMode.store(iDegradationMode);
        ConditionSystem::g_mcmSettings.penaltyThreshold.store(fPenaltyThreshold);
        ConditionSystem::g_mcmSettings.penaltyMultMid.store(fPenaltyMultMid);
        ConditionSystem::g_mcmSettings.penaltyMultLow.store(fPenaltyMultLow);
        ConditionSystem::g_mcmSettings.linearMinMult.store(fLinearMinMult);
        ConditionSystem::g_mcmSettings.weaponConditionAffectsDamage.store(bWeaponConditionAffectsDamage);
        ConditionSystem::g_mcmSettings.weaponConditionAffectsValue.store(bWeaponConditionAffectsValue);
        ConditionSystem::g_mcmSettings.armorConditionAffectsResistance.store(bArmorConditionAffectsResistance);
        ConditionSystem::g_mcmSettings.armorConditionAffectsValue.store(bArmorConditionAffectsValue);

        if (armorConditionSettingChanged || armorResistanceSettingChanged) {
            ConditionSystem::QueuePlayerArmorRatingRefresh(true);
        }
        ConditionSystem::g_mcmSettings.repairMaterialMode.store(iRepairMaterialMode);
        ConditionSystem::g_mcmSettings.dynamicRepairMaterialCost.store(bDynamicRepairMaterialCost);
        ConditionSystem::g_mcmSettings.enablePipboyJuryRepair.store(bEnablePipboyJuryRepair);
        ConditionSystem::g_mcmSettings.enableWorkbenchMaterialRepair.store(bEnableWorkbenchMaterialRepair);
        ConditionSystem::g_mcmSettings.enableRepairKits.store(bEnableRepairKits);
        ConditionSystem::g_mcmSettings.confirmConsumeFavoriteMaterial.store(bConfirmConsumeFavoriteMaterial);
        ConditionSystem::g_mcmSettings.confirmConsumeLegendaryMaterial.store(bConfirmConsumeLegendaryMaterial);
        ConditionSystem::g_mcmSettings.juryRepairCap.store(std::clamp(fJuryRepairCap, 0.0f, 2.0f));
        ConditionSystem::g_mcmSettings.workbenchRepairCap.store(std::clamp(fWorkbenchRepairCap, 0.0f, 2.0f));
        ConditionSystem::g_mcmSettings.enableLogging.store(bEnableLog);

        if (bEnableWeaponCondition || bEnableArmorCondition) {
            ConditionSystem::GrandfatherPlayerInventory();
        }

    }
}
