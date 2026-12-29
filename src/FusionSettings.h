#pragma once
#include "Repair/AlignmentRates.h"
#include <fusionframework/Config.h>

namespace RE { class TESObjectWEAP; }
namespace ConditionSystem { struct WeaponHeatConfig; }

namespace ConditionSystem::FusionSettings
{
    void Register();
    std::shared_ptr<const WeaponHeatConfig> HeatConfig();
    void ObserveHeatWeapons(RE::TESObjectWEAP* main, RE::TESObjectWEAP* offhand);
    VendorRepair::ReputationOptions Reputation() noexcept;
    std::shared_ptr<const fusionframework::config::Document> Snapshot();
    std::shared_ptr<const fusionframework::config::Document> Load();
}
