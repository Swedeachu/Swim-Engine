#include "Scenes/RacingMenu.h"
#include "Engine/Runtime/Volumes.h"
#include "Engine/Runtime/GameGraphics.h"

#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Components/Light.h"
#include "Engine/Components/Transform.h"
#include "Engine/Input/InputSystem.h"
#include "Engine/Platform/FileSystem.h"
#include "Engine/Systems/Audio/AudioSystem.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/UI/UiWidgets.h"
#include "Engine/Runtime/ScreenSwipe.h"
#include "Racing/CourseFile.h"
#include "Racing/RaceAudio.h"
#include "Racing/RaceCommands.h"
#include "Racing/PreparedTrack.h"
#include "Racing/RaceFiles.h"
#include "Racing/RaceProgress.h"
#include "Racing/RaceLoadingCard.h"
#include "Racing/RaceSounds.h"
#include "Racing/RacingContent.h"
#include "Racing/Track.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>

namespace TakedownRush
{

	using namespace Swim::UI;

	namespace
	{

		const glm::vec3 ReelOrigin(1000.0f, 0.0f, 0.0f); // No further than it must be: a float has the more digits left.

		constexpr float TrafficLevels[] = { 0.0f, 0.5f, 1.0f, 1.5f, 2.0f };
		constexpr const char* TrafficNames[] = { "OFF", "LIGHT", "NORMAL", "HEAVY", "RUSH HOUR" };

		int Wrap(int value, int count) { return ((value % count) + count) % count; }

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

	} // namespace

	int RacingMenu::Init()
	{
		LoadTimer timer("menu");
		Engine::ApplyVolume(*this);
		const bool first = look.Enter(*this);
		const Engine::GameGraphics::FrameScope graphics(*this);
		time = 0.0f;
		leaving = turning = toRace = false;
		// Back from a race (or the pause menu): always the title page, not where we left off.
		page = Page::Main;
		shownCarType = -1;
		CurrentSession().Autopilot = false; // A test-run switch for tools (racing_race), not a menu option.

		(void)first;

		if (auto document = GetGarageScene())
		{
			stage = ReadGarage(*document);
			furniture.Start(*this, std::move(document));
		}

		timer.Mark("garage");
		BuildUi();
		AttachMusic(*this);
		timer.Mark("ui and music");
		// Behind the menu: the reel, a long way from the garage.
		FindTrackPreview(0); // Starts on the maps.
		reel.Build(*this, Showreel::Mode::Title, ReelOrigin, CurrentSession().CarType, CurrentSession().Look, CurrentSession().Track);
		timer.Mark("reel");
		cardOpacity = cardTime = 0.0f;
		shownFor = 0;
		Engine::ScreenSwipe::Prepare(*this);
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

		Refresh();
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
			cameras->GetCamera().SetFieldOfView(stage.FieldOfView);
			cameras->GetCamera().LookAt(stage.Eye, stage.Target);
			cameras->RequestCameraCut();
		}
	}

	void RacingMenu::SetAttract(bool on)
	{
		attract = on;

		if (screen)
		{
			title->SetVisible(on);
			screen->GetView().SetVisible("Side", !on);
			screen->GetView().SetVisible("Keys", !on);
		}
	}

	void RacingMenu::ShowCarModel()
	{
		const Session& session = CurrentSession();

		if (!VehicleContent::IsReady() || (session.CarType == shownCarType && session.Look == shownLook && car.Valid()))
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
		if (auto* render = GetRenderServices(); render && render->Ui)
		{
			screen = std::make_unique<Engine::UiPage>(*this, "Assets/Ui/Menu.swimprefab");
			title = std::make_unique<Engine::UiPage>(*this, "Assets/Ui/Title.swimprefab");
			list = {};
			mapDots = {};
			mapShown = -1;
			screen->GetView().SetText("Song", {});
		}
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
			leave.Label = "QUIT";
			leave.Activate = [this] { DispatchCommand("quit"); };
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
				row.Value = UpperCase(GetTrackTheme(pick.Track).Name) + (one ? std::string() : " - " + UpperCase(GetCourse(pick.Track + pick.Route * TrackCount).RouteName));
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
			track.Value = UpperCase(GetTrackTheme(session.Track).Name);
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
			route.Value = UpperCase(GetCourse(session.Track + session.Route * TrackCount).RouteName);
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
			carRow.Value = UpperCase(type.Name);
			carRow.Adjust = [](int step)
			{
				Session& s = CurrentSession();
				// Each comes in its own paint, until another is picked.
				const bool untouched = s.Look == CarLook{ GetCarPaint(s.CarType) };
				s.CarType = Wrap(s.CarType + step, CarTypeCount);
				s.Look = untouched ? CarLook{ GetCarPaint(s.CarType) } : s.Look;
				s.Stats = GetCarType(s.CarType).Stats;
			};
			carRow.Activate = [this] { StartRace(); };
			list.push_back(std::move(carRow));
			Row paint;
			paint.Label = "PAINT";
			paint.Value = UpperCase(PaintName(session.Look.Paint));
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
				row.Value = UpperCase(value);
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
				stat.Label = UpperCase(CarStats::Name(i));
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
			Row vibration;
			vibration.Label = "VIBRATION";
			vibration.Bar = std::round(Vibration() * 10.0f);
			vibration.Value = vibration.Bar > 0.0f ? std::to_string(static_cast<int>(vibration.Bar * 10.0f)) + "%" : "OFF";
			vibration.Adjust = [this](int direction)
			{
				// Clicking past the top turns it off, as with the volumes.
				const float tenths = std::round(Vibration() * 10.0f) + static_cast<float>(direction);
				SetVibration(tenths > 10.0f ? 0.0f : std::max(tenths, 0.0f) / 10.0f);

				if (auto* controls = GetInputSystem())
				{
					controls->Rumble(0.6f, 0.6f, 0.25f); // How it feels now.
				}
			};
			list.push_back(std::move(vibration));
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
			const auto& options = Engine::GameGraphics::Options(TakedownRush::GraphicsSettings());

			for (int i = 0; i < static_cast<int>(options.size()); ++i)
			{
				const auto& option = options[static_cast<std::size_t>(i)];
				Row row;
				row.Label = UpperCase(option.Label);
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
						Engine::SetMasterVolume(*this, value);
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
			slider("ENGINES", TakedownRush::RaceAudio::EngineBus(audio));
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

	void RacingMenu::ShowTrack()
	{
		const Session& session = CurrentSession();
		const int course = session.Track + session.Route * TrackCount;
		const Track* track = FindTrackPreview(course);
		const TrackTheme& theme = GetTrackTheme(course);
		Engine::UiView& view = screen->GetView();
		mapPending = !track; // Update asks again once the maps are made.
		view.SetText("Track/Name", UpperCase(theme.Name));
		view.SetText("Track/Region", UpperCase(theme.Region) + "  -  " + SceneryWord(theme.Kind));
		view.SetOpacity("Track/Facts", track ? 1.0f : 0.0f);

		if (track)
		{
			char length[64];
			std::snprintf(length, sizeof(length), "%.1f %s LAP", track->Main().Length / (UseMph() ? 1609.34f : 1000.0f), UseMph() ? "MI" : "KM");
			const std::string weather = theme.Snow > 0.01f ? "SNOW" : (theme.Rain > 0.01f ? "RAIN" : (theme.Night ? "CLEAR NIGHT" : "DRY"));
			const auto finds = [&](const char* what, Find kind)
			{
				const FindCount count = CountFinds(session.Track, kind);
				return std::string(what) + " " + std::to_string(count.Found) + "/" + std::to_string(count.Total);
			};
			view.SetText("Facts/Length", std::string(length) + "   " + std::to_string(theme.LanesPerSide * 2) + " LANES");
			view.SetText("Facts/Road", std::to_string(track->GetPathCount() - 1) + " SHORTCUTS   " + std::to_string(theme.Tunnels) + " TUNNELS   " + std::to_string(theme.Jumps) + " JUMPS");
			view.SetText("Facts/Weather", weather + (theme.Night ? "   NIGHT" : "   DAY"));
			view.SetText("Facts/Finds", finds("BILLBOARDS", Find::Board) + "   " + finds("TAKEDOWN SPOTS", Find::Target) + "   " + finds("BIG JUMP", Find::Jump));
			view.SetText("Facts/Prize", std::string(MapComplete(session.Track) ? "PAINT WON: " : "FIND ALL TO WIN: ") + UpperCase(PaintName(PaintCount + session.Track)));
		}

		// The map, dot by dot.
		UiDocument& document = *screen->GetDocument();
		const UiNodeId box = view.Find("Track/Map");
		const int wanted = track ? course : -1;

		if (!box || (wanted == mapShown && (!track || document.Contains(mapDots))))
		{
			return;
		}

		if (document.Contains(mapDots))
		{
			document.Remove(mapDots);
		}

		mapShown = wanted;

		if (!track)
		{
			return;
		}

		UiStyle all;
		all.Absolute = true;
		all.AnchorMax = { 1.0f, 1.0f };
		mapDots = CreateStyledNode(document, box, all);
		glm::vec2 lo(1e9f), hi(-1e9f);

		for (const TrackSample& sample : track->Main().Samples)
		{
			lo = glm::min(lo, glm::vec2(sample.Position.x, sample.Position.z));
			hi = glm::max(hi, glm::vec2(sample.Position.x, sample.Position.z));
		}

		const MapFrame at(lo, hi, 0.048f);

		for (int p = track->GetRoadCount() - 1; p >= 0; --p)
		{
			const TrackPath& path = track->GetPath(p);
			const int every = std::max(1, static_cast<int>(at.Extent / 127.0f / path.Spacing)); // Close enough to look like a line.

			for (std::size_t i = 0; i < path.Samples.size(); i += static_cast<std::size_t>(every))
			{
				const TrackSample& sample = path.Samples[i];
				const bool covered = (sample.Flags & TrackTunnel) != 0;
				AddMapDot(document, mapDots, at(sample.Position), path.Shut ? 3.0f : p == 0 ? 6.0f : 5.0f,
					path.Shut ? RaceColor(0x6a6a6a, 0.6f) : p == 0 ? RaceColor(covered ? 0x7a7166u : 0xe8e0d0u) : RaceColor(0x8ec4ffu, 0.85f));
			}
		}

		AddMapDot(document, mapDots, at(track->Main().Samples.front().Position), 14.0f, RaceColor(RaceColors::Yellow), false);
	}

	void RacingMenu::Refresh()
	{
		if (!screen)
		{
			return;
		}

		rows = MakeRows();
		int& choice = selected[static_cast<int>(page)];

		// Keep the choice on a selectable row.
		choice = std::clamp(choice, 0, static_cast<int>(rows.size()) - 1);

		while (rows[static_cast<std::size_t>(choice)].Header && choice + 1 < static_cast<int>(rows.size()))
		{
			++choice;
		}

		list.Fill(*screen, rows.size(),
			[&](Engine::UiView& one, std::size_t i)
			{
				const Row& row = rows[i];
				const bool on = static_cast<int>(i) == choice;
				const char* sort = row.Header ? (row.Value.empty() ? "Heading" : "Fact") : row.Bar >= 0.0f ? "Stat" : "Choice";
				const std::string kind = list.Pick(one, { "Heading", "Fact", "Stat", "Choice" }, sort, on && !row.Header);
				one.SetText(kind + "/Label", row.Label);
				one.SetText(kind + "/Value", row.Adjust && on ? "<  " + row.Value + "  >" : row.Value);
				one.SetValue(kind + "/Bar", row.Bar / 10.0f);
			});

		// The map beside a Grand Prix's list is the race pointed at.
		if (GrandPrix& cup = CurrentSession().Cup; page == Page::Cup && cup.Where != GrandPrix::Venue::Random)
		{
			const int picks = cup.Where == GrandPrix::Venue::OneMap ? 1 : cup.Races;
			const GrandPrix::Round& pick = cup.Picks[static_cast<std::size_t>(std::clamp(choice - 3, 0, picks - 1))];
			CurrentSession().Track = pick.Track;
			CurrentSession().Route = pick.Route;
		}

		const bool map = page == Page::Track || (page == Page::Cup && CurrentSession().Cup.Where != GrandPrix::Venue::Random);
		mapPending = false;
		screen->GetView().SetVisible("Track", map);

		if (map)
		{
			ShowTrack();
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

	void RacingMenu::Go(Page next)
	{
		RaceAudio::PlayUi(GetAudio(), RaceSound::Select, 0.6f);
		Turn([this, next] { page = next; });
	}

	void RacingMenu::Turn(std::function<void()> change)
	{
		turning = true;
		Engine::ScreenSwipe::Cut(*this,
			[this, change = std::move(change)]
			{
				turning = false;

				if (screen) // Not left meanwhile.
				{
					change();
					Refresh();
				}
			});
	}

	void RacingMenu::Back()
	{
		Page next = Page::Main;

		switch (page)
		{
		case Page::Track:
		case Page::Cup:
		case Page::Options:
		case Page::Graphics:
		case Page::Audio:
			break;
		case Page::Car:
			next = Page::Event;
			break;
		case Page::Event:
			next = CurrentSession().Cup.On ? Page::Cup : Page::Track;
			break;
		case Page::Count:
			return;
		case Page::Main:
			Turn([this] { SetAttract(true); });
			RaceAudio::PlayUi(GetAudio(), RaceSound::Back, 0.6f);
			return;
		}

		RaceAudio::PlayUi(GetAudio(), RaceSound::Back, 0.6f);
		Turn([this, next] { page = next; });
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

		CourseLoader::Begin(*this, session.Track + session.Route * TrackCount);
		CourseLoader::Update(*this);
	}

	void RacingMenu::BeginFolderEdit()
	{
		folder = std::make_unique<Engine::UiPage>(*this, "Assets/Ui/MusicFolder.swimprefab");
		const std::u8string path = Music().Folder().u8string();
		folder->GetView().SetText("Field", std::string(reinterpret_cast<const char*>(path.data()), path.size()));

		if (const UiNodeId field = folder->GetView().Find("Field"))
		{
			folder->GetDocument()->SetEditable(field, true);
			folder->GetDocument()->Focus(field);
		}
	}

	void RacingMenu::EndFolderEdit(bool apply)
	{
		const UiNodeId field = folder->GetView().Find("Field");
		std::string text = field ? folder->GetDocument()->GetText(field) : std::string();
		folder.reset();

		if (apply)
		{
			// Quotes from a pasted path are dropped.
			text.erase(std::remove(text.begin(), text.end(), '"'), text.end());

			if (auto* commands = GetServices().Commands; commands && !text.empty())
			{
				if (auto* variable = commands->FindVariable("racing_music_folder"))
				{
					variable->SetString(text);
				}
			}

			AttachMusic(*this);
		}

		Refresh();
	}

	void RacingMenu::Update(double dt)
	{
		const Engine::GameGraphics::FrameScope graphics(*this, garage);
		(void)dt;
		const float realDt = static_cast<float>(GetTime().RealDelta);
		time += realDt;
		Engine::ScreenSwipe::Update(*this, realDt);
		furniture.Update();

		if (FollowCars())
		{
			shownCarType = -1;
		}

		if (screen)
		{
			screen->Update(realDt);
			title->Update(realDt);
		}

		if (++shownFor >= 3 && (reel.Complete() || shownFor > 20)) // Not for long: the card comes in then.
		{
			Engine::ScreenSwipe::Arrive(*this);
		}

		if (!Engine::ScreenSwipe::Active())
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
			Engine::ScreenSwipe::Go(*this, "load RacingRace");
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

		if (folder)
		{
			folder->Update(realDt);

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

		if (mapPending && FindTrackPreview(CurrentSession().Track + CurrentSession().Route * TrackCount))
		{
			ShowTrack();
		}

		if (screen)
		{
			const std::string& song = Music().NowPlaying();
			screen->GetView().SetText("Song", song.empty() ? std::string() : "NOW PLAYING: " + song);
		}

		if (const bool wantGarage = page == Page::Car && !attract; wantGarage != garage)
		{
			ShowGarage(wantGarage);
		}

		if (garage)
		{
			// The turntable. The first time its car may still be on its way.
			ShowCarModel();
			spin += realDt * GarageSpin;
			car.Place(*this, stage.CarAt, stage.CarTurn * glm::angleAxis(spin, glm::vec3(0, 1, 0)));

			if (auto* cameras = GetCameraSystem())
			{
				const glm::vec3 eye = stage.Eye + glm::vec3(std::sin(time * 0.3f), 0.5f * std::sin(time * 0.23f), 0.0f) * stage.Sway;
				cameras->GetCamera().LookAt(eye, stage.Target);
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

		if (leaving || turning || rows.empty())
		{
			return;
		}

		if (attract)
		{
			list.Forget();

			if (input.Pressed(Pad::Confirm) || input.Pressed(Pad::Pause))
			{
				Turn([this] { SetAttract(false); });
				RaceAudio::PlayUi(GetAudio(), RaceSound::Go, 0.7f);
			}

			return;
		}

		int& choice = selected[static_cast<int>(page)];
		const int count = static_cast<int>(rows.size());

		// The mouse: pointing selects a row, clicking confirms it (or steps its value).
		const auto canPick = [&](int index) { return index >= 0 && index < count && !rows[static_cast<std::size_t>(index)].Header; };
		const int clicked = list.TakeClicked();

		if (const int hovered = list.TakeHovered(); clicked < 0 && canPick(hovered) && hovered != choice)
		{
			choice = hovered;
			RaceAudio::PlayUi(GetAudio(), RaceSound::Move, 0.4f);
			Refresh();
			return;
		}

		if (canPick(clicked))
		{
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
				Refresh();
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
				Refresh();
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
				Refresh();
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
		furniture.Stop();
		reel.Destroy(*this);
		folder.reset();
		title.reset();
		screen.reset();
		rows.clear();
		look.Leave(*this);
		return 0;
	}

} // namespace TakedownRush
