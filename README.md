# FO4 Touch Boy

Steam Deck-first touchscreen support for Fallout 4 1.11.240 / F4SE 0.7.9.

**Status: 0.9.0-alpha.1 — development pre-release, not stable.** See [0.9 notes](docs/v0.9.0.md), [0.8 notes](docs/v0.8.0.md) and [0.7 notes](docs/v0.7.0.md).

## Requirements and installation

- Fallout 4 1.11.240, F4SE 0.7.9 and Address Library for F4SE Plugins.
- Optional CommonLibF4RD Runtime Database at `Data/F4SE/Plugins/f4rd-runtime.bin` (not bundled).

Install the versioned ZIP from a successful Actions build or published release. It contains F4SE/Plugins/FO4TouchBoy.dll and its INI, Interface/TouchBoyBridge.swf, and the optional isolated F4SE/Plugins/FO4TouchBoy/FO4TouchBoyRD.dll resolver. Keep DLL and SWF from the same build. Merge customized INI settings.

## Gestures (controller style)

| Where | Gesture | Intended result |
|---|---|---|
| Gameplay | Tap / hold | Pip-Boy / flashlight by default |
| Gameplay | Drag | No action; promoted mouse input suppressed |
| Pip-Boy | One / two finger horizontal swipe | Subtab / main page, including over preview or outside projected screen |
| Pip-Boy | Up from bottom 4%, travel 33% of screen height | Close on release |
| Inventory | Tap selected item preview | Inspect |
| Lists | Tap / drag / flick | Select, activate on second tap, scroll, bounded fling |
| Radio | Tap station | Tune or toggle off |
| Barter/container | Tap preview | Quantity confirmation first, valid pending trade second, otherwise Inspect |
| Map | Tap new location | Select and center after double-tap window |
| Map | Double tap | Custom marker, even on highlighted location |
| Map | Drag / pinch / parallel two-finger swipe | Pan / zoom / main page |
| Inspect | Drag / pinch | Native rotation / zoom |
| Inspect | Tap left, top or right edge | Back |
| Terminal | Tap / second finger | Select or activate / Back |
| Lockpicking | Drag pin, rotate lock | Independent fingers |
| Main/Pause/Favorites/perks | Tap native controls | Intended native navigation; gameplay verification pending |

Map centering is interruptible. Fast travel remains on the explicit native control. Modal confirmations take precedence. No new VATS features.

## Configuration

[General]: bGameplayTouch is the master switch. sGameplayTap=Pipboy and sGameplayHold=Flashlight are named bindings. None disables one action; Legacy or missing keys retain legacy defaults. bSwapGameplayTapHold swaps resolved actions. Semantic actions follow ControlMap, raw buttons follow physical assignments. Fire is explicit opt-in, invalid names do nothing. Old iGameplayMouse is ignored.

[Lockpick] owns bLockFollowsFinger and fLockOpenAngle. Direct scene rotation is disabled to preserve the vanilla pivot. Native inventory preview scaling remains experimental and opt-in.

## Testing and known limits

Enable [Debug] bLogInput=1 for bug reports and bScreenDiagnostics=1 for projection issues. Both default off. Log: Documents/My Games/Fallout4/F4SE/FO4TouchBoy.log, inside the Steam Deck Proton prefix steamapps/compatdata/377160/pfx/drive_c/users/steamuser/.

Latest confirmed full baseline: [46848325583](https://github.com/killeplays-web/fo4-touch-boy/actions/runs/46848325583), commit 3ee9854. Later cumulative changes need build and in-game verification. Main/pause startup, gameplay remaps, map arbitration, crafting, barter and Inspect still require testing. NEW/PipboyTabs prioritized; universal DEF_UI/FallUI compatibility is not established. No bespoke workshop placement or MCM expansion.

## Build

GitHub Actions compiles Flash with Apache Flex, runs C++ gesture tests, builds pinned CommonLibF4 and smoke-tests the isolated RD resolver. Canonical version is src/Version.h; native F4SE metadata uses the numeric core (0.9.0), while log and ZIP retain the alpha suffix. RD manifest and release tags are checked against the canonical version. Alpha tags publish pre-releases.
