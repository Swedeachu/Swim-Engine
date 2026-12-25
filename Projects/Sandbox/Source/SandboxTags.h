#pragma once

#include "Engine/Components/Tags.h"
#include "Engine/EngineState.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <string>

namespace Engine
{
	class Scene;
}

namespace Sandbox
{

	// Tags of the scene file's entities: parts of the sandbox that are switched as a whole.
	namespace Tags
	{

		inline constexpr Engine::TagId PbrGallery = Engine::MakeTag("Sandbox.PbrGallery");
		inline constexpr Engine::TagId InstanceHall = Engine::MakeTag("Sandbox.InstanceHall");
		inline constexpr Engine::TagId PhysicsToy = Engine::MakeTag("Sandbox.PhysicsToy");
		inline constexpr Engine::TagId Glass = Engine::MakeTag("Sandbox.Glass");
		inline constexpr Engine::TagId Emissive = Engine::MakeTag("Sandbox.Emissive");
		inline constexpr Engine::TagId Tentacle = Engine::MakeTag("Sandbox.Tentacle");
		inline constexpr Engine::TagId Sponza = Engine::MakeTag("Sandbox.Sponza");
		inline constexpr Engine::TagId ReflectionLab = Engine::MakeTag("Sandbox.ReflectionLab");
		inline constexpr Engine::TagId BlackHole = Engine::MakeTag("Sandbox.BlackHole");
		// Made while it runs.
		inline constexpr Engine::TagId Spawned = Engine::MakeTag("Sandbox.Spawned");
		inline constexpr Engine::TagId SwarmLight = Engine::MakeTag("Sandbox.SwarmLight");

	} // namespace Tags

	constexpr Engine::EngineState AllStates = Engine::EngineState::Playing | Engine::EngineState::Paused | Engine::EngineState::Stopped;

	// Nothing without a renderer (tests): entities are then without a mesh and material.
	Engine::MeshLibrary::MeshHandle Shape(const Engine::Scene& scene, Engine::BuiltinMesh mesh);

	std::uint32_t Material(const Engine::Scene& scene, const std::string& name, const glm::vec3& color, float metallic, float roughness,
		const glm::vec3& emissive = glm::vec3(0.0f), bool transparent = false, float alpha = 1.0f);

	// The interface has the pointer or the keyboard: the game's input stands back.
	bool IsUiCapturing(const Engine::Scene& scene);

} // namespace Sandbox
