#include "Pad.h"

#include "Config.h"
#include "TouchInput.h"

#include <F4SE/F4SE.h>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#define NOGDI  // wingdi.h defines ERROR, which breaks REX::ERROR
#include <Windows.h>

#include <cctype>
#include <deque>
#include <mutex>
#include <string>

namespace Pad
{
	namespace
	{
		// XInput structures (declared here so no XInput SDK header is needed)
		struct Gamepad
		{
			WORD  wButtons;
			BYTE  bLeftTrigger;
			BYTE  bRightTrigger;
			SHORT sThumbLX, sThumbLY, sThumbRX, sThumbRY;
		};
		struct State
		{
			DWORD   dwPacketNumber;
			Gamepad pad;
		};
		using GetState_t = DWORD(WINAPI*)(DWORD, State*);

		GetState_t g_getState = nullptr;    // XInputGetState
		GetState_t g_getStateEx = nullptr;  // ordinal 100 (XInputGetStateEx), same layout
		bool       g_installed = false;

		struct Pulse
		{
			std::uint16_t buttons;
			std::uint32_t downUntil = 0;  // set when the press starts
			std::uint32_t upUntil = 0;
			bool          started = false;
		};
		std::mutex        g_lock;
		std::deque<Pulse> g_pulses;
		DWORD             g_packetBias = 0;
		std::uint16_t     g_lastAdded = 0;

		constexpr std::uint32_t kHoldMs = 70;  // long enough for a few game polls
		constexpr std::uint32_t kGapMs = 50;   // released before the next press, so presses don't merge

		std::uint16_t Current()
		{
			std::scoped_lock l{ g_lock };
			const auto now = TouchInput::NowMs();
			while (!g_pulses.empty()) {
				auto& p = g_pulses.front();
				if (!p.started) {
					p.started = true;
					p.downUntil = now + kHoldMs;
					p.upUntil = p.downUntil + kGapMs;
				}
				if (now < p.downUntil) {
					return p.buttons;
				}
				if (now < p.upUntil) {
					return 0;
				}
				g_pulses.pop_front();
			}
			return 0;
		}

		DWORD Apply(DWORD a_result, State* a_state)
		{
			if (a_result != ERROR_SUCCESS || !a_state) {
				return a_result;
			}
			const auto add = Current();
			if (add != g_lastAdded) {
				++g_packetBias;  // the state changed: the game only re-reads it when the packet number moves
				g_lastAdded = add;
			}
			a_state->pad.wButtons |= add;
			a_state->dwPacketNumber += g_packetBias;
			return a_result;
		}

		DWORD WINAPI HookedGetState(DWORD a_index, State* a_state)
		{
			const auto r = g_getState(a_index, a_state);
			return a_index == 0 ? Apply(r, a_state) : r;
		}

		DWORD WINAPI HookedGetStateEx(DWORD a_index, State* a_state)
		{
			const auto r = g_getStateEx(a_index, a_state);
			return a_index == 0 ? Apply(r, a_state) : r;
		}

		bool Patch(void** a_slot, void* a_replacement)
		{
			DWORD old = 0;
			if (!::VirtualProtect(a_slot, sizeof(void*), PAGE_READWRITE, &old)) {
				return false;
			}
			*a_slot = a_replacement;
			::VirtualProtect(a_slot, sizeof(void*), old, &old);
			return true;
		}
	}

	bool Install()
	{
		if (g_installed) {
			return true;
		}
		auto* base = reinterpret_cast<std::uint8_t*>(::GetModuleHandleW(nullptr));
		auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
		auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
		const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
		if (!dir.VirtualAddress) {
			REX::ERROR("pad: Fallout4.exe has no import table");
			return false;
		}
		for (auto* imp = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); imp->Name; ++imp) {
			std::string dll = reinterpret_cast<const char*>(base + imp->Name);
			for (auto& c : dll) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			if (dll.rfind("xinput", 0) != 0) {
				continue;
			}
			// Fallout4.exe imports XInput by ordinal (XInputGetState is ordinal 2 in xinput1_3), so the bound
			// addresses are compared with the real functions as well as names and ordinals.
			HMODULE xinput = ::GetModuleHandleA(reinterpret_cast<const char*>(base + imp->Name));
			void*   realGetState = xinput ? reinterpret_cast<void*>(::GetProcAddress(xinput, "XInputGetState")) : nullptr;
			void*   realGetStateEx = xinput ? reinterpret_cast<void*>(::GetProcAddress(xinput, reinterpret_cast<LPCSTR>(100))) : nullptr;
			auto* names = reinterpret_cast<IMAGE_THUNK_DATA*>(base + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk));
			auto* slots = reinterpret_cast<IMAGE_THUNK_DATA*>(base + imp->FirstThunk);
			for (; names->u1.AddressOfData; ++names, ++slots) {
				bool getState = false, getStateEx = false;
				auto** slot = reinterpret_cast<void**>(&slots->u1.Function);
				if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) {
					getState = IMAGE_ORDINAL(names->u1.Ordinal) == 2;
					getStateEx = IMAGE_ORDINAL(names->u1.Ordinal) == 100;
				} else {
					auto* byName = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
					getState = std::string(byName->Name) == "XInputGetState";
				}
				getState = getState || (realGetState && *slot == realGetState);
				getStateEx = getStateEx || (realGetStateEx && *slot == realGetStateEx);
				if (getState && !g_getState) {
					g_getState = reinterpret_cast<GetState_t>(*slot);
					g_installed = Patch(slot, reinterpret_cast<void*>(&HookedGetState)) || g_installed;
				} else if (getStateEx && !g_getStateEx) {
					g_getStateEx = reinterpret_cast<GetState_t>(*slot);
					g_installed = Patch(slot, reinterpret_cast<void*>(&HookedGetStateEx)) || g_installed;
				}
			}
			REX::INFO("pad: {} imports: XInputGetState {}, XInputGetStateEx {}", dll, g_getState ? "hooked" : "not imported",
				g_getStateEx ? "hooked" : "not imported");
		}
		if (!g_installed) {
			REX::WARN("pad: no XInput import found; controller-style touch can't press buttons");
		}
		return g_installed;
	}

	bool Installed()
	{
		return g_installed;
	}

	void Press(std::uint16_t a_buttons, const char* a_why)
	{
		if (!g_installed) {
			REX::WARN("pad: can't press {:04X} for {} (not hooked)", a_buttons, a_why);
			return;
		}
		{
			std::scoped_lock l{ g_lock };
			if (g_pulses.size() < 16) {
				g_pulses.push_back({ a_buttons });
			}
		}
		if (Config::Get().logInput) {
			REX::INFO("pad: press {:04X} ({})", a_buttons, a_why);
		}
	}
}
