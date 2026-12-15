Scriptname CSFRepairListener extends Quest

Event OnQuestInit()
    RegisterForExternalEvent("CSF_OnConditionChanged", "Changed")
    RegisterForExternalEvent("CSF_OnItemBroken", "BrokenItem")
    RegisterForExternalEvent("CSF_OnRepairCompleted", "Repaired")
    RegisterForExternalEvent("CSF_OnRepairMenuOpened", "MenuOpened")
    RegisterForExternalEvent("CSF_OnRepairMenuClosed", "MenuClosed")
EndEvent

Event OnQuestShutdown()
    UnregisterForExternalEvent("CSF_OnConditionChanged")
    UnregisterForExternalEvent("CSF_OnItemBroken")
    UnregisterForExternalEvent("CSF_OnRepairCompleted")
    UnregisterForExternalEvent("CSF_OnRepairMenuOpened")
    UnregisterForExternalEvent("CSF_OnRepairMenuClosed")
EndEvent

Function Changed(String origin, Int ownerID, Int itemID, Float previous, Float current)
    Debug.Trace("CSF ConditionChanged " + origin + " actor=" + ownerID + " form=" + itemID + " " + previous + " -> " + current)
EndFunction

Function BrokenItem(String origin, Int ownerID, Int itemID, Float previous, Float current)
    Debug.Trace("CSF ItemBroken " + origin + " actor=" + ownerID + " form=" + itemID + " " + previous + " -> " + current)
EndFunction

Function Repaired(String origin, Int ownerID, Int itemID, Float previous, Float current)
    Debug.Trace("CSF RepairCompleted " + origin + " actor=" + ownerID + " form=" + itemID + " " + previous + " -> " + current)
EndFunction

Function MenuOpened(String origin)
    Debug.Trace("CSF RepairMenuOpened " + origin)
EndFunction

Function MenuClosed(String origin)
    Debug.Trace("CSF RepairMenuClosed " + origin)
EndFunction
