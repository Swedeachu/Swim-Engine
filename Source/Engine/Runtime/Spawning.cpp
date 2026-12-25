#include "Engine/Runtime/Spawning.h"

#include "Engine/Components/MeshRenderer.h"
#include "Engine/Math/ColorMath.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Scene/Scene.h"

#include <cmath>

namespace Engine
{

	entt::entity SpawnMesh(Scene& scene, const MeshSpawn& spawn)
	{
		const entt::entity entity = scene.CreateEntity(spawn.Name);
		scene.AddComponent<Transform>(entity, Transform(spawn.Position, spawn.Scale, spawn.Rotation));
		MeshRenderer renderer;
		renderer.Parts.push_back({ spawn.Mesh, spawn.Material });
		renderer.Flags = spawn.Flags;
		scene.AddComponent<MeshRenderer>(entity, std::move(renderer));

		for (const auto tag : spawn.Tags)
		{
			scene.AddTag(entity, tag);
		}

		return entity;
	}

	namespace
	{

		Rigidbody MakeBody(RigidbodyType type, float mass)
		{
			Rigidbody body;
			body.type = type;
			body.mass = mass;
			body.useGravity = type == RigidbodyType::Dynamic;
			return body;
		}

	} // namespace

	void AddBoxBody(Scene& scene, entt::entity entity, RigidbodyType type, const glm::vec3& halfExtents, float mass)
	{
		auto body = MakeBody(type, mass);
		body.collider.type = ColliderType::Box;
		body.collider.box.halfExtents = halfExtents;
		scene.AddComponent<Rigidbody>(entity, body);
		scene.AddTag(entity, Tags::Physics);
	}

	void SetBoxSolid(Scene& scene, entt::entity entity, bool solid)
	{
		const bool isSolid = scene.GetRegistry().all_of<Rigidbody>(entity);

		if (solid && !isSolid)
		{
			AddBoxBody(scene, entity, RigidbodyType::Kinematic, glm::vec3(0.5f));
		}
		else if (!solid && isSolid)
		{
			scene.RemoveComponent<Rigidbody>(entity);
		}
	}

	void AddSphereBody(Scene& scene, entt::entity entity, RigidbodyType type, float radius, float mass)
	{
		auto body = MakeBody(type, mass);
		body.collider.type = ColliderType::Sphere;
		body.collider.sphere.radius = radius;
		scene.AddComponent<Rigidbody>(entity, body);
		scene.AddTag(entity, Tags::Physics);
	}

	void AddCapsuleBody(Scene& scene, entt::entity entity, RigidbodyType type, float radius, float halfHeight, float mass)
	{
		auto body = MakeBody(type, mass);
		body.collider.type = ColliderType::Capsule;
		body.collider.capsule.radius = radius;
		body.collider.capsule.halfHeight = halfHeight;
		scene.AddComponent<Rigidbody>(entity, body);
		scene.AddTag(entity, Tags::Physics);
	}

	glm::vec3 SrgbColor(int r, int g, int b)
	{
		const auto decode = [](int v)
		{
			return SrgbToLinear(static_cast<float>(v) / 255.0f);
		};
		return { decode(r), decode(g), decode(b) };
	}

	std::uint32_t NamedMaterial(MaterialLibrary& materials, const std::string& name, const glm::vec3& color, float metallic,
		float roughness, const glm::vec3& emissive, MaterialBlend blend, float alpha)
	{
		MaterialDesc desc;
		desc.Name = name;
		desc.BaseColor = { color.r, color.g, color.b, alpha };
		desc.Metallic = metallic;
		desc.Roughness = roughness;
		desc.Emissive = { emissive.r, emissive.g, emissive.b };
		desc.Blend = blend;
		desc.DoubleSided = blend == MaterialBlend::Transparent;
		return materials.GetOrCreate(desc);
	}

} // namespace Engine
