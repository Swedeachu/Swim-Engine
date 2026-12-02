#include "Engine/Systems/Scene/SceneLoader.h"

#include <algorithm>
#include <chrono>
#include <utility>

namespace Engine
{

	void SceneLoader::AddTask(std::string partText, Task work, float weight)
	{
		parts.push_back({ std::move(partText), std::move(work), {}, weight });
	}

	void SceneLoader::AddStep(std::string partText, Step step, float weight)
	{
		parts.push_back({ std::move(partText), {}, std::move(step), weight });
	}

	void SceneLoader::AddCall(std::string partText, std::function<void()> call, float weight)
	{
		AddStep(
			std::move(partText),
			[call = std::move(call)]
			{
				call();
				return 1.0f;
			},
			weight);
	}

	bool SceneLoader::RunPart(bool wait)
	{
		// Calling it may add more parts.
		if (!parts[next].Text.empty())
		{
			text = parts[next].Text;
		}

		if (!parts[next].Work)
		{
			const Step step = parts[next].Call;
			partProgress = std::clamp(step(), 0.0f, 1.0f);
			return partProgress >= 1.0f;
		}

		for (std::size_t i = next + tasks.size(); i < parts.size() && parts[i].Work; ++i)
		{
			tasks.emplace_back().Start("Scene loading",
				[work = parts[i].Work](const std::atomic<bool>& cancelled)
				{
					work(cancelled);
					return true;
				});
		}

		if (!wait && !tasks.front().IsReady())
		{
			return false;
		}

		tasks.front().Take();
		tasks.pop_front();
		return true;
	}

	bool SceneLoader::RunParts(bool wait, double seconds)
	{
		const auto start = std::chrono::steady_clock::now();

		while (!IsDone())
		{
			if (RunPart(wait))
			{
				++next;
				partProgress = 0.0f;
			}
			else if (!tasks.empty())
			{
				return false;
			}

			if (!wait && std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() >= seconds)
			{
				break;
			}
		}

		return IsDone();
	}

	bool SceneLoader::Run(double seconds)
	{
		try
		{
			if (!RunParts(false, seconds))
			{
				return false;
			}
		}
		catch (...)
		{
			Clear();
			throw;
		}

		Clear();
		return true;
	}

	void SceneLoader::Finish()
	{
		try
		{
			RunParts(true, 0.0);
		}
		catch (...)
		{
			Clear();
			throw;
		}

		Clear();
	}

	void SceneLoader::Clear()
	{
		tasks.clear();
		parts.clear();
		next = 0;
		partProgress = 0.0f;
		text.clear();
	}

	float SceneLoader::GetProgress() const
	{
		float all = 0.0f;
		float done = 0.0f;

		for (std::size_t i = 0; i < parts.size(); ++i)
		{
			all += parts[i].Weight;
			const bool ready = i < next || (i - next < tasks.size() && tasks[i - next].IsReady());
			done += parts[i].Weight * (ready ? 1.0f : i == next ? partProgress : 0.0f);
		}

		return all > 0.0f ? done / all : 1.0f;
	}

} // namespace Engine
