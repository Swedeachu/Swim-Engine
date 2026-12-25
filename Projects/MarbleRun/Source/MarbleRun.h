#pragma once

#include "Engine/Runtime/UiPage.h"
#include "Engine/Systems/Entity/Behavior.h"
#include "Engine/Systems/Reflection/TypeRegistry.h"

#include <glm/glm.hpp>

#include <memory>
#include <string>

// A small game to try the editor on: roll the marble, collect the gems, reach the ring.
// Everything it needs from the level it finds through fields and behaviours, so the level is
// the scene file's alone.
namespace MarbleRun
{

	class RingGlow;

	// The ball. WASD or the arrows push it, Space jumps.
	class Marble : public Engine::Behavior
	{

	  public:

		using Behavior::Behavior;

		float Push = 14.0f; // m/s^2.
		float TopSpeed = 9.0f;
		float JumpSpeed = 5.5f;
		float FallLimit = -8.0f; // Below this height it starts again.

		int Init() override;

		void Update(double dt) override;

		void FixedUpdate(unsigned int tickThisSecond) override;

		void Restart();

	  private:

		bool OnGround() const;

		glm::vec3 start{ 0.0f };
		bool jump = false;

	};

	// Stays at the same offset from what it follows and looks at it.
	class FollowCamera : public Engine::Behavior
	{

	  public:

		using Behavior::Behavior;

		Engine::EntityRef Target;
		glm::vec3 Offset{ 0.0f, 5.0f, 8.0f };
		float Lag = 0.15f; // Seconds.

		void Update(double dt) override;

	};

	// Taken by the marble when it comes near.
	class Gem : public Engine::Behavior
	{

	  public:

		using Behavior::Behavior;

		float Reach = 0.9f;

		void Update(double dt) override;

	};

	// The end of the run: open once every gem is taken.
	class Goal : public Engine::Behavior
	{

	  public:

		using Behavior::Behavior;

		float Reach = 1.4f;
		std::string Message = "Finished";
		glm::vec3 GlowColor{ 0.15f, 0.9f, 1.6f }; // The light around the open ring.

		int Init() override;

		void Update(double dt) override;

		int Exit() override;

	  private:

		void Show(const std::string& text);

		std::shared_ptr<RingGlow> glow;
		std::unique_ptr<Engine::UiPage> status;
		std::string shown;
		int gems = 0;
		double seconds = 0.0;
		bool finished = false;

	};

} // namespace MarbleRun
