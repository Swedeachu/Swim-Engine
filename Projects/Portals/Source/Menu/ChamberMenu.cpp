#include "Menu/ChamberMenu.h"

#include "Engine/Runtime/UiPage.h"
#include "Engine/Runtime/Volumes.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/UI/UiDocument.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace Portals
{

	int ChamberMenu::Init()
	{
		Engine::ApplyVolume(*scene);
		const auto& registry = scene->GetRegistry();
		std::vector<entt::entity> choices;

		for (const entt::entity one : registry.view<MenuChoice>())
		{
			choices.push_back(one);
		}

		std::sort(choices.begin(), choices.end(),
			[this](entt::entity a, entt::entity b)
			{
				return scene->GetSerializedEntityId(a).Value < scene->GetSerializedEntityId(b).Value;
			});

		page = std::make_shared<Engine::UiPage>(*scene, "Assets/Ui/Menu.swimprefab");
		Engine::UiView& view = page->GetView();
		view.SetText("Title", Title);
		view.SetText("Text", Text);
		view.Repeat("Choice", choices.size());

		for (std::size_t i = 0; i < choices.size(); ++i)
		{
			const MenuChoice& choice = registry.get<MenuChoice>(choices[i]);
			Engine::UiView& card = view.GetRow("Choice", i);
			card.SetText("Name", choice.Title);
			card.SetText("About", choice.Text);
			card.OnClick("", [this, command = "load " + choice.Scene + " " + choice.Title] { chosen = command; });

			// The border in its own colour, where the prefab lights it up.
			if (const auto node = card.Find(""))
			{
				auto rules = page->GetDocument()->GetStateRules(node);

				for (auto& rule : rules)
				{
					if (rule.Visual.BorderColor)
					{
						rule.Visual.BorderColor = Swim::UI::UiColor{ choice.Color.r, choice.Color.g, choice.Color.b, 1.0f };
					}
				}

				page->GetDocument()->SetStateRules(node, std::move(rules));
			}
		}

		view.OnClick("Quit", [this] { chosen = "quit"; });
		return 0;
	}

	int ChamberMenu::Exit()
	{
		page.reset();
		return 0;
	}

	void ChamberMenu::Update(double dt)
	{
		page->Update(static_cast<float>(dt));

		if (!chosen.empty())
		{
			scene->DispatchCommand(std::exchange(chosen, {}));
		}
	}

	void RegisterMenuTypes(Engine::TypeRegistry& types)
	{
		types.Behavior<ChamberMenu>("Chamber Menu", { .Category = "Portals", .Tooltip = "The first screen, with a card for each Menu Choice of the scene." })
			.Field("Title", &ChamberMenu::Title)
			.Field("Text", &ChamberMenu::Text);
		types.Component<MenuChoice>("Menu Choice", { .Category = "Portals" })
			.Field("Title", &MenuChoice::Title)
			.Field("Text", &MenuChoice::Text)
			.Field("Scene", &MenuChoice::Scene, { .Tooltip = "Such as Scenes/PortalLab.swimscene." })
			.Field("Color", &MenuChoice::Color, { .Tooltip = "Of the card under the pointer.", .Flags = Engine::FieldFlags::Color });
	}

} // namespace Portals
