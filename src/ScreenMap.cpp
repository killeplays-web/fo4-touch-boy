#include "Hooks.h"

#include "Config.h"
#include "ScreenProjection.h"

#include <RE/B/BSSceneGraph.h>
#include <RE/B/BSGeometry.h>
#include <RE/B/BSTriShape.h>
#include <excpt.h>
#include <cstring>
#include <algorithm>

#include <cctype>
#include <cmath>
#include <numbers>
#include <string>

// Finger on the display -> position on a menu that the game draws onto a 3D screen.
//
//   PipboyMenu   - the wrist model's "Screen:0" mesh (876x700). The first-person body lives in its own scene
//                  graph with its own camera, so the screen is projected with that camera.
//   TerminalMenu - the screen mesh of the terminal the player is using (826x700), found through the player's
//                  occupied furniture (terminals are furniture), projected with the world camera.
//
// Every touch:
//   1. find the screen mesh and its bounding sphere (centre, radius) in the first-person tree;
//   2. project its centre and a point along each local axis onto the display;
//   3. the axis that barely moves on screen faces the camera; the other two span the screen;
//   4. solve finger = centre + s * axisU + t * axisV  ->  (s, t) in -1..1  ->  menu coordinates.
// The result is a position on the image the menu is drawn into (876x700 for the Pip-Boy), which is not the
// same as the menu's Flash stage: see Bridge::ToStage.
namespace ScreenMap
{
	namespace
	{
		struct Screen2D
		{
			float x, y;
		};

		std::string Lower(std::string a_text)
		{
			for (auto& c : a_text) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			return a_text;
		}

		bool IsScreenName(const std::string& a_name)
		{
			if (a_name == "Screen:0") {
				return true;
			}
			const auto n = Lower(a_name);
			return n.find("screen") != std::string::npos && n.find("glow") == std::string::npos &&
			       n.find("dust") == std::string::npos && n.find("stealth") == std::string::npos &&
			       n.find("frame") == std::string::npos && n.find("bezel") == std::string::npos;
		}

		// once per terminal: every geometry in its model, to learn the screen mesh names of all terminal models
		void LogGeometry(RE::NiAVObject* a_obj, int a_depth = 0)
		{
			if (!a_obj || a_depth > 32) {
				return;
			}
			if (auto* geom = a_obj->IsGeometry()) {
				REX::INFO("screen map:   geometry '{}' radius {:.2f}{}", a_obj->GetName().c_str(), geom->modelBound.fRadius,
					IsScreenName(a_obj->GetName().c_str()) ? "  <- screen" : "");
			}
			if (auto* node = a_obj->IsNode()) {
				for (auto& child : node->children) {
					LogGeometry(child.get(), a_depth + 1);
				}
			}
		}

		RE::NiAVObject* TerminalRoot(bool a_log)
		{
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!player || !player->currentProcess) {
				return nullptr;
			}
			const auto ref = player->currentProcess->GetOccupiedFurniture().get();
			auto* root = ref ? ref->Get3D() : nullptr;
			static std::uint32_t loggedRef = 0;
			if (a_log && ref && ref->GetFormID() != loggedRef) {
				loggedRef = ref->GetFormID();
				REX::INFO("screen map: terminal {:08X} '{}', 3D {}", ref->GetFormID(),
					root ? root->GetName().c_str() : "", static_cast<void*>(root));
				LogGeometry(root);
			} else if (a_log && !ref) {
				REX::INFO("screen map: the player is not using a terminal (no occupied furniture)");
			}
			return root;
		}

		RE::BSGeometry* FindScreen(RE::NiAVObject* a_obj, int a_depth = 0)
		{
			if (!a_obj || a_depth > 48) {
				return nullptr;
			}
			if (auto* geom = a_obj->IsGeometry(); geom && IsScreenName(a_obj->GetName().c_str())) {
				return geom;
			}
			if (auto* node = a_obj->IsNode()) {
				// exact name first, at this level
				for (auto& child : node->children) {
					if (child && std::string(child->GetName().c_str()) == "Screen:0" && child->IsGeometry()) {
						return child->IsGeometry();
					}
				}
				for (auto& child : node->children) {
					if (auto* found = FindScreen(child.get(), a_depth + 1)) {
						return found;
					}
				}
			}
			return nullptr;
		}

		RE::NiCamera* SceneCamera(RE::NiAVObject* a_obj)
		{
			for (auto* p = a_obj; p; p = p->parent) {
				if (auto* graph = netimmerse_cast<RE::BSSceneGraph*>(p)) {
					return graph->camera.get();
				}
			}
			return nullptr;
		}

		bool Project(RE::NiCamera* a_cam, const RE::NiPoint3& a_pt, Screen2D& a_out)
		{
			float x = 0, y = 0, z = 0;
			if (!a_cam || !a_cam->WorldPtToScreenPt3(a_pt, x, y, z, 1e-5f) || z < 0 || !std::isfinite(x) || !std::isfinite(y)) {
				return false;
			}
			a_out = { x, 1.0f - y };  // port is bottom-up; the finger is top-down
			return true;
		}

		// ---- the first-person view -------------------------------------------------------------------------
		// The first-person body is not in world space: it lives around the origin of its own space, with the
		// axes of the world and the eye at the first-person skeleton's "Camera" node. It is drawn with the view
		// direction of the world camera and the first-person FOV. So the view is built here: eye from that
		// node, axes from the world camera, frustum from the world camera scaled to the first-person FOV.
		struct View
		{
			RE::NiPoint3 eye, dir, up, right;
			float        l, r, t, b;
		};

		float Dot(const RE::NiPoint3& a_a, const RE::NiPoint3& a_b) { return a_a.x * a_b.x + a_a.y * a_b.y + a_a.z * a_b.z; }

		bool ProjectView(const View& a_view, const RE::NiPoint3& a_pt, Screen2D& a_out)
		{
			const RE::NiPoint3 d{ a_pt.x - a_view.eye.x, a_pt.y - a_view.eye.y, a_pt.z - a_view.eye.z };
			const float depth = Dot(d, a_view.dir);
			if (depth <= 0.01f) {
				return false;
			}
			const float u = Dot(d, a_view.right) / depth;
			const float v = Dot(d, a_view.up) / depth;
			a_out = { (u - a_view.l) / (a_view.r - a_view.l), 1.0f - (v - a_view.b) / (a_view.t - a_view.b) };
			return true;
		}

		RE::NiPoint3 Column(const RE::NiMatrix3& a_m, int a_c)
		{
			const auto pick = [&](const RE::NiPoint4& a_row) { return a_c == 0 ? a_row.x : a_c == 1 ? a_row.y : a_row.z; };
			return { pick(a_m.entry[0]), pick(a_m.entry[1]), pick(a_m.entry[2]) };
		}

		RE::NiPoint3 Row(const RE::NiMatrix3& a_m, int a_r)
		{
			return { a_m.entry[a_r].x, a_m.entry[a_r].y, a_m.entry[a_r].z };
		}

		RE::NiPoint3 Scale(const RE::NiPoint3& a_v, float a_s) { return { a_v.x * a_s, a_v.y * a_s, a_v.z * a_s }; }

		// A point in a mesh's own space -> world space. The engine keeps an object's local axes in the ROWS of its
		// world rotation (the same layout the camera check below finds), so this is not NiTransform::operator*,
		// which multiplies by the columns and turns the screen the wrong way.
		RE::NiPoint3 ToWorld(const RE::NiTransform& a_t, const RE::NiPoint3& a_p)
		{
			const auto x = Row(a_t.rotate, 0), y = Row(a_t.rotate, 1), z = Row(a_t.rotate, 2);
			return { a_t.translate.x + (x.x * a_p.x + y.x * a_p.y + z.x * a_p.z) * a_t.scale,
				a_t.translate.y + (x.y * a_p.x + y.y * a_p.y + z.y * a_p.z) * a_t.scale,
				a_t.translate.z + (x.z * a_p.x + y.z * a_p.y + z.z * a_p.z) * a_t.scale };
		}

		// The FOV the first-person body is drawn with right now. Raising the Pip-Boy zooms in through the
		// animator's adjustment (about -62 degrees from 80), so the setting alone is far too wide.
		float FirstPersonFOV()
		{
			auto* pc = RE::PlayerCamera::GetSingleton();
			if (!pc) {
				return 0;
			}
			const float fov = pc->firstPersonFOV + pc->fovAnimatorAdjust;
			return fov > 1 ? fov : pc->firstPersonFOV;
		}

		RE::NiPoint3 Along(const RE::NiPoint3& a_eye, const RE::NiPoint3& a_dir, const RE::NiPoint3& a_right,
			const RE::NiPoint3& a_up, float a_d, float a_x, float a_y)
		{
			return { a_eye.x + (a_dir.x + a_right.x * a_x + a_up.x * a_y) * a_d,
				a_eye.y + (a_dir.y + a_right.y * a_x + a_up.y * a_y) * a_d,
				a_eye.z + (a_dir.z + a_right.z * a_x + a_up.z * a_y) * a_d };
		}

		// Which matrix axes are the camera's direction/up/right is checked once against the game's own projection.
		int g_convention = -1;

		void CameraAxes(RE::NiCamera* a_cam, int a_conv, RE::NiPoint3& a_dir, RE::NiPoint3& a_up, RE::NiPoint3& a_right)
		{
			const auto& m = a_cam->world.rotate;
			const bool rows = a_conv & 1;
			a_dir = rows ? Row(m, 0) : Column(m, 0);
			a_up = rows ? Row(m, 1) : Column(m, 1);
			a_right = rows ? Row(m, 2) : Column(m, 2);
			if (a_conv & 2) {
				a_up = Scale(a_up, -1);
			}
			if (a_conv & 4) {
				a_right = Scale(a_right, -1);
			}
		}

		int FindConvention(RE::NiCamera* a_cam)
		{
			for (int conv = 0; conv < 8; ++conv) {
				View v{ a_cam->world.translate };
				CameraAxes(a_cam, conv, v.dir, v.up, v.right);
				v.l = a_cam->viewFrustum.left;
				v.r = a_cam->viewFrustum.right;
				v.t = a_cam->viewFrustum.top;
				v.b = a_cam->viewFrustum.bottom;
				bool ok = true;
				const float offsets[3][2]{ { 0.3f, 0.2f }, { -0.4f, 0.1f }, { 0.1f, -0.3f } };
				for (const auto& o : offsets) {
					const auto p = Along(v.eye, v.dir, v.right, v.up, 300.0f, o[0], o[1]);
					Screen2D game{}, ours{};
					if (!Project(a_cam, p, game) || !ProjectView(v, p, ours) || std::abs(game.x - ours.x) > 0.01f ||
						std::abs(game.y - ours.y) > 0.01f) {
						ok = false;
						break;
					}
				}
				if (ok) {
					REX::INFO("screen map: camera axes convention {} matches the game's projection", conv);
					return conv;
				}
			}
			REX::WARN("screen map: no camera axes convention matches the game's projection");
			return -1;
		}

		RE::NiAVObject* FindNamed(RE::NiAVObject* a_obj, const char* a_name, int a_depth = 0)
		{
			if (!a_obj || a_depth > 48) {
				return nullptr;
			}
			if (std::string(a_obj->GetName().c_str()) == a_name) {
				return a_obj;
			}
			if (auto* node = a_obj->IsNode()) {
				for (auto& child : node->children) {
					if (auto* found = FindNamed(child.get(), a_name, a_depth + 1)) {
						return found;
					}
				}
			}
			return nullptr;
		}

		bool FirstPersonView(RE::NiAVObject* a_firstPerson, View& a_view, bool a_log)
		{
			auto* world = RE::Main::WorldRootCamera();
			auto* eye = FindNamed(a_firstPerson, "Camera");
			if (!world || !eye) {
				if (a_log) {
					REX::INFO("screen map: first-person view: world camera {}, Camera node {}", world ? "ok" : "missing",
						eye ? "ok" : "missing");
				}
				return false;
			}
			if (g_convention < 0) {
				g_convention = FindConvention(world);
				if (g_convention < 0) {
					return false;
				}
			}
			a_view.eye = eye->world.translate;
			CameraAxes(world, g_convention, a_view.dir, a_view.up, a_view.right);
			// world frustum, scaled from the world FOV to the first-person FOV
			float k = 1.0f;
			const float fov = FirstPersonFOV();
			if (auto* pc = RE::PlayerCamera::GetSingleton(); pc && pc->worldFOV > 1 && fov > 1) {
				const float rad = std::numbers::pi_v<float> / 360.0f;  // half angle, degrees -> radians
				k = std::tan(fov * rad) / std::tan(pc->worldFOV * rad);
			}
			const auto& f = world->viewFrustum;
			a_view.l = f.left * k;
			a_view.r = f.right * k;
			a_view.t = f.top * k;
			a_view.b = f.bottom * k;
			return true;
		}

		// CPU-side mesh data is optional (the renderer may discard it or skin/morph on GPU).
		// Never map a skinned or dynamic buffer as if it were a static screen.
		struct MeshVertex { RE::NiPoint3 local; float u,v; };
		struct MeshData { MeshVertex vertices[512]; std::uint16_t indices[3072]; unsigned count, tris; };
		float Half(std::uint16_t x)
		{
			const int e=(x>>10)&31, m=x&1023;
			if(e==31) return 1e30f;
			const float f=e ? std::ldexp(1.0f+m/1024.0f,e-15) : std::ldexp(float(m),-24);
			return x&0x8000 ? -f:f;
		}
		bool ReadMesh(RE::BSGeometry* screen, MeshData* out)
		{
			auto* tri=screen->IsTriShape();
			if(!tri || screen->skinInstance || !screen->rendererData || !tri->numVertices || tri->numVertices>512 ||
				!tri->numTriangles || tri->numTriangles>1024) return false;
			auto* data=static_cast<RE::BSGraphics::TriShape*>(screen->rendererData);
			auto* vb=data->vertexBuffer;
			auto* ib=data->indexBuffer;
			auto desc=screen->vertexDesc;
			using V=RE::BSGraphics::Vertex;
			if(!desc.HasFlag(V::VF_VERTEX)||!desc.HasFlag(V::VF_UV)||desc.HasFlag(V::VF_SKINNED) ||
				data->vertexDesc.desc!=desc.desc || !vb || !ib || !vb->data || !ib->data ||
				vb->invalidCpuData || ib->invalidCpuData || vb->dataOffset || ib->dataOffset) return false;
			const auto stride=desc.GetSize(), uv=desc.GetAttributeOffset(V::VA_TEXCOORD0);
			const bool full=desc.HasFlag(V::VF_FULLPREC);
			if(stride<(full?12u:6u) || uv+4>stride || uv<(full?12u:6u) ||
				vb->dataSize<stride*tri->numVertices || ib->dataSize<6*tri->numTriangles) return false;
			out->count=tri->numVertices; out->tris=tri->numTriangles;
			auto* bytes=static_cast<const std::uint8_t*>(vb->data);
			for(unsigned i=0;i<out->count;++i) {
				const auto* p=bytes+i*stride;
				auto& v=out->vertices[i];
				if(full) { float xyz[3]; std::memcpy(xyz,p,12); v.local={xyz[0],xyz[1],xyz[2]}; }
				else { std::uint16_t xyz[3]; std::memcpy(xyz,p,6); v.local={Half(xyz[0]),Half(xyz[1]),Half(xyz[2])}; }
				std::uint16_t tex[2]; std::memcpy(tex,p+uv,4); v.u=Half(tex[0]); v.v=Half(tex[1]);
				const RE::NiPoint3 d{v.local.x-screen->modelBound.center.x,v.local.y-screen->modelBound.center.y,v.local.z-screen->modelBound.center.z};
				const float radius=screen->modelBound.fRadius;
				if(!std::isfinite(d.x)||!std::isfinite(d.y)||!std::isfinite(d.z) ||
					Dot(d,d)>(radius+0.1f)*(radius+0.1f)*1.2f ||
					v.u < -0.05f || v.u>1.05f || v.v < -0.05f || v.v>1.05f) return false;
			}
			std::memcpy(out->indices,ib->data,out->tris*6);
			for(unsigned i=0;i<out->tris*3;++i) if(out->indices[i]>=out->count) return false;
			return true;
		}
		void ScreenDiagnostics(RE::BSGeometry* screen,RE::NiCamera* scene)
		{
			static unsigned logged=0;
			if(logged++>=24) return;
			auto* tri=screen->IsTriShape();
			auto desc=screen->vertexDesc;
			REX::INFO("screen diagnostics: mesh '{}' skin={} flags={:X} stride={} vertices={} tris={}",
				screen->GetName().c_str(),bool(screen->skinInstance),static_cast<unsigned>(desc.GetFlags()),desc.GetSize(),
				tri?tri->numVertices:0,tri?tri->numTriangles:0);
			if(tri && !screen->skinInstance && screen->rendererData) {
				auto* data=static_cast<RE::BSGraphics::TriShape*>(screen->rendererData);
				for(auto* buffer:{static_cast<RE::BSGraphics::Buffer*>(data->vertexBuffer),static_cast<RE::BSGraphics::Buffer*>(data->indexBuffer)}) {
					if(buffer) REX::INFO("screen diagnostics: buffer cpu={} gpu={} invalid={} size={} offset={}",
						buffer->data!=nullptr,buffer->buffer!=nullptr,buffer->invalidCpuData,buffer->dataSize,buffer->dataOffset);
				}
			}
			auto* graphics=RE::BSGraphics::State::GetSingleton();
			if(graphics) {
				auto& state=graphics->cameraState;
				auto* ref=state.referenceCamera;
				float projection[16]{},inverseFP[16]{};
				std::memcpy(projection,state.camViewData.projMat,sizeof(projection));
				std::memcpy(inverseFP,state.camViewData.inv1stPersonProjMat,sizeof(inverseFP));
				REX::INFO("screen diagnostics: renderer frame={} buffer={}x{} camera={} scene={} world={} jitter={} cached={} proj diag ({},{},{},{}) invFP diag ({},{},{},{})",
					graphics->frameID,graphics->backBufferWidth,graphics->backBufferHeight,static_cast<const void*>(ref),
					static_cast<void*>(scene),static_cast<void*>(RE::Main::WorldRootCamera()),state.useJitter,
					graphics->cameraDataCache.size(),projection[0],projection[5],projection[10],projection[15],
					inverseFP[0],inverseFP[5],inverseFP[10],inverseFP[15]);
			}
		}
		void SafeScreenDiagnostics(RE::BSGeometry* screen,RE::NiCamera* scene)
		{
			__try {ScreenDiagnostics(screen,scene);}
			__except(EXCEPTION_EXECUTE_HANDLER) {}
		}
		bool SafeReadMesh(RE::BSGeometry* screen, MeshData* out)
		{
			__try { return ReadMesh(screen,out); }
			__except(EXCEPTION_EXECUTE_HANDLER) { return false; }
		}
	}

	bool ProjectObject(RE::NiAVObject* a_obj, float& a_x, float& a_y)
	{
		auto* cam = a_obj ? SceneCamera(a_obj) : nullptr;
		Screen2D p{};
		if (!cam || !Project(cam, a_obj->world.translate, p)) {
			return false;
		}
		a_x = p.x;
		a_y = p.y;
		return true;
	}

	bool Is3DMenu(const std::string& a_menu)
	{
		return a_menu == "PipboyMenu" || a_menu == "TerminalMenu";
	}

	bool Map(const std::string& a_menu, float a_fingerX, float a_fingerY, float a_clientW, float a_clientH, float& a_menuX,
		float& a_menuY, bool a_log)
	{
		const auto& cfg = Config::Get();
		if (a_clientW <= 0 || a_clientH <= 0 || !Is3DMenu(a_menu)) {
			return false;
		}
		const bool pipboy = a_menu == "PipboyMenu";
		const auto& tune = pipboy ? cfg.pipboy : cfg.terminal;
		RE::NiAVObject* root = nullptr;
		if (pipboy) {
			auto* player = RE::PlayerCharacter::GetSingleton();
			root = player ? player->Get3D(true) : nullptr;
		} else {
			root = TerminalRoot(a_log);
		}
		// Search the exact screen name across the entire tree before accepting a loose match.
		auto* exact = FindNamed(root, "Screen:0");
		auto* screen = exact && exact->IsGeometry() ? exact->IsGeometry() : FindScreen(root);
		auto* cam = screen ? SceneCamera(screen) : nullptr;
		if(screen && !pipboy && !cam) cam=RE::Main::WorldRootCamera();
		View  fpView{};
		const bool useView = pipboy && screen && FirstPersonView(root, fpView, a_log);
		auto project = [&](const RE::NiPoint3& a_pt, Screen2D& a_out) {
			return useView ? ProjectView(fpView, a_pt, a_out) : Project(cam, a_pt, a_out);
		};
		if (!screen || (!cam && !useView)) {
			if (a_log) {
				REX::INFO("screen map ({}): screen mesh {} camera {}", a_menu, screen ? "found" : "NOT found",
					cam ? "found" : "NOT found");
			}
			return false;
		}

		if(a_log && cfg.screenDiagnostics) SafeScreenDiagnostics(screen,cam);
		const auto& world = screen->world;
		MeshData mesh{};
		if (SafeReadMesh(screen,&mesh)) {
			View depthView=fpView;
			bool haveDepth=useView;
			if(!useView && cam) {
				const int convention=FindConvention(cam);
				if(convention>=0) {
					depthView.eye=cam->world.translate;
					CameraAxes(cam,convention,depthView.dir,depthView.up,depthView.right);
					haveDepth=true;
				}
			}
			if(haveDepth) {
				ScreenProjection::Vertex projected[512]{};
				bool valid=true;
				float minU=1,minV=1,maxU=0,maxV=0;
				for(unsigned i=0;i<mesh.count;++i) {
					const auto& v=mesh.vertices[i];
					const auto p=ToWorld(world,v.local);
					Screen2D q{};
					const float depth=Dot({p.x-depthView.eye.x,p.y-depthView.eye.y,p.z-depthView.eye.z},depthView.dir);
					if(depth<=0 || !project(p,q)) { valid=false;break; }
					projected[i]={{q.x,q.y},{v.u,v.v},depth};
					minU=std::min(minU,v.u);maxU=std::max(maxU,v.u);
					minV=std::min(minV,v.v);maxV=std::max(maxV,v.v);
				}
				// Accept only a mesh that actually spans the screen texture.
				if(valid && maxU-minU>0.8f && maxV-minV>0.8f) {
					const ScreenProjection::Point finger{a_fingerX/a_clientW,a_fingerY/a_clientH};
					for(unsigned i=0;i<mesh.tris;++i) {
						const ScreenProjection::Vertex tri[3]{projected[mesh.indices[3*i]],projected[mesh.indices[3*i+1]],projected[mesh.indices[3*i+2]]};
						float u=0,v=0;
						if(!ScreenProjection::Triangle(tri,finger,u,v)) continue;
						// UVs address the actual render texture. Do not apply old heuristic calibration.
						a_menuX=u*tune.menuW;
						a_menuY=v*tune.menuH;
						if(a_log) REX::INFO("screen map ({}): mesh UV ({:.4f}, {:.4f}) -> ({:.1f}, {:.1f}) {} verts {} tris",a_menu,u,v,a_menuX,a_menuY,mesh.count,mesh.tris);
						return a_menuX>=0 && a_menuX<=tune.menuW && a_menuY>=0 && a_menuY<=tune.menuH;
					}
					if(a_log) REX::INFO("screen map ({}): outside actual screen mesh",a_menu);
					return false;
				}
			}
		}
		if(a_log) REX::INFO("screen map ({}): CPU UV unavailable; using estimated corners",a_menu);
		const auto& bound = screen->modelBound;
		const float r = bound.fRadius > 0 ? bound.fRadius : 1.0f;
		const RE::NiPoint3 centre = ToWorld(world, bound.center);

		Screen2D c{}, a[3]{};
		if (!project(centre, c)) {
			return false;
		}
		const RE::NiPoint3 axes[3]{ { r, 0, 0 }, { 0, r, 0 }, { 0, 0, r } };
		float len[3]{};
		for (int i = 0; i < 3; ++i) {
			Screen2D p{};
			if (!project(ToWorld(world, bound.center + axes[i]), p)) {
				return false;
			}
			a[i] = { p.x - c.x, p.y - c.y };
			len[i] = std::hypot(a[i].x, a[i].y);
		}
		// the axis pointing at the camera barely moves on screen
		int normal = 0;
		for (int i = 1; i < 3; ++i) {
			if (len[i] < len[normal]) {
				normal = i;
			}
		}
		int u = (normal + 1) % 3, v = (normal + 2) % 3;
		if (std::abs(a[v].x) > std::abs(a[u].x)) {
			std::swap(u, v);  // u is the more horizontal one
		}
		Screen2D au = a[u], av = a[v];
		if (au.x < 0) {
			au = { -au.x, -au.y };  // u points right
		}
		if (av.y < 0) {
			av = { -av.x, -av.y };  // v points down
		}

		// The bounding sphere radius is half the screen's diagonal (roughly); the menu is 876x700.
		const float w = tune.menuW, h = tune.menuH;
		const float diag = std::hypot(w, h);
		const float halfW = w / diag, halfH = h / diag;  // in units of r
		// Project estimated corners and invert the full perspective transform.
		// Actual geometry/UV bounds are a future refinement.
		const auto lu = Scale(axes[u], halfW * (a[u].x < 0 ? -1.0f : 1.0f));
		const auto lv = Scale(axes[v], halfH * (a[v].y < 0 ? -1.0f : 1.0f));
		ScreenProjection::Point q[4]{};
		const float signs[4][2]{{-1,-1},{1,-1},{1,1},{-1,1}};
		for (int i=0; i<4; ++i) {
			Screen2D p{};
			if (!project(ToWorld(world, bound.center + Scale(lu, signs[i][0]) + Scale(lv, signs[i][1])), p)) {
				return false;
			}
			q[i] = {p.x,p.y};
		}
		float pu=0, pv=0;
		if (!ScreenProjection::Inverse(q, {a_fingerX/a_clientW,a_fingerY/a_clientH}, pu,pv)) {
			return false;
		}
		const float s=2*pu-1, t=2*pv-1;

		a_menuX = (0.5f + 0.5f * s * tune.scaleX) * w + tune.offsetX;
		a_menuY = (0.5f + 0.5f * t * tune.scaleY) * h + tune.offsetY;

		if (a_log) {
			REX::INFO("screen map ({}): '{}' r {:.2f} centre on screen ({:.4f}, {:.4f}) axis lengths ({:.4f}, {:.4f}, {:.4f}) "
					  "normal {} u {} v {} | finger ({:.4f}, {:.4f}) -> s {:.3f} t {:.3f} -> menu ({:.0f}, {:.0f}) fov {} ({})",
				a_menu, screen->GetName().c_str(), r, c.x, c.y, len[0], len[1], len[2], normal, u, v,
				a_fingerX / a_clientW, a_fingerY / a_clientH, s, t, a_menuX, a_menuY,
				FirstPersonFOV(),
				useView ? "first-person view" : "scene camera");
		}
		return a_menuX >= 0 && a_menuX <= w && a_menuY >= 0 && a_menuY <= h;
	}
}
