# PipboyTabs / Recently Acquired Instant compatibility

One setting in FO4TouchBoy.ini:

```ini
[Pipboy]
bPipboyTabsCompatibility=1
```

Enabled by default; restart after changing. Set to 0 for direct vanilla page/tab calls.

Verified against the supplied NewInventoryTabBridge.swf (compressed SWF v15, ActionScript ABC), not an assumption that NEW is a normal TabNames entry:
- onNativeMenuInput(String, Boolean, Boolean) forwards to handleMenuInput. Left/StrafeLeft and Right/StrafeRight are captured at the virtual NEW edge on press, acted upon on release.
- newSlot(0) returns AlphaHolder.LeftOne; isNewTabIndex recognizes uint.MAX_VALUE as well as its NEW_TAB_INDEX constant.
- onTabClick is registered on the stage in capture phase with priority 100. It reads event.params, opens virtual NEW, or converts the clicked native index to a destination when leaving NEW. It can stop propagation.
- Accordingly, normal header taps emit the real bubbling Shared.CustomEvent Pipboy_Header::TabClicked (uint index, including uint(-1)), or PageClicked for main pages. No extra direct TryToSetTab call after dispatch.
- Horizontal subtab swipes use D-pad Left/Right pulses; main page swipes use LT/RT pulses, honoring native press/release interception. No pre-clamping against the native tab array in this mode.
- Fallback for custom visible NEW controls uses their own registered click handler. Other input ownership rules are retained.

PipboyTabs.dll supplied by user exposes strings for Data\\PBT\\*.ini, TabType, TabName, PageNumberToInsert, and its registerTab loader. The actual PipboyTabs.swf and registration INIs were not supplied, so arbitrary registered tab layouts are not proven compatible. This change uses the native navigation paths instead of assumptions about tab counts.

The supplied TouchBoyBridge.swf is older than 0.6.1 (contains tradePreviewHit). Install the rebuilt DLL and bridge together; editing the INI alone cannot add the new behavior to an old binary. No modifications to PipboyTabs.dll or NewInventoryTabBridge.swf required.

Runtime test: tap NEW from WEAPONS, swipe right from NEW, swipe left from WEAPONS, tap later visible subtabs, two-finger main navigation away and back, verify recently acquired list contents and quantity/notes/map ownership.
