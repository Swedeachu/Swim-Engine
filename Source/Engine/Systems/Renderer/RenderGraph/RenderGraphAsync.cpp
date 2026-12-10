#include "Engine/Systems/Renderer/RenderGraph/Internal/GraphAsyncPlan.h"

#include <algorithm>
#include <map>
#include <unordered_map>

namespace Swim::Render::Internal
{

	namespace
	{
		struct Touch
		{
			std::uint64_t Key = 0;		// The memory: an allocation slot, or the resource itself.
			std::uint32_t Resource = 0;
			bool Write = false;
			bool Barrier = false; // The pass transitions it.
		};

		// States a compute queue may name in a barrier (no attachment, vertex or present states).
		bool ComputeQueueState(Rhi::ResourceState state)
		{
			using S = Rhi::ResourceState;
			const auto allowed = static_cast<std::uint32_t>(S::Common) | static_cast<std::uint32_t>(S::CopySource) |
				static_cast<std::uint32_t>(S::CopyDestination) | static_cast<std::uint32_t>(S::UniformBuffer) |
				static_cast<std::uint32_t>(S::ShaderRead) | static_cast<std::uint32_t>(S::ShaderWrite) |
				static_cast<std::uint32_t>(S::IndirectArgument);
			return (static_cast<std::uint32_t>(state) & ~allowed) == 0;
		}

		struct Run
		{
			int Fork = -1;	// The last graphics schedule index it waits for (-1: none).
			int Join = 0;	// The first graphics schedule index that waits for it.
			std::vector<std::uint32_t> Passes;
		};
	} // namespace

	std::shared_ptr<const GraphAsyncPlan> BuildGraphAsyncPlan(const GraphDefinition& definition, const GraphShape& shape)
	{
		const auto& schedule = shape.Schedule;
		const auto n = static_cast<std::uint32_t>(schedule.size());
		std::vector<bool> async(n, false);
		bool any = false;

		for (std::uint32_t i = 0; i < n; ++i)
		{
			const auto& pass = definition.Passes[schedule[i].Pass];
			async[i] = pass.Async && pass.Type == Rhi::QueueType::Compute;
			any = any || async[i];
		}

		if (!any)
		{
			return nullptr;
		}

		const auto key = [&](std::uint32_t r) -> std::uint64_t
		{
			const auto allocation = r < shape.Lifetimes.size() ? shape.Lifetimes[r].Allocation : GraphResourceLifetime::Unused;
			return definition.Resources[r].Poolable() && allocation != GraphResourceLifetime::Unused ? (1ull << 32) | allocation
																									 : std::uint64_t(r);
		};

		// What each scheduled pass touches, and which scheduled passes it depends on.
		std::vector<std::vector<Touch>> touches(n);
		std::vector<std::vector<std::uint32_t>> dependsOn(n);
		std::vector<std::uint32_t> indexOf(definition.Passes.size(), UINT32_MAX);

		for (std::uint32_t i = 0; i < n; ++i)
		{
			indexOf[schedule[i].Pass] = i;
		}

		for (std::uint32_t i = 0; i < n; ++i)
		{
			auto& list = touches[i];
			const auto find = [&](std::uint32_t r) -> Touch&
			{
				for (auto& t : list)
				{
					if (t.Resource == r)
					{
						return t;
					}
				}

				list.push_back({ key(r), r, false, false });
				return list.back();
			};

			for (const auto& use : definition.Passes[schedule[i].Pass].Uses)
			{
				find(use.Resource).Write |= use.Access != GraphAccess::Read;
			}

			for (const auto& barrier : schedule[i].Barriers)
			{
				find(barrier.Resource).Barrier = true;
			}

			if (schedule[i].Pass < shape.Dependencies.size())
			{
				for (const auto dependency : shape.Dependencies[schedule[i].Pass])
				{
					if (dependency < indexOf.size() && indexOf[dependency] != UINT32_MAX)
					{
						dependsOn[i].push_back(indexOf[dependency]);
					}
				}
			}
		}

		const auto conflict = [&](std::uint32_t g, std::uint32_t a)
		{
			if (std::find(dependsOn[a].begin(), dependsOn[a].end(), g) != dependsOn[a].end() ||
				std::find(dependsOn[g].begin(), dependsOn[g].end(), a) != dependsOn[g].end())
			{
				return true;
			}

			for (const auto& tg : touches[g])
			{
				for (const auto& ta : touches[a])
				{
					if (tg.Key != ta.Key)
					{
						continue;
					}

					// Both only read the same resource, neither changing its state: they may overlap.
					if (tg.Resource == ta.Resource && !tg.Write && !ta.Write && !tg.Barrier && !ta.Barrier)
					{
						continue;
					}

					return true;
				}
			}

			return false;
		};

		// Gather runs; a pass that cannot overlap anything goes back to the graphics queue, which
		// changes the others' windows, so repeat until nothing moves.
		std::vector<Run> runs;

		for (;;)
		{
			std::vector<int> fork(n, -1);
			std::vector<int> join(n, int(n));

			for (std::uint32_t a = 0; a < n; ++a)
			{
				if (!async[a])
				{
					continue;
				}

				for (std::uint32_t g = 0; g < n; ++g)
				{
					if (async[g] || !conflict(g, a))
					{
						continue;
					}

					if (g < a)
					{
						fork[a] = int(g);
					}
					else
					{
						join[a] = int(g);
						break;
					}
				}
			}

			runs.clear();
			bool changed = false;
			int previousFork = -1;

			for (std::uint32_t a = 0; a < n; ++a)
			{
				if (!async[a])
				{
					continue;
				}

				if (!runs.empty() && !runs.back().Passes.empty())
				{
					auto& run = runs.back();
					const int f = std::max(run.Fork, fork[a]);
					const int j = std::min(run.Join, join[a]);

					if (f < j)
					{
						run.Fork = f;
						run.Join = j;
						run.Passes.push_back(a);
						continue;
					}

					previousFork = run.Fork;
				}

				const int f = std::max(previousFork, fork[a]);

				if (f >= join[a])
				{
					async[a] = false;
					changed = true;
					continue;
				}

				runs.push_back({ f, join[a], { a } });
			}

			// A run with no graphics pass beside it only adds queue switches.
			for (const auto& run : runs)
			{
				std::uint32_t beside = 0;

				for (int g = run.Fork + 1; g < run.Join; ++g)
				{
					beside += async[std::uint32_t(g)] ? 0u : 1u;
				}

				if (beside == 0)
				{
					for (const auto a : run.Passes)
					{
						async[a] = false;
					}

					changed = true;
				}
			}

			if (!changed)
			{
				break;
			}
		}

		if (runs.empty())
		{
			return nullptr;
		}

		auto plan = std::make_shared<GraphAsyncPlan>();
		plan->IsAsync = async;
		plan->AsyncBarriers.resize(n);
		plan->Runs = static_cast<std::uint32_t>(runs.size());
		plan->Forks = plan->Runs;
		std::vector<std::uint32_t> runOf(n, GraphAsyncSegment::None);

		for (std::uint32_t r = 0; r < runs.size(); ++r)
		{
			for (const auto a : runs[r].Passes)
			{
				runOf[a] = r;
				++plan->AsyncPasses;
			}

			for (int g = runs[r].Fork + 1; g < runs[r].Join; ++g)
			{
				plan->Overlapped += async[std::uint32_t(g)] ? 0u : 1u;
			}
		}

		// Barriers: on the compute queue after another async pass, else handed off by graphics.
		std::vector<std::vector<GraphBarrier>> handoff(runs.size());
		std::unordered_map<std::uint64_t, std::uint32_t> lastToucher;

		for (std::uint32_t i = 0; i < n; ++i)
		{
			if (async[i])
			{
				for (auto barrier : schedule[i].Barriers)
				{
					const auto found = lastToucher.find(key(barrier.Resource));
					const bool afterAsync = found != lastToucher.end() && async[found->second];

					if (afterAsync && ComputeQueueState(barrier.Before))
					{
						barrier.BeforeStages = Rhi::ShaderStageMask::Compute;
						barrier.AfterStages = Rhi::ShaderStageMask::Compute;
						plan->AsyncBarriers[i].push_back(barrier);
					}
					else
					{
						handoff[runOf[i]].push_back(barrier);
					}
				}
			}

			for (const auto& t : touches[i])
			{
				lastToucher[t.Key] = i;
			}
		}

		// Segments in submission order: graphics cut after each fork and before each join.
		std::map<int, std::vector<std::uint32_t>> forksAt;
		std::map<int, std::uint32_t> joinsAt;

		for (std::uint32_t r = 0; r < runs.size(); ++r)
		{
			forksAt[runs[r].Fork].push_back(r);
			const auto [join, added] = joinsAt.try_emplace(runs[r].Join, r);
			join->second = std::max(join->second, r);
		}

		auto& segments = plan->Segments;
		GraphAsyncSegment current;

		const auto emitForks = [&](int position)
		{
			const auto found = forksAt.find(position);

			if (found == forksAt.end())
			{
				return;
			}

			for (const auto r : found->second)
			{
				current.SignalFork = r; // Forks rise with runs: the largest is signalled.
				current.Handoff.insert(current.Handoff.end(), handoff[r].begin(), handoff[r].end());
			}

			segments.push_back(std::move(current));
			current = {};

			for (const auto r : found->second)
			{
				GraphAsyncSegment run;
				run.Async = true;
				run.Run = r;
				run.WaitFork = r;
				run.Indices = runs[r].Passes;
				segments.push_back(std::move(run));
			}
		};

		const auto emitJoin = [&](int position)
		{
			const auto found = joinsAt.find(position);

			if (found == joinsAt.end())
			{
				return;
			}

			if (!current.Indices.empty())
			{
				segments.push_back(std::move(current));
				current = {};
			}

			current.WaitRun = current.WaitRun == GraphAsyncSegment::None ? found->second : std::max(current.WaitRun, found->second);
		};

		emitForks(-1);

		for (std::uint32_t i = 0; i < n; ++i)
		{
			if (async[i])
			{
				continue;
			}

			emitJoin(int(i));
			current.Indices.push_back(i);
			emitForks(int(i));
		}

		emitJoin(int(n));
		current.Final = true;
		segments.push_back(std::move(current));
		return plan;
	}

} // namespace Swim::Render::Internal
