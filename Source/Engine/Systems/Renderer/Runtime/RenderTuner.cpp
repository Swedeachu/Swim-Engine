#include "Engine/Systems/Renderer/Runtime/RenderTuner.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <sstream>

namespace Engine
{
	void RenderTuner::Add(std::string name, std::uint32_t options, std::uint32_t fallback)
	{
		for (const auto& choice : choices)
		{
			if (choice.Name == name)
			{
				return;
			}
		}

		Choice choice;
		choice.Name = std::move(name);
		choice.Options = std::max(options, 1u);
		choice.Fallback = std::min(fallback, choice.Options - 1);
		choice.Current = choice.Fallback;
		choice.Settled = choice.Options == 1;
		choices.push_back(std::move(choice));
		Restore();
	}

	std::uint32_t RenderTuner::Get(std::string_view name) const
	{
		for (const auto& choice : choices)
		{
			if (choice.Name == name)
			{
				return choice.Current;
			}
		}

		return 0;
	}

	bool RenderTuner::Settled(std::string_view name) const
	{
		for (const auto& choice : choices)
		{
			if (choice.Name == name)
			{
				return choice.Settled;
			}
		}

		return true;
	}

	bool RenderTuner::AllSettled() const
	{
		return std::all_of(choices.begin(), choices.end(), [](const Choice& choice) { return choice.Settled; });
	}

	void RenderTuner::SetContext(std::string_view device, std::string_view context)
	{
		Key next = std::string(device) + '\t' + std::string(context);

		if (next != key)
		{
			key = std::move(next);
			Restore();
		}
	}

	void RenderTuner::Restore()
	{
		const auto found = stored.find(key);

		for (auto& choice : choices)
		{
			const auto* values = found != stored.end() ? &found->second : nullptr;
			const auto option = values ? values->find(choice.Name) : decltype(values->find(choice.Name)){};

			if (values && option != values->end() && option->second < choice.Options)
			{
				choice.Current = option->second;
				choice.Settled = true;
			}
			else
			{
				choice.Current = choice.Fallback;
				choice.Settled = choice.Options == 1;
			}

			choice.Totals.clear();
		}

		round = 0;
		StartBlock();
	}

	RenderTuner::Choice* RenderTuner::Trial()
	{
		for (auto& choice : choices)
		{
			if (!choice.Settled)
			{
				return &choice;
			}
		}

		return nullptr;
	}

	void RenderTuner::StartBlock()
	{
		block.clear();
		warmup = desc.WarmupSamples;
	}

	void RenderTuner::Interrupt()
	{
		StartBlock();
	}

	void RenderTuner::Retune()
	{
		stored.erase(key);
		Restore();
	}

	bool RenderTuner::Sample(double gpuMilliseconds)
	{
		Choice* choice = Trial();

		if (!choice || !std::isfinite(gpuMilliseconds) || gpuMilliseconds <= 0.0)
		{
			return false;
		}

		if (choice->Totals.empty())
		{
			// A new trial starts on option 0 so every option gets the same number of blocks.
			choice->Totals.assign(choice->Options, 0.0);
			round = 0;
			const bool changed = choice->Current != 0;
			choice->Current = 0;
			StartBlock();

			if (changed)
			{
				return true;
			}
		}

		if (warmup > 0)
		{
			--warmup;
			return false;
		}

		block.push_back(gpuMilliseconds);

		if (block.size() < desc.SamplesPerBlock)
		{
			return false;
		}

		std::nth_element(block.begin(), block.begin() + block.size() / 2, block.end());
		choice->Totals[choice->Current] += block[block.size() / 2];
		StartBlock();

		if (choice->Current + 1 < choice->Options)
		{
			++choice->Current;
			return true;
		}

		if (++round < desc.Rounds)
		{
			choice->Current = 0;
			return choice->Options > 1;
		}

		const std::uint32_t before = choice->Current;
		Finish(*choice);
		return choice->Current != before || Trial() != nullptr;
	}

	void RenderTuner::Finish(Choice& choice)
	{
		std::uint32_t best = choice.Fallback;

		for (std::uint32_t option = 0; option < choice.Options; ++option)
		{
			if (choice.Totals[option] < choice.Totals[best] * (1.0 - desc.MinimumGain))
			{
				best = option;
			}
		}

		choice.Current = best;
		choice.Settled = true;
		stored[key][choice.Name] = best;
		round = 0;

		if (Choice* next = Trial())
		{
			next->Totals.clear();
		}
	}

	void RenderTuner::Load(const std::filesystem::path& path)
	{
		std::ifstream file(path);
		std::string line;

		while (std::getline(file, line))
		{
			std::array<std::string, 4> fields;
			std::istringstream stream(line);
			std::size_t count = 0;

			while (count < fields.size() && std::getline(stream, fields[count], '\t'))
			{
				++count;
			}

			if (count == fields.size())
			{
				try
				{
					stored[fields[0] + '\t' + fields[1]][fields[2]] = static_cast<std::uint32_t>(std::stoul(fields[3]));
				}
				catch (const std::exception&)
				{
					// A damaged line is measured again.
				}
			}
		}

		Restore();
	}

	bool RenderTuner::Save(const std::filesystem::path& path) const
	{
		std::error_code ignored;
		std::filesystem::create_directories(path.parent_path(), ignored);
		std::ofstream file(path, std::ios::trunc);

		for (const auto& [where, values] : stored)
		{
			for (const auto& [name, option] : values)
			{
				file << where << '\t' << name << '\t' << option << '\n';
			}
		}

		return static_cast<bool>(file);
	}

	std::string RenderTuner::Describe() const
	{
		std::ostringstream out;

		for (const auto& choice : choices)
		{
			out << choice.Name << " = " << choice.Current << (choice.Settled ? "" : " (measuring)");

			if (!choice.Totals.empty() && choice.Settled)
			{
				out << " [";

				for (std::size_t i = 0; i < choice.Totals.size(); ++i)
				{
					out << (i ? " " : "") << choice.Totals[i] / std::max(desc.Rounds, 1u) << " ms";
				}

				out << "]";
			}

			out << '\n';
		}

		return out.str();
	}
} // namespace Engine
