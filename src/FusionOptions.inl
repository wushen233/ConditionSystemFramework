constexpr char defaults[] = R"toml(
[Mechanics]
bRandomLootDurability = true
bEnableWeaponCondition = true
bEnableArmorCondition = true
bEnableOverCondition = true
fJuryRepairCap = 1.000000
fWorkbenchRepairCap = 2.000000
iVendorValueRate = 200
iVendorMinimum = 1
iVendorPremium = 0
bVendorBarter = false
bVendorReputation = true
iVendorDiscountScale = 100
iVendorSurchargeScale = 100
bVendorRefuseVilified = false
bDialogueFullDurability = true
fNpcWeaponMin = 0.400000
fNpcWeaponMax = 1.000000
fNpcArmorMin = 0.500000
fNpcArmorMax = 1.000000
fWeaponLootDurabilityMin = 0.250000
fWeaponLootDurabilityMax = 0.800000
fArmorLootDurabilityMin = 0.350000
fArmorLootDurabilityMax = 0.900000
fJamThreshold = 0.500000
fMaxJamChance = 0.150000
bEnableEnergyFault = true
fEnergyFaultChanceMultiplier = 0.500000
fEnergyReloadFaultChanceMultiplier = 0.250000
fEnergyFaultDuration = 0.800000
bEnableWeaponOverheat = true
bBarrelGlow = true
bBarrelIncandescence = true
bAutoDetectHeatMeshes = true
bMuzzleHeatHaze = true
fOverheatHeatPerShot = 0.020000
fOverheatCooldownRate = 0.300000
fOverheatCooldownDelay = 0.500000
fOverheatRecoveryThreshold = 0.150000
fOverheatWearMultiplier = 2.000000
bNpcWear = false
bNpcFaults = false
bQuickUnjam = false
fFullUnjamDuration = 1.500000
iDegradationMode = 0
bWeaponConditionAffectsDamage = true
bWeaponConditionAffectsValue = true
bArmorConditionAffectsResistance = true
bArmorConditionAffectsValue = true
iRepairMaterialMode = 0
bDynamicRepairMaterialCost = true
bEnablePipboyJuryRepair = true
bEnableWorkbenchMaterialRepair = true
bEnableRepairKits = true
bConfirmConsumeFavoriteMaterial = true
bConfirmConsumeLegendaryMaterial = true
fPenaltyThreshold = 0.750000
fPenaltyMultMid = 0.750000
fPenaltyMultLow = 0.500000
fLinearMinMult = 0.500000
iJammingPhase = 0
fWeaponWearMultiplier = 1.000000
fArmorWearMultiplier = 1.000000
fRepairMaterialCostMultiplier = 1.000000
[Debug]
bEnableLogging = false
)toml";
constexpr Option options[] = {
    {"Mechanics", "bEnableWeaponCondition", "$CSF_MCM_SectionGeneral", "$CSF_MCM_EnableWeaponCondition", "$CSF_MCM_EnableWeaponConditionHelp", "", "", 0, 1, 1},
    {"Mechanics", "bEnableArmorCondition", "$CSF_MCM_SectionGeneral", "$CSF_MCM_EnableArmorCondition", "$CSF_MCM_EnableArmorConditionHelp", "", "", 0, 1, 1},
    {"Mechanics", "bEnableOverCondition", "$CSF_MCM_SectionGeneral", "$CSF_MCM_EnableOverCondition", "$CSF_MCM_EnableOverConditionHelp", "", "", 0, 1, 1},
    {"Mechanics", "bRandomLootDurability", "$CSF_MCM_SectionLoot", "$CSF_MCM_RandomLootDurability", "$CSF_MCM_RandomLootDurabilityHelp", "", "", 0, 1, 1},
    {"Mechanics", "bDialogueFullDurability", "$CSF_MCM_SectionLoot", "$CSF_MCM_DialogueFullDurability", "$CSF_MCM_DialogueFullDurabilityHelp", "", "", 0, 1, 1},
    {"Mechanics", "fWeaponLootDurabilityMin", "$CSF_MCM_SectionLoot", "$CSF_MCM_WeaponLootDurabilityMin", "$CSF_MCM_WeaponLootDurabilityMinHelp", "", "", 0.05, 1.0, 0.05},
    {"Mechanics", "fWeaponLootDurabilityMax", "$CSF_MCM_SectionLoot", "$CSF_MCM_WeaponLootDurabilityMax", "$CSF_MCM_WeaponLootDurabilityMaxHelp", "", "", 0.05, 1.0, 0.05},
    {"Mechanics", "fArmorLootDurabilityMin", "$CSF_MCM_SectionLoot", "$CSF_MCM_ArmorLootDurabilityMin", "$CSF_MCM_ArmorLootDurabilityMinHelp", "", "", 0.05, 1.0, 0.05},
    {"Mechanics", "fArmorLootDurabilityMax", "$CSF_MCM_SectionLoot", "$CSF_MCM_ArmorLootDurabilityMax", "$CSF_MCM_ArmorLootDurabilityMaxHelp", "", "", 0.05, 1.0, 0.05},
    {"Mechanics", "fNpcWeaponMin", "$CSF_MCM_SectionLoot", "$CSF_MCM_NpcWeaponMin", "$CSF_MCM_NpcWeaponMinHelp", "", "", 0.05, 1.0, 0.05},
    {"Mechanics", "fNpcWeaponMax", "$CSF_MCM_SectionLoot", "$CSF_MCM_NpcWeaponMax", "$CSF_MCM_NpcWeaponMaxHelp", "", "", 0.05, 1.0, 0.05},
    {"Mechanics", "fNpcArmorMin", "$CSF_MCM_SectionLoot", "$CSF_MCM_NpcArmorMin", "$CSF_MCM_NpcArmorMinHelp", "", "", 0.05, 1.0, 0.05},
    {"Mechanics", "fNpcArmorMax", "$CSF_MCM_SectionLoot", "$CSF_MCM_NpcArmorMax", "$CSF_MCM_NpcArmorMaxHelp", "", "", 0.05, 1.0, 0.05},
    {"Mechanics", "fWeaponWearMultiplier", "$CSF_MCM_SectionWear", "$CSF_MCM_WeaponWearMultiplier", "$CSF_MCM_WeaponWearMultiplierHelp", "", "", 0.0, 5.0, 0.05},
    {"Mechanics", "bNpcWear", "$CSF_MCM_SectionWear", "$CSF_MCM_NpcWear", "$CSF_MCM_NpcWearHelp", "", "", 0, 1, 1},
    {"Mechanics", "bNpcFaults", "$CSF_MCM_SectionWear", "$CSF_MCM_NpcFaults", "$CSF_MCM_NpcFaultsHelp", "", "", 0, 1, 1},
    {"Mechanics", "fArmorWearMultiplier", "$CSF_MCM_SectionWear", "$CSF_MCM_ArmorWearMultiplier", "$CSF_MCM_ArmorWearMultiplierHelp", "", "", 0.0, 5.0, 0.05},
    {"Mechanics", "iDegradationMode", "$CSF_MCM_SectionWear", "$CSF_MCM_DegradationMode", "$CSF_MCM_DegradationModeHelp", "$CSF_MCM_DegradationModeNV", "$CSF_MCM_DegradationMode76", 0, 1, 1},
    {"Mechanics", "bWeaponConditionAffectsDamage", "$CSF_MCM_SectionWear", "$CSF_MCM_WeaponConditionAffectsDamage", "$CSF_MCM_WeaponConditionAffectsDamageHelp", "", "", 0, 1, 1},
    {"Mechanics", "bWeaponConditionAffectsValue", "$CSF_MCM_SectionWear", "$CSF_MCM_WeaponConditionAffectsValue", "$CSF_MCM_WeaponConditionAffectsValueHelp", "", "", 0, 1, 1},
    {"Mechanics", "bArmorConditionAffectsResistance", "$CSF_MCM_SectionWear", "$CSF_MCM_ArmorConditionAffectsResistance", "$CSF_MCM_ArmorConditionAffectsResistanceHelp", "", "", 0, 1, 1},
    {"Mechanics", "bArmorConditionAffectsValue", "$CSF_MCM_SectionWear", "$CSF_MCM_ArmorConditionAffectsValue", "$CSF_MCM_ArmorConditionAffectsValueHelp", "", "", 0, 1, 1},
    {"Mechanics", "fJamThreshold", "$CSF_MCM_SectionJamming", "$CSF_MCM_JamThreshold", "$CSF_MCM_JamThresholdHelp", "", "", 0.0, 1.0, 0.05},
    {"Mechanics", "fMaxJamChance", "$CSF_MCM_SectionJamming", "$CSF_MCM_MaxJamChance", "$CSF_MCM_MaxJamChanceHelp", "", "", 0.0, 1.0, 0.01},
    {"Mechanics", "iJammingPhase", "$CSF_MCM_SectionJamming", "$CSF_MCM_JammingPhase", "$CSF_MCM_JammingPhaseHelp", "$CSF_MCM_JammingPhaseFire", "$CSF_MCM_JammingPhaseReload", 0, 1, 1},
    {"Mechanics", "bQuickUnjam", "$CSF_MCM_SectionJamming", "$CSF_MCM_QuickUnjam", "$CSF_MCM_QuickUnjamHelp", "$CSF_MCM_QuickUnjamFull", "$CSF_MCM_QuickUnjamQuick", 0, 1, 1},
    {"Mechanics", "fFullUnjamDuration", "$CSF_MCM_SectionJamming", "$CSF_MCM_FullUnjamDuration", "$CSF_MCM_FullUnjamDurationHelp", "", "", 0.1, 5.0, 0.1},
    {"Mechanics", "bEnableEnergyFault", "$CSF_MCM_SectionEnergyFault", "$CSF_MCM_EnableEnergyFault", "$CSF_MCM_EnableEnergyFaultHelp", "", "", 0, 1, 1},
    {"Mechanics", "fEnergyFaultChanceMultiplier", "$CSF_MCM_SectionEnergyFault", "$CSF_MCM_EnergyFaultMultiplier", "$CSF_MCM_EnergyFaultMultiplierHelp", "", "", 0.0, 5.0, 0.05},
    {"Mechanics", "fEnergyReloadFaultChanceMultiplier", "$CSF_MCM_SectionEnergyFault", "$CSF_MCM_EnergyReloadFaultMultiplier", "$CSF_MCM_EnergyReloadFaultMultiplierHelp", "", "", 0.0, 5.0, 0.05},
    {"Mechanics", "fEnergyFaultDuration", "$CSF_MCM_SectionEnergyFault", "$CSF_MCM_EnergyFaultDuration", "$CSF_MCM_EnergyFaultDurationHelp", "", "", 0.1, 5.0, 0.1},
    {"Mechanics", "bEnableWeaponOverheat", "$CSF_MCM_SectionOverheat", "$CSF_MCM_EnableWeaponOverheat", "$CSF_MCM_EnableWeaponOverheatHelp", "", "", 0, 1, 1},
    {"Mechanics", "bBarrelGlow", "$CSF_MCM_SectionOverheat", "$CSF_BarrelGlow", "$CSF_BarrelGlowHelp", "", "", 0, 1, 1},
    {"Mechanics", "bBarrelIncandescence", "$CSF_MCM_SectionOverheat", "$CSF_BarrelIncandescence", "$CSF_BarrelIncandescenceHelp", "", "", 0, 1, 1},
    {"Mechanics", "bAutoDetectHeatMeshes", "$CSF_MCM_SectionOverheat", "$CSF_AutoDetectHeatMeshes", "$CSF_AutoDetectHeatMeshesHelp", "", "", 0, 1, 1},
    {"Mechanics", "bMuzzleHeatHaze", "$CSF_MCM_SectionOverheat", "$CSF_MuzzleHeatHaze", "$CSF_MuzzleHeatHazeHelp", "", "", 0, 1, 1},
    {"Mechanics", "fOverheatHeatPerShot", "$CSF_MCM_SectionOverheat", "$CSF_MCM_OverheatHeatPerShot", "$CSF_MCM_OverheatHeatPerShotHelp", "", "", 0.0, 0.1, 0.005},
    {"Mechanics", "fOverheatCooldownRate", "$CSF_MCM_SectionOverheat", "$CSF_MCM_OverheatCooldownRate", "$CSF_MCM_OverheatCooldownRateHelp", "", "", 0.0, 2.0, 0.05},
    {"Mechanics", "fOverheatCooldownDelay", "$CSF_MCM_SectionOverheat", "$CSF_HeatDelay", "$CSF_HeatDelayHelp", "", "", 0.0, 10.0, 0.05},
    {"Mechanics", "fOverheatRecoveryThreshold", "$CSF_MCM_SectionOverheat", "$CSF_MCM_OverheatRecoveryThreshold", "$CSF_MCM_OverheatRecoveryThresholdHelp", "", "", 0.0, 0.5, 0.05},
    {"Mechanics", "fOverheatWearMultiplier", "$CSF_MCM_SectionOverheat", "$CSF_MCM_OverheatWearMultiplier", "$CSF_MCM_OverheatWearMultiplierHelp", "", "", 1.0, 10.0, 0.1},
    {"Mechanics", "fJuryRepairCap", "$CSF_MCM_SectionRepair", "$CSF_MCM_JuryRepairCap", "$CSF_MCM_JuryRepairCapHelp", "", "", 0.5, 2.0, 0.05},
    {"Mechanics", "iVendorValueRate", "$CSF_MCM_SectionRepair", "$CSF_MCM_iVendorRate", "$CSF_MCM_iVendorRateHelp", "", "", 1, 500, 1},
    {"Mechanics", "iVendorMinimum", "$CSF_MCM_SectionRepair", "$CSF_MCM_iVendorMinimum", "$CSF_MCM_iVendorMinimumHelp", "", "", 1, 100, 1},
    {"Mechanics", "iVendorPremium", "$CSF_MCM_SectionRepair", "$CSF_MCM_iVendorPremium", "$CSF_MCM_iVendorPremiumHelp", "", "", 0, 100, 1},
    {"Mechanics", "bVendorBarter", "$CSF_MCM_SectionRepair", "$CSF_MCM_bVendorBarter", "$CSF_MCM_bVendorBarterHelp", "", "", 0, 1, 1},
    {"Mechanics", "bVendorReputation", "$CSF_MCM_SectionRepair", "$CSF_MCM_bVendorReputation", "$CSF_MCM_bVendorReputationHelp", "", "", 0, 1, 1},
    {"Mechanics", "iVendorDiscountScale", "$CSF_MCM_SectionRepair", "$CSF_MCM_iVendorDiscountScale", "$CSF_MCM_iVendorDiscountScaleHelp", "", "", 0, 200, 1},
    {"Mechanics", "iVendorSurchargeScale", "$CSF_MCM_SectionRepair", "$CSF_MCM_iVendorSurchargeScale", "$CSF_MCM_iVendorSurchargeScaleHelp", "", "", 0, 200, 1},
    {"Mechanics", "bVendorRefuseVilified", "$CSF_MCM_SectionRepair", "$CSF_MCM_bVendorRefuseVilified", "$CSF_MCM_bVendorRefuseVilifiedHelp", "", "", 0, 1, 1},
    {"Mechanics", "fWorkbenchRepairCap", "$CSF_MCM_SectionRepair", "$CSF_MCM_WorkbenchRepairCap", "$CSF_MCM_WorkbenchRepairCapHelp", "", "", 0.5, 2.0, 0.05},
    {"Mechanics", "fRepairMaterialCostMultiplier", "$CSF_MCM_SectionRepair", "$CSF_MCM_RepairMaterialCostMultiplier", "$CSF_MCM_RepairMaterialCostMultiplierHelp", "", "", 0.0, 5.0, 0.05},
    {"Mechanics", "iRepairMaterialMode", "$CSF_MCM_SectionRepair", "$CSF_MCM_RepairMaterialMode", "$CSF_MCM_RepairMaterialModeHelp", "$CSF_MCM_RepairMaterialModeScrap", "$CSF_MCM_RepairMaterialModeCrafting", 0, 1, 1},
    {"Mechanics", "bDynamicRepairMaterialCost", "$CSF_MCM_SectionRepair", "$CSF_MCM_DynamicRepairMaterialCost", "$CSF_MCM_DynamicRepairMaterialCostHelp", "", "", 0, 1, 1},
    {"Mechanics", "bEnablePipboyJuryRepair", "$CSF_MCM_SectionRepair", "$CSF_MCM_EnablePipboyJuryRepair", "$CSF_MCM_EnablePipboyJuryRepairHelp", "", "", 0, 1, 1},
    {"Mechanics", "bEnableWorkbenchMaterialRepair", "$CSF_MCM_SectionRepair", "$CSF_MCM_EnableWorkbenchMaterialRepair", "$CSF_MCM_EnableWorkbenchMaterialRepairHelp", "", "", 0, 1, 1},
    {"Mechanics", "bEnableRepairKits", "$CSF_MCM_SectionRepair", "$CSF_MCM_EnableRepairKits", "$CSF_MCM_EnableRepairKitsHelp", "", "", 0, 1, 1},
    {"Mechanics", "bConfirmConsumeFavoriteMaterial", "$CSF_MCM_SectionRepair", "$CSF_MCM_ConfirmConsumeFavoriteMaterial", "$CSF_MCM_ConfirmConsumeFavoriteMaterialHelp", "", "", 0, 1, 1},
    {"Mechanics", "bConfirmConsumeLegendaryMaterial", "$CSF_MCM_SectionRepair", "$CSF_MCM_ConfirmConsumeLegendaryMaterial", "$CSF_MCM_ConfirmConsumeLegendaryMaterialHelp", "", "", 0, 1, 1},
    {"Debug", "bEnableLogging", "$CSF_MCM_SectionDebug", "$CSF_MCM_EnableLogging", "$CSF_MCM_EnableLoggingHelp", "", "", 0, 1, 1},
};
