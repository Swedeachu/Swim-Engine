#pragma once

#include "Engine/Systems/Scene/SceneLook.h"

#include <glm/vec2.hpp>

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace Engine
{
	class Scene;
} // namespace Engine

namespace Swim::Commands
{
	class CommandRegistry;
} // namespace Swim::Commands

// The graphics settings of a game: a profile (Low, Medium, High, Extreme, SWIM)
// that sets every option, the options one by one (changing one makes the profile Custom, which is
// remembered and can be picked again), and the picture style, a separate choice. Each game keeps
// its own: they are saved console variables with its prefix (<prefix>graphics_profile,
// <prefix>shadows, ...). game_* sets those of every game in the program at once.
//
// The engine's own render_* settings stay as they are: a game scene applies these over its
// look (Look, FrameScope), and everything is back as it was when the scene leaves.
namespace Engine::GameGraphics
{

	// One game's set. There until the program ends.
	class Game;

	// The set with this prefix ("mygame_"), made when it is first asked for. The title goes in front
	// of its variables' help ("My Game").
	Game& GetGame(std::string_view prefix, std::string_view title);

	// Its variables, and the game_* commands. Before a scene of the game is entered.
	void RegisterCommands(Swim::Commands::CommandRegistry& commands, Game& game);

	enum class Picture : int
	{
		Modern,	   // Crystal clear: no grain, fringing or lens streaks, sharpened, thinner haze.
		Cinematic, // As the scenes were graded: film grain, a lens, haze.
		Arcade,	   // A 2000s cabinet's big tube: all the detail, under fine lines and curved glass.
		Retro,	   // An older cabinet: crisp low-resolution lines, phosphor stripes, more of a bulge.
		Television, // A console on a TV: composite colour bleed, dot crawl, an over-sharpened set.
		Pixels,	   // The PS2's own frame: raw jagged pixels, 15-bit colour, dither.
	};

	// These, below, are those of the game being played: the last one a Look was entered for.
	Picture GetPicture();

	// 0 few, 1 normal, 2 everything: rain drops, splashes and particles.
	int EffectsLevel();

	bool PathTracing();

	// How wide the black bars at each side (x) and above and below (y) are when the picture has its own
	// shape (the aspect ratio option), as fractions of the window: a HUD belongs inside them.
	glm::vec2 PictureInset(Engine::Scene& scene);

	// A game scene's render settings and camera (see Engine::SceneLook), with the game's graphics
	// settings taken off again before they are kept: they never end up in the look twice.
	class Look
	{

	  public:

		explicit Look(Game& game) : game(game) {}

		// From here on this game's settings are the ones used. True the first time.
		bool Enter(Engine::Scene& scene);

		void Leave(Engine::Scene& scene);

	  private:

		Game& game;
		Engine::SceneLook look;

	};

	// Declare one first in a scene's Update, and in its Init after the look is entered (so that the
	// very first frame has them, too): the graphics settings go on
	// top of whatever the scene's look and camera set, however the function returns.
	class FrameScope
	{

	  public:

		// showroom: the garage and the podium, cars standing still close up. Smooth edges and sharp
		// shadows whatever the profile, and a retro picture keeps its colours but not its blocks.
		explicit FrameScope(Engine::Scene& scene, bool showroom = false);

		~FrameScope();

		FrameScope(const FrameScope&) = delete;
		FrameScope& operator=(const FrameScope&) = delete;

	  private:

		Engine::Scene& scene;
		bool showroom;

	};

	// The options for a settings screen, in order; the first is the profile.
	struct Option
	{
		std::string Label;
		std::string Detail;
		int Count = 2; // Choices.
		std::function<int()> Get;
		std::function<void(int choice)> Set;
		std::function<std::string(int choice)> Name;
	};

	const std::vector<Option>& Options(Game& game);

} // namespace Engine::GameGraphics
