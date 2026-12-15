#include "../src/Repair/VendorPatches.h"
#include <cassert>
#include <fstream>
#include <iostream>

using namespace ConditionSystem::VendorRepair;

int main()
{
    std::ifstream input("data/F4SE/Plugins/ConditionSystemFramework/Repair/VendorServices.json");
    auto config = nlohmann::json::parse(input);
    {
        std::ifstream social("data/F4SE/Plugins/ConditionSystemFramework/Repair/VendorSocial.json");
        const auto groups = nlohmann::json::parse(social).at("Groups");
        const auto local = [](const std::string& key) -> std::uint32_t {
            if (!key.starts_with("Fallout4.esm|")) return 0;
            return std::stoul(key.substr(key.find('|') + 1), nullptr, 16);
        };
        const auto john = ResolveService(config, 0x1326B, 0x1F1E2, 0x2CCB, 0x2CCC, local);
        assert(!john.available());
        assert(!ResolveService(config, 0x1326B, 0x1520C9, 0, 0, local).available());
        assert(!ResolveService(config, 0x1326B, 0x1814EF, 0, 0, local).available());
        assert(ResolveService(config, 0x1326B, 0x143AD6, 0, 0, local).available());
        const auto specialistVendor = ResolveService(config, 0x1326B, 0x4AC7, 0x2CB7, 0x2CB9, local);
        assert(specialistVendor.available() && specialistVendor.skill == 80 && !specialistVendor.armor);
        VendorPatches custom;
        custom.Append({{"Actors", {{"Fallout4.esm|002CCB", {{"Skill", 75}}}}}}, groups, local);
        assert(!ResolveService(config, 0x1326B, 0x1F1E2, 0x2CCB, 0x2CCC, local, custom.rules).available());
        custom.Append({{"Actors", {{"Fallout4.esm|002CCB", {{"Enabled", true}}}}}}, groups, local);
        const auto overrideJohn = ResolveService(config, 0x1326B, 0x1F1E2, 0x2CCB, 0x2CCC, local, custom.rules);
        assert(overrideJohn.available() && overrideJohn.skill == 75);
        VendorPatches examples;
        examples.Load("examples/VendorPatches", groups, local, [](const auto&, const char* error) { assert(!error); });
        const auto specialist = ResolveService(config, 0x1326B, 0x143AD6, 0x2CBF, 0x2CC0, local, examples.rules);
        assert(specialist.skill == 75 && specialist.pricePercent == 120);
        const auto accepts = [&](unsigned form, std::string_view keyword, std::string_view category) {
            return specialist.accepts([&](const auto& key) { return local(key) == form; },
                [&](const auto& key) { return key == keyword; }, [&](const auto& key) { return key == category; });
        };
        assert(accepts(0x1F669, "IS_WEAPON", ""));
        assert(!accepts(0x14831B, "IS_WEAPON", ""));
        assert(accepts(0x1942D6, "IS_ARMOR", "Armor.Region.Limbs"));
        assert(!accepts(0x1942D6, "IS_ARMOR", "Armor.Region.Head"));
        for (const auto& invalid : {"Fallout4.esm|0x", "Fallout4.esm|0", "bad", "Fallout4.esm|GG", "Fallout4.esm|01000123"}) {
            try { ItemFilter::Read({{"Forms", {invalid}}}); assert(false); }
            catch (const std::invalid_argument&) {}
        }
        assert(InServiceRange(100, 228) && !InServiceRange(100, 229));
        assert(!InServiceRange(100, NAN) && !InServiceRange(-1, 20));
        VendorPatches patches;
        int loaded = 0, rejected = 0;
        patches.Load("tests/VendorPatches", groups, local, [&](const auto&, const char* error) {
            if (error) ++rejected;
            else ++loaded;
        });
        assert(loaded == 3 && rejected == 1);
        const auto resolve = [&](unsigned actor, unsigned ref) {
            return ResolveService(config, 0x1326B, 0x143AD6, actor, ref, local, patches.rules);
        };
        auto patched = resolve(0x2CBF, 0x2CC0);
        assert(patched.skill == 90 && patched.pricePercent == 110 && !patched.apparel);
        assert(resolve(0x2CBF, 0).skill == 75);
        assert(resolve(0, 0).skill == 60);
        assert(patches.affiliations.at("Actors").at(0x2CBF) == "DiamondCity");
        assert(patches.affiliations.at("References").at(0x2CC0).empty());
        assert(ResolveService(config, 0x1326B, 0x143AD6, 0x2CBF, 0x2CC0, local).skill == 50);
    }
    const auto read = [&]() {
        return ResolveService(config, 1, 2, 3, 4, [](const std::string& key) -> std::uint32_t {
            return std::stoul(key, nullptr, 16);
        });
    };
    assert(!read().available() && read().skill == 50);
    config["Classes"]["01"] = {{"Enabled", false}, {"Weapons", false}};
    assert(!read().available());
    config["Factions"]["02"] = {{"Enabled", true}, {"Skill", 80}, {"PricePercent", 50}};
    assert(read().available() && !read().weapons && read().skill == 80);
    config["Actors"]["03"] = 90;
    assert(read().skill == 90 && read().pricePercent == 50);
    config["References"]["04"] = {{"Skill", 75}, {"Apparel", false}};
    const auto rule = read();
    assert(rule.armor && !rule.apparel && !rule.weapons && rule.skill == 75 && rule.pricePercent == 50);
    config["References"]["04"]["Armor"] = false;
    assert(!read().available());
    config["References"]["04"]["PricePercent"] = 0;
    try { read(); return 1; } catch (const std::invalid_argument&) {}
    config = {{"DefaultSkill", 100}, {"References", {{"04", 75}}}};
    assert(read().skill == 75 && read().pricePercent == 100);
    using ConditionSystem::Math::ConditionValue;
    assert(ConditionValue(1000, 0.25f) == 125);
    assert(ConditionValue(1000, 0.5f) == 353);
    assert(ConditionValue(1000, 1.0f) == 1000);
    assert(ConditionValue(1000, 2.0f) == 1200);
    assert(ConditionValue(1000, 0.0f) == 1);
    assert(ConditionValue(0, 0.5f) == 0);
    assert(RepairTarget(50) == .70f && RepairTarget(75) == .85f && RepairTarget(80) == .88f);
    Service vendor;
    assert(Price(1000, 0, 1, vendor) == 2000);
    assert(Price(1000, .25f, 1, vendor) == 1750);
    assert(Price(1000, .5f, 1, vendor) == 1293);
    assert(Price(1000, .75f, 1, vendor) == 701);
    assert(Price(1000, .90f, 1, vendor) == 293);
    assert(Price(1000, 1.2f, 1, vendor) == 0);
    assert(Price(INT32_MAX, 0, UINT32_MAX, vendor) == 0);
    vendor.skill = 50;
    vendor.pricePercent = 120;
    assert(Price(1000, .70f, 1, vendor) == 0);
    assert(Price(1000, .5f, 1, vendor) == 558);
    vendor.fees = {.rate = 100, .minimum = 4, .premium = 100, .barterBasis = 15000};
    assert(Price(10, .69f, 3, vendor) == 12);
    assert(Price(1000, .5f, 1, vendor) == 627);
    vendor.enabled = false;
    assert(Price(1000, .5f, 1, vendor) == 0);
    vendor = Service{};
    std::ifstream records("build/R61j-quotes.txt");
    int base, count, oldPrice, rows = 0;
    float health;
    while (records >> health >> base >> oldPrice >> count) {
        for (int skill : {50, 75, 80, 100}) {
            vendor.skill = skill;
            const double cap = static_cast<float>(.4 + .006 * skill);
            const double delta = std::pow(cap, 1.5) - std::pow(double(health), 1.5);
            const auto expected = delta > 0 && base > 0 ? std::ceil(2 * base * delta) * count : 0;
            assert(Price(base, health, count, vendor) == expected);
        }
        ++rows;
    }
    std::cout << "replayed=" << rows << std::endl;
}
