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

		bool CursorTakesFinger(const std::string& a_menu)
		{
			const auto& cfg = Config::Get();
			if (!cfg.enabled || cfg.cursorMode != Config::CursorMode::kOverride || !g_haveFinger) {
				return false;
			}
			if (a_menu == "PipboyMenu" && !cfg.pipboyCursor) {
				return false;  // the Pip-Boy is drawn on the 3D wrist model: screen position != Pip-Boy position
			}
			return TouchInput::FingerActive(cfg.touchHoldMs);
		}

		void MoveCursorToFinger(RE::MenuCursor* a_cursor)
		{
			const auto size = TouchInput::GetClientSize();
			if (size.w <= 0 || size.h <= 0) {
				return;
			}
			const auto spanX = static_cast<float>(a_cursor->maxCursorX - a_cursor->minCursorX);
			const auto spanY = static_cast<float>(a_cursor->maxCursorY - a_cursor->minCursorY);
			const auto x = a_cursor->minCursorX + static_cast<std::int32_t>(g_fingerX / size.w * spanX);
			const auto y = a_cursor->minCursorY + static_cast<std::int32_t>(g_fingerY / size.h * spanY);
			if (Config::Get().logInput && g_overrideLogs < 60) {
				++g_overrideLogs;
				REX::INFO("cursor: finger ({}, {}) of {}x{} -> cursor ({}, {}) [was ({}, {}), range x {}..{} y {}..{}]",
					g_fingerX, g_fingerY, size.w, size.h, x, y, a_cursor->cursorPosX, a_cursor->cursorPosY,
					a_cursor->minCursorX, a_cursor->maxCursorX, a_cursor->minCursorY, a_cursor->maxCursorY);
			}
			a_cursor->cursorPosX = x;
			a_cursor->cursorPosY = y;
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
				MoveCursorToFinger(a_cursor);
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
				const bool ok = Bridge::Send(a_top.menu, kind, a.x, a.y, a.dx, a.dy, a.vx, a.vy, size.w, size.h);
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
