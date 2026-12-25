#pragma once

#include "Chambers/ChamberTypes.h"
#include "Scenes/PortalScene.h"

#include "Engine/Systems/SceneFile/SceneInsert.h"

#include <memory>
#include <string>
#include <vector>

namespace Portals
{

	// A chamber made by hand: what a scene file of the project holds (Chambers/ChamberTypes.h),
	// with the player, the rifts and the props of PortalScene. White panels take rifts, black ones
	// and metal do not.
	class PortalLab : public PortalScene
	{

	  public:

		using PortalScene::PortalScene;

		int Init() override;

		int Exit() override;

	  protected:

		const char* GetTitle() const override { return title.c_str(); }

		const char* GetMusic() const override { return "music_loop"; }

		glm::vec3 GetSpawn() const override;

		float GetSpawnYaw() const override;

		void ApplyLook() override;

		void LoadWorld() override;

		void UpdateWorld(float dt) override;

		void UpdateWorldSounds() override;

		bool IsLost(const glm::vec3& center, float radius) const override;

		std::optional<float> FindWater(const glm::vec3& position) const override;

		void ShowWorld(float dt) override;

		glm::vec3 GetGroundVelocity(Engine::BodyHandle ground) const override;

	  private:

		struct Start
		{
			glm::vec3 Feet{ 0.0f };
			float Yaw = 0.0f;
			glm::vec3 AreaMin{ 0.0f }; // In the world.
			glm::vec3 AreaMax{ 0.0f };
			bool First = false;
		};

		struct Platform
		{
			entt::entity Entity = entt::null;
			glm::vec3 From{ 0.0f };
			glm::vec3 Travel{ 0.0f };
			float Seconds = 1.0f;
			glm::vec3 Velocity{ 0.0f };
			Engine::SceneAudio::LoopId Loop = 0;
		};

		struct Door
		{
			entt::entity Entity = entt::null;
			ChamberDoor Is;
			glm::vec3 Closed{ 0.0f };
			float Open = 0.0f;
			bool Held = false;
		};

		struct Plate
		{
			entt::entity Entity = entt::null;
			entt::entity Door = entt::null;
			glm::vec3 Center{ 0.0f };
			float Radius = 1.0f;
			bool Pressed = false;
		};

		struct Beacon
		{
			glm::vec3 Center{ 0.0f };
			float Reach = 1.0f;
			bool Reached = false;
		};

		struct Water
		{
			glm::vec3 Min{ 0.0f }; // Down to where it still counts.
			glm::vec3 Max{ 0.0f }; // Its surface.
		};

		// Takes what the scene file put there into the game.
		void BuildWorld();

		bool IsPressed(const Plate& plate) const;

		std::string title = "Portal Lab";
		std::shared_ptr<const Engine::SceneDocument> document;
		Engine::SceneInsert insert;
		std::vector<Start> starts;
		std::size_t start = 0;
		std::vector<Platform> platforms;
		std::vector<Door> doors;
		std::vector<Plate> plates;
		std::vector<Beacon> beacons;
		std::vector<Water> waters;
		float mechanismTime = 0.0f;

	};

} // namespace Portals
