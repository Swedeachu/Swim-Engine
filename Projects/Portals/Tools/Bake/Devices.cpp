#include "Tools/Bake/Bake.h"

#include "Chambers/PortalArt.h"
#include "Scenes/PortalEndlessShared.h"

#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cmath>
#include <cstdint>

namespace Portals::Bake
{

	namespace
	{

		namespace Shapes = Engine::ProceduralMeshes;
		using PortalEndlessDetail::BladeLength;
		constexpr glm::vec3 Up{ 0.0f, 1.0f, 0.0f };

		// 1 m across, around Y.
		Shapes::MeshData Ring()
		{
			return Shapes::MakeTorus(0.5f, 0.018f, 96, 14);
		}

		// The same with claws that reach in and up, so it shows when it turns.
		Shapes::MeshData Rotor()
		{
			Shapes::MeshData data;
			AppendMesh(data, Shapes::MakeTorus(0.5f, 0.026f, 72, 12), glm::vec3(0.0f));

			for (int i = 0; i < 3; ++i)
			{
				const glm::mat3 turn = glm::mat3_cast(glm::angleAxis(glm::radians(120.0f * float(i)), glm::vec3(0, 1, 0)));
				AppendMesh(data, Shapes::MakeBox({ 0.05f, 0.04f, 0.1f }), turn * glm::vec3(0.0f, 0.0f, 0.44f), turn);
				AppendMesh(data, Shapes::MakeBox({ 0.035f, 0.1f, 0.02f }), turn * glm::vec3(0.0f, 0.1f, 0.37f), turn);
			}

			return data;
		}

		// What streams come out of: a heavy ring with nine petals that lean out of it, like a
		// crown. 1 m across at its ring.
		Shapes::MeshData Crown()
		{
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

			return data;
		}

		// What turns inside it: eleven blades, set at an angle between a hub and a rim.
		Shapes::MeshData Turbine()
		{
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

			return data;
		}

		// 1 m across and tall, without ends, so nothing lies in the same plane as them.
		Shapes::MeshData Tube()
		{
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
			return data;
		}

		// A sixth of a hatch: hinged at the origin, its point toward -Z. Six of them meet
		// without overlapping.
		Shapes::MeshData Blade()
		{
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
			return data;
		}

		// Three arrowheads toward +Z, about 1 m long in all.
		Shapes::MeshData Arrows()
		{
			Shapes::MeshData data;

			for (const float tip : { 0.45f, 0.15f, -0.15f })
			{
				for (const float side : { -1.0f, 1.0f })
				{
					AppendMesh(data, Shapes::MakeBox({ 0.19f, 0.01f, 0.035f }), { side * 0.13f, 0.0f, tip - 0.13f },
						glm::mat3_cast(glm::angleAxis(glm::radians(side * 45.0f), glm::vec3(0, 1, 0))));
				}
			}

			return data;
		}

		// Fills a unit cube: a foot, a column and a broad head with a fin.
		Shapes::MeshData Sentry()
		{
			Shapes::MeshData data;
			AppendMesh(data, Shapes::MakeBox({ 0.5f, 0.05f, 0.5f }), { 0.0f, -0.45f, 0.0f });
			AppendMesh(data, Shapes::MakeBox({ 0.36f, 0.04f, 0.36f }), { 0.0f, -0.36f, 0.0f });
			AppendMesh(data, Shapes::MakeBox({ 0.26f, 0.25f, 0.3f }), { 0.0f, -0.07f, 0.0f });
			AppendMesh(data, Shapes::MakeBox({ 0.46f, 0.15f, 0.46f }), { 0.0f, 0.32f, 0.0f });
			AppendMesh(data, Shapes::MakeBox({ 0.3f, 0.09f, 0.04f }), { 0.0f, 0.33f, 0.46f });
			AppendMesh(data, Shapes::MakeBox({ 0.06f, 0.03f, 0.4f }), { 0.0f, 0.47f, -0.05f });
			return data;
		}

		// A bush about half a metre tall.
		Shapes::MeshData Bush()
		{
			Shapes::MeshData data;

			for (int i = 0; i < 46; ++i)
			{
				const float lean = 0.15f + 1.15f * float(i) / 46.0f;
				const float length = 0.28f + 0.1f * float(i % 3);
				const glm::mat3 turn =
					glm::mat3_cast(glm::angleAxis(2.4f * float(i), Up) * glm::angleAxis(lean, glm::vec3(1.0f, 0.0f, 0.0f)));
				AppendMesh(data, Shapes::MakeBox({ 0.035f, length, 0.004f }), turn * glm::vec3(0.0f, length, 0.0f), turn);
			}

			return data;
		}

	} // namespace

	void AddDevices(Swim::AssetBaker::Baker& baker)
	{
		baker.AddModelFolder(DevicesFolder,
			[](Swim::AssetBaker::ModelBuilder& model)
			{
				const std::uint32_t steel = model.AddMaterial("Materials/Steel.swimmat");
				const auto add = [&model](const char* name, const Shapes::MeshData& mesh, std::uint32_t material)
				{
					model.AddNode(name, model.AddMesh(name, mesh, material));
				};
				add("Ring", Ring(), steel);
				add("Rotor", Rotor(), steel);
				add("Crown", Crown(), steel);
				add("Turbine", Turbine(), steel);
				add("Tube", Tube(), model.AddMaterial("Materials/Dispenser Glass.swimmat"));
				add("Blade", Blade(), model.AddMaterial("Materials/Dispenser Blade.swimmat"));
				add("Arrows", Arrows(), model.AddMaterial("Materials/Lamp.swimmat"));
				add("Sentry", Sentry(), model.AddMaterial("Materials/Sentry.swimmat"));
				add("Bush", Bush(), model.AddMaterial("Materials/Leaves.swimmat"));
			});
	}

} // namespace Portals::Bake
