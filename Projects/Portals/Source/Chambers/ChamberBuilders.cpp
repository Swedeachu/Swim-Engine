#include "Chambers/ChamberBuilders.h"

#include "Chambers/ChamberTypes.h"

#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Runtime/LoadingScreen.h"
#include "Engine/Systems/Renderer/Features/MurkSurfaces.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"

#include <algorithm>
#include <memory>
#include <utility>

namespace Portals
{

	namespace
	{

		constexpr double Quiet = 0.25; // Seconds without a change before a part gets its own mesh.

		bool HasRenderer(const Engine::Scene& scene)
		{
			const auto* render = scene.GetRenderServices();
			return render && render->HasRenderer();
		}

		bool IsSame(const Part& a, const Part& b) { return a.Kind == b.Kind && a.Min == b.Min && a.Max == b.Max && a.Rotation == b.Rotation; }

	} // namespace

	ChamberPreview::ChamberPreview(const Engine::TypeContext& context) : scene(context.Target) {}

	void ChamberPreview::Update(const Engine::SceneDocument& document, std::uint64_t revision, double dt)
	{
		time += dt;

		if (revision != checked)
		{
			checked = revision;
			problems.clear();
			bool isChamber = false;
			int first = 0;

			for (const Engine::EntityRecord& record : document.GetEntities())
			{
				if (!document.IsEnabled(record.Id))
				{
					continue;
				}

				if (const auto* start = record.Find("Chamber Start"))
				{
					const auto* value = Engine::FindField(start->Fields, "First");
					first += value && value->AsBool(false) ? 1 : 0;
					isChamber = true;
				}

				isChamber = isChamber || record.Find("Chamber Part");

				if (const auto* plate = record.Find("Chamber Plate"))
				{
					const auto* door = Engine::FindField(plate->Fields, "Door");
					const auto* target = door ? document.Find(door->AsEntity()) : nullptr;

					if (!target || target->Id == 0 || !target->Find("Chamber Door"))
					{
						problems.push_back(record.Name + ": its Door is no entity with a Chamber Door, so nothing opens.");
					}
				}

				if (record.Find("Chamber Prop") && (!record.Find("Rigidbody") || !record.Find("Mesh")))
				{
					problems.push_back(record.Name + ": a Chamber Prop needs a Mesh and a Rigidbody.");
				}
			}

			if (isChamber && first != 1)
			{
				problems.push_back(first == 0 ? "No Chamber Start has First on, so the game does not know where to begin."
											  : "More than one Chamber Start has First on.");
			}
		}

		if (!HasRenderer(scene))
		{
			return;
		}

		ShowParts();
		ShowWater(GetMotion(dt));
	}

	void ChamberPreview::ShowParts()
	{
		auto& registry = scene.GetRegistry();
		const auto view = registry.view<ChamberPart, Engine::Transform, Engine::MeshRenderer>();

		if (view.begin() == view.end() && parts.empty())
		{
			return; // Not a chamber.
		}

		auto& render = *scene.GetRenderServices();

		const auto materials = GetPartMaterials(scene);

		for (auto& [entity, shown] : parts)
		{
			shown.Seen = false;
		}

		std::vector<std::pair<entt::entity, Engine::MeshRendererPart>> changed;

		for (const auto [entity, kind, transform, renderer] : view.each())
		{
			const glm::vec3 centre = transform.GetWorldPosition(registry);
			const glm::vec3 half = glm::abs(transform.GetWorldScale(registry)) * 0.5f;
			const Part part{ kind.Kind, centre - half, centre + half, transform.GetWorldRotation(registry) };
			auto [found, isNew] = parts.try_emplace(entity);
			Shown& shown = found->second;
			shown.Seen = true;

			if (isNew || !IsSame(shown.Is, part))
			{
				Forget(shown);
				shown.Is = part;
				shown.Since = isNew ? time - Quiet : time;
			}

			// The cube until it has been left alone, or each step of a drag would leave a mesh behind.
			if (shown.Mesh.empty() && time - shown.Since >= Quiet)
			{
				shown.Mesh = RegisterUnitPart(render, part);
				++meshes[shown.Mesh];
			}

			if (renderer.Parts.size() != 1)
			{
				continue;
			}

			Engine::MeshRendererPart wanted{ shown.Mesh.empty() ? render.Meshes->Get(Engine::BuiltinMesh::Cube) : render.Meshes->Find(shown.Mesh),
				materials[static_cast<std::size_t>(part.Kind)] };

			if (!(renderer.Parts[0] == wanted))
			{
				changed.emplace_back(entity, wanted);
			}
		}

		for (const auto& [entity, wanted] : changed)
		{
			registry.patch<Engine::MeshRenderer>(entity,
				[&wanted](Engine::MeshRenderer& renderer)
				{
					renderer.Parts[0] = wanted;
				});
		}

		std::erase_if(parts,
			[this](auto& item)
			{
				if (!item.second.Seen)
				{
					Forget(item.second);
				}

				return !item.second.Seen;
			});
	}

	void ChamberPreview::ShowWater(double dt)
	{
		auto& registry = scene.GetRegistry();
		const auto view = registry.view<ChamberWater, Engine::Transform>();

		if (!water && view.begin() != view.end())
		{
			water = std::make_shared<Engine::MurkSurfaces>();
			scene.GetRenderServices()->Renderer->AddFeature(water);
		}

		if (!water)
		{
			return;
		}

		water->Time += static_cast<float>(dt);
		water->Pools.clear();

		for (const auto [entity, pool, transform] : view.each())
		{
			const glm::vec3 at = transform.GetWorldPosition(registry);
			const glm::vec3 half = glm::abs(transform.GetWorldScale(registry)) * 0.5f;
			water->Pools.push_back({ { at.x - half.x, at.z - half.z }, { at.x + half.x, at.z + half.z }, at.y });
		}
	}

	void ChamberPreview::Forget(Shown& shown)
	{
		if (const auto uses = meshes.find(shown.Mesh); uses != meshes.end() && --uses->second == 0)
		{
			scene.GetRenderServices()->Meshes->Unregister(shown.Mesh);
			meshes.erase(uses);
		}

		shown.Mesh.clear();
	}

	void ChamberPreview::Leave()
	{
		if (!HasRenderer(scene))
		{
			return;
		}

		for (auto& [entity, shown] : parts)
		{
			Forget(shown);
		}

		parts.clear();

		if (water)
		{
			water->Pools.clear();
			scene.GetRenderServices()->Renderer->RemoveFeature(water.get());
			water.reset();
		}
	}

	void ChamberPlay::Update(const Engine::SceneDocument& document, std::uint64_t, double)
	{
		if (std::exchange(started, true))
		{
			return;
		}

		for (const Engine::EntityRecord& record : document.GetEntities())
		{
			const bool endless = record.Find("Endless Chambers");

			if (document.IsEnabled(record.Id) && (endless || record.Find("Chamber Start")))
			{
				SetPlayedScene(std::make_shared<const Engine::SceneDocument>(document));
				Engine::LoadingScreen::CoverAtOnce();
				scene.DispatchCommand((endless ? "load PortalEndless " : "load PortalLab ") + document.Name);
				return;
			}
		}
	}

} // namespace Portals
