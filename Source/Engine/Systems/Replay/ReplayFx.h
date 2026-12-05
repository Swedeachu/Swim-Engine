#pragma once

#include "Engine/Systems/Replay/ReplayProject.h"
#include "Engine/Systems/Tooling/Json.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Swim::Replay
{

	// Smooth seeded gradient noise in -1..1 (about); the same for the same x and seed.
	float GradientNoise(double x, std::uint32_t seed);

	// Octaves of GradientNoise (each twice the frequency at half the amplitude), kept in -1..1.
	float LayeredNoise(double x, std::uint32_t seed, int octaves);

	enum class FxKind : std::uint8_t
	{
		Shockwave, // A refraction ring that grows and fades.
		Sparks,	   // Additive streaks thrown from the point.
		Impact,	   // Flash, chromatic pop, field-of-view punch and camera shake.
	};

	// Which time an effect's age runs on.
	enum class FxClock : std::uint8_t
	{
		Scene, // The item's recording time (follows its time remap: slow motion slows it).
		Edit,  // Sequence seconds.
	};

	const char* ToString(FxKind kind);

	bool ParseFxKind(std::string_view text, FxKind& kind);

	const char* ToString(FxClock clock);

	bool ParseFxClock(std::string_view text, FxClock& clock);

	// A screen-space effect placed on the sequence at an edit time. It lives Duration seconds
	// on its clock, at a world position (projected through the frame's camera) or a screen
	// position; with neither it sits at the frame centre. Everything it does follows from
	// its fields and its age, so a frame is the same however it was reached.
	struct FxEvent
	{
		std::uint32_t Id = 0; // Unique within the sequence (fx.* tools address it).
		FxKind Kind = FxKind::Impact;
		double Time = 0.0; // Sequence seconds.
		FxClock Clock = FxClock::Scene;
		std::optional<Vec3> World;
		std::optional<Vec2> Screen; // Normalized frame point, (0, 0) top left.
		float Strength = 1.0f;		// Scales everything it does.
		double Duration = 0.6;		// Seconds on its clock.
		std::uint32_t Seed = 1;

		// Shockwave: ring radius and width in frame heights, strength falls by (1 - age)^Falloff.
		float Radius = 0.25f;
		float Thickness = 0.06f;
		float Falloff = 2.0f;

		// Sparks (see the renderer's ScreenSparkBurst); each spark lives up to Duration.
		std::uint32_t Count = 24;
		float Speed = 0.9f;
		float Gravity = 1.2f;
		float Direction = 90.0f;
		float Spread = 360.0f;
		float Width = 2.0f;
		Vec3 ColorStart{ 1.0f, 0.9f, 0.6f };
		Vec3 ColorEnd{ 1.0f, 0.35f, 0.05f };

		// Impact.
		float Flash = 0.5f; // 0..1 at the hit, falling fast.
		Vec3 FlashColor{ 1.0f, 1.0f, 1.0f };
		float Chromatic = 0.015f;	  // Peak chromatic aberration (fraction of the width).
		float FovPunch = -4.0f;		  // Degrees at the hit (below 0 narrows), springing back.
		float FovFrequency = 4.0f;	  // Spring frequency in Hz.
		float Shake = 0.6f;			  // Rotation amplitude in degrees (damped noise).
		float ShakePosition = 0.02f;  // Position amplitude in metres.
		float ShakeFrequency = 14.0f; // Noise frequency in Hz.

		bool operator==(const FxEvent&) const = default;
	};

	Tooling::Json ToJson(const FxEvent& fx);

	FxEvent FxEventFromJson(const Tooling::Json& json); // Throws std::runtime_error.

	// Defaults for a kind at strength 1 (Id, Time, position and seed left to the caller).
	FxEvent FxDefaults(FxKind kind);

	// The events a named preset places (impact_small, impact_big, kill); empty when unknown.
	std::vector<FxEvent> FxPreset(std::string_view name);

	// The strength FX placed on every beat or hit get by default (fx.on_hits intensity): a preset's
	// full strength suits one hit, not a run of them.
	inline constexpr double DefaultBeatFxIntensity = 0.3;

	const std::vector<std::string>& FxPresetNames();

	struct FxShockwave
	{
		std::uint32_t Id = 0;
		std::optional<Vec3> World;
		std::optional<Vec2> Screen;
		float Radius = 0.0f;
		float Thickness = 0.0f;
		float Strength = 0.0f;

		bool operator==(const FxShockwave&) const = default;
	};

	struct FxSparks
	{
		std::uint32_t Id = 0;
		std::optional<Vec3> World;
		std::optional<Vec2> Screen;
		float Age = 0.0f;
		float Lifetime = 0.0f;
		std::uint32_t Count = 0;
		float Speed = 0.0f;
		float Gravity = 0.0f;
		float Direction = 0.0f;
		float Spread = 0.0f;
		float Width = 0.0f;
		Vec3 ColorStart{ 0.0f, 0.0f, 0.0f };
		Vec3 ColorEnd{ 0.0f, 0.0f, 0.0f };
		float Strength = 0.0f;
		std::uint32_t Seed = 1;

		bool operator==(const FxSparks&) const = default;
	};

	// The live effects at one sequence time. Screen parts go to the renderer
	// (Engine::ApplySequenceFx); the camera parts go on the replay camera (ApplyCameraFx).
	struct FxState
	{
		std::vector<FxShockwave> Shockwaves;
		std::vector<FxSparks> Sparks;
		float Flash = 0.0f;
		Vec3 FlashColor{ 1.0f, 1.0f, 1.0f };
		float Chromatic = 0.0f;
		float FovDelta = 0.0f;					// Degrees added to the field of view.
		Vec3 ShakeRotation{ 0.0f, 0.0f, 0.0f }; // Degrees pitch, yaw, roll in camera space.
		Vec3 ShakePosition{ 0.0f, 0.0f, 0.0f }; // Metres in camera space.

		bool Active() const;

		bool operator==(const FxState&) const = default;
	};

	// Scene-clock age of an effect spawned at sequence time spawn, at sequence time now
	// (nullopt: unknown, the edit age is used).
	using FxSceneAge = std::function<std::optional<double>(double spawn, double now)>;

	// The effects live at sequence time now.
	FxState EvaluateFx(const std::vector<FxEvent>& events, double now, const FxSceneAge& sceneAge = {});

	// The scene-clock age through an item's project: its timeline time runs from span.In at
	// span.Start, then the project's time remap gives recording seconds.
	double SceneAge(const ReplayProject& project, double spanStart, double spanIn, double spawn, double now);

	// Adds the camera parts (shake, field-of-view punch) to a replay camera pose.
	void ApplyCameraFx(const FxState& fx, CameraPose& pose);

	Tooling::Json ToJson(const FxState& fx);

} // namespace Swim::Replay
