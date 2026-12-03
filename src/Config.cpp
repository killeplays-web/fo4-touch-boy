#include "Config.h"
#include "GameplayBinding.h"
#include "ConfigValues.h"

#include <F4SE/F4SE.h>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#define NOGDI  // wingdi.h defines ERROR, which breaks REX::ERROR
#include <Windows.h>
#include "ModulePath.h"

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

		void ResolvePath()
		{
			auto path=ModulePath::FromAddress(reinterpret_cast<LPCWSTR>(&ResolvePath));
			if(path.empty()) {g_pathW.clear();REX::WARN("config: plugin path unavailable; using defaults");return;}
			path.replace_extension(L".ini");
			g_pathW=path.wstring();
		}
		constexpr auto kDefaultMenus =
			L"PipboyMenu,TerminalMenu,TerminalHolotapeMenu,PipboyHolotapeMenu,ContainerMenu,BarterMenu,BookMenu,"
			"DialogueMenu,MessageBoxMenu,ExamineMenu,ExamineConfirmMenu,LevelUpMenu,SleepWaitMenu,LockpickingMenu,"
			"WorkshopMenu,LooksMenu,FavoritesMenu,VATSMenu,PauseMenu,MainMenu,CookingMenu";

		std::string String(const wchar_t* section,const wchar_t* key,const wchar_t* fallback=L"")
		{
			std::wstring value(fallback);
			if(!g_pathW.empty()) {
				std::wstring buffer(8192,L'\0');
				const auto n=::GetPrivateProfileStringW(section,key,fallback,buffer.data(),
					static_cast<DWORD>(buffer.size()),g_pathW.c_str());
				if(n<buffer.size()-1) {buffer.resize(n);value=std::move(buffer);}
			}
			if(value.empty()) return {};
			const auto n=::WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,value.data(),
				static_cast<int>(value.size()),nullptr,0,nullptr,nullptr);
			if(n<=0) return {};
			std::string out(n,'\0');
			if(!::WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,value.data(),
				static_cast<int>(value.size()),out.data(),n,nullptr,nullptr)) return {};
			return out;
		}

		int Int(const wchar_t* section,const wchar_t* key,int fallback)
		{
			return ConfigValues::Parse<int>(String(section,key),fallback);
		}

		float Float(const wchar_t* section,const wchar_t* key,float fallback)
		{
			return ConfigValues::Parse<float>(String(section,key),fallback);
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
		s.lockOpenAngle = std::clamp(Float(L"Lockpick", L"fLockOpenAngle", s.lockOpenAngle),10.f,180.f);
		s.cursorMode = static_cast<CursorMode>(std::clamp(Int(L"General", L"iCursorMode", 2), 0, 2));
		const bool gameplayTouch=Int(L"General",L"bGameplayTouch",1)!=0;
		s.gameplayTap=gameplayTouch?GameplayBinding::Parse(String(L"General",L"sGameplayTap",L"Legacy"),GameplayBinding::Pipboy):GameplayBinding::None;
		s.gameplayHold=gameplayTouch?GameplayBinding::Parse(String(L"General",L"sGameplayHold",L"Legacy"),GameplayBinding::Flashlight):GameplayBinding::None;
		s.gameplaySwap=Int(L"General",L"bSwapGameplayTapHold",0)!=0;
		s.hideMapCursor=Int(L"Pipboy",L"bHideMapCursorOnTouch",1)!=0;
		if(s.gameplaySwap) std::swap(s.gameplayTap,s.gameplayHold);
		s.pipboyCursor = Int(L"General", L"bPipboyCursor", 1) != 0;
		s.injectClicks = Int(L"General", L"bInjectClicks", 1) != 0;
		s.menuClicksAreTouch = Int(L"Touch", L"bMenuClicksAreTouch", 1) != 0;
		s.nudgeCursor = Int(L"Touch", L"bNudgeCursor", 1) != 0;
		s.stuckPauseMs = ConfigValues::Milliseconds(Int(L"Touch", L"iStuckPauseMs", static_cast<int>(s.stuckPauseMs)),100,3000);
		s.lockpickTouch = Int(L"General", L"bLockpickTouch", 1) != 0;
		s.lockRadius = std::clamp(Float(L"Lockpick", L"fLockRadius", s.lockRadius),.05f,.8f);
		s.pinHitDeg = std::clamp(Float(L"Lockpick", L"fPinHitDegrees", s.pinHitDeg),1.f,90.f);
		s.lockTurnDeg = std::clamp(Float(L"Lockpick", L"fLockTurnDegrees", s.lockTurnDeg),1.f,90.f);
		s.terminalTwoFingerBack = Int(L"General", L"bTerminalTwoFingerBack", 1) != 0;
		auto tune = [](const wchar_t* a_section, Settings::ScreenTune& a_tune) {
			a_tune.menuW = std::clamp(Float(a_section, L"fMenuWidth", a_tune.menuW),100.f,4096.f);
			a_tune.menuH = std::clamp(Float(a_section, L"fMenuHeight", a_tune.menuH),100.f,4096.f);
			a_tune.scaleX = std::clamp(Float(a_section, L"fScaleX", a_tune.scaleX),.1f,4.f);
			a_tune.scaleY = std::clamp(Float(a_section, L"fScaleY", a_tune.scaleY),.1f,4.f);
			a_tune.offsetX = std::clamp(Float(a_section, L"fOffsetX", a_tune.offsetX),-4096.f,4096.f);
			a_tune.offsetY = std::clamp(Float(a_section, L"fOffsetY", a_tune.offsetY),-4096.f,4096.f);
		};
		tune(L"Pipboy", s.pipboy);
		tune(L"Terminal", s.terminal);
		s.touchJumpPx = std::clamp(Float(L"Touch", L"fTouchJumpPx", s.touchJumpPx),8.f,512.f);
		s.touchHoldMs = ConfigValues::Milliseconds(Int(L"Touch", L"iTouchHoldMs", static_cast<int>(s.touchHoldMs)),0,1000);
		s.gestures.slopPx = std::clamp(Float(L"Touch", L"fDragSlopPx", s.gestures.slopPx),2.f,64.f);
		s.gestures.tapMaxMs = ConfigValues::Milliseconds(Int(L"Touch", L"iTapMaxMs", static_cast<int>(s.gestures.tapMaxMs)),50,1000);
		s.gestures.longPressMs = ConfigValues::Milliseconds(Int(L"Touch", L"iLongPressMs", static_cast<int>(s.gestures.longPressMs)),150,3000);
		s.gestures.longPressMs=std::max(s.gestures.longPressMs,s.gestures.tapMaxMs+1);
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
		s.slideEnabled=Int(L"PipboyAnimation",L"bEnabled",1)!=0;
		s.slideMainPages=Int(L"PipboyAnimation",L"bAnimateMainPages",1)!=0;
		s.slideSubtabs=Int(L"PipboyAnimation",L"bAnimateSubtabs",1)!=0;
		s.slideFollow=Int(L"PipboyAnimation",L"bFollowFinger",1)!=0;
		s.slideSnapshots=Int(L"PipboyAnimation",L"bUseSnapshots",0)!=0;
		s.slideSyncPreview=Int(L"PipboyAnimation",L"bSyncItemPreview",1)!=0;
		s.slideDurationMs=std::clamp(Int(L"PipboyAnimation",L"iDurationMs",300),100,400);
		s.slideRendererDiagnostics=Int(L"PipboyAnimation",L"bRendererDiagnostics",0)!=0;
		s.slideGPUProbe=Int(L"PipboyAnimation",L"bExperimentalGPURetention",0)!=0;
		s.slideGPUComposite=s.slideGPUProbe && Int(L"PipboyAnimation",L"bExperimentalGPUCompositor",0)!=0;
		s.slidePhysicalCapture=s.slideGPUProbe && Int(L"PipboyAnimation",L"bExperimentalPhysicalSurfaceCapture",0)!=0;
		s.temporalGeometryDiagnostics=Int(L"TemporalProtection",L"bGeometryDiagnostics",0)!=0;
		s.pipboyProjectionOnMiss = Int(L"Pipboy", L"bProjectionOnMiss", 1) != 0;
		s.pipboyFlatMapping = Int(L"Pipboy", L"bFlatViewport", 0) != 0;

		std::stringstream list(String(L"General", L"sMenus", kDefaultMenus));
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

		REX::INFO("config: gameplay touch tap={} hold={} (automatic touch mouse suppression)",GameplayBinding::Name(g_settings.gameplayTap),GameplayBinding::Name(g_settings.gameplayHold));
		REX::INFO("config: input style {}", g_settings.inputStyle == InputStyle::kController ? "controller" : "mouse");
		REX::INFO("config: preview diagnostics={} retention={} compositor={} physicalCapture={}",g_settings.slideRendererDiagnostics,g_settings.slideGPUProbe,g_settings.slideGPUComposite,g_settings.slidePhysicalCapture);
		REX::INFO("config: enabled={} cursorMode={} pipboyCursor={} jump={}px slop={}px menus={}",
			g_settings.enabled, std::to_underlying(g_settings.cursorMode),
			g_settings.pipboyCursor, g_settings.touchJumpPx, g_settings.gestures.slopPx, g_settings.menus.size());
	}

	bool IsTouchMenu(std::string_view a_menu)
	{
		return g_settings.menus.contains(std::string(a_menu));
	}
}
