# CSF Papyrus API

`ConditionFramework` is a native, hidden Papyrus script installed with CSF.
Condition percentages use the inclusive `0.0` through `200.0` range. Full condition is `100.0`. Disabling overrepair caps values at `100.0`.
Query functions return `-1.0` when no supported equipped item exists.

```papyrus
float weaponCondition = ConditionFramework.GetEquippedWeaponConditionPct(Game.GetPlayer())
if weaponCondition >= 0.0
    ConditionFramework.ModEquippedWeaponConditionPct(Game.GetPlayer(), -5.0)
endif
```

| Function | Purpose |
| --- | --- |
| `IsConditionManaged(Form)` | Whether the form is currently controlled by CSF. |
| `GetEquippedWeaponConditionPct(Actor)` | Reads the actor's exact equipped weapon stack. |
| `SetEquippedWeaponConditionPct(Actor, float)` | Sets the exact equipped weapon stack to `0-200`. |
| `ModEquippedWeaponConditionPct(Actor, float)` | Adds or subtracts condition percentage points. |
| `GetEquippedArmorConditionPct(Actor)` | Returns the average of supported equipped armor stacks. |
| `CanJuryRig(Form, Form)` | Evaluates jury-rigging eligibility using base-form classification and player skill requirements. |
| `OpenRepairMenu()` | Opens CSF's Pip-Boy jury-rigging menu. |

Inventory entries that are not equipped are intentionally not exposed. Papyrus does not provide a stable exact stack identifier, and selecting by FormID would modify the wrong copy when the player owns duplicates.

`CanJuryRig(Form, Form)` is a base-form query. It has no inventory-stack or `ExtraDataList` argument, so it cannot evaluate instance-specific OMOD keywords or classifications. A result may differ from the jury-rigging menu for two instances of the same weapon base form that have different receivers or other OMODs.
