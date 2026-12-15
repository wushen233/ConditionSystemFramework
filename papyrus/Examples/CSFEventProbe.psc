Scriptname CSFEventProbe extends Quest

Bool listening = false
Int changes = 0
Int broken = 0
Int repairs = 0
Int opened = 0
Int closed = 0

Event OnQuestInit()
    RegisterForRemoteEvent(Game.GetPlayer(), "OnPlayerLoadGame")
    CSFProbeBridge.Record(Self, "init")
    Subscribe()
    CheckAPI()
EndEvent

Event Actor.OnPlayerLoadGame(Actor sender)
    CSFProbeBridge.Record(Self, "Reload, saved subscription=" + listening)
    CheckAPI()
EndEvent

Event OnQuestShutdown()
    UnregisterForExternalEvent("CSF_ProbeEcho")
    Unsubscribe()
    UnregisterForRemoteEvent(Game.GetPlayer(), "OnPlayerLoadGame")
EndEvent

Function Subscribe()
    RegisterForExternalEvent("CSF_OnConditionChanged", "Changed")
    RegisterForExternalEvent("CSF_OnItemBroken", "BrokenItem")
    RegisterForExternalEvent("CSF_OnRepairCompleted", "Repaired")
    RegisterForExternalEvent("CSF_OnRepairMenuOpened", "MenuOpened")
    RegisterForExternalEvent("CSF_OnRepairMenuClosed", "MenuClosed")
    listening = true
    CSFProbeBridge.Audit(Self, listening)
    Debug.Notification("CSF R98: subscribed")
EndFunction

Function Unsubscribe()
    UnregisterForExternalEvent("CSF_OnConditionChanged")
    UnregisterForExternalEvent("CSF_OnItemBroken")
    UnregisterForExternalEvent("CSF_OnRepairCompleted")
    UnregisterForExternalEvent("CSF_OnRepairMenuOpened")
    UnregisterForExternalEvent("CSF_OnRepairMenuClosed")
    listening = false
    CSFProbeBridge.Audit(Self, listening)
    Debug.Notification("CSF R98: unsubscribed")
EndFunction

Function Report()
    String result = "CSF changes " + changes + " broken " + broken + " repairs " + repairs + " menus " + opened + "/" + closed
    Debug.Notification(result)
    CSFProbeBridge.Record(Self, result + " listening=" + listening)
EndFunction

Function CheckAPI()
    Actor subject = Game.GetPlayer()
    CSFProbeBridge.Record(Self, "check started")
    If !ConditionFramework.IsReady()
        CSFProbeBridge.Record(Self, "not ready")
        Debug.Notification("CSF R98: not ready")
        Return
    EndIf
    Int version = ConditionFramework.GetAPIVersion()
    Float cap = ConditionFramework.GetMaxConditionPct()
    Float mainHand = ConditionFramework.GetEquippedWeaponConditionPct(subject)
    Float armorAvg = ConditionFramework.GetEquippedArmorConditionPct(subject)
    Bool valid = version >= 3 && (cap == 100.0 || cap == 200.0)
    valid = valid && ConditionFramework.GetEquippedArmorConditionPctBySlot(subject, 29) == -1.0
    valid = valid && ConditionFramework.GetEquippedArmorConditionPctBySlot(subject, 62) == -1.0
    valid = valid && !ConditionFramework.SetEquippedArmorConditionPctBySlot(None, 29, 50.0)
    valid = valid && !ConditionFramework.ModEquippedArmorConditionPctBySlot(None, 62, 1.0)
    valid = valid && !ConditionFramework.SetEquippedWeaponConditionPct(None, 50.0)
    valid = valid && !ConditionFramework.ModEquippedWeaponConditionPct(None, 1.0)
    valid = valid && !ConditionFramework.CanProvideRepairService(subject)
    valid = valid && ConditionFramework.GetRepairServiceSkill(subject) == -1
    valid = valid && !ConditionFramework.CanJuryRig(None, None)
    valid = valid && ConditionFramework.GetJuryRepairSkill(None) == -1.0
    valid = valid && ConditionFramework.GetJuryRepairLimitPct(None) == -1.0
    valid = valid && ConditionFramework.GetWorkbenchRepairLimitPct(None) == -1.0
    valid = valid && ConditionFramework.GetRepairKitLimitPct(None) == -1.0
    valid = valid && !ConditionFramework.CanRepairWithKit(None, None)
    Form target = subject.GetEquippedWeapon()
    Form kit = Game.GetFormFromFile(0x003, "CSF_RepairKit.esp")
    CSFProbeBridge.Record(Self, "skill=" + ConditionFramework.GetJuryRepairSkill(target) + " jury=" + ConditionFramework.GetJuryRepairLimitPct(target) + " bench=" + ConditionFramework.GetWorkbenchRepairLimitPct(target))
    CSFProbeBridge.Record(Self, "kit=" + ConditionFramework.GetRepairKitLimitPct(kit) + " compatible=" + ConditionFramework.CanRepairWithKit(target, kit))
    CSFProbeBridge.Record(Self, "API " + version + " cap=" + cap + " valid=" + valid)
    CSFProbeBridge.Record(Self, "weapons=" + ConditionFramework.IsWeaponConditionEnabled() + " armor=" + ConditionFramework.IsArmorConditionEnabled())
    CSFProbeBridge.Record(Self, "main=" + mainHand + " avg=" + armorAvg + " managed=" + ConditionFramework.IsConditionManaged(subject.GetEquippedWeapon()))
    CSFProbeBridge.Record(Self, "menu=" + ConditionFramework.IsRepairMenuOpen() + " eligible=" + ConditionFramework.CanOpenRepairMenu())
    Int slot = 30
    While slot <= 61
        Float value = ConditionFramework.GetEquippedArmorConditionPctBySlot(subject, slot)
        If value != -1.0
            CSFProbeBridge.Record(Self, "slot " + slot + " pct=" + value)
            valid = valid && value >= 0.0 && value <= cap
        EndIf
        slot += 1
    EndWhile
    Bool subscriptions = CSFProbeBridge.Audit(Self, listening)
    valid = valid && subscriptions
    CSFProbeBridge.Record(Self, "check finished valid=" + valid)
    RegisterForExternalEvent("CSF_ProbeEcho", "EchoReceived")
    CSFProbeBridge.Echo(Self)
    If valid
        Debug.Notification("CSF R98: API checks passed")
    Else
        Debug.Notification("CSF R98: API check failed")
    EndIf
    Report()
EndFunction

Function EchoReceived(String origin, Int ownerID, Int itemID, Float previous, Float current)
    UnregisterForExternalEvent("CSF_ProbeEcho")
    Bool ok = origin == "probe" && ownerID == 20 && itemID == GetFormID() && previous == 25.0 && current == 75.0
    CSFProbeBridge.Record(Self, "echo valid=" + ok + " origin=" + origin + " owner=" + ownerID + " item=" + itemID + " previous=" + previous + " current=" + current)
    If !ok
        Debug.Notification("CSF R98: echo failed")
    EndIf
EndFunction

Function TryMenu()
    If ConditionFramework.CanOpenRepairMenu()
        ConditionFramework.OpenRepairMenu()
    Else
        Debug.Notification("CSF R98: no eligible target")
    EndIf
EndFunction

Function Changed(String origin, Int ownerID, Int itemID, Float previous, Float current)
    changes += 1
    CSFProbeBridge.Record(Self, "changed " + origin + " actor=" + ownerID + " item=" + itemID + " " + previous + " -> " + current)
EndFunction

Function BrokenItem(String origin, Int ownerID, Int itemID, Float previous, Float current)
    broken += 1
    CSFProbeBridge.Record(Self, "broken " + origin + " actor=" + ownerID + " item=" + itemID + " " + previous + " -> " + current)
EndFunction

Function Repaired(String origin, Int ownerID, Int itemID, Float previous, Float current)
    repairs += 1
    CSFProbeBridge.Record(Self, "repair " + origin + " actor=" + ownerID + " item=" + itemID + " " + previous + " -> " + current)
    Debug.Notification("CSF R98: repair " + origin + " #" + repairs)
EndFunction

Function MenuOpened(String origin)
    opened += 1
    CSFProbeBridge.Record(Self, "opened " + origin)
EndFunction

Function MenuClosed(String origin)
    closed += 1
    CSFProbeBridge.Record(Self, "closed " + origin)
    Report()
EndFunction
