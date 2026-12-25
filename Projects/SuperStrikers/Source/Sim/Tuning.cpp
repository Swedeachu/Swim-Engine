#include "Sim/Tuning.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iterator>

namespace SuperStrikers
{

	namespace
	{

		using S = Slider;
		using G = SliderGroup;

		constexpr std::array<SliderInfo, SliderCount> Sliders = { {
			{ S::GameSpeed, G::Match, "game_speed", "Game speed", "How fast everything happens. 100 is brisk street football; 70 is a chess match; 140 is a pinball table.", 40, 180, 100, 5, false },
			{ S::Difficulty, G::Match, "difficulty", "AI difficulty", "How quickly and how well the other side thinks. 25 kickabout, 50 fair, 75 hard, 100 merciless.", 0, 100, 50, 5, false },
			{ S::PlayerScale, G::Match, "player_scale", "Player size", "Bigger players on the same pitch. For the look of it only.", 60, 200, 100, 5, false },

			{ S::SprintSpeed, G::Running, "sprint", "Sprint speed", "Top speed with the sprint held.", 40, 220, 100, 5, true },
			{ S::Acceleration, G::Running, "acceleration", "Acceleration", "How soon that speed is reached.", 40, 250, 100, 5, true },
			{ S::Agility, G::Running, "agility", "Agility", "How tightly players turn.", 40, 250, 100, 5, true },
			{ S::StaminaDrain, G::Running, "stamina", "Tiring", "How fast sprinting wears them out. 0: never.", 0, 300, 100, 10, true },
			{ S::Strength, G::Bodies, "strength", "Strength", "Who wins when two shoulders meet.", 20, 300, 100, 10, true },
			{ S::Balance, G::Bodies, "balance", "Balance", "How much of a knock players take before they stumble.", 20, 400, 100, 10, true },

			{ S::ShotPower, G::Shooting, "shot_power", "Shot power", "How hard the ball leaves the boot.", 40, 220, 100, 5, true },
			{ S::ShotError, G::Shooting, "shot_error", "Shot error", "How far shots stray from where they were meant. 0: never.", 0, 300, 100, 10, true },
			{ S::Chance, G::Shooting, "chance", "Chance", "How much luck there is in how cleanly a ball is met. 0: it goes exactly as well as it was struck.", 0, 300, 100, 10, true },
			{ S::PassSpeed, G::Passing, "pass_speed", "Pass speed", "How crisply passes are hit.", 50, 200, 100, 5, true },
			{ S::PassError, G::Passing, "pass_error", "Pass error", "How far passes stray. 0: always to feet.", 0, 300, 100, 10, true },
			{ S::TouchError, G::Dribbling, "touch_error", "First touch error", "How far a ball gets away when it is brought down.", 0, 300, 100, 10, true },
			{ S::TouchLength, G::Dribbling, "touch_length", "Length of touch", "How far the ball is knocked ahead on the run. Low: glued to the toes. High: quick, and there to be stolen.", 40, 200, 100, 10, true },
			{ S::LooseHelp, G::Dribbling, "loose_help", "Help to loose balls", "How much a run is bent towards a ball that is nobody's. 0: only your thumb.", 0, 150, 100, 10, true },
			{ S::AimHelp, G::Passing, "aim_help", "Aiming help", "How surely a pass or a shot goes where your stick points, and how well a pass is weighted for whoever is there. 0: only your thumb and the player's feet.", 0, 150, 100, 10, true },
			{ S::Curve, G::Shooting, "curve", "Curl", "How much bend players put on it.", 0, 300, 100, 10, true },
			{ S::ChargeTime, G::Shooting, "charge_time", "Charge time", "How long a full-power shot takes to wind up.", 30, 250, 100, 10, true },

			{ S::TackleReach, G::Tackling, "tackle_reach", "Tackle reach", "How far a leg stretches.", 50, 200, 100, 5, true },
			{ S::TackleSuccess, G::Tackling, "tackle_success", "Tackle success", "How often a tackle that gets there comes away with the ball.", 20, 250, 100, 10, true },
			{ S::KeeperSkill, G::Keepers, "keeper_skill", "Keeper ability", "Reactions and hands.", 0, 220, 100, 5, true },
			{ S::KeeperReach, G::Keepers, "keeper_reach", "Keeper reach", "How much of the goal a dive covers.", 50, 180, 100, 5, true },
			{ S::KeeperRoam, G::Keepers, "keeper_roam", "Keeper roaming", "How far off the line the keeper wanders and how gladly he goes up for a late corner. 0: glued to it.", 0, 300, 100, 10, true },

			{ S::Reactions, G::Mind, "reactions", "Reactions", "How soon the AI sees what has changed.", 20, 300, 100, 10, true },
			{ S::Decisions, G::Mind, "decisions", "Decisions", "How often it picks the best thing to do and not merely a good one.", 0, 200, 100, 10, true },
			{ S::Pressing, G::Tactics, "pressing", "Pressing", "How many hunt the ball, and how high up.", 0, 250, 100, 10, true },
			{ S::Marking, G::Tactics, "marking", "Marking", "How tightly the others are watched.", 0, 250, 100, 10, true },
			{ S::RunFrequency, G::Tactics, "runs", "Runs", "How often teammates break for the space behind.", 0, 300, 100, 10, true },
			{ S::LineHeight, G::Tactics, "line", "Defensive line", "How far up the last defender stands.", 0, 200, 100, 10, true },
			{ S::TeamWidth, G::Tactics, "width", "Width", "How far a side spreads with the ball.", 30, 200, 100, 10, true },
			{ S::Tempo, G::Tactics, "tempo", "Tempo", "How quickly the ball is moved on.", 20, 250, 100, 10, true },
			{ S::SkillUse, G::Mind, "skill_use", "Skill moves", "How often the AI shows off.", 0, 300, 100, 10, true },
			{ S::Aggression, G::Mind, "aggression", "Aggression", "How often the AI goes in hard. At the top end the ball is a side issue.", 0, 300, 100, 10, true },
			{ S::LongShots, G::Mind, "long_shots", "Long shots", "How gladly the AI tries from distance.", 0, 300, 100, 10, true },
			{ S::ShotAppetite, G::Mind, "shot_appetite", "Shot appetite", "How good a chance has to be before the AI takes it. Higher: they shoot sooner.", 20, 300, 100, 10, true },

			{ S::Gravity, G::Flight, "gravity", "Gravity", "On the ball. 50 is the moon with floodlights.", 20, 200, 100, 5, false },
			{ S::Bounce, G::Ground, "bounce", "Bounce", "How much comes back up.", 0, 150, 100, 5, false },
			{ S::AirDrag, G::Flight, "drag", "Air drag", "How soon long balls run out of breath.", 0, 300, 100, 10, false },
			{ S::Grip, G::Ground, "grip", "Pitch drag", "How soon a rolling ball stops.", 10, 300, 100, 10, false },
			{ S::Swerve, G::Flight, "swerve", "Swerve", "How much spin bends the flight.", 0, 400, 100, 10, false },
			{ S::BallSize, G::Flight, "ball_size", "Ball size", "From a tennis ball to a beach ball.", 50, 300, 100, 10, false },
			{ S::WallBounce, G::Ground, "wall_bounce", "Wall bounce", "How lively the boards are.", 20, 150, 100, 5, false },

			{ S::HitForce, G::Bodies, "hit_force", "Hit force", "How far people fly.", 0, 400, 100, 10, false },
			{ S::DownTime, G::Bodies, "down_time", "Time on the floor", "How long before they are up again.", 20, 300, 100, 10, false },
			{ S::WallPain, G::Bodies, "wall_pain", "Boards hurt", "What being driven into the boards adds.", 0, 300, 100, 10, false },

			{ S::HypeGain, G::Supers, "hype", "Hype", "How fast the super meter fills.", 0, 400, 100, 10, false },
			{ S::AbilityRecharge, G::Powers, "ability", "Captain's recharge", "How fast a captain's own move comes back.", 0, 400, 100, 10, false },
			{ S::PowerRate, G::Powers, "power_rate", "Power-up rate", "How readily power-ups are earned.", 0, 400, 100, 10, false },
			{ S::PowerStrength, G::Powers, "power_strength", "Power-up strength", "How long and how hard they work.", 20, 300, 100, 10, false },
			{ S::SuperWindow, G::Supers, "super_window", "Super strike timing", "How wide the sweet spot is.", 30, 250, 100, 10, false },
			{ S::SuperPower, G::Supers, "super_power", "Super strike power", "How hard it is to stop.", 30, 250, 100, 10, false },
			{ S::HeatGain, G::Supers, "heat", "Ball charge", "How much each good pass heats the ball.", 0, 300, 100, 10, false },

			{ S::RefStrictness, G::Referee, "ref_strict", "Strictness", "How little it takes for the whistle.", 0, 250, 100, 10, false },
			{ S::RefEyesight, G::Referee, "ref_eyes", "Eyesight", "How much the referee sees. Some get away with it.", 0, 100, 85, 5, false },
			{ S::CardHaste, G::Referee, "ref_cards", "Quick to the pocket", "How little it takes for a card.", 0, 300, 100, 10, false },
			{ S::SinBinTime, G::Referee, "sin_bin", "Sin bin", "How long a blue card costs.", 20, 300, 100, 10, false },

			{ S::WindForce, G::Weather, "wind_force", "Wind on the ball", "How far the wind carries it.", 0, 400, 100, 10, false },
			{ S::WetPitch, G::Weather, "wet", "Wet pitch", "How much rain and snow change the ground: skidding ball, longer slides, heavier legs.", 0, 300, 100, 10, false },

			{ S::CameraZoom, G::Camera, "cam_zoom", "Camera zoom", "Nearer or farther.", 50, 180, 100, 5, false },
			{ S::CameraHeight, G::Camera, "cam_height", "Camera height", "From the dugout to the gantry.", 40, 200, 100, 5, false },
			{ S::CameraSwing, G::Camera, "cam_swing", "Camera swing", "How far it turns to follow the ball towards the goals. 0: square on.", 0, 200, 100, 10, false },
			{ S::HitStop, G::Camera, "hit_stop", "Impact freeze", "The held breath when something big connects.", 0, 200, 100, 10, false },
		} };

		constexpr const char* GroupNames[] = { "MATCH", "RUNNING", "BODIES", "DRIBBLING", "SHOOTING", "PASSING", "TACKLING", "KEEPERS", "TACTICS", "AI PLAYERS", "BALL IN THE AIR", "BALL ON THE PITCH", "SUPER STRIKES", "CAPTAINS AND POWER-UPS", "REFEREE", "WEATHER", "PICTURE" };
		constexpr const char* GroupTexts[] = {
			"Speed, difficulty, size: what changes everything at once.",
			"How fast players are, how they turn and when they tire.",
			"Shoulders, balance, falls and what a big hit does.",
			"The ball at the feet: touches, first touches, help to reach a loose one.",
			"Power, bend, how clean the strike is and how long it is held.",
			"How hard passes are hit and how true they run.",
			"How far a leg stretches and what it wins.",
			"Hands, reach and how far off the line they dare.",
			"How a side stands, presses, runs and moves the ball on.",
			"How the computer thinks: quick or slow, careful or wild.",
			"Gravity, drag, swerve and the size of the ball.",
			"How it bounces and rolls, and what the boards give back.",
			"The meter, its timing, its power, and the ball that heats up.",
			"How soon a captain's move comes back, how often and how hard power-ups work.",
			"What is whistled, what is seen and what it costs.",
			"What wind and rain do to the ball and the ground.",
			"The camera, and the held breath when something connects.",
		};
		static_assert(std::size(GroupNames) == static_cast<std::size_t>(SliderGroup::Count) && std::size(GroupTexts) == std::size(GroupNames));

		constexpr bool InOrder()
		{
			for (int i = 0; i < SliderCount; ++i)
			{
				if (static_cast<int>(Sliders[static_cast<std::size_t>(i)].Which) != i)
				{
					return false;
				}
			}

			return true;
		}

		static_assert(InOrder(), "The table follows the enum.");

	} // namespace

	const SliderInfo& GetSlider(Slider slider) { return Sliders[static_cast<std::size_t>(slider)]; }

	std::span<const SliderInfo> AllSliders() { return Sliders; }

	const char* GroupName(SliderGroup group) { return GroupNames[static_cast<std::size_t>(group)]; }

	const char* GroupText(SliderGroup group) { return GroupTexts[static_cast<std::size_t>(group)]; }

	Tuning::Tuning()
	{
		for (const SliderInfo& info : Sliders)
		{
			Values[static_cast<std::size_t>(info.Which)] = { info.Usual, info.Usual };
		}
	}

	void Tuning::Set(Slider slider, float value, int side)
	{
		const SliderInfo& info = GetSlider(slider);

		if (!std::isfinite(value))
		{
			return;
		}

		value = std::clamp(value, info.Low, info.High);
		auto& pair = Values[static_cast<std::size_t>(slider)];

		if (side < 0 || !info.PerSide)
		{
			pair = { value, value };
		}
		else
		{
			pair[static_cast<std::size_t>(side & 1)] = value;
		}
	}

	void Tuning::Reset(Slider slider) { Set(slider, GetSlider(slider).Usual); }

	std::string SaveTuning(const Tuning& tuning)
	{
		std::string text;

		for (const SliderInfo& info : Sliders)
		{
			const float a = tuning.Get(info.Which, 0);
			const float b = tuning.Get(info.Which, 1);

			if (a == info.Usual && b == info.Usual)
			{
				continue;
			}

			char part[96];

			if (a == b)
			{
				std::snprintf(part, sizeof(part), "%s=%g", info.Key, static_cast<double>(a));
			}
			else
			{
				std::snprintf(part, sizeof(part), "%s=%g/%g", info.Key, static_cast<double>(a), static_cast<double>(b));
			}

			text += (text.empty() ? "" : " ") + std::string(part);
		}

		return text;
	}

	void LoadTuning(Tuning& tuning, std::string_view text)
	{
		while (!text.empty())
		{
			const std::size_t end = text.find(' ');
			const std::string_view part = text.substr(0, end);
			text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
			const std::size_t equals = part.find('=');

			if (equals == std::string_view::npos)
			{
				continue;
			}

			for (const SliderInfo& info : Sliders)
			{
				if (part.substr(0, equals) == info.Key)
				{
					const std::string value(part.substr(equals + 1));
					char* rest = nullptr;
					const float a = std::strtof(value.c_str(), &rest);

					if (rest == value.c_str())
					{
						break;
					}

					tuning.Set(info.Which, a);

					if (*rest == '/')
					{
						const char* second = rest + 1;
						char* last = nullptr;
						const float b = std::strtof(second, &last);

						if (last != second)
						{
							tuning.Set(info.Which, b, 1);
						}
					}

					break;
				}
			}
		}
	}

} // namespace SuperStrikers
