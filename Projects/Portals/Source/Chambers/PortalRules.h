#pragma once

#include "Engine/Systems/Portals/GelField.h"
#include "Engine/Systems/Portals/PortalCharacter.h"

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

namespace Portals
{

	// Collision layers of the portal scenes (PortalCharacter::LayerSet). Echoes have their own.
	namespace PortalLayers
	{

		inline constexpr std::uint32_t World = 1u;
		inline constexpr std::uint32_t Props = 2u;
		inline constexpr std::uint32_t Bridges = 4u; // Solid, but nothing a rift shot or a rift's place minds.

	} // namespace PortalLayers

	namespace Gel
	{

		inline constexpr Engine::GelKind None = Engine::GelKind::None;
		inline constexpr Engine::GelKind Speed{ 1 };  // Green.
		inline constexpr Engine::GelKind Bounce{ 2 }; // Red.
		inline constexpr Engine::GelKind White{ 3 };  // Takes rifts.

		inline constexpr std::array<glm::vec3, 3> Colors{ glm::vec3(0.03f, 0.62f, 0.1f), glm::vec3(0.78f, 0.02f, 0.03f),
			glm::vec3(0.84f, 0.86f, 0.88f) };

		inline glm::vec3 ColorOf(Engine::GelKind kind)
		{
			return kind == None ? Colors.back() : Colors[std::size_t(kind) - 1];
		}

		inline Engine::SurfaceFeel FeelOf(Engine::GelKind kind)
		{
			return kind == Speed ? Engine::SurfaceFeel::Fast : kind == Bounce ? Engine::SurfaceFeel::Bouncy : Engine::SurfaceFeel::Plain;
		}

	} // namespace Gel

} // namespace Portals
