#pragma once

// Controller-style touch: short button presses added to the controller state the game reads through
// XInputGetState. The game handles them as real pad presses, so its button prompts stay on controller.
// No game headers here (Win32 only).

#include <cstdint>

namespace Pad
{
	// XINPUT_GAMEPAD_* button bits
	enum Button : std::uint16_t
	{
		kDpadUp = 0x0001,
		kDpadDown = 0x0002,
		kDpadLeft = 0x0004,
		kDpadRight = 0x0008,
		kLB = 0x0100,
		kRB = 0x0200,
		kA = 0x1000,
		kB = 0x2000,
		kX = 0x4000,
		kY = 0x8000
	};

	bool Install();                           // hook XInputGetState in Fallout4.exe's imports
	bool Installed();
	void DriveLoading(std::uint32_t epoch,float lx,float ly,float rx,float ry,float lt,float rt);
	void ClearLoading();
	void DriveLock(std::uint32_t epoch,float rx,float lx=0,float ly=0);
	void ClearLock();
	void DrivePrompt(bool right,float x,float y,std::uint32_t duration=110);
	void ClearPrompt();
	void ClearPulses();
	void TraceMenuExit();
	void SetGameplayAllowed(bool allowed);
	bool PressGameplay(int action);
	std::uint32_t StickActivity();
	bool TryNavigation(std::uint16_t button); // no queued repeat backlog
	void PressTrigger(bool right,const char* why,std::uint32_t holdMs=70);
	void Press(std::uint16_t a_buttons, const char* a_why,std::uint32_t holdMs=70);  // one press: held ~70 ms, then released
}
