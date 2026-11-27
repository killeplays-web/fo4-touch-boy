#include "Hooks.h"

#include "Config.h"

#include <F4SE/F4SE.h>
#include <Scaleform/G/GFx_MovieDef.h>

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
