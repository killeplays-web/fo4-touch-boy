#include "Hooks.h"
#include "Config.h"
#include "NativeScreenMath.h"
#include "RuntimePicker.h"
#include "TemporalGeometry.h"
#include <RE/B/BSUtilities.h>

#include <RE/I/Interface3D.h>
#include <RE/P/PowerArmor.h>
#include <RE/P/PowerArmorGeometry.h>
#include <RE/S/SceneGraph.h>
#include <RE/B/BSGraphics.h>

#include <cmath>
#include <array>
#include <cstring>
#include <cstdint>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define NOGDI
#include <Windows.h>

// Verified against Fallout4.exe 1.11.240.0 and its Address Library.
// Both PipboyMenu::ProcessMessage and TerminalMenu::ProcessMessage use
// these four functions. Never call them from the WndProc or render thread.
namespace LegacyScreenMap
{
	void BeginFrame();
	void ReleaseScratch();
	bool TemporalQuad(TemporalGeometry::Quad& out);
	int MeshMap(float,float,float,float,float&,float&,bool);
	bool Map(const std::string&,float,float,float,float,float&,float&,bool);
}

namespace ScreenMap
{
	namespace
	{
		enum class Result { unavailable, miss, hit };
		bool g_verifiedRuntime = false;
		struct CachedPick { bool valid{},hit{}; bool pipboy{};float fx{},fy{},cw{},ch{},x{},y{}; };
		thread_local std::array<CachedPick,8> g_pickCache{};
		thread_local std::size_t g_pickIndex=0;
		enum class Route { undecided, mesh, native, projection, rejected };
		thread_local Route g_route=Route::undecided;
		thread_local bool g_gesture=false;
		thread_local bool g_stableMap=false;

		using TargetFn = void (*)(RE::NiAVObject*);
		using PickFn = bool (*)(RE::NiCamera*, bool, float, float);
		using CoordsFn = bool (*)(float*,float*);

		// All addresses (including the small shared-state transaction) are
		// Address Library IDs verified in the supplied executable, not absolute VAs.
		struct Native
		{
			REL::Relocation<TargetFn> target{RuntimePicker::Address(2249729)};
			REL::Relocation<PickFn> pick{RuntimePicker::Address(2249730)};
			REL::Relocation<CoordsFn> uv{RuntimePicker::Address(2249727)};
			REL::Relocation<CoordsFn> refract{RuntimePicker::Address(2249728)};
			REL::Relocation<RE::NiAVObject**> oldTarget{RuntimePicker::Address(2701727)};
			REL::Relocation<bool*> hit{RuntimePicker::Address(2701726)};
			REL::Relocation<float*> u{RuntimePicker::Address(2665232)}, v{RuntimePicker::Address(2665233)};
			REL::Relocation<float*> du{RuntimePicker::Address(2701724)}, dv{RuntimePicker::Address(2701725)};
			REL::Relocation<float*> lastU{RuntimePicker::Address(2701737)}, lastV{RuntimePicker::Address(2701738)};
			REL::Relocation<float*> glass{RuntimePicker::Address(4784682)}, strength{RuntimePicker::Address(4784684)};
			REL::Relocation<float*> paGlass{RuntimePicker::Address(4784811)}, paStrength{RuntimePicker::Address(4784813)};
			REL::Relocation<RE::TESObjectREFR**> terminalRef{RuntimePicker::Address(4804454)};
			REL::Relocation<std::uint32_t*> width{RuntimePicker::Address(2787932)}, height{RuntimePicker::Address(2787933)};

			bool Valid() const
			{
				// Validate all four entry points and both original relative calls.
				constexpr unsigned char setSig[]{0x48,0x89,0x0d,0x61,0xbd,0x28,0x02,0xc3};
				constexpr unsigned char pickSig[]{0x4c,0x8b,0xdc,0x49,0x89,0x5b,0x08,0x49,0x89,0x73,0x10};
				constexpr unsigned char coordSig[]{0x33,0xc0,0x89,0x02,0x89,0x01,0x48,0x39,0x05};
				auto matches=[](std::uintptr_t addr,const auto& sig){return std::memcmp(reinterpret_cast<const void*>(addr),sig,sizeof(sig))==0;};
				auto callsPicker=[&](std::uintptr_t addr) {
					auto* p=reinterpret_cast<const unsigned char*>(addr);
					if(*p!=0xe8) return false;
					std::int32_t rel{};std::memcpy(&rel,p+1,4);
					return addr+5+rel==pick.address();
				};
				REL::Relocation<std::uintptr_t> pip{RuntimePicker::Address(2224181)}, term{RuntimePicker::Address(2224614)};
				return matches(target.address(),setSig)&&matches(pick.address(),pickSig)&&
					matches(uv.address(),coordSig)&&matches(refract.address(),coordSig)&&
					callsPicker(pip.address()+0x513)&&callsPicker(term.address()+0x8ad);
			}
		};

		struct PickContext
		{
			RE::NiCamera* camera{};
			RE::NiAVObject* screen{};
			bool firstPerson{};
			float thickness{},refraction{};
		};

		// Match the original menu's three branches: actual furniture terminal,
		// wrist/handheld Pip-Boy, or power-armor renderer. Do not infer FOV.
		PickContext Context(Native& n,RE::IMenu* menu,bool terminal)
		{
			PickContext c{};
			auto* player=RE::PlayerCharacter::GetSingleton();
			auto* world=RE::Main::GetWorldRootNode();
			if(!player || !world) return c;
			RE::NiAVObject* root=nullptr;
			RE::BSFixedString name{"Screen:0"};
			if(terminal) {
				if(!*n.terminalRef) return c;
				root=(*n.terminalRef)->GetCurrent3D();
				c.camera=world->camera.get();
			} else if(!RE::PowerArmor::ActorInPowerArmor(*player)) {
				root=player->Get3D(true);
				c.camera=world->camera.get();c.firstPerson=true;
				c.thickness=*n.glass;c.refraction=*n.strength;
			} else {
				auto* pa=RE::PowerArmorGeometry::GetSingleton();
				root=pa?pa->pipboyPAGlass.get():nullptr;
				auto* renderer=RE::Interface3D::Renderer::GetByName(menu->customRendererName);
				if(renderer) c.camera=renderer->nativeAspect.get();
				c.thickness=*n.paGlass;c.refraction=*n.paStrength;
			}
			if(root) c.screen=RE::BSUtilities::GetObjectByName(root,name,true,true);
			return c;
		}

		// Scope the side effects to a single synchronous UI input calculation.
		// Native picker already restores the camera FOV. Restore the physical
		// cursor and all seven picking globals that this function writes.
		struct PickState
		{
			Native& n;
			RE::MenuCursor& cursor;
			std::int32_t x,y;
			std::uint32_t registrations;
			RE::NiAVObject* target;
			bool hit;
			float u,v,du,dv,lastU,lastV;
			PickState(Native& api,RE::MenuCursor& c):
				n(api),cursor(c),x(c.cursorPosX),y(c.cursorPosY),registrations(c.registeredCursors),target(*api.oldTarget),
				hit(*api.hit),u(*api.u),v(*api.v),du(*api.du),dv(*api.dv),lastU(*api.lastU),lastV(*api.lastV) {
				if(!cursor.registeredCursors) cursor.registeredCursors=1;
			}
			~PickState()
			{
				cursor.cursorPosX=x;cursor.cursorPosY=y;cursor.registeredCursors=registrations;
				n.target(target);*n.hit=hit;*n.u=u;*n.v=v;*n.du=du;*n.dv=dv;*n.lastU=lastU;*n.lastV=lastV;
			}
		};

		Result NativeMap(const std::string& menuName,float fx,float fy,float cw,float ch,float& x,float& y,bool log)
		{
			// Do not even resolve private picker IDs on an unverified runtime.
			if(!g_verifiedRuntime) {if(log) REX::INFO("native pick {} unavailable: unsupported runtime",menuName);return Result::unavailable;}
			if(!RuntimePicker::Enabled()) {if(log) REX::INFO("native pick {} disabled by strict Runtime Database cross-check",menuName);return Result::unavailable;}
			static Native n;
			static const bool verified=n.Valid();
			static bool reported=false;
			if(!reported) {
				reported=true;
				REX::INFO("native screen picker: verified 1.11.240 call sites = {}",verified);
			}
			if(!verified) {if(log) REX::INFO("native pick {} unavailable: signature validation failed",menuName);return Result::unavailable;}
			auto* main=RE::Main::GetSingleton();
			// UI input is processed on the game thread. Never run native picking
			// from a worker, even when a movie is created there.
			if(!main || main->threadID!=::GetCurrentThreadId()) {
				if(log) REX::INFO("native pick {} unavailable: main thread {} current {}",menuName,main?main->threadID:0,::GetCurrentThreadId());
				return Result::unavailable;
			}
			auto* cursor=RE::MenuCursor::GetSingleton();
			auto* ui=RE::UI::GetSingleton();
			if(!cursor || !ui || !*n.width || !*n.height || *n.width>16384 || *n.height>16384) {
				if(log) REX::INFO("native pick {} unavailable: cursor registrations={} dimensions={}x{}",menuName,cursor?cursor->registeredCursors:0,*n.width,*n.height);
				return Result::unavailable;
			}
			auto menu=ui->GetMenu(menuName);
			if(!menu || !menu->OnStack() || !menu->uiMovie) {
				if(log) REX::INFO("native pick {} unavailable: menu not on stack or movie absent",menuName);
				return Result::unavailable;
			}
			auto c=Context(n,menu.get(),menuName=="TerminalMenu");
			if(!c.screen || !c.camera || !c.screen->IsGeometry() || !std::isfinite(c.thickness) || !std::isfinite(c.refraction)) {
				if(log) REX::INFO("native pick {} unavailable: screen={} camera={}",menuName,c.screen!=nullptr,c.camera!=nullptr);
				return Result::unavailable;
			}
			PickState saved(n,*cursor);
			cursor->cursorPosX=static_cast<std::int32_t>(std::lround(fx/cw*float(*n.width)));
			cursor->cursorPosY=static_cast<std::int32_t>(std::lround(fy/ch*float(*n.height)));
			n.target(c.screen);
			if(!n.pick(c.camera,c.firstPerson,c.thickness,c.refraction)) {
				if(log) REX::INFO("native pick {} miss at ({:.0f},{:.0f}) screen '{}' camera={} registrations={} dimensions={}x{} glass={} strength={}",menuName,fx,fy,c.screen->GetName().c_str(),static_cast<void*>(c.camera),saved.registrations,*n.width,*n.height,c.thickness,c.refraction);
				return Result::miss;
			}
			float u=0,v=0,du=0,dv=0;
			if(!n.uv(&u,&v) || !n.refract(&du,&dv)) {
				if(log) REX::INFO("native pick {} coordinate getters rejected hit",menuName);
				return Result::miss;
			}
			const auto& tune=menuName=="PipboyMenu"?Config::Get().pipboy:Config::Get().terminal;
			// Existing Bridge expects coordinates normalized to its supplied
			// image size; it uses the movie's actual buffer size/viewport.
			if(!NativeScreenMath::ImagePoint(u,v,du,dv,tune.menuW,tune.menuH,x,y)) {
				if(log) REX::INFO("native pick {} outside image: uv=({},{}) correction=({},{})",menuName,u,v,du,dv);
				return Result::miss;
			}
			if(log) REX::INFO("native pick {} hit UV ({:.5f},{:.5f}) refraction ({:.5f},{:.5f}) firstPerson={} -> ({:.1f},{:.1f})",
				menuName,u,v,du,dv,c.firstPerson,x,y);
			if(log)
				REX::INFO("native pick diagnostics: screen '{}' renderer '{}' screen {}x{} cursor registrations={} glass={} strength={}",
					c.screen->GetName().c_str(),menu->customRendererName.c_str(),*n.width,*n.height,saved.registrations,c.thickness,c.refraction);
			return Result::hit;
		}
	}

	void SetVerifiedRuntime(bool a_supported)
	{
		g_verifiedRuntime = a_supported;
		REX::INFO("native screen picker: supported runtime = {}", a_supported);
	}

	bool Is3DMenu(const std::string& menu)
	{
		return menu=="PipboyMenu" || menu=="TerminalMenu";
	}

	bool ProjectObject(RE::NiAVObject* obj,float& x,float& y)
	{
		for(auto* p=obj;p;p=p->parent) {
			if(auto* graph=netimmerse_cast<RE::BSSceneGraph*>(p);graph && graph->camera) {
				float z=0;
				if(!graph->camera->WorldPtToScreenPt3(obj->world.translate,x,y,z,1e-5f) || z<0) return false;
				y=1-y;return std::isfinite(x)&&std::isfinite(y);
			}
		}
		return false;
	}

void BeginFrame() {for(auto& c:g_pickCache)c.valid=false;g_pickIndex=0;LegacyScreenMap::BeginFrame();}
	void BeginGesture(bool stableMap) {g_route=Route::undecided;g_gesture=true;g_stableMap=stableMap;BeginFrame();}
	void EndGesture() {g_route=Route::undecided;g_gesture=false;g_stableMap=false;BeginFrame();}
	void ReleaseScratch() {EndGesture();LegacyScreenMap::ReleaseScratch();}

	bool SampleTemporalGeometry(TemporalGeometry::Quad& out)
    {
        const auto& cfg=Config::Get();
        auto* main=RE::Main::GetSingleton();
        auto* player=RE::PlayerCharacter::GetSingleton();
        if(!g_verifiedRuntime || !main || main->threadID!=::GetCurrentThreadId() ||
            !player || RE::PowerArmor::ActorInPowerArmor(*player) ||
            cfg.pipboyFlatMapping || !cfg.pipboyMeshPicking ||
            (cfg.runtimeDatabaseMode==2 && !RuntimePicker::Enabled())) return false;
        return LegacyScreenMap::TemporalQuad(out);
    }

	bool Map(const std::string& menu,float fx,float fy,float cw,float ch,float& x,float& y,bool log)
	{
		if(!Is3DMenu(menu)||!std::isfinite(fx)||!std::isfinite(fy)||!std::isfinite(cw)||!std::isfinite(ch)||cw<=0||ch<=0||
			fx<0||fy<0||fx>=cw||fy>=ch) return false;
		const auto& cfg=Config::Get();
		const bool pip=menu=="PipboyMenu";
		for(const auto& c:g_pickCache) if(c.valid && c.pipboy==pip && c.fx==fx && c.fy==fy && c.cw==cw && c.ch==ch) {
			x=c.x;y=c.y;return c.hit;
		}
		x=y=0;
		bool ok=false;
		if(pip && cfg.pipboyFlatMapping) {
			x=fx/cw*cfg.pipboy.menuW;y=fy/ch*cfg.pipboy.menuH;
			ok=std::isfinite(x)&&std::isfinite(y);
			if(log) REX::INFO("pipboy flat viewport: ({},{}) -> ({},{})",fx,fy,x,y);
		} else {
			const auto* player=RE::PlayerCharacter::GetSingleton();
			const bool wrist=pip && player && !RE::PowerArmor::ActorInPowerArmor(*const_cast<RE::PlayerCharacter*>(player));
			const auto route=pip&&g_gesture?g_route:Route::undecided;
			auto choose=[&](Route r){if(pip&&g_gesture&&g_route==Route::undecided) g_route=r;};
			bool handled=route==Route::rejected;
			if(route==Route::mesh || (route==Route::undecided && wrist && cfg.pipboyMeshPicking && g_verifiedRuntime &&
				(cfg.runtimeDatabaseMode!=2 || RuntimePicker::Enabled()))) {
				auto* main=RE::Main::GetSingleton();
				const int mesh=wrist&&main&&main->threadID==::GetCurrentThreadId()?LegacyScreenMap::MeshMap(fx,fy,cw,ch,x,y,log):0;
				if(mesh || route==Route::mesh) {handled=true;ok=mesh==2;choose(mesh==2?Route::mesh:Route::rejected);}
			}
			// Native picking is intermittent across consecutive map contacts.
			// For a verified wrist map, use the same live projection for both fingers
			// and across pinches if the real mesh is unavailable. Strict mode stays strict.
			if(!handled && route==Route::undecided && g_gesture && g_stableMap && wrist &&
				cfg.pipboyProjectionOnMiss && g_verifiedRuntime && cfg.runtimeDatabaseMode!=2) {
				ok=LegacyScreenMap::Map(menu,fx,fy,cw,ch,x,y,log);
				if(ok) {choose(Route::projection);handled=true;if(log) REX::INFO("map: consistent projection route selected");}
			}
			if(!handled && route!=Route::projection) {
				auto result=cfg.nativePicking?NativeMap(menu,fx,fy,cw,ch,x,y,log):Result::unavailable;
				ok=result==Result::hit;
				if(ok) {choose(Route::native);handled=true;}
				else if(route==Route::native) handled=true;
				else if(!((wrist && cfg.pipboyProjectionOnMiss && g_verifiedRuntime && cfg.runtimeDatabaseMode!=2) ||
					(result==Result::unavailable && cfg.legacyMapping && cfg.runtimeDatabaseMode!=2))) handled=true;
			}
			if(!handled) {
				ok=LegacyScreenMap::Map(menu,fx,fy,cw,ch,x,y,log);
				choose(ok?Route::projection:Route::rejected);
				if(log) REX::INFO("screen projection fallback {}: {} at ({},{}) -> ({},{})",menu,ok,fx,fy,x,y);
			} else if(!ok) choose(Route::rejected);
		}
		g_pickCache[g_pickIndex++%g_pickCache.size()]={true,ok,pip,fx,fy,cw,ch,x,y};
		return ok;
	}
}
