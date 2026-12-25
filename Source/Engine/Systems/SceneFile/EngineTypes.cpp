#include "Engine/Systems/SceneFile/EngineTypes.h"

#include "Engine/Components/CameraComponent.h"
#include "Engine/Components/Light.h"
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/ParticleEmitter.h"
#include "Engine/Components/PlanarReflector.h"
#include "Engine/Components/ReflectionProbe.h"
#include "Engine/Components/SceneShapes.h"
#include "Engine/Components/Sea.h"
#include "Engine/Components/Spline.h"
#include "Engine/Components/Transform.h"
#include "Engine/Math/EulerAngles.h"
#include "Engine/Runtime/LoadingScreen.h"
#include "Engine/Runtime/SceneBehaviors.h"
#include "Engine/Runtime/SceneUi.h"
#include "Engine/Runtime/UiParts.h"
#include "Engine/Systems/Project/Project.h"
#include "Engine/Systems/Physics/RigidBody.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <iostream>
#include <memory>

namespace Engine
{

	namespace
	{

		// MeshShape keeps the number so that its header needs no renderer.
		BuiltinMesh& ShapeOf(MeshShape& mesh)
		{
			static_assert(sizeof(BuiltinMesh) == sizeof(mesh.Shape));
			return reinterpret_cast<BuiltinMesh&>(mesh.Shape);
		}

		void RemoveParts(Scene& scene, entt::entity entity)
		{
			if (const auto* parts = scene.GetRegistry().try_get<ModelShapeParts>(entity))
			{
				const auto list = parts->Entities;

				for (const entt::entity part : list)
				{
					scene.DestroyEntity(part);
				}

				scene.GetRegistry().remove<ModelShapeParts>(entity);
			}
		}

		std::array<float, 3> ToArray(const glm::vec3& v)
		{
			return { v.x, v.y, v.z };
		}

		RenderSettings* SettingsOf(const Scene& scene)
		{
			const RenderServices* render = scene.GetRenderServices();
			return render ? render->Settings : nullptr;
		}

		glm::vec4 ColorAt(const Swim::Render::ParticleGradient& gradient, bool end)
		{
			const auto& color = gradient.Colors[end ? gradient.KeyCount - 1 : 0];
			return { color[0], color[1], color[2], color[3] };
		}

		void SetColorAt(Swim::Render::ParticleGradient& gradient, bool end, const glm::vec4& value)
		{
			if (gradient.KeyCount < 2)
			{
				gradient.KeyCount = 2;
				gradient.Times = { 0.0f, 1.0f, 1.0f, 1.0f };
				gradient.Colors[1] = gradient.Colors[0];
			}

			gradient.Colors[end ? gradient.KeyCount - 1 : 0] = { value.r, value.g, value.b, value.a };
		}

		// A color between the first and the last, `time` of the way. 0: none.
		void SetMiddleTime(Swim::Render::ParticleGradient& gradient, float time)
		{
			if (time <= 0.0f)
			{
				if (gradient.KeyCount > 2)
				{
					gradient.Colors[1] = gradient.Colors[gradient.KeyCount - 1];
					gradient.Times = { 0.0f, 1.0f, 1.0f, 1.0f };
					gradient.KeyCount = 2;
				}

				return;
			}

			if (gradient.KeyCount < 3)
			{
				gradient.Colors[2] = gradient.Colors[gradient.KeyCount - 1];
				gradient.Colors[1] = gradient.Colors[0];
				gradient.Times = { 0.0f, 0.5f, 1.0f, 1.0f };
				gradient.KeyCount = 3;
			}

			gradient.Times[1] = std::clamp(time, 0.01f, gradient.Times[2] - 0.01f);
		}

		void SetSizeAt(Swim::Render::ParticleCurve& curve, bool end, float value)
		{
			if (curve.KeyCount < 2)
			{
				curve.KeyCount = 2;
				curve.Times = { 0.0f, 1.0f, 1.0f, 1.0f };
				curve.Values[1] = curve.Values[0];
			}

			curve.Values[end ? curve.KeyCount - 1 : 0] = value;
		}

		void RegisterComponents(TypeRegistry& types)
		{
			types.Component<Transform>("Transform", { .Category = "General", .Required = true, .Hidden = true })
				.Property("Position", &Transform::GetPosition, &Transform::SetPosition, { .Tooltip = "Metres from the parent (or the world's origin).", .Step = 0.01 })
				.Property(
					"Rotation",
					[](const Transform& transform)
					{
						return QuatToEuler(transform.GetRotation());
					},
					[](Transform& transform, const glm::vec3& degrees)
					{
						transform.SetRotation(EulerToQuat(degrees));
					},
					{ .Tooltip = "Degrees about X, Y and Z.", .Step = 0.25 })
				.Property("Scale", &Transform::GetScale, &Transform::SetScale, { .Step = 0.01 });

			types.Component<MeshShape>("Mesh", { .Category = "Rendering", .Tooltip = "A simple shape with a material." })
				.Field("Shape", &ShapeOf, { .Choices = { "Cube", "Sphere", "Plane", "Cylinder", "Cone", "Torus", "Capsule" } })
				.Field("Material", &MeshShape::Material, { .Tooltip = "Drop a material from the Assets panel here.", .Extensions = ".swimmat" })
				.Field("CastShadows", &MeshShape::CastShadows)
				.Field("Visible", &MeshShape::Visible)
				.Field("Fixed", &MeshShape::Fixed, { .Tooltip = "It never moves while the scene plays. Its shadow is then drawn once and kept." })
				.Field("Repeat", &MeshShape::Repeat, { .Tooltip = "How often the material's pictures or pattern repeat across it.", .Min = 0.01, .Max = 1000.0, .Step = 0.05 })
				.OnChanged(
					[](const TypeContext& context, entt::entity entity)
					{
						const RenderServices* render = context.Target.GetRenderServices();

						if (!render || !render->HasRenderer() || !context.Content)
						{
							return;
						}

						auto& registry = context.Target.GetRegistry();
						auto& shape = registry.get<MeshShape>(entity);
						MeshRenderer renderer;

						if (shape.Visible && ShapeOf(shape) < BuiltinMesh::Count)
						{
							renderer.Parts.push_back({ render->Meshes->Get(ShapeOf(shape), shape.Repeat), context.Content->GetMaterial(shape.Material.Path) });
						}

						using Flags = Swim::Render::RenderObjectFlags;
						renderer.Flags = shape.CastShadows ? Flags::Visible | Flags::CastShadows : Flags::Visible;

						if (shape.Fixed && context.Running)
						{
							renderer.Flags = renderer.Flags | Flags::Static;
						}

						registry.emplace_or_replace<MeshRenderer>(entity, std::move(renderer));
					})
				.OnRemove(
					[](Scene& scene, entt::entity entity)
					{
						scene.GetRegistry().remove<MeshShape, MeshRenderer>(entity);
					});

			types.Component<ModelShape>("Model", { .Category = "Rendering", .Tooltip = "A glTF model file." })
				.Field("File", &ModelShape::File, { .Tooltip = "Drop a .glb or .gltf from the Assets panel here.", .Extensions = ".glb .gltf" })
				.Field("Scale", &ModelShape::Scale, { .Min = 0.0001, .Step = 0.01 })
				.Field("CastShadows", &ModelShape::CastShadows)
				.Field("Visible", &ModelShape::Visible)
				.Field("Fixed", &ModelShape::Fixed, { .Tooltip = "It never moves while the scene plays. Its shadow is then drawn once and kept." })
				.OnChanged(
					[](const TypeContext& context, entt::entity entity)
					{
						RemoveParts(context.Target, entity);
						const ModelShape shape = context.Target.GetRegistry().get<ModelShape>(entity);

						if (context.Content && context.Content->GetRender() && !shape.File.Path.empty() &&
							!context.Content->SpawnModel(context.Target, entity, shape.File.Path, shape.Scale))
						{
							std::cerr << "[Scene] " << context.Content->GetError() << '\n';
						}
					})
				.OnRemove(
					[](Scene& scene, entt::entity entity)
					{
						RemoveParts(scene, entity);
						scene.GetRegistry().remove<ModelShape>(entity);
					});

			// The lists are for scene files and scripts: people have the points in the view.
			types.Component<Spline>("Spline", { .Category = "General", .Tooltip = "A line through points: a road, a river, a way to follow. Double-click it in the scene to add points." })
				.Field("Shape", &Spline::Shape, { .Tooltip = "Corners: straight lines with rounded corners. Smooth: a curve through the points. Handles: a curve you bend at each point.", .Choices = { "Corners", "Smooth", "Handles" } })
				.Field("Closed", &Spline::Closed, { .Tooltip = "The last point runs on to the first." })
				.Field("Width", &Spline::Width, { .Tooltip = "Edge to edge, where a point has no width of its own. 0 leaves it to what uses the line.", .Min = 0.0, .Step = 0.05 })
				.Field("Points", &Spline::Points, { .Flags = FieldFlags::Hidden })
				.Field("Radii", &Spline::Radii, { .Min = 0.0, .Flags = FieldFlags::Hidden })
				.Field("Widths", &Spline::Widths, { .Min = 0.0, .Flags = FieldFlags::Hidden })
				.Field("Banks", &Spline::Banks, { .Min = -80.0, .Max = 80.0, .Flags = FieldFlags::Hidden })
				.Field("In", &Spline::In, { .Flags = FieldFlags::Hidden })
				.Field("Out", &Spline::Out, { .Flags = FieldFlags::Hidden });

			types.Component<Light>("Light", { .Category = "Rendering" })
				.Field("Kind", &Light::Kind, { .Choices = { "Directional", "Point", "Spot" } })
				.Field("Enabled", &Light::Enabled)
				.Field("Color", &Light::Color, { .Min = 0.0, .Flags = FieldFlags::Color })
				.Field("Intensity", &Light::Intensity, { .Tooltip = "Lux for a directional light, candela for the others.", .Min = 0.0, .Step = 0.05 })
				.Field("Range", &Light::Range,
					{ .Tooltip = "Metres to where the light ends.", .Min = 0.01, .Step = 0.05, .OnlyWhen = "Kind", .OnlyValues = { "Point", "Spot" } })
				.Field("InnerCone", &Light::InnerCone,
					{ .Min = 0.0, .Max = 1.55, .OnlyWhen = "Kind", .OnlyValues = { "Spot" }, .Flags = FieldFlags::Radians })
				.Field("OuterCone", &Light::OuterCone,
					{ .Min = 0.01, .Max = 1.57, .OnlyWhen = "Kind", .OnlyValues = { "Spot" }, .Flags = FieldFlags::Radians })
				.Field("CastShadows", &Light::CastShadows)
				.Field("ShadowPriority", &Light::ShadowPriority, { .Tooltip = "The larger ones get shadows first." });

			types.Component<SunDisc>("Sun Disc",
					 { .Category = "Rendering", .Tooltip = "Beside a directional Light: how the sun looks in the sky. Without it, it has the light's colour." })
				.Field("Color", &SunDisc::Color, { .Min = 0.0, .Flags = FieldFlags::Color })
				.Field("Brightness", &SunDisc::Brightness, { .Tooltip = "Above 1 it blooms.", .Min = 0.0, .Step = 0.05 });

			types.Component<CameraComponent>("Camera", { .Category = "Rendering", .Tooltip = "The view while playing, along the entity's -Z." })
				.Field("FieldOfView", &CameraComponent::FieldOfView,
					{ .Tooltip = "Degrees, top to bottom.", .Min = 1.0, .Max = 170.0, .Step = 0.25, .Flags = FieldFlags::Slider })
				.Field("Near", &CameraComponent::Near, { .Min = 0.001, .Step = 0.005 })
				.Field("Far", &CameraComponent::Far, { .Min = 1.0, .Step = 1.0 })
				.Field("Priority", &CameraComponent::Priority, { .Tooltip = "The active camera with the highest one is shown." })
				.Field("Active", &CameraComponent::Active);

			types.Component<ReflectionProbe>("Reflection Probe",
				{ .Category = "Rendering", .Tooltip = "Captures what is around the entity, for reflections on it or near it." })
				.Field("Enabled", &ReflectionProbe::Enabled)
				.Field("ObjectProbe", &ReflectionProbe::ObjectProbe, { .Tooltip = "Only for this entity's own surface. Otherwise for all within the radius." })
				.Field("Dynamic", &ReflectionProbe::Dynamic, { .Tooltip = "Captured again and again, for things that move." })
				.Field("Radius", &ReflectionProbe::InfluenceRadius, { .Min = 0.01, .Step = 0.05, .OnlyWhen = "ObjectProbe", .OnlyValues = { "false" } })
				.Field("BlendDistance", &ReflectionProbe::BlendDistance, { .Min = 0.0, .Step = 0.02, .OnlyWhen = "ObjectProbe", .OnlyValues = { "false" } })
				.Field("Near", &ReflectionProbe::CaptureNear, { .Min = 0.001, .Step = 0.005 })
				.Field("Priority", &ReflectionProbe::Priority)
				.Field("Offset", &ReflectionProbe::Offset, { .Step = 0.01 });

			types.Component<PlanarReflector>("Planar Reflector",
				{ .Category = "Rendering", .Tooltip = "Exact reflections for a flat mirror, a mirror cube or a chrome ball. Costs a picture of the scene each." })
				.Field("Enabled", &PlanarReflector::Enabled)
				.Field("Kind", &PlanarReflector::Kind, { .Choices = { "Box", "Plane", "Sphere" } })
				.Field("HalfExtents", &PlanarReflector::PlaneHalfExtents, { .Tooltip = "Along X and Z, before the entity's scale.", .Min = 0.001, .Step = 0.01, .OnlyWhen = "Kind", .OnlyValues = { "Plane" } })
				.Field("Radius", &PlanarReflector::Radius, { .Min = 0.001, .Step = 0.01, .OnlyWhen = "Kind", .OnlyValues = { "Sphere" } })
				.Field("Quality", &PlanarReflector::Quality, { .Tooltip = "Of the picture's size.", .Min = 0.05, .Max = 4.0, .Step = 0.01 })
				.Field("Priority", &PlanarReflector::Priority);

			types.Component<Sea>("Sea", { .Category = "Effects", .Tooltip = "Open water without end at the entity's height. Bodies that float ride on it." })
				.Field("WindSpeed", &Sea::WindSpeed, { .Tooltip = "Metres per second: how rough it is.", .Min = 0.1, .Max = 40.0, .Step = 0.05 })
				.Field("WindDirection", &Sea::WindDirection, { .Tooltip = "Degrees, from +X toward +Z.", .Step = 0.5 })
				.Field("WaveHeight", &Sea::WaveHeight, { .Min = 0.0, .Max = 10.0, .Step = 0.01 })
				.Field("Choppiness", &Sea::Choppiness, { .Tooltip = "0 is rounded, 1 has sharp crests.", .Min = 0.0, .Max = 2.0, .Step = 0.01 })
				.Field("Foam", &Sea::Foam, { .Min = 0.0, .Max = 4.0, .Step = 0.01 })
				.Field("Roughness", &Sea::Roughness, { .Min = 0.02, .Max = 1.0, .Flags = FieldFlags::Slider })
				.Field("DeepColor", &Sea::DeepColor, { .Min = 0.0, .Flags = FieldFlags::Color })
				.Field("ScatterColor", &Sea::ScatterColor, { .Tooltip = "Light coming back out of the water.", .Min = 0.0, .Flags = FieldFlags::Color })
				.Field("FoamColor", &Sea::FoamColor, { .Min = 0.0, .Flags = FieldFlags::Color });

			types.Component<Rigidbody>("Rigidbody", { .Category = "Physics", .Tooltip = "Physics body and collider." })
				.Field("Type", &Rigidbody::type, { .Choices = { "Static", "Dynamic", "Kinematic" } })
				.Field(
					"Collider",
					[](Rigidbody& body) -> ColliderType&
					{
						return body.collider.type;
					},
					{ .Choices = { "Box", "Sphere", "Capsule" } })
				.Field(
					"HalfExtents",
					[](Rigidbody& body) -> glm::vec3&
					{
						return body.collider.box.halfExtents;
					},
					{ .Tooltip = "Before the entity's scale.", .Min = 0.001, .Step = 0.01, .OnlyWhen = "Collider", .OnlyValues = { "Box" } })
				.Field(
					"Radius",
					[](Rigidbody& body) -> float&
					{
						return body.collider.sphere.radius;
					},
					{ .Min = 0.001, .Step = 0.01, .OnlyWhen = "Collider", .OnlyValues = { "Sphere" } })
				.Field(
					"CapsuleRadius",
					[](Rigidbody& body) -> float&
					{
						return body.collider.capsule.radius;
					},
					{ .Label = "Radius", .Min = 0.001, .Step = 0.01, .OnlyWhen = "Collider", .OnlyValues = { "Capsule" } })
				.Field(
					"CapsuleHalfHeight",
					[](Rigidbody& body) -> float&
					{
						return body.collider.capsule.halfHeight;
					},
					{ .Label = "Half Height", .Min = 0.0, .Step = 0.01, .OnlyWhen = "Collider", .OnlyValues = { "Capsule" } })
				.Field("Mass", &Rigidbody::mass,
					{ .Tooltip = "Kilograms.", .Min = 0.001, .Step = 0.05, .OnlyWhen = "Type", .OnlyValues = { "Dynamic" } })
				.Field("Gravity", &Rigidbody::useGravity, { .OnlyWhen = "Type", .OnlyValues = { "Dynamic" } })
				.Field("LinearDamping", &Rigidbody::linearDamping, { .Min = 0.0, .Step = 0.01, .OnlyWhen = "Type", .OnlyValues = { "Dynamic" } })
				.Field("AngularDamping", &Rigidbody::angularDamping, { .Min = 0.0, .Step = 0.01, .OnlyWhen = "Type", .OnlyValues = { "Dynamic" } })
				.Field("Floats", &Rigidbody::buoyant, { .Tooltip = "On a Sea, or other water of the game.", .OnlyWhen = "Type", .OnlyValues = { "Dynamic" } })
				.Field("WaterDrag", &Rigidbody::buoyancyDrag, { .Min = 0.0, .Step = 0.01, .OnlyWhen = "Floats", .OnlyValues = { "true" } })
				.Field("Trigger", &Rigidbody::isTrigger, { .Tooltip = "Reports what enters it and stops nothing." })
				.OnChanged(
					[](const TypeContext& context, entt::entity entity)
					{
						context.Target.GetRegistry().patch<Rigidbody>(entity,
							[](Rigidbody& body)
							{
								body.dirty = true;
							});
					});

			using Particles = Swim::Render::ParticleEmitterDesc;
			types.Component<ParticleEmitter>("Particles", { .Category = "Effects", .Tooltip = "Particles; they move while the scene plays." })
				.Field("Emitting", &ParticleEmitter::Emitting)
				.Field(
					"Rate",
					[](ParticleEmitter& emitter) -> float&
					{
						return emitter.Desc.Rate;
					},
					{ .Tooltip = "Per second.", .Min = 0.0, .Max = 100000.0, .Step = 1.0 })
				.Property(
					"Bursts",
					[](const ParticleEmitter& emitter)
					{
						std::vector<glm::vec2> bursts;

						for (const auto& burst : emitter.Desc.Bursts)
						{
							bursts.push_back({ burst.Time, static_cast<float>(burst.Count) });
						}

						return bursts;
					},
					[](ParticleEmitter& emitter, const std::vector<glm::vec2>& bursts)
					{
						emitter.Desc.Bursts.clear();

						for (const glm::vec2& burst : bursts)
						{
							emitter.Desc.Bursts.push_back({ std::max(burst.x, 0.0f), static_cast<std::uint32_t>(std::max(burst.y, 0.0f)) });
						}
					},
					{ .Tooltip = "Many at once: at this second of the cycle, this many." })
				.Field(
					"Duration",
					[](ParticleEmitter& emitter) -> float&
					{
						return emitter.Desc.Duration;
					},
					{ .Tooltip = "Seconds of a cycle. 0: without end, and bursts come once.", .Min = 0.0, .Step = 0.02 })
				.Field(
					"Looping",
					[](ParticleEmitter& emitter) -> bool&
					{
						return emitter.Desc.Looping;
					},
					{ .Tooltip = "The cycle starts again." })
				.Field(
					"Capacity",
					[](ParticleEmitter& emitter) -> std::uint32_t&
					{
						return emitter.Desc.Capacity;
					},
					{ .Tooltip = "At once, at most.", .Min = 1.0, .Max = 100000.0, .Step = 8.0 })
				.Field(
					"Direction",
					[](ParticleEmitter& emitter) -> std::array<float, 3>&
					{
						return emitter.Desc.Direction;
					},
					{ .Step = 0.01 })
				.Field(
					"Spread",
					[](ParticleEmitter& emitter) -> float&
					{
						return emitter.Desc.ConeAngle;
					},
					{ .Min = 0.0, .Max = 3.14159, .Flags = FieldFlags::Radians })
				.Property(
					"Speed",
					[](const ParticleEmitter& emitter)
					{
						return glm::vec2(emitter.Desc.SpeedMin, emitter.Desc.SpeedMax);
					},
					[](ParticleEmitter& emitter, const glm::vec2& range)
					{
						emitter.Desc.SpeedMin = std::min(range.x, range.y);
						emitter.Desc.SpeedMax = std::max(range.x, range.y);
					},
					{ .Tooltip = "Slowest and fastest, m/s.", .Min = 0.0, .Step = 0.02 })
				.Property(
					"Lifetime",
					[](const ParticleEmitter& emitter)
					{
						return glm::vec2(emitter.Desc.LifetimeMin, emitter.Desc.LifetimeMax);
					},
					[](ParticleEmitter& emitter, const glm::vec2& range)
					{
						emitter.Desc.LifetimeMin = std::min(range.x, range.y);
						emitter.Desc.LifetimeMax = std::max(range.x, range.y);
					},
					{ .Tooltip = "Shortest and longest, seconds.", .Min = 0.01, .Max = 120.0, .Step = 0.02 })
				.Property(
					"Size",
					[](const ParticleEmitter& emitter)
					{
						return glm::vec2(emitter.Desc.SizeMin, emitter.Desc.SizeMax);
					},
					[](ParticleEmitter& emitter, const glm::vec2& range)
					{
						emitter.Desc.SizeMin = std::min(range.x, range.y);
						emitter.Desc.SizeMax = std::max(range.x, range.y);
					},
					{ .Tooltip = "Smallest and largest, metres.", .Min = 0.001, .Step = 0.002 })
				.Field(
					"Gravity",
					[](ParticleEmitter& emitter) -> std::array<float, 3>&
					{
						return emitter.Desc.Gravity;
					},
					{ .Step = 0.05 })
				.Field(
					"Blend",
					[](ParticleEmitter& emitter) -> Swim::Render::ParticleBlendMode&
					{
						return emitter.Desc.Blend;
					},
					{ .Tooltip = "Additive glows; alpha covers what is behind.", .Choices = { "Additive", "Alpha" } })
				.Field(
					"Look",
					[](ParticleEmitter& emitter) -> Swim::Render::ParticleMaterial&
					{
						return emitter.Desc.Material;
					},
					{ .Choices = { "Sprite", "Soft", "Fire", "Smoke", "Spark", "Glow", "Ring" } })
				.Field(
					"Facing",
					[](ParticleEmitter& emitter) -> Swim::Render::ParticleFacing&
					{
						return emitter.Desc.Facing;
					},
					{ .Choices = { "Camera", "Velocity", "Upright", "Flat", "Emitter" } })
				.Field(
					"Stretch",
					[](ParticleEmitter& emitter) -> float&
					{
						return emitter.Desc.Stretch;
					},
					{ .Tooltip = "Longer the faster they are.", .Min = 0.0, .Step = 0.005, .OnlyWhen = "Facing", .OnlyValues = { "Velocity" } })
				.Field(
					"From",
					[](ParticleEmitter& emitter) -> Swim::Render::ParticleShape&
					{
						return emitter.Desc.Shape;
					},
					{ .Tooltip = "The shape they come out of.", .Choices = { "Point", "Sphere", "Box", "Disc" } })
				.Field(
					"Extent",
					[](ParticleEmitter& emitter) -> std::array<float, 3>&
					{
						return emitter.Desc.ShapeExtent;
					},
					{ .Tooltip = "Radius in X, or half of each side of a box.", .Min = 0.0, .Step = 0.01, .OnlyWhen = "From", .OnlyValues = { "Sphere", "Box", "Disc" } })
				.Field(
					"SurfaceOnly",
					[](ParticleEmitter& emitter) -> bool&
					{
						return emitter.Desc.SurfaceOnly;
					},
					{ .OnlyWhen = "From", .OnlyValues = { "Sphere", "Box", "Disc" } })
				.Field(
					"Aim",
					[](ParticleEmitter& emitter) -> Swim::Render::ParticleDirection&
					{
						return emitter.Desc.DirectionMode;
					},
					{ .Choices = { "Direction", "Outward", "Inward" } })
				.Field(
					"Drag",
					[](ParticleEmitter& emitter) -> float&
					{
						return emitter.Desc.Drag;
					},
					{ .Tooltip = "How the air slows them.", .Min = 0.0, .Step = 0.01 })
				.Property(
					"Color",
					[](const ParticleEmitter& emitter)
					{
						return ColorAt(emitter.Desc.ColorOverLife, false);
					},
					[](ParticleEmitter& emitter, const glm::vec4& value)
					{
						SetColorAt(emitter.Desc.ColorOverLife, false, value);
					},
					{ .Tooltip = "At birth.", .Min = 0.0, .Flags = FieldFlags::Color })
				.Property(
					"EndColor",
					[](const ParticleEmitter& emitter)
					{
						return ColorAt(emitter.Desc.ColorOverLife, true);
					},
					[](ParticleEmitter& emitter, const glm::vec4& value)
					{
						SetColorAt(emitter.Desc.ColorOverLife, true, value);
					},
					{ .Tooltip = "At the end of their life.", .Min = 0.0, .Flags = FieldFlags::Color })
				.Property(
					"MiddleTime",
					[](const ParticleEmitter& emitter)
					{
						return emitter.Desc.ColorOverLife.KeyCount > 2 ? emitter.Desc.ColorOverLife.Times[1] : 0.0f;
					},
					[](ParticleEmitter& emitter, const float& value)
					{
						SetMiddleTime(emitter.Desc.ColorOverLife, value);
					},
					{ .Tooltip = "When they have the middle color, 0 to 1 of their life. 0: straight from the first to the last.", .Min = 0.0, .Max = 0.99, .Step = 0.01 })
				.Property(
					"MiddleColor",
					[](const ParticleEmitter& emitter)
					{
						const auto& gradient = emitter.Desc.ColorOverLife;
						const auto& color = gradient.Colors[gradient.KeyCount > 2 ? 1 : 0];
						return glm::vec4(color[0], color[1], color[2], color[3]);
					},
					[](ParticleEmitter& emitter, const glm::vec4& value)
					{
						if (emitter.Desc.ColorOverLife.KeyCount > 2)
						{
							emitter.Desc.ColorOverLife.Colors[1] = { value.r, value.g, value.b, value.a };
						}
					},
					{ .Tooltip = "At the time above.", .Min = 0.0, .Flags = FieldFlags::Color })
				.Property(
					"StartSize",
					[](const ParticleEmitter& emitter)
					{
						return emitter.Desc.SizeOverLife.Values[0];
					},
					[](ParticleEmitter& emitter, const float& value)
					{
						SetSizeAt(emitter.Desc.SizeOverLife, false, value);
					},
					{ .Tooltip = "Times their size, at birth.", .Min = 0.0, .Step = 0.01 })
				.Property(
					"EndSize",
					[](const ParticleEmitter& emitter)
					{
						return emitter.Desc.SizeOverLife.Values[emitter.Desc.SizeOverLife.KeyCount - 1];
					},
					[](ParticleEmitter& emitter, const float& value)
					{
						SetSizeAt(emitter.Desc.SizeOverLife, true, value);
					},
					{ .Tooltip = "Times their size, at the end of their life.", .Min = 0.0, .Step = 0.01 })
				.Property(
					"Turn",
					[](const ParticleEmitter& emitter)
					{
						return glm::degrees(glm::vec2(emitter.Desc.RotationMin, emitter.Desc.RotationMax));
					},
					[](ParticleEmitter& emitter, const glm::vec2& range)
					{
						emitter.Desc.RotationMin = glm::radians(std::min(range.x, range.y));
						emitter.Desc.RotationMax = glm::radians(std::max(range.x, range.y));
					},
					{ .Tooltip = "How far they are turned at birth, degrees.", .Step = 1.0 })
				.Property(
					"TurnSpeed",
					[](const ParticleEmitter& emitter)
					{
						return glm::degrees(glm::vec2(emitter.Desc.AngularVelocityMin, emitter.Desc.AngularVelocityMax));
					},
					[](ParticleEmitter& emitter, const glm::vec2& range)
					{
						emitter.Desc.AngularVelocityMin = glm::radians(std::min(range.x, range.y));
						emitter.Desc.AngularVelocityMax = glm::radians(std::max(range.x, range.y));
					},
					{ .Tooltip = "Slowest and fastest, degrees per second.", .Step = 0.5 })
				.Field(
					"Collision",
					[](ParticleEmitter& emitter) -> bool&
					{
						return emitter.Desc.Collision;
					},
					{ .Tooltip = "They land on a flat ground at the height below." })
				.Field(
					"GroundHeight",
					[](ParticleEmitter& emitter) -> float&
					{
						return emitter.Desc.GroundHeight;
					},
					{ .Step = 0.01, .OnlyWhen = "Collision", .OnlyValues = { "true" } })
				.Field(
					"Bounce",
					[](ParticleEmitter& emitter) -> float&
					{
						return emitter.Desc.Restitution;
					},
					{ .Min = 0.0, .Max = 1.0, .OnlyWhen = "Collision", .OnlyValues = { "true" }, .Flags = FieldFlags::Slider })
				.Field(
					"Friction",
					[](ParticleEmitter& emitter) -> float&
					{
						return emitter.Desc.Friction;
					},
					{ .Tooltip = "Of their speed along the ground, lost with each bounce.", .Min = 0.0, .Max = 1.0, .OnlyWhen = "Collision", .OnlyValues = { "true" }, .Flags = FieldFlags::Slider })
				.Field(
					"Seed",
					[](ParticleEmitter& emitter) -> std::uint32_t&
					{
						return emitter.Desc.Seed;
					},
					{ .Tooltip = "Another number, other particles." })
				.OnChanged(
					[](const TypeContext& context, entt::entity entity)
					{
						auto& emitter = context.Target.GetRegistry().get<ParticleEmitter>(entity);

						if (glm::length(glm::vec3(emitter.Desc.Direction[0], emitter.Desc.Direction[1], emitter.Desc.Direction[2])) < 1.0e-4f)
						{
							emitter.Desc.Direction = { 0.0f, 1.0f, 0.0f };
						}

						if (emitter.Desc.Blend == Swim::Render::ParticleBlendMode::AlphaBlend)
						{
							emitter.Desc.Capacity = std::min(emitter.Desc.Capacity, Swim::Render::MaxSortedParticles);
						}

						if (emitter.Desc.Duration > 0.0f)
						{
							std::erase_if(emitter.Desc.Bursts,
								[&emitter](const Swim::Render::ParticleBurst& burst)
								{
									return burst.Time >= emitter.Desc.Duration;
								});
						}

						++emitter.Revision;
					});
			static_assert(std::is_same_v<decltype(ParticleEmitter::Desc), Particles>);
		}

		// Played, the scene hands over to a scene that is code.
		struct GameSceneSetting
		{
			std::string Scene;
		};

		void RegisterSettings(TypeRegistry& types)
		{
			types.Setting<GameSceneSetting>("Game Scene", { .Category = "Scene" })
				.Field("Scene", &GameSceneSetting::Scene,
					{ .Tooltip = "When this scene is played, the scene of this name in the game's C++ takes over (types.SceneClass). Empty: it is played as it is." })
				.OnApply(
					[](const TypeContext& context, const GameSceneSetting& setting)
					{
						if (context.Running && !setting.Scene.empty())
						{
							LoadingScreen::CoverAtOnce(); // There is nothing to see here first.
							context.Target.DispatchCommand("load \"" + setting.Scene + "\"");
						}
					});
			types.Setting<SceneSky>("Sky", { .Category = "Scene" })
				.Field("ShowSky", &SceneSky::ShowSky)
				.Field("Zenith", &SceneSky::Zenith, { .Min = 0.0, .Flags = FieldFlags::Color })
				.Field("Horizon", &SceneSky::Horizon, { .Min = 0.0, .Flags = FieldFlags::Color })
				.Field("Ground", &SceneSky::Ground, { .Min = 0.0, .Flags = FieldFlags::Color })
				.Field("Intensity", &SceneSky::Intensity, { .Tooltip = "Also how brightly the sky lights the scene.", .Min = 0.0, .Step = 0.01 })
				.Field("SunSize", &SceneSky::SunSize, { .Tooltip = "Larger is a smaller, sharper sun.", .Min = 1.0, .Max = 4000.0, .Step = 1.0 })
				.Field("GroundFalloff", &SceneSky::GroundFalloff, { .Tooltip = "Larger puts the ground's colour right under the horizon.", .Min = 0.1, .Max = 200.0, .Step = 0.05 })
				.Field("OwnGround", &SceneSky::OwnGround, { .Tooltip = "Show another colour below the horizon than the one that lights the scene." })
				.Field("GroundSeen", &SceneSky::GroundSeen, { .Min = 0.0, .OnlyWhen = "OwnGround", .OnlyValues = { "true" }, .Flags = FieldFlags::Color })
				.Field("Light", &SceneSky::Light, { .Tooltip = "How brightly the sky lights the scene, without changing how it looks.", .Min = 0.0, .Step = 0.01 })
				.Field("Clouds", &SceneSky::Clouds, { .Min = 0.0, .Max = 1.0, .Flags = FieldFlags::Slider })
				.Field("Picture", &SceneSky::Picture,
					{ .Tooltip = "A sky from a file: six square faces side by side, right, left, up, down, ahead (-Z) and behind.", .Extensions = ".png .jpg .jpeg .webp" })
				.Field("PictureLight", &SceneSky::PictureLight, { .Tooltip = "How bright the picture is.", .Min = 0.0, .Step = 0.01 })
				.Field("Background", &SceneSky::Background,
					{ .Min = 0.0, .OnlyWhen = "ShowSky", .OnlyValues = { "false" }, .Flags = FieldFlags::Color })
				.Field("Fog", &SceneSky::Fog)
				.Field("FogDensity", &SceneSky::FogDensity, { .Min = 0.0, .Max = 1.0, .Step = 0.0005, .OnlyWhen = "Fog", .OnlyValues = { "true" } })
				.Field("FogColor", &SceneSky::FogColor, { .Min = 0.0, .OnlyWhen = "Fog", .OnlyValues = { "true" }, .Flags = FieldFlags::Color })
				.Field("FogSunColor", &SceneSky::FogSunColor, { .Tooltip = "Toward the sun.", .Min = 0.0, .OnlyWhen = "Fog", .OnlyValues = { "true" }, .Flags = FieldFlags::Color })
				.Field("FogHeightFalloff", &SceneSky::FogHeightFalloff, { .Tooltip = "Thinner the higher up. 0: the same everywhere.", .Min = 0.0, .Step = 0.002, .OnlyWhen = "Fog", .OnlyValues = { "true" } })
				.Field("FogBaseHeight", &SceneSky::FogBaseHeight, { .Step = 0.05, .OnlyWhen = "Fog", .OnlyValues = { "true" } })
				.Field("FogStart", &SceneSky::FogStart, { .Tooltip = "Metres from the camera.", .Min = 0.0, .Step = 0.1, .OnlyWhen = "Fog", .OnlyValues = { "true" } })
				.Field("FogReach", &SceneSky::FogReach, { .Tooltip = "Metres after which it gets no thicker; the sky is fogged this much.", .Min = 1.0, .Step = 1.0, .OnlyWhen = "Fog", .OnlyValues = { "true" } })
				.OnApply(
					[](const TypeContext& context, const SceneSky& sky)
					{
						RenderSettings* settings = SettingsOf(context.Target);

						if (!settings)
						{
							return;
						}

						settings->SkyBackground = sky.ShowSky;
						settings->ClearColor = ToArray(sky.Background);
						settings->Sky.ZenithColor = { sky.Zenith.r, sky.Zenith.g, sky.Zenith.b };
						settings->Sky.HorizonColor = { sky.Horizon.r, sky.Horizon.g, sky.Horizon.b };
						settings->Sky.GroundColor = { sky.Ground.r, sky.Ground.g, sky.Ground.b };
						settings->Sky.Intensity = sky.Intensity;
						settings->Sky.SunSharpness = sky.SunSize;
						settings->Sky.GroundFalloff = sky.GroundFalloff;
						settings->SkyBackgroundGround.reset();

						if (sky.OwnGround)
						{
							settings->SkyBackgroundGround = ToArray(sky.GroundSeen);
						}

						settings->EnvironmentIntensity = sky.Light;
						settings->SkyClouds.Cover = sky.Clouds;
						settings->SkyCubemapIntensity = sky.PictureLight;

						if (context.Content)
						{
							context.Content->SetSkyPicture(sky.Picture.Path);
						}

						auto& fog = settings->ScreenSpace.Fog;
						fog.Enabled = sky.Fog;
						fog.Density = sky.FogDensity;
						fog.Color = ToArray(sky.FogColor);
						fog.SunColor = ToArray(sky.FogSunColor);
						fog.HeightFalloff = sky.FogHeightFalloff;
						fog.BaseHeight = sky.FogBaseHeight;
						fog.StartDistance = sky.FogStart;
						fog.MaxDistance = std::max(sky.FogReach, sky.FogStart + 0.01f);
					});

			types.Setting<SceneLookSettings>("Look", { .Category = "Scene" })
				.Field("AutoExposure", &SceneLookSettings::AutoExposure)
				.Field("FixedExposure", &SceneLookSettings::FixedExposure,
					{ .Tooltip = "EV100, as on a light meter: larger is darker.", .Min = -16.0, .Max = 24.0, .Step = 0.02, .OnlyWhen = "AutoExposure", .OnlyValues = { "false" } })
				.Field("ToneCurve", &SceneLookSettings::ToneCurve, { .Tooltip = "How what is too bright for a screen is shown.", .Choices = { "Clamp", "Reinhard", "Filmic", "Neutral" } })
				.Field("Exposure", &SceneLookSettings::Exposure, { .Tooltip = "Stops brighter or darker.", .Min = -16.0, .Max = 16.0, .Step = 0.02 })
				.Field("Bloom", &SceneLookSettings::Bloom, { .Min = 0.0, .Max = 1.0, .Step = 0.002, .Flags = FieldFlags::Slider })
				.Field("BloomThreshold", &SceneLookSettings::BloomThreshold, { .Tooltip = "How bright something has to be to bloom.", .Min = 0.0, .Max = 100.0, .Step = 0.01 })
				.Field("Contrast", &SceneLookSettings::Contrast, { .Min = 0.2, .Max = 2.0, .Flags = FieldFlags::Slider })
				.Field("Saturation", &SceneLookSettings::Saturation, { .Min = 0.0, .Max = 2.0, .Flags = FieldFlags::Slider })
				.Field("Vignette", &SceneLookSettings::Vignette, { .Min = 0.0, .Max = 1.0, .Flags = FieldFlags::Slider })
				.Field("Ambient", &SceneLookSettings::Ambient, { .Tooltip = "Light from everywhere, on top of the sky's.", .Min = 0.0, .Flags = FieldFlags::Color })
				.Field("MinimumLight", &SceneLookSettings::MinimumLight, { .Tooltip = "No surface gets darker than this.", .Min = 0.0, .Max = 1.0, .Step = 0.002 })
				.OnApply(
					[](const TypeContext& context, const SceneLookSettings& look)
					{
						RenderSettings* settings = SettingsOf(context.Target);

						if (!settings)
						{
							return;
						}

						using Swim::Render::ExposureMode;
						settings->Post.Exposure.Mode = look.AutoExposure ? ExposureMode::Automatic : ExposureMode::Manual;
						settings->Post.Exposure.ManualEv100 = look.FixedExposure;
						settings->Post.Exposure.Compensation = look.Exposure;
						settings->Post.ToneMap.Operator = look.ToneCurve;
						settings->Post.Bloom.Threshold = look.BloomThreshold;
						settings->Post.Bloom.Enabled = look.Bloom > 0.0f;
						settings->Post.Bloom.Intensity = look.Bloom;
						settings->Post.Grading.Contrast = look.Contrast;
						settings->Post.Grading.Saturation = look.Saturation;
						settings->Effects.Vignette = look.Vignette;
						settings->Ambient = ToArray(look.Ambient);
						settings->MinimumLight = look.MinimumLight;
					});
		}

		void RegisterAssets(TypeRegistry& types)
		{
			types.Asset<MaterialAsset>("Material", { .Category = "Rendering", .File = std::string(MaterialExtension) })
				.Field("BaseColor", &MaterialAsset::BaseColor, { .Min = 0.0, .Flags = FieldFlags::Color })
				.Field("Metallic", &MaterialAsset::Metallic, { .Min = 0.0, .Max = 1.0, .Flags = FieldFlags::Slider })
				.Field("Roughness", &MaterialAsset::Roughness, { .Min = 0.0, .Max = 1.0, .Flags = FieldFlags::Slider })
				.Field("Emissive", &MaterialAsset::Emissive, { .Min = 0.0, .Flags = FieldFlags::Color })
				.Field("EmissiveStrength", &MaterialAsset::EmissiveStrength, { .Tooltip = "Above 1 it blooms.", .Min = 0.0, .Step = 0.05 })
				.Field("Surface", &MaterialAsset::Surface, { .Choices = { "Opaque", "Transparent", "Cut Out" } })
				.Field("AlphaCutoff", &MaterialAsset::AlphaCutoff,
					{ .Tooltip = "Where the picture's alpha is less, there is nothing.", .Min = 0.0, .Max = 1.0, .OnlyWhen = "Surface", .OnlyValues = { "Cut Out" }, .Flags = FieldFlags::Slider })
				.Field("DoubleSided", &MaterialAsset::DoubleSided)
				.Field("Pattern", &MaterialAsset::Pattern, { .Choices = { "None", "Checker", "Grid" } })
				.Field("PatternColor", &MaterialAsset::PatternColor,
					{ .Min = 0.0, .OnlyWhen = "Pattern", .OnlyValues = { "Checker", "Grid" }, .Flags = FieldFlags::Color })
				.Field("PatternCells", &MaterialAsset::PatternCells,
					{ .Tooltip = "Across the mesh's texture.", .Min = 1.0, .Max = 64.0, .Step = 0.1, .OnlyWhen = "Pattern", .OnlyValues = { "Checker", "Grid" } })
				.Field("BaseColorTexture", &MaterialAsset::BaseColorTexture, { .Tooltip = "A picture times the base colour, in place of the pattern.", .Extensions = ".png .jpg .jpeg .webp" })
				.Field("NormalTexture", &MaterialAsset::NormalTexture, { .Extensions = ".png .jpg .jpeg .webp" })
				.Field("NormalStrength", &MaterialAsset::NormalStrength, { .Min = 0.0, .Max = 4.0, .Step = 0.01 })
				.Field("SurfaceTexture", &MaterialAsset::SurfaceTexture, { .Tooltip = "As glTF has it: occlusion in red, roughness in green, metal in blue. Times the numbers above.", .Extensions = ".png .jpg .jpeg .webp" })
				.Field("EmissiveTexture", &MaterialAsset::EmissiveTexture, { .Tooltip = "Times the emissive colour.", .Extensions = ".png .jpg .jpeg .webp" })
				.Field("OcclusionStrength", &MaterialAsset::OcclusionStrength, { .Min = 0.0, .Max = 1.0, .Flags = FieldFlags::Slider })
				.Field("Unlit", &MaterialAsset::Unlit, { .Tooltip = "Shows its emissive colour alone: no light or shadow falls on it." })
				.Field("Sampling", &MaterialAsset::Sampling,
					{ .Tooltip = "Pixels: hard edges, for pixel art. Atlas: many small pictures in one that must not run into each other.", .Choices = { "Smooth", "Pixels", "Atlas" } })
				.Field("Rain", &MaterialAsset::Rain,
					{ .Tooltip = "How rain shows on it. World: puddles and rivulets, for what stands still. Body: a wet sheen, for what moves.", .Choices = { "None", "World", "Body" } })
				.Field("Kind", &MaterialAsset::Kind,
					{ .Tooltip = "Water moves by itself. Land lies on the ground without its tile showing. Car Paint has flakes and another colour at its edges.", .Choices = { "Standard", "Water", "Land", "Car Paint" } })
				.Field("WaterFlow", &MaterialAsset::WaterFlow, { .Tooltip = "Metres per second.", .Step = 0.05, .OnlyWhen = "Kind", .OnlyValues = { "Water" } })
				.Field("LandTile", &MaterialAsset::LandTile, { .Tooltip = "Metres to one tile.", .Min = 0.1, .Step = 0.1, .OnlyWhen = "Kind", .OnlyValues = { "Land" } })
				.Field("PaintEdge", &MaterialAsset::PaintEdge,
					{ .Tooltip = "The colour where a panel turns away from the eye.", .Min = 0.0, .OnlyWhen = "Kind", .OnlyValues = { "Car Paint" }, .Flags = FieldFlags::Color })
				.Field("PaintFlake", &MaterialAsset::PaintFlake,
					{ .Tooltip = "How much metal flake.", .Min = 0.0, .Max = 1.0, .OnlyWhen = "Kind", .OnlyValues = { "Car Paint" }, .Flags = FieldFlags::Slider });
		}

	} // namespace

	void Rotator::Update(double dt)
	{
		if (Transform* transform = GetTransform())
		{
			const glm::quat turn = EulerToQuat(DegreesPerSecond * static_cast<float>(dt));
			transform->SetRotation(glm::normalize(InWorld ? turn * transform->GetRotation() : transform->GetRotation() * turn));
		}
	}

	int Oscillator::Init()
	{
		if (const Transform* transform = GetTransform())
		{
			home = transform->GetPosition();
		}

		return 0;
	}

	void Oscillator::Update(double dt)
	{
		time += dt;

		if (Transform* transform = GetTransform(); transform && Seconds > 0.0f)
		{
			const double turn = time / static_cast<double>(Seconds) + static_cast<double>(Phase);
			transform->SetPosition(home + Travel * static_cast<float>(std::sin(turn * 6.283185307179586)));
		}
	}

	void RegisterEngineTypes(TypeRegistry& types)
	{
		RegisterComponents(types);
		RegisterUiTypes(types);
		RegisterSettings(types);
		RegisterAssets(types);

		RegisterSceneBehaviors(types);
		types.Behavior<Rotator>("Rotator", { .Category = "Motion", .Tooltip = "Turns the entity.", .Motion = true })
			.Field("DegreesPerSecond", &Rotator::DegreesPerSecond, { .Step = 0.5 })
			.Field("InWorld", &Rotator::InWorld, { .Tooltip = "About the world's axes rather than its own." });
		types.Behavior<Oscillator>("Oscillator", { .Category = "Motion", .Tooltip = "Moves the entity to and fro.", .Motion = true })
			.Field("Travel", &Oscillator::Travel, { .Tooltip = "Metres to each side.", .Step = 0.01 })
			.Field("Seconds", &Oscillator::Seconds, { .Tooltip = "There and back.", .Min = 0.01, .Step = 0.02 })
			.Field("Phase", &Oscillator::Phase, { .Min = 0.0, .Max = 1.0, .Flags = FieldFlags::Slider });
	}

	entt::entity ResolveEntity(const Scene& scene, EntityRef reference)
	{
		return reference.Id == 0 ? entt::entity(entt::null) : scene.FindEntityBySerializedId(SerializedEntityId{ reference.Id });
	}

	bool ReadComponent(const TypeRegistry& types, const EntityRecord& entity, std::string_view name, void* out)
	{
		const ComponentRecord* record = entity.Find(name);
		const TypeDesc* type = types.Find(name);

		if (!record || !type)
		{
			return false;
		}

		if (record->Version < type->Options.Version && type->Options.Upgrade)
		{
			ValueObject fields = record->Fields;
			type->Options.Upgrade(record->Version, fields);
			type->Write(out, fields);
		}
		else
		{
			type->Write(out, record->Fields);
		}

		return true;
	}

	glm::mat4 GetWorldMatrix(const SceneDocument& document, const EntityRecord& entity)
	{
		static const auto types = []
		{
			auto made = std::make_unique<TypeRegistry>();
			RegisterEngineTypes(*made);
			return made;
		}();
		glm::mat4 world(1.0f);

		for (const EntityRecord* at = &entity; at; at = at->Parent ? document.Find(at->Parent) : nullptr)
		{
			Transform transform;

			if (ReadComponent(*types, *at, "Transform", &transform))
			{
				world = glm::scale(glm::translate(glm::mat4(1.0f), transform.GetPosition()) * glm::mat4_cast(transform.GetRotation()), transform.GetScale()) * world;
			}
		}

		return world;
	}

	void UpdateSceneWorld(Scene& scene, double seconds)
	{
		UpdateSceneSun(scene);
		ApplySeas(scene);
		UpdateSceneUi(scene, static_cast<float>(seconds));
	}

	void UpdateSceneSun(Scene& scene)
	{
		RenderSettings* settings = SettingsOf(scene);

		if (!settings)
		{
			return;
		}

		auto& registry = scene.GetRegistry();

		for (const auto [entity, light, transform] : registry.view<Light, Transform>().each())
		{
			if (light.Kind != LightKind::Directional || !light.Enabled)
			{
				continue;
			}

			const glm::vec3 toSun = transform.GetWorldRotation(registry) * glm::vec3(0.0f, 0.0f, 1.0f);
			settings->Sky.SunDirection = { toSun.x, toSun.y, toSun.z };
			settings->ScreenSpace.Fog.SunDirection = { -toSun.x, -toSun.y, -toSun.z };
			// The disc: the light's colour, bright enough to bloom, or what the entity says.
			const auto* disc = registry.try_get<SunDisc>(entity);
			const glm::vec3 seen = disc ? disc->Color * disc->Brightness : light.Color * 12.0f;
			settings->Sky.SunColor = { seen.r, seen.g, seen.b };
			return;
		}

		settings->Sky.SunColor = { 0.0f, 0.0f, 0.0f };
	}

} // namespace Engine
