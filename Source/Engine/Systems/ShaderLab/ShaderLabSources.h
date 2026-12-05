#pragma once

#include "Engine/Systems/Replay/EditShaders.h"

#include <span>
#include <string_view>

namespace Engine::ShaderLabSources
{

	// ShaderLab.slang: the authoring API every lab shader includes.
	std::string_view Include();

	struct Template
	{
		const char* Id;
		const char* Name;
		Swim::Replay::ShaderKind Kind;
		const char* Description;
		std::string_view Source;
	};

	std::span<const Template> Templates();

} // namespace Engine::ShaderLabSources
