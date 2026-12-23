#include "Game/Racing/RaceAudio.h"

#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Systems/Audio/AudioEffects.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Game/Racing/BreakSounds.h"
#include "Game/Racing/RaceSounds.h"
#include "Game/Racing/SceneryProps.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <system_error>

namespace Game::Racing
{

	namespace
	{

		double Now()
		{
			using namespace std::chrono;
			return duration<double>(steady_clock::now().time_since_epoch()).count();
		}

		std::string TitleOf(const std::filesystem::path& path)
		{
			const std::u8string stem = path.stem().u8string();
			std::string title(stem.begin(), stem.end());
			std::replace(title.begin(), title.end(), '_', ' ');
			return title;
		}

		constexpr const char* MusicVariable = "racing_music_folder";

	} // namespace

	std::filesystem::path DefaultMusicFolder()
	{
		return std::filesystem::path(u8"C:/Users/camde/OneDrive/Desktop/music");
	}

	MusicPlayer& Music()
	{
		static MusicPlayer player;
		return player;
	}

	void MusicPlayer::Attach(Engine::Scene& scene)
	{
		if (audio && voice && audio != scene.GetAudio())
		{
			audio->Stop(voice, 0.2f);
			voice = {};
		}

		audio = scene.GetAudio();
		stopped = false;
		std::filesystem::path wanted = DefaultMusicFolder();

		if (auto* commands = scene.GetServices().Commands)
		{
			auto* variable = commands->FindVariable(MusicVariable);

			if (!variable)
			{
				variable = &commands->AddString(MusicVariable, DefaultMusicFolder().string(), "Folder the racing game streams its music from (shuffled)",
					"Racing", Swim::Commands::VariableFlags::Saved);
			}

			if (!variable->GetString().empty())
			{
				wanted = std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(variable->GetString().data()), variable->GetString().size()));
			}
		}

		if (wanted != folder || tracks.empty())
		{
			folder = wanted;
			Scan();
		}
	}

	void MusicPlayer::SetFolder(const std::filesystem::path& value)
	{
		folder = value;
		Scan();

		if (audio && voice)
		{
			audio->Stop(voice, 0.5f);
			voice = {};
		}
	}

	void MusicPlayer::Scan()
	{
		tracks.clear();
		next = 0;
		history.clear();
		cursor = 0;
		std::error_code error;

		if (folder.empty() || !std::filesystem::is_directory(folder, error))
		{
			return;
		}

		for (const auto& entry : std::filesystem::recursive_directory_iterator(folder, std::filesystem::directory_options::skip_permission_denied, error))
		{
			if (!entry.is_regular_file(error))
			{
				continue;
			}

			std::string extension = entry.path().extension().string();
			std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

			if (extension == ".mp3" || extension == ".ogg" || extension == ".wav" || extension == ".flac")
			{
				tracks.push_back(entry.path());
			}
		}

		// Shuffle.
		rng = static_cast<std::uint32_t>(Now() * 1000.0) | 1u;

		for (std::size_t i = tracks.size(); i > 1; --i)
		{
			rng ^= rng << 13;
			rng ^= rng >> 17;
			rng ^= rng << 5;
			std::swap(tracks[i - 1], tracks[rng % i]);
		}
	}

	void MusicPlayer::PlayNext()
	{
		if (!audio || tracks.empty())
		{
			nowPlaying.clear();
			return;
		}

		if (voice)
		{
			audio->Stop(voice, 0.25f);
			voice = {};
		}

		// Forward through what was already played (after going back), else a new song.
		if (!history.empty() && cursor + 1 < history.size())
		{
			++cursor;

			if (PlayTrack(history[cursor]))
			{
				return;
			}
		}

		for (std::size_t attempt = 0; attempt < tracks.size(); ++attempt)
		{
			const std::size_t index = next % tracks.size();
			next = (next + 1) % tracks.size();

			if (PlayTrack(index))
			{
				history.push_back(index);

				if (history.size() > 64)
				{
					history.erase(history.begin());
				}

				cursor = history.size() - 1;
				return;
			}
		}

		nowPlaying.clear();
	}

	bool MusicPlayer::PlayTrack(std::size_t index)
	{
		if (!audio || index >= tracks.size())
		{
			return false;
		}

		if (voice)
		{
			audio->Stop(voice, 0.25f);
			voice = {};
		}

		const auto& path = tracks[index];
		Engine::PlayParams params;
		params.Bus = Engine::AudioBus::Music;
		params.Volume = volume;
		params.Load = Engine::SoundLoad::Stream;
		params.FadeInSeconds = 0.3f;
		params.Priority = 100;
		const std::u8string text = path.u8string();
		voice = audio->Play(std::string_view(reinterpret_cast<const char*>(text.data()), text.size()), params);

		if (!voice)
		{
			return false;
		}

		nowPlaying = TitleOf(path);
		changedAt = Now();
		return true;
	}

	void MusicPlayer::Previous()
	{
		if (!audio || history.empty())
		{
			return;
		}

		stopped = false;

		// Already at the first song: start it again.
		if (cursor > 0)
		{
			--cursor;
		}

		if (!PlayTrack(history[cursor]))
		{
			PlayNext();
		}
	}

	void MusicPlayer::Update()
	{
		if (!audio || stopped)
		{
			return;
		}

		// A streamed song reports not-playing until it has loaded: give it a moment before
		// deciding it ended, or every frame would start another song on top.
		if (!voice || (SinceChange() > 2.0f && !audio->IsPlaying(voice)))
		{
			PlayNext();
		}
	}

	void MusicPlayer::Skip()
	{
		if (!audio)
		{
			return;
		}

		if (voice)
		{
			audio->Stop(voice, 0.25f);
		}

		stopped = false;
		PlayNext();
	}

	void MusicPlayer::Stop(float fade)
	{
		if (audio && voice)
		{
			audio->Stop(voice, fade);
		}

		voice = {};
		stopped = true;
		nowPlaying.clear();
	}

	void MusicPlayer::SetVolume(float value)
	{
		volume = value;

		if (audio && voice)
		{
			audio->SetVolume(voice, volume, 0.2f);
		}
	}

	float MusicPlayer::SinceChange() const
	{
		return static_cast<float>(Now() - changedAt);
	}

	// --- Race audio ---------------------------------------------------------------------------------

	void RaceAudio::PlayUi(Engine::AudioSystem* audio, const char* name, float volume)
	{
		static std::filesystem::path folder = EnsureRaceSounds();

		if (!audio || folder.empty())
		{
			return;
		}

		Engine::PlayParams params;
		params.Bus = Engine::AudioBus::Ui;
		params.Volume = volume;
		params.Load = Engine::SoundLoad::Decoded;
		const std::u8string text = (folder / name).u8string();
		audio->Play(std::string_view(reinterpret_cast<const char*>(text.data()), text.size()), params);
	}

	Engine::BusHandle RaceAudio::EngineBus(Engine::AudioSystem* audio)
	{
		if (!audio)
		{
			return Engine::AudioBus::Players;
		}

		if (const auto bus = audio->FindBus("engine"))
		{
			return *bus;
		}

		// Its own saved volume (audio_volume_engine), set from the menu's audio page.
		return audio->AddBus("engine", Engine::AudioBus::Players, true);
	}

	Engine::VoiceHandle RaceAudio::Loop(const char* name, Engine::BusHandle bus, float volume)
	{
		Engine::PlayParams params;
		params.Bus = bus;
		params.Volume = volume;
		params.Loop = true;
		params.Load = Engine::SoundLoad::Decoded;
		params.Priority = 50;
		const std::u8string text = (folder / name).u8string();
		return audio->Play(std::string_view(reinterpret_cast<const char*>(text.data()), text.size()), params);
	}

	void RaceAudio::Shot(const char* name, float volume, float pitch)
	{
		if (!audio || folder.empty())
		{
			return;
		}

		Engine::PlayParams params;
		params.Bus = Engine::AudioBus::World;
		params.Volume = volume;
		params.Pitch = pitch * (1.0f - 0.35f * slowSmooth);
		params.Load = Engine::SoundLoad::Decoded;
		params.Priority = 20;
		const std::u8string text = (folder / name).u8string();
		audio->Play(std::string_view(reinterpret_cast<const char*>(text.data()), text.size()), params);
	}

	float RaceAudio::Bang(float volume)
	{
		const float share = volume / (1.0f + 2.2f * bangs);
		bangs += volume;
		return share;
	}

	void RaceAudio::ShotAt(const char* name, const glm::vec3& position, float volume, float pitch, float reach, const glm::vec3& velocity)
	{
		if (!audio || folder.empty())
		{
			return;
		}

		// Sound takes its time over the distance, as thunder does.
		constexpr float SpeedOfSound = 340.0f;
		const Later sound{ name, position, velocity, volume, pitch, reach, glm::distance(position, ear) / SpeedOfSound };

		if (sound.In < 0.06f)
		{
			PlayAt(sound);
			return;
		}

		later.push_back(sound);
	}

	void RaceAudio::PlayAt(const Later& sound)
	{
		Engine::PlayParams params;
		params.Bus = Engine::AudioBus::World;
		params.Volume = sound.Volume;
		params.Pitch = sound.Pitch * (1.0f - 0.35f * slowSmooth);
		params.Position = sound.At;
		params.Velocity = sound.Velocity;
		params.Attenuation.MinDistance = sound.Reach;
		params.Attenuation.MaxDistance = sound.Reach * 28.0f;
		params.Load = Engine::SoundLoad::Decoded;
		params.Priority = 10;

		// The air takes the treble out of what is far away.
		if (const float distance = glm::distance(sound.At, ear); distance > 25.0f)
		{
			if (auto air = audio->CreateEffectChain())
			{
				Engine::AudioEffectSettings dull;
				dull.Effect = "lowpass";
				dull.Enabled = true;
				dull.Values = { std::max(19000.0f * std::exp(-(distance - 25.0f) / 90.0f), 1100.0f), 0.7f };
				air->Set({ &dull, 1 });
				params.Effects = std::move(air);
			}
		}

		const std::u8string text = (folder / sound.Name).u8string();
		const Engine::VoiceHandle voice = audio->Play(std::string_view(reinterpret_cast<const char*>(text.data()), text.size()), params);

		if (voice && glm::dot(sound.Velocity, sound.Velocity) > 1.0f)
		{
			moving.push_back({ voice, sound.At, sound.Velocity, 9.0f });
		}
	}

	void RaceAudio::Start(Engine::Scene& scene, const RaceDirector& race)
	{
		audio = scene.GetAudio();
		folder = EnsureRaceSounds();

		if (!audio || folder.empty())
		{
			audio = nullptr;
			return;
		}

		engineLow = Loop(RaceSound::EngineLow, EngineBus(audio), 0.0f);
		engineHigh = Loop(RaceSound::EngineHigh, EngineBus(audio), 0.0f);
		boost = Loop(RaceSound::Boost, EngineBus(audio), 0.0f);
		skid = Loop(RaceSound::Skid, Engine::AudioBus::Players, 0.0f);
		scrape = Loop(RaceSound::Scrape, Engine::AudioBus::Players, 0.0f);
		wind = Loop(RaceSound::Wind, Engine::AudioBus::Ambient, 0.0f);
		rain = race.GetTrack().GetTheme().Rain > 0.01f ? Loop(RaceSound::Rain, Engine::AudioBus::Ambient, 0.35f * race.GetTrack().GetTheme().Rain)
													   : Engine::VoiceHandle{};
		road = Loop(RaceSound::Road, Engine::AudioBus::Players, 0.0f);
		ambience = Loop(RaceSound::Ambience, Engine::AudioBus::Ambient, race.GetTrack().GetTheme().Night ? 0.1f : 0.14f);

		// The crowd in the stands at the start/finish line, heard as you blast past each lap.
		{
			Engine::PlayParams params;
			params.Bus = Engine::AudioBus::World;
			params.Volume = 0.55f;
			params.Loop = true;
			params.Position = race.GetTrack().Sample(0, 0.0f).Position;
			params.Attenuation.MinDistance = 12.0f;
			params.Attenuation.MaxDistance = 220.0f;
			params.Load = Engine::SoundLoad::Decoded;
			const std::u8string text = (folder / RaceSound::Crowd).u8string();
			startCrowd = audio->Play(std::string_view(reinterpret_cast<const char*>(text.data()), text.size()), params);
		}

		passCooldown.clear();
		rivals.clear();

		for (const RaceCar& car : race.Cars())
		{
			if (car.Index == race.PlayerIndex())
			{
				rivals.push_back({});
				continue;
			}

			Engine::PlayParams params;
			params.Bus = EngineBus(audio);
			params.Volume = 0.0f;
			params.Loop = true;
			params.Position = car.Position;
			params.Attenuation.MinDistance = 5.0f;
			params.Attenuation.MaxDistance = 140.0f;
			params.Attenuation.Doppler = 1.0f;
			params.Load = Engine::SoundLoad::Decoded;
			params.Pitch = 0.9f + 0.05f * static_cast<float>(car.Index % 4);
			const std::u8string text = (folder / RaceSound::EngineCpu).u8string();
			rivals.push_back(audio->Play(std::string_view(reinterpret_cast<const char*>(text.data()), text.size()), params));
		}

		// The space around everything: low pass (air), reverb and echo (tunnels). Master bus,
		// so the music is in it too.
		space = audio->CreateEffectChain();
		audio->SetBusEffects(Engine::AudioBus::Master, space);
		tunnelSmooth = 0.0f;
		airSmooth = 0.0f;
		slowSmooth = 0.0f;
		wasBoosting = false;
		boostOff = 10.0f;
	}

	void RaceAudio::Stop()
	{
		if (!audio)
		{
			return;
		}

		for (auto voice : { engineLow, engineHigh, boost, skid, scrape, wind, rain, road, ambience, startCrowd })
		{
			if (voice)
			{
				audio->Stop(voice, 0.4f);
			}
		}

		for (auto voice : rivals)
		{
			if (voice)
			{
				audio->Stop(voice, 0.4f);
			}
		}

		rivals.clear();
		later.clear();
		moving.clear();
		audio->SetBusEffects(Engine::AudioBus::Master, nullptr);
		space.reset();
		audio = nullptr;
	}

	void RaceAudio::Update(float dt, const RaceDirector& race, const glm::vec3& listener, float tunnel, float air, float slow)
	{
		ear = listener;

		if (!audio)
		{
			return;
		}

		const RaceCar& me = race.Player();
		const float k = 1.0f - std::exp(-dt * 6.0f);
		tunnelSmooth += (tunnel - tunnelSmooth) * k;
		airSmooth += (air - airSmooth) * (1.0f - std::exp(-dt * (air > airSmooth ? 12.0f : 6.0f)));
		slowSmooth += (slow - slowSmooth) * k;
		const float timeBend = 1.0f - 0.4f * slowSmooth;
		airShot += dt;
		// In a tunnel the car's own roar fills the tube.
		const float tube = 1.0f + 0.425f * tunnelSmooth;

		// Engine: two layers crossfaded by revs. Revs and load are eased so shifts, knocks and
		// bumps glide instead of stepping the pitch.
		const float rpm = std::clamp(me.EngineRpm, 0.0f, 1.0f);
		const float load = me.Wrecked ? 0.0f : (0.55f + 0.45f * std::max(me.Throttle, me.Boosting ? 1.0f : 0.0f));
		rpmSmooth += (rpm - rpmSmooth) * (1.0f - std::exp(-dt * 9.0f));
		loadSmooth += (load - loadSmooth) * (1.0f - std::exp(-dt * 5.0f));
		const float pitchBase = (me.Setup.CarType >= 0 ? GetCarType(me.Setup.CarType).EnginePitch : 1.0f);
		audio->SetPitch(engineLow, (0.62f + rpmSmooth * 1.5f) * pitchBase * timeBend);
		audio->SetPitch(engineHigh, (0.55f + rpmSmooth * 0.95f) * pitchBase * timeBend);
		// Engines sit under the music and the crashes (they were the loudest thing in the race).
		audio->SetVolume(engineLow, (1.0f - rpmSmooth * 0.6f) * loadSmooth * 0.2f * tube, 0.1f);
		audio->SetVolume(engineHigh, (0.15f + rpmSmooth * 0.85f) * loadSmooth * 0.17f * tube, 0.1f);

		// Boost: held through a short gap so a blip off and on is one roar, and the ignition
		// whoosh only when it lights after a real pause.
		const float offFor = boostOff;
		boostOff = me.Boosting ? 0.0f : boostOff + dt;
		const bool roaring = boostOff < 0.25f;
		audio->SetVolume(boost, roaring ? 0.32f : 0.0f, roaring ? 0.12f : 0.35f);
		audio->SetPitch(boost, (0.85f + 0.3f * std::clamp(me.Speed() / 80.0f, 0.0f, 1.0f)) * timeBend);

		if (me.Boosting && !wasBoosting && offFor > 0.6f)
		{
			Shot(RaceSound::BoostStart, 0.5f);
		}

		wasBoosting = me.Boosting;

		// Air: the whoosh as the wheels leave the lip, not only the thump on landing.
		if (!me.Wrecked && !me.Grounded && me.AirTime >= 0.12f && !airborne && airShot > 0.8f)
		{
			airborne = true;
			airShot = 0.0f;
			Shot(RaceSound::BoostStart, 0.55f, 1.3f);
		}
		else if (me.Grounded)
		{
			airborne = false;
		}
		const float slip = me.Grounded && !me.Wrecked ? std::clamp((std::abs(me.SlipAngle) - 0.12f) * 3.0f, 0.0f, 1.0f) * std::clamp(me.Speed() / 15.0f, 0.0f, 1.0f)
													 : 0.0f;
		audio->SetVolume(skid, std::max(slip, me.Drifting ? 0.7f : 0.0f) * 0.42f, 0.06f);
		audio->SetPitch(skid, (0.9f + 0.2f * std::clamp(me.Speed() / 50.0f, 0.0f, 1.0f)) * timeBend);
		scrapeSmooth += (me.Scrape - scrapeSmooth) * (1.0f - std::exp(-dt * (me.Scrape > scrapeSmooth ? 14.0f : 5.0f)));
		audio->SetVolume(scrape, scrapeSmooth * 0.45f, 0.08f);
		audio->SetVolume(wind, std::clamp(me.Speed() / 70.0f, 0.0f, 1.0f) * 0.32f + airSmooth * 0.25f, 0.1f);
		audio->SetPitch(wind, 0.8f + 0.5f * std::clamp(me.Speed() / 70.0f, 0.0f, 1.0f));

		// Tyre roar: rises and brightens with speed, gone in the air.
		{
			const float s = std::clamp(me.Speed() / 75.0f, 0.0f, 1.0f);
			audio->SetVolume(road, me.Grounded && !me.Wrecked ? (0.06f + 0.28f * s) * tube : 0.0f, 0.08f);
			audio->SetPitch(road, (0.6f + 0.9f * s) * timeBend);
		}

		// Cars flashing past: a whoosh off each one that goes by close and fast.
		{
			const Traffic& traffic = race.GetTraffic();
			const std::size_t want = race.Cars().size() + traffic.Cars().size();

			if (passCooldown.size() != want)
			{
				passCooldown.assign(want, 0.0f);
			}

			const auto pass = [&](std::size_t slot, const glm::vec3& position, const glm::vec3& velocity)
			{
				passCooldown[slot] = std::max(0.0f, passCooldown[slot] - dt);
				const glm::vec3 offset = position - me.Position;
				const glm::vec3 relative = velocity - me.Velocity;
				const float distance = glm::length(offset);

				if (passCooldown[slot] <= 0.0f && distance < 7.0f && glm::length(relative) > 14.0f && glm::dot(offset, relative) < 0.0f)
				{
					passCooldown[slot] = 1.2f;
					ShotAt(RaceSound::PassBy, position, std::clamp(glm::length(relative) / 40.0f, 0.3f, 0.8f), 0.9f + 0.003f * glm::length(relative));
				}
			};

			if (!me.Wrecked)
			{
				for (std::size_t i = 0; i < race.Cars().size(); ++i)
				{
					if (static_cast<int>(i) != race.PlayerIndex() && !race.Cars()[i].Wrecked)
					{
						pass(i, race.Cars()[i].Position, race.Cars()[i].Velocity);
					}
				}

				for (std::size_t i = 0; i < traffic.Cars().size(); ++i)
				{
					pass(race.Cars().size() + i, traffic.Cars()[i].Position, traffic.Cars()[i].Velocity);
				}
			}
		}

		// Rivals' engines out in the world.
		for (std::size_t i = 0; i < rivals.size() && i < race.Cars().size(); ++i)
		{
			const RaceCar& car = race.Cars()[i];

			if (!rivals[i])
			{
				continue;
			}

			audio->SetPosition(rivals[i], car.Position, car.Velocity);
			audio->SetVolume(rivals[i], car.Wrecked || !car.Body ? 0.0f : 0.24f, 0.2f);
			audio->SetPitch(rivals[i], (0.6f + 1.3f * std::clamp(car.EngineRpm, 0.0f, 1.0f)) * timeBend);
		}

		bangs = std::max(0.0f, bangs - dt * 1.4f);

		for (std::size_t i = 0; i < later.size();)
		{
			if ((later[i].In -= dt) > 0.0f)
			{
				++i;
				continue;
			}

			const Later sound = later[i];
			later.erase(later.begin() + static_cast<std::ptrdiff_t>(i));
			PlayAt(sound);
		}

		for (Moving& sound : moving)
		{
			sound.Left -= dt;
			sound.At += sound.Velocity * dt;
			audio->SetPosition(sound.Voice, sound.At, sound.Velocity);
		}

		std::erase_if(moving, [](const Moving& sound) { return sound.Left <= 0.0f; });

		// The space: tunnels echo; air time and slow motion muffle everything like a pressure drop.
		if (space)
		{
			const float muffle = std::max(airSmooth, slowSmooth * 0.8f);
			const float cutoff = 20000.0f * std::pow(600.0f / 20000.0f, std::clamp(muffle, 0.0f, 1.0f));
			std::array<Engine::AudioEffectSettings, 4> chain;
			chain[0].Effect = "lowpass";
			chain[0].Enabled = muffle > 0.01f;
			chain[0].Values = { cutoff, 0.9f };
			chain[1].Effect = "reverb";
			chain[1].Enabled = tunnelSmooth > 0.01f;
			// A concrete tube: big, bright and obvious (it was too subtle to notice).
			// Toned down 15% (it was overpowering).
			chain[1].Values = { 0.6f + 0.2125f * tunnelSmooth, 0.3f, 1.0f, 0.357f * tunnelSmooth };
			chain[2].Effect = "delay";
			chain[2].Enabled = tunnelSmooth > 0.01f;
			chain[2].Values = { 115.0f, 0.323f, 0.204f * tunnelSmooth, 1.0f, 5000.0f };
			// The last word on how loud anything gets.
			chain[3].Effect = "limiter";
			chain[3].Enabled = true;
			chain[3].Values = { 0.0f, -3.0f, 140.0f };
			space->Set(chain);
		}
	}

	void RaceAudio::Smashed(const glm::vec3& position, LooseKind kind, bool mine)
	{
		rng = rng * 1664525u + 1013904223u;
		const float pitch = 0.92f + 0.16f * static_cast<float>((rng >> 16) & 255u) / 255.0f;
		BreakKind what = BreakKind::Planks;

		switch (kind)
		{
		case LooseKind::Board:
			what = BreakKind::Billboard;
			break;
		case LooseKind::HotDogCart:
		case LooseKind::ToolCart:
			what = BreakKind::Cart;
			break;
		case LooseKind::Barrels:
			what = BreakKind::Drums;
			break;
		case LooseKind::Boxes:
			what = BreakKind::Boxes;
			break;
		case LooseKind::Hay:
			what = BreakKind::Straw;
			break;
		case LooseKind::Cafe:
			what = BreakKind::Cafe;
			break;
		default:
			break;
		}

		// Never the same take twice running.
		breakTake = (breakTake + 1 + static_cast<int>((rng >> 8) & 1u)) % BreakTakes;
		const char* sound = RaceSound::Breaks[static_cast<std::size_t>(what)][breakTake];

		// Where it stood: it is left behind there as the car drives on. The bigger, the further it carries.
		ShotAt(sound, position, mine ? (kind == LooseKind::Board ? 1.0f : 0.85f) : 0.7f, pitch, kind == LooseKind::Board ? 16.0f : 11.0f);
	}

	void RaceAudio::Show(const SceneryBurst& burst)
	{
		rng = rng * 1664525u + 1013904223u;
		const float pitch = 0.88f + 0.24f * static_cast<float>((rng >> 16) & 255u) / 255.0f;

		switch (burst.Kind)
		{
		case SceneryBurst::Splash:
			ShotAt(RaceSound::Splash, burst.Position, std::min(0.4f + 0.2f * burst.Size, 1.0f), pitch * (burst.Size > 2.0f ? 0.8f : 1.05f));
			break;
		case SceneryBurst::Fire:
			ShotAt(RaceSound::BoostStart, burst.Position, 0.7f, pitch * 0.7f);
			break;
		case SceneryBurst::Blast:
			ShotAt(RaceSound::Crash2, burst.Position, 0.85f, pitch * 0.75f, 16.0f);
			break;
		case SceneryBurst::Sparks:
			ShotAt(RaceSound::Hit, burst.Position, 0.3f, pitch * 1.5f);
			break;
		case SceneryBurst::Firework:
			ShotAt(RaceSound::Firework, burst.Position, 0.75f, pitch, 26.0f);
			break;
		case SceneryBurst::Roar:
			ShotAt(RaceSound::Roar, burst.Position, 0.95f * burst.Size, pitch, 30.0f);
			break;
		case SceneryBurst::Rumble:
			ShotAt(RaceSound::Rumble, burst.Position, 1.0f * burst.Size, 1.0f, 45.0f);
			break;
		case SceneryBurst::Horn:
			ShotAt(RaceSound::TrainHorn, burst.Position, 1.0f, 1.0f, 20.0f);
			break;
		case SceneryBurst::Jet:
			ShotAt(RaceSound::Jet, burst.Position, 1.0f * burst.Size, 1.0f, 38.0f, burst.Velocity);
			break;
		default:
			break;
		}
	}

	void RaceAudio::OnEvent(const RaceEvent& event, const RaceDirector& race)
	{
		if (!audio)
		{
			return;
		}

		const int me = race.PlayerIndex();
		const bool mine = event.Car == me;
		const bool onMe = event.Other == me;
		rng = rng * 1664525u + 1013904223u;
		const int pick = static_cast<int>((rng >> 16) % 3u);
		const char* crashes[] = { RaceSound::Crash1, RaceSound::Crash2, RaceSound::Crash3 };

		switch (event.Kind)
		{
		case RaceEventKind::Countdown:
			Shot(RaceSound::Beep, 0.7f);
			break;
		case RaceEventKind::Go:
			Shot(RaceSound::Go, 0.8f);
			break;
		case RaceEventKind::Takedown:
			if (mine)
			{
				Shot(RaceSound::Takedown, Bang(0.95f));
			}
			else if (onMe)
			{
				ShotAt(crashes[pick], event.Position, Bang(1.0f), 1.0f, 14.0f);
			}
			else
			{
				ShotAt(crashes[pick], event.Position, Bang(0.9f), 1.0f, 12.0f);
			}

			break;
		case RaceEventKind::Revenge:
			if (mine)
			{
				Shot(RaceSound::Revenge, 0.9f);
			}

			break;
		case RaceEventKind::CrashBreaker:
			// A deep boom: two crashes pitched down under the takedown sting.
			ShotAt(crashes[pick], event.Position, Bang(0.9f), 0.72f, 22.0f);
			ShotAt(crashes[(pick + 1) % std::size(crashes)], event.Position, Bang(0.8f), 1.0f, 16.0f);
			break;
		case RaceEventKind::Wrecked:
			if (mine)
			{
				if (event.Cause != WreckCause::Takedown)
				{
					ShotAt(crashes[pick], event.Position, Bang(1.0f), 1.0f, 14.0f);
				}

				Shot(RaceSound::SlowIn, 0.7f);
				ShotAt(RaceSound::Glass, event.Position, 0.6f, 1.0f, 10.0f);
			}
			else if (event.Cause != WreckCause::Takedown)
			{
				ShotAt(crashes[pick], event.Position, Bang(0.8f), 1.0f, 12.0f);
			}

			break;
		case RaceEventKind::TrafficCheck:
			if (mine)
			{
				ShotAt(RaceSound::Hit, event.Position, 0.9f, 0.95f, 11.0f);
			}
			else
			{
				ShotAt(RaceSound::Hit, event.Position, 0.7f);
			}

			break;
		case RaceEventKind::NearMiss:
			Shot(RaceSound::NearMiss, 0.6f);

			if (event.Value > 0.5f)
			{
				ShotAt(RaceSound::Horn, event.Position, 0.7f);
			}

			break;
		case RaceEventKind::Impact:
			if (event.Value > 0.6f)
			{
				ShotAt(RaceSound::Hit, event.Position, 0.5f + 0.5f * event.Value);
			}
			else
			{
				ShotAt(RaceSound::Thud, event.Position, 0.4f + 0.6f * event.Value);
			}

			break;
		case RaceEventKind::Air:
			Shot(RaceSound::Landing, 0.8f);
			break;
		case RaceEventKind::Lap:
			if (mine)
			{
				Shot(RaceSound::Lap, 0.6f);
			}

			break;
		case RaceEventKind::FinalLap:
			Shot(RaceSound::Lap, 0.7f, 1.12f);
			break;
		case RaceEventKind::Eliminated:
			Shot(RaceSound::Eliminated, mine ? 0.9f : 0.5f);
			break;
		case RaceEventKind::Finished:
			if (mine)
			{
				Shot(RaceSound::Go, 0.8f, 0.75f);
				Shot(RaceSound::Cheer, 0.6f);
			}

			break;
		case RaceEventKind::BoostChain:
			if (mine)
			{
				Shot(RaceSound::BoostFull, 0.7f, 1.25f);
			}

			break;
		case RaceEventKind::BoostFull:
			Shot(RaceSound::BoostFull, 0.45f);
			break;
		case RaceEventKind::Shunt:
			if (mine || onMe)
			{
				ShotAt(RaceSound::Thud, event.Position, 0.8f, 1.0f, 10.0f);
			}

			break;
		case RaceEventKind::TargetReached:
			Shot(RaceSound::BoostFull, 0.8f, 0.8f);
			Shot(RaceSound::Cheer, 0.6f);
			break;
		case RaceEventKind::Totalled:
			Shot(RaceSound::Eliminated, 0.9f);
			break;
		default:
			break;
		}
	}

} // namespace Game::Racing
