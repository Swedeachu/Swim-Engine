#pragma once

#include "Engine/Systems/SceneFile/SceneInsert.h"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

// The ordinary entities of a course's scene (meshes, models, lights, particles, prefabs): its houses,
// trees and landmarks, and whatever somebody put beside the road in the editor. A rigid body that
// stands still among them is as solid as a barrier. The menu's garage comes the same way.
namespace TakedownRush
{

	struct Course;
	class Track;

	class CourseProps
	{

	  public:

		// Begins with the first of them; Update brings the others, some each time.
		void Start(Engine::Scene& scene, const Course& course);

		void Start(Engine::Scene& scene, std::shared_ptr<const Engine::SceneDocument> from);

		// All of them, now.
		void StartAll(Engine::Scene& scene, const Course& course);

		void Update();

		bool IsReady() const;

		void Stop();

		// The model files that it shows.
		static std::vector<std::string> GetModels(const Engine::SceneDocument& document);

		// A place has more lamps than a race can have lit: the entities of those that stay dark, which
		// are the ones farthest from the roads that are open.
		static std::unordered_set<std::uint64_t> GetDarkLamps(const Engine::SceneDocument& document, const Track& track, std::size_t most);

	  private:

		// racing_log: whether every model is there once all are read.
		void LogModels() const;

		Engine::Scene* scene = nullptr;
		std::shared_ptr<const Engine::SceneDocument> document;
		std::unordered_set<std::uint64_t> dark;
		std::vector<std::unordered_set<std::uint64_t>> parts; // Entities that come together.
		std::vector<std::unique_ptr<Engine::SceneInsert>> inserts;
		bool counted = false;

	};

} // namespace TakedownRush
