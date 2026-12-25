#pragma once

#include "Engine/Systems/Renderer/Runtime/LiveViews.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/Scene/SceneLook.h"
#include "Engine/Systems/UI/UiDocument.h"
#include "Art/GoalNets.h"

#include <memory>
#include <vector>

namespace SuperStrikers
{

	// Goal nets and live views on plain ground: a ball is shot into a net every two seconds, a
	// man stumbles into the other, a flag blows, and two big screens and a corner of the picture
	// show what other cameras see. Right mouse + WASD: fly. P: raster / path traced.
	class StrikersNetLab : public Engine::Scene
	{

	  public:

		using Engine::Scene::Scene;

		int Init() override;
		void Update(double dt) override;
		int Exit() override;

	  private:

		void BuildFrame(float side, std::uint32_t material);
		void BuildScreens();
		void BuildFlag();
		void MoveBall(float dt);

		Engine::SceneLook look;
		Pitch pitch;
		GoalNets nets;
		MatchSnapshot snapshot;
		entt::entity ball = entt::null;
		entt::entity man = entt::null;
		Engine::ClothSheet flag;
		Engine::ClothPose flagPose;
		entt::entity flagEntity = entt::null;
		std::vector<Engine::LiveViewHandle> views;
		std::vector<std::uint32_t> screenMaterials;
		std::shared_ptr<Swim::UI::UiDocument> document;
		Swim::UI::UiNodeId corner{};
		bool cornerShown = false;
		float time = 0.0f;
		float nextShot = 0.0f;
		int shot = 0;

	};

} // namespace SuperStrikers
