#pragma once

#include "Game/Racing/FlatMesh.h"
#include "Game/Racing/Track.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <vector>

// What there is to do beside racing: the shortcuts as places of their own (a market, a
// workshop, a flight of steps, a dirt track...) full of things to plough through, the
// billboards to smash and the marked takedown spots of each map.
namespace Game::Racing
{

	struct PropSink;

	enum class LooseKind : std::uint8_t
	{
		Board, // A billboard: these are counted.
		HotDogCart,
		Stall,
		Crates,
		Workbench,
		Barrels,
		Cafe,	  // A table, chairs and a parasol.
		Sawhorse, // A striped works barrier.
		Hay,
		Boxes,
		ToolCart,
		Count
	};

	struct LooseThing
	{
		LooseKind Kind = LooseKind::Crates;
		glm::vec3 At{ 0.0f }; // On the road; its front is local +Z.
		float Yaw = 0.0f;
		glm::vec2 Half{ 0.8f }; // Half its width and depth.
		float Tall = 1.0f;
		int Board = -1; // Which of the map's billboards.
	};

	struct TargetSpot
	{
		int Id = 0;
		std::string Name;
		glm::vec3 At{ 0.0f }; // The road's edge.
		glm::vec3 In{ 1.0f, 0.0f, 0.0f }; // From there towards the road.
		float Along = 0.0f; // On the main road.
		static constexpr float Reach = 60.0f; // A takedown this close counts.
	};

	struct CourseExtras
	{
		std::vector<LooseThing> Things;
		std::vector<TargetSpot> Targets;
		std::vector<std::string> Faults;
		std::vector<glm::vec4> Fires; // What burns all race long: xyz and how high.
		std::vector<glm::vec4> Places; // The sawmills, motels, piers (LocalPlaces.h): xyz and yaw, for pictures. // What of the course file is not where cars drive.
	};

	// For the roads this route is raced on. The same every time.
	CourseExtras PlaceExtras(const Track& track);

	// Good places for a map's billboards and takedown spots, as lines for its course file.
	std::string SuggestExtras(const Track& track);

	// A thing in one piece (a board without its printed face), standing on the origin.
	FlatMesh BuildLoose(LooseKind kind);

	// What it breaks into: numbers into BuildLoosePiece.
	const std::vector<int>& PiecesOf(LooseKind kind);

	inline constexpr int LoosePieceCount = 12;
	FlatMesh BuildLoosePiece(int piece);

	// The printed face of a board: centre above the ground, half width and half height.
	inline constexpr glm::vec3 BoardFace{ 1.72f, 2.1f, 1.05f }; // Height of its middle, half width, half height.

	// The bullseye over the barrier at each takedown spot, and what stands along the shortcuts.
	int DressByways(const Track& track, PropSink& sink);

	const char* WayName(WayStyle style);

} // namespace Game::Racing
