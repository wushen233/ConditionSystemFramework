#pragma once

#include "WeaponFaultController.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <type_traits>

namespace ConditionSystem::InstanceSave
{
    struct Key {
        std::uint32_t form{}, uidBase{}, uid{}, equipped{}, modCount{};
        float condition{};
        std::array<std::uint32_t, 64> mods{};
        bool operator==(const Key&) const = default;
    };

    // Version 1 contains only 32-bit values. Never serialize pointers or runtime revisions.
    struct Record {
        Key key{};
        std::uint32_t fault{};
        float heat{}, remaining{};

        WeaponFaultSnapshot Bind(const WeaponInstanceIdentity& owner) const
        {
            WeaponFaultSnapshot state{};
            state.currentWeapon = owner;
            state.faultType = static_cast<FaultType>(fault);
            state.weaponHeat = heat;
            state.energyFaultRemaining = remaining;
            return state;
        }

        bool Valid() const
        {
            if (!key.form || key.uid > 0xFFFF || key.equipped > 1 || key.modCount > key.mods.size() ||
                !(key.condition >= 0 && key.condition <= 2) || !(heat >= 0 && heat <= 1) ||
                !(remaining >= 0 && remaining <= 5) || fault > static_cast<unsigned>(FaultType::Overheat)) return false;
            if ((fault == static_cast<unsigned>(FaultType::EnergySystemFault)) != (remaining > 0)) return false;
            if (fault == static_cast<unsigned>(FaultType::Overheat) && !heat) return false;
            if (!fault && heat >= 1) return false;
            return fault || heat > 0;
        }
    };
    static_assert(std::is_trivially_copyable_v<Record> && sizeof(Record) == 73 * 4);

    struct Candidate {
        Key key;
        WeaponInstanceIdentity owner;
    };

    inline bool SameTransferItem(Key a, Key b)
    {
        a.equipped = b.equipped = 0;
        return a.form && a.modCount <= a.mods.size() && a.condition >= 0 && a.condition <= 2 &&
               (a.uid || (a.condition != 1.0f && a.modCount)) && a == b;
    }

    inline const Candidate* Unique(const std::vector<Candidate>& inventory, const Key& key)
    {
        const Candidate* result{};
        for (const auto& item : inventory) {
            if (item.key != key) continue;
            if (result) return nullptr;
            result = &item;
        }
        return result;
    }
}
