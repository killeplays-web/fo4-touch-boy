#include "Hooks.h"

#include "Config.h"

#include <F4SE/F4SE.h>
#include <Scaleform/G/GFx_MovieDef.h>
#include <Scaleform/G/GFx_Viewport.h>

#include <excpt.h>

#include <string>

// The Flash half of the mod is TouchBoyBridge.swf. It is loaded into each touch menu's movie as a child of
// the menu's root (a flash.display.Loader named "TouchBoyLoader"), so it works with whatever SWF is
// installed for that menu: vanilla, DEF_UI, PipboyTabs, or other replacers. The bridge finds lists and
// buttons under the finger at runtime instead of relying on fixed instance paths.
//
// Flash side API (the bridge calls these through root.f4se.plugins.FO4TouchBoy):
//   Log(text)         - a line in FO4TouchBoy.log
//   GetSettings()     - { flingFriction, logInput }
// Native -> bridge: content.onTouch(kind, x, y, dx, dy, vx, vy, clientW, clientH)

namespace Bridge
{
	namespace
	{
		constexpr auto kLoaderName = "TouchBoyLoader";
		constexpr auto kBridgeUrl = "TouchBoyBridge.swf";

		class LogFn : public Scaleform::GFx::FunctionHandler
		{
		public:
			void Call(const Params& a_params) override
			{
				static int logged = 0;
				if (a_params.argCount > 0 && a_params.args[0].IsString() && logged < 1000) {
					++logged;
					REX::INFO("bridge: {}", a_params.args[0].GetString());
				}
			}
		};

		class GetSettingsFn : public Scaleform::GFx::FunctionHandler
		{
		public:
			void Call(const Params& a_params) override
			{
				const auto& cfg = Config::Get();
				a_params.movie->CreateObject(a_params.retVal);
				a_params.retVal->SetMember("flingFriction", Scaleform::GFx::Value(static_cast<double>(cfg.flingFriction)));
				a_params.retVal->SetMember("logInput", Scaleform::GFx::Value(cfg.logInput));
			}
		};

		template <class T>
		void AddFunction(Scaleform::GFx::Movie* a_movie, Scaleform::GFx::Value* a_target, const char* a_name)
		{
			auto* fn = new T();
			Scaleform::GFx::Value value;
			a_movie->CreateFunction(&value, fn);
			a_target->SetMember(a_name, value);
			fn->Release();
		}

		// "Interface/ContainerMenu.swf" -> "ContainerMenu"
		std::string MovieName(Scaleform::GFx::Movie* a_movie)
		{
			const auto* def = a_movie ? a_movie->GetMovieDef() : nullptr;
			const char* url = def ? def->GetFileURL() : nullptr;
			if (!url) {
				return {};
			}
			std::string s{ url };
			if (const auto slash = s.find_last_of("/\\"); slash != std::string::npos) {
				s.erase(0, slash + 1);
			}
			if (const auto dot = s.find_last_of('.'); dot != std::string::npos) {
				s.resize(dot);
			}
			return s;
		}

		void Inject(Scaleform::GFx::Movie* a_movie, const std::string& a_name)
		{
			Scaleform::GFx::Value root;
			if (!a_movie->GetVariable(&root, "root") || !root.IsObject()) {
				REX::WARN("bridge: {} has no root to load into", a_name);
				return;
			}
			Scaleform::GFx::Value url(kBridgeUrl);
			Scaleform::GFx::Value request;
			a_movie->CreateObject(&request, "flash.net.URLRequest", &url, 1);
			Scaleform::GFx::Value loader;
			a_movie->CreateObject(&loader, "flash.display.Loader");
			if (!request.IsObject() || !loader.IsObject()) {
				REX::WARN("bridge: could not create a Loader in {}", a_name);
				return;
			}
			loader.SetMember("name", Scaleform::GFx::Value(kLoaderName));
			const bool added = root.Invoke("addChild", nullptr, &loader, 1);
			const bool loading = loader.Invoke("load", nullptr, &request, 1);
			REX::INFO("bridge: loading {} into {} (addChild={}, load={})", kBridgeUrl, a_name, added, loading);
		}

		bool OnMovie(Scaleform::GFx::Movie* a_movie, Scaleform::GFx::Value* a_f4seObj)
		{
			if (!a_movie || !a_f4seObj) {
				return false;
			}
			AddFunction<LogFn>(a_movie, a_f4seObj, "Log");
			AddFunction<GetSettingsFn>(a_movie, a_f4seObj, "GetSettings");
			const auto name = MovieName(a_movie);
			if (Config::Get().logInput) {
				REX::INFO("movie loaded: {}", name);
			}
			if (Config::Get().enabled && Config::IsTouchMenu(name)) {
				Inject(a_movie, name);
			}
			return true;
		}

		bool GetBridge(Scaleform::GFx::Movie* a_movie, Scaleform::GFx::Value* a_out)
		{
			Scaleform::GFx::Value root;
			if (!a_movie->GetVariable(&root, "root") || !root.IsObject()) {
				return false;
			}
			Scaleform::GFx::Value name(kLoaderName);
			Scaleform::GFx::Value loader;
			if (!root.Invoke("getChildByName", &loader, &name, 1) || !loader.IsObject()) {
				return false;
			}
			return loader.GetMember("content", a_out) && a_out->IsObject();
		}

		bool SendImpl(Scaleform::GFx::Movie* a_movie, const Scaleform::GFx::Value* a_args, std::size_t a_count)
		{
			Scaleform::GFx::Value bridge;
			if (!GetBridge(a_movie, &bridge)) {
				return false;
			}
			return bridge.Invoke("onTouch", nullptr, a_args, a_count);
		}

		// Menus can be torn down while input is still arriving; never let a bad movie pointer crash the game.
		// (No C++ objects in this function: MSVC does not allow __try together with object unwinding.)
		bool SafeSend(Scaleform::GFx::Movie* a_movie, const Scaleform::GFx::Value* a_args, std::size_t a_count)
		{
			__try {
				return SendImpl(a_movie, a_args, a_count);
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return false;
			}
		}
	}

	namespace
	{
		int TapImpl(Scaleform::GFx::Movie* a_movie, const Scaleform::GFx::Value* a_args)
		{
			Scaleform::GFx::Value bridge;
			if (!GetBridge(a_movie, &bridge)) {
				return -1;
			}
			Scaleform::GFx::Value result;
			if (!bridge.Invoke("tapAt", &result, a_args, 4)) {
				return -1;
			}
			if (result.IsInt()) {
				return result.GetInt();
			}
			if (result.IsUInt()) {
				return static_cast<int>(result.GetUInt());
			}
			return result.IsNumber() ? static_cast<int>(result.GetNumber()) : 0;
		}

		int SafeTap(Scaleform::GFx::Movie* a_movie, const Scaleform::GFx::Value* a_args)
		{
			__try {
				return TapImpl(a_movie, a_args);
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return -1;
			}
		}
	}

	int Tap(RE::IMenu* a_menu, float a_x, float a_y, float a_clientW, float a_clientH)
	{
		if (!a_menu || !a_menu->uiMovie) {
			return -1;
		}
		const Scaleform::GFx::Value args[]{
			Scaleform::GFx::Value(static_cast<double>(a_x)),
			Scaleform::GFx::Value(static_cast<double>(a_y)),
			Scaleform::GFx::Value(static_cast<double>(a_clientW)),
			Scaleform::GFx::Value(static_cast<double>(a_clientH)),
		};
		return SafeTap(a_menu->uiMovie.get(), args);
	}

	// A mouse click that only the Flash movie sees (Scaleform's own mouse state). The game's input devices
	// never see it, so its button prompts don't switch to keyboard and mouse.
	//   flat menus: a_x/a_y are client pixels; 3D menus (a_menuCoords): menu coordinates
	void FlashClick(RE::IMenu* a_menu, float a_x, float a_y, float a_clientW, float a_clientH, bool a_menuCoords)
	{
		if (!a_menu || !a_menu->uiMovie) {
			return;
		}
		auto* movie = a_menu->uiMovie.get();
		Scaleform::GFx::Viewport vp{};
		movie->GetViewport(&vp);
		float vx = 0, vy = 0;
		if (a_menuCoords) {
			const auto vis = movie->GetVisibleFrameRect();  // the part of the stage shown across the viewport
			const float vw = vis.x2 - vis.x1, vh = vis.y2 - vis.y1;
			if (vw <= 0 || vh <= 0) {
				return;
			}
			vx = vp.left + (a_x - vis.x1) / vw * vp.width;
			vy = vp.top + (a_y - vis.y1) / vh * vp.height;
		} else {
			if (a_clientW <= 0 || a_clientH <= 0) {
				return;
			}
			vx = a_x / a_clientW * vp.bufferWidth;
			vy = a_y / a_clientH * vp.bufferHeight;
		}
		static int logged = 0;
		if (Config::Get().logInput && logged < 60) {
			++logged;
			const auto vis = movie->GetVisibleFrameRect();
			REX::INFO("flash click in {} at ({:.0f}, {:.0f}) -> viewport ({:.0f}, {:.0f}) [buffer {}x{}, viewport {},{} {}x{}, visible {:.0f},{:.0f}..{:.0f},{:.0f}]",
				a_menu->menuName.c_str(), a_x, a_y, vx, vy, vp.bufferWidth, vp.bufferHeight, vp.left, vp.top, vp.width,
				vp.height, vis.x1, vis.y1, vis.x2, vis.y2);
		}
		movie->NotifyMouseState(vx, vy, 0);  // move there (hover)
		movie->NotifyMouseState(vx, vy, 1);  // press
		movie->NotifyMouseState(vx, vy, 0);  // release: click
	}

	void Register()
	{
		if (auto* scaleform = F4SE::GetScaleformInterface()) {
			scaleform->Register("FO4TouchBoy", OnMovie);
		} else {
			REX::ERROR("F4SE Scaleform interface unavailable");
		}
	}

	bool Send(RE::IMenu* a_menu, const char* a_kind, float a_x, float a_y, float a_dx, float a_dy,
		float a_vx, float a_vy, float a_clientW, float a_clientH)
	{
		if (!a_menu || !a_menu->uiMovie) {
			return false;
		}
		const Scaleform::GFx::Value args[]{
			Scaleform::GFx::Value(a_kind),
			Scaleform::GFx::Value(static_cast<double>(a_x)),
			Scaleform::GFx::Value(static_cast<double>(a_y)),
			Scaleform::GFx::Value(static_cast<double>(a_dx)),
			Scaleform::GFx::Value(static_cast<double>(a_dy)),
			Scaleform::GFx::Value(static_cast<double>(a_vx)),
			Scaleform::GFx::Value(static_cast<double>(a_vy)),
			Scaleform::GFx::Value(static_cast<double>(a_clientW)),
			Scaleform::GFx::Value(static_cast<double>(a_clientH)),
		};
		return SafeSend(a_menu->uiMovie.get(), args, std::size(args));
	}
}
