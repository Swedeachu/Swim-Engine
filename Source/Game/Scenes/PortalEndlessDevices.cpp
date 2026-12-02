#include "Engine/Components/Light.h"
#include "Engine/Components/ParticleEmitter.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Game/SandboxContent.h"
#include "Game/Scenes/PortalEndless.h"
#include "Game/Scenes/PortalEndlessShared.h"
#include "Game/Scenes/PortalSceneShared.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <functional>
#include <string>
#include <vector>

// What the chambers' devices look like. PortalEndless.cpp runs them.
namespace Game
{

	using namespace PortalEndlessDetail;
	using namespace PortalSceneDetail;
	using namespace Swim::Render;

	namespace
	{

		using JobKind = Arena::JobKind;

		constexpr std::size_t MaxProps = 64;
		constexpr glm::vec3 LaunchColor{ 1.0f, 0.78f, 0.1f };
		constexpr glm::vec3 AirColor{ 0.5f, 0.9f, 1.0f };

		namespace Shapes = Engine::ProceduralMeshes;

		ParticleGradient Fading(const glm::vec3& color, float brightness)
		{
			const glm::vec3 c = color * brightness;
			ParticleGradient gradient;
			gradient.KeyCount = 3;
			gradient.Times = { 0.0f, 0.25f, 1.0f, 1.0f };
			gradient.Colors = { { { c.r, c.g, c.b, 0.0f }, { c.r, c.g, c.b, 1.0f }, { c.r, c.g, c.b, 0.0f }, { c.r, c.g, c.b, 0.0f } } };
			return gradient;
		}

		// 1 m across, around Y.
		Engine::MeshLibrary::MeshHandle RingMesh(Engine::RenderServices& render)
		{
			const auto found = render.Meshes->Find("Portals/Ring");
			return found.IsValid() ? found : render.Meshes->Register("Portals/Ring", Shapes::MakeTorus(0.5f, 0.018f, 96, 14));
		}

		// The same with claws that reach in and up, so it shows when it turns.
		Engine::MeshLibrary::MeshHandle RotorMesh(Engine::RenderServices& render)
		{
			if (const auto found = render.Meshes->Find("Portals/Rotor"); found.IsValid())
			{
				return found;
			}

			Shapes::MeshData data;
			AppendMesh(data, Shapes::MakeTorus(0.5f, 0.026f, 72, 12), glm::vec3(0.0f));

			for (int i = 0; i < 3; ++i)
			{
				const glm::mat3 turn = glm::mat3_cast(glm::angleAxis(glm::radians(120.0f * float(i)), glm::vec3(0, 1, 0)));
				AppendMesh(data, Shapes::MakeBox({ 0.05f, 0.04f, 0.1f }), turn * glm::vec3(0.0f, 0.0f, 0.44f), turn);
				AppendMesh(data, Shapes::MakeBox({ 0.035f, 0.1f, 0.02f }), turn * glm::vec3(0.0f, 0.1f, 0.37f), turn);
			}

			return render.Meshes->Register("Portals/Rotor", data);
		}

		// What streams come out of: a heavy ring with nine petals that lean out of it, like a
		// crown. 1 m across at its ring.
		Engine::MeshLibrary::MeshHandle CrownMesh(Engine::RenderServices& render)
		{
			if (const auto found = render.Meshes->Find("Portals/Crown"); found.IsValid())
			{
				return found;
			}

			Shapes::MeshData data;
			AppendMesh(data, Shapes::MakeTorus(0.5f, 0.045f, 96, 16), glm::vec3(0.0f));
			AppendMesh(data, Shapes::MakeTorus(0.575f, 0.016f, 96, 10), glm::vec3(0.0f, -0.02f, 0.0f));

			for (int i = 0; i < 9; ++i)
			{
				const glm::mat3 turn = glm::mat3_cast(glm::angleAxis(glm::radians(40.0f * float(i)), glm::vec3(0, 1, 0)));
				const glm::mat3 lean = turn * glm::mat3_cast(glm::angleAxis(glm::radians(38.0f), glm::vec3(1, 0, 0)));
				const glm::mat3 tip = turn * glm::mat3_cast(glm::angleAxis(glm::radians(12.0f), glm::vec3(1, 0, 0)));
				AppendMesh(data, Shapes::MakeBox({ 0.085f, 0.09f, 0.014f }), turn * glm::vec3(0.0f, 0.08f, 0.56f), lean);
				AppendMesh(data, Shapes::MakeBox({ 0.05f, 0.06f, 0.011f }), turn * glm::vec3(0.0f, 0.2f, 0.625f), tip);
				AppendMesh(data, Shapes::MakeBox({ 0.02f, 0.03f, 0.05f }), turn * glm::vec3(0.0f, 0.02f, 0.545f), turn);
			}

			return render.Meshes->Register("Portals/Crown", data);
		}

		// What turns inside it: eleven blades, set at an angle between a hub and a rim.
		Engine::MeshLibrary::MeshHandle TurbineMesh(Engine::RenderServices& render)
		{
			if (const auto found = render.Meshes->Find("Portals/Turbine"); found.IsValid())
			{
				return found;
			}

			Shapes::MeshData data;
			AppendMesh(data, Shapes::MakeTorus(0.46f, 0.012f, 80, 10), glm::vec3(0.0f));
			AppendMesh(data, Shapes::MakeSphere(0.1f, 28, 16), glm::vec3(0.0f));
			AppendMesh(data, Shapes::MakeTorus(0.14f, 0.016f, 48, 10), glm::vec3(0.0f));

			for (int i = 0; i < 11; ++i)
			{
				const glm::mat3 turn =
					glm::mat3_cast(glm::angleAxis(glm::two_pi<float>() * float(i) / 11.0f, glm::vec3(0, 1, 0)));
				const glm::mat3 pitch = turn * glm::mat3_cast(glm::angleAxis(glm::radians(32.0f), glm::vec3(0, 0, 1)));
				AppendMesh(data, Shapes::MakeBox({ 0.045f, 0.005f, 0.155f }), turn * glm::vec3(0.0f, 0.0f, 0.3f), pitch);
			}

			return render.Meshes->Register("Portals/Turbine", data);
		}

		// 1 m across and tall, without ends, so nothing lies in the same plane as them.
		Engine::MeshLibrary::MeshHandle TubeMesh(Engine::RenderServices& render)
		{
			if (const auto found = render.Meshes->Find("Portals/Tube"); found.IsValid())
			{
				return found;
			}

			constexpr int Sides = 48;
			Shapes::MeshData data;

			for (int i = 0; i <= Sides; ++i)
			{
				const float angle = glm::two_pi<float>() * float(i) / float(Sides);
				const float x = std::cos(angle);
				const float z = std::sin(angle);
				const float u = float(i) / float(Sides);
				const std::uint32_t low = data.AddVertex({ x * 0.5f, -0.5f, z * 0.5f }, { x, 0.0f, z }, { u, 1.0f });
				const std::uint32_t high = data.AddVertex({ x * 0.5f, 0.5f, z * 0.5f }, { x, 0.0f, z }, { u, 0.0f });

				if (i > 0)
				{
					data.AddQuad(low, low - 2u, high - 2u, high);
				}
			}

			Shapes::GenerateTangents(data);
			return render.Meshes->Register("Portals/Tube", data);
		}

		// The surface of a tube along a line, around its first point. Its radius depends on how
		// far along it is. Inside out, it can be seen from within.
		Shapes::MeshData SweepTube(const std::vector<glm::vec3>& line, const std::function<float(float)>& radius, bool insideOut)
		{
			constexpr int Sides = 40;
			Shapes::MeshData data;
			const auto alongAt = [&](std::size_t i)
			{
				return glm::normalize(line[std::min(i + 1, line.size() - 1)] - line[i == 0 ? 0 : i - 1]);
			};
			glm::vec3 along = alongAt(0);
			glm::vec3 side = glm::normalize(glm::cross(along, std::abs(along.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0)));
			float length = 0.0f;

			for (std::size_t i = 0; i < line.size(); ++i)
			{
				length += i > 0 ? glm::distance(line[i], line[i - 1]) : 0.0f;
				along = alongAt(i);
				side = glm::normalize(side - along * glm::dot(side, along));
				const glm::vec3 other = glm::cross(along, side);

				for (int k = 0; k <= Sides; ++k)
				{
					const float angle = glm::two_pi<float>() * float(k) / float(Sides);
					const glm::vec3 out = side * std::cos(angle) + other * std::sin(angle);
					const glm::vec3 p = line[i] - line[0] + out * radius(length);
					const glm::vec3 n = insideOut ? -out : out;
					const std::uint32_t here =
						data.AddVertex({ p.x, p.y, p.z }, { n.x, n.y, n.z }, { float(k) / float(Sides), length * 0.2f });

					if (i > 0 && k > 0)
					{
						const std::uint32_t before = here - std::uint32_t(Sides + 1);

						if (insideOut)
						{
							data.AddQuad(before - 1u, here - 1u, here, before);
						}
						else
						{
							data.AddQuad(before - 1u, before, here, here - 1u);
						}
					}
				}
			}

			Shapes::GenerateTangents(data);
			return data;
		}

		// A sixth of a hatch: hinged at the origin, its point toward -Z. Six of them meet
		// without overlapping.
		Engine::MeshLibrary::MeshHandle BladeMesh(Engine::RenderServices& render)
		{
			if (const auto found = render.Meshes->Find("Portals/Blade"); found.IsValid())
			{
				return found;
			}

			constexpr float Gap = 0.006f;
			constexpr float Thick = 0.035f;
			const float half = BladeLength * std::tan(glm::radians(30.0f)) - Gap * 2.0f;
			const std::array<glm::vec3, 3> corners{ glm::vec3(-half, 0.0f, -Gap), glm::vec3(half, 0.0f, -Gap),
				glm::vec3(0.0f, 0.0f, -BladeLength + Gap * 2.0f) };
			Shapes::MeshData data;
			const auto add = [&data](const glm::vec3& p, const glm::vec3& n, float u, float v)
			{
				return data.AddVertex({ p.x, p.y, p.z }, { n.x, n.y, n.z }, { u, v });
			};
			const glm::vec3 up(0.0f, 1.0f, 0.0f);
			const glm::vec3 down(0.0f, Thick, 0.0f);

			for (const bool top : { true, false })
			{
				std::array<std::uint32_t, 3> index{};

				for (std::size_t i = 0; i < 3; ++i)
				{
					index[i] = add(top ? corners[i] : corners[i] - down, top ? up : -up, corners[i].x, corners[i].z);
				}

				data.AddTriangle(index[0], index[top ? 1 : 2], index[top ? 2 : 1]);
			}

			for (std::size_t i = 0; i < 3; ++i)
			{
				const glm::vec3& a = corners[i];
				const glm::vec3& b = corners[(i + 1) % 3];
				const glm::vec3 out = glm::normalize(glm::cross(b - a, up));
				data.AddQuad(add(a - down, out, 0.0f, 1.0f), add(b - down, out, 1.0f, 1.0f), add(b, out, 1.0f, 0.0f), add(a, out, 0.0f, 0.0f));
			}

			Shapes::GenerateTangents(data);
			return render.Meshes->Register("Portals/Blade", data);
		}

		// Three arrowheads toward +Z, about 1 m long in all.
		Engine::MeshLibrary::MeshHandle ArrowsMesh(Engine::RenderServices& render)
		{
			if (const auto found = render.Meshes->Find("Portals/Arrows"); found.IsValid())
			{
				return found;
			}

			Shapes::MeshData data;

			for (const float tip : { 0.45f, 0.15f, -0.15f })
			{
				for (const float side : { -1.0f, 1.0f })
				{
					AppendMesh(data, Shapes::MakeBox({ 0.19f, 0.01f, 0.035f }), { side * 0.13f, 0.0f, tip - 0.13f },
						glm::mat3_cast(glm::angleAxis(glm::radians(side * 45.0f), glm::vec3(0, 1, 0))));
				}
			}

			return render.Meshes->Register("Portals/Arrows", data);
		}

	} // namespace

	glm::vec3 PortalEndless::SignalColor(std::size_t source)
	{
		constexpr glm::vec3 Colors[] = { { 1.0f, 0.6f, 0.12f }, { 0.25f, 0.6f, 1.0f }, { 0.55f, 1.0f, 0.25f },
			{ 1.0f, 0.25f, 0.2f }, { 0.75f, 0.35f, 1.0f }, { 0.95f, 0.95f, 0.85f } };
		return Colors[source % std::size(Colors)];
	}

	std::uint32_t PortalEndless::Glow(const glm::vec3& color, float brightness) const
	{
		return GetMaterial(std::format("Chamber glow {:.2f} {:.2f} {:.2f} {:.1f}", color.r, color.g, color.b, brightness),
			glm::vec3(0.02f), 0.0f, 0.5f, color * brightness);
	}

	std::uint32_t PortalEndless::Steel() const
	{
		return GetMaterial("Facility dark steel", glm::vec3(0.17f, 0.185f, 0.21f), 1.0f, 0.36f);
	}

	entt::entity PortalEndless::Place(Chamber& chamber, const std::string& name, Engine::MeshLibrary::MeshHandle mesh,
		std::uint32_t material, const glm::vec3& position, const glm::vec3& scale, const glm::vec3& facing)
	{
		// Upright things turn with the chamber; the others are round.
		const bool upright = facing.y > 0.9f;
		const bool swapped = upright && (chamber.Turn & 4u) != 0;
		const glm::quat rotation = upright ? glm::quat(1.0f, 0.0f, 0.0f, 0.0f) : RotationFromY(Along(chamber, facing));
		const entt::entity entity = SpawnMesh(*this,
			{ name, mesh, material, At(chamber, position), swapped ? glm::vec3(scale.z, scale.y, scale.x) : scale, rotation });
		chamber.Entities.push_back(entity);
		return entity;
	}

	entt::entity PortalEndless::PlaceEmitter(
		Chamber& chamber, const std::string& name, const ParticleEmitterDesc& desc, const glm::vec3& position, bool emitting)
	{
		const entt::entity entity = AddEmitter(name, desc, emitting);
		GetRegistry().get<Engine::Transform>(entity).SetPosition(At(chamber, position));
		chamber.Entities.push_back(entity);
		return entity;
	}

	void PortalEndless::PlaceLight(Chamber& chamber, Engine::LightKind kind, const glm::vec3& position, const glm::vec3& color,
		float intensity, float range, bool shadows)
	{
		const entt::entity entity = AddLight(kind, At(chamber, position), { 0.0f, -1.0f, 0.0f }, color, intensity, range, shadows);
		GetRegistry().get<Engine::Light>(entity).Enabled = false;
		chamber.Entities.push_back(entity);
		chamber.Lights.push_back(entity);
	}

	void PortalEndless::AddKeepOut(Chamber& chamber, const glm::vec3& position, float size)
	{
		chamber.KeepOuts.push_back(portals->AddKeepOut(At(chamber, position), { size, 0.4f, size }));
	}

	entt::entity PortalEndless::AddMark(
		Chamber& chamber, const glm::vec3& position, float size, const glm::vec3& color, float brightness)
	{
		return HasRenderer() ? Place(chamber, "Mark", RingMesh(*GetRenderServices()), Glow(color, brightness),
								   position + glm::vec3(0.0f, 0.02f, 0.0f), { size, 1.0f, size })
							 : entt::null;
	}

	void PortalEndless::AddPlate(Chamber& chamber, const glm::vec3& position, std::size_t source)
	{
		const glm::vec3 color = SignalColor(source);

		// A round plate, sunk into a square housing with marked corners.
		constexpr float Outer = 1.24f;
		constexpr float Inner = 1.03f;
		constexpr float Bar = (Outer - Inner) * 0.5f;
		const auto cube = GetMesh(Engine::BuiltinMesh::Cube);
		Place(chamber, "Plate bed", cube, GetMaterial("Plate bed", glm::vec3(0.03f, 0.035f, 0.04f), 0.0f, 0.7f),
			position + glm::vec3(0, 0.006f, 0), { Inner * 2.0f, 0.012f, Inner * 2.0f });

		for (const float edge : { -1.0f, 1.0f })
		{
			Place(chamber, "Plate frame", cube, Steel(), position + glm::vec3(edge * (Inner + Bar), 0.035f, 0), { Bar * 2.0f, 0.07f, Outer * 2.0f });
			Place(chamber, "Plate frame", cube, Steel(), position + glm::vec3(0, 0.035f, edge * (Inner + Bar)), { Inner * 2.0f, 0.07f, Bar * 2.0f });

			for (const float other : { -1.0f, 1.0f })
			{
				Place(chamber, "Plate corner", cube, Glow(color, 2.5f),
					position + glm::vec3(edge * (Inner + Bar), 0.042f, other * (Inner + Bar)), { 0.15f, 0.08f, 0.15f });
			}
		}

		Plate plate;
		plate.Source = source;
		plate.Position = At(chamber, position);
		plate.Entity = Place(chamber, "Plate", GetMesh(Engine::BuiltinMesh::Cylinder),
			GetMaterial(std::format("Plate {}", source), glm::mix(color, glm::vec3(0.8f), 0.25f) * 0.5f, 0.0f, 0.4f, color * 0.35f),
			position + glm::vec3(0, 0.03f, 0), { PlateHalf * 2.0f, 0.12f, PlateHalf * 2.0f });

		if (HasRenderer())
		{
			plate.Ring = Place(chamber, "Plate ring", RingMesh(*GetRenderServices()), Glow(color), position + glm::vec3(0, 0.03f, 0),
				{ PlateHalf * 2.06f, 1.2f, PlateHalf * 2.06f });
		}

		AddKeepOut(chamber, position, PlateHalf * 1.3f);
		chamber.Plates.push_back(plate);
	}

	void PortalEndless::AddButton(
		Chamber& chamber, const glm::vec3& position, std::size_t source, std::size_t dispenser, const glm::vec3& color)
	{
		Button button;
		button.Source = source;
		button.Dispenser = dispenser;
		button.Position = At(chamber, position);
		button.Stand = Place(chamber, "Button", GetMesh(Engine::BuiltinMesh::Cylinder), Steel(),
			position + glm::vec3(0, ButtonHeight * 0.5f, 0), { 0.6f, ButtonHeight, 0.6f });
		AddBoxBody(*this, button.Stand, Engine::RigidbodyType::Kinematic, glm::vec3(0.42f, 0.5f, 0.42f));
		button.Cap = Place(chamber, "Button cap", GetMesh(Engine::BuiltinMesh::Cylinder), Glow(color),
			position + glm::vec3(0, ButtonHeight + 0.05f, 0), { 0.36f, 0.14f, 0.36f });
		// Somewhat larger than it looks, so it is easy to aim at.
		AddBoxBody(*this, button.Cap, Engine::RigidbodyType::Kinematic, glm::vec3(0.72f, 0.95f, 0.72f));
		AddKeepOut(chamber, position, 0.45f);
		chamber.Buttons.push_back(button);
	}

	void PortalEndless::AddDispenser(
		Chamber& chamber, const glm::vec3& position, float ceiling, const glm::vec3& button, std::uint32_t needs)
	{
		const float top = position.y + TubeLength;
		const auto cylinder = GetMesh(Engine::BuiltinMesh::Cylinder);
		const std::size_t index = chamber.Dispensers.size();
		Dispenser dispenser;
		dispenser.Position = At(chamber, position);
		dispenser.Needs = needs;

		// A glass tube between two collars, hung from the ceiling. The glass ends short of
		// them, and the pipe starts inside the cap.
		constexpr float CapHeight = 0.28f;
		const float pipe = top + CapHeight * 0.5f;
		Place(chamber, "Dispenser cap", cylinder, Steel(), { position.x, top + CapHeight * 0.5f, position.z },
			{ TubeRadius * 2.4f, CapHeight, TubeRadius * 2.4f });
		Place(chamber, "Dispenser pipe", cylinder, GetMaterial("Facility pipe", glm::vec3(0.8f, 0.82f, 0.85f), 0.0f, 0.3f),
			{ position.x, (pipe + ceiling + 0.1f) * 0.5f, position.z }, { 0.7f, std::max(ceiling + 0.1f - pipe, 0.05f), 0.7f });

		if (HasRenderer())
		{
			auto& render = *GetRenderServices();
			const std::uint32_t glass = Material(*render.Materials, "Dispenser glass", glm::vec3(0.55f, 0.7f, 0.75f), 0.0f, 0.06f,
				glm::vec3(0.0f), Engine::MaterialBlend::Transparent, 0.16f);
			Place(chamber, "Dispenser glass", TubeMesh(render), glass, position + glm::vec3(0, TubeLength * 0.5f, 0),
				{ TubeRadius * 2.0f, TubeLength - 0.06f, TubeRadius * 2.0f });

			for (const float y : { 0.03f, TubeLength - 0.03f })
			{
				Place(chamber, "Dispenser collar", RingMesh(render), Steel(), position + glm::vec3(0, y, 0),
					{ TubeRadius * 2.15f, 4.0f, TubeRadius * 2.15f });
			}

			Place(chamber, "Dispenser light", RingMesh(render), Glow(CubeColor), position + glm::vec3(0, TubeLength - 0.2f, 0),
				{ TubeRadius * 1.86f, 1.2f, TubeRadius * 1.86f });

			// Where the cube lands.
			Place(chamber, "Dispenser mark", RingMesh(render), Glow(CubeColor, 2.0f),
				{ position.x, position.y - DispenserHeight + 0.012f, position.z }, { 1.5f, 0.4f, 1.5f });
		}

		dispenser.Next = Place(chamber, "Next cube", GetMesh(Engine::BuiltinMesh::Cube), CubeMaterial(),
			position + glm::vec3(0, CubeRest, 0), glm::vec3(CubeSize));

		for (entt::entity& blade : dispenser.Blades)
		{
			blade = Place(chamber, "Dispenser blade", HasRenderer() ? BladeMesh(*GetRenderServices()) : Engine::MeshLibrary::MeshHandle{},
				GetMaterial("Dispenser blade", glm::vec3(0.5f, 0.53f, 0.58f), 1.0f, 0.3f), position, glm::vec3(1.0f));
		}

		PlaceLight(chamber, Engine::LightKind::Point, position + glm::vec3(0, -0.6f, 0), CubeColor, 10.0f, 5.0f, false);
		chamber.Dispensers.push_back(dispenser);
		AddKeepOut(chamber, { position.x, position.y - DispenserHeight, position.z }, 0.75f);
		AddButton(chamber, button, None, index, CubeColor);
	}

	std::uint32_t PortalEndless::CubeMaterial() const
	{
		return GetMaterial("Chamber cube", CubeColor, 0.1f, 0.3f, CubeColor * 0.25f);
	}

	void PortalEndless::AddReceiver(Chamber& chamber, const glm::vec3& position, const glm::vec3& normal, std::size_t source)
	{
		const glm::vec3 color = SignalColor(source);
		Receiver receiver;
		receiver.Source = source;
		receiver.Position = At(chamber, position);
		receiver.Normal = Along(chamber, normal);
		const auto cylinder = GetMesh(Engine::BuiltinMesh::Cylinder);
		Place(chamber, "Receiver", cylinder, Steel(), position + normal * 0.06f, { 1.15f, 0.12f, 1.15f }, normal);
		Place(chamber, "Receiver glass", cylinder,
			GetMaterial(std::format("Receiver {}", source), color * 0.15f, 0.2f, 0.15f, color * 0.25f), position + normal * 0.1f,
			{ 0.6f, 0.12f, 0.6f }, normal);
		receiver.Lens =
			Place(chamber, "Receiver light", cylinder, Glow(color, 9.0f), position + normal * 0.11f, { 0.5f, 0.13f, 0.5f }, normal);

		if (HasRenderer())
		{
			receiver.Ring = Place(
				chamber, "Receiver ring", RotorMesh(*GetRenderServices()), Glow(color), position + normal * 0.16f, glm::vec3(0.95f), normal);
		}

		chamber.Receivers.push_back(receiver);
	}

	void PortalEndless::AddDoor(Chamber& chamber, DoorKind kind, const glm::vec3& position, bool alongX, std::uint32_t needs)
	{
		const glm::vec3 across = alongX ? glm::vec3(1, 0, 0) : glm::vec3(0, 0, 1);
		const glm::vec3 through(across.z, 0.0f, across.x);
		const std::uint32_t material = GetMaterial("Facility door", glm::vec3(0.55f, 0.58f, 0.63f), 1.0f, 0.32f);
		Door door;
		door.Kind = kind;
		door.Needs = needs;
		door.Position = At(chamber, position);
		door.Across = Along(chamber, across);

		for (std::size_t i = 0; i < door.Halves.size(); ++i)
		{
			const glm::vec3 middle = position + across * (i == 0 ? -0.5f * DoorHalf : 0.5f * DoorHalf) + glm::vec3(0, DoorHeight * 0.5f, 0);
			const glm::vec3 size = across * DoorHalf + through * 0.4f + glm::vec3(0, DoorHeight, 0);
			door.Halves[i] = Place(chamber, "Door", GetMesh(Engine::BuiltinMesh::Cube), material, middle, size);
			AddBoxBody(*this, door.Halves[i], Engine::RigidbodyType::Kinematic, glm::vec3(0.5f));
		}

		chamber.Doors.push_back(door);
	}

	void PortalEndless::AddSign(Chamber& chamber, const glm::vec3& position, const glm::vec3& across, const glm::vec3& normal, std::uint32_t needs)
	{
		std::vector<std::size_t> sources;

		for (std::size_t i = 0; i < chamber.Plan.Jobs.size(); ++i)
		{
			if (needs >> i & 1u)
			{
				sources.push_back(i);
			}
		}

		const auto cube = GetMesh(Engine::BuiltinMesh::Cube);

		for (std::size_t i = 0; i < sources.size(); ++i)
		{
			const JobKind kind = chamber.Plan.Jobs[sources[i]].Kind;
			const bool isRound = kind == JobKind::Button;
			const bool isDiamond = kind == JobKind::Ray || kind == JobKind::Sentries;
			const glm::vec3 color = SignalColor(sources[i]);
			const glm::vec3 at = position + normal * 0.025f + across * (SignStep * (float(i) - 0.5f * float(sources.size() - 1)));

			// Square for what cubes do, round for what one does oneself, else a diamond.
			const auto add = [&](std::uint32_t material, float size)
			{
				const float width = isDiamond ? size * 0.78f : size;
				const entt::entity entity = Place(chamber, "Sign light", isRound ? GetMesh(Engine::BuiltinMesh::Cylinder) : cube,
					material, at, { width, 0.05f, width }, normal);

				if (isDiamond)
				{
					GetRegistry().get<Engine::Transform>(entity).SetRotation(
						RotationFromY(Along(chamber, normal)) * glm::angleAxis(glm::radians(45.0f), glm::vec3(0, 1, 0)));
				}

				return entity;
			};
			Lamp lamp;
			lamp.Source = sources[i];
			lamp.Position = At(chamber, at);
			lamp.Off = add(GetMaterial(std::format("Sign {}", sources[i]), color * 0.22f, 0.0f, 0.3f, color * 0.12f), 0.4f);
			lamp.On = add(Glow(color, 5.0f), 0.42f);
			GetRegistry().get<Engine::Transform>(lamp.On).SetPosition(Parked);
			chamber.Lamps.push_back(lamp);
		}
	}

	void PortalEndless::AddField(
		Chamber& chamber, const glm::vec3& position, const glm::vec3& across, float halfWidth, float height)
	{
		Field field;
		field.Center = At(chamber, position + glm::vec3(0, height * 0.5f, 0));
		field.Right = Along(chamber, across) * halfWidth;
		field.Up = { 0.0f, height * 0.5f, 0.0f };
		chamber.Fields.push_back(field);

		// What it is strung between.
		const glm::vec3 through(across.z, 0.0f, across.x);
		const glm::vec3 tall(0.0f, height, 0.0f);

		for (const float side : { -1.0f, 1.0f })
		{
			const glm::vec3 foot = position + across * (side * (halfWidth - 0.05f));
			const glm::vec3 half = across * 0.05f + through * 0.14f;
			Block(chamber, PartKind::Glow, foot - half, foot + half + tall, Steel());
			const glm::vec3 strip = position + across * (side * (halfWidth - 0.115f));
			const glm::vec3 thin = across * 0.015f + through * 0.05f;
			Block(chamber, PartKind::Glow, strip - thin, strip + thin + tall, Glow(FieldColor, 6.0f));
		}

		PlaceLight(chamber, Engine::LightKind::Point, position + tall * 0.5f, FieldColor, 9.0f, 6.0f, false);
	}

	void PortalEndless::AddBeam(Chamber& chamber, BeamKind kind, const glm::vec3& position, const glm::vec3& direction,
		std::uint32_t needs)
	{
		Beam beam;
		beam.Kind = kind;
		beam.Position = At(chamber, position);
		beam.Direction = Along(chamber, direction);
		beam.Needs = needs;

		// What it comes out of.
		{
			const auto cylinder = GetMesh(Engine::BuiltinMesh::Cylinder);
			const glm::vec3 across = glm::abs(glm::vec3(direction.z, 0.0f, direction.x));
			const glm::vec3 up(0.0f, 1.0f, 0.0f);

			if (kind == BeamKind::Bridge)
			{
				// A bright slot between two rails, held by a stack of plates at each end.
				const glm::vec3 deep = glm::abs(direction);
				const auto box = GetMesh(Engine::BuiltinMesh::Cube);
				const std::uint32_t dark = GetMaterial("Emitter inside", glm::vec3(0.012f), 0.2f, 0.5f);
				Place(chamber, "Bridge slot", box, Glow(BridgeColor, 7.0f), position + direction * 0.1f,
					across * (BridgeWidth + 0.04f) + up * 0.07f + deep * 0.12f);
				Place(chamber, "Bridge back", box, dark, position + direction * 0.04f,
					across * (BridgeWidth + 0.3f) + up * 0.62f + deep * 0.08f);

				for (const float side : { -1.0f, 1.0f })
				{
					Place(chamber, "Bridge rail", box, Steel(), position + direction * 0.13f + up * (side * 0.13f),
						across * (BridgeWidth + 0.16f) + up * 0.1f + deep * 0.26f);
					Place(chamber, "Bridge rail", box, Steel(), position + direction * 0.09f + up * (side * 0.25f),
						across * (BridgeWidth * 0.72f) + up * 0.08f + deep * 0.18f);

					for (int i = 0; i < 4; ++i)
					{
						const float size = 0.62f - 0.11f * float(i);
						Place(chamber, "Bridge plate", box, i == 1 ? Glow(BridgeColor, 2.5f) : Steel(),
							position + direction * 0.15f + across * (side * (BridgeWidth * 0.5f + 0.11f + 0.085f * float(i))),
							across * (i == 1 ? 0.03f : 0.065f) + up * size + deep * (0.3f - 0.03f * float(i)));
					}
				}
			}
			else if (kind == BeamKind::Ray)
			{
				Place(chamber, "Ray emitter", cylinder, Steel(), position + direction * 0.08f, { 0.8f, 0.16f, 0.8f }, direction);
				Place(chamber, "Ray lens", cylinder, Glow(RayColor, 6.0f), position + direction * 0.12f, { 0.2f, 0.16f, 0.2f }, direction);
			}
			else
			{
				Place(chamber, "Stream emitter", cylinder, Steel(), position + direction * 0.04f,
					{ StreamRadius * 2.75f, 0.08f, StreamRadius * 2.75f }, direction);
				Place(chamber, "Stream throat", cylinder, GetMaterial("Emitter inside", glm::vec3(0.012f), 0.2f, 0.5f),
					position + direction * 0.06f, { StreamRadius * 2.2f, 0.08f, StreamRadius * 2.2f }, direction);

				if (HasRenderer())
				{
					Place(chamber, "Stream mouth", RingMesh(*GetRenderServices()), Glow(StreamColor, 9.0f), position + direction * 0.3f,
						{ StreamRadius * 2.08f, StreamRadius * 2.4f, StreamRadius * 2.08f }, direction);
				}
			}

			if (HasRenderer() && kind == BeamKind::Ray)
			{
				beam.Ring = Place(chamber, "Emitter ring", RotorMesh(*GetRenderServices()), Steel(), position + direction * 0.17f,
					glm::vec3(0.66f), direction);
			}
			else if (HasRenderer() && kind == BeamKind::Stream)
			{
				beam.Ring = Place(chamber, "Emitter crown", CrownMesh(*GetRenderServices()), Steel(), position + direction * 0.2f,
					glm::vec3(StreamRadius * 2.3f), direction);
				beam.SecondRing = Place(chamber, "Emitter turbine", TurbineMesh(*GetRenderServices()), Steel(),
					position + direction * 0.16f, glm::vec3(StreamRadius * 2.1f), direction);
			}
		}

		if (HasRenderer() && kind != BeamKind::Ray)
		{
			// They light up what is around them.
			for (entt::entity& light : beam.Lights)
			{
				light = AddLight(Engine::LightKind::Point, At(chamber, position), { 0.0f, -1.0f, 0.0f },
					kind == BeamKind::Bridge ? BridgeColor : StreamColor, 0.0f, 6.5f, false);
				GetRegistry().get<Engine::Light>(light).Enabled = false;
				chamber.Entities.push_back(light);
			}
		}

		if (kind == BeamKind::Ray)
		{
			ParticleEmitterDesc sparks;
			sparks.Capacity = 120;
			sparks.Rate = 90.0f;
			sparks.ConeAngle = 1.1f;
			sparks.SpeedMin = 0.6f;
			sparks.SpeedMax = 3.2f;
			sparks.Drag = 1.5f;
			sparks.Gravity = { 0.0f, -5.0f, 0.0f };
			sparks.LifetimeMin = 0.15f;
			sparks.LifetimeMax = 0.6f;
			sparks.SizeMin = 0.008f;
			sparks.SizeMax = 0.02f;
			sparks.Facing = ParticleFacing::Velocity;
			sparks.Material = ParticleMaterial::Spark;
			sparks.Stretch = 0.15f;
			sparks.ColorOverLife = Fading({ 0.4f, 0.85f, 1.0f }, 7.0f);
			sparks.ColorOverLife.Colors[0][3] = 1.0f;
			beam.Sparks = PlaceEmitter(chamber, "Ray sparks", sparks, position, false);
			beam.Glow = AddLight(Engine::LightKind::Point, At(chamber, position), { 0.0f, -1.0f, 0.0f }, RayColor, 5.0f, 2.5f, false);
			GetRegistry().get<Engine::Light>(beam.Glow).Enabled = false;
			chamber.Entities.push_back(beam.Glow);
		}

		chamber.Beams.push_back(std::move(beam));
	}

	void PortalEndless::AddPad(Chamber& chamber, const glm::vec3& position, float size, const glm::vec3& target)
	{
		// A flap on a flat base, hinged at the side it throws toward, with arrows that way.
		const auto cube = GetMesh(Engine::BuiltinMesh::Cube);
		Place(chamber, "Pad base", cube, Steel(), position + glm::vec3(0, 0.015f, 0), { size * 2.0f, 0.03f, size * 2.2f });
		Pad pad;
		pad.Position = At(chamber, position);
		pad.Target = At(chamber, target);
		pad.Size = size;
		glm::vec3 way = pad.Target - pad.Position;
		way.y = 0.0f;
		pad.Rotation = RotationFromZ(way);

		// These turn with it, not with the chamber.
		pad.Flap = Place(chamber, "Pad flap", cube, GetMaterial("Pad flap", glm::vec3(0.78f, 0.8f, 0.83f), 0.0f, 0.3f), position, glm::vec3(1.0f));
		GetRegistry().get<Engine::Transform>(pad.Flap).SetScale({ size * 1.7f, 0.05f, size * 1.9f });
		pad.Arrows = Place(chamber, "Pad arrows", HasRenderer() ? ArrowsMesh(*GetRenderServices()) : Engine::MeshLibrary::MeshHandle{},
			Glow(LaunchColor, 3.5f), position, glm::vec3(size * 1.6f, 1.0f, size * 1.6f));
		AddKeepOut(chamber, position, size);
		chamber.Pads.push_back(pad);
	}

	void PortalEndless::AddGelSource(Chamber& chamber, const glm::vec3& position, float ceiling, Engine::GelKind kind,
		std::uint32_t needs)
	{
		const glm::vec3 color = Gel::ColorOf(kind);
		const glm::vec3 nozzle = position + glm::vec3(0.0f, NozzleHeight, 0.0f);
		const auto cylinder = GetMesh(Engine::BuiltinMesh::Cylinder);
		const float top = std::max(ceiling + 0.1f, nozzle.y + 0.6f);
		Place(chamber, "Gel pipe", cylinder, GetMaterial("Facility pipe", glm::vec3(0.8f, 0.82f, 0.85f), 0.0f, 0.3f),
			{ nozzle.x, (nozzle.y + 0.3f + top) * 0.5f, nozzle.z }, { 0.9f, top - nozzle.y - 0.3f, 0.9f });
		Place(chamber, "Gel nozzle", cylinder, Steel(), nozzle + glm::vec3(0, 0.3f, 0), { 1.25f, 0.5f, 1.25f });
		Place(chamber, "Gel mouth", cylinder, GetMaterial(std::format("Gel mouth {}", int(kind)), color * 0.8f, 0.0f, 0.15f, color * 0.3f),
			nozzle + glm::vec3(0, 0.045f, 0), { 0.8f, 0.05f, 0.8f });

		if (HasRenderer())
		{
			Place(chamber, "Gel ring", RingMesh(*GetRenderServices()), Glow(color, 3.0f), nozzle + glm::vec3(0, 0.75f, 0), { 0.95f, 2.5f, 0.95f });
		}

		GelSource source;
		source.Position = At(chamber, nozzle - glm::vec3(0.0f, 0.15f, 0.0f));
		source.Kind = kind;
		source.Needs = needs;
		chamber.GelSources.push_back(source);
	}

	void PortalEndless::AddUpdraft(Chamber& chamber, const glm::vec3& position, float radius, float top, std::uint32_t needs)
	{
		Updraft updraft;
		updraft.Position = At(chamber, position);
		updraft.Radius = radius;
		updraft.Top = updraft.Position.y + top;
		updraft.Needs = needs;

		if (HasRenderer())
		{
			Place(chamber, "Updraft ring", RingMesh(*GetRenderServices()), Glow(AirColor), position + glm::vec3(0, 0.04f, 0),
				{ radius * 2.0f, 2.0f, radius * 2.0f });
			Place(chamber, "Updraft grille", GetMesh(Engine::BuiltinMesh::Cylinder),
				GetMaterial("Updraft grille", glm::vec3(0.08f, 0.1f, 0.13f), 1.0f, 0.4f), position + glm::vec3(0, 0.01f, 0),
				{ radius * 1.9f, 0.02f, radius * 1.9f });
		}

		ParticleEmitterDesc air;
		air.Capacity = 500;
		air.Rate = 170.0f;
		air.Shape = ParticleShape::Disc;
		air.ShapeExtent = { radius * 0.9f, 0.0f, 0.0f };
		air.ConeAngle = 0.05f;
		air.SpeedMin = top * 0.35f;
		air.SpeedMax = top * 0.6f;
		air.Gravity = { 0.0f, 0.0f, 0.0f };
		air.LifetimeMin = 1.5f;
		air.LifetimeMax = 2.2f;
		air.SizeMin = 0.012f;
		air.SizeMax = 0.035f;
		air.Facing = ParticleFacing::Velocity;
		air.Material = ParticleMaterial::Spark;
		air.Stretch = 1.0f;
		air.ColorOverLife = Fading(AirColor, 1.6f);
		updraft.Air = PlaceEmitter(chamber, "Updraft air", air, position, false);
		chamber.Updrafts.push_back(updraft);
	}

	void PortalEndless::AddToy(Chamber& chamber, const glm::vec3& position, bool cube)
	{
		constexpr glm::vec3 Colors[] = { { 0.55f, 0.8f, 1.0f }, { 0.75f, 0.2f, 0.35f }, { 0.35f, 0.75f, 0.4f }, { 0.6f, 0.45f, 0.9f } };
		const bool ball = !cube && chamber.Random() % 2u == 0;
		const float size = cube ? CubeSize : Roll(chamber, 0.4f, 0.65f);
		const glm::vec3 color = Colors[chamber.Random() % std::size(Colors)];
		const glm::vec3 home = At(chamber, position + glm::vec3(0.0f, size * 0.5f + 0.05f, 0.0f));

		// Once there is a floor. Toys are too light for a plate.
		chamber.Finishing.push_back(
			[this, cube, ball, size, color, home]()
			{
				if (props.size() >= MaxProps)
				{
					return;
				}

				if (cube)
				{
					const std::uint32_t material = CubeMaterial();
					props[AddProp("Cube", false, home, glm::vec3(size), CubeMass, &material)].Color = CubeColor;
				}
				else
				{
					const std::uint32_t material = GetMaterial(std::format("Toy {:.2f} {:.2f} {}", color.r, color.g, ball), color,
						ball ? 0.9f : 0.0f, ball ? 0.18f : 0.4f);
					props[AddProp(ball ? "Ball" : "Block", ball, home, glm::vec3(size), 8.0f, &material)].Color = color;
				}
			});
	}

	void PortalEndless::AddVent(Chamber& chamber, const Arena::Device& device)
	{
		const glm::vec3 in = FromArena(chamber, device.From);
		const glm::vec3 inward = Arena::Along(device.Way);
		const glm::vec3 out = FromArena(chamber, device.To);
		const glm::vec3 outward = Arena::Along(device.OutWay);
		Vent vent;
		vent.Mouth = At(chamber, in);
		vent.Normal = Along(chamber, inward);
		vent.Out = At(chamber, FromArena(chamber, device.Outlet()));
		vent.OutNormal = Along(chamber, outward);
		vent.Throw = Along(chamber, device.Velocity);
		vent.Needs = device.Needs;
		AddTube(chamber, vent, device);

		if (HasRenderer())
		{
			auto& render = *GetRenderServices();
			vent.Fan = Place(chamber, "Vent fan", RotorMesh(render), Steel(), in - inward * 0.35f, glm::vec3(1.8f), inward);
			vent.OutFan = Place(chamber, "Vent fan", RotorMesh(render), Steel(), out - outward * 0.35f, glm::vec3(1.8f), outward);
		}

		// Dust that is drawn in from all around, and blown out.
		ParticleEmitterDesc dust;
		dust.Capacity = 1400;
		dust.Rate = 620.0f;
		dust.Shape = ParticleShape::Sphere;
		dust.ShapeExtent = { 9.0f, 0.0f, 0.0f };
		dust.DirectionMode = ParticleDirection::Inward;
		dust.SpeedMin = 7.0f;
		dust.SpeedMax = 15.0f;
		dust.Gravity = { 0.0f, 0.0f, 0.0f };
		dust.LifetimeMin = 0.4f;
		dust.LifetimeMax = 0.75f;
		dust.SizeMin = 0.012f;
		dust.SizeMax = 0.035f;
		dust.Facing = ParticleFacing::Velocity;
		dust.Material = ParticleMaterial::Spark;
		dust.Stretch = 0.5f;
		dust.ColorOverLife = Fading(glm::mix(VentColor, glm::vec3(1.0f), 0.5f), 1.3f);
		vent.InDust = PlaceEmitter(chamber, "Vent dust", dust, in + inward * 0.4f, false);
		dust.Capacity = 700;
		dust.Rate = 300.0f;
		dust.Shape = ParticleShape::Disc;
		dust.ShapeExtent = { Arena::DuctRadius * 0.8f, 0.0f, 0.0f };
		dust.DirectionMode = ParticleDirection::Cone;
		dust.ConeAngle = 0.3f;
		dust.SpeedMin = 8.0f;
		dust.SpeedMax = 16.0f;
		dust.Drag = 1.2f;
		vent.OutDust = PlaceEmitter(chamber, "Vent blast", dust, out, false);
		GetRegistry().get<Engine::Transform>(vent.OutDust).SetRotation(RotationFromY(glm::normalize(vent.Throw)));
		PlaceLight(chamber, Engine::LightKind::Point, in + inward * 1.2f, VentColor, 12.0f, 7.0f, false);
		PlaceLight(chamber, Engine::LightKind::Point, out + outward * 0.4f, VentColor, 12.0f, 7.0f, false);
		chamber.Vents.push_back(std::move(vent));
	}

	void PortalEndless::AddTube(Chamber& chamber, Vent& vent, const Arena::Device& device)
	{
		constexpr float Bend = 1.1f;
		constexpr float Radius = Arena::DuctRadius;
		constexpr float Flare = 0.28f;
		constexpr float Plate = Arena::DuctWall * 0.5f;
		const std::vector<glm::vec3>& path = device.Path;
		std::vector<glm::vec3> corners;

		for (const glm::vec3& point : path)
		{
			corners.push_back(At(chamber, FromArena(chamber, point)));
		}

		// Round corners.
		for (std::size_t i = 0; i < corners.size(); ++i)
		{
			if (i == 0 || i + 1 == corners.size())
			{
				vent.Route.push_back(corners[i]);
				continue;
			}

			const glm::vec3 before = glm::normalize(corners[i] - corners[i - 1]);
			const glm::vec3 after = glm::normalize(corners[i + 1] - corners[i]);
			const glm::vec3 middle = corners[i] + (after - before) * Bend;

			for (int k = 0; k <= 10; ++k)
			{
				const float angle = glm::half_pi<float>() * float(k) / 10.0f;
				vent.Route.push_back(middle - after * (Bend * std::cos(angle)) + before * (Bend * std::sin(angle)));
			}
		}

		const std::vector<glm::vec3> tube = vent.Route;
		vent.Route.push_back(vent.Out);

		for (std::size_t i = 0; i < vent.Route.size(); ++i)
		{
			vent.Lengths.push_back(i == 0 ? 0.0f : vent.Lengths.back() + glm::distance(vent.Route[i], vent.Route[i - 1]));
		}

		// Hollow to what rides through it: walls around each straight piece, and around each
		// corner where nothing joins it.
		if (auto* world = GetPhysicsWorld())
		{
			if (!world->IsMaterialValid(bridgeMaterial))
			{
				bridgeMaterial = world->CreateMaterial({});
			}

			const auto addWall = [&](const glm::vec3& middle, const glm::vec3& half)
			{
				Engine::ShapeDesc shape;
				shape.Box.HalfExtents = half;
				Engine::BodyDesc body;
				body.Motion = Engine::MotionType::Static;
				body.Shape = world->CreateShape(shape, bridgeMaterial);
				body.Pose = { middle, glm::quat(1.0f, 0.0f, 0.0f, 0.0f) };
				body.Collision.Layer = PortalLayers::Bridges;
				vent.Shapes.push_back(body.Shape);
				vent.Bodies.push_back(world->CreateBody(body));
			};

			for (std::size_t i = 0; i < corners.size(); ++i)
			{
				const bool first = i == 0;
				const bool last = i + 1 == corners.size();

				for (int axis = 0; axis < 3; ++axis)
				{
					for (const float sign : { -1.0f, 1.0f })
					{
						glm::vec3 out(0.0f);
						out[axis] = sign;

						if (!first && !last && glm::dot(out, glm::normalize(corners[i - 1] - corners[i])) < 0.9f
							&& glm::dot(out, glm::normalize(corners[i + 1] - corners[i])) < 0.9f)
						{
							addWall(corners[i] + out * (Radius + Plate), glm::vec3(Radius) + glm::abs(out) * (Plate - Radius));
						}

						if (last)
						{
							continue;
						}

						const glm::vec3 along = glm::normalize(corners[i + 1] - corners[i]);

						if (std::abs(glm::dot(out, along)) < 0.1f)
						{
							const glm::vec3 from = corners[i] + along * (first ? 0.0f : Radius);
							const glm::vec3 to = corners[i + 1] - along * (i + 2 == corners.size() ? 0.0f : Radius);
							const glm::vec3 half = glm::vec3(Radius) + glm::abs(out) * (Plate - Radius)
								+ glm::abs(along) * (glm::distance(from, to) * 0.5f - Radius);
							addWall((from + to) * 0.5f + out * (Radius + Plate), half);
						}
					}
				}
			}
		}

		if (!HasRenderer())
		{
			return;
		}

		auto& render = *GetRenderServices();
		const auto add = [&](const char* name, const Shapes::MeshData& data, std::uint32_t material, const glm::vec3& at)
		{
			const std::string mesh = std::format("Portals/{} {} {}", name, chamber.Index, chamber.Meshes.size());
			chamber.Entities.push_back(
				SpawnMesh(*this, { name, render.Meshes->Register(mesh, data), material, at, glm::vec3(1.0f), glm::quat(1.0f, 0.0f, 0.0f, 0.0f) }));
			chamber.Meshes.push_back(mesh);
			++partMeshes[mesh];
		};
		const auto spawn = [&](const char* name, Engine::MeshLibrary::MeshHandle mesh, std::uint32_t material, const glm::vec3& at,
								const glm::vec3& scale, const glm::vec3& facing)
		{
			const entt::entity entity = SpawnMesh(*this, { name, mesh, material, at, scale, RotationFromY(facing) });
			chamber.Entities.push_back(entity);
			return entity;
		};

		const std::uint32_t glass = Material(*render.Materials, "Vent glass", glm::vec3(0.6f, 0.8f, 0.7f), 0.0f, 0.06f,
			VentColor * 0.02f, Engine::MaterialBlend::Transparent, 0.15f);
		const auto straight = [](float)
		{
			return Radius;
		};
		add("Vent tube", SweepTube(tube, straight, false), glass, tube.front());

		// Both ends widen, like trumpets.
		for (const bool mouth : { true, false })
		{
			const glm::vec3 end = mouth ? corners.front() : corners.back();
			const glm::vec3 facing = mouth ? vent.Normal : vent.OutNormal;
			std::vector<glm::vec3> line;

			for (int i = 0; i <= 8; ++i)
			{
				line.push_back(end + facing * (Flare * (float(i) / 4.0f - 1.0f)));
			}

			const auto widening = [](float length)
			{
				const float t = length / (Flare * 2.0f);
				return Radius + 0.02f + 0.3f * t * t;
			};
			add("Vent flare", SweepTube(line, widening, false), Steel(), line.front());
			add("Vent flare", SweepTube(line, widening, true), Steel(), line.front());
			const float rim = widening(Flare * 2.0f) * 2.0f;
			spawn("Vent rim", RingMesh(render), Glow(VentColor, 3.0f), line.back(), { rim, 1.6f, rim }, facing);
		}

		// Collars where it bends, and along the straight pieces.
		const std::uint32_t steel = Steel();
		const float length = vent.Lengths[vent.Lengths.size() - 2];

		for (std::size_t i = 0; i + 1 < corners.size(); ++i)
		{
			const glm::vec3 along = glm::normalize(corners[i + 1] - corners[i]);
			const float from = i == 0 ? Flare : Bend;
			const float to = glm::distance(corners[i], corners[i + 1]) - (i + 2 == corners.size() ? Flare : Bend);
			const int count = std::max(int(std::round((to - from) / 2.6f)), 1);

			for (int k = 0; k <= count; ++k)
			{
				const glm::vec3 at = corners[i] + along * glm::mix(from, to, float(k) / float(count));
				spawn("Vent collar", RingMesh(render), steel, at, { Radius * 2.03f, 2.6f, Radius * 2.03f }, along);
			}

			// What holds it: arms from the walls, and rods from the ceiling.
			const glm::vec3 a = path[i];
			const glm::vec3 b = path[i + 1];
			const glm::vec3 size = glm::abs(b - a);

			if (size.y > 1.0f)
			{
				const int way = Arena::Opposite(i < 2 ? device.Way : device.OutWay);

				for (float y = std::min(a.y, b.y) + Bend + 0.3f; y < std::max(a.y, b.y) - Bend; y += 4.0f)
				{
					const float gap = Arena::DuctFromWall - Radius;
					const glm::vec3 wall = Arena::Along(way);
					const glm::vec3 arm = glm::vec3(0.16f) + glm::abs(wall) * (gap - 0.12f);
					Place(chamber, "Vent arm", GetMesh(Engine::BuiltinMesh::Cube), steel,
						FromArena(chamber, glm::vec3(a.x, y, a.z) + wall * (Radius + gap * 0.5f)), arm);
				}
			}
			else if (i > 0 && i + 2 < path.size())
			{
				const int rods = std::max(int(std::max(size.x, size.z) / 8.0f), 1);

				for (int k = 0; k < rods; ++k)
				{
					const glm::vec3 at = glm::mix(a, b, (float(k) + 0.5f) / float(rods));
					const float ceiling = float(chamber.Plan.At(Arena::CellOf(at)).Ceiling);
					const float bottom = at.y + Radius;

					if (ceiling > bottom + 0.1f)
					{
						Place(chamber, "Vent rod", GetMesh(Engine::BuiltinMesh::Cylinder), steel,
							FromArena(chamber, { at.x, (ceiling + bottom) * 0.5f, at.z }), { 0.1f, ceiling - bottom, 0.1f });
					}
				}
			}
		}

		for (int i = 0; i < std::clamp(int(length / 4.0f), 2, 12); ++i)
		{
			vent.Pulses.push_back(spawn("Vent pulse", RingMesh(render), Glow(VentColor, 2.2f), Parked,
				{ Radius * 1.93f, 1.0f, Radius * 1.93f }, { 0.0f, 1.0f, 0.0f }));
		}
	}

	void PortalEndless::AddBasket(Chamber& chamber, const glm::vec3& position, std::size_t source)
	{
		const glm::vec3 color = SignalColor(source);
		const auto cube = GetMesh(Engine::BuiltinMesh::Cube);

		// Low walls that lean out would need their own colliders. These stand straight, with a
		// bright rim to aim at.
		for (const float side : { -1.0f, 1.0f })
		{
			for (const bool alongX : { true, false })
			{
				const glm::vec3 offset = alongX ? glm::vec3(0.0f, 0.0f, side * BasketHalf) : glm::vec3(side * BasketHalf, 0.0f, 0.0f);
				const float length = BasketHalf * 2.0f + (alongX ? 0.12f : -0.12f);
				const glm::vec3 size = alongX ? glm::vec3(length, BasketHeight, 0.12f) : glm::vec3(0.12f, BasketHeight, length);
				const entt::entity wall =
					Place(chamber, "Basket", cube, Steel(), position + offset + glm::vec3(0, BasketHeight * 0.5f, 0), size);
				AddBoxBody(*this, wall, Engine::RigidbodyType::Kinematic, glm::vec3(0.5f));
				Place(chamber, "Basket rim", cube, Glow(color), position + offset + glm::vec3(0, BasketHeight + 0.03f, 0),
					{ size.x, 0.06f, size.z });
			}
		}

		Place(chamber, "Basket floor", cube, GetMaterial(std::format("Basket {}", source), color * 0.2f, 0.0f, 0.4f, color * 0.5f),
			position + glm::vec3(0, 0.02f, 0), { BasketHalf * 1.8f, 0.04f, BasketHalf * 1.8f });

		PlaceLight(chamber, Engine::LightKind::Point, position + glm::vec3(0, 1.6f, 0), color, 14.0f, 7.0f, false);
		chamber.Baskets.push_back({ At(chamber, position), source });
	}

} // namespace Game
