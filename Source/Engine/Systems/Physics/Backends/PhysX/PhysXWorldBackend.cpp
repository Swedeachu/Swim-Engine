#include "PhysXWorldBackend.h"

#include "Engine/Systems/Physics/Backends/PhysX/Callbacks/PhysXSimulationEventCallback.h"
#include "Engine/Systems/Physics/Backends/PhysX/Filters/PhysXLayerQueryFilter.h"
#include "Engine/Systems/Physics/Backends/PhysX/Internal/PhysXPhysicsUtils.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <unordered_set>
#include <vector>

namespace Engine
{

	using namespace PhysXPhysicsDetail;

	PhysXWorldBackend::PhysXWorldBackend(physx::PxPhysics& physicsRef, physx::PxCpuDispatcher& dispatcherRef, PhysicsWorldDesc desc)
		: physics(physicsRef), dispatcher(dispatcherRef), worldDesc(desc)
	{}

	PhysXWorldBackend::~PhysXWorldBackend()
	{
		if (scene && simulating)
		{
			scene->fetchResults(true);
			simulating = false;
		}

		FlushPendingDestroy();

		constraints.ForEach(
			[&](ConstraintHandle handle, ConstraintRecord& record)
			{
				(void)handle;

				if (record.Joint)
				{
					record.Joint->release();
					record.Joint = nullptr;
				}
			});

		bodies.ForEach(
			[&](BodyHandle handle, BodyRecord& record)
			{
				(void)handle;
				ReleaseActor(record.Actor);
				record.Actor = nullptr;
			});
		bodies.Reset();
		actorHandles.clear();

		// Shape records are pure descriptions now; the PxShape instances they
		// produced were owned by, and died with, their actors above.
		shapes.Reset();
		shapeHandles.clear();

		materials.ForEach(
			[&](PhysicsMaterialHandle handle, physx::PxMaterial*& material)
			{
				(void)handle;

				if (material)
				{
					material->release();
					material = nullptr;
				}

			});
		materials.Reset();

		collisionEvents.clear();
		triggerEvents.clear();
		scene.reset();
		eventCallback.reset();
	}

	bool PhysXWorldBackend::Initialize()
	{
		if (scene)
		{
			return true;
		}

		eventCallback = std::make_unique<SimulationEventCallback>(*this);

		// PhysX copies the constant block into the scene, but it keeps pointing at
		// the caller's memory until createScene returns, so the source has to
		// outlive this call. Keeping it a member also documents the policy.
		filterShaderConstants.ReportPersistedContacts = worldDesc.EnablePersistedCollisionEvents ? 1u : 0u;

		physx::PxSceneDesc desc(physics.getTolerancesScale());
		desc.gravity = ToPx(worldDesc.Gravity);
		desc.cpuDispatcher = &dispatcher;
		desc.filterShader = SwimSimulationFilterShader;
		desc.filterShaderData = &filterShaderConstants;
		desc.filterShaderDataSize = sizeof(filterShaderConstants);
		desc.simulationEventCallback = eventCallback.get();

		if (worldDesc.EnableContinuousCollisionDetection)
		{
			desc.flags |= physx::PxSceneFlag::eENABLE_CCD;
		}

		physx::PxScene* createdScene = physics.createScene(desc);

		if (!createdScene)
		{
			eventCallback.reset();
			return false;
		}

		scene.reset(createdScene);
		return true;
	}

	PhysicsMaterialHandle PhysXWorldBackend::CreateMaterial(const PhysicsMaterialDesc& desc)
	{
		if (!(desc.StaticFriction >= 0.0f) || !(desc.DynamicFriction >= 0.0f)
			|| !(desc.Restitution >= 0.0f && desc.Restitution <= 1.0f)
			|| !std::isfinite(desc.StaticFriction) || !std::isfinite(desc.DynamicFriction) || !std::isfinite(desc.Restitution))
		{
			return {};
		}

		physx::PxMaterial* material = physics.createMaterial(desc.StaticFriction, desc.DynamicFriction, desc.Restitution);

		if (!material)
		{
			return {};
		}

		return materials.Insert(material);
	}

	void PhysXWorldBackend::DestroyMaterial(PhysicsMaterialHandle material)
	{
		physx::PxMaterial* pxMaterial = nullptr;

		if (materials.Remove(material, pxMaterial) && pxMaterial)
		{
			pxMaterial->release();
		}
	}

	bool PhysXWorldBackend::IsMaterialValid(PhysicsMaterialHandle material) const
	{
		return materials.IsValid(material);
	}

	physx::PxShape* PhysXWorldBackend::CreateInstancedShape(const ShapeRecord& record) const
	{
		physx::PxMaterial* const* materialPtr = materials.Get(record.Material);

		if (!materialPtr || !*materialPtr)
		{
			return nullptr;
		}

		const ShapeDesc& desc = record.Desc;
		physx::PxShape* shape = nullptr;

		// Exclusive shapes: each body owns its instance, so per-body filter data
		// and flags can never disturb another body built from the same handle.
		switch (desc.Type)
		{
			case ShapeType::Box:
			{
				const glm::vec3 extents = desc.Box.HalfExtents;

				if (!IsFiniteVec3(extents) || !(extents.x > 0.0f) || !(extents.y > 0.0f) || !(extents.z > 0.0f))
				{
					return nullptr;
				}

				shape = physics.createShape(physx::PxBoxGeometry(extents.x, extents.y, extents.z), **materialPtr, true);
				break;
			}
			case ShapeType::Sphere:
			{
				if (!(desc.Sphere.Radius > 0.0f) || !std::isfinite(desc.Sphere.Radius))
				{
					return nullptr;
				}

				shape = physics.createShape(physx::PxSphereGeometry(desc.Sphere.Radius), **materialPtr, true);
				break;
			}
			case ShapeType::Capsule:
			{
				if (!(desc.Capsule.Radius > 0.0f) || !(desc.Capsule.HalfHeight >= 0.0f)
					|| !std::isfinite(desc.Capsule.Radius) || !std::isfinite(desc.Capsule.HalfHeight))
				{
					return nullptr;
				}

				shape = physics.createShape(physx::PxCapsuleGeometry(desc.Capsule.Radius, desc.Capsule.HalfHeight), **materialPtr, true);
				break;
			}
			case ShapeType::ConvexMesh:
			{
				const auto& points = desc.Mesh.ConvexPoints;

				if (points.size() < 4 || points.size() > 255 || !std::all_of(points.begin(), points.end(), IsFiniteVec3))
				{
					return nullptr;
				}

				physx::PxConvexMeshDesc hull;
				hull.points.count = static_cast<physx::PxU32>(points.size());
				hull.points.stride = sizeof(glm::vec3);
				hull.points.data = points.data();
				hull.flags = physx::PxConvexFlag::eCOMPUTE_CONVEX;
				const physx::PxCookingParams cooking(physics.getTolerancesScale());
				physx::PxConvexMesh* mesh = PxCreateConvexMesh(cooking, hull, physics.getPhysicsInsertionCallback());

				if (!mesh)
				{
					return nullptr;
				}

				shape = physics.createShape(physx::PxConvexMeshGeometry(mesh), **materialPtr, true);
				mesh->release(); // The shape holds its own reference.
				break;
			}
			case ShapeType::TriangleMesh:
			{
				// Mesh cooking is intentionally an asset-compiler responsibility. The
				// generic descriptor reserves this path; backend cooked payload binding
				// lands with the collision-cooking checklist rather than synchronously
				// cooking source geometry here.
				return nullptr;
			}
		}

		if (!shape)
		{
			return nullptr;
		}

		physx::PxTransform localPose = ToPx(desc.LocalPose);

		if (desc.Type == ShapeType::Capsule)
		{
			// PhysX capsules are X-aligned; Swim's generic capsule is Y-up.
			const physx::PxQuat yUp(physx::PxHalfPi, physx::PxVec3(0.0f, 0.0f, 1.0f));
			localPose.q = localPose.q * yUp;
		}

		shape->setLocalPose(localPose);

		if (desc.IsTrigger)
		{
			shape->setFlag(physx::PxShapeFlag::eSIMULATION_SHAPE, false);
			shape->setFlag(physx::PxShapeFlag::eTRIGGER_SHAPE, true);
		}
		else
		{
			shape->setFlag(physx::PxShapeFlag::eSIMULATION_SHAPE, true);
			shape->setFlag(physx::PxShapeFlag::eTRIGGER_SHAPE, false);
		}

		return shape;
	}

	ShapeHandle PhysXWorldBackend::CreateShape(const ShapeDesc& desc, PhysicsMaterialHandle material)
	{
		physx::PxMaterial* const* materialPtr = materials.Get(material);

		if (!materialPtr || !*materialPtr || !IsValidPose(desc.LocalPose))
		{
			return {};
		}

		ShapeRecord record{};
		record.Desc = desc;
		record.Material = material;

		// Validate the description now rather than at first use, so an
		// unbuildable shape fails where the caller asked for it.
		physx::PxShape* probe = CreateInstancedShape(record);

		if (!probe)
		{
			return {};
		}

		probe->release();

		return shapes.Insert(record);
	}

	void PhysXWorldBackend::DestroyShape(ShapeHandle shape)
	{
		ShapeRecord removed{};
		shapes.Remove(shape, removed);
	}

	bool PhysXWorldBackend::IsShapeValid(ShapeHandle shape) const
	{
		return shapes.IsValid(shape);
	}

	BodyHandle PhysXWorldBackend::CreateBody(const BodyDesc& desc)
	{
		// PhysX forbids touching the scene between simulate() and fetchResults().
		// Reject the call rather than letting PhysX raise its own error, so both
		// backends report the same in-flight write contract.
		if (!scene || simulating || !IsValidPose(desc.Pose))
		{
			return {};
		}

		const ShapeRecord* shapeRecord = shapes.Get(desc.Shape);

		if (!shapeRecord)
		{
			return {};
		}

		if (desc.Motion != MotionType::Static)
		{
			if (!(desc.Mass > 0.0f) || !std::isfinite(desc.Mass)
				|| !(desc.LinearDamping >= 0.0f) || !(desc.AngularDamping >= 0.0f)
				|| !std::isfinite(desc.LinearDamping) || !std::isfinite(desc.AngularDamping))
			{
				return {};
			}
		}

		if ((desc.HasInitialLinearVelocity && !IsFiniteVec3(desc.InitialLinearVelocity))
			|| (desc.HasInitialAngularVelocity && !IsFiniteVec3(desc.InitialAngularVelocity)))
		{
			return {};
		}

		physx::PxRigidActor* actor = nullptr;
		physx::PxRigidDynamic* dynamic = nullptr;
		const physx::PxTransform pose = ToPx(desc.Pose);

		if (desc.Motion == MotionType::Static)
		{
			actor = physics.createRigidStatic(pose);
		}
		else
		{
			dynamic = physics.createRigidDynamic(pose);

			if (!dynamic)
			{
				return {};
			}

			dynamic->setRigidBodyFlag(physx::PxRigidBodyFlag::eKINEMATIC, desc.Motion == MotionType::Kinematic);
			dynamic->setRigidBodyFlag(physx::PxRigidBodyFlag::eENABLE_CCD,
				worldDesc.EnableContinuousCollisionDetection && desc.Motion == MotionType::Dynamic);
			dynamic->setActorFlag(physx::PxActorFlag::eDISABLE_GRAVITY, !desc.UseGravity);
			dynamic->setLinearDamping(desc.LinearDamping);
			dynamic->setAngularDamping(desc.AngularDamping);
			actor = dynamic;
		}

		if (!actor)
		{
			return {};
		}

		// Instantiate this body's own shape. Filter data is per-body state, so it
		// must never be written onto a template that other bodies also use.
		physx::PxShape* instancedShape = CreateInstancedShape(*shapeRecord);

		if (!instancedShape)
		{
			ReleaseActor(actor);
			return {};
		}

		physx::PxFilterData filterData;
		filterData.word0 = desc.Collision.Layer;
		filterData.word1 = desc.Collision.Mask;
		instancedShape->setSimulationFilterData(filterData);
		instancedShape->setQueryFilterData(filterData);

		if (!actor->attachShape(*instancedShape))
		{
			std::cerr << "PhysXWorldBackend::CreateBody | attachShape failed\n";
			instancedShape->release();
			ReleaseActor(actor);
			return {};
		}

		// The actor now holds the only remaining reference, so dropping the
		// creation reference ties the shape's lifetime to its body.
		instancedShape->release();
		shapeHandles.emplace(instancedShape, desc.Shape);

		if (desc.Motion == MotionType::Dynamic && dynamic)
		{
			if (!physx::PxRigidBodyExt::setMassAndUpdateInertia(*dynamic, desc.Mass))
			{
				std::cerr << "PhysXWorldBackend::CreateBody | setMassAndUpdateInertia failed\n";
			}
		}

		scene->addActor(*actor);

		if (dynamic)
		{
			if (desc.HasInitialLinearVelocity)
			{
				dynamic->setLinearVelocity(ToPx(desc.InitialLinearVelocity), true);
			}

			if (desc.HasInitialAngularVelocity)
			{
				dynamic->setAngularVelocity(ToPx(desc.InitialAngularVelocity), true);
			}

			if (desc.Motion == MotionType::Dynamic)
			{
				if (desc.StartAwake)
				{
					dynamic->wakeUp();
				}
				else
				{
					dynamic->putToSleep();
				}
			}
		}

		const BodyHandle handle = bodies.Insert(BodyRecord{ actor, desc.Shape, instancedShape, desc.UserData });
		actorHandles.emplace(actor, handle);
		return handle;
	}

	void PhysXWorldBackend::DestroyBody(BodyHandle body)
	{
		DestroyConstraintsOf(body); // A joint must not outlive either of its actors.
		BodyRecord record{};

		if (!bodies.Remove(body, record) || !record.Actor)
		{
			return;
		}

		actorHandles.erase(record.Actor);

		if (simulating)
		{
			pendingDestroy.push_back(record.Actor);
			return;
		}

		ReleaseActor(record.Actor);
	}

	bool PhysXWorldBackend::IsBodyValid(BodyHandle body) const
	{
		return bodies.IsValid(body);
	}

	bool PhysXWorldBackend::SetBodyPose(BodyHandle body, const PhysicsPose& pose, bool autowake)
	{
		if (simulating || !IsValidPose(pose))
		{
			return false;
		}

		BodyRecord* record = bodies.Get(body);

		if (!record || !record->Actor)
		{
			return false;
		}

		record->Actor->setGlobalPose(ToPx(pose), autowake);
		return true;
	}

	bool PhysXWorldBackend::SetKinematicTarget(BodyHandle body, const PhysicsPose& pose)
	{
		if (simulating || !IsValidPose(pose))
		{
			return false;
		}

		BodyRecord* record = bodies.Get(body);
		physx::PxRigidDynamic* dynamic = record && record->Actor ? record->Actor->is<physx::PxRigidDynamic>() : nullptr;

		if (!dynamic || !dynamic->getRigidBodyFlags().isSet(physx::PxRigidBodyFlag::eKINEMATIC))
		{
			return false;
		}

		dynamic->setKinematicTarget(ToPx(pose));
		return true;
	}

	bool PhysXWorldBackend::GetBodyPose(BodyHandle body, PhysicsPose& pose) const
	{
		const BodyRecord* record = bodies.Get(body);

		if (!record || !record->Actor)
		{
			return false;
		}

		pose = ToEngine(record->Actor->getGlobalPose());
		return true;
	}

	bool PhysXWorldBackend::AddForce(BodyHandle body, const glm::vec3& force, ForceMode mode, bool autowake)
	{
		if (simulating || !IsFiniteVec3(force))
		{
			return false;
		}

		BodyRecord* record = bodies.Get(body);
		physx::PxRigidDynamic* dynamic = record && record->Actor ? record->Actor->is<physx::PxRigidDynamic>() : nullptr;

		if (!dynamic || dynamic->getRigidBodyFlags().isSet(physx::PxRigidBodyFlag::eKINEMATIC))
		{
			return false;
		}

		dynamic->addForce(ToPx(force), ToPx(mode), autowake);
		return true;
	}

	bool PhysXWorldBackend::AddForceAtPosition(BodyHandle body, const glm::vec3& force, const glm::vec3& position, ForceMode mode, bool autowake)
	{
		if (simulating || !IsFiniteVec3(force) || !IsFiniteVec3(position) || (mode != ForceMode::Force && mode != ForceMode::Impulse))
		{
			return false;
		}

		BodyRecord* record = bodies.Get(body);
		physx::PxRigidDynamic* dynamic = record && record->Actor ? record->Actor->is<physx::PxRigidDynamic>() : nullptr;

		if (!dynamic || dynamic->getRigidBodyFlags().isSet(physx::PxRigidBodyFlag::eKINEMATIC))
		{
			return false;
		}

		physx::PxRigidBodyExt::addForceAtPos(*dynamic, ToPx(force), ToPx(position), ToPx(mode), autowake);
		return true;
	}

	bool PhysXWorldBackend::SetLinearVelocity(BodyHandle body, const glm::vec3& velocity, bool autowake)
	{
		if (simulating || !IsFiniteVec3(velocity))
		{
			return false;
		}

		BodyRecord* record = bodies.Get(body);
		physx::PxRigidDynamic* dynamic = record && record->Actor ? record->Actor->is<physx::PxRigidDynamic>() : nullptr;

		if (!dynamic)
		{
			return false;
		}

		dynamic->setLinearVelocity(ToPx(velocity), autowake);
		return true;
	}

	bool PhysXWorldBackend::SetAngularVelocity(BodyHandle body, const glm::vec3& velocity, bool autowake)
	{
		if (simulating || !IsFiniteVec3(velocity))
		{
			return false;
		}

		BodyRecord* record = bodies.Get(body);
		physx::PxRigidDynamic* dynamic = record && record->Actor ? record->Actor->is<physx::PxRigidDynamic>() : nullptr;

		if (!dynamic)
		{
			return false;
		}

		dynamic->setAngularVelocity(ToPx(velocity), autowake);
		return true;
	}

	bool PhysXWorldBackend::GetLinearVelocity(BodyHandle body, glm::vec3& velocity) const
	{
		const BodyRecord* record = bodies.Get(body);
		const physx::PxRigidDynamic* dynamic = record && record->Actor ? record->Actor->is<physx::PxRigidDynamic>() : nullptr;

		if (!dynamic)
		{
			return false;
		}

		velocity = ToGlm(dynamic->getLinearVelocity());
		return true;
	}

	bool PhysXWorldBackend::GetMass(BodyHandle body, float& mass) const
	{
		const BodyRecord* record = bodies.Get(body);
		const physx::PxRigidDynamic* dynamic = record && record->Actor ? record->Actor->is<physx::PxRigidDynamic>() : nullptr;

		if (!dynamic || dynamic->getRigidBodyFlags().isSet(physx::PxRigidBodyFlag::eKINEMATIC) || !(dynamic->getMass() > 0.0f))
		{
			return false;
		}

		mass = dynamic->getMass();
		return true;
	}

	bool PhysXWorldBackend::GetAngularVelocity(BodyHandle body, glm::vec3& velocity) const
	{
		const BodyRecord* record = bodies.Get(body);
		const physx::PxRigidDynamic* dynamic = record && record->Actor ? record->Actor->is<physx::PxRigidDynamic>() : nullptr;

		if (!dynamic)
		{
			return false;
		}

		velocity = ToGlm(dynamic->getAngularVelocity());
		return true;
	}

	void PhysXWorldBackend::BeginSimulation(float dt)
	{
		if (!scene || simulating || !(dt > 0.0f) || !std::isfinite(dt))
		{
			return;
		}

		FlushPendingDestroy();
		collisionEvents.clear();
		triggerEvents.clear();
		scene->simulate(dt);
		simulating = true;
	}

	bool PhysXWorldBackend::FetchResults(bool block)
	{
		if (!scene || !simulating)
		{
			return true;
		}

		const bool finished = scene->fetchResults(block);

		if (finished)
		{
			simulating = false;
			FlushPendingDestroy();
		}

		return finished;
	}

	bool PhysXWorldBackend::Raycast(const glm::vec3& origin, const glm::vec3& direction, float maxDistance, RaycastHit& hit, CollisionLayer filter) const
	{
		if (!scene || simulating || !IsFiniteVec3(origin) || !IsValidDirection(direction, maxDistance))
		{
			return false;
		}

		const glm::vec3 unitDirection = glm::normalize(direction);
		LayerQueryFilter queryFilter(filter, physx::PxQueryHitType::eBLOCK);
		const physx::PxQueryFilterData queryData(
			physx::PxQueryFlag::eSTATIC | physx::PxQueryFlag::eDYNAMIC | physx::PxQueryFlag::ePREFILTER);
		physx::PxRaycastBuffer buffer;

		if (!scene->raycast(ToPx(origin), ToPx(unitDirection), maxDistance, buffer,
			physx::PxHitFlag::eDEFAULT, queryData, &queryFilter) || !buffer.hasBlock)
		{
			return false;
		}

		const physx::PxRaycastHit& pxHit = buffer.block;
		hit.Body = ResolveBody(pxHit.actor);
		hit.Shape = ResolveShape(pxHit.shape);
		hit.Position = ToGlm(pxHit.position);
		hit.Normal = ToGlm(pxHit.normal);
		hit.Distance = pxHit.distance;
		hit.UserData = ResolveUserData(hit.Body);
		return hit.Body && hit.Shape;
	}

	bool PhysXWorldBackend::Sweep(const ShapeDesc& shape, const PhysicsPose& pose, const glm::vec3& direction, float maxDistance, SweepHit& hit, CollisionLayer filter) const
	{
		if (!scene || simulating || !IsValidPose(pose) || !IsValidPose(shape.LocalPose) || !IsValidDirection(direction, maxDistance))
		{
			return false;
		}

		const glm::vec3 unitDirection = glm::normalize(direction);
		physx::PxTransform queryPose = ToPx(pose) * ToPx(shape.LocalPose);
		LayerQueryFilter queryFilter(filter, physx::PxQueryHitType::eBLOCK);
		const physx::PxQueryFilterData queryData(
			physx::PxQueryFlag::eSTATIC | physx::PxQueryFlag::eDYNAMIC | physx::PxQueryFlag::ePREFILTER);
		physx::PxSweepBuffer buffer;

		auto executeSweep = [&](const physx::PxGeometry& geometry)
		{
			return scene->sweep(geometry, queryPose, ToPx(unitDirection), maxDistance, buffer,
				physx::PxHitFlag::eDEFAULT, queryData, &queryFilter);
		};

		bool status = false;

		switch (shape.Type)
		{
			case ShapeType::Box:
			{
				const glm::vec3 extents = shape.Box.HalfExtents;

				if (!IsFiniteVec3(extents) || !(extents.x > 0.0f) || !(extents.y > 0.0f) || !(extents.z > 0.0f))
				{
					return false;
				}

				const physx::PxBoxGeometry geometry(extents.x, extents.y, extents.z);
				status = executeSweep(geometry);
				break;
			}
			case ShapeType::Sphere:
			{
				if (!(shape.Sphere.Radius > 0.0f) || !std::isfinite(shape.Sphere.Radius))
				{
					return false;
				}

				const physx::PxSphereGeometry geometry(shape.Sphere.Radius);
				status = executeSweep(geometry);
				break;
			}
			case ShapeType::Capsule:
			{
				if (!(shape.Capsule.Radius > 0.0f) || !(shape.Capsule.HalfHeight >= 0.0f)
					|| !std::isfinite(shape.Capsule.Radius) || !std::isfinite(shape.Capsule.HalfHeight))
				{
					return false;
				}

				const physx::PxQuat yUp(physx::PxHalfPi, physx::PxVec3(0.0f, 0.0f, 1.0f));
				queryPose.q = queryPose.q * yUp;
				const physx::PxCapsuleGeometry geometry(shape.Capsule.Radius, shape.Capsule.HalfHeight);
				status = executeSweep(geometry);
				break;
			}
			case ShapeType::ConvexMesh:
			case ShapeType::TriangleMesh:
			{
				return false;
			}
		}

		if (!status || !buffer.hasBlock)
		{
			return false;
		}

		const physx::PxSweepHit& pxHit = buffer.block;
		hit.Body = ResolveBody(pxHit.actor);
		hit.Shape = ResolveShape(pxHit.shape);
		hit.Position = ToGlm(pxHit.position);
		hit.Normal = ToGlm(pxHit.normal);
		hit.Distance = pxHit.distance;
		hit.UserData = ResolveUserData(hit.Body);
		return hit.Body && hit.Shape;
	}

	std::size_t PhysXWorldBackend::Overlap(const ShapeDesc& shape, const PhysicsPose& pose, std::span<OverlapHit> hits, CollisionLayer filter) const
	{
		if (!scene || simulating || hits.empty() || !IsValidPose(pose) || !IsValidPose(shape.LocalPose))
		{
			return 0;
		}

		physx::PxTransform queryPose = ToPx(pose) * ToPx(shape.LocalPose);
		const std::size_t maxPhysXHits = static_cast<std::size_t>(std::numeric_limits<physx::PxU32>::max());
		const std::size_t requestedHitCount = std::min(hits.size(), maxPhysXHits);
		std::vector<physx::PxOverlapHit> pxHits(requestedHitCount);
		physx::PxOverlapBuffer buffer(pxHits.data(), static_cast<physx::PxU32>(pxHits.size()));
		LayerQueryFilter queryFilter(filter, physx::PxQueryHitType::eTOUCH);
		const physx::PxQueryFilterData queryData(
			physx::PxQueryFlag::eSTATIC | physx::PxQueryFlag::eDYNAMIC
			| physx::PxQueryFlag::ePREFILTER | physx::PxQueryFlag::eNO_BLOCK);

		auto executeOverlap = [&](const physx::PxGeometry& geometry)
		{
			return scene->overlap(geometry, queryPose, buffer, queryData, &queryFilter);
		};

		bool status = false;

		switch (shape.Type)
		{
			case ShapeType::Box:
			{
				const glm::vec3 extents = shape.Box.HalfExtents;

				if (!IsFiniteVec3(extents) || !(extents.x > 0.0f) || !(extents.y > 0.0f) || !(extents.z > 0.0f))
				{
					return 0;
				}

				const physx::PxBoxGeometry geometry(extents.x, extents.y, extents.z);
				status = executeOverlap(geometry);
				break;
			}
			case ShapeType::Sphere:
			{
				if (!(shape.Sphere.Radius > 0.0f) || !std::isfinite(shape.Sphere.Radius))
				{
					return 0;
				}

				const physx::PxSphereGeometry geometry(shape.Sphere.Radius);
				status = executeOverlap(geometry);
				break;
			}
			case ShapeType::Capsule:
			{
				if (!(shape.Capsule.Radius > 0.0f) || !(shape.Capsule.HalfHeight >= 0.0f)
					|| !std::isfinite(shape.Capsule.Radius) || !std::isfinite(shape.Capsule.HalfHeight))
				{
					return 0;
				}

				const physx::PxQuat yUp(physx::PxHalfPi, physx::PxVec3(0.0f, 0.0f, 1.0f));
				queryPose.q = queryPose.q * yUp;
				const physx::PxCapsuleGeometry geometry(shape.Capsule.Radius, shape.Capsule.HalfHeight);
				status = executeOverlap(geometry);
				break;
			}
			case ShapeType::ConvexMesh:
			case ShapeType::TriangleMesh:
			{
				return 0;
			}
		}

		if (!status)
		{
			return 0;
		}

		// One generic OverlapHit identifies a (body, shape) pair. Collapse touches
		// that resolve to the same pair so both backends report the same hit set.
		std::unordered_set<std::uint64_t> emittedPairs;
		const physx::PxU32 touchCount = buffer.getNbAnyHits();
		std::size_t outputCount = 0;

		for (physx::PxU32 i = 0; i < touchCount && outputCount < hits.size(); ++i)
		{
			const physx::PxOverlapHit& pxHit = buffer.getAnyHit(i);
			const BodyHandle body = ResolveBody(pxHit.actor);

			if (!body)
			{
				continue;
			}

			const ShapeHandle shape = ResolveShape(pxHit.shape);
			const std::uint64_t pairKey = (static_cast<std::uint64_t>(body.Index) << 48u)
				^ (static_cast<std::uint64_t>(body.Generation) << 32u)
				^ (static_cast<std::uint64_t>(shape.Index) << 16u)
				^ static_cast<std::uint64_t>(shape.Generation);

			if (!emittedPairs.insert(pairKey).second)
			{
				continue;
			}

			OverlapHit& output = hits[outputCount++];
			output.Body = body;
			output.Shape = shape;
			output.UserData = ResolveUserData(body);
		}

		return outputCount;
	}

	physx::PxVec3 PhysXWorldBackend::ToPx(const glm::vec3& value)
	{
		return physx::PxVec3(value.x, value.y, value.z);
	}

	glm::vec3 PhysXWorldBackend::ToGlm(const physx::PxVec3& value)
	{
		return glm::vec3(value.x, value.y, value.z);
	}

	physx::PxQuat PhysXWorldBackend::ToPx(const glm::quat& value)
	{
		const glm::quat normalized = glm::normalize(value);
		return physx::PxQuat(normalized.x, normalized.y, normalized.z, normalized.w);
	}

	glm::quat PhysXWorldBackend::ToGlm(const physx::PxQuat& value)
	{
		return glm::quat(value.w, value.x, value.y, value.z);
	}

	physx::PxTransform PhysXWorldBackend::ToPx(const PhysicsPose& pose)
	{
		return physx::PxTransform(ToPx(pose.Position), ToPx(pose.Rotation));
	}

	PhysicsPose PhysXWorldBackend::ToEngine(const physx::PxTransform& pose)
	{
		return PhysicsPose{ ToGlm(pose.p), ToGlm(pose.q) };
	}

	physx::PxForceMode::Enum PhysXWorldBackend::ToPx(ForceMode mode)
	{
		switch (mode)
		{
			case ForceMode::Force: return physx::PxForceMode::eFORCE;
			case ForceMode::Impulse: return physx::PxForceMode::eIMPULSE;
			case ForceMode::VelocityChange: return physx::PxForceMode::eVELOCITY_CHANGE;
			case ForceMode::Acceleration: return physx::PxForceMode::eACCELERATION;
		}

		return physx::PxForceMode::eFORCE;
	}

	BodyHandle PhysXWorldBackend::ResolveBody(const physx::PxActor* actor) const
	{
		if (!actor)
		{
			return {};
		}

		const physx::PxRigidActor* rigidActor = actor->is<physx::PxRigidActor>();

		if (!rigidActor)
		{
			return {};
		}

		const auto it = actorHandles.find(rigidActor);
		return it != actorHandles.end() ? it->second : BodyHandle{};
	}

	ShapeHandle PhysXWorldBackend::ResolveShape(const physx::PxShape* shape) const
	{
		const auto it = shapeHandles.find(shape);
		return it != shapeHandles.end() ? it->second : ShapeHandle{};
	}

	std::uint64_t PhysXWorldBackend::ResolveUserData(BodyHandle body) const
	{
		const BodyRecord* record = bodies.Get(body);
		return record ? record->UserData : 0;
	}

	void PhysXWorldBackend::FlushPendingDestroy()
	{
		if (simulating)
		{
			return;
		}

		// Joints first: they hold on to the actors about to go.
		for (physx::PxJoint* joint : pendingJointRelease)
		{
			joint->release();
		}

		pendingJointRelease.clear();

		if (pendingDestroy.empty())
		{
			return;
		}

		for (physx::PxRigidActor* actor : pendingDestroy)
		{
			ReleaseActor(actor);
		}

		pendingDestroy.clear();
	}

	void PhysXWorldBackend::ReleaseActor(physx::PxRigidActor* actor)
	{
		if (!actor)
		{
			return;
		}

		// Each body owns its shape instances, so their handle mappings die with
		// the actor rather than lingering for the lifetime of the world.
		const physx::PxU32 shapeCount = actor->getNbShapes();

		if (shapeCount > 0)
		{
			std::vector<physx::PxShape*> attachedShapes(shapeCount, nullptr);
			const physx::PxU32 written = actor->getShapes(attachedShapes.data(), shapeCount);

			for (physx::PxU32 i = 0; i < written; ++i)
			{
				shapeHandles.erase(attachedShapes[i]);
			}
		}

		if (physx::PxScene* owner = actor->getScene())
		{
			owner->removeActor(*actor);
		}

		actor->release();
	}

} // namespace Engine
