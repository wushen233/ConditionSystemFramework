Scriptname CSFIntegrationExample Hidden

Function Inspect(Actor subject, Actor vendor, Int slot, Form target, Form material) Global
    If !ConditionFramework.IsReady()
        Return
    EndIf
    Debug.Trace("CSF API " + ConditionFramework.GetAPIVersion() + " cap " + ConditionFramework.GetMaxConditionPct())
    If ConditionFramework.IsWeaponConditionEnabled()
        Debug.Trace("Main hand " + ConditionFramework.GetEquippedWeaponConditionPct(subject))
    EndIf
    If ConditionFramework.IsArmorConditionEnabled()
        Debug.Trace("Average " + ConditionFramework.GetEquippedArmorConditionPct(subject))
        Debug.Trace("Slot " + ConditionFramework.GetEquippedArmorConditionPctBySlot(subject, slot))
    EndIf
    If ConditionFramework.CanProvideRepairService(vendor)
        Debug.Trace("Service skill " + ConditionFramework.GetRepairServiceSkill(vendor))
    EndIf
    If ConditionFramework.IsConditionManaged(target)
        Debug.Trace("Base pair " + ConditionFramework.CanJuryRig(target, material))
    EndIf
EndFunction

Function InspectRepair(Form target, Form kit) Global
    If ConditionFramework.GetAPIVersion() < 3 || !ConditionFramework.IsReady()
        Return
    EndIf
    Debug.Trace("CSF skill " + ConditionFramework.GetJuryRepairSkill(target))
    Debug.Trace("Jury cap " + ConditionFramework.GetJuryRepairLimitPct(target))
    Debug.Trace("Workbench cap " + ConditionFramework.GetWorkbenchRepairLimitPct(target))
    If ConditionFramework.CanRepairWithKit(target, kit)
        Debug.Trace("Kit cap " + ConditionFramework.GetRepairKitLimitPct(kit))
    EndIf
EndFunction

Function RequestMenu() Global
    If !ConditionFramework.IsRepairMenuOpen() && ConditionFramework.CanOpenRepairMenu()
        ConditionFramework.OpenRepairMenu()
    EndIf
EndFunction

Bool Function UpdateArmor(Actor subject, Int slot, Float value, Bool relative) Global
    If relative
        Return ConditionFramework.ModEquippedArmorConditionPctBySlot(subject, slot, value)
    EndIf
    Return ConditionFramework.SetEquippedArmorConditionPctBySlot(subject, slot, value)
EndFunction

Bool Function UpdateMainHand(Actor subject, Float value, Bool relative) Global
    If relative
        Return ConditionFramework.ModEquippedWeaponConditionPct(subject, value)
    EndIf
    Return ConditionFramework.SetEquippedWeaponConditionPct(subject, value)
EndFunction
