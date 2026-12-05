#include "TouchInput.h"

#include "Config.h"
#include "Gestures.h"
#include "LoadingMotion.h"
#include "Pad.h"
#include <algorithm>
#include <cmath>

#include <F4SE/F4SE.h>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#define NOGDI  // wingdi.h defines ERROR, which breaks REX::ERROR
#include <Windows.h>

#include <atomic>
#include <bit>
#include <mutex>
#include "ContactStorage.h"
#include <string>

namespace Menus
{
	// Menus.cpp (declared here to keep game headers out of this Win32 file)
	bool InjectClicks();
	bool AnyTouchMenuOpen();
	void FingerDown();
	bool LoadingPreviewActive();
	bool NativeLoadingActive();
	std::uint32_t LoadingEpoch();
	std::uint32_t InputEpoch();
    bool StartMenuOpen();
}

namespace TouchInput
{
	namespace
	{
		HWND             g_window = nullptr;
		WNDPROC          g_original = nullptr;
		std::mutex       g_lock;
		std::vector<Event> g_queue;

		// WndProc owns these fields and contact maps (normally the game window thread).
		// Only the locked event queue and atomic snapshots cross to input consumers.
		// Menus::FingerDown assumes the game window and game UI share a thread.
		float         g_lastX = -1, g_lastY = -1;   // last cursor position
		std::uint32_t g_lastJumpMs = 0;            // last time the cursor jumped like a finger
		std::uint32_t g_lastPointerMs = 0;         // last WM_POINTER message
		bool          g_mouseDown = false;
		bool          g_downIsTouch = false;
		std::uint32_t g_moveLogCount = 0;
		std::uint32_t g_lastMoveMs = 0;            // last WM_MOUSEMOVE while the button is held

		std::atomic<bool>          g_fingerDown{ false };
		std::atomic<bool>          g_exitResetRequested{false};
		UINT g_exitResetMessage=0;
		std::atomic<std::uint32_t> g_fingerUpMs{ 0 };
		std::atomic<std::uint64_t> g_fingerPosition{0};
		std::atomic<bool>          g_haveFinger{ false };

		// Clicks we inject are tagged so the window path ignores them.
		constexpr ULONG_PTR kInjectedTag = 0x46544F42;  // "FTOB"
		bool g_injectedDown = false;
		int  g_nudge = 1;
		int  g_injectLogs = 0;

		void SetFingerPos(float a_x, float a_y)
		{
			const auto x=std::bit_cast<std::uint32_t>(a_x),y=std::bit_cast<std::uint32_t>(a_y);
			g_fingerPosition.store((std::uint64_t(y)<<32)|x,std::memory_order_release);
			g_haveFinger = true;
		}

		// On the Deck (Wine), the click Wine makes for a finger reaches the window but not the game's
		// DirectInput mouse, so a tap never presses anything. Send a real mouse button instead. A one-pixel
		// nudge first makes the game run its cursor update, where the cursor is put under the finger.
		void Inject(DWORD a_flags, LONG a_dx = 0)
		{
			INPUT in{};
			in.type = INPUT_MOUSE;
			in.mi.dx = a_dx;
			in.mi.dwFlags = a_flags;
			in.mi.dwExtraInfo = kInjectedTag;
			const auto sent = ::SendInput(1, &in, sizeof(INPUT));
			if (Config::Get().logInput && g_injectLogs < 40) {
				++g_injectLogs;
				REX::INFO("input: injected {} (sent={})",
					a_flags == MOUSEEVENTF_LEFTDOWN ? "LMB down" : a_flags == MOUSEEVENTF_LEFTUP ? "LMB up" : "nudge", sent);
			if (g_injectLogs == 40) {
				REX::INFO("input: (further injected input not logged)");
			}
			}
		}

		// A tagged one-pixel move: the game then runs its cursor update, where the plugin puts the cursor under
		// the finger (the move itself is discarded there).
		void Nudge()
		{
			if (!Menus::LoadingPreviewActive() && Config::Get().nudgeCursor && Config::Get().inputStyle == Config::InputStyle::kMouse) {
				Inject(MOUSEEVENTF_MOVE, g_nudge);
				g_nudge = -g_nudge;
			}
		}

		void InjectDown()
		{
			if (Menus::LoadingPreviewActive() || !Config::Get().injectClicks || !Menus::InjectClicks()) {
				return;
			}
			Inject(MOUSEEVENTF_MOVE, g_nudge);
			g_nudge = -g_nudge;
			Inject(MOUSEEVENTF_LEFTDOWN);
			g_injectedDown = true;
		}

		void InjectMove()
		{
			if (g_injectedDown && !Menus::LoadingPreviewActive()) {
				Inject(MOUSEEVENTF_MOVE, g_nudge);
				g_nudge = -g_nudge;
			}
		}

		void InjectUp()
		{
			if (g_injectedDown) {  // always release what we pressed, even if the menu closed meanwhile
				Inject(MOUSEEVENTF_LEFTUP);
				g_injectedDown = false;
			}
		}

		constexpr UINT kPointerUpdate = 0x0245;
		constexpr UINT kPointerDown = 0x0246;
		constexpr UINT kPointerUp = 0x0247;
		constexpr UINT kTouch = 0x0240;
		constexpr std::uint32_t kJumpWindowMs = 80;     // a jump this recent makes the next press a finger
		constexpr std::uint32_t kPointerWindowMs = 500; // pointer messages this recent own the stream

		// Separate loading-screen contact stream; does not depend on UI input frames.
		struct LoadPoint { float x{},y{};LoadingMotion::DragGate gate; };
		Contacts::Map<LoadPoint> g_loadingPoints;
		bool g_loadingMulti=false;
		std::uint32_t g_loadingEpoch=0;
		std::mutex g_loadingMotionLock;
		LoadingMotion::Batch g_loadingMotion;
		void RebaseLoading()
		{
			for(auto& [id,p]:g_loadingPoints) p.gate.Reset(p.x,p.y);
			Pad::ClearLoading();
		}
		bool LoadingContact(Type type,float x,float y,bool primary,std::uint32_t id)
		{
			const auto epoch=Menus::LoadingEpoch();
			if(!Menus::LoadingPreviewActive()) {
				// A contact that began during loading must not become a gesture in the next menu.
				const bool owned=g_loadingPoints.contains(id);
				if(owned && (type==Type::kUp || type==Type::kCancel)) g_loadingPoints.erase(id);
				if(type==Type::kDown) {if(primary) {g_loadingPoints.clear();g_loadingMulti=false;}return false;}
				return owned;
			}
			if(epoch!=g_loadingEpoch) {
				g_loadingPoints.clear();g_loadingMulti=false;g_loadingEpoch=epoch;
				if(type!=Type::kDown) return true;
			}
			if(type==Type::kCancel) {
                g_loadingPoints.clear();g_loadingMulti=false;Pad::ClearLoading();
                {std::scoped_lock lock{g_loadingMotionLock};g_loadingMotion.Release(epoch,NowMs(),true);}
                return true;
            }
			if(type==Type::kDown) {
				if(primary) {g_loadingPoints.clear();g_loadingMulti=false;}
				if(!g_loadingPoints.empty()) g_loadingMulti=true;
				if(!g_loadingPoints.put(id,{x,y,{}})) {
                    g_loadingMulti=true;Pad::ClearLoading();
                    {std::scoped_lock lock{g_loadingMotionLock};g_loadingMotion.Release(epoch,NowMs(),true);}
                    return true;
                }
                {std::scoped_lock lock{g_loadingMotionLock};g_loadingMotion.Begin(epoch);}
                static unsigned traces=0;
                if(traces<24) {++traces;REX::INFO("loading: contact down id={} count={} native={}",id,g_loadingPoints.size(),Menus::NativeLoadingActive());}
                RebaseLoading();return true;
			}
			auto it=g_loadingPoints.find(id);
			if(it==g_loadingPoints.end()) return true;
			if(type==Type::kUp) {
				if(!it->second.gate.dragging && !g_loadingMulti && Config::Get().logInput)
					REX::INFO("loading: tap ignored ({:.0f},{:.0f})",x,y);
				g_loadingPoints.erase(it);RebaseLoading();
                if(g_loadingPoints.empty()) {std::scoped_lock lock{g_loadingMotionLock};g_loadingMotion.Release(epoch,NowMs(),false);}
                return true;
			}
			auto& p=it->second;
			const float oldX=p.x,oldY=p.y;
			const bool armed=p.gate.dragging;
			const auto d=p.gate.Update(x,y,g_loadingPoints.size()==2?8.0f:std::max(12.0f,Config::Get().gestures.slopPx));
			p.x=x;p.y=y;
			if(!armed && p.gate.dragging && Config::Get().logInput)
				REX::INFO("loading: drag armed, contacts={}",g_loadingPoints.size());
			if(d.x==0 && d.y==0) {
				Pad::ClearLoading();
				return true;
			}
			auto bounded=[](float v){return std::clamp(v,-0.65f,0.65f);};
			if(g_loadingPoints.size()==1) {
                if(Menus::NativeLoadingActive()) {
                    std::scoped_lock lock{g_loadingMotionLock};g_loadingMotion.Add(epoch,NowMs(),{d.x,0,0,0});
                } else Pad::DriveLoading(epoch,0,0,bounded(d.x/24.0f),0,0,0);
			} else if(g_loadingPoints.size()==2) {
				auto other=g_loadingPoints.begin();
				if(other->first==id) ++other;
				const float before=std::hypot(oldX-other->second.x,oldY-other->second.y);
				const float after=std::hypot(x-other->second.x,y-other->second.y);
				const float zoom=bounded((after-before)/24.0f);
				if(Menus::NativeLoadingActive()) {
                    const float scale=before>5.f&&after>5.f?std::log(after/before):0.f;
                    std::scoped_lock lock{g_loadingMotionLock};g_loadingMotion.Add(epoch,NowMs(),{0,d.x*.5f,d.y*.5f,scale});
                } else Pad::DriveLoading(epoch,bounded(d.x/32.0f),bounded(-d.y/32.0f),0,0,std::max(0.0f,-zoom),std::max(0.0f,zoom));
			} else Pad::ClearLoading();
			return true;
		}

		void Push(Type a_type, float a_x, float a_y, bool a_touch, bool a_primary = true, std::uint32_t a_id = 0)
		{
			if(a_touch && LoadingContact(a_type,a_x,a_y,a_primary,a_id)) return;
			std::scoped_lock l{ g_lock };
			if (g_queue.size() >= kQueueCapacity) {
				// Never truncate a contact sequence into a false tap. Cancel the pending
				// gesture; orphan moves/up are ignored by the game-thread recognizer.
				g_queue.clear();
				g_queue.push_back({Type::kCancel,0,0,NowMs(),true,true,0,Menus::InputEpoch()});
			}
			const auto now=NowMs();
            if(Menus::StartMenuOpen() && a_type!=Type::kMove) {
                static unsigned logs=0;
                if(logs<100) {++logs;REX::INFO("start menu: window contact type={} touch={} primary={} id={} epoch={} ({:.0f},{:.0f})",
                    int(a_type),a_touch,a_primary,a_id,Menus::InputEpoch(),a_x,a_y);}
            }
			const auto messageTime=static_cast<std::uint32_t>(::GetMessageTime());
			const auto eventTime=now-messageTime<=1000?messageTime:now;
			g_queue.push_back({ a_type, a_x, a_y, eventTime, a_touch, a_primary, a_id, Menus::InputEpoch() });
		}

		// multi-touch: the first finger down is the primary one (cursor, clicks, gestures); others are extra
		std::uint32_t g_primaryId = 0;
		struct Contact { float x, y; };
		Contacts::Map<Contact> g_contacts;

		void SetFinger(bool a_down)
		{
			g_fingerDown = a_down;
			if (!a_down) {
				g_fingerUpMs = NowMs();
			}
		}

		void OnMouse(UINT a_msg, WPARAM a_wParam, LPARAM a_lParam)
		{
			const auto x = static_cast<float>(static_cast<short>(LOWORD(a_lParam)));
			const auto y = static_cast<float>(static_cast<short>(HIWORD(a_lParam)));
			const auto extra = static_cast<std::uintptr_t>(::GetMessageExtraInfo());
			const auto now = NowMs();
			const auto& cfg = Config::Get();
			const bool pointerOwned = !g_contacts.empty() || (g_lastPointerMs != 0 && now - g_lastPointerMs < kPointerWindowMs);
			if (extra == kInjectedTag) {
				static bool seen = false;
				if (!seen && cfg.logInput && a_msg != WM_MOUSEMOVE) {
					seen = true;
					REX::INFO("input: the window sees injected clicks (tag kept)");
				}
				return;
			}

			// Promoted mouse messages must never end or overwrite a native contact.
			if (pointerOwned) {
				g_lastX = x;
				g_lastY = y;
				return;
			}
			// A hover warp before a new press cannot extend a lost-release drag.
            if(Menus::LoadingPreviewActive() && a_msg==WM_MOUSEMOVE &&
                LoadingMotion::LostMouseRelease(g_mouseDown,g_downIsTouch,(a_wParam & MK_LBUTTON)!=0)) {
                Push(Type::kCancel,g_lastX,g_lastY,true);
                g_mouseDown=false;g_downIsTouch=false;
                InjectUp();SetFinger(false);
                g_lastX=x;g_lastY=y;
                return;
            }
			switch (a_msg) {
			case WM_MOUSEMOVE:
				if (g_lastX >= 0 && Gestures::IsTouchJump(g_lastX, g_lastY, x, y, cfg.touchJumpPx)) {
					g_lastJumpMs = now;
					// Gaming Mode sometimes loses a finger's release: Wine then keeps the button held, sends no
					// more clicks, and every later touch is lost. A new finger shows up as the cursor jumping
					// after a pause; then the old touch is over.
					if (g_mouseDown && g_downIsTouch && !pointerOwned && now - g_lastMoveMs > cfg.stuckPauseMs) {
						REX::INFO("input: the last touch's release never arrived; releasing it and starting a new touch at ({}, {})", x, y);
						Push(Type::kCancel, g_lastX, g_lastY, true);
						InjectUp();  // release only a button this plugin actually injected
						Push(Type::kDown, x, y, true);
						SetFingerPos(x, y);
						Menus::FingerDown();
						g_lastMoveMs = now;
						g_lastX = x;
						g_lastY = y;
						break;
					}
				}
				if (g_mouseDown) {
					g_lastMoveMs = now;
				}
				g_lastX = x;
				g_lastY = y;
				if (g_mouseDown && !pointerOwned) {
					if (g_downIsTouch) {
						SetFingerPos(x, y);
						if (Menus::AnyTouchMenuOpen()) {
							Nudge();
						}
					}
					Push(Type::kMove, x, y, g_downIsTouch);
					if (cfg.logInput && (++g_moveLogCount % 30) == 1) {
						REX::INFO("input: drag ({}, {}) extra={:08X}", x, y, extra);
					}
				}
				break;
			case WM_LBUTTONDOWN:
				{
					const bool jumped = now - g_lastJumpMs < kJumpWindowMs;
                    if(Menus::LoadingPreviewActive() && g_mouseDown && g_downIsTouch) {
                        Push(Type::kCancel,g_lastX,g_lastY,true);
                        InjectUp();
                    }
					// Gaming Mode (gamescope) sends a finger as a plain mouse click with no marker, and a tap near
					// the last one has no cursor jump either. In touch menus every left click is therefore taken
					// as a finger: for a trackpad click that only means "put the cursor where the OS cursor is".
					const bool inMenu = cfg.menuClicksAreTouch && Menus::AnyTouchMenuOpen();
					g_downIsTouch = Menus::LoadingPreviewActive() || Gestures::IsTouchSignature(extra) || jumped || inMenu;
					g_mouseDown = true;
					g_lastMoveMs = now;
					g_lastX = x;
					g_lastY = y;
					g_moveLogCount = 0;
					if (g_downIsTouch) {
						SetFinger(true);
						SetFingerPos(x, y);
						Menus::FingerDown();
						if (!pointerOwned && inMenu) {
							Nudge();
						}
					}
					if (!pointerOwned) {
						Push(Type::kDown, x, y, g_downIsTouch);
					}
					if (cfg.logInput) {
						REX::INFO("input: LMB down ({}, {}) extra={:08X} jumped={} -> touch={}", x, y, extra, jumped, g_downIsTouch);
					}
				}
				break;
			case WM_LBUTTONUP:
				g_mouseDown = false;
				if (g_downIsTouch) {
					SetFinger(false);
				}
				if (!pointerOwned) {
					Push(Type::kUp, x, y, g_downIsTouch);
				}
				if (cfg.logInput) {
					REX::INFO("input: LMB up ({}, {}) extra={:08X}", x, y, extra);
				}
				break;
			default:
				break;
			}
		}

		void CancelContacts()
		{
			for (const auto& [id, p] : g_contacts) {
				Push(Type::kCancel, p.x, p.y, true, id == g_primaryId, id);
			}
			g_contacts.clear();
			if (g_mouseDown && g_downIsTouch) {
				Push(Type::kCancel, g_lastX, g_lastY, true);
			}
			g_mouseDown = false;
			g_downIsTouch = false;
			InjectUp();
			SetFinger(false);
		}

		bool IsNativeTouch(WPARAM w)
		{
			// Proton may not implement GetPointerType. Preserve the working pointer path
			// if the query fails, but do not swallow a known mouse/pen pointer.
			POINTER_INPUT_TYPE type{};
			return !::GetPointerType(GET_POINTERID_WPARAM(w),&type) || type==PT_TOUCH;
		}
		void OnPointer(HWND a_wnd, UINT a_msg, WPARAM a_wParam, LPARAM a_lParam)
		{
			if(IS_POINTER_CANCELED_WPARAM(a_wParam)) { CancelContacts();return; }
			POINT pt{ static_cast<short>(LOWORD(a_lParam)), static_cast<short>(HIWORD(a_lParam)) };
			::ScreenToClient(a_wnd, &pt);
			const auto x = static_cast<float>(pt.x);
			const auto y = static_cast<float>(pt.y);
			const std::uint32_t id = LOWORD(a_wParam);
			g_lastPointerMs = NowMs();
			const auto& cfg = Config::Get();
			if (a_msg == kPointerDown) {
				if (g_contacts.contains(id)) {
					return;
				}
				if(g_contacts.size()>=Contacts::capacity) {CancelContacts();return;}
				const bool first = g_contacts.empty();
				if (first) {
					if (g_mouseDown && g_downIsTouch) {
						Push(Type::kCancel, g_lastX, g_lastY, true);
					}
					g_mouseDown = false;
					g_downIsTouch = false;
					g_primaryId = id;
					SetFinger(true);
					Menus::FingerDown();
					SetFingerPos(x, y);
					g_moveLogCount = 0;
				}
				if(!g_contacts.put(id, Contact{x,y})) {CancelContacts();return;}
				Push(Type::kDown, x, y, true, first, id);
				if (first) {
					InjectDown();
				}
				if (cfg.logInput) {
					REX::INFO("input: POINTER down id={} ({}, {}) active={}", id, x, y, g_contacts.size());
				}
				return;
			}
			auto it = g_contacts.find(id);
			if (it == g_contacts.end()) {
				return;
			}
			const bool primary = id == g_primaryId;
			if (a_msg == kPointerUpdate) {
				it->second = {x, y};
				Push(Type::kMove, x, y, true, primary, id);
				if (primary) {
					SetFingerPos(x, y);
					InjectMove();
				}
				if (cfg.logInput && (++g_moveLogCount % 15) == 1) {
					REX::INFO("input: POINTER move id={} ({}, {}) active={}", id, x, y, g_contacts.size());
				}
			} else if (a_msg == kPointerUp) {
				Push(Type::kUp, x, y, true, primary, id);
				g_contacts.erase(it);
				if (primary) {
					SetFingerPos(x, y);
					InjectUp();
				}
				if (g_contacts.empty()) {
					SetFinger(false);
				}
				if (cfg.logInput) {
					REX::INFO("input: POINTER up id={} ({}, {}) active={}", id, x, y, g_contacts.size());
				}
			}
		}

		LRESULT CALLBACK WndProc(HWND a_wnd, UINT a_msg, WPARAM a_wParam, LPARAM a_lParam)
		{
			// Only this thread owns contact maps and any injected mouse button.
			// Handle the request before a new down, even if posting failed.
			if(g_exitResetRequested.exchange(false)) {
				CancelContacts();
				g_lastJumpMs=0;
			}
			if(g_exitResetMessage && a_msg==g_exitResetMessage) return 0;
			switch (a_msg) {
			case WM_MOUSEMOVE:
			case WM_LBUTTONDOWN:
			case WM_LBUTTONUP:
				OnMouse(a_msg, a_wParam, a_lParam);
				// Consume promoted absolute mouse messages for the whole loading session,
				// including the pre-contact cursor warp. DirectInput is filtered separately.
				if(Menus::LoadingPreviewActive()) return 0;
				break;
			case kPointerDown:
			case kPointerUpdate:
			case kPointerUp:
				if(!IsNativeTouch(a_wParam)) break;
				OnPointer(a_wnd, a_msg, a_wParam, a_lParam);
				// Wine already turns the finger into a real mouse click (it arrives right after POINTER down).
				// Passing the pointer message on lets DefWindowProc promote it into a SECOND click
				// (extra info FF5157xx, sent all at once on release), so one tap would press twice.
				if (Menus::LoadingPreviewActive() || Config::Get().swallowPointer) {
					return 0;
				}
				break;
			case WM_KILLFOCUS:
			case WM_CANCELMODE:
				CancelContacts();
				break;
			case 0x024C: // WM_POINTERCAPTURECHANGED
				if (g_contacts.contains(LOWORD(a_wParam))) { CancelContacts(); }
				break;
			case kTouch:
				if (Config::Get().logInput) {
					REX::INFO("input: WM_TOUCH received (inputs={})", LOWORD(a_wParam));
				}
				break;
			default:
				break;
			}
			// Always let the game see its messages; blocking happens on the game's input events.
			return ::CallWindowProcW(g_original, a_wnd, a_msg, a_wParam, a_lParam);
		}

		BOOL CALLBACK FindWindowCb(HWND a_wnd, LPARAM a_param)
		{
			DWORD pid = 0;
			::GetWindowThreadProcessId(a_wnd, &pid);
			if (pid != ::GetCurrentProcessId() || !::IsWindowVisible(a_wnd) || ::GetWindow(a_wnd, GW_OWNER)) {
				return TRUE;
			}
			auto* best = reinterpret_cast<HWND*>(a_param);
			RECT r{}, b{};
			::GetClientRect(a_wnd, &r);
			if (*best) {
				::GetClientRect(*best, &b);
			}
			if (!*best || (r.right * r.bottom) > (b.right * b.bottom)) {
				*best = a_wnd;
			}
			return TRUE;
		}
	}

	std::uint32_t NowMs()
	{
		return static_cast<std::uint32_t>(::GetTickCount64());
	}

	bool Install()
	{
		if (g_original) {
			return true;
		}
		HWND wnd = ::FindWindowW(L"Fallout4", nullptr);
		DWORD pid = 0;
		if (wnd) {
			::GetWindowThreadProcessId(wnd, &pid);
		}
		if (!wnd || pid != ::GetCurrentProcessId()) {
			wnd = nullptr;
			::EnumWindows(FindWindowCb, reinterpret_cast<LPARAM>(&wnd));
		}
		if (!wnd) {
			REX::ERROR("touch: game window not found");
			return false;
		}
		{std::scoped_lock l{g_lock};g_queue.reserve(kQueueCapacity);}
		g_window = wnd;
		g_exitResetMessage=::RegisterWindowMessageW(L"FO4TouchBoy.ResetContactOnExit.v1");
		g_original = reinterpret_cast<WNDPROC>(::SetWindowLongPtrW(wnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&WndProc)));
		if (!g_original) {
			REX::ERROR("touch: could not subclass the game window (error {})", ::GetLastError());
			return false;
		}
		const auto size = GetClientSize();
		char cls[64]{};
		::GetClassNameA(wnd, cls, 64);
		REX::INFO("touch: listening on window class '{}' client {}x{}", cls, size.w, size.h);
		return true;
	}

	void Drain(std::vector<Event>& a_out)
	{
		std::scoped_lock l{ g_lock };
		if(a_out.empty()) a_out.swap(g_queue);
		else {a_out.insert(a_out.end(),g_queue.begin(),g_queue.end());g_queue.clear();}
	}

	LoadingMotion::Motion TakeLoadingMotion(std::uint32_t epoch)
    {
        std::scoped_lock lock{g_loadingMotionLock};return g_loadingMotion.Take(epoch,NowMs());
    }
    bool LoadingCapture(std::uint32_t epoch)
    {
        std::scoped_lock lock{g_loadingMotionLock};return g_loadingMotion.Owns(epoch,NowMs());
    }
	bool FingerActive(std::uint32_t a_holdMs)
	{
		if(g_exitResetRequested.load()) return false;
		return g_fingerDown || (g_haveFinger && NowMs() - g_fingerUpMs < std::min(a_holdMs,1000u));
	}

	void ResetOnMenuExit()
	{
		// Normal releases retain their bounded promoted-mouse suppression tail.
		// A lost release must not keep gameplay mouse filtering alive forever.
		if(!g_fingerDown.load()) return;
		if(g_exitResetRequested.exchange(true)) return;
		REX::INFO("input: menu exit revoked a still-active touch contact");
		if(g_window && g_exitResetMessage) ::PostMessageW(g_window,g_exitResetMessage,0,0);
	}

	void TapKey(std::uint16_t a_scanCode)
	{
		INPUT in[2]{};
		for (int i = 0; i < 2; ++i) {
			in[i].type = INPUT_KEYBOARD;
			in[i].ki.wScan = a_scanCode;
			in[i].ki.dwFlags = KEYEVENTF_SCANCODE | (i ? KEYEVENTF_KEYUP : 0);
			in[i].ki.dwExtraInfo = kInjectedTag;
		}
		const auto sent = ::SendInput(2, in, sizeof(INPUT));
		if (Config::Get().logInput) {
			REX::INFO("input: injected key scan {:02X} (sent={})", a_scanCode, sent);
		}
	}

	bool LastFinger(float& a_x, float& a_y)
	{
		if (!g_haveFinger) {
			return false;
		}
		const auto xy=g_fingerPosition.load(std::memory_order_acquire);
		a_x=std::bit_cast<float>(static_cast<std::uint32_t>(xy));
		a_y=std::bit_cast<float>(static_cast<std::uint32_t>(xy>>32));
		return true;
	}

	ClientSize GetClientSize()
	{
		RECT r{};
		if (g_window && ::GetClientRect(g_window, &r)) {
			return { static_cast<float>(r.right - r.left), static_cast<float>(r.bottom - r.top) };
		}
		return {};
	}
}
