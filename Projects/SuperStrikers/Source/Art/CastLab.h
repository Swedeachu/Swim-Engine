#pragma once

#include "Engine/Systems/Scene/Scene.h"
#include "StrikersGraphics.h"
#include "Art/Cast.h"
#include "Art/MatchLook.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace SuperStrikers
{

	// The cast without a match, to look at while it is made. The command `strikers_cast`, or the
	// environment variable STRIKERS_CAST before it starts, says what to show, in words of
	// name=value (those left out stay as they were; show= starts afresh):
	//
	//   show=captains|minions|keepers    all twelve
	//   show=one team= slot=             one of them, large (action= variant= to have them do it)
	//   show=strip team= slot= action= variant= frames= from= to=
	//                                    one action at so many moments side by side; speed= strafe=
	//                                    turn= left=1 side=-1 stamina= effects= ball=1 balance=
	//                                    before it for pre= seconds: was= (speed) face= (turned by) after= (action)
	//   show=sides home= away= size=     both sides at play, an effect on each of the visitors
	//   show=ball team= heat= super=1 burning=1
	//   yaw= (degrees they are turned by, 0 at the camera) scale= hour= rain= near= (camera, times)
	//   capture=<file.ppm> settle=<frames>   takes a picture, then goes on to what comes after the
	//                                    next ';', or ends the program
	class CastLab : public Engine::Scene
	{

	  public:

		using Engine::Scene::Scene;

		int Init() override;
		void Update(double dt) override;
		int Exit() override;

	  private:

		struct Still;

		void Read(const std::string& whole);
		float Number(const char* name, float otherwise) const;
		std::string Word(const char* name, const char* otherwise) const;
		void Clear();
		bool Stand(); // False while they are being made.
		void LookAt(const glm::vec3& eye, const glm::vec3& target, float fov);
		void PlayAbout(float dt);

		Engine::GameGraphics::Look look{ SuperStrikers::GraphicsSettings() };
		MatchLook sky;
		Pitch pitch;
		Weather weather;
		std::map<std::string, std::string> words;
		std::vector<ShowFigure> shown;
		std::vector<std::shared_ptr<Still>> stills;
		PlayerFigures sides;
		BallFigure ball;
		MatchSnapshot snapshot;
		std::string next;
		int stood = 0;
		bool standing = false;
		bool changed = true;
		float time = 0.0f;
		double posing = 0.0; // Milliseconds, and of how many frames.
		int posed = 0;
		glm::vec3 eye{ 0.0f, 2.0f, 8.0f };
		glm::vec3 target{ 0.0f, 1.0f, 0.0f };

	};

} // namespace SuperStrikers
