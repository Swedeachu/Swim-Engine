#pragma once

#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"
#include "Engine/Systems/SceneFile/SceneSpawner.h"

#include <functional>
#include <memory>
#include <string_view>

namespace Engine
{

	class ProjectFiles;

	// Entities of a scene file inside a scene that is code: a match, a race, a menu that a person
	// dresses in the editor. The file's scene settings are left alone, they are the code's business.
	// Main thread; files are read on helper threads.
	class SceneInsert
	{

	  public:

		using Wants = std::function<bool(const EntityRecord& record)>;

		~SceneInsert() { Stop(); }

		// The entities `wants` says yes to, and those above them. `files`: where materials and
		// models come from; `types` must outlive it. Nothing at all happens when there are none.
		void Start(Scene& scene, const TypeRegistry& types, std::shared_ptr<const ProjectFiles> files, const SceneDocument& document, const Wants& wants);

		// Once a frame: shows what was read since.
		void Update();

		// Everything it needs is there.
		bool IsReady() const { return !content || content->GetPendingCount() == 0; }

		// Takes the entities out again. Before the scene is left.
		void Stop();

		bool IsEmpty() const { return !spawner; }

	  private:

		std::unique_ptr<SceneContent> own; // Without a project's: a scene in a test.
		SceneContent* content = nullptr;
		std::unique_ptr<SceneSpawner> spawner;
		std::vector<std::uint64_t> roots;

	};

	// Something with a component of one of the engine's kinds that is seen or heard: the usual
	// thing to ask for.
	bool IsSceneryRecord(const EntityRecord& record);

} // namespace Engine
