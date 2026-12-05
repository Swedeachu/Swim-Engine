// Cuts between replay clips with a shared asset cache: warmed ahead of the cut (pre-roll),
// the cut frame resolves nothing and every entity is drawn at once; without pre-roll the cut
// still never waits, and the late entities appear a few frames later. Late meshes and textures,
// in either order, across a cut and a Trim, always end drawn with their real textures. An
// offscreen poster renders textured while the main view plays, which it leaves alone.
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/EngineConfig.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Resources/BindlessResourceTable.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"
#include "Engine/Systems/Renderer/Runtime/RenderDevice.h"
#include "Engine/Systems/Replay/EditOps.h"
#include "Engine/Systems/Replay/EditThumbnails.h"
#include "Engine/Systems/Replay/ReplayRecorder.h"
#include "Engine/Systems/Replay/ReplaySequence.h"
#include "Engine/Systems/Replay/Runtime/ReplayAssetCache.h"
#include "Engine/Systems/Replay/Runtime/ReplayOffscreenRenderer.h"
#include "Engine/Systems/Replay/Runtime/SceneReplayPresenter.h"
#include "Engine/Systems/Replay/Runtime/SceneReplaySource.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/Scene/SceneSystem.h"
#include "Engine/Systems/Tooling/Json.h"
#include "Engine/SwimEngine.h"
#include "Tests/Fixtures/SmokeBackend.h"
#include "Tests/Framework/Test.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace
{

	class PrerollScene : public Engine::Scene
	{

	  public:
		using Scene::Scene;
	};

	struct ShaderDirectoryOverride
	{
		ShaderDirectoryOverride() { _putenv_s("SWIM_SHADER_DIR", SWIM_RUNTIME_SHADER_DIR); }

		~ShaderDirectoryOverride() { _putenv_s("SWIM_SHADER_DIR", ""); }
	};

	// count mesh nodes, each with its own sphere (distinct bytes, so distinct assets).
	class SpheresSource : public Swim::Replay::IReplayCaptureSource
	{

	  public:
		SpheresSource(std::uint32_t count, std::uint32_t seed, double lateAt = 0.0) : Count(count), Seed(seed), LateAt(lateAt) {}

		void Capture(Swim::Replay::ReplayCapture& capture) override
		{
			for (std::uint32_t i = 0; i < Count; ++i)
			{
				// With LateAt, the second half appears only then (just after a cut to the start).
				if (LateAt > 0.0 && i >= Count / 2 && capture.GetTime() < LateAt)
				{
					continue;
				}

				Swim::Replay::NodeState& node = capture.Node(10 + i);
				node.Kind = capture.Name("mesh");
				node.Pose.Position = { static_cast<float>(i) - 0.5f * static_cast<float>(Count), 1.0f, 0.0f };

				if (Meshes.size() <= i)
				{
					const auto segments = 48 + Seed * 16 + i * 4;
					Meshes.push_back(Engine::ReplayAssets::EncodeMesh(Engine::ProceduralMeshes::MakeSphere(0.4f, segments, segments / 2)));
				}

				node.Assets = { capture.Asset(Swim::Replay::AssetKind::Mesh, "", Meshes[i]) };
			}
		}

		std::uint32_t Count;
		std::uint32_t Seed;
		double LateAt = 0.0;
		std::vector<std::vector<std::uint8_t>> Meshes;
	};

	void Record(const std::filesystem::path& path, std::uint32_t count, std::uint32_t seed, double lateAt = 0.0)
	{
		SpheresSource source(count, seed, lateAt);
		Swim::Replay::ReplayRecorder recorder;
		SWIM_REQUIRE(recorder.Start(path, {}));
		recorder.AddSource(source);

		for (int frame = 0; frame <= 20; ++frame)
		{
			recorder.Capture(frame * 0.1);
		}

		SWIM_REQUIRE(recorder.Stop());
	}

	struct CutResult
	{
		double CutMs = 0.0;	  // Main-thread replay work on the cut frame.
		double WorstMs = 0.0; // ...on any frame.
		std::uint64_t NotReadyAtAdd = 0;
		std::uint64_t Added = 0;
		std::size_t LateAfter = 0; // Late entities 30 frames after the cut.
		std::uint64_t NotReadyAfter = 0; // NotReadyAtAdd 30 frames after the cut (later entities too).
		bool ReadyBeforeCut = false;	 // GetReadiness of the next player on the frame before the cut.
		int Prerolls = 0;
		std::uint32_t OverBudget = 0;
	};

	// Plays A then B through a sequence, one presenter per player as a client does, with a
	// shared asynchronous cache; preroll warms B's assets a second ahead of the cut.
	CutResult PlayCut(Engine::SwimEngine& engine, const std::filesystem::path& folder, bool preroll, double budgetMs,
		const char* second = "b.swrp", double ahead = 0.0)
	{
		Engine::Scene& scene = *engine.GetSceneSystem()->GetActiveScene();
		Engine::ReplayAssetCacheDesc cacheDesc;
		cacheDesc.Render = *scene.GetRenderServices();
		cacheDesc.BudgetMs = budgetMs;
		auto cache = std::make_shared<Engine::ReplayAssetCache>(cacheDesc);
		Swim::Replay::SequencePlayer sequence;
		sequence.SetRoot(folder);
		sequence.GetSequence().Items = { { "a", "a.swrp", {}, 0.0, 2.0, {} }, { "b", second, {}, 0.0, 2.0, {} } };
		sequence.Changed();
		CutResult result;

		if (preroll)
		{
			sequence.SetPreroll(1.0,
				[&](Swim::Replay::ReplayPlayer& next, const Swim::Replay::SequenceItem&)
				{
					if (ahead > 0.0)
					{
						cache->Warm(next, Engine::ReplayWarmDesc{ .Ahead = ahead });
					}
					else
					{
						cache->Warm(next);
					}

					++result.Prerolls;
				});
		}

		std::unique_ptr<Engine::SceneReplayPresenter> presenter;
		Swim::Replay::ReplayPlayer* showing = nullptr;
		sequence.Play();
		int cutFrame = -1;
		using Clock = std::chrono::steady_clock;

		for (int frame = 0; frame < 200; ++frame)
		{
			const auto start = Clock::now();
			const Swim::Replay::SequenceView& view = sequence.Update(1.0 / 60.0);
			cache->Update();

			if (view.Next && view.NextIndex == 1 && view.PrimaryIndex == 0)
			{
				result.ReadyBeforeCut = cache->GetReadiness(*view.Next).IsReady();
			}
			const bool cut = view.Primary && view.Primary != showing;

			if (cut)
			{
				presenter.reset(); // The old presenter lets go of its assets; the cache keeps them.
				Engine::SceneReplayPresenterDesc desc;
				desc.Scene = &scene;
				desc.Render = *scene.GetRenderServices();
				desc.Player = view.Primary;
				desc.Cache = cache;
				presenter = std::make_unique<Engine::SceneReplayPresenter>(desc);
				view.Primary->ResetPresented();
				showing = view.Primary;
			}

			if (presenter && showing)
			{
				showing->Present(*presenter);
				presenter->Update();
			}

			const double ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
			result.WorstMs = std::max(result.WorstMs, ms);

			if (cut && view.PrimaryIndex == 1)
			{
				cutFrame = frame;
				result.CutMs = ms;
				result.NotReadyAtAdd = presenter->GetStats().NotReadyAtAdd;
				result.Added = presenter->GetStats().Added;
			}

			if (cutFrame >= 0 && frame == cutFrame + 30)
			{
				result.LateAfter = presenter->GetStats().Late;
				result.NotReadyAfter = presenter->GetStats().NotReadyAtAdd;
			}

			SWIM_REQUIRE(engine.Tick());
		}

		SWIM_CHECK(cutFrame > 0);
		result.OverBudget = cache->GetStats().OverBudgetFrames;
		presenter.reset();
		cache->Release();
		return result;
	}

	void RunPreroll(Engine::GraphicsBackend backend)
	{
		const ShaderDirectoryOverride shaders;
		const auto folder = std::filesystem::temp_directory_path() / "swim-preroll-smoke";
		std::error_code ignored;
		std::filesystem::remove_all(folder, ignored);
		std::filesystem::create_directories(folder);
		Record(folder / "a.swrp", 4, 0);
		Record(folder / "b.swrp", 12, 1);
		Record(folder / "c.swrp", 12, 2, 0.3); // Half its spheres appear 0.3 s after the cut.

		Engine::EngineConfig config;
		config.Graphics = backend;
		config.Present = Engine::PresentMode::Headless;
		config.Render = true;
		config.Validation = true;
		config.Audio = Engine::AudioOutput::Off;
		config.PlatformInput = false;
		config.UserConfigFile.clear();
		config.FixedFrameDelta = 1.0 / 60.0;
		config.Window.Width = 320;
		config.Window.Height = 180;
		auto engine = std::make_unique<Engine::SwimEngine>(config);
		engine->GetSceneSystem()->RegisterSceneType<PrerollScene>("Preroll");
		engine->GetSceneSystem()->SetStartupScene("Preroll");
		SWIM_REQUIRE(engine->Start() == 0);
		SWIM_REQUIRE(engine->GetSceneSystem()->GetActiveScene()->GetRenderServices()->HasRenderer());
		engine->GetCameraSystem()->GetCamera().SetPosition({ 0.0f, 2.0f, 12.0f });
		constexpr double budget = 4.0;

		// Pre-rolled: everything resident at the cut, nothing resolved on the cut frame.
		const CutResult warm = PlayCut(*engine, folder, true, budget);
		SWIM_CHECK_EQUAL(warm.Prerolls, 1);
		SWIM_CHECK_EQUAL(warm.Added, 12u);
		SWIM_CHECK_EQUAL(warm.NotReadyAtAdd, 0u);
		SWIM_CHECK(warm.CutMs < budget);
		SWIM_CHECK_EQUAL(warm.OverBudget, 0u);
		SWIM_CHECK(warm.ReadyBeforeCut);

		// Warmed ahead: what appears just after the cut is resident too.
		const CutResult ahead = PlayCut(*engine, folder, true, budget, "c.swrp", 1.0);
		SWIM_CHECK_EQUAL(ahead.Added, 6u); // At the cut: the first half.
		SWIM_CHECK(ahead.ReadyBeforeCut);
		SWIM_CHECK_EQUAL(ahead.NotReadyAfter, 0u);

		// Warmed at the cut's frame only: the later entities arrive before their assets.
		const CutResult atCut = PlayCut(*engine, folder, true, budget, "c.swrp", 0.0);
		SWIM_CHECK(atCut.NotReadyAfter > 0);

		// Not pre-rolled: the cut still does not wait; the entities come in a few frames later.
		const CutResult cold = PlayCut(*engine, folder, false, budget);
		SWIM_CHECK(cold.NotReadyAtAdd > 0);
		SWIM_CHECK(cold.CutMs < budget * 2.0);
		SWIM_CHECK_EQUAL(cold.LateAfter, 0u);

		SWIM_CHECK_EQUAL(engine->GetRenderer()->GetRenderDevice().GetValidationErrorCount(), 0u);
		engine.reset();
		std::filesystem::remove_all(folder, ignored);
	}

	// count textured mesh nodes: node i samples texture (i + shift) % 3 through a material
	// that names it by the recording's asset id. The texture bytes are the same in every
	// recording under a key of the recording's own (one name in the library, one cache entry
	// per key). Two recordings with different shifts have identical material bytes that sample
	// different textures. A key without "Procedural/" stores no bytes: the host's content
	// must provide the texture under that key.
	class TexturedSource : public Swim::Replay::IReplayCaptureSource
	{

	  public:
		TexturedSource(std::uint32_t count, std::uint32_t seed, std::uint32_t shift, std::string textureKey)
			: Count(count), Seed(seed), Shift(shift), TextureKey(std::move(textureKey))
		{
		}

		static std::vector<std::uint8_t> Pixels(std::uint32_t index)
		{
			const std::array<std::uint8_t, 4> colors[] = { { 220, 40, 40, 255 }, { 40, 200, 60, 255 }, { 50, 70, 230, 255 } };
			std::vector<std::uint8_t> pixels(16 * 16 * 4);

			for (std::size_t p = 0; p < pixels.size(); p += 4)
			{
				std::copy(colors[index].begin(), colors[index].end(), pixels.begin() + static_cast<std::ptrdiff_t>(p));
			}

			return pixels;
		}

		void Capture(Swim::Replay::ReplayCapture& capture) override
		{
			for (std::uint32_t i = 0; i < Count; ++i)
			{
				Swim::Replay::NodeState& node = capture.Node(10 + i);
				node.Kind = capture.Name("mesh");
				node.Pose.Position = { static_cast<float>(i), 1.0f, 0.0f };

				if (Meshes.size() <= i)
				{
					const auto segments = 24 + Seed * 8 + i * 2;
					Meshes.push_back(Engine::ReplayAssets::EncodeMesh(Engine::ProceduralMeshes::MakeSphere(0.4f, segments, segments / 2)));
				}

				const std::uint32_t index = (i + Shift) % 3;
				const auto texture = Engine::ReplayAssets::EncodeTexture(16, 16, Pixels(index), true, true);
				const Swim::Replay::AssetId textureId =
					capture.Asset(Swim::Replay::AssetKind::Texture, TextureKey + std::to_string(index), texture);
				const std::string material =
					"{\"baseColor\":[1,1,1,1],\"roughness\":0.6,\"baseColorTexture\":" + std::to_string(textureId) + "}";
				const std::vector<std::uint8_t> materialBytes(material.begin(), material.end());
				node.Assets = { capture.Asset(Swim::Replay::AssetKind::Mesh, "", Meshes[i]),
					capture.Asset(Swim::Replay::AssetKind::Material, "", materialBytes) };
			}
		}

		std::uint32_t Count;
		std::uint32_t Seed;
		std::uint32_t Shift;
		std::string TextureKey;
		std::vector<std::vector<std::uint8_t>> Meshes;
	};

	void RecordTextured(
		const std::filesystem::path& path, std::uint32_t count, std::uint32_t seed, std::uint32_t shift, const std::string& textureKey)
	{
		TexturedSource source(count, seed, shift, textureKey);
		Swim::Replay::ReplayRecorder recorder;
		SWIM_REQUIRE(recorder.Start(path, {}));
		recorder.AddSource(source);

		for (int frame = 0; frame <= 20; ++frame)
		{
			recorder.Capture(frame * 0.1);
		}

		SWIM_REQUIRE(recorder.Stop());
	}

	struct TextureProbe
	{
		int Parts = 0;
		int Untextured = 0; // A part whose material has no base color texture (or no material).
		int Released = 0;	// ...whose texture is no longer registered under its name.
		int Fallback = 0;	// ...whose texture samples the fallback (not resident, or released).
		int Wrong = 0;		// ...whose texture is not the one its node's material names.
	};

	// The texture node i of the player's view samples: its material's base color texture id,
	// that record's library name ("Replay/texture/<hash>", or its key without stored bytes).
	std::string ExpectedTexture(Swim::Replay::ReplayPlayer& player, std::size_t i)
	{
		for (const Swim::Replay::NodeState& node : player.GetView().Nodes)
		{
			if (node.Id != 10 + i || node.Assets.size() < 2)
			{
				continue;
			}

			const auto bytes = player.LoadAssetData(node.Assets[1]);
			const auto json = Swim::Tooling::Json::Parse(std::string(bytes.begin(), bytes.end()));
			const Swim::Replay::AssetRecord* texture =
				player.GetAsset(static_cast<Swim::Replay::AssetId>(json["baseColorTexture"].AsInt()));

			if (!texture)
			{
				return {};
			}

			if (!texture->HasData)
			{
				return "Procedural/" + texture->Key;
			}

			char name[64];
			std::snprintf(name, sizeof(name), "Procedural/Replay/texture/%016llx", static_cast<unsigned long long>(texture->Hash));
			return name;
		}

		return {};
	}

	// Every drawn part of the scene: its material's base color texture must be the one its
	// node's material names, still registered under that name, and resident.
	TextureProbe Inspect(Engine::Scene& scene, Swim::Replay::ReplayPlayer& player)
	{
		const Engine::RenderServices& render = *scene.GetRenderServices();
		TextureProbe probe;

		for (const auto [entity, renderer, transform] : scene.GetRegistry().view<Engine::MeshRenderer, Engine::Transform>().each())
		{
			(void)entity;

			for (const Engine::MeshRendererPart& part : renderer.Parts)
			{
				++probe.Parts;
				const Engine::MaterialDesc* desc = render.Materials->Find(part.MaterialSet);

				if (!desc || !desc->BaseColorTexture.IsValid())
				{
					++probe.Untextured;
					continue;
				}

				const std::string_view path = render.Meshes->FindTextureName(desc->BaseColorTexture);
				const auto current = render.Meshes->FindTexture(path.starts_with("Procedural/") ? path.substr(11) : path);

				if (!current.IsValid() || current.GetId().Value != desc->BaseColorTexture.GetId().Value)
				{
					++probe.Released;
				}

				if (render.Meshes->GetBindlessIndex(desc->BaseColorTexture) == Swim::Render::BindlessResourceTable::FallbackIndex)
				{
					++probe.Fallback;
				}

				const auto i = static_cast<std::size_t>(std::lround(transform.GetPosition().x));

				if (path != ExpectedTexture(player, i))
				{
					++probe.Wrong;
				}
			}
		}

		return probe;
	}

	// The assets of a player's view, cut down to one per node (0: meshes, 1: materials).
	std::vector<Swim::Replay::NodeState> OnlyAsset(Swim::Replay::ReplayPlayer& player, std::size_t index)
	{
		std::vector<Swim::Replay::NodeState> nodes = player.GetView().Nodes;

		for (Swim::Replay::NodeState& node : nodes)
		{
			node.Assets = node.Assets.size() > index ? std::vector<Swim::Replay::AssetId>{ node.Assets[index] }
													 : std::vector<Swim::Replay::AssetId>{};
		}

		return nodes;
	}

	void RunLateTextures(Engine::GraphicsBackend backend)
	{
		const ShaderDirectoryOverride shaders;
		const auto folder = std::filesystem::temp_directory_path() / "swim-late-textures-smoke";
		std::error_code ignored;
		std::filesystem::remove_all(folder, ignored);
		std::filesystem::create_directories(folder);
		RecordTextured(folder / "a.swrp", 4, 0, 0, "Procedural/a/skin");
		RecordTextured(folder / "b.swrp", 6, 1, 1, "Procedural/b/skin"); // a's material bytes, other textures.
		RecordTextured(folder / "c.swrp", 2, 2, 0, "late/skin");		 // Textures by key only.

		Engine::EngineConfig config;
		config.Graphics = backend;
		config.Present = Engine::PresentMode::Headless;
		config.Render = true;
		config.Validation = true;
		config.Audio = Engine::AudioOutput::Off;
		config.PlatformInput = false;
		config.UserConfigFile.clear();
		config.FixedFrameDelta = 1.0 / 60.0;
		config.Window.Width = 320;
		config.Window.Height = 180;
		auto engine = std::make_unique<Engine::SwimEngine>(config);
		engine->GetSceneSystem()->RegisterSceneType<PrerollScene>("Preroll");
		engine->GetSceneSystem()->SetStartupScene("Preroll");
		SWIM_REQUIRE(engine->Start() == 0);
		Engine::Scene& scene = *engine->GetSceneSystem()->GetActiveScene();
		SWIM_REQUIRE(scene.GetRenderServices()->HasRenderer());
		engine->GetCameraSystem()->GetCamera().SetPosition({ 2.0f, 2.0f, 12.0f });

		Engine::ReplayAssetCacheDesc cacheDesc;
		cacheDesc.Render = *scene.GetRenderServices();
		cacheDesc.BudgetMs = 4.0;
		auto cache = std::make_shared<Engine::ReplayAssetCache>(cacheDesc);
		Swim::Replay::ReplayPlayer a;
		Swim::Replay::ReplayPlayer b;
		Swim::Replay::ReplayPlayer c;
		SWIM_REQUIRE(a.Open(folder / "a.swrp"));
		SWIM_REQUIRE(b.Open(folder / "b.swrp"));
		SWIM_REQUIRE(c.Open(folder / "c.swrp"));
		a.Seek(1.0);
		b.Seek(1.0);
		c.Seek(1.0);
		std::unique_ptr<Engine::SceneReplayPresenter> presenter;
		Swim::Replay::ReplayPlayer* showing = nullptr;
		const auto present = [&](Swim::Replay::ReplayPlayer& player)
		{
			presenter.reset(); // A cut: the old presenter lets go; the cache keeps the assets.
			Engine::SceneReplayPresenterDesc desc;
			desc.Scene = &scene;
			desc.Render = *scene.GetRenderServices();
			desc.Player = &player;
			desc.Cache = cache;
			presenter = std::make_unique<Engine::SceneReplayPresenter>(desc);
			player.ResetPresented();
			player.Present(*presenter);
			showing = &player;
		};
		const auto warm = [&](Swim::Replay::ReplayPlayer& player, std::size_t index)
		{
			cache->Warm(player, OnlyAsset(player, index));

			for (int i = 0; i < 600 && !cache->IsWarm(); ++i)
			{
				cache->Update();
			}
		};
		// Runs frames until nothing is late and every part draws its own resident texture. A
		// part not drawn yet (late) is fine; one drawn untextured, released or wrong is not.
		const auto settle = [&](const char* phase, int expectedParts, bool strict)
		{
			for (int frame = 0; frame < 120; ++frame)
			{
				cache->Update();
				presenter->Update();
				const TextureProbe probe = Inspect(scene, *showing);

				if (strict)
				{
					SWIM_CHECK_MESSAGE(probe.Untextured == 0 && probe.Released == 0 && probe.Wrong == 0, phase);
				}

				if (presenter->GetStats().Late == 0 && probe.Parts == expectedParts && probe.Untextured == 0 && probe.Fallback == 0 &&
					probe.Wrong == 0)
				{
					return frame;
				}

				SWIM_REQUIRE(engine->Tick());
			}

			const TextureProbe probe = Inspect(scene, *showing);
			std::printf("[%s] parts %d untextured %d released %d fallback %d wrong %d late %zu\n", phase, probe.Parts, probe.Untextured,
				probe.Released, probe.Fallback, probe.Wrong, presenter->GetStats().Late);
			SWIM_CHECK_MESSAGE(false, phase);
			return -1;
		};

		// Meshes ready before their textures: the parts appear once the materials are made.
		warm(a, 0);
		present(a);
		SWIM_CHECK_EQUAL(presenter->GetStats().NotReadyAtAdd, 4u);
		settle("meshes first", 4, true);

		// Textures (and materials) ready before the meshes, across a cut to b, whose material
		// bytes equal a's but sample other textures.
		warm(b, 1);
		present(b);
		SWIM_CHECK_EQUAL(presenter->GetStats().NotReadyAtAdd, 6u);
		settle("textures first", 6, true);

		// Trim everything nobody holds: a's meshes, materials and texture entries go; b's
		// textures stay (the presenter only asked for b's materials, and a's texture entries
		// shared their library names).
		for (int i = 0; i < 3; ++i)
		{
			cache->Update();
			SWIM_REQUIRE(engine->Tick());
		}

		const std::size_t before = cache->GetCount();
		const std::size_t released = cache->Trim(0);
		SWIM_CHECK(released >= 4u + 3u + 3u);
		SWIM_CHECK_EQUAL(cache->GetCount(), before - released);

		for (int frame = 0; frame < 10; ++frame)
		{
			cache->Update();
			presenter->Update();
			SWIM_REQUIRE(engine->Tick());
		}

		const TextureProbe trimmed = Inspect(scene, b);
		SWIM_CHECK_EQUAL(trimmed.Parts, 6);
		SWIM_CHECK_EQUAL(trimmed.Untextured, 0);
		SWIM_CHECK_EQUAL(trimmed.Released, 0);
		SWIM_CHECK_EQUAL(trimmed.Fallback, 0);
		SWIM_CHECK_EQUAL(trimmed.Wrong, 0);

		// Back to a after the trim: its assets come back and draw textured again.
		present(a);
		settle("after trim", 4, true);

		// Textures by key the content has not loaded yet: the materials are made without them
		// and patched once the textures appear, with no new lookup.
		present(c);

		for (int frame = 0; frame < 5; ++frame)
		{
			cache->Update();
			presenter->Update();
			SWIM_REQUIRE(engine->Tick());
		}

		const TextureProbe missing = Inspect(scene, c);
		SWIM_CHECK_EQUAL(missing.Parts, 2);
		SWIM_CHECK_EQUAL(missing.Untextured, 2);
		SWIM_CHECK(cache->GetStats().MaterialsWithUnresolvedTexture >= 2u);
		const Engine::RenderServices& render = *scene.GetRenderServices();

		for (std::uint32_t index = 0; index < 2; ++index)
		{
			render.Meshes->RegisterTexture("late/skin" + std::to_string(index), 16, 16, TexturedSource::Pixels(index));
		}

		settle("key textures appear", 2, false);
		SWIM_CHECK(cache->GetStats().PatchedMaterials >= 2u);

		SWIM_CHECK_EQUAL(engine->GetRenderer()->GetRenderDevice().GetValidationErrorCount(), 0u);
		presenter.reset();
		cache->Release();

		for (std::uint32_t index = 0; index < 2; ++index)
		{
			render.Meshes->UnregisterTexture("late/skin" + std::to_string(index));
		}

		engine.reset();
		std::filesystem::remove_all(folder, ignored);
	}

	// Pixels of a poster: how many differ from the clear colour, and how many are clearly
	// red, green or blue (the textures), against grey or white (a part drawn untextured).
	struct PosterCounts
	{
		int Drawn = 0;
		int Red = 0;
		int Green = 0;
		int Blue = 0;
		int Grey = 0;
	};

	PosterCounts CountPoster(const Swim::Tooling::Image& image)
	{
		PosterCounts counts;
		const std::uint8_t* clear = image.Rgba.data(); // The top-left corner shows the background.

		for (std::size_t p = 0; p + 3 < image.Rgba.size(); p += 4)
		{
			const int r = image.Rgba[p];
			const int g = image.Rgba[p + 1];
			const int b = image.Rgba[p + 2];

			if (std::abs(r - clear[0]) + std::abs(g - clear[1]) + std::abs(b - clear[2]) < 12)
			{
				continue;
			}

			++counts.Drawn;
			counts.Red += r > g + 40 && r > b + 40 ? 1 : 0;
			counts.Green += g > r + 40 && g > b + 40 ? 1 : 0;
			counts.Blue += b > r + 40 && b > g + 40 ? 1 : 0;
			counts.Grey += std::abs(r - g) < 12 && std::abs(g - b) < 12 && r > 60 ? 1 : 0;
		}

		return counts;
	}

	void RunOffscreenPoster(Engine::GraphicsBackend backend)
	{
		const ShaderDirectoryOverride shaders;
		const auto folder = std::filesystem::temp_directory_path() / "swim-offscreen-poster-smoke";
		std::error_code ignored;
		std::filesystem::remove_all(folder, ignored);
		std::filesystem::create_directories(folder);
		RecordTextured(folder / "main.swrp", 4, 3, 0, "Procedural/main/skin");
		RecordTextured(folder / "poster.swrp", 6, 4, 1, "Procedural/poster/skin");

		Engine::EngineConfig config;
		config.Graphics = backend;
		config.Present = Engine::PresentMode::Headless;
		config.Render = true;
		config.Validation = true;
		config.Audio = Engine::AudioOutput::Off;
		config.PlatformInput = false;
		config.UserConfigFile.clear();
		config.FixedFrameDelta = 1.0 / 60.0;
		config.Window.Width = 320;
		config.Window.Height = 180;
		auto engine = std::make_unique<Engine::SwimEngine>(config);
		engine->GetSceneSystem()->RegisterSceneType<PrerollScene>("Preroll");
		engine->GetSceneSystem()->SetStartupScene("Preroll");
		SWIM_REQUIRE(engine->Start() == 0);
		Engine::Scene& scene = *engine->GetSceneSystem()->GetActiveScene();
		SWIM_REQUIRE(scene.GetRenderServices()->HasRenderer());
		auto& camera = engine->GetCameraSystem()->GetCamera();
		camera.SetPosition({ 2.0f, 2.0f, 12.0f });

		Engine::ReplayAssetCacheDesc cacheDesc;
		cacheDesc.Render = *scene.GetRenderServices();
		cacheDesc.BudgetMs = 4.0;
		auto cache = std::make_shared<Engine::ReplayAssetCache>(cacheDesc);

		// The main view plays its own clip the whole time.
		Swim::Replay::ReplayPlayer main;
		SWIM_REQUIRE(main.Open(folder / "main.swrp"));
		Engine::SceneReplayPresenterDesc presenterDesc;
		presenterDesc.Scene = &scene;
		presenterDesc.Render = *scene.GetRenderServices();
		presenterDesc.Player = &main;
		presenterDesc.Cache = cache;
		auto presenterOwner = std::make_unique<Engine::SceneReplayPresenter>(presenterDesc);
		Engine::SceneReplayPresenter& presenter = *presenterOwner;
		main.Play();

		Engine::ReplayOffscreenDesc offscreenDesc;
		offscreenDesc.Render = *scene.GetRenderServices();
		offscreenDesc.Cache = cache;
		// The host's own world (off for the first poster): a flat yellow block in front of the
		// camera, ready on the third call.
		bool hostOn = false;
		int hostCalls = 0;
		std::uint32_t hostWidth = 0;
		Swim::Replay::CameraPose hostPose; // What HostWorld was last given.
		// A host-placed camera (off until set): replaces the pose and hides nodes.
		std::function<void(const Swim::Replay::ReplayPlayer&, Swim::Replay::CameraPose&, std::vector<Swim::Replay::NodeId>&)> hostCamera;
		offscreenDesc.HostCamera = [&](const Swim::Replay::ReplayPlayer& player, Swim::Replay::CameraPose& pose, std::vector<Swim::Replay::NodeId>& hidden)
		{
			if (hostCamera)
			{
				hostCamera(player, pose, hidden);
			}
		};
		offscreenDesc.HostWorld = [&](const Engine::ReplayOffscreenHostView& view, std::vector<Engine::SceneViewportItem>& items)
		{
			hostPose = view.Camera;

			if (!hostOn)
			{
				return true;
			}

			hostWidth = view.Width;

			if (++hostCalls < 3)
			{
				return false;
			}

			for (const auto [entity, renderer] : scene.GetRegistry().view<Engine::MeshRenderer>().each())
			{
				(void)entity;

				if (!renderer.Parts.empty())
				{
					Engine::SceneViewportItem item;
					item.Mesh = renderer.Parts.front().Mesh;
					item.Transform = { 1, 0, 0, view.Camera.Position[0], 0, 1, 0, view.Camera.Position[1], 0, 0, 1,
						view.Camera.Position[2] - 2.0f, 0, 0, 0, 1 };
					item.Tint = { 1.0f, 1.0f, 0.0f, 1.0f };
					item.Lit = false;
					items.push_back(item);
					break;
				}
			}

			return true;
		};
		auto offscreenOwner = std::make_unique<Engine::ReplayOffscreenRenderer>(offscreenDesc);
		Engine::ReplayOffscreenRenderer& offscreen = *offscreenOwner;
		const auto frame = [&]
		{
			main.Update(1.0 / 60.0);
			cache->Update();
			main.Present(presenter);
			presenter.Update();
			offscreen.Update();
		};
		const auto mainParts = [&]
		{
			int parts = 0;

			for (const auto [entity, renderer] : scene.GetRegistry().view<Engine::MeshRenderer>().each())
			{
				(void)entity;
				parts += static_cast<int>(renderer.Parts.size());
			}

			return parts;
		};

		for (int i = 0; i < 30; ++i)
		{
			frame();
			SWIM_REQUIRE(engine->Tick());
		}

		SWIM_CHECK_EQUAL(mainParts(), 4);
		const auto entitiesBefore = scene.GetRegistry().storage<entt::entity>().size();
		const glm::vec3 cameraBefore = camera.GetPosition();

		// A poster of the other recording from a given camera, while the main view plays.
		Swim::Tooling::Image poster;
		std::string error;
		bool done = false;
		Engine::ReplayOffscreenJob job;
		job.Recording = folder / "poster.swrp";
		job.Time = 1.0;
		Swim::Replay::CameraPose pose;
		pose.Position = { 2.5f, 1.0f, 6.0f };
		pose.Fov = 50.0f;
		pose.Valid = true;
		job.Camera = pose;
		job.Width = 160;
		job.Height = 90;
		job.Done = [&](Swim::Tooling::Image image, std::string why)
		{
			poster = std::move(image);
			error = std::move(why);
			done = true;
		};
		offscreen.Submit(std::move(job));
		// Every frame renders while the job reads its pixels back (none skipped as failed).
		const auto framesBefore = engine->GetRenderer()->GetStats().Frame;
		std::uint64_t ticks = 0;

		for (int i = 0; i < 240 && !done; ++i)
		{
			frame();
			SWIM_CHECK_EQUAL(mainParts(), 4); // The main view keeps its clip, untouched.
			SWIM_REQUIRE(engine->Tick());
			++ticks;
		}

		SWIM_CHECK_EQUAL(engine->GetRenderer()->GetStats().Frame - framesBefore, ticks);

		SWIM_REQUIRE(done);
		SWIM_CHECK_MESSAGE(error.empty(), error.c_str());
		SWIM_REQUIRE(poster.IsValid() && poster.Width == 160 && poster.Height == 90);
		const PosterCounts counts = CountPoster(poster);
		std::printf("[poster] drawn %d red %d green %d blue %d grey %d, %u updates, worst step %.2f ms\n", counts.Drawn, counts.Red,
			counts.Green, counts.Blue, counts.Grey, offscreen.GetStats().LastUpdates, offscreen.GetStats().MaxStepMs);
		SWIM_CHECK(counts.Drawn > 400);
		SWIM_CHECK(counts.Red > 50 && counts.Green > 50 && counts.Blue > 50);
		SWIM_CHECK(counts.Grey < counts.Drawn / 10);
		SWIM_CHECK(offscreen.GetStats().MaxStepMs < 16.0); // Opening and seeking run on a worker.
		SWIM_CHECK_EQUAL(scene.GetRegistry().storage<entt::entity>().size(), entitiesBefore);
		SWIM_CHECK(camera.GetPosition() == cameraBefore);

		// The same frame with the host's world: the job waits for it, then draws it too.
		hostOn = true;
		done = false;
		Engine::ReplayOffscreenJob hostJob;
		hostJob.Recording = folder / "poster.swrp";
		hostJob.Time = 1.0;
		hostJob.Camera = pose;
		hostJob.Width = 160;
		hostJob.Height = 90;
		hostJob.Done = [&](Swim::Tooling::Image image, std::string why)
		{
			poster = std::move(image);
			error = std::move(why);
			done = true;
		};
		offscreen.Submit(std::move(hostJob));

		for (int i = 0; i < 240 && !done; ++i)
		{
			frame();
			SWIM_REQUIRE(engine->Tick());
		}

		SWIM_REQUIRE(done);
		SWIM_CHECK_MESSAGE(error.empty(), error.c_str());
		SWIM_REQUIRE(poster.IsValid());
		int yellow = 0;

		for (std::size_t p = 0; p + 3 < poster.Rgba.size(); p += 4)
		{
			yellow += poster.Rgba[p] > 150 && poster.Rgba[p + 1] > 150 && poster.Rgba[p + 2] < 80 ? 1 : 0;
		}

		std::printf("[poster] host world: %d yellow pixels after %d calls\n", yellow, hostCalls);
		SWIM_CHECK(hostCalls >= 3);
		SWIM_CHECK_EQUAL(hostWidth, 160u);
		SWIM_CHECK(yellow > 500);
		hostOn = false;

		// A camera the host places itself: the job has none (the recording's own is drawn
		// otherwise), the host gives the pose once per job and may leave nodes out.
		const auto placed = [&](bool hideAll)
		{
			int calls = 0;
			hostCamera = [&, hideAll](const Swim::Replay::ReplayPlayer& player, Swim::Replay::CameraPose& given,
							 std::vector<Swim::Replay::NodeId>& hidden)
			{
				++calls;
				SWIM_CHECK_NEAR(player.GetTime(), 1.0, 1e-6); // Seeked, its project applied.
				given = pose;

				if (hideAll)
				{
					for (const Swim::Replay::NodeState& node : player.GetView().Nodes)
					{
						hidden.push_back(node.Id);
					}
				}
			};
			done = false;
			Engine::ReplayOffscreenJob placedJob;
			placedJob.Recording = folder / "poster.swrp";
			placedJob.Time = 1.0;
			placedJob.Width = 160;
			placedJob.Height = 90;
			placedJob.Done = [&](Swim::Tooling::Image image, std::string why)
			{
				poster = std::move(image);
				error = std::move(why);
				done = true;
			};
			offscreen.Submit(std::move(placedJob));

			for (int i = 0; i < 240 && !done; ++i)
			{
				frame();
				SWIM_REQUIRE(engine->Tick());
			}

			hostCamera = nullptr;
			SWIM_REQUIRE(done);
			SWIM_CHECK_MESSAGE(error.empty(), error.c_str());
			SWIM_CHECK_EQUAL(calls, 1);
			SWIM_CHECK(hostPose.Valid && hostPose.Position == pose.Position); // HostWorld sees the host's pose.
			return CountPoster(poster);
		};
		const PosterCounts seen = placed(false);
		const PosterCounts none = placed(true);
		std::printf("[poster] host camera: drawn %d, all hidden %d\n", seen.Drawn, none.Drawn);
		SWIM_CHECK(seen.Drawn > 400 && seen.Red > 50 && seen.Green > 50 && seen.Blue > 50); // The same frame as the given pose.
		SWIM_CHECK(none.Drawn < 20);

		// EditThumbnails through it: a bin poster lands in the project folder.
		Swim::Replay::EditProject project;
		project.SetFolder(folder / "edit");
		const std::string bin = Swim::Replay::ImportMedia(project, folder / "poster.swrp", Swim::Replay::BinKind::Recording).Id;
		Swim::Replay::EditThumbnailsDesc thumbsDesc;
		thumbsDesc.Project = &project;
		thumbsDesc.Render = offscreen.MakePreviewRenderer();
		Swim::Replay::EditThumbnails thumbs(thumbsDesc);

		for (int i = 0; i < 240 && !thumbs.Poster(bin).Image && !thumbs.Poster(bin).Failed; ++i)
		{
			frame();
			thumbs.Update();
			SWIM_REQUIRE(engine->Tick());
		}

		const Swim::Replay::Thumbnail thumbnail = thumbs.Poster(bin);
		SWIM_REQUIRE(thumbnail.Image != nullptr);
		SWIM_CHECK(thumbnail.Image->Width == 160 && thumbnail.Image->Height == 90);
		SWIM_CHECK(thumbs.GetStats().Rendered == 1 && std::filesystem::exists(thumbs.GetFolder(bin) / "stamp"));

		SWIM_CHECK_EQUAL(engine->GetRenderer()->GetRenderDevice().GetValidationErrorCount(), 0u);
		offscreen.Cancel();
		offscreenOwner.reset();
		presenterOwner.reset();
		cache->Release();
		engine.reset();
		std::filesystem::remove_all(folder, ignored);
	}

	struct RegisterReplayPreroll
	{
		RegisterReplayPreroll()
		{
			if (!Swim::Testing::SmokesEnabled())
			{
				return;
			}

			Swim::Testing::TestRegistry::Get().Add({ "RHI.Vulkan.Smoke", "ReplayCutsWarmedByPrerollNeitherStallNorPop", SWIM_TEST_LOCATION,
				+[]
				{
					RunPreroll(Engine::GraphicsBackend::Vulkan);
				} });
			Swim::Testing::TestRegistry::Get().Add(
				{ "RHI.Vulkan.Smoke", "ReplayLateMeshesAndTexturesEndTexturedAcrossCutsAndTrim", SWIM_TEST_LOCATION,
					+[]
					{
						RunLateTextures(Engine::GraphicsBackend::Vulkan);
					} });
			Swim::Testing::TestRegistry::Get().Add({ "RHI.Vulkan.Smoke", "ReplayOffscreenPosterLeavesTheMainViewAlone", SWIM_TEST_LOCATION,
				+[]
				{
					RunOffscreenPoster(Engine::GraphicsBackend::Vulkan);
				} });
#if defined(SWIM_RHI_D3D12)
			Swim::Testing::TestRegistry::Get().Add({ "RHI.D3D12.Smoke", "ReplayCutsWarmedByPrerollNeitherStallNorPop", SWIM_TEST_LOCATION,
				+[]
				{
					RunPreroll(Engine::GraphicsBackend::D3D12);
				} });
			Swim::Testing::TestRegistry::Get().Add(
				{ "RHI.D3D12.Smoke", "ReplayLateMeshesAndTexturesEndTexturedAcrossCutsAndTrim", SWIM_TEST_LOCATION,
					+[]
					{
						RunLateTextures(Engine::GraphicsBackend::D3D12);
					} });
			Swim::Testing::TestRegistry::Get().Add({ "RHI.D3D12.Smoke", "ReplayOffscreenPosterLeavesTheMainViewAlone", SWIM_TEST_LOCATION,
				+[]
				{
					RunOffscreenPoster(Engine::GraphicsBackend::D3D12);
				} });
#endif
		}
	} registerReplayPreroll;

} // namespace
