#include "Game/Scenes/RacingMenu.h"
#include "Game/GameGraphics.h"

#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Components/Light.h"
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Components/UiCanvas.h"
#include "Engine/Input/InputSystem.h"
#include "Engine/Platform/FileSystem.h"
#include "Engine/Systems/Audio/AudioSystem.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/UI/UiWidgets.h"
#include "Game/DemoMenu.h"
#include "Game/ScreenSwipe.h"
#include "Game/Racing/CourseFile.h"
#include "Game/Racing/RaceAudio.h"
#include "Game/Racing/RaceCommands.h"
#include "Game/Racing/PreparedTrack.h"
#include "Game/Racing/RaceFonts.h"
#include "Game/Racing/RaceProgress.h"
#include "Game/Racing/RaceLoadingCard.h"
#include "Game/Racing/RaceSounds.h"
#include "Game/Racing/RacingContent.h"
#include "Game/Racing/Track.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>

namespace Game
{

	using namespace Racing;
	using namespace Swim::UI;

	namespace
	{

		constexpr std::uint32_t Yellow = 0xffd21f;
		constexpr std::uint32_t Orange = 0xff7a12;
		constexpr std::uint32_t White = 0xf4f1ea;
		constexpr std::uint32_t Grey = 0xa9a49a;
		constexpr std::uint32_t Dark = 0x0b0a09;
		constexpr std::uint32_t Gold = 0xf2c14e;

		const glm::vec3 ReelOrigin(1000.0f, 0.0f, 0.0f); // No further than it must be: a float has the more digits left.

		constexpr float TrafficLevels[] = { 0.0f, 0.5f, 1.0f, 1.5f, 2.0f };
		constexpr const char* TrafficNames[] = { "OFF", "LIGHT", "NORMAL", "HEAVY", "RUSH HOUR" };

		int Wrap(int value, int count) { return ((value % count) + count) % count; }

		std::string Upper(std::string text)
		{
			for (char& c : text)
			{
				c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
			}

			return text;
		}

		int TrafficIndex(float density)
		{
			int best = 0;

			for (int i = 0; i < 5; ++i)
			{
				if (std::abs(TrafficLevels[i] - density) < std::abs(TrafficLevels[best] - density))
				{
					best = i;
				}
			}

			return best;
		}

		const char* SceneryWord(Scenery kind)
		{
			switch (kind)
			{
			case Scenery::City:
				return "DOWNTOWN";
			case Scenery::Harbor:
				return "DOCKLANDS";
			case Scenery::Canyon:
				return "DESERT";
			case Scenery::Alpine:
				return "MOUNTAINS";
			case Scenery::Eastern:
				return "OLD TOWN";
			case Scenery::Tropical:
				return "COAST";
			case Scenery::Refinery:
				return "OIL WORKS";
			case Scenery::Forest:
				return "VALLEY";
			case Scenery::Italian:
				return "HILL COUNTRY";
			case Scenery::Freeway:
				return "INTERSTATE";
			}

			return "";
		}

		void Box(Engine::Scene& scene, Engine::RenderServices& render, const glm::vec3& centre, const glm::vec3& size, std::uint32_t material,
			Engine::BuiltinMesh mesh = Engine::BuiltinMesh::Cube)
		{
			const entt::entity entity = scene.CreateEntity("Garage");
			scene.AddComponent<Engine::Transform>(entity, Engine::Transform(centre, size));
			Engine::MeshRenderer renderer;
			renderer.Parts.push_back({ render.Meshes->Get(mesh), material });
			renderer.Flags = Swim::Render::RenderObjectFlags::Visible | Swim::Render::RenderObjectFlags::CastShadows;
			scene.AddComponent<Engine::MeshRenderer>(entity, std::move(renderer));
		}

	} // namespace

	int RacingMenu::Init()
	{
		LoadTimer timer("menu");
		ApplyVolume(*this);
		const bool first = look.Enter(*this);
		const Graphics::FrameScope graphics(*this);
		time = 0.0f;
		leaving = toRace = false;
		editingFolder = false;
		// Back from a race (or the pause menu): always the title page, not where we left off.
		page = Page::Main;
		shownCarType = -1;
		trackPanel = {};
		CurrentSession().Autopilot = false; // A test-run switch for tools (racing_race), not a menu option.

		(void)first;
		BuildGarage();
		timer.Mark("garage");
		BuildUi();
		Music().Attach(*this);
		timer.Mark("ui and music");
		// Behind the menu: the reel, a long way from the garage.
		FindTrackPreview(0); // Starts on the maps.
		reel.Build(*this, Showreel::Mode::Title, ReelOrigin, CurrentSession().CarType, CurrentSession().Look, CurrentSession().Track);
		timer.Mark("reel");
		cardOpacity = cardTime = 0.0f;
		shownFor = 0;
		ScreenSwipe::Prepare(*this);
		timer.Mark("swipe");

		if (auto* render = GetRenderServices(); !reel.Complete() && render && render->HasRenderer() && render->Ui)
		{
			LoadingCard::Hold(*render->Ui, true, "RacingMenu"); // Until there is something to see behind the menu.
			LoadingCard::SetBacking(true);
			cardOpacity = 1.0f;
		}

		timer.Mark("card");
		garage = false;
		static bool titleShown = false;
		SetAttract(!titleShown);
		titleShown = true;

		if (const std::string wanted = TakeMenuPage(); !wanted.empty())
		{
			constexpr std::pair<const char*, Page> pages[] = { { "cup", Page::Cup }, { "track", Page::Track }, { "event", Page::Event }, { "car", Page::Car }, { "options", Page::Options },
				{ "graphics", Page::Graphics }, { "audio", Page::Audio } };
			SetAttract(false);

			for (const auto& [name, which] : pages)
			{
				page = wanted == name ? which : page;
			}
		}

		Rebuild();
		timer.Mark("rows");
		return 0;
	}

	void RacingMenu::ShowGarage(bool on)
	{
		garage = on;
		reel.ShowLook(*this, !on);

		if (auto* render = GetRenderServices(); on && render && render->Settings)
		{
			// A garage under bright work lamps, the car lit like a showroom.
			auto& settings = *render->Settings;
			// The street's grade and haze stay outside.
			settings.ScreenSpace.Fog.Enabled = false;
			settings.MotionBlur.Enabled = false;
			settings.Effects = decltype(settings.Effects){};
			settings.Grade = decltype(settings.Grade){};
			settings.Post.Grading = decltype(settings.Post.Grading){};
			settings.Post.Exposure.Compensation = 1.15f;
			settings.Post.Bloom = decltype(settings.Post.Bloom){};
			settings.SkyBackground = false;
			settings.ClearColor = { 0.03f, 0.028f, 0.026f };
			settings.EnvironmentIntensity = 0.8f;
			settings.Ambient = { 0.2f, 0.2f, 0.205f };
			settings.Post.ToneMap.Operator = Swim::Render::ToneMapper::Aces;
			settings.Post.Exposure.Mode = Swim::Render::ExposureMode::Automatic;
			// One car on a plain floor: there is time to trace every pixel, or the turntable's edge
			// shows as a saw in the doors.
			auto& ssr = settings.ScreenSpace.Reflections;
			ssr.HalfResolution = false;
			ssr.Stride = std::min(ssr.Stride, 1.5f);
			ssr.MaxSteps = std::max(ssr.MaxSteps, 64u);
			ssr.RefineSteps = std::max(ssr.RefineSteps, 6u);
			settings.Post.Exposure.MinEv100 = -2.0f;
			settings.Post.Bloom.Enabled = true;
			settings.Post.Bloom.Intensity = 0.1f;
			settings.Post.Grading.Contrast = 1.08f;
			settings.Post.Grading.Saturation = 1.15f;
			settings.Grade.Grain = 0.06f;
			settings.Effects.Vignette = 0.25f;
		}

		if (auto* cameras = GetCameraSystem(); on && cameras)
		{
			cameras->GetCamera().SetFieldOfView(40.0f);
			cameras->GetCamera().LookAt({ -3.2f, 2.0f, 9.5f }, { -1.35f, 0.95f, 0.0f });
			cameras->RequestCameraCut();
		}
	}

	void RacingMenu::SetAttract(bool on)
	{
		attract = on;

		if (!document)
		{
			return;
		}

		for (const auto& [node, visible] : { std::pair{ attractNode, on }, std::pair{ side, !on }, std::pair{ hintNode, !on } })
		{
			if (node && document->Contains(node))
			{
				auto style = document->GetStyle(node);
				style.Visible = visible;
				document->SetStyle(node, style);
			}
		}
	}

	void RacingMenu::BuildGarage()
	{
		const auto lamp = [&](const glm::vec3& position, const glm::vec3& color, float intensity, float range)
		{
			const entt::entity entity = CreateEntity("Garage lamp");
			AddComponent<Engine::Transform>(entity, Engine::Transform(position, glm::vec3(1.0f)));
			Engine::Light light;
			light.Color = { color.r, color.g, color.b };
			light.Intensity = intensity;
			light.Range = range;
			light.CastShadows = true;
			AddComponent<Engine::Light>(entity, light);
		};
		// White from above and from the camera's side, a warm and a cold edge from behind.
		lamp({ 0.5f, 4.4f, 1.5f }, { 1.0f, 0.97f, 0.92f }, 1500.0f, 18.0f);
		lamp({ -4.0f, 3.2f, 6.5f }, { 1.0f, 0.97f, 0.93f }, 1500.0f, 18.0f);
		lamp({ 5.5f, 2.6f, 5.0f }, { 1.0f, 0.66f, 0.4f }, 900.0f, 16.0f);
		lamp({ -3.0f, 2.8f, -4.0f }, { 0.5f, 0.65f, 1.0f }, 700.0f, 15.0f);

		auto* render = GetRenderServices();

		if (!render || !render->HasRenderer())
		{
			return;
		}

		const std::uint32_t floor = MakeColorMaterial(*render, "Garage floor", glm::vec3(0.12f, 0.115f, 0.11f), 0.0f, 0.55f);
		const std::uint32_t wall = MakeColorMaterial(*render, "Garage wall", glm::vec3(0.2f, 0.19f, 0.17f), 0.0f, 0.95f);
		const std::uint32_t steel = MakeColorMaterial(*render, "Garage steel", glm::vec3(0.35f, 0.35f, 0.37f), 1.0f, 0.4f);
		const std::uint32_t hazard = MakeColorMaterial(*render, "Garage hazard", glm::vec3(0.9f, 0.62f, 0.05f), 0.0f, 0.7f);
		const std::uint32_t tube = MakeColorMaterial(*render, "Garage tube", glm::vec3(0.1f), 0.0f, 0.5f, glm::vec3(6.0f, 5.0f, 4.0f));
		Box(*this, *render, { 0.0f, -0.5f, 0.0f }, { 60.0f, 1.0f, 60.0f }, floor);
		Box(*this, *render, { 0.0f, 5.0f, -7.0f }, { 40.0f, 10.0f, 0.5f }, wall);
		Box(*this, *render, { 9.0f, 5.0f, 0.0f }, { 0.5f, 10.0f, 30.0f }, wall);
		Box(*this, *render, { 0.6f, 0.06f, 0.0f }, { 6.2f, 0.12f, 6.2f }, steel, Engine::BuiltinMesh::Cylinder);
		Box(*this, *render, { 0.6f, 0.02f, 0.0f }, { 6.8f, 0.04f, 6.8f }, hazard, Engine::BuiltinMesh::Cylinder);

		// Strip lights over the turntable, end to end with the car, and light panels where the camera
		// does not look: they are what the paint reflects.
		for (int i = 0; i < 5; ++i)
		{
			Box(*this, *render, { -3.8f + float(i) * 2.2f, 5.6f, -0.5f }, { 0.3f, 0.08f, 9.0f }, tube);
		}

		const std::uint32_t panel = MakeColorMaterial(*render, "Garage panel", glm::vec3(0.1f), 0.0f, 0.5f, glm::vec3(16.0f, 16.5f, 17.5f));

		for (int i = 0; i < 4; ++i)
		{
			Box(*this, *render, { -7.0f + float(i) * 4.6f, 2.6f, 13.0f }, { 3.4f, 2.6f, 0.2f }, panel);
		}

		Box(*this, *render, { -11.0f, 2.4f, 0.0f }, { 0.2f, 1.2f, 12.0f }, panel);

		// Lines of light on the walls behind: the bonnet and the roof mirror these.
		const std::uint32_t line = MakeColorMaterial(*render, "Garage line", glm::vec3(0.1f), 0.0f, 0.5f, glm::vec3(9.0f, 9.6f, 11.0f));

		for (const float y : { 2.55f, 3.5f })
		{
			Box(*this, *render, { 1.5f, y, -6.7f }, { 14.0f, 0.09f, 0.08f }, line);
			Box(*this, *render, { 8.7f, y, 0.0f }, { 0.08f, 0.09f, 13.0f }, line);
		}

		// Tyre stacks and oil drums in the gloom.
		const std::uint32_t rubber = MakeColorMaterial(*render, "Garage rubber", glm::vec3(0.03f), 0.0f, 0.8f);
		const std::uint32_t drum = MakeColorMaterial(*render, "Garage drum", glm::vec3(0.45f, 0.12f, 0.06f), 0.6f, 0.6f);

		for (int i = 0; i < 4; ++i)
		{
			Box(*this, *render, { 6.5f, 0.2f + float(i) * 0.32f, -4.5f }, { 1.3f, 0.3f, 1.3f }, rubber, Engine::BuiltinMesh::Cylinder);
		}

		Box(*this, *render, { 7.2f, 0.45f, -2.6f }, { 0.8f, 0.9f, 0.8f }, drum, Engine::BuiltinMesh::Cylinder);
		Box(*this, *render, { 6.3f, 0.45f, -2.2f }, { 0.8f, 0.9f, 0.8f }, drum, Engine::BuiltinMesh::Cylinder);
	}

	void RacingMenu::ShowCarModel()
	{
		const Session& session = CurrentSession();

		if (session.CarType == shownCarType && session.Look == shownLook && car.Valid())
		{
			return;
		}

		shownCarType = session.CarType;
		shownLook = session.Look;
		car.SetMirrors(true); // The garage's lights slide over the paint.
		car.Spawn(*this, GetCarType(session.CarType).Style, session.Look);
	}

	void RacingMenu::BuildUi()
	{
		auto* render = GetRenderServices();

		if (!render || !render->Ui)
		{
			return;
		}

		auto& ui = *render->Ui;
		document = ui.CreateDocument();
		pendingArt.clear();
		hazardIndex = grungeIndex = 0;

		if (render->Meshes)
		{
			Racing::EnsureRaceArt(*render->Meshes);
		}

		UiStyle page;
		page.Width = page.Height = UiLength::Percent(1.0f);
		root = CreateStyledNode(*document, document->GetRoot(), page);

		// Hazard tape along the top and bottom of the screen.
		for (const float y : { 0.0f, 1.0f })
		{
			UiStyle tape;
			tape.Absolute = true;
			tape.AnchorMin = { 0.0f, y };
			tape.AnchorMax = { 1.0f, y };
			tape.Pivot = { 0.0f, y };
			tape.Height = UiLength::Pixels(18.0f);
			tape.Background = UiSrgbHex(Yellow);
			Art(CreateStyledNode(*document, root, tape), true, 1920.0f / (18.0f * 4.0f));
		}

		UiStyle sideStyle;
		sideStyle.Absolute = true;
		sideStyle.AnchorMin = { 0.0f, 0.0f };
		sideStyle.AnchorMax = { 0.0f, 1.0f };
		sideStyle.Width = UiLength::Pixels(700.0f);
		sideStyle.Padding = { 64, 48, 40, 48 };
		sideStyle.Gap = 8.0f;
		sideStyle.Background = UiSrgbHex(Dark, 0.94f);
		sideStyle.BackgroundEnd = UiSrgbHex(Dark, 0.0f);
		sideStyle.Gradient = UiGradient::Horizontal;
		const UiNodeId panel = CreateStyledNode(*document, root, sideStyle);
		side = panel;
		UiStyle logo;
		logo.TextColor = UiSrgbHex(0xe8361e);
		ArcadeLabel(*document, panel, RaceFonts(ui).Display, "TAKEDOWN RUSH", 84.0f, logo);
		logo.TextColor = UiSrgbHex(Yellow);
		UiStyle strap;
		strap.TextColor = UiSrgbHex(Gold);
		strap.Margin = { 4, 0, 0, 18 };
		ArcadeLabel(*document, panel, RaceFonts(ui).Label, "ARCADE CRASH RACING", 22.0f, strap);
		UiStyle holder;
		holder.Gap = 6.0f;
		content = CreateStyledNode(*document, panel, holder);

		UiStyle hint;
		hint.Absolute = true;
		hint.AnchorMin = hint.AnchorMax = { 0.0f, 1.0f };
		hint.Pivot = { 0.0f, 1.0f };
		hint.Offset = { 64.0f, -26.0f };
		hint.TextColor = UiSrgbHex(Grey);
		hintNode = ArcadeLabel(*document, root, RaceFonts(ui).Small, "ENTER / A: SELECT      BACKSPACE / B: BACK      LEFT RIGHT: CHANGE      PGUP PGDN / LB RB: SONGS", 17.0f, hint);
		UiStyle song;
		song.Absolute = true;
		song.AnchorMin = song.AnchorMax = { 1.0f, 0.0f };
		song.Pivot = { 1.0f, 0.0f };
		song.Offset = { -30.0f, 26.0f };
		song.TextColor = UiSrgbHex(White);
		songLabel = ArcadeLabel(*document, root, RaceFonts(ui).Small, "", 18.0f, song);

		// The title screen: the name big over the reel, "press start" low down.
		{
			UiStyle cover;
			cover.Absolute = true;
			cover.Width = cover.Height = UiLength::Percent(1.0f);
			cover.Visible = false;
			attractNode = CreateStyledNode(*document, root, cover);
			UiStyle title;
			title.Absolute = true;
			title.AnchorMin = title.AnchorMax = title.Pivot = { 0.5f, 0.0f };
			title.Offset = { 0.0f, 70.0f };
			title.AlignItems = UiAlign::Center;
			title.Padding = { 90, 18, 90, 22 };
			title.Background = UiSrgbHex(Dark, 0.5f);
			const UiNodeId logo = CreateStyledNode(*document, attractNode, title);
			UiStyle name;
			name.TextColor = UiSrgbHex(0xe8361e);
			ArcadeLabel(*document, logo, RaceFonts(ui).Display, "TAKEDOWN RUSH", 132.0f, name);
			UiStyle tag;
			tag.TextColor = UiSrgbHex(Gold);
			ArcadeLabel(*document, logo, RaceFonts(ui).Label, "ARCADE CRASH RACING", 30.0f, tag);
			UiStyle bottom;
			bottom.Absolute = true;
			bottom.AnchorMin = bottom.AnchorMax = bottom.Pivot = { 0.5f, 1.0f };
			bottom.Offset = { 0.0f, -90.0f };
			bottom.AlignItems = UiAlign::Center;
			const UiNodeId low = CreateStyledNode(*document, attractNode, bottom);
			UiStyle press;
			press.TextColor = UiSrgbHex(White);
			pressStart = ArcadeLabel(*document, low, RaceFonts(ui).Display, "PRESS START", 48.0f, press);
			UiStyle keys;
			keys.TextColor = UiSrgbHex(Grey);
			ArcadeLabel(*document, low, RaceFonts(ui).Small, "ENTER / A", 18.0f, keys);
		}

		Engine::UiCanvas canvas;
		canvas.Document = document;
		canvas.ReferenceHeight = 1080.0f;
		canvas.ReferenceWidth = 1600.0f;
		canvas.Interactive = true; // The mouse points at and clicks the rows.
		AddComponent<Engine::UiCanvas>(CreateEntity("Racing menu"), canvas);

		// The music folder's text field, on its own interactive canvas (shown while editing).
		fieldDocument = ui.CreateDocument();
		UiStyle fieldStyle;
		fieldStyle.Absolute = true;
		fieldStyle.AnchorMin = fieldStyle.AnchorMax = { 0.5f, 0.5f };
		fieldStyle.Pivot = { 0.5f, 0.5f };
		fieldStyle.Padding = { 24, 18, 24, 18 };
		fieldStyle.Gap = 8.0f;
		fieldStyle.Background = UiSrgbHex(Dark, 0.97f);
		fieldStyle.BorderWidth = 3.0f;
		fieldStyle.BorderColor = UiSrgbHex(Orange);
		fieldStyle.Visible = false;
		fieldPanel = CreateStyledNode(*fieldDocument, fieldDocument->GetRoot(), fieldStyle);
		CreateLabel(*fieldDocument, fieldPanel, RaceFonts(ui).Label, "MUSIC FOLDER", 26.0f, logo);
		CreateLabel(*fieldDocument, fieldPanel, RaceFonts(ui).Small, "Type or paste a folder. Enter keeps it, Escape cancels.", 16.0f, hint);
		UiStyle box;
		box.Width = UiLength::Pixels(900.0f);
		box.Padding = { 10, 8, 10, 8 };
		box.Background = UiSrgbHex(0x1b1714);
		box.TextColor = UiSrgbHex(White);
		field = CreateLabel(*fieldDocument, fieldPanel, RaceFonts(ui).Small, "", 20.0f, box);
		fieldDocument->SetEditable(field, true);
		Engine::UiCanvas fieldCanvas;
		fieldCanvas.Document = fieldDocument;
		fieldCanvas.ReferenceHeight = 1080.0f;
		fieldCanvas.ReferenceWidth = 1600.0f;
		fieldCanvas.Interactive = true;
		fieldCanvas.Order = 10;
		AddComponent<Engine::UiCanvas>(CreateEntity("Music folder field"), fieldCanvas);
	}

	std::vector<RacingMenu::Row> RacingMenu::MakeRows()
	{
		Session& session = CurrentSession();
		std::vector<Row> list;
		const auto header = [&](const std::string& text)
		{
			Row row;
			row.Label = text;
			row.Header = true;
			list.push_back(std::move(row));
		};

		switch (page)
		{
		case Page::Main:
		{
			header("CHOOSE AN EVENT");
			const auto mode = [&](const char* label, const char* blurb, GameMode value)
			{
				Row row;
				row.Label = label;
				row.Value = blurb;
				row.Activate = [this, value]
				{
					CurrentSession().Mode = value;
					CurrentSession().Cup.On = false;
					Go(Page::Track);
				};
				list.push_back(std::move(row));
			};
			mode("RACE", "3 laps, first past the flag", GameMode::Race);
			Row prix;
			prix.Label = "GRAND PRIX";
			prix.Value = "a run of races, points win it";
			prix.Activate = [this]
			{
				Session& s = CurrentSession();
				s.Mode = GameMode::Race;
				s.Cup.On = true;
				s.Cup.Rounds.clear();
				s.Cup.Current = 0;
				s.Cup.Table.clear();

				if (std::all_of(s.Cup.Picks.begin(), s.Cup.Picks.end(), [](const GrandPrix::Round& r) { return r.Track == 0 && r.Route == 0; }))
				{
					DefaultPicks(s.Cup);
				}

				Go(Page::Cup);
			};
			list.push_back(std::move(prix));
			mode("ROAD RAGE", "takedown target, wreck them all", GameMode::RoadRage);
			mode("ELIMINATOR", "last place is out every lap", GameMode::Eliminator);
			Row options;
			options.Label = "OPTIONS";
			options.Activate = [this] { Go(Page::Options); };
			list.push_back(std::move(options));
			Row graphicsRow;
			graphicsRow.Label = "GRAPHICS";
			graphicsRow.Activate = [this] { Go(Page::Graphics); };
			list.push_back(std::move(graphicsRow));
			Row sound;
			sound.Label = "AUDIO";
			sound.Activate = [this] { Go(Page::Audio); };
			list.push_back(std::move(sound));
			Row leave;
			leave.Label = "BACK TO DEMOS";
			leave.Activate = [this]
			{
				leaving = true;
				Music().Stop();
				ScreenSwipe::Go(*this, "load MainMenu");
			};
			list.push_back(std::move(leave));
			break;
		}
		case Page::Cup:
		{
			GrandPrix& cup = session.Cup;
			header("GRAND PRIX  -  10, 7, 5, 3, 1 POINTS");
			Row races;
			races.Label = "RACES";
			races.Value = std::to_string(cup.Races);
			races.Adjust = [](int step) { CurrentSession().Cup.Races = std::clamp(CurrentSession().Cup.Races + step, 1, GrandPrix::MostRaces); };
			list.push_back(std::move(races));
			Row where;
			where.Label = "MAPS";
			where.Value = VenueName(cup.Where);
			where.Adjust = [](int step) { CurrentSession().Cup.Where = static_cast<GrandPrix::Venue>(Wrap(static_cast<int>(CurrentSession().Cup.Where) + step, 3)); };
			list.push_back(std::move(where));

			// One map: which. Several: each race's, left and right through every route of every map.
			const int picks = cup.Where == GrandPrix::Venue::OneMap ? 1 : cup.Where == GrandPrix::Venue::Several ? cup.Races : 0;

			for (int i = 0; i < picks; ++i)
			{
				const bool one = cup.Where == GrandPrix::Venue::OneMap;
				const GrandPrix::Round& pick = cup.Picks[static_cast<std::size_t>(i)];
				Row row;
				row.Label = one ? "TRACK" : "RACE " + std::to_string(i + 1);
				row.Value = Upper(GetTrackTheme(pick.Track).Name) + (one ? std::string() : " - " + Upper(GetCourse(pick.Track + pick.Route * TrackCount).RouteName));
				row.Adjust = [i, one](int step)
				{
					GrandPrix::Round& at = CurrentSession().Cup.Picks[static_cast<std::size_t>(i)];
					at.Route += one ? 0 : step;

					if (one || at.Route < 0 || at.Route >= std::min(GetRouteCount(at.Track), RoutesMax))
					{
						at.Track = Wrap(at.Track + step, TrackCount);
						at.Route = one || step > 0 ? 0 : std::min(GetRouteCount(at.Track), RoutesMax) - 1;
					}
				};
				list.push_back(std::move(row));
			}

			Row next;
			next.Label = "CONTINUE";
			next.Activate = [this] { Go(Page::Event); };
			list.push_back(std::move(next));
			break;
		}
		case Page::Track:
		{
			header(std::string("SELECT TRACK  -  ") + ModeName(session.Mode));
			Row track;
			track.Label = "TRACK";
			track.Value = Upper(GetTrackTheme(session.Track).Name);
			track.Adjust = [](int step)
			{
				CurrentSession().Track = Wrap(CurrentSession().Track + step, TrackCount);
				CurrentSession().Route = 0;
			};
			track.Activate = [this] { Go(Page::Event); };
			list.push_back(std::move(track));
			const int routes = std::min(GetRouteCount(session.Track), RoutesMax);
			session.Route = std::clamp(session.Route, 0, routes - 1);
			Row route;
			route.Label = "ROUTE";
			route.Value = Upper(GetCourse(session.Track + session.Route * TrackCount).RouteName);
			route.Adjust = [routes](int step) { CurrentSession().Route = Wrap(CurrentSession().Route + step, routes); };
			route.Activate = [this] { Go(Page::Event); };
			list.push_back(std::move(route));
			Row random;
			random.Label = "RANDOM TRACK";
			random.Activate = [this]
			{
				CurrentSession().Track = static_cast<int>(std::chrono::steady_clock::now().time_since_epoch().count() % TrackCount);
				CurrentSession().Route = static_cast<int>(std::chrono::steady_clock::now().time_since_epoch().count() / 1000 % std::min(GetRouteCount(CurrentSession().Track), RoutesMax));
				Go(Page::Event);
			};
			list.push_back(std::move(random));
			break;
		}
		case Page::Car:
		{
			header("GARAGE");
			const CarType& type = GetCarType(session.CarType);
			Row carRow;
			carRow.Label = "CAR";
			carRow.Value = Upper(type.Name);
			carRow.Adjust = [](int step)
			{
				Session& s = CurrentSession();
				// Each comes in its own paint (they are in the same order), until another is picked.
				const bool untouched = s.Look == CarLook{ s.CarType };
				s.CarType = Wrap(s.CarType + step, CarTypeCount);
				s.Look = untouched ? CarLook{ s.CarType } : s.Look;
				s.Stats = GetCarType(s.CarType).Stats;
			};
			carRow.Activate = [this] { StartRace(); };
			list.push_back(std::move(carRow));
			Row paint;
			paint.Label = "PAINT";
			paint.Value = Upper(PaintName(session.Look.Paint));
			paint.Adjust = [](int step) { 
				constexpr int All = PaintCount + WonPaintCount;
				int& paint = CurrentSession().Look.Paint;

				do
				{
					paint = Wrap(paint + step, All);
				} while (!PaintOwned(paint)); };
			paint.Activate = [this] { StartRace(); };
			list.push_back(std::move(paint));

			// The rest of the paint job; the first choice of each is what suits the paint or the car.
			const CarLook& look = session.Look;
			const auto choose = [&](const char* label, std::string value, const std::function<void(CarLook&, int)>& change)
			{
				Row row;
				row.Label = label;
				row.Value = Upper(value);
				row.Adjust = [change](int step) { change(CurrentSession().Look, step); };
				row.Activate = [this] { StartRace(); };
				list.push_back(std::move(row));
			};
			choose("FINISH", FinishName(FinishOf(look)),
				[](CarLook& l, int step)
				{
					l.Finish = Wrap(static_cast<int>(FinishOf(l)) + step, static_cast<int>(PaintFinish::Count));
					l.Finish = l.Finish == static_cast<int>(FinishOf(CarLook{ l.Paint })) ? -1 : l.Finish;
				});
			choose("ACCENTS", AccentsName(look.Accents),
				[](CarLook& l, int step) { l.Accents = static_cast<CarAccents>(Wrap(static_cast<int>(l.Accents) + step, static_cast<int>(CarAccents::Count))); });
			choose("ACCENT COLOUR", look.AccentPaint < 0 ? "Matching" : PaintName(look.AccentPaint),
				[](CarLook& l, int step)
				{
					do
					{
						l.AccentPaint = Wrap(l.AccentPaint + 1 + step, PaintCount + WonPaintCount + 1) - 1;
					} while (l.AccentPaint >= 0 && !PaintOwned(l.AccentPaint));
				});
			choose("WHEELS", RimName(RimsOf(look)),
				[](CarLook& l, int step)
				{
					l.Rims = Wrap(static_cast<int>(RimsOf(l)) + step, static_cast<int>(RimColor::Count));
					l.Rims = l.Rims == static_cast<int>(RimsOf(CarLook{ l.Paint })) ? -1 : l.Rims;
				});
			const float budget = type.Stats.Total();
			const int left = static_cast<int>(std::lround(budget - session.Stats.Total()));

			for (int i = 0; i < CarStats::Count; ++i)
			{
				Row stat;
				stat.Label = Upper(CarStats::Name(i));
				stat.Bar = session.Stats[i];
				stat.Value = std::to_string(static_cast<int>(std::lround(session.Stats[i])));
				stat.Adjust = [i, budget](int step)
				{
					Session& s = CurrentSession();
					const float pool = budget - s.Stats.Total();

					if (step > 0 && pool >= 1.0f && s.Stats[i] <= 9.0f)
					{
						s.Stats[i] += 1.0f;
					}
					else if (step < 0 && s.Stats[i] >= 2.0f)
					{
						s.Stats[i] -= 1.0f;
					}
				};
				stat.Activate = [this] { StartRace(); };
				list.push_back(std::move(stat));
			}

			Row points;
			points.Label = "POINTS TO SPEND";
			points.Value = std::to_string(left);
			points.Header = true;
			list.push_back(std::move(points));
			Row reset;
			reset.Label = "FACTORY STATS";
			reset.Activate = [] { CurrentSession().Stats = GetCarType(CurrentSession().CarType).Stats; };
			list.push_back(std::move(reset));
			Row next;
			next.Label = "START RACE";
			next.Activate = [this] { StartRace(); };
			list.push_back(std::move(next));
			break;
		}
		case Page::Event:
		{
			header(std::string("EVENT SETTINGS  -  ") + (session.Cup.On ? "GRAND PRIX" : ModeName(session.Mode)));

			if (session.Mode == GameMode::Race)
			{
				Row laps;
				laps.Label = "LAPS";
				laps.Value = std::to_string(session.Laps);
				laps.Adjust = [](int step) { CurrentSession().Laps = std::clamp(CurrentSession().Laps + step, 1, 9); };
				list.push_back(std::move(laps));
			}

			if (session.Mode == GameMode::RoadRage)
			{
				Row target;
				target.Label = "TAKEDOWN TARGET";
				target.Value = std::to_string(session.TakedownTarget);
				target.Adjust = [](int step) { CurrentSession().TakedownTarget = std::clamp(CurrentSession().TakedownTarget + step * 5, 5, 40); };
				list.push_back(std::move(target));
				Row totalling;
				totalling.Label = "TOTALLING";
				totalling.Value = session.Totalling ? "ON" : "OFF";
				totalling.Adjust = [](int) { CurrentSession().Totalling = !CurrentSession().Totalling; };
				list.push_back(std::move(totalling));
			}

			Row rivals;
			rivals.Label = "OPPONENTS";
			rivals.Value = std::to_string(session.Opponents);
			rivals.Adjust = [](int step) { CurrentSession().Opponents = std::clamp(CurrentSession().Opponents + step, 1, 7); };
			list.push_back(std::move(rivals));
			Row level;
			level.Label = "DIFFICULTY";
			level.Value = session.Level == Difficulty::Easy ? "EASY" : (session.Level == Difficulty::Normal ? "NORMAL" : "HARD");
			level.Adjust = [](int step) { CurrentSession().Level = static_cast<Difficulty>(Wrap(static_cast<int>(CurrentSession().Level) + step, 3)); };
			list.push_back(std::move(level));
			Row traffic;
			traffic.Label = "TRAFFIC";
			traffic.Value = TrafficNames[TrafficIndex(session.TrafficDensity)];
			traffic.Adjust = [](int step) { CurrentSession().TrafficDensity = TrafficLevels[std::clamp(TrafficIndex(CurrentSession().TrafficDensity) + step, 0, 4)]; };
			list.push_back(std::move(traffic));
			// The same saved setting as Options, here where the race is set up.
			Row assist;
			assist.Label = "DRIFT ASSIST";
			assist.Value = DriftAssistName(DriftAssistLevel());
			assist.Adjust = [](int direction) { SetDriftAssistLevel(DriftAssistLevel() + (direction < 0 ? -1 : 1)); };
			list.push_back(std::move(assist));
			// The garage comes last: the car is the final choice before the race.
			Row start;
			start.Label = "CONTINUE TO GARAGE";
			start.Activate = [this] { Go(Page::Car); };
			list.push_back(std::move(start));
			break;
		}
		case Page::Options:
		{
			header("OPTIONS");
			Row units;
			units.Label = "SPEED";
			units.Value = UseMph() ? "MPH" : "KM/H";
			units.Adjust = [](int) { SetUseMph(!UseMph()); };
			list.push_back(std::move(units));
			Row assist;
			assist.Label = "DRIFT ASSIST";
			assist.Value = DriftAssistName(DriftAssistLevel());
			assist.Adjust = [](int direction) { SetDriftAssistLevel(DriftAssistLevel() + (direction < 0 ? -1 : 1)); };
			list.push_back(std::move(assist));
			Row folder;
			folder.Label = "MUSIC FOLDER";
			const std::u8string path = Music().Folder().u8string();
			std::string text(reinterpret_cast<const char*>(path.data()), path.size());

			if (text.size() > 34)
			{
				text = "..." + text.substr(text.size() - 31);
			}

			folder.Value = text;
			folder.Activate = [this] { BeginFolderEdit(); };
			list.push_back(std::move(folder));
			Row songs;
			songs.Label = "NEXT SONG";
			songs.Value = Music().HasTracks() ? "" : "NO MUSIC FOUND";
			songs.Activate = [] { Music().Skip(); };
			list.push_back(std::move(songs));
			Row back;
			back.Label = "BACK";
			back.Activate = [this] { Back(); };
			list.push_back(std::move(back));
			break;
		}
		case Page::Graphics:
		{
			header("GRAPHICS");
			const auto& options = Graphics::Options(Graphics::Game::Racing);

			for (int i = 0; i < static_cast<int>(options.size()); ++i)
			{
				const auto& option = options[static_cast<std::size_t>(i)];
				Row row;
				row.Label = option.Label;
				std::transform(row.Label.begin(), row.Label.end(), row.Label.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
				row.Value = option.Name(option.Get());
				row.Adjust = [&option](int step) { option.Set(Wrap(option.Get() + step, option.Count)); };
				list.push_back(std::move(row));
			}

			Row back;
			back.Label = "BACK";
			back.Activate = [this] { Back(); };
			list.push_back(std::move(back));
			break;
		}
		case Page::Audio:
		{
			header("AUDIO");
			Engine::AudioSystem* audio = GetAudio();
			// Each slider is a bus volume in tenths (the engine saves them as audio_volume_*).
			const auto slider = [&](const char* label, Engine::BusHandle bus)
			{
				Row row;
				row.Label = label;
				const float volume = audio ? audio->GetBusVolume(bus) : 0.0f;
				row.Bar = std::round(volume * 10.0f);
				row.Value = std::to_string(static_cast<int>(row.Bar * 10.0f)) + "%";
				row.Adjust = [this, audio, bus](int direction)
				{
					if (!audio)
					{
						return;
					}

					float tenths = std::round(audio->GetBusVolume(bus) * 10.0f) + static_cast<float>(direction);

					// Clicking past the top wraps round to silent.
					if (tenths > 10.0f)
					{
						tenths = 0.0f;
					}

					const float value = std::clamp(tenths, 0.0f, 10.0f) / 10.0f;

					// Master is the demos' shared volume, which every scene re-applies.
					if (bus == Engine::BusHandle(Engine::AudioBus::Master))
					{
						SetDemoVolume(*this, value);
					}
					else
					{
						audio->SetBusVolume(bus, value);
					}
				};
				list.push_back(std::move(row));
			};
			slider("MASTER", Engine::AudioBus::Master);
			slider("MUSIC", Engine::AudioBus::Music);
			slider("ENGINES", Racing::RaceAudio::EngineBus(audio));
			slider("CRASHES & FX", Engine::AudioBus::World);
			slider("AMBIENCE", Engine::AudioBus::Ambient);
			slider("MENU", Engine::AudioBus::Ui);
			Row back;
			back.Label = "BACK";
			back.Activate = [this] { Back(); };
			list.push_back(std::move(back));
			break;
		}
		case Page::Count:
			break;
		}

		return list;
	}

	void RacingMenu::BuildTrackPanel(UiNodeId parent)
	{
		auto& ui = *GetRenderServices()->Ui;
		const Session& session = CurrentSession();
		const Track* preview = FindTrackPreview(session.Track + session.Route * TrackCount);
		mapPending = !preview; // Update builds the page again once the maps are made.
		const TrackTheme& theme = GetTrackTheme(session.Track + session.Route * TrackCount);
		UiStyle panel;
		panel.Absolute = true;
		panel.AnchorMin = panel.AnchorMax = { 1.0f, 0.5f };
		panel.Pivot = { 1.0f, 0.5f };
		panel.Offset = { -60.0f, 0.0f };
		panel.Padding = { 24, 20, 24, 20 };
		panel.Gap = 6.0f;
		panel.Background = UiSrgbHex(Dark, 0.88f);
		panel.BorderWidth = 3.0f;
		panel.BorderColor = UiSrgbHex(Orange);
		const UiNodeId node = CreateStyledNode(*document, parent, panel);
		trackPanel = node;
		UiStyle title;
		title.TextColor = UiSrgbHex(Yellow);
		ArcadeLabel(*document, node, RaceFonts(ui).Label, Upper(theme.Name), 40.0f, title);
		UiStyle sub;
		sub.TextColor = UiSrgbHex(Orange);
		ArcadeLabel(*document, node, RaceFonts(ui).Label, Upper(theme.Region) + "  -  " + SceneryWord(theme.Kind), 20.0f, sub);

		// The map, dot by dot.
		constexpr float size = 420.0f;
		UiStyle mapStyle;
		mapStyle.Width = UiLength::Pixels(size);
		mapStyle.Height = UiLength::Pixels(size);
		mapStyle.Margin = { 0, 8, 0, 8 };
		mapStyle.Background = UiSrgbHex(0x000000, 0.4f);
		const UiNodeId map = CreateStyledNode(*document, node, mapStyle);

		if (!preview)
		{
			return;
		}

		const Track& track = *preview;
		glm::vec2 lo(1e9f), hi(-1e9f);

		for (const TrackSample& sample : track.Main().Samples)
		{
			lo = glm::min(lo, glm::vec2(sample.Position.x, sample.Position.z));
			hi = glm::max(hi, glm::vec2(sample.Position.x, sample.Position.z));
		}

		const glm::vec2 extent = hi - lo;
		const float scale = (size - 40.0f) / std::max(std::max(extent.x, extent.y), 1.0f);
		const glm::vec2 origin = lo - (glm::vec2(std::max(extent.x, extent.y)) - extent) * 0.5f;

		for (int p = track.GetRoadCount() - 1; p >= 0; --p)
		{
			const TrackPath& path = track.GetPath(p);
			const int every = std::max(1, static_cast<int>(3.0f / scale / path.Spacing));

			for (std::size_t i = 0; i < path.Samples.size(); i += static_cast<std::size_t>(every))
			{
				const TrackSample& sample = path.Samples[i];
				const float dot = path.Shut ? 3.0f : p == 0 ? 6.0f : 5.0f;
				UiStyle style;
				style.Absolute = true;
				style.Pivot = { 0.5f, 0.5f };
				style.Offset = { 20.0f + (sample.Position.x - origin.x) * scale, 20.0f + (sample.Position.z - origin.y) * scale };
				style.Width = style.Height = UiLength::Pixels(dot);
				style.CornerRadius = dot * 0.5f;
				const bool covered = (sample.Flags & TrackTunnel) != 0;
				style.Background = path.Shut ? UiSrgbHex(0x6a6a6a, 0.6f) : p == 0 ? UiSrgbHex(covered ? 0x7a7166u : 0xe8e0d0u) : UiSrgbHex(0x8ec4ffu, 0.85f);
				CreateStyledNode(*document, map, style);
			}
		}

		UiStyle start;
		start.Absolute = true;
		start.Pivot = { 0.5f, 0.5f };
		const glm::vec3 s0 = track.Main().Samples.front().Position;
		start.Offset = { 20.0f + (s0.x - origin.x) * scale, 20.0f + (s0.z - origin.y) * scale };
		start.Width = start.Height = UiLength::Pixels(14.0f);
		start.Background = UiSrgbHex(Yellow);
		CreateStyledNode(*document, map, start);

		char length[64];
		std::snprintf(length, sizeof(length), "%.1f %s LAP", track.Main().Length / (UseMph() ? 1609.34f : 1000.0f), UseMph() ? "MI" : "KM");
		const std::string weather = theme.Snow > 0.01f ? "SNOW" : (theme.Rain > 0.01f ? "RAIN" : (theme.Night ? "CLEAR NIGHT" : "DRY"));
		UiStyle info;
		info.TextColor = UiSrgbHex(White);

		for (const std::string& line : { std::string(length) + "   " + std::to_string(theme.LanesPerSide * 2) + " LANES",
				 std::to_string(track.GetPathCount() - 1) + " SHORTCUTS   " + std::to_string(theme.Tunnels) + " TUNNELS   " + std::to_string(theme.Jumps) +
					 " JUMPS",
				 weather + (theme.Night ? "   NIGHT" : "   DAY"),
				 [&]
				 {
					 const auto part = [&](const char* what, Find kind)
					 {
						 const FindCount count = CountFinds(session.Track, kind);
						 return std::string(what) + " " + std::to_string(count.Found) + "/" + std::to_string(count.Total) + "   ";
					 };
					 return part("BILLBOARDS", Find::Board) + part("TAKEDOWN SPOTS", Find::Target) + part("BIG JUMP", Find::Jump);
				 }(),
				 std::string(MapComplete(session.Track) ? "PAINT WON: " : "FIND ALL TO WIN: ") + Upper(PaintName(PaintCount + session.Track)) })
		{
			ArcadeLabel(*document, node, RaceFonts(ui).Label, line, 19.0f, info);
		}
	}

	void RacingMenu::Rebuild()
	{
		if (!document)
		{
			return;
		}

		auto& ui = *GetRenderServices()->Ui;
		document->Remove(content);

		if (trackPanel)
		{
			document->Remove(trackPanel);
			trackPanel = {};
		}
		UiStyle holder;
		holder.Gap = 6.0f;
		content = CreateStyledNode(*document, side, holder);
		rows = MakeRows();
		rowNodes.assign(rows.size(), UiNodeId{});
		int& choice = selected[static_cast<int>(page)];

		// The map beside a Grand Prix's list is the race pointed at.
		const auto showPick = [&]
		{
			if (GrandPrix& cup = CurrentSession().Cup; page == Page::Cup && cup.Where != GrandPrix::Venue::Random)
			{
				const int picks = cup.Where == GrandPrix::Venue::OneMap ? 1 : cup.Races;
				const GrandPrix::Round& pick = cup.Picks[static_cast<std::size_t>(std::clamp(choice - 3, 0, picks - 1))];
				CurrentSession().Track = pick.Track;
				CurrentSession().Route = pick.Route;
			}
		};

		// Keep the choice on a selectable row.
		choice = std::clamp(choice, 0, static_cast<int>(rows.size()) - 1);

		while (rows[static_cast<std::size_t>(choice)].Header && choice + 1 < static_cast<int>(rows.size()))
		{
			++choice;
		}

		for (std::size_t i = 0; i < rows.size(); ++i)
		{
			const Row& row = rows[i];
			const bool on = static_cast<int>(i) == choice;

			if (row.Header)
			{
				UiStyle style;
				style.Flow = UiFlow::Row;
				style.Padding = { 14, 6, 14, 6 };
				style.Margin = { 0, row.Value.empty() ? 0.0f : 8.0f, 0, 6 };
				style.Gap = 14.0f;
				style.Background = UiSrgbHex(0x000000, 0.0f);
				style.BorderWidth = 0.0f;
				const UiNodeId node = CreateStyledNode(*document, content, style);
				if (row.Value.empty())
				{
					UiStyle rule;
					rule.Absolute = true;
					rule.AnchorMin = { 0.0f, 1.0f };
					rule.AnchorMax = { 1.0f, 1.0f };
					rule.Pivot = { 0.0f, 1.0f };
					rule.Height = UiLength::Pixels(2.0f);
					rule.Background = UiSrgbHex(Gold, 0.9f);
					rule.BackgroundEnd = UiSrgbHex(Gold, 0.0f);
					rule.Gradient = UiGradient::Horizontal;
					CreateStyledNode(*document, node, rule);
				}

				UiStyle text;
				text.TextColor = row.Value.empty() ? UiSrgbHex(Gold) : UiSrgbHex(Grey);
				ArcadeLabel(*document, node, RaceFonts(ui).Label, row.Label, row.Value.empty() ? 24.0f : 20.0f, text);

				if (!row.Value.empty())
				{
					text.TextColor = UiSrgbHex(Yellow);
					ArcadeLabel(*document, node, RaceFonts(ui).Label, row.Value, 20.0f, text);
				}

				rowNodes[i] = node;
				continue;
			}

			UiStyle style;
			style.Flow = UiFlow::Row;
			style.AlignItems = UiAlign::Center;
			style.Gap = 18.0f;
			style.Padding = { 14, 7, 14, 7 };
			style.Width = UiLength::Pixels(600.0f);
			style.Background = on ? UiSrgbHex(0x16130f, 0.92f) : UiSrgbHex(0x000000, 0.0f);
			style.BackgroundEnd = on ? UiSrgbHex(0x16130f, 0.25f) : UiSrgbHex(0x000000, 0.0f);
			style.Gradient = UiGradient::Horizontal;
			style.HitTest = true; // The mouse points at and clicks rows.
			const UiNodeId node = CreateStyledNode(*document, content, style);

			if (on)
			{
				UiStyle texture;
				texture.Absolute = true;
				texture.AnchorMin = { 0.0f, 0.0f };
				texture.AnchorMax = { 1.0f, 1.0f };
				Art(CreateStyledNode(*document, node, texture), false);

				for (const float y : { 0.0f, 1.0f })
				{
					UiStyle rule;
					rule.Absolute = true;
					rule.AnchorMin = { 0.0f, y };
					rule.AnchorMax = { 1.0f, y };
					rule.Pivot = { 0.0f, y };
					rule.Height = UiLength::Pixels(2.0f);
					rule.Background = UiSrgbHex(Gold, 0.95f);
					rule.BackgroundEnd = UiSrgbHex(Gold, 0.1f);
					rule.Gradient = UiGradient::Horizontal;
					CreateStyledNode(*document, node, rule);
				}

				// The hazard chip on the selected row's end.
				UiStyle chip;
				chip.Absolute = true;
				chip.AnchorMin = chip.AnchorMax = { 1.0f, 0.5f };
				chip.Pivot = { 0.0f, 0.5f };
				chip.Offset = { 26.0f, 0.0f };
				chip.Width = UiLength::Pixels(64.0f);
				chip.Height = UiLength::Pixels(22.0f);
				chip.Background = UiSrgbHex(Yellow);
				Art(CreateStyledNode(*document, node, chip), true, 64.0f / (22.0f * 4.0f));
			}
			const int index = static_cast<int>(i);
			document->On(node, UiEventKind::Enter, [this, index](const UiEvent&) { hoverRow = index; });
			document->OnClick(node, [this, index] { clickRow = index; });
			UiStyle label;
			label.Width = UiLength::Pixels(row.Bar >= 0.0f ? 190.0f : 270.0f);
			label.TextColor = UiSrgbHex(on ? White : Grey);
			ArcadeLabel(*document, node, RaceFonts(ui).Label, row.Label, on ? 32.0f : 28.0f, label);

			if (row.Bar >= 0.0f)
			{
				// The stat slider: ten notches.
				UiStyle bar;
				bar.Flow = UiFlow::Row;
				bar.Gap = 3.0f;
				const UiNodeId notches = CreateStyledNode(*document, node, bar);

				for (int n = 0; n < 10; ++n)
				{
					UiStyle notch;
					notch.Width = UiLength::Pixels(18.0f);
					notch.Height = UiLength::Pixels(16.0f);
					const bool lit = static_cast<float>(n) < row.Bar - 0.01f;
					notch.Background = lit ? UiSrgbHex(n >= 8 ? 0xff3c00u : (n >= 5 ? Orange : Yellow)) : UiSrgbHex(0x2a2420u);
					CreateStyledNode(*document, notches, notch);
				}
			}

			if (!row.Value.empty())
			{
				UiStyle value;
				value.TextColor = UiSrgbHex(on ? Yellow : White);
				const std::string text = row.Adjust && on ? "<  " + row.Value + "  >" : row.Value;
				ArcadeLabel(*document, node, on ? RaceFonts(ui).Label : RaceFonts(ui).Small, text, 24.0f, value);
			}

			rowNodes[i] = node;
		}

		showPick();
		const bool map = page == Page::Track || (page == Page::Cup && CurrentSession().Cup.Where != GrandPrix::Venue::Random);
		mapPending = false;

		if (map)
		{
			BuildTrackPanel(root);
		}

		// The car on the turntable is in the garage behind every page but the track map.
		if (!map)
		{
			ShowCarModel();
		}
		else if (car.Valid())
		{
			car.Destroy(*this);
			shownCarType = -1;
		}
	}

	void RacingMenu::Art(UiNodeId node, bool hazard, float repeat)
	{
		const std::uint32_t index = hazard ? hazardIndex : grungeIndex;

		if (index == 0)
		{
			pendingArt.push_back({ node, hazard, repeat });
			return;
		}

		if (!document || !document->Contains(node))
		{
			return;
		}

		UiImage image;
		image.Texture = index;
		image.Sampler = artSampler;
		image.Size = { 1.0f, 1.0f };
		image.Uv = { 0.0f, 0.0f, hazard ? repeat : 1.0f, 1.0f }; // The sampler repeats.
		image.Tint = hazard ? UiColor{ 1.0f, 1.0f, 1.0f, 1.0f } : UiColor{ 1.0f, 1.0f, 1.0f, 0.55f };
		document->SetImage(node, image);
	}

	void RacingMenu::Go(Page next)
	{
		page = next;
		RaceAudio::PlayUi(GetAudio(), RaceSound::Select, 0.6f);
		Rebuild();
	}

	void RacingMenu::Back()
	{
		switch (page)
		{
		case Page::Track:
		case Page::Cup:
		case Page::Options:
		case Page::Graphics:
		case Page::Audio:
			page = Page::Main;
			break;
		case Page::Car:
			page = Page::Event;
			break;
		case Page::Event:
			page = CurrentSession().Cup.On ? Page::Cup : Page::Track;
			break;
		case Page::Count:
			return;
		case Page::Main:
			SetAttract(true);
			RaceAudio::PlayUi(GetAudio(), RaceSound::Back, 0.6f);
			return;
		}

		RaceAudio::PlayUi(GetAudio(), RaceSound::Back, 0.6f);
		Rebuild();
	}

	void RacingMenu::StartRace()
	{
		Session& session = CurrentSession();
		session.Seed = static_cast<std::uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count() & 0x7fffffff) | 1u;

		if (session.Cup.On)
		{
			StartCup(session, session.Seed);
		}

		leaving = toRace = true; // As soon as the loading screen's place is there: it is, as a rule.
		RaceAudio::PlayUi(GetAudio(), RaceSound::Go, 0.8f);
	}

	// The course is worked out while the last choices are made.
	void RacingMenu::WarmCourse()
	{
		auto* render = GetRenderServices();
		const Session& session = CurrentSession();

		if (!render || !render->HasRenderer() || session.Cup.On || (page != Page::Event && page != Page::Car) || !VehicleContent::IsReady())
		{
			return;
		}

		CourseLoader::Begin(render, GetFileSystem().ResolveAssetPath("Textures/Racing"), session.Track + session.Route * TrackCount);
		CourseLoader::Update(render);
	}

	void RacingMenu::BeginFolderEdit()
	{
		if (!fieldDocument)
		{
			return;
		}

		editingFolder = true;
		auto style = fieldDocument->GetStyle(fieldPanel);
		style.Visible = true;
		fieldDocument->SetStyle(fieldPanel, style);
		const std::u8string path = Music().Folder().u8string();
		fieldDocument->SetText(field, GetRenderServices()->Ui->GetFonts(), std::string(reinterpret_cast<const char*>(path.data()), path.size()), 20.0f);
		fieldDocument->Focus(field);
	}

	void RacingMenu::EndFolderEdit(bool apply)
	{
		editingFolder = false;
		auto style = fieldDocument->GetStyle(fieldPanel);
		style.Visible = false;
		fieldDocument->SetStyle(fieldPanel, style);
		fieldDocument->Focus({});

		if (apply)
		{
			std::string text = fieldDocument->GetText(field);

			// Quotes from a pasted path are dropped.
			text.erase(std::remove(text.begin(), text.end(), '"'), text.end());

			if (auto* commands = GetServices().Commands; commands && !text.empty())
			{
				if (auto* variable = commands->FindVariable("racing_music_folder"))
				{
					variable->SetString(text);
				}
			}

			Music().Attach(*this);
		}

		Rebuild();
	}

	void RacingMenu::Update(double dt)
	{
		const Graphics::FrameScope graphics(*this, garage);
		(void)dt;
		const float realDt = static_cast<float>(GetTime().RealDelta);
		time += realDt;
		ScreenSwipe::Update(*this, realDt);

		if (++shownFor >= 3 && (reel.Complete() || shownFor > 20)) // Not for long: the card comes in then.
		{
			ScreenSwipe::Arrive(*this);
		}

		if (!ScreenSwipe::Active())
		{
			Showreel::WarmAll(*this);
			WarmCourse();
		}

		if (!leaving && shownFor > 3 && TakeRaceStart())
		{
			StartRace();
		}

		if (toRace && Showreel::Warm(*this, CurrentSession().Track))
		{
			toRace = false;
			ScreenSwipe::Go(*this, "load RacingRace");
		}

		if (auto* render = GetRenderServices(); cardOpacity > 0.0f && render && render->Ui)
		{
			cardTime += realDt;

			if (reel.Complete() || cardTime > 20.0f)
			{
				LoadingCard::SetBacking(false);
				cardOpacity -= realDt * 2.5f;
			}

			LoadingCard::Update(*this, realDt, reel.Complete() ? 1.0f : 1.0f - std::exp(-cardTime * 0.6f), false, std::max(cardOpacity, 0.0f));

			if (cardOpacity <= 0.0f)
			{
				LoadingCard::Hold(*render->Ui, false);
			}
			else
			{
				Music().Update();
				reel.Update(*this, realDt, true);
				return; // Nothing to press yet.
			}
		}

		Music().Update();

		if (editingFolder)
		{
			if (const auto* raw = GetInputSystem())
			{
				if (raw->IsKeyTriggered(Swim::Platform::KeyCode::Enter))
				{
					EndFolderEdit(true);
				}
				else if (raw->IsKeyTriggered(Swim::Platform::KeyCode::Escape))
				{
					EndFolderEdit(false);
				}
			}

			return;
		}

		input.Poll(*this, realDt);

		// The art, once its textures are on the GPU.
		if (mapPending && FindTrackPreview(CurrentSession().Track + CurrentSession().Route * TrackCount))
		{
			Rebuild();
		}

		if (auto* render = GetRenderServices(); render && render->Meshes && render->Materials && (hazardIndex == 0 || grungeIndex == 0))
		{
			const auto hazard = render->Meshes->FindTexture(Racing::HazardTextureName);
			const auto grunge = render->Meshes->FindTexture(Racing::GrungeTextureName);

			if (hazard && grunge && render->Meshes->IsResident(hazard) && render->Meshes->IsResident(grunge))
			{
				hazardIndex = render->Meshes->GetBindlessIndex(hazard);
				grungeIndex = render->Meshes->GetBindlessIndex(grunge);
				artSampler = render->Materials->GetSamplerIndex(false);
				LoadingCard::SetArt(hazardIndex, artSampler);
				const auto pending = std::move(pendingArt);
				pendingArt.clear();

				for (const PendingArt& art : pending)
				{
					Art(art.Node, art.Hazard, art.Repeat);
				}
			}
		}

		if (document)
		{
			const std::string& song = Music().NowPlaying();
			SetArcadeText(*document, songLabel, song.empty() ? std::string() : "NOW PLAYING: " + song, RaceFonts(*GetRenderServices()->Ui).Small, 18.0f);
		}

		if (const bool wantGarage = page == Page::Car && !attract; wantGarage != garage)
		{
			ShowGarage(wantGarage);
		}

		if (garage)
		{
			// The turntable.
			spin += realDt * 0.45f;
			car.Place(*this, { 0.6f, 0.12f, 0.0f }, glm::angleAxis(spin, glm::vec3(0, 1, 0)));

			if (auto* cameras = GetCameraSystem())
			{
				const glm::vec3 eye(-3.2f + 0.2f * std::sin(time * 0.3f), 2.0f + 0.1f * std::sin(time * 0.23f), 9.5f);
				cameras->GetCamera().LookAt(eye, { -1.35f, 0.95f, 0.0f });
			}
		}
		else
		{
			reel.Update(*this, realDt, true);
		}

		// The songs (LB / RB, LT, PgUp / PgDn, Tab): on every page, the title screen too.
		if (!leaving)
		{
			if (input.Pressed(Pad::Skip))
			{
				Music().Skip();
			}

			if (input.Pressed(Pad::SongPrev))
			{
				Music().Previous();
			}
		}

		if (attract && document && pressStart)
		{
			auto style = document->GetStyle(pressStart);
			style.Opacity = std::fmod(time, 1.0f) < 0.6f ? 1.0f : 0.15f;
			document->SetStyle(pressStart, style);
		}

		if (leaving || rows.empty())
		{
			return;
		}

		if (attract)
		{
			if (input.Pressed(Pad::Confirm) || input.Pressed(Pad::Pause) || clickRow >= 0)
			{
				clickRow = hoverRow = -1;
				SetAttract(false);
				RaceAudio::PlayUi(GetAudio(), RaceSound::Go, 0.7f);
			}

			hoverRow = -1;
			return;
		}

		int& choice = selected[static_cast<int>(page)];
		const int count = static_cast<int>(rows.size());

		// The mouse: pointing selects a row, clicking confirms it (or steps its value).
		if (hoverRow >= 0 && hoverRow < count && hoverRow != choice && !rows[static_cast<std::size_t>(hoverRow)].Header)
		{
			choice = hoverRow;
			hoverRow = -1;
			RaceAudio::PlayUi(GetAudio(), RaceSound::Move, 0.4f);
			Rebuild();
			return;
		}

		hoverRow = -1;

		if (clickRow >= 0 && clickRow < count)
		{
			const int clicked = clickRow;
			clickRow = -1;
			choice = clicked;
			const Row& row = rows[static_cast<std::size_t>(clicked)];

			if (row.Activate)
			{
				const auto activate = row.Activate;
				activate();
			}
			else if (row.Adjust)
			{
				row.Adjust(1);
				RaceAudio::PlayUi(GetAudio(), RaceSound::Move, 0.5f);
				Rebuild();
			}

			return;
		}

		const auto step = [&](int direction)
		{
			int next = choice;

			for (int tries = 0; tries < count; ++tries)
			{
				next = Wrap(next + direction, count);

				if (!rows[static_cast<std::size_t>(next)].Header)
				{
					break;
				}
			}

			if (next != choice)
			{
				choice = next;
				RaceAudio::PlayUi(GetAudio(), RaceSound::Move, 0.5f);
				Rebuild();
			}
		};

		if (input.Pressed(Pad::Up))
		{
			step(-1);
		}
		else if (input.Pressed(Pad::Down))
		{
			step(1);
		}
		else if (input.Pressed(Pad::Left) || input.Pressed(Pad::Right))
		{
			const Row& row = rows[static_cast<std::size_t>(choice)];

			if (row.Adjust)
			{
				row.Adjust(input.Pressed(Pad::Left) ? -1 : 1);
				RaceAudio::PlayUi(GetAudio(), RaceSound::Move, 0.5f);
				Rebuild();
			}
		}
		else if (input.Pressed(Pad::Confirm))
		{
			const auto activate = rows[static_cast<std::size_t>(choice)].Activate;

			if (activate)
			{
				activate();
			}
		}
		else if (input.Pressed(Pad::Back) || (GetInputSystem() && GetInputSystem()->IsKeyTriggered(Swim::Platform::KeyCode::Escape)))
		{
			Back();
		}
	}

	int RacingMenu::Exit()
	{
		if (auto* render = GetRenderServices(); cardOpacity > 0.0f && render && render->Ui)
		{
			LoadingCard::Hold(*render->Ui, false);
		}

		car.Destroy(*this);
		reel.Destroy(*this);
		document.reset();
		fieldDocument.reset();
		rows.clear();
		rowNodes.clear();
		look.Leave(*this);
		return 0;
	}

} // namespace Game
