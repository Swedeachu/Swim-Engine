#include "Engine/Systems/Replay/Runtime/ReplayOffscreenRenderer.h"

#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/Transform.h"
#include "Engine/Logging/Log.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/SceneViewports.h"
#include "Engine/Systems/Renderer/Visibility/RenderViewDesc.h"
#include "Engine/Systems/Replay/ReplayPlayer.h"
#include "Engine/Systems/Replay/Runtime/SceneReplayPresenter.h"
#include "Engine/Systems/Scene/Scene.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <future>
#include <unordered_set>

namespace Engine
{

	using namespace Swim::Replay;

	namespace
	{

		std::array<float, 16> RowMajor(const glm::mat4& m)
		{
			std::array<float, 16> out{};

			for (int r = 0; r < 4; ++r)
			{
				for (int c = 0; c < 4; ++c)
				{
					out[static_cast<std::size_t>(r * 4 + c)] = m[c][r];
				}
			}

			return out;
		}

		glm::mat4 CameraWorld(const CameraPose& pose)
		{
			const glm::quat rotation(pose.Rotation[3], pose.Rotation[0], pose.Rotation[1], pose.Rotation[2]);
			return glm::translate(glm::mat4(1.0f), glm::vec3(pose.Position[0], pose.Position[1], pose.Position[2])) *
				glm::mat4_cast(glm::normalize(rotation));
		}

	} // namespace

	struct ReplayOffscreenRenderer::State
	{
		enum class Step : std::uint8_t
		{
			Open,
			Opening, // The worker opens and seeks.
			Present,
			Resolve,
			Draw,
			Read,
		};

		ReplayOffscreenDesc Desc;
		std::deque<ReplayOffscreenJob> Jobs; // Front: the current one.
		Step Current = Step::Open;
		std::uint32_t Updates = 0;
		Scene Private{ "Replay offscreen" };
		std::unique_ptr<ReplayPlayer> Player; // Away on the worker while Opening.
		std::filesystem::path PlayerPath;

		struct Opened
		{
			std::unique_ptr<ReplayPlayer> Player;
			std::string Error;
		};

		std::future<Opened> Opening;
		std::vector<SceneViewportItem> HostItems;
		CameraPose Pose;					 // The job's, after HostCamera.
		std::unordered_set<NodeId> Hidden; // Nodes the job leaves out (HostCamera), with descendants.
		std::unique_ptr<SceneReplayPresenter> Presenter;
		SceneViewportHandle Viewport;
		std::uint32_t ViewportWidth = 0;
		std::uint32_t ViewportHeight = 0;
		ReplayOffscreenStats Stats;

		SceneViewports* Viewports() const { return Desc.Render.Renderer ? &Desc.Render.Renderer->GetViewports() : nullptr; }

		void DestroyViewport()
		{
			if (Viewport && Viewports())
			{
				Viewports()->Destroy(Viewport, Desc.Render.Renderer->GetLastCompletion());
			}

			Viewport = {};
		}

		// Takes the player back from the worker (waits for it).
		void JoinOpening()
		{
			if (!Opening.valid())
			{
				return;
			}

			Opened opened = Opening.get();
			Player = std::move(opened.Player);

			if (!Player)
			{
				PlayerPath.clear();
			}
		}

		void Finish(Swim::Tooling::Image image, std::string error)
		{
			JoinOpening(); // A cancelled job may still be opening.
			ReplayOffscreenJob job = std::move(Jobs.front());
			Jobs.pop_front();
			Presenter.reset(); // Its entities leave the private scene; the cache keeps the assets.
			HostItems.clear();
			Stats.LastUpdates = Updates;
			Current = Step::Open;
			Updates = 0;
			++(error.empty() ? Stats.Rendered : Stats.Failed);

			if (job.Done)
			{
				job.Done(std::move(image), std::move(error));
			}
		}

		void Open(ReplayOffscreenJob& job)
		{
			if (!Desc.Cache || !Viewports() || !Desc.Render.Meshes || !Desc.Render.Materials)
			{
				Finish({}, "no renderer or asset cache");
				return;
			}

			if (job.Width == 0 || job.Height == 0 || job.Width > Desc.MaxSize || job.Height > Desc.MaxSize)
			{
				Finish({}, "size out of range");
				return;
			}

			// Opening the file and decoding from the keyframe before the time are the slow part:
			// a worker does them with the player to itself, so no frame waits.
			const bool reopen = !Player || PlayerPath != job.Recording;
			std::unique_ptr<ReplayPlayer> player = reopen ? std::make_unique<ReplayPlayer>() : std::move(Player);
			PlayerPath = job.Recording;
			Opening = std::async(std::launch::async,
				[player = std::move(player), reopen, path = job.Recording, project = job.Project, time = job.Time]() mutable
				{
					Opened opened;
					std::string error;

					if (reopen && !player->Open(path, &error))
					{
						opened.Error = "cannot open " + path.string() + (error.empty() ? "" : ": " + error);
						return opened;
					}

					player->GetProject() = std::move(project);
					player->Refresh();
					player->Seek(time);
					opened.Player = std::move(player);
					return opened;
				});
			Current = Step::Opening;
		}

		// The worker is done: back on the main thread with the player.
		void TakeOpened()
		{
			if (Opening.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
			{
				return;
			}

			Opened opened = Opening.get();

			if (!opened.Player)
			{
				PlayerPath.clear();
				Finish({}, std::move(opened.Error));
				return;
			}

			Player = std::move(opened.Player);
			Current = Step::Present;
		}

		// The pose the job is drawn from and the nodes it leaves out, once per job.
		void ResolveCamera(const ReplayOffscreenJob& job)
		{
			Pose = job.Camera && job.Camera->Valid ? *job.Camera : Player->GetView().Camera;
			std::vector<NodeId> hidden;

			if (Desc.HostCamera)
			{
				Desc.HostCamera(*Player, Pose, hidden);
			}

			// With their descendants (nodes are sorted by id, so a parent may come after its child).
			Hidden.clear();
			Hidden.insert(hidden.begin(), hidden.end());

			for (bool grew = !Hidden.empty(); grew;)
			{
				grew = false;

				for (const NodeState& node : Player->GetView().Nodes)
				{
					if (node.Parent != NoNode && Hidden.contains(node.Parent) && Hidden.insert(node.Id).second)
					{
						grew = true;
					}
				}
			}
		}

		// Next Update: the scene through a fresh presenter (assets from the shared cache).
		void Present()
		{
			SceneReplayPresenterDesc desc;
			desc.Scene = &Private;
			desc.Render = Desc.Render;
			desc.Player = Player.get();
			desc.Cache = Desc.Cache;
			desc.AddBudgetMs = Desc.AddBudgetMs; // Resolve waits for the queue to empty.
			desc.Environment = [](const std::map<std::string, Value>&)
			{
			}; // Never the main view's variables.
			Presenter = std::make_unique<SceneReplayPresenter>(desc);

			if (Desc.Configure)
			{
				Desc.Configure(*Presenter, Private);
			}

			Player->ResetPresented();
			Player->Present(*Presenter);
			ResolveCamera(Jobs.front());
			Current = Step::Resolve;
		}

		// The host's world, once the presenter has everything: true when it is ready too.
		bool HostReady(const ReplayOffscreenJob& job)
		{
			if (!Desc.HostWorld)
			{
				return true;
			}

			HostItems.clear();
			return Desc.HostWorld({ *Player, Private, Pose, job.Width, job.Height }, HostItems);
		}

		SceneViewportScene Build(const ReplayOffscreenJob& job) const
		{
			SceneViewportScene scene;
			const CameraPose& pose = Pose;
			scene.View = RowMajor(glm::inverse(CameraWorld(pose)));
			const float fov = std::isfinite(pose.Fov) && pose.Fov > 1.0f && pose.Fov < 170.0f ? pose.Fov : 60.0f;
			scene.Projection = Swim::Render::PerspectiveReverseZRowMajor(
				glm::radians(fov), static_cast<float>(job.Width) / static_cast<float>(job.Height), 0.05f);
			scene.ClearColor = Desc.ClearColor;
			const entt::registry& registry = Private.GetRegistry();
			std::unordered_set<entt::entity> hidden;

			for (const NodeId id : Hidden)
			{
				if (const entt::entity entity = Presenter->FindEntity(id); entity != entt::null)
				{
					hidden.insert(entity);
				}
			}

			for (const auto [entity, renderer, transform] : registry.view<MeshRenderer, Transform>().each())
			{
				if (!Swim::Render::HasAny(renderer.Flags, Swim::Render::RenderObjectFlags::Visible) || hidden.contains(entity))
				{
					continue;
				}

				const std::array<float, 16> world = RowMajor(transform.GetModelMatrix());

				for (const MeshRendererPart& part : renderer.Parts)
				{
					if (!part.Mesh.IsValid())
					{
						continue;
					}

					SceneViewportItem item;
					item.Mesh = part.Mesh;
					item.Transform = world;

					if (const MaterialDesc* material = Desc.Render.Materials->Find(part.MaterialSet))
					{
						item.Texture = material->BaseColorTexture;
						item.Tint = material->BaseColor;
						item.PointSampled = material->PointSampled;
						item.AlphaCutoff = material->Blend == MaterialBlend::Masked ? material->AlphaCutoff : 0.0f;
						item.Translucent = material->Blend == MaterialBlend::Transparent;
					}
					else
					{
						item.AlphaCutoff = 0.0f;
					}

					scene.Items.push_back(item);
				}
			}

			scene.Items.insert(scene.Items.end(), HostItems.begin(), HostItems.end());
			return scene;
		}

		void Draw(const ReplayOffscreenJob& job)
		{
			SceneViewports& viewports = *Viewports();

			if (!Viewport || ViewportWidth != job.Width || ViewportHeight != job.Height || !viewports.IsValid(Viewport))
			{
				DestroyViewport();
				SceneViewportDesc desc;
				desc.Width = job.Width;
				desc.Height = job.Height;
				desc.PointFilter = false;
				desc.DebugName = "Replay offscreen";
				Viewport = viewports.Create(desc);
				ViewportWidth = job.Width;
				ViewportHeight = job.Height;
			}

			viewports.Draw(Viewport, Build(job));
			viewports.RequestReadback(Viewport); // After that draw (it waits for residency).
			Current = Step::Read;
		}

		void Advance()
		{
			if (Jobs.empty())
			{
				return;
			}

			ReplayOffscreenJob& job = Jobs.front();

			if (++Updates > Desc.TimeoutUpdates)
			{
				Finish({},
					Current == Step::Opening	   ? "the recording did not open in time"
						: Current == Step::Resolve ? "assets did not arrive"
												   : "the frame was not rendered");
				return;
			}

			switch (Current)
			{
			case Step::Open:
				Open(job);
				break;
			case Step::Opening:
				TakeOpened();
				break;
			case Step::Present:
				Present();
				break;
			case Step::Resolve:
				Presenter->Update();

				if (Presenter->GetStats().Late == 0 && Presenter->GetStats().QueuedAdds == 0 && HostReady(job))
				{
					Current = Step::Draw;
				}

				break;
			case Step::Draw:
				Draw(job);
				break;
			case Step::Read:
			{
				Swim::Tooling::Image image;

				if (Viewports()->TakeReadback(Viewport, image.Rgba))
				{
					image.Width = job.Width;
					image.Height = job.Height;
					Finish(std::move(image), {});
				}

				break;
			}
			}
		}
	};

	ReplayOffscreenRenderer::ReplayOffscreenRenderer(ReplayOffscreenDesc desc) : state(std::make_shared<State>())
	{
		state->Desc = std::move(desc);
	}

	ReplayOffscreenRenderer::~ReplayOffscreenRenderer()
	{
		state->JoinOpening();
		state->Presenter.reset();
		state->DestroyViewport();
	}

	void ReplayOffscreenRenderer::Submit(ReplayOffscreenJob job)
	{
		state->Jobs.push_back(std::move(job));
	}

	void ReplayOffscreenRenderer::Update()
	{
		using Clock = std::chrono::steady_clock;
		const auto start = Clock::now();
		const State::Step step = state->Current;
		const bool busy = !state->Jobs.empty();
		state->Advance();
		state->Stats.LastStepMs = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
		state->Stats.MaxStepMs = std::max(state->Stats.MaxStepMs, state->Stats.LastStepMs);

		if (busy && Logging::GetDebugLevel() >= 2 && state->Stats.LastStepMs >= 4.0)
		{
			static constexpr const char* Steps[] = { "open", "opening", "present", "resolve", "draw", "read" };
			char text[128];
			std::snprintf(text, sizeof(text), "[ReplayOffscreenRenderer] %s step %.1f ms", Steps[static_cast<std::size_t>(step)],
				state->Stats.LastStepMs);
			Logging::Write(Logging::Level::Debug, text);
		}
	}

	std::size_t ReplayOffscreenRenderer::GetQueued() const
	{
		return state->Jobs.size();
	}

	void ReplayOffscreenRenderer::Cancel()
	{
		while (!state->Jobs.empty())
		{
			state->Finish({}, "cancelled");
		}
	}

	PreviewRenderer ReplayOffscreenRenderer::MakePreviewRenderer()
	{
		return [weak = std::weak_ptr<State>(state)](const PreviewRequest& request, PreviewReply reply)
		{
			const auto s = weak.lock();
			const auto file = request.Options.find("file");

			if (!s || file == request.Options.end())
			{
				reply({}, !s ? "the offscreen renderer is gone" : "no file option");
				return;
			}

			ReplayOffscreenJob job;
			job.Recording = file->second;
			const auto recording = request.Options.find("recordingTime");

			if (request.Project)
			{
				// Through the clip's project (a copy: the worker seeks with it), at its own time.
				job.Project = *request.Project;
				job.Time = request.Time;
			}
			else
			{
				job.Time = recording != request.Options.end() ? std::strtod(recording->second.c_str(), nullptr) : request.Time;
			}

			if (request.Camera.Valid)
			{
				job.Camera = request.Camera;
			}

			job.Width = request.Width;
			job.Height = request.Height;
			job.Done = std::move(reply);
			s->Jobs.push_back(std::move(job));
		};
	}

	const ReplayOffscreenStats& ReplayOffscreenRenderer::GetStats() const
	{
		return state->Stats;
	}

} // namespace Engine
