#pragma once

#include "Engine/Systems/Reflection/TypeRegistry.h"

#include <entt/entt.hpp>

#include <cstdint>
#include <vector>

namespace Engine
{

	// What scenes store about how an entity looks. MeshRenderer holds handles that exist only
	// while a renderer does; these hold names, and SceneContent turns one into the other.

	// A built-in shape (BuiltinMesh, in its order) with a material file.
	struct MeshShape
	{
		std::uint8_t Shape = 0; // BuiltinMesh. An enum on the inspector's side (EngineTypes.cpp).
		AssetPath Material;		// .swimmat; none: plain grey.
		bool CastShadows = true;
		bool Visible = true;
		bool Fixed = false; // Never moves while the scene plays: its shadow is kept.
		float Repeat = 1.0f; // The material's pictures and pattern, across the shape.
	};

	// A model file (.glb, .gltf). Its parts are entities of their own under this one; they are
	// made again on every load and never saved.
	struct ModelShape
	{
		AssetPath File;
		float Scale = 1.0f;
		bool CastShadows = true;
		bool Visible = true;
		bool Fixed = false; // As MeshShape::Fixed.
	};

	// The entities a ModelShape made.
	struct ModelShapeParts
	{
		std::vector<entt::entity> Entities;
	};

} // namespace Engine
