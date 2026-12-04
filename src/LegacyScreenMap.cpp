#include "Hooks.h"

#include "Config.h"
#include "ScreenProjection.h"
#include "MeshPicking.h"
#include <RE/B/BSTriShape.h>
#include <RE/B/BSShaderProperty.h>
#include <RE/N/NiProperty.h>
#include <RE/RTTI.h>
#include <array>
#include <vector>
#include <cstddef>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define NOGDI
#include <Windows.h>

#include <RE/B/BSSceneGraph.h>
#include <RE/B/BSGeometry.h>
#include <RE/I/Interface3D.h>
#include <RE/L/LockpickingMenu.h>
#include <algorithm>

#include <cctype>
#include <cmath>
#include <numbers>
#include <string>

// Explicit opt-in legacy fallback only. NativeScreenMap is preferred.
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
namespace LegacyScreenMap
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

        // The pinned CommonLibF4 definitions describe the renderer's static
        // triangle buffers, including whether CPU data is still valid. Never
        // map a GPU resource, follow an unbounded pointer or read an active
        // streaming buffer. ReadProcessMemory safely fails on inaccessible pages.
        bool CopyBytes(const void* src,void* dst,std::size_t n)
        {
            SIZE_T got=0;
            return src && dst && n && ::ReadProcessMemory(::GetCurrentProcess(),src,dst,n,&got) && got==n;
        }
        struct BufferInfo {
            void* data{};
            std::uint32_t size{},maxSize{},offset{},requests{};
            bool invalid{},pending{};
            bool operator==(const BufferInfo&) const = default;
        };
        bool BufferState(const RE::BSGraphics::Buffer* b,BufferInfo& o)
        {
            // offsetof comes from the exact pinned headers, not magic addresses.
            if(!b) return false;
            const auto* p=reinterpret_cast<const std::uint8_t*>(b);
            return CopyBytes(p+offsetof(RE::BSGraphics::Buffer,data),&o.data,sizeof(o.data)) &&
                CopyBytes(p+offsetof(RE::BSGraphics::Buffer,dataSize),&o.size,sizeof(o.size)) &&
                CopyBytes(p+offsetof(RE::BSGraphics::Buffer,maxDataSize),&o.maxSize,sizeof(o.maxSize)) &&
                CopyBytes(p+offsetof(RE::BSGraphics::Buffer,dataOffset),&o.offset,sizeof(o.offset)) &&
                CopyBytes(p+offsetof(RE::BSGraphics::Buffer,pendingRequests),&o.requests,sizeof(o.requests)) &&
                CopyBytes(p+offsetof(RE::BSGraphics::Buffer,invalidCpuData),&o.invalid,sizeof(o.invalid)) &&
                CopyBytes(p+offsetof(RE::BSGraphics::Buffer,pendingCopy),&o.pending,sizeof(o.pending)) &&
                o.data && !o.invalid && !o.pending && !o.requests && !o.offset &&
                o.size && o.size<=o.maxSize;
        }
        bool ShaderScreen(RE::BSGeometry* g)
        {
            for(auto& p:g->properties) {
                if(!p) continue;
                auto* shader=RE::fallout_cast<RE::BSShaderProperty*>(p.get());
                if(shader && shader->flags.any(RE::BSShaderProperty::EShaderPropertyFlag::kPipboyScreen)) return true;
            }
            return false;
        }
        struct Selection { RE::BSTriShape* mesh{};int score=0;bool ambiguous=false;unsigned visited=0; };
        void FindMesh(RE::NiAVObject* obj,Selection& s,unsigned depth=0)
        {
            if(!obj||depth>48||++s.visited>4096) return;
            if(auto* g=obj->IsGeometry();g && !g->GetAppCulled()) {
                // Dynamic/skinned shapes are not supported by this CPU path.
                auto* tri=obj->IsTriShape();
                if(!tri||!tri->GetRTTI()||std::string_view(tri->GetRTTI()->GetName())!="BSTriShape") return;
                const std::string name=obj->GetName().c_str();
                const bool flagged=ShaderScreen(g);
                const int score=flagged?(name=="Screen:0"?4:3):name=="Screen:0"?2:IsScreenName(name)?1:0;
                if(score>s.score) {s.mesh=tri;s.score=score;s.ambiguous=false;}
                else if(score && score==s.score && s.mesh!=tri) s.ambiguous=true;
            }
            if(auto* node=obj->IsNode()) for(auto& child:node->children) FindMesh(child.get(),s,depth+1);
        }
        struct MeshSnapshot {
            bool tried=false,available=false;
            RE::NiAVObject* root{};
            View view{};
            std::vector<std::uint8_t> raw;
            std::vector<MeshPicking::Vertex> vertices;
            std::vector<std::uint16_t> indices;
        };
        thread_local MeshSnapshot g_mesh;
        bool Snapshot(RE::NiAVObject* root,bool log)
        {
            g_mesh.tried=true;g_mesh.available=false;g_mesh.root=root;
            g_mesh.vertices.clear();g_mesh.indices.clear();
            if(!root||!FirstPersonView(root,g_mesh.view,log)) return false;
            const auto& view=g_mesh.view;
            if(!std::isfinite(view.l)||!std::isfinite(view.r)||!std::isfinite(view.t)||!std::isfinite(view.b)||
                view.r<=view.l||view.t<=view.b) return false;
            Selection sel{};FindMesh(root,sel);
            auto* tri=sel.mesh;
            if(!tri||sel.ambiguous||sel.visited>4096) {
                if(log) REX::INFO("mesh picker unavailable: screen selection absent or ambiguous");
                return false;
            }
            auto fail=[&](const char* why){if(log) REX::INFO("mesh picker unavailable: '{}' {}",tri->GetName().c_str(),why);return false;};
            if(tri->skinInstance||tri->vertexDesc.HasFlag(RE::BSGraphics::Vertex::VF_SKINNED) ||
                !tri->numVertices||tri->numVertices>8192||!tri->numTriangles||tri->numTriangles>16384)
                return fail("unsupported shape");
            RE::BSGraphics::TriShape rd{};
            const auto* renderer=tri->rendererData;
            if(!CopyBytes(renderer,&rd,sizeof(rd))||rd.vertexDesc.desc!=tri->vertexDesc.desc)
                return fail("renderer descriptor mismatch");
            auto desc=rd.vertexDesc;
            if(!desc.HasFlag(RE::BSGraphics::Vertex::VF_VERTEX)||!desc.HasFlag(RE::BSGraphics::Vertex::VF_UV))
                return fail("no position/UV0");
            const auto stride=desc.GetSize();
            const auto uv=desc.GetAttributeOffset(RE::BSGraphics::Vertex::VA_TEXCOORD0);
            const auto count=tri->numVertices;
            const auto indexCount=std::size_t(tri->numTriangles)*3;
            const auto bytes=std::size_t(stride)*count;
            const auto indexBytes=indexCount*sizeof(std::uint16_t);
            BufferInfo vb{},ib{},vbAfter{},ibAfter{};
            if(!stride||stride>64||!BufferState(rd.vertexBuffer,vb)||!BufferState(rd.indexBuffer,ib)||
                vb.size<bytes||ib.size<indexBytes) return fail("CPU data unavailable or streaming");
            auto& raw=g_mesh.raw;raw.resize(bytes);
            g_mesh.indices.resize(indexCount);
            if(!CopyBytes(vb.data,raw.data(),bytes)||!CopyBytes(ib.data,g_mesh.indices.data(),indexBytes)||
                !BufferState(rd.vertexBuffer,vbAfter)||!BufferState(rd.indexBuffer,ibAfter)||!(vb==vbAfter)||!(ib==ibAfter)||
                renderer!=tri->rendererData||count!=tri->numVertices||indexCount!=std::size_t(tri->numTriangles)*3)
                return fail("buffer changed during snapshot");
            if(!MeshPicking::Decode(raw.data(),raw.size(),stride,uv,desc.HasFlag(RE::BSGraphics::Vertex::VF_FULLPREC),count,g_mesh.vertices))
                return fail("unsupported vertex layout");
            for(auto i:g_mesh.indices) if(i>=count) return fail("invalid index");
            const auto& bound=tri->modelBound;
            if(!std::isfinite(bound.fRadius)||bound.fRadius<=0) return fail("invalid bound");
            const auto world=tri->world;
            for(auto& v:g_mesh.vertices) {
                RE::NiPoint3 local{v.p.x,v.p.y,v.p.z};
                // An independent consistency check catches wrong position formats.
                if((local-bound.center).SqrLength()>std::pow(bound.fRadius*1.10f+.05f,2.f))
                    return fail("decoded vertex outside model bound");
                const auto p=ToWorld(world,local);
                v.p={p.x,p.y,p.z};
                if(!MeshPicking::Finite(v.p)) return fail("nonfinite world vertex");
            }
            g_mesh.available=true;
            if(log) REX::INFO("mesh picker: '{}' score={} vertices={} triangles={} stride={} uvOffset={} fullPrecision={} fov={}",
                tri->GetName().c_str(),sel.score,count,tri->numTriangles,stride,uv,desc.HasFlag(RE::BSGraphics::Vertex::VF_FULLPREC),FirstPersonFOV());
            return true;
        }
    }

    namespace {
        struct LockTree {RE::NiAVObject* pin{};RE::NiAVObject* body{};RE::NiAVObject* namedPin{};RE::NiAVObject* namedBody{};unsigned visited{};bool capped{},ambiguous{};};
        void FindLockNodes(RE::NiAVObject* obj,const void* pin,const void* body,LockTree& q,bool log,unsigned depth=0) {
            if(!obj) return;
            if(depth>32||++q.visited>512) {q.capped=true;return;}
            if(static_cast<const void*>(obj)==pin) q.pin=obj;
            if(static_cast<const void*>(obj)==body) q.body=obj;
            // Exact live hierarchy observed in the RC.12 Deck log.
            // Avoid a loose substring match (frame/shadow/screwdriver).
            if(obj->IsGeometry() && obj->parent) {
                const std::string_view name=obj->GetName().c_str(), parent=obj->parent->GetName().c_str();
                if(name=="bobbypin:0" && parent=="BobbyPin") {
                    if(q.namedPin && q.namedPin!=obj) q.ambiguous=true;
                    q.namedPin=obj;
                }
                if(name=="lock:0" && parent=="Lock") {
                    if(q.namedBody && q.namedBody!=obj) q.ambiguous=true;
                    q.namedBody=obj;
                }
            }
            if(log&&q.visited<=48) REX::INFO("lock mesh node {} '{}' geom={} pinIdentity={} lockIdentity={}",depth,obj->GetName().c_str(),obj->IsGeometry()!=nullptr,obj==q.pin,obj==q.body);
            if(auto* n=obj->IsNode()) for(auto& child:n->children) {
                FindLockNodes(child.get(),pin,body,q,log,depth+1);if(q.capped) break;
            }
        }
        bool Descendant(RE::NiAVObject* obj,RE::NiAVObject* root) {
            for(unsigned i=0;obj&&i<48;++i,obj=obj->parent) if(obj==root) return true;
            return false;
        }
        struct LockProjection {
            RE::NiCamera* cam{};MeshPicking::Point2 finger{};float w{},h{};
            unsigned nodes{},vertices{},triangles{};bool failed{},any{};
            float distance2=std::numeric_limits<float>::infinity();
        };
        bool LockShape(RE::BSTriShape* tri,LockProjection& q) {
            if(!tri||!tri->GetRTTI()||std::string_view(tri->GetRTTI()->GetName())!="BSTriShape"||
                tri->skinInstance||tri->vertexDesc.HasFlag(RE::BSGraphics::Vertex::VF_SKINNED)) return false;
            const auto count=tri->numVertices;
            const auto faces=tri->numTriangles;
            if(!count||!faces||count>8192||faces>16384||q.vertices+count>12000||q.triangles+faces>20000) return false;
            const auto* renderer=tri->rendererData;
            RE::BSGraphics::TriShape rd{};
            if(!CopyBytes(renderer,&rd,sizeof(rd))||rd.vertexDesc.desc!=tri->vertexDesc.desc) return false;
            auto desc=rd.vertexDesc;
            const bool full=desc.HasFlag(RE::BSGraphics::Vertex::VF_FULLPREC);
            const auto stride=desc.GetSize();
            if(!desc.HasFlag(RE::BSGraphics::Vertex::VF_VERTEX)||stride<(full?12:6)||stride>64) return false;
            const std::size_t bytes=std::size_t(stride)*count,indexCount=std::size_t(faces)*3,indexBytes=indexCount*sizeof(std::uint16_t);
            BufferInfo vb{},ib{},va{},ia{};
            if(!BufferState(rd.vertexBuffer,vb)||!BufferState(rd.indexBuffer,ib)||vb.size<bytes||ib.size<indexBytes) return false;
            std::vector<std::uint8_t> raw(bytes);
            std::vector<std::uint16_t> indices(indexCount);
            if(!CopyBytes(vb.data,raw.data(),bytes)||!CopyBytes(ib.data,indices.data(),indexBytes)||
                !BufferState(rd.vertexBuffer,va)||!BufferState(rd.indexBuffer,ia)||!(vb==va)||!(ib==ia)||
                renderer!=tri->rendererData||count!=tri->numVertices||faces!=tri->numTriangles) return false;
            const auto bound=tri->modelBound;
            if(!std::isfinite(bound.fRadius)||bound.fRadius<=0) return false;
            std::vector<MeshPicking::Point2> points(count);
            const auto world=tri->world;
            for(std::size_t n=0;n<count;++n) {
                const auto* src=raw.data()+n*stride;
                RE::NiPoint3 p{};
                if(full) {float xyz[3];std::memcpy(xyz,src,12);p={xyz[0],xyz[1],xyz[2]};}
                else {std::uint16_t xyz[3];std::memcpy(xyz,src,6);p={MeshPicking::Half(xyz[0]),MeshPicking::Half(xyz[1]),MeshPicking::Half(xyz[2])};}
                if(!MeshPicking::Finite({p.x,p.y,p.z})||(p-bound.center).SqrLength()>std::pow(bound.fRadius*1.10f+.05f,2.f)) return false;
                Screen2D s{};
                if(!Project(q.cam,ToWorld(world,p),s)||std::abs(s.x)>8.f||std::abs(s.y)>8.f) return false;
                points[n]={s.x*q.w,s.y*q.h};
            }
            for(auto n:indices) if(n>=count) return false;
            for(std::size_t n=0;n<indices.size();n+=3)
                q.distance2=std::min(q.distance2,MeshPicking::TriangleDistance2(q.finger,points[indices[n]],points[indices[n+1]],points[indices[n+2]]));
            q.vertices+=count;q.triangles+=faces;q.any=true;return true;
        }
        void ProjectLockTree(RE::NiAVObject* obj,RE::NiAVObject* exclude,LockProjection& q,unsigned depth=0) {
            if(!obj||obj==exclude||obj->GetAppCulled()||q.failed) return;
            if(depth>32||++q.nodes>256) {q.failed=true;return;}
            if(obj->IsGeometry()&&!LockShape(obj->IsTriShape(),q)) {q.failed=true;return;}
            if(auto* n=obj->IsNode()) for(auto& child:n->children) {
                ProjectLockTree(child.get(),exclude,q,depth+1);if(q.failed) break;
            }
        }
    }
    // Opaque model fields are compared only, never cast/dereferenced.
    // 0 unavailable, 1 miss, 2 pin, 3 cylinder.
    int LockMeshPick(RE::LockpickingMenu* menu,float x,float y,float w,float h,bool pinOwned,bool lockOwned,float& cx,float& cy,bool log) {
        if(!menu||!menu->lockRoot||w<=0||h<=0||!std::isfinite(x)||!std::isfinite(y)) return 0;
        auto* main=RE::Main::GetSingleton();
        if(!main||main->threadID!=::GetCurrentThreadId()) return 0;
        auto* root=menu->lockRoot.get();
        auto* cam=SceneCamera(root);
        if(!cam) {
            // Renderer names are candidates only, not proof of ownership.
            // Inspect all known attachment roots; don't borrow the world camera.
            // Native lock setup (0x106bbdc -> 0x1a87760) creates LockpickingMenu3D,
            // then attaches lockRoot via 0xa3a990 (renderer +0x80).
            const char* names[]{"LockpickingMenu3D",menu->customRendererName.c_str(),"LockpickingMenu","Lockpicking","Lockpick","LockPicking"};
            for(const auto* name:names) {
                if(!name||!*name) continue;
                auto* r=RE::Interface3D::Renderer::GetByName(RE::BSFixedString{name});
                const bool owns=r && ((r->screenAttachedElementRoot&&Descendant(root,r->screenAttachedElementRoot.get()))||
                    (r->worldAttachedElementRoot&&Descendant(root,r->worldAttachedElementRoot.get()))||
                    (r->offscreenElement&&Descendant(root,r->offscreenElement.get())));
                if(log) REX::INFO("lock camera candidate '{}' renderer={} enabled={} ownsRoot={} nativeCamera={}",name,r!=nullptr,r&&r->enabled,owns,r&&r->nativeAspect.get());
                if(owns&&r->enabled&&r->nativeAspect) {cam=r->nativeAspect.get();break;}
            }
        }
        LockTree q{};FindLockNodes(root,menu->pickModel,menu->lockModel,q,log);
        if(!q.ambiguous) {
            if(!q.pin) q.pin=q.namedPin;
            if(!q.body) q.body=q.namedBody;
        }
        if(!cam||q.capped||q.ambiguous||!q.pin||!q.body||q.pin==q.body||Descendant(q.body,q.pin)) {
            if(log) REX::INFO("lock mesh fallback: camera={} pinFound={} lockFound={} visited={} capped={} ambiguous={}",cam!=nullptr,q.pin!=nullptr,q.body!=nullptr,q.visited,q.capped,q.ambiguous);
            return 0;
        }
        Screen2D pivot{};
        if(Project(cam,q.body->parent?q.body->parent->world.translate:q.body->world.translate,pivot)&&pivot.x>.05f&&pivot.x<.95f&&pivot.y>.05f&&pivot.y<.95f) {cx=pivot.x*w;cy=pivot.y*h;}
        LockProjection pin{cam,{x,y},w,h},body{cam,{x,y},w,h};
        ProjectLockTree(q.pin,nullptr,pin);ProjectLockTree(q.body,q.pin,body);
        if(pin.failed||body.failed||!pin.any||!body.any) {
            if(log) REX::INFO("lock mesh fallback: pin geometry={} body geometry={} pin failed={} body failed={}",pin.any,body.any,pin.failed,body.failed);
            return 0;
        }
        const int result=MeshPicking::LockSurface(pin.distance2,body.distance2,std::clamp(h*.065f,20.f,90.f),pinOwned,lockOwned);
        if(log) REX::INFO("lock mesh: pin distance={:.1f}px cylinder distance={:.1f}px vertices={} result={} pivot=({:.1f},{:.1f})",std::sqrt(pin.distance2),std::sqrt(body.distance2),pin.vertices+body.vertices,result,cx,cy);
        return result;
    }
    void BeginFrame() { g_mesh.tried=false;g_mesh.available=false;g_mesh.root=nullptr; }
    void ReleaseScratch() {g_mesh=MeshSnapshot{};}
    // 0 unavailable, 1 genuine mesh miss, 2 hit. A genuine miss must not
    // turn into an approximate rectangle hit.
    int MeshMap(float fx,float fy,float cw,float ch,float& x,float& y,bool log)
    {
        auto* player=RE::PlayerCharacter::GetSingleton();
        auto* root=player?player->Get3D(true):nullptr;
        if(!g_mesh.tried||root!=g_mesh.root) Snapshot(root,log);
        if(!g_mesh.available) return 0;
        const auto& v=g_mesh.view;
        const float a=v.l+(v.r-v.l)*fx/cw;
        const float b=v.t-(v.t-v.b)*fy/ch;
        const auto direction=v.dir+v.right*a+v.up*b;
        MeshPicking::Vec eye{v.eye.x,v.eye.y,v.eye.z},dir{direction.x,direction.y,direction.z};
        MeshPicking::Hit hit{};
        bool found=false;
        for(std::size_t i=0;i<g_mesh.indices.size();i+=3)
            if(MeshPicking::Triangle(eye,dir,g_mesh.vertices[g_mesh.indices[i]],g_mesh.vertices[g_mesh.indices[i+1]],
                g_mesh.vertices[g_mesh.indices[i+2]],hit)) found=true;
        if(!found) {if(log) REX::INFO("mesh picker miss at ({},{})",fx,fy);return 1;}
        const auto& tune=Config::Get().pipboy;
        x=hit.u*tune.menuW;y=hit.v*tune.menuH;
        if(log) REX::INFO("mesh picker hit at ({},{}) UV ({:.5f},{:.5f}) -> ({:.1f},{:.1f})",fx,fy,hit.u,hit.v,x,y);
        return 2;
    }

	bool Map(const std::string& a_menu, float a_fingerX, float a_fingerY, float a_clientW, float a_clientH, float& a_menuX,
		float& a_menuY, bool a_log)
	{
		const auto& cfg = Config::Get();
		if (a_clientW <= 0 || a_clientH <= 0 || !ScreenMap::Is3DMenu(a_menu)) {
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

		if(a_log) REX::INFO("live screen projection ({}): estimated mesh corners",a_menu);
		const auto& world = screen->world;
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
		if (!ScreenProjection::Inverse(q, {a_fingerX/a_clientW,a_fingerY/a_clientH}, pu,pv) || pu<0 || pu>1 || pv<0 || pv>1) {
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
