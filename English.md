# Condition System Framework 2.0.0 · R101 public test

Internal candidate. R101 requires a compatible upstream HUD and menu integration. The minimum version is pending.

R100a removes three obsolete WDF scripts and their native binding. Current repair kits and Papyrus API 3 remain available.

Equipment condition changes with use. Choose between a field repair, a workbench or a paid service from an eligible vendor. In the Pip-Boy inventory, select a damaged item and press **B**. Search for a donor or kit, compare the preview, then press **Space** to repair or **Tab** to return. Follow the on-screen bindings if yours differ.

A repair consumes the selected material. Locked items cannot be consumed. Equipped donors require confirmation. Favorite and legendary donors also prompt by default, with separate settings. Full condition is 100%. The global ceiling can reach 200%. Default field and bench limits are 100% and 200% respectively, subject to skill rules. Kits have individual ceilings.

## Changes in 2.0

- Inventory previews show before and after values by type. Stack counts, equipped status, favorites, locks and legendary markers help distinguish similar items.
- Workbench costs adjust to repair needs. Eligible vendors quote their services in caps.
- Configure wear, condition effects, malfunctions and overheating in Fusion Settings. Heat and recovery indicators have independent layouts. The optional main-hand repair shortcut starts unbound.
- Since R96, this build adds material protection, five new Papyrus queries and quieter logging. The API 3 SDK provides 24 functions and five external events.

## Requirements and upgrade

Enable Far Harbor and Nuka-World. Keep the matching F4SE, Address Library, RobCo Patcher, Fusion Framework, a compatible Fusion HUD version and their dependencies. Back up your save and matching F4SE co-save. Disable previous CSF packages, companion overlays and duplicate patches. Install CSF-R101-Installer.zip. Fusion DLLs, translations, map icons and PipboyTabs.swf are supplied separately.

Enable Condition System Framework.esp before CSF_RepairKit.esp. The optional CC patch requires active ccSBJFO4003-Grenade.esl and adds CSF_CCSBJFO4003_Grenade.esp. WRF 2.0 connects through the native preview API. Remove the old RobCo compatibility rule. Players do not need the SDK or test quest.

A recognized 1.x save can lose previous wear and overrepair on migration. Save to a new slot. Restore both previous mods and backed-up saves to roll back. The legacy MCM INI is ignored. Preserve F4SE/Plugins/ConditionSystemFramework.toml when upgrading within 2.0.

Earlier in-game checks covered selected OG 1.10.163 workflows. The two installer selections were checked offline. Reports on AE, controllers and WRF combinations are welcome. Include runtime and mod versions, save origin, item, steps, expected and actual outcome, screenshots and the matching F4SE/ConditionSystemFramework.log. Redact personal paths before sharing.
