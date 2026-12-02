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

	enum class InputStyle : int
	{
		kMouse = 0,      // touch is a mouse: cursor under the finger, mouse clicks (prompts switch to keyboard/mouse)
		kController = 1  // touch drives the controller UI: select under the finger, pad buttons, Flash-only clicks
	};

	struct Settings
	{
		bool                  enabled{ true };
		InputStyle            inputStyle{ InputStyle::kController };
		bool                  tapSelectsFirst{ true };  // controller style: first tap selects, tap again activates
		bool                  lockFollowsFinger{ true }; // the lock's angle follows a rotating finger (not just on/off)
		float                 lockOpenAngle{ 90.0f };    // lock angle when fully turned (open)
		CursorMode            cursorMode{ CursorMode::kOverride };
		GameplayMouse         gameplayMouse{ GameplayMouse::kBlockTouch };
		int gameplayTap{1}; // 0 none, 1 Pip-Boy tap, 2 Pip-Boy hold (light)
		int gameplayHold{2};
		bool gameplaySwap{false};
		bool hideMapCursor{true};
		float                 touchJumpPx{ 48.0f };   // cursor jump that marks a new finger
		std::uint32_t         touchHoldMs{ 250 };     // keep blocking this long after a finger lifts
		Gestures::Settings    gestures{};
		float                 flingFriction{ 16.0f };  // momentum decay per second
		bool                  pipboyCursor{ true };   // map the finger onto the 3D Pip-Boy screen
		struct ScreenTune
		{
			float menuW, menuH;  // menu size in its own coordinates
			float scaleX{ 1 }, scaleY{ 1 }, offsetX{ 0 }, offsetY{ 0 };  // fine tuning of the mapping
		};
		ScreenTune            pipboy{ 876, 700 };  // no guessed vertical offset
		ScreenTune            terminal{ 826, 700 };   // vanilla TerminalMenu.swf
		bool                  injectClicks{ true };   // press the game's mouse button for a finger in menus (Desktop Mode)
		bool                  menuClicksAreTouch{ true }; // in touch menus every left click is a finger (Gaming Mode)
		bool                  nudgeCursor{ true };    // 1 px nudge so the game runs its cursor update
		std::uint32_t         stuckPauseMs{ 300 };    // a jump after this long without motion = new finger (lost release)
		bool                  lockpickTouch{ true };  // drag the pin, rotate the lock, each finger on its own
		float                 lockRadius{ 0.30f };    // lock touch area, fraction of screen height from its centre
		float                 pinHitDeg{ 22.0f };     // how close (deg around the lock) a touch must be to grab the pin
		float                 lockTurnDeg{ 15.0f };   // clockwise rotation of a lock finger that starts the turn
		bool                  terminalTwoFingerBack{ true };  // second finger in a terminal = back (Tab)
		bool                  swallowPointer{ true }; // stop Windows' duplicate click promoted from WM_POINTER
		bool                  showTouchProbe{ false }; // visualize mapped stage coordinate
		bool                  loadingModelTouch{ true };
		bool                  examineModelTouch{ true };
		bool                  directExamineRotation{ true };
		float                 examineRotationGain{ 0.012f };
		bool                  inventoryModelTouch{ false }; // experimental, explicit opt-in
		bool                  screenDiagnostics{ false }; // detailed native mapping diagnostics
		int                   runtimeDatabaseMode{ 1 }; // 0 baseline, 1 auto, 2 strict
		bool                  runtimeDatabasePatterns{ false }; // opt-in pattern scan
		bool                  nativePicking{ true };
		bool                  legacyMapping{ false };
		bool                  pipboyMeshPicking{ true };
		bool                  pipboyTabsCompatibility{ true };
		bool                  continuousTabSwipe{ true };
		bool                  pipboyProjectionOnMiss{ true };
		bool                  pipboyFlatMapping{ false };
		bool                  logInput{ true };       // verbose input diagnostics (first builds)
		std::set<std::string> menus;                  // menus that take touch
	};

	const Settings& Get();
	void            Load();
	bool            IsTouchMenu(std::string_view a_menu);
}
