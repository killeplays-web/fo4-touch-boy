#include "Hooks.h"

#include "Config.h"
#include "Gestures.h"
#include "MobileSwipe.h"
#include "PreviewMotion.h"
#include "PreviewIdentity.h"
#include <F4SE/F4SE.h>
#include <limits>
#include "LockTouchPolicy.h"
#include <RE/N/NiAVObject.h>
#include <RE/N/NiUpdateData.h>
#include <RE/N/NiCamera.h>
#include <RE/I/Interface3D.h>
#include <RE/M/Main.h>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define NOGDI
#include <Windows.h>
#include "NativeRuntime.h"
#include "Pad.h"
#include "TouchInput.h"

#include <RE/M/MenuCursor.h>
#include <RE/M/MouseMoveEvent.h>
#include <RE/C/CursorMoveEvent.h>
#include <RE/M/MenuOpenCloseEvent.h>
#include <RE/U/UI.h>
#include <RE/B/ButtonEvent.h>
#include <RE/L/LockpickingMenu.h>
#include <RE/L/LoadingMenu.h>
#include <intrin.h>
#include <RE/E/ExamineMenu.h>
#include <RE/P/PipboyManager.h>
#include <RE/T/ThumbstickEvent.h>
#include <RE/C/ControlMap.h>
#include <RE/C/CursorMenu.h>

#include <cmath>
#include <numbers>

#include <algorithm>
#include <atomic>
#include "ContactStorage.h"
#include "ContactLease.h"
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
		std::atomic<bool> g_modalBlocked{false};
        std::atomic<bool> g_lockPadActive{false};
        std::atomic<bool> g_startMenuOpen{false};
        bool StartMenu(std::string_view name) {return name=="MainMenu" || name=="PauseMenu";}
		std::atomic<std::uint32_t> g_transition{0};
		std::uint32_t g_seenTransition=0;
		std::uint32_t g_exitTraceAt=0;
		bool g_exitTracePending=false;
		std::atomic<bool>     g_loadingPreview{ false };
		std::atomic<std::uint32_t> g_loadingEpoch{0};
        std::atomic<bool> g_nativeLoading{false};
		using LoadingAccept_t=bool (*)(RE::BSInputEventUser*,const RE::InputEvent*);
		LoadingAccept_t g_loadingAccept=nullptr;
        using LoadingCursor_t=void (*)(RE::BSInputEventUser*,const RE::CursorMoveEvent*);
        using LoadingMouse_t=void (*)(RE::BSInputEventUser*,const RE::MouseMoveEvent*);
        using LoadingButton_t=void (*)(RE::BSInputEventUser*,const RE::ButtonEvent*);
        LoadingCursor_t g_loadingCursor=nullptr;
        LoadingMouse_t g_loadingMouse=nullptr;
        LoadingButton_t g_loadingButton=nullptr;
        std::atomic<RE::BSInputEventUser*> g_loadingInputOwner{nullptr};
        bool LoadingOwnsInput(RE::BSInputEventUser* self) {
            return g_loadingPreview.load() && self==g_loadingInputOwner.load();
        }
        void LoadingCursor(RE::BSInputEventUser* self,const RE::CursorMoveEvent* event) {
            if(!LoadingOwnsInput(self) && g_loadingCursor) g_loadingCursor(self,event);
        }
        void LoadingMouse(RE::BSInputEventUser* self,const RE::MouseMoveEvent* event) {
            if(!LoadingOwnsInput(self) && g_loadingMouse) g_loadingMouse(self,event);
        }
        void LoadingButton(RE::BSInputEventUser* self,const RE::ButtonEvent* event) {
            if(LoadingOwnsInput(self) && event && *event->device==RE::INPUT_DEVICE::kMouse) return;
            if(g_loadingButton) g_loadingButton(self,event);
        }
		bool LoadingAccept(RE::BSInputEventUser* self,const RE::InputEvent* event)
		{
			// The loading menu also receives native input, independently of the Flash bridge.
			// Suppress absolute cursor and raw mouse motion before any native model rotation.
			if(LoadingOwnsInput(self) && event && (*event->device==RE::INPUT_DEVICE::kMouse ||
				*event->eventType==RE::INPUT_EVENT_TYPE::kMouseMove || *event->eventType==RE::INPUT_EVENT_TYPE::kCursorMove)) return false;
			return g_loadingAccept ? g_loadingAccept(self,event) : false;
		}

		Gestures::Recognizer       g_gestures;
		Gestures::Recognizer       g_gameplayGestures;
		std::uint32_t g_gameplayContact=0;
		Scaleform::Ptr<Scaleform::GFx::Movie> g_hiddenCursor;
		bool g_savedCursorVisible=false;
		std::uint32_t g_cursorStickActivity=0;
		float g_mapCursorStartX=0,g_mapCursorStartY=0;
		std::uintptr_t             g_gestureIdentity=0; // comparison only, never dereferenced
		std::string                g_gestureMenu;  // menu the current gesture started in
		std::vector<TouchInput::Event> g_events;
        ContactLease::Group g_menuContacts;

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
        Advance_t g_mainAdvance = nullptr;
        Advance_t g_examineAdvance=nullptr;
        Advance_t g_pipboyAdvance=nullptr;
        void HookedPipboyAdvance(RE::IMenu*,float,std::uint64_t);
        Advance_t g_loadingAdvance=nullptr;
        using LoadingStickFn=void (*)(RE::BSInputEventUser*,const RE::ThumbstickEvent*);
        LoadingStickFn g_loadingStick=nullptr;
        NativeRuntime::LoadingFunctions g_loadingNativeApi;
        using KeyPollFn=SHORT (WINAPI*)(int);
        // Keep the original IAT untouched, including any other plugin's
        // import hook. This wrapper is reachable only from LoadingMenu's
        // verified VK_LBUTTON call, not other input consumers.
        const std::uintptr_t* g_loadingKeySlot=nullptr;
        bool g_loadingPollInstalled=false;
        SHORT WINAPI ScopedLoadingKeyPoll(int key) {
            if(key==VK_LBUTTON&&g_loadingPreview.load(std::memory_order_acquire)) return 0;
            const auto original=reinterpret_cast<KeyPollFn>(*g_loadingKeySlot);
            return original(key);
        }
        bool ArmLoadingPoll() {
            if(g_loadingPollInstalled) return true;
            const auto poll=NativeRuntime::ResolveLoadingPoll();
            if(!poll) {REX::WARN("loading: absolute mouse callsite signature/access rejected");return false;}
            auto* slot=reinterpret_cast<const std::uintptr_t*>(poll.slot);
            MEMORY_BASIC_INFORMATION page{};
            if(!*slot||!::VirtualQuery(reinterpret_cast<void*>(*slot),&page,sizeof(page))||
                page.State!=MEM_COMMIT||(page.Protect&(PAGE_GUARD|PAGE_NOACCESS))||
                !((page.Protect&0xffu)==PAGE_EXECUTE||(page.Protect&0xffu)==PAGE_EXECUTE_READ||
                  (page.Protect&0xffu)==PAGE_EXECUTE_READWRITE||(page.Protect&0xffu)==PAGE_EXECUTE_WRITECOPY)) {
                REX::WARN("loading: original key import target not executable");return false;
            }
            auto* trampoline=F4SE::GetTrampolineInterface();
            if(!trampoline) {REX::WARN("loading: branch pool unavailable");return false;}
            auto* stub=static_cast<unsigned char*>(trampoline->AllocateFromBranchPool(14));
            if(!stub) {REX::WARN("loading: branch allocation failed");return false;}
            const auto diff=reinterpret_cast<std::intptr_t>(stub)-static_cast<std::intptr_t>(poll.call+6);
            if(diff<std::numeric_limits<std::int32_t>::min()||diff>std::numeric_limits<std::int32_t>::max()) {
                REX::WARN("loading: branch allocation out of range");return false;
            }
            const auto target=reinterpret_cast<std::uintptr_t>(&ScopedLoadingKeyPoll);
            unsigned char branch[14]{0xff,0x25,0,0,0,0};
            std::memcpy(branch+6,&target,sizeof(target));
            REL::WriteSafe(stub,branch,sizeof(branch));
            ::FlushInstructionCache(::GetCurrentProcess(),stub,sizeof(branch));
            // Replace FF 15 disp32 with NOP; E8 rel32. Identical six-byte
            // extent and return address, original stack/ABI unchanged.
            unsigned char call[6]{0x90,0xe8};
            const auto rel=static_cast<std::int32_t>(diff);
            std::memcpy(call+2,&rel,sizeof(rel));
            g_loadingKeySlot=slot;
            REL::WriteSafe(reinterpret_cast<void*>(poll.call),call,sizeof(call));
            ::FlushInstructionCache(::GetCurrentProcess(),reinterpret_cast<void*>(poll.call),sizeof(call));
            g_loadingPollInstalled=true;
            REX::INFO("loading: absolute cursor rotation/zoom poll isolated (callsite)");
            return true;
        }
        void HookedLoadingStick(RE::BSInputEventUser* self,const RE::ThumbstickEvent* e) {
            if(!g_nativeLoading.load()||!LoadingOwnsInput(self)||!TouchInput::LoadingCapture(g_loadingEpoch.load())) g_loadingStick(self,e);
        }
        void HookedLoadingAdvance(RE::IMenu* menu,float dt,std::uint64_t time) {
            auto* loading=static_cast<RE::LoadingMenu*>(menu);
            const auto epoch=g_loadingEpoch.load();
            auto* input=static_cast<RE::BSInputEventUser*>(loading);
            const auto owned=[&] {
                return g_nativeLoading.load()&&g_loadingPreview.load()&&
                    g_loadingEpoch.load()==epoch&&g_loadingInputOwner.load()==input&&menu->OnStack();
            };
            const bool capture=owned()&&TouchInput::LoadingCapture(epoch);
            if(capture) {
                // Native auto-rotation re-enables after its normal idle timeout.
                loading->lastUserInteractTime=time;loading->autoRotate=false;
            }
            g_loadingAdvance(menu,dt,time);
            if(!owned()) return;
            const auto motion=TouchInput::TakeLoadingMotion(epoch);
            if(!loading->foregroundModel||!loading->loadScreenShown||loading->numFrames<2) return;
            if(motion.rotate!=0||motion.panX!=0||motion.panY!=0||motion.zoom!=0) {
                static unsigned traces=0;
                if(traces<24) {++traces;REX::INFO("loading: native relative motion rotate={:.2f} pan=({:.2f},{:.2f}) zoom={:.3f}",motion.rotate,motion.panX,motion.panY,motion.zoom);}
            }
            const auto size=TouchInput::GetClientSize();
            if(!std::isfinite(size.h)||size.h<=0.f) return;
            if(motion.rotate!=0&&loading->allowRotation)
                g_loadingNativeApi.rotate(loading,std::clamp(-motion.rotate*4.f/size.h,-.8f,.8f));
            if((motion.panX!=0||motion.panY!=0)&&owned()) {
                const RE::NiPoint2 delta{std::clamp(motion.panX*2.f/size.h,-.3f,.3f),
                    std::clamp(-motion.panY*2.f/size.h,-.3f,.3f)};
                g_loadingNativeApi.pan(loading,delta);
            }
            if(motion.zoom!=0&&owned()&&loading->foregroundModel&&
                std::isfinite(loading->minZoom)&&std::isfinite(loading->maxZoom)&&std::isfinite(loading->currentZoom)&&
                loading->minZoom<loading->maxZoom) {
                const float change=(loading->maxZoom-loading->minZoom)*motion.zoom*.65f;
                g_loadingNativeApi.zoom(loading,std::clamp(loading->currentZoom+change,loading->minZoom,loading->maxZoom)-loading->currentZoom);
            }
        }
        bool ArmNativeLoading(RE::IMenu* menu) {
            // Isolation is independently useful even in legacy relative-pad
            // mode. Suppress the absolute mouse path for the entire touch
            // loading session, before window messages can establish capture.
            if(!ArmLoadingPoll()) {
                REX::WARN("loading: absolute mouse isolation unavailable; native motion not armed");
                return false;
            }
            if(!Config::Get().nativeLoadingMotion) {
                REX::INFO("loading: native motion disabled in INI; absolute poll isolated");return false;
            }
            if(g_loadingAdvance&&g_loadingStick) return true;
            const auto api=NativeRuntime::ResolveLoading();
            if(!api||!menu) {REX::WARN("loading: motion resolver/menu rejected");return false;}
            auto* input=static_cast<RE::BSInputEventUser*>(menu);
            const auto* vt=*reinterpret_cast<const std::uintptr_t* const*>(menu);
            const auto* ivt=*reinterpret_cast<const std::uintptr_t* const*>(input);
            if(reinterpret_cast<std::uintptr_t>(vt)!=api.vtable||vt[4]!=api.advance||ivt[4]!=api.stick) {
                REX::WARN("loading: original slots mismatch primary={:X}/{:X} advance={:X}/{:X} stick={:X}/{:X}",
                    reinterpret_cast<std::uintptr_t>(vt),api.vtable,vt[4],api.advance,ivt[4],api.stick);
                return false;
            }
            g_loadingNativeApi=api;
            g_loadingStick=Hooks::PatchVfunc<LoadingStickFn>(input,4,&HookedLoadingStick,g_loadingStick);
            g_loadingAdvance=Hooks::PatchVfunc<Advance_t>(menu,4,&HookedLoadingAdvance,g_loadingAdvance);
            return g_loadingAdvance&&g_loadingStick;
        }
		bool      g_turning = false;  // a finger is turning the lock
		float     g_lockTarget = 0;   // how far the turning finger(s) say the lock should be turned (deg)

		// controller style
// No persistent ControlMap flags: only filter the actual mouse events.
		bool g_screenGestureValid = false;
		bool g_swipeCaptured=false;
		float g_swipeX=0,g_swipeY=0;
		bool g_mapCapture = false;
		Contacts::Set g_mapContacts;
		bool g_mapCanceled = false;
		MobileSwipe::Pair g_navPair;
		Contacts::Set g_navOwned;
		bool g_navBad=false;
		Contacts::Set g_closeContacts;
		MobileSwipe::Point g_closeOrigin{};
		float g_closeHeight=0;
		bool g_closeInvalid=false;
		std::uint32_t g_closeId=0;
		bool g_singleNav=false,g_singleCommitted=false,g_singleTracking=false,g_singleTrackCanceled=false;
		MobileSwipe::Point g_singleOrigin{},g_singleStep{};
		MobileSwipe::Axis g_singleAxis=MobileSwipe::Axis::undecided;
		std::uint32_t g_singleId=0,g_singleStepMs=0;
		struct PreviewPoint { float x,y; };
		Contacts::Map<PreviewPoint> g_previewPoints;
		Contacts::Set g_inspectBackContacts;
		MobileSwipe::Point g_inspectBackOrigin{};
		std::uint32_t g_inspectBackId=0,g_inspectBackMs=0;
		float g_inspectBackW=0,g_inspectBackH=0;
		bool g_inspectBackInvalid=false;
		bool g_previewRotating=false;
		float g_previewZoom=0;
		std::size_t g_previewPeak=0;
		PreviewPoint g_previewOrigin{};
		bool g_verifiedPreviewRuntime=false;
        // Gesture recognition remains UI-only. Translation is an independent
        // native request, consumed at most once per UI input dispatch.
        bool PreviewMainThread() {
            auto* main=RE::Main::GetSingleton();
            return main&&main->threadID==::GetCurrentThreadId();
        }
        PreviewIdentity::Key ObservePreview(RE::Inventory3DManager* mgr) {
            if(!mgr||mgr->queueShowItem||mgr->loadTask.get()||mgr->disableInputUserCount>0) return {};
            return {mgr,mgr->itemBase,mgr->tempRef,mgr->loadedModels.data(),mgr->loadedModels.size(),mgr->itemExtraIndex};
        }
        struct InspectTouchState {
            std::uint32_t first{},second{},joined{};
            PreviewPoint a{},b{};
            PreviewMotion::InspectPairMode mode{PreviewMotion::InspectPairMode::undecided};
            bool inspect{},invalid{},craft{};
            PreviewIdentity::Key key{};
        } g_inspectTouch;
        struct InspectMotionRequest {
            RE::IMenu* owner{};std::uint32_t epoch{},issued{};
            PreviewMotion::Batch pan,rotation;
            PreviewIdentity::Key key{};
            bool craft{};
            float zoom{};
        } g_inspectPan;
        const NativeRuntime::InspectFunctions& InspectFunctions() {
            static const auto api=NativeRuntime::ResolveInspect();
            return api;
        }
        bool HasNativeInspect(RE::IMenu* menu) {
            if(!menu||!g_verifiedPreviewRuntime||!Config::Get().nativeInspectMotion) return false;
            const auto& api=InspectFunctions();
            if(!api) return false;
            const auto* vt=*reinterpret_cast<const std::uintptr_t* const*>(menu);
            return reinterpret_cast<std::uintptr_t>(vt)==api.vtable&&vt[0x34]==api.loadedEntry;
        }
        void PrepareInspectMotion(const Top& top) {
            const auto epoch=g_transition.load(),now=TouchInput::NowMs();
            if(g_inspectPan.owner!=top.menu||g_inspectPan.epoch!=epoch||!PreviewMotion::Fresh(now,g_inspectPan.issued))
                g_inspectPan={};
            g_inspectPan.owner=top.menu;g_inspectPan.epoch=epoch;g_inspectPan.issued=now;
            g_inspectPan.key=g_inspectTouch.key;g_inspectPan.craft=g_inspectTouch.craft;
        }
        void QueueInspectPan(const Top& top,float dx,float dy,std::uint32_t) {
            PrepareInspectMotion(top);g_inspectPan.pan.Add(dx,dy);
        }
        void QueueInspectRotation(const Top& top,float dx,float dy) {
            PrepareInspectMotion(top);g_inspectPan.rotation.Add(dx,dy);
        }
        void QueueInspectZoom(const Top& top,float change) {
            PrepareInspectMotion(top);
            if(std::isfinite(change)) g_inspectPan.zoom=std::clamp(g_inspectPan.zoom+change,-.24f,.24f);
        }
        void FlushInspectPan(const Top& top,std::uint32_t now) {
            if(!g_inspectPan.owner) return;
            const auto epoch=g_transition.load();
            if(top.name!="ExamineMenu"||top.menu!=g_inspectPan.owner||epoch!=g_inspectPan.epoch||
                !PreviewMotion::Fresh(now,g_inspectPan.issued)||!Config::Get().examineModelTouch) {g_inspectPan={};return;}
            auto* main=RE::Main::GetSingleton();
            if(!main||main->threadID!=::GetCurrentThreadId()) return;
            const auto pan=g_inspectPan.pan.Take(),rotation=g_inspectPan.rotation.Take();
            const auto zoom=g_inspectPan.zoom;const auto key=g_inspectPan.key;const bool craft=g_inspectPan.craft;g_inspectPan={};
            if(pan.x==0&&pan.y==0&&rotation.x==0&&rotation.y==0&&zoom==0) return;
            static unsigned logs=0;
            const auto note=[&](const char* reason) {if(logs<48) {++logs;REX::INFO("inspect native motion: {}",reason);}};
            if(!HasNativeInspect(top.menu)) {note("capability unavailable");return;}
            if(!top.menu->OnStack()||TopTouchMenu().menu!=top.menu||
                !Bridge::Send(top.menu,craft?"previewCraftActive":"previewInspectActive",0,0,0,0,0,0,0,0)) {note("UI inactive");return;}
            auto* menu=static_cast<RE::ExamineMenu*>(top.menu);
            auto& mgr=menu->inv3DModelManager;
            const auto ready=[&] {
                return epoch==g_transition.load()&&menu->OnStack()&&TopTouchMenu().menu==menu&&
                    (craft?!menu->inspectMode:menu->inspectMode)&&!menu->textEntry&&!menu->queueHide&&!menu->queueChangeCameraPosition&&
                    !mgr.queueShowItem&&!mgr.loadTask.get()&&mgr.disableInputUserCount==0&&
                    key.Ready()&&ObservePreview(&mgr)==key&&menu->GetCurrent3DLoaded();
            };
            if(!ready()) {note("native menu/model not ready");return;}
            const auto size=TouchInput::GetClientSize();
            if(size.w<=0||size.h<=0) return;
            const auto& api=InspectFunctions();
            if(Config::Get().inspectPan&&(pan.x!=0||pan.y!=0)) {
                const auto v=PreviewMotion::InspectPan(pan,float(size.h));
                const RE::NiPoint2 move{v.x,v.y};
                api.pan(&mgr,move);
                note("native bounded pan applied");
            }
            if((rotation.x!=0||rotation.y!=0)&&ready()) {
                const auto v=PreviewMotion::InspectRotation(rotation,float(size.h));
                const RE::NiPoint2 move{v.x,v.y};
                api.rotate(&mgr,move);
                note("native pivot-relative rotation applied");
            }
            if(!craft&&zoom!=0&&ready()) {
                const float before=menu->zoomDistance;
                const float low=*api.minFactor*mgr.maxZoomModifier,high=-*api.maxFactor*mgr.minZoomModifier;
                float target{};
                if(!PreviewMotion::InspectZoomTarget(before,low,high,zoom,target)) {note("native zoom bounds invalid");return;}
                if(std::abs(target-before)>.0001f) {
                    api.zoom(&mgr,target-before);
                    if(ready()&&menu->zoomDistance==before) menu->zoomDistance=target;
                    note("native bounded pinch zoom applied");
                }
            }
        }
        void StopExamineRotation(RE::ExamineMenu*) {
            Pad::ClearPrompt();g_previewRotating=false;
        }
        void ClearExamine(RE::ExamineMenu* menu,bool discardPan=true) {
            if(discardPan) g_inspectPan={};
            StopExamineRotation(menu);
            g_previewPoints.clear();g_previewZoom=0;g_previewPeak=0;g_inspectTouch={};
        }
        void ExamineRotate(const Top& top,float dx,float dy) {
            if((g_inspectTouch.inspect||g_inspectTouch.craft)&&g_inspectTouch.key.Ready()&&HasNativeInspect(top.menu)) {QueueInspectRotation(top,dx,dy);return;}
            const float len=std::hypot(dx,dy);
            if(!std::isfinite(len)||len<.5f) return;
            const float strength=std::clamp(len/2.f,.8f,1.f);
            Pad::DrivePrompt(true,dx/len*strength,-dy/len*strength,100);
        }
        void ExamineZoom(const Top& top,float change) {
            if(!std::isfinite(change)) return;
            if(g_inspectTouch.inspect&&g_inspectTouch.key.Ready()&&HasNativeInspect(top.menu)) {QueueInspectZoom(top,change);return;}
            g_previewZoom=std::clamp(g_previewZoom+change,-.24f,.24f);
            if(std::abs(g_previewZoom)<.065f) return;
            const bool accepted=Bridge::Send(top.menu,g_previewZoom>0?"previewZoomIn":"previewZoomOut",0,0,0,0,0,0,0,0);
            if(accepted) g_previewZoom-=std::copysign(.065f,g_previewZoom);
            else g_previewZoom=0;
        }
        bool ExamineTouch(const Top& top,const TouchInput::Event& e) {
            if(e.type==TouchInput::Type::kCancel) {
                const bool captured=!g_previewPoints.empty();ClearExamine(nullptr);return captured;
            }
            if(e.type==TouchInput::Type::kDown) {
                if(g_previewPoints.empty()) {
                    if(!e.primary) return false;
                    const auto size=TouchInput::GetClientSize();
                    float x=e.x,y=e.y;
                    if(!Bridge::ToStage(top.menu,size.w,size.h,x,y)) return false;
                    const bool inspect=Bridge::Send(top.menu,"previewInspectHit",x,y,0,0,0,0,0,0);
                    const bool hit=inspect||Bridge::Send(top.menu,"previewHit",x,y,0,0,0,0,0,0);
                    static unsigned traces=0;
                    if(traces<32) {++traces;REX::INFO("examine: UI-only contact hit={} inspect={} at ({:.0f},{:.0f})",hit,inspect,e.x,e.y);}
                    if(!hit||!top.menu->OnStack()||TopTouchMenu().menu!=top.menu) return false;
                    ClearExamine(nullptr);g_previewOrigin={e.x,e.y};
                    g_inspectTouch.inspect=inspect;g_inspectTouch.first=e.id;
                    g_inspectTouch.craft=!inspect&&Config::Get().nativeCraftingMotion;
                    if((inspect||g_inspectTouch.craft)&&PreviewMainThread()&&HasNativeInspect(top.menu)) {
                        auto* menu=static_cast<RE::ExamineMenu*>(top.menu);
                        g_inspectTouch.key=ObservePreview(&menu->inv3DModelManager);
                    }
                }
                if(!g_previewPoints.put(e.id,{e.x,e.y})) {ClearExamine(nullptr);return true;}
                if(g_previewPoints.size()>1) g_inspectPan={};
                if(g_previewPeak>=2) g_inspectTouch.invalid=true;
                g_previewPeak=std::max(g_previewPeak,g_previewPoints.size());
                if(g_previewPoints.size()==2&&g_previewPeak==2&&!g_inspectTouch.invalid) {
                    auto a=g_previewPoints.find(g_inspectTouch.first);
                    if(a!=g_previewPoints.end()&&e.id!=g_inspectTouch.first) {
                        g_inspectTouch.second=e.id;g_inspectTouch.a=a->second;g_inspectTouch.b={e.x,e.y};
                        g_inspectTouch.joined=e.ms;
                    } else g_inspectTouch.invalid=true;
                }
                StopExamineRotation(nullptr);g_previewZoom=0;return true;
            }
            auto it=g_previewPoints.find(e.id);
            if(it==g_previewPoints.end()) return false;
            if(e.type==TouchInput::Type::kUp) {
                g_previewPoints.erase(it);StopExamineRotation(nullptr);g_previewZoom=0;
                if(g_previewPoints.empty()) ClearExamine(nullptr,false);
                else {g_inspectTouch.invalid=true;g_inspectPan={};}
                return true;
            }
            if(e.type!=TouchInput::Type::kMove || g_inspectTouch.invalid) return true;
            const auto old=it->second;it->second={e.x,e.y};
            if(!std::isfinite(e.x)||!std::isfinite(e.y)) {g_inspectTouch.invalid=true;StopExamineRotation(nullptr);return true;}
            if((g_inspectTouch.inspect||g_inspectTouch.craft) && !Bridge::Send(top.menu,g_inspectTouch.craft?"previewCraftActive":"previewInspectActive",0,0,0,0,0,0,0,0)) {
                g_inspectTouch.invalid=true;StopExamineRotation(nullptr);return true;
            }
            if(g_previewPoints.size()==1&&g_previewPeak==1) {
                const bool first=!g_previewRotating;
                if(first && std::hypot(e.x-g_previewOrigin.x,e.y-g_previewOrigin.y)<6.f) return true;
                g_previewRotating=true;
                const float dx=first?e.x-g_previewOrigin.x:e.x-old.x,dy=first?e.y-g_previewOrigin.y:e.y-old.y;
                if(g_inspectTouch.inspect&&g_inspectTouch.key.Ready()&&Config::Get().inspectPan&&HasNativeInspect(top.menu)) QueueInspectPan(top,dx,dy,TouchInput::NowMs());
                else ExamineRotate(top,dx,dy);
                return true;
            }
            if(g_previewPoints.size()!=2||g_previewPeak!=2) return true;
            auto a=g_previewPoints.find(g_inspectTouch.first),z=g_previewPoints.find(g_inspectTouch.second);
            if(a==g_previewPoints.end()||z==g_previewPoints.end()) return true;
            using Mode=PreviewMotion::InspectPairMode;
            auto& mode=g_inspectTouch.mode;
            const float initial=std::hypot(g_inspectTouch.a.x-g_inspectTouch.b.x,g_inspectTouch.a.y-g_inspectTouch.b.y);
            const float after=std::hypot(a->second.x-z->second.x,a->second.y-z->second.y);
            if(mode==Mode::undecided) {
                mode=g_inspectTouch.inspect?PreviewMotion::InspectPair({a->second.x-g_inspectTouch.a.x,a->second.y-g_inspectTouch.a.y},
                    {z->second.x-g_inspectTouch.b.x,z->second.y-g_inspectTouch.b.y},
                    {g_inspectTouch.b.x-g_inspectTouch.a.x,g_inspectTouch.b.y-g_inspectTouch.a.y},e.ms-g_inspectTouch.joined):Mode::pinch;
                if(mode==Mode::undecided) return true;
                REX::INFO("inspect: UI-only pair mode={}",mode==Mode::pinch?"pinch":"anchored rotate");
                if(mode==Mode::pinch && initial>5&&after>5) ExamineZoom(top,std::log(after/initial));
                else if(mode==Mode::rotateFirst) ExamineRotate(top,a->second.x-g_inspectTouch.a.x,a->second.y-g_inspectTouch.a.y);
                else if(mode==Mode::rotateSecond) ExamineRotate(top,z->second.x-g_inspectTouch.b.x,z->second.y-g_inspectTouch.b.y);
                return true;
            }
            if(mode==Mode::pinch) {
                const auto other=e.id==g_inspectTouch.first?z:a;
                const float before=std::hypot(old.x-other->second.x,old.y-other->second.y);
                if(before>5&&after>5) ExamineZoom(top,std::log(after/before));
            } else if((mode==Mode::rotateFirst&&e.id==g_inspectTouch.first)||(mode==Mode::rotateSecond&&e.id==g_inspectTouch.second))
                ExamineRotate(top,e.x-old.x,e.y-old.y);
            return true;
        }
		// Experimental inventory preview path: native setters, live model identity checks.
		struct InventoryPreview {
			RE::TESForm* item=nullptr;
			RE::TESObjectREFR* tempRef=nullptr;
			std::size_t modelCount=0;
			const void* loadTask=nullptr;
			std::uint32_t extra=0;
			float baseScale=0,lastScale=0;
			RE::NiPoint3 basePos{},lastPos{};
			Contacts::Map<PreviewPoint> points;
			bool changedScale=false,changedPos=false,stick=false;
			bool moved=false;
			std::size_t peak=0;
			PreviewPoint origin{};
			PreviewMotion::PinchBatch motion;
            PreviewMotion::Batch rotation;
            PreviewIdentity::Key key{};
		} g_inventory;
		RE::Inventory3DManager* InventoryManager()
		{
			auto* pm=RE::PipboyManager::GetSingleton();
			return pm?&pm->inv3DModelManager:nullptr;
		}
        // A single verified callsite, not a detour of the shared rotation
        // function. Only a fresh menu/manager lease suppresses auto-rotation.
        std::atomic<RE::Inventory3DManager*> g_autoOwner{nullptr};
        std::atomic<std::uint32_t> g_autoEpoch{0},g_autoTime{0};
        NativeRuntime::PreviewVectorFn g_autoOriginal=nullptr;
        void PipboyAutoRotation(RE::Inventory3DManager* mgr,const RE::NiPoint2& delta) {
            if(g_autoOwner.load(std::memory_order_acquire)==mgr&&
                g_autoEpoch.load()==g_transition.load()&&PreviewMotion::Fresh(TouchInput::NowMs(),g_autoTime.load())&&
                PreviewMainThread()&&ObservePreview(mgr).Ready()) return;
            g_autoOriginal(mgr,delta);
        }
        const NativeRuntime::PipboyPreviewEntry& PipboyPreviewEntries() {
            static const auto entry=NativeRuntime::ResolvePipboyPreview();
            return entry;
        }
        bool ArmPipboyFrame(RE::IMenu* menu) {
            if(g_pipboyAdvance) return true;
            if(!menu||!PreviewMainThread()||!g_verifiedPreviewRuntime) return false;
            const auto& entry=PipboyPreviewEntries();
            const auto* vt=*reinterpret_cast<const std::uintptr_t* const*>(menu);
            if(!entry||reinterpret_cast<std::uintptr_t>(vt)!=entry.vtable||vt[4]!=entry.advance) return false;
            g_pipboyAdvance=Hooks::PatchVfunc<Advance_t>(menu,4,&HookedPipboyAdvance,g_pipboyAdvance);
            REX::INFO("preview: verified Pip-Boy post-movie frame hook installed={}",g_pipboyAdvance!=nullptr);
            return g_pipboyAdvance!=nullptr;
        }
        bool ArmPipboyRotation(RE::IMenu* menu) {
            if(g_autoOriginal) return true;
            if(!menu||!PreviewMainThread()||!g_verifiedPreviewRuntime) return false;
            const auto& entry=PipboyPreviewEntries();
            const auto& api=InspectFunctions();
            if(!entry||!api) return false;
            const auto* vt=*reinterpret_cast<const std::uintptr_t* const*>(menu);
            if(reinterpret_cast<std::uintptr_t>(vt)!=entry.vtable||
                (vt[4]!=entry.advance&&!(g_pipboyAdvance&&vt[4]==reinterpret_cast<std::uintptr_t>(&HookedPipboyAdvance)))) return false;
            // The cached frame capability must not authorize a later changed callsite.
            constexpr unsigned char originalCall[]{0xe8,0x54,0x97,0x57,0x00};
            if(!NativeRuntime::Image::Current().Match(0xae4817,originalCall)) return false;
            auto* tramp=F4SE::GetTrampolineInterface();
            if(!tramp) return false;
            auto* stub=static_cast<unsigned char*>(tramp->AllocateFromBranchPool(14));
            if(!stub) return false;
            const auto diff=reinterpret_cast<std::intptr_t>(stub)-static_cast<std::intptr_t>(entry.autoRotateCall+5);
            if(diff<std::numeric_limits<std::int32_t>::min()||diff>std::numeric_limits<std::int32_t>::max()) return false;
            const auto target=reinterpret_cast<std::uintptr_t>(&PipboyAutoRotation);
            unsigned char branch[14]{0xff,0x25,0,0,0,0};
            std::memcpy(branch+6,&target,sizeof(target));
            REL::WriteSafe(stub,branch,sizeof(branch));
            ::FlushInstructionCache(::GetCurrentProcess(),stub,sizeof(branch));
            const auto rel=static_cast<std::int32_t>(diff);
            unsigned char call[5]{0xe8};
            std::memcpy(call+1,&rel,sizeof(rel));
            g_autoOriginal=api.rotate;
            REL::WriteSafe(reinterpret_cast<void*>(entry.autoRotateCall),call,sizeof(call));
            ::FlushInstructionCache(::GetCurrentProcess(),reinterpret_cast<void*>(entry.autoRotateCall),sizeof(call));
            REX::INFO("preview: verified Pip-Boy auto-rotation callsite installed");
            return true;
        }
        void ReleaseAutoRotation() {g_autoOwner.store(nullptr,std::memory_order_release);}
		// Flash submits bounded displacement and recession; native writes occur in the existing UI input hook.
		// No retained scene pointers are dereferenced; every restore revalidates the model.
		struct SlideRequest {
			Scaleform::GFx::Movie* movie=nullptr;
			float fraction=0,recede=0;
			std::uint32_t time=0,serial=0,transition=0;
		} g_slideRequest;
		struct SlideModelState {
			RE::Inventory3DManager* manager=nullptr;
			RE::TESForm* item=nullptr;
			RE::TESObjectREFR* tempRef=nullptr;
			const void* task=nullptr;
			std::size_t count=0;
			std::uint32_t extra=0,serial=0,epoch=0;
            Scaleform::GFx::Movie* movie=nullptr;
            PreviewIdentity::Key key{};
            float baseScale=1.f,lastScale=1.f;
            bool blocked=false,changedScale=false;
		} g_slideModel;
		bool SameSlideModel(RE::Inventory3DManager* m)
		{
			return m && m==g_slideModel.manager && g_slideModel.item && g_slideModel.key.Ready()&&ObservePreview(m)==g_slideModel.key && !m->queueShowItem &&
				m->itemBase==g_slideModel.item && m->tempRef==g_slideModel.tempRef &&
				m->itemExtraIndex==g_slideModel.extra && m->loadedModels.size()==g_slideModel.count &&
				m->loadTask.get()==g_slideModel.task && !m->loadTask.get() && m->modelPositionInScreenCoords;
		}
		void RestoreSlideModel(const Top& top)
        {
            if(!PreviewMainThread() || top.name!="PipboyMenu" || !top.menu || !top.menu->OnStack() ||
                TopTouchMenu().menu!=top.menu || g_slideModel.epoch!=g_transition.load() ||
                top.menu->uiMovie.get()!=g_slideModel.movie) {g_slideModel={};return;}
            auto* m=InventoryManager();
			if(g_slideModel.changedScale && SameSlideModel(m) && PreviewMotion::SameScale(m->modelScale,g_slideModel.lastScale,g_slideModel.baseScale))
                m->SetModelScale(g_slideModel.baseScale);
			g_slideModel={};
		}
		void FlushSlideModel(const Top& top,std::uint32_t now)
		{
            if(!PreviewMainThread()||!g_pipboyAdvance) return;
			const auto r=g_slideRequest;
			if(!Config::Get().experimentalNativePreview || !Config::Get().enabled || !Config::Get().slideEnabled || !Config::Get().slideSyncPreview || !g_verifiedPreviewRuntime ||
				top.name!="PipboyMenu" || !top.menu || top.menu->uiMovie.get()!=r.movie ||
				r.transition!=g_transition.load() || !PreviewMotion::Fresh(now,r.time) || (r.fraction==0 && r.recede==0) ||
				!g_inventory.points.empty()) {
				if(g_slideModel.manager) RestoreSlideModel(top);
				return;
			}
            if(!Bridge::Send(top.menu,"inventorySlideActive",0,0,0,0,0,0,0,0)) {
                if(g_slideModel.manager) RestoreSlideModel(top);
                return;
            }
            if(top.menu!=TopTouchMenu().menu||r.transition!=g_transition.load()) {g_slideModel={};return;}
			if(g_slideModel.serial!=r.serial) {RestoreSlideModel(top);g_slideModel.serial=r.serial;}
			if(g_slideModel.blocked) return;
			auto* m=InventoryManager();
			if(!g_slideModel.manager) {
				if(!m || !m->itemBase || !m->loadedModels.size() || m->queueShowItem || m->loadTask.get() ||
					m->disableInputUserCount>0 || !m->modelPositionInScreenCoords ||
					!std::isfinite(m->modelPosition.x) || !std::isfinite(m->modelPosition.y) ||
					m->modelPosition.x<0 || m->modelPosition.x>1 || m->modelPosition.y<0 || m->modelPosition.y>1) return;
				g_slideModel.key=ObservePreview(m);
                if(!g_slideModel.key.Ready()) return;
                g_slideModel.epoch=r.transition;g_slideModel.movie=r.movie;
                g_slideModel.manager=m;g_slideModel.item=m->itemBase;g_slideModel.tempRef=m->tempRef;
				g_slideModel.task=m->loadTask.get();g_slideModel.count=m->loadedModels.size();
				if(!std::isfinite(m->modelScale) || m->modelScale<=0) {g_slideModel={};return;}
                g_slideModel.extra=m->itemExtraIndex;
				g_slideModel.baseScale=g_slideModel.lastScale=m->modelScale;
			}
			if(!SameSlideModel(m) || m->disableInputUserCount>0 || !PreviewMotion::SameScale(m->modelScale,g_slideModel.lastScale,g_slideModel.baseScale)) {
				RestoreSlideModel(top);g_slideModel.serial=r.serial;g_slideModel.blocked=true;return;
			}
            // Visual only: no model-position, material, alpha or renderer writes.
            // Scale relative to the selected item's own native baseline.
            const float scale=g_slideModel.baseScale*PreviewMotion::SlideScale(r.recede);
            if(!std::isfinite(scale)||scale<=0.f) return;
            // Relative tolerance also works for already-small vanilla models.
            if(std::abs(scale-m->modelScale)>=std::max(.000001f,g_slideModel.baseScale*.0005f)) {
                m->SetModelScale(scale);
                if(!SameSlideModel(m)||!std::isfinite(m->modelScale)||m->modelScale<=0.f) {
                    g_slideModel.blocked=true;return;
                }
                g_slideModel.lastScale=m->modelScale;g_slideModel.changedScale=true;
            }
		}
		bool SameInventory(RE::Inventory3DManager* mgr)
		{
			return mgr && g_inventory.item && g_inventory.key.Ready()&&ObservePreview(mgr)==g_inventory.key && !mgr->queueShowItem && mgr->loadedModels.size()>0 &&
				mgr->itemBase==g_inventory.item && mgr->itemExtraIndex==g_inventory.extra &&
				mgr->tempRef==g_inventory.tempRef && mgr->loadedModels.size()==g_inventory.modelCount &&
				mgr->loadTask.get()==g_inventory.loadTask;
		}
		bool InventoryStick(RE::Inventory3DManager* mgr,float x,float y)
		{
			RE::ThumbstickEvent ev{};
			ev.device=RE::INPUT_DEVICE::kGamepad;
			ev.eventType=RE::INPUT_EVENT_TYPE::kThumbstick;
			ev.idCode=RE::ThumbstickEvent::kRight;
			ev.xValue=std::clamp(x,-1.0f,1.0f);ev.yValue=std::clamp(y,-1.0f,1.0f);
			// Use the manager's own virtual dispatch only if it accepts this input.
			if(!mgr->ShouldHandleEvent(&ev)) return false;
			mgr->OnThumbstickEvent(&ev);return true;
		}
		bool FlushInventoryMotion(RE::Inventory3DManager* mgr)
		{
			if(!PreviewMainThread()) return true; // consume only on main thread
            const auto d=g_inventory.motion.Take();
            const auto rotation=g_inventory.rotation.Take();
			if(!SameInventory(mgr) || g_transition.load()!=g_seenTransition || mgr->disableInputUserCount>0 || !mgr->modelPositionInScreenCoords) return false;
			if(g_autoOriginal&&!g_inventory.points.empty()) {
                g_autoEpoch.store(g_transition.load());g_autoTime.store(TouchInput::NowMs());g_autoOwner.store(mgr,std::memory_order_release);
                if(rotation.x!=0||rotation.y!=0) {
                    const auto size=TouchInput::GetClientSize();
                    const auto v=PreviewMotion::InspectRotation(rotation,float(size.h));
                    const RE::NiPoint2 delta{v.x,v.y};g_autoOriginal(mgr,delta);
                    if(!SameInventory(mgr)) return false;
                }
            }
			if(d.logScale!=0) {
				const float scale=std::clamp(mgr->modelScale*std::exp(d.logScale),g_inventory.baseScale*0.5f,g_inventory.baseScale*1.8f);
				if(!std::isfinite(scale)) return false;
				mgr->SetModelScale(scale);
				if(!SameInventory(mgr)) return false;
				g_inventory.lastScale=mgr->modelScale;g_inventory.changedScale=true;
			}
			if(d.x!=0 || d.y!=0) {
				auto pos=mgr->modelPosition;
				pos.x=std::clamp(pos.x+d.x,0.1f,0.9f);pos.y=std::clamp(pos.y+d.y,0.1f,0.9f);
				if(!std::isfinite(pos.x)||!std::isfinite(pos.y)) return false;
				mgr->SetModelScreenPosition(pos,true);
				if(!SameInventory(mgr)) return false;
				g_inventory.lastPos=mgr->modelPosition;g_inventory.changedPos=true;
			}
			return true;
		}
		void ResetInventory(bool restore)
		{
            ReleaseAutoRotation();
			if(g_inventory.item && PreviewMainThread()) {
				auto* mgr=InventoryManager();
				if(SameInventory(mgr)) {
					if(g_inventory.stick) InventoryStick(mgr,0,0);
					if(restore && SameInventory(mgr) && g_inventory.changedScale && std::abs(mgr->modelScale-g_inventory.lastScale)<0.001f)
						mgr->SetModelScale(g_inventory.baseScale);
					if(restore && SameInventory(mgr) && g_inventory.changedPos && mgr->modelPositionInScreenCoords && mgr->modelPosition==g_inventory.lastPos)
						mgr->SetModelScreenPosition(g_inventory.basePos,true);
				}
			}
			g_inventory={};
		}
		void EndInventoryCapture(const Top& top,bool restore)
		{
			ResetInventory(restore);
			Bridge::Send(top.menu,"inventoryPreviewEnd",0,0,0,0,0,0,0,0);
		}
		bool InventoryTouch(const Top& top,const TouchInput::Event& e)
		{
			if(!PreviewMainThread()) return false;
            auto* mgr=InventoryManager();
			if(e.type==TouchInput::Type::kCancel) {
				bool captured=!g_inventory.points.empty();EndInventoryCapture(top,true);return captured;
			}
			if(g_inventory.item && !SameInventory(mgr)) {
				const bool captured=!g_inventory.points.empty();EndInventoryCapture(top,false);
				if(captured && e.type!=TouchInput::Type::kDown) return true;
			}
			if(!mgr || !mgr->itemBase || !mgr->loadedModels.size() || mgr->queueShowItem ||
				mgr->disableInputUserCount>0 || !mgr->modelPositionInScreenCoords ||
				!std::isfinite(mgr->modelScale) || mgr->modelScale<=0 ||
				!std::isfinite(mgr->modelPosition.x) || !std::isfinite(mgr->modelPosition.y) ||
				mgr->modelPosition.x<0 || mgr->modelPosition.x>1 || mgr->modelPosition.y<0 || mgr->modelPosition.y>1) {
				bool captured=!g_inventory.points.empty();EndInventoryCapture(top,false);return captured;
			}
			const auto size=TouchInput::GetClientSize();
			const auto& tune=Config::Get().pipboy;
			float x=0,y=0;
			if(!ScreenMap::Map(top.name,e.x,e.y,size.w,size.h,x,y,false)) {
				bool captured=!g_inventory.points.empty();if(captured) EndInventoryCapture(top,true);return captured;
			}
			const float nx=x/tune.menuW,ny=y/tune.menuH;
			if(e.type==TouchInput::Type::kDown) {
				if(g_inventory.points.empty()) {
					float sx=x,sy=y;
					const bool nearPreview=std::abs(nx-mgr->modelPosition.x)<0.17f && std::abs(ny-mgr->modelPosition.y)<0.20f;
					if(!e.primary || !nearPreview || !Bridge::ToStage(top.menu,tune.menuW,tune.menuH,sx,sy) ||
						!Bridge::Send(top.menu,"inventoryPreviewBegin",sx,sy,0,0,0,0,0,0)) {
						if(e.primary) EndInventoryCapture(top,true);
						return false;
					}
					if(!g_inventory.item) {
						g_inventory.key=ObservePreview(mgr);
                        if(!g_inventory.key.Ready()) {EndInventoryCapture(top,false);return false;}
                        g_inventory.item=mgr->itemBase;g_inventory.extra=mgr->itemExtraIndex;
						g_inventory.tempRef=mgr->tempRef;g_inventory.modelCount=mgr->loadedModels.size();
						g_inventory.loadTask=mgr->loadTask.get();
						g_inventory.baseScale=g_inventory.lastScale=mgr->modelScale;
						g_inventory.basePos=g_inventory.lastPos=mgr->modelPosition;
						REX::INFO("preview: captured item model scale {} pos ({},{},{})",mgr->modelScale,mgr->modelPosition.x,mgr->modelPosition.y,mgr->modelPosition.z);
					}
				}
				if(g_inventory.points.empty()) {
                    g_inventory.origin={e.x,e.y};g_inventory.moved=false;g_inventory.peak=0;
                    ArmPipboyRotation(top.menu);
                }
				if(!g_inventory.points.put(e.id,{nx,ny})) {EndInventoryCapture(top,true);return true;}
				g_inventory.peak=std::max(g_inventory.peak,g_inventory.points.size());return true;
			}
			auto it=g_inventory.points.find(e.id);
			if(it==g_inventory.points.end()) return false;
			if(!Bridge::Send(top.menu,"inventoryPreviewPage",0,0,0,0,0,0,0,0)) {EndInventoryCapture(top,true);return true;}
			if(e.type==TouchInput::Type::kUp) {
				if(!FlushInventoryMotion(mgr)) {EndInventoryCapture(top,false);return true;}
				g_inventory.points.erase(it);
				if(g_inventory.stick) InventoryStick(mgr,0,0);
				g_inventory.stick=false;
				if(g_inventory.points.empty() && g_inventory.peak==1 && !g_inventory.moved &&
					std::hypot(e.x-g_inventory.origin.x,e.y-g_inventory.origin.y)<=12.0f) {
					float sx=x,sy=y;
					if(Bridge::ToStage(top.menu,tune.menuW,tune.menuH,sx,sy) &&
						Bridge::Send(top.menu,"inventoryInspectTap",sx,sy,0,0,0,0,0,0)) {
						if(Config::Get().logInput) REX::INFO("preview: captured model tap requested inspect");
					}
				}
				if(g_inventory.points.empty()) {ReleaseAutoRotation();Bridge::Send(top.menu,"inventoryPreviewEnd",0,0,0,0,0,0,0,0);}
				return true;
			}
			if(std::hypot(e.x-g_inventory.origin.x,e.y-g_inventory.origin.y)>12.0f) g_inventory.moved=true;
			if(g_inventory.peak==1 && !g_inventory.moved) {it->second={nx,ny};return true;}
			const auto old=it->second;
			if(g_inventory.points.size()==1 && g_inventory.peak==1) {
				const float dx=nx-old.x,dy=old.y-ny;
				if(g_autoOriginal) g_inventory.rotation.Add(dx*size.w,-dy*size.h);
                else g_inventory.stick=InventoryStick(mgr,dx*16,dy*16) || g_inventory.stick;
			} else if(g_inventory.points.size()==2) {
				if(g_inventory.stick) {InventoryStick(mgr,0,0);g_inventory.stick=false;}
				auto other=g_inventory.points.begin();if(other==it) ++other;
				const float before=std::hypot((old.x-other->second.x)*tune.menuW,(old.y-other->second.y)*tune.menuH);
				const float after=std::hypot((nx-other->second.x)*tune.menuW,(ny-other->second.y)*tune.menuH);
				const float logScale=before>8 && after>8?std::log(std::clamp(after/before,0.85f,1.15f)):0.0f;
				g_inventory.motion.Add((nx-old.x)*0.5f,(ny-old.y)*0.5f,logScale);
			}
			it->second={nx,ny};return true;
		}

		bool ControllerStyle()
		{
			return Config::Get().inputStyle == Config::InputStyle::kController;
		}
		int       g_lockLogs = 0;

		enum class LockRole
		{
			kNone,  // touched neither the pin nor the lock
			kPin,   // dragging the bobby pin
			kLock   // rotating the lock
		};

		struct LockFinger
		{
			LockRole role{ LockRole::kNone };
			float    startAngle{ 0 };  // finger angle around the lock when it landed (deg)
			float    startPick{ 0 };   // pick angle when the pin was grabbed
            float pinDelta{0};
            bool pinMoved{false};
            bool regrabPin{false};
            float pivotX{},pivotY{},clientHeight{};
            LockTouchPolicy::PolarGrab grab{};
			float    lastAngle{ 0 };
			float    turned{ 0 };      // accumulated clockwise rotation of a lock finger (deg)
			bool     turning{ false };
		};
		Contacts::Map<LockFinger> g_lockFingers;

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
			// MenuCursor is in physical screen pixels. The native menu converts it
			// to screen UV itself; pre-mapping here used to apply the transform twice.
			const auto spanX=static_cast<float>(a_cursor->maxCursorX-a_cursor->minCursorX);
			const auto spanY=static_cast<float>(a_cursor->maxCursorY-a_cursor->minCursorY);
			x=a_cursor->minCursorX+static_cast<std::int32_t>(fx/size.w*spanX);
			y=a_cursor->minCursorY+static_cast<std::int32_t>(fy/size.h*spanY);
			if (log) {
				++g_overrideLogs;
				REX::INFO("cursor: finger ({}, {}) of {}x{} -> cursor ({}, {}) in {} [was ({}, {}), range x {}..{} y {}..{}]",
					fx, fy, size.w, size.h, x, y, a_menu, a_cursor->cursorPosX, a_cursor->cursorPosY,
					a_cursor->minCursorX, a_cursor->maxCursorX, a_cursor->minCursorY, a_cursor->maxCursorY);
			}
			a_cursor->cursorPosX = x;
			a_cursor->cursorPosY = y;
		}

		// ---- lockpicking --------------------------------------------------------------------------------------
		// Each finger gets a role from where it lands, so both work on their own and at the same time:
		//   on the bobby pin  -> drag it: the pin turns with the finger around the lock (relative to the grab);
		//   on the lock       -> rotate clockwise to turn the lock; it keeps turning while that finger stays
		//                        rotated, and stops when the finger rotates back or lifts.
		// Angles are measured around the lock's centre: 0 = straight up, positive = clockwise (to the right).

		float Wrap(float a_deg)
		{
			while (a_deg > 180.0f) {
				a_deg -= 360.0f;
			}
			while (a_deg < -180.0f) {
				a_deg += 360.0f;
			}
			return a_deg;
		}

		// the lock's centre on screen (client pixels): its model projected, else the middle of the screen
		void LockCentre(RE::LockpickingMenu* a_lock, float& a_x, float& a_y)
		{
			const auto size = TouchInput::GetClientSize();
			a_x = size.w * 0.5f;
			a_y = size.h * 0.5f;
			float px, py;
			if (a_lock->lockRoot && ScreenMap::ProjectObject(a_lock->lockRoot.get(), px, py) && px > 0.05f && px < 0.95f &&
				py > 0.05f && py < 0.95f) {
				a_x = px * size.w;
				a_y = py * size.h;
			}
		}

		void FingerPolar(RE::LockpickingMenu* a_lock, float a_x, float a_y, float& a_angle, float& a_dist)
		{
			float cx, cy;
			LockCentre(a_lock, cx, cy);
			const float dx = a_x - cx, dy = a_y - cy;
			a_dist = std::hypot(dx, dy);
			a_angle = std::atan2(dx, -dy) * 180.0f / std::numbers::pi_v<float>;
		}

		bool UseNativeLockPad() {return ControllerStyle() && Pad::Installed();}
        // Verified native calls from the uploaded 1.11.240 executable.
        // No instruction patches: original engine functions retain clamping,
        // sound, animation, pin damage and unlock decisions.
        NativeRuntime::LockFunctions g_nativeLock;
        std::atomic<bool> g_nativeLockReady{false};
        std::atomic<bool> g_nativeLockInputReady{false};
        using LockStickFn=void (*)(RE::BSInputEventUser*,const RE::ThumbstickEvent*);
        using LockMouseFn=void (*)(RE::BSInputEventUser*,const RE::MouseMoveEvent*);
        LockStickFn g_lockStick=nullptr;
        LockMouseFn g_lockMouse=nullptr;
        RE::LockpickingMenu* g_nativeTurnOwner=nullptr;
        std::uint32_t g_nativeTurnEpoch=0;
        void VerifyNativeLock() {
            static std::once_flag once;
            std::call_once(once,[]{
                if(!g_verifiedPreviewRuntime) return;
                g_nativeLock=NativeRuntime::ResolveLock(reinterpret_cast<std::uintptr_t>(g_lockAdvance));
                if(!g_nativeLock) {
                    REX::WARN("lockpick: native runtime image/signature validation failed; using fallback");
                    return;
                }
                g_nativeLockReady.store(true,std::memory_order_release);
                REX::INFO("lockpick: verified native pin, turn-input and signed cylinder routines");
            });
        }
        bool NativeAngleLock() {
            return g_nativeLockReady.load(std::memory_order_acquire)&&g_nativeLockInputReady.load(std::memory_order_acquire)&&
                Config::Get().anchorLockControls&&Config::Get().nativeAngleCalls;
        }
        // Publish a bounded, menu-specific target from the input processor.
        // Only the existing native AdvanceMovie hook applies native movement.
        struct LockPoseRequest {
            RE::LockpickingMenu* owner{};
            std::uint32_t epoch{},issued{};
            float pin{},travel{},drive{};
            bool pinOwned{},turnOwned{};
        };
        std::mutex g_lockPoseMutex;
        LockPoseRequest g_lockPose{};
        void ClearLockPose() {
            {std::scoped_lock guard{g_lockPoseMutex};g_lockPose={};}
            Pad::ClearLock();
        }
        LockPoseRequest ReadLockPose() {
            std::scoped_lock guard{g_lockPoseMutex};return g_lockPose;
        }
        bool ValidLockPose(const LockPoseRequest& request,RE::LockpickingMenu* lock) {
            return request.owner==lock && Config::Get().enabled && Config::Get().lockpickTouch &&
                LockTouchPolicy::Lease(lock->OnStack(),TouchInput::FingerActive(0),TouchInput::NowMs(),
                    request.issued,request.epoch,g_transition.load()) && TopTouchMenu().menu==lock &&
                lock->modelsInit && !lock->animating && !lock->menuCleanedUp && !lock->tutorialMenuOpening;
        }
        bool SuppressLockMotion(RE::BSInputEventUser* self) {
            if(!NativeAngleLock()) return false;
            const auto request=ReadLockPose();
            if(!request.owner||static_cast<RE::BSInputEventUser*>(request.owner)!=self) return false;
            return ValidLockPose(request,request.owner);
        }
        void HookedLockStick(RE::BSInputEventUser* self,const RE::ThumbstickEvent* e) {
            if(!SuppressLockMotion(self)) g_lockStick(self,e);
        }
        void HookedLockMouse(RE::BSInputEventUser* self,const RE::MouseMoveEvent* e) {
            if(!SuppressLockMotion(self)) g_lockMouse(self,e);
        }
        void VerifyLockInput(RE::LockpickingMenu* lock) {
            static std::once_flag once;
            std::call_once(once,[lock]{
                if(!g_nativeLockReady.load(std::memory_order_acquire)) return;
                auto* input=static_cast<RE::BSInputEventUser*>(lock);
                auto* vt=*reinterpret_cast<std::uintptr_t**>(input);
                if(!NativeRuntime::LockInputEntries(vt[4],vt[6])) {
                    REX::WARN("lockpick: native input entries changed; using feedback fallback");
                    return;
                }
                g_lockStick=Hooks::PatchVfunc<LockStickFn>(input,4,&HookedLockStick,g_lockStick);
                g_lockMouse=Hooks::PatchVfunc<LockMouseFn>(input,6,&HookedLockMouse,g_lockMouse);
                g_nativeLockInputReady.store(g_lockStick&&g_lockMouse,std::memory_order_release);
                REX::INFO("lockpick: native motion ownership installed={}",g_nativeLockInputReady.load());
            });
        }
        void PublishLockPose(RE::LockpickingMenu* lock,std::uint32_t epoch) {
            if(!Config::Get().enabled || !Config::Get().lockpickTouch || g_lockFingers.empty() ||
               !TouchInput::FingerActive(0) || epoch!=g_transition.load() ||
               !lock->modelsInit || lock->menuCleanedUp || lock->tutorialMenuOpening) {
                ClearLockPose();return;
            }
            LockPoseRequest request{};
            request.owner=lock;request.epoch=epoch;request.issued=TouchInput::NowMs();
            for(auto& [id,f]:g_lockFingers) {
                if(f.role==LockRole::kPin) {
                    if(g_turning || lock->animating) {
                        f.pinMoved=false;f.regrabPin=true;continue;
                    }
                    if(f.pinMoved && !f.regrabPin) {
                        request.pin=LockTouchPolicy::NativePin(f.grab.target);
                        request.pinOwned=std::isfinite(request.pin);
                    }
                }
            }
            request.turnOwned=g_turning && !lock->animating;
            request.travel=g_lockTarget;
            const auto& cfg=Config::Get();
            const bool anchored=cfg.anchorLockControls;
            request.drive=!NativeAngleLock()&&request.turnOwned?(anchored?
                LockTouchPolicy::AnchorDrive(request.travel,lock->lockAngle,cfg.lockOpenAngle):
                LockTouchPolicy::Torque(request.travel,true,cfg.lockFollowsFinger,cfg.lockOpenAngle)):0.f;
            {std::scoped_lock guard{g_lockPoseMutex};g_lockPose=request;}
            if(UseNativeLockPad() && g_lockPadActive.load()) {
                const auto aim=!anchored&&cfg.nativePinInput&&request.pinOwned&&!request.turnOwned&&!lock->turningLock?
                    LockTouchPolicy::PinStick(request.pin):LockTouchPolicy::Stick{};
                Pad::DriveLock(epoch,request.drive,aim.x,aim.y);
            } else Pad::ClearLock();
        }

        void UpdateTurning(RE::LockpickingMenu* a_lock, const char* a_why)
		{
			bool  turning = false;
			float target = 0;
			for (const auto& [id, f] : g_lockFingers) {
				if (f.role == LockRole::kLock && f.turning) {
					turning = true;
					target = std::max(target, f.turned);
				}
			}
			g_lockTarget = std::clamp(target, 0.0f, Config::Get().lockOpenAngle);
			if (turning == g_turning) {
				return;
			}
			g_turning = turning;
			if (!turning) {
                if(!NativeAngleLock()&&!UseNativeLockPad()) a_lock->turningLock = false;
                else Pad::ClearLock();
			}
			REX::INFO("lockpick: {} -> {} (lockAngle {:.2f}, pickAngle {:.2f})", a_why,
				turning ? "turning the lock" : "lock released", a_lock->lockAngle, a_lock->pickAngle);
		}

		void LockpickFinger(RE::IMenu* a_menu, const TouchInput::Event& a_event)
		{
			auto* lock = static_cast<RE::LockpickingMenu*>(a_menu);
			const auto& cfg = Config::Get();
			const auto size = TouchInput::GetClientSize();
			float angle, dist;
			float cx=0,cy=0;
            LockCentre(lock,cx,cy);
            if(a_event.type!=TouchInput::Type::kDown) {
                auto it=g_lockFingers.find(a_event.id);
                if(it!=g_lockFingers.end()) {cx=it->second.pivotX;cy=it->second.pivotY;}
            }
            const float dx=a_event.x-cx,dy=a_event.y-cy;
            dist=std::hypot(dx,dy);angle=std::atan2(dx,-dy)*180.f/std::numbers::pi_v<float>;

			switch (a_event.type) {
			case TouchInput::Type::kDown:
				{
					LockFinger f;
                    f.pivotX=cx;f.pivotY=cy;f.clientHeight=size.h;
					const float lockRadius = cfg.lockRadius * size.h;
					const float screenPin=LockTouchPolicy::ScreenPin(lock->pickAngle);
                    float fromPin=std::abs(Wrap(angle-screenPin));
                    bool pinOwned=false,lockOwned=false;
                    for(const auto& [id,other]:g_lockFingers) {
                        if(id==a_event.id) continue;
                        pinOwned|=other.role==LockRole::kPin;
                        lockOwned|=other.role==LockRole::kLock;
                    }
                    using Role=LockTouchPolicy::Role;
                    const bool ready=lock->modelsInit && !lock->animating && !lock->menuCleanedUp &&
                        !lock->tutorialMenuOpening && std::isfinite(lock->pickAngle);
                    static unsigned meshLogs=0;
                    const bool meshLog=ready&&cfg.lockMeshPicking&&meshLogs<(cfg.logInput?12u:4u);
                    if(meshLog) ++meshLogs;
                    const int surface=ready&&cfg.lockMeshPicking?
                        ScreenMap::LockMeshPick(lock,a_event.x,a_event.y,size.w,size.h,pinOwned,lockOwned,cx,cy,meshLog):0;
                    // Preserve a recovered pivot even without CPU triangle data.
                    f.pivotX=cx;f.pivotY=cy;
                    const float sx=a_event.x-cx,sy=a_event.y-cy;
                    dist=std::hypot(sx,sy);angle=std::atan2(sx,-sy)*180.f/std::numbers::pi_v<float>;
                    fromPin=std::abs(Wrap(angle-screenPin));
                    const auto role=!ready?Role::none:surface==2?Role::pin:surface==3?Role::lock:surface==1?Role::none:
                        LockTouchPolicy::FallbackGrip(dist,size.h,angle,fromPin,cfg.lockRadius,cfg.pinHitDeg,pinOwned,lockOwned);
                    if(role==LockTouchPolicy::Role::pin) {
                        f.role=LockRole::kPin;f.startAngle=angle;f.lastAngle=angle;f.startPick=screenPin;
                        f.grab.Begin(angle,screenPin);f.grab.rebase=dist<.10f*size.h;
                    } else if(role==LockTouchPolicy::Role::lock) {
                        f.role=LockRole::kLock;f.lastAngle=angle;
                        f.grab.Begin(angle,std::clamp(lock->lockAngle,0.f,cfg.lockOpenAngle));f.grab.rebase=dist<.10f*size.h;
                        if(NativeAngleLock()) {f.turned=f.grab.target;f.turning=f.turned>.1f;f.pinMoved=f.turning;}
                    }
					if(f.role!=LockRole::kNone && !g_lockFingers.put(a_event.id,f)) {g_lockFingers.clear();ClearLockPose();UpdateTurning(lock,"contact overflow");return;}
                    if(f.role==LockRole::kLock&&f.turning) UpdateTurning(lock,"cylinder regrab");
					if (g_lockLogs < (cfg.logInput?200:32)) {
						++g_lockLogs;
						const float cx=f.pivotX,cy=f.pivotY;
						REX::INFO("lockpick: finger {} down at ({}, {}): {:.1f} deg, {:.0f} px from lock centre ({:.0f}, {:.0f}); "
								  "pin screen {:.2f} native {:.2f} deg ({:.1f} away), lock radius {:.0f} px -> {}",
							a_event.id, a_event.x, a_event.y, angle, dist, cx, cy, screenPin,lock->pickAngle, fromPin, lockRadius,
							f.role == LockRole::kPin ? "PIN" : f.role == LockRole::kLock ? "LOCK" : "nothing");
					}
				}
				break;
			case TouchInput::Type::kMove:
				{
					auto it = g_lockFingers.find(a_event.id);
					if (it == g_lockFingers.end()) {
						break;
					}
					auto& f = it->second;
					if (f.role == LockRole::kPin) {
                        if(!g_turning && !lock->animating && lock->modelsInit) {
                            if(f.regrabPin) {
                                f.startPick=LockTouchPolicy::ScreenPin(lock->pickAngle);
                                f.grab.Begin(angle,f.startPick);f.regrabPin=false;
                            }
                            const auto next=f.grab.Move(angle,dist,f.clientHeight,-90.f,90.f,cfg.anchorLockControls);
                            f.pinDelta=next-f.startPick;
                            if(std::abs(f.pinDelta)>=.1f) f.pinMoved=true;
                        } else {f.pinMoved=false;f.regrabPin=true;}
					} else if (f.role == LockRole::kLock) {
                        // Only genuine rotation about the projected pivot.
                        // A radial swipe or a pass over center cannot create torque.
                        const float before=f.grab.target;
                        f.turned=f.grab.Move(angle,dist,f.clientHeight,0.f,cfg.lockOpenAngle,cfg.anchorLockControls);
                        if(std::abs(f.turned-before)>.01f) f.pinMoved=true;
                        f.lastAngle=angle;
                        const bool was=f.turning;
                        f.turning=cfg.anchorLockControls?LockTouchPolicy::AnchorTurnHeld(f.turned,f.pinMoved):
                            UseNativeLockPad()?LockTouchPolicy::TurnHeld(f.turned,was,cfg.lockFollowsFinger?6.f:cfg.lockTurnDeg):
                            (cfg.lockFollowsFinger ? f.turned >= 2.0f : f.turned >= cfg.lockTurnDeg);
						if (f.turning != was || f.turning) {
							UpdateTurning(lock, f.turning ? "lock finger rotated" : "lock finger rotated back");
						}
					}
				}
				break;
			case TouchInput::Type::kCancel:
			case TouchInput::Type::kUp:
				g_lockFingers.erase(a_event.id);
                ClearLockPose();
				UpdateTurning(lock, "finger lifted");
				break;
			}
		}

		void ProcessTouch(bool fromPlayer=false,RE::IMenu* expected=nullptr);
		void UpdateMenuState(const Top& a_top);

        void HookedExamineAdvance(RE::IMenu* menu,float delta,std::uint64_t time) {
            if(menu->OnStack()) ProcessTouch(false,menu);
            g_examineAdvance(menu,delta,time);
        }
        void ArmExamineAdvance(RE::IMenu* menu) {
            if(g_examineAdvance||!HasNativeInspect(menu)) return;
            const auto* vt=*reinterpret_cast<const std::uintptr_t* const*>(menu);
            if(vt[4]!=InspectFunctions().advanceEntry) return;
            g_examineAdvance=Hooks::PatchVfunc<Advance_t>(menu,4,&HookedExamineAdvance,g_examineAdvance);
            REX::INFO("inspect: verified native frame input hook installed={}",g_examineAdvance!=nullptr);
        }
        void HookedMainAdvance(RE::IMenu* menu,float delta,std::uint64_t time) {
            if(menu->OnStack() && std::string_view(menu->menuName.c_str())=="MainMenu") ProcessTouch(false,menu);
            g_mainAdvance(menu,delta,time);
        }

		// Per frame while lockpicking: long presses need time to pass, and the turn is held every frame.
		void HookedLockAdvance(RE::IMenu* a_menu, float a_delta, std::uint64_t a_time)
		{
            auto* lock = static_cast<RE::LockpickingMenu*>(a_menu);
            VerifyNativeLock();
            VerifyLockInput(lock);
            if(a_menu->OnStack()) ProcessTouch(false,a_menu);
            const auto request=ReadLockPose();
            const bool valid=ValidLockPose(request,lock);
            const bool turn=valid && request.turnOwned;
            const float oldPin=lock->pickAngle;
            const bool anchored=Config::Get().anchorLockControls;
            const bool nativePin=!anchored&&UseNativeLockPad()&&Config::Get().nativePinInput;
            const bool direct=NativeAngleLock();
            bool pin=valid&&request.pinOwned&&!turn&&!lock->turningLock;
            const auto epoch=g_transition.load();
            auto* main=RE::Main::GetSingleton();
            const bool ready=main&&main->threadID==::GetCurrentThreadId()&&
                a_menu->OnStack()&&TopTouchMenu().menu==lock&&lock->modelsInit&&
                !lock->animating&&!lock->menuCleanedUp&&!lock->tutorialMenuOpening;
            if(g_nativeTurnOwner!=lock||g_nativeTurnEpoch!=epoch) g_nativeTurnOwner=nullptr;
            if(direct) {
                // Release using the exact native zero-input branch, then let
                // AdvanceMovie perform its own spring return.
                if(g_nativeTurnOwner==lock&&(!turn||!ready)) {
                    if(ready&&lock->turningLock) g_nativeLock.turnInput(lock,0.f);
                    g_nativeTurnOwner=nullptr;
                }
                pin=valid&&request.pinOwned&&!turn&&!lock->turningLock&&ready;
                if(pin&&lock->pickModel&&std::isfinite(lock->pickAngle)) {
                    const float move=LockTouchPolicy::NativePinDelta(request.pin,lock->pickAngle);
                    if(std::abs(move)>.005f) g_nativeLock.pin(lock,move);
                }
                if(turn&&ready&&lock->lockModel&&lock->lockRotateAnim&&std::isfinite(lock->lockAngle)) {
                    const float limit=*g_nativeLock.openAngle;
                    const float speed=*g_nativeLock.turnSpeed;
                    const float dt=*g_nativeLock.frameDelta;
                    if(std::isfinite(limit)&&limit>0.f&&limit<=180.f&&std::isfinite(speed)&&speed>0.f&&
                        std::isfinite(dt)&&dt>0.f&&dt<=.25f) {
                        const float target=std::clamp(request.travel,0.f,limit);
                        const float move=LockTouchPolicy::NativeCylinderDelta(target,lock->lockAngle,limit);
                        // Nonzero native input initializes the vanilla resistance
                        // limit and sound state. It scales by speed*frameDelta.
                        // Once initialized, signed native cylinder increments
                        // support reverse motion without the spring/joystick loop.
                        if(g_nativeTurnOwner!=lock&&lock->turningLock) g_nativeLock.turnInput(lock,0.f);
                        if(!lock->turningLock) {
                            if(move>.005f) {
                                const float input=move/(speed*dt);
                                if(std::isfinite(input)&&input<=4096.f) {
                                    g_nativeLock.turnInput(lock,input);
                                    g_nativeTurnOwner=lock;g_nativeTurnEpoch=epoch;
                                }
                            }
                        } else {
                            g_nativeTurnOwner=lock;g_nativeTurnEpoch=epoch;
                            if(std::abs(move)>.005f) g_nativeLock.cylinder(lock,move);
                        }
                    }
                }
            } else {
                if(pin&&!nativePin) lock->pickAngle=request.pin;
                if(valid&&!UseNativeLockPad()&&(turn||anchored)) lock->turningLock=turn&&request.drive>0.f;
            }
            g_lockAdvance(a_menu,a_delta,a_time);
            static std::uint32_t last=0;static unsigned count=0;
            const auto now=TouchInput::NowMs();
            if((pin||turn) && now-last>=150 && count<120 && ValidLockPose(request,lock)) {
                last=now;++count;
                REX::INFO("lockpick: pose backend={} pinBefore={:.2f} pinTarget={:.2f} pinAfter={:.2f} screenAfter={:.2f} lockTarget={:.2f} lockAfter={:.2f} drive={:.2f} pinOwned={} turnOwned={} nativeTurning={}",
                    direct?"native-angle":anchored?"anchor-feedback":nativePin?"native-stick":"direct-field",oldPin,pin?request.pin:oldPin,lock->pickAngle,LockTouchPolicy::ScreenPin(lock->pickAngle),
                    request.travel,lock->lockAngle,request.drive,pin,turn,lock->turningLock);
            }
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
			if (a_event && top.menu && !ControllerStyle() && CursorTakesFinger(top.name)) {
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

		const Config::Settings::ScreenTune& TuneFor(const std::string& a_menu)
		{
			return a_menu == "PipboyMenu" ? Config::Get().pipboy : Config::Get().terminal;
		}

		// Controller style: a tap selects the list entry under the finger; tapping the selected one presses A.
		// Anywhere else (hacking words, buttons, tabs) the spot is clicked inside Flash only, so the game's
		// prompts stay on controller.
		void ControllerTap(const Top& a_top, float a_x, float a_y)
		{
			const auto size = TouchInput::GetClientSize();
			// where the tap is: for the bridge (x, y within w x h; 0x0 = already stage coordinates) and for a click
			float x = a_x, y = a_y, w = size.w, h = size.h;
			float clickX = a_x, clickY = a_y, clickW = size.w, clickH = size.h;
			if (ScreenMap::Is3DMenu(a_top.name)) {
				if (!ScreenMap::Map(a_top.name, a_x, a_y, size.w, size.h, x, y, true)) {
					REX::INFO("tap: off the {} screen", a_top.name);
					return;
				}
				const auto& tune = a_top.name == "PipboyMenu" ? Config::Get().pipboy : Config::Get().terminal;
				clickX = x;
				clickY = y;
				clickW = tune.menuW;
				clickH = tune.menuH;
				if (!Bridge::ToStage(a_top.menu, clickW, clickH, x, y)) {
					return;
				}
				w = h = 0;
			}
			if(w>0 && h>0) {
				if(!Bridge::ToStage(a_top.menu,w,h,x,y)) return;
				w=h=0;
			}
			const int result = Bridge::Tap(a_top.menu, x, y, w, h);
			switch (result) {
			case -1:
				REX::WARN("tap ignored: bridge unavailable in {}",a_top.name);
				break;
			case 3: // bridge invoked a native header, prompt, modal control, or consumed the tap
				break;
			case 2:
				Pad::Press(Pad::kA, "tap on the selected entry");
				break;
			case 1:
				if (!Config::Get().tapSelectsFirst) {
					Pad::Press(Pad::kA, "tap on an entry");
				}
				break;
			default:
				if(a_top.name=="MainMenu" || a_top.name=="PauseMenu" || a_top.name=="FavoritesMenu") break; // no blind raw click for guarded menus
				if(result==0 && !ScreenMap::Is3DMenu(a_top.name) && a_top.name!="MessageBoxMenu" && a_top.name!="ExamineConfirmMenu") {
					if(auto* ui=RE::UI::GetSingleton()) {
						auto bar=ui->GetMenu("ButtonBarMenu");
						if(bar && bar->OnStack() && Bridge::TapPrompt(bar.get(),a_x,a_y,size.w,size.h)) break;
					}
				}
				Bridge::FlashClick(a_top.menu, clickX, clickY, clickW, clickH);
				break;
			}
		}

		void Dispatch(const Top& a_top, const Gestures::ActionBatch& a_actions)
		{
			static const char* kNames[] = { "begin", "dragStart", "drag", "end", "tap", "longPress" };
			const auto size = TouchInput::GetClientSize();
			for (const auto& a : a_actions) {
				if(!a_top.menu || !a_top.menu->OnStack() || TopTouchMenu().menu!=a_top.menu) break;
				const auto* kind = kNames[static_cast<int>(a.kind)];
                if(StartMenu(a_top.name) && ControllerStyle()) {
                    if(a.kind==Gestures::Kind::Begin) {
                        // The bottom controller hints can live in the separate
                        // ButtonBarMenu movie, not in the title movie's hit tree.
                        bool hint=false;
                        if(auto* ui=RE::UI::GetSingleton()) {
                            auto bar=ui->GetMenu("ButtonBarMenu");
                            if(bar && bar->OnStack()) hint=Bridge::TapPrompt(bar.get(),a.x,a.y,size.w,size.h);
                        }
                        const bool sent=hint || Bridge::FlashClick(a_top.menu,a.x,a.y,size.w,size.h);
                        static unsigned logs=0;
                        if(logs<100) {++logs;REX::INFO("start menu: {} touch-down ({:.0f},{:.0f}) hint={} sent={}",a_top.name,a.x,a.y,hint,sent);}
                    }
                    continue;
                }
				bool ok = false;
				float mx, my, px, py;
				if (a.kind == Gestures::Kind::Begin) { g_screenGestureValid = true;g_swipeCaptured=false; }
				const bool on3D = ScreenMap::Is3DMenu(a_top.name);
				// A tap is handled once, by ControllerTap, not by a second
				// redundant native hit test plus the no-op bridge "tap" event.
				if(ControllerStyle() && a.kind==Gestures::Kind::Tap) {
					if(!on3D || g_screenGestureValid) ControllerTap(a_top,a.x,a.y);
					continue;
				}
				if (on3D && g_screenGestureValid &&
					ScreenMap::Map(a_top.name, a.x, a.y, size.w, size.h, mx, my, a.kind==Gestures::Kind::Begin && Config::Get().logInput) &&
					((a.dx==0 && a.dy==0) ? (px=mx,py=my,true) :
					 ScreenMap::Map(a_top.name, a.x - a.dx, a.y - a.dy, size.w, size.h, px, py, false)) &&
					Bridge::ToStage(a_top.menu, TuneFor(a_top.name).menuW, TuneFor(a_top.name).menuH, mx, my) &&
					Bridge::ToStage(a_top.menu, TuneFor(a_top.name).menuW, TuneFor(a_top.name).menuH, px, py)) {
					// 3D screen: the bridge gets stage coordinates (size 0x0: nothing left to convert)
					const float moved = std::hypot(a.dx, a.dy);
					const float ratio = moved > 0.5f ? std::hypot(mx - px, my - py) / moved : 1.0f;
					if(a.kind==Gestures::Kind::Begin && a_top.name=="PipboyMenu" && ControllerStyle()) {
						g_swipeCaptured=Bridge::Send(a_top.menu,"navCanStart",mx,my,0,0,0,0,0,0);g_swipeX=mx;g_swipeY=my;
					}
					if(g_swipeCaptured && a.kind!=Gestures::Kind::Begin) {g_swipeX=mx;g_swipeY=my;}
					ok = Bridge::Send(a_top.menu, kind, mx, my, mx - px, my - py, a.vx * ratio, a.vy * ratio, 0, 0);
				} else if (on3D) {
					if(g_screenGestureValid && g_swipeCaptured && (a.kind==Gestures::Kind::DragStart || a.kind==Gestures::Kind::Drag || a.kind==Gestures::Kind::End)) {
						const float dx=a.dx*2,dy=a.dy*2;
						g_swipeX+=dx;g_swipeY+=dy;
						Bridge::Send(a_top.menu,kind,g_swipeX,g_swipeY,dx,dy,a.vx*2,a.vy*2,0,0);
						if(a.kind==Gestures::Kind::End) g_screenGestureValid=false;
						continue;
					}
					if (g_screenGestureValid) {
						Bridge::Send(a_top.menu, "cancel", 0, 0, 0, 0, 0, 0, 0, 0);
						if(Config::Get().logInput) REX::INFO("gesture canceled in {} at ({},{}): screen or viewport rejected {}",a_top.name,a.x,a.y,kind);
					}
					g_screenGestureValid = false;
					continue; // never send desktop coordinates to a wrist/terminal movie
				} else {
					mx=a.x;my=a.y;px=a.x-a.dx;py=a.y-a.dy;
					if(Bridge::ToStage(a_top.menu,size.w,size.h,mx,my) && Bridge::ToStage(a_top.menu,size.w,size.h,px,py)) {
						const float moved=std::hypot(a.dx,a.dy);
						const float ratio=moved>0.5f?std::hypot(mx-px,my-py)/moved:1.0f;
						ok=Bridge::Send(a_top.menu,kind,mx,my,mx-px,my-py,a.vx*ratio,a.vy*ratio,0,0);
					} else {
						Bridge::Send(a_top.menu,"cancel",0,0,0,0,0,0,0,0);
						continue;
					}
				}
				if (Config::Get().logInput && a.kind != Gestures::Kind::Drag) {
					REX::INFO("gesture: {} in {} at ({}, {}) v=({}, {}){}", kind, a_top.name, a.x, a.y, a.vx, a.vy,
						ok ? "" : " [no bridge in this menu]");
				}
				// Header swipes are handled by the bridge in their actual hit regions.
			}
		}

        void ResetNavigation()
        {
            g_navPair.Reset();g_navOwned.clear();g_navBad=false;g_singleNav=false;g_singleCommitted=false;g_singleTracking=false;g_singleTrackCanceled=false;g_singleAxis=MobileSwipe::Axis::undecided;
        }

        // The bottom 4% is a dedicated edge gesture zone. Consume its whole
        // sequence so a close gesture cannot also pan, scroll or activate a row.
        void ResetInspectBack()
        {
            g_inspectBackContacts.clear();g_inspectBackInvalid=false;g_inspectBackId=0;
        }
        bool InspectBackContact(const Top& top,const TouchInput::Event& e)
        {
            if((top.name!="ExamineMenu" && top.name!="CookingMenu") || !ControllerStyle() || !Config::Get().enabled) return false;
            if(e.type==TouchInput::Type::kCancel) {
                const bool owned=!g_inspectBackContacts.empty();ResetInspectBack();return owned;
            }
            const auto size=TouchInput::GetClientSize();
            const MobileSwipe::Point point{e.x,e.y};
            if(g_inspectBackContacts.empty()) {
                if(e.type!=TouchInput::Type::kDown || !e.primary || !g_previewPoints.empty() ||
                    !MobileSwipe::InspectEdge(point,float(size.w),float(size.h)) ||
                    !Bridge::Send(top.menu,"inspectBackAllowed",0,0,0,0,0,0,0,0)) return false;
                ResetInspectBack();
                g_inspectBackContacts.insert(e.id);g_inspectBackId=e.id;g_inspectBackMs=e.ms;
                g_inspectBackOrigin=point;g_inspectBackW=float(size.w);g_inspectBackH=float(size.h);
                g_gestures.Reset();Pad::ClearPrompt();
                Bridge::Send(top.menu,"cancel",0,0,0,0,0,0,0,0);
                return true;
            }
            if(e.type==TouchInput::Type::kDown) {
                g_inspectBackInvalid=true;g_inspectBackContacts.insert(e.id);return true;
            }
            if(!g_inspectBackContacts.contains(e.id)) return true;
            if(!MobileSwipe::Valid(point) || MobileSwipe::Length(MobileSwipe::Delta(point,g_inspectBackOrigin))>12.f ||
                float(size.w)!=g_inspectBackW || float(size.h)!=g_inspectBackH) g_inspectBackInvalid=true;
            if(e.type==TouchInput::Type::kUp) {
                if(!g_inspectBackInvalid && e.id==g_inspectBackId &&
                    MobileSwipe::InspectBackTap(g_inspectBackOrigin,point,g_inspectBackW,g_inspectBackH,e.ms-g_inspectBackMs)) {
                    if(Bridge::Send(top.menu,"inspectBack",0,0,0,0,0,0,0,0) && Config::Get().logInput)
                        REX::INFO("examine: edge tap -> native back");
                }
                g_inspectBackContacts.erase(e.id);
                if(g_inspectBackContacts.empty()) ResetInspectBack();
            }
            return true;
        }
        void ResetCloseSwipe()
        {
            g_closeContacts.clear();g_closeInvalid=false;g_closeId=0;g_closeHeight=0;
        }
        bool CloseSwipeContact(const Top& top,const TouchInput::Event& e)
        {
            if(top.name!="PipboyMenu" || !ControllerStyle() || !Config::Get().enabled) return false;
            if(e.type==TouchInput::Type::kCancel) {
                const bool owned=!g_closeContacts.empty();
                ResetCloseSwipe();return owned;
            }
            const auto size=TouchInput::GetClientSize();
            const MobileSwipe::Point point{e.x,e.y};
            if(g_closeContacts.empty()) {
                if(e.type!=TouchInput::Type::kDown || !e.primary || g_mapCapture || !g_navOwned.empty() ||
                    !g_inventory.points.empty() || !MobileSwipe::BottomEdge(point,float(size.h)) ||
                    !Bridge::Send(top.menu,"navGlobalAllowed",0,0,0,0,0,0,0,0)) return false;
                ResetCloseSwipe();ResetNavigation();
                g_closeContacts.insert(e.id);g_closeId=e.id;g_closeOrigin=point;g_closeHeight=float(size.h);
                g_gestures.Reset();g_screenGestureValid=false;g_swipeCaptured=false;
                Pad::ClearPrompt();ScreenMap::EndGesture();
                Bridge::Send(top.menu,"cancel",0,0,0,0,0,0,0,0);
                return true;
            }
            if(e.type==TouchInput::Type::kDown) {
                g_closeInvalid=true;g_closeContacts.insert(e.id);return true;
            }
            if(!g_closeContacts.contains(e.id)) return true;
            if(!MobileSwipe::Valid(point) || std::abs(float(size.h)-g_closeHeight)>1.f) g_closeInvalid=true;
            if(e.type==TouchInput::Type::kUp) {
                const bool eligible=!g_closeInvalid && e.id==g_closeId &&
                    Bridge::Send(top.menu,"navGlobalAllowed",0,0,0,0,0,0,0,0);
                if(eligible && MobileSwipe::CloseSwipe(g_closeOrigin,point,g_closeHeight)) {
                    Pad::ClearPulses();
                    Pad::Press(Pad::kB,"Pipboy bottom-edge close");
                    if(Config::Get().logInput) REX::INFO("navigation: bottom-edge close swipe");
                } else if(eligible) {
                    // Preserve horizontal subtab navigation even at the edge.
                    const int dir=MobileSwipe::SingleDirection(MobileSwipe::Delta(point,g_closeOrigin));
                    if(dir) Bridge::Send(top.menu,"subSwipe",0,0,float(dir),0,0,0,0,0);
                }
                g_closeContacts.erase(e.id);
                if(g_closeContacts.empty()) ResetCloseSwipe();
            }
            return true;
        }

        // Map/preview ownership is decided before this path. The first finger
        // continues as a normal gesture until a second eligible finger joins.
        bool NavigationContact(const Top& top,const TouchInput::Event& e)
        {
            if(top.name!="PipboyMenu"||!ControllerStyle()||!Config::Get().enabled) return false;
            if(e.type==TouchInput::Type::kCancel) {
                const bool captured=!g_navOwned.empty() || g_singleCommitted;
                ResetNavigation();
                Bridge::Send(top.menu,"slideCancel",0,0,0,0,0,0,0,0);
                if(captured) {Bridge::Send(top.menu,"cancel",0,0,0,0,0,0,0,0);ScreenMap::EndGesture();}
                return captured;
            }
            const auto size=TouchInput::GetClientSize();
            auto point=[&](MobileSwipe::Point& p) {
                return ScreenMap::Map(top.name,e.x,e.y,size.w,size.h,p.x,p.y,false) &&
                    Bridge::ToStage(top.menu,TuneFor(top.name).menuW,TuneFor(top.name).menuH,p.x,p.y);
            };
            if(!g_navOwned.empty()) {
                if(e.type==TouchInput::Type::kDown) {
                    g_navOwned.insert(e.id);g_navBad=true;g_navPair.bad=true;
                    Bridge::Send(top.menu,"slideCancel",0,0,0,0,0,0,0,0);
                    return true;
                }
                if(!g_navOwned.contains(e.id)) return true;
                MobileSwipe::Point p{e.x,e.y};
                int direction=0;
                if(e.type==TouchInput::Type::kMove || e.type==TouchInput::Type::kUp) {
                    g_navPair.Move(e.id,p);
                    if(Config::Get().slideEnabled && Config::Get().slideFollow && !g_navBad && !g_navPair.bad && size.w>0) {
                        const auto a=MobileSwipe::Delta(g_navPair.last[0],g_navPair.start[0]);
                        const auto b=MobileSwipe::Delta(g_navPair.last[1],g_navPair.start[1]);
                        float x=0;
                        const auto visual=MobileSwipe::VisualDelta(a,b,x);
                        if(visual!=MobileSwipe::PairVisual::hold)
                            Bridge::Send(top.menu,"slideTrack",0,0,x/size.w,1,0,0,0,0);
                    }
                }
                if(e.type==TouchInput::Type::kUp) {
                    direction=g_navPair.End(e.id,p,e.ms);
                    g_navOwned.erase(e.id);
                    if(g_navOwned.empty()) {
                        if(direction&&!g_navBad) {
                            if(!Bridge::Send(top.menu,"mainSwipe",0,0,float(direction),0,0,0,0,0))
                                Bridge::Send(top.menu,"slideReturn",0,0,0,0,0,0,0,0);
                            if(Config::Get().logInput) REX::INFO("navigation: two-finger main page swipe {}",direction);
                        } else Bridge::Send(top.menu,"slideReturn",0,0,0,0,0,0,0,0);
                        ResetNavigation();ScreenMap::EndGesture();
                    }
                }
                return true;
            }
            if(e.type==TouchInput::Type::kDown&&e.primary) {
                ResetNavigation();
                MobileSwipe::Point p{};
                const bool mapped=point(p);
                const bool allowed=mapped?Bridge::Send(top.menu,"navCanStart",p.x,p.y,0,0,0,0,0,0):
                    Bridge::Send(top.menu,"navGlobalAllowed",0,0,0,0,0,0,0,0);
                if(allowed) {
                    g_navPair.Begin(e.id,{e.x,e.y},e.ms);
                    g_singleNav=true;g_singleId=e.id;g_singleOrigin=g_singleStep={e.x,e.y};g_singleStepMs=e.ms;
                }
                return false;
            }
            if(e.type==TouchInput::Type::kDown&&!e.primary) {
                if(g_singleCommitted) {
                    if(g_singleTracking) {
                        Bridge::Send(top.menu,"slideCancel",0,0,0,0,0,0,0,0);
                        g_singleTrackCanceled=true;g_navPair.Reset();
                    }
                    return true;
                }
                const bool allowed=Bridge::Send(top.menu,"navGlobalAllowed",0,0,0,0,0,0,0,0);
                if(allowed && g_navPair.Join(e.id,{e.x,e.y},e.ms)) {
                    g_singleNav=false;
                    if(!g_inventory.points.empty()) EndInventoryCapture(top,true);
                    g_navOwned.insert(g_navPair.id[0]);g_navOwned.insert(e.id);
                    Bridge::Send(top.menu,"navCancel",0,0,0,0,0,0,0,0);
                    g_gestures.Reset();
                    Pad::ClearPrompt();g_screenGestureValid=false;
                    if(Config::Get().logInput) REX::INFO("navigation: two-finger captured");
                    return true;
                }
                g_navPair.Reset();
                if(g_singleNav) {
                    g_singleNav=false;
                    g_gestures.Reset();g_screenGestureValid=false;
                    Bridge::Send(top.menu,"cancel",0,0,0,0,0,0,0,0);
                    if(!g_inventory.points.empty()) EndInventoryCapture(top,true);
                }
                return false;
            }
            if(g_singleCommitted && e.id!=g_singleId) return true;
            if(g_singleNav && e.id==g_singleId && (e.type==TouchInput::Type::kMove || e.type==TouchInput::Type::kUp)) {
                const MobileSwipe::Point now{e.x,e.y};
                const auto d=MobileSwipe::Delta(now,g_singleOrigin);
                if(g_singleAxis==MobileSwipe::Axis::undecided) g_singleAxis=MobileSwipe::Lock(d,12.f);
                if(!g_singleCommitted && g_singleAxis==MobileSwipe::Axis::horizontal &&
                    MobileSwipe::SingleDirection(d) && Bridge::Send(top.menu,"navGlobalAllowed",0,0,0,0,0,0,0,0)) {
                    if(!g_inventory.points.empty()) EndInventoryCapture(top,true);
                    Bridge::Send(top.menu,"navCancel",0,0,0,0,0,0,0,0);
                    g_gestures.Reset();Pad::ClearPrompt();g_screenGestureValid=false;
                    g_singleCommitted=true;g_singleStep=now;g_singleStepMs=e.ms;
                    const int dir=MobileSwipe::SingleDirection(d);
                    // Own the entire horizontal contact even if a virtual tab
                    // cannot be animated. Commit only its final direction.
                    g_singleTracking=Config::Get().slideEnabled && Config::Get().slideFollow && e.type!=TouchInput::Type::kUp && size.w>0;
                    if(g_singleTracking) Bridge::Send(top.menu,"slideTrack",0,0,d.x/size.w,0,0,0,0,0);
                    if(!g_singleTracking && Bridge::Send(top.menu,"subSwipe",0,0,float(dir),0,0,0,0,0) && Config::Get().logInput)
                        REX::INFO("navigation: raw single subtab swipe {}",dir);
                } else if(g_singleTracking) {
                    if(!g_singleTrackCanceled && e.type==TouchInput::Type::kUp) {
                        const int dir=MobileSwipe::SingleDirection(d);
                        if(dir && size.w>0) Bridge::Send(top.menu,"slideTrack",0,0,d.x/size.w,0,0,0,0,0);
                        Bridge::Send(top.menu,"slideFinish",0,0,float(dir),0,0,0,0,0);
                    } else if(!g_singleTrackCanceled && size.w>0) {
                        Bridge::Send(top.menu,"slideTrack",0,0,d.x/size.w,0,0,0,0,0);
                    }
                } else if(g_singleCommitted && PreviewMotion::RepeatNativeSwipe(Config::Get().continuousTabSwipe,Config::Get().slideEnabled,Config::Get().slideFollow) && e.ms-g_singleStepMs>=100) {
                    const int dir=MobileSwipe::SingleDirection(MobileSwipe::Delta(now,g_singleStep),100.f);
                    if(dir && Bridge::Send(top.menu,"subSwipe",0,0,float(dir),0,0,0,0,0)) {g_singleStep=now;g_singleStepMs=e.ms;}
                }
                if(g_singleCommitted) {
                    if(e.type==TouchInput::Type::kUp) {ResetNavigation();ScreenMap::EndGesture();}
                    return true;
                }
            }
            if(e.id==g_navPair.id[0]) {
                if(e.type==TouchInput::Type::kUp) g_navPair.Reset();
                else if(e.type==TouchInput::Type::kMove) g_navPair.Move(e.id,{e.x,e.y});
            }
            if(e.type==TouchInput::Type::kUp && e.id==g_singleId) g_singleNav=false;
            return false;
        }

		// Once per frame on the game thread, before the UI processes input.
		std::atomic_flag g_processing=ATOMIC_FLAG_INIT;
		struct ProcessingScope {
			bool owned=!g_processing.test_and_set(std::memory_order_acquire);
			~ProcessingScope(){if(owned) g_processing.clear(std::memory_order_release);}
		};
        void HookedPipboyAdvance(RE::IMenu* menu,float delta,std::uint64_t time) {
            // The original advances GFx, including ENTER_FRAME. The latest
            // slide progress is therefore consumed after it, not one input
            // dispatch behind the visible 2D page.
            const auto epoch=g_transition.load();
            g_pipboyAdvance(menu,delta,time);
            if(!PreviewMainThread()||epoch!=g_transition.load()||!Config::Get().experimentalNativePreview||
                !Config::Get().slideSyncPreview) return;
            ProcessingScope guard;if(!guard.owned) return;
            const auto top=TopTouchMenu();
            if(top.menu!=menu||top.name!="PipboyMenu"||!menu->OnStack()) {g_slideModel={};return;}
            FlushSlideModel(top,TouchInput::NowMs());
        }
		void RestoreMapCursor()
		{
			if(g_hiddenCursor) {g_hiddenCursor->SetVisible(g_savedCursorVisible);g_hiddenCursor=Scaleform::Ptr<Scaleform::GFx::Movie>{};}
		}
		void HideMapCursor()
		{
			if(!Config::Get().hideMapCursor) return;
			auto* ui=RE::UI::GetSingleton();
			auto cursor=ui?ui->GetMenu<RE::CursorMenu>():Scaleform::Ptr<RE::CursorMenu>{};
			if(!cursor || !cursor->OnStack() || !cursor->uiMovie) return;
			if(g_hiddenCursor.get()!=cursor->uiMovie.get()) {
				RestoreMapCursor();g_hiddenCursor=cursor->uiMovie;g_savedCursorVisible=g_hiddenCursor->GetVisible();
			}
			g_hiddenCursor->SetVisible(false);g_cursorStickActivity=Pad::StickActivity();
		}
		const char* GameplayBlockReason(const Top& top)
		{
			const auto& cfg=Config::Get();
			if(!cfg.enabled || !ControllerStyle() || (!cfg.gameplayTap && !cfg.gameplayHold)) return "disabled or mouse style";
			if(top.menu) return "touch menu active";
			if(g_loadingPreview.load()) return "loading preview";
			if(g_modalBlocked.load()) return "unrecognized modal layer";
			if(AnyTouchMenuOpen()) return "open touch-menu count";
			auto* ui=RE::UI::GetSingleton();auto* map=RE::ControlMap::GetSingleton();
			if(!ui || !map) return "engine unavailable";
			if(ui->menuMode) return "menu mode";
			if(map->byTextEntryCount) return "text entry";
			if(ui->GetMenuOpen("Console") || ui->GetMenuOpen("PauseMenu") || ui->GetMenuOpen("MainMenu") || ui->GetMenuOpen("LoadingMenu")) return "protected menu";
			return nullptr;
		}
		void GameplayTouch(bool allowed,std::uint32_t now)
		{
			Pad::SetGameplayAllowed(allowed);
			if(!allowed) {g_gameplayGestures.Reset();g_gameplayContact=0;return;}
			auto dispatch=[](const Gestures::ActionBatch& actions){
				for(const auto& a:actions) {
					const int action=a.kind==Gestures::Kind::Tap?Config::Get().gameplayTap:a.kind==Gestures::Kind::LongPress?Config::Get().gameplayHold:0;
					if(action) {
						const bool submitted=Pad::PressGameplay(action);
						if(Config::Get().logInput) REX::INFO("gameplay: touch action {} submitted={}",action,submitted);
					}
				}
			};
			for(const auto& e:g_events) {
				if(!e.touch) continue;
				if(e.type==TouchInput::Type::kCancel || (!e.primary && e.type==TouchInput::Type::kDown)) {g_gameplayGestures.Reset();continue;}
				if(!e.primary) continue;
				if(e.type==TouchInput::Type::kDown) {
					g_gameplayContact=e.id;g_gameplayGestures.OnDown(e.x,e.y,e.ms);
					if(Config::Get().logInput) REX::INFO("gameplay: captured contact {}",e.id);
				}
				else if(e.id==g_gameplayContact && g_gameplayGestures.Down()) {
					if(e.type==TouchInput::Type::kMove) dispatch(g_gameplayGestures.OnMove(e.x,e.y,e.ms));
					else if(e.type==TouchInput::Type::kUp) dispatch(g_gameplayGestures.OnUp(e.x,e.y,e.ms));
				}
			}
			if(g_gameplayGestures.Down()) dispatch(g_gameplayGestures.OnTick(now));
		}
		void TraceExitContext(const char* phase,const Top& top)
		{
			auto* ui=RE::UI::GetSingleton();auto* map=RE::ControlMap::GetSingleton();
			REX::INFO("exit: {} top={} touchMenus={} loading={} finger={} menuMode={} contexts={} textEntry={} ignoreKeyboardMouse={}",
				phase,top.menu?top.name:"none",g_openCount.load(),g_loadingPreview.load(),TouchInput::FingerActive(0),
				ui?int(ui->menuMode):-1,map?int(map->contextPriorityStack.size()):-1,
				map?int(map->byTextEntryCount):-1,map?map->ignoreKeyboardMouse:false);
		}
        // Cancellation is group-wide, not a gesture-specific event that
        // can be consumed by the first active adapter. Never write into a
        // hidden/replaced menu during teardown.
        void CancelMenuCapture(const Top& top,bool notify) {
            g_gestures.Reset();ResetNavigation();ResetCloseSwipe();ResetInspectBack();
            g_mapCapture=false;g_mapContacts.clear();g_mapCanceled=false;
            g_screenGestureValid=false;g_swipeCaptured=false;ScreenMap::EndGesture();
            g_lockFingers.clear();ClearLockPose();
            if(notify&&top.menu&&top.name=="LockpickingMenu"&&g_turning)
                UpdateTurning(static_cast<RE::LockpickingMenu*>(top.menu),"contact group canceled");
            g_turning=false;g_lockTarget=0;
            ClearExamine(nullptr);Pad::ClearPulses();
            if(notify&&top.menu&&top.name=="PipboyMenu"&&!g_inventory.points.empty())
                EndInventoryCapture(top,true);
            else {ReleaseAutoRotation();g_inventory={};}
            if(notify&&top.menu&&top.menu->OnStack()&&TopTouchMenu().menu==top.menu)
                Bridge::Send(top.menu,"cancel",0,0,0,0,0,0,0,0);
            if(!notify) {g_slideRequest={};g_slideModel={};}
        }
		void ProcessTouch(bool fromPlayer,RE::IMenu* expected)
		{
			ProcessingScope guard;if(!guard.owned) return;
			const auto top = TopTouchMenu();
            if(expected && top.menu!=expected) return;
			if(fromPlayer && top.menu) return;
			ScreenMap::BeginFrame();
			g_events.clear();
			TouchInput::Drain(g_events);
			const auto now = TouchInput::NowMs();
			UpdateMenuState(top);
			const auto transition=g_transition.load();
            g_lockPadActive=top.name=="LockpickingMenu" && Config::Get().lockpickTouch && UseNativeLockPad();
			const bool changed=transition!=g_seenTransition;
			g_seenTransition=transition;
            const auto identity=reinterpret_cast<std::uintptr_t>(top.menu);
            const bool identityChanged=identity!=g_gestureIdentity||top.name!=g_gestureMenu;
            // A delayed old up/move must never act on the replacement menu,
            // even if it arrives one dispatch after the transition.
            std::erase_if(g_events,[&](const auto& e){return e.epoch!=transition;});
            // A stack change without a corresponding native epoch event has
            // no reliable event boundary. Drop that one ambiguous batch.
            if(identityChanged&&!changed) g_events.clear();
            const bool freshPrimary=top.menu&&std::any_of(g_events.begin(),g_events.end(),[](const auto& e){
                return e.touch&&e.primary&&e.type==TouchInput::Type::kDown;
            });
			if(changed) {
                ReleaseAutoRotation();g_slideModel={};g_inventory={};
                // A queued lease must not survive a modal/menu epoch transition.
                g_slideRequest={};
            }
            // Slide model motion is consumed by the verified post-movie frame hook.
			if(changed) {
                // A new-epoch primary press is valid on every menu.
                // The group gate below rejects orphaned moves/releases.
                if(!top.menu) g_events.clear();
                g_gameplayGestures.Reset();g_gameplayContact=0;g_gestures.Reset();Pad::ClearPulses();
            }
			const char* reason=changed?"menu transition":GameplayBlockReason(top);
			const bool gameplayAllowed=reason==nullptr;
			if(!top.menu && reason && Config::Get().logInput) {
				for(const auto& e:g_events) if(e.touch && e.type==TouchInput::Type::kDown) {
					REX::INFO("gameplay: touch blocked: {} (open count={})",reason,g_openCount.load());break;
				}
			}
			if(g_hiddenCursor && (top.name!="PipboyMenu" || Pad::StickActivity()!=g_cursorStickActivity || !Bridge::Send(top.menu,"mapPageActive",0,0,0,0,0,0,0,0))) RestoreMapCursor();
			static std::uint32_t lastMapStickActivity=0;
			const auto currentStickActivity=Pad::StickActivity();
			if(top.name=="PipboyMenu" && currentStickActivity!=lastMapStickActivity)
				Bridge::Send(top.menu,"mapCenterCancel",0,0,0,0,0,0,0,0);
			lastMapStickActivity=currentStickActivity;


			// Put the game's cursor under the finger before this frame's input (the click) is processed. In Gaming
			// Mode the game gets the click but no mouse motion, so waiting for a mouse-move event is not enough.
			if (top.menu && !ControllerStyle() && CursorTakesFinger(top.name)) {
				if (auto* cursor = RE::MenuCursor::GetSingleton()) {
					MoveCursorToFinger(cursor, top.name);
				}
			}

			if(changed || identityChanged) {
                g_menuContacts.Clear();
				const bool leavingPreview=g_gestureIdentity && (g_gestureMenu=="PipboyMenu" || g_gestureMenu=="ExamineMenu") &&
					(identity!=g_gestureIdentity || top.name!=g_gestureMenu);
				if(leavingPreview) {
					Pad::ClearPulses();Pad::ClearLoading();
                    // Don't revoke a genuine press that began on the
                    // destination after the native transition event.
                    if(!freshPrimary) {TouchInput::ResetOnMenuExit();g_events.clear();}
					TraceExitContext("transition",top);
					g_exitTraceAt=now;g_exitTracePending=true;
					Pad::TraceMenuExit();
				}
				if(g_gestureIdentity && !g_gestureMenu.empty()) {
					if(auto* ui=RE::UI::GetSingleton()) {
						auto prev=ui->GetMenu(g_gestureMenu);
						if(prev && reinterpret_cast<std::uintptr_t>(prev.get())==g_gestureIdentity) {
							Bridge::Send(prev.get(),"suspend",0,0,0,0,0,0,0,0);
							if(g_gestureMenu=="ExamineMenu" && prev->OnStack()) ClearExamine(static_cast<RE::ExamineMenu*>(prev.get()));
							if(g_gestureMenu=="LockpickingMenu" && prev->OnStack() && g_turning && !UseNativeLockPad()) static_cast<RE::LockpickingMenu*>(prev.get())->turningLock=false;
						}
					}
				}
				if(g_gestureMenu=="PipboyMenu") ScreenMap::ReleaseScratch();
				else ScreenMap::EndGesture();
				g_gestureIdentity=identity;
				g_gestureMenu=top.menu?top.name:std::string{};
				g_gestures.Reset();g_turning=false;g_lockFingers.clear();ClearLockPose();
				ResetNavigation();ResetCloseSwipe();ResetInspectBack();
				g_mapCapture=false;g_mapContacts.clear();g_mapCanceled=false;g_screenGestureValid=false;g_swipeCaptured=false;
				ReleaseAutoRotation();g_inventory={};ClearExamine(nullptr);Pad::ClearPrompt();
			}
			if(g_exitTracePending && now-g_exitTraceAt>=1000) {
				g_exitTracePending=false;TraceExitContext("settled",top);
			}
            g_menuContacts.Bind(identity,transition);
			GameplayTouch(gameplayAllowed,now);
			if(!top.menu) {
                if(g_startMenuOpen.load()) {
                    static unsigned missed=0;
                    for(const auto& e:g_events) if(e.touch && e.type==TouchInput::Type::kDown && missed<32) {
                        ++missed;REX::INFO("start menu: input not routed (top menu unavailable or interactive layer blocks it), epoch={}",e.epoch);
                    }
                }
                return;
            }

			for (const auto& e : g_events) {
				if(top.menu && (!top.menu->OnStack() || TopTouchMenu().menu!=top.menu || g_transition.load()!=transition)) {
                    g_menuContacts.Clear();CancelMenuCapture(top,false);break;
                }
				if (!e.touch) {
					continue;  // real mouse / trackpad: the game handles it as always
				}
				if(top.name=="LoadingMenu" || (top.name=="LockpickingMenu" && !Config::Get().lockpickTouch)) continue;
                const auto route=g_menuContacts.Admit(e);
                if(route==ContactLease::Route::ignore) continue;
                if(route==ContactLease::Route::cancel||route==ContactLease::Route::restart) {
                    CancelMenuCapture(top,true);
                    if(route==ContactLease::Route::cancel) continue;
                    if(g_transition.load()!=transition||!top.menu->OnStack()||TopTouchMenu().menu!=top.menu) {
                        g_menuContacts.Clear();break;
                    }
                }
                // Start-menu contacts have their own native movie route.
                // They never pass through Pip-Boy/inspection/AS3 capture.
                if(StartMenu(top.name) && ControllerStyle()) {
                    if(!e.primary) continue;
                    static unsigned logged=0;
                    if(e.type!=TouchInput::Type::kMove && logged<100) {
                        ++logged;REX::INFO("start menu: {} contact type={} id={} epoch={} ({:.0f},{:.0f})",top.name,int(e.type),e.id,e.epoch,e.x,e.y);
                    }
                    switch(e.type) {
                    case TouchInput::Type::kDown:g_gestures.Reset();Dispatch(top,g_gestures.OnDown(e.x,e.y,e.ms));break;
                    case TouchInput::Type::kMove:break;
                    case TouchInput::Type::kUp:
                    case TouchInput::Type::kCancel:g_gestures.Reset();break;
                    }
                    continue;
                }
				if(top.name=="PipboyMenu" && e.type==TouchInput::Type::kDown) {
					Bridge::Send(top.menu,"mapCenterCancel",0,0,0,0,0,0,0,0);
					if(e.primary && Config::Get().slideEnabled) Bridge::Send(top.menu,"slideTouchDown",0,0,0,0,0,0,0,0);
				}
				if(CloseSwipeContact(top,e) || InspectBackContact(top,e)) continue;
				if(top.name=="PipboyMenu" && ControllerStyle() && e.primary && e.type==TouchInput::Type::kDown && !g_mapCapture && g_navOwned.empty()) {
					const bool stableMap=top.menu && Bridge::Send(top.menu,"mapPageActive",0,0,0,0,0,0,0,0);
					ScreenMap::BeginGesture(stableMap);
				}
				if(!g_navOwned.empty() && NavigationContact(top,e)) continue;
				if (top.menu && top.name == "LockpickingMenu" && Config::Get().lockpickTouch && Config::Get().enabled) {
					LockpickFinger(top.menu, e);  // every finger, each on its own
					continue;
				}
				if(top.menu && top.name=="ExamineMenu" && ControllerStyle() && Config::Get().examineModelTouch && ExamineTouch(top,e)) {
					g_gestures.Reset();
					continue;
				}
				// Give the map viewport first refusal on every contact, including secondary fingers.
				if(top.menu && top.name=="PipboyMenu" && ControllerStyle() &&
					(g_mapCapture || (e.primary && e.type==TouchInput::Type::kDown))) {
					const auto size=TouchInput::GetClientSize();
					float x=0,y=0;
					const auto& tune=TuneFor(top.name);
					const bool mapped=e.type!=TouchInput::Type::kCancel &&
						ScreenMap::Map(top.name,e.x,e.y,size.w,size.h,x,y,e.type==TouchInput::Type::kDown && Config::Get().logInput) &&
						Bridge::ToStage(top.menu,tune.menuW,tune.menuH,x,y);
					if(g_mapCapture) {
						if(e.type==TouchInput::Type::kDown && !mapped && g_navPair.candidate &&
							Bridge::Send(top.menu,"navGlobalAllowed",0,0,0,0,0,0,0,0) && g_navPair.Join(e.id,{e.x,e.y},e.ms)) {
							g_navOwned.insert(g_navPair.id[0]);g_navOwned.insert(e.id);
							g_mapContacts.clear();g_mapCapture=false;g_mapCanceled=false;g_singleNav=false;
							Bridge::Send(top.menu,"cancel",0,0,0,0,0,0,0,0);g_gestures.Reset();continue;
						}
						if(e.type==TouchInput::Type::kDown && !g_mapContacts.insert(e.id)) g_mapCanceled=true;
						if(!g_mapCanceled && mapped) {
							if(e.type==TouchInput::Type::kMove && std::hypot(x-g_mapCursorStartX,y-g_mapCursorStartY)>4.0f) HideMapCursor();
							const char* kind=e.type==TouchInput::Type::kDown?"contactDown":e.type==TouchInput::Type::kMove?"contactMove":"contactUp";
							if(!Bridge::Send(top.menu,kind,x,y,static_cast<float>(e.id),e.primary?1.0f:0.0f,e.x,e.y,0,0)) g_mapCanceled=true;
						} else g_mapCanceled=true;
						if(g_mapCanceled) Bridge::Send(top.menu,"cancel",0,0,0,0,0,0,0,0);
						if(e.type==TouchInput::Type::kUp) g_mapContacts.erase(e.id);
						if(e.type==TouchInput::Type::kCancel) g_mapContacts.clear();
						if(e.primary && e.type==TouchInput::Type::kMove && g_navPair.candidate) g_navPair.Move(e.id,{e.x,e.y});
						if(g_mapContacts.empty()) {g_mapCapture=false;g_mapCanceled=false;ResetNavigation();ScreenMap::EndGesture();}
						continue;
					}
					if(mapped && e.primary && e.type==TouchInput::Type::kDown &&
						Bridge::Send(top.menu,"contactDown",x,y,static_cast<float>(e.id),1,e.x,e.y,0,0)) {
						ResetNavigation();g_navPair.Begin(e.id,{e.x,e.y},e.ms);
						g_mapCapture=true;g_mapContacts.insert(e.id);g_mapCanceled=false;g_mapCursorStartX=x;g_mapCursorStartY=y;
						g_gestures.Reset();
						if(Config::Get().logInput) REX::INFO("map: captured contact {}",e.id);
						continue;
					}
				}
				if(NavigationContact(top,e)) continue;
				if(top.menu && top.name=="PipboyMenu" && ControllerStyle() && Config::Get().experimentalNativePreview && Config::Get().inventoryModelTouch && InventoryTouch(top,e)) {
					g_gestures.Reset();
					continue;
				}

				if (!e.primary) {
					// a second finger in a terminal: back (Tab), like leaving a sub-menu or file
					if (top.menu && top.name == "TerminalMenu" && e.type == TouchInput::Type::kDown &&
						Config::Get().terminalTwoFingerBack) {
						if (ControllerStyle()) {
							Pad::Press(Pad::kB, "terminal back (second finger)");
						} else {
							REX::INFO("terminal: second finger -> back (Tab)");
							TouchInput::TapKey(0x0F);  // DIK_TAB
						}
					}
					continue;
				}
				g_haveFinger = true;
				g_fingerX = e.x;
				g_fingerY = e.y;
				if (!top.menu || !Config::Get().enabled) {
					continue;
				}
				Gestures::ActionBatch actions;
				switch (e.type) {
				case TouchInput::Type::kDown:
					if(g_gestures.Down()) Bridge::Send(top.menu,"cancel",0,0,0,0,0,0,0,0);
					g_overrideLogs = std::min(g_overrideLogs, 50);  // log the first moves of each touch
					actions = g_gestures.OnDown(e.x, e.y, e.ms);
					break;
				case TouchInput::Type::kMove:
					actions = g_gestures.OnMove(e.x, e.y, e.ms);
					break;
				case TouchInput::Type::kUp:
					actions = g_gestures.OnUp(e.x, e.y, e.ms);
					break;
				case TouchInput::Type::kCancel:
					break;
				}
				// Delayed batches may still update the final drag position, but never fling.
				if(e.type==TouchInput::Type::kUp && TouchInput::NowMs()-e.ms>100)
					for(auto& a:actions) if(a.kind==Gestures::Kind::End) a.vx=a.vy=0;
				Dispatch(top, actions);
				if(e.type==TouchInput::Type::kUp) ScreenMap::EndGesture();
				const auto current=TopTouchMenu();
				if(current.menu!=top.menu||g_transition.load()!=transition) {
                    g_menuContacts.Clear();CancelMenuCapture(top,false);return;
				}
			}
			if (top.menu && top.menu->OnStack() && TopTouchMenu().menu==top.menu&&g_transition.load()==transition) {
                if(top.name=="ExamineMenu") FlushInspectPan(top,TouchInput::NowMs());
                if(top.name=="LockpickingMenu" && Config::Get().lockpickTouch) PublishLockPose(static_cast<RE::LockpickingMenu*>(top.menu),transition);
				if(top.name=="PipboyMenu" && !g_inventory.points.empty() && !FlushInventoryMotion(InventoryManager())) EndInventoryCapture(top,false);
				Dispatch(top, g_gestures.OnTick(now));
			}
		}

		void UpdateMenuState(const Top& a_top)
		{
			const auto& cfg = Config::Get();
			g_inject = a_top.menu && cfg.injectClicks && !ControllerStyle() && a_top.name != "LockpickingMenu" && a_top.name != "LoadingMenu" &&
			           (!ScreenMap::Is3DMenu(a_top.name) || cfg.pipboyCursor);
			if(a_top.menu && a_top.name=="MainMenu" && !g_mainAdvance) {
                g_mainAdvance=Hooks::PatchVfunc<Advance_t>(a_top.menu,4,&HookedMainAdvance,g_mainAdvance);
                REX::INFO("main: frame input hook {}",g_mainAdvance?"installed":"unavailable");
            }
            if(a_top.menu&&a_top.name=="ExamineMenu"&&cfg.examineModelTouch) ArmExamineAdvance(a_top.menu);
            if(a_top.menu&&a_top.name=="PipboyMenu"&&cfg.experimentalNativePreview&&cfg.slideSyncPreview&&cfg.slideEnabled)
                ArmPipboyFrame(a_top.menu);
			if (a_top.menu && a_top.name == "LockpickingMenu" && !g_lockAdvance && cfg.lockpickTouch) {
				g_lockAdvance = Hooks::PatchVfunc<Advance_t>(a_top.menu, 4, &HookedLockAdvance, g_lockAdvance);  // IMenu::AdvanceMovie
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
			// Controller style: Gaming Mode's click for a finger must not reach the menus (it would also flip the
			// prompts to keyboard and mouse); the plugin does the tap itself.
			const auto top=TopTouchMenu();
            const bool nativeLock=top.name=="LockpickingMenu" && !Config::Get().lockpickTouch;
            if (a_queue && !nativeLock && (g_loadingPreview.load() || (ControllerStyle() && TouchInput::FingerActive(Config::Get().touchHoldMs) && (AnyTouchMenuOpen() || g_modalBlocked.load())))) {
				InputBlock::CallWithoutMouse(g_uiInput, a_this, a_queue);
				return;
			}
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
				if(name=="PipboyMenu" || name=="ExamineMenu")
					REX::INFO("exit: native menu event {} {}",name,a_event.opening?"open":"close");
                if(StartMenu(name) || name=="LockpickingMenu")
                    REX::INFO("input route: {} {}",name,a_event.opening?"open":"close");
				if(name=="LoadingMenu") {
					g_loadingPreview=false;
                    g_nativeLoading=false;
                    g_loadingInputOwner=nullptr;
					++g_loadingEpoch;
					Pad::ClearLoading();
					g_loadingPreview=a_event.opening && Config::Get().enabled && Config::Get().loadingModelTouch && ControllerStyle();
					if(g_loadingPreview.load()) {
						Pad::ClearPulses();
						if(auto* ui=RE::UI::GetSingleton()) {
                            auto menu=ui->GetMenu(name);
                            if(menu) {
                                auto* input=static_cast<RE::BSInputEventUser*>(menu.get());
                                g_loadingInputOwner=input;
                                g_nativeLoading=ArmNativeLoading(menu.get());
                                REX::INFO("loading: native motion capability={} absolute poll isolated={}",g_nativeLoading.load(),g_loadingPollInstalled);
                                // Verified BSInputEventUser slots. Filter direct dispatch as
                                // well as ShouldHandleEvent, only for this loading-menu instance.
                                if(!g_loadingAccept) g_loadingAccept=Hooks::PatchVfunc<LoadingAccept_t>(input,1,&LoadingAccept,g_loadingAccept);
                                if(!g_loadingCursor) g_loadingCursor=Hooks::PatchVfunc<LoadingCursor_t>(input,5,&LoadingCursor,g_loadingCursor);
                                if(!g_loadingMouse) g_loadingMouse=Hooks::PatchVfunc<LoadingMouse_t>(input,6,&LoadingMouse,g_loadingMouse);
                                if(!g_loadingButton) g_loadingButton=Hooks::PatchVfunc<LoadingButton_t>(input,8,&LoadingButton,g_loadingButton);
                            }
                        }
                        REX::INFO("loading: relative drag only, accept={} cursor={} mouse={} button={} owner={}",
                            g_loadingAccept!=nullptr,g_loadingCursor!=nullptr,g_loadingMouse!=nullptr,g_loadingButton!=nullptr,g_loadingInputOwner.load()!=nullptr);
					}
				}
				if(name!="HUDMenu" && name!="CursorMenu" && name!="ButtonBarMenu" && name!="ActorWidgets" && name!="MWB_AmmoCheck" && name!="VignetteMenu" && name!="CellOffsetGenerator" && name!="FaderMenu16x10") {
					g_lockPadActive=false;++g_transition;ClearLockPose();Pad::SetGameplayAllowed(false);Pad::ClearPulses();
				}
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
                    g_startMenuOpen=g_open.contains("MainMenu") || g_open.contains("PauseMenu");
				}
				g_openCount = count;
				if (count == 0) {
					g_inject = false;
					Pad::ClearPulses();
					Pad::ClearLoading();
				} else if (a_event.opening) {
					// ready for the very first tap, before the next input frame updates it
					const auto& cfg = Config::Get();
					g_inject = cfg.injectClicks && cfg.inputStyle == Config::InputStyle::kMouse && name != "LockpickingMenu" && name != "LoadingMenu" &&
					           (!ScreenMap::Is3DMenu(name) || cfg.pipboyCursor);
				}
                if(name=="MainMenu" && a_event.opening && !g_mainAdvance) {
                    if(auto* ui=RE::UI::GetSingleton()) {
                        auto menu=ui->GetMenu(name);
                        if(menu) {
                            g_mainAdvance=Hooks::PatchVfunc<Advance_t>(menu.get(),4,&HookedMainAdvance,g_mainAdvance);
                            REX::INFO("main: open-event advance hook {}",g_mainAdvance?"installed":"unavailable");
                        }
                    }
                }
                if(name=="LockpickingMenu" && a_event.opening && Config::Get().lockpickTouch && !g_lockAdvance) {
                    if(auto* ui=RE::UI::GetSingleton()) {
                        auto lock=ui->GetMenu(name);
                        if(lock) {
                            g_lockAdvance=Hooks::PatchVfunc<Advance_t>(lock.get(),4,&HookedLockAdvance,g_lockAdvance);
                            REX::INFO("lockpick: open-event advance hook {}",g_lockAdvance?"installed":"unavailable");
                        }
                    }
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
		g_modalBlocked=false;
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
			if(name=="ButtonBarMenu" || name=="CursorMenu" || name=="HUDMenu") continue;
			if (Config::IsTouchMenu(name)) {
				return { menu, std::move(name), ui->menuStack[i] };
			}
			if(name=="HUDMenu" || name=="CursorMenu" || name=="ButtonBarMenu" || name=="ActorWidgets" || name=="MWB_AmmoCheck" || name=="VignetteMenu" || name=="CellOffsetGenerator" || name=="FaderMenu16x10") continue;
			const auto flags=menu->menuFlags;
			// Ignore non-interactive HUD overlays, not unknown interactive menus.
			if(!flags.all(RE::UI_MENU_FLAGS::kModal) && !flags.all(RE::UI_MENU_FLAGS::kPausesGame) &&
				!flags.all(RE::UI_MENU_FLAGS::kUsesCursor) && !flags.all(RE::UI_MENU_FLAGS::kUsesMenuContext) &&
				!flags.all(RE::UI_MENU_FLAGS::kApplicationMenu) && !flags.all(RE::UI_MENU_FLAGS::kInventoryItemMenu)) continue;
			if((Config::Get().logInput || g_startMenuOpen.load()) && TouchInput::FingerActive(0)) {
				static std::string lastBlocked;
				if(lastBlocked!=name) {lastBlocked=name;REX::INFO("touch: blocking interactive layer {}",name);}
			}
			g_modalBlocked=true;
			return {}; // Unknown interactive layer: never fall through.
		}
		return {};
	}

	void ProcessGameplayInput()
	{
		const auto& cfg=Config::Get();
		if(!cfg.enabled || !ControllerStyle() || (!cfg.gameplayTap && !cfg.gameplayHold) || g_loadingPreview.load()) return;
		ProcessTouch(true);
	}

	void FingerDown()
	{
		// Window callbacks never change ControlMap flags. The input receivers
		// already discard promoted mouse events when a touch owns them.
	}

	bool InjectClicks()
	{
		return g_inject.load() && !g_modalBlocked.load();
	}

	std::uint32_t InputEpoch() {return g_transition.load();}
    bool LockPadActive() {return g_lockPadActive.load();}
	std::uint32_t LoadingEpoch() {return g_loadingEpoch.load();}

	bool LoadingPreviewActive()
	{
		return g_loadingPreview.load();
	}

	bool NativeLoadingActive() {return g_nativeLoading.load()&&g_loadingPreview.load();}
	bool StartMenuOpen() {return g_startMenuOpen.load();}
    bool AnyTouchMenuOpen()
	{
		return g_openCount.load() > 0;
	}

	void SubmitSlidePreview(Scaleform::GFx::Movie* movie,float fraction,float recede)
	{
		if(!Config::Get().experimentalNativePreview || !g_verifiedPreviewRuntime || !Config::Get().enabled || !Config::Get().slideEnabled || !Config::Get().slideSyncPreview || !movie || !std::isfinite(fraction) || !std::isfinite(recede)) return;
        // Do not publish a concurrent request from an unverified movie thread.
        if(!PreviewMainThread()||!g_pipboyAdvance) return;
		if((fraction==0 && recede==0) || g_slideRequest.movie!=movie) ++g_slideRequest.serial;
		g_slideRequest.movie=movie;g_slideRequest.fraction=std::clamp(fraction,-1.f,1.f);
		g_slideRequest.recede=std::clamp(recede,0.f,1.f);
		g_slideRequest.time=TouchInput::NowMs();g_slideRequest.transition=g_transition.load();
	}

	void SetVerifiedPreviewRuntime(bool verified) {g_verifiedPreviewRuntime=verified;}

	void Install()
	{
		if(g_uiInput) return; // avoid duplicate sink registration and hooks
		g_events.reserve(TouchInput::kQueueCapacity);
		g_gestures.SetSettings(Config::Get().gestures);
		g_gameplayGestures.SetSettings(Config::Get().gestures);
		auto* ui = RE::UI::GetSingleton();
		if (ui) {
			ui->RegisterSink<RE::MenuOpenCloseEvent>(&g_menuSink);
			// MainMenu may already be on stack before GameDataReady.
			{
				std::scoped_lock l{g_openLock};
				for(const auto& menu:ui->menuStack) if(menu && menu->OnStack() && Config::IsTouchMenu(menu->menuName.c_str())) g_open.insert(menu->menuName.c_str());
				g_openCount=static_cast<int>(g_open.size());
                g_startMenuOpen=g_open.contains("MainMenu") || g_open.contains("PauseMenu");
			}
            if(auto main=ui->GetMenu("MainMenu"); main && main->OnStack() && Config::IsTouchMenu("MainMenu") && !g_mainAdvance) {
                g_mainAdvance=Hooks::PatchVfunc<Advance_t>(main.get(),4,&HookedMainAdvance,g_mainAdvance);
                REX::INFO("main: existing menu advance hook {}",g_mainAdvance?"installed":"unavailable");
            }
			// UI's first base is BSInputEventReceiver; slot 0 is PerformInputProcessing
			g_uiInput = Hooks::PatchVfunc<UIInput_t>(ui, 0, &HookedUIInput, g_uiInput);
		}
		auto* cursor = RE::MenuCursor::GetSingleton();
		if (cursor && !ControllerStyle() && !g_cursorMove && !g_mouseMove) {
			// Cursor hooks are only needed for explicit mouse-style mode.
			// BSInputEventUser slots: 05 OnCursorMoveEvent, 06 OnMouseMoveEvent
			g_cursorMove = Hooks::PatchVfunc<CursorMove_t>(cursor, 5, &HookedCursorMove, g_cursorMove);
			g_mouseMove = Hooks::PatchVfunc<MouseMove_t>(cursor, 6, &HookedMouseMove, g_mouseMove);
		}
		REX::INFO("hooks: UI input={} cursor move={} mouse move={}", g_uiInput != nullptr, g_cursorMove != nullptr,
			g_mouseMove != nullptr);
		LogCursor("startup");
	}
}
