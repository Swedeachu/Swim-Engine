#pragma once

#include "Engine/Jobs/JobSystem.h"
#include "Engine/Systems/SceneFile/SceneFile.h"
#include "Engine/Systems/SceneFile/SceneSpawner.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Engine
{

	struct SceneStreamerSettings
	{
		float LoadRadius = 150.0f;	 // Metres from the focus to the nearest edge of a cell.
		float UnloadRadius = 190.0f; // Larger, so that walking along an edge loads nothing twice.
		std::uint32_t EntitiesPerUpdate = 64; // Made in one Update at most (a subtree is never split).
	};

	// Level streaming: the cells of a scene file near a point come and go as it moves. Cells
	// are unpacked on helper threads, nearest first, and their entities made in slices, so no
	// frame waits for a file or for a whole cell. A cell that comes back is as the file has it.
	// Main thread only.
	class SceneStreamer
	{

	  public:

		using Settings = SceneStreamerSettings;

		// Without a job system cells are unpacked in Update.
		SceneStreamer(std::shared_ptr<const SceneFileCells> file, SceneSpawner& spawner, Swim::Jobs::JobSystem* jobs, Settings settings = {});

		~SceneStreamer();

		SceneStreamer(const SceneStreamer&) = delete;

		SceneStreamer& operator=(const SceneStreamer&) = delete;

		void Update(const glm::vec3& focus);

		// All that is wanted around the focus, now (a scene's first load).
		void Finish(const glm::vec3& focus);

		// Nothing is being read or made.
		bool IsIdle() const;

		bool IsLoaded(std::size_t cell) const { return cells[cell].State == CellState::Loaded; }

		std::size_t GetLoadedCount() const;

		const std::string& GetError() const { return error; } // Of the last cell that could not be read.

	  private:

		enum class CellState : std::uint8_t
		{
			Unloaded,
			Reading,
			Making,
			Loaded,
			Failed,
		};

		struct Result
		{
			std::vector<EntityRecord> Records;
			std::string Error;
			bool Ok = false;
		};

		struct Cell
		{
			CellState State = CellState::Unloaded;
			Swim::Jobs::JobHandle Job;
			std::shared_ptr<Result> Read;
			std::size_t Made = 0;
			std::vector<std::uint64_t> Ids;
		};

		float DistanceTo(std::size_t cell, const glm::vec3& focus) const;

		void Start(std::size_t cell);

		std::uint32_t Make(std::size_t cell, std::uint32_t budget);

		void Unload(std::size_t cell);

		std::shared_ptr<const SceneFileCells> file;
		SceneSpawner& spawner;
		Swim::Jobs::JobSystem* jobs;
		Settings settings;
		std::vector<Cell> cells;
		std::string error;

	};

} // namespace Engine
