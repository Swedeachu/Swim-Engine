#include "Scenes/StrikersMatch.h"

#include "Engine/Input/InputSystem.h"
#include "Engine/Platform/FileSystem.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"
#include "Engine/Runtime/MusicPlayer.h"
#include "Engine/Runtime/ScreenSwipe.h"
#include "StrikersCommands.h"
#include "StrikersSession.h"
#include "Ui/StrikersKit.h"
#include "Ui/StrikersLoadingCard.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <thread>

namespace SuperStrikers
{


	namespace
	{

		constexpr float LeastSeconds = 2.4f; // The poster is worth a look.
		constexpr int SettleFrames = 14;
		constexpr int TestLoadFrames = 500;
		constexpr float CelebrationSeconds = 3.2f;
		constexpr std::uint32_t ReelTicks = static_cast<std::uint32_t>(MatchReel::Seconds) * 60u;

		// The side a person plays or coaches in a setup; -1 nobody.
		int PersonIn(const MatchSetup& setup)
		{
			const Session& session = CurrentSession();

			switch (session.Mode)
			{
			case PlayMode::Exhibition:
				return session.PlayerAway ? 1 : 0;
			case PlayMode::Arena:
				return 0;
			case PlayMode::Cup:
				return setup.Teams[0] == session.Cup.Player() ? 0 : setup.Teams[1] == session.Cup.Player() ? 1 : -1;
			default:
				return -1;
			}
		}

	} // namespace

	int StrikersMatch::Person() const
	{
		return day && day->Live() == own ? PersonIn(day->Result(own).Setup()) : -1;
	}

	// --- Getting ready. ---------------------------------------------------------------------

	int StrikersMatch::Init()
	{
		look.Enter(*this);
		const Engine::GameGraphics::FrameScope graphics(*this);
		auto* render = GetRenderServices();
		drawn = render && render->HasRenderer();
		SetUp();

		if (!drawn)
		{
			// Nobody is watching: straight to the whistle.
			stage = Stage::Playing;
			Reveal();
			return 0;
		}

		MakeReady();

		if (render->Ui)
		{
			LoadingCard::Hold(*render->Ui, true);
		}

		Engine::ScreenSwipe::Prepare(*this);
		return 0;
	}

	void StrikersMatch::SetUp()
	{
		Session& session = CurrentSession();
		session.HasResult = false;
		started = leaving = finishing = wandering = swapping = overSkipped = replayAsked = false;
		stage = Stage::Making;
		loadTime = overFor = owed = hitStop = goalFor = whip = flightSlow = 0.0f;
		pace = 1.0f;
		settle = shownFor = arriving = 0;
		wanted = -1;
		cut = true;
		reel.Clear();
		past.clear();
		replay.Stop();
		goal.reset();
		foul.reset();
		foulAgain = false;
		cardSince = -1.0f;
		strike.reset();
		arena = session.Mode == PlayMode::Arena;
		next = MakeSetup(session);
		day = std::make_unique<MatchDay>();
		day->Add(session.Mode == PlayMode::Cup ? session.CupFixture : -1, next);
		own = 0;

		if (session.Mode == PlayMode::Cup)
		{
			// The rest of the round at the same time, but for the person's own if this is not it.
			Session one = session;

			for (const int index : session.Cup.Current())
			{
				if (index != session.CupFixture && index != session.Cup.PlayerFixture() && !session.Cup.Fixtures()[static_cast<std::size_t>(index)].Played)
				{
					one.CupFixture = index;
					day->Add(index, MakeSetup(one));
				}
			}
		}

		day->Begin(0);
		before = now = shown = Game().View();
	}

	void StrikersMatch::MakeReady()
	{
		const Pitch pitch = MakePitch(next.Rules);
		Cast::Prepare(*this, next.Teams[0], next.Teams[1]);
		Stadium::Preload(*this, next.Stadium, pitch, next.Teams[0], next.Teams[1]);
		nettings.Stop();
		nettings.Start("strikers nets",
			[pitch](const std::atomic<bool>&)
			{
				GoalNets::Prepare(pitch);
				return true;
			});
	}

	bool StrikersMatch::IsMade()
	{
		const bool cast = Cast::Update(*this);
		const bool lying = PitchThings::Prepare(*this, next.Teams[0], next.Teams[1]);
		return cast && lying && nettings.IsReady() && Stadium::GetProgress(*this) >= 1.0f;
	}

	bool StrikersMatch::PutGround(double seconds)
	{
		if (!stadium.IsStarted())
		{
			stadium.Start(*this, next.Stadium, MakePitch(next.Rules), next.Teams[0], next.Teams[1]);
		}

		return stadium.Load(*this, seconds);
	}

	void StrikersMatch::PutPeople()
	{
		const Pitch& pitch = Game().Field();
		nets.Spawn(*this, pitch);
		people.Spawn(*this, next);
		ball.Spawn(*this, next);
		things.Spawn(*this, next.Teams[0], next.Teams[1]);
		fx.Start(*this, next, pitch);
		light.Apply(*this, next.Stadium, pitch, next.Sky);
		feel.Reset();
		weight = { next.Rules.Halves, false, false };

		if (const Session& session = CurrentSession(); session.Mode == PlayMode::Cup && session.CupFixture >= 0)
		{
			const Tournament& cup = session.Cup;
			weight.Knockout = cup.IsKnockout(cup.Fixtures()[static_cast<std::size_t>(session.CupFixture)]);
			weight.Final = weight.Knockout && cup.Round() + 1 == cup.RoundCount();
		}

		camera.Start(pitch, [pitch](const glm::vec3& at) { return Stadium::ClampCamera(pitch, at); }, static_cast<std::uint32_t>(next.Seed));
		cut = true;
	}

	void StrikersMatch::TakeAway()
	{
		fx.Stop(*this);
		things.Destroy(*this);
		ball.Destroy(*this);
		people.Destroy(*this);
		nets.Destroy(*this);
		light.Remove(*this);
		stadium.Destroy(*this);
	}

	void StrikersMatch::Load(float realDt)
	{
		loadTime += realDt;

		switch (stage)
		{
		case Stage::Making:
			stage = IsMade() ? Stage::Ground : stage;

			// Test runs draw a thousand pictures a second: here they take their time, and the match
			// always begins at the same frame (TestLoadFrames), so that captures can be repeated.
			if (LogLevel() > 0 && stage == Stage::Making)
			{
				std::this_thread::sleep_for(std::chrono::milliseconds(25));
			}

			break;
		case Stage::Ground:
			stage = PutGround(0.004) ? Stage::People : stage;
			break;
		case Stage::People:
			PutPeople();
			stage = Stage::Settle;
			break;
		case Stage::Settle:
			Draw(0.0f, realDt, false);

			if (++settle > SettleFrames && loadTime >= LeastSeconds && (LogLevel() == 0 || shownFor >= TestLoadFrames) && !Engine::ScreenSwipe::Active())
			{
				stage = Stage::Leaving;
				Engine::ScreenSwipe::Cut(*this, [this] { Reveal(); });
			}

			break;
		default:
			break;
		}

		if (stage != Stage::Playing)
		{
			const float made = 0.5f * (Cast::Progress() + Stadium::GetProgress(*this));
			const float done = stage == Stage::Making ? 0.85f * made : 0.88f + 0.03f * static_cast<float>(stage);
			LoadingCard::Update(*this, realDt, std::min(loadTime / LeastSeconds, done), stage >= Stage::Settle, 1.0f);
		}
	}

	void StrikersMatch::Reveal()
	{
		auto* render = GetRenderServices();

		if (render && render->Ui)
		{
			LoadingCard::Hold(*render->Ui, false);
		}

		if (auto* cameras = GetCameraSystem())
		{
			cameras->RequestCameraCut();
		}

		stage = Stage::Playing;
		started = true;
		arriving = 3;

		if (arena)
		{
			const Session& session = CurrentSession();
			coach.Begin(Game(), session.Drill, GetCareer().ArenaBest, session.Seed);
			before = now = Game().View();
		}

		audio.Start(*this, Game().Setup());
		music.Enter(*this, Place::Play);
		music.SetGround(Game().Setup().Stadium);
		hud.Build(*this, Game());
		BuildPause();
	}

	void StrikersMatch::BuildPause()
	{
		pause.Reset();
		StrikersPause::Hooks hooks;
		hooks.Restart = [this] { Restart(); };
		hooks.Replay = [this] { replayAsked = true; };
		hooks.Quit = [this]
		{
			if (wandering && day->Result(own).Over())
			{
				// Their own match counts; the one being looked at is played out unseen.
				day->Watch(own);
				finishing = true;
				day->Hurry();
				return;
			}

			const PlayMode mode = CurrentSession().Mode;
			SetMenuPage(mode == PlayMode::Cup ? "board" : mode == PlayMode::Arena ? "arena" : "main");
			Leave("load StrikersMenu Super Strikers");
		};
		hooks.Tuned = [this](const Tuning& tuning)
		{
			Game().SetTuning(tuning);
			people.SetScale(tuning.Of(Slider::PlayerScale));
		};
		hooks.Ruled = [this](const MatchRules& rules) { Game().SetRules(Sanitize(rules)); };
		hooks.Weathered = [this](const Weather& weather)
		{
			Game().SetWeather(weather);
			fx.SetWeather(weather);
			audio.SetWeather(weather);

			if (drawn)
			{
				light.Set(*this, weather);
			}
		};
		hooks.GetStyle = [this](int team) { return Game().GetStyle(team); };
		hooks.SetStyle = [this](int team, const Style& style) { Game().SetStyle(team, style); };
		hooks.Managed = [this](bool manager)
		{
			if (const int side = Person(); side >= 0 && !CurrentSession().Autopilot)
			{
				Game().SetControl(side, manager ? Control::Computer : Control::Person);
			}
		};
		pause.Build(*this, Game().Setup().Teams[0], Game().Setup().Teams[1], Person(), std::move(hooks));
	}

	void StrikersMatch::Restart()
	{
		// Through the poster again: the rules may ask for another pitch by now. All of it is made already.
		Session& session = CurrentSession();
		session.Seed = session.Seed * 1664525u + 1013904223u;
		Leave("load StrikersMatch Super Strikers");
	}

	void StrikersMatch::Leave(const std::string& command)
	{
		if (leaving)
		{
			return;
		}

		leaving = true;
		SaveSession();
		Engine::ScreenSwipe::Go(*this, command);
	}

	// --- The match. -------------------------------------------------------------------------

	float StrikersMatch::Pace(float realDt)
	{
		if (hitStop > 0.0f)
		{
			hitStop -= realDt;
			return 0.04f;
		}

		const bool flying = now.Ball.Super && now.Ball.Owner < 0 && now.Now == Phase::Play;
		const bool scored = now.Now == Phase::Goal && now.PhaseTime < 0.55f && !arena;
		const float wantedSlow = flying ? 0.55f : scored ? 0.6f : 0.0f;
		flightSlow += (wantedSlow - flightSlow) * (1.0f - std::exp(-realDt * (wantedSlow > flightSlow ? 16.0f : 5.0f)));
		return 1.0f - flightSlow;
	}

	void StrikersMatch::Play(float seconds, bool person)
	{
		// A long frame is not made up for beyond a tenth of a second.
		owed = std::min(owed + seconds, 0.1f);
		std::array<PlayerInput, 2> inputs{};

		if (const int side = Person(); person && side >= 0)
		{
			PlayerInput& mine = inputs[static_cast<std::size_t>(side)];
			mine = input.Play();
			mine.Move = camera.ToPitch(mine.Move);
			mine.Skill = camera.ToPitch(mine.Skill);
		}

		while (owed >= TickSeconds)
		{
			owed -= TickSeconds;
			Match& match = Game();
			match.Step(inputs);
			const std::vector<MatchEvent> events = match.TakeEvents();

			if (arena)
			{
				const int attempts = coach.Attempts();
				coach.Tick(match, events);

				if (coach.Attempts() != attempts && coach.Best() > GetCareer().ArenaBest && !CurrentSession().Autopilot)
				{
					GetCareer().ArenaBest = coach.Best();
				}
			}

			before = now;
			now = match.View();

			if (IsCut(before, now))
			{
				before = now;
				cut = true;
			}

			reel.Add(now);

			for (const MatchEvent& event : events)
			{
				Handle(event);
			}
		}

		shown = Blend(before, now, owed / TickSeconds);
	}

	void StrikersMatch::Handle(const MatchEvent& event)
	{
		if (LogLevel() >= 1)
		{
			Log(event);
		}

		past.push_back(event);

		while (!past.empty() && past.front().Tick + ReelTicks < event.Tick)
		{
			past.pop_front();
		}

		const float freeze = Game().Setup().Tune.Of(Slider::HitStop);
		const auto hold = [&](float seconds) { hitStop = std::max(hitStop, seconds * freeze); };

		switch (event.Kind)
		{
		case MatchEventKind::Shot:
		case MatchEventKind::SuperStrike:
			strike = event;
			hold(event.Kind == MatchEventKind::SuperStrike ? 0.13f : event.Value > 0.7f ? 0.035f : 0.0f);
			break;
		case MatchEventKind::BigHit:
			hold(0.035f + 0.055f * event.Value);
			break;
		case MatchEventKind::PostHit:
			hold(0.02f + 0.03f * Saturate((event.Value - 8.0f) / 16.0f)); // Felt, not seen: the ball must not hang there.
			break;
		case MatchEventKind::WallSlam:
			hold(0.045f);
			break;
		case MatchEventKind::Foul:
		{
			Highlight highlight;
			highlight.Kick = highlight.Goal = event.Tick;
			highlight.Scorer = event.Player;
			highlight.Fouled = event.Other;
			highlight.Team = event.Team;
			highlight.From = event.Position;
			foul = highlight;
			foulWeight = event.Value;
			foulCard = CardColor::None;
			cardSince = -1.0f;
			break;
		}
		case MatchEventKind::Card:
			foulCard = static_cast<CardColor>(event.Variant);
			cardSince = now.PhaseTime;

			if (foul && foul->Scorer != event.Player)
			{
				foul.reset();
			}

			break;
		case MatchEventKind::Goal:
		case MatchEventKind::OwnGoal:
			if (!arena)
			{
				Highlight highlight;
				highlight.Goal = event.Tick;
				highlight.Kick = strike ? strike->Tick : event.Tick - std::min(event.Tick, 60u);
				highlight.Scorer = event.Player;
				highlight.Team = event.Team;
				highlight.Super = event.Variant == 1;
				highlight.From = strike ? strike->Position : event.Position;
				goal = highlight;
				goalFor = 0.0f;
			}

			break;
		default:
			break;
		}

		const bool scored = event.Kind == MatchEventKind::Goal || event.Kind == MatchEventKind::OwnGoal;
		const float stakes = scored && !arena ? Stakes(now, event.Team, static_cast<int>(event.Value), weight) : 0.0f;
		camera.OnEvent(event, now);
		feel.OnEvent(event, now, Person(), stakes, GetInputSystem());

		if (scored)
		{
			camera.Shake(0.25f + 0.7f * stakes);
			audio.Stir(stakes);
		}

		audio.OnEvent(event, Game());
		hud.OnEvent(event, Game());
		fx.OnEvent(event, now);
	}

	void StrikersMatch::Log(const MatchEvent& event) const
	{
		const bool result = event.Kind == MatchEventKind::Goal || event.Kind == MatchEventKind::OwnGoal || event.Kind == MatchEventKind::FullTime;
		const bool decides = event.Kind == MatchEventKind::Card || event.Kind == MatchEventKind::SuperStrike || event.Kind == MatchEventKind::Ability || event.Kind == MatchEventKind::PowerUsed || event.Kind == MatchEventKind::HalfTime ||
			event.Kind == MatchEventKind::SuddenDeath;

		if (result || (decides && LogLevel() >= 2) || LogLevel() >= 3)
		{
			std::cout << "[Strikers] " << event.Clock << " s, event " << static_cast<int>(event.Kind) << ", team " << static_cast<int>(event.Team) << ", player " << static_cast<int>(event.Player) << ", variant " << static_cast<int>(event.Variant)
					  << ", " << static_cast<int>(now.Teams[0].Score) << '-' << static_cast<int>(now.Teams[1].Score) << '\n';
		}
	}

	void StrikersMatch::Through(std::function<void()> then)
	{
		if (!hud.Wiping())
		{
			hud.Wipe(std::move(then));
		}
	}

	// Nothing between two spells of play has to be waited for.
	void StrikersMatch::SkipDead()
	{
		const bool dead = now.Now == Phase::SetPiece || now.Now == Phase::KickOff || now.Now == Phase::SuddenDeathBreak || (now.Now == Phase::Stoppage && cardSince < 0.0f) || now.Now == Phase::HalfTime;

		if (!dead || arena || hud.Wiping() || now.PhaseTime < 0.25f || !input.Pressed(Pad::Confirm))
		{
			return;
		}

		if (now.Now == Phase::HalfTime)
		{
			input.Spend();
			Through([this] { (void)Game().Skip(); });
		}
		else if (Game().Skip())
		{
			input.Spend(); // Not a pass as well.
		}
	}

	// A card: the culprit makes a case, a hard one is looked at again, then the restart.
	void StrikersMatch::Stoppages()
	{
		if (now.Now == Phase::HalfTime && now.PhaseTime > 5.5f)
		{
			Through([this] { Game().ContinueFromGoal(); });
			return;
		}

		if (now.Now != Phase::Stoppage || cardSince < 0.0f || arena || hud.Wiping())
		{
			return;
		}

		const float since = now.PhaseTime - cardSince;
		const bool hurry = since > 0.3f && input.Pressed(Pad::Confirm);

		if (hurry)
		{
			input.Spend();
		}

		if (since < 1.9f && !hurry)
		{
			return;
		}

		cardSince = -1.0f;
		const bool off = foulCard == CardColor::Blue || foulCard == CardColor::Red;

		if (foul && !hurry && CurrentSession().Replays && (off || foulWeight > 0.8f))
		{
			Through([this] { StartFoulReplay(); });
		}
		else if (off || hurry)
		{
			Through([this] { (void)Game().Skip(); });
		}
	}

	void StrikersMatch::StartFoulReplay()
	{
		if (!foul)
		{
			return;
		}

		const Pitch pitch = Game().Field();
		foul->Hard = foulCard == CardColor::Red || foulWeight > 0.95f;
		foulAgain = true;
		replay.Begin(reel, *foul, pitch, [pitch](const glm::vec3& at) { return Stadium::ClampCamera(pitch, at); }, 0);
		BeginReplay();
	}

	// A goal: the celebration, the replay, the kick-off.
	void StrikersMatch::Goals(float realDt)
	{
		if (now.Now != Phase::Goal || arena || hud.Wiping())
		{
			return;
		}

		goalFor += realDt;
		const bool hurry = goalFor > 0.9f && input.Pressed(Pad::Confirm);

		if (hurry)
		{
			input.Spend(); // Not the kick-off as well.
		}

		if (goalFor < CelebrationSeconds && !hurry)
		{
			return;
		}

		if (goal && CurrentSession().Replays && !(hurry && goalFor < 1.2f))
		{
			Through([this] { StartReplay(false); });
		}
		else
		{
			Through(
				[this]
				{
					goal.reset();
					Game().ContinueFromGoal();
				});
		}
	}

	void StrikersMatch::StartReplay(bool last)
	{
		const Pitch pitch = Game().Field();
		const auto clamp = [pitch](const glm::vec3& at) { return Stadium::ClampCamera(pitch, at); };

		if (last || !goal)
		{
			replay.BeginLast(reel, pitch, clamp, 6.0f);
		}
		else
		{
			replay.Begin(reel, *goal, pitch, clamp, goal->Goal + static_cast<std::uint32_t>(next.Seed));
		}

		BeginReplay();
	}

	void StrikersMatch::BeginReplay()
	{
		if (!replay.Playing())
		{
			EndReplay();
			return;
		}

		replayTick = replay.Tick();
		fx.Cut();
		cut = true;
	}

	void StrikersMatch::EndReplay()
	{
		replay.Stop();
		fx.Cut();
		camera.Jump();
		cut = true;
		shown = now;

		if (now.Now == Phase::Goal || foulAgain)
		{
			goal.reset();
			foul.reset();
			foulAgain = false;
			(void)Game().Skip();
		}
	}

	// --- The other matches of a round. ------------------------------------------------------

	void StrikersMatch::Channels(float realDt)
	{
		if (day->Count() < 2)
		{
			return;
		}

		day->Advance(realDt);
		(void)day->TakeFlashes(); // The strip shows the scores.

		if (swapping)
		{
			// Behind the still picture.
			if (PutGround(0.05))
			{
				swapping = false;
				PutPeople();
				Reveal();
			}

			return;
		}

		if (wanted >= 0)
		{
			if (drawn ? IsMade() && !Engine::ScreenSwipe::Active() : true)
			{
				if (drawn)
				{
					Engine::ScreenSwipe::Cut(*this, [this] { Swap(); });
				}
				else
				{
					Swap();
				}
			}

			return;
		}

		if (Person() >= 0 && !Game().Over())
		{
			return; // Playing: no zapping.
		}

		const int step = input.Pressed(Pad::PageRight) ? 1 : input.Pressed(Pad::PageLeft) ? -1 : 0;

		if (step != 0)
		{
			for (int i = 1; i < day->Count(); ++i)
			{
				const int channel = (day->Live() + step * i + day->Count() * i) % day->Count();

				if (!day->Info(channel).Over)
				{
					SwitchTo(channel);
					return;
				}
			}
		}
	}

	void StrikersMatch::SwitchTo(int channel)
	{
		if (channel == day->Live() || wanted >= 0 || leaving)
		{
			return;
		}

		wanted = channel;
		next = day->Result(channel).Setup(); // A setup never changes but through its live channel.

		if (drawn)
		{
			MakeReady();
		}
	}

	void StrikersMatch::Swap()
	{
		replay.Stop();
		hud.Destroy(*this);
		audio.Stop();
		TakeAway();
		wandering = wandering || day->Live() == own;
		day->Watch(std::exchange(wanted, -1));
		before = now = shown = Game().View();
		reel.Clear();
		past.clear();
		goal.reset();
		foul.reset();
		foulAgain = false;
		cardSince = -1.0f;
		strike.reset();
		owed = overFor = goalFor = 0.0f;
		overSkipped = false;
		started = !drawn;
		swapping = drawn;

		if (!drawn)
		{
			Reveal();
		}
	}

	// --- The end. ---------------------------------------------------------------------------

	void StrikersMatch::FullTime(float realDt)
	{
		if (finishing)
		{
			if (day->OthersOver())
			{
				Finish();
			}

			return;
		}

		if (!Game().Over() || arena || wanted >= 0)
		{
			return;
		}

		overFor += realDt;
		const bool person = Person() >= 0 && !CurrentSession().Autopilot;
		const bool pressed = overFor > 1.2f && input.Skips();

		// Whoever only watches is taken to where something still happens.
		if (!person && !pressed && overFor > 6.0f && !day->OthersOver())
		{
			int best = -1;

			for (int i = 0; i < day->Count(); ++i)
			{
				if (i != day->Live() && !day->Info(i).Over && (best < 0 || day->Info(i).Heat > day->Info(best).Heat))
				{
					best = i;
				}
			}

			if (best >= 0)
			{
				SwitchTo(best);
				return;
			}
		}

		// The board stays up for a person as long as there is something else to look at.
		if (pressed || overFor > (person && !day->OthersOver() ? 60.0f : person ? 14.0f : 8.0f))
		{
			finishing = true;
			day->Hurry();
		}
	}

	void StrikersMatch::KeepResult(const Match& match)
	{
		Session& session = CurrentSession();
		session.HasResult = true;
		session.ResultTeams = match.Setup().Teams;
		session.ResultScore = match.Score();
		session.ResultStats = { match.Stats(0), match.Stats(1) };
		session.ResultGoals = match.Goals();
		session.ResultWinner = match.Winner();
		session.ResultSuddenDeath = match.View().Half >= 3;
		session.ResultBest = match.Best();
	}

	void StrikersMatch::Finish()
	{
		if (leaving)
		{
			return;
		}

		Session& session = CurrentSession();
		const Match& mine = day->Result(own);
		const int side = PersonIn(mine.Setup());
		KeepResult(side >= 0 ? mine : Game());

		if (side >= 0 && !session.Autopilot)
		{
			Career& career = GetCareer();
			++career.Matches;
			career.Wins += mine.Winner() == side ? 1 : 0;

			for (const GoalRecord& record : mine.Goals())
			{
				career.Goals += record.Team == side ? 1 : 0;
				career.SuperGoals += record.Team == side && record.Super ? 1 : 0;
			}
		}

		if (session.Mode == PlayMode::Cup)
		{
			for (int i = 0; i < day->Count(); ++i)
			{
				if (const int fixture = day->Info(i).Fixture; fixture >= 0)
				{
					session.Cup.Report(fixture, day->Result(i));
				}
			}
		}

		Leave("load StrikersResults Super Strikers");
	}

	// --- The picture. -----------------------------------------------------------------------

	void StrikersMatch::Draw(float dt, float realDt, bool paused)
	{
		if (!drawn)
		{
			return;
		}

		const bool again = replay.Playing();
		const bool jump = std::exchange(cut, false);
		people.Update(*this, shown, dt, jump);
		ball.Update(*this, shown, dt, jump, &people);
		nets.Update(*this, shown, dt, jump);
		const Tuning& tuning = Game().Setup().Tune;
		things.Update(*this, shown, tuning, dt, started && !again && Person() >= 0 && !CurrentSession().Manager);
		bool newShot = false;

		if (again)
		{
			picture = replay.Get();
			newShot = replay.TakeCut();
		}
		else
		{
			Heads heads;

			for (int i = 0; i < MaxPlayers; ++i)
			{
				heads[static_cast<std::size_t>(i)] = people.Head(i);
			}

			if (!paused)
			{
				feel.Update(shown, Person(), realDt, GetInputSystem());
			}

			camera.Rock(feel.Quake() * feel.Beat(), CurrentSession().CameraShake);
			camera.Update(shown, heads, tuning, paused ? 0.0f : realDt, Person());
			picture = camera.Get();
			newShot = camera.TakeCut();
		}

		if (auto* cameras = GetCameraSystem())
		{
			auto& engine = cameras->GetCamera();
			engine.LookAt(picture.Eye, picture.Target);
			engine.SetFieldOfView(picture.Fov);

			if (newShot || jump)
			{
				cameras->RequestCameraCut();
			}
		}

		fx.Update(shown, dt, realDt, picture.Eye);
		stadium.Update(*this, shown, dt, audio.Excitement(), audio.CheeringTeam());
		light.Update(*this, paused ? 0.0f : realDt, picture.Eye, picture.Target);

		if (const float thunder = light.TakeThunder(); thunder > 0.0f && started)
		{
			audio.Thunder(thunder);
		}

		Lens(realDt);
	}

	void StrikersMatch::Lens(float realDt)
	{
		auto* render = GetRenderServices();

		if (!render || !render->Settings)
		{
			return;
		}

		whip *= std::exp(-realDt * 8.0f);
		whip = whip < 0.01f ? 0.0f : whip;
		const bool again = replay.Playing();
		auto& effects = render->Settings->Effects;
		effects.MotionBlur = 90.0f * whip; // The whip pan into and out of a replay.
		effects.MotionBlurAngle = 0.0f;
		effects.Flash = fx.Flash() * (again ? 0.35f : 1.0f); // Linear light: a little goes a long way over a dark ground.
		effects.ZoomBlur = now.Now == Phase::SuperMoment && !again ? 0.05f : 0.05f * flightSlow * (now.Ball.Super ? 1.0f : 0.0f);
		effects.Vignette = again ? 0.32f : now.Now == Phase::SuperMoment ? 0.45f : 0.16f;
		auto& blur = render->Settings->MotionBlur;
		blur.Enabled = true;
		blur.Mode = Swim::Render::MotionBlurMode::Objects;
		blur.Exposure = 0.4f;
		blur.CameraShare = 0.1f; // The ground stays sharp under a panning camera.
		blur.Strength = 0.6f;
		blur.MaxBlur = 24.0f;
	}

	void StrikersMatch::DrawHud(const MatchSnapshot& view, float realDt, bool paused)
	{
		HudState state;
		state.Replay = replay.Playing();

		if (foulAgain && foul)
		{
			state.Culprit = foul->Scorer;
			state.Victim = foul->Fouled;
			state.Card = foulCard;
		}

		state.Gamepad = input.UsingGamepad();
		state.Paused = paused;
		state.Near = !camera.Wide();
		state.Watching = !arena && (Person() < 0 || (wandering || Game().Over()));

		if (CurrentSession().Mode == PlayMode::Cup)
		{
			const Tournament& cup = CurrentSession().Cup;
			state.Channel = Kit::Upper(GetStadium(Game().Setup().Stadium).Name) + "  -  " + cup.RoundName(cup.Round());

			for (int i = 0; i < day->Count() && day->Count() > 1; ++i)
			{
				const MatchDay::Channel info = day->Info(i);
				state.Others.push_back({ info.Teams[0], info.Teams[1], info.Score[0], info.Score[1], info.Minute, info.Over, i == day->Live() });
			}
		}

		if (arena)
		{
			state.Arena.On = true;
			state.Arena.Drill = static_cast<int>(CurrentSession().Drill);
			state.Arena.Attempts = coach.Attempts();
			state.Arena.Goals = coach.Goals();
			state.Arena.Streak = coach.Streak();
			state.Arena.Best = coach.Best();
			state.Arena.Verdict = coach.Verdict();
			state.Arena.VerdictAge = coach.VerdictAge();
		}

		state.Song = Engine::SharedMusic().NowPlaying();
		state.SongAge = music.Audible() ? Engine::SharedMusic().SinceChange() : 1000.0f; // It may only be getting ready.

		if (auto* cameras = GetCameraSystem())
		{
			const auto& engine = cameras->GetCamera();
			state.ViewProjection = engine.GetProjectionMatrix() * engine.GetViewMatrix();
			state.Size = { static_cast<float>(std::max(1u, cameras->GetSurfaceWidth())), static_cast<float>(std::max(1u, cameras->GetSurfaceHeight())) };
		}

		for (int i = 0; i < MaxPlayers; ++i)
		{
			state.Heads[static_cast<std::size_t>(i)] = drawn ? people.Head(i) : view.Players[static_cast<std::size_t>(i)].Position + glm::vec3(0.0f, 1.8f, 0.0f);
		}

		hud.Update(*this, Game(), view, state, realDt);
	}

	bool StrikersMatch::Live() const { return started && !leaving && !pause.IsOpen() && !replay.Playing() && now.Now != Phase::WalkOn && now.Now != Phase::FullTime; }

	void StrikersMatch::HoldPointer(bool hold)
	{
		if (pointerHeld != hold)
		{
			pointerHeld = hold;

			if (const auto& capture = GetServices().SetMouseCapture)
			{
				capture(hold);
			}
		}
	}

	void StrikersMatch::Update(double dt)
	{
		const Engine::GameGraphics::FrameScope graphics(*this);
		const float realDt = std::min(static_cast<float>(GetTime().RealDelta), 0.1f);
		Engine::ScreenSwipe::Update(*this, realDt);
		Art::Update(*this);
		input.Poll(*this, realDt, Live());
		const auto* device = GetInputSystem();
		HoldPointer(drawn && Live() && Person() >= 0 && !CurrentSession().Manager && !CurrentSession().Autopilot && device && device->HasFocus() && GetExecutionState() == Engine::EngineState::Playing);

		if (!started)
		{
			music.Update(Place::Menu, realDt);

			if (swapping)
			{
				Channels(realDt);
				return;
			}

			if (++shownFor == 3)
			{
				Engine::ScreenSwipe::Arrive(*this);
			}

			Load(realDt);
			return;
		}

		if (arriving > 0 && --arriving == 0)
		{
			Engine::ScreenSwipe::Arrive(*this);
		}

		if (leaving)
		{
			return; // Its last picture is sliding away.
		}

		const bool wasOpen = pause.IsOpen();
		const bool choosing = pause.Choosing();
		const bool paused = pause.Update(*this);

		// The key that opens it closes it. Escape and Start do so by themselves.
		if (wasOpen && !choosing && pause.IsOpen() && !pause.Choosing() && input.Pressed(Pad::Pause))
		{
			pause.Close(*this);
		}

		if (leaving)
		{
			return;
		}

		if (!paused && input.Pressed(Pad::Pause))
		{
			pause.Open(*this);
		}

		if (paused || pause.IsOpen())
		{
			Draw(0.0f, realDt, true);
			audio.Update(*this, shown, realDt, picture.Eye, replay.Playing(), true, 0.0f);
			music.Update(Place::Play, realDt, glm::length(picture.Eye), audio.Excitement());
			DrawHud(shown, realDt, true);
			return;
		}

		if (input.Pressed(Pad::Song))
		{
			Engine::SharedMusic().Skip();
		}

		if (std::exchange(replayAsked, false) && !replay.Playing())
		{
			Through([this] { StartReplay(true); });
		}

		const float playDt = std::min(static_cast<float>(dt), 0.1f);
		float drawDt = playDt;
		float slow = 0.0f;

		if (replay.Playing())
		{
			shown = reel.At(replay.Tick());
			replay.Update(shown, realDt);

			if (replay.Playing())
			{
				const double tick = replay.Tick();

				if (tick < replayTick || tick > replayTick + 60.0)
				{
					fx.Cut(); // The other angle.
					cut = true;
					replayTick = tick;
				}

				shown = reel.At(tick);

				for (const MatchEvent& event : past)
				{
					if (event.Tick > replayTick && event.Tick <= tick)
					{
						fx.OnEvent(event, shown);
					}
				}

				drawDt = static_cast<float>(tick - replayTick) * TickSeconds;
				replayTick = tick;
				slow = replay.Slow();
			}

			if (!replay.Playing() && !hud.Wiping())
			{
				EndReplay();
				drawDt = 0.0f;
			}
			else if (replay.Left() < StrikersHud::WipeSeconds || input.Skips())
			{
				Through([this] { EndReplay(); });
			}
		}
		else
		{
			if (now.Now == Phase::WalkOn && now.PhaseTime > 0.4f && input.Skips())
			{
				Game().SkipIntro();
			}

			pace = Pace(realDt);
			drawDt = playDt * pace;
			Play(drawDt, arriving == 0 && !CurrentSession().Manager && !CurrentSession().Autopilot);
			slow = flightSlow;
			Goals(realDt);
			Stoppages();
			SkipDead();
			FullTime(realDt);
		}

		if (!leaving)
		{
			Channels(realDt);
		}

		if (!started)
		{
			return; // Another channel is being put up.
		}

		Draw(drawDt, realDt, false);
		const bool again = replay.Playing();
		audio.Update(*this, shown, realDt, picture.Eye, again, false, slow);
		music.Update(again ? Place::Replay : Place::Play, realDt, glm::length(picture.Eye), audio.Excitement());
		DrawHud(shown, realDt, false);
	}

	int StrikersMatch::Exit()
	{
		if (auto* render = GetRenderServices(); render && render->Ui && !started)
		{
			LoadingCard::Hold(*render->Ui, false);
		}

		HoldPointer(false);
		nettings.Stop();
		day.reset();
		hud.Destroy(*this);
		audio.Stop();
		pause.Reset();
		TakeAway();
		started = false;
		look.Leave(*this);
		return 0;
	}

} // namespace SuperStrikers
