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
| `IsConditionManaged(Form)` | Checks the base form against CSF settings and profile exclusions. |
| `GetEquippedWeaponConditionPct(Actor)` | Reads the actor's equipped main-hand stack (index 0). |
| `SetEquippedWeaponConditionPct(Actor, float)` | Sets the exact equipped weapon stack to `0-200`. |
| `ModEquippedWeaponConditionPct(Actor, float)` | Adds or subtracts condition percentage points. |
| `GetEquippedArmorConditionPct(Actor)` | Returns the average of supported equipped armor stacks. |
| `CanJuryRig(Form, Form)` | Evaluates jury-rigging eligibility using base-form classification and player skill requirements. |
| `OpenRepairMenu()` | Uses the highlighted item in the Pip-Boy. Outside the Pip-Boy, opens jury rigging for the eligible main hand or the first eligible weapon in inventory. |

Direct condition queries and setters only expose equipped items. Papyrus does not provide a stable exact stack identifier, and selecting by FormID would modify the wrong copy when the player owns duplicates.

`CanJuryRig(Form, Form)` is a base-form query. It has no inventory-stack or `ExtraDataList` argument, so it cannot evaluate instance-specific OMOD keywords or classifications. A result may differ from the jury-rigging menu for two instances of the same weapon base form that have different receivers or other OMODs.


## API 3 (R98)

Install the matching DLL and ConditionFramework.pex. Check GetAPIVersion() >= 3 and IsReady() before calling InspectRepair in the integration example. These read-only queries use base forms, without instance modifications. Missing numeric results return -1.0 and invalid predicates return false.

| Function | Result |
| --- | --- |
| GetJuryRepairSkill(Form target) | Scaled player skill including fractions. Uses the highest priority matching target rule with RequiredSkill, then ascending RuleName. No donor is selected. |
| GetJuryRepairLimitPct(Form target) | Jury method ceiling limited by player overrepair, in percentage points. |
| GetWorkbenchRepairLimitPct(Form target) | Corresponding workbench ceiling. A ceiling alone does not establish eligibility. |
| GetRepairKitLimitPct(Form kit) | Enabled kit ceiling with the global restriction, independent of player skill. |
| CanRepairWithKit(Form target, Form kit) | Managed target, applicable kit type, positive repair amount and ceiling. Does not check inventory, locks or current condition. |

See CSFRepairListener.psc for all five callbacks. The listener needs a running quest and F4SE script imports. The optional test quest is distributed separately.

## API 2 (R92)

Compile against `Scripts/Source/User/ConditionFramework.psc` from the developer SDK. Install the matching CSF DLL and PEX together. Require API 2 at installation time. Older PEX files have no version query. The example script is for compilation only and has no automatic startup.

| Function | Result |
| --- | --- |
| `GetAPIVersion()` | Integer 2 in R92, 3 in R98. |
| `IsReady()` | Profiles have finished initialization and the game has not begun shutdown. |
| `IsWeaponConditionEnabled()` | Global weapon condition switch. |
| `IsArmorConditionEnabled()` | Global armor condition switch. |
| `GetMaxConditionPct()` | Global ceiling, 100 or 200. Skills and methods can further restrict repair. |
| `GetEquippedArmorConditionPctBySlot(Actor, Int)` | Condition of one managed equipped stack, or -1. |
| `SetEquippedArmorConditionPctBySlot(Actor, Int, Float)` | Sets percentage and returns whether the write was applied. |
| `ModEquippedArmorConditionPctBySlot(Actor, Int, Float)` | Adds percentage points and returns whether the write was applied. |
| `CanOpenRepairMenu()` | Checks the current Pip-Boy selection or an eligible inventory weapon. Materials are evaluated in the menu. |
| `IsRepairMenuOpen()` | Jury rigging, vendor repair, or workbench repair mode is active. |
| `CanProvideRepairService(Actor)` | Checks current vendor eligibility, including temporary restrictions such as combat. |
| `GetRepairServiceSkill(Actor)` | Current eligible vendor skill or -1 when unavailable. |

Use a biped slot number from 30 through 61. Slot lookup uses the armor base form's slot mask. Empty, invalid or ambiguous managed slots return -1 for reads and false for writes. The average counts each worn stack once, including items covering multiple slots. Main-hand queries require a loaded actor process. Non-finite changes fail. Setters clamp to the global ceiling.

`OpenRepairMenu()` queues a request and rechecks eligibility when processed. Selection can change between a query and the request. Base-form predicates cannot observe instance-specific modifications. Prefer event-driven queries over polling every frame.

## F4SE external events (R93)

Use the F4SE ScriptObject imports. Register from a live script instance. Callback names refer to ordinary instance functions. F4SE stores registrations in its co-save. Unregister when the owner shuts down. API 2 is also present in R92, so require R93 or newer for events.

```papyrus
Event OnQuestInit()
    RegisterForExternalEvent("CSF_OnRepairCompleted", "Repaired")
EndEvent

Function Repaired(String origin, Int ownerID, Int itemID, Float previous, Float current)
    Debug.Trace("CSF " + origin + " " + previous + " -> " + current)
EndFunction

Event OnQuestShutdown()
    UnregisterForExternalEvent("CSF_OnRepairCompleted")
EndEvent
```

| External event | Arguments | Timing |
| --- | --- | --- |
| CSF_OnConditionChanged | String, Int, Int, Float, Float | Observed wear, repairs, or an API write changing condition. |
| CSF_OnItemBroken | Same | Positive condition reaches zero. |
| CSF_OnRepairCompleted | Same | A repair action raises condition. Direct API assignments only publish changes and possible breakage. |
| CSF_OnRepairMenuOpened | String origin | Jury menu, vendor session or workbench repair mode starts. |
| CSF_OnRepairMenuClosed | String origin | Corresponding session ends. |

Item events carry origin, actor reference ID, base form ID, previous percentage and current percentage. IDs use signed Papyrus Int bit patterns, with no unique stack identifier. Origins are `wear`, `script`, `jury`, `vendor`, `workbench` and `kit`. Menu origins are `jury`, `vendor` and `workbench`. Rebuilding rows or opening a confirmation inside workbench repair mode does not start another session.

Delivery is asynchronous. Consecutive wear of the same stack is grouped in approximately 200 ms windows during HUD updates. A break ends the group. Framework wear is checked against the same selection after the write. Stale or unconfirmed selections are skipped. Initialization, save migration and unrelated external edits are outside the event stream. A kit may affect multiple items. Completion describes the item change, not a payment receipt. Avoid writing back blindly from change callbacks.
