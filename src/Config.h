#pragma once

#include <set>
#include <string>
#include <string_view>

#include "Gestures.h"

namespace Config
{
	enum class CursorMode : int
	{
		kOff = 0,       // leave the game's cursor alone (diagnostics only)
		kForceOS = 1,   // ask the game to use the OS cursor position (MenuCursor::forceOSCursorPos)
		kOverride = 2   // write the finger position into MenuCursor every frame
	};

	enum class GameplayMouse : int
	{
		kAllow = 0,      // touches reach gameplay (fires weapon, turns camera)
		kBlockTouch = 1, // block mouse input that looks like a finger
		kBlockAll = 2    // block all mouse input outside supported menus
	};

	struct Settings
	{
		bool                  enabled{ true };
		CursorMode            cursorMode{ CursorMode::kOverride };
		GameplayMouse         gameplayMouse{ GameplayMouse::kBlockTouch };
		float                 touchJumpPx{ 48.0f };   // cursor jump that marks a new finger
		std::uint32_t         touchHoldMs{ 250 };     // keep blocking this long after a finger lifts
		Gestures::Settings    gestures{};
		float                 flingFriction{ 4.0f };  // momentum decay per second
		bool                  pipboyCursor{ true };   // map the finger onto the 3D Pip-Boy screen
		float                 pipboyMenuW{ 876 };     // Pip-Boy menu size (vanilla PipboyMenu.swf)
		float                 pipboyMenuH{ 700 };
		float                 pipboyScaleX{ 1 };      // fine tuning of the Pip-Boy mapping
		float                 pipboyScaleY{ 1 };
		float                 pipboyOffsetX{ 0 };
		float                 pipboyOffsetY{ 0 };
		bool                  injectClicks{ true };   // press the game's mouse button for a finger in menus
		bool                  lockpickTouch{ true };  // finger aims the pick, hold to turn the lock
		bool                  swallowPointer{ true }; // stop Windows' duplicate click promoted from WM_POINTER
		bool                  logInput{ true };       // verbose input diagnostics (first builds)
		std::set<std::string> menus;                  // menus that take touch
	};

	const Settings& Get();
	void            Load();
	bool            IsTouchMenu(std::string_view a_menu);
}
