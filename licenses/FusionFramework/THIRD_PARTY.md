# Third-party components

## Bundled in this repository

| Files | Component | License | Notice |
|---|---|---|---|
| `ui/assets/fonts/Roboto-Regular.ttf`, `Roboto-Bold.ttf`, `RobotoCondensed-Regular.ttf`, `RobotoCondensed-Bold.ttf` | Roboto and Roboto Condensed, Copyright 2011 Google Inc. | Apache License 2.0 | `ui/assets/fonts/Roboto-LICENSE.txt` |
| `ui/assets/fonts/Inconsolata-Medium.ttf` | Inconsolata, Copyright 2006 The Inconsolata Project Authors | SIL Open Font License 1.1 | `ui/assets/fonts/Inconsolata-OFL.txt` |
| `ui/assets/fonts/Jost-Light.ttf`, `Jost-Medium.ttf` | Jost* 3.7, Copyright 2020 The Jost Project Authors | SIL Open Font License 1.1 | `ui/assets/fonts/Jost-OFL.txt` |
| `ui/assets/fonts/ChakraPetch-Light.ttf` | Chakra Petch 1.000, Copyright 2018 The Chakra Petch Project Authors | SIL Open Font License 1.1 | `ui/assets/fonts/ChakraPetch-OFL.txt` |
| `ui/assets/fonts/Barlow-SemiBold.ttf` | Barlow 1.408, Copyright 2017 The Barlow Project Authors | SIL Open Font License 1.1 | `ui/assets/fonts/Barlow-OFL.txt` |
| `ui/assets/fonts/ShareTechMono-Regular.ttf` | Share Tech Mono 1.003, Copyright 2012 Carrois Type Design, Ralph du Carrois; Reserved Font Name: Share | SIL Open Font License 1.1 | `ui/assets/fonts/ShareTechMono-OFL.txt` |
| `ui/assets/fonts/DejaVuSansMono.ttf` | DejaVu Sans Mono 2.35 (unmodified; the letters the monospace faces lack), Copyright 2003 Bitstream, Inc. and 2006 Tavmjong Bah; DejaVu changes are in the public domain | Bitstream Vera and Arev font licenses | `ui/assets/fonts/DejaVu-LICENSE.txt` |
| `ui/assets/fonts/BreeSerif-Regular.ttf` | Bree Serif, Copyright 2011 TypeTogether; Reserved Font Names "Bree" and "Bree Serif" | SIL Open Font License 1.1 | `ui/assets/fonts/BreeSerif-OFL.txt` |
| `ui/assets/fonts/Railway.otf` | Railway 1.000, Copyright (c) 2012 Greg Fleming, with Reserved Font Name Railway (digitised by Justin Howes, 1994) | SIL Open Font License 1.1 | `ui/assets/fonts/Railway-OFL.txt` |
| `ui/assets/fonts/Cabin-Bold.ttf` | Cabin 3.001 Bold, Copyright 2018 The Cabin Project Authors | SIL Open Font License 1.1 | `ui/assets/fonts/Cabin-OFL.txt` |
| `ui/assets/fonts/FusionUI-CJK-{SC,TC,JP}.ttf`, `FusionUI-CJK-{SC,TC,JP}-Bold.ttf` | Noto Sans SC, TC and JP, Copyright 2014-2021 Adobe (http://www.adobe.com/), with Reserved Font Name 'Source'; subsetted and renamed for the Fusion UI CJK fallbacks | SIL Open Font License 1.1 | `ui/assets/fonts/NotoSansSC-OFL.txt` (the same license text for all three) |
| `ui/assets/fonts/FusionUI-CJK-KR.otf`, `FusionUI-CJK-KR-Bold.otf` | Noto Sans KR Regular and Bold, Copyright 2014-2021 Adobe; unmodified upstream OpenType (CFF) font files | SIL Open Font License 1.1 | `ui/assets/fonts/NotoSansKR-OFL.txt` |
| `ui/assets/fonts/Font_Awesome_7_Free-Solid-900.otf`, `Font_Awesome_7_Brands-Regular-400.otf`; icon names in `assets/branding/Generator/fonts/FontAwesome-icons.txt` | Font Awesome Free 7, Fonticons, Inc. | Fonts: SIL OFL 1.1; icons: CC BY 4.0 | `ui/assets/fonts/FontAwesome-LICENSE.txt` |
| `assets/branding/Generator/fonts/Audiowide-Regular.ttf` | Audiowide Regular, Brian J. Bonislawsky / Astigmatic | SIL Open Font License 1.1 | `Audiowide-OFL.txt` beside the font |
| `ui/assets/pads/xbox/*.png` | Button Icons and Controls by Zacksly (CC BY 3.0 \| [zacksly.itch.io](https://zacksly.itch.io)), modified: "Buttons Full Solid" white 256 px art, cropped to its ink and renamed; drawn tinted | [CC BY 3.0](https://creativecommons.org/licenses/by/3.0/) | `ui/assets/pads/xbox/LICENSE.txt` |
| `ui/assets/pads/xbox/controller.png` | Xbox Series Button Icons and Controls by Zacksly, modified: "Controller Images/Outline/Outline White 4k.png" cropped to the controller and resized to 1024 px wide; the keybindings controller map | [CC BY 3.0](https://creativecommons.org/licenses/by/3.0/) | `ui/assets/pads/xbox/LICENSE.txt`, `MODIFICATIONS.txt` |
| `ui/assets/pads/playstation/controller.png` | Playstation Controller Input Icons Free by Amanz ([amanz.itch.io](https://amanz.itch.io/playstation-controller-input-icons-free)), modified: `playstation-controller-outlined.png` cropped to the controller; the keybindings controller map | CC0 | `ui/assets/pads/playstation/CONTROLLER-CREDITS.txt` |
| `ui/assets/pads/playstation/*.png` (button glyphs) | PS4 Buttons © 2020 by ArksDigital (Mikkel Julian "Arks" Petersen, Arks [@ScissorMarks](https://twitter.com/ScissorMarks), https://arks.itch.io/ps4-buttons), modified: 480 px PNGs resized to 256/480 scale, cropped to their ink and renamed; L1/R1/L2/R2 use the pack's blank variants and Options/Share the touchpad with its dots painted out (FusionUI draws the labels); `hud/` holds the White face-button variants, whose light parts FusionUI tints with the HUD colour at runtime | [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) | `ui/assets/pads/playstation/LICENSE.txt`, `README.txt` |

PlayStation is a registered trademark of Sony Interactive Entertainment. Brand icons in Font Awesome Brands are trademarks of their respective owners. The license files
are installed next to the fonts by `fusionui_install_assets`.

Game-style font provenance (unmodified upstream static TrueType files):

- Jost Light and Medium: [indestructible-type/Jost, revision 35f141c970538f1ed0f235789c19156b3ce2a762](https://github.com/indestructible-type/Jost/tree/35f141c970538f1ed0f235789c19156b3ce2a762/fonts/ttf).
  Upstream filenames `Jost-300-Light.ttf` and `Jost-500-Medium.ttf` are shortened locally; internal font names remain unchanged. The OFL comes from the same revision.
- Chakra Petch Light: [google/fonts, revision e7db6ca603fd4862010383ff17ffd6cc4ffac1c0](https://github.com/google/fonts/tree/e7db6ca603fd4862010383ff17ffd6cc4ffac1c0/ofl/chakrapetch).
- Barlow SemiBold: [google/fonts, same revision](https://github.com/google/fonts/tree/e7db6ca603fd4862010383ff17ffd6cc4ffac1c0/ofl/barlow).
- Share Tech Mono Regular: [google/fonts, same revision](https://github.com/google/fonts/tree/e7db6ca603fd4862010383ff17ffd6cc4ffac1c0/ofl/sharetechmono).
- Bree Serif Regular (FO76 perk-card text, standing in for Chowderhead): [google/fonts, revision 7e3be94aca03febf473611cd5eb99a526086e3c4](https://github.com/google/fonts/tree/7e3be94aca03febf473611cd5eb99a526086e3c4/ofl/breeserif).
- Railway Regular (the london style's text, standing in for Fallout: London's Johnston face): [Font Squirrel's Railway download](https://www.fontsquirrel.com/fonts/railway),
  an OpenType (CFF) file kept unchanged; its OFL is the download's `SIL Open Font License.txt`. The font's own name table still
  carries Justin Howes' 1994 "all rights reserved" line; Greg Fleming, his partner, released it under the OFL.
- Cabin Bold (the london style's bold, Railway having none): [impallari/Cabin, revision 70efa8c3179359cc50b01ca184fec8a694156140](https://github.com/impallari/Cabin/tree/70efa8c3179359cc50b01ca184fec8a694156140/fonts/TTF),
  with the OFL from the same revision.

Each Google Fonts OFL is copied from its font's directory at that revision. These open fonts
approximate the games' typography; no proprietary game fonts are bundled.

Fusion UI CJK SC, TC and JP are subsets of the Noto Sans SC, TC and JP variable fonts from
[google/fonts, revision 38f49ace70adb7c6cfa5953562eba3fd59a01cb7](https://github.com/google/fonts/tree/38f49ace70adb7c6cfa5953562eba3fd59a01cb7/ofl)
(`notosanssc`, `notosanstc`, `notosansjp`), instanced at weights 400 and 700. Each keeps GB2312, Big5 level 1 or
JIS X 0208 respectively plus every character of its UI translation table, built by
`tools/localization/subset_ui_font.py`; the source fonts are not bundled.

MinHook (`vendor/minhook` in the public tree; the framework's shared detours) keeps its own BSD 2-Clause license,
`vendor/minhook/LICENSE.txt`.

## Fetched at build time (not in this repository)

xmake downloads these from xmake-repo; their licenses apply to the built binaries.

| Package | License |
|---|---|
| Dear ImGui 1.92.7 (`imgui`, DX11 backend) | MIT |
| nlohmann/json (`nlohmann_json`) | MIT |
| stb (`stb`, image loading) | MIT or public domain |
| toml11 v4.4.0 (`toml11`, config) | MIT |
| doctest (`doctest`, tests only) | MIT |
| zlib (`zlib`, icon tests only) | zlib |

The SDK zip for plugin authors carries the headers of Dear ImGui, nlohmann/json and toml11 in `third_party/`, each with its license.

## Supplied by the consuming project

fusionui does not include CommonLibF4 (GPL-3.0) or spdlog (MIT); the plugin that uses fusionui provides them.
F4SE and Fallout 4 are not part of this project.

Fusion UI CJK KR uses the original Noto Sans KR Regular and Bold from
[notofonts/noto-cjk, revision 165c01b46ea533872e002e0785ff17e44f6d97d8](https://github.com/notofonts/noto-cjk/tree/165c01b46ea533872e002e0785ff17e44f6d97d8/Sans/SubsetOTF/KR).
The local filenames are changed; the font binaries and internal font names are unchanged.
The OFL license is copied from the same revision.
