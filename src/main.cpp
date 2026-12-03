// FO4 Touch Boy - touchscreen support for Fallout 4 menus, Steam Deck first.
//
// Native side (this DLL):
//   TouchInput  - reads the finger from the game window's messages (absolute position)
//   Menus       - knows which touch menu is on top; puts the menu cursor under the finger;
//                 turns touches into gestures and forwards them to the bridge
//   InputBlock  - keeps touches out of gameplay (no firing or camera turns from a tap)
//   Bridge      - loads TouchBoyBridge.swf into touch menus and talks to it
// Flash side (bridge/TouchBoyBridge.as): finds the list under the finger and scrolls it, swallows the
// click at the end of a drag, momentum scrolling.

#include "Config.h"
#include "Hooks.h"
#include "Pad.h"
#include "TouchInput.h"
#include "Version.h"
#include "RuntimePicker.h"

#include <F4SE/F4SE.h>

namespace
{
	constexpr auto kVersion = FO4TB_VERSION;
	bool g_verifiedRuntime=false;

	void OnMessage(F4SE::MessagingInterface::Message* a_msg)
	{
		switch (a_msg->type) {
		case F4SE::MessagingInterface::kInputLoaded:
		case F4SE::MessagingInterface::kGameLoaded:
		case F4SE::MessagingInterface::kGameDataReady:
			if(!g_verifiedRuntime) break;
			if (!Config::Get().enabled) {
				REX::INFO("disabled in FO4TouchBoy.ini");
				break;
			}
            // InputLoaded occurs before main-menu initialization. Retry
            // independently at later lifecycle events if the window/UI was absent.
			if(!TouchInput::Install()) {REX::WARN("touch window unavailable at F4SE message {}",a_msg->type);break;}
			if(Config::Get().inputStyle==Config::InputStyle::kController && !Pad::Installed()) Pad::Install();
			Menus::Install();
            if(a_msg->type!=F4SE::MessagingInterface::kInputLoaded) {
                static bool pickerInstalled=false;
                if(!pickerInstalled && (Config::Get().nativePicking || Config::Get().runtimeDatabaseMode==2)) {
                    pickerInstalled=true;RuntimePicker::Install();
                }
                InputBlock::Install();
            }
            REX::INFO("input lifecycle: F4SE message {} menu hooks requested",a_msg->type);
			break;
		default:
			break;
		}
	}
}

F4SE_PLUGIN_LOAD(const F4SE::LoadInterface* a_f4se)
{
	F4SE::Init(a_f4se);
	const bool verified=a_f4se->RuntimeVersion() == REL::Version{1,11,240,0};
	g_verifiedRuntime=verified;
	if(!verified) {REX::WARN("unsupported Fallout 4 runtime; FO4 Touch Boy requires 1.11.240. All hooks disabled.");return true;}
	ScreenMap::SetVerifiedRuntime(verified);
	Menus::SetVerifiedPreviewRuntime(verified);
	Config::Load();
	if (auto* messaging = F4SE::GetMessagingInterface()) {
		messaging->RegisterListener(OnMessage);
	}
	Bridge::Register();
	REX::INFO("FO4 Touch Boy {} loaded", kVersion);
	return true;
}
