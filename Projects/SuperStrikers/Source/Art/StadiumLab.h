#pragma once

#include "Engine/Systems/Scene/Scene.h"
#include "StrikersGraphics.h"
#include "Art/GoalNets.h"
#include "Art/MatchLook.h"
#include "Art/Stadium.h"

#include <glm/glm.hpp>

#include <string>
#include <vector>

namespace SuperStrikers
{

	// A ground without a match in it, to look at while it is built. The environment variable
	// STRIKERS_LAB says which and how, words of name=value (any may be left out):
	//
	//   stadium=0..4 size=3..11 pitch=70..150 walls=0/1 home=0..11 away=0..11
	//   hour=20.5,12 rain=0..1 snow= fog= clouds= storm= wind= (hour: one or several, by commas)
	//   view=broadcast,wide,corner,end,close,fans,near,low,all or at:x:y:z:tx:ty:tz:fov
	//   excite=0..1 cheer=-1/0/1 folder=<where the pictures go> tag=<their name> settle=<frames> quit=1 clock=<file>
	//   hide=<word>: whatever has that in its material's name is left out, to find a fault
	class StadiumLab : public Engine::Scene
	{

	  public:

		using Engine::Scene::Scene;

		int Init() override;
		void Update(double dt) override;
		int Exit() override;

	  private:

		struct Shot
		{
			std::string Name;
			glm::vec3 Eye{ 0.0f };
			glm::vec3 Target{ 0.0f };
			float Fov = 40.0f;
			float Hour = 20.5f;
		};

		void Read();
		void AddShots(const std::string& views, const std::vector<float>& hours);

		Engine::GameGraphics::Look look{ SuperStrikers::GraphicsSettings() };
		Stadium ground;
		MatchLook sky;
		GoalNets nets;
		Pitch pitch;
		MatchRules rules;
		Weather weather;
		MatchSnapshot snapshot;
		std::vector<Shot> shots;
		std::string folder;
		std::string tag;
		std::string clock;
		int ticks = 0;
		float clocked = 0.0f;
		float slowest = 0.0f;
		std::string hide;
		int stadium = 0;
		int home = 0;
		int away = 2;
		int settle = 70;
		int cheer = -1;
		float excite = 0.35f;
		bool quit = false;
		bool standing = false;
		std::size_t shown = 0;
		int settled = 0;
		float time = 0.0f;
	};

} // namespace SuperStrikers
