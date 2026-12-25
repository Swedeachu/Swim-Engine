#pragma once

#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Art/CastBody.h"

#include <string>
#include <vector>

namespace Engine
{

	class SceneContent;

}

// What Cast has read, for the figures. Main thread.
namespace SuperStrikers::Art
{

	struct Model
	{
		Manner Style;
		Skeleton Bones{}; // Stays where it is for good: posers point at it.
		std::string Kit;
		std::string Look;
		std::vector<std::string> Backs; // The minions': their backs' materials, from slot 2 on.
	};

	// The bones and habits are there at once; the mesh is drawn when it is there.
	const Model& ModelOf(int team, Part part, bool away);

	// Its mesh and pictures are with the renderer.
	bool IsShown(int team, Part part, bool away);

	// What one of the cast is drawn as: their body, and for a minion the back with the number on it. All
	// follow the same bones. Empty while it is not shown.
	struct Layer
	{
		std::string Mesh;	  // SkinnedMeshRenderer::Mesh.
		std::string Material; // File.
	};

	std::vector<Layer> LayersOf(Engine::SceneContent& content, const Model& model, int slot);

} // namespace SuperStrikers::Art
