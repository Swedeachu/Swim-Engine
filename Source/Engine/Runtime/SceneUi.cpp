#include "Engine/Runtime/SceneUi.h"

#include "Engine/Components/UiCanvas.h"
#include "Engine/Components/UiElements.h"
#include "Engine/Runtime/UiLibrary.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Runtime/UiView.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"

#include <algorithm>
#include <map>
#include <memory>

namespace Engine
{

	namespace
	{

		struct Shown
		{
			std::shared_ptr<Swim::UI::UiDocument> Document;
			std::unique_ptr<UiView> View;
			std::uint64_t Revision = 0;
			bool Read = false;
		};

		struct State
		{
			State() = default;

			State(const State&) = delete; // The registry would ask for copies.

			State& operator=(const State&) = delete;

			std::map<entt::entity, Shown> All;
		};

		bool IsCanvas(Scene& scene, entt::entity entity)
		{
			auto& registry = scene.GetRegistry();

			if (registry.all_of<UiScreen>(entity))
			{
				return true;
			}

			for (entt::entity at = scene.GetParent(entity); scene.IsValid(at); at = scene.GetParent(at))
			{
				if (registry.any_of<UiScreen, UiElement>(at))
				{
					return false;
				}
			}

			return true;
		}

	} // namespace

	UiCanvas MakeUiCanvas(const UiScreen& screen, const std::shared_ptr<Swim::UI::UiDocument>& document)
	{
		UiCanvas canvas;
		canvas.Document = document;
		canvas.Mode = screen.Space == UiSpace::Screen ? Swim::UI::UiCanvasMode::Screen
			: screen.Space == UiSpace::World		  ? Swim::UI::UiCanvasMode::WorldPanel
													  : Swim::UI::UiCanvasMode::Billboard;
		const bool world = screen.Space != UiSpace::Screen;
		canvas.Size = world ? Swim::UI::UiPoint{ screen.Size.x, screen.Size.y } : Swim::UI::UiPoint{};
		canvas.ReferenceWidth = world ? 0.0f : screen.Reference.x;
		canvas.ReferenceHeight = world ? 0.0f : screen.Reference.y;
		canvas.UnitsPerPixel = screen.UnitsPerPixel;
		canvas.DepthTest = screen.DepthTest;
		canvas.Order = screen.Order;
		canvas.Interactive = screen.Interactive;
		canvas.Visible = screen.Visible;
		return canvas;
	}

	void UpdateSceneUi(Scene& scene, float seconds)
	{
		const RenderServices* render = scene.GetRenderServices();
		UiLibrary* library = render && render->Ui ? render->Ui->GetLibrary() : nullptr;
		auto& registry = scene.GetRegistry();

		if (!library || (registry.view<UiElement>().empty() && registry.view<UiScreen>().empty() && !registry.ctx().contains<State>()))
		{
			return;
		}

		State& state = registry.ctx().emplace<State>();
		const auto* given = registry.ctx().find<SceneUiOptions>();
		const SceneUiOptions options = given ? *given : SceneUiOptions();
		std::vector<entt::entity> wanted;

		for (const entt::entity entity : registry.view<UiScreen>())
		{
			wanted.push_back(entity);
		}

		for (const entt::entity entity : registry.view<UiElement>(entt::exclude<UiScreen>))
		{
			if (IsCanvas(scene, entity))
			{
				wanted.push_back(entity);
			}
		}

		for (auto it = state.All.begin(); it != state.All.end();)
		{
			if (std::find(wanted.begin(), wanted.end(), it->first) != wanted.end())
			{
				++it;
				continue;
			}

			if (scene.IsValid(it->first))
			{
				registry.remove<UiCanvas>(it->first);
			}

			it = state.All.erase(it);
		}

		for (const entt::entity entity : wanted)
		{
			Shown& shown = state.All[entity];
			const bool isNew = !shown.View;

			if (isNew)
			{
				shown.Document = render->Ui->CreateDocument();
				Swim::UI::UiStyle all;
				all.Width = Swim::UI::UiLength::Percent(1.0f);
				all.Height = Swim::UI::UiLength::Percent(1.0f);
				all.Flow = Swim::UI::UiFlow::Overlay;
				shown.Document->SetStyle(shown.Document->GetRoot(), all);
				shown.View = std::make_unique<UiView>(shown.Document, shown.Document->GetRoot(), *library);
			}

			if (options.Document && options.Types)
			{
				const std::uint64_t id = scene.GetSerializedEntityId(entity).Value;

				if (id != 0 && (!shown.Read || shown.Revision != options.Revision))
				{
					shown.Read = true;
					shown.Revision = options.Revision;
					UiParts parts = ReadUiParts(*options.Document, *options.Types, id);

					if (!(parts == shown.View->GetParts()))
					{
						shown.View->SetParts(std::move(parts));
					}
				}
			}
			else if (UiParts parts = ReadUiParts(scene, entity); !(parts == shown.View->GetParts()))
			{
				shown.View->SetParts(std::move(parts));
			}

			UiCanvas canvas = MakeUiCanvas(shown.View->GetParts().Screen, shown.Document);
			canvas.Interactive = canvas.Interactive && options.Interactive;
			canvas.Visible = canvas.Visible && options.Visible;
			registry.emplace_or_replace<UiCanvas>(entity, canvas);
			shown.View->SetLooping(options.Looping);

			if (isNew && !options.Document)
			{
				shown.View->Show();
			}

			shown.View->Update(seconds);
		}
	}

	UiView* GetSceneUi(Scene& scene, entt::entity entity)
	{
		State* state = scene.GetRegistry().ctx().find<State>();
		const auto found = state ? state->All.find(entity) : std::map<entt::entity, Shown>::iterator();
		return state && found != state->All.end() ? found->second.View.get() : nullptr;
	}

	std::vector<entt::entity> GetSceneUis(Scene& scene)
	{
		std::vector<entt::entity> all;

		if (const State* state = scene.GetRegistry().ctx().find<State>())
		{
			for (const auto& [entity, shown] : state->All)
			{
				all.push_back(entity);
			}
		}

		return all;
	}

} // namespace Engine
