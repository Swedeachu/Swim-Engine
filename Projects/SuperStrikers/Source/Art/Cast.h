#pragma once

#include "Sim/Match.h"
#include "Sim/MatchTypes.h"

#include <glm/glm.hpp>

#include <memory>

namespace Engine
{

	class Scene;

}

namespace SuperStrikers
{

	// The cast of Super Strikers on screen. The models are files (Art/CastBody.h), read by helper
	// threads and kept for the next match. All of it on the main thread:
	//
	//   Cast::Prepare(scene, home, away);             // While loading.
	//   if (Cast::Update(scene)) ...                  // Every frame until true; then spawn.
	//
	//   figures.Spawn(scene, setup);                  // Once the teams are resident.
	//   figures.Update(scene, snapshot, dt, cut);     // Every frame; dt in match seconds, 0 paused.
	//   ball.Spawn(scene, setup); ball.Update(scene, snapshot, dt, cut, &figures);
	//   figures.Destroy(scene); ball.Destroy(scene);
	class Cast
	{

	  public:

		// Starts on both sides and the ball. Cheap when they are there or under way already.
		static void Prepare(Engine::Scene& scene, int homeTeam, int awayTeam);

		// Sees what has arrived. True when the sides last asked for with Prepare can be spawned
		// without a gap.
		static bool Update(Engine::Scene& scene);

		// All the others after them, for the menus: call it once, and go on calling Update.
		static void PrepareAll(Engine::Scene& scene);

		// Whether ShowFigure can show this one now (slot 0 the keeper, 1 the captain, else a minion).
		static bool Ready(int team, int slot);

		// 0..1 of what the last Prepare asked for: for a loading bar.
		static float Progress();

	};

	// All 22 of them, posed from snapshots. The away side changes its shirts when they clash.
	class PlayerFigures
	{

	  public:

		PlayerFigures();
		~PlayerFigures();
		PlayerFigures(PlayerFigures&&) noexcept;
		PlayerFigures& operator=(PlayerFigures&&) noexcept;

		// Takes the teams, how many a side and Slider::PlayerScale from the setup.
		void Spawn(Engine::Scene& scene, const MatchSetup& setup);

		// `cut`: the snapshot does not follow from the last one (a replay starts, a restart):
		// nothing is blended from what was. dt 0 holds everybody still.
		void Update(Engine::Scene& scene, const MatchSnapshot& snapshot, float dt, bool cut);

		// World positions as last drawn, for cameras and effects. Players by snapshot index.
		glm::vec3 Head(int player) const;
		glm::vec3 Foot(int player, bool right) const;
		glm::vec3 Hand(int player, bool right) const;

		// The number on somebody's back is drawn from ShirtNumber(slot).
		void SetVisible(Engine::Scene& scene, bool visible);

		// One of them alone, on top of SetVisible (a camera inside somebody).
		void SetVisible(Engine::Scene& scene, int player, bool visible);

		// 1 as modelled. Live: takes effect at the next Update.
		void SetScale(float scale);

		void Destroy(Engine::Scene& scene);

		bool Spawned() const;

		// Whether somebody has the ball in their hands, and its middle there.
		bool HoldsBall(int player, glm::vec3& at) const;

	  private:

		struct State;
		std::unique_ptr<State> state;

	};

	// The ball, spun by BallView::Spin and as big as BallView::Radius. A super strike and a burning
	// ball shine by themselves; trails and lights are the match's.
	class BallFigure
	{

	  public:

		BallFigure();
		~BallFigure();
		BallFigure(BallFigure&&) noexcept;
		BallFigure& operator=(BallFigure&&) noexcept;

		// The seams take the home side's colours.
		void Spawn(Engine::Scene& scene, const MatchSetup& setup);

		// `figures`, updated before: a ball held in the hands is then drawn in those hands, whatever
		// size they are (a barnacle does not reach the 2.05 m a throw-in is taken from).
		void Update(Engine::Scene& scene, const MatchSnapshot& snapshot, float dt, bool cut, const PlayerFigures* figures = nullptr);

		// Where it is drawn: for trails and lights.
		glm::vec3 Position() const;

		void SetVisible(Engine::Scene& scene, bool visible);

		void Destroy(Engine::Scene& scene);

	  private:

		struct State;
		std::unique_ptr<State> state;

	};

	// One of the cast by itself: menus, team select, line-ups, the podium. Stands about in their
	// own way until told to do something, then goes back to it. Spawned before Cast has them ready
	// it appears as soon as they are (go on calling Cast::Update).
	class ShowFigure
	{

	  public:

		ShowFigure();
		~ShowFigure();
		ShowFigure(ShowFigure&&) noexcept;
		ShowFigure& operator=(ShowFigure&&) noexcept;

		// slot: 0 the keeper, 1 the captain, 2.. minions by their number. Heading 0 looks along +x, a
		// quarter turn along +z, as on the pitch.
		void Spawn(Engine::Scene& scene, int team, int slot, const glm::vec3& position, float heading);

		// Celebrate, Dejected, Protest and Move (stand) go on until the next Play; the rest happen once.
		void Play(Action action, int variant);

		void Update(Engine::Scene& scene, float dt);

		// Anywhere, turned any way, any size.
		void Place(const glm::vec3& position, float heading, float scale = 1.0f);

		void SetVisible(Engine::Scene& scene, bool visible);

		void Destroy(Engine::Scene& scene);

		glm::vec3 Head() const;

		bool Spawned() const;

	  private:

		struct State;
		std::unique_ptr<State> state;

	};

} // namespace SuperStrikers
