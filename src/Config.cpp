#include "Config.h"

#include <F4SE/F4SE.h>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#define NOGDI  // wingdi.h defines ERROR, which breaks REX::ERROR
#include <Windows.h>

#include <algorithm>
#include <sstream>
#include <string>

namespace Config
{
	namespace
	{
		Settings g_settings;

		// The ini sits next to the DLL (Data/F4SE/Plugins/FO4TouchBoy.ini). GetPrivateProfile* needs an
		// absolute path, otherwise it looks in the Windows directory.
		std::wstring g_pathW;
		std::string  g_pathA;

		void ResolvePath()
		{
			HMODULE self = nullptr;
			::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
				reinterpret_cast<LPCWSTR>(&ResolvePath), &self);
			wchar_t buf[MAX_PATH]{};
			::GetModuleFileNameW(self, buf, MAX_PATH);
			g_pathW = buf;
			if (const auto dot = g_pathW.find_last_of(L'.'); dot != std::wstring::npos) {
				g_pathW.resize(dot);
			}
			g_pathW += L".ini";
			char bufA[MAX_PATH * 3]{};
			::WideCharToMultiByte(CP_ACP, 0, g_pathW.c_str(), -1, bufA, sizeof(bufA), nullptr, nullptr);
			g_pathA = bufA;
		}
		constexpr auto kDefaultMenus =
			"PipboyMenu,TerminalMenu,TerminalHolotapeMenu,PipboyHolotapeMenu,ContainerMenu,BarterMenu,BookMenu,"
			"DialogueMenu,MessageBoxMenu,ExamineMenu,ExamineConfirmMenu,LevelUpMenu,SleepWaitMenu,LockpickingMenu,"
			"WorkshopMenu,LooksMenu,FavoritesMenu,VATSMenu,PauseMenu,MainMenu,CookingMenu";

		int Int(const wchar_t* a_section, const wchar_t* a_key, int a_default)
		{
			return static_cast<int>(::GetPrivateProfileIntW(a_section, a_key, a_default, g_pathW.c_str()));
		}

		float Float(const wchar_t* a_section, const wchar_t* a_key, float a_default)
		{
			wchar_t buf[64]{};
			::GetPrivateProfileStringW(a_section, a_key, L"", buf, 64, g_pathW.c_str());
			if (!buf[0]) {
				return a_default;
			}
			try {
				return std::stof(buf);
			} catch (...) {
				return a_default;
			}
		}

		std::string String(const char* a_section, const char* a_key, const char* a_default)
		{
			char buf[2048]{};
			::GetPrivateProfileStringA(a_section, a_key, a_default, buf, sizeof(buf), g_pathA.c_str());
			return buf;
		}
	}

	const Settings& Get() { return g_settings; }

	void Load()
	{
		ResolvePath();
		Settings s;
		s.enabled = Int(L"General", L"bEnabled", 1) != 0;
		s.cursorMode = static_cast<CursorMode>(std::clamp(Int(L"General", L"iCursorMode", 2), 0, 2));
		s.gameplayMouse = static_cast<GameplayMouse>(std::clamp(Int(L"General", L"iGameplayMouse", 1), 0, 2));
		s.pipboyCursor = Int(L"General", L"bPipboyCursor", 1) != 0;
		s.injectClicks = Int(L"General", L"bInjectClicks", 1) != 0;
		s.lockpickTouch = Int(L"General", L"bLockpickTouch", 1) != 0;
		s.pipboyMenuW = Float(L"Pipboy", L"fMenuWidth", s.pipboyMenuW);
		s.pipboyMenuH = Float(L"Pipboy", L"fMenuHeight", s.pipboyMenuH);
		s.pipboyScaleX = Float(L"Pipboy", L"fScaleX", s.pipboyScaleX);
		s.pipboyScaleY = Float(L"Pipboy", L"fScaleY", s.pipboyScaleY);
		s.pipboyOffsetX = Float(L"Pipboy", L"fOffsetX", s.pipboyOffsetX);
		s.pipboyOffsetY = Float(L"Pipboy", L"fOffsetY", s.pipboyOffsetY);
		s.touchJumpPx = Float(L"Touch", L"fTouchJumpPx", s.touchJumpPx);
		s.touchHoldMs = static_cast<std::uint32_t>(Int(L"Touch", L"iTouchHoldMs", static_cast<int>(s.touchHoldMs)));
		s.gestures.slopPx = Float(L"Touch", L"fDragSlopPx", s.gestures.slopPx);
		s.gestures.tapMaxMs = static_cast<std::uint32_t>(Int(L"Touch", L"iTapMaxMs", static_cast<int>(s.gestures.tapMaxMs)));
		s.gestures.longPressMs = static_cast<std::uint32_t>(Int(L"Touch", L"iLongPressMs", static_cast<int>(s.gestures.longPressMs)));
		s.flingFriction = Float(L"Touch", L"fFlingFriction", s.flingFriction);
		s.swallowPointer = Int(L"Touch", L"bSwallowPointerClick", 1) != 0;
		s.logInput = Int(L"Debug", L"bLogInput", 1) != 0;

		std::stringstream list(String("General", "sMenus", kDefaultMenus));
		for (std::string item; std::getline(list, item, ',');) {
			item.erase(0, item.find_first_not_of(" \t"));
			item.erase(item.find_last_not_of(" \t") + 1);
			if (!item.empty()) {
				s.menus.insert(item);
			}
		}
		g_settings = std::move(s);

		REX::INFO("config: enabled={} cursorMode={} gameplayMouse={} pipboyCursor={} jump={}px slop={}px menus={}",
			g_settings.enabled, std::to_underlying(g_settings.cursorMode), std::to_underlying(g_settings.gameplayMouse),
			g_settings.pipboyCursor, g_settings.touchJumpPx, g_settings.gestures.slopPx, g_settings.menus.size());
	}

	bool IsTouchMenu(std::string_view a_menu)
	{
		return g_settings.menus.contains(std::string(a_menu));
	}
}
