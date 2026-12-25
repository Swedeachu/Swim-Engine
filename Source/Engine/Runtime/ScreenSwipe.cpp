#include "Engine/Runtime/ScreenSwipe.h"

#include "Engine/Runtime/LoadingScreen.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Renderer/Features/ScreenTransition.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <utility>

namespace Engine::ScreenSwipe
{

	namespace
	{

		constexpr int KeepFrames = 2; // Of the old screen, before it goes: one may be on its way still.
		constexpr float Seconds = 0.6f;
		constexpr float LongestWait = 5.0f; // Whoever forgot to arrive.
		constexpr float LongestFrame = 1.0f / 30.0f;

		enum class Phase
		{
			None,
			Keep, // The old screen is being kept as a picture.
			Wait, // It stands there.
			Move,
		};

		struct State
		{
			Phase Now = Phase::None;
			float Time = 0.0f; // In this phase.
			int Kept = 0;	   // Frames of the old screen since Cut.
			std::function<void()> Change;
			std::weak_ptr<Engine::ScreenTransition> Picture; // The renderer owns it.
			int Warming = 0;
			std::array<float, 4> Area{}; // Of the window, in pixels: where the kept picture shows the game.
		};

		State& Get()
		{
			static State state;
			return state;
		}

		std::shared_ptr<Engine::ScreenTransition> Feature(Engine::RenderServices* render)
		{
			if (!render || !render->HasRenderer())
			{
				return {};
			}

			auto feature = Get().Picture.lock();

			if (!feature)
			{
				feature = std::make_shared<Engine::ScreenTransition>();
				feature->Enabled = false;
				feature->Stage = Engine::RenderFeatureStage::AfterUi;
				Get().Picture = feature;
				render->Renderer->AddFeature(feature);
			}

			return feature;
		}

		// The game's part of a tool's window (offset, size); nothing: all of it.
		std::array<float, 4> GameArea(Engine::Scene& scene)
		{
			const auto* render = scene.GetRenderServices();

			if (!render || !render->Ui || !render->Ui->HasSceneArea())
			{
				return {};
			}

			const auto offset = render->Ui->GetSceneAreaOffset();
			const auto size = render->Ui->GetSceneAreaSize();
			return { offset.X, offset.Y, size.X, size.Y };
		}

		// How far the screens have moved, 0 .. 1: off at once, most of the way in the first half, and a
		// long soft landing.
		float Travel(float t)
		{
			return 1.0f - std::pow(1.0f - std::pow(std::clamp(t, 0.0f, 1.0f), 1.5f), 3.2f);
		}

		// The push has an ease of its own (TransitionEaseInOut): what it needs to be told to get there.
		float PushProgress(float travel)
		{
			return travel < 0.5f ? std::cbrt(travel * 0.25f) : 1.0f - 0.5f * std::cbrt(2.0f * (1.0f - travel));
		}

		void Show(Engine::Scene& scene)
		{
			State& state = Get();
			const auto feature = Feature(scene.GetRenderServices());

			if (!feature)
			{
				return;
			}

			using Source = Engine::ScreenTransition::Source;
			const bool kept = state.Now == Phase::Wait || state.Now == Phase::Move;
			auto& settings = feature->Settings;
			feature->Enabled = state.Now != Phase::None || state.Warming > 0;
			settings.Program = "TransitionPush";
			settings.LinearProgress = state.Now == Phase::Move ? std::min(state.Time / Seconds, 1.0f) : 0.0f;
			settings.Progress = PushProgress(Travel(settings.LinearProgress));
			settings.Seconds = state.Time;
			settings.Params = {};
			settings.Params[0] = 0.0f;	// The new one comes from the right: everything goes left.
			settings.Params[1] = 0.8f; // Motion blur.
			settings.Params[2] = 0.6f; // The new one's edge shades the old one.
			std::copy(state.Area.begin(), state.Area.end(), settings.Params.begin() + 3); // Only the game slides.
			settings.Capture = kept ? -1 : 0;
			settings.From.From = kept ? Source::Held0 : Source::Live;
			settings.To.From = Source::Live;
		}

	} // namespace

	void Cut(Engine::Scene& scene, std::function<void()> change)
	{
		State& state = Get();
		auto* render = scene.GetRenderServices();

		if (!render || !render->HasRenderer())
		{
			change(); // Nobody is watching.
			return;
		}

		state.Change = std::move(change);

		if (state.Now == Phase::None || state.Now == Phase::Move)
		{
			state.Now = Phase::Keep;
			state.Area = GameArea(scene);
			state.Time = 0.0f;
			state.Kept = 0;
		}

		Show(scene);
	}

	void Go(Engine::Scene& scene, std::string command)
	{
		Cut(scene, [&scene, command = std::move(command)]
			{
				Engine::LoadingScreen::CoverAtOnce(); // Nothing is left to be seen: no fade on top.
				scene.DispatchCommand(command);
			});
	}

	void Arrive(Engine::Scene& scene)
	{
		State& state = Get();

		if (state.Now == Phase::Wait)
		{
			state.Now = Phase::Move;
			state.Time = 0.0f;
			Show(scene);
		}
	}

	void Update(Engine::Scene& scene, float realDt)
	{
		State& state = Get();

		if (state.Warming > 0 && --state.Warming == 0)
		{
			Show(scene);
		}

		if (state.Now == Phase::None)
		{
			return;
		}

		state.Time += std::min(realDt, LongestFrame); // A long frame does not make it leap.

		// The panel has been moved or resized: the kept picture no longer fits it.
		if (GameArea(scene) != state.Area)
		{
			state.Now = Phase::None;
			Show(scene);

			if (const auto change = std::exchange(state.Change, {}))
			{
				change();
			}

			return;
		}

		// A change asked for while the picture stands already goes ahead behind it.
		if ((state.Now == Phase::Keep && ++state.Kept > KeepFrames) || (state.Now == Phase::Wait && state.Change))
		{
			state.Now = Phase::Wait;
			state.Time = 0.0f;
			Show(scene);

			if (const auto change = std::exchange(state.Change, {}))
			{
				change();
			}

			return;
		}

		if (state.Now == Phase::Wait && state.Time > LongestWait)
		{
			Arrive(scene);
		}

		if (state.Now == Phase::Move && state.Time >= Seconds)
		{
			state.Now = Phase::None;
		}

		Show(scene);
	}

	bool Active() { return Get().Now != Phase::None; }

	bool Waiting() { return Get().Now == Phase::Wait; }

	void Prepare(Engine::Scene& scene)
	{
		if (Get().Now == Phase::None && Get().Picture.expired())
		{
			Get().Warming = 3;
			Show(scene);
		}
	}

} // namespace Engine::ScreenSwipe
