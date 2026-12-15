# Condition System Framework 2.0.0 · R101

[功能介绍](Overview.md) · [更新日志](Changes.md) · [兼容性和安装](Compatibility.md) · [反馈模板](Feedback.md) · [English](English.md)

## Source layout

The native plugin lives in src. The CSF panel source is in as3/PipboyJury. Fusion HUD integration is under review. This package excludes the movie and patch tools. Papyrus API 3 is declared in papyrus/Source/User/ConditionFramework.psc. See [API reference](docs/Papyrus-API.md) and [中文 SDK 指南](docs/SDK-CN.md). Examples include a standalone listener and an integration script. Runtime configuration and translation sources follow the paths in the Core and CCSBJFO4003 directories.

The snapshot contains the working sources used after the R96 checkpoint, including the protection, API 3 and logging changes. It omits compiled game files, private project history, author workspaces and test saves.

## Native build

Use Windows x64, Visual Studio 2022 C++ and xmake 3 or later with the included package lock. The local R101 build used MSVC 14.44.35207 and Windows SDK 10.0.26100.0. The exported xmake entry replaces private workspace discovery with explicit dependency paths. Use absolute paths. Build in a clean shell with XSE_FO4_GAME_PATH and XSE_FO4_MODS_PATH unset.

1. Obtain the dependency sources listed in THIRD_PARTY_NOTICES.md. Set COMMONLIBF4_DIR to its commonlibf4 folder, FUSIONFRAMEWORK_DIR to its FusionFramework folder and FUSIONHUD_DIR to its FusionHUD folder. Initialize both CommonLibF4 submodules.
2. Supply the matching x64 FusionFramework.lib import library. Set FUSIONFRAMEWORK_LIBDIR to its containing folder. For this candidate, the Framework consumer code matches upstream 2b60d5f6f18f7918dec79501c38aa3242e1ba296. HUD headers include the ABI update from [HUD pull request 15](https://github.com/Bryant-21/fusion-hud-fo4/pull/15). Check the author's release before selecting a runtime.
3. Set FO4_BUILD_NO_PROJECT_STAGE=1. Set CSF_RELEASE_ROOT to the absolute parent of the source and dependency folders to trim local paths. In the source root run `xmake f -p windows -a x64 -m releasedbg` then `xmake build -j 2 ConditionSystemFramework`. The optional ConditionRegression target builds the regression executable. Xmake resolves other packages using the package lock.

## Scripts

Compile ConditionFramework.psc with the Fallout 4 Papyrus compiler and game imports. The examples also need F4SE script declarations. Keep the DLL and PEX together. See [third-party notices](THIRD_PARTY_NOTICES.md).
