#include "Pad.h"

#include "Config.h"
#include "GameplayBinding.h"
#include "LockTouchPolicy.h"
#include <RE/Fallout.h>
#include <F4SE/F4SE.h>
#include <RE/C/ControlMap.h>
#include <RE/P/PC_GAMEPAD_TYPE.h>
#include <F4SE/InputMap.h>
#include "TouchInput.h"


#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#define NOGDI  // wingdi.h defines ERROR, which breaks REX::ERROR
#include <Windows.h>

#include <cctype>
#include <atomic>
#include <algorithm>
#include <cmath>
#include <optional>
#include <mutex>
#include <string>

namespace Menus { bool LoadingPreviewActive();
	std::uint32_t LoadingEpoch(); bool AnyTouchMenuOpen();
	std::uint32_t InputEpoch(); bool LockPadActive(); }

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
		std::atomic<bool> g_installed{false};
		std::atomic<std::uint32_t> g_stickActivity{0};
		std::atomic<bool> g_gameplayAllowed{false};

		struct Pulse
		{
			std::uint16_t buttons;
			std::uint32_t downUntil = 0;  // set when the press starts
			std::uint32_t upUntil = 0;
			bool          started = false;
			BYTE lt=0,rt=0;
			std::uint32_t holdMs=70;
			bool gameplay=false;
			std::uint32_t queuedAt=0;
			std::uint64_t context=0;
		};
		std::mutex        g_lock;
		std::optional<Pulse> g_pending;
		std::uint64_t g_context=0;
		DWORD             g_packetBias = 0;
		std::uint32_t g_exitTraceAt=0;
		bool g_exitTracePending=false;
			std::uint16_t     g_lastAdded = 0;
		struct Axes {
			SHORT lx{},ly{},rx{},ry{};
			BYTE lt{},rt{};
			bool operator==(const Axes&) const = default;
		};
		Axes g_loadingAxes{},g_lastAxes{},g_promptAxes{},g_lockAxes{};
        std::uint32_t g_lockEpoch=0,g_lockTime=0;
        bool g_lockLease=false,g_lastLockLease=false;
        bool g_lockSampleLogged=false;
        unsigned g_lockSampleCount=0;
		std::uint32_t g_axesEpoch=0;
		std::uint32_t g_promptTime=0;
		std::uint32_t g_promptDuration=110;
		std::uint32_t g_axesTime=0;
		
		Axes CurrentAxes()
		{
			const auto now=TouchInput::NowMs();
			if(Menus::LoadingPreviewActive()) return g_axesEpoch==Menus::LoadingEpoch() && now-g_axesTime<=45?g_loadingAxes:Axes{};
			if(Menus::LockPadActive()) {
                return LockTouchPolicy::Lease(true,TouchInput::FingerActive(0),now,g_lockTime,g_lockEpoch,Menus::InputEpoch())?g_lockAxes:Axes{};
            }
			if(Menus::AnyTouchMenuOpen() && TouchInput::FingerActive(0) && now-g_promptTime<=g_promptDuration) return g_promptAxes;
			return {};
		}

		constexpr std::uint32_t kGapMs = 50;   // preserve normal prompt timing

		Pulse Current()
		{
			const auto now = TouchInput::NowMs();
			if (!g_pending) return {};
			auto& p=*g_pending;
			if (p.context!=g_context || (p.gameplay ? (!g_gameplayAllowed.load() || Menus::AnyTouchMenuOpen()) : !Menus::AnyTouchMenuOpen()) ||
				(!p.started && now-p.queuedAt>150)) {g_pending.reset();return {};}
			if (!p.started) {
				p.started=true;
				p.downUntil=now+p.holdMs;
				p.upUntil=p.downUntil+(p.holdMs<70?30:kGapMs);
			}
			if (static_cast<std::int32_t>(now-p.downUntil)<0) return p;
			if (static_cast<std::int32_t>(now-p.upUntil)>=0) g_pending.reset();
			return {};
		}
		bool Submit(Pulse p)
		{
			const auto now=TouchInput::NowMs();
			if(g_pending && ((!g_pending->started && now-g_pending->queuedAt>150) ||
				(g_pending->started && static_cast<std::int32_t>(now-g_pending->upUntil)>=0))) g_pending.reset();
			if(g_pending) return false;
			p.queuedAt=now;p.context=g_context;g_pending=p;return true;
		}

		DWORD Apply(DWORD a_result, State* a_state)
		{
			if (a_result != ERROR_SUCCESS || !a_state) {
				return a_result;
			}
			if(std::abs(int(a_state->pad.sThumbLX))>9000 || std::abs(int(a_state->pad.sThumbLY))>9000 || std::abs(int(a_state->pad.sThumbRX))>9000 || std::abs(int(a_state->pad.sThumbRY))>9000) ++g_stickActivity;
			std::scoped_lock l{g_lock};
			const auto pulse = Current();
			const auto add=pulse.buttons;
			if(g_exitTracePending) {
				const auto& real=a_state->pad;
				if(TouchInput::NowMs()-g_exitTraceAt>15000) g_exitTracePending=false;
				else if(real.wButtons || real.bLeftTrigger>30 || real.bRightTrigger>30 ||
					std::abs(int(real.sThumbLX))>9000 || std::abs(int(real.sThumbLY))>9000 ||
					std::abs(int(real.sThumbRX))>9000 || std::abs(int(real.sThumbRY))>9000) {
					g_exitTracePending=false;
					REX::INFO("pad: physical input after menu exit buttons={:04X} LX={} LY={} RX={} RY={} LT={} RT={} synthetic={:04X}",
						real.wButtons,real.sThumbLX,real.sThumbLY,real.sThumbRX,real.sThumbRY,real.bLeftTrigger,real.bRightTrigger,add);
				}
			}
			auto axes=CurrentAxes();
            const bool lockLease=Menus::LockPadActive()&&g_lockLease&&
                LockTouchPolicy::Lease(true,TouchInput::FingerActive(0),TouchInput::NowMs(),g_lockTime,g_lockEpoch,Menus::InputEpoch());
            if(Menus::LockPadActive() && !(axes==Axes{}) && !g_lockSampleLogged && g_lockSampleCount<24) {
                g_lockSampleLogged=true;++g_lockSampleCount;
                REX::INFO("lockpick: XInput delivered LX={} LY={} RX={} epoch={}",axes.lx,axes.ly,axes.rx,g_lockEpoch);
            }
			axes.lt=std::max(axes.lt,pulse.lt);axes.rt=std::max(axes.rt,pulse.rt);
			if (add != g_lastAdded || !(axes==g_lastAxes) || lockLease!=g_lastLockLease) {
                g_lastLockLease=lockLease;
				++g_packetBias;  // the state changed: the game only re-reads it when the packet number moves
				g_lastAdded = add;
				g_lastAxes=axes;
			}
			auto blend=[](SHORT real,SHORT touch){ return std::abs(int(touch))>std::abs(int(real))?touch:real; };
			a_state->pad.sThumbLX=lockLease?axes.lx:blend(a_state->pad.sThumbLX,axes.lx);
            a_state->pad.sThumbLY=lockLease?axes.ly:blend(a_state->pad.sThumbLY,axes.ly);
            a_state->pad.sThumbRX=lockLease?axes.rx:blend(a_state->pad.sThumbRX,axes.rx);
            a_state->pad.sThumbRY=lockLease?axes.ry:blend(a_state->pad.sThumbRY,axes.ry);
			a_state->pad.bLeftTrigger=std::max(a_state->pad.bLeftTrigger,axes.lt);
			a_state->pad.bRightTrigger=std::max(a_state->pad.bRightTrigger,axes.rt);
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

	void DriveLoading(std::uint32_t epoch,float lx,float ly,float rx,float ry,float lt,float rt)
	{
		auto stick=[](float v){return static_cast<SHORT>(std::lround(std::clamp(v,-1.0f,1.0f)*32767));};
		auto trigger=[](float v){return static_cast<BYTE>(std::lround(std::clamp(v,0.0f,1.0f)*255));};
		std::scoped_lock l{g_lock};
		if(!Menus::LoadingPreviewActive() || Menus::LoadingEpoch()!=epoch) return;
		g_loadingAxes={stick(lx),stick(ly),stick(rx),stick(ry),trigger(lt),trigger(rt)};
		g_axesEpoch=epoch;g_axesTime=TouchInput::NowMs();
	}
	void ClearLoading()
	{
		std::scoped_lock l{g_lock};
		g_loadingAxes={};
		g_axesTime=0;
	}

    void DriveLock(std::uint32_t epoch,float rx,float lx,float ly)
    {
        if(!g_installed || !std::isfinite(rx)||!std::isfinite(lx)||!std::isfinite(ly)) return;
        auto stick=[](float v){return static_cast<SHORT>(std::lround(std::clamp(v,-1.f,1.f)*32767));};
        std::scoped_lock l{g_lock};
        if(!Menus::LockPadActive() || epoch!=Menus::InputEpoch()) return;
        g_lockAxes={stick(lx),stick(ly),stick(rx),0,0,0};
        g_lockEpoch=epoch;g_lockTime=TouchInput::NowMs();g_lockLease=true;
    }
    void ClearLock()
    {
        std::scoped_lock l{g_lock};
        g_lockAxes={};g_lockTime=0;g_lockSampleLogged=false;g_lockLease=false;
    }

	void DrivePrompt(bool right,float x,float y,std::uint32_t duration)
	{
		if(!g_installed || !std::isfinite(x) || !std::isfinite(y)) return;
		auto stick=[](float v){return static_cast<SHORT>(std::lround(std::clamp(v,-1.0f,1.0f)*32767));};
		std::scoped_lock l{g_lock};
		g_promptAxes={};
		if(right) {g_promptAxes.rx=stick(x);g_promptAxes.ry=stick(y);}
		else {g_promptAxes.lx=stick(x);g_promptAxes.ly=stick(y);}
		g_promptDuration=std::clamp(duration,30u,150u);g_promptTime=TouchInput::NowMs();
	}
	void ClearPrompt()
	{
		std::scoped_lock l{g_lock};
		g_promptAxes={};g_promptTime=0;
	}

	std::uint32_t StickActivity(){return g_stickActivity.load();}
	void SetGameplayAllowed(bool allowed){g_gameplayAllowed.store(allowed);}
	bool PressGameplay(int action)
	{
		if(!g_installed || !g_gameplayAllowed || Menus::AnyTouchMenuOpen()) {
			if(Config::Get().logInput) REX::INFO("gameplay: pad rejected installed={} allowed={} menu={}",g_installed.load(),g_gameplayAllowed.load(),Menus::AnyTouchMenuOpen());
			return false;
		}
		if(action==GameplayBinding::None) return false;
		auto binding=GameplayBinding::Raw(action);
		if(const char* event=GameplayBinding::Event(action)) {
			auto* map=RE::ControlMap::GetSingleton();
			if(!map) return false;
			auto mask=map->GetMappedKey(event,RE::INPUT_DEVICE::kGamepad);
			if(map->pcGamePadMapType==RE::PC_GAMEPAD_TYPE::kOrbis)
				mask=F4SE::InputMap::ScePadOffsetToXInput(mask);
			binding=GameplayBinding::FromMask(mask);
			if(!binding) {if(Config::Get().logInput) REX::INFO("gameplay: no verified gamepad binding for {} mask={:X}",event,mask);return false;}
		}
		if(!binding) return false;
		std::scoped_lock l{g_lock};
		if(!g_gameplayAllowed || Menus::AnyTouchMenuOpen()) return false;
		Pulse p{};p.gameplay=true;p.queuedAt=TouchInput::NowMs();p.holdMs=GameplayBinding::HoldMs(action);
		p.buttons=binding.mask;p.lt=binding.lt;p.rt=binding.rt;
		const bool submitted=Submit(p);
		if(Config::Get().logInput) REX::INFO("gameplay: binding mask={:X} hold={}ms submitted={}",p.buttons,p.holdMs,submitted);
		return submitted;
	}
	bool Installed()
	{
		return g_installed;
	}

	void ClearPulses()
	{
		std::scoped_lock l{g_lock};
		++g_context;g_pending.reset();
		g_promptAxes={};g_promptTime=0;
        g_lockAxes={};g_lockTime=0;g_lockSampleLogged=false;g_lockLease=false;
	}
	void TraceMenuExit()
	{
		std::scoped_lock l{g_lock};
		g_exitTraceAt=TouchInput::NowMs();g_exitTracePending=true;
		REX::INFO("pad: menu exit virtual state cleared; last synthetic buttons={:04X}",g_lastAdded);
	}
	bool TryNavigation(std::uint16_t button)
	{
		if(!g_installed || !Menus::AnyTouchMenuOpen() || (button!=kDpadLeft && button!=kDpadRight)) return false;
		std::scoped_lock l{g_lock};
		if(!Menus::AnyTouchMenuOpen()) return false;
		Pulse p{};p.buttons=button;p.holdMs=45;
		if(!Submit(p)) return false;
		if(Config::Get().logInput) REX::INFO("pad: navigation {:04X}",button);
		return true;
	}
	void PressTrigger(bool right,const char* why,std::uint32_t holdMs)
	{
		if(!g_installed || !Menus::AnyTouchMenuOpen()) return;
		std::scoped_lock l{g_lock};
		if(!Menus::AnyTouchMenuOpen()) return;
		Pulse p{};p.lt=right?0:255;p.rt=right?255:0;p.holdMs=std::clamp(holdMs,45u,70u);
		if(!Submit(p)) return;
		if(Config::Get().logInput) REX::INFO("pad: {} trigger ({})",right?"right":"left",why);
	}

	void Press(std::uint16_t a_buttons, const char* a_why,std::uint32_t holdMs)
	{
		if (!g_installed) {
			REX::WARN("pad: can't press {:04X} for {} (not hooked)", a_buttons, a_why);
			return;
		}
		{
			std::scoped_lock l{ g_lock };
			if(!Menus::AnyTouchMenuOpen()) return;
			Pulse p{};p.buttons=a_buttons;p.holdMs=std::clamp(holdMs,45u,70u);
			if(!Submit(p)) return;
		}
		if (Config::Get().logInput) {
			REX::INFO("pad: press {:04X} ({})", a_buttons, a_why);
		}
	}
}
