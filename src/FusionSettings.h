#pragma once
#include "Repair/AlignmentRates.h"
#include <fusionframework/Config.h>

namespace ConditionSystem::FusionSettings
{
    void Register();
    VendorRepair::ReputationOptions Reputation() noexcept;
    std::shared_ptr<const fusionframework::config::Document> Snapshot();
    std::shared_ptr<const fusionframework::config::Document> Load();
}
