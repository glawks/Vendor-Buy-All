# Vendor Buy All

Buy ammunition for all your owned weapons in one action at the Gadgetron vendor in **Ratchet & Clank (2002)** or the Megacorp vendor in **Ratchet & Clank 2: Going Commando**. No need to refill each weapon separately.

**[Download the latest release](https://github.com/glawks/Vendor-Buy-All/releases/latest)** · **[Report a problem](https://github.com/glawks/Vendor-Buy-All/issues)**

## Features

- **All Ammo vendor item:** like *Up Your Arsenal*, the vendor has an **All Ammo** item at the start of its list and opens with the cursor already on it. Press the normal buy button once to refill everything.
- **Button prompt (optional):** prefer the earlier style? Set **Buy All style** to the button prompt and press the control mapped to **Square** (PlayStation) / **X** (Xbox) anywhere in the vendor's main weapon list.
- **Normal shop prices:** refill each eligible, owned weapon using the vendor's current ammo prices. If you're short on bolts, the mod buys as much as you can afford in vendor-list order.
- **Safe purchases:** skip unowned weapons, full ammo, weapon/upgrade purchases and stock the vendor does not sell. Normal individual purchases remain available; Buy All is disabled inside purchase-confirmation dialogs.
- **Purchase feedback:** the vendor's own success or rejection sound, plus a HUD quote, full-ammo notice, insufficient-bolts status or brief confirmation.
- **Android support:** contextual Square action using OpenRAC's touch controls.

## Supported games and platforms

| Game | Supported disc versions |
| --- | --- |
| Ratchet & Clank | PAL, NTSC-U |
| Ratchet & Clank 2: Going Commando | NTSC-U v1.01, PAL, NTSC-U v2.00 |

The release includes native builds for **Windows x64, Linux x64/ARM64, macOS Intel/Apple Silicon and Android ARM64**. This version requires **OpenRAC mod API 1.42 or later**.

## Installation

1. If you installed the older **RAC2 Buy All Ammo** mod (`rac2-buy-all-ammo`), remove or disable it first. This release has a new mod ID, `vendor-buy-all`; running both can cause duplicate controls.
2. In the **OpenRAC Launcher → Mods**, choose **Add from a link** and enter:

   `https://github.com/glawks/Vendor-Buy-All`

3. Enable **Vendor Buy All** and start your supported game. Mod settings take effect on the next game start.

You can also [download the combined ZIP from GitHub Releases](https://github.com/glawks/Vendor-Buy-All/releases/latest), the combined release archive, and install it manually through the launcher. Individual platform ZIPs and `SHA256SUMS` are also available. The SDK-validated release packages include this README and the MIT licence.

## The All Ammo item

The item shows the total price of refilling every owned weapon the vendor has ammo for. There is no confirmation dialog: one press buys. If you cannot afford everything, it shows and buys the part you can afford; if everything is full, it says so and the purchase is refused. Move the cursor off it to shop as usual.

The mod uses the button prompt instead when the vendor's list has no room for another item, or when the running OpenRAC build lacks a function the item needs.

## Button prompt: HUD and controls

This section applies when **Buy All style** is set to the button prompt.

**Ratchet & Clank (RAC1):** the Buy All prompt now uses OpenRAC's menu-overlay API, drawing a dark translucent panel with a compact live quote between the Buy and Exit monitors, above the weapon carousel. The `OPENRAC_UI_SQUARE` token displays the **native Square icon on PlayStation**, **X on Xbox**, or **the currently bound keyboard key**, automatically, without a manual controller-label setting.

The panel shows the purchase cost, partial-refill quote, ammo-full status or insufficient bolts. After purchasing, it displays `AMMO BOUGHT FOR 200 BOLTS` (with the actual price) without a button icon. It disappears when you leave the vendor or enter a normal purchase dialog.

**Going Commando (RAC2):** the vendor prompt now uses procedural bevelled borders, native translucent fill and native vendor text with device-aware glyphs. Purchase logic is unchanged. The original native drawing path is retained if overlay initialization fails. The RAC2 panel is fixed below the native Buy control. **Show vendor ammo HUD** controls prompt visibility in both games; Buy All remains functional when the prompt is hidden.

**Do not install it beside the upstream `ammo-max` mod**, which already includes Buy All. Disable the upstream copy when using this standalone mod to avoid duplicated purchases and HUD prompts.

## Release notes — 0.3.0 (in development)

- Added the All Ammo vendor item in both games. The vendor opens on it, so refilling every weapon is one press of the buy button.
- Added the **Buy All style** setting. The previous Square / X prompt is still available there.
- The item has been checked in simulated vendors for all five discs, not yet in the games themselves.

## Release notes — 0.2.4

- Restored RAC2 NTSC-U v2.00 support. The Buy All prompt on this disc needs OpenRAC 1.2.0 or later, which fixes the vendor draw hook.

## Release notes — 0.2.3

- Fixed RAC2 PAL vendor detection, purchase sounds, and Buy All panel alignment.
- Temporarily removed RAC2 NTSC-U v2.00 support while the vendor draw hook is investigated.

## Release notes — 0.2.2

- RAC1: menu overlay with a translucent panel, device-aware button token, live quote and purchase confirmation.
- RAC2: native-style bevelled vector borders, dark translucent native fill, original game font and device-aware button glyphs, and colour-coded purchase feedback. Fixed placement below the native Buy control.
- One shared HUD visibility setting, enabled by default; ammo purchasing remains available when hidden.
- Removed obsolete manual controller labels and RAC2 placement options.
- Updated to checksum-pinned SDK 1.42.0.
- Retained existing purchase logic, native sounds, supported discs and Android touch controls.
- Six-platform CI packaging with checksum and release provenance validation.

## Stable release notes — 0.2.1

- First combined release line for RAC1 and RAC2 (`0.2.0` introduced RAC1 support).
- Updated release documentation and added the complete **MIT licence** to the packaged archives.
- Added CI checks for README/licence inclusion in both platform builds and the combined release archive.
- No changes to ammo-purchase mechanics, sounds or HUD placement since 0.2.0.

### Verification

All six platform builds are checked by GitHub Actions. Automated tests cover the purchase planner, PAL/NTSC RAC1 adapters, one purchase per press, prices and partial purchases, vendor/dialog exclusions, success/rejection sound IDs, HUD cleanup and keyboard/controller text changes.

The main RAC1 and RAC2 purchase paths and vendor sounds were tested in-game during development. The redesigned RAC2 panel has been visually tested by the maintainer. The RAC1 overlay and PDA pricing path have automated coverage; not every disc, controller and platform combination has been gameplay-tested.

## Development

The `main` branch is the stable release branch. The `dev` branch provides test artifacts under GitHub Actions and does not publish releases. A successful main build with a new stable version creates a matching tag and dispatches a tag-ref workflow that builds, attests and publishes the release.

To build locally, install Python 3, CMake 3.20+, Ninja and a C++17 compiler:

```bash
python tools/fetch_sdk.py
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

The project pins the SDK 1.42.0 release ZIP and its SHA-256 in `sdk.lock`. Use `-DOPENRAC_SDK=/path/to/sdk` to build against a local SDK. The common purchase planner lives in `src/purchase_plan.hpp`; the RAC1/RAC2 adapters use SDK memory/functions and native sound callbacks. RAC1 uses `on_overlay_phases` to draw over the vendor menu; RAC2 uses the overlay image-quad API for borders and the original vendor draw hook for the fill and native text, with the original rectangle as an initialization fallback.

## Licence

MIT — see [LICENSE](LICENSE). OpenRAC and its mod SDK have their own licences. No game-disc assets are distributed.
