#include "StrikersAudio.h"

#include "Engine/Systems/Audio/AudioEffects.h"
#include "Engine/Systems/Scene/Scene.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <unordered_map>

namespace SuperStrikers
{

	namespace
	{

		// Every file is equally loud within its kind; this is the mix. Kept in step with
		// scripts/audio/strikers_audio.py (Game.Strikers.Audio checks that they are all there).
		constexpr SoundInfo Sounds[] = {
			// The ball.
			{ "kick_soft", 5, 0.62f, 0.05f, 0.05f },
			{ "kick_firm", 5, 0.62f, 0.05f, 0.05f },
			{ "kick_lob", 4, 0.62f, 0.04f, 0.05f },
			{ "kick_shot", 4, 0.82f, 0.04f, 0.05f },
			{ "kick_power", 3, 0.95f, 0.03f, 0.1f },
			{ "kick_volley", 3, 0.85f, 0.04f, 0.1f },
			{ "touch", 5, 0.34f, 0.08f, 0.09f },
			{ "chest", 3, 0.5f, 0.05f, 0.1f },
			{ "head", 3, 0.6f, 0.05f, 0.1f },
			{ "bounce_turf", 4, 0.5f, 0.07f, 0.06f },
			{ "bounce_hard", 4, 0.5f, 0.07f, 0.06f },
			{ "board_soft", 4, 0.6f, 0.06f, 0.07f },
			{ "board_hard", 4, 0.72f, 0.05f, 0.09f },
			{ "netting", 4, 0.62f, 0.06f, 0.1f },
			{ "post", 3, 0.85f, 0.03f, 0.12f },
			{ "bar", 3, 0.85f, 0.03f, 0.12f },
			{ "goal_net", 3, 0.75f, 0.05f, 0.35f },
			{ "net_bulge", 3, 0.6f, 0.05f, 0.35f },
			{ "glove_catch", 4, 0.7f, 0.05f, 0.12f },
			{ "parry", 3, 0.75f, 0.05f, 0.12f },

			// Bodies.
			{ "tackle", 4, 0.62f, 0.05f, 0.08f },
			{ "slide", 3, 0.55f, 0.06f, 0.2f },
			{ "body_light", 4, 0.5f, 0.06f, 0.08f },
			{ "body_heavy", 4, 0.75f, 0.05f, 0.08f },
			{ "body_boards", 3, 0.75f, 0.05f, 0.12f },
			{ "fall", 4, 0.5f, 0.07f, 0.1f },
			{ "step", 6, 0.16f, 0.1f, 0.05f },
			{ "skid", 3, 0.2f, 0.08f, 0.25f },

			// The referee.
			{ "whistle_short", 3, 0.42f, 0.01f, 0.4f },
			{ "whistle_long", 2, 0.42f, 0.01f, 0.8f },
			{ "whistle_full", 1, 0.45f, 0.0f, 3.0f },
			{ "card", 2, 0.6f, 0.03f, 0.4f },

			// Power-ups and what they do to people.
			{ "power_earned", 1, 0.4f, 0.0f, 0.4f },
			{ "use_nitro", 1, 0.7f, 0.03f, 0.2f },
			{ "use_grease", 1, 0.7f, 0.05f, 0.2f },
			{ "use_keg", 1, 0.7f, 0.04f, 0.2f },
			{ "use_can", 1, 0.7f, 0.04f, 0.2f },
			{ "use_freeze", 1, 0.7f, 0.03f, 0.2f },
			{ "use_iron", 1, 0.7f, 0.02f, 0.2f },
			{ "use_magnet", 1, 0.7f, 0.02f, 0.2f },
			{ "use_wreck", 1, 0.9f, 0.02f, 0.5f },
			{ "keg_boom", 3, 0.95f, 0.05f, 0.1f },
			{ "can_hit", 3, 0.65f, 0.05f, 0.1f },
			{ "freeze_hit", 3, 0.65f, 0.05f, 0.1f },
			{ "ice_break", 3, 0.6f, 0.05f, 0.1f },
			{ "iron_hit", 3, 0.7f, 0.05f, 0.12f },
			{ "magnet_hit", 2, 0.6f, 0.03f, 0.2f },
			{ "wreck_hit", 2, 0.9f, 0.04f, 0.15f },
			{ "slip", 3, 0.6f, 0.07f, 0.15f },

			// The captains.
			{ "ability_ram", 1, 0.85f, 0.02f, 0.4f },
			{ "ability_undertow", 1, 0.85f, 0.02f, 0.4f },
			{ "ability_ghost", 1, 0.8f, 0.02f, 0.4f },
			{ "ability_grave", 1, 0.85f, 0.02f, 0.4f },
			{ "ability_hotfoot", 1, 0.8f, 0.02f, 0.4f },
			{ "ability_drum", 1, 0.95f, 0.02f, 0.4f },
			{ "ability_icewall", 1, 0.85f, 0.02f, 0.4f },
			{ "ability_arc", 1, 0.75f, 0.02f, 0.4f },
			{ "ability_dust", 1, 0.85f, 0.02f, 0.4f },
			{ "ability_royal", 1, 0.8f, 0.02f, 0.4f },
			{ "ability_mud", 1, 0.85f, 0.02f, 0.4f },
			{ "ability_zerog", 1, 0.8f, 0.02f, 0.4f },

			// The super strike.
			{ "super_charge", 1, 0.75f, 0.0f, 0.5f },
			{ "super_tick", 3, 0.3f, 0.0f, 0.03f },
			{ "super_stop", 2, 0.6f, 0.0f, 0.1f },
			{ "super_launch", 2, 1.0f, 0.02f, 0.5f },
			{ "super_flight", 1, 0.8f },
			{ "hype_full", 1, 0.5f, 0.0f, 1.0f },

			// Menus and the show.
			{ "ui_move", 3, 0.5f, 0.0f, 0.02f },
			{ "ui_select", 1, 0.8f },
			{ "ui_back", 1, 0.7f },
			{ "ui_slide", 1, 0.45f, 0.02f, 0.03f },
			{ "ui_toggle", 1, 0.7f },
			{ "ui_error", 1, 0.8f },
			{ "swipe", 2, 0.6f, 0.03f, 0.1f },
			{ "replay_in", 1, 0.6f, 0.0f, 0.3f },
			{ "replay_out", 1, 0.6f, 0.0f, 0.3f },
			{ "board_slam", 2, 0.8f, 0.02f, 0.1f },
			{ "count_tick", 1, 0.6f, 0.0f, 0.2f },
			{ "count_go", 1, 0.75f, 0.0f, 0.3f },
			{ "trophy", 1, 0.9f, 0.0f, 3.0f },

			// Weather and places.
			{ "rain_loop" },
			{ "wind_loop" },
			{ "thunder", 2, 0.8f, 0.08f, 2.0f },
			{ "bed_scrapyard" },
			{ "bed_docks" },
			{ "bed_rooftop" },
			{ "bed_foundry" },
			{ "bed_colosseum" },
			{ "spot_scrapyard", 2, 0.4f, 0.1f, 4.0f },
			{ "spot_docks", 2, 0.28f, 0.08f, 4.0f },
			{ "docks_horn", 1, 0.4f, 0.05f, 20.0f },
			{ "spot_rooftop", 2, 0.32f, 0.08f, 4.0f },
			{ "spot_foundry", 2, 0.4f, 0.1f, 4.0f },
			{ "spot_colosseum", 2, 0.5f, 0.06f, 4.0f },

			// The crowd.
			{ "crowd_calm" },
			{ "crowd_engaged" },
			{ "crowd_tense" },
			{ "crowd_roar" },
			{ "crowd_goal", 4, 1.0f, 0.03f, 1.0f },
			{ "crowd_goal_away", 2, 0.8f, 0.03f, 1.0f },
			{ "crowd_gasp", 3, 0.75f, 0.04f, 1.6f },
			{ "crowd_groan", 3, 0.75f, 0.04f, 1.6f },
			{ "crowd_applause", 2, 0.7f, 0.04f, 2.5f },
			{ "crowd_boo", 2, 0.7f, 0.04f, 4.0f },
			{ "crowd_whistles", 1, 0.45f, 0.05f, 5.0f },
			{ "crowd_ole", 2, 0.75f, 0.03f, 1.8f },
			{ "crowd_laugh", 2, 0.65f, 0.04f, 5.0f },
			{ "crowd_shout", 5, 0.4f, 0.06f, 1.5f },
			{ "crowd_swell", 1, 0.9f, 0.0f, 6.0f },
			{ "crowd_claps" },
			{ "chant_1" },
			{ "chant_2" },
			{ "chant_3" },
		};

		constexpr int SoundCount = static_cast<int>(std::size(Sounds));

		int FindSound(std::string_view name)
		{
			static const std::unordered_map<std::string_view, int> byName = []
			{
				std::unordered_map<std::string_view, int> all;

				for (int i = 0; i < SoundCount; ++i)
				{
					all.emplace(Sounds[i].Name, i);
				}

				return all;
			}();
			const auto found = byName.find(name);
			return found != byName.end() ? found->second : -1;
		}

		// How a ground answers: the slap off its far side, its room, how full it is.
		struct Acoustics
		{
			const char* Bed;
			const char* Spot;
			float BedVolume;
			float EchoMs;
			float Feedback;
			float Echo; // Mix.
			float Size;
			float Damping;
			float Room; // Mix.
			float Crowd;
			bool Open; // To the weather.
		};

		constexpr Acoustics Grounds[StadiumCount] = {
			{ "bed_scrapyard", "spot_scrapyard", 0.42f, 118.0f, 0.18f, 0.10f, 0.45f, 0.55f, 0.07f, 0.85f, true },
			{ "bed_docks", "spot_docks", 0.5f, 165.0f, 0.22f, 0.12f, 0.5f, 0.6f, 0.06f, 0.8f, true },
			{ "bed_rooftop", "spot_rooftop", 0.45f, 205.0f, 0.12f, 0.08f, 0.3f, 0.6f, 0.04f, 0.85f, true },
			{ "bed_foundry", "spot_foundry", 0.5f, 92.0f, 0.3f, 0.13f, 0.7f, 0.45f, 0.13f, 0.9f, false },
			{ "bed_colosseum", "spot_colosseum", 0.45f, 138.0f, 0.34f, 0.15f, 0.85f, 0.4f, 0.17f, 1.0f, false },
		};

		const Acoustics& GroundOf(int stadium) { return Grounds[std::clamp(stadium, 0, StadiumCount - 1)]; }

		constexpr const char* StandLoops[4] = { "crowd_calm", "crowd_engaged", "crowd_tense", "crowd_roar" };

		constexpr const char* UseSounds[] = { nullptr, "use_nitro", "use_grease", "use_keg", "use_can", "use_freeze", "use_iron", "use_magnet", "use_wreck" };
		static_assert(std::size(UseSounds) == static_cast<std::size_t>(PowerUp::Count));

		constexpr const char* AbilitySounds[] = { "ability_ram", "ability_undertow", "ability_ghost", "ability_grave", "ability_hotfoot", "ability_drum", "ability_icewall",
			"ability_arc", "ability_dust", "ability_royal", "ability_mud", "ability_zerog" };
		static_assert(std::size(AbilitySounds) == static_cast<std::size_t>(AbilityKind::Count));

		float Toward(float from, float to, float dt, float seconds) { return from + (to - from) * (1.0f - std::exp(-dt / std::max(seconds, 1.0e-3f))); }

		// Moves at a steady pace: `seconds` from nothing to all.
		float Step(float from, float to, float dt, float seconds)
		{
			const float most = dt / std::max(seconds, 1.0e-3f);
			return from + std::clamp(to - from, -most, most);
		}

		Engine::VoiceHandle PlayFile(Engine::AudioSystem& audio, int sound, int take, const Engine::PlayParams& params)
		{
			return audio.Play(SoundPath(Sounds[sound], take), params);
		}

	} // namespace

	std::span<const SoundInfo> AllSounds()
	{
		return Sounds;
	}

	std::string SoundPath(const SoundInfo& sound, int take)
	{
		std::string path = "Audio/";
		path += sound.Name;

		if (sound.Takes > 1)
		{
			path += '_';
			path += std::to_string(take + 1);
		}

		path += ".wav";
		return path;
	}

	// --- What the crowd feels -------------------------------------------------------------------------

	void CrowdMood::Reset(float length, const std::array<float, 2>& forWhom)
	{
		*this = CrowdMood{};
		halfLength = std::max(length, 1.0f);
		favour = forWhom;
	}

	float CrowdMood::Danger(const MatchSnapshot& view)
	{
		leaning = -1;

		switch (view.Now)
		{
		case Phase::WalkOn:
			return 0.42f;
		case Phase::KickOff:
			return 0.34f;
		case Phase::Goal:
			return std::max(0.85f - 0.05f * view.PhaseTime, 0.45f);
		case Phase::HalfTime:
			return 0.16f;
		case Phase::SuddenDeathBreak:
			return 0.6f;
		case Phase::FullTime:
			return std::max(0.75f - 0.03f * view.PhaseTime, 0.4f);
		case Phase::SuperMoment:
			return 0.7f;
		default:
			break;
		}

		const BallView& ball = view.Ball;
		const float side = ball.Position.x >= 0.0f ? 1.0f : -1.0f;
		const int attacker = side > 0.0f ? 0 : 1; // The home side attacks +x.
		const int holder = ball.Owner >= 0 ? TeamOf(ball.Owner) : (ball.LastTouch >= 0 ? TeamOf(ball.LastTouch) : -1);
		const float near = SmoothStep(0.3f, 0.95f, std::abs(ball.Position.x) / halfLength);
		const float theirs = holder == attacker ? 1.0f : (holder < 0 ? 0.7f : 0.3f);
		float danger = 0.15f + 0.45f * near * theirs;
		danger += 0.18f * near * SmoothStep(4.0f, 22.0f, ball.Velocity.x * side);

		if (ball.Owner >= 0 && ball.Owner < MaxPlayers && holder == attacker)
		{
			danger += 0.15f * near * view.Players[static_cast<std::size_t>(ball.Owner)].Charge;
		}

		if (ball.Super)
		{
			danger = std::max(danger, 0.9f);
		}

		if (near * theirs > 0.35f)
		{
			leaning = attacker;
		}

		if (view.Now == Phase::SetPiece)
		{
			switch (view.Dead)
			{
			case Restart::Penalty:
				danger = std::max(danger, 0.72f);
				leaning = view.DeadTeam;
				break;
			case Restart::Corner:
				danger = std::max(danger, 0.56f);
				leaning = view.DeadTeam;
				break;
			case Restart::FreeKick:
				danger = std::max(danger, 0.4f + 0.2f * near);
				break;
			default:
				danger = std::min(danger, 0.34f);
				break;
			}
		}

		// The last minute of a match that is anybody's.
		if (view.Half >= 3)
		{
			danger += 0.24f;
		}
		else if (view.Half == 2 && view.ClockLeft < 45.0f)
		{
			const int apart = std::abs(static_cast<int>(view.Teams[0].Score) - static_cast<int>(view.Teams[1].Score));
			danger += (apart == 0 ? 0.24f : (apart == 1 ? 0.18f : 0.04f)) * (1.0f - std::max(view.ClockLeft, 0.0f) / 45.0f);
		}

		return danger;
	}

	void CrowdMood::Update(const MatchSnapshot& view, float dt)
	{
		dt = std::clamp(dt, 0.0f, 0.25f);
		const float wanted = Saturate(Danger(view) + heat);
		heat *= std::exp(-dt / (1.6f + 3.5f * wild));
		wild = std::max(0.0f, wild - dt * 0.1f);
		cheerLeft = std::max(cheerLeft - dt, 0.0f);

		// Up at once, down slowly: nine tenths of the way in half a second and in two and a half.
		excitement = Toward(excitement, wanted, dt, wanted > excitement ? 0.21f : 1.1f);
		calm = excitement < 0.4f ? calm + dt : 0.0f;

		const bool breath = view.Now == Phase::SuperMoment || (view.Now == Phase::SetPiece && view.Dead == Restart::Penalty);
		hush = Toward(hush, breath ? 1.0f : 0.0f, dt, breath ? 0.35f : 0.12f);
	}

	void CrowdMood::OnEvent(const MatchEvent& event)
	{
		const auto stir = [this](float amount) { heat = std::min(std::max(heat, amount), 1.0f); };
		const auto cheer = [this](int team, float seconds)
		{
			if (team >= 0)
			{
				cheering = team;
				cheerLeft = seconds;
			}
		};

		switch (event.Kind)
		{
		case MatchEventKind::Goal:
		case MatchEventKind::OwnGoal:
			stir(1.0f);
			cheer(event.Team, 9.0f + 5.0f * wild);
			break;
		case MatchEventKind::SuperStrike:
			stir(0.8f);
			break;
		case MatchEventKind::PostHit:
			stir(0.6f);
			break;
		case MatchEventKind::NearMiss:
			stir(0.4f + 0.2f * Saturate(event.Value));
			break;
		case MatchEventKind::Save:
		case MatchEventKind::Parry:
			stir(0.2f + 0.4f * Saturate(event.Value));
			cheer(event.Team, 2.0f);
			break;
		case MatchEventKind::Shot:
			stir(0.25f + 0.2f * Saturate(event.Value));
			break;
		case MatchEventKind::BigHit:
		case MatchEventKind::WallSlam:
			stir(0.12f + 0.2f * Saturate(event.Value));
			break;
		case MatchEventKind::SkillBeat:
			stir(0.25f);
			cheer(event.Team, 1.5f);
			break;
		case MatchEventKind::Foul:
			stir(0.15f + 0.25f * Saturate(event.Value));
			break;
		case MatchEventKind::Card:
			stir(0.4f);
			break;
		case MatchEventKind::Ability:
		case MatchEventKind::Explosion:
			stir(0.3f);
			break;
		case MatchEventKind::HypeFull:
			stir(0.25f);
			break;
		case MatchEventKind::Tackle:
		case MatchEventKind::PerfectPass:
			stir(0.08f);
			break;
		case MatchEventKind::SuddenDeath:
			stir(0.6f);
			break;
		case MatchEventKind::FullTime:
			stir(0.7f);
			cheer(event.Team, 14.0f);
			break;
		default:
			break;
		}
	}

	int CrowdMood::CheeringTeam() const
	{
		if (cheerLeft > 0.0f)
		{
			return cheering;
		}

		return excitement > 0.5f ? leaning : -1;
	}

	// --- Making sounds --------------------------------------------------------------------------------

	void StrikersAudio::PlayUi(Engine::AudioSystem* system, const char* name, float volume)
	{
		if (!system || !name)
		{
			return;
		}

		int sound = FindSound(std::string("ui_") + name);
		sound = sound >= 0 ? sound : FindSound(std::strcmp(name, "go") == 0 ? "count_go" : name);

		if (sound < 0)
		{
			return;
		}

		static int turn = 0;
		const SoundInfo& info = Sounds[sound];
		Engine::PlayParams params;
		params.Bus = Engine::AudioBus::Ui;
		params.Volume = info.Volume * volume;
		params.Load = Engine::SoundLoad::Decoded;
		params.Priority = 60;
		PlayFile(*system, sound, info.Takes > 1 ? turn++ % info.Takes : 0, params);
	}

	float StrikersAudio::Random(float low, float high)
	{
		rng = rng * 1664525u + 1013904223u;
		return low + (high - low) * static_cast<float>(rng >> 8) * (1.0f / 16777216.0f);
	}

	float StrikersAudio::Bang(float volume)
	{
		const float share = volume / (1.0f + 1.6f * bangs);
		bangs += volume;
		return share;
	}

	void StrikersAudio::At(const char* name, const glm::vec3& position, float volume, float pitch, float in)
	{
		Cue cue;
		cue.Sound = FindSound(name);
		cue.Volume = volume;
		cue.Pitch = pitch;
		cue.In = in;
		cue.Placed = true;
		cue.At = position;

		if (recording && !echoing)
		{
			heard.push_back({ tickNow, cue });

			// A goal's build-up and no more.
			if (heard.size() > 400)
			{
				heard.erase(heard.begin(), heard.begin() + 100);
			}

			if (wasReplay)
			{
				return; // The picture is of another moment.
			}
		}

		Play(cue);
	}

	void StrikersAudio::Flat(const char* name, float volume, float pitch, float in)
	{
		Cue cue;
		cue.Sound = FindSound(name);
		cue.Volume = volume;
		cue.Pitch = pitch;
		cue.In = in;
		Play(cue);
	}

	void StrikersAudio::Crowd(const char* name, float volume, float in, float pitch)
	{
		Cue cue;
		cue.Sound = FindSound(name);
		cue.Volume = volume * GroundOf(stadium).Crowd;
		cue.Pitch = pitch;
		cue.In = in;
		cue.Crowd = true;
		Play(cue);
	}

	void StrikersAudio::Play(const Cue& cue)
	{
		if (!audio || cue.Sound < 0 || cue.Volume < 0.01f)
		{
			return;
		}

		if (cue.In > 0.0f)
		{
			later.push_back(cue);
			return;
		}

		const auto index = static_cast<std::size_t>(cue.Sound);
		const SoundInfo& info = Sounds[cue.Sound];
		const float now = static_cast<float>(clock);

		if (now < ready[index])
		{
			return;
		}

		ready[index] = now + info.Cooldown;

		// Never the same take twice running.
		int take = 0;

		if (info.Takes > 1)
		{
			take = std::min(static_cast<int>(Random(0.0f, static_cast<float>(info.Takes - 1))), info.Takes - 2);
			take += take >= lastTake[index] ? 1 : 0;
			lastTake[index] = take;
		}

		Engine::PlayParams params;
		params.Volume = std::min(info.Volume * cue.Volume, 1.0f);
		params.Pitch = cue.Pitch * (1.0f + info.Spread * Random(-1.0f, 1.0f));
		params.Load = Engine::SoundLoad::Decoded;

		if (cue.Crowd)
		{
			params.Bus = crowdBus;
			params.Priority = 30;
		}
		else
		{
			// Slow motion drags what happens on the pitch, not the people watching it.
			params.Bus = Engine::AudioBus::World;
			params.Pitch *= 1.0f - 0.42f * slowNow;
			params.Priority = info.Volume < 0.35f ? 5 : 15;
		}

		if (cue.Placed)
		{
			// A broadcast's microphones are round the pitch: as loud all over it, and from its own side.
			params.Position = cue.At;
			params.Attenuation.MinDistance = reach;
			params.Attenuation.MaxDistance = reach * 6.0f;
			params.Attenuation.Rolloff = 0.7f;
		}

		PlayFile(*audio, cue.Sound, take, params);
	}

	Engine::VoiceHandle StrikersAudio::Loop(const char* name, Engine::BusHandle bus, float volume, float startAt)
	{
		Engine::PlayParams params;
		params.Bus = bus;
		params.Volume = volume;
		params.Loop = true;
		params.StartSeconds = startAt;
		params.FadeInSeconds = 0.8f;
		params.Load = Engine::SoundLoad::Decoded;
		params.Priority = 50;
		return PlayFile(*audio, FindSound(name), 0, params);
	}

	void StrikersAudio::SetLoop(Engine::VoiceHandle voice, float& now, float wanted, float fade)
	{
		wanted = std::clamp(wanted, 0.0f, 1.0f);

		// No request for changes nobody hears.
		if (voice && (std::abs(wanted - now) > 0.008f || (wanted <= 0.0f && now > 0.0f)))
		{
			now = wanted;
			audio->SetVolume(voice, wanted, fade);
		}
	}

	// --- Start and stop -------------------------------------------------------------------------------

	void StrikersAudio::Start(Engine::Scene& scene, const MatchSetup& setup)
	{
		Start(scene.GetAudio(), setup);
	}

	void StrikersAudio::Start(Engine::AudioSystem* system, const MatchSetup& setup)
	{
		Stop();
		*this = StrikersAudio{};
		audio = system;
		stadium = std::clamp(setup.Stadium, 0, StadiumCount - 1);
		teams = setup.Teams;
		ready.assign(static_cast<std::size_t>(SoundCount), 0.0f);
		lastTake.assign(static_cast<std::size_t>(SoundCount), 0);
		rng = static_cast<std::uint32_t>(setup.Seed) * 2654435761u + 777u;

		// Whose ground it is fills most of its seats.
		std::array<float, 2> favour{ 0.85f, 0.75f };

		for (int side = 0; side < 2; ++side)
		{
			if (static_cast<int>(GetTeam(teams[static_cast<std::size_t>(side)]).Home) == stadium && GetTeam(teams[static_cast<std::size_t>(1 - side)]).Home != GetTeam(teams[static_cast<std::size_t>(side)]).Home)
			{
				favour[static_cast<std::size_t>(side)] = 1.0f;
				favour[static_cast<std::size_t>(1 - side)] = 0.45f;
			}
		}

		const Pitch pitch = MakePitch(setup.Rules);
		goalHeight = pitch.GoalHeight;
		mood.Reset(pitch.HalfLength, favour);
		SetWeather(setup.Sky);

		if (!audio)
		{
			return;
		}

		crowdBus = audio->AddBus("crowd", Engine::AudioBus::Ambient);
		space = audio->CreateEffectChain();
		stand = audio->CreateEffectChain();
		last = audio->CreateEffectChain();
		audio->SetBusEffects(Engine::AudioBus::World, space);
		audio->SetBusEffects(crowdBus, stand);

		// The last word on how loud anything gets.
		Engine::AudioEffectSettings limit;
		limit.Effect = "limiter";
		limit.Values = { 0.0f, -3.0f, 140.0f };
		last->Set({ &limit, 1 });
		audio->SetBusEffects(Engine::AudioBus::Master, last);
		UpdateSpace(1.0f, false, false);

		// Decoded ahead, on the audio system's own thread, so the first kick is not late.
		for (const SoundInfo& sound : Sounds)
		{
			const std::string_view name = sound.Name;

			if (name.starts_with("ui_") || (name.starts_with("bed_") && name != GroundOf(stadium).Bed))
			{
				continue;
			}

			for (int take = 0; take < sound.Takes; ++take)
			{
				audio->Preload(audio->LoadSound(SoundPath(sound, take), Engine::SoundLoad::Decoded));
			}
		}

		for (std::size_t i = 0; i < stands.size(); ++i)
		{
			stands[i] = Loop(StandLoops[i], crowdBus, 0.0f, Random(0.0f, 10.0f));
		}

		bed = Loop(GroundOf(stadium).Bed, Engine::AudioBus::Ambient, 0.0f);
		wind = Loop("wind_loop", Engine::AudioBus::Ambient, 0.0f);
		rain = Loop("rain_loop", Engine::AudioBus::Ambient, 0.0f);
		spotWait = Random(6.0f, 14.0f);
		chantWait = Random(10.0f, 18.0f);
		thunderWait = Random(6.0f, 16.0f);
	}

	void StrikersAudio::Stop()
	{
		if (!audio)
		{
			return;
		}

		StopChant(0.4f);

		for (const Engine::VoiceHandle voice : { stands[0], stands[1], stands[2], stands[3], bed, rain, wind, flight, charge })
		{
			if (voice)
			{
				audio->Stop(voice, 0.4f);
			}
		}

		later.clear();
		heard.clear();
		audio->SetBusEffects(Engine::AudioBus::World, nullptr);
		audio->SetBusEffects(crowdBus, nullptr);
		audio->SetBusEffects(Engine::AudioBus::Master, nullptr);
		space.reset();
		stand.reset();
		last.reset();
		audio = nullptr;
	}

	void StrikersAudio::SetWeather(const Weather& weather)
	{
		sky = weather;
	}

	void StrikersAudio::Thunder(float volume)
	{
		ownThunder = false;
		Flat("thunder", (GroundOf(stadium).Open ? 1.0f : 0.5f) * volume, 1.0f, Random(0.5f, 2.2f));
	}

	// --- Every frame ----------------------------------------------------------------------------------

	void StrikersAudio::Update(Engine::Scene& scene, const MatchSnapshot& view, float realDt, const glm::vec3& listener, bool replay, bool paused, float slow)
	{
		(void)scene;
		Update(view, realDt, listener, replay, paused, slow);
	}

	void StrikersAudio::Update(const MatchSnapshot& view, float realDt, const glm::vec3& listener, bool replay, bool paused, float slow)
	{
		const float dt = std::clamp(realDt, 0.0f, 0.1f);

		// The mood is kept without a sound device too: the stands are drawn by it.
		if (!paused && !replay)
		{
			mood.Update(view, dt);
		}

		if (!audio)
		{
			wasReplay = replay;
			return;
		}

		ear = listener;
		reach = std::clamp(glm::length(ear) * 0.85f, 12.0f, 60.0f);
		slowNow = Toward(slowNow, Saturate(slow), dt, 0.12f);
		bangs = std::max(bangs - dt * 1.8f, 0.0f);

		if (replay != wasReplay)
		{
			Flat(replay ? "replay_in" : "replay_out");
			replayTick = view.Tick;
			wasReplay = replay;
			stride = {};
		}

		if (!paused)
		{
			clock += dt;

			for (std::size_t i = 0; i < later.size();)
			{
				if ((later[i].In -= dt) > 0.0f)
				{
					++i;
					continue;
				}

				Cue cue = later[i];
				cue.In = 0.0f;
				later.erase(later.begin() + static_cast<std::ptrdiff_t>(i));
				Play(cue);
			}

			if (replay)
			{
				UpdateReplay(view);
			}

			UpdateFeet(view, dt);
			UpdateSuper(view, replay);
		}

		UpdateChant(view, dt, replay, paused);
		UpdateCrowd(view, dt, replay, paused);
		UpdateGround(dt, paused);
		UpdateSpace(dt, replay, paused);
	}

	void StrikersAudio::UpdateCrowd(const MatchSnapshot& view, float dt, bool replay, bool paused)
	{
		(void)view;
		duck = Toward(duck, paused ? 0.75f : (replay ? 0.5f : 0.0f), dt, 0.25f);
		const float e = mood.Excitement();

		// Four crowds, two or three of them heard at once.
		const float calm = 1.0f - SmoothStep(0.15f, 0.55f, e);
		const float engaged = SmoothStep(0.12f, 0.35f, e) * (1.0f - SmoothStep(0.5f, 0.8f, e));
		const float tense = SmoothStep(0.38f, 0.6f, e) * (1.0f - SmoothStep(0.75f, 0.98f, e));
		const float roar = SmoothStep(0.62f, 0.95f, e);
		const float all = (0.42f + 0.5f * e) * GroundOf(stadium).Crowd * (1.0f - duck) * (1.0f - 0.72f * mood.Hush()) * (1.0f - 0.4f * chantLevel);
		const std::array<float, 4> share{ calm, engaged, tense, roar };

		for (std::size_t i = 0; i < stands.size(); ++i)
		{
			SetLoop(stands[i], standsNow[i], std::sqrt(share[i]) * all, 0.1f);
		}

		// Somebody makes himself heard.
		if (!paused && !replay && mood.Hush() < 0.2f && Random(0.0f, 1.0f) < dt * (0.07f + 0.12f * e))
		{
			Crowd("crowd_shout", Random(0.5f, 1.0f));
		}
	}

	void StrikersAudio::StopChant(float fade)
	{
		if (audio && chant)
		{
			audio->Stop(chant, fade);
		}

		chant = {};
		chantLeft = 0.0f;
	}

	void StrikersAudio::UpdateChant(const MatchSnapshot& view, float dt, bool replay, bool paused)
	{
		chantLevel = Toward(chantLevel, chant ? 1.0f : 0.0f, dt, 0.8f);

		if (paused)
		{
			return;
		}

		if (chant)
		{
			chantLeft -= dt;

			if (chantLeft <= 0.0f || replay || mood.Excitement() > 0.62f || mood.Hush() > 0.3f)
			{
				StopChant(1.6f);
				chantWait = Random(22.0f, 45.0f);
			}

			return;
		}

		chantWait -= dt;
		const bool corner = view.Now == Phase::SetPiece && view.Dead == Restart::Corner;

		if (replay || mood.Hush() > 0.1f || (view.Now != Phase::Play && view.Now != Phase::SetPiece && view.Now != Phase::Stoppage && view.Now != Phase::WalkOn))
		{
			return;
		}

		// Hands over their heads for a corner; a song when the match gives them nothing to shout about.
		if ((corner && chantWait < 20.0f) || (chantWait <= 0.0f && mood.Calm() > 3.0f))
		{
			const float home = mood.Favour(0);
			const int side = Random(0.0f, home + mood.Favour(1)) < home ? 0 : 1;
			const int team = teams[static_cast<std::size_t>(corner && view.DeadTeam >= 0 ? view.DeadTeam & 1 : side)];
			constexpr const char* Songs[3] = { "chant_1", "chant_2", "chant_3" };
			constexpr float Seconds[3] = { 10.0f, 8.5714f, 7.619f };
			const int song = team % 3;
			const char* name = corner ? "crowd_claps" : Songs[song];
			Engine::PlayParams params;
			params.Bus = crowdBus;
			params.Volume = 0.62f * GroundOf(stadium).Crowd * (0.55f + 0.45f * mood.Favour(side));
			params.Pitch = 1.0f + 0.018f * static_cast<float>(team / 3 % 4 - 1); // Clubs that share a tune sing it higher or lower.
			params.Loop = true;
			params.FadeInSeconds = corner ? 0.6f : 2.2f;
			params.Load = Engine::SoundLoad::Decoded;
			params.Priority = 45;
			chant = PlayFile(*audio, FindSound(name), 0, params);
			chantLeft = corner ? 8.0f : Seconds[song] * (2.0f + std::floor(Random(0.0f, 1.99f))) / params.Pitch;
		}
	}

	void StrikersAudio::UpdateFeet(const MatchSnapshot& view, float dt)
	{
		footWait = std::max(footWait - dt, 0.0f);
		const glm::vec2 ball = SuperStrikers::Flat(view.Ball.Position);

		for (std::size_t i = 0; i < view.Players.size(); ++i)
		{
			const PlayerView& player = view.Players[i];
			const glm::vec2 before = velocity[i];
			velocity[i] = player.Velocity;
			effects[i] = player.Active ? player.Effects : std::uint16_t{ 0 };

			if (!player.Active || (player.Doing != Action::Move && player.Doing != Action::Jockey))
			{
				continue;
			}

			const float speed = Length(player.Velocity);
			const float near = 1.0f - SmoothStep(3.0f, 11.0f, Dist(SuperStrikers::Flat(player.Position), ball));

			if (near <= 0.0f || speed < 2.5f)
			{
				continue;
			}

			stride[i] += speed * dt * (1.0f - 0.7f * slowNow);

			if (stride[i] > 1.5f + 0.09f * speed)
			{
				stride[i] = 0.0f;

				if (footWait <= 0.0f)
				{
					footWait = 0.05f;
					At("step", player.Position, near * (0.45f + 0.55f * SmoothStep(3.0f, 9.0f, speed)) * (player.Controlled ? 1.0f : 0.7f));
				}
			}

			// Studs biting in a sharp turn.
			if (dt > 0.001f && Length(player.Velocity - before) > 34.0f * dt && glm::dot(player.Velocity, before) < 0.72f * speed * Length(before))
			{
				At("skid", player.Position, near);
			}
		}
	}

	void StrikersAudio::UpdateSuper(const MatchSnapshot& view, bool replay)
	{
		const SuperMeter& meter = view.Super;

		if (meter.On && !replay)
		{
			const int mark = static_cast<int>(meter.Needle * 12.0f);

			if (meterStage >= 0 && meter.Stage != meterStage)
			{
				Flat("super_stop", 1.0f, 1.0f);
			}
			else if (mark != needle)
			{
				Flat("super_tick", 1.0f, 0.88f + 0.3f * meter.Needle);
			}

			needle = mark;
			meterStage = meter.Stage;
		}
		else if (meterStage >= 0)
		{
			if (!replay)
			{
				Flat("super_stop", 1.0f, 1.12f);
			}

			meterStage = -1;
			needle = -1;
		}

		if (view.Ball.Super && !flight)
		{
			Engine::PlayParams params;
			params.Loop = true;
			params.Volume = 0.0f;
			params.Position = view.Ball.Position;
			params.Attenuation.MinDistance = reach;
			params.Attenuation.MaxDistance = reach * 6.0f;
			params.Load = Engine::SoundLoad::Decoded;
			params.Priority = 40;
			flight = PlayFile(*audio, FindSound("super_flight"), 0, params);
			flightNow = 0.0f;
		}

		if (flight)
		{
			audio->SetPosition(flight, view.Ball.Position);
			audio->SetPitch(flight, (0.85f + 0.012f * std::min(glm::length(view.Ball.Velocity), 45.0f)) * (1.0f - 0.42f * slowNow));
			SetLoop(flight, flightNow, 0.8f, 0.1f);

			if (!view.Ball.Super)
			{
				audio->Stop(flight, 0.35f);
				flight = {};
			}
		}
	}

	void StrikersAudio::UpdateReplay(const MatchSnapshot& view)
	{
		// Back to the start for another camera, or a jump ahead: from here on.
		if (view.Tick < replayTick || view.Tick > replayTick + 90)
		{
			replayTick = view.Tick > 0 ? view.Tick - 1 : 0;
		}

		echoing = true;

		for (std::size_t i = 0; i < heard.size(); ++i)
		{
			if (heard[i].Tick > replayTick && heard[i].Tick <= view.Tick)
			{
				Cue again = heard[i].What;
				again.In = 0.0f;
				again.Volume = std::min(again.Volume * 1.15f, 1.3f); // It is what the picture is about.
				Play(again);
			}
		}

		echoing = false;
		replayTick = view.Tick;
	}

	void StrikersAudio::UpdateGround(float dt, bool paused)
	{
		const Acoustics& ground = GroundOf(stadium);
		const float here = paused ? 0.45f : 1.0f;
		const float open = ground.Open ? 1.0f : 0.3f;
		SetLoop(bed, bedNow, ground.BedVolume * here * (1.0f - 0.35f * mood.Excitement()), 0.3f);
		SetLoop(rain, rainNow, 0.6f * std::sqrt(Saturate(sky.Rain)) * open * here, 0.3f);
		SetLoop(wind, windNow, (0.5f * SmoothStep(1.5f, 16.0f, sky.Wind) + 0.12f * Saturate(sky.Snow)) * open * here, 0.3f);

		if (paused)
		{
			return;
		}

		spotWait -= dt;

		if (spotWait <= 0.0f)
		{
			spotWait = Random(14.0f, 38.0f);
			const float side = Random(-1.0f, 1.0f);
			const bool horn = std::string_view(ground.Spot) == "spot_docks" && Random(0.0f, 1.0f) < 0.3f;
			At(horn ? "docks_horn" : ground.Spot, { side * 60.0f, 14.0f, -50.0f }, Random(0.6f, 1.0f));
		}

		if (ownThunder && sky.Storm > 0.02f)
		{
			thunderWait -= dt;

			if (thunderWait <= 0.0f)
			{
				thunderWait = Mix(42.0f, 9.0f, Saturate(sky.Storm)) * Random(0.6f, 1.4f);
				Flat("thunder", open * Random(0.5f, 1.0f) * (0.5f + 0.5f * Saturate(sky.Storm)), Random(0.85f, 1.05f));
			}
		}
	}

	void StrikersAudio::UpdateSpace(float dt, bool replay, bool paused)
	{
		muffle = Toward(muffle, paused ? 0.85f : (replay ? 0.5f : 0.45f * mood.Hush()), dt, 0.2f);
		const std::array<float, 3> wanted{ muffle, slowNow, static_cast<float>(stadium) };

		if (std::abs(wanted[0] - spaceSet[0]) < 0.006f && std::abs(wanted[1] - spaceSet[1]) < 0.006f && wanted[2] == spaceSet[2])
		{
			return;
		}

		spaceSet = wanted;
		const Acoustics& ground = GroundOf(stadium);
		const auto cutoff = [](float amount) { return 20000.0f * std::pow(700.0f / 20000.0f, Saturate(amount)); };

		std::array<Engine::AudioEffectSettings, 3> chain;
		const float drag = std::max(paused ? muffle : 0.0f, slowNow * 0.45f);
		chain[0].Effect = "lowpass";
		chain[0].Enabled = drag > 0.01f;
		chain[0].Values = { cutoff(drag), 0.7f };
		chain[1].Effect = "delay";
		chain[1].Values = { ground.EchoMs, ground.Feedback, ground.Echo, 1.0f, 2600.0f };
		chain[2].Effect = "reverb";
		chain[2].Values = { ground.Size, ground.Damping, 1.0f, ground.Room + 0.08f * slowNow };
		space->Set(chain);

		// The crowd has the ground's room in its files; only the closed ones add to it.
		std::array<Engine::AudioEffectSettings, 2> seats;
		seats[0].Effect = "lowpass";
		seats[0].Enabled = muffle > 0.01f;
		seats[0].Values = { cutoff(muffle), 0.7f };
		seats[1].Effect = "reverb";
		seats[1].Values = { ground.Size, ground.Damping, 1.0f, ground.Room * 0.7f };
		stand->Set(seats);
	}

	// --- What happened --------------------------------------------------------------------------------

	void StrikersAudio::OnEvent(const MatchEvent& event, const Match& match)
	{
		(void)match;
		OnEvent(event);
	}

	void StrikersAudio::OnEvent(const MatchEvent& event)
	{
		mood.OnEvent(event);

		if (!audio)
		{
			return;
		}

		tickNow = event.Tick;
		recording = true;
		BallSound(event);
		recording = false;
		ShowSound(event);
		Reaction(event);
	}

	void StrikersAudio::BallSound(const MatchEvent& event)
	{
		const glm::vec3& at = event.Position;
		const float value = event.Value;
		const auto has = [&](EffectBits effect) { return event.Player >= 0 && event.Player < MaxPlayers && (effects[static_cast<std::size_t>(event.Player)] & effect) != 0; };

		switch (event.Kind)
		{
		case MatchEventKind::KickOff:
			At("kick_soft", at, 0.8f);
			break;
		case MatchEventKind::Pass:
			At(value < 0.42f ? "kick_soft" : "kick_firm", at, 0.7f + 0.4f * Saturate(value), 1.04f - 0.08f * Saturate(value));
			break;
		case MatchEventKind::Lob:
			At("kick_lob", at, 0.8f + 0.3f * Saturate(value));
			break;
		case MatchEventKind::Clearance:
			At("kick_firm", at, 1.0f, 0.94f);
			break;
		case MatchEventKind::Shot:
			switch (static_cast<Action>(event.Variant))
			{
			case Action::Header:
				At("head", at, 1.2f, 0.95f);
				break;
			case Action::Volley:
			case Action::BicycleKick:
				At("kick_volley", at, Bang(1.0f));
				break;
			case Action::Finesse:
				At("kick_firm", at, 1.15f);
				break;
			case Action::Chip:
				At("kick_lob", at, 0.9f);
				break;
			default:
				At(value > 0.8f ? "kick_power" : "kick_shot", at, Bang(0.85f + 0.2f * Saturate(value)), 1.04f - 0.08f * Saturate(value));
				break;
			}

			break;
		case MatchEventKind::SuperStrike:
			At("super_launch", at, Bang(1.0f));
			At("kick_power", at, 0.7f);
			break;
		case MatchEventKind::Touch:
			At("touch", at, 0.55f + 0.45f * Saturate(value));
			break;
		case MatchEventKind::Trap:
			At(has(EffectMagnet) ? "magnet_hit" : (at.y > 0.6f || event.Variant == 1 ? "chest" : "touch"), at, 0.7f + 0.5f * Saturate(value), 0.92f);
			break;
		case MatchEventKind::Bounce:
		{
			// Metal and concrete under the scrapyard, the docks and the roof; turf in the other two.
			const bool hard = stadium == static_cast<int>(StadiumId::Scrapyard) || stadium == static_cast<int>(StadiumId::Docks) || stadium == static_cast<int>(StadiumId::Rooftop);
			At(hard ? "bounce_hard" : "bounce_turf", at, SmoothStep(0.8f, 10.0f, value) * 1.1f + 0.08f, 1.05f - 0.1f * SmoothStep(2.0f, 14.0f, value));
			break;
		}
		case MatchEventKind::WallHit:
			if (event.Variant == 1)
			{
				At("netting", at, 0.35f + 0.8f * SmoothStep(3.0f, 24.0f, value));
			}
			else if (value > 11.0f)
			{
				At("board_hard", at, Bang(0.6f + 0.5f * SmoothStep(11.0f, 30.0f, value)));
			}
			else
			{
				At("board_soft", at, 0.3f + 0.8f * SmoothStep(1.0f, 11.0f, value));
			}

			break;
		case MatchEventKind::PostHit:
			At(at.y > goalHeight * 0.85f ? "bar" : "post", at, Bang(0.55f + 0.5f * SmoothStep(4.0f, 26.0f, value)));
			break;
		case MatchEventKind::NetHit:
			At("goal_net", at, 0.6f + 0.5f * SmoothStep(3.0f, 24.0f, value));
			At("net_bulge", at, 0.3f + 0.8f * SmoothStep(8.0f, 30.0f, value));
			break;
		case MatchEventKind::Save:
			At("glove_catch", at, 0.7f + 0.5f * Saturate(value));
			break;
		case MatchEventKind::Parry:
			At("parry", at, 0.8f + 0.4f * Saturate(value));
			break;
		case MatchEventKind::Block:
		case MatchEventKind::Interception:
			At("body_light", at, 0.5f + 0.6f * Saturate(value));
			break;
		case MatchEventKind::Deflection:
			At("body_light", at, 0.3f + 0.6f * Saturate(value), 1.12f);
			break;
		case MatchEventKind::Bump:
			if (value > 0.2f)
			{
				At("body_light", at, 0.25f + 0.6f * Saturate(value), 0.9f);
			}

			break;
		case MatchEventKind::Trip:
			At("body_light", at, 0.7f, 0.85f);
			break;
		case MatchEventKind::Tackle:
			At("tackle", at, 0.85f + 0.25f * Saturate(value));
			break;
		case MatchEventKind::SlideStart:
			At("slide", at, 0.9f);
			break;
		case MatchEventKind::BigHit:
			At(has(EffectIron) ? "iron_hit" : "body_heavy", at, Bang(0.65f + 0.45f * Saturate(value)), 1.05f - 0.12f * Saturate(value));
			break;
		case MatchEventKind::WallSlam:
			At("body_boards", at, Bang(0.55f + 0.5f * Saturate(value)));
			break;
		case MatchEventKind::Fell:
			At("fall", at, 0.6f + 0.5f * Saturate(value));
			break;
		case MatchEventKind::Explosion:
			At("keg_boom", at, Bang(1.0f));
			break;
		default:
			break;
		}
	}

	void StrikersAudio::ShowSound(const MatchEvent& event)
	{
		const glm::vec3& at = event.Position;

		switch (event.Kind)
		{
		case MatchEventKind::Whistle:
			Flat(event.Value < 0.5f ? "whistle_short" : (event.Value < 1.5f ? "whistle_long" : "whistle_full"));
			break;
		case MatchEventKind::Card:
			At("card", at, 1.0f, 1.0f, 0.15f);
			break;
		case MatchEventKind::PowerEarned:
			At("power_earned", at);
			break;
		case MatchEventKind::PowerUsed:
			if (event.Variant > 0 && event.Variant < std::size(UseSounds))
			{
				At(UseSounds[event.Variant], at);
			}

			break;
		case MatchEventKind::Ability:
			if (event.Variant < std::size(AbilitySounds))
			{
				At(AbilitySounds[event.Variant], at, Bang(1.0f));
			}

			break;
		case MatchEventKind::HazardHit:
			switch (static_cast<HazardKind>(event.Variant))
			{
			case HazardKind::Grease:
			case HazardKind::Mud:
				At("slip", at);
				break;
			case HazardKind::Can:
				At("can_hit", at, Bang(1.0f));
				break;
			case HazardKind::Frost:
				At("freeze_hit", at, Bang(1.0f));
				break;
			case HazardKind::Swing:
				At("wreck_hit", at, Bang(1.0f));
				break;
			case HazardKind::IceWallBlock:
				At("ice_break", at, 0.8f);
				break;
			case HazardKind::Bolt:
				At("can_hit", at, Bang(0.7f), 0.8f);
				break;
			case HazardKind::Keg:
			case HazardKind::Shockwave:
			case HazardKind::Whirlwind:
				At("body_heavy", at, Bang(0.8f));
				break;
			default:
				break; // The blast was heard already.
			}

			break;
		case MatchEventKind::SuperChargeBegin:
			if (audio && !wasReplay)
			{
				if (charge)
				{
					audio->Stop(charge, 0.2f);
				}

				Engine::PlayParams params;
				params.Volume = 0.75f;
				params.Load = Engine::SoundLoad::Decoded;
				params.Priority = 40;
				charge = PlayFile(*audio, FindSound("super_charge"), 0, params);
			}

			break;
		case MatchEventKind::SuperStrike:
			if (charge)
			{
				audio->Stop(charge, 0.25f);
				charge = {};
			}

			break;
		case MatchEventKind::HypeFull:
			Flat("hype_full");
			break;
		case MatchEventKind::AbilityReady:
			Flat("hype_full", 0.55f, 1.3f);
			break;
		case MatchEventKind::ClockWarning:
			Flat("count_tick", event.Value <= 5.5f ? 1.0f : 0.7f);
			break;
		default:
			break;
		}
	}

	void StrikersAudio::Reaction(const MatchEvent& event)
	{
		const int team = event.Team;
		const float mine = team >= 0 ? mood.Favour(team) : 0.7f;		   // How many are for whoever did it.
		const float theirs = team >= 0 ? mood.Favour(1 - (team & 1)) : 0.7f; // And for the other side.

		switch (event.Kind)
		{
		case MatchEventKind::Goal:
		case MatchEventKind::OwnGoal:
			StopChant(0.6f);

			if (mine > 0.6f)
			{
				Crowd("crowd_goal", mine, 0.08f);
			}
			else
			{
				// Someone else's ground: a corner of it goes wild, the rest sinks into its seats.
				Crowd("crowd_goal_away", 1.0f, 0.1f);
				Crowd("crowd_groan", 0.9f, 0.18f);
			}

			if (event.Value > 1.5f)
			{
				Crowd("crowd_swell", 0.6f * mine, 0.5f);
			}

			chantWait = std::min(chantWait, Random(9.0f, 14.0f)); // They will want to sing about it.
			break;
		case MatchEventKind::PostHit:
			Crowd("crowd_gasp", 1.0f, 0.1f);
			Crowd("crowd_groan", 0.8f * mine, 0.55f);
			break;
		case MatchEventKind::NearMiss:
			if (event.Value > 0.12f || mine > 0.8f)
			{
				Crowd("crowd_groan", (0.6f + 0.5f * Saturate(event.Value * 2.0f)) * mine, 0.14f);
			}

			break;
		case MatchEventKind::Save:
			// A ball rolled into his arms is nothing to clap.
			if (event.Value > 0.3f)
			{
				Crowd("crowd_gasp", (0.4f + 0.5f * Saturate(event.Value)) * theirs, 0.1f);
				Crowd("crowd_applause", (0.4f + 0.6f * Saturate(event.Value)) * mine, 0.8f);
			}

			break;
		case MatchEventKind::Parry:
			Crowd("crowd_gasp", 0.5f + 0.5f * Saturate(event.Value), 0.1f);
			break;
		case MatchEventKind::Shot:
			if (event.Value > 0.6f && mood.Excitement() > 0.45f)
			{
				Crowd("crowd_gasp", 0.4f * mine, 0.12f, 1.04f);
			}

			break;
		case MatchEventKind::BigHit:
			if (event.Value > 0.75f)
			{
				Crowd("crowd_gasp", 0.55f, 0.12f, 0.95f);
			}

			break;
		case MatchEventKind::Foul:
		{
			// The fouled side's people let him know.
			const float hurt = theirs * (0.45f + 0.55f * Saturate(event.Value));
			Crowd("crowd_boo", hurt, 0.25f);

			if (event.Value > 0.4f)
			{
				Crowd("crowd_whistles", hurt, 0.4f);
			}

			break;
		}
		case MatchEventKind::Card:
			if (static_cast<CardColor>(event.Variant) == CardColor::Red)
			{
				Crowd(mine > theirs ? "crowd_boo" : "crowd_applause", 1.0f, 0.5f);
			}

			break;
		case MatchEventKind::Skill:
		case MatchEventKind::SkillBeat:
		{
			// One trick is a trick; a run of them, by one man, is a show.
			skillRun = event.Player == skillPlayer && clock - skillAt < 4.0 ? skillRun + 1 : 1;
			skillPlayer = event.Player;
			skillAt = clock;

			if (event.Kind == MatchEventKind::SkillBeat && static_cast<SkillMove>(event.Variant) == SkillMove::Nutmeg)
			{
				Crowd("crowd_laugh", mine, 0.2f);
			}
			else if (skillRun >= 3)
			{
				Crowd("crowd_ole", mine * std::min(0.55f + 0.12f * static_cast<float>(skillRun), 1.0f), 0.1f);
			}

			break;
		}
		case MatchEventKind::SuperStrike:
			Crowd("crowd_gasp", 0.8f, 0.2f, 1.03f);
			break;
		case MatchEventKind::SuddenDeath:
			StopChant(0.8f);
			Crowd("crowd_swell", 1.0f, 0.3f);
			break;
		case MatchEventKind::HalfTime:
			StopChant(1.2f);
			Crowd("crowd_applause", 0.7f, 0.6f);
			break;
		case MatchEventKind::FullTime:
			StopChant(0.8f);

			if (team < 0 || mine > 0.6f)
			{
				Crowd(team < 0 ? "crowd_applause" : "crowd_goal", 0.9f * mine, 0.9f, 0.98f);
				Crowd("crowd_applause", 0.9f, 3.6f);
			}
			else
			{
				Crowd("crowd_goal_away", 0.9f, 0.9f);
				Crowd("crowd_groan", 0.7f, 1.0f);
				Crowd("crowd_applause", 0.5f, 3.2f);
			}

			break;
		default:
			break;
		}
	}

	// --- Music ----------------------------------------------------------------------------------------

	namespace
	{

		// How far the sound is from the last scene's: it goes on from there.
		struct MusicState
		{
			float Level = 0.0f;
			float Horns = 0.0f;
			std::shared_ptr<Engine::AudioEffectChain> Chain;
			Engine::AudioSystem* Audio = nullptr;
			std::array<float, 3> Set{ -1.0f, -1.0f, -1.0f };
		};

		constexpr float Unheard = 0.01f;
		constexpr float Whisper = 0.003f;	 // Runs, but nobody can hear it.
		constexpr float LeadSeconds = 4.0f; // To open a file, and past the silence songs begin with.

		MusicState& Songs()
		{
			static MusicState state;
			return state;
		}

		// The ground's own horns: no bass, no air, a little overdriven, off the far stand and back.
		void SetHorns(MusicState& state, int ground, float camera)
		{
			const float p = state.Horns;
			const float away = SmoothStep(18.0f, 75.0f, camera);

			if (std::abs(state.Set[0] - p) < 0.004f && std::abs(state.Set[1] - away) < 0.02f && state.Set[2] == static_cast<float>(ground))
			{
				return;
			}

			state.Set = { p, away, static_cast<float>(ground) };
			const Acoustics& place = GroundOf(ground);
			const bool on = p > 0.005f;
			std::array<Engine::AudioEffectSettings, 7> chain;
			chain[0].Effect = "highpass";
			chain[0].Values = { 20.0f * std::pow(17.0f, p), 0.7f };
			chain[1].Effect = "lowpass";
			chain[1].Values = { 20000.0f * std::pow((3900.0f - 1100.0f * away) / 20000.0f, p), 0.7f };
			chain[2].Effect = "distortion";
			chain[2].Values = { 9.0f, 0.0f, 5200.0f, -4.0f, 0.4f * p };
			chain[3].Effect = "peak_eq";
			chain[3].Values = { 1350.0f, 4.5f * p, 0.9f };
			chain[4].Effect = "delay";
			chain[4].Values = { place.EchoMs * 1.25f, place.Feedback + 0.08f, (0.16f + place.Echo + 0.08f * away) * p, 0.0f, 2800.0f };
			chain[5].Effect = "reverb";
			chain[5].Values = { place.Size, place.Damping, 0.8f, (0.10f + place.Room + 0.14f * away) * p };
			chain[6].Effect = "pan";
			chain[6].Values = { 0.0f, 1.0f - 0.8f * p };

			for (Engine::AudioEffectSettings& effect : chain)
			{
				effect.Enabled = on;
			}

			state.Chain->Set(chain);
		}

	} // namespace

	MusicMix WantedMusic(MusicWhen when, bool fromStadium, Place place)
	{
		MusicMix mix;
		const bool menu = place == Place::Menu || place == Place::Results;

		if (when == MusicWhen::Off || (place == Place::Replay && when == MusicWhen::Menus) || (place == Place::Play && when != MusicWhen::Always))
		{
			return mix;
		}

		mix.Horns = !menu && fromStadium ? 1.0f : 0.0f;
		mix.Level = menu ? 1.0f : (place == Place::Replay ? 0.85f : 0.5f);
		return mix;
	}

	MusicMix FadeMusic(MusicMix from, const MusicMix& wanted, Place place, float dt)
	{
		constexpr float ReplayIn = 0.12f; // Of a full rise: a tenth of a second, no click.
		MusicMix to = from;
		to.Horns = wanted.Level <= 0.0f ? from.Horns : from.Level <= Unheard ? wanted.Horns : Step(from.Horns, wanted.Horns, dt, 0.7f);
		to.Level = Step(from.Level, wanted.Level, dt, wanted.Level <= from.Level ? 0.9f : place == Place::Replay ? ReplayIn : 1.4f);
		return to;
	}

	bool StrikersMusic::Audible() const { return Songs().Level > Unheard; }

	void StrikersMusic::SetGround(int stadium)
	{
		ground = std::clamp(stadium, 0, StadiumCount - 1);
	}

	void StrikersMusic::Enter(Engine::Scene& scene, Place place)
	{
		const Session& session = CurrentSession();
		SetGround(session.Stadium >= 0 ? session.Stadium : static_cast<int>(GetTeam(session.Home).Home));
		Engine::MusicPlayer& player = Engine::SharedMusic();
		MusicState& state = Songs();
		player.Attach(scene, "strikers_music_folder", "Super Strikers", "Folder Super Strikers streams its music from (shuffled); empty: the racing game's");

		if (scene.GetAudio() && (!state.Chain || state.Audio != scene.GetAudio()))
		{
			state.Audio = scene.GetAudio();
			state.Chain = state.Audio->CreateEffectChain();
			state.Set = { -1.0f, -1.0f, -1.0f };
		}

		// Nothing is playing (or the racer was): in from silence, already sounding as it should here.
		if (player.NowPlaying().empty())
		{
			state.Level = 0.0f;
			state.Horns = WantedMusic(session.Music, session.MusicFromStadium, place).Horns;
		}
		else
		{
			state.Level = player.Level();
		}

		if (state.Chain)
		{
			SetHorns(state, ground, 40.0f);
			player.SetEffects(state.Chain);
		}

		player.SetLevel(state.Level);
	}

	void StrikersMusic::Update(Place place, float realDt, float camera, float excitement)
	{
		const Session& session = CurrentSession();
		const float dt = std::clamp(realDt, 0.0f, 0.1f);
		Engine::MusicPlayer& player = Engine::SharedMusic();
		MusicState& state = Songs();
		MusicMix wanted = WantedMusic(session.Music, session.MusicFromStadium, place);

		if (wanted.Horns > 0.0f && place != Place::Replay)
		{
			// Further off, fainter; and never over a crowd that has something to say. A replay has the
			// stage to itself, and comes just when they are loudest.
			wanted.Level *= (1.0f - 0.25f * SmoothStep(18.0f, 75.0f, camera)) * (1.0f - 0.45f * SmoothStep(0.45f, 0.9f, excitement));
		}

		// Only for the replays: the song is opened and its first silence passed while nobody hears
		// it, then held there, so that it is there with the first picture.
		if (place == Place::Play && wanted.Level <= 0.0f && WantedMusic(session.Music, session.MusicFromStadium, Place::Replay).Level > 0.0f && player.HasTracks() &&
			(player.NowPlaying().empty() || player.SinceChange() < LeadSeconds))
		{
			wanted.Level = Whisper;
			wanted.Horns = state.Horns;
		}

		const MusicMix next = FadeMusic({ state.Level, state.Horns }, wanted, place, dt);
		state.Level = next.Level;
		state.Horns = next.Horns;

		if (state.Chain)
		{
			SetHorns(state, ground, camera);
		}

		player.SetLevel(state.Level);
		player.Update();
	}

} // namespace SuperStrikers
