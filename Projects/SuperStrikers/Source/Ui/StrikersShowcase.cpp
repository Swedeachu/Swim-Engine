#include "Ui/StrikersShowcase.h"

#include "Engine/Components/Light.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/SceneShapes.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Art/GroundParts.h"
#include "GameFiles.h"
#include "GroundScene.h"
#include "Sim/Teams.h"
#include "Ui/StrikersKit.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace SuperStrikers
{

	namespace
	{

		glm::vec3 Linear(std::uint32_t colour)
		{
			const auto part = [&](int shift) { return std::pow(static_cast<float>((colour >> shift) & 0xffu) / 255.0f, 2.2f); };
			return { part(16), part(8), part(0) };
		}

	} // namespace

	void Showcase::Light(Engine::Scene& scene)
	{
		if (const auto document = ReadMenuScene())
		{
			ApplyMenuLook(scene, *document);
		}
	}

	void Showcase::Build(Engine::Scene& scene)
	{
		teams = { -1, -1 };
		time = 0.0f;
		placed = shownOnce = asked = thick = false;
		const auto document = ReadMenuScene();
		stage = document ? ReadMenuStage(*document) : MenuStage{};

		if (auto* render = scene.GetRenderServices(); document && render && render->HasRenderer())
		{
			backdrop.Start(scene, GetGroundTypes(), GetGameFiles(), *document, Engine::IsSceneryRecord);
		}
	}

	void Showcase::Colour(Engine::Scene& scene)
	{
		for (const auto& [entity, lamp, light] : scene.GetRegistry().view<MenuLamp, Engine::Light>().each())
		{
			// One on show: its own two colours, one from each side.
			const bool other = lamp.Second && teams[1] < 0;
			const int team = lamp.Second && !other ? teams[1] : teams[0];

			if (lamp.Accent || other)
			{
				light.Color = team >= 0 ? Linear(Kit::Hex(GetTeam(team).Accent)) : glm::vec3(0.8f, 0.2f, 0.15f);
			}
			else
			{
				light.Color = team >= 0 ? Linear(Kit::TeamColour(team)) : glm::vec3(0.6f, 0.75f, 0.1f);
			}
		}
	}

	void Showcase::Show(Engine::Scene& scene, int first, int second, int slot)
	{
		if (teams[0] == first && teams[1] == second && slots == slot && shownOnce)
		{
			return;
		}

		auto* render = scene.GetRenderServices();
		const std::array<int, 2> before = teams;
		const int slotBefore = slots;
		teams = { first, second };
		slots = slot;
		Colour(scene);

		if (!render || !render->HasRenderer())
		{
			return;
		}

		Cast::Prepare(scene, first, second >= 0 ? second : first);

		for (const std::size_t i : { std::size_t{ 0 }, std::size_t{ 1 } })
		{
			if (shownOnce && teams[i] == before[i] && (i == 1 || slots == slotBefore))
			{
				continue;
			}

			figures[i].Destroy(scene);

			if (teams[i] >= 0)
			{
				figures[i].Spawn(scene, teams[i], i == 0 ? slots : 1, glm::vec3(0.0f), 0.0f);
			}
		}

		shownOnce = true;
		Stand();
	}

	void Showcase::Play(Action action, int variant) { figures[0].Play(action, variant); }

	bool Showcase::Ready(Engine::Scene& scene) const
	{
		const auto* render = scene.GetRenderServices();

		if (!render || !render->HasRenderer())
		{
			return true;
		}

		return backdrop.IsReady() && (teams[0] < 0 || Cast::Ready(teams[0], slots)) && (teams[1] < 0 || Cast::Ready(teams[1], 1));
	}

	// Where they stand depends on how many there are.
	void Showcase::Stand()
	{
		const bool two = teams[1] >= 0;
		const MenuStage::Place& first = stage.Places[static_cast<std::size_t>(two ? MenuSpot::Left : MenuSpot::Alone)];
		const MenuStage::Place& second = stage.Places[static_cast<std::size_t>(MenuSpot::Right)];
		figures[0].Place(first.Position, first.Heading);
		figures[1].Place(second.Position, second.Heading);
	}

	void Showcase::Update(Engine::Scene& scene, float realDt, Shot shot)
	{
		time += realDt;
		backdrop.Update();

		if (!thick && !backdrop.IsEmpty() && backdrop.IsReady())
		{
			// The bars of the cage are thin, and a shadow leaves out what is thin from far off.
			for (const auto& [entity, parts] : scene.GetRegistry().view<Engine::ModelShapeParts>().each())
			{
				for (const entt::entity part : parts.Entities)
				{
					scene.GetRegistry().patch<Engine::MeshRenderer>(part, [](Engine::MeshRenderer& renderer) { renderer.LodBias = WholeShadow; });
				}

				thick = true;
			}
		}

		if (auto* render = scene.GetRenderServices(); render && render->HasRenderer())
		{
			// The graphics card was let go of (another graphics profile): what they wore went with it.
			if (const std::uint64_t now = render->Ui ? render->Ui->GetSerial() : 0; now != serial)
			{
				const bool again = serial != 0 && shownOnce;
				serial = now;

				if (again)
				{
					const std::array<int, 2> who = teams;
					teams = { -1, -1 };
					shownOnce = false;
					Show(scene, who[0], who[1], slots);
				}
			}

			// Those asked for first, then all the others, so that going through them never waits.
			if (Cast::Update(scene) && !asked && Ready(scene))
			{
				asked = true;
				Cast::PrepareAll(scene);
			}
		}

		for (ShowFigure& figure : figures)
		{
			if (figure.Spawned())
			{
				figure.Update(scene, realDt);
			}
		}

		const MenuStage::View& want = stage.Views[static_cast<std::size_t>(shot)];

		// Glides from one to the next; never quite still.
		const float ease = placed ? 1.0f - std::exp(-realDt * 9.0f) : 1.0f;
		eye = glm::mix(eye, want.Eye, ease);
		target = glm::mix(target, want.Target, ease);
		fieldOfView = glm::mix(fieldOfView, want.FieldOfView, ease);
		shotNow = shot;

		if (auto* cameras = scene.GetCameraSystem())
		{
			const glm::vec3 drift(0.07f * std::sin(time * 0.31f), 0.03f * std::sin(time * 0.23f), 0.0f);
			cameras->GetCamera().SetFieldOfView(fieldOfView);
			cameras->GetCamera().LookAt(eye + drift, target);

			if (!placed)
			{
				cameras->RequestCameraCut();
			}
		}

		placed = true;
	}

	void Showcase::Destroy(Engine::Scene& scene)
	{
		for (ShowFigure& figure : figures)
		{
			figure.Destroy(scene);
		}

		backdrop.Stop();
		asked = shownOnce = false;
		teams = { -1, -1 };
		placed = false;
	}

} // namespace SuperStrikers
