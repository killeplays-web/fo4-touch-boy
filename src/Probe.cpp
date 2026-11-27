#include "Hooks.h"

#include "Config.h"

#include <algorithm>
#include <cctype>
#include <string>

// Pip-Boy probe (diagnostics for the 3D Pip-Boy tap mapping).
//
// The Pip-Boy menu is drawn on the wrist model's screen, so mapping a finger to a Pip-Boy position means
// projecting that screen mesh with the live camera. Node names and whether the mesh is skinned are not
// known yet, so on Pip-Boy taps this logs:
//   - the camera FOVs and viewport,
//   - on the first tap: the first-person node tree (names, types, world positions), limited,
//   - on every tap: nodes whose name mentions the Pip-Boy or a screen, with their projected screen position,
//     next to where the finger was. Tapping the four corners of the Pip-Boy screen gives the mapping data.
namespace Probe
{
	namespace
	{
		int g_lines = 0;
		constexpr int kMaxLines = 900;

		bool Interesting(std::string a_name)
		{
			std::transform(a_name.begin(), a_name.end(), a_name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return a_name.find("pip") != std::string::npos || a_name.find("screen") != std::string::npos ||
			       a_name.find("display") != std::string::npos;
		}

		const char* Kind(RE::NiAVObject* a_obj)
		{
			if (a_obj->IsNode()) {
				return "node";
			}
			if (a_obj->IsSubIndexTriShape()) {
				return "subindex-trishape";
			}
			if (a_obj->IsDynamicTriShape()) {
				return "dynamic-trishape";
			}
			if (a_obj->IsTriShape()) {
				return "trishape";
			}
			if (a_obj->IsGeometry()) {
				return "geometry";
			}
			return "object";
		}

		void Project(const RE::NiPoint3& a_pt, float& a_x, float& a_y, float& a_z)
		{
			a_x = a_y = a_z = -1;
			if (auto* cam = RE::Main::WorldRootCamera()) {
				cam->WorldPtToScreenPt3(a_pt, a_x, a_y, a_z, 1e-5f);
			}
		}

		void Line(int a_depth, RE::NiAVObject* a_obj, bool a_project)
		{
			if (g_lines >= kMaxLines) {
				return;
			}
			++g_lines;
			const auto& t = a_obj->world.translate;
			if (a_project) {
				float x, y, z;
				Project(t, x, y, z);
				REX::INFO("probe: {:>{}}{} [{}] world ({:.2f}, {:.2f}, {:.2f}) scale {:.3f} -> screen ({:.4f}, {:.4f}, {:.4f})",
					"", a_depth * 2, a_obj->GetName().c_str(), Kind(a_obj), t.x, t.y, t.z, a_obj->world.scale, x, y, z);
			} else {
				REX::INFO("probe: {:>{}}{} [{}] world ({:.2f}, {:.2f}, {:.2f})",
					"", a_depth * 2, a_obj->GetName().c_str(), Kind(a_obj), t.x, t.y, t.z);
			}
		}

		// a_all: log every node (first dump, depth-limited); otherwise only Pip-Boy/screen nodes and their subtree
		void Walk(RE::NiAVObject* a_obj, int a_depth, bool a_all, bool a_inside)
		{
			if (!a_obj || a_depth > 48 || g_lines >= kMaxLines) {
				return;
			}
			const bool match = a_inside || Interesting(a_obj->GetName().c_str());
			if ((a_all && a_depth <= 6) || match) {
				Line(a_depth, a_obj, match);
			}
			if (auto* node = a_obj->IsNode()) {
				for (auto& child : node->children) {
					Walk(child.get(), a_depth + 1, a_all, match);
				}
			}
		}
	}

	void OnPipboyTap(float a_fingerX, float a_fingerY, float a_clientW, float a_clientH)
	{
		static int taps = 0;
		if (!Config::Get().logInput || taps >= 12) {
			return;
		}
		++taps;
		REX::INFO("probe: ---- Pip-Boy tap {} at client ({}, {}) = normalized ({:.4f}, {:.4f})", taps, a_fingerX, a_fingerY,
			a_clientW > 0 ? a_fingerX / a_clientW : 0.0f, a_clientH > 0 ? a_fingerY / a_clientH : 0.0f);

		if (auto* pc = RE::PlayerCamera::GetSingleton()) {
			REX::INFO("probe: camera worldFOV {} firstPersonFOV {} fovAdjust {} animatorAdjust {}", pc->worldFOV,
				pc->firstPersonFOV, pc->fovAdjustCurrent, pc->fovAnimatorAdjust);
		}
		if (auto* cam = RE::Main::WorldRootCamera()) {
			const auto& f = cam->viewFrustum;
			REX::INFO("probe: world camera at ({:.2f}, {:.2f}, {:.2f}) frustum l{} r{} t{} b{} n{} f{} port l{} r{} t{} b{}",
				cam->world.translate.x, cam->world.translate.y, cam->world.translate.z, f.left, f.right, f.top, f.bottom,
				f.near, f.far, cam->port.left, cam->port.right, cam->port.top, cam->port.bottom);
		}
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* firstPerson = player ? player->Get3D(true) : nullptr;
		auto* thirdPerson = player ? player->Get3D(false) : nullptr;
		REX::INFO("probe: player 3D first-person {} third-person {}", static_cast<void*>(firstPerson),
			static_cast<void*>(thirdPerson));
		Walk(firstPerson, 0, taps == 1, false);
		if (taps == 1 && thirdPerson && thirdPerson != firstPerson) {
			REX::INFO("probe: (third-person tree, Pip-Boy/screen nodes only)");
			Walk(thirdPerson, 0, false, false);
		}
	}
}
