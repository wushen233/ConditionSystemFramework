# Third-party components

## Bundled in this repository

| Files | Component | License | Notice |
|---|---|---|---|
| `assets/branding/FusionHUD/fonts/Audiowide-Regular.ttf` | Audiowide Regular, Brian J. Bonislawsky / Astigmatic | SIL Open Font License 1.1 | `assets/branding/FusionHUD/fonts/Audiowide-OFL.txt` |

## Installed from fusionui at build time

`fusionui_install_assets` and `fusionui_install_icon_packs` copy fusionui's fonts (Roboto, Inconsolata,
Jost, Chakra Petch, Barlow, Share Tech Mono, Railway and Cabin Bold for the Fallout: London style, Font
Awesome Free), icon packs and crosshair catalog next to the DLL, with their license files. See fusionui's
`THIRD_PARTY.md`.

## Fetched at build time (not in this repository)

| Package | License |
|---|---|
| CommonLibF4 (`lib/commonlibf4` submodule) | MIT |
| spdlog, nlohmann/json, Dear ImGui, stb (through fusionui), doctest (tests only) | MIT (stb: MIT or public domain) |

F4SE and Fallout 4 are not part of this project.
