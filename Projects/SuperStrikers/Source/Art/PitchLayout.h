#pragma once

#include "Sim/Rules.h"

#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <string>
#include <vector>

// How a pitch of any size is put together from the files of its ground: which piece of Pitch.glb
// goes where, and the flat shapes of the floor and of what is painted on it. The simulation's
// measures (MakePitch) hold to the millimetre; Tools/Bake/Pitch.cpp makes the pieces to these.
namespace SuperStrikers
{

	// As long as the pieces are made. Laid, they are stretched a little so that a whole number fits.
	inline constexpr int BoardCount = 18;
	inline constexpr float BoardLength = 1.3f * 1024.0f / 288.0f; // Its picture is 1024 x 288.
	inline constexpr float OpenBoardLength = 3.34f;
	inline constexpr float FenceLength = 4.0f;

	inline constexpr float LineWidth = 0.11f;
	// The picture of a line is so many metres long, and so many lines wide: with bare floor at its
	// sides it fades with the distance and does not break up.
	inline constexpr float LineTile = 8.0f;
	inline constexpr float LineRoom = 3.0f;

	// Metres that a picture of painted floor covers.
	inline constexpr float CircleRoom = 18.0f;
	inline constexpr glm::vec2 BoxRoom{ 18.0f, 38.0f }; // From the goal line, and across.

	// Four of the boards are a club's own.
	enum class ClubBoard
	{
		None,
		HomeMotto,
		AwayMotto,
		HomeWall,
		AwayWall,
	};

	ClubBoard GetClubBoard(int board);

	struct PitchPiece
	{
		std::string Name; // Of a node of Pitch.glb,
		std::string Face; // and of what is painted on it, if anything.
		int Board = -1;
		glm::vec3 At{ 0.0f };
		glm::quat Turn{ 1.0f, 0.0f, 0.0f, 0.0f };
		glm::vec3 Scale{ 1.0f };
		int End = -1; // Part of the fence over the left end (0) or the right: hidden from beyond it.
		bool Flag = false;
	};

	std::vector<PitchPiece> LayPitch(int stadium, const Pitch& pitch);

	using SheetMesh = Engine::ProceduralMeshes::MeshData;

	// The floor, its picture painted round a pitch of `painted`'s size: the lines of the two fall
	// together, whatever lies between them is stretched.
	SheetMesh LayFloor(const Pitch& pitch, const Pitch& painted);

	SheetMesh LayLines(const Pitch& pitch);

	// Where the lines are swept when snow lies: the same floor again, a little wider than they are.
	SheetMesh LaySwept(const Pitch& pitch, const Pitch& painted);

	// The colours of a court, inside its boxes and its circle.
	SheetMesh LayBoxes(const Pitch& pitch);
	SheetMesh LayCircle(const Pitch& pitch);

	// A word on the floor: `side` -1 left of the circle, 1 right of it, 0 inside. `wide`: its width
	// where a capital is a metre high.
	struct WordPlace
	{
		float X = 0.0f;
		float High = 1.0f; // A capital, in metres.
	};

	WordPlace PlaceWord(const Pitch& pitch, int side, float wide);

	struct PitchSheet
	{
		std::string Name; // "Floor", "Lines", "Swept"; "Boxes" and "Circle" of a court.
		SheetMesh Mesh;
	};

	std::vector<PitchSheet> LaySheets(int stadium, const Pitch& pitch, const Pitch& painted);

	// Goes behind a sheet's name in the baked file: all measures it depends on, in millimetres. A pitch
	// with any other has no sheets in there, and they are laid while it loads.
	std::string GetMeasures(const Pitch& pitch);

} // namespace SuperStrikers
