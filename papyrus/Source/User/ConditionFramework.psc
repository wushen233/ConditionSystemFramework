Scriptname ConditionFramework Native Hidden

; Opens CSF's Pip-Boy jury-rigging menu for the Pip-Boy selection or eligible main hand,
; falling back to the first eligible inventory weapon.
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

; API 2. Slots use biped numbers 30-61, not masks. Ambiguous slots fail.
Int Function GetAPIVersion() Global Native
Bool Function IsReady() Global Native
Bool Function IsWeaponConditionEnabled() Global Native
Bool Function IsArmorConditionEnabled() Global Native
Float Function GetMaxConditionPct() Global Native
Float Function GetEquippedArmorConditionPctBySlot(Actor akActor, Int aiSlot) Global Native
Bool Function SetEquippedArmorConditionPctBySlot(Actor akActor, Int aiSlot, Float afPercent) Global Native
Bool Function ModEquippedArmorConditionPctBySlot(Actor akActor, Int aiSlot, Float afDeltaPercent) Global Native
Bool Function CanOpenRepairMenu() Global Native
Bool Function IsRepairMenuOpen() Global Native
Bool Function CanProvideRepairService(Actor akVendor) Global Native
Int Function GetRepairServiceSkill(Actor akVendor) Global Native

; API 3. Read-only base forms. Missing values return -1. Skill is scaled, limits are percentages.
Float Function GetJuryRepairSkill(Form akTarget) Global Native
Float Function GetJuryRepairLimitPct(Form akTarget) Global Native
Float Function GetWorkbenchRepairLimitPct(Form akTarget) Global Native
Float Function GetRepairKitLimitPct(Form akKit) Global Native
; Checks kit configuration and target type. Ownership, lock and current condition are instance-specific.
Bool Function CanRepairWithKit(Form akTarget, Form akKit) Global Native
