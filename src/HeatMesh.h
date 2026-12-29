#pragma once

#include <initializer_list>
#include <string>
#include <string_view>

namespace ConditionSystem::BarrelHeat::Mesh
{
    inline std::string Normalize(std::string_view name)
    {
        name.remove_prefix(name.find_last_of("/\\") + 1);
        name = name.substr(0, name.find(':'));
        std::string result;
        result.reserve(name.size());
        for (char c : name) {
            if (c >= 'A' && c <= 'Z') result.push_back(static_cast<char>(c - 'A' + 'a'));
            else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) result.push_back(c);
        }
        return result;
    }

    inline bool Has(std::string_view text, std::initializer_list<std::string_view> words)
    {
        for (const auto word : words)
            if (text.find(word) != text.npos) return true;
        return false;
    }

    inline bool Receiver(std::string_view text)
    {
        return Has(text, { "receiver", "reciever" });
    }

    inline bool Excluded(std::string_view text)
    {
        return Has(text, { "guard", "grip", "forearm", "shroud", "shield", "stock",
            "scope", "optic", "sight", "lens", "reticle", "reddot", "laserpointer",
            "rail", "mount", "flashlight", "flashlaser", "lightbeam", "bayonet", "bipod",
            "trigger", "magazine", "bolt", "extra", "decal", "projectile", "casing", "cartridge",
            "smoke", "flame", "spark", "heatwave", "heathaze", "gastube", "gasblock", "underbarrel" }) ||
            (Has(text, { "muzzleflash" }) && !Has(text, { "flashhider" }));
    }

    inline bool Muzzle(std::string_view text)
    {
        return Has(text, { "muzz", "suppressor", "silencer", "compensator", "flashhider" });
    }

    struct Branch
    {
        bool barrel{};
        bool muzzle{};
        bool excluded{};

        Branch Child(std::string_view node) const
        {
            const auto key = Normalize(node);
            // A receiver node often owns the whole assembled weapon. Filter its geometry, not its children.
            if (Receiver(key)) return { false, false, excluded || Excluded(key) };
            return { barrel || Has(key, { "barrel" }), muzzle || Muzzle(key), excluded || Excluded(key) };
        }
    };

    enum class Match { none, tube, muzzle, material };

    inline Match Identify(const Branch& branch, std::string_view mesh, std::string_view material)
    {
        if (branch.excluded) return Match::none;
        const auto shape = Normalize(mesh);
        if (Receiver(shape) || Excluded(shape)) return Match::none;
        const auto surface = Normalize(material);
        if (Receiver(surface)) return Match::none;
        // Split tubes can share a handguard BGSM. A generic Barrel shape can be the handguard itself.
        if (Has(shape, { "barreltube", "innerbarrel", "barrelpipe", "barrelliner" }) &&
            (branch.barrel || Has(surface, { "barrel", "tube" }))) return Match::tube;
        if (Excluded(surface)) return Match::none;
        if (Muzzle(shape) && (branch.muzzle || Muzzle(surface))) return Match::muzzle;
        if ((branch.muzzle || (branch.barrel && Has(shape, { "barrelflash", "barrelmuzzle" }))) &&
            Muzzle(surface)) return Match::material;
        if ((branch.barrel || Has(shape, { "barrel" })) && Has(surface, { "barrel" }))
            return Match::material;
        return Match::none;
    }
}
