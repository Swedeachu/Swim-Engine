#include "Engine/Systems/Replay/Runtime/SceneReplayPresenter.h"

#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Components/Light.h"
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/ParticleEmitter.h"
#include "Engine/Components/Transform.h"
#include "Engine/Logging/Log.h"
#include "Engine/Systems/Audio/AudioSystem.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Features/RenderMask.h"
#include "Engine/Systems/Renderer/Features/CameraEffects.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"
#include "Engine/Systems/Replay/Runtime/SceneReplaySource.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/Tooling/Json.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>
#include <unordered_map>

namespace Engine
{

	using namespace Swim::Replay;
	using Swim::Render::RenderObjectFlags;
	using Swim::Tooling::Json;

	namespace
	{

		glm::vec3 ToGlm(const Vec3& v)
		{
			return { v[0], v[1], v[2] };
		}

		glm::quat ToGlm(const Quat& q)
		{
			return glm::quat(q[3], q[0], q[1], q[2]);
		}

		float ScalarOf(const Value& value)
		{
			if (const float* f = std::get_if<float>(&value))
			{
				return *f;
			}

			if (const std::int64_t* i = std::get_if<std::int64_t>(&value))
			{
				return static_cast<float>(*i);
			}

			if (const bool* b = std::get_if<bool>(&value))
			{
				return *b ? 1.0f : 0.0f;
			}

			return 0.0f;
		}

		std::array<float, 3> ColorOf(const Value& value)
		{
			if (const Vec3* v = std::get_if<Vec3>(&value))
			{
				return *v;
			}

			const float f = ScalarOf(value);
			return { f, f, f };
		}

		using PostProcessSettings = Swim::Render::PostProcessSettings;

		// Environment keys that drive post-processing directly (the rest go to console variables).
		struct PostKey
		{
			std::string_view Name;
			void (*Apply)(PostProcessSettings& post, const Value& value);
		};

		constexpr PostKey PostKeys[] = {
			{ "post.exposure",
				[](PostProcessSettings& post, const Value& value)
				{
					post.Exposure.Compensation = ScalarOf(value);
				} },
			{ "post.ev100",
				[](PostProcessSettings& post, const Value& value)
				{
					post.Exposure.Mode = Swim::Render::ExposureMode::Manual;
					post.Exposure.ManualEv100 = ScalarOf(value);
				} },
			{ "grade.temperature",
				[](PostProcessSettings& post, const Value& value)
				{
					post.Grading.Temperature = std::clamp(ScalarOf(value), -100.0f, 100.0f);
				} },
			{ "grade.tint",
				[](PostProcessSettings& post, const Value& value)
				{
					post.Grading.Tint = std::clamp(ScalarOf(value), -100.0f, 100.0f);
				} },
			{ "grade.contrast",
				[](PostProcessSettings& post, const Value& value)
				{
					post.Grading.Contrast = std::max(ScalarOf(value), 0.01f);
				} },
			{ "grade.saturation",
				[](PostProcessSettings& post, const Value& value)
				{
					post.Grading.Saturation = std::max(ScalarOf(value), 0.0f);
				} },
			{ "grade.slope",
				[](PostProcessSettings& post, const Value& value)
				{
					post.Grading.Slope = ColorOf(value);
				} },
			{ "grade.offset",
				[](PostProcessSettings& post, const Value& value)
				{
					post.Grading.Offset = ColorOf(value);
				} },
			{ "grade.power",
				[](PostProcessSettings& post, const Value& value)
				{
					const std::array<float, 3> power = ColorOf(value);
					post.Grading.Power = { std::max(power[0], 0.01f), std::max(power[1], 0.01f), std::max(power[2], 0.01f) };
				} },
			{ "bloom.intensity",
				[](PostProcessSettings& post, const Value& value)
				{
					post.Bloom.Intensity = std::max(ScalarOf(value), 0.0f);
				} },
		};

		// False for a name that is not a post key.
		bool ApplyPost(PostProcessSettings& post, const std::string& name, const Value& value)
		{
			for (const auto& key : PostKeys)
			{
				if (key.Name == name)
				{
					key.Apply(post, value);
					return true;
				}
			}

			return false;
		}

		bool IsPostName(std::string_view name)
		{
			return name.starts_with("post.") || name.starts_with("grade.") || name.starts_with("bloom.");
		}

		std::string ValueText(const Value& value)
		{
			return std::visit(
				[](const auto& v) -> std::string
				{
					using T = std::decay_t<decltype(v)>;

					if constexpr (std::is_same_v<T, bool>)
					{
						return v ? "1" : "0";
					}
					else if constexpr (std::is_same_v<T, std::string>)
					{
						return v;
					}
					else if constexpr (std::is_same_v<T, std::int64_t> || std::is_same_v<T, AssetId>)
					{
						return std::to_string(v);
					}
					else if constexpr (std::is_same_v<T, float>)
					{
						return std::to_string(v);
					}
					else
					{
						std::string text;

						for (float f : v)
						{
							text += (text.empty() ? "" : " ") + std::to_string(f);
						}

						return text;
					}
				},
				value);
		}

	} // namespace

	struct SceneReplayPresenter::State
	{
		SceneReplayPresenterDesc Desc;
		std::unordered_map<NodeId, entt::entity> Entities;
		std::unordered_map<std::string, IReplayPresenter*> Kinds;

		// Resolved assets (by kind, hash and key, stable across recordings): the shared cache,
		// or a private one made on first use.
		std::shared_ptr<ReplayAssetCache> Cache;
		bool OwnCache = true;
		// Entities created before their assets were resident, with their latest state.
		std::unordered_map<NodeId, NodeState> Late;
		// Emitters whose description is still decoding (asynchronous cache): filled in by Update.
		std::unordered_map<NodeId, AssetId> LateEmitters;
		// Nodes added but not created yet (AddBudgetMs), with their latest state.
		std::unordered_map<NodeId, NodeState> Queued;
		// The last camera pose presented (cut detection), and how many Updates remain in which
		// late entities appearing re-snap the exposure measured without them at the cut.
		std::optional<CameraPose> LastPose;
		int ResnapUpdates = 0;

		// A node whose material parameters differ from its material asset: a material of its
		// own, made from the asset's (Base) and updated in place as the parameters change.
		struct Variant
		{
			std::uint32_t Set = 0;
			std::uint32_t Base = 0;
			MaterialDesc Desc;
		};

		std::unordered_map<NodeId, Variant> Variants;
		SceneReplayPresenterStats Stats;

		// Debug level 2: where Create's time goes this Update (milliseconds), and the asset
		// work it did on the frame (cache lookups that waited, meshes the library resolved).
		struct CreateTimes
		{
			bool On = false;
			double Entity = 0.0;   // CreateEntity and the Transform.
			double Assets = 0.0;   // Mesh and material lookups.
			double Variant = 0.0;  // Per-node material variants.
			double Renderer = 0.0; // Adding the MeshRenderer (scene and GPU scene hooks).
			double Other = 0.0;	   // Lights and emitters.
			double Emitters = 0.0; // Of Other: emitter lookups (decoding their bytes).
			double Slowest = 0.0;
			NodeId SlowestNode = 0;
			std::size_t Waited = 0;
			std::size_t Variants = 0;
		} Times;

		struct SavedCamera
		{
			glm::vec3 Position;
			glm::quat Rotation;
			float Fov;
		};

		std::optional<SavedCamera> Camera;
		std::optional<std::pair<bool, DepthOfField::SettingsData>> Focus;
		std::map<std::string, std::string> Variables;		   // Original values of changed console variables.
		std::optional<Swim::Render::PostProcessSettings> Post; // Original post-processing while keys drive it.

		void RestorePost()
		{
			if (Post && Desc.Render.Settings)
			{
				Desc.Render.Settings->Post = *Post;
			}

			Post.reset();
		}

		const std::string& KindName(NameId kind) const { return Desc.Player->GetNames().Get(kind); }

		IReplayPresenter* Forward(NameId kind) const
		{
			const auto found = Kinds.find(KindName(kind));
			return found == Kinds.end() ? nullptr : found->second;
		}

		const Value* Prop(const NodeState& node, std::string_view name) const
		{
			const auto id = Desc.Player->GetNames().Find(name);
			return id ? node.Find(*id) : nullptr;
		}

		float Float(const NodeState& node, std::string_view name, float fallback) const
		{
			const Value* value = Prop(node, name);

			if (const float* f = value ? std::get_if<float>(value) : nullptr)
			{
				return *f;
			}

			if (const std::int64_t* i = value ? std::get_if<std::int64_t>(value) : nullptr)
			{
				return static_cast<float>(*i);
			}

			return fallback;
		}

		bool Bool(const NodeState& node, std::string_view name, bool fallback) const
		{
			const Value* value = Prop(node, name);
			const bool* b = value ? std::get_if<bool>(value) : nullptr;
			return b ? *b : fallback;
		}

		std::int64_t Int(const NodeState& node, std::string_view name, std::int64_t fallback) const
		{
			const Value* value = Prop(node, name);
			const std::int64_t* i = value ? std::get_if<std::int64_t>(value) : nullptr;
			return i ? *i : fallback;
		}

		ReplayAssetCache& Assets()
		{
			if (!Cache)
			{
				ReplayAssetCacheDesc desc;
				desc.Render = Desc.Render;
				desc.ResolveMesh = Desc.ResolveMesh;
				desc.ResolveMaterial = Desc.ResolveMaterial;
				desc.StoredBytesFirst = Desc.StoredBytesFirst;
				desc.Async = false;
				Cache = std::make_shared<ReplayAssetCache>(std::move(desc));
			}

			return *Cache;
		}

		std::uintptr_t Holder() const { return reinterpret_cast<std::uintptr_t>(this); }

		const Swim::Render::ParticleEmitterDesc* ResolveEmitter(AssetId id) { return Assets().Emitter(*Desc.Player, id, Holder()); }

		// ready: false when a mesh or material is still on its way (asynchronous cache); the
		// renderer then has no parts yet (callers keep an entity's current parts meanwhile).
		MeshRenderer Renderer(const NodeState& node, bool* ready = nullptr, bool timed = false)
		{
			using Clock = std::chrono::steady_clock;
			const auto lookups = timed ? Clock::now() : Clock::time_point{};
			const std::size_t waitedBefore = timed ? Assets().GetStats().Waited : 0;
			MeshRenderer renderer;
			MeshRendererPart part;
			ReplayAssetCache& assets = Assets();
			const bool wait = !assets.IsAsync();
			part.Mesh = node.Assets.size() > 0 ? assets.Mesh(*Desc.Player, node.Assets[0], wait, Holder()) : MeshLibrary::MeshHandle{};
			part.MaterialSet = node.Assets.size() > 1 ? assets.Material(*Desc.Player, node.Assets[1], wait, Holder())
													  : Swim::Render::GpuInstanceRecord::InvalidIndex;
			const bool resident = (node.Assets.size() < 1 || assets.IsReady(*Desc.Player, node.Assets[0])) &&
				(node.Assets.size() < 2 || assets.IsReady(*Desc.Player, node.Assets[1]));

			if (ready)
			{
				*ready = resident;
			}

			if (timed)
			{
				Times.Assets += std::chrono::duration<double, std::milli>(Clock::now() - lookups).count();
				Times.Waited += static_cast<std::size_t>(assets.GetStats().Waited - waitedBefore);
			}

			if (part.Mesh.IsValid() && resident)
			{
				if (node.Assets.size() > 1 && part.MaterialSet != Swim::Render::GpuInstanceRecord::InvalidIndex)
				{
					const auto variant = timed ? Clock::now() : Clock::time_point{};
					const std::size_t variants = Variants.size();
					part.MaterialSet = MaterialFor(node, part.MaterialSet);

					if (timed)
					{
						Times.Variant += std::chrono::duration<double, std::milli>(Clock::now() - variant).count();
						Times.Variants += Variants.size() > variants ? 1u : 0u;
					}
				}

				renderer.Parts.push_back(part);
			}

			renderer.Flags = RenderObjectFlags::None;

			if (node.Visible)
			{
				renderer.Flags = renderer.Flags | RenderObjectFlags::Visible;
			}

			if (Bool(node, "castShadows", true))
			{
				renderer.Flags = renderer.Flags | RenderObjectFlags::CastShadows;
			}

			// The render mask layer the node was tagged with (Features/RenderMask.h).
			if (const auto mask = Int(node, "mask", 0); mask > 0 && mask < 8)
			{
				renderer.Flags = WithRenderMask(renderer.Flags, static_cast<RenderMaskLayer>(mask));
			}

			return renderer;
		}

		static bool SameMaterial(const MaterialDesc& a, const MaterialDesc& b)
		{
			return a.BaseColor == b.BaseColor && a.Emissive == b.Emissive && a.Metallic == b.Metallic && a.Roughness == b.Roughness &&
				a.OcclusionStrength == b.OcclusionStrength && a.NormalScale == b.NormalScale && a.Blend == b.Blend &&
				a.AlphaCutoff == b.AlphaCutoff && a.DoubleSided == b.DoubleSided && a.PointSampled == b.PointSampled &&
				a.BaseColorTexture == b.BaseColorTexture && a.MetallicRoughnessTexture == b.MetallicRoughnessTexture &&
				a.NormalTexture == b.NormalTexture && a.EmissiveTexture == b.EmissiveTexture && a.OcclusionTexture == b.OcclusionTexture;
		}

		// The material a node draws: its asset's (base), or with recorded parameters a
		// material of its own over it, made once and then updated in place.
		std::uint32_t MaterialFor(const NodeState& node, std::uint32_t base)
		{
			MaterialLibrary& materials = *Desc.Render.Materials;
			const MaterialDesc* asset = materials.Find(base);
			MaterialDesc desc = asset ? *asset : MaterialDesc{};

			if (!asset || !ReplayAssets::ApplyMaterialParameters(node, Desc.Player->GetNames(), desc))
			{
				ReleaseVariant(node.Id);
				return base;
			}

			auto found = Variants.find(node.Id);

			if (found != Variants.end() && found->second.Base == base)
			{
				if (!SameMaterial(found->second.Desc, desc))
				{
					materials.Update(found->second.Set, desc);
					found->second.Desc = desc;
					++Stats.MaterialUpdatesInPlace;
				}

				return found->second.Set;
			}

			ReleaseVariant(node.Id);
			MaterialDesc named = desc;
			named.Name = asset->Name + "|node " + std::to_string(node.Id);
			const std::uint32_t set = materials.Create(named);

			if (set == materials.GetDefault())
			{
				return base; // The table is full (it warned): the asset's material as recorded.
			}

			Variants[node.Id] = { set, base, desc };
			return set;
		}

		void ReleaseVariant(NodeId id)
		{
			if (const auto found = Variants.find(id); found != Variants.end())
			{
				Desc.Render.Materials->Release(found->second.Set);
				Variants.erase(found);
			}
		}

		void ReleaseVariants()
		{
			if (Desc.Render.Materials)
			{
				for (const auto& [id, variant] : Variants)
				{
					Desc.Render.Materials->Release(variant.Set);
				}
			}

			Variants.clear();
		}

		Light MakeLight(const NodeState& node) const
		{
			Light light;
			const Value* type = Prop(node, "type");
			const std::string* name = type ? std::get_if<std::string>(type) : nullptr;
			light.Kind = !name			 ? LightKind::Point
				: *name == "directional" ? LightKind::Directional
				: *name == "spot"		 ? LightKind::Spot
										 : LightKind::Point;

			if (const Value* color = Prop(node, "color"))
			{
				if (const Vec3* c = std::get_if<Vec3>(color))
				{
					light.Color = ToGlm(*c);
				}
			}

			light.Intensity = Float(node, "intensity", light.Intensity);
			light.Range = Float(node, "range", light.Range);
			light.InnerCone = Float(node, "innerCone", light.InnerCone);
			light.OuterCone = Float(node, "outerCone", light.OuterCone);
			light.CastShadows = Bool(node, "castShadows", light.CastShadows);
			light.ShadowPriority = Float(node, "shadowPriority", light.ShadowPriority);
			light.Enabled = node.Visible;
			return light;
		}

		DepthOfField* FindFocus() const
		{
			if (!Desc.Render.Renderer)
			{
				return nullptr;
			}

			for (const auto& feature : Desc.Render.Renderer->GetFeatures())
			{
				if (auto* focus = dynamic_cast<DepthOfField*>(feature.get()))
				{
					return focus;
				}
			}

			return nullptr;
		}

		void RestoreFocus()
		{
			if (Focus)
			{
				if (DepthOfField* focus = FindFocus())
				{
					focus->Enabled = Focus->first;
					focus->Settings = Focus->second;
				}

				Focus.reset();
			}
		}

		void RestoreVariable(const std::string& name, const std::string& text)
		{
			if (Desc.Commands)
			{
				if (Swim::Commands::ConsoleVariable* variable = Desc.Commands->FindVariable(name))
				{
					variable->SetFromText(text);
				}
			}
		}

		void RequestCut()
		{
			if (Desc.Cameras)
			{
				Desc.Cameras->RequestCameraCut();
				++Stats.CameraCuts;
			}
		}

		bool IsCut(const CameraPose& pose) const
		{
			if (!LastPose || pose.Shot != LastPose->Shot || pose.Camera != LastPose->Camera)
			{
				return true;
			}

			const glm::quat a = ToGlm(LastPose->Rotation);
			const glm::quat b = ToGlm(pose.Rotation);
			const float degrees = glm::degrees(2.0f * std::acos(std::min(std::abs(glm::dot(a, b)), 1.0f)));
			return glm::distance(ToGlm(LastPose->Position), ToGlm(pose.Position)) > Desc.CutDistance || degrees > Desc.CutDegrees;
		}

		// The entity for a mesh, light or emitter node.
		void Create(const NodeState& node)
		{
			using Clock = std::chrono::steady_clock;
			const bool timed = Times.On;
			const auto begin = timed ? Clock::now() : Clock::time_point{};
			const auto since = [](Clock::time_point from)
			{
				return std::chrono::duration<double, std::milli>(Clock::now() - from).count();
			};
			const std::string& kind = KindName(node.Kind);
			const bool mesh = kind == Names::Mesh;
			const bool light = kind == Names::Light;
			Scene& scene = *Desc.Scene;
			const entt::entity entity = scene.CreateEntity();
			Entities[node.Id] = entity;
			scene.AddComponent(entity, Transform(ToGlm(node.Pose.Position), ToGlm(node.Pose.Scale), ToGlm(node.Pose.Rotation)));

			++Stats.Added;

			if (timed)
			{
				Times.Entity += since(begin);
			}

			const auto rest = timed ? Clock::now() : Clock::time_point{};

			if (mesh)
			{
				bool ready = true;
				MeshRenderer renderer = Renderer(node, &ready, timed);
				const auto added = timed ? Clock::now() : Clock::time_point{};
				scene.AddComponent(entity, std::move(renderer));

				if (timed)
				{
					Times.Renderer += since(added);
				}

				if (!ready)
				{
					// Drawn once its assets are resident (Update); the frame never waits for them.
					Late[node.Id] = node;
					++Stats.NotReadyAtAdd;
				}
			}
			else if (light)
			{
				scene.AddComponent(entity, MakeLight(node));
			}
			else
			{
				ParticleEmitter particles;
				const auto lookup = timed ? Clock::now() : Clock::time_point{};

				if (const auto* desc = node.Assets.empty() ? nullptr : ResolveEmitter(node.Assets[0]))
				{
					particles.Desc = *desc;
				}
				else if (!node.Assets.empty() && !Assets().IsReady(*Desc.Player, node.Assets[0]))
				{
					LateEmitters[node.Id] = node.Assets[0];
				}

				if (timed)
				{
					Times.Emitters += since(lookup);
				}

				particles.Emitting = node.Visible && Bool(node, "emitting", true);
				scene.AddComponent(entity, std::move(particles));
			}

			if (timed)
			{
				if (!mesh)
				{
					Times.Other += since(rest);
				}

				if (const double total = since(begin); total > Times.Slowest)
				{
					Times.Slowest = total;
					Times.SlowestNode = node.Id;
				}
			}
		}

		// Where queued nodes are measured from: the presented camera, else the scene camera.
		glm::vec3 Eye() const
		{
			if (LastPose)
			{
				return ToGlm(LastPose->Position);
			}

			return Desc.Cameras ? Desc.Cameras->GetCamera().GetPosition() : glm::vec3(0.0f);
		}

		// Creates queued nodes, nearest first, until the budget is spent (at least one).
		void DrainQueue()
		{
			if (Queued.empty())
			{
				return;
			}

			using Clock = std::chrono::steady_clock;
			const auto start = Clock::now();
			const glm::vec3 eye = Eye();
			std::vector<std::pair<float, NodeId>> order;
			order.reserve(Queued.size());

			for (const auto& [id, node] : Queued)
			{
				const glm::vec3 offset = ToGlm(node.Pose.Position) - eye;
				order.emplace_back(glm::dot(offset, offset), id);
			}

			std::sort(order.begin(), order.end());

			for (const auto& [distance, id] : order)
			{
				const auto found = Queued.find(id);
				Create(found->second);
				Queued.erase(found);

				if (std::chrono::duration<double, std::milli>(Clock::now() - start).count() >= Desc.AddBudgetMs)
				{
					break;
				}
			}

			if (Logging::GetDebugLevel() >= 2 && !Queued.empty())
			{
				Logging::Write(
					Logging::Level::Debug, "[SceneReplayPresenter] add budget spent, " + std::to_string(Queued.size()) + " nodes queued");
			}
		}
	};

	SceneReplayPresenter::SceneReplayPresenter(SceneReplayPresenterDesc desc) : state(std::make_unique<State>())
	{
		state->Desc = std::move(desc);
		state->Cache = state->Desc.Cache;
		state->OwnCache = !state->Cache;
	}

	SceneReplayPresenter::~SceneReplayPresenter()
	{
		ReleaseAssets();
	}

	void SceneReplayPresenter::ReleaseAssets()
	{
		Clear();
		State& s = *state;

		if (!s.Cache)
		{
			return;
		}

		if (s.OwnCache)
		{
			s.Cache->Release();
		}
		else
		{
			s.Cache->Drop(s.Holder());
		}
	}

	void SceneReplayPresenter::Update()
	{
		State& s = *state;

		// Every call, not only when the cache's generation moves: an entity can turn late after
		// the generation it needed was already seen. The list is small.
		// Late entities appearing within a second of a cut re-snap the exposure (below); later
		// ones are adapted to as usual.
		// Queued entities count as late here: the exposure re-snaps once they are all drawn.
		const bool lateBefore = !s.Late.empty() || !s.Queued.empty();
		s.ResnapUpdates = std::max(s.ResnapUpdates - 1, 0);

		if (!s.Desc.Scene || !s.Desc.Player)
		{
			return;
		}

		using Clock = std::chrono::steady_clock;
		const auto start = Clock::now();
		const std::size_t queuedBefore = s.Queued.size();
		s.Times.On = Logging::GetDebugLevel() >= 2;
		s.DrainQueue();
		const auto drained = Clock::now();
		entt::registry& registry = s.Desc.Scene->GetRegistry();
		const std::size_t lateBeforeScan = s.Late.size();
		std::size_t resolved = 0;

		for (auto it = s.LateEmitters.begin(); s.Cache && it != s.LateEmitters.end();)
		{
			if (!s.Cache->IsReady(*s.Desc.Player, it->second))
			{
				++it;
				continue;
			}

			const auto found = s.Entities.find(it->first);
			const auto* desc = s.ResolveEmitter(it->second);

			if (desc && found != s.Entities.end() && registry.valid(found->second) && registry.all_of<ParticleEmitter>(found->second))
			{
				registry.patch<ParticleEmitter>(found->second,
					[&](ParticleEmitter& particles)
					{
						particles.Desc = *desc;
						++particles.Revision;
					});
			}

			it = s.LateEmitters.erase(it);
		}

		if (s.Cache && !s.Late.empty())
		{
			// Late entities mostly wait on a few shared assets: each is looked up (and requested
			// again if it was trimmed) once per Update, not once per entity.
			ReplayAssetCache& assets = *s.Cache;
			const bool wait = !assets.IsAsync();
			std::unordered_map<std::uint64_t, bool> resident;
			const auto ready = [&](std::size_t slot, AssetId id)
			{
				const auto [it, added] = resident.try_emplace((std::uint64_t(slot) << 32) | id);

				if (added)
				{
					if (slot == 0)
					{
						(void)assets.Mesh(*s.Desc.Player, id, wait, s.Holder());
					}
					else
					{
						(void)assets.Material(*s.Desc.Player, id, wait, s.Holder());
					}

					it->second = assets.IsReady(*s.Desc.Player, id);
				}

				return it->second;
			};

			// Swapping parts in is spread like creation (AddBudgetMs; at least one per Update), so
			// a shared mesh arriving for thousands of entities does not stall one frame.
			for (auto it = s.Late.begin(); it != s.Late.end();)
			{
				const std::vector<AssetId>& ids = it->second.Assets;

				if ((ids.size() > 0 && !ready(0, ids[0])) || (ids.size() > 1 && !ready(1, ids[1])))
				{
					++it;
					continue;
				}

				if (resolved > 0 && s.Desc.AddBudgetMs > 0.0 &&
					std::chrono::duration<double, std::milli>(Clock::now() - drained).count() >= s.Desc.AddBudgetMs)
				{
					break;
				}

				bool done = false;
				MeshRenderer renderer = s.Renderer(it->second, &done);

				if (!done)
				{
					++it;
					continue;
				}

				const auto found = s.Entities.find(it->first);

				if (found != s.Entities.end() && registry.valid(found->second) && registry.all_of<MeshRenderer>(found->second))
				{
					registry.replace<MeshRenderer>(found->second, std::move(renderer));
				}

				++s.Stats.LateResolved;
				++resolved;
				it = s.Late.erase(it);
			}
		}

		if (Logging::GetDebugLevel() >= 2)
		{
			const auto end = Clock::now();
			const double total = std::chrono::duration<double, std::milli>(end - start).count();

			if (total >= 4.0)
			{
				const auto& t = s.Times;
				char text[512];
				std::snprintf(text, sizeof(text),
					"[SceneReplayPresenter] update %.1f ms: adds %.1f ms (%zu of %zu queued), late %.1f ms (%zu resolved of %zu); "
					"creates: entity %.2f, assets %.2f (%zu waited), variants %.2f (%zu new), renderer %.2f, other %.2f (emitter "
					"lookups %.2f) ms, slowest %.2f ms (node %llu)",
					total, std::chrono::duration<double, std::milli>(drained - start).count(), queuedBefore - s.Queued.size(), queuedBefore,
					std::chrono::duration<double, std::milli>(end - drained).count(), resolved, lateBeforeScan, t.Entity, t.Assets,
					t.Waited, t.Variant, t.Variants, t.Renderer, t.Other, t.Emitters, t.Slowest,
					static_cast<unsigned long long>(t.SlowestNode));
				Logging::Write(Logging::Level::Debug, text);
			}
		}

		s.Times = {};

		// A cut snapped the exposure to a view missing the entities that were late then; now
		// that they are drawn, snap again rather than adapt for a second.
		if (lateBefore && s.Late.empty() && s.Queued.empty() && s.ResnapUpdates > 0)
		{
			s.ResnapUpdates = 0;
			s.RequestCut();
		}
	}

	ReplayAssetCache& SceneReplayPresenter::GetCache()
	{
		return state->Assets();
	}

	SceneReplayPresenterStats SceneReplayPresenter::GetStats() const
	{
		SceneReplayPresenterStats stats = state->Stats;
		stats.Late = state->Late.size();
		stats.QueuedAdds = state->Queued.size();
		stats.MaterialVariants = state->Variants.size();
		return stats;
	}

	void SceneReplayPresenter::ResetStats()
	{
		state->Stats = {};
	}

	void SceneReplayPresenter::RegisterKind(std::string_view kind, IReplayPresenter& presenter)
	{
		state->Kinds[std::string(kind)] = &presenter;
	}

	void SceneReplayPresenter::UnregisterKind(std::string_view kind)
	{
		state->Kinds.erase(std::string(kind));
	}

	void SceneReplayPresenter::Clear()
	{
		State& s = *state;

		if (s.Desc.Scene)
		{
			const entt::registry& registry = s.Desc.Scene->GetRegistry();

			for (const auto& [id, entity] : s.Entities)
			{
				if (registry.valid(entity))
				{
					s.Desc.Scene->DestroyEntity(entity);
				}
			}
		}

		s.Entities.clear();
		s.Late.clear();
		s.LateEmitters.clear();
		s.Queued.clear();
		s.ReleaseVariants();
		s.LastPose.reset();
		s.ResnapUpdates = 0;

		if (s.Camera && s.Desc.Cameras)
		{
			Camera& camera = s.Desc.Cameras->GetCamera();
			camera.SetPosition(s.Camera->Position);
			camera.SetRotation(s.Camera->Rotation);
			camera.SetFieldOfView(s.Camera->Fov);
		}

		s.Camera.reset();
		s.RestoreFocus();

		for (const auto& [name, text] : s.Variables)
		{
			s.RestoreVariable(name, text);
		}

		s.Variables.clear();
		s.RestorePost();
	}

	entt::entity SceneReplayPresenter::FindEntity(NodeId id) const
	{
		const auto found = state->Entities.find(id);
		return found == state->Entities.end() ? entt::null : found->second;
	}

	void SceneReplayPresenter::OnAdd(const NodeState& node)
	{
		State& s = *state;

		if (IReplayPresenter* presenter = s.Forward(node.Kind))
		{
			presenter->OnAdd(node);
			return;
		}

		if (!s.Desc.Scene || !s.Desc.Player || !s.Desc.Render.Meshes || !s.Desc.Render.Materials)
		{
			return;
		}

		const std::string& kind = s.KindName(node.Kind);

		if (kind != Names::Mesh && kind != Names::Light && kind != Names::Emitter)
		{
			return;
		}

		if (s.Desc.AddBudgetMs > 0.0)
		{
			// Created by Update within the budget, nearest the camera first.
			s.Queued[node.Id] = node;
			++s.Stats.DeferredAdds;
			return;
		}

		s.Create(node);
	}

	void SceneReplayPresenter::OnUpdate(const NodeState& node, const NodeState& before)
	{
		State& s = *state;

		if (node.Kind != before.Kind)
		{
			OnRemove(before);
			OnAdd(node);
			return;
		}

		if (IReplayPresenter* presenter = s.Forward(node.Kind))
		{
			presenter->OnUpdate(node, before);
			return;
		}

		// Not created yet: it will be with this state.
		if (const auto queued = s.Queued.find(node.Id); queued != s.Queued.end())
		{
			queued->second = node;
			return;
		}

		const auto found = s.Entities.find(node.Id);

		if (found == s.Entities.end() || !s.Desc.Scene)
		{
			return;
		}

		entt::registry& registry = s.Desc.Scene->GetRegistry();
		const entt::entity entity = found->second;

		if (!registry.valid(entity))
		{
			return;
		}

		if (Transform* transform = registry.try_get<Transform>(entity))
		{
			transform->SetPosition(ToGlm(node.Pose.Position));
			transform->SetRotation(ToGlm(node.Pose.Rotation));
			transform->SetScale(ToGlm(node.Pose.Scale));
		}

		const bool changed = node.Visible != before.Visible || node.Assets != before.Assets || node.Props != before.Props;

		if (!changed)
		{
			return;
		}

		if (registry.all_of<MeshRenderer>(entity))
		{
			bool ready = true;
			MeshRenderer renderer = s.Renderer(node, &ready);
			const MeshRenderer& current = registry.get<MeshRenderer>(entity);

			if (ready)
			{
				s.Late.erase(node.Id);
			}
			else
			{
				// Drawn parts are never swapped for missing ones: they stay until the new ones
				// are resident (Update swaps them in) and only the flags follow the node now.
				s.Late[node.Id] = node;

				if (!current.Parts.empty())
				{
					renderer.Parts = current.Parts;
					++s.Stats.KeptWhileLoading;

					if (Logging::GetDebugLevel() >= 2)
					{
						Logging::Write(Logging::Level::Debug,
							"[SceneReplayPresenter] node " + std::to_string(node.Id) + " keeps its parts: " +
								(node.Assets != before.Assets ? "new assets still loading"
															  : "its assets are not ready (re-keyed or released)"));
					}
				}
			}

			if (node.Visible && renderer.Parts.size() < current.Parts.size())
			{
				++s.Stats.DroppedParts;

				if (Logging::GetDebugLevel() >= 2)
				{
					Logging::Write(Logging::Level::Debug,
						"[SceneReplayPresenter] node " + std::to_string(node.Id) + " drops from " + std::to_string(current.Parts.size()) +
							" to " + std::to_string(renderer.Parts.size()) + " parts while visible");
				}
			}

			if (renderer.Parts != current.Parts || renderer.Flags != current.Flags)
			{
				registry.replace<MeshRenderer>(entity, std::move(renderer));
			}
		}
		else if (registry.all_of<Light>(entity))
		{
			registry.replace<Light>(entity, s.MakeLight(node));
		}
		else if (registry.all_of<ParticleEmitter>(entity))
		{
			registry.patch<ParticleEmitter>(entity,
				[&](ParticleEmitter& particles)
				{
					if (node.Assets != before.Assets || s.Int(node, "revision", 0) != s.Int(before, "revision", 0))
					{
						s.LateEmitters.erase(node.Id);

						if (const auto* desc = node.Assets.empty() ? nullptr : s.ResolveEmitter(node.Assets[0]))
						{
							particles.Desc = *desc;
						}
						else if (!node.Assets.empty() && !s.Assets().IsReady(*s.Desc.Player, node.Assets[0]))
						{
							s.LateEmitters[node.Id] = node.Assets[0];
						}

						++particles.Revision;
					}

					particles.Emitting = node.Visible && s.Bool(node, "emitting", true);
				});
		}
	}

	void SceneReplayPresenter::OnRemove(const NodeState& node)
	{
		State& s = *state;

		if (IReplayPresenter* presenter = s.Forward(node.Kind))
		{
			presenter->OnRemove(node);
			return;
		}

		const auto found = s.Entities.find(node.Id);
		s.Late.erase(node.Id);
		s.LateEmitters.erase(node.Id);
		s.Queued.erase(node.Id);
		s.ReleaseVariant(node.Id);

		if (found == s.Entities.end())
		{
			return;
		}

		if (s.Desc.Scene && s.Desc.Scene->GetRegistry().valid(found->second))
		{
			s.Desc.Scene->DestroyEntity(found->second);
		}

		s.Entities.erase(found);
	}

	void SceneReplayPresenter::OnEvent(const ReplayEvent& event)
	{
		State& s = *state;

		if (IReplayPresenter* presenter = s.Forward(event.Kind))
		{
			presenter->OnEvent(event);
			return;
		}

		if (!s.Desc.Audio || !s.Desc.Player || s.KindName(event.Kind) != Names::Sound)
		{
			return;
		}

		const AssetRecord* record = s.Desc.Player->GetAsset(event.Asset);

		if (!record || record->Key.empty())
		{
			return;
		}

		// A stored copy plays from the project's store; otherwise the key is the file.
		const auto stored = s.Desc.Player->GetAssetFile(event.Asset);
		NodeState props;
		props.Props = event.Props;
		PlayParams params;
		params.Volume = s.Float(props, "volume", 1.0f);
		params.Pitch = s.Float(props, "pitch", 1.0f);

		if (s.Bool(props, "positional", false))
		{
			params.Position = ToGlm(event.Position);
		}

		s.Desc.Audio->Play(stored ? stored->string() : record->Key, params);
	}

	void SceneReplayPresenter::OnCamera(const CameraPose& pose)
	{
		State& s = *state;

		if (!pose.Valid || !s.Desc.Cameras)
		{
			return;
		}

		Camera& camera = s.Desc.Cameras->GetCamera();

		if (!s.Camera)
		{
			s.Camera = State::SavedCamera{ camera.GetPosition(), camera.GetRotation(), camera.GetFieldOfView() };
		}

		if (s.IsCut(pose))
		{
			s.RequestCut();
			s.ResnapUpdates = s.Late.empty() && s.Queued.empty() ? 0 : 60;

			if (Logging::GetDebugLevel() >= 2)
			{
				Logging::Write(Logging::Level::Debug,
					"[SceneReplayPresenter] camera cut" + (pose.Shot.empty() ? std::string() : " to shot " + pose.Shot) + ", " +
						std::to_string(s.Late.size()) + " entities late");
			}
		}

		s.LastPose = pose;

		camera.SetPosition(ToGlm(pose.Position));
		camera.SetRotation(ToGlm(pose.Rotation));
		camera.SetFieldOfView(pose.Fov);

		if (pose.Aperture <= 0.0f)
		{
			s.RestoreFocus();
			return;
		}

		if (DepthOfField* focus = s.FindFocus())
		{
			if (!s.Focus)
			{
				s.Focus.emplace(focus->Enabled, focus->Settings);
			}

			focus->Enabled = true;
			focus->Settings.FNumber = pose.Aperture;
			focus->Settings.FocusDistance = pose.FocusDistance;
		}
	}

	void SceneReplayPresenter::OnEnvironment(const std::map<std::string, Value>& environment)
	{
		State& s = *state;

		// Post-processing keys apply on top of the settings found before the first one,
		// which come back when no such key is left (or on Clear).
		if (RenderSettings* settings = s.Desc.Render.Settings)
		{
			bool any = false;

			for (const auto& [name, value] : environment)
			{
				any = any || IsPostName(name);
			}

			if (any)
			{
				if (!s.Post)
				{
					s.Post = settings->Post;
				}

				settings->Post = *s.Post;

				for (const auto& [name, value] : environment)
				{
					ApplyPost(settings->Post, name, value);
				}
			}
			else
			{
				s.RestorePost();
			}
		}

		if (s.Desc.Environment)
		{
			s.Desc.Environment(environment);
			return;
		}

		if (!s.Desc.Commands)
		{
			return;
		}

		for (auto it = s.Variables.begin(); it != s.Variables.end();)
		{
			if (!environment.contains(it->first))
			{
				s.RestoreVariable(it->first, it->second);
				it = s.Variables.erase(it);
			}
			else
			{
				++it;
			}
		}

		for (const auto& [name, value] : environment)
		{
			Swim::Commands::ConsoleVariable* variable = s.Desc.Commands->FindVariable(name);

			if (!variable || std::holds_alternative<AssetId>(value))
			{
				continue;
			}

			s.Variables.try_emplace(name, variable->ToString());
			variable->SetFromText(ValueText(value));
		}
	}

} // namespace Engine
