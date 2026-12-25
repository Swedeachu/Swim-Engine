#pragma once

#include "Engine/Components/Tags.h"
#include "Engine/Systems/Physics/RigidBody.h"
#include "Engine/Systems/Renderer/GpuScene/RenderObjectFlags.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <string>
#include <vector>

// Putting things into a scene from code, in one call each.
namespace Engine
{

	class Scene;

	// A renderable entity: Transform + MeshRenderer (+ name and tags).
	struct MeshSpawn
	{
		std::string Name;
		MeshLibrary::MeshHandle Mesh;
		std::uint32_t Material = 0;
		glm::vec3 Position{ 0.0f };
		glm::vec3 Scale{ 1.0f };
		glm::quat Rotation{ 1.0f, 0.0f, 0.0f, 0.0f };
		Swim::Render::RenderObjectFlags Flags = Swim::Render::RenderObjectFlags::Default;
		// A vector, not std::initializer_list: a list member would dangle after the braced
		// initializer's full expression (and MSVC rejects the default member initializer, C2797).
		std::vector<TagId> Tags;
	};

	// Creates the entity now (call from Init or a command-buffer callback, never while
	// iterating the registry).
	entt::entity SpawnMesh(Scene& scene, const MeshSpawn& spawn);

	// Physics bodies sized in the entity's local (unscaled) space: the physics bridge
	// multiplies them by the Transform's world scale, exactly like the mesh. For the unit
	// builtin meshes that means radius 0.5 (sphere) and half extents 0.5 (cube) whatever
	// the scale, so the collider always matches what is drawn.
	void AddBoxBody(Scene& scene, entt::entity entity, RigidbodyType type, const glm::vec3& halfExtents, float mass = 1.0f);

	// Gives something that moves by itself, a unit cube as it is scaled, its collider or takes it away.
	void SetBoxSolid(Scene& scene, entt::entity entity, bool solid);
	void AddSphereBody(Scene& scene, entt::entity entity, RigidbodyType type, float radius, float mass = 1.0f);
	void AddCapsuleBody(
		Scene& scene, entt::entity entity, RigidbodyType type, float radius, float halfHeight, float mass = 1.0f);

	// Linear colour from sRGB bytes.
	glm::vec3 SrgbColor(int r, int g, int b);
	// A standard material by name (created once; later calls return the same set).
	std::uint32_t NamedMaterial(MaterialLibrary& materials, const std::string& name, const glm::vec3& color, float metallic,
		float roughness, const glm::vec3& emissive = glm::vec3(0.0f), MaterialBlend blend = MaterialBlend::Opaque,
		float alpha = 1.0f);

} // namespace Engine
