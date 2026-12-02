#include "Config.h"
#include "GameplayBinding.h"

#include <F4SE/F4SE.h>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#define NOGDI  // wingdi.h defines ERROR, which breaks REX::ERROR
#include <Windows.h>

#include <algorithm>
#include <cmath>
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
				const float value=std::stof(buf);
			return std::isfinite(value)?value:a_default;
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
		s.inputStyle = static_cast<InputStyle>(std::clamp(Int(L"General", L"iInputStyle", 1), 0, 1));
		s.tapSelectsFirst = Int(L"General", L"bTapSelectsFirst", 1) != 0;
		s.lockFollowsFinger = Int(L"Lockpick", L"bLockFollowsFinger", 1) != 0;
		s.lockOpenAngle = Float(L"Lockpick", L"fLockOpenAngle", s.lockOpenAngle);
		s.cursorMode = static_cast<CursorMode>(std::clamp(Int(L"General", L"iCursorMode", 2), 0, 2));
		const bool gameplayTouch=Int(L"General",L"bGameplayTouch",1)!=0;
		s.gameplayTap=gameplayTouch?GameplayBinding::Parse(String("General","sGameplayTap","Legacy"),GameplayBinding::Pipboy):GameplayBinding::None;
		s.gameplayHold=gameplayTouch?GameplayBinding::Parse(String("General","sGameplayHold","Legacy"),GameplayBinding::Flashlight):GameplayBinding::None;
		s.gameplaySwap=Int(L"General",L"bSwapGameplayTapHold",0)!=0;
		s.hideMapCursor=Int(L"Pipboy",L"bHideMapCursorOnTouch",1)!=0;
		if(s.gameplaySwap) std::swap(s.gameplayTap,s.gameplayHold);
		s.pipboyCursor = Int(L"General", L"bPipboyCursor", 1) != 0;
		s.injectClicks = Int(L"General", L"bInjectClicks", 1) != 0;
		s.menuClicksAreTouch = Int(L"Touch", L"bMenuClicksAreTouch", 1) != 0;
		s.nudgeCursor = Int(L"Touch", L"bNudgeCursor", 1) != 0;
		s.stuckPauseMs = static_cast<std::uint32_t>(Int(L"Touch", L"iStuckPauseMs", static_cast<int>(s.stuckPauseMs)));
		s.lockpickTouch = Int(L"General", L"bLockpickTouch", 1) != 0;
		s.lockRadius = Float(L"Lockpick", L"fLockRadius", s.lockRadius);
		s.pinHitDeg = Float(L"Lockpick", L"fPinHitDegrees", s.pinHitDeg);
		s.lockTurnDeg = Float(L"Lockpick", L"fLockTurnDegrees", s.lockTurnDeg);
		s.terminalTwoFingerBack = Int(L"General", L"bTerminalTwoFingerBack", 1) != 0;
		auto tune = [](const wchar_t* a_section, Settings::ScreenTune& a_tune) {
			a_tune.menuW = Float(a_section, L"fMenuWidth", a_tune.menuW);
			a_tune.menuH = Float(a_section, L"fMenuHeight", a_tune.menuH);
			a_tune.scaleX = Float(a_section, L"fScaleX", a_tune.scaleX);
			a_tune.scaleY = Float(a_section, L"fScaleY", a_tune.scaleY);
			a_tune.offsetX = Float(a_section, L"fOffsetX", a_tune.offsetX);
			a_tune.offsetY = Float(a_section, L"fOffsetY", a_tune.offsetY);
		};
		tune(L"Pipboy", s.pipboy);
		tune(L"Terminal", s.terminal);
		s.touchJumpPx = Float(L"Touch", L"fTouchJumpPx", s.touchJumpPx);
		s.touchHoldMs = static_cast<std::uint32_t>(Int(L"Touch", L"iTouchHoldMs", static_cast<int>(s.touchHoldMs)));
		s.gestures.slopPx = Float(L"Touch", L"fDragSlopPx", s.gestures.slopPx);
		s.gestures.tapMaxMs = static_cast<std::uint32_t>(Int(L"Touch", L"iTapMaxMs", static_cast<int>(s.gestures.tapMaxMs)));
		s.gestures.longPressMs = static_cast<std::uint32_t>(Int(L"Touch", L"iLongPressMs", static_cast<int>(s.gestures.longPressMs)));
		s.flingFriction = std::clamp(Float(L"Touch", L"fFlingFriction", s.flingFriction),12.0f,40.0f);
		s.swallowPointer = Int(L"Touch", L"bSwallowPointerClick", 1) != 0;
		s.logInput = Int(L"Debug", L"bLogInput", 0) != 0;
		s.showTouchProbe = Int(L"Debug", L"bShowTouchProbe", 0) != 0;
		s.loadingModelTouch = Int(L"ModelPreview", L"bLoadingScreenTouch", 1) != 0;
		s.examineModelTouch = Int(L"ModelPreview", L"bExamineTouch", 1) != 0;
		s.directExamineRotation = Int(L"ModelPreview", L"bDirectExamineRotation", 0) != 0;
		s.examineRotationGain = std::clamp(Float(L"ModelPreview", L"fExamineRotationGain", 0.012f),0.003f,0.025f);
		s.inventoryModelTouch = Int(L"ModelPreview", L"bInventoryTouch", 0) != 0;
		s.screenDiagnostics = Int(L"Debug", L"bScreenDiagnostics", 0) != 0;
		s.runtimeDatabaseMode = std::clamp(Int(L"RuntimeDatabase", L"iMode", 1), 0, 2);
		s.runtimeDatabasePatterns = Int(L"RuntimeDatabase", L"bResolvePatterns", 0) != 0;
		s.nativePicking = Int(L"ScreenMapping", L"bUseNativePicking", 1) != 0;
		s.legacyMapping = Int(L"ScreenMapping", L"bFallbackToLegacyMapping", 0) != 0;
		s.pipboyMeshPicking = Int(L"Pipboy", L"bMeshPicking", 1) != 0;
		s.pipboyTabsCompatibility = Int(L"Pipboy", L"bPipboyTabsCompatibility", 1) != 0;
		s.continuousTabSwipe = Int(L"Pipboy", L"bContinuousTabSwipe", 1) != 0;
		s.pipboyProjectionOnMiss = Int(L"Pipboy", L"bProjectionOnMiss", 1) != 0;
		s.pipboyFlatMapping = Int(L"Pipboy", L"bFlatViewport", 0) != 0;

		std::stringstream list(String("General", "sMenus", kDefaultMenus));
		for (std::string item; std::getline(list, item, ',');) {
			item.erase(0, item.find_first_not_of(" \t"));
			item.erase(item.find_last_not_of(" \t") + 1);
			if (!item.empty()) {
				s.menus.insert(item);
			}
		}
		// Loading support is separate from normal touch-menu navigation. Keep old INIs working.
		if(s.loadingModelTouch) s.menus.insert("LoadingMenu");
		// Migrate existing INIs without forcing these menus when explicitly disabled.
		if(Int(L"Menus",L"bMainPauseTouch",1)!=0) {s.menus.insert("MainMenu");s.menus.insert("PauseMenu");}
		else {s.menus.erase("MainMenu");s.menus.erase("PauseMenu");}
		g_settings = std::move(s);

		REX::INFO("config: gameplay touch tap={} hold={} (automatic touch mouse suppression)",g_settings.gameplayTap,g_settings.gameplayHold);
		REX::INFO("config: input style {}", g_settings.inputStyle == InputStyle::kController ? "controller" : "mouse");
		REX::INFO("config: enabled={} cursorMode={} pipboyCursor={} jump={}px slop={}px menus={}",
			g_settings.enabled, std::to_underlying(g_settings.cursorMode),
			g_settings.pipboyCursor, g_settings.touchJumpPx, g_settings.gestures.slopPx, g_settings.menus.size());
	}

	bool IsTouchMenu(std::string_view a_menu)
	{
		return g_settings.menus.contains(std::string(a_menu));
	}
}
