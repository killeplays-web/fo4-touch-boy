#include "TouchInput.h"

#include "Config.h"
#include "Gestures.h"

#include <F4SE/F4SE.h>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#define NOGDI  // wingdi.h defines ERROR, which breaks REX::ERROR
#include <Windows.h>

#include <atomic>
#include <mutex>
#include <string>

namespace TouchInput
{
	namespace
	{
		HWND             g_window = nullptr;
		WNDPROC          g_original = nullptr;
		std::mutex       g_lock;
		std::vector<Event> g_queue;

		// window-thread state
		float         g_lastX = -1, g_lastY = -1;   // last cursor position
		std::uint32_t g_lastJumpMs = 0;            // last time the cursor jumped like a finger
		std::uint32_t g_lastPointerMs = 0;         // last WM_POINTER message
		bool          g_mouseDown = false;
		bool          g_downIsTouch = false;
		std::uint32_t g_moveLogCount = 0;

		std::atomic<bool>          g_fingerDown{ false };
		std::atomic<std::uint32_t> g_fingerUpMs{ 0 };

		constexpr UINT kPointerUpdate = 0x0245;
		constexpr UINT kPointerDown = 0x0246;
		constexpr UINT kPointerUp = 0x0247;
		constexpr UINT kTouch = 0x0240;
		constexpr std::uint32_t kJumpWindowMs = 80;     // a jump this recent makes the next press a finger
		constexpr std::uint32_t kPointerWindowMs = 500; // pointer messages this recent own the stream

		void Push(Type a_type, float a_x, float a_y, bool a_touch)
		{
			std::scoped_lock l{ g_lock };
			if (g_queue.size() > 512) {  // the game thread stopped draining (loading screen): keep it bounded
				g_queue.erase(g_queue.begin(), g_queue.begin() + 256);
			}
			g_queue.push_back({ a_type, a_x, a_y, NowMs(), a_touch });
		}

		void SetFinger(bool a_down)
		{
			g_fingerDown = a_down;
			if (!a_down) {
				g_fingerUpMs = NowMs();
			}
		}

		void OnMouse(UINT a_msg, LPARAM a_lParam)
		{
			const auto x = static_cast<float>(static_cast<short>(LOWORD(a_lParam)));
			const auto y = static_cast<float>(static_cast<short>(HIWORD(a_lParam)));
			const auto extra = static_cast<std::uintptr_t>(::GetMessageExtraInfo());
			const auto now = NowMs();
			const auto& cfg = Config::Get();
			const bool pointerOwned = now - g_lastPointerMs < kPointerWindowMs;

			switch (a_msg) {
			case WM_MOUSEMOVE:
				if (g_lastX >= 0 && Gestures::IsTouchJump(g_lastX, g_lastY, x, y, cfg.touchJumpPx)) {
					g_lastJumpMs = now;
				}
				g_lastX = x;
				g_lastY = y;
				if (g_mouseDown && !pointerOwned) {
					Push(Type::kMove, x, y, g_downIsTouch);
					if (cfg.logInput && (++g_moveLogCount % 30) == 1) {
						REX::INFO("input: drag ({}, {}) extra={:08X}", x, y, extra);
					}
				}
				break;
			case WM_LBUTTONDOWN:
				{
					const bool jumped = now - g_lastJumpMs < kJumpWindowMs;
					g_downIsTouch = Gestures::IsTouchSignature(extra) || jumped;
					g_mouseDown = true;
					g_lastX = x;
					g_lastY = y;
					g_moveLogCount = 0;
					if (g_downIsTouch) {
						SetFinger(true);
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

		void OnPointer(HWND a_wnd, UINT a_msg, WPARAM a_wParam, LPARAM a_lParam)
		{
			POINT pt{ static_cast<short>(LOWORD(a_lParam)), static_cast<short>(HIWORD(a_lParam)) };  // screen coords
			::ScreenToClient(a_wnd, &pt);
			const auto x = static_cast<float>(pt.x);
			const auto y = static_cast<float>(pt.y);
			g_lastPointerMs = NowMs();
			const auto& cfg = Config::Get();
			switch (a_msg) {
			case kPointerDown:
				SetFinger(true);
				g_moveLogCount = 0;
				Push(Type::kDown, x, y, true);
				if (cfg.logInput) {
					REX::INFO("input: POINTER down id={} ({}, {})", LOWORD(a_wParam), x, y);
				}
				break;
			case kPointerUpdate:
				if (g_fingerDown) {
					Push(Type::kMove, x, y, true);
					if (cfg.logInput && (++g_moveLogCount % 15) == 1) {
						REX::INFO("input: POINTER move ({}, {})", x, y);
					}
				}
				break;
			case kPointerUp:
				SetFinger(false);
				Push(Type::kUp, x, y, true);
				if (cfg.logInput) {
					REX::INFO("input: POINTER up id={} ({}, {})", LOWORD(a_wParam), x, y);
				}
				break;
			default:
				break;
			}
		}

		LRESULT CALLBACK WndProc(HWND a_wnd, UINT a_msg, WPARAM a_wParam, LPARAM a_lParam)
		{
			switch (a_msg) {
			case WM_MOUSEMOVE:
			case WM_LBUTTONDOWN:
			case WM_LBUTTONUP:
				OnMouse(a_msg, a_lParam);
				break;
			case kPointerDown:
			case kPointerUpdate:
			case kPointerUp:
				OnPointer(a_wnd, a_msg, a_wParam, a_lParam);
				// Wine already turns the finger into a real mouse click (it arrives right after POINTER down).
				// Passing the pointer message on lets DefWindowProc promote it into a SECOND click
				// (extra info FF5157xx, sent all at once on release), so one tap would press twice.
				if (Config::Get().swallowPointer) {
					return 0;
				}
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
		g_window = wnd;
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
		a_out.insert(a_out.end(), g_queue.begin(), g_queue.end());
		g_queue.clear();
	}

	bool FingerActive(std::uint32_t a_holdMs)
	{
		return g_fingerDown || NowMs() - g_fingerUpMs < a_holdMs;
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
