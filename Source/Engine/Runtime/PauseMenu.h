#pragma once

#include "Engine/EngineState.h"
#include "Engine/Systems/UI/UiDocument.h"

#include <entt/entt.hpp>

#include <memory>
#include <string>
#include <vector>

namespace Swim::Commands
{

	class ConsoleVariable;

}

namespace Engine
{

	class Scene;

	// True for a fresh press of Escape that nothing else used: not while the console or a text
	// field has the keyboard, nor for the press that just closed it. Call once per frame.
	class EscapeKey
	{

	  public:

		bool Pressed(const Scene& scene);

	  private:

		bool keyboardTaken = false;

	};

	// The screen Escape opens: resume, start over, the volume, and the way back to a menu.
	// The simulation is paused while it is up (unless it already was not running). Scenes are
	// left behind the loading screen.
	class PauseMenu
	{

	  public:

		struct Desc
		{
			std::string Title;
			std::vector<std::string> Lines; // Such as the controls. Empty ones are left out.
			std::string MenuScene;			// Without one there is no way back.
			std::string MenuTitle = "Main menu";
			Swim::Commands::ConsoleVariable* Volume = nullptr; // Keeps the master volume.
		};

		// From the scene's Init.
		void Build(Scene& scene, Desc value);

		// Once per frame. True while it is up (and for the frame it closes): the scene ignores
		// its own input then.
		bool Update(Scene& scene);

		// From the scene's Exit.
		void Reset();

		bool IsOpen() const { return open; }

		// Opens it as Escape would (a gamepad's Start button).
		void Open(Scene& scene)
		{
			if (!open && document)
			{
				SetOpen(scene, true);
			}
		}

		entt::entity GetCanvas() const { return canvas; }

	  private:

		enum class Action
		{
			None,
			Resume,
			Restart,
			Leave,
		};

		void SetOpen(Scene& scene, bool value);

		EscapeKey escape;
		Desc desc;
		std::shared_ptr<Swim::UI::UiDocument> document;
		entt::entity canvas = entt::null;
		// Buttons only note what was asked: the document is in use while they are handled.
		Action pending = Action::None;
		bool open = false;
		bool pausedHere = false; // It paused the simulation, so closing resumes it.
		bool seenPaused = false;

	};

} // namespace Engine
