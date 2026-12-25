#include "City/ManCatArt.h"

#include "Cast/ManCatMoves.h"
#include "City/ManCatLook.h"

#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"

#include <algorithm>
#include <string>

namespace ManCat
{

	namespace
	{

		constexpr const char* PropsFolder = "Models/Props";
		constexpr const char* CastNames[] = { "Hero", "Cape", "Thug", "BatThug", "Ninja" }; // The first two are the reel's.
		constexpr const char* Materials[] = { "Cast/Ice", "Props/Rope", "Props/Hook", "Props/AimMark", "Props/FightRing" };

		std::size_t mostPending = 0; // Of the load that is going on.

		std::string GetCastFile(std::string_view name) { return "Models/Cast/" + std::string(name) + ".glb"; }

		// Null when nothing is drawn.
		Engine::SceneContent* GetArt(Engine::Scene& scene)
		{
			const auto* render = scene.GetRenderServices();
			return render && render->HasRenderer() ? scene.GetContent() : nullptr;
		}

	} // namespace

	const char* GetModelName(Look look)
	{
		switch (look)
		{
		case Look::Hero: return "Hero";
		case Look::BatThug: return "BatThug";
		case Look::Ninja: return "Ninja";
		default: return "Thug";
		}
	}

	const Engine::ModelPiece::Skinned* GetSkin(Engine::Scene& scene, std::string_view model, std::string_view part)
	{
		auto* content = GetArt(scene);
		const Engine::ModelKit* kit = content ? content->GetKit(GetCastFile(model)) : nullptr;
		const Engine::ModelPiece* piece = kit ? kit->Find(part) : nullptr;
		return piece && !piece->Skins.empty() ? &piece->Skins.front() : nullptr;
	}

	const Engine::MeshRendererPart* GetProp(Engine::Scene& scene, std::string_view name)
	{
		auto* content = GetArt(scene);
		const Engine::ModelKit* kit = content ? content->GetKit(PropsFolder) : nullptr;
		const Engine::ModelPiece* piece = kit ? kit->Find(name) : nullptr;
		return piece && !piece->Parts.empty() ? &piece->Parts.front() : nullptr;
	}

	std::uint32_t GetMaterial(Engine::Scene& scene, std::string_view name)
	{
		auto* content = GetArt(scene);
		return content ? content->GetMaterial("Materials/" + std::string(name) + ".swimmat") : 0;
	}

	void StartContent(Engine::Scene& scene, const Engine::SceneDocument* city)
	{
		PrepareMoves(scene.GetProjectFiles());
		auto* content = GetArt(scene);

		if (!content)
		{
			return;
		}

		mostPending = 0;
		content->SetSkyPicture(SkyPicture);

		for (const char* name : CastNames)
		{
			content->GetKit(GetCastFile(name));
		}

		content->GetKit(PropsFolder);

		for (const char* name : Materials)
		{
			GetMaterial(scene, name);
		}

		if (!city)
		{
			return;
		}

		for (const Engine::EntityRecord& record : city->GetEntities())
		{
			const Engine::ComponentRecord* model = record.Find("Model");

			if (const Engine::Value* file = model ? Engine::FindField(model->Fields, "File") : nullptr)
			{
				content->Preload(file->AsString());
			}
		}
	}

	bool AreCharactersThere(Engine::Scene& scene)
	{
		auto* content = GetArt(scene);
		return !content || (GetSkin(scene, CastNames[0], "Body") && GetSkin(scene, CastNames[1], "Cape") && content->SetSkyPicture(SkyPicture));
	}

	bool UpdateContent(Engine::Scene& scene)
	{
		auto* content = GetArt(scene);

		if (!content)
		{
			return true;
		}

		const std::size_t pending = content->GetPendingCount();
		mostPending = std::max(mostPending, pending);

		if (pending > 0)
		{
			return false;
		}

		const Engine::MeshLibrary& library = *scene.GetRenderServices()->Meshes;
		return library.GetResidentMeshCount() == library.GetRequestedMeshCount() && library.GetResidentTextureCount() == library.GetRequestedTextureCount();
	}

	float GetContentProgress(Engine::Scene& scene)
	{
		const auto* content = GetArt(scene);
		return content && mostPending > 0 ? 1.0f - float(content->GetPendingCount()) / float(mostPending) : 1.0f;
	}

	void FinishContent(Engine::Scene& scene, const Engine::SceneDocument* city)
	{
		StartContent(scene, city);

		if (auto* content = GetArt(scene))
		{
			content->Finish(scene);
		}
	}

} // namespace ManCat
