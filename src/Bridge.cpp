#include "Hooks.h"

#include "Config.h"
#include "Pad.h"
#include "PromptInput.h"
#include "NativeScreenMath.h"
#include "TouchInput.h"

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
				a_params.retVal->SetMember("showTouchProbe", Scaleform::GFx::Value(cfg.showTouchProbe));
				a_params.retVal->SetMember("pipboyTabsCompatibility", Scaleform::GFx::Value(cfg.pipboyTabsCompatibility));
				a_params.retVal->SetMember("continuousTabSwipe", Scaleform::GFx::Value(cfg.continuousTabSwipe));
				a_params.retVal->SetMember("slideEnabled", Scaleform::GFx::Value(cfg.slideEnabled));
				a_params.retVal->SetMember("slideMainPages", Scaleform::GFx::Value(cfg.slideMainPages));
				a_params.retVal->SetMember("slideSubtabs", Scaleform::GFx::Value(cfg.slideSubtabs));
				a_params.retVal->SetMember("slideFollow", Scaleform::GFx::Value(cfg.slideFollow));
				a_params.retVal->SetMember("slideSnapshots", Scaleform::GFx::Value(cfg.slideSnapshots));
				a_params.retVal->SetMember("slideSyncPreview", Scaleform::GFx::Value(cfg.slideSyncPreview));
				a_params.retVal->SetMember("slideDurationMs", Scaleform::GFx::Value(double(cfg.slideDurationMs)));
				a_params.retVal->SetMember("controllerStyle", Scaleform::GFx::Value(cfg.inputStyle==Config::InputStyle::kController));
			}
		};

		// Map marker handler needs the movie's real mouse coordinates, but no click.
		class MoveMouseFn : public Scaleform::GFx::FunctionHandler
		{
		public:
			void Call(const Params& a_params) override
			{
				if(!a_params.retVal || a_params.argCount!=2 || !a_params.args[0].IsNumber() || !a_params.args[1].IsNumber()) return;
				auto* movie=a_params.movie;
				Scaleform::GFx::Viewport vp{};
				movie->GetViewport(&vp);
				const auto vis=movie->GetVisibleFrameRect();
				const float w=vis.x2-vis.x1,h=vis.y2-vis.y1;
				const float x=static_cast<float>(a_params.args[0].GetNumber()), y=static_cast<float>(a_params.args[1].GetNumber());
				if(w<=0||h<=0||x<vis.x1||x>vis.x2||y<vis.y1||y>vis.y2) return;
				movie->NotifyMouseState((x-vis.x1)/w*vp.width,(y-vis.y1)/h*vp.height,0);
				*a_params.retVal=Scaleform::GFx::Value(true);
			}
		};
		// The button font glyphs are defined by Bethesda's BSButtonHint.NameToTextMap.
		// Only single, unambiguous controller inputs are accepted. Composite icons
		// (sticks, pairs, arrows without a direction) remain native callback-only.
		class PressPromptFn : public Scaleform::GFx::FunctionHandler
		{
		public:
			void Call(const Params& p) override
			{
				if(!p.retVal) return;
				*p.retVal=Scaleform::GFx::Value(false);
				if(!Config::Get().enabled || !Menus::AnyTouchMenuOpen() || Config::Get().inputStyle!=Config::InputStyle::kController || !Pad::Installed() || (p.argCount!=1 && p.argCount!=2 && p.argCount!=3) || !p.args[0].IsString()) return;
				const auto holdMs=p.argCount==2 && p.args[1].IsBoolean() && p.args[1].GetBoolean()?45u:70u;
				const std::string glyph=p.args[0].GetString();
				if(glyph.size()!=1) return;
				char code=glyph[0];
				if(p.argCount==3 && p.args[1].IsNumber() && p.args[2].IsNumber())
					code=PromptInput::Split(code,static_cast<float>(p.args[1].GetNumber()),static_cast<float>(p.args[2].GetNumber()));
				std::uint16_t key=0;
				switch(code) {
					case 'A':case 'a':key=Pad::kA;break;
					case 'B':case 'd':key=Pad::kB;break;
					case 'C':case 'c':key=Pad::kX;break;
					case 'D':case 'b':key=Pad::kY;break;
					case 'G':case 'g':key=Pad::kLB;break;
					case 'L':case 'm':key=Pad::kRB;break;
					case 'E':case 'z':key=0x20;break;
					case 'O':case 'p':key=0x10;break;
					case 'H':case 'f':key=0x40;break;
					case 'M':case 'l':key=0x80;break;
					case 'T':case 't':key=Pad::kDpadLeft;break;
					case 'U':case 'u':key=Pad::kDpadRight;break;
					case 'V':case 'v':key=Pad::kDpadDown;break;
					case 'W':case 'w':key=Pad::kDpadUp;break;
					case 'I':case 'Y':case 'j':case 'y':Pad::PressTrigger(false,"visible prompt",holdMs);break;
					case 'N':case 'X':case 'o':case 'x':Pad::PressTrigger(true,"visible prompt",holdMs);break;
					default:return;
				}
				if(key && holdMs==45 && (key==Pad::kDpadLeft || key==Pad::kDpadRight)) {
					*p.retVal=Scaleform::GFx::Value(Pad::TryNavigation(key));
					return;
				}
				if(key) Pad::Press(key,"visible prompt",holdMs);
				*p.retVal=Scaleform::GFx::Value(true);
			}
		};
		class DrivePromptFn : public Scaleform::GFx::FunctionHandler
		{
		public:
			void Call(const Params& p) override
			{
				if(!p.retVal) return;
				*p.retVal=Scaleform::GFx::Value(false);
				if(p.argCount==0) {Pad::ClearPrompt();return;}
				if(!Config::Get().enabled || !Menus::AnyTouchMenuOpen() || Config::Get().inputStyle!=Config::InputStyle::kController ||
					!Pad::Installed() || !TouchInput::FingerActive(0) || p.argCount!=3 ||
					!p.args[0].IsString() || !p.args[1].IsNumber() || !p.args[2].IsNumber()) return;
				const std::string glyph=p.args[0].GetString();
				if(glyph.size()!=1 || !PromptInput::Stick(glyph[0])) return;
				Pad::DrivePrompt(PromptInput::Stick(glyph[0])==2,static_cast<float>(p.args[1].GetNumber()),static_cast<float>(p.args[2].GetNumber()));
				*p.retVal=Scaleform::GFx::Value(true);
			}
		};
		class SlideModelOffsetFn : public Scaleform::GFx::FunctionHandler
		{
		public:
			void Call(const Params& p) override
			{
				if(!Config::Get().slideSyncPreview || (p.argCount!=2 && p.argCount!=3) || !p.args[0].IsNumber() || !p.args[1].IsNumber()) return;
				// Accept the old optional third hint for compatibility, but no capture path remains.
				Menus::SubmitSlidePreview(p.movie,static_cast<float>(p.args[0].GetNumber()),static_cast<float>(p.args[1].GetNumber()));
			}
		};
		class SlideTimingFn : public Scaleform::GFx::FunctionHandler {
		public:
			void Call(const Params& p) override {
				const auto& cfg=Config::Get();
				if(!cfg.logInput || p.argCount!=4) return;
				for(unsigned i=0;i<4;++i) if(!p.args[i].IsNumber()) return;
				const double intervals=p.args[0].GetNumber(),elapsed=p.args[1].GetNumber(),
					maxGap=p.args[2].GetNumber(),nominal=p.args[3].GetNumber();
				if(!(intervals>=1 && intervals<=10000 && elapsed>=1 && elapsed<=120000 &&
					maxGap>=0 && maxGap<=elapsed && nominal>=1 && nominal<=1000)) return;
				REX::INFO("slide timing: ENTER_FRAME intervals={} elapsedMs={} meanHz={:.1f} maxGapMs={} stageNominalHz={}",
					intervals,elapsed,1000.0*intervals/elapsed,maxGap,nominal);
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
			Scaleform::GFx::Value existing,name(kLoaderName);
			if(root.Invoke("getChildByName",&existing,&name,1)&&existing.IsObject()) return;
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
			const bool loading = added && loader.Invoke("load", nullptr, &request, 1);
			if(added&&!loading) root.Invoke("removeChild",nullptr,&loader,1);
			REX::INFO("bridge: loading {} into {} (addChild={}, load={})", kBridgeUrl, a_name, added, loading);
		}

		bool OnMovie(Scaleform::GFx::Movie* a_movie, Scaleform::GFx::Value* a_f4seObj)
		{
			if (!a_movie || !a_f4seObj) {
				return false;
			}
			AddFunction<LogFn>(a_movie, a_f4seObj, "Log");
			AddFunction<GetSettingsFn>(a_movie, a_f4seObj, "GetSettings");
			AddFunction<MoveMouseFn>(a_movie, a_f4seObj, "MoveMouse");
			AddFunction<PressPromptFn>(a_movie,a_f4seObj,"PressPrompt");
			AddFunction<DrivePromptFn>(a_movie,a_f4seObj,"DrivePrompt");
			AddFunction<SlideModelOffsetFn>(a_movie,a_f4seObj,"SlideModelOffset");
			AddFunction<SlideTimingFn>(a_movie,a_f4seObj,"SlideTiming");
			const auto name = MovieName(a_movie);
			if (Config::Get().logInput) {
				REX::INFO("movie loaded: {}", name);
			}
            if(Config::Get().enabled && name=="MainMenu" && Config::IsTouchMenu(name)) {
                Menus::BootstrapInput("MainMenu movie");
                REX::INFO("main: native movie tap route armed");
            } else if (Config::Get().enabled && (Config::IsTouchMenu(name) || name == "ButtonBarMenu") && name != "LoadingMenu" && name != "LockpickingMenu" && name != "PauseMenu") {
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
			Scaleform::GFx::Value result;
			if (!bridge.Invoke("onTouch", &result, a_args, a_count)) return false;
			return result.IsBoolean() && result.GetBoolean();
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
		int TapImpl(Scaleform::GFx::Movie* a_movie, const Scaleform::GFx::Value* a_args, const char* a_method)
		{
			Scaleform::GFx::Value bridge;
			if (!GetBridge(a_movie, &bridge)) {
				return -1;
			}
			Scaleform::GFx::Value result;
			if (!bridge.Invoke(a_method, &result, a_args, 4)) {
				return -1;
			}
			if (result.IsInt()) {
				return result.GetInt();
			}
			if (result.IsUInt()) {
				return static_cast<int>(result.GetUInt());
			}
			return result.IsNumber() && std::isfinite(result.GetNumber()) && result.GetNumber()>=0 && result.GetNumber()<=3 ? static_cast<int>(result.GetNumber()) : -1;
		}

		int SafeTap(Scaleform::GFx::Movie* a_movie, const Scaleform::GFx::Value* a_args, const char* a_method)
		{
			__try {
				return TapImpl(a_movie, a_args, a_method);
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
		auto movie=a_menu->uiMovie;
		return SafeTap(movie.get(), args, "tapAt");
	}

	bool TapPrompt(RE::IMenu* a_menu,float x,float y,float w,float h)
	{
		if(!a_menu || !a_menu->uiMovie || !ToStage(a_menu,w,h,x,y)) return false;
		const Scaleform::GFx::Value args[]{Scaleform::GFx::Value(double(x)),Scaleform::GFx::Value(double(y)),
			Scaleform::GFx::Value(0.0),Scaleform::GFx::Value(0.0)};
		auto movie=a_menu->uiMovie;
		return SafeTap(movie.get(),args,"promptTap")==3;
	}

	// 3D menus: position on the image the menu is drawn into (a_w x a_h, what the screen mesh shows) -> Flash
	// stage coordinates. The movie does not fill that image: the Pip-Boy's 876x700 stage is drawn into an
	// 810x700 viewport at x 32, so the stage visible across it is 876 wide and about 758 tall.
	bool ToStage(RE::IMenu* a_menu, float a_w, float a_h, float& a_x, float& a_y)
	{
		if (!a_menu || !a_menu->uiMovie || a_w <= 0 || a_h <= 0) {
			return false;
		}
		auto movieRef=a_menu->uiMovie;
		auto* movie = movieRef.get();
		Scaleform::GFx::Viewport vp{};
		movie->GetViewport(&vp);
		const auto vis = movie->GetVisibleFrameRect();  // the part of the stage shown across the viewport
		const float vw = vis.x2 - vis.x1, vh = vis.y2 - vis.y1;
		if (!std::isfinite(vis.x1) || !std::isfinite(vis.y1) || !std::isfinite(vw) || !std::isfinite(vh) || vw <= 0 || vh <= 0 || vp.width <= 0 || vp.height <= 0) {
			return false;
		}
		float vx=0,vy=0;
		if(!NativeScreenMath::ViewportPoint(a_x,a_y,a_w,a_h,float(vp.bufferWidth),float(vp.bufferHeight),
			float(vp.left),float(vp.top),float(vp.width),float(vp.height),vx,vy)) {
			if(Config::Get().screenDiagnostics) REX::INFO("stage mapping rejected {} image ({},{}) size {}x{} buffer {}x{} viewport {},{} {}x{}",a_menu->menuName.c_str(),a_x,a_y,a_w,a_h,vp.bufferWidth,vp.bufferHeight,vp.left,vp.top,vp.width,vp.height);
			return false;
		}
		a_x=vis.x1+vx/vp.width*vw;
		a_y=vis.y1+vy/vp.height*vh;
		return true;
	}

	// A mouse click that only the Flash movie sees (Scaleform's own mouse state). The game's input devices
	// never see it, so its button prompts don't switch to keyboard and mouse.
	//   a_x/a_y are within a_w x a_h: the window for flat menus, the menu's image for 3D menus
	bool FlashClick(RE::IMenu* a_menu, float a_x, float a_y, float a_w, float a_h)
	{
		if (!a_menu || !a_menu->uiMovie || a_w <= 0 || a_h <= 0) {
			return false;
		}
		auto movieRef=a_menu->uiMovie;
		auto* movie = movieRef.get();
		Scaleform::GFx::Viewport vp{};
		movie->GetViewport(&vp);
		// NotifyMouseState counts from the viewport's corner, not the image's (the Pip-Boy viewport starts at x 32)
		float vx=0,vy=0;
		if(!NativeScreenMath::ViewportPoint(a_x,a_y,a_w,a_h,float(vp.bufferWidth),float(vp.bufferHeight),
			float(vp.left),float(vp.top),float(vp.width),float(vp.height),vx,vy)) return false;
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
        return true;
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
		auto movie=a_menu->uiMovie;
		return SafeSend(movie.get(), args, std::size(args));
	}
}
