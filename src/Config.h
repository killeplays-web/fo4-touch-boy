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
		struct ScreenTune
		{
			float menuW, menuH;  // menu size in its own coordinates
			float scaleX{ 1 }, scaleY{ 1 }, offsetX{ 0 }, offsetY{ 0 };  // fine tuning of the mapping
		};
		ScreenTune            pipboy{ 876, 700 };     // vanilla PipboyMenu.swf
		ScreenTune            terminal{ 826, 700 };   // vanilla TerminalMenu.swf
		bool                  injectClicks{ true };   // press the game's mouse button for a finger in menus (Desktop Mode)
		bool                  menuClicksAreTouch{ true }; // in touch menus every left click is a finger (Gaming Mode)
		bool                  nudgeCursor{ true };    // 1 px nudge so the game runs its cursor update
		bool                  lockpickTouch{ true };  // drag the pin, rotate the lock, each finger on its own
		float                 lockRadius{ 0.30f };    // lock touch area, fraction of screen height from its centre
		float                 pinHitDeg{ 22.0f };     // how close (deg around the lock) a touch must be to grab the pin
		float                 lockTurnDeg{ 15.0f };   // clockwise rotation of a lock finger that starts the turn
		bool                  terminalTwoFingerBack{ true };  // second finger in a terminal = back (Tab)
		bool                  swallowPointer{ true }; // stop Windows' duplicate click promoted from WM_POINTER
		bool                  logInput{ true };       // verbose input diagnostics (first builds)
		std::set<std::string> menus;                  // menus that take touch
	};

	const Settings& Get();
	void            Load();
	bool            IsTouchMenu(std::string_view a_menu);
}
