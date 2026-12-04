#pragma once

#include <RE/Fallout.h>

#include <cstdint>
#include <cstdlib>
#include <string>

// Hooks are installed by patching the live object's vtable (read from the singleton itself), so they do
// not depend on vtable address IDs being right for this runtime.
namespace Hooks
{
	template <class F>
	F PatchVfunc(void* a_object, std::size_t a_index, F a_replacement, F a_savedOriginal)
	{
		auto* vtable = *reinterpret_cast<std::uintptr_t**>(a_object);
		const auto original = vtable[a_index];
		const auto replacement = reinterpret_cast<std::uintptr_t>(a_replacement);
		if (original == replacement) {
			// Idempotent for the same saved original. An unknown preinstalled hook is unsafe.
			if(!a_savedOriginal) std::abort();
			return a_savedOriginal;
		}
		REL::WriteSafe(&vtable[a_index], &replacement, sizeof(replacement));
		return reinterpret_cast<F>(original);
	}
}

namespace Menus
{
	struct Top
	{
		RE::IMenu*  menu{ nullptr };
		std::string name;
		Scaleform::Ptr<RE::IMenu> keepAlive;
	};

	void SetVerifiedPreviewRuntime(bool verified);
	void SubmitSlidePreview(Scaleform::GFx::Movie* movie,float fraction,float recede);
	bool BootstrapInput(const char* source);
	void Install();                 // UI frame hook + MenuCursor hooks
	Top  TopTouchMenu();            // topmost open menu that takes touch (game thread)
	bool AnyTouchMenuOpen();        // thread-safe, cheap
	bool InjectClicks();            // the top touch menu wants the finger as a mouse click (thread-safe)
	void ProcessGameplayInput();    // player input receiver, gameplay only
	void FingerDown();              // a finger touched the screen (window thread = game thread)
}

namespace Bridge
{
	void Register();  // F4SE Scaleform callback: injects TouchBoyBridge.swf into touch menus

	// Forward a gesture to the bridge inside a menu. Returns false if the menu has no bridge.
	bool Send(RE::IMenu* a_menu, const char* a_kind, float a_x, float a_y, float a_dx, float a_dy,
		float a_vx, float a_vy, float a_clientW, float a_clientH);

	// controller-style tap: -1 no bridge, 0 nothing selectable, 1 selected an entry, 2 entry already selected
	int  Tap(RE::IMenu* a_menu, float a_x, float a_y, float a_clientW, float a_clientH);
	bool TapPrompt(RE::IMenu* a_menu,float x,float y,float w,float h);
	// 3D menus: position on the menu's a_w x a_h image -> Flash stage coordinates (pass those on with size 0x0)
	bool ToStage(RE::IMenu* a_menu, float a_w, float a_h, float& a_x, float& a_y);
	// a click only the Flash movie sees (no keyboard/mouse prompt switch); a_x/a_y are within a_w x a_h
	bool FlashClick(RE::IMenu* a_menu, float a_x, float a_y, float a_w, float a_h);
}

namespace ScreenMap
{
	void BeginFrame(); // clear same-frame hit-test cache
	void BeginGesture(bool stableMap=false);
	void EndGesture();
	void ReleaseScratch();
	void SetVerifiedRuntime(bool a_supported); // set once from F4SE's load interface
	bool Is3DMenu(const std::string& a_menu);  // drawn on a 3D screen: PipboyMenu, TerminalMenu
	// an object's position on the display (0..1, top-down), using the camera of the scene it is in
	bool ProjectObject(RE::NiAVObject* a_obj, float& a_x, float& a_y);
	int LockMeshPick(RE::LockpickingMenu*,float,float,float,float,bool,bool,float&,float&,bool);
	// finger (client pixels) -> menu coordinates; false if the screen can't be found or the finger is off it
	bool Map(const std::string& a_menu, float a_fingerX, float a_fingerY, float a_clientW, float a_clientH,
		float& a_menuX, float& a_menuY, bool a_log);
}

namespace InputBlock
{
	using Receiver_t = void (*)(RE::BSInputEventReceiver*, const RE::InputEvent*);

	void Install();  // filters mouse input from gameplay (PlayerControls) when it is a finger
	// call a_fn with the queue minus its mouse events (restored afterwards); returns how many were removed
	std::uint32_t CallWithoutMouse(Receiver_t a_fn, RE::BSInputEventReceiver* a_this, const RE::InputEvent* a_queue);
}
