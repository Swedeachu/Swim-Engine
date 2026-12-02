#pragma once

#include "Game/Scenes/PortalScene.h"

namespace Game
{

	// The hand-made chamber (PortalScene has the controls). White panels take rifts, grey
	// ones and metal do not.
	//
	// The room: a gap with a moving platform, a high ledge, a drop shaft whose fall throws you
	// from the tall slab onto the gallery, a pressure plate that holds the door open, and the
	// beacon behind it. The level is the parts list in PortalLabLevel.cpp.
	class PortalLab : public PortalScene
	{

	  public:

		using PortalScene::PortalScene;

	  protected:

		const char* GetTitle() const override { return "Portal Lab"; }

		const char* GetMusic() const override { return "music_loop"; }

		glm::vec3 GetSpawn() const override;

		void LoadWorld() override;

		void BuildWorld();

		void UpdateWorld(float dt) override;

		void UpdateWorldSounds() override;

		bool IsLost(const glm::vec3& center, float radius) const override;

		std::optional<float> FindWater(const glm::vec3& position) const override;

		void ShowWorld(float dt) override;

		glm::vec3 GetGroundVelocity(Engine::BodyHandle ground) const override;

	  private:

		// PortalLabLevel.cpp.
		void BuildLevel();

		void BuildLights();

		void BuildMechanisms();

		void BuildProps();

		// PortalLab.cpp.
		bool IsPlatePressed() const;

		entt::entity platform = entt::null;
		entt::entity door = entt::null;
		entt::entity plate = entt::null;
		entt::entity beacon = entt::null;
		glm::vec3 platformVelocity{ 0.0f };
		float mechanismTime = 0.0f;
		float doorOpen = 0.0f;
		bool platePressed = false;
		bool finished = false;
		bool reachedFarSide = false;
		Engine::SceneAudio::LoopId platformLoop = 0;

	};

} // namespace Game
