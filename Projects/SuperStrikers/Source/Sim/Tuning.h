#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

// Every number of a match a player may turn, live, in the middle of it. The simulation reads them
// each tick and never keeps one.
namespace SuperStrikers
{

	enum class Slider : std::uint8_t
	{
		// The match.
		GameSpeed,
		Difficulty,
		PlayerScale, // Seen, not felt.

		// Movement (each side its own).
		SprintSpeed,
		Acceleration,
		Agility,
		StaminaDrain,
		Strength,
		Balance,

		// The ball at the feet (each side).
		ShotPower,
		ShotError,
		Chance,
		PassSpeed,
		PassError,
		TouchError,
		TouchLength,
		LooseHelp,
		AimHelp,
		Curve,
		ChargeTime,

		// Defending and the keeper (each side).
		TackleReach,
		TackleSuccess,
		KeeperSkill,
		KeeperReach,
		KeeperRoam,

		// How a side thinks (each side).
		Reactions,
		Decisions,
		Pressing,
		Marking,
		RunFrequency,
		LineHeight,
		TeamWidth,
		Tempo,
		SkillUse,
		Aggression,
		LongShots,
		ShotAppetite, // How good a chance has to be.

		// The ball.
		Gravity,
		Bounce,
		AirDrag,
		Grip,
		Swerve,
		BallSize,
		WallBounce,

		// Contact.
		HitForce,
		DownTime,
		WallPain,

		// The show.
		HypeGain,
		AbilityRecharge,
		PowerRate,
		PowerStrength,
		SuperWindow,
		SuperPower,
		HeatGain,

		// The referee.
		RefStrictness,
		RefEyesight,
		CardHaste,
		SinBinTime,

		// The weather's hand in it.
		WindForce,
		WetPitch,

		// The picture.
		CameraZoom,
		CameraHeight,
		CameraSwing,
		HitStop,

		Count
	};

	inline constexpr int SliderCount = static_cast<int>(Slider::Count);

	enum class SliderGroup : std::uint8_t
	{
		Match,
		Running,
		Bodies,
		Dribbling,
		Shooting,
		Passing,
		Tackling,
		Keepers,
		Tactics,
		Mind,
		Flight,
		Ground,
		Supers,
		Powers,
		Referee,
		Weather,
		Camera,
		Count
	};

	struct SliderInfo
	{
		Slider Which;
		SliderGroup Group;
		const char* Key;	// In save files.
		const char* Label;
		const char* Detail;
		float Low;
		float High;
		float Usual;
		float Step;
		bool PerSide; // Its own value for each team.
	};

	const SliderInfo& GetSlider(Slider slider);
	std::span<const SliderInfo> AllSliders();
	const char* GroupName(SliderGroup group);
	const char* GroupText(SliderGroup group); // What is in it.

	// All of them are percentages of the usual (100), but for the few whose range says otherwise.
	struct Tuning
	{
		std::array<std::array<float, 2>, SliderCount> Values{};

		Tuning();

		float Get(Slider slider, int side = 0) const { return Values[static_cast<std::size_t>(slider)][static_cast<std::size_t>(side & 1)]; }

		// As a multiplier: 1 is the usual.
		float Of(Slider slider, int side = 0) const { return Get(slider, side) * 0.01f; }

		// Clamped to its range. side -1: both.
		void Set(Slider slider, float value, int side = -1);

		void Reset(Slider slider);

		bool operator==(const Tuning&) const = default;
	};

	// "key=value" or "key=home/away", separated by spaces: only what is not as usual.
	std::string SaveTuning(const Tuning& tuning);
	void LoadTuning(Tuning& tuning, std::string_view text);

} // namespace SuperStrikers
