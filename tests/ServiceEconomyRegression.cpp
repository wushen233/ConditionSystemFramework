#include "../src/Repair/VendorSkill.h"
#include <fusionframework/ServiceEconomyAPI.h>
#include "../src/Repair/AlignmentRates.h"
#include <fstream>
#include <cassert>
#include <iostream>

using namespace fusionframework::economy;
using namespace ConditionSystem::VendorRepair;
extern "C" const API* FusionFramework_GetServiceEconomyAPI();

int main()
{
    std::ifstream file("data/F4SE/Plugins/ConditionSystemFramework/Repair/VendorSocial.json");
    const auto policy = nlohmann::json::parse(file);
    static const AlignmentRates<16> rates(policy.at("ReputationPercent"));
    assert(rates.Rate(-1) == 100 && rates.Rate(16) == 100 && rates.Rate(2.5f) == 100);
    for (int i : {0, 5, 6, 7, 9, 10, 11, 13, 14, 15}) assert(rates.Rate(float(i)) == 100);
    assert(rates.Rate(1) == 95 && rates.Rate(2) == 85 && rates.Rate(3) == 75);
    assert(rates.Rate(4) == 115 && rates.Rate(8) == 135 && rates.Rate(12) == 150);
    auto values = policy.at("ReputationPercent");
    values[12] = 0;
    assert(AlignmentRates<16>(values).Rate(12) == 0);
    for (int bad : {-1, 301}) {
        values[12] = bad;
        try { (void)AlignmentRates<16>(values); assert(false); }
        catch (const std::invalid_argument&) {}
    }
    ReputationOptions options;
    for (int i = 0; i < 16; ++i) {
        const auto index = static_cast<float>(i);
        assert(options.Percent(index, rates.Rate(index)) == int(rates.Rate(index)));
    }
    assert(options.Percent(-1, 100) == -1 && options.Percent(16, 100) == -1);
    options.discount = 0;
    assert(options.Percent(3, 75) == 100 && options.Percent(8, 135) == 135);
    options.surcharge = 0;
    assert(options.Percent(12, 150) == 100);
    options.discount = options.surcharge = 200;
    assert(options.Percent(3, 75) == 50 && options.Percent(12, 150) == 200);
    assert(options.Percent(3, 40) == 1 && options.Percent(12, 300) == 300);
    options.refuseVilified = true;
    assert(options.Percent(12, 150) == 0 && options.Percent(13, 100) == 100);
    assert(options.Percent(8, 135) == 170 && options.Percent(5, 0) == 0);
    options.enabled = false;
    assert(options.Percent(12, 150) == -1 && options.Percent(3, 75) == -1);
    const auto myrna = [](int alignment) {
        Service service{.skill = 50, .pricePercent = 120};
        service.reputationPercent = ReputationOptions{}.Percent(float(alignment), rates.Rate(float(alignment)));
        service.fees.serviceBasis = service.reputationPercent * 100;
        return service;
    };
    const auto surcharge = myrna(8);
    const auto discountQuote = myrna(3);
    assert(surcharge != discountQuote && surcharge == myrna(8));
    assert(Price(11, .5296466f, 1, surcharge) == 8);
    assert(Price(32, .2868602f, 1, surcharge) == 45);
    assert(Price(32, .2868602f, 1, discountQuote) == 25);
    assert(Price(11, .7f, 1, surcharge) == 0 && Price(32, .7f, 1, discountQuote) == 0);

    const auto* api = FusionFramework_GetServiceEconomyAPI();
    assert(api->version == kVersion && api->size == sizeof(API));
    Context request{.service = kRepair, .vendor = 0x2CC2, .vendorFaction = 0x143AD7, .skill = 50};
    Service rule{.skill = 50, .pricePercent = 120};
    rule.fees.serviceBasis = api->evaluate(&request);
    assert(rule.fees.serviceBasis == kNeutral && Price(1000, .5f, 1, rule) == 558);
    const auto quote = rule;
    auto discount = [](const Context* c) noexcept -> std::uint32_t {
        return c->service == kRepair && c->vendorFaction == 0x143AD7 ? rates.Rate(3) * 100 : kNeutral;
    };
    assert(api->add("test.discount", 10, discount));
    assert(!api->add("test.discount", 20, discount));
    assert(!api->add("", 0, discount) && !api->add("null", 0, nullptr));
    rule.fees.serviceBasis = api->evaluate(&request);
    assert(rule != quote && Price(1000, .5f, 1, rule) == 418);
    assert(api->add("test.local", 20, [](const Context* c) noexcept -> std::uint32_t {
        return c->service == kRepair && c->vendor == 0x2CC2 ? 9000 : kNeutral;
    }));
    rule.fees.serviceBasis = api->evaluate(&request);
    assert(rule.fees.serviceBasis == 6750 && Price(1000, .5f, 1, rule) == 377);
    rule.fees.minimum = 5;
    assert(Price(1, .69f, 2, rule) == 10);
    assert(api->add("test.refuse", 0, [](const Context* c) noexcept -> std::uint32_t {
        return c->service == kRepair ? 0 : kNeutral;
    }));
    rule.fees.serviceBasis = api->evaluate(&request);
    assert(!rule.fees.serviceBasis && !Price(1000, .5f, 1, rule));
    request.service = 2;
    assert(api->evaluate(&request) == kNeutral);
    request.size = 0;
    assert(!api->evaluate(&request) && !api->evaluate(nullptr));
    std::cout << "service economy PASS\n";
}
