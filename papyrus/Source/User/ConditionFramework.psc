Scriptname ConditionFramework Native Hidden

; Opens CSF's Pip-Boy jury-rigging menu for the player's equipped weapon,
; falling back to the first supported inventory item.
Function OpenRepairMenu() Global Native

; Returns whether this weapon or armor form is currently managed by CSF.
Bool Function IsConditionManaged(Form akItem) Global Native

; All condition values use the inclusive 0.0-200.0 range (100.0 is full condition).
; Query functions return -1.0 when the actor has no equipped, CSF-managed item.
Float Function GetEquippedWeaponConditionPct(Actor akActor) Global Native
Bool Function SetEquippedWeaponConditionPct(Actor akActor, Float afPercent) Global Native
Bool Function ModEquippedWeaponConditionPct(Actor akActor, Float afDeltaPercent) Global Native
Float Function GetEquippedArmorConditionPct(Actor akActor) Global Native

; Checks CSF's current jury-rigging rules and the player's skill requirements.
Bool Function CanJuryRig(Form akTarget, Form akMaterial) Global Native
