#include "Racing/RaceHud.h"

#include "Engine/Runtime/GameGraphics.h"

#include "Engine/Runtime/UiLibrary.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Racing/CourseFile.h"
#include "Racing/RaceCommands.h"
#include "Racing/RaceProgress.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace TakedownRush
{

	namespace
	{

		using namespace Swim::UI;
		using namespace RaceColors;

		constexpr std::uint32_t Red = 0xff2a1a;
		constexpr std::uint32_t Cyan = 0x38e1ff;
		constexpr std::uint32_t Green = 0x9cff3a;
		constexpr std::uint32_t Magenta = 0xff2fb4;
		constexpr float CalloutSize = 80.0f; // One as large as in the prefab.
		constexpr float CalloutSeconds = 1.3f; // Then it goes.
		constexpr const char* TimeOfNobody = "--:--.--";

		std::uint32_t Hex(const glm::vec3& c)
		{
			const auto ch = [](float v)
			{
				return static_cast<std::uint32_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
			};
			return (ch(c.r) << 16) | (ch(c.g) << 8) | ch(c.b);
		}

		std::string Fixed1(float v)
		{
			char text[32];
			std::snprintf(text, sizeof(text), "%.1f", v);
			return text;
		}

		const char* CauseText(WreckCause cause)
		{
			switch (cause)
			{
			case WreckCause::Wall:
				return "HIT THE WALL";
			case WreckCause::Traffic:
				return "HEAD-ON";
			case WreckCause::Rolled:
				return "ROLLED IT";
			case WreckCause::OffTrack:
				return "OFF THE ROAD";
			default:
				return "";
			}
		}

		// A row of a table, the player's or another driver's: the part of it to write in.
		std::string PickRow(Engine::UiView& row, int place, bool own)
		{
			row.SetVisible("Own", own);
			row.SetVisible("Other", !own);
			row.SetTextColor("Other/Place", RaceColor(place == 1 ? Yellow : White));
			return own ? "Own/" : "Other/";
		}

	} // namespace

	void RaceHud::Build(Engine::Scene& scene, const RaceDirector& race)
	{
		auto* render = scene.GetRenderServices();

		if (!render || !render->Ui)
		{
			return;
		}

		Destroy(scene);
		library = render->Ui->GetLibrary();
		inset = glm::vec2(0.0f);
		gauges = 1.0f;
		songShown.clear();
		songFor = 0.0f;
		songOut = covered = false;
		countdownAge = 10.0f;
		resultsShown = cupShown = false;
		foundNow = 0;
		resultsRefresh = resultsWait = 0.0f;
		controlsFor = 9.0f;

		page = std::make_unique<Engine::UiPage>(scene, "Assets/Ui/RaceHud.swimprefab");
		song = std::make_unique<Engine::UiPage>(scene, "Assets/Ui/Song.swimprefab");
		song->SetVisible(false);
		breaker = std::make_unique<Engine::UiPage>(scene, "Assets/Ui/CrashBreaker.swimprefab");
		breaker->SetVisible(false);

		Engine::UiView& view = page->GetView();
		const Session& session = race.GetSession();
		view.SetVisible("Lap/Damage", session.Mode == GameMode::RoadRage && session.Totalling);
		view.SetText("Lap/Caption", session.Mode == GameMode::RoadRage ? "TAKEDOWNS" : "LAP");
		view.SetText("Event/Name", session.Cup.On ? "GRAND PRIX" : ModeName(session.Mode));
		view.SetText("Speed/Unit", UseMph() ? "MPH" : "KM/H");
		view.SetVisible("Countdown", false);
		view.SetVisible("Go", false);
		view.Repeat("Callout", 0); // Made as they come.
		FillRows(view, "Marker", race.Cars().size(), [](Engine::UiView& marker, std::size_t) { marker.SetVisible("", false); });
		boostMeter.Build(*page->GetDocument(), view.Find("Boost/Fire"));
		BuildMinimap(race);
	}

	void RaceHud::BuildMinimap(const RaceDirector& race)
	{
		mapDots.clear();
		const UiNodeId node = page->GetView().Find("Map");

		if (!node)
		{
			return;
		}

		const Track& track = race.GetTrack();
		glm::vec2 lo(1e9f), hi(-1e9f);

		for (int p = 0; p < track.GetPathCount(); ++p)
		{
			for (const TrackSample& sample : track.GetPath(p).Samples)
			{
				lo = glm::min(lo, glm::vec2(sample.Position.x, sample.Position.z));
				hi = glm::max(hi, glm::vec2(sample.Position.x, sample.Position.z));
			}
		}

		map = MapFrame(lo, hi, 0.064f);
		const auto dot = [&](const glm::vec3& position, float size, std::uint32_t color, float alpha)
		{
			return AddMapDot(*page->GetDocument(), node, map(position), size, RaceColor(color, alpha));
		};

		for (int p = track.GetPathCount() - 1; p >= 0; --p)
		{
			const auto& samples = track.GetPath(p).Samples;
			const float step = map.Extent / 74.0f; // Close enough to look like a line.
			const int every = std::max(1, static_cast<int>(step / track.GetPath(p).Spacing));

			for (std::size_t i = 0; i < samples.size(); i += static_cast<std::size_t>(every))
			{
				dot(samples[i].Position, p == 0 ? 5.0f : 4.0f, p == 0 ? 0xd8d2c4u : 0x8ec4ffu, p == 0 ? 0.85f : 0.7f);
			}
		}

		dot(track.Sample(0, 0.0f).Position, 9.0f, 0xffffff, 1.0f);

		for (const RaceCar& car : race.Cars())
		{
			const bool me = car.Index == race.PlayerIndex();
			mapDots.push_back(dot(car.Position, me ? 15.0f : 11.0f, me ? 0xffffffu : Hex(GetPaint(car.Setup.Look.Paint)), 1.0f));
		}
	}

	void RaceHud::Destroy(Engine::Scene&)
	{
		shouts.clear(); // They stand in the page.
		mapDots.clear();
		standings.reset();
		results.reset();
		breaker.reset();
		song.reset();
		page.reset();
	}

	void RaceHud::Count(const std::string& text)
	{
		const bool go = text.empty();
		Engine::UiView& view = page->GetView();
		view.SetText("Countdown", text);
		view.SetVisible("Countdown", !go);
		view.SetVisible("Go", go);
		view.Play(go ? "Go" : "Count");
		countdownAge = 0.0f;
	}

	void RaceHud::ScaleCallout(Engine::UiParts& parts, float size)
	{
		const float scale = size / CalloutSize;

		for (Engine::UiPart& part : parts.Items)
		{
			part.Element.Width *= part.Element.WidthFit == Engine::UiFit::Pixels ? scale : 1.0f;
			part.Element.Height *= part.Element.HeightFit == Engine::UiFit::Pixels ? scale : 1.0f;
			part.Element.Padding *= scale;
			part.Element.Margin *= scale;
			part.Element.Gap *= scale;

			if (part.Label)
			{
				// The smaller line stays readable.
				part.Label->Size = std::max(part.Label->Size * scale, std::min(part.Label->Size, 17.0f));
			}
		}
	}

	void RaceHud::Callout(const std::string& text, const std::string& sub, std::uint32_t color, float size)
	{
		// Nothing shouts over the results.
		const Engine::UiPart* pattern = page && !resultsShown ? FindPart(page->GetView(), "Callout") : nullptr;
		const UiNodeId column = pattern ? page->GetView().Find("Callouts") : UiNodeId{};

		if (!column)
		{
			return;
		}

		// Oldest out first when the stack is full.
		while (shouts.size() >= 2)
		{
			shouts.erase(shouts.begin());
		}

		// The big news has a bigger word and sign than the prefab's, the small news smaller ones.
		Engine::UiParts parts = page->GetView().GetParts().Take(pattern->Id);
		ScaleCallout(parts, size);
		auto view = std::make_unique<Engine::UiView>(page->GetDocument(), column, *library);
		view->SetParts(std::move(parts));
		const glm::vec4 shade = RaceColor(color == White || color == Yellow ? Gold : color);
		view->SetText("Word", text);
		view->SetTextColor("Word", shade);
		view->SetBackground("Stripe", RaceColor(color == White ? Gold : color, 0.95f));
		view->SetText("Under", sub);
		view->SetVisible("Under", !sub.empty());
		view->Show();
		shouts.push_back({ std::move(view), 0.0f });
	}

	void RaceHud::OnEvent(const RaceEvent& event, const RaceDirector& race)
	{
		if (!page)
		{
			return;
		}

		const int me = race.PlayerIndex();
		const bool mine = event.Car == me;
		const auto name = [&](int car)
		{
			return car >= 0 && car < static_cast<int>(race.Cars().size()) ? race.Cars()[static_cast<std::size_t>(car)].Setup.Name : std::string("?");
		};

		switch (event.Kind)
		{
		case RaceEventKind::Countdown:
			Count(std::to_string(static_cast<int>(event.Value)));
			break;
		case RaceEventKind::Go:
			Count("");
			break;
		case RaceEventKind::Takedown:
			if (mine)
			{
				const char* titles[] = { "TAKEDOWN!", "TRAFFIC TAKEDOWN!", "WALL TAKEDOWN!", "BREAKER TAKEDOWN!" };
				const int kind = std::clamp(static_cast<int>(event.Value), 0, 3);
				Callout(titles[kind], name(event.Other) + "  +BOOST", Yellow, 76.0f);
			}
			else if (event.Other == me)
			{
				Callout("TAKEN OUT", "BY " + name(event.Car), Red, 64.0f);
			}

			break;
		case RaceEventKind::CrashBreaker:
		{
			const int racers = static_cast<int>(event.Value);
			const std::string caught = racers > 0 ? std::to_string(racers) + (racers == 1 ? " RIVAL" : " RIVALS") : std::string("NO RIVALS");
			Callout("CRASH BREAKER!", caught + "  +" + std::to_string(event.Other) + " TRAFFIC  +BOOST", Orange, 84.0f);
			break;
		}
		case RaceEventKind::Revenge:
			if (mine)
			{
				Callout("REVENGE!", name(event.Other), Magenta, 84.0f);
			}

			break;
		case RaceEventKind::Wrecked:
			if (mine && event.Cause != WreckCause::Takedown && event.Cause != WreckCause::Eliminated)
			{
				Callout("WRECKED", CauseText(event.Cause), Red, 64.0f);
			}

			break;
		case RaceEventKind::TrafficCheck:
			if (mine)
			{
				Callout("TRAFFIC CHECK", "+BOOST", Green, 50.0f);
			}

			break;
		case RaceEventKind::NearMiss:
			if (mine)
				Callout(event.Value > 0.5f ? "ONCOMING NEAR MISS" : "NEAR MISS", "+BOOST", Cyan, 46.0f);
			break;
		case RaceEventKind::Oncoming:
			if (mine)
				Callout("ONCOMING", Fixed1(event.Value) + " SEC", Orange, 46.0f);
			break;
		case RaceEventKind::Drift:
			if (mine)
				Callout("DRIFT", Fixed1(event.Value) + " SEC", Orange, 46.0f);
			break;
		case RaceEventKind::Air:
			if (mine)
				Callout(event.Value > 1.6f ? "HUGE AIR" : (event.Value > 0.6f ? "BIG AIR" : "AIR"), Fixed1(event.Value) + " SEC", Cyan, 52.0f);
			break;
		case RaceEventKind::StuntDone:
			if (mine)
			{
				Callout("NAILED IT!", Fixed1(event.Value) + " SEC AIR  +BOOST", Cyan, 70.0f);
			}

			break;
		case RaceEventKind::Shielded:
			if (mine)
			{
				Callout("SHIELDED", name(event.Other) + " WRECKED YOU: NO REVENGE", White, 46.0f);
			}

			break;
		case RaceEventKind::Shunt:
			if (mine)
			{
				Callout("SHUNT", name(event.Other), White, 40.0f);
			}

			break;
		case RaceEventKind::Lap:
			if (mine)
			{
				Callout("LAP " + std::to_string(static_cast<int>(event.Value)), "", White, 56.0f);
			}

			break;
		case RaceEventKind::FinalLap:
			if (mine)
				Callout("FINAL LAP", "", Yellow, 70.0f);
			break;
		case RaceEventKind::Eliminated:
			Callout(mine ? "ELIMINATED" : name(event.Car) + " ELIMINATED", "", Red, mine ? 80.0f : 48.0f);
			break;
		case RaceEventKind::Finished:
			if (mine)
			{
				Callout(event.Value <= 1.0f ? "WINNER!" : Ordinal(static_cast<int>(event.Value)) + " PLACE", "", Yellow, 90.0f);
			}

			break;
		case RaceEventKind::BoostFull:
			if (mine)
			{
				Callout("BOOST READY", "", Orange, 36.0f);
				boostMeter.Flash();
			}

			break;
		case RaceEventKind::BoostChain:
			if (mine)
			{
				Callout("BOOST CHAIN X" + std::to_string(static_cast<int>(event.Value) + 1), "FULL BAR", Orange, 40.0f);
				boostMeter.Flash();
			}

			break;
		case RaceEventKind::Totalled:
			if (mine)
				Callout("TOTALLED", "", Red, 90.0f);
			break;
		case RaceEventKind::TargetReached:
			Callout("TARGET REACHED", std::to_string(race.Player().Takedowns) + " TAKEDOWNS", Yellow, 80.0f);
			break;
		default:
			break;
		}
	}

	void RaceHud::ShowResults(Engine::Scene& scene, const RaceDirector& race)
	{
		resultsShown = true;
		const Session& session = CurrentSession();
		results = std::make_unique<Engine::UiPage>(scene, "Assets/Ui/Results.swimprefab");
		Engine::UiView& view = results->GetView();
		view.SetText("Headline", session.ResultHeadline.empty() ? "RACE OVER" : session.ResultHeadline);
		view.SetText("Event", EventName(session) + "  -  " + race.GetTrack().GetTheme().Name);
		const auto part = [track = race.GetSession().Track](const char* what, Find kind)
		{
			const FindCount count = CountFinds(track, kind);
			return std::string(what) + " " + std::to_string(count.Found) + "/" + std::to_string(count.Total);
		};
		view.SetText("Finds", part("BILLBOARDS", Find::Board) + "     " + part("TAKEDOWN SPOTS", Find::Target) + "     " + part("BIG JUMP", Find::Jump) +
				(foundNow > 0 ? "     " + std::to_string(foundNow) + " NEW" : std::string()));

		if (foundNow > 0)
		{
			view.SetTextColor("Finds", RaceColor(Yellow));
		}

		view.SetText("Next", session.Cup.On ? "ENTER / A: GRAND PRIX POINTS" : "ENTER / A: PODIUM");
		FillResults(race);
	}

	void RaceHud::Found(const std::string& text, const std::string& sub, bool first)
	{
		foundNow += first ? 1 : 0;

		if (!resultsShown)
		{
			Callout(text, sub, first ? Yellow : Orange, first ? 52.0f : 38.0f);
		}
	}

	void RaceHud::FillResults(const RaceDirector& race)
	{
		const Session& session = CurrentSession();
		const GameMode mode = race.GetSession().Mode;
		FillRows(results->GetView(), "Row", session.Standings.size(),
			[&](Engine::UiView& row, std::size_t i)
			{
				const PodiumEntry& entry = session.Standings[i];
				const int place = static_cast<int>(i) + 1;
				const std::string in = PickRow(row, place, entry.Player);
				row.SetText(in + "Place", Ordinal(place));
				row.SetText(in + "Name", entry.Name);
				row.SetVisible(in + "Time", mode != GameMode::RoadRage);
				row.SetText(in + "Time", entry.Time >= 0.0f ? FormatTime(entry.Time) : mode == GameMode::Eliminator ? "OUT" : TimeOfNobody);
				row.SetTextColor("Other/Time", RaceColor(entry.Estimated ? Grey : White)); // Grey while it is still out on the road.
				row.SetText(in + "Takedowns", "TAKEDOWNS " + std::to_string(entry.Takedowns));
				row.SetVisible(in + "Points", session.Cup.On);
				row.SetText(in + "Points", "+" + std::to_string(PointsFor(place)));
				row.SetTextColor("Other/Points", RaceColor(PointsFor(place) > 0 ? Yellow : Grey));
			});
	}

	void RaceHud::ShowCup(Engine::Scene& scene)
	{
		if (!page || cupShown)
		{
			return;
		}

		cupShown = true;
		results.reset();
		standings = std::make_unique<Engine::UiPage>(scene, "Assets/Ui/CupStandings.swimprefab");
		Engine::UiView& view = standings->GetView();
		const GrandPrix& cup = CurrentSession().Cup;
		view.SetText("Headline", cup.Last() ? "FINAL STANDINGS" : "GRAND PRIX STANDINGS");
		view.SetText("After", "AFTER RACE " + std::to_string(cup.Current) + " OF " + std::to_string(cup.Rounds.size()));
		FillRows(view, "Row", cup.Table.size(),
			[&](Engine::UiView& row, std::size_t i)
			{
				const GrandPrix::Driver& driver = cup.Drivers[static_cast<std::size_t>(cup.Table[i])];
				const int place = static_cast<int>(i) + 1;
				const std::string in = PickRow(row, place, cup.Table[i] == 0);
				row.SetText(in + "Place", Ordinal(place));
				row.SetText(in + "Name", driver.Name);
				row.SetText(in + "Earned", driver.Earned > 0 ? "+" + std::to_string(driver.Earned) : "-");
				row.SetText(in + "Points", std::to_string(driver.Points) + " PTS");
				row.SetText(in + "Wins", driver.Wins > 0 ? std::to_string(driver.Wins) + (driver.Wins == 1 ? " WIN" : " WINS") : " ");
			});
		view.SetVisible("Next", !cup.Last());
		view.SetVisible("Podium", cup.Last());

		if (!cup.Last())
		{
			const GrandPrix::Round& next = cup.Rounds[static_cast<std::size_t>(cup.Current)];
			const auto mine = std::find(cup.Grid.begin(), cup.Grid.end(), 0);
			view.SetText("Next/Track", std::string("NEXT: ") + GetTrackTheme(next.Track).Name + "  -  " + UpperCase(GetCourse(next.Track + next.Route * TrackCount).RouteName));
			view.SetText("Next/Grid", "YOU START " + Ordinal(static_cast<int>(mine - cup.Grid.begin()) + 1) + " ON THE GRID");
		}
	}

	void RaceHud::Cover(bool value)
	{
		if (!page || value == covered)
		{
			return;
		}

		covered = value;
		song->SetVisible(!value && songOut);

		if (value)
		{
			breaker->SetVisible(false); // Update shows it again.
		}

		for (Engine::UiPage* one : { page.get(), results.get(), standings.get() })
		{
			if (one)
			{
				one->SetVisible(!value);
			}
		}
	}

	void RaceHud::Update(Engine::Scene& scene, const RaceDirector& race, float realDt, bool cinematic, const std::string& nowPlaying)
	{
		if (!page)
		{
			return;
		}

		const RaceCar& me = race.Player();
		const Session& session = race.GetSession();
		Engine::UiView& view = page->GetView();
		int alive = 0;

		for (const RaceCar& car : race.Cars())
		{
			alive += car.Eliminated ? 0 : 1;
		}

		// Gauges fade away for the cinematic cameras.
		if (const float want = cinematic || race.Phase() == RacePhase::Intro ? 0.0f : 1.0f; gauges != want)
		{
			gauges = std::abs(gauges - want) < 0.02f ? want : gauges + (want - gauges) * std::min(1.0f, realDt * 8.0f);
			view.SetOpacity("Gauges", gauges);
		}

		view.SetText("Place/Number", std::to_string(me.Place));
		view.SetText("Place/Of", "/" + std::to_string(session.Mode == GameMode::Eliminator ? alive : static_cast<int>(race.Cars().size())));
		view.SetText("Lap/Time", FormatTime(race.RaceTime()));

		switch (session.Mode)
		{
		case GameMode::Race:
			view.SetText("Lap/Number", std::to_string(race.LapOf(me)));
			view.SetText("Lap/Of", "/" + std::to_string(race.Laps()));
			view.SetText("Lap/Note", me.Takedowns > 0 ? "TAKEDOWNS " + std::to_string(me.Takedowns) : "");
			break;
		case GameMode::Eliminator:
			view.SetText("Lap/Number", std::to_string(race.LapOf(me)));
			view.SetText("Lap/Of", "");
			view.SetText("Lap/Note", std::to_string(alive) + " LEFT - LAST PLACE OUT EVERY LAP");
			break;
		case GameMode::RoadRage:
			view.SetText("Lap/Number", std::to_string(me.Takedowns));
			view.SetText("Lap/Of", "/" + std::to_string(session.TakedownTarget));
			view.SetText("Lap/Note", session.Totalling ? "DAMAGE" : "");
			view.SetValue("Lap/Damage", std::clamp(me.Damage, 0.0f, 1.0f));
			break;
		}

		const float speed = me.Speed() * (UseMph() ? 2.23694f : 3.6f);
		view.SetText("Speed/Number", std::to_string(static_cast<int>(speed + 0.5f)));
		view.SetText("Boost/Times", "x" + std::to_string(std::max(static_cast<int>(std::clamp(me.Boost, 0.0f, 1.0f) * 4.0f + 0.001f), 1)));

		boostMeter.Update(*page->GetDocument(), scene.GetContent(), me.Boost, me.Boosting, realDt);

		if (const auto line = TakeCallout())
		{
			Callout(line->Text, line->Under, Yellow, line->Size);
		}

		// The countdown's number goes after a moment.
		countdownAge += realDt;

		if (countdownAge >= 0.9f)
		{
			view.SetVisible("Countdown", false);
			view.SetVisible("Go", false);
		}

		controlsFor = std::max(0.0f, controlsFor - realDt);
		view.SetVisible("Controls", controlsFor > 0.0f && race.Phase() != RacePhase::Finished);

		for (Shout& shout : shouts)
		{
			const float before = std::exchange(shout.Age, shout.Age + realDt);

			if (before <= CalloutSeconds && shout.Age > CalloutSeconds)
			{
				shout.View->Hide();
			}

			shout.View->Update(realDt);
		}

		std::erase_if(shouts, [](const Shout& shout) { return shout.Age > CalloutSeconds && !shout.View->IsMoving(); });

		// The song: in at a new track or a new race, held for a while, then away.
		if (nowPlaying != songShown)
		{
			songShown = nowPlaying;
			songFor = nowPlaying.empty() ? 0.0f : 5.5f;

			if (!nowPlaying.empty())
			{
				(*song)->SetText("Title", nowPlaying);
			}
		}

		songFor = std::max(0.0f, songFor - realDt);

		if (const bool want = songFor > 0.0f && !cinematic; want != songOut)
		{
			songOut = want;

			if (want)
			{
				song->SetVisible(true);
				(*song)->Show();
			}
			else
			{
				(*song)->Hide();
			}
		}

		// Crash breaker prompt: up for the whole sequence, the fuse burning down until the blast.
		breaker->SetVisible(race.BreakerOn());

		if (race.BreakerOn())
		{
			(*breaker)->SetVisible("Ready", race.BreakerReady());
			(*breaker)->SetVisible("Fired", !race.BreakerReady());
			(*breaker)->SetValue("Fuse", race.BreakerFuseLeft());
		}

		for (std::size_t i = 0; i < mapDots.size() && i < race.Cars().size(); ++i)
		{
			const RaceCar& car = race.Cars()[i];
			UiDocument& document = *page->GetDocument();

			if (document.Contains(mapDots[i]))
			{
				UiStyle style = document.GetStyle(mapDots[i]);
				const glm::vec2 at = map(car.Position);
				style.AnchorMin = style.AnchorMax = { at.x, at.y };
				style.Visible = !car.Eliminated;
				document.SetStyle(mapDots[i], style);
			}
		}

		MoveMarkers(scene, race, cinematic);

		if (race.Phase() == RacePhase::Finished && !resultsShown && race.RaceTime() >= 0.0f)
		{
			resultsWait += realDt;
		}
		else if (results)
		{
			resultsRefresh += realDt;

			if (resultsRefresh > 0.2f)
			{
				resultsRefresh = 0.0f;
				FillResults(race);
			}
		}

		inset = Engine::GameGraphics::PictureInset(scene);

		for (Engine::UiPage* one : { page.get(), song.get(), breaker.get(), results.get(), standings.get() })
		{
			if (one)
			{
				KeepInPicture(*one, inset);
				one->Update(realDt);
			}
		}
	}

	// A triangle over each rival. Where they are is the world's doing, so this goes past the view.
	void RaceHud::MoveMarkers(Engine::Scene& scene, const RaceDirector& race, bool cinematic)
	{
		UiDocument& document = *page->GetDocument();
		const RaceCar& me = race.Player();
		auto* cameras = scene.GetCameraSystem();
		const UiRect bounds = document.GetBounds(page->GetView().Find("Markers"));
		const auto picture = cameras ? cameras->GetMainViewportPixels() : decltype(cameras->GetMainViewportPixels()){};
		const float toLogical = picture.Width > 0 ? bounds.Width / (static_cast<float>(picture.Width) * (1.0f - 2.0f * inset.x)) : 1.0f;
		const int rival = race.PlayerRival();

		const auto place = [&](Engine::UiView& marker, std::size_t i)
		{
			const RaceCar& car = race.Cars()[i];
			const UiNodeId node = marker.Find("");
			UiStyle style = document.GetStyle(node);
			bool show = false;

			if (static_cast<int>(i) != race.PlayerIndex() && cameras && !cinematic && !car.Eliminated && race.Phase() != RacePhase::Intro)
			{
				const float distance = glm::length(car.Position - me.Position);

				// Road Rage: prey is marked from far off (round bends, through the haze), so a flock
				// up the road shows before the cars do.
				const float markRange = race.GetSession().Mode == GameMode::RoadRage ? 450.0f : 160.0f;

				if (distance < markRange && distance > 6.0f)
				{
					if (const auto screen = cameras->WorldToScreen(car.Position + glm::vec3(0.0f, car.Tuning.HalfExtents.y + 1.4f, 0.0f)))
					{
						// z is the view depth in metres (not 0..1): on screen and in front. Beside the
						// camera the point runs off to millions of pixels, which is no place for a node.
						const float sw = static_cast<float>(picture.Width);
						const float sh = static_cast<float>(picture.Height);
						const float sx = screen->x - static_cast<float>(picture.X);
						const float sy = screen->y - static_cast<float>(picture.Y);
						show = screen->z > 0.5f && sx > 0.0f && sx < sw && sy > 0.0f && sy < sh;

						if (show)
						{
							style.Offset = { (sx - inset.x * sw) * toLogical, (sy - inset.y * sh) * toLogical };
						}
					}
				}
			}

			if (show)
			{
				// Distant ones shrink a little, and stand where they stood.
				style.Scale = std::clamp(1.2f - glm::length(car.Position - me.Position) / 200.0f, 0.55f, 1.0f);
				style.Offset.Y += style.Height.Value * (1.0f - style.Scale) * 0.5f;
				const bool revenge = static_cast<int>(i) == rival; // The one who last took you out.
				marker.SetVisible("Rival", !revenge);
				marker.SetVisible("Revenge", revenge);
			}

			style.Visible = show;
			document.SetStyle(node, style);
		};
		FillRows(page->GetView(), "Marker", race.Cars().size(), place);
	}

} // namespace TakedownRush
