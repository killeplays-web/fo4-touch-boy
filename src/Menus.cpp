#include "Hooks.h"

#include "Config.h"
#include "Gestures.h"
#include "TouchInput.h"

#include <RE/M/MenuCursor.h>
#include <RE/M/MouseMoveEvent.h>
#include <RE/C/CursorMoveEvent.h>
#include <RE/M/MenuOpenCloseEvent.h>
#include <RE/U/UI.h>
#include <RE/B/ButtonEvent.h>
#include <RE/L/LockpickingMenu.h>

#include <cmath>
#include <numbers>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <set>

namespace Menus
{
	namespace
	{
		using UIInput_t = void (*)(RE::BSInputEventReceiver*, const RE::InputEvent*);
		using MouseMove_t = void (*)(RE::MenuCursor*, const RE::MouseMoveEvent*);
		using CursorMove_t = void (*)(RE::MenuCursor*, const RE::CursorMoveEvent*);

		UIInput_t    g_uiInput = nullptr;
		MouseMove_t  g_mouseMove = nullptr;
		CursorMove_t g_cursorMove = nullptr;

		std::mutex            g_openLock;
		std::set<std::string> g_open;  // touch menus currently open
		std::atomic<int>      g_openCount{ 0 };

		Gestures::Recognizer       g_gestures;
		std::string                g_gestureMenu;  // menu the current gesture started in
		std::vector<TouchInput::Event> g_events;

		// finger position from the latest touch event, client pixels (game thread)
		bool  g_haveFinger = false;
		float g_fingerX = 0, g_fingerY = 0;
		bool  g_forcedOS = false;
		bool  g_savedForceOS = false;
		int   g_overrideLogs = 0;
		std::atomic<bool> g_inject{ false };

		// lockpicking
		using Advance_t = void (*)(RE::IMenu*, float, std::uint64_t);
		Advance_t g_lockAdvance = nullptr;
		bool      g_turning = false;       // the plugin is holding the lock turned
		bool      g_turnHold = false;      // ... because one finger is held still (single-touch fallback)
		bool      g_turnSecond = false;    // ... because a second finger is on the screen
		int       g_lockLogs = 0;

		bool CursorTakesFinger(const std::string& a_menu)
		{
			const auto& cfg = Config::Get();
			float x, y;
			if (!cfg.enabled || cfg.cursorMode != Config::CursorMode::kOverride || !TouchInput::LastFinger(x, y)) {
				return false;
			}
			if (a_menu == "PipboyMenu" && !cfg.pipboyCursor) {
				return false;  // the Pip-Boy is drawn on the 3D wrist model: screen position != Pip-Boy position
			}
			return TouchInput::FingerActive(cfg.touchHoldMs);
		}

		void MoveCursorToFinger(RE::MenuCursor* a_cursor, const std::string& a_menu)
		{
			const auto size = TouchInput::GetClientSize();
			float fx = g_fingerX, fy = g_fingerY;
			TouchInput::LastFinger(fx, fy);  // straight from the window: never a frame behind
			if (size.w <= 0 || size.h <= 0) {
				return;
			}
			const bool log = Config::Get().logInput && g_overrideLogs < 60;
			std::int32_t x, y;
			if (ScreenMap::Is3DMenu(a_menu)) {
				// Pip-Boy and terminals are drawn on a 3D screen; their cursor works in menu coordinates
				// (e.g. Pip-Boy centre 437,350 of 876x700).
				float mx, my;
				if (!ScreenMap::Map(a_menu, fx, fy, size.w, size.h, mx, my, log)) {
					return;  // finger is not on the screen: leave the cursor where it is
				}
				x = static_cast<std::int32_t>(std::lround(mx));
				y = static_cast<std::int32_t>(std::lround(my));
			} else {
				const auto spanX = static_cast<float>(a_cursor->maxCursorX - a_cursor->minCursorX);
				const auto spanY = static_cast<float>(a_cursor->maxCursorY - a_cursor->minCursorY);
				x = a_cursor->minCursorX + static_cast<std::int32_t>(fx / size.w * spanX);
				y = a_cursor->minCursorY + static_cast<std::int32_t>(fy / size.h * spanY);
			}
			if (log) {
				++g_overrideLogs;
				REX::INFO("cursor: finger ({}, {}) of {}x{} -> cursor ({}, {}) in {} [was ({}, {}), range x {}..{} y {}..{}]",
					fx, fy, size.w, size.h, x, y, a_menu, a_cursor->cursorPosX, a_cursor->cursorPosY,
					a_cursor->minCursorX, a_cursor->maxCursorX, a_cursor->minCursorY, a_cursor->maxCursorY);
			}
			a_cursor->cursorPosX = x;
			a_cursor->cursorPosY = y;
		}

		// ---- lockpicking: the finger aims the pick (angle around the lock), holding still turns the lock ----
		void LockpickAim(RE::LockpickingMenu* a_menu, float a_x, float a_y)
		{
			const auto size = TouchInput::GetClientSize();
			const float dx = a_x - size.w * 0.5f;
			const float dy = a_y - size.h * 0.5f;
			if (std::hypot(dx, dy) < 30.0f) {
				return;  // too close to the lock's centre for a stable angle
			}
			// 0 = straight up, positive = to the right, like the pick's own angle
			float deg = std::atan2(dx, -dy) * 180.0f / std::numbers::pi_v<float>;
			deg = std::clamp(deg, -90.0f, 90.0f);
			if (Config::Get().logInput && g_lockLogs < 40) {
				++g_lockLogs;
				REX::INFO("lockpick: aim finger ({}, {}) -> {:.1f} deg (pickAngle was {:.2f}, lockAngle {:.2f}, sweet spot {:.2f}+-{:.2f}, turning {})",
					a_x, a_y, deg, a_menu->pickAngle, a_menu->lockAngle, a_menu->sweetSpotCenter, a_menu->sweetSpotLength,
					a_menu->turningLock);
			}
			if (!a_menu->turningLock && !a_menu->animating) {
				a_menu->pickAngle = deg;
			}
		}

		void UpdateTurning(RE::LockpickingMenu* a_lock, const char* a_why)
		{
			const bool turning = g_turnHold || g_turnSecond;
			if (turning == g_turning) {
				return;
			}
			g_turning = turning;
			if (!turning && a_lock) {
				a_lock->turningLock = false;
			}
			REX::INFO("lockpick: {} -> {} the lock (lockAngle {:.2f}, pickAngle {:.2f})", a_why,
				turning ? "turning" : "released", a_lock ? a_lock->lockAngle : 0.0f, a_lock ? a_lock->pickAngle : 0.0f);
		}

		// First finger: drag the bobby pin (it points from the lock toward the finger).
		// Second finger anywhere: hold to turn the lock, lift to stop. Holding the first finger still also
		// turns it, for when only one finger reaches the game.
		void Lockpick(RE::IMenu* a_menu, const Gestures::Action& a_action)
		{
			auto* lock = static_cast<RE::LockpickingMenu*>(a_menu);
			switch (a_action.kind) {
			case Gestures::Kind::Begin:
			case Gestures::Kind::Drag:
				if (!g_turning) {
					LockpickAim(lock, a_action.x, a_action.y);
				}
				break;
			case Gestures::Kind::LongPress:
				if (Config::Get().lockpickHoldToTurn && !g_turnSecond) {
					g_turnHold = true;
					UpdateTurning(lock, "pin finger held still");
				}
				break;
			case Gestures::Kind::End:
				g_turnHold = false;
				UpdateTurning(lock, "pin finger lifted");
				break;
			default:
				break;
			}
		}

		void LockpickSecondFinger(RE::IMenu* a_menu, const TouchInput::Event& a_event)
		{
			auto* lock = static_cast<RE::LockpickingMenu*>(a_menu);
			if (a_event.type == TouchInput::Type::kDown) {
				g_turnSecond = true;
				UpdateTurning(lock, "second finger down");
			} else if (a_event.type == TouchInput::Type::kUp) {
				g_turnSecond = false;
				UpdateTurning(lock, "second finger lifted");
			}
		}

		void TickGestures();
		void UpdateMenuState(const Top& a_top);

		// Per frame while lockpicking: long presses need time to pass, and the turn is held every frame.
		void HookedLockAdvance(RE::IMenu* a_menu, float a_delta, std::uint64_t a_time)
		{
			TickGestures();
			if (g_turning) {
				static_cast<RE::LockpickingMenu*>(a_menu)->turningLock = true;  // held every frame while a finger turns it
			}
			g_lockAdvance(a_menu, a_delta, a_time);
		}

		// The game moves its menu cursor by the mouse's relative motion. While a finger is down, throw that
		// motion away and put the cursor where the finger is, then let the game run its normal cursor update
		// with a zero delta so menus are told about the new position.
		void HookedMouseMove(RE::MenuCursor* a_cursor, const RE::MouseMoveEvent* a_event)
		{
			const auto top = TopTouchMenu();
			static int logged = 0;
			if (a_event && Config::Get().logInput && logged < 80 && TouchInput::FingerActive(Config::Get().touchHoldMs)) {
				++logged;
				REX::INFO("cursor: game mouse move ({}, {}) with finger down; cursor ({}, {}) in {}", a_event->mouseInputX,
					a_event->mouseInputY, a_cursor->cursorPosX, a_cursor->cursorPosY, top.menu ? top.name : "no touch menu");
			}
			if (a_event && top.menu && CursorTakesFinger(top.name)) {
				auto* ev = const_cast<RE::MouseMoveEvent*>(a_event);
				const auto dx = ev->mouseInputX;
				const auto dy = ev->mouseInputY;
				ev->mouseInputX = 0;
				ev->mouseInputY = 0;
				MoveCursorToFinger(a_cursor, top.name);
				g_mouseMove(a_cursor, a_event);
				ev->mouseInputX = dx;  // the event is shared with other input users
				ev->mouseInputY = dy;
				return;
			}
			g_mouseMove(a_cursor, a_event);
		}

		void HookedCursorMove(RE::MenuCursor* a_cursor, const RE::CursorMoveEvent* a_event)
		{
			static int logged = 0;
			if (a_event && Config::Get().logInput && logged < 20) {
				++logged;
				REX::INFO("cursor: CursorMoveEvent ({}, {})", a_event->cursorPosX, a_event->cursorPosY);
			}
			g_cursorMove(a_cursor, a_event);
		}

		void Dispatch(const Top& a_top, const std::vector<Gestures::Action>& a_actions)
		{
			static const char* kNames[] = { "begin", "dragStart", "drag", "end", "tap", "longPress" };
			const auto size = TouchInput::GetClientSize();
			for (const auto& a : a_actions) {
				const auto* kind = kNames[static_cast<int>(a.kind)];
				if (a.kind == Gestures::Kind::Begin && a_top.name == "PipboyMenu") {
					Probe::OnPipboyTap(a.x, a.y, size.w, size.h);
				}
				if (a_top.name == "LockpickingMenu" && Config::Get().lockpickTouch) {
					Lockpick(a_top.menu, a);
				}
				bool ok = false;
				float mx, my, px, py;
				const auto& cfg = Config::Get();
				if (ScreenMap::Is3DMenu(a_top.name) &&
					ScreenMap::Map(a_top.name, a.x, a.y, size.w, size.h, mx, my, false) &&
					ScreenMap::Map(a_top.name, a.x - a.dx, a.y - a.dy, size.w, size.h, px, py, false)) {
					// 3D screen: the bridge gets menu coordinates (as if the menu filled a window of its own size)
					const auto& tune = a_top.name == "PipboyMenu" ? cfg.pipboy : cfg.terminal;
					const float moved = std::hypot(a.dx, a.dy);
					const float ratio = moved > 0.5f ? std::hypot(mx - px, my - py) / moved : 1.0f;
					ok = Bridge::Send(a_top.menu, kind, mx, my, mx - px, my - py, a.vx * ratio, a.vy * ratio, tune.menuW, tune.menuH);
				} else {
					ok = Bridge::Send(a_top.menu, kind, a.x, a.y, a.dx, a.dy, a.vx, a.vy, size.w, size.h);
				}
				if (Config::Get().logInput && a.kind != Gestures::Kind::Drag) {
					REX::INFO("gesture: {} in {} at ({}, {}) v=({}, {}){}", kind, a_top.name, a.x, a.y, a.vx, a.vy,
						ok ? "" : " [no bridge in this menu]");
				}
			}
		}

		// Once per frame on the game thread, before the UI processes input.
		void ProcessTouch()
		{
			g_events.clear();
			TouchInput::Drain(g_events);
			const auto top = TopTouchMenu();
			const auto now = TouchInput::NowMs();
			UpdateMenuState(top);

			if (!top.menu || top.name != g_gestureMenu) {
				if (g_gestures.Down()) {  // menu closed or changed mid-gesture: end it quietly
					g_gestures = Gestures::Recognizer(Config::Get().gestures);
				}
				g_gestureMenu = top.menu ? top.name : std::string{};
			}

			for (const auto& e : g_events) {
				if (!e.touch) {
					continue;  // real mouse / trackpad: the game handles it as always
				}
				if (!e.primary) {
					// extra fingers: only lockpicking uses them (second finger turns the lock)
					if (top.menu && top.name == "LockpickingMenu" && Config::Get().lockpickTouch) {
						LockpickSecondFinger(top.menu, e);
					}
					continue;
				}
				g_haveFinger = true;
				g_fingerX = e.x;
				g_fingerY = e.y;
				if (!top.menu || !Config::Get().enabled) {
					continue;
				}
				std::vector<Gestures::Action> actions;
				switch (e.type) {
				case TouchInput::Type::kDown:
					g_overrideLogs = std::min(g_overrideLogs, 50);  // log the first moves of each touch
					actions = g_gestures.OnDown(e.x, e.y, e.ms);
					break;
				case TouchInput::Type::kMove:
					actions = g_gestures.OnMove(e.x, e.y, e.ms);
					break;
				case TouchInput::Type::kUp:
					actions = g_gestures.OnUp(e.x, e.y, e.ms);
					break;
				}
				Dispatch(top, actions);
			}
			if (top.menu) {
				Dispatch(top, g_gestures.OnTick(now));
			}
		}

		void TickGestures()
		{
			const auto top = TopTouchMenu();
			if (top.menu && top.name == g_gestureMenu) {
				Dispatch(top, g_gestures.OnTick(TouchInput::NowMs()));
			}
		}

		void UpdateMenuState(const Top& a_top)
		{
			const auto& cfg = Config::Get();
			g_inject = a_top.menu && cfg.injectClicks && a_top.name != "LockpickingMenu" &&
			           (!ScreenMap::Is3DMenu(a_top.name) || cfg.pipboyCursor);
			if (a_top.menu && a_top.name == "LockpickingMenu" && !g_lockAdvance && cfg.lockpickTouch) {
				g_lockAdvance = Hooks::PatchVfunc<Advance_t>(a_top.menu, 4, &HookedLockAdvance);  // IMenu::AdvanceMovie
				REX::INFO("lockpick: per-frame hook {}", g_lockAdvance ? "installed" : "NOT installed");
			}
		}

		// What the game itself receives from the mouse while a finger is on the screen.
		void LogGameMouse(const RE::InputEvent* a_queue)
		{
			static int logged = 0;
			if (!Config::Get().logInput || logged >= 120 || !TouchInput::FingerActive(Config::Get().touchHoldMs)) {
				return;
			}
			for (auto* e = a_queue; e && logged < 120; e = e->next) {
				if (*e->device != RE::INPUT_DEVICE::kMouse) {
					continue;
				}
				if (const auto* b = e->As<RE::ButtonEvent>()) {
					++logged;
					REX::INFO("game: mouse button {} value {} held {:.3f} ('{}')", b->QIDCode(), b->value, b->heldDownSecs,
						b->QRawUserEvent().c_str());
				}
			}
		}

		void HookedUIInput(RE::BSInputEventReceiver* a_this, const RE::InputEvent* a_queue)
		{
			LogGameMouse(a_queue);
			ProcessTouch();
			g_uiInput(a_this, a_queue);
		}

		void LogCursor(const char* a_why)
		{
			if (auto* c = RE::MenuCursor::GetSingleton()) {
				const auto size = TouchInput::GetClientSize();
				REX::INFO("cursor ({}): pos ({}, {}) range x {}..{} y {}..{} forceOS={} client {}x{}", a_why,
					c->cursorPosX, c->cursorPosY, c->minCursorX, c->maxCursorX, c->minCursorY, c->maxCursorY,
					c->forceOSCursorPos, size.w, size.h);
			}
		}

		void ApplyForceOS(bool a_anyOpen)
		{
			auto* c = RE::MenuCursor::GetSingleton();
			if (!c || Config::Get().cursorMode != Config::CursorMode::kForceOS) {
				return;
			}
			if (a_anyOpen && !g_forcedOS) {
				g_savedForceOS = c->forceOSCursorPos;
				c->forceOSCursorPos = true;
				g_forcedOS = true;
			} else if (!a_anyOpen && g_forcedOS) {
				c->forceOSCursorPos = g_savedForceOS;
				g_forcedOS = false;
			}
		}

		class MenuSink : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& a_event,
				RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
			{
				const std::string name{ a_event.menuName.c_str() };
				if (!Config::IsTouchMenu(name)) {
					return RE::BSEventNotifyControl::kContinue;
				}
				int count = 0;
				{
					std::scoped_lock l{ g_openLock };
					if (a_event.opening) {
						g_open.insert(name);
					} else {
						g_open.erase(name);
					}
					count = static_cast<int>(g_open.size());
				}
				g_openCount = count;
				if (count == 0) {
					g_inject = false;
					g_turning = g_turnHold = g_turnSecond = false;
				} else if (a_event.opening) {
					// ready for the very first tap, before the next input frame updates it
					const auto& cfg = Config::Get();
					g_inject = cfg.injectClicks && name != "LockpickingMenu" && (!ScreenMap::Is3DMenu(name) || cfg.pipboyCursor);
				}
				ApplyForceOS(count > 0);
				if (Config::Get().logInput) {
					REX::INFO("menu: {} {}", name, a_event.opening ? "opened" : "closed");
					if (a_event.opening) {
						LogCursor(name.c_str());
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};
		MenuSink g_menuSink;
	}

	Top TopTouchMenu()
	{
		if (g_openCount.load() == 0) {
			return {};
		}
		auto* ui = RE::UI::GetSingleton();
		if (!ui) {
			return {};
		}
		// menuStack is ordered bottom to top
		for (auto i = ui->menuStack.size(); i-- > 0;) {
			auto* menu = ui->menuStack[i].get();
			if (!menu || !menu->OnStack()) {
				continue;
			}
			std::string name{ menu->menuName.c_str() };
			if (Config::IsTouchMenu(name)) {
				return { menu, std::move(name) };
			}
			if (name == "Console" || name == "PauseMenu") {
				return {};  // something not touch-enabled is above: leave it alone
			}
		}
		return {};
	}

	bool InjectClicks()
	{
		return g_inject.load();
	}

	bool AnyTouchMenuOpen()
	{
		return g_openCount.load() > 0;
	}

	void Install()
	{
		g_gestures.SetSettings(Config::Get().gestures);
		auto* ui = RE::UI::GetSingleton();
		if (ui) {
			ui->RegisterSink<RE::MenuOpenCloseEvent>(&g_menuSink);
			// UI's first base is BSInputEventReceiver; slot 0 is PerformInputProcessing
			g_uiInput = Hooks::PatchVfunc<UIInput_t>(ui, 0, &HookedUIInput);
		}
		auto* cursor = RE::MenuCursor::GetSingleton();
		if (cursor) {
			// BSInputEventUser slots: 05 OnCursorMoveEvent, 06 OnMouseMoveEvent
			g_cursorMove = Hooks::PatchVfunc<CursorMove_t>(cursor, 5, &HookedCursorMove);
			g_mouseMove = Hooks::PatchVfunc<MouseMove_t>(cursor, 6, &HookedMouseMove);
		}
		REX::INFO("hooks: UI input={} cursor move={} mouse move={}", g_uiInput != nullptr, g_cursorMove != nullptr,
			g_mouseMove != nullptr);
		LogCursor("startup");
	}
}
