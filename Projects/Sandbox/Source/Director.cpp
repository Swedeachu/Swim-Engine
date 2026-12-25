#include "Director.h"

#include "Behaviors/BallShooter.h"
#include "Behaviors/ReflectionLabFloor.h"
#include "Behaviors/SoundZone.h"
#include "Ui/SandboxHud.h"

#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Components/Light.h"
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/SceneShapes.h"
#include "Engine/Components/Transform.h"
#include "Engine/Components/UiCanvas.h"
#include "Engine/Math/EulerAngles.h"
#include "Engine/Platform/FileSystem.h"
#include "Engine/Runtime/RenderToggles.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Project/ProjectFiles.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/UI/UiWidgets.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <utility>

namespace Sandbox
{

	namespace
	{

		Director* running = nullptr;
		// Commands from before the scene ran, such as those of the command line.
		std::vector<std::function<void(Director&)>> waiting;

		// A picture of the project as a file of its own in the temporary folder: changing that one
		// while the game runs shows the renderer reading it again.
		std::filesystem::path CopyToTemporary(const Engine::Scene& scene, const std::string& asset, const std::string& name)
		{
			const auto& files = scene.GetProjectFiles();
			const auto folder = scene.GetFileSystem().GetTemporaryRoot();
			const auto copy = folder / name;
			std::error_code error;

			if (!files || std::filesystem::exists(copy, error))
			{
				return files ? copy : std::filesystem::path{};
			}

			const auto bytes = files->Read(asset);

			if (!bytes)
			{
				return {};
			}

			std::filesystem::create_directories(folder, error);
			std::ofstream out(copy, std::ios::binary);
			out.write(reinterpret_cast<const char*>(bytes->data()), static_cast<std::streamsize>(bytes->size()));
			return out ? copy : std::filesystem::path{};
		}

	} // namespace

	Engine::MeshLibrary::MeshHandle Shape(const Engine::Scene& scene, Engine::BuiltinMesh mesh)
	{
		const auto* render = scene.GetRenderServices();
		return render && render->HasRenderer() ? render->Meshes->Get(mesh) : Engine::MeshLibrary::MeshHandle{};
	}

	std::uint32_t Material(const Engine::Scene& scene, const std::string& name, const glm::vec3& color, float metallic, float roughness,
		const glm::vec3& emissive, bool transparent, float alpha)
	{
		const auto* render = scene.GetRenderServices();

		if (!render || !render->HasRenderer())
		{
			return 0;
		}

		return Engine::NamedMaterial(*render->Materials, name, color, metallic, roughness, emissive,
			transparent ? Engine::MaterialBlend::Transparent : Engine::MaterialBlend::Opaque, alpha);
	}

	bool IsUiCapturing(const Engine::Scene& scene)
	{
		const auto* render = scene.GetRenderServices();
		return render && render->Ui && render->Ui->IsCapturingInput();
	}

	Director* Director::Current() { return running; }

	entt::entity Director::Find(Engine::EntityRef reference) const { return Engine::ResolveEntity(*scene, reference); }

	int Director::Awake()
	{
		running = this;
		scene->SetEnabledStates(entity, AllStates);
		AddFeatures();
		return 0;
	}

	int Director::Init()
	{
		boxField->FaceImage = CopyToTemporary(*scene, "Assets/Textures/Face.png", "BoxFieldFace.png");

		if (auto* render = scene->GetRenderServices(); render && render->Settings)
		{
			saved = *render->Settings;
			contrast = render->Settings->Post.Grading.Contrast;
			saturation = render->Settings->Post.Grading.Saturation;
			ApplyRendering(*render->Settings);

			if (render->Renderer)
			{
				for (const auto& feature : features)
				{
					render->Renderer->AddFeature(feature);
				}
			}
		}

		if (const entt::entity camera = Find(Camera); camera != entt::null)
		{
			scene->SetEnabledStates(camera, AllStates); // It flies in every state.
		}

		if (const entt::entity parent = Find(Views); parent != entt::null)
		{
			if (const auto* children = scene->GetChildren(parent))
			{
				views = *children;
			}

			std::sort(views.begin(), views.end(),
				[this](entt::entity a, entt::entity b)
				{
					return scene->GetSerializedEntityId(a).Value < scene->GetSerializedEntityId(b).Value;
				});
		}

		zoneSubscription = scene->GetEvents().Subscribe<SoundZoneChanged>(
			[this](const SoundZoneChanged& changed)
			{
				zoneOccupants = changed.Occupants;
			});
		ReadSun();
		BuildSounds();
		BuildInfoPanel();
		RegisterProfilingToggles();

		ready = true;

		for (const auto& command : std::exchange(waiting, {}))
		{
			command(*this);
		}

		if (const auto* render = scene->GetRenderServices(); render && render->Ui)
		{
			const entt::entity hud = scene->CreateEntity("HUD");
			scene->EmplaceBehavior<SandboxHud>(hud);
			scene->SetEnabledStates(hud, AllStates);
			scene->AddTag(hud, Engine::Tags::Ui);
		}

		return 0;
	}

	int Director::Exit()
	{
		if (auto* render = scene->GetRenderServices())
		{
			if (render->Toggles)
			{
				render->Toggles->Unregister("scene.");
			}

			if (render->Renderer)
			{
				for (const auto& feature : features)
				{
					render->Renderer->RemoveFeature(feature.get());
				}
			}

			if (render->Settings && saved)
			{
				*render->Settings = *saved;
			}
		}

		infoDocument.reset();
		running = running == this ? nullptr : running;
		return 0;
	}

	void Director::Update(double dt)
	{
		if (!rainBalls || dt <= 0.0 || scene->GetEngineState() != Engine::EngineState::Playing)
		{
			return;
		}

		rainTimer += static_cast<float>(dt);

		while (rainTimer >= 0.15f)
		{
			rainTimer -= 0.15f;
			SpawnBalls(1);
		}
	}

	void Director::ApplyRendering(Engine::RenderSettings& settings)
	{
		// Screen-space reflections are on by default in the sandbox (chrome and glossy
		// props); the HUD's Rendering tab can turn them off.
		auto& reflections = settings.ScreenSpace.Reflections;
		reflections.Enabled = true;
		// Long rays: the floor seen in a chrome ball's rim is often 20-60 m away; with the
		// 20 m default those rays faded out and fell back to the environment, which showed
		// as a fuzzy inner "ball" of sky colour inside the reflection.
		reflections.MaxDistance = 70.0f;
		reflections.MaxSteps = 96; // Planar captures and probes cover the long mirror rays.
		// Checkerboard: half the rays, every pixel traced every second frame (half-rate
		// screen-space reflections). Mirrors and the chrome spheres' caps come from planar
		// captures, so SSR is mostly what those miss. `sandbox.ssrhalf 0` traces every pixel.
		reflections.HalfResolution = true;
		// Settles the checkerboard and the march's noise; the filter clips its history to this
		// frame's neighbourhood and leaves planar reflections alone, so nothing trails.
		reflections.Temporal = true;
		settings.ScreenSpace.AmbientOcclusion.HalfResolution = true; // Likewise the AO (TAA gathers the block).
		reflections.DistanceFade = 0.15f;
		reflections.EdgeFade = 0.05f; // Close up, most hits are near the screen edge.
		// Only used without the back-face depth (each surface's real thickness otherwise).
		reflections.Thickness = 0.1f;
		// Local reflection probes (chrome balls, the gallery, the reflection lab): up to 16 at
		// 256 x 256 a face, 32 faces a frame. A chrome ball's own probe is its whole reflection
		// - one source, captured from its centre and parallax-corrected with the stored
		// distances - instead of a planar cap in the middle and the probe around it, which
		// showed a passing object twice (two captures from different frames) and stepped
		// where the probe lagged. A probe's changed faces (a mover in view or just left, a
		// moving probe) are captured together in one frame, the balls large on screen every
		// frame and the rest at no less than about half rate; every probe captured in a frame
		// is filtered in that frame. 256 matches the old planar cap's sharpness on a ball a
		// few hundred pixels across.
		settings.ReflectionProbes.MaxProbes = 16;
		settings.ReflectionProbes.FacesPerFrame = 32; // The lab's changing faces peak near 28.
		settings.ReflectionProbes.Resolution = 256;
		// A moving probe (the orbiting ball's) is re-captured whenever it moved at all: at 5 cm
		// (the default) the orbiting ball's reflection updated every second frame.
		settings.ReflectionProbes.MoveThreshold = 0.001f;
		settings.ReflectionProbes.MoverRange = 10.0f; // Movers farther away are a few texels in a probe.
		settings.ReflectionProbes.CullDistance = 60.0f; // The lab's probes skip Sponza (70 m away).
		// Idle faces (nothing moving in view) refresh every 30 frames.
		settings.ReflectionProbes.IdleRefreshFrames = 30;
		// Planar reflections (the mirror cube's faces; chrome balls use their probe): full rate - every
		// visible capture re-renders every frame (nothing is reprojected from an older frame),
		// at one capture texel per two screen pixels (a quarter of the pixels), magnified
		// through the composite's Catmull-Rom filter and jittered with the camera so TAA
		// anti-aliases them. At this density the 512 atlas holds any capture up close.
		auto& planar = settings.PlanarReflections;
		planar.Enabled = true;
		planar.MaxPlanes = 6; // The mirror cube's faces (at most three face the camera) and spares.
		planar.AtlasResolution = 512;
		planar.CapturesPerFrame = 6;
		planar.MaxAgeSeconds = 0.0f;
		planar.ResolutionScale = 0.5f;
		planar.Supersample = 1;
		planar.CullDistance = 80.0f;
		// 32-pixel light clusters: shorter light lists for the 256-light swarm (measured: the
		// Forward+ pass -0.6 ms in the atrium; the mask pass is word-major and cheap).
		settings.ClusterTileSize = 32;
		// Sharper sun shadows: 4096-texel cascades in an 8192 atlas halve the texel size
		// (the last cascade, 16-70 m, went from 8 cm to 4 cm per texel), so the PCF edge
		// no longer shows the texel staircase through its blur at playground distances.
		settings.Shadow.AtlasSize = 8192;
		settings.Shadow.CascadeResolution = 4096;
	}

	void Director::AddFeatures()
	{
		// Render features are plain objects the scene configures and hands to the renderer;
		// the renderer records them every frame (Engine/Systems/Renderer/Runtime/RenderFeature.h).
		clouds = std::make_shared<Engine::VolumetricClouds>();
		clouds->Settings.Coverage = std::clamp(CloudCoverage, 0.0f, 1.0f);
		clouds->Enabled = CloudCoverage > 0.0f;
		clouds->Settings.BottomAltitude = 420.0f;
		// Fade the layer out well before the horizon: grazing rays cross kilometres of cloud
		// and turned the band above the horizon slate grey.
		clouds->Settings.MaxDistance = 9000.0f;
		clouds->Settings.HorizonFade = 0.3f;
		clouds->Settings.SunIntensity = 1.25f;	 // Bright white midday cumulus,
		clouds->Settings.AmbientStrength = 2.2f; // with light blue-grey (not storm grey) undersides.
		clouds->Settings.TopAltitude = 1250.0f;
		// 15 % faster than the original { 9, 0, 3.5 } m/s drift.
		clouds->Settings.Wind = { 9.0f * 1.15f, 0.0f, 3.5f * 1.15f };
		// A third of the pixels and 40 dithered steps (TAA resolves the dither): the march was
		// the costliest pass in open views (1.6 ms at 1080p on an RTX 4070 laptop).
		clouds->Settings.ResolutionScale = 0.375f;
		clouds->Settings.Steps = 40;
		sunShafts = std::make_shared<Engine::SunShafts>();
		lensFlare = std::make_shared<Engine::LensFlare>();
		// The camera: all three start disabled (the Off preset); the Camera/Post tab or
		// "sandbox.camera" turns them on.
		depthOfField = std::make_shared<Engine::DepthOfField>();
		cameraLens = std::make_shared<Engine::CameraLens>();
		filmSensor = std::make_shared<Engine::FilmSensor>();
		lensing = std::make_shared<Engine::GravitationalLensing>();
		// GPU-culled geometry drawn through the feature geometry hooks (lit, shadowed).
		boxField = std::make_shared<BoxField>();
		boxField->Enabled = Boxes;
		outline = std::make_shared<Engine::Outline>();
		water = std::make_shared<WaterDemo>();
		water->Enabled = false;
		waveWater = std::make_shared<Engine::WaveWater>();
		waveWater->Enabled = false;
		ocean = std::make_shared<Engine::OceanSurface>();
		ocean->Enabled = false;
		cullDemo = std::make_shared<CullDemo>();
		cullDemo->Enabled = false;
		celestial = std::make_shared<Engine::CelestialSky>();
		celestial->Enabled = false;
		features = { clouds, sunShafts, lensFlare, depthOfField, cameraLens, filmSensor, lensing, boxField, outline, water, waveWater, ocean,
			cullDemo, celestial };
	}

	void Director::ApplyCameraPreset(Engine::CameraPreset preset)
	{
		cameraPreset = preset;
		const auto derived = Engine::DeriveCameraLook(Engine::CameraPresetLook(preset));
		Swim::Render::ColorGradingSettings scratch;
		auto* render = scene->GetRenderServices();
		auto& grading = render && render->Settings ? render->Settings->Post.Grading : scratch;
		Engine::ApplyCameraLook(derived, depthOfField.get(), cameraLens.get(), filmSensor.get(), grading);
		// The scene's own contrast and saturation are the neutral point the camera scales.
		grading.Contrast = contrast * derived.Contrast;
		grading.Saturation = saturation * derived.Saturation;
	}

	std::string Director::GetBookmarkName(std::uint32_t index) const
	{
		return index < views.size() ? scene->GetEntityName(views[index]) : std::string();
	}

	bool Director::GoToBookmark(std::uint32_t index)
	{
		auto* cameras = scene->GetCameraSystem();
		const auto* view = index < views.size() ? scene->GetRegistry().try_get<Engine::Transform>(views[index]) : nullptr;

		if (!cameras || !view)
		{
			return false;
		}

		cameras->GetCamera().SetPosition(view->GetWorldPosition(scene->GetRegistry()));
		cameras->GetCamera().SetRotation(view->GetWorldRotation(scene->GetRegistry()));
		cameras->RequestCameraCut(); // No motion-vector smear across the jump.
		lastBookmark = index;
		return true;
	}

	BallShooter* Director::GetShooter() const { return scene->GetBehavior<BallShooter>(Find(Shooter)); }

	ReflectionLabFloor* Director::GetLabFloor() const { return scene->GetBehavior<ReflectionLabFloor>(Find(LabFloor)); }

	void Director::ReadSun()
	{
		const auto* transform = scene->GetRegistry().try_get<Engine::Transform>(Find(Sun));

		if (!transform)
		{
			return;
		}

		const glm::vec3 toSun = transform->GetWorldRotation(scene->GetRegistry()) * glm::vec3(0.0f, 0.0f, 1.0f);
		sunElevation = glm::degrees(std::asin(std::clamp(toSun.y, -1.0f, 1.0f)));
		sunAzimuth = std::fmod(glm::degrees(std::atan2(toSun.x, toSun.z)) + 360.0f, 360.0f);
	}

	void Director::SetSunAngles(float elevationDegrees, float azimuthDegrees)
	{
		sunElevation = std::clamp(elevationDegrees, -30.0f, 89.0f);
		sunAzimuth = std::fmod(std::fmod(azimuthDegrees, 360.0f) + 360.0f, 360.0f);
		auto& registry = scene->GetRegistry();
		const entt::entity sun = Find(Sun);
		auto* transform = registry.try_get<Engine::Transform>(sun);
		auto* light = registry.try_get<Engine::Light>(sun);

		if (!transform || !light)
		{
			return;
		}

		// The sky follows it (Engine::UpdateSceneSun). Below the horizon the light is as good as off.
		transform->SetRotation(Engine::EulerToQuat({ -sunElevation, sunAzimuth, 0.0f }));
		light->Intensity = sunElevation < 0.0f ? 0.05f : 9.0f * std::clamp(std::sin(glm::radians(sunElevation)) * 1.6f, 0.15f, 1.0f);
		// A lower sun is warmer; a high one is nearly white.
		const float warmth = 1.0f - std::clamp((sunElevation - 5.0f) / 40.0f, 0.0f, 1.0f);

		if (auto* disc = registry.try_get<Engine::SunDisc>(sun))
		{
			disc->Color = glm::vec3(1.0f, 0.95f - 0.28f * warmth, 0.85f - 0.5f * warmth);
		}
	}

	void Director::BuildInfoPanel()
	{
		auto* render = scene->GetRenderServices();
		const entt::entity panel = Find(InfoPanel);

		if (!render || !render->Ui || panel == entt::null)
		{
			return;
		}

		auto& ui = *render->Ui;
		// The info panel: a world-space document facing the start camera.
		infoDocument = ui.CreateDocument();
		{
			using namespace Swim::UI;
			UiStyle rootStyle;
			rootStyle.Flow = UiFlow::Column;
			rootStyle.Padding = { 18, 14, 18, 14 };
			rootStyle.Gap = 6;
			rootStyle.Background = UiSrgbHex(0x0a0d13, 0.93f);
			rootStyle.CornerRadius = 14;
			rootStyle.BorderWidth = 3;
			rootStyle.BorderColor = UiSrgbHex(0x1f7aff);
			rootStyle.Width = UiLength::Percent(1.0f);
			rootStyle.Height = UiLength::Percent(1.0f);
			const auto frame = CreateStyledNode(*infoDocument, infoDocument->GetRoot(), rootStyle);
			const auto title = CreateLabel(*infoDocument, frame, ui.GetBoldFonts(), "Swim Engine sandbox", 30.0f);
			(void)title;
			UiStyle bodyStyle;
			bodyStyle.Width = UiLength::Percent(1.0f);
			bodyStyle.TextWrap = Swim::Text::TextWrap::Word;
			infoBody = CreateLabel(*infoDocument, frame, ui.GetFonts(), "Starting...", 20.0f, bodyStyle);
			const auto button = CreateButton(*infoDocument, frame, "Fire a ball from here");
			CreateTooltip(*infoDocument, button, "World-space UI takes the mouse through the camera ray.");
			Engine::UiCanvas canvas;
			canvas.Document = infoDocument;
			canvas.Mode = UiCanvasMode::WorldPanel;
			canvas.Size = { 560.0f, 300.0f };
			canvas.UnitsPerPixel = 0.0085f;
			canvas.BlocksPointer = true;
			scene->AddComponent<Engine::UiCanvas>(panel, canvas);
			scene->AddTag(panel, Engine::Tags::Ui);
			infoButton = button;
		}
	}

	void Director::SetGroupShown(Engine::TagId tag, bool shown)
	{
		using Flags = Swim::Render::RenderObjectFlags;
		auto& registry = scene->GetRegistry();

		auto members = scene->GetEntitiesWithTag(tag);

		// A model is drawn by entities of its own.
		for (std::size_t i = 0, count = members.size(); i < count; ++i)
		{
			if (const auto* parts = registry.try_get<Engine::ModelShapeParts>(members[i]))
			{
				members.insert(members.end(), parts->Entities.begin(), parts->Entities.end());
			}
		}

		for (const entt::entity member : members)
		{
			if (auto* mesh = registry.try_get<Engine::MeshRenderer>(member))
			{
				const bool visible = (static_cast<std::uint32_t>(mesh->Flags) & static_cast<std::uint32_t>(Flags::Visible)) != 0;

				if (visible != shown)
				{
					registry.patch<Engine::MeshRenderer>(member,
						[shown](Engine::MeshRenderer& renderer)
						{
							renderer.Flags = shown ? (renderer.Flags | Flags::Visible)
												   : static_cast<Flags>(static_cast<std::uint32_t>(renderer.Flags) &
														 ~static_cast<std::uint32_t>(Flags::Visible));
						});
				}
			}

			if (auto* light = registry.try_get<Engine::Light>(member))
			{
				light->Enabled = shown;
			}
		}

		hiddenGroups[tag.Value] = !shown;
	}

	bool Director::IsGroupShown(Engine::TagId tag) const
	{
		const auto it = hiddenGroups.find(tag.Value);
		return it == hiddenGroups.end() || !it->second;
	}

	void Director::RegisterProfilingToggles()
	{
		// scene.* switches (render.toggle, the panel's Profiling section): hide a part of the
		// sandbox - its meshes, and its lights - to measure what it costs.
		auto* render = scene->GetRenderServices();

		if (!render || !render->Toggles)
		{
			return;
		}

		hiddenGroups.clear();
		const auto group = [&](const std::string& name, const std::string& description, Engine::TagId tag)
		{
			render->Toggles->Register({ "scene." + name, description,
				[this, tag]
				{
					return IsGroupShown(tag);
				},
				[this, tag](bool on)
				{
					SetGroupShown(tag, on);
				} });
		};
		group("sponza", "The Sponza model", Tags::Sponza);
		group("light-swarm", "The 256 roaming point lights and their orbs", Tags::SwarmLight);
		group("instance-hall", "The 576-object instance hall", Tags::InstanceHall);
		group("pbr-gallery", "The PBR gallery spheres", Tags::PbrGallery);
		group("physics-toys", "The physics playground's bodies (drawing only)", Tags::PhysicsToy);
		group("glass", "The glass panes (transparent)", Tags::Glass);
		group("emissive", "The emissive tori", Tags::Emissive);
		group("tentacles", "The GPU-skinned tentacles (drawing)", Tags::Tentacle);
		group("reflection-lab", "The reflection lab (its probes stay)", Tags::ReflectionLab);
		render->Toggles->Register({ "scene.light-swarm-motion", "Moving the swarm lights (CPU behaviour)",
			[this]
			{
				return swarmMotion;
			},
			[this](bool on)
			{
				swarmMotion = on;

				if (const entt::entity swarm = Find(Swarm); swarm != entt::null)
				{
					scene->SetEnabledStates(swarm, on ? Engine::EngineState::Playing : Engine::EngineState::None);
				}

			} });
	}

	void Director::RegisterCommands(Swim::Commands::CommandRegistry& commands)
	{
		RegisterEffectCommands(commands);
		RegisterOutlineCommands(commands);
		RegisterWaterCommands(commands);
		RegisterSkyCommands(commands);
		RegisterReflectionCommands(commands);
		RegisterViewCommands(commands);
	}

	void Director::Register(Swim::Commands::CommandRegistry& commands, const std::string& name, Handler handler)
	{
		commands.Register(name,
			[handler = std::move(handler)](const Arguments& arguments)
			{
				if (running && running->ready)
				{
					handler(*running, arguments);
				}
				else if (waiting.size() < 64)
				{
					waiting.push_back(
						[handler, arguments](Director& director)
						{
							handler(director, arguments);
						});
				}
			});
	}

} // namespace Sandbox
