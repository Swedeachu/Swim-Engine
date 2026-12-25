#include "Engine/Systems/SceneFile/SceneStreamer.h"

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace Engine
{

	SceneStreamer::SceneStreamer(
		std::shared_ptr<const SceneFileCells> fileValue, SceneSpawner& spawner, Swim::Jobs::JobSystem* jobs, Settings settingsValue)
		: file(std::move(fileValue)), spawner(spawner), jobs(jobs), settings(settingsValue)
	{
		cells.resize(file->GetCells().size());
		settings.UnloadRadius = std::max(settings.UnloadRadius, settings.LoadRadius);
		settings.EntitiesPerUpdate = std::max(settings.EntitiesPerUpdate, 1u);
	}

	// Jobs at work hold what they need themselves (the file and their result).
	SceneStreamer::~SceneStreamer() = default;

	float SceneStreamer::DistanceTo(std::size_t cell, const glm::vec3& focus) const
	{
		const SceneCell& desc = file->GetCells()[cell];

		if (desc.Always)
		{
			return -1.0f;
		}

		const float size = file->GetCellSize();
		const float left = static_cast<float>(desc.X) * size;
		const float back = static_cast<float>(desc.Z) * size;
		const float x = std::max({ left - focus.x, focus.x - (left + size), 0.0f });
		const float z = std::max({ back - focus.z, focus.z - (back + size), 0.0f });
		return std::sqrt(x * x + z * z);
	}

	void SceneStreamer::Start(std::size_t cell)
	{
		Cell& entry = cells[cell];
		entry.State = CellState::Reading;
		entry.Made = 0;
		entry.Ids.clear();
		entry.Read = std::make_shared<Result>();
		const auto work = [source = file, result = entry.Read, cell]
		{
			if (auto records = source->ReadCell(cell, &result->Error))
			{
				result->Records = std::move(*records);
				result->Ok = true;
			}
		};

		if (jobs && jobs->IsRunning())
		{
			entry.Job = jobs->Schedule(
				[work](std::uint32_t)
				{
					work();
				},
				Swim::Jobs::JobPriority::Low);
		}
		else
		{
			work();
			entry.Job = {};
		}
	}

	std::uint32_t SceneStreamer::Make(std::size_t cell, std::uint32_t budget)
	{
		Cell& entry = cells[cell];
		auto& records = entry.Read->Records;
		const std::size_t first = entry.Made;
		std::size_t end = std::min(records.size(), first + budget);

		// Up to the next root: a subtree is made whole.
		while (end < records.size() && records[end].Parent != 0)
		{
			++end;
		}

		std::vector<EntityRecord> slice;
		std::unordered_set<std::uint64_t> off;

		for (std::size_t i = first; i < end; ++i)
		{
			if (!records[i].Enabled || off.contains(records[i].Parent))
			{
				off.insert(records[i].Id);
				continue;
			}

			entry.Ids.push_back(records[i].Id);
			slice.push_back(std::move(records[i]));
		}

		spawner.Spawn(slice);
		entry.Made = end;

		if (end == records.size())
		{
			entry.State = CellState::Loaded;
			entry.Read.reset();
		}

		return static_cast<std::uint32_t>(end - first);
	}

	void SceneStreamer::Unload(std::size_t cell)
	{
		Cell& entry = cells[cell];

		for (const std::uint64_t id : entry.Ids)
		{
			spawner.Destroy(id);
		}

		entry = {};
	}

	void SceneStreamer::Update(const glm::vec3& focus)
	{
		std::vector<std::pair<float, std::size_t>> order;
		order.reserve(cells.size());

		for (std::size_t i = 0; i < cells.size(); ++i)
		{
			const float distance = DistanceTo(i, focus);

			if (distance > settings.UnloadRadius)
			{
				if (cells[i].State == CellState::Loaded || cells[i].State == CellState::Making)
				{
					Unload(i);
				}
				else if (cells[i].State == CellState::Reading && (!cells[i].Job || cells[i].Job.IsComplete()))
				{
					cells[i] = {}; // Read in vain.
				}
			}
			else
			{
				order.emplace_back(distance, i);
			}
		}

		std::sort(order.begin(), order.end());
		std::uint32_t budget = settings.EntitiesPerUpdate;

		for (const auto& [distance, i] : order)
		{
			Cell& entry = cells[i];

			if (entry.State == CellState::Unloaded && distance <= settings.LoadRadius)
			{
				Start(i);
			}

			if (entry.State == CellState::Reading && (!entry.Job || entry.Job.IsComplete()))
			{
				if (entry.Read->Ok)
				{
					entry.State = CellState::Making;
				}
				else
				{
					error = entry.Read->Error;
					entry.State = CellState::Failed;
				}
			}

			if (entry.State == CellState::Making && budget > 0)
			{
				budget -= std::min(budget, Make(i, budget));
			}
		}
	}

	void SceneStreamer::Finish(const glm::vec3& focus)
	{
		const std::uint32_t slice = settings.EntitiesPerUpdate;
		settings.EntitiesPerUpdate = std::numeric_limits<std::uint32_t>::max();

		do
		{
			Update(focus);

			for (const Cell& cell : cells)
			{
				if (cell.State == CellState::Reading && cell.Job)
				{
					jobs->Wait(cell.Job);
				}
			}
		} while (!IsIdle());

		settings.EntitiesPerUpdate = slice;
	}

	bool SceneStreamer::IsIdle() const
	{
		return std::none_of(cells.begin(), cells.end(),
			[](const Cell& cell)
			{
				return cell.State == CellState::Reading || cell.State == CellState::Making;
			});
	}

	std::size_t SceneStreamer::GetLoadedCount() const
	{
		return static_cast<std::size_t>(std::count_if(cells.begin(), cells.end(),
			[](const Cell& cell)
			{
				return cell.State == CellState::Loaded;
			}));
	}

} // namespace Engine
