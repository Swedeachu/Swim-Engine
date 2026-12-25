#pragma once

#include "Engine/Systems/Reflection/TypeRegistry.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// What the prefab of a ground says beside its models and lights (Assets/Prefabs/Grounds, made by
// Tools/Bake/Grounds.cpp): where people stand, what moves, smokes and flickers. Stadium brings
// it to life; the entities are ordinary ones that a person can move about in the editor.
namespace SuperStrikers
{

	// Each ground is baked for three pitches. A match takes the nearest and moves its parts out or in.
	enum class GroundSize : std::uint8_t
	{
		Small,
		Medium,
		Large,
		Count,
	};

	// MeshRenderer::LodBias of whatever draws a shadow. The shadow maps pick a mesh's detail by its
	// distance alone, and would leave out all that is narrower: masts, rails, the posts of a fence.
	inline constexpr float WholeShadow = -12.0f;

	// Which side of the pitch a part stands on: -1, 0 or 1 along x and z. What stands beside the
	// pitch is stretched along it when the pitch is another size, what stands past a corner only moves.
	struct GroundPiece
	{
		int X = 0;
		int Z = 0;
		bool Caged = false; // Only there when the pitch has walls.
	};

	// On the root of a ground: the pitch it was built round, half its length and half its width.
	struct GroundFrame
	{
		float HalfLength = 22.0f;
		float HalfWidth = 13.0f;
	};

	// Beside a Light.
	struct GroundLamp
	{
		float Flicker = 0.0f; // 0..1; 1: an arc that is struck and goes out.
		bool Screen = false;  // The glow of a screen: it goes with the picture.
		bool NightOnly = false;
		int Club = -1; // In a club's colour: 0 home, 1 away.
		bool Caged = false; // As GroundPiece::Caged.
	};

	enum class GroundMotion : std::uint8_t
	{
		CraneJib,
		CraneCable,
		CraneHook, // The magnet, and what hangs on it.
		Press,
		Container,
		MoltenSteel,
		Ladle,
		Melt,
		Hanging,
		Sweeper,
		Helicopter,
		Rotor,
		Searchlight,
		Traffic,
		CornerFlag,
		Count,
	};

	// What moves about where it was put.
	struct GroundMover
	{
		GroundMotion Motion = GroundMotion::Hanging;
		float Phase = 0.0f;
		float Reach = 0.0f; // Metres.
		float Speed = 1.0f;
	};

	struct GroundPose
	{
		glm::vec3 At{ 0.0f };
		glm::quat Turn{ 1.0f, 0.0f, 0.0f, 0.0f };
		glm::vec3 Scale{ 1.0f };
	};

	// What the machines know of the match.
	struct GroundMoment
	{
		float Time = 0.0f;
		float Excitement = 0.0f;
		glm::vec3 Ball{ 0.0f };
	};

	// Where something that was put at `rest` is by now.
	GroundPose MovePart(const GroundMover& mover, const GroundPose& rest, const GroundMoment& now);

	enum class GroundFumeKind : std::uint8_t
	{
		Sparks,
		Shower,
		Smoke,
		Steam,
		Flames,
		Embers,
		Flare,
		Confetti,
	};

	struct GroundFume
	{
		GroundFumeKind Kind = GroundFumeKind::Smoke;
		glm::vec3 Direction{ 0.0f, 1.0f, 0.0f };
		float Scale = 1.0f;
		glm::vec3 Color{ 1.0f };
		float Every = 0.0f; // Seconds between bursts; 0: all the time.
		int Side = -1;		// Only while this side celebrates, in its colours.

		bool operator==(const GroundFume&) const = default;
	};

	// People, from half of Length to the left of the entity to as far on its right, looking along +Z.
	struct GroundRow
	{
		float Length = 8.0f;
		float Fill = 1.0f;
		int Side = -1; // 0 home, 1 away, -1 by where along the pitch they stand.
	};

	// Somebody who waves a flag: home's on the left half, away's on the right.
	struct GroundFlag
	{
		float Phase = 0.0f;
	};

	// Where a screen hangs, so that nothing is filmed for one that is out of the picture.
	struct GroundScreen
	{
		int View = 0;
		float Radius = 5.0f;
	};

	std::string_view GetGroundFolder(int stadium); // "Crusher".

	std::string_view GetSizeName(GroundSize size); // "Medium".

	// The Rooftop is a basketball court under its goals; the Colosseum has cloths hung from its roof.
	bool HasCourt(int stadium);
	bool HasBanners(int stadium);

	// What is written on the floor, as names of models and materials: the home side's letters, and to
	// their left and right what the ground is called.
	std::vector<std::string> GetFloorWords(int stadium, int home);

	// What is painted on the ground: floor, lines, the colours of a court.
	std::string GetSheetFile(int stadium, GroundSize size);

	std::string GetGroundPrefab(int stadium, GroundSize size);

	// Some are the same in every ground ("Netting").
	std::string GetGroundMaterial(int stadium, std::string_view key);

	// What a club has painted and sewn, such as its "Flag". `swapped`: in its second colour, for a
	// match against somebody who wears its first.
	std::string GetClubPicture(int team, std::string_view what, bool swapped);

	void RegisterGroundParts(Engine::TypeRegistry& types);

} // namespace SuperStrikers
