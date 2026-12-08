#pragma once

#include "Game/ManCat/ManCatGame.h"
#include "Game/ThemedPause.h"

#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/Scene/SceneLook.h"
#include "Engine/Systems/UI/UiDocument.h"

#include <array>
#include <future>
#include <memory>
#include <random>

namespace Swim::Commands
{
	class CommandRegistry;
} // namespace Swim::Commands

namespace Game::ManCat
{

	// The title screen: face to face with Man Cat in the storm. Every menu item (and every
	// settings row) cuts to another frozen moment on its own set: watching from his stone cat on
	// the roof, mid-brawl in the street with the thugs frozen around him, hanging off a tower wall
	// on the grapnel line, gliding high over the streets. The rain, the lightning and the wind in
	// his cape keep going. The menu sits on the left in thin
	// capitals: play, the autopilot demo, the controls, the settings, back to the engine's demos.
	class ManCatMenu : public ManCatGame
	{

	  public:

		using ManCatGame::ManCatGame;

		int Init() override;

		void Update(double dt) override;

		int Exit() override;

	  private:

		void BuildMenu();
		void BuildSettings();
		void Choose(int item);
		void Select(int item);
		void Strike(int pose); // Into one of the frozen moments.
		void UpdateTableau(float dt, float realDt);
		void FindSets();
		void PlaceCrowd();

		// Where each set's moments happen: the hero's feet and facing.
		struct Place
		{
			glm::vec3 At{ 0.0f };
			float Yaw = 0.0f;
		};

		std::shared_ptr<Swim::UI::UiDocument> menu;
		std::array<Swim::UI::UiNodeId, 5> items{};
		std::array<Swim::UI::UiNodeId, 5> marks{};
		Swim::UI::UiNodeId title{};
		Swim::UI::UiNodeId list{};
		Swim::UI::UiNodeId fade{};
		Swim::UI::UiNodeId legend{};
		Swim::UI::UiNodeId caption{};
		Swim::UI::UiNodeId captionName{};
		ThemedPause settings;
		int selected = 0;
		int clicked = -1;
		int pose = -1;
		float poseTime = 0.0f;
		float punch = 0.0f; // The camera's jolt as he snaps into a pose.
		glm::vec3 wind{ 0.0f };
		glm::vec3 focus{ 0.0f }; // Between his chest and his head, eased.
		bool focusSet = false;
		entt::entity keyLight = entt::null; // A cool key from the camera's side and a warm city rim behind.
		entt::entity rimLight = entt::null;
		float lift = 0.0f;
		glm::vec4 shot{ 2.6f, 0.0f, 0.9f, 40.0f }; // Camera: distance, height, side, field of view (eased).
		bool leaving = false;
		bool settingsWas = false;
		float clock = 0.0f;
		std::array<bool, 8> was{};
		std::array<Place, 4> places{}; // Roof, street, wall, sky.
		glm::vec3 hook{ 0.0f };		   // The wall set: where the grapnel line is caught.
		int set = -1;
		bool capeCut = false;
		std::array<Actor, 3> crowd{}; // The thugs frozen around him in the street.
		entt::entity rope = entt::null;

	};

	// The loading screen: a little reel while Port Feline is built on another thread. Man Cat
	// glides through the storm over an endless run of lit rooftops and neon, the camera cutting
	// between chase angles; the cat emblem breathes in the corner and a tip about the fight or
	// the city sits low on the left. Then on to Session::NextScene.
	class ManCatLoading : public ManCatGame
	{

	  public:

		using ManCatGame::ManCatGame;

		int Init() override;

		void Update(double dt) override;

		int Exit() override;

	  private:

		void ShowTip(int index);
		void BuildReel();
		void PlaceBlock(std::size_t index, float z);
		void UpdateReel(float dt);

		// One building under the flight path: its body, two bands of lit windows, a sign.
		struct Block
		{
			entt::entity Body = entt::null;
			entt::entity BandX = entt::null;
			entt::entity BandZ = entt::null;
			entt::entity Sign = entt::null;
			entt::entity Glow = entt::null;
			float Z = 0.0f;
		};

		// One length of the street under him: road, kerbs and pavements, lane dashes, a lamp
		// each side and maybe a parked car.
		struct StreetRow
		{
			std::array<entt::entity, 12> Pieces{};
			std::array<entt::entity, 2> Lamps{};
			float Z = 0.0f;
		};

		void PlaceRow(std::size_t index, float z);

		std::vector<Block> blocks;
		std::vector<StreetRow> rows;
		std::vector<entt::entity> cars; // Body and tail lights, two per row.
		std::array<std::uint32_t, 8> streetMaterials{};
		std::array<std::uint32_t, 4> neon{};
		float reelTime = 0.0f;
		int shotIndex = -1;
		bool reel = false;
		std::future<std::shared_ptr<const CityData>> building;
		std::shared_ptr<Swim::UI::UiDocument> document;
		Swim::UI::UiNodeId tipKind{};
		Swim::UI::UiNodeId tipTitle{};
		Swim::UI::UiNodeId tipText{};
		Swim::UI::UiNodeId status{};
		Swim::UI::UiNodeId fill{};
		std::array<Swim::UI::UiNodeId, 3> dots{};
		Swim::UI::UiNodeId emblem{};
		std::mt19937 random{ 77u };
		int tip = 0;
		float time = 0.0f;
		float tipTime = 0.0f;
		float shown = 0.0f;
		bool ready = false;
		bool leaving = false;

	};

	// mancat [menu|play|autopilot] [arena]: opens the title screen, the game, or the game with
	// the autopilot (beside an arena when one is given).
	void RegisterCommands(Swim::Commands::CommandRegistry& commands);

} // namespace Game::ManCat
