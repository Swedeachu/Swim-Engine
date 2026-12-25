#pragma once

#include "Engine/Systems/Tooling/Json.h"
#include "Tools/AssetBaker/AssetBaker.h"

// Models and pictures from a description instead of code: what the editor's agent tools model_make
// and texture_make take. docs/Editor.md, "Agents", has the whole format.
namespace Swim::AssetBaker
{

	struct ModelSummary
	{
		std::uint32_t Pieces = 0;
		std::uint32_t Triangles = 0;
		glm::vec3 Low = glm::vec3(0.0f);
		glm::vec3 High = glm::vec3(0.0f);
	};

	// Throws std::invalid_argument with a sentence that names the place ("pieces[1].shapes[0]: ...").
	ModelSummary BuildModel(ModelBuilder& model, const Tooling::Json& recipe);

	Tooling::Image BuildPicture(const Tooling::Json& recipe);

} // namespace Swim::AssetBaker
