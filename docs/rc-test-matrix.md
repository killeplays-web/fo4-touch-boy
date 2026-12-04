# FO4 Touch Boy 1.0 RC.1 qualification

Runtime 1.11.240 / F4SE 0.7.9. Install matching DLL, RD helper, SWF and INI from one successful CI artifact; backup previous version. Keep MAKO and the 45 FPS cap unchanged. Use default bUseSnapshots=0 and existing bLogInput=1 for initial tests; repeat performance checks with logging disabled.

| Case | Expected | Result |
|---|---|---|
| 20 open/close cycles with taps, held contacts and controller movement | No stuck input, synthetic button release, no persistent preview scale | Not tested |
| NEW ↔ Weapons; extra modded subtabs; empty header edge; rapid reversals | One intended transition; no blank page | Not tested |
| INV ↔ DATA, including Workshops/Quests | Correct native transition, no animation at compatibility boundary | Not tested |
| STAT avatar, weapon, armor icons; NEW selected before leaving INV | Perk chart / Weapons / Apparel respectively; no accidental NEW selection | Not tested |
| Main header upper padding; drag from shortcut and release outside | Correct tap, no drag activation | Not tested |
| Scroll, pinch map, parallel swipe, fast travel modal, inspect, barter, quantity, perk chart, terminals | Existing controls function; no cross-ownership | Not tested |
| Interrupt slide with modal, controller, new touch, exit; equip items mid-slide | Original page transform/preview scale restored when still owned | Not tested |
| 10-minute repeated navigation and ordinary gameplay | Compare real FPS/frame times and memory before/after, no sustained growth | Not tested |

Report Touch Boy log, game runtime, exact artifact and reproduction. For performance, use actual real-frame measurements rather than MAKO output rate. If any critical test fails, hold stable release. No claim of true alpha fading, frame-generation artifact elimination or fully seamless neighbor rendering. 

RC.2 additional loading test: rotate, lift, tap distant positions without dragging, then drag again. Model must not jump/recenter on contact; compare against normal native idle rotation. Test mouse-promoted and native pointer paths, pinch and physical controller. Not tested.

RC.3: cold launch, tap Continue/Load/Settings and a real confirmation, back to title; verify physical controller; lockpick immediately after opening, drag pin from upper sector, rotate lock from side, use two fingers, release and exit. Verify lockpick disabled uses native controls. Not tested.

RC.4: controller-style lockpick, observe actual pin and lock response while dragging. Verify logs `lockpick: XInput delivered` and `lockpick: native pad` desired vs actual angles, release and physical controller. Confirm no virtual axes after close. Native exact angle mapping and torque semantics unverified until Deck test.

RC.5: cold boot, check input bootstrap MainMenu movie and main native movie tap sent=true. Tap title choices and confirmation; slow pin drag both ways, hold still, release/regrab, center right drag or clockwise turn; verify actual angles and no input after close. Not tested in game.

RC.6: touch empty space (no motion); grab visible pin at tip and lower shaft, drag radially (no rotation), angularly (same grip), across center (no jump), lift and regrab; touch lock body, rotate clockwise then back and lift; test two fingers. Actual shaft corridor calibration and native lock-angle following remain unverified.

RC.7: pin at zero, grab and move right/left slowly and quickly, hold still, regrab visible pin on either side. Verify `lockpick: direct pose` target/after equal and screenAfter mirrored from native. Verify no synthetic LX/LY; clockwise lock rotation with valid pin, reverse and release, native damage and unlock intact. Runtime visual follow unverified.

RC.8: confirm title and PauseMenu window contact, native contact and native movie tap logs; verify clicks activate the visible control. Regrab lock pin near tip at 5–8 degree offset; drag across pivot without jumps, try native lock turn. Open Pip-Boy on inventory and enter INV from STAT/DATA with NEW selected; check initial fade and late changes, touch/modal cancellation, no lingering alpha. Not tested.
