#pragma once

#include "Sim/MatchTypes.h"
#include "Sim/Rules.h"

#include <glm/glm.hpp>

#include <memory>

namespace Engine
{
	class Scene;
} // namespace Engine

namespace SuperStrikers
{

	inline constexpr int StadiumViews = 3; // 0 high end-on, 1 close on the ball, 2 from the far side.

	// One of the five grounds round a pitch of any size: everything that stands, hangs, burns, moves or
	// shouts round it, and the pitch itself. Not the sky, sun and floodlights' beams (MatchLook) and
	// not the nets (GoalNets).
	//
	// What is round the pitch are the entities of the ground's scene (GroundScene.h); the floor and the
	// boards are put together here, to the pitch's measures (PitchLayout.h). All of it is files, which
	// Tools/Bake makes.
	//
	//   Stadium::Preload(scene, 0, pitch, 0, 1);  // While loading,
	//   while (Stadium::GetProgress(scene) < 1.0f) ...
	//   stadium.Start(scene, 0, pitch, 0, 1);
	//   while (!stadium.Load(scene, 0.003)) ...   // a slice a frame.
	//   stadium.Update(scene, snapshot, dt, excitement, cheering); // Every frame.
	//   stadium.Destroy(scene);
	class Stadium
	{

	  public:

		Stadium();
		~Stadium();
		Stadium(const Stadium&) = delete;
		Stadium& operator=(const Stadium&) = delete;

		// Reads a ground's files ahead, while another one may still be played on.
		static void Preload(Engine::Scene& scene, int stadium, const Pitch& pitch, int homeTeam, int awayTeam);

		static float GetProgress(const Engine::Scene& scene); // 1: everything asked for is there.

		// `edited`: the ground's scene is open in the editor, which shows its entities.
		void Start(Engine::Scene& scene, int stadium, const Pitch& pitch, int homeTeam, int awayTeam, bool edited = false);

		bool IsStarted() const;

		// Puts what is there into the scene, for about `seconds` a call. True when it is complete.
		bool Load(Engine::Scene& scene, double seconds);

		// excitement 0..1. cheeringTeam: the side that has just scored, else -1.
		void Update(Engine::Scene& scene, const MatchSnapshot& snapshot, float dt, float excitement, int cheeringTeam);

		void Destroy(Engine::Scene& scene);

		// The camera of a view until ReleaseViewCamera: fov vertical, in degrees. cut: another shot.
		void SetViewCamera(int view, const glm::vec3& position, const glm::vec3& target, float fov, bool cut = false);
		void ReleaseViewCamera(int view);

		// The nearest place to `position` from which nothing of the ground is in the way: over the
		// pitch, past its ends and sides as far as the first row, and on the broadcast side (+z) a
		// wedge that rises from the touchline, 52 m back.
		glm::vec3 ClampCamera(const glm::vec3& position) const;
		static glm::vec3 ClampCamera(const Pitch& pitch, const glm::vec3& position, float ceiling = 25.0f);

		int GetFanCount() const;

	  private:

		struct State;
		std::unique_ptr<State> state;
	};

} // namespace SuperStrikers
