# CSF 2.0.0 R101 third-party notices

CSF-authored material is licensed under GPL-3.0-only. See LICENSE and the source archive's CONTRIBUTING.md. Each dependency retains its own terms. Supply the matching CSF source and native dependency source archives alongside the installer.

## Plugin dependencies

- [CommonLibF4](https://github.com/Dear-Modding-FO4/commonlibf4) at 55a0e7b975fa1a9f6639dba690c7f5e3f118bba9 uses GPL-3.0-or-later with the Modding Exception and GPL-3.0 Linking Exception (with Corresponding Source). The commonlib-shared revision is 5408d22adf937cc00e0ccd4bdeef66021172884d. See licenses/commonlibf4 and licenses/commonlib-shared for both license and exception texts. The original MIT attribution is in licenses/native/commonlibf4/MIT. The DearModdingUI-API headers at acabd633c9d3b9c774247c635b6fe2a22f9807ea carry GPL v3.
- [Fusion Framework](https://github.com/Bryant-21/fusion-framework-fo4) and [Fusion HUD](https://github.com/Bryant-21/fusion-hud-fo4) by Bryant-21 and contributors are GPL-3.0-or-later. CSF uses their headers and compiles the Framework consumer files Require.cpp and Task.cpp. See licenses/FusionFramework and licenses/fusion-hud-fo4 for upstream license texts, attribution and asset credits. Those upstream inventories describe the original projects. For CSF's CommonLibF4 build, the pinned license and exceptions above apply.
- The installer contains no Fusion runtime, translation tables for Fusion itself, map textures, fonts or PipboyTabs.swf. Game content and the original Fusion installations are separate prerequisites.
- Xbyak retains its copyright and license in licenses/native/Xbyak/COPYRIGHT. The Open Animation Replacer F4 API and condition headers carry their authors' redistribution instructions in src/OAR. The runtime is obtained separately.

## Native library notices

Directory names under licenses/native identify the package versions. The native source archive includes the selected code and records source revisions or package checksums. The compiler, Windows SDK, F4SE and the game are obtained separately.

| Library | Notice |
| --- | --- |
| Dear ImGui 1.92.7 | MIT, headers for the Fusion integration |
| nlohmann/json 3.12.0 | MIT |
| toml11 4.4.0 | MIT |
| spdlog 1.16.0 | MIT, built with std_format enabled |
| Microsoft Detours 2023.6.8 | MIT |
| MinHook 1.3.4 | BSD terms, including the bundled HDE notices |
| TinyXML-2 11.0.0 | zlib-style license |
