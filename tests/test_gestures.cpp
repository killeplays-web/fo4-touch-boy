#include "ConfigValues.h"
#include "../src/GameplayBinding.h"
#include "Gestures.h"
#include "ContactStorage.h"
#include "PreviewMotion.h"
#include "PreviewIdentity.h"
#include "LoadingMotion.h"
#include "ContactLease.h"
#include "LockTouchPolicy.h"
#include "NativeRuntimePolicy.h"
#include "MeshPicking.h"
#include "MobileSwipe.h"
#include "ScreenProjection.h"
#include "PromptInput.h"
#include "NativeScreenMath.h"
#include "RuntimePicker.h"
#include <limits>

#include <cstdio>
#include <cstdlib>

using namespace Gestures;

static int g_failed = 0;

#define CHECK(cond)                                                       \
	do {                                                                  \
		if (!(cond)) {                                                    \
			std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);   \
			++g_failed;                                                   \
		}                                                                 \
	} while (0)

static bool Has(const Gestures::ActionBatch& a_list, Kind a_kind)
{
	for (const auto& a : a_list) {
		if (a.kind == a_kind) {
			return true;
		}
	}
	return false;
}

static const Action* Find(const Gestures::ActionBatch& a_list, Kind a_kind)
{
	for (const auto& a : a_list) {
		if (a.kind == a_kind) {
			return &a;
		}
	}
	return nullptr;
}

static void LoadingDragOnly()
{
    using LockTouchPolicy::Role;
    CHECK(LockTouchPolicy::Classify(340,800,-2,2,.3f,22,false,false)==Role::pin);
    CHECK(LockTouchPolicy::Classify(340,800,-2,27,.3f,22,false,false)==Role::pin);
    CHECK(LockTouchPolicy::Classify(407,800,105.5f,46,.3f,22,false,false)==Role::none);
    CHECK(LockTouchPolicy::Classify(180,800,105.5f,46,.3f,22,false,false)==Role::lock);
    CHECK(LockTouchPolicy::Classify(340,800,0,2,.3f,22,true,false)==Role::none);
    CHECK(LockTouchPolicy::Classify(10,800,0,0,.3f,22,false,false)==Role::none);
    CHECK(LockTouchPolicy::Classify(150,800,0,2,.3f,22,false,false)==Role::pin);
    LockTouchPolicy::PolarGrab grab;
    grab.Begin(12,10);
    CHECK(std::abs(grab.Move(12,350,800,-90,90)-10)<.001f);
    CHECK(std::abs(grab.Move(12,90,800,-90,90)-10)<.001f);
    CHECK(std::abs(grab.Move(42,180,800,-90,90)-40)<.001f);
    CHECK(std::abs(grab.Move(0,180,800,-90,90)+2)<.001f);
    CHECK(std::abs(grab.Move(-42,180,800,-90,90)+44)<.001f);
    CHECK(std::abs(grab.Move(160,0,800,-90,90)+44)<.001f);
    CHECK(std::abs(grab.Move(-120,100,800,-90,90)+44)<.001f);
    grab.Begin(170,0);
    CHECK(std::abs(grab.Move(-170,180,800,0,90)-20)<.001f);
    CHECK(grab.Move(150,180,800,0,90)==0);
    CHECK(LockTouchPolicy::Classify(600,800,0,0,.3f,22,false,false)==Role::none);
    CHECK(LockTouchPolicy::RelativePin(35,0)==35);
    CHECK(LockTouchPolicy::RelativePin(35,75)==90);
    CHECK(LockTouchPolicy::RelativePin(-35,-75)==-90);
    using ContactLease::Route;
    using TouchType=TouchInput::Type;
    ContactLease::Group group;
    const auto event=[](TouchType type,std::uint32_t id,bool primary,std::uint32_t epoch) {
        return TouchInput::Event{type,10.f,20.f,100,true,primary,id,epoch};
    };
    group.Bind(1,10);
    CHECK(group.Admit(event(TouchType::kMove,1,true,10))==Route::ignore);
    CHECK(group.Admit(event(TouchType::kDown,2,false,10))==Route::ignore);
    CHECK(group.Admit(event(TouchType::kDown,1,true,10))==Route::accept);
    CHECK(group.Admit(event(TouchType::kDown,2,false,10))==Route::accept);
    CHECK(group.Admit(event(TouchType::kUp,1,true,10))==Route::accept);
    CHECK(group.Admit(event(TouchType::kMove,2,false,10))==Route::accept);
    group.Bind(2,11);
    CHECK(group.Admit(event(TouchType::kUp,2,false,11))==Route::ignore);
    CHECK(group.Admit(event(TouchType::kDown,1,true,10))==Route::ignore);
    CHECK(group.Admit(event(TouchType::kDown,3,true,11))==Route::accept);
    CHECK(group.Admit(event(TouchType::kDown,4,true,11))==Route::restart);
    CHECK(group.Admit(event(TouchType::kUp,3,true,11))==Route::ignore);
    CHECK(group.Admit(event(TouchType::kCancel,4,true,11))==Route::cancel);
    CHECK(group.Admit(event(TouchType::kUp,4,true,11))==Route::ignore);
    LoadingMotion::Batch loading;
    loading.Begin(5);
    loading.Add(5,100,{12,0,0,0});
    loading.Add(5,105,{8,0,0,0});
    loading.Add(6,105,{100,0,0,0});
    CHECK(loading.Take(5,110).rotate==20);
    CHECK(loading.Take(5,110).rotate==0);
    loading.Add(5,120,{0,2,4,.1f});
    loading.Release(5,125,false);
    CHECK(loading.Owns(5,200)&&!loading.Owns(5,206));
    CHECK(loading.Take(5,130).panY==4);
    loading.Begin(6);
    loading.Add(6,200,{20,0,0,0});
    loading.Release(6,201,true);
    CHECK(loading.Take(6,202).rotate==0);
    loading.Begin(7);
    loading.Add(7,300,{20,0,0,0});
    CHECK(loading.Take(7,421).rotate==0);
    CHECK(!loading.Owns(6,301));
    CHECK(LockTouchPolicy::CurrentEpoch(3,3));
    CHECK(!LockTouchPolicy::CurrentEpoch(2,3));
    CHECK(MeshPicking::TriangleDistance2({2,2},{0,0},{10,0},{0,10})==0);
    CHECK(std::abs(MeshPicking::TriangleDistance2({5,3},{0,0},{10,0},{5,0})-9)<1e-5f);
    CHECK(MeshPicking::LockSurface(0,0,40,false,false)==2);
    CHECK(MeshPicking::LockSurface(81,0,40,false,false)==2);
    CHECK(MeshPicking::LockSurface(400,0,40,false,false)==3);
    CHECK(MeshPicking::LockSurface(2500,2500,40,false,false)==1);
    CHECK(MeshPicking::LockSurface(0,400,40,true,false)==1);
    CHECK(LockTouchPolicy::FallbackGrip(349,800,0,53,.3f,22,false,false)==Role::pin);
    CHECK(LockTouchPolicy::FallbackGrip(349,800,0,53,.3f,22,true,false)==Role::none);
    CHECK(LockTouchPolicy::FallbackGrip(350,800,150,150,.3f,22,false,false)==Role::none);
    CHECK(LockTouchPolicy::FallbackGrip(180,800,100,90,.3f,22,false,false)==Role::lock);
    CHECK(std::abs(LockTouchPolicy::PinStick(0).y-1)<1e-5f);
    CHECK(std::abs(LockTouchPolicy::PinStick(-90).x-1)<1e-5f);
    CHECK(std::abs(LockTouchPolicy::PinStick(90).x+1)<1e-5f);
    CHECK(LockTouchPolicy::ScreenPin(45)==-45);
    CHECK(LockTouchPolicy::NativePin(-45)==45);
    CHECK(LockTouchPolicy::ScreenPin(-80)==80);
    CHECK(LockTouchPolicy::NativePin(80)==-80);
    CHECK(LockTouchPolicy::Classify(360,800,-40,std::abs(LockTouchPolicy::Wrap(-40-LockTouchPolicy::ScreenPin(40))),.3f,22,false,false)==Role::pin);
    CHECK(LockTouchPolicy::Classify(360,800,40,std::abs(LockTouchPolicy::Wrap(40-LockTouchPolicy::ScreenPin(40))),.3f,22,false,false)==Role::none);
    grab.Begin(0,0);
    CHECK(grab.Move(45,300,800,-90,90)==45);
    CHECK(grab.Move(90,300,800,-90,90)==90);
    CHECK(grab.Move(150,300,800,-90,90)==90);
    CHECK(grab.Move(-175,300,800,-90,90)==90);
    CHECK(grab.Move(150,300,800,-90,90)==90);
    CHECK(grab.Move(90,300,800,-90,90)==90);
    CHECK(grab.Move(60,300,800,-90,90)==60);
    grab.Begin(0,0);
    CHECK(grab.Move(120,300,800,-90,90)==0);
    CHECK(grab.Move(10,40,800,-90,90)==0);
    CHECK(grab.Move(-100,150,800,-90,90)==0);
    CHECK(LockTouchPolicy::Classify(420,800,35.9f,7.4f,.3f,22,false,false)==Role::pin);
    CHECK(LockTouchPolicy::Classify(349,800,35.3f,8.f,.3f,22,false,false)==Role::pin);
    CHECK(LockTouchPolicy::Classify(440,800,38.2f,5.2f,.3f,22,false,false)==Role::pin);
    CHECK(LockTouchPolicy::Classify(320,800,-.4f,24.3f,.3f,22,false,false)==Role::pin);
    CHECK(LockTouchPolicy::Classify(355,800,19.3f,12.9f,.3f,22,false,false)==Role::pin);
    CHECK(LockTouchPolicy::Classify(375,800,-66.1f,72.5f,.3f,22,false,false)==Role::none);
    PreviewMotion::WorldDelta pan{};
    CHECK(PreviewMotion::ScreenToWorld({2,0,0},{0,-4,0},{.2f,.4f},pan));
    CHECK(std::abs(pan.x-.1f)<1e-5f && std::abs(pan.y+.1f)<1e-5f && pan.z==0);
    CHECK(!PreviewMotion::ScreenToWorld({1,0,0},{2,0,0},{.1f,.1f},pan));
    CHECK(PreviewMotion::PanCoordinate(.5f,.2f)>.69f);
    CHECK(PreviewMotion::PanCoordinate(.98f,.1f)==.98f);
    int owner{},item{},ref{},array{},replacement{};
    const PreviewIdentity::Key key{&owner,&item,&ref,&array,1,2};
    CHECK(key.Ready());
    CHECK(key==key);
    auto changedKey=key;changedKey.models=&replacement;
    CHECK(!(key==changedKey));
    changedKey=key;changedKey.extra++;
    CHECK(!(key==changedKey));
    changedKey=key;changedKey.count=0;
    CHECK(!changedKey.Ready());
    const auto panned=PreviewMotion::InspectPan({40,-40},800);
    CHECK(std::abs(panned.x-.1f)<1e-5f&&std::abs(panned.y-.1f)<1e-5f);
    const auto rotated=PreviewMotion::InspectRotation({100,-100},800);
    CHECK(std::abs(rotated.x+.08f)<1e-5f&&std::abs(rotated.y+.08f)<1e-5f);
    float zoomTarget{};
    CHECK(PreviewMotion::InspectZoomTarget(0,-20,20,.1f,zoomTarget)&&zoomTarget<0);
    CHECK(PreviewMotion::InspectZoomTarget(-19,-20,20,1.f,zoomTarget)&&zoomTarget==-20);
    CHECK(!PreviewMotion::InspectZoomTarget(0,10,-10,.1f,zoomTarget));
    using PM=PreviewMotion::InspectPairMode;
    CHECK(PreviewMotion::InspectPair({-10,0},{10,0},{100,0},20)==PM::pinch);
    CHECK(PreviewMotion::InspectPair({0,0},{20,0},{100,0},30)==PM::undecided);
    CHECK(PreviewMotion::InspectPair({0,0},{20,0},{100,0},80)==PM::rotateSecond);
    CHECK(PreviewMotion::InspectPair({0,20},{0,0},{100,0},80)==PM::rotateFirst);
    CHECK(PreviewMotion::InspectPair({10,0},{10,0},{100,0},80)==PM::undecided);
    CHECK(LockTouchPolicy::LimitTravel(20,10)==10);
    CHECK(LockTouchPolicy::LimitTravel(10,20)==10);
    CHECK(LockTouchPolicy::LimitTravel(0,90)==0);
    CHECK(LockTouchPolicy::LimitTravel(-10,20)==-10);
    CHECK(!LockTouchPolicy::TurnHeld(5,false,6));
    CHECK(LockTouchPolicy::TurnHeld(6,false,6));
    CHECK(LockTouchPolicy::TurnHeld(3,true,6));
    CHECK(!LockTouchPolicy::TurnHeld(1,true,6));
    CHECK(std::abs(LockTouchPolicy::NativeCylinderDelta(20.66f,62.15f,90)+41.49f)<1e-4f);
    CHECK(NativeRuntimePolicy::Contains(0x1000,0x100,0x1000,1));
    CHECK(NativeRuntimePolicy::Contains(0x1000,0x100,0x10ff,1));
    CHECK(!NativeRuntimePolicy::Contains(0x1000,0x100,0x10ff,2));
    CHECK(!NativeRuntimePolicy::Contains(0x1000,0x100,0x1100,1));
    CHECK(!NativeRuntimePolicy::Contains(0x1000,0x100,0xfff,1));
    CHECK(!NativeRuntimePolicy::Contains(0,0x100,0,0));
    CHECK(!NativeRuntimePolicy::Contains(0x1000,0x100,0x1001,static_cast<std::size_t>(-1)));
    CHECK(LockTouchPolicy::NativeCylinderDelta(20,20,90)==0);
    CHECK(LockTouchPolicy::NativeCylinderDelta(80,30,90)==50);
    CHECK(LockTouchPolicy::NativeCylinderDelta(100,80,90)==10);
    CHECK(LockTouchPolicy::NativePinDelta(-25,10)==35);
    CHECK(LockTouchPolicy::NativePinDelta(25,10)==-15);
    CHECK(LockTouchPolicy::AnchorDrive(20.66f,62.15f,90)==0);
    CHECK(LockTouchPolicy::AnchorDrive(20.66f,20.66f,90)==0);
    CHECK(LockTouchPolicy::AnchorDrive(20.66f,15.f,90)==1);
    CHECK(LockTouchPolicy::AnchorDrive(90,90,90)==1);
    CHECK(LockTouchPolicy::AnchorDrive(0,0,90)==0);
    CHECK(!LockTouchPolicy::AnchorTurnHeld(20,false));
    CHECK(LockTouchPolicy::AnchorTurnHeld(.5f,true));
    LockTouchPolicy::PolarGrab anchor;
    anchor.Begin(0,85);
    CHECK(anchor.Move(15,300,800,-90,90,true)==90);
    CHECK(anchor.Move(10,300,800,-90,90,true)==85);
    anchor.Begin(30,10);
    CHECK(anchor.Move(30,200,800,0,90,true)==10);
    CHECK(anchor.Move(50,200,800,0,90,true)==30);
    CHECK(LockTouchPolicy::Torque(0,false,true,90)==0);
    CHECK(LockTouchPolicy::Torque(90,true,true,90)==1);
    CHECK(LockTouchPolicy::Torque(3,true,false,90)==1);
    CHECK(LockTouchPolicy::Lease(true,true,120,0,5,5));
    CHECK(!LockTouchPolicy::Lease(true,true,121,0,5,5));
    CHECK(!LockTouchPolicy::Lease(true,false,20,0,5,5));
    CHECK(!LockTouchPolicy::Lease(true,true,20,0,5,6));
    CHECK(LoadingMotion::LostMouseRelease(true,true,false));
    CHECK(!LoadingMotion::LostMouseRelease(true,true,true));
    CHECK(!LoadingMotion::LostMouseRelease(false,true,false));
    CHECK(!LoadingMotion::LostMouseRelease(true,false,false));
	LoadingMotion::DragGate g;
	for(float x : {30.0f,640.0f,1180.0f}) {
		g.Reset(x,342);
		auto d=g.Update(x,342,12);
		CHECK(!g.dragging && d.x==0 && d.y==0);
		d=g.Update(x+9,346,12);
		CHECK(!g.dragging && d.x==0 && d.y==0);
	}
	auto d=g.Update(1200,342,12);
	CHECK(g.dragging && d.x==0 && d.y==0);
	d=g.Update(1204,340,12);
	CHECK(d.x==4 && d.y==-2);
	d=g.Update(1204,340,12);
	CHECK(d.x==0 && d.y==0);
	g.Reset(30,90);
	d=g.Update(30,90,12);
	CHECK(!g.dragging && d.x==0 && d.y==0);
    // Repeated taps after a completed drag at distant coordinates.
    for(float x : {1200.f,20.f,640.f,100.f}) {
        g.Reset(x,400);
        d=g.Update(x+1,399,12);
        CHECK(!g.dragging && d.x==0 && d.y==0);
        d=g.Update(x+2,401,12);
        CHECK(!g.dragging && d.x==0 && d.y==0);
    }
}

static void Tap()
{
	Recognizer r;
	CHECK(Has(r.OnDown(100, 100, 0), Kind::Begin));
	CHECK(r.OnMove(103, 102, 50).empty());  // inside slop
	auto up = r.OnUp(104, 101, 120);
	CHECK(Has(up, Kind::Tap));
	CHECK(Find(up, Kind::End) && !Find(up, Kind::End)->dragged);
	CHECK(!r.Down());
}

static void SlowPressIsNotTap()
{
	Recognizer r;
	r.OnDown(100, 100, 0);
	auto up = r.OnUp(100, 100, 400);
	CHECK(!Has(up, Kind::Tap));
	CHECK(Has(up, Kind::End));
}

static void DragFollowsFinger()
{
	Recognizer r;
	r.OnDown(100, 100, 0);
	auto a = r.OnMove(100, 120, 16);  // past 12 px slop
	CHECK(Has(a, Kind::DragStart));
	const auto* d = Find(a, Kind::Drag);
	CHECK(d && d->dy == 20.0f && d->dx == 0.0f);  // slop included
	auto b = r.OnMove(100, 130, 32);
	d = Find(b, Kind::Drag);
	CHECK(d && d->dy == 10.0f);
	auto up = r.OnUp(100, 130, 40);
	CHECK(!Has(up, Kind::Tap));
	CHECK(Find(up, Kind::End) && Find(up, Kind::End)->dragged);
}

static void FlingVelocity()
{
	Recognizer r;
	r.OnDown(0, 0, 0);
	for (std::uint32_t t = 10; t <= 100; t += 10) {
		r.OnMove(0, static_cast<float>(t) * 2.0f, t);  // 2 px/ms = 2000 px/s
	}
	auto up = r.OnUp(0, 200, 100);
	const auto* e = Find(up, Kind::End);
	CHECK(e && std::abs(e->vy - 1600.0f) < 1.0f);
}

static void BatchedReleaseHasNoFling()
{
	Recognizer r;
	r.OnDown(0,0,100);
	r.OnMove(0,20,200);
	r.OnMove(0,100,201);
	r.OnMove(0,150,201);
	auto up=r.OnUp(0,200,202);
	const auto* e=Find(up,Kind::End);
	CHECK(e && e->vx==0 && e->vy==0);
	CHECK(!Has(up,Kind::Tap));
}

static void StoppedFingerHasNoFling()
{
	Recognizer r;
	r.OnDown(0, 0, 0);
	r.OnMove(0, 50, 20);
	r.OnMove(0, 100, 40);
	auto up = r.OnUp(0, 100, 400);  // held still 360 ms before lifting
	const auto* e = Find(up, Kind::End);
	CHECK(e && e->vy == 0.0f);
}

static void LongPress()
{
	Recognizer r;
	r.OnDown(50, 50, 0);
	CHECK(r.OnTick(300).empty());
	auto t = r.OnTick(600);
	CHECK(Has(t, Kind::LongPress));
	CHECK(r.OnTick(900).empty());  // only once
	auto up = r.OnUp(50, 50, 950);
	CHECK(!Has(up, Kind::Tap));
}

static void DragCancelsLongPress()
{
	Recognizer r;
	r.OnDown(0, 0, 0);
	r.OnMove(0, 40, 100);
	CHECK(!Has(r.OnTick(800), Kind::LongPress));
}

static void MissedReleaseIsClosed()
{
	Recognizer r;
	r.OnDown(0, 0, 0);
	auto a = r.OnDown(300, 300, 50);
	CHECK(!Has(a, Kind::End));
	CHECK(!Has(a, Kind::Tap));
	CHECK(Has(a, Kind::Begin));
	CHECK(r.Down());
}

static void TouchHeuristics()
{
	CHECK(IsTouchSignature(0xFF515780));
	CHECK(!IsTouchSignature(0));
	CHECK(IsTouchJump(0, 0, 300, 0, 64));
	CHECK(!IsTouchJump(0, 0, 3, 4, 64));
}

static void PerspectiveMapping()
{
	using namespace ScreenProjection;
	const Point q[4]{{0,0},{2,0},{1.5f,1},{0.5f,1}};
	float u=0,v=0;
	CHECK(Inverse(q,{0,0},u,v) && std::abs(u)<1e-5f && std::abs(v)<1e-5f);
	CHECK(Inverse(q,{1.5f,1},u,v) && std::abs(u-1)<1e-5f && std::abs(v-1)<1e-5f);
	CHECK(Inverse(q,{1,2.0f/3},u,v) && std::abs(u-0.5f)<1e-5f && std::abs(v-0.5f)<1e-5f);
	const Point bad[4]{{0,0},{0,0},{0,0},{0,0}};
	CHECK(!Inverse(bad,{0,0},u,v));
}

static void TriangleMapping()
{
	using namespace ScreenProjection;
	const Vertex tri[3]{{{0,0},{0,0},1},{{1,0},{1,0},2},{{0,1},{0,1},1}};
	float u=0,v=0;
	CHECK(Triangle(tri,{0.25f,0.25f},u,v));
	CHECK(std::abs(u-1.0f/7)<1e-5f && std::abs(v-2.0f/7)<1e-5f);
	CHECK(!Triangle(tri,{0.9f,0.9f},u,v));
}

static void CompositePrompts()
{
	using namespace PromptInput;
	CHECK(Split('J',0.2f,0.5f)=='I');
	CHECK(Split('J',0.8f,0.5f)=='N');
	CHECK(Split('J',0.5f,0.5f)==0);
	CHECK(Split('q',0.1f,0.5f)=='T');
	CHECK(Split('r',0.5f,0.1f)=='W');
	CHECK(Split('r',0.5f,0.9f)=='V');
	CHECK(Split('h',0.8f,0.5f)=='L');
	CHECK(Split('A',0.5f,0.5f)=='A');
	CHECK(Split('J',-1,0.5f)==0);
	CHECK(Stick('F')==1 && Stick('n')==2 && Stick('A')==0);
}

static void NativeMapping()
{
	using namespace NativeScreenMath;
	float x=0,y=0;
	CHECK(ImagePoint(0.5f,0.25f,0.05f,-0.05f,876,700,x,y));
	CHECK(std::abs(x-481.8f)<0.001f && std::abs(y-140)<0.001f);
	CHECK(!ImagePoint(0.99f,0.5f,0.02f,0,876,700,x,y));
	CHECK(!ImagePoint(std::numeric_limits<float>::quiet_NaN(),0.5f,0,0,876,700,x,y));
	CHECK(!ImagePoint(0.5f,0.5f,0,0,0,700,x,y));
	CHECK(ViewportPoint(438,350,876,700,876,700,32,0,810,700,x,y));
	CHECK(std::abs(x-406)<0.001f && std::abs(y-350)<0.001f);
	CHECK(!ViewportPoint(10,350,876,700,876,700,32,0,810,700,x,y));
	CHECK(!ViewportPoint(875,350,876,700,876,700,32,0,810,700,x,y));
	CHECK(!ViewportPoint(438,350,876,700,876,700,32,0,std::numeric_limits<float>::quiet_NaN(),700,x,y));
}

static void RuntimeBackendSelection()
{
	using namespace RuntimePicker;
	Addresses baseline{},rd{};
	for(std::size_t i=0;i<ids.size();++i) baseline[i]=rd[i]=100+i;
	CHECK(Select(0,baseline,rd)==Decision::baseline);
	CHECK(Select(1,baseline,rd)==Decision::verifiedRD);
	CHECK(Select(2,baseline,rd)==Decision::verifiedRD);
	rd[5]=0;
	CHECK(Select(1,baseline,rd)==Decision::baseline);
	CHECK(Select(2,baseline,rd)==Decision::disabled);
	rd[5]=baseline[5]+1;
	CHECK(Select(1,baseline,rd)==Decision::baseline);
	CHECK(Select(2,baseline,rd)==Decision::disabled);
	baseline[5]=rd[5]=0;
	CHECK(Select(2,baseline,rd)==Decision::disabled);
    CHECK(requestIds.size()==46);
    for(std::size_t i=0;i<requestIds.size();++i)
        for(std::size_t j=i+1;j<requestIds.size();++j) CHECK(requestIds[i]!=requestIds[j]);
    CHECK(NativeChoice(0,100,100,0)==100);
    CHECK(NativeChoice(1,100,100,101)==100);
    CHECK(NativeChoice(2,100,100,101)==0);
    CHECK(NativeChoice(2,100,100,100)==100);
    CHECK(NativeChoice(1,100,101,100)==0);
    CHECK(NativeChoice(1,0,0,0)==0);
}

static void RealMeshPicking()
{
    using namespace MeshPicking;
    const Vertex a{{0,0,2},0,0}, b{{2,0,2},1,0}, c{{0,2,2},0,1};
    Hit h{};
    CHECK(Triangle({0,0,0},{.25f,.25f,1},a,b,c,h));
    CHECK(std::abs(h.u-.25f)<1e-5f && std::abs(h.v-.25f)<1e-5f);
    // Narrower FOV/closer view: a new ray aims at the same local triangle point.
    Hit closer{};
    CHECK(Triangle({0,0,1},{.5f,.5f,1},a,b,c,closer));
    CHECK(std::abs(closer.u-h.u)<1e-5f && std::abs(closer.v-h.v)<1e-5f);
    Hit miss{};
    CHECK(!Triangle({0,0,0},{2,2,1},a,b,c,miss));
    CHECK(!Triangle({0,0,0},{0,0,-1},a,b,c,miss));
    CHECK(!Triangle({0,0,0},{0,0,1},a,a,a,miss));
    const Vertex t1{{0,0,4},.2f,.2f},t2{{4,0,4},.9f,.2f},t3{{0,4,4},.2f,.9f};
    Hit nearest{};
    CHECK(Triangle({0,0,0},{.25f,.25f,1},t1,t2,t3,nearest));
    CHECK(Triangle({0,0,0},{.25f,.25f,1},a,b,c,nearest));
    CHECK(std::abs(nearest.depth-2)<1e-5f);
    CHECK(!Triangle({0,0,0},{.25f,.25f,1},t1,t2,t3,nearest));
    CHECK(Half(0x3c00)==1.f && Half(0x3800)==.5f && Half(0xbc00)==-1.f);
    CHECK(!std::isfinite(Half(0x7c00)));
    std::uint8_t raw[20]{};
    float pos[3]{1,2,3};std::memcpy(raw,pos,12);
    std::uint16_t uv[2]{0x3800,0x3c00};std::memcpy(raw+16,uv,4);
    std::vector<Vertex> decoded;
    CHECK(Decode(raw,sizeof(raw),20,16,true,1,decoded));
    CHECK(decoded.size()==1 && decoded[0].p.z==3 && decoded[0].u==.5f && decoded[0].v==1.f);
    const auto capacity=decoded.capacity();
    for(int i=0;i<1000;++i) {CHECK(Decode(raw,sizeof(raw),20,16,true,1,decoded));CHECK(decoded.capacity()==capacity);}
    CHECK(!Decode(raw,sizeof(raw),20,std::numeric_limits<std::size_t>::max(),true,1,decoded));CHECK(decoded.empty());
    CHECK(!Decode(raw,19,20,16,true,1,decoded));
    CHECK(!Decode(raw,sizeof(raw),20,19,true,1,decoded));
    CHECK(!Decode(raw,sizeof(raw),20,16,true,2,decoded));
    std::uint16_t packed[6]{0x3c00,0x4000,0x4200,0,0x3800,0x3c00};
    CHECK(Decode(reinterpret_cast<const std::uint8_t*>(packed),sizeof(packed),12,8,false,1,decoded));
    CHECK(decoded.size()==1 && decoded[0].p.z==3 && decoded[0].u==.5f);
    packed[4]=0x7e00;
    CHECK(!Decode(reinterpret_cast<const std::uint8_t*>(packed),sizeof(packed),12,8,false,1,decoded));
    CHECK(decoded.empty());CHECK(decoded.capacity()==capacity);
}

static void MobileNavigation()
{
    using namespace MobileSwipe;
    CHECK(InspectEdge({40,400},1280,800));
    CHECK(InspectEdge({1240,400},1280,800));
    CHECK(InspectEdge({640,40},1280,800));
    CHECK(!InspectEdge({640,760},1280,800));
    CHECK(!InspectEdge({640,400},1280,800));
    CHECK(InspectBackTap({40,400},{45,404},1280,800,150));
    CHECK(!InspectBackTap({40,400},{60,440},1280,800,150));
    CHECK(!InspectBackTap({40,400},{40,400},1280,800,351));
    CHECK(BottomEdge({640,780},800));
    CHECK(!BottomEdge({640,760},800));
    CHECK(CloseSwipe({640,790},{650,525},800));
    CHECK(!CloseSwipe({640,790},{650,527},800));
    CHECK(!CloseSwipe({640,790},{900,500},800));
    CHECK(!CloseSwipe({640,700},{640,350},800));
    CHECK(CloseSwipe({100,1060},{100,700},1080));
    CHECK(Lock({2,3},12)==Axis::undecided);
    CHECK(Lock({20,4},12)==Axis::horizontal);
    CHECK(Lock({4,20},12)==Axis::vertical);
    CHECK(Lock({12,12},12)==Axis::undecided);
    CHECK(Lock({30,30},12)==Axis::vertical);
    CHECK(SingleDirection({25,0})==0 && SingleDirection({26,0})==-1);
    CHECK(Direction({26,0},{26,0})==-1);
    CHECK(Direction({25,0},{26,0})==0);
    CHECK(Direction({-100,-65},{-113,98})==0);
    CHECK(Direction({-100,-30},{-113,45})==1);
    CHECK(Direction({-80,5},{80,8})==0);
    CHECK(Direction({-80,5},{-90,8},55)==1);
    CHECK(Direction({80,5},{90,8},55)==-1);
    CHECK(Direction({80,5},{-90,8},55)==0);
    CHECK(Direction({80,5},{10,8},55)==0);
    CHECK(Direction({80,80},{90,90},55)==0);
    CHECK(Direction({80,5},{180,8},55)==0);
    float visualX=0;
    CHECK(VisualDelta({-3,0},{-4,1},visualX)==PairVisual::neutral && visualX==0);
    CHECK(VisualDelta({-18,0},{-10,0},visualX)==PairVisual::track && visualX==-14);
    CHECK(VisualDelta({-50,0},{-10,0},visualX)==PairVisual::hold);
    CHECK(VisualDelta({-20,0},{20,0},visualX)==PairVisual::hold);
    CHECK(VisualDelta({12,1},{16,1},visualX)==PairVisual::track && visualX==14);
    CHECK(Direction({-18,0},{-10,0})==0); // preview is not a commit
    CHECK(VisualDelta({std::numeric_limits<float>::infinity(),0},{20,0},visualX)==PairVisual::hold);
    Pair p;
    p.Begin(1,{200,200},100);
    CHECK(p.Join(2,{300,200},160));
    p.Move(1,{120,201});p.Move(2,{220,203});
    CHECK(p.End(1,{120,201},300)==0 && p.active);
    CHECK(p.End(2,{220,203},320)==1 && !p.active);
    p.Begin(1,{200,200},100);CHECK(!p.Join(2,{300,200},400));
    p.Begin(1,{200,200},100);p.Move(1,{230,200});CHECK(!p.Join(2,{300,200},150));
    p.Begin(1,{200,200},100);CHECK(p.Join(2,{300,200},150));p.bad=true;
    CHECK(p.End(1,{120,200},300)==0);CHECK(p.End(2,{220,200},320)==0);
    p.Begin(1,{200,200},100);CHECK(p.Join(2,{300,200},150));
    CHECK(p.End(1,{120,200},300)==0);CHECK(p.End(2,{220,200},600)==0);
    p.Begin(1,{200,200},100);CHECK(p.Join(2,{300,200},150));
    CHECK(p.End(1,{120,200},300)==0);CHECK(p.End(2,{380,200},320)==0);
}

static void ResetStress()
{
    Gestures::Recognizer r;
    for(std::uint32_t i=0;i<20000;++i) {
        r.OnDown(10,10,i*20);r.OnMove(50,10,i*20+5);r.Reset();
        CHECK(!r.Down() && !r.Dragging());CHECK(r.OnUp(50,10,i*20+8).empty());
    }
}

static void GameplayBindings()
{
    CHECK(ConfigValues::Parse<float>("0.30",9.f)==.30f);
    CHECK(ConfigValues::Parse<float>("0,30",9.f)==9.f);
    CHECK(ConfigValues::Parse<float>("nan",9.f)==9.f);
    CHECK(ConfigValues::Parse<float>("2junk",9.f)==9.f);
    CHECK(ConfigValues::Parse<int>(" -1 ",0)==-1);
    CHECK(ConfigValues::Parse<int>("999999999999",250)==250);
    CHECK(ConfigValues::Milliseconds(-1,0,1000)==0);
    CHECK(ConfigValues::Milliseconds(2000000000,0,1000)==1000);
    CHECK(ConfigValues::Milliseconds(-1,50,1000)==50);
    using namespace GameplayBinding;
    CHECK(Parse("legacy",1)==Pipboy);CHECK(Parse("Pip-Boy",0)==Pipboy);
    CHECK(Parse("Legacy",2)==Flashlight);CHECK(Parse("Flashlight",0)==Flashlight);
    CHECK(Parse("Fire",0)==Fire && Fire!=Flashlight);
    CHECK(std::string_view(Event(Flashlight))=="Pipboy" && HoldMs(Flashlight)==900);
    CHECK(std::string_view(Event(Fire))=="PrimaryAttack" && HoldMs(Fire)==70);
    CHECK(std::string_view(Event(Pause))=="Pause" && std::string_view(Event(Favorites))=="Quickkeys");
    CHECK(!Event(A) && Raw(A).mask==0x1000 && HoldMs(A)==70);
    CHECK(!Event(None) && !Raw(None));
    CHECK(Parse("Pause",0)==Pause);CHECK(Parse("Favorites",0)==Favorites);
    CHECK(Parse("dpad-left",0)==DpadLeft);CHECK(Parse("VATS",1)==None);
    CHECK(Parse("typo",1)==None);CHECK(Parse("",-1)==None);
    CHECK(Raw(Start).mask==0x10);CHECK(Raw(View).mask==0x20);
    CHECK(Raw(LT).lt==255 && !Raw(LT).mask);CHECK(Raw(RT).rt==255);
    CHECK(!FromMask(0xff));CHECK(!FromMask(3));CHECK(!Raw(Pipboy));
    Gestures::Recognizer r;
    r.OnDown(10,10,0);r.Reset();CHECK(r.OnUp(10,10,100).empty());
    r.OnDown(10,10,100);CHECK(r.OnTick(800).size()==1);CHECK(r.OnTick(900).empty());
    for(const auto& a:r.OnUp(10,10,1000)) CHECK(a.kind!=Gestures::Kind::Tap);
}

static void BoundedGestureStorage()
{
    using namespace Gestures;
    Recognizer r;
    r.OnDown(0,0,0);
    auto release=r.OnUp(0,30,40);
    CHECK(release.size()==3);
    auto it=release.begin();
    CHECK(it[0].kind==Kind::DragStart && it[1].kind==Kind::Drag && it[2].kind==Kind::End);
    Settings settings{};
    settings.velocityWindowMs=1000;
    r.SetSettings(settings);
    r.OnDown(0,0,100);
    for(std::uint32_t i=1;i<=500;++i) r.OnMove(float(i),0,100+i);
    auto end=r.OnUp(501,0,601);
    CHECK(Has(end,Kind::End));
    r.Reset();CHECK(r.OnUp(0,0,602).empty());
    r.OnDown(0,0,700);
    auto tap=r.OnUp(0,0,710);
    CHECK(tap.size()==2 && Has(tap,Kind::Tap));
}

static void FixedContacts()
{
    Contacts::Map<int> m;
    for(std::uint32_t i=16;i>0;--i) CHECK(m.put(i,int(i)));
    CHECK(m.size()==Contacts::capacity && !m.put(99,99));
    CHECK(m.put(16,42) && m.find(16)->second==42);
    CHECK(m.begin()->first==1 && !m.contains(99));
    m.erase(8);CHECK(!m.contains(8) && m.size()==15);
    CHECK(m.put(99,99) && m.size()==16);
    m.erase(m.begin());CHECK(!m.contains(1));
    m.clear();CHECK(m.empty());CHECK(m.put(0,7));
    CHECK(m.find(0)->second==7);
    Contacts::Set s;CHECK(s.insert(0));CHECK(s.insert(0));s.erase(0);CHECK(s.empty());
}

static void PreviewBatches()
{
    PreviewMotion::PinchBatch pinch;
    pinch.Add(.1f,.2f,std::log(1.1f));pinch.Add(.2f,-.1f,std::log(1.2f));
    auto pd=pinch.Take();CHECK(std::abs(pd.x-.3f)<1e-5f && std::abs(pd.y-.1f)<1e-5f && std::abs(std::exp(pd.logScale)-1.32f)<1e-5f);
    pd=pinch.Take();CHECK(pd.x==0 && pd.y==0 && pd.logScale==0);
    PreviewMotion::Batch b;
    b.Add(4,7);b.Add(-1,3);auto d=b.Take();CHECK(d.x==3 && d.y==10);
    d=b.Take();CHECK(d.x==0 && d.y==0);
    b.Add(500,-500);d=b.Take();CHECK(d.x==120 && d.y==-120);
    b.Add(std::numeric_limits<float>::infinity(),4);d=b.Take();CHECK(d.x==0 && d.y==0);
    b.Add(2,2);b.Clear();d=b.Take();CHECK(d.x==0 && d.y==0);
}

int main()
{
    CHECK(PreviewMotion::Fresh(150,0) && !PreviewMotion::Fresh(151,0));
    CHECK(PreviewMotion::Fresh(3,0xfffffff0u));
    CHECK(!PreviewMotion::RepeatNativeSwipe(true,true,true));
    CHECK(PreviewMotion::RepeatNativeSwipe(true,true,false));
    CHECK(PreviewMotion::RepeatNativeSwipe(true,false,true));
    CHECK(!PreviewMotion::RepeatNativeSwipe(false,false,false));
    CHECK(PreviewMotion::SlideX(.01f,0.f)==.01f);
    CHECK(PreviewMotion::SlideX(.01f,-1.f)==.01f);
    CHECK(PreviewMotion::SlideX(.99f,1.f)==.99f);
    CHECK(std::abs(PreviewMotion::SlideX(.5f,1.f)-.74f)<1e-5f);
    CHECK(std::abs(PreviewMotion::SlideScale(1.f)-.05f)<1e-5f);
    CHECK(PreviewMotion::SlideScale(0.f)==1.f);
    CHECK(std::abs(PreviewMotion::SlideScale(.5f)-.525f)<1e-5f);
    CHECK(PreviewMotion::SameScale(.01f,.01f,.2f));
    CHECK(!PreviewMotion::SameScale(.01f,.02f,.2f));
    CHECK(!PreviewMotion::SameScale(0.f,0.f,.2f));
    CHECK(!PreviewMotion::SameScale(1.f,1.f,0.f));
    CHECK(PreviewMotion::SlideScale(-1.f)==1.f);
    CHECK(PreviewMotion::SlideScale(2.f)==PreviewMotion::SlideScale(1.f));
    CHECK(PreviewMotion::SlideScale(.25f)>PreviewMotion::SlideScale(.75f));
    PreviewBatches();
    FixedContacts();
    BoundedGestureStorage();
    GameplayBindings();
    ResetStress();
	MobileNavigation();
	RealMeshPicking();
	LoadingDragOnly();
	RuntimeBackendSelection();
	NativeMapping();
	CompositePrompts();
	TriangleMapping();
	PerspectiveMapping();
	Tap();
	SlowPressIsNotTap();
	DragFollowsFinger();
	FlingVelocity();
	BatchedReleaseHasNoFling();
	StoppedFingerHasNoFling();
	LongPress();
	DragCancelsLongPress();
	MissedReleaseIsClosed();
	TouchHeuristics();
	if (g_failed) {
		std::printf("%d check(s) failed\n", g_failed);
		return EXIT_FAILURE;
	}
	std::printf("all gesture tests passed\n");
	return EXIT_SUCCESS;
}
