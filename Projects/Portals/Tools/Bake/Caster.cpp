#include "Tools/Bake/Bake.h"

#include "Chambers/PortalArt.h"
#include "Scenes/PortalSceneShared.h"

#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"

#include <glm/gtc/quaternion.hpp>

#include <cstdint>

namespace Portals::Bake
{

	void AddCaster(Swim::AssetBaker::Baker& baker)
	{
		using namespace PortalSceneDetail;
		AddMaterial(baker, "Caster Frame", Plain({ 0.5f, 0.34f, 0.2f }, 1.0f, 0.3f));
		AddMaterial(baker, "Caster Shell", Plain({ 0.74f, 0.73f, 0.7f }, 0.0f, 0.22f));
		AddMaterial(baker, "Caster Core", Plain(glm::vec3(0.02f), 0.0f, 0.4f, (RiftColors[0] + RiftColors[1]) * 2.4f));

		for (std::size_t i = 0; i < RiftColors.size(); ++i)
		{
			const std::string letter = i == 0 ? "A" : "B";
			AddMaterial(baker, "Coil " + letter, Plain(glm::vec3(0.02f), 0.0f, 0.4f, RiftColors[i] * 5.0f));
			AddMaterial(baker, "Bolt " + letter, Plain(glm::vec3(0.02f), 0.0f, 0.5f, glm::mix(RiftColors[i], glm::vec3(1.0f), 0.35f) * 16.0f));
		}

		baker.AddModel(CasterFile,
			[](Swim::AssetBaker::ModelBuilder& model)
			{
				namespace Shapes = Engine::ProceduralMeshes;
				const auto add = [&model](const char* name, const Shapes::MeshData& mesh, const char* material)
				{
					model.AddNode(name, model.AddMesh(name, mesh, model.AddMaterial(material)));
				};

				// A tuning fork: a pale shell on a bronze spine with a grip, a core that glows between
				// two prongs, and lit coils on each prong for its rift.
				const glm::mat3 ahead(glm::mat3_cast(glm::angleAxis(glm::radians(-90.0f), glm::vec3(1, 0, 0))));
				Shapes::MeshData frame;
				AppendMesh(frame, Shapes::MakeBox({ 0.022f, 0.014f, 0.13f }), { 0.0f, -0.034f, 0.04f });
				AppendMesh(frame, Shapes::MakeCapsule(0.019f, 0.09f, 18, 6), CasterGrip + glm::vec3(0.0f, -0.015f, 0.01f),
					glm::mat3_cast(glm::angleAxis(0.25f, glm::vec3(1, 0, 0))));
				AppendMesh(frame, Shapes::MakeTorus(0.06f, 0.009f, 36, 12), { 0.0f, 0.0f, -0.055f }, ahead);
				AppendMesh(frame, Shapes::MakeTorus(0.05f, 0.007f, 36, 12), { 0.0f, 0.0f, 0.13f }, ahead);
				AppendMesh(frame, Shapes::MakeBox({ 0.085f, 0.014f, 0.018f }), { 0.0f, 0.0f, -0.07f });

				for (const float side : { -1.0f, 1.0f })
				{
					AppendMesh(frame, Shapes::MakeCapsule(0.013f, 0.26f, 18, 6), { side * 0.075f, 0.0f, -0.19f }, ahead);
					AppendMesh(frame, Shapes::MakeSphere(0.02f, 20, 12), { side * 0.075f, 0.0f, -0.07f });
					AppendMesh(frame, Shapes::MakeCone(0.016f, 0.05f, 18), { side * 0.075f, 0.0f, -0.35f }, ahead);
				}

				Shapes::MeshData shell;
				AppendMesh(shell, Shapes::MakeCapsule(0.052f, 0.12f, 32, 12), { 0.0f, 0.004f, 0.045f }, ahead);
				AppendMesh(shell, Shapes::MakeBox({ 0.007f, 0.012f, 0.075f }), { 0.0f, 0.06f, 0.045f });

				Shapes::MeshData core;
				AppendMesh(core, Shapes::MakeSphere(0.028f, 24, 14), { 0.0f, 0.0f, -0.085f });

				add("Frame", frame, "Materials/Caster Frame.swimmat");
				add("Shell", shell, "Materials/Caster Shell.swimmat");
				add("Core", core, "Materials/Caster Core.swimmat");

				for (std::size_t i = 0; i < RiftColors.size(); ++i)
				{
					Shapes::MeshData coils;

					for (int ring = 0; ring < 3; ++ring)
					{
						AppendMesh(coils, Shapes::MakeTorus(0.024f, 0.006f, 24, 10), { i == 0 ? -0.075f : 0.075f, 0.0f, -0.16f - 0.05f * float(ring) }, ahead);
					}

					add(i == 0 ? "Coil A" : "Coil B", coils, i == 0 ? "Materials/Coil A.swimmat" : "Materials/Coil B.swimmat");
				}
			});
	}

} // namespace Portals::Bake
