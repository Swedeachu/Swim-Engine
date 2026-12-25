#pragma once

#include "Engine/Systems/Tooling/ImageEncoding.h"
#include "Engine/Systems/Tooling/Json.h"
#include "Engine/Systems/Tooling/ToolServer.h"
#include "Racing/Making.h"
#include "Racing/Track.h"

#include <filesystem>
#include <vector>

// Looking at what the generators make without driving it: maps and checks of the courses, their
// land, the cars and actors from four sides, the palettes, and pictures of the running game. The
// editor's plugin (panel and agent tools) and the command line (Tools/RacingTools) are two ways
// to the same functions. Every one with a picture returns it, and writes it to "save" as well.
namespace RacingTools
{

	// `project`: Takedown Rush's folder.
	std::vector<Swim::Tooling::ToolDesc> MakeTools(const std::filesystem::path& project);

	struct Answer
	{
		Swim::Tooling::Json Result;
		Swim::Tooling::Image Picture; // Empty: none.
	};

	// On any thread, one at a time. Throws what is wrong.
	Answer Run(const Swim::Tooling::ToolDesc& tool, const Swim::Tooling::Json& arguments);

	// Gives up on a game that is being watched, now and later.
	void Cancel();

	// Reads courses, cars and paints again if their files are others than the last time. Not while
	// a tool runs.
	bool RefreshFiles(const std::filesystem::path& project);

	// As the tools see it, made once until its file changes.
	const TakedownRush::Track& GetTrack(int index);

	Swim::Tooling::Image DrawMap(const TakedownRush::Track& track, int size, bool racingLine);

	Swim::Tooling::Image DrawMesh(const TakedownRush::FlatMesh& mesh, const TakedownRush::PaletteImages& palette, int cell);

} // namespace RacingTools
