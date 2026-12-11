# Third-party notices

MidiShip Link Host is licensed under the GNU Affero General Public License v3.0 or later (see `LICENSE`).
It is built with the components below. Their licence texts are in `licenses/` (also shipped inside each
plug-in bundle under `Contents/Resources/licenses` and in the release zip).

| Component | Version | Licence | Use |
|---|---|---|---|
| [JUCE](https://juce.com) | 9.0.7 | **AGPL-3.0-only** (or commercial JUCE licence) | framework; fetched by CMake, not vendored here |
| Steinberg VST3 SDK (inside JUCE) | 3.8.0 | MIT (`licenses/VST3_SDK-MIT.txt`) | VST3 plug-in and VST3 hosting |
| Apple AudioUnitSDK (inside JUCE) | 1.1.0 | Apache-2.0 (`licenses/AudioUnitSDK-Apache-2.0.txt`) | AU plug-in wrapper |
| zlib (inside JUCE) | 1.3.2 | Zlib | |
| HarfBuzz (inside JUCE) | 15.0.0 | MIT-Modern-Variant | text shaping |
| SheenBidi (inside JUCE) | 2.9.0 | Apache-2.0 | |
| LunaSVG / PlutoVG (inside JUCE) | 3.5.0 / 1.3.2 | MIT | |
| libpng (inside JUCE) | 1.6.58 | libpng-2.0 | |
| IJG jpeglib (inside JUCE) | 10.0 | IJG ("This software is based in part on the work of the Independent JPEG Group.") | |
| libwebp (inside JUCE) | 1.6.0 | BSD-3-Clause | |
| FLAC, libogg, libvorbis, Opus, opusfile, libopusenc (inside JUCE) | see JUCE.spdx.json | BSD-3-Clause | audio codecs compiled by `juce_audio_formats` |
| GyverOLED 5x7 font (`Source/OledFont.h`) | — | MIT, © 2021 AlexGyver | OLED font data |
| REAPER VST3 extension interface (`Source/ReaperHost.cpp`) | — | declaration based on the Cockos reaper-sdk (`reaper_vst3_interfaces.h`, zlib licence, as vendored in JUCE examples) | REAPER track selection |

The exact versions and licences of everything vendored by JUCE are listed in `JUCE.spdx.json` in the JUCE source tree.

**Apple frameworks** (CoreMIDI, AudioToolbox, CoreAudio, AppKit…) are system components of macOS and are not distributed.

**JUCE licensing.** This project uses JUCE under the AGPLv3. Distributing a closed-source build requires a
commercial JUCE licence instead — see <https://juce.com/legal/juce-9-licence/>.

**Hosted plug-ins.** Link Host loads third-party AU/VST3 instruments chosen by the user at run time. Those
plug-ins are not part of this project, are not distributed with it, and remain under their own licences/EULAs.

## Trademarks
VST is a registered trademark of Steinberg Media Technologies GmbH. Cubase and Nuendo are trademarks of
Steinberg Media Technologies GmbH. Logic Pro, Audio Units, macOS and Core MIDI are trademarks of Apple Inc.
REAPER is a trademark of Cockos Incorporated. Mackie Control is a trademark of LOUD Audio, LLC.
Names of third-party synthesizers mentioned in the documentation (e.g. Zebra, Omnisphere) belong to their owners.
They are used only to describe compatibility; no endorsement is implied. The project does not use the VST logo.
