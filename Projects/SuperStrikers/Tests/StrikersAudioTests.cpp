#include "Engine/Systems/Audio/AudioSystem.h"
#include "Engine/Runtime/MusicPlayer.h"
#include "StrikersAudio.h"
#include "Tests/Framework/Test.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <type_traits>

// Super Strikers' crowd, sound files and music, without a device: the numbers behind what is heard.
namespace
{

	using namespace SuperStrikers;

	constexpr float Frame = 1.0f / 60.0f;

	MatchSnapshot Midfield()
	{
		MatchSnapshot view;
		view.Now = Phase::Play;
		view.ClockLeft = 100.0f;
		view.Ball.Owner = static_cast<std::int8_t>(PlayerIndex(0, 2));
		return view;
	}

	CrowdMood Settled(const MatchSnapshot& view, float seconds = 12.0f)
	{
		CrowdMood mood;
		mood.Reset(22.0f, { 1.0f, 0.45f });

		for (float t = 0.0f; t < seconds; t += Frame)
		{
			mood.Update(view, Frame);
		}

		return mood;
	}

	void Pass(CrowdMood& mood, const MatchSnapshot& view, float seconds)
	{
		for (float t = 0.0f; t < seconds; t += Frame)
		{
			mood.Update(view, Frame);
		}
	}

	MatchEvent Event(MatchEventKind kind, int team, float value = 0.0f)
	{
		MatchEvent event;
		event.Kind = kind;
		event.Team = static_cast<std::int8_t>(team);
		event.Player = static_cast<std::int8_t>(PlayerIndex(team, 1));
		event.Value = value;
		return event;
	}

	std::filesystem::path Assets() { return std::filesystem::path(SWIM_PROJECT_FOLDER) / "Assets"; }

	SWIM_TEST("Strikers.Audio", "AReplaysMusicIsThereAtOnce")
	{
		const MusicMix replay = WantedMusic(MusicWhen::MenusAndReplays, true, Place::Replay);
		SWIM_REQUIRE(replay.Level > 0.5f);
		MusicMix mix = WantedMusic(MusicWhen::MenusAndReplays, true, Place::Play);
		SWIM_CHECK_EQUAL(mix.Level, 0.0f);

		// Up within a tenth of a second or so, and through the ground's horns from the first sound.
		mix = FadeMusic(mix, replay, Place::Replay, Frame);
		SWIM_CHECK(mix.Level > 0.0f);
		SWIM_CHECK_EQUAL(mix.Horns, replay.Horns);

		for (float t = Frame; t < 0.15f; t += Frame)
		{
			mix = FadeMusic(mix, replay, Place::Replay, Frame);
		}

		SWIM_CHECK_NEAR(mix.Level, replay.Level, 0.001f);

		// Away again: slower, and still through the horns.
		mix = FadeMusic(mix, {}, Place::Play, Frame);
		SWIM_CHECK(mix.Level > replay.Level * 0.9f);
		SWIM_CHECK_EQUAL(mix.Horns, replay.Horns);
	}

	SWIM_TEST("Strikers.Audio", "TheCrowdFollowsTheDanger")
	{
		const MatchSnapshot quiet = Midfield();
		MatchSnapshot attack = quiet;
		attack.Ball.Position.x = 19.0f; // The home side attacks +x.
		MatchSnapshot held = attack;
		held.Ball.Owner = static_cast<std::int8_t>(PlayerIndex(1, 0)); // The away keeper has it.
		CrowdMood mood = Settled(quiet);
		const float low = mood.Excitement();
		SWIM_CHECK(low < 0.25f);
		SWIM_CHECK_EQUAL(mood.CheeringTeam(), -1);

		// Up within half a second or so, down over two or three.
		Pass(mood, attack, 0.5f);
		const float high = Settled(attack).Excitement();
		SWIM_CHECK(high > low + 0.3f);
		SWIM_CHECK(mood.Excitement() > low + 0.8f * (high - low));
		SWIM_CHECK_EQUAL(Settled(attack).CheeringTeam(), 0);
		Pass(mood, attack, 3.0f);
		Pass(mood, quiet, 0.5f);
		SWIM_CHECK(mood.Excitement() > low + 0.5f * (high - low));
		Pass(mood, quiet, 2.5f);
		SWIM_CHECK(mood.Excitement() < low + 0.15f * (high - low));

		// Less for a ball in the keeper's hands than at a striker's feet.
		SWIM_CHECK(Settled(held).Excitement() < high - 0.15f);

		// And the other goal belongs to the other side.
		attack.Ball.Position.x = -19.0f;
		attack.Ball.Owner = static_cast<std::int8_t>(PlayerIndex(1, 3));
		SWIM_CHECK_EQUAL(Settled(attack).CheeringTeam(), 1);
	}

	SWIM_TEST("Strikers.Audio", "LateAndLevelIsLouderThanEarly")
	{
		MatchSnapshot view = Midfield();
		view.Half = 2;
		view.ClockLeft = 5.0f;
		const float level = Settled(view).Excitement();
		view.Teams[0].Score = 4;
		const float over = Settled(view).Excitement();
		SWIM_CHECK(level > Settled(Midfield()).Excitement() + 0.15f);
		SWIM_CHECK(over < level - 0.1f);
	}

	SWIM_TEST("Strikers.Audio", "GoalsRoarAndPenaltiesHush")
	{
		MatchSnapshot view = Midfield();
		CrowdMood mood = Settled(view);
		mood.OnEvent(Event(MatchEventKind::Goal, 1, 1.0f));
		view.Now = Phase::Goal;
		Pass(mood, view, 0.7f);
		SWIM_CHECK(mood.Excitement() > 0.9f);
		SWIM_CHECK_EQUAL(mood.CheeringTeam(), 1);

		for (int i = 0; i < 600; ++i) // Never past its range, whatever comes at once.
		{
			mood.OnEvent(Event(static_cast<MatchEventKind>(i % static_cast<int>(MatchEventKind::Count)), i & 1, 1.0f));
			mood.Update(view, i % 7 == 0 ? 2.0f : Frame);
			SWIM_REQUIRE(mood.Excitement() >= 0.0f && mood.Excitement() <= 1.0f);
		}

		view = Midfield();
		view.Now = Phase::SetPiece;
		view.Dead = Restart::Penalty;
		view.DeadTeam = 0;
		mood = Settled(view, 2.0f);
		SWIM_CHECK(mood.Hush() > 0.9f);
		SWIM_CHECK(mood.Excitement() > 0.6f); // Quiet, not calm.
		view.Now = Phase::Play;
		Pass(mood, view, 0.4f);
		SWIM_CHECK(mood.Hush() < 0.1f);
		view.Now = Phase::SuperMoment;
		Pass(mood, view, 1.5f);
		SWIM_CHECK(mood.Hush() > 0.9f);
	}

	SWIM_TEST("Strikers.Audio", "EverySoundIsThere")
	{
		const std::filesystem::path assets = Assets();
		std::set<std::string> known;

		for (const SoundInfo& sound : AllSounds())
		{
			SWIM_CHECK(sound.Volume > 0.0f && sound.Volume <= 1.0f);

			for (int take = 0; take < sound.Takes; ++take)
			{
				const std::string path = SoundPath(sound, take);
				SWIM_CHECK(known.insert(path).second);
				std::ifstream file(assets / path, std::ios::binary);
				unsigned char head[44] = {};
				file.read(reinterpret_cast<char*>(head), sizeof(head));

				SWIM_REQUIRE(static_cast<bool>(file));
				SWIM_CHECK(head[0] == 'R' && head[8] == 'W');
				SWIM_CHECK_EQUAL(static_cast<int>(head[24]) | (head[25] << 8) | (head[26] << 16), 48000);
			}
		}

		// And nothing on disk that nobody plays.
		std::size_t files = 0;

		for (const auto& entry : std::filesystem::directory_iterator(assets / "Audio"))
		{
			files += entry.path().extension() == ".wav" ? 1 : 0;
		}

		SWIM_CHECK_EQUAL(files, known.size());
	}

	SWIM_TEST("Strikers.Audio", "KeepsTheMoodWithoutADevice")
	{
		Engine::AudioSystemDesc desc;
		desc.Output = Engine::AudioOutput::Off;
		Engine::AudioSystem system(desc, nullptr);
		StrikersAudio audio;
		MatchSetup setup;

		for (Engine::AudioSystem* device : { static_cast<Engine::AudioSystem*>(nullptr), &system })
		{
			audio.Start(device, setup);
			MatchSnapshot view = Midfield();
			audio.OnEvent(Event(MatchEventKind::Goal, 0, 2.0f));

			for (int i = 0; i < 60; ++i)
			{
				++view.Tick;
				audio.Update(view, Frame, { 0.0f, 12.0f, 28.0f }, false, false, 0.0f);
			}

			SWIM_CHECK(audio.Excitement() > 0.7f);
			SWIM_CHECK_EQUAL(audio.CheeringTeam(), 0);
			const float before = audio.Excitement();
			audio.Update(view, 1.0f, {}, true, false, 1.0f); // A replay is not the match.
			audio.Update(view, 1.0f, {}, false, true, 0.0f);
			SWIM_CHECK_EQUAL(audio.Excitement(), before);
			audio.Stop();
			audio.Stop();
		}

		StrikersAudio::PlayUi(nullptr, "move");
		StrikersAudio::PlayUi(&system, "no such sound");
	}

	SWIM_TEST("Strikers.Audio", "MusicPlaysWhereItIsWanted")
	{
		const Place places[] = { Place::Menu, Place::Play, Place::Replay, Place::Results };
		const bool heard[4][4] = {
			{ false, false, false, false }, // Off.
			{ true, false, false, true },	// Menus.
			{ true, false, true, true },	// Menus and replays.
			{ true, true, true, true },		// Always.
		};

		for (int when = 0; when < 4; ++when)
		{
			for (int i = 0; i < 4; ++i)
			{
				for (const bool horns : { false, true })
				{
					const MusicMix mix = WantedMusic(static_cast<MusicWhen>(when), horns, places[i]);
					SWIM_CHECK_EQUAL(mix.Level > 0.0f, heard[when][i]);

					// Out of the ground's horns only on the ground; the menus are clean.
					SWIM_CHECK_EQUAL(mix.Horns > 0.0f, horns && heard[when][i] && (places[i] == Place::Play || places[i] == Place::Replay));
				}
			}
		}

		SWIM_CHECK(WantedMusic(MusicWhen::Always, true, Place::Play).Level < WantedMusic(MusicWhen::Always, true, Place::Replay).Level);
	}

	SWIM_TEST("Strikers.Audio", "TheRacerAndTheStrikersShareOnePlayer")
	{
		// Nothing to play and nothing to play it on: held and let go again without harm.
		Engine::MusicPlayer player;
		player.SetLevel(0.0f);
		SWIM_CHECK(player.Held());
		player.Update();
		player.SetLevel(0.4f);
		SWIM_CHECK(!player.Held());
		SWIM_CHECK_EQUAL(player.Level(), 0.4f);
		player.Stop();
		SWIM_CHECK(player.NowPlaying().empty());
	}

} // namespace
