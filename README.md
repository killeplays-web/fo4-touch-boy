# FO4 Touch Boy

Touchscreen support for Fallout 4 menus, built for the Steam Deck. Supported menus include the Pip-Boy,
terminals, barter, containers, notes and books, dialogue, message boxes and lockpicking.
During normal gameplay the mod does nothing except keep finger taps from firing your weapon or turning the
camera.

**Status: 0.5.0 framework-integration test candidate for Fallout 4 1.11.240 / F4SE 0.7.9.** Includes optional isolated CommonLibF4RD picker resolution; retains tested libxse menu ABI. See docs/v0.5.0.md.

## Requirements

- Fallout 4 1.11.240
- F4SE 0.7.9
- Address Library for F4SE Plugins
- Optional: CommonLibF4RD Runtime Database at `Data/F4SE/Plugins/f4rd-runtime.bin` (not bundled)

## Install

Download `FO4TouchBoy.zip` from the latest workflow run (Actions → Build FO4 Touch Boy → artifact), or
from a release. Install it with your mod manager. It contains:

- `F4SE/Plugins/FO4TouchBoy.dll`
- `F4SE/Plugins/FO4TouchBoy.ini`
- `Interface/TouchBoyBridge.swf`
- `F4SE/Plugins/FO4TouchBoy/FO4TouchBoyRD.dll` (optional resolver helper, not a standalone F4SE plugin)

Log: `Documents/My Games/Fallout4/F4SE/FO4TouchBoy.log`. On the Deck it is inside the Proton prefix:
`steamapps/compatdata/377160/pfx/drive_c/users/steamuser/Documents/My Games/Fallout4/F4SE/`.

## Gestures (controller style, the default)

The game stays in controller mode, so its button prompts never switch to keyboard and mouse.

| Where | Gesture | Result |
|---|---|---|
| Lists (barter, containers, Pip-Boy, terminals) | Tap an entry | Selects it; tap it again to activate (A) |
| Lists | Drag up or down | Scroll the list under the finger |
| Barter and containers | Drag on the left or right half | Scroll that side's list, even if the finger is beside it |
| Lists | Flick | Momentum scrolling. Touching the list again stops it without clicking |
| Hacking | Tap a word | Guess it |
| Buttons, anything that isn't a list entry | Tap | Clicked inside the menu |
| Pip-Boy | Swipe left/right on the top strip | Previous/next page (LB/RB) |
| Pip-Boy, other menus | Swipe left/right | Previous/next tab (D-pad left/right) |
| Terminals | Second finger tap | Back (B) |
| Lockpicking | Touch the bobby pin and drag | The pin points at your finger |
| Lockpicking | Touch the lock and rotate clockwise | The lock turns with your finger (up to what the pin allows); rotate back and it follows |
| Gameplay | Anything | Ignored: no firing, no camera turn |

Each lockpicking finger works on its own, so you can hold the pin and turn the lock at the same time.

`iInputStyle=0` in the ini switches to mouse style: the cursor goes under your finger and clicks, like a mouse.

## How it works

The DLL (`src/`) reads the finger's absolute position from the game window's messages. On the Deck,
Proton delivers a touch as a mouse jump plus a left click. The game itself moves its menu cursor with
relative mouse motion, which is why touch normally feels wrong; while a finger is down the plugin
discards that motion and puts the cursor under the finger. Touches become gestures (`src/Gestures.h`,
unit-tested) and are sent to the Flash bridge.

The bridge (`bridge/TouchBoyBridge.as`) is loaded into each touch menu at runtime. It finds the scrollable
list or text under the finger by looking at what is on screen, not at fixed instance names. That is why it
works the same with vanilla menus, DEF_UI, PipboyTabs content tabs (Challenges, Affinity, etc.) and
Recently Acquired's NEW tab, which reuses the stock inventory list. Lists it doesn't recognize get
mouse-wheel events.

## Testing the diagnostic build

Play with `bLogInput=1`, then send the log. Things to try, in order:

1. In gameplay, tap the screen and drag on it. Nothing should fire or turn.
2. Open a container and tap an item. Check whether the click lands on the item you touched.
3. Drag each list in a container and in barter. Also drag beside each list on the same half of the screen.
4. Flick a long list, then touch it to stop.
5. Use a terminal (tap entries, scroll long text) and read a note.
6. Open the Pip-Boy inventory, including the NEW tab. Drag the list, then tap the top tabs, the sub-tabs
   and a few entries, including the first and last visible ones.

## Known limits

- **Pip-Boy and terminal taps** use the game's own projection of the screen mesh, so FOV, power armor and
  terminal models should be handled, but the exact screen edges are estimated. Fine tuning is in `[Pipboy]`
  and `[Terminal]` in the ini.
- **Map zoom, tab swipes**: planned. Map panning should work by dragging (it is the game's own mouse drag).
- Two fingers are only used for lockpicking (pin and lock at once) and terminal back. Whether a second finger reaches the game can depend on Desktop vs
  Gaming Mode; the log shows `[second finger]` when it does.

## Build

GitHub Actions builds the bridge with the Apache Flex SDK, runs the gesture tests and builds the plugin
with xmake and CommonLibF4. Push a `v*` tag to publish a release.
