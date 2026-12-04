#pragma once

// Window-message side of touch input. No game headers: this file only knows Win32.
//
// On the Steam Deck (Proton), a finger on the screen reaches the game as WM_MOUSEMOVE to the finger's
// absolute position plus WM_LBUTTONDOWN/UP. Real WM_POINTER messages are used too if Wine sends them.
// The game itself reads the mouse through DirectInput (relative), which is why touch feels wrong in
// menus; here we keep the absolute position the window messages carry.

#include <cstdint>
#include <cstddef>
#include <vector>
#include "LoadingMotion.h"

namespace TouchInput
{
	inline constexpr std::size_t kQueueCapacity=512;
	enum class Type : std::uint8_t
	{
		kDown,
		kMove,
		kUp,
		kCancel
	};

	struct Event
	{
		Type          type;
		float         x;  // client pixels
		float         y;
		std::uint32_t ms;
		bool          touch;  // looks like a finger (signature, pointer message or cursor jump)
		bool          primary{ true };  // the first finger down; later fingers are secondary (multi-touch)
		std::uint32_t id{ 0 };          // pointer id (0 for the mouse path)
		std::uint32_t epoch{0};
	};

	struct ClientSize
	{
		float w{ 0 };
		float h{ 0 };
	};

	bool Install();  // subclass the game window (call once the window exists)

	// Events queued since the last call, in order. Called on the game thread each frame.
	void Drain(std::vector<Event>& a_out);
	LoadingMotion::Motion TakeLoadingMotion(std::uint32_t epoch);
	bool LoadingCapture(std::uint32_t epoch);

	// A finger is on the screen, or left it less than holdMs ago.
	bool FingerActive(std::uint32_t a_holdMs);
	// Revoke stale contact ownership on menu exit; window-thread cleanup is deferred safely.
	void ResetOnMenuExit();

	// Latest finger position (client pixels), straight from the window messages. False if none yet.
	bool          LastFinger(float& a_x, float& a_y);
	ClientSize    GetClientSize();
	void          TapKey(std::uint16_t a_scanCode);  // press and release a key (DirectInput scan code)
	std::uint32_t NowMs();
}
