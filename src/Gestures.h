#pragma once

// Single-finger gesture recognizer. Pure C++ (no game headers) so it is unit-tested on its own.
//
// The Steam Deck delivers a touch to the game as an absolute mouse position plus a left button,
// so one finger is all there is: down, move, up. From that this produces:
//   Begin     - finger down (position)
//   DragStart - finger moved past the slop distance; the press is now a drag, not a tap
//   Drag      - incremental movement while dragging (dx, dy in screen pixels)
//   End       - finger up; carries release velocity (px/s) and whether it was a drag
//   Tap       - finger up without becoming a drag, within the tap time
//   LongPress - finger held still past the long-press time (fired once, while still down)

#include <cmath>
#include <algorithm>
#include <cstdint>
#include <array>
#include <cassert>
#include <cstddef>

namespace Gestures
{
	struct Settings
	{
		float         slopPx{ 12.0f };        // movement before a press becomes a drag
		std::uint32_t tapMaxMs{ 350 };        // longest press still counted as a tap
		std::uint32_t longPressMs{ 550 };     // hold time for a long press
		std::uint32_t velocityWindowMs{ 80 }; // samples used for the release velocity
	};

	enum class Kind
	{
		Begin,
		DragStart,
		Drag,
		End,
		Tap,
		LongPress
	};

	struct Action
	{
		Kind  kind;
		float x{ 0 };   // current position
		float y{ 0 };
		float dx{ 0 };  // Drag: delta since the previous Drag
		float dy{ 0 };
		float vx{ 0 };  // End: release velocity, px/s
		float vy{ 0 };
		bool  dragged{ false };  // End: the press became a drag
	};

	// A call emits at most DragStart + Drag + End, or End + Tap.
	// Return by value without allocating on the input thread.
	class ActionBatch
	{
	public:
		Action* begin() noexcept { return _data.data(); }
		Action* end() noexcept { return begin()+_size; }
		const Action* begin() const noexcept { return _data.data(); }
		const Action* end() const noexcept { return begin()+_size; }
		[[nodiscard]] std::size_t size() const noexcept { return _size; }
		[[nodiscard]] bool empty() const noexcept { return _size==0; }
		void push_back(Action action) noexcept {
			assert(_size<_data.size());
			if(_size<_data.size()) _data[_size++]=action;
		}
	private:
		std::array<Action,3> _data{};
		std::size_t _size=0;
	};

	class Recognizer
	{
	public:
		explicit Recognizer(Settings a_settings = {}) :
			_s(a_settings)
		{}

		void SetSettings(const Settings& a_settings) { _s = a_settings; }
		void Reset() noexcept { _down=_dragging=_longFired=false;_samples.clear(); }
		[[nodiscard]] bool Down() const noexcept { return _down; }
		[[nodiscard]] bool Dragging() const noexcept { return _dragging; }

		ActionBatch OnDown(float a_x, float a_y, std::uint32_t a_ms)
		{
			ActionBatch out;
			// Missing release: do not synthesize a tap or fling.
			_down = true;
			_dragging = false;
			_longFired = false;
			_startX = _lastX = a_x;
			_startY = _lastY = a_y;
			_startMs = a_ms;
			_samples.clear();
			_samples.push_back({ a_x, a_y, a_ms });
			out.push_back({ Kind::Begin, a_x, a_y });
			return out;
		}

		ActionBatch OnMove(float a_x, float a_y, std::uint32_t a_ms)
		{
			ActionBatch out;
			if (!_down) {
				return out;
			}
			Sample(a_x, a_y, a_ms);
			if (!_dragging) {
				if (Distance(a_x - _startX, a_y - _startY) < _s.slopPx) {
					CheckLong(a_ms, out);
					return out;
				}
				_dragging = true;
				out.push_back({ Kind::DragStart, a_x, a_y });
				// The slop distance itself is part of the drag, so content follows the finger exactly.
				out.push_back({ Kind::Drag, a_x, a_y, a_x - _startX, a_y - _startY });
			} else {
				if(a_x!=_lastX || a_y!=_lastY) out.push_back({ Kind::Drag, a_x, a_y, a_x - _lastX, a_y - _lastY });
			}
			_lastX = a_x;
			_lastY = a_y;
			return out;
		}

		// Call regularly (each frame) so a long press fires without movement.
		ActionBatch OnTick(std::uint32_t a_ms)
		{
			ActionBatch out;
			if (_down && !_dragging) {
				CheckLong(a_ms, out);
			}
			return out;
		}

		ActionBatch OnUp(float a_x, float a_y, std::uint32_t a_ms)
		{
			ActionBatch out;
			if (!_down) {
				return out;
			}
			out = OnMove(a_x, a_y, a_ms);

			Action end{ Kind::End, a_x, a_y };
			end.dragged = _dragging;
			if (_dragging) {
				Velocity(a_ms, end.vx, end.vy);
			}
			out.push_back(end);
			if (!_dragging && !_longFired && a_ms - _startMs <= _s.tapMaxMs) {
				out.push_back({ Kind::Tap, a_x, a_y });
			}
			_down = false;
			_dragging = false;
			_samples.clear();
			return out;
		}

	private:
		struct Point
		{
			float         x, y;
			std::uint32_t ms;
		};

		static float Distance(float a_dx, float a_dy) { return std::sqrt(a_dx * a_dx + a_dy * a_dy); }

		void Sample(float a_x, float a_y, std::uint32_t a_ms)
		{
			if(!_samples.empty() && _samples.back().ms==a_ms) _samples.back()={a_x,a_y,a_ms};
			else _samples.push_back({ a_x, a_y, a_ms });
			while (_samples.size() > 2 && (a_ms - _samples.front().ms > _s.velocityWindowMs || _samples.size()>128)) {
				_samples.pop_front();
			}
		}

		void Velocity(std::uint32_t a_ms, float& a_vx, float& a_vy) const
		{
			a_vx = a_vy = 0;
			if (_samples.size() < 2) {
				return;
			}
			const auto& first = _samples.front();
			const auto& last = _samples.back();
			// a finger that stopped before lifting has no fling
			if (a_ms - last.ms > _s.velocityWindowMs) {
				return;
			}
			const auto dt = static_cast<float>(last.ms - first.ms) / 1000.0f;
			// Wine can deliver a batch of events with nearly identical times.
			// Never turn a sub-24ms burst or a stale sample into momentum.
			if (dt < 0.024f || dt > 0.12f) {
				return;
			}
			a_vx = (last.x - first.x) / dt;
			a_vy = (last.y - first.y) / dt;
			const float speed=std::hypot(a_vx,a_vy);
			if(!std::isfinite(speed)) {a_vx=a_vy=0;return;}
			if(speed>1600.0f) {a_vx*=1600.0f/speed;a_vy*=1600.0f/speed;}
		}

		void CheckLong(std::uint32_t a_ms, ActionBatch& a_out)
		{
			if (!_longFired && a_ms - _startMs >= _s.longPressMs) {
				_longFired = true;
				a_out.push_back({ Kind::LongPress, _lastX, _lastY });
			}
		}

		Settings          _s;
		bool              _down{ false };
		bool              _dragging{ false };
		bool              _longFired{ false };
		float             _startX{ 0 }, _startY{ 0 };
		float             _lastX{ 0 }, _lastY{ 0 };
		std::uint32_t     _startMs{ 0 };
		// One temporary extra slot preserves the old push-then-prune order.
		class SampleRing {
		public:
			void clear() noexcept { _first=_size=0; }
			std::size_t size() const noexcept { return _size; }
			bool empty() const noexcept { return _size==0; }
			Point& back() noexcept { return _data[(_first+_size-1)%_data.size()]; }
			const Point& back() const noexcept { return _data[(_first+_size-1)%_data.size()]; }
			const Point& front() const noexcept { return _data[_first]; }
			void push_back(Point p) noexcept {
				assert(_size<_data.size());
				_data[(_first+_size)%_data.size()]=p;++_size;
			}
			void pop_front() noexcept { _first=(_first+1)%_data.size();--_size; }
		private:
			std::array<Point,129> _data{};
			std::size_t _first=0,_size=0;
		} _samples;
	};

	// Heuristic for "this mouse event is a finger": on the Deck a touch arrives as the cursor
	// jumping straight to the finger, then the button. Windows also marks touch-promoted mouse
	// messages with a signature in GetMessageExtraInfo (Wine may or may not set it).
	inline bool IsTouchSignature(std::uintptr_t a_extraInfo) noexcept
	{
		return (a_extraInfo & 0xFFFFFF00) == 0xFF515700;
	}

	inline bool IsTouchJump(float a_fromX, float a_fromY, float a_toX, float a_toY, float a_jumpPx) noexcept
	{
		const auto dx = a_toX - a_fromX;
		const auto dy = a_toY - a_fromY;
		return dx * dx + dy * dy >= a_jumpPx * a_jumpPx;
	}
}
