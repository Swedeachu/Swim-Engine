#include "Game/ManCat/ManCatGame.h"

#include "Game/SandboxContent.h"

#include "Engine/Components/Transform.h"
#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <vector>

// The gadgets as things: a model for each (thrown, fired, and held up while aiming), the
// aim itself (the arm raised along the crosshair, a lob's arc traced to where it lands, the
// reticle locking onto a thug), and the icons on the HUD's gadget strip. All of it is built
// here from primitives at start-up: no art files.
namespace Game::ManCat
{

	namespace
	{

		using Engine::ProceduralMeshes::AppendMesh;
		using Engine::ProceduralMeshes::MeshData;

		constexpr float Pi = 3.14159265f;

		float Smooth(float t)
		{
			t = std::clamp(t, 0.0f, 1.0f);
			return t * t * (3.0f - 2.0f * t);
		}

		// Turns a +Y axis primitive (cylinder, cone, torus) to point down -Z (the model's front).
		const glm::mat3 AlongZ = glm::mat3(glm::rotate(glm::mat4(1.0f), -Pi * 0.5f, glm::vec3(1.0f, 0.0f, 0.0f)));

		glm::mat3 Turn(float degrees, const glm::vec3& axis)
		{
			return glm::mat3(glm::rotate(glm::mat4(1.0f), glm::radians(degrees), axis));
		}

		// A flat outline (star-shaped about the origin, either winding) given depth: front and
		// back fans and the walls round the edge. The outline lies in X (right) and Y (forward,
		// mapped to -Z); the depth is along Y.
		MeshData MakePrism(const std::vector<glm::vec2>& outline, float depth)
		{
			MeshData mesh;
			const auto face = [&](glm::vec3 a, glm::vec3 b, glm::vec3 c, const glm::vec3& n)
			{
				if (glm::dot(glm::cross(b - a, c - a), n) < 0.0f)
				{
					std::swap(b, c);
				}

				const auto ia = mesh.AddVertex({ a.x, a.y, a.z }, { n.x, n.y, n.z }, { 0.5f, 0.5f });
				const auto ib = mesh.AddVertex({ b.x, b.y, b.z }, { n.x, n.y, n.z }, { 0.5f, 0.5f });
				const auto ic = mesh.AddVertex({ c.x, c.y, c.z }, { n.x, n.y, n.z }, { 0.5f, 0.5f });
				mesh.AddTriangle(ia, ib, ic);
			};
			const auto at = [](const glm::vec2& p, float y) { return glm::vec3(p.x, y, -p.y); };
			const float h = depth * 0.5f;
			const std::size_t n = outline.size();

			for (std::size_t i = 0; i < n; ++i)
			{
				const glm::vec2 a = outline[i];
				const glm::vec2 b = outline[(i + 1) % n];
				// The faces bulge a touch at the middle, so the light runs across them.
				face(at(a, h), at(b, h), glm::vec3(0.0f, h * 1.6f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
				face(at(a, -h), at(b, -h), glm::vec3(0.0f, -h * 1.6f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f));
				const glm::vec2 edge = b - a;
				glm::vec3 out = glm::normalize(glm::vec3(edge.y, 0.0f, edge.x));

				if (glm::dot(out, at(a + b, 0.0f)) < 0.0f)
				{
					out = -out;
				}

				face(at(a, h), at(b, h), at(b, -h), out);
				face(at(a, h), at(b, -h), at(a, -h), out);
			}

			return mesh;
		}

		// The caterang: swept wings round a cat's head, two ears standing up off the leading
		// edge. Unit span; flies flat, spinning about its middle.
		MeshData MakeCaterang()
		{
			const std::vector<glm::vec2> outline = { { 1.0f, -0.35f }, { 0.5f, -0.3f }, { 0.25f, -0.22f }, { 0.0f, -0.15f }, { -0.25f, -0.22f },
				{ -0.5f, -0.3f }, { -1.0f, -0.35f }, { -0.6f, 0.12f }, { -0.3f, 0.2f }, { -0.24f, 0.5f }, { -0.1f, 0.26f }, { 0.1f, 0.26f },
				{ 0.24f, 0.5f }, { 0.3f, 0.2f }, { 0.6f, 0.12f } };
			return MakePrism(outline, 0.1f);
		}

		// The claw: a launcher barrel with three hooked prongs splayed off its nose.
		MeshData MakeClaw()
		{
			using namespace Engine::ProceduralMeshes;
			MeshData mesh;
			AppendMesh(mesh, MakeCylinder(0.045f, 0.2f, 14), { 0.0f, 0.0f, 0.0f }, AlongZ);
			AppendMesh(mesh, MakeTorus(0.05f, 0.012f, 16, 6), { 0.0f, 0.0f, 0.08f }, AlongZ);
			AppendMesh(mesh, MakeCone(0.04f, 0.05f, 12), { 0.0f, 0.0f, -0.125f }, AlongZ);

			for (int k = 0; k < 3; ++k)
			{
				const glm::mat3 around = Turn(float(k) * 120.0f, glm::vec3(0.0f, 0.0f, 1.0f));
				// Each prong: out and forward, then hooking back in at the tip.
				AppendMesh(mesh, MakeBox({ 0.011f, 0.011f, 0.06f }), around * glm::vec3(0.0f, 0.055f, -0.16f), around * Turn(-28.0f, glm::vec3(1, 0, 0)));
				AppendMesh(mesh, MakeBox({ 0.01f, 0.01f, 0.03f }), around * glm::vec3(0.0f, 0.07f, -0.225f), around * Turn(40.0f, glm::vec3(1, 0, 0)));
			}

			return mesh;
		}

		// The gel: a spray canister (nozzle forward) and the blob it lays down.
		MeshData MakeGelCanister()
		{
			using namespace Engine::ProceduralMeshes;
			MeshData mesh;
			AppendMesh(mesh, MakeCylinder(0.04f, 0.17f, 16), { 0.0f, 0.0f, 0.0f }, AlongZ);
			AppendMesh(mesh, MakeTorus(0.041f, 0.008f, 16, 6), { 0.0f, 0.0f, 0.03f }, AlongZ);
			AppendMesh(mesh, MakeTorus(0.041f, 0.008f, 16, 6), { 0.0f, 0.0f, -0.05f }, AlongZ);
			AppendMesh(mesh, MakeCone(0.035f, 0.035f, 14), { 0.0f, 0.0f, -0.1f }, AlongZ);
			AppendMesh(mesh, MakeCylinder(0.009f, 0.04f, 8), { 0.0f, 0.0f, -0.13f }, AlongZ);
			AppendMesh(mesh, MakeBox({ 0.012f, 0.03f, 0.02f }), { 0.0f, 0.045f, -0.06f });
			return mesh;
		}

		// The zapper: a stubby pistol, a coil-wrapped barrel and a glowing tip.
		MeshData MakeZapper()
		{
			using namespace Engine::ProceduralMeshes;
			MeshData mesh;
			AppendMesh(mesh, MakeBox({ 0.03f, 0.035f, 0.075f }), { 0.0f, 0.0f, 0.0f });
			AppendMesh(mesh, MakeBox({ 0.022f, 0.055f, 0.028f }), { 0.0f, -0.07f, 0.045f }, Turn(-14.0f, glm::vec3(1, 0, 0)));
			AppendMesh(mesh, MakeCylinder(0.016f, 0.11f, 10), { 0.0f, 0.008f, -0.12f }, AlongZ);

			for (int c = 0; c < 3; ++c)
			{
				AppendMesh(mesh, MakeTorus(0.024f, 0.0065f, 14, 6), { 0.0f, 0.008f, -0.09f - float(c) * 0.03f }, AlongZ);
			}

			AppendMesh(mesh, MakeSphere(0.022f, 10, 6), { 0.0f, 0.008f, -0.185f });
			AppendMesh(mesh, MakeBox({ 0.005f, 0.012f, 0.03f }), { 0.0f, 0.045f, -0.02f });
			return mesh;
		}

		// The ice grenade: a ball banded round the middle, crystals breaking out of it.
		MeshData MakeIceGrenade()
		{
			using namespace Engine::ProceduralMeshes;
			MeshData mesh;
			AppendMesh(mesh, MakeSphere(0.06f, 14, 8), { 0.0f, 0.0f, 0.0f });
			AppendMesh(mesh, MakeTorus(0.062f, 0.01f, 18, 6), { 0.0f, 0.0f, 0.0f });
			AppendMesh(mesh, MakeCylinder(0.014f, 0.025f, 8), { 0.0f, 0.07f, 0.0f });

			const glm::vec3 spikes[] = { { 1.0f, 0.5f, 0.2f }, { -0.8f, 0.4f, -0.5f }, { 0.1f, -0.6f, 0.9f }, { -0.3f, -0.4f, -1.0f }, { 0.7f, -0.8f, -0.3f } };

			for (const glm::vec3& s : spikes)
			{
				const glm::vec3 dir = glm::normalize(s);
				const glm::quat turn(glm::vec3(0.0f, 1.0f, 0.0f), dir);
				AppendMesh(mesh, MakeCone(0.018f, 0.06f, 5), dir * 0.07f, glm::mat3_cast(turn));
			}

			return mesh;
		}

		// --- Icons: drawn as distance fields, white on clear with a dark rim. ---

		float Segment(glm::vec2 p, glm::vec2 a, glm::vec2 b)
		{
			const glm::vec2 pa = p - a;
			const glm::vec2 ba = b - a;
			const float h = std::clamp(glm::dot(pa, ba) / glm::dot(ba, ba), 0.0f, 1.0f);
			return glm::length(pa - ba * h);
		}

		// Signed distance to a closed polygon (negative inside).
		float Polygon(glm::vec2 p, const std::vector<glm::vec2>& v)
		{
			float d = glm::dot(p - v[0], p - v[0]);
			float s = 1.0f;

			for (std::size_t i = 0, j = v.size() - 1; i < v.size(); j = i, ++i)
			{
				const glm::vec2 e = v[j] - v[i];
				const glm::vec2 w = p - v[i];
				const glm::vec2 b = w - e * std::clamp(glm::dot(w, e) / glm::dot(e, e), 0.0f, 1.0f);
				d = std::min(d, glm::dot(b, b));
				const bool c0 = p.y >= v[i].y;
				const bool c1 = p.y < v[j].y;
				const bool c2 = e.x * w.y > e.y * w.x;

				if ((c0 && c1 && c2) || (!c0 && !c1 && !c2))
				{
					s = -s;
				}
			}

			return s * std::sqrt(d);
		}

		float Box(glm::vec2 p, glm::vec2 centre, glm::vec2 half, float round)
		{
			const glm::vec2 q = glm::abs(p - centre) - half + glm::vec2(round);
			return glm::length(glm::max(q, glm::vec2(0.0f))) + std::min(std::max(q.x, q.y), 0.0f) - round;
		}

		// The shape of each gadget's icon, in [-1, 1] (y up).
		float IconShape(int gadget, glm::vec2 p)
		{
			switch (gadget)
			{
			case 1: // Caterang: the same silhouette as the model, eyes cut out.
			{
				static const std::vector<glm::vec2> outline = { { 1.0f, -0.35f }, { 0.5f, -0.3f }, { 0.25f, -0.22f }, { 0.0f, -0.15f },
					{ -0.25f, -0.22f }, { -0.5f, -0.3f }, { -1.0f, -0.35f }, { -0.6f, 0.12f }, { -0.3f, 0.2f }, { -0.24f, 0.5f }, { -0.1f, 0.26f },
					{ 0.1f, 0.26f }, { 0.24f, 0.5f }, { 0.3f, 0.2f }, { 0.6f, 0.12f } };
				const glm::vec2 q = p * 1.1f + glm::vec2(0.0f, 0.05f);
				float d = Polygon(q, outline) / 1.1f;
				const float eyes = std::min(glm::length(q - glm::vec2(-0.1f, 0.06f)), glm::length(q - glm::vec2(0.1f, 0.06f))) - 0.045f;
				return std::max(d, -eyes / 1.1f);
			}
			case 2: // Claw: the barrel and three hooked prongs.
			{
				float d = Segment(p, { 0.0f, -0.85f }, { 0.0f, -0.15f }) - 0.1f;
				d = std::min(d, glm::length(p - glm::vec2(0.0f, -0.05f)) - 0.2f);
				d = std::min(d, std::min(Segment(p, { 0.0f, 0.05f }, { 0.0f, 0.62f }), Segment(p, { 0.0f, 0.62f }, { -0.16f, 0.48f })) - 0.07f);

				for (const float side : { -1.0f, 1.0f })
				{
					d = std::min(d, std::min(Segment(p, { 0.1f * side, 0.0f }, { 0.55f * side, 0.4f }), Segment(p, { 0.55f * side, 0.4f }, { 0.4f * side, 0.66f })) - 0.07f);
				}

				return d;
			}
			case 3: // Gel: the canister, a nozzle, and spray in the air.
			{
				float d = Box(p, { -0.15f, -0.2f }, { 0.32f, 0.55f }, 0.1f);
				d = std::max(d, -Box(p, { -0.15f, -0.18f }, { 0.4f, 0.045f }, 0.0f));
				d = std::min(d, Box(p, { -0.15f, 0.43f }, { 0.13f, 0.1f }, 0.03f));
				d = std::min(d, glm::length(p - glm::vec2(0.32f, 0.62f)) - 0.08f);
				d = std::min(d, glm::length(p - glm::vec2(0.55f, 0.48f)) - 0.065f);
				d = std::min(d, glm::length(p - glm::vec2(0.52f, 0.8f)) - 0.055f);
				return d;
			}
			case 4: // Zapper: a lightning bolt.
			{
				static const std::vector<glm::vec2> bolt = { { 0.18f, 0.92f }, { -0.46f, 0.02f }, { -0.04f, 0.02f }, { -0.22f, -0.92f }, { 0.46f, 0.1f },
					{ 0.04f, 0.1f } };
				return Polygon(p, bolt);
			}
			default: // Ice: a six-armed crystal.
			{
				float d = 10.0f;

				for (int k = 0; k < 3; ++k)
				{
					const float a = float(k) * Pi / 3.0f + Pi * 0.5f;
					const glm::vec2 dir(std::cos(a), std::sin(a));
					d = std::min(d, Segment(p, -dir * 0.82f, dir * 0.82f) - 0.075f);

					for (const float end : { -1.0f, 1.0f })
					{
						const glm::vec2 base = dir * 0.5f * end;
						const glm::vec2 side(-dir.y, dir.x);
						d = std::min(d, Segment(p, base, base + (dir * end + side) * 0.2f) - 0.055f);
						d = std::min(d, Segment(p, base, base + (dir * end - side) * 0.2f) - 0.055f);
					}
				}

				return d;
			}
			}
		}

		std::vector<std::uint8_t> IconPixels(int gadget, int size)
		{
			std::vector<std::uint8_t> pixels(std::size_t(size * size * 4), 0);
			const float texel = 2.0f / float(size);

			for (int y = 0; y < size; ++y)
			{
				for (int x = 0; x < size; ++x)
				{
					// 4x supersampled for clean edges.
					float fill = 0.0f;
					float rim = 0.0f;

					for (int s = 0; s < 4; ++s)
					{
						const glm::vec2 p((float(x) + 0.25f + 0.5f * float(s % 2)) * texel - 1.0f, 1.0f - (float(y) + 0.25f + 0.5f * float(s / 2)) * texel);
						const float d = IconShape(gadget, p * 1.12f) / 1.12f;
						fill += std::clamp(0.5f - d / texel, 0.0f, 1.0f) * 0.25f;
						rim += std::clamp(0.5f - (d - texel * 2.5f) / texel, 0.0f, 1.0f) * 0.25f;
					}

					// Premultiplied: white glyph, a soft dark rim round it.
					const float alpha = std::max(fill, rim * 0.55f);
					std::uint8_t* out = &pixels[std::size_t((y * size + x) * 4)];
					out[0] = out[1] = out[2] = std::uint8_t(std::clamp(fill, 0.0f, 1.0f) * 255.0f + 0.5f);
					out[3] = std::uint8_t(std::clamp(alpha, 0.0f, 1.0f) * 255.0f + 0.5f);
				}
			}

			return pixels;
		}

		const char* IconName(int gadget)
		{
			static const char* names[] = { "", "ManCat/IconCaterang", "ManCat/IconClaw", "ManCat/IconGel", "ManCat/IconZapper", "ManCat/IconIce" };
			return names[std::clamp(gadget, 0, 5)];
		}

	} // namespace

	void ManCatGame::EnsureGadgetArt()
	{
		auto* render = GetRenderServices();

		if (!render || !render->HasRenderer() || gadgetArtReady)
		{
			return;
		}

		gadgetArtReady = true;
		const std::function<MeshData()> builders[] = { nullptr, MakeCaterang, MakeClaw, MakeGelCanister, MakeZapper, MakeIceGrenade };
		const char* names[] = { "", "ManCat.Caterang", "ManCat.ClawGadget", "ManCat.GelCanister", "ManCat.Zapper", "ManCat.IceGrenade" };

		for (int g = 1; g <= 5; ++g)
		{
			gadgetMeshes[std::size_t(g)] = render->Meshes->Find(names[g]);

			if (!gadgetMeshes[std::size_t(g)].IsValid())
			{
				gadgetMeshes[std::size_t(g)] = render->Meshes->Register(names[g], builders[g]());
			}

			if (!render->Meshes->FindTexture(IconName(g)))
			{
				const std::vector<std::uint8_t> pixels = IconPixels(g, 64);
				render->Meshes->RegisterTexture(IconName(g), 64, 64, pixels, false, true);
			}

			// The materials (the same ones the thrown gadgets use).
			FireGadget(Gadget(g), -3, glm::vec3(0.0f));
		}

		aimMarkMaterial = Material(*render->Materials, "ManCat.AimMark", glm::vec3(0.4f, 0.85f, 1.0f), 0.0f, 0.5f, glm::vec3(0.6f, 1.6f, 2.6f));
	}

	std::uint32_t ManCatGame::GadgetIconIndex(int gadget)
	{
		auto* render = GetRenderServices();

		if (!render || !render->Meshes || gadget < 1 || gadget > 5)
		{
			return 0;
		}

		const auto texture = render->Meshes->FindTexture(IconName(gadget));
		return texture && render->Meshes->IsResident(texture) ? render->Meshes->GetBindlessIndex(texture) : 0;
	}

	glm::vec3 ManCatGame::AimRay() const
	{
		return glm::normalize(glm::vec3(-std::sin(cameraYaw) * std::cos(cameraPitch), std::sin(cameraPitch), -std::cos(cameraYaw) * std::cos(cameraPitch)));
	}

	int ManCatGame::AimAt(glm::vec3& point) const
	{
		const glm::vec3 ray = AimRay();
		int target = -1;
		float bestAngle = 0.12f;

		for (std::size_t i = 0; i < enemies.size(); ++i)
		{
			if (!enemies[i].Alive())
			{
				continue;
			}

			const glm::vec3 to = JointWorld(enemies[i], Chest) - cameraEye;
			const float angle = std::acos(std::clamp(glm::dot(glm::normalize(to), ray), -1.0f, 1.0f));

			if (angle < bestAngle && glm::length(to) < 45.0f)
			{
				bestAngle = angle;
				target = int(i);
			}
		}

		point = cameraEye + ray * 40.0f;

		if (target >= 0)
		{
			point = JointWorld(enemies[std::size_t(target)], Chest);
		}
		else if (const auto hit = Raycast(cameraEye, ray, 60.0f))
		{
			point = cameraEye + ray * hit->Distance;
		}

		return target;
	}

	void ManCatGame::UpdateGadgetVisuals(float dt)
	{
		auto* render = GetRenderServices();

		if (!render || !render->HasRenderer())
		{
			return;
		}

		EnsureGadgetArt();
		auto& registry = GetRegistry();
		const Player& p = player;
		const int slot = int(p.Selected);
		const bool aiming = p.Aiming && p.Mode != PlayerMode::Dead;
		aimTarget = aiming ? AimAt(aimPoint) : -1;

		// The gadget in his hand while he aims (swapped when he picks another).
		if (heldGadget != entt::null && (!registry.valid(heldGadget) || heldKind != slot))
		{
			if (registry.valid(heldGadget))
			{
				DestroyEntity(heldGadget);
			}

			heldGadget = entt::null;
		}

		heldShow += ((aiming ? 1.0f : 0.0f) - heldShow) * std::min(1.0f, dt * (aiming ? 16.0f : 10.0f));

		if (heldGadget == entt::null && heldShow > 0.01f && gadgetMeshes[std::size_t(slot)].IsValid())
		{
			MeshSpawn spawn;
			spawn.Name = "Held gadget";
			spawn.Mesh = gadgetMeshes[std::size_t(slot)];
			spawn.Material = gadgetMaterials[std::size_t(slot)];
			spawn.Scale = glm::vec3(0.0f);
			spawn.Flags = Swim::Render::RenderObjectFlags::Visible;
			heldGadget = SpawnMesh(*this, spawn);
			heldKind = slot;
		}

		const glm::vec3 hand = JointWorld(p, HandR);
		glm::vec3 aimDir = glm::normalize(aimPoint - hand + glm::vec3(0.0f, 1e-4f, 0.0f));

		if (heldGadget != entt::null)
		{
			if (auto* transform = registry.try_get<Engine::Transform>(heldGadget))
			{
				const glm::quat face = glm::quatLookAt(aimDir, glm::vec3(0.0f, 1.0f, 0.0f));
				// The caterang is held flat between the fingers, the rest by their grips.
				const float scale = (p.Selected == Gadget::Caterang ? 0.17f : 1.0f) * Smooth(heldShow);
				transform->SetPosition(hand + aimDir * 0.05f);
				transform->SetRotation(face);
				transform->SetScale(glm::vec3(scale));
			}
		}

		// The lob's arc (gel, ice) traced in dots to where it lands; a ring where it will hit.
		const bool lob = aiming && (p.Selected == Gadget::Gel || p.Selected == Gadget::Ice);
		const glm::vec3 start = hand + glm::vec3(0.0f, 0.1f, 0.0f);
		const glm::vec3 aim = aimPoint - start;
		const float flight = std::clamp(glm::length(aim) / 16.0f, 0.35f, 1.4f);
		const glm::vec3 velocity = aim / flight + glm::vec3(0.0f, 0.5f * 14.0f * flight, 0.0f);
		aimClock += dt;

		for (std::size_t i = 0; i < arcDots.size(); ++i)
		{
			if (arcDots[i] == entt::null && lob)
			{
				MeshSpawn spawn;
				spawn.Name = "Aim arc";
				spawn.Mesh = render->Meshes->Get(Engine::BuiltinMesh::Sphere);
				spawn.Material = aimMarkMaterial;
				spawn.Scale = glm::vec3(0.0f);
				spawn.Flags = Swim::Render::RenderObjectFlags::Visible;
				arcDots[i] = SpawnMesh(*this, spawn);
			}

			if (arcDots[i] == entt::null || !registry.valid(arcDots[i]))
			{
				continue;
			}

			if (auto* transform = registry.try_get<Engine::Transform>(arcDots[i]))
			{
				// Dots drift along the arc, so it reads as a path.
				const float s = std::fmod((float(i) + aimClock * 3.0f) / float(arcDots.size()), 1.0f);
				const float t = s * flight;
				const glm::vec3 at = start + velocity * t + glm::vec3(0.0f, -7.0f * t * t, 0.0f);
				transform->SetPosition(at);
				transform->SetScale(glm::vec3(lob ? 0.05f * (0.6f + 0.4f * std::sin(s * Pi)) : 0.0f));
			}
		}

		if (aimRing == entt::null && aiming)
		{
			MeshSpawn spawn;
			spawn.Name = "Aim ring";
			spawn.Mesh = render->Meshes->Get(Engine::BuiltinMesh::Sphere);
			spawn.Material = aimMarkMaterial;
			spawn.Scale = glm::vec3(0.0f);
			spawn.Flags = Swim::Render::RenderObjectFlags::Visible;
			aimRing = SpawnMesh(*this, spawn);
		}

		if (aimRing != entt::null && registry.valid(aimRing))
		{
			if (auto* transform = registry.try_get<Engine::Transform>(aimRing))
			{
				// A flat disc where a lob lands (sized to its blast); nothing for a locked thug
				// (the reticle says that) or the straight shots.
				const float radius = p.Selected == Gadget::Ice ? 2.4f : 1.6f;
				const float pulse = 0.85f + 0.15f * std::sin(aimClock * 8.0f);
				transform->SetPosition(aimPoint + glm::vec3(0.0f, 0.03f, 0.0f));
				transform->SetRotation(glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
				transform->SetScale(lob && aimTarget < 0 ? glm::vec3(radius * pulse, 0.015f, radius * pulse) : glm::vec3(0.0f));
			}
		}
	}

} // namespace Game::ManCat
