#include "Behaviors/TentacleAnimator.h"

#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"
#include "Tools/AssetBaker/AssetBaker.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

// Makes the Sandbox's own files: `SandboxBaker`, or Build > Make Assets.
namespace
{

	using Color = std::array<std::uint8_t, 4>;

	template <typename Paint> Swim::Tooling::Image MakePicture(int size, Paint paint)
	{
		Swim::Tooling::Image image;
		image.Width = image.Height = static_cast<std::uint32_t>(size);

		for (int y = 0; y < size; ++y)
		{
			for (int x = 0; x < size; ++x)
			{
				const Color color = paint(x, y);
				image.Rgba.insert(image.Rgba.end(), color.begin(), color.end());
			}
		}

		return image;
	}

	void AddTentacle(Swim::AssetBaker::ModelBuilder& model)
	{
		using Sandbox::TentacleAnimator;
		constexpr float Segment = TentacleAnimator::FileHeight / float(TentacleAnimator::Joints);
		std::vector<std::uint32_t> joints;

		for (std::uint32_t i = 0; i < TentacleAnimator::Joints; ++i)
		{
			joints.push_back(model.AddNode("Joint " + std::to_string(i + 1), Swim::AssetBaker::None, { 0.0f, i == 0 ? 0.0f : Segment, 0.0f },
				glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f), i == 0 ? Swim::AssetBaker::None : joints.back()));
		}

		const auto mesh = Engine::ProceduralMeshes::MakeSkinnedColumn(0.22f, TentacleAnimator::FileHeight, TentacleAnimator::Joints, 20, 5);
		const auto skin = model.AddSkin("Tentacle", joints);
		model.SetSkin(model.AddNode("Tentacle", model.AddMesh("Tentacle", mesh, model.AddMaterial("Tentacle", { 0.402f, 0.045f, 0.188f, 1.0f }, 0.1f, 0.35f))), skin);
	}

	// A green stem with leaves and a red bloom; white where there is nothing.
	Color PaintFlower(int x, int y)
	{
		const bool stem = x == 7 && y >= 6;
		const bool leaf = (y == 10 && x >= 4 && x <= 6) || (y == 12 && x >= 8 && x <= 10);
		const bool bloom = (x - 7) * (x - 7) + (y - 4) * (y - 4) <= 5;
		return bloom ? Color{ 200, 30, 30, 255 } : stem || leaf ? Color{ 40, 130, 40, 255 } : Color{ 255, 255, 255, 0 };
	}

	Color PaintFrame(int x, int y)
	{
		const int edge = std::min(std::min(x, y), std::min(23 - x, 23 - y));
		return edge < 2 ? Color{ 250, 200, 90, 255 } : edge < 8 && (x + y) % 4 < 2 ? Color{ 170, 110, 40, 255 } : Color{ 40, 45, 70, 255 };
	}

	Color PaintSkin(int x, int y) { return (x / 4 + y / 4) % 2 != 0 ? Color{ 70, 120, 200, 255 } : Color{ 235, 190, 150, 255 }; }

	Color PaintCrosshair(int x, int y) { return x == 7 || x == 8 || y == 7 || y == 8 ? Color{ 255, 255, 255, 255 } : Color{ 0, 0, 0, 0 }; }

} // namespace

void Bake(Swim::AssetBaker::Baker& baker)
{
	baker.AddModel(Sandbox::TentacleAnimator::File, AddTentacle);
	baker.AddPicture("Textures/Flower.png", [] { return MakePicture(16, PaintFlower); });
	baker.AddPicture("Textures/Showcase/Frame.png", [] { return MakePicture(24, PaintFrame); });
	baker.AddPicture("Textures/Showcase/Skin.png", [] { return MakePicture(16, PaintSkin); });
	baker.AddPicture("Textures/Showcase/Crosshair.png", [] { return MakePicture(16, PaintCrosshair); });
	baker.AddText("Materials/Flower.swimmat",
		[]
		{
			return std::string(R"({
  "BaseColor": { "Color": [1, 1, 1, 1] },
  "BaseColorTexture": { "Asset": "Textures/Flower.png" },
  "DoubleSided": true,
  "Roughness": { "Float": 0.4 },
  "Sampling": { "Enum": "Pixels" },
  "Surface": { "Enum": "Cut Out" }
}
)");
		});
}
