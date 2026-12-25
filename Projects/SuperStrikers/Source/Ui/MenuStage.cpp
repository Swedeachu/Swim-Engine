#include "Ui/MenuStage.h"

#include "GameFiles.h"
#include "GroundScene.h"

#include "Engine/Components/CameraComponent.h"
#include "Engine/Systems/Project/ProjectFiles.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <vector>

namespace SuperStrikers
{

	namespace
	{

		constexpr const char* SceneFile = "Scenes/Menu.swimscene";
		constexpr const char* CaptainName = "Menu Captain";
		constexpr const char* LampName = "Menu Lamp";
		constexpr const char* ViewName = "Menu View";

		std::shared_ptr<const Engine::SceneDocument>& Played()
		{
			static std::shared_ptr<const Engine::SceneDocument> document;
			return document;
		}

		template <typename T> bool ReadPart(const Engine::EntityRecord& record, const char* type, T& value)
		{
			const Engine::ComponentRecord* found = record.Find(type);

			if (found)
			{
				GetGroundTypes().Find(type)->Write(&value, found->Fields);
			}

			return found != nullptr;
		}

		MenuStage::Place PlaceOf(const glm::mat4& world)
		{
			const glm::vec3 ahead = -glm::vec3(world[2]);
			return { glm::vec3(world[3]), std::atan2(ahead.z, ahead.x) };
		}

	} // namespace

	void RegisterMenuTypes(Engine::TypeRegistry& types)
	{
		using Engine::FieldFlags;
		types.Component<MenuCaptain>(CaptainName, { .Category = "Strikers", .Tooltip = "Where a captain stands behind the menus, looking along -Z." })
			.Field("Spot", &MenuCaptain::Spot, { .Tooltip = "Alone, or one of two who face each other.", .Choices = { "Alone", "Left", "Right" } })
			.Field("Club", &MenuCaptain::Club, { .Tooltip = "Who is shown here while editing: the number of a file in Assets/Clubs. The game shows whoever is picked.", .Min = 0, .Max = TeamCount - 1 })
			.Field("Preview", &MenuCaptain::Preview, { .Tooltip = "Shown while editing." });
		types.Component<MenuLamp>(LampName, { .Category = "Strikers", .Tooltip = "The light beside it takes a colour of whoever is on show in the menu." })
			.Field("Second", &MenuLamp::Second, { .Tooltip = "Of the second of two. With one captain alone it is their other colour." })
			.Field("Accent", &MenuLamp::Accent, { .Tooltip = "The club's accent, not its main colour." });
		types.Component<MenuView>(ViewName, { .Category = "Strikers", .Tooltip = "The camera beside it is the menu's view for these pages." })
			.Field("Shot", &MenuView::Shot, { .Tooltip = "Title: the first page. Pick: choosing a captain. Versus: two of them. Quiet: pages full of text. Winner: the results.", .Choices = { "Title", "Pick", "Versus", "Quiet", "Winner" } });
	}

	bool IsMenuStage(const Engine::SceneDocument& document)
	{
		return std::any_of(document.GetEntities().begin(), document.GetEntities().end(), [](const Engine::EntityRecord& record) { return record.Find(CaptainName) || record.Find(ViewName); });
	}

	MenuStage ReadMenuStage(const Engine::SceneDocument& document)
	{
		MenuStage stage;

		for (const Engine::EntityRecord& record : document.GetEntities())
		{
			if (!document.IsEnabled(record.Id))
			{
				continue;
			}

			MenuCaptain captain;
			MenuView view;

			if (ReadPart(record, CaptainName, captain))
			{
				stage.Places[static_cast<std::size_t>(captain.Spot)] = PlaceOf(Engine::GetWorldMatrix(document, record));
			}

			if (Engine::CameraComponent camera; ReadPart(record, ViewName, view) && ReadPart(record, "Camera", camera))
			{
				const glm::mat4 world = Engine::GetWorldMatrix(document, record);
				const glm::vec3 eye(world[3]);
				const glm::vec3 ahead = -glm::normalize(glm::vec3(world[2]));
				// As far off as where the captains stand, so that it turns about them from one to the next.
				const float away = ahead.z < -0.05f && eye.z > 0.5f ? -eye.z / ahead.z : 5.0f;
				stage.Views[static_cast<std::size_t>(view.Shot)] = { eye, eye + ahead * away, camera.FieldOfView };
			}
		}

		return stage;
	}

	std::shared_ptr<const Engine::SceneDocument> ReadMenuScene()
	{
		if (Played())
		{
			return Played();
		}

		std::string error;
		const auto files = GetGameFiles();

		if (auto read = files ? files->ReadScene(SceneFile, &error) : std::nullopt)
		{
			return std::make_shared<const Engine::SceneDocument>(std::move(*read));
		}

		if (files)
		{
			std::cerr << "[Strikers] " << SceneFile << ": " << error << '\n';
		}

		return nullptr;
	}

	void ForgetMenuScene() { Played().reset(); }

	void ApplyMenuLook(Engine::Scene& scene, const Engine::SceneDocument& document)
	{
		for (const char* name : { "Sky", "Look" })
		{
			const Engine::TypeDesc* type = GetGroundTypes().Find(name);

			if (const auto* found = document.Settings.Find(name); found && type && type->Apply)
			{
				const std::shared_ptr<void> value = type->Make();
				type->Write(value.get(), found->Fields);
				type->Apply({ scene, scene.GetContent(), true, SceneFile }, value.get());
			}
		}

		if (auto* render = scene.GetRenderServices(); render && render->Settings)
		{
			render->Settings->MotionBlur.Enabled = false;
			render->Settings->Post.Exposure.MinEv100 = 1.0f; // The night stays a night.
		}
	}

	// --- Edited -----------------------------------------------------------------------

	void MenuPreview::Update(const Engine::SceneDocument& document, std::uint64_t revision, double dt)
	{
		auto* render = scene.GetRenderServices();

		if (!render || !render->HasRenderer() || !content || !content->GetFiles())
		{
			return;
		}

		if (!IsMenuStage(document))
		{
			Leave();
			return;
		}

		// A club's colours may be changed while its captain is looked at.
		if (const auto now = std::chrono::steady_clock::now(); now - filesRead >= std::chrono::seconds(1))
		{
			filesRead = now;
			SetGameFiles(content->GetFiles());
			ReloadClubs([this](const std::string& path) { return content->GetFields(path); });
		}

		if (!entered)
		{
			entered = true;
			look.Enter(scene);
			ApplyMenuLook(scene, document);
		}

		const Engine::GameGraphics::FrameScope graphics(scene, true);

		if (revision != readRevision || clubs != GetClubsVersion())
		{
			const bool dress = clubs != GetClubsVersion();
			readRevision = revision;
			clubs = GetClubsVersion();
			std::array<Shown, MenuSpotCount> wanted;

			for (const Engine::EntityRecord& record : document.GetEntities())
			{
				MenuCaptain captain;

				if (document.IsEnabled(record.Id) && ReadPart(record, CaptainName, captain) && captain.Preview)
				{
					wanted[static_cast<std::size_t>(captain.Spot)] = { captain, PlaceOf(Engine::GetWorldMatrix(document, record)), true };
				}
			}

			for (std::size_t i = 0; i < MenuSpotCount; ++i)
			{
				const Shown& want = wanted[i];

				if (!want.There)
				{
					figures[i].Destroy(scene);
				}
				else if (dress || !shown[i].There || shown[i].Who.Club != want.Who.Club)
				{
					figures[i].Spawn(scene, want.Who.Club, 1, want.Where.Position, want.Where.Heading);
				}
				else
				{
					figures[i].Place(want.Where.Position, want.Where.Heading);
				}
			}

			shown = wanted;
			waiting = -1;
		}

		// Two at a time, as for a match.
		std::vector<int> missing;

		for (const Shown& one : shown)
		{
			if (one.There && !Cast::Ready(one.Who.Club, 1))
			{
				missing.push_back(one.Who.Club);
			}
		}

		if (missing.empty())
		{
			waiting = -1;
		}
		else if (std::find(missing.begin(), missing.end(), waiting) == missing.end())
		{
			waiting = missing.front();
			Cast::Prepare(scene, missing.front(), missing.back());
		}

		Cast::Update(scene);

		for (ShowFigure& figure : figures)
		{
			if (figure.Spawned())
			{
				figure.Update(scene, static_cast<float>(GetMotion(dt)));
			}
		}
	}

	void MenuPreview::Leave()
	{
		for (ShowFigure& figure : figures)
		{
			figure.Destroy(scene);
		}

		shown = {};
		readRevision = ~0ull;

		if (entered)
		{
			look.Leave(scene);
			entered = false;
		}
	}

	std::string MenuPreview::GetStatus() const { return waiting >= 0 ? "Dressing the captains" : ""; }

	// --- Played -----------------------------------------------------------------------

	void MenuPlay::Update(const Engine::SceneDocument& document, std::uint64_t, double)
	{
		if (!kept && IsMenuStage(document))
		{
			Played() = std::make_shared<const Engine::SceneDocument>(document);
		}

		kept = true;
	}

} // namespace SuperStrikers
