#include "Director.h"

#include "Behaviors/BallShooter.h"
#include "Behaviors/BlackHole.h"
#include "Behaviors/ReflectionLabFloor.h"
#include "Ui/UiShowcase.h"

#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>

namespace Sandbox
{

	namespace
	{

		// The first argument as a number, or fallback when it is missing or not one.
		float CommandNumber(const std::vector<std::string>& arguments, float fallback)
		{
			try
			{
				return arguments.empty() ? fallback : std::stof(arguments.front());
			}
			catch (...)
			{
				return fallback;
			}
		}

	} // namespace

	// Effects: drops, rain, fire, the black hole, depth of field and clouds.
	void Director::RegisterEffectCommands(Swim::Commands::CommandRegistry& commands)
	{
		Register(commands, "sandbox.drop",
			[](Director& self, const Arguments& arguments)
			{
				self.SpawnBalls(static_cast<std::uint32_t>(std::clamp(CommandNumber(arguments, 10.0f), 1.0f, 500.0f)));
			});
		Register(commands, "sandbox.rain",
			[](Director& self, const Arguments& arguments)
			{
				self.SetRainBalls(CommandNumber(arguments, 1.0f) != 0.0f);
			});
		Register(commands, "sandbox.fire",
			[](Director& self, const Arguments&)
			{
				if (auto* shooter = self.GetShooter())
				{
					shooter->Fire();
				}
			});
		Register(commands, "sandbox.tab",
			[](Director& self, const Arguments& arguments)
			{
				self.RequestTab(static_cast<std::uint32_t>(std::clamp(CommandNumber(arguments, 0.0f), 0.0f, float(TabCount - 1))));
			});
		// Camera presets: 0 off, 1 clean modern, 2 cinematic 35mm, 3 anamorphic, 4 vintage,
		// 5 neutral photoreal.
		Register(commands, "sandbox.camera",
			[](Director& self, const Arguments& arguments)
			{
				const auto preset = std::clamp(CommandNumber(arguments, 0.0f), 0.0f, float(Engine::CameraPresetCount - 1));
				self.ApplyCameraPreset(static_cast<Engine::CameraPreset>(static_cast<std::uint32_t>(preset)));
			});
		// sandbox.blackhole <x> <y> <z> [gas density]: moves the black hole (like dragging
		// it) and optionally sets its gas density (0: lensing only, as the HUD slider).
		Register(commands, "sandbox.blackhole",
			[](Director& self, const Arguments& arguments)
			{
				const entt::entity place = self.GetBlackHole();

				if (place == entt::null || arguments.size() < 3)
				{
					return;
				}

				auto& transform = self.scene->GetRegistry().get<Engine::Transform>(place);
				transform.SetWorldPosition(
					self.scene->GetRegistry(), glm::vec3(std::stof(arguments[0]), std::stof(arguments[1]), std::stof(arguments[2])));

				if (arguments.size() >= 4)
				{
					if (auto* hole = self.scene->GetBehavior<BlackHole>(place))
					{
						hole->SetGasDensity(std::max(0.0f, std::stof(arguments[3])));
					}
				}
			});
		Register(commands, "sandbox.dof",
			[](Director& self, const Arguments& arguments)
			{
				// sandbox.dof <f-number> [focus metres, 0 = auto]; f-number 0 turns it off.
				if (self.depthOfField)
				{
					const float fNumber = CommandNumber(arguments, 2.8f);
					self.depthOfField->Enabled = fNumber > 0.0f;
					self.depthOfField->Settings.FNumber = std::max(fNumber, 0.7f);
					self.depthOfField->Settings.FocusDistance =
						arguments.size() > 1 ? std::max(std::strtof(arguments[1].c_str(), nullptr), 0.0f) : 0.0f;
				}
			});
		Register(commands, "sandbox.clouds",
			[](Director& self, const Arguments& arguments)
			{
				if (self.clouds)
				{
					const float coverage = std::clamp(CommandNumber(arguments, 0.4f), 0.0f, 1.0f);
					self.clouds->Enabled = coverage > 0.0f;
					self.clouds->Settings.Coverage = coverage;
				}
			});
	}

	// Outline and overlay looks.
	void Director::RegisterOutlineCommands(Swim::Commands::CommandRegistry& commands)
	{
		// sandbox.outline <x y z> [width] [creases 0|1] [rim strength]: outlines a unit box and a
		// pyramid beside it (no arguments: removes them).
		Register(commands, "sandbox.outline",
			[](Director& self, const Arguments& arguments)
			{
				if (!self.outline)
				{
					return;
				}

				self.outline->Clear();

				if (arguments.size() < 3)
				{
					return;
				}

				auto at = [&](std::size_t i, float fallback)
				{
					return i < arguments.size() ? std::strtof(arguments[i].c_str(), nullptr) : fallback;
				};
				Engine::Outline::Object box;
				box.Boxes.push_back({});
				box.Transform = { 1, 0, 0, at(0, 0.0f), 0, 1, 0, at(1, 0.0f), 0, 0, 1, at(2, 0.0f) };
				box.Width = at(3, 2.0f);
				box.Creases = at(4, 0.0f) != 0.0f;
				box.Rim = { 0.4f, 0.8f, 1.0f, at(5, 0.0f) };
				box.HiddenOpacity = 0.3f;
				self.outline->Set(box);
				Engine::Outline::Object pyramid = box;
				pyramid.Boxes.clear();
				const std::array<float, 3> apex{ 0.5f, 1.2f, 0.5f };
				const std::array<std::array<float, 3>, 4> corners{ { { 0, 0, 0 }, { 1, 0, 0 }, { 1, 0, 1 }, { 0, 0, 1 } } };
				for (int i = 0; i < 4; ++i)
				{
					pyramid.Triangles.insert(pyramid.Triangles.end(), { corners[i], corners[(i + 1) % 4], apex });
				}
				pyramid.Triangles.insert(
					pyramid.Triangles.end(), { corners[0], corners[1], corners[2], corners[0], corners[2], corners[3] });
				pyramid.Transform[3] += 1.6f;
				pyramid.Color = { 1.0f, 0.85f, 0.2f, 1.0f };
				self.outline->Set(pyramid);
			});
		// sandbox.overlay <0|1> <x y z> <radius> [fov] [near]: puts every mesh within radius of the
		// point on the first-person overlay layer (or takes it off): drawn in front of the scene.
		Register(commands, "sandbox.overlay",
			[](Director& self, const Arguments& arguments)
			{
				using Flags = Swim::Render::RenderObjectFlags;
				auto at = [&](std::size_t i, float fallback)
				{
					return i < arguments.size() ? std::strtof(arguments[i].c_str(), nullptr) : fallback;
				};
				const bool on = at(0, 1.0f) != 0.0f;
				const glm::vec3 center{ at(1, 0.0f), at(2, 0.0f), at(3, 0.0f) };
				const float radius = at(4, 1.0f);
				auto& registry = self.scene->GetRegistry();

				for (const auto entity : registry.view<Engine::MeshRenderer, Engine::Transform>())
				{
					if (glm::length(registry.get<Engine::Transform>(entity).GetPosition() - center) > radius)
					{
						continue;
					}

					registry.patch<Engine::MeshRenderer>(entity,
						[on](Engine::MeshRenderer& renderer)
						{
							const auto bits = static_cast<std::uint32_t>(renderer.Flags) & ~static_cast<std::uint32_t>(Flags::Overlay);
							renderer.Flags = static_cast<Flags>(bits | (on ? static_cast<std::uint32_t>(Flags::Overlay) : 0u));
						});
				}

				if (auto* render = self.scene->GetRenderServices(); render && render->Settings)
				{
					render->Settings->Overlay.FieldOfView = at(5, render->Settings->Overlay.FieldOfView);
					render->Settings->Overlay.Near = at(6, render->Settings->Overlay.Near);
				}
			});
	}

	// Water, waves, ocean, floaters and water LOD.
	void Director::RegisterWaterCommands(Swim::Commands::CommandRegistry& commands)
	{
		// sandbox.water <0|1> [x y z] [half size] [waves] [murk]: a water rectangle (WaterDemo).
		Register(commands, "sandbox.water",
			[](Director& self, const Arguments& arguments)
			{
				if (!self.water)
				{
					return;
				}

				auto at = [&](std::size_t i, float fallback)
				{
					return i < arguments.size() ? std::strtof(arguments[i].c_str(), nullptr) : fallback;
				};
				self.water->Enabled = at(0, 1.0f) != 0.0f;
				self.water->Center = { at(1, self.water->Center[0]), at(2, self.water->Center[1]), at(3, self.water->Center[2]) };
				self.water->HalfSize = { at(4, self.water->HalfSize[0]), at(4, self.water->HalfSize[1]) };
				self.water->WaveHeight = at(5, self.water->WaveHeight);
				self.water->Murk = at(6, self.water->Murk);
			});
		// sandbox.waves <0|1> [x z] [half size, 0 = endless] [height] [amplitude]: wave water with
		// buoyancy (Engine::WaveWater + a PhysicsWorld fluid volume on the same waves).
		Register(commands, "sandbox.waves",
			[](Director& self, const Arguments& arguments)
			{
				auto at = [&](std::size_t i, float fallback)
				{
					return i < arguments.size() ? std::strtof(arguments[i].c_str(), nullptr) : fallback;
				};
				self.SetWaves(at(0, 1.0f) != 0.0f, { at(1, 0.0f), at(2, 0.0f) }, at(3, 0.0f), at(4, 1.5f), at(5, 0.3f));
			});
		// sandbox.ocean <0|1> [height] [wind m/s]: the FFT ocean with buoyancy on its GPU heights
		// (read back to the CPU, OceanSimulation::SampleSurface).
		Register(commands, "sandbox.ocean",
			[](Director& self, const Arguments& arguments)
			{
				auto at = [&](std::size_t i, float fallback)
				{
					return i < arguments.size() ? std::strtof(arguments[i].c_str(), nullptr) : fallback;
				};
				self.SetOcean(at(0, 1.0f) != 0.0f, at(1, 1.5f), at(2, 10.0f));
			});
		// sandbox.floaters [count] [x y z]: buoyant shapes thrown onto the wave water.
		Register(commands, "sandbox.floaters",
			[](Director& self, const Arguments& arguments)
			{
				auto at = [&](std::size_t i, float fallback)
				{
					return i < arguments.size() ? std::strtof(arguments[i].c_str(), nullptr) : fallback;
				};
				glm::vec3 around(0.0f, 4.0f, 0.0f);

				if (const auto* cameras = self.scene->GetCameraSystem(); cameras && arguments.size() < 4)
				{
					const auto& camera = cameras->GetCamera();
					around = camera.GetPosition() + camera.GetForward() * 12.0f;
				}

				self.SpawnFloaters(static_cast<std::uint32_t>(std::clamp(at(0, 12.0f), 1.0f, 200.0f)),
					{ at(1, around.x), at(2, around.y), at(3, around.z) });
			});
		// sandbox.cutouts [far]: thin alpha-tested cards out to `far` metres.
		Register(commands, "sandbox.cutouts",
			[](Director& self, const Arguments& arguments)
			{
				self.SpawnCutouts(arguments.empty() ? 160.0f : std::clamp(std::strtof(arguments[0].c_str(), nullptr), 10.0f, 1000.0f));
			});
		// sandbox.waterlod <mode> [detail start end] [amplitude start end] [far amplitude]: 0 off,
		// 1 continuous (default distances or the given ones), 2 a hard cut at the detail start
		// (no far field), 3 continuous with the debug tint. Applies to wave water.
		Register(commands, "sandbox.waterlod",
			[](Director& self, const Arguments& arguments)
			{
				if (!self.waveWater)
				{
					return;
				}

				auto at = [&](std::size_t i, float fallback)
				{
					return i < arguments.size() ? std::strtof(arguments[i].c_str(), nullptr) : fallback;
				};
				const int mode = static_cast<int>(at(0, 1.0f));
				Engine::WaterLodSettings lod;
				lod.DetailStart = at(1, lod.DetailStart);
				lod.DetailEnd = std::max(at(2, lod.DetailEnd), lod.DetailStart);
				lod.AmplitudeStart = at(3, lod.AmplitudeStart);
				lod.AmplitudeEnd = std::max(at(4, lod.AmplitudeEnd), lod.AmplitudeStart);
				lod.FarAmplitude = std::clamp(at(5, lod.FarAmplitude), 0.0f, 1.0f);
				lod.Enabled = mode != 0;
				lod.Debug = mode == 3;
				self.waveWater->Settings.Extent = 600.0f;

				if (mode == 2)
				{
					// What a switch to "no water" at one distance (30 m unless given) looks like.
					lod.DetailStart = arguments.size() > 1 ? lod.DetailStart : 30.0f;
					lod.DetailEnd = lod.DetailStart;
					lod.AmplitudeStart = lod.AmplitudeEnd = lod.DetailStart;
					lod.FarAmplitude = 0.0f;
					lod.NormalStart = lod.NormalEnd = lod.DetailStart;
					lod.FarField = false;
					self.waveWater->Settings.Extent = lod.DetailStart;
				}

				self.waveWater->Settings.Lod = lod;
			});
	}

	// Culling, the celestial sky and cloud styles.
	void Director::RegisterSkyCommands(Swim::Commands::CommandRegistry& commands)
	{
		// sandbox.cull <0|1> [x y z] [xray] [occlusion] [wall]: boxes behind a wall culled by
		// Engine::IndirectCuller (CullDemo); xray shows the boxes the culler kept.
		Register(commands, "sandbox.cull",
			[](Director& self, const Arguments& arguments)
			{
				if (!self.cullDemo)
				{
					return;
				}

				auto at = [&](std::size_t i, float fallback)
				{
					return i < arguments.size() ? std::strtof(arguments[i].c_str(), nullptr) : fallback;
				};
				self.cullDemo->Enabled = at(0, 1.0f) != 0.0f;
				self.cullDemo->Origin = { at(1, self.cullDemo->Origin[0]), at(2, self.cullDemo->Origin[1]), at(3, self.cullDemo->Origin[2]) };
				self.cullDemo->Xray = at(4, self.cullDemo->Xray ? 1.0f : 0.0f) != 0.0f;
				self.cullDemo->Occlusion = at(5, self.cullDemo->Occlusion ? 1.0f : 0.0f) != 0.0f;
				self.cullDemo->Wall = at(6, self.cullDemo->Wall ? 1.0f : 0.0f) != 0.0f;
			});
		// sandbox.celestial <0|1> [moon phase] [sidereal angle] [visibility] [star brightness] [sky intensity] [moon size]
		Register(commands, "sandbox.celestial",
			[](Director& self, const Arguments& arguments)
			{
				if (!self.celestial)
				{
					return;
				}

				auto at = [&](std::size_t i, float fallback)
				{
					return i < arguments.size() ? std::strtof(arguments[i].c_str(), nullptr) : fallback;
				};
				self.celestial->Enabled = at(0, 1.0f) != 0.0f;
				self.celestial->Settings.MoonPhase = at(1, self.celestial->Settings.MoonPhase);
				self.celestial->Settings.SiderealAngle = at(2, self.celestial->Settings.SiderealAngle);
				self.celestial->Settings.Visibility = at(3, self.celestial->Settings.Visibility);
				self.celestial->Settings.StarBrightness = at(4, self.celestial->Settings.StarBrightness);

				// [sky intensity]: a dark night sky to see the stars against.
				if (auto* render = self.scene->GetRenderServices(); render && render->Settings && arguments.size() > 5)
				{
					render->Settings->Sky.Intensity = at(5, 1.0f);
					render->Settings->EnvironmentIntensity = 1.1f * at(5, 1.0f);
				}

				self.celestial->Settings.MoonSize = at(6, self.celestial->Settings.MoonSize);
			});
		// sandbox.cloudstyle <0 cumulus | 1 stratocumulus | 2 stratus | 3 cumulonimbus> [bottom top] [cirrus]
		Register(commands, "sandbox.cloudstyle",
			[](Director& self, const Arguments& arguments)
			{
				if (!self.clouds)
				{
					return;
				}

				auto at = [&](std::size_t i, float fallback)
				{
					return i < arguments.size() ? std::strtof(arguments[i].c_str(), nullptr) : fallback;
				};
				self.clouds->ApplyStyle(static_cast<Engine::CloudStyle>(std::clamp(static_cast<int>(at(0, 0.0f)), 0, 3)));
				self.clouds->Settings.BottomAltitude = at(1, self.clouds->Settings.BottomAltitude);
				self.clouds->Settings.TopAltitude = at(2, self.clouds->Settings.TopAltitude);
				self.clouds->Settings.CirrusCoverage = at(3, self.clouds->Settings.CirrusCoverage);
			});
		Register(commands, "sandbox.boxfield",
			[](Director& self, const Arguments& arguments)
			{
				if (self.boxField)
				{
					self.boxField->Enabled = CommandNumber(arguments, 1.0f) != 0.0f;
				}
			});
		// Clouds in the environment cube (reflections, ambient light) on/off.
		Register(commands, "sandbox.cloudenv",
			[](Director& self, const Arguments& arguments)
			{
				if (self.clouds)
				{
					self.clouds->Settings.Environment = CommandNumber(arguments, 1.0f) != 0.0f;
				}
			});
	}

	// The lab floor, probes, planar reflections and SSR.
	void Director::RegisterReflectionCommands(Swim::Commands::CommandRegistry& commands)
	{
		// The reflection lab's floor: 0 checker, 1 green, 2 rainbow (animated), 3 removed.
		Register(commands, "sandbox.labfloor",
			[](Director& self, const Arguments& arguments)
			{
				if (auto* floor = self.GetLabFloor())
				{
					floor->SetMode(static_cast<ReflectionLabFloor::Mode>(
						static_cast<std::uint32_t>(std::clamp(CommandNumber(arguments, 0.0f), 0.0f, 3.0f))));
				}
			});
		// Local reflection probes on/off, and the reflection debug view (0 off, 1 sources, 2 probe age).
		Register(commands, "sandbox.probes",
			[](Director& self, const Arguments& arguments)
			{
				if (auto* render = self.scene->GetRenderServices(); render && render->Settings)
				{
					render->Settings->ReflectionProbes.Enabled = CommandNumber(arguments, 1.0f) != 0.0f;
				}
			});
		Register(commands, "sandbox.planar",
			[](Director& self, const Arguments& arguments)
			{
				if (auto* render = self.scene->GetRenderServices(); render && render->Settings)
				{
					render->Settings->PlanarReflections.Enabled = CommandNumber(arguments, 1.0f) != 0.0f;
				}
			});
		Register(commands, "sandbox.reflectdebug",
			[](Director& self, const Arguments& arguments)
			{
				if (auto* render = self.scene->GetRenderServices(); render && render->Settings)
				{
					render->Settings->ScreenSpace.Reflections.Debug = static_cast<Swim::Render::ReflectionDebugView>(
						static_cast<std::uint32_t>(std::clamp(CommandNumber(arguments, 0.0f), 0.0f, 2.0f)));
				}
			});
		// Screen-space reflection thickness from the back faces (1) or the constant (0).
		Register(commands, "sandbox.ssrbackfaces",
			[](Director& self, const Arguments& arguments)
			{
				if (auto* render = self.scene->GetRenderServices(); render && render->Settings)
				{
					render->Settings->ScreenSpace.Reflections.BackFaces = CommandNumber(arguments, 1.0f) != 0.0f;
				}
			});
		// Whether the clouds in the environment also change the ambient light.
		Register(commands, "sandbox.cloudambient",
			[](Director& self, const Arguments& arguments)
			{
				if (auto* render = self.scene->GetRenderServices(); render && render->Settings)
				{
					render->Settings->EnvironmentFeatureAmbient = CommandNumber(arguments, 1.0f) != 0.0f;
				}
			});
		Register(commands, "sandbox.sunfx",
			[](Director& self, const Arguments& arguments)
			{
				const bool on = CommandNumber(arguments, 1.0f) != 0.0f;

				if (self.sunShafts)
				{
					self.sunShafts->Enabled = on;
				}

				if (self.lensFlare)
				{
					self.lensFlare->Enabled = on;
				}
			});
		// Screen-space reflections and height fog on/off (A/B comparisons from the command line).
		Register(commands, "sandbox.ssr",
			[](Director& self, const Arguments& arguments)
			{
				if (auto* render = self.scene->GetRenderServices(); render && render->Settings)
				{
					render->Settings->ScreenSpace.Reflections.Enabled = CommandNumber(arguments, 1.0f) != 0.0f;
				}
			});
		Register(commands, "sandbox.ssrhalf",
			[](Director& self, const Arguments& arguments)
			{
				if (auto* render = self.scene->GetRenderServices(); render && render->Settings)
				{
					render->Settings->ScreenSpace.Reflections.HalfResolution = CommandNumber(arguments, 1.0f) != 0.0f;
				}
			});
		Register(commands, "sandbox.ssrhistory",
			[](Director& self, const Arguments& arguments)
			{
				if (auto* render = self.scene->GetRenderServices(); render && render->Settings)
				{
					render->Settings->ScreenSpace.Reflections.History = CommandNumber(arguments, 1.0f) != 0.0f;
				}
			});
	}

	// Exposure, fog, zones, the HUD, the showcase, views and the sun.
	void Director::RegisterViewCommands(Swim::Commands::CommandRegistry& commands)
	{
		// Exposure: sandbox.exposure 0 = manual (Manual EV100), 1 = automatic.
		Register(commands, "sandbox.exposure",
			[](Director& self, const Arguments& arguments)
			{
				if (auto* render = self.scene->GetRenderServices(); render && render->Settings)
				{
					render->Settings->Post.Exposure.Mode =
						CommandNumber(arguments, 1.0f) != 0.0f ? Swim::Render::ExposureMode::Automatic : Swim::Render::ExposureMode::Manual;
				}
			});
		Register(commands, "sandbox.fog",
			[](Director& self, const Arguments& arguments)
			{
				if (auto* render = self.scene->GetRenderServices(); render && render->Settings)
				{
					render->Settings->ScreenSpace.Fog.Enabled = CommandNumber(arguments, 1.0f) != 0.0f;
				}
			});
		Register(commands, "sandbox.zone",
			[](Director& self, const Arguments&)
			{
				std::cout << "[Sandbox] Balls in the sound zone: " << self.zoneOccupants << ", scene timers: " << self.scene->GetTimers().GetActiveCount()
						  << '\n';
			});
		Register(commands, "sandbox.hud",
			[](Director& self, const Arguments& arguments)
			{
				self.SetHudVisible(CommandNumber(arguments, 1.0f) != 0.0f);
			});
		Register(commands, "sandbox.showcase",
			[](Director& self, const Arguments& arguments)
			{
				const bool on = CommandNumber(arguments, 1.0f) != 0.0f;

				if (on && self.showcase == entt::null)
				{
					self.showcase = self.scene->CreateEntity("UI showcase");
					self.scene->EmplaceBehavior<UiShowcase>(self.showcase);
					self.scene->SetEnabledStates(self.showcase, AllStates);
					self.scene->AddTag(self.showcase, Engine::Tags::Ui);
				}
				else if (!on && self.showcase != entt::null)
				{
					self.scene->DestroyEntity(self.showcase);
					self.showcase = entt::null;
				}
			});
		Register(commands, "sandbox.view",
			[](Director& self, const Arguments& arguments)
			{
				self.GoToBookmark(static_cast<std::uint32_t>(std::max(0.0f, CommandNumber(arguments, 0.0f))));
			});
		Register(commands, "sandbox.sun",
			[](Director& self, const Arguments& arguments)
			{
				try
				{
					self.SetSunAngles(arguments.size() > 0 ? std::stof(arguments[0]) : self.sunElevation,
						arguments.size() > 1 ? std::stof(arguments[1]) : self.sunAzimuth);
				}
				catch (...)
				{
				}
			});
	}

} // namespace Sandbox
