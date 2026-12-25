#include "Engine/Systems/Physics/Backends/PhysX/PhysXBackendFactory.h"
#if SWIM_ENABLE_JOLT_BACKEND
#include "Engine/Systems/Physics/Backends/Jolt/JoltBackendFactory.h"
#endif
#include "Tests/Fixtures/PhysicsBackendContract.h"
#include "Tests/Framework/Test.h"
#include "Tests/Suites/Engine/HeadlessEngine.h"

#include <memory>
#include <stdexcept>
#include <string>

SWIM_TEST("Physics.PhysXBackend", "FactoryProducesTheNamedBackend")
{
	std::unique_ptr<Engine::IPhysicsBackend> backend = Engine::CreatePhysXBackend();
	SWIM_REQUIRE(backend != nullptr);
	SWIM_CHECK_EQUAL(std::string(backend->GetName()), std::string("PhysX"));
}

// PhysX allows one foundation in a process. Each case owns its backend and lets go of it, or no
// later case could start an engine.
SWIM_TEST("Physics.PhysXBackend", "WorldLifecycleContract")
{
	const std::unique_ptr<Engine::IPhysicsBackend> backend = Engine::CreatePhysXBackend();
	SWIM_REQUIRE(backend != nullptr);
	Engine::Tests::RunPhysicsWorldLifecycleContract(*backend);
}

SWIM_TEST("Physics.PhysXBackend", "SceneQueryContract")
{
	const std::unique_ptr<Engine::IPhysicsBackend> backend = Engine::CreatePhysXBackend();
	SWIM_REQUIRE(backend != nullptr);
	Engine::Tests::RunPhysicsSceneQueryContract(*backend);
}

SWIM_TEST("Physics.PhysXBackend", "SimulationContract")
{
	const std::unique_ptr<Engine::IPhysicsBackend> backend = Engine::CreatePhysXBackend();
	SWIM_REQUIRE(backend != nullptr);
	Engine::Tests::RunPhysicsSimulationContract(*backend);
}

SWIM_TEST("Physics.PhysXBackend", "TriggerContract")
{
	const std::unique_ptr<Engine::IPhysicsBackend> backend = Engine::CreatePhysXBackend();
	SWIM_REQUIRE(backend != nullptr);
	Engine::Tests::RunPhysicsTriggerContract(*backend);
}

SWIM_TEST("Physics.PhysXBackend", "SharedShapeContract")
{
	const std::unique_ptr<Engine::IPhysicsBackend> backend = Engine::CreatePhysXBackend();
	SWIM_REQUIRE(backend != nullptr);
	Engine::Tests::RunPhysicsSharedShapeContract(*backend);
}

SWIM_TEST("Physics.PhysXBackend", "InFlightWriteContract")
{
	const std::unique_ptr<Engine::IPhysicsBackend> backend = Engine::CreatePhysXBackend();
	SWIM_REQUIRE(backend != nullptr);
	Engine::Tests::RunPhysicsInFlightWriteContract(*backend);
}

SWIM_TEST("Physics.PhysXBackend", "ContactEventContract")
{
	const std::unique_ptr<Engine::IPhysicsBackend> backend = Engine::CreatePhysXBackend();
	SWIM_REQUIRE(backend != nullptr);
	Engine::Tests::RunPhysicsContactEventContract(*backend);
}

SWIM_TEST("Physics.PhysXBackend", "FloaterContract")
{
	const std::unique_ptr<Engine::IPhysicsBackend> backend = Engine::CreatePhysXBackend();
	SWIM_REQUIRE(backend != nullptr);
	Engine::Tests::RunPhysicsFloaterContract(*backend);
}

SWIM_TEST("Physics.PhysXBackend", "ConstraintContract")
{
	const std::unique_ptr<Engine::IPhysicsBackend> backend = Engine::CreatePhysXBackend();
	SWIM_REQUIRE(backend != nullptr);
	Engine::Tests::RunPhysicsConstraintContract(*backend);
}

SWIM_TEST("Physics.PhysXBackend", "RagdollContract")
{
	const std::unique_ptr<Engine::IPhysicsBackend> backend = Engine::CreatePhysXBackend();
	SWIM_REQUIRE(backend != nullptr);
	Engine::Tests::RunPhysicsRagdollContract(*backend);
}

SWIM_TEST("Physics.PhysXBackend", "BuoyancyContract")
{
	const std::unique_ptr<Engine::IPhysicsBackend> backend = Engine::CreatePhysXBackend();
	SWIM_REQUIRE(backend != nullptr);
	Engine::Tests::RunPhysicsBuoyancyContract(*backend);
}

#if SWIM_ENABLE_JOLT_BACKEND
SWIM_TEST("Physics.PhysXBackend", "BuoyancyRidesWavesLikeJolt")
{
	const std::unique_ptr<Engine::IPhysicsBackend> backend = Engine::CreatePhysXBackend();
	SWIM_REQUIRE(backend != nullptr);
	const auto physx = Engine::Tests::RunPhysicsWaveRide(*backend);
	const auto jolt = Engine::CreateJoltBackend();
	SWIM_REQUIRE(jolt != nullptr);
	const auto reference = Engine::Tests::RunPhysicsWaveRide(*jolt);
	SWIM_REQUIRE_EQUAL(physx.size(), reference.size());

	for (std::size_t i = 0; i < physx.size(); ++i)
	{
		SWIM_CHECK(std::abs(physx[i] - reference[i]) < 0.1f);
	}
}
#endif

SWIM_TEST("Physics.PhysXBackend", "AnEngineWithoutPhysicsStopsCleanlyAndTheNextOneStarts")
{
	const auto start = []
	{
		return std::make_unique<Swim::Tests::HeadlessEngine>(
			[](Engine::SceneSystem& scenes)
			{
				scenes.RegisterSceneType<Engine::Scene>("Empty");
			},
			"Empty");
	};

	{
		const std::unique_ptr<Engine::IPhysicsBackend> taken = Engine::CreatePhysXBackend();
		SWIM_REQUIRE(taken->Initialize(1));
		const auto engine = start();
		SWIM_CHECK(!engine->Started());
		SWIM_CHECK(!engine->Tick(2));
		bool refused = false;

		try
		{
			engine->Scene();
		}
		catch (const std::runtime_error&)
		{
			refused = true;
		}

		SWIM_CHECK(refused);
	}

	const auto engine = start();
	SWIM_CHECK(engine->Started());
	SWIM_CHECK(engine->Tick(2));
}
