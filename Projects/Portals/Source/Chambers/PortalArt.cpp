#include "Chambers/PortalArt.h"

#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/SceneFile/SceneContent.h"

#include <algorithm>
#include <format>

namespace Portals
{

	namespace
	{

		constexpr const char* PartMaterials[PartKindCount] = { "White Pane", "Black Pane", "Aluminium", "Coolant", "Lamp" };

		std::string GetFile(std::string_view material) { return "Materials/" + std::string(material) + ".swimmat"; }

		// Null when nothing is drawn.
		Engine::SceneContent* GetArt(const Engine::Scene& scene)
		{
			const auto* render = scene.GetRenderServices();
			return render && render->HasRenderer() ? scene.GetContent() : nullptr;
		}

	} // namespace

	void StartArt(Engine::Scene& scene)
	{
		if (auto* content = GetArt(scene))
		{
			content->GetKit(DevicesFolder);
			content->GetKit(FittingsFolder);
			content->GetKit(CasterFile);
			GetPartMaterials(scene);
			GetCoverMaterial(scene, CoverKind::Frost);
			GetCoverMaterial(scene, CoverKind::Ivy);
		}
	}

	float UpdateArt(Engine::Scene& scene)
	{
		constexpr float Files = 15.0f; // Three models, and the pictures of five materials with some shared.
		auto* content = GetArt(scene);

		if (!content)
		{
			return 1.0f;
		}

		content->Update(scene);
		const auto pending = content->GetPendingCount();
		return pending == 0 ? 1.0f : std::clamp(1.0f - float(pending) / Files, 0.0f, 0.99f);
	}

	Engine::MeshLibrary::MeshHandle GetShape(const Engine::Scene& scene, std::string_view name)
	{
		auto* content = GetArt(scene);
		const Engine::ModelKit* kit = content ? content->GetKit(DevicesFolder) : nullptr;
		const Engine::ModelPiece* piece = kit ? kit->Find(name) : nullptr;
		return piece && !piece->Parts.empty() ? piece->Parts.front().Mesh : Engine::MeshLibrary::MeshHandle{};
	}

	const Engine::ModelPiece* GetFitting(const Engine::Scene& scene, std::string_view name)
	{
		auto* content = GetArt(scene);
		const Engine::ModelKit* kit = content ? content->GetKit(FittingsFolder) : nullptr;
		return kit ? kit->Find(name) : nullptr;
	}

	std::uint32_t GetMaterialFile(const Engine::Scene& scene, std::string_view name)
	{
		auto* content = GetArt(scene);
		return content ? content->GetMaterial(GetFile(name)) : 0;
	}

	std::array<std::uint32_t, PartKindCount> GetPartMaterials(const Engine::Scene& scene)
	{
		std::array<std::uint32_t, PartKindCount> materials{};
		std::ranges::transform(PartMaterials, materials.begin(), [&scene](const char* name) { return GetMaterialFile(scene, name); });
		return materials;
	}

	std::uint32_t GetPaneMaterial(const Engine::Scene& scene, PartKind kind, const glm::vec3& color)
	{
		const std::string file = GetFile(PartMaterials[static_cast<std::size_t>(kind)]);
		auto* content = GetArt(scene);
		Engine::MaterialDesc desc;

		if (!content || !content->GetMaterialDesc(file, desc))
		{
			return content ? content->GetMaterial(file) : 0;
		}

		desc.Name = std::format("{} {:.3f} {:.3f} {:.3f}", file, color.r, color.g, color.b);
		desc.BaseColor = { color.r, color.g, color.b, 1.0f };
		return scene.GetRenderServices()->Materials->GetOrCreate(desc);
	}

	std::uint32_t GetCoverMaterial(const Engine::Scene& scene, CoverKind kind) { return GetMaterialFile(scene, kind == CoverKind::Frost ? "Frost" : "Ivy"); }

} // namespace Portals
