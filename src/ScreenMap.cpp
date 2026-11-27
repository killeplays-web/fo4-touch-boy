#include "Hooks.h"

#include "Config.h"

#include <RE/B/BSSceneGraph.h>
#include <RE/B/BSGeometry.h>

#include <cctype>
#include <cmath>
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
// FOV changes, arm sway and power armor need nothing special: the game's own projection is used.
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
			if (!a_cam->WorldPtToScreenPt3(a_pt, x, y, z, 1e-5f) || z < 0) {
				return false;
			}
			a_out = { x, 1.0f - y };  // port is bottom-up; the finger is top-down
			return true;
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
		auto* screen = FindScreen(root);
		auto* cam = screen ? SceneCamera(screen) : nullptr;
		if (!screen || !cam) {
			if (a_log) {
				REX::INFO("screen map ({}): screen mesh {} camera {}", a_menu, screen ? "found" : "NOT found",
					cam ? "found" : "NOT found");
			}
			return false;
		}

		const auto& world = screen->world;
		const auto& bound = screen->modelBound;
		const float r = bound.fRadius > 0 ? bound.fRadius : 1.0f;
		const RE::NiPoint3 centre = world * bound.center;

		Screen2D c{}, a[3]{};
		if (!Project(cam, centre, c)) {
			return false;
		}
		const RE::NiPoint3 axes[3]{ { r, 0, 0 }, { 0, r, 0 }, { 0, 0, r } };
		float len[3]{};
		for (int i = 0; i < 3; ++i) {
			Screen2D p{};
			if (!Project(cam, world * (bound.center + axes[i]), p)) {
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
		const Screen2D eu{ au.x * halfW, au.y * halfW };
		const Screen2D ev{ av.x * halfH, av.y * halfH };

		const float fx = a_fingerX / a_clientW - c.x;
		const float fy = a_fingerY / a_clientH - c.y;
		const float det = eu.x * ev.y - ev.x * eu.y;
		if (std::abs(det) < 1e-9f) {
			return false;
		}
		const float s = (fx * ev.y - ev.x * fy) / det;  // -1 left .. 1 right
		const float t = (eu.x * fy - fx * eu.y) / det;  // -1 top .. 1 bottom

		a_menuX = (0.5f + 0.5f * s * tune.scaleX) * w + tune.offsetX;
		a_menuY = (0.5f + 0.5f * t * tune.scaleY) * h + tune.offsetY;

		if (a_log) {
			REX::INFO("screen map ({}): '{}' r {:.2f} centre on screen ({:.4f}, {:.4f}) axis lengths ({:.4f}, {:.4f}, {:.4f}) "
					  "normal {} u {} v {} | finger ({:.4f}, {:.4f}) -> s {:.3f} t {:.3f} -> menu ({:.0f}, {:.0f}) fov {}",
				a_menu, screen->GetName().c_str(), r, c.x, c.y, len[0], len[1], len[2], normal, u, v,
				a_fingerX / a_clientW, a_fingerY / a_clientH, s, t, a_menuX, a_menuY,
				RE::PlayerCamera::GetSingleton() ? RE::PlayerCamera::GetSingleton()->firstPersonFOV : 0.0f);
		}
		return s > -1.6f && s < 1.6f && t > -1.6f && t < 1.6f;  // well outside the screen: not a tap on it
	}
}
