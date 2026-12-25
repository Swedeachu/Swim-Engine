#include "Tests/Fixtures/TemporaryFolder.h"
#include "Tests/Framework/Test.h"

#include "Engine/Jobs/HelperTasks.h"
#include "Engine/Runtime/Procedural/FlatMesh.h"
#include "Engine/Runtime/Procedural/SurfaceTextures.h"

#include <atomic>
#include <stdexcept>

using namespace Engine::Procedural;

namespace
{

	SWIM_TEST("Engine.Procedural", "AMeshIsTheSameOutOfItsFile")
	{
		const Swim::Tests::TemporaryFolder folder;
		FlatMesh mesh;
		mesh.Box({ 1.0f, 2.0f, 3.0f }, { 0.5f, 0.1f, 0.7f }, Basis({ 1, 1, 0 }, { 0, 1, 0 }), 3);
		mesh.Cylinder({ 0, 0, 0 }, { 0, 1, 0 }, 0.4f, 1.0f, 12, 5, 200, true);
		SWIM_CHECK(mesh.Save(folder.Get() / "a.flatmesh"));

		FlatMesh read;
		SWIM_REQUIRE(read.Load(folder.Get() / "a.flatmesh"));
		SWIM_REQUIRE(read.Vertices().size() == mesh.Vertices().size());
		bool same = true;

		for (std::size_t i = 0; i < mesh.Vertices().size(); ++i)
		{
			const auto& a = mesh.Vertices()[i];
			const auto& b = read.Vertices()[i];
			same = same && a.Position == b.Position && a.Normal == b.Normal && a.Swatch == b.Swatch;
		}

		SWIM_CHECK(same);

		// Which sides are round is kept as well.
		mesh.RecomputeNormals();
		read.RecomputeNormals();
		SWIM_CHECK(mesh.Vertices().back().Normal == read.Vertices().back().Normal);

		std::filesystem::resize_file(folder.Get() / "a.flatmesh", 100);
		SWIM_CHECK(!read.Load(folder.Get() / "a.flatmesh"));
		SWIM_CHECK(read.Vertices().empty());
	}

	SWIM_TEST("Engine.Procedural", "SwatchesAreTheSameOutOfTheirFile")
	{
		const Swim::Tests::TemporaryFolder folder;
		const std::vector<SwatchPaint> paints{ { { 0.52f * 0.92f, 0.1f, 1.0f / 3.0f }, 0.22f, 0.7f, { 2.0f, 0.0f, 0.1f }, Grain::Rust, 0.5f }, { { 0.1f, 0.2f, 0.3f } } };
		SWIM_CHECK(SaveSwatches(folder.Get() / "a.swatches", paints));
		const auto read = LoadSwatches(folder.Get() / "a.swatches");
		SWIM_REQUIRE(read.size() == paints.size());
		SWIM_CHECK(read[0].Color == paints[0].Color && read[0].Emissive == paints[0].Emissive && read[0].Pattern == Grain::Rust && read[0].Coat == 0.5f);
		SWIM_CHECK(LoadSwatches(folder.Get() / "none.swatches").empty());
	}

	SWIM_TEST("Engine.Jobs", "HelpersOfAModuleThatEndedGiveUp")
	{
		std::atomic<int> ran{ 0 };
		Swim::Jobs::ForEachTask(40, [&](int) { Swim::Jobs::ForEachTask(3, [&](int) { ++ran; }); });
		SWIM_CHECK_EQUAL(ran.load(), 120);

		bool told = false;
		Swim::Jobs::AtShutdown([&] { told = true; });
		Swim::Jobs::StopWork();
		SWIM_CHECK(told);
		bool threw = false;

		try
		{
			Swim::Jobs::ForEachTask(4, [&](int) { ++ran; });
		}
		catch (const std::runtime_error&)
		{
			threw = true;
		}

		SWIM_CHECK(threw);

		// Another module's go on.
		static constinit Swim::Jobs::HelperOwner other;
		Swim::Jobs::Detail::ForEachTask(other, 4, [&](int) { ++ran; }, 0);
		SWIM_CHECK_EQUAL(ran.load(), 124);
		Swim::Jobs::ResumeWork();
		Swim::Jobs::ForEachTask(1, [&](int) { ++ran; });
		SWIM_CHECK_EQUAL(ran.load(), 125);
	}

} // namespace
