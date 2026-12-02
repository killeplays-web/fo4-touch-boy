#include "Hooks.h"

#include "Config.h"
#include "TouchInput.h"

#include <RE/I/InputEvent.h>
#include <RE/I/INPUT_DEVICE.h>
#include <RE/P/PlayerControls.h>

#include <array>

// Outside touch menus, a tap on the Deck is a left click (fires the weapon) and a drag is mouse look.
// PlayerControls receives the whole input queue; while a finger is on the screen we hand it the queue
// without the mouse events, then put the queue back as it was for everyone else.
namespace Menus { bool LoadingPreviewActive(); }
namespace InputBlock
{
	namespace
	{
		Receiver_t g_original = nullptr;

		bool ShouldBlock()
		{
			const auto& cfg = Config::Get();
			if (!cfg.enabled || Menus::AnyTouchMenuOpen()) {
				return false;
			}
			switch (cfg.gameplayMouse) {
			case Config::GameplayMouse::kBlockAll:
				return true;
			case Config::GameplayMouse::kBlockTouch:
				return TouchInput::FingerActive(cfg.touchHoldMs);
			default:
				return false;
			}
		}

		void Hooked(RE::BSInputEventReceiver* a_this, const RE::InputEvent* a_queue)
		{
			if (!a_queue || !ShouldBlock()) {
				g_original(a_this, a_queue);
				return;
			}
			const auto removed = CallWithoutMouse(g_original, a_this, a_queue);
			static std::uint32_t logged = 0;
			if (removed && Config::Get().logInput && logged < 50) {
				++logged;
				REX::INFO("gameplay: blocked {} touch mouse event(s)", removed);
			}
		}
	}

	// Hand a receiver the queue without mouse events, then put the queue back as it was for everyone else.
	std::uint32_t CallWithoutMouse(Receiver_t a_fn, RE::BSInputEventReceiver* a_this, const RE::InputEvent* a_queue)
	{
		struct Link
		{
			RE::InputEvent* event;
			RE::InputEvent* next;
		};
		std::array<Link,512> saved;
		std::size_t count=0;
		struct Restore {const Link* links;std::size_t count;~Restore(){for(std::size_t i=0;i<count;++i) links[i].event->next=links[i].next;}};
		RE::InputEvent* head = nullptr;
		RE::InputEvent* tail = nullptr;
		std::uint32_t   removed = 0;
		for (auto* e = const_cast<RE::InputEvent*>(a_queue); e; e = e->next) {
			// Do not mutate an oversized or cyclic queue; let the engine own it.
			if(count==saved.size()) {a_fn(a_this,a_queue);return 0;}
			saved[count++]={e,e->next};
		}
		Restore restore{saved.data(),count};
		for (std::size_t i=0;i<count;++i) {
			const auto& link=saved[i];
			if (*link.event->device == RE::INPUT_DEVICE::kMouse || (Menus::LoadingPreviewActive() &&
				*link.event->eventType==RE::INPUT_EVENT_TYPE::kCursorMove)) {
				++removed;
				continue;
			}
			if (tail) {
				tail->next = link.event;
			} else {
				head = link.event;
			}
			tail = link.event;
		}
		if (tail) {
			tail->next = nullptr;
		}
		a_fn(a_this, head);  // null when everything was mouse, as for an empty frame
		return removed;
	}

	void Install()
	{
		auto* controls = RE::PlayerControls::GetSingleton();
		if (!controls) {
			REX::ERROR("gameplay: PlayerControls not available; touches will reach gameplay");
			return;
		}
		// PlayerControls' first base is BSInputEventReceiver; slot 0 is PerformInputProcessing
		g_original = Hooks::PatchVfunc<Receiver_t>(controls, 0, &Hooked);
		REX::INFO("gameplay: mouse filter {}", g_original ? "installed" : "NOT installed");
	}
}
