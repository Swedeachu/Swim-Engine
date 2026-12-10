#include "Engine/Systems/Renderer/RenderGraph/RenderGraph.h"
#include "Engine/Systems/Renderer/RenderGraph/Internal/GraphValidation.h"
#include "Engine/Systems/Renderer/RenderGraph/Internal/GraphHazard.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <numeric>
#include <string>
#include <span>

namespace Swim::Render
{

	namespace
	{
		std::atomic<bool> waveGrouping{ true };

		bool WaveGrouping()
		{
			return waveGrouping.load(std::memory_order_relaxed);
		}

		bool SameTransition(const GraphBarrier& a, const GraphBarrier& b)
		{
			return a.Resource == b.Resource && a.Before == b.Before && a.After == b.After && a.BeforeStages == b.BeforeStages &&
				a.AfterStages == b.AfterStages;
		}

		// Per-subresource barriers merged into ranges: mips of a layer, then layers with the same
		// mip range (a whole texture array becomes one barrier). A resource that takes two
		// transitions of the same subresource in one list keeps its barriers in order.
		void CoalesceBarriers(const Internal::GraphDefinition& definition, std::vector<GraphBarrier>& barriers)
		{
			if (barriers.size() < 2)
			{
				return;
			}

			std::stable_sort(barriers.begin(), barriers.end(),
				[](const GraphBarrier& a, const GraphBarrier& b)
				{
					return a.Resource < b.Resource;
				});
			std::vector<GraphBarrier> result;
			result.reserve(barriers.size());

			for (std::size_t begin = 0; begin < barriers.size();)
			{
				std::size_t end = begin + 1;

				while (end < barriers.size() && barriers[end].Resource == barriers[begin].Resource)
				{
					++end;
				}

				const auto& resource = definition.Resources[barriers[begin].Resource];
				auto group = std::span(barriers).subspan(begin, end - begin);
				bool distinct = true;

				if (group.size() > 1)
				{
					std::vector<std::uint32_t> cells;
					cells.reserve(group.size());
					const auto mips = resource.Kind == GraphKind::Texture ? resource.Texture.MipLevels : 1u;

					for (const auto& barrier : group)
					{
						cells.push_back(barrier.Range.BaseArrayLayer * mips + barrier.Range.BaseMipLevel);
					}

					std::sort(cells.begin(), cells.end());
					distinct = std::adjacent_find(cells.begin(), cells.end()) == cells.end();
				}

				if (!distinct || resource.Kind != GraphKind::Texture)
				{
					// Buffers have one subresource: identical repeats are dropped.
					for (const auto& barrier : group)
					{
						if (!distinct || result.empty() || !SameTransition(result.back(), barrier) || resource.Kind == GraphKind::Texture)
						{
							result.push_back(barrier);
						}
					}

					begin = end;
					continue;
				}

				std::sort(group.begin(), group.end(),
					[](const GraphBarrier& a, const GraphBarrier& b)
					{
						if (a.Before != b.Before)
						{
							return a.Before < b.Before;
						}

						if (a.After != b.After)
						{
							return a.After < b.After;
						}

						if (a.Range.BaseArrayLayer != b.Range.BaseArrayLayer)
						{
							return a.Range.BaseArrayLayer < b.Range.BaseArrayLayer;
						}

						return a.Range.BaseMipLevel < b.Range.BaseMipLevel;
					});
				const std::size_t first = result.size();

				for (const auto& barrier : group)
				{
					auto* last = result.size() > first ? &result.back() : nullptr;

					if (last && SameTransition(*last, barrier) && last->Range.BaseArrayLayer == barrier.Range.BaseArrayLayer &&
						last->Range.ArrayLayerCount == 1 && barrier.Range.ArrayLayerCount == 1 &&
						last->Range.BaseMipLevel + last->Range.MipLevelCount == barrier.Range.BaseMipLevel)
					{
						last->Range.MipLevelCount += barrier.Range.MipLevelCount;
					}
					else
					{
						result.push_back(barrier);
					}
				}

				std::size_t write = first;

				for (std::size_t read = first; read < result.size(); ++read)
				{
					auto& last = result[write - (write > first ? 1 : 0)];

					if (write > first && SameTransition(last, result[read]) && last.Range.BaseMipLevel == result[read].Range.BaseMipLevel &&
						last.Range.MipLevelCount == result[read].Range.MipLevelCount &&
						last.Range.BaseArrayLayer + last.Range.ArrayLayerCount == result[read].Range.BaseArrayLayer)
					{
						last.Range.ArrayLayerCount += result[read].Range.ArrayLayerCount;
					}
					else
					{
						result[write++] = result[read];
					}
				}

				result.resize(write);
				begin = end;
			}

			barriers = std::move(result);
		}
	} // namespace

	namespace Internal
	{
		namespace
		{
			constexpr auto unused = GraphResourceLifetime::Unused;

			// One BuildGraphShape call, phase by phase: dependencies, order, culling, lifetimes,
			// allocations and barriers, each filling its part of the shape.
			class GraphShapeBuilder
			{
			  public:
				GraphShapeBuilder(const GraphDefinition& definitionValue, GraphShape& resultValue)
					: definition(definitionValue), result(resultValue), passCount(static_cast<std::uint32_t>(definition.Passes.size())),
					  resourceCount(static_cast<std::uint32_t>(definition.Resources.size())), inputs(passCount), live(passCount, false),
					  whole(resourceCount, false)
				{
					result.Dependencies.resize(passCount);

					// Imported textures that every use takes whole (a texture array of thousands of
					// layers and mips, read by several passes) are tracked as one cell: the same
					// dependencies and barriers (one full-range barrier, as coalescing would make),
					// without walking every subresource of every use. Imports never share an
					// allocation slot, so their state tracking stays per resource.
					for (std::uint32_t r = 0; r < resourceCount; ++r)
					{
						const auto& resource = definition.Resources[r];
						whole[r] = resource.Kind == GraphKind::Texture && !resource.Poolable() && CellCount(resource) > 1;
					}

					for (const auto& pass : definition.Passes)
					{
						for (const auto& use : pass.Uses)
						{
							const auto& resource = definition.Resources[use.Resource];

							if (whole[use.Resource] &&
								(use.Range.BaseMipLevel != 0 || use.Range.MipLevelCount != resource.Texture.MipLevels ||
									use.Range.BaseArrayLayer != 0 || use.Range.ArrayLayerCount != resource.Texture.ArrayLayers))
							{
								whole[use.Resource] = false;
							}
						}
					}
				}

				Rhi::ShaderStageMask PassStages(std::uint32_t p) const
				{
					const auto& pass = definition.Passes[p];
					const auto attachments = Rhi::ResourceState::ColorAttachment | Rhi::ResourceState::DepthStencilRead |
						Rhi::ResourceState::DepthStencilWrite;
					const bool draws = std::any_of(pass.Uses.begin(), pass.Uses.end(),
						[&](const GraphUse& use)
						{
							return Rhi::HasAny(use.State, attachments);
						});
					return GraphPassShaderStages(pass.Type, draws);
				}

				std::uint32_t Cells(std::uint32_t r) const { return whole[r] ? 1u : CellCount(definition.Resources[r]); }

				template <typename Visit> void ForEachCellOf(std::uint32_t r, const Rhi::TextureSubresourceRange& range, Visit&& visit) const
				{
					if (whole[r])
					{
						visit(0u);
					}
					else
					{
						ForEachCell(definition.Resources[r], range, visit);
					}
				}

				// Every pass's dependencies (data, ordering and explicit) and the passes kept for
				// their side effects or exports; rejects reads and exports of unwritten contents.
				void TrackHazards()
				{
					auto& edges = result.Dependencies;
					std::vector<std::vector<GraphHazard>> hazards;

					for (std::uint32_t r = 0; r < resourceCount; ++r)
					{
						hazards.emplace_back(Cells(r));
					}

					const auto add = [](auto& list, std::uint32_t value)
					{
						if (value != unused && std::find(list.begin(), list.end(), value) == list.end())
						{
							list.push_back(value);
						}
					};

					for (std::uint32_t p = 0; p < passCount; ++p)
					{
						const auto& pass = definition.Passes[p];
						live[p] = pass.SideEffect;

						for (auto dependency : pass.Dependencies)
						{
							add(edges[p], dependency);
							add(inputs[p], dependency);
						}

						for (const auto& use : pass.Uses)
						{
							const auto& r = definition.Resources[use.Resource];

							if (r.Imported && use.Access != GraphAccess::Read)
							{
								live[p] = true;
							}

							// Neighbouring cells usually share a writer: skip repeated lookups.
							auto lastWriter = unused;
							ForEachCellOf(use.Resource, use.Range,
								[&](std::uint32_t cell)
								{
									auto& hazard = hazards[use.Resource][cell];

									if (hazard.Writer != lastWriter)
									{
										lastWriter = hazard.Writer;
										add(edges[p], hazard.Writer);

										if (use.Access != GraphAccess::Write)
										{
											add(inputs[p], hazard.Writer);
										}
									}

									if (use.Access != GraphAccess::Write && hazard.Writer == unused && !r.InitiallyDefined())
									{
										throw std::invalid_argument("RenderGraph read before write: pass '" + pass.Name + "', resource '" +
											r.Name + "', subresource " + std::to_string(cell));
									}

									if (use.Access == GraphAccess::Read)
									{
										add(hazard.Readers, p);
									}
									else
									{
										for (auto reader : hazard.Readers)
										{
											add(edges[p], reader);
										}

										hazard.Readers.clear();
										hazard.Writer = p;
									}
								});
						}
					}

					for (std::uint32_t r = 0; r < resourceCount; ++r)
					{
						if (!definition.Resources[r].Exported)
						{
							continue;
						}

						for (const auto& hazard : hazards[r])
						{
							if (hazard.Writer != unused)
							{
								live[hazard.Writer] = true;
							}
							else if (!definition.Resources[r].InitiallyDefined())
							{
								throw std::invalid_argument("RenderGraph exports uninitialized contents: " + definition.Resources[r].Name);
							}
						}
					}
				}

				void SortPasses()
				{
					const auto& edges = result.Dependencies;
					// Validate the complete DAG, including dead passes, before culling. Passes go in
					// waves: every pass whose dependencies are all in earlier waves, in declaration
					// order. Independent passes end up side by side, so their barriers can go out
					// as one batch (HoistBarriers) and the GPU overlaps their work instead of
					// draining between each dependent pair.
					std::vector<std::vector<std::uint32_t>> successors(passCount);
					std::vector<std::uint32_t> indegree(passCount);
					std::vector<std::uint32_t> ready;
					std::vector<std::uint32_t> next;
					waves.assign(passCount, 0);

					for (std::uint32_t p = 0; p < passCount; ++p)
					{
						indegree[p] = static_cast<std::uint32_t>(edges[p].size());

						for (auto dependency : edges[p])
						{
							successors[dependency].push_back(p);
						}

						if (!indegree[p])
						{
							ready.push_back(p);
						}
					}

					// What each pass runs on: switching between draws, dispatches and copies drains
					// the GPU, so a wave's passes (independent of each other) go grouped by kind,
					// starting with the kind the previous wave ended on.
					enum class Work : std::uint8_t
					{
						Other, // Nothing that says (joins whichever group comes first).
						Raster,
						Compute,
						Copy,
					};
					const auto workOf = [&](std::uint32_t p)
					{
						using State = Rhi::ResourceState;
						constexpr auto raster = static_cast<std::uint32_t>(State::ColorAttachment) | static_cast<std::uint32_t>(State::DepthStencilRead) |
							static_cast<std::uint32_t>(State::DepthStencilWrite) | static_cast<std::uint32_t>(State::IndirectArgument) |
							static_cast<std::uint32_t>(State::VertexBuffer) | static_cast<std::uint32_t>(State::IndexBuffer);
						constexpr auto copy = static_cast<std::uint32_t>(State::CopySource) | static_cast<std::uint32_t>(State::CopyDestination);
						bool copies = false;
						bool writes = false;
						bool others = false;

						for (const auto& use : definition.Passes[p].Uses)
						{
							const auto state = static_cast<std::uint32_t>(use.State);

							if (state & raster)
							{
								return Work::Raster;
							}

							copies = copies || (state & copy) != 0;
							writes = writes || (state & static_cast<std::uint32_t>(State::ShaderWrite)) != 0;
							others = others || (state & ~copy) != 0;
						}

						return writes ? Work::Compute : (copies && !others ? Work::Copy : Work::Other);
					};
					std::vector<Work> work(passCount);

					for (std::uint32_t p = 0; p < passCount; ++p)
					{
						work[p] = workOf(p);
					}

					Work last = Work::Other;

					for (std::uint32_t wave = 0; !ready.empty(); ++wave)
					{
						std::sort(ready.begin(), ready.end());
						// Kinds in order of first appearance, the previous wave's last kind first.
						std::array<Work, 4> kinds{};
						std::size_t kindCount = 0;
						const auto addKind = [&](Work kind)
						{
							if (kind != Work::Other && std::find(kinds.begin(), kinds.begin() + kindCount, kind) == kinds.begin() + kindCount)
							{
								kinds[kindCount++] = kind;
							}
						};
						addKind(last);

						for (const auto p : ready)
						{
							addKind(work[p]);
						}

						if (kindCount > 1 && WaveGrouping())
						{
							const auto rank = [&](std::uint32_t p)
							{
								// Kindless passes go with the first group.
								return work[p] == Work::Other ? std::size_t(0)
															  : static_cast<std::size_t>(std::find(kinds.begin(), kinds.begin() + kindCount, work[p]) - kinds.begin());
							};
							std::stable_sort(ready.begin(), ready.end(),
								[&](std::uint32_t a, std::uint32_t b)
								{
									return rank(a) < rank(b);
								});
						}

						for (auto it = ready.rbegin(); it != ready.rend(); ++it)
						{
							if (work[*it] != Work::Other)
							{
								last = work[*it];
								break;
							}
						}

						for (const auto p : ready)
						{
							order.push_back(p);
							waves[p] = wave;

							for (auto successor : successors[p])
							{
								if (!--indegree[successor])
								{
									next.push_back(successor);
								}
							}
						}

						ready.swap(next);
						next.clear();
					}

					if (order.size() != passCount)
					{
						std::string names;

						for (std::uint32_t p = 0; p < passCount; ++p)
						{
							if (indegree[p])
							{
								names += " '" + definition.Passes[p].Name + "'";
							}
						}

						throw std::invalid_argument("RenderGraph dependency cycle involving:" + names);
					}
				}

				void CullDeadPasses()
				{
					// Only data producers and explicit prerequisites keep dead work alive. WAR
					// and WAW ordering edges alone do not keep overwritten transient writes.
					std::vector<std::uint32_t> stack;

					for (std::uint32_t p = 0; p < passCount; ++p)
					{
						if (live[p])
						{
							stack.push_back(p);
						}
					}

					while (!stack.empty())
					{
						const auto p = stack.back();
						stack.pop_back();

						for (auto input : inputs[p])
						{
							if (!live[input])
							{
								live[input] = true;
								stack.push_back(input);
							}
						}
					}

					for (auto p : order)
					{
						if (live[p])
						{
							result.Schedule.push_back({ p, {} });
						}
					}
				}

				void ComputeLifetimes()
				{
					result.Lifetimes.resize(resourceCount);

					for (std::uint32_t position = 0; position < result.Schedule.size(); ++position)
					{
						for (const auto& use : definition.Passes[result.Schedule[position].Pass].Uses)
						{
							auto& life = result.Lifetimes[use.Resource];

							if (life.First == unused)
							{
								life.First = position;
							}

							life.Last = position;
						}
					}

					for (std::uint32_t r = 0; r < resourceCount; ++r)
					{
						if (definition.Resources[r].Exported)
						{
							auto& life = result.Lifetimes[r];

							if (life.First == unused)
							{
								life.First = 0;
							}

							life.Last = static_cast<std::uint32_t>(result.Schedule.size());
						}
					}
				}

				void AssignAllocations()
				{
					std::vector<std::uint32_t> resources(resourceCount);
					std::iota(resources.begin(), resources.end(), 0);
					std::stable_sort(resources.begin(), resources.end(),
						[&](auto a, auto b)
						{
							return result.Lifetimes[a].First < result.Lifetimes[b].First;
						});

					// Slots are reused from one wave to a later one, never inside a wave: two
					// resources aliased within a wave would split its barrier batch (HoistBarriers).
					const auto waveAt = [&](std::uint32_t position)
					{
						return position < result.Schedule.size() ? waves[result.Schedule[position].Pass] : ~0u;
					};
					std::vector<std::uint32_t> slotLast; // The wave of the slot's last use.

					for (auto r : resources)
					{
						auto& life = result.Lifetimes[r];

						if (life.First == unused)
						{
							continue;
						}

						for (std::uint32_t slot = 0; slot < result.Allocations.size(); ++slot)
						{
							const auto& candidate = definition.Resources[result.Allocations[slot]];

							if (candidate.Poolable() && definition.Resources[r].Poolable() && slotLast[slot] < waveAt(life.First) &&
								Compatible(candidate, definition.Resources[r]))
							{
								life.Allocation = slot;
								break;
							}
						}

						if (life.Allocation == unused)
						{
							life.Allocation = static_cast<std::uint32_t>(result.Allocations.size());
							result.Allocations.push_back(r);
							slotLast.push_back(0);
						}

						slotLast[life.Allocation] = waveAt(life.Last);
					}
				}

				void RecordBarriers()
				{
					std::vector<std::vector<Rhi::ResourceState>> states;
					std::vector<std::vector<bool>> writeHazards;
					// The shaders that used each cell since its last barrier (the next barrier's source).
					std::vector<std::vector<Rhi::ShaderStageMask>> used;
					// Each cell's last barrier (schedule position, index in its list; position ~0u: none),
					// widened when a later read in the same state comes from other shaders.
					std::vector<std::vector<std::pair<std::uint32_t, std::uint32_t>>> lastBarrier;

					for (auto r : result.Allocations)
					{
						states.emplace_back(Cells(r), definition.Resources[r].Initial);
						// The external producer may have written even when the import state is a
						// read state. A first-use barrier provides conservative visibility, unless
						// only graphs write it (their final barriers left it visible everywhere).
						writeHazards.emplace_back(Cells(r), !definition.Resources[r].GraphWritesOnly);
						used.emplace_back(Cells(r), Rhi::ShaderStageMask::All);
						lastBarrier.emplace_back(Cells(r), std::pair{ ~0u, 0u });
					}

					// position: the pass's place in the schedule (~0u: the final barriers).
					const auto transition = [&](std::uint32_t r, std::uint32_t cell, Rhi::ResourceState after, bool writes,
												Rhi::ShaderStageMask stages, std::uint32_t position, auto& barriers)
					{
						const auto slot = result.Lifetimes[r].Allocation;
						auto& before = states[slot][cell];
						auto& usedStages = used[slot][cell];
						auto& last = lastBarrier[slot][cell];
						const bool hazard = before != after || writeHazards[slot][cell] || writes;

						// A read in the same state by shaders the last barrier did not name (a graphics read
						// after a compute one): that barrier makes the contents visible to them too.
						if (!hazard && position != ~0u && last.first != ~0u)
						{
							auto& earlier = result.Schedule[last.first].Barriers[last.second];
							earlier.AfterStages = earlier.AfterStages | stages;
							usedStages = usedStages | stages;
							before = after;
							writeHazards[slot][cell] = writes;
							return;
						}

						// A graph-written import leaves this graph visible to every stage: the next
						// graph's first use has no barrier of its own.
						if (!hazard && position == ~0u && last.first != ~0u && definition.Resources[r].GraphWritesOnly)
						{
							auto& earlier = result.Schedule[last.first].Barriers[last.second];
							earlier.AfterStages = Rhi::ShaderStageMask::All;
						}

						if (hazard)
						{
							Rhi::TextureSubresourceRange range{ 0, 1, 0, 1 };

							if (whole[r])
							{
								range = { 0, definition.Resources[r].Texture.MipLevels, 0, definition.Resources[r].Texture.ArrayLayers };
							}
							else if (definition.Resources[r].Kind == GraphKind::Texture)
							{
								range = { cell % definition.Resources[r].Texture.MipLevels, 1,
									cell / definition.Resources[r].Texture.MipLevels, 1 };
							}

							last = { position, static_cast<std::uint32_t>(barriers.size()) };
							barriers.push_back({ r, before, after, range, usedStages, stages });
							usedStages = stages;
						}
						else
						{
							usedStages = usedStages | stages;
						}

						before = after;
						writeHazards[slot][cell] = writes;
					};

					for (std::uint32_t position = 0; position < result.Schedule.size(); ++position)
					{
						auto& scheduled = result.Schedule[position];
						const auto stages = PassStages(scheduled.Pass);

						for (const auto& use : definition.Passes[scheduled.Pass].Uses)
						{
							ForEachCellOf(use.Resource, use.Range,
								[&](std::uint32_t cell)
								{
									transition(use.Resource, cell, use.State, use.Access != GraphAccess::Read, stages, position, scheduled.Barriers);
								});
						}
					}

					for (std::uint32_t r = 0; r < resourceCount; ++r)
					{
						const auto& resource = definition.Resources[r];

						if (result.Lifetimes[r].First == unused || (!resource.Exported && !resource.Imported))
						{
							continue;
						}

						const auto final = resource.Exported ? resource.Final : resource.Initial;

						if (final == Rhi::ResourceState::Undefined)
						{
							throw std::invalid_argument(
								"An initially undefined imported resource needs an explicit export state: " + resource.Name);
						}

						for (std::uint32_t cell = 0; cell < Cells(r); ++cell)
						{
							transition(r, cell, final, false, Rhi::ShaderStageMask::All, ~0u, result.FinalBarriers);
						}
					}

					HoistBarriers();

					for (auto& scheduled : result.Schedule)
					{
						CoalesceBarriers(definition, scheduled.Barriers);
					}

					CoalesceBarriers(definition, result.FinalBarriers);
				}

				// Each run of scheduled passes from one wave takes all its barriers before its first
				// pass: one barrier command, then the run's work back to back with nothing between
				// to drain the GPU. A pass whose allocation slots meet an earlier pass of the run in
				// another way than the same read of the same resource (an aliased resource, a
				// different state, a write) starts a new run, so every barrier still sees the state
				// it was recorded against.
				void HoistBarriers()
				{
					struct SlotUse
					{
						std::uint32_t Slot;
						std::uint32_t Resource;
						Rhi::ResourceState State;
						bool Writes;
					};

					std::vector<SlotUse> run;
					std::size_t first = 0;

					for (std::size_t position = 0; position < result.Schedule.size(); ++position)
					{
						const auto pass = result.Schedule[position].Pass;
						// Async compute passes keep their own barriers (the executor may record them on
						// another queue, Internal/GraphAsyncPlan.h): none joins a run, nor starts one.
						bool fits = position > first && waves[pass] == waves[result.Schedule[first].Pass] && !definition.Passes[pass].Async &&
							!definition.Passes[result.Schedule[first].Pass].Async;

						for (const auto& use : definition.Passes[pass].Uses)
						{
							if (!fits)
							{
								break;
							}

							const SlotUse mine{ result.Lifetimes[use.Resource].Allocation, use.Resource, use.State, use.Access != GraphAccess::Read };

							for (const auto& other : run)
							{
								if (other.Slot == mine.Slot &&
									(other.Resource != mine.Resource || other.State != mine.State || other.Writes || mine.Writes))
								{
									fits = false;
									break;
								}
							}
						}

						if (!fits)
						{
							first = position;
							run.clear();
						}
						else
						{
							auto& from = result.Schedule[position].Barriers;
							auto& to = result.Schedule[first].Barriers;
							to.insert(to.end(), from.begin(), from.end());
							from.clear();
						}

						for (const auto& use : definition.Passes[pass].Uses)
						{
							run.push_back({ result.Lifetimes[use.Resource].Allocation, use.Resource, use.State, use.Access != GraphAccess::Read });
						}
					}
				}

			  private:
				const GraphDefinition& definition;
				GraphShape& result;
				const std::uint32_t passCount;
				const std::uint32_t resourceCount;
				std::vector<std::vector<std::uint32_t>> inputs; // Data producers and explicit prerequisites.
				std::vector<bool> live;
				std::vector<bool> whole; // Tracked as one cell (see the constructor).
				std::vector<std::uint32_t> order; // Every pass, topologically.
				std::vector<std::uint32_t> waves; // Per pass: its wave in order (SortPasses).
			};
		} // namespace
	} // namespace Internal

	std::shared_ptr<const Internal::GraphShape> Internal::BuildGraphShape(const GraphDefinition& definition)
	{
		auto shape = std::make_shared<GraphShape>();
		GraphShapeBuilder builder(definition, *shape);
		builder.TrackHazards();
		builder.SortPasses();
		builder.CullDeadPasses();
		builder.ComputeLifetimes();
		builder.AssignAllocations();
		builder.RecordBarriers();
		return shape;
	}

	void Internal::AppendGraphShapeKey(const GraphDefinition& definition, std::vector<std::uint64_t>& key)
	{
		const auto u = [](auto value)
		{
			return static_cast<std::uint64_t>(value);
		};
		key.push_back(definition.Resources.size());
		key.push_back(definition.Passes.size());

		for (const auto& r : definition.Resources)
		{
			key.push_back(u(r.Kind) | u(r.Staging) << 8 | u(r.Imported != nullptr) << 16 | u(r.Exported) << 17 | u(r.GraphWritesOnly) << 18);
			key.push_back(u(r.Initial) | u(r.Final) << 32);

			if (r.Kind == GraphKind::Buffer)
			{
				// Only pooled buffers are allocated from the shape; staged and imported sizes
				// (uploads that grow and shrink every frame) would otherwise miss the cache.
				key.push_back(r.Poolable() ? Internal::PooledBufferSize(r.Buffer.Size) : 0);
				key.push_back(u(r.Buffer.Usage) | u(r.Buffer.Memory) << 32 | u(r.Buffer.PersistentMap) << 40);
			}
			else
			{
				const auto& x = r.Texture;
				key.push_back(u(x.Extent.Width) | u(x.Extent.Height) << 32);
				key.push_back(u(x.Extent.Depth) | u(x.PixelFormat) << 32);
				key.push_back(u(x.Usage) | u(x.Dimension) << 32 | u(x.Samples) << 40);
				key.push_back(u(x.MipLevels) | u(x.ArrayLayers) << 32);
			}
		}

		for (const auto& pass : definition.Passes)
		{
			key.push_back(u(pass.Type) | u(pass.SideEffect) << 8 | u(pass.Async) << 9 | u(pass.Uses.size()) << 16 | u(pass.Dependencies.size()) << 40);

			for (const auto& use : pass.Uses)
			{
				key.push_back(u(use.Resource) | u(use.Access) << 32);
				key.push_back(u(use.State));
				key.push_back(u(use.Range.BaseMipLevel) | u(use.Range.MipLevelCount) << 32);
				key.push_back(u(use.Range.BaseArrayLayer) | u(use.Range.ArrayLayerCount) << 32);
			}

			for (const auto dependency : pass.Dependencies)
			{
				key.push_back(dependency);
			}
		}
	}

	std::string Internal::DescribeGraphShapeKeyDifference(const GraphDefinition& definition, const std::vector<std::uint64_t>& key,
		const std::vector<std::uint64_t>& previous)
	{
		std::size_t first = 0;

		while (first < key.size() && first < previous.size() && key[first] == previous[first])
		{
			++first;
		}

		if (first == key.size() && first == previous.size())
		{
			return "same key";
		}

		if (first < 2)
		{
			return "resource or pass count: " + std::to_string(definition.Resources.size()) + " resources, " +
				std::to_string(definition.Passes.size()) + " passes (was " + (previous.size() > 0 ? std::to_string(previous[0]) : "?") + ", " +
				(previous.size() > 1 ? std::to_string(previous[1]) : "?") + ")";
		}

		std::size_t at = 2;
		// The differing word, now and in the cached key (a resource declared in another order
		// shows up as its kind or states word changing).
		const auto values = [&]
		{
			char text[96];
			std::snprintf(text, sizeof(text), ": now 0x%llx, was 0x%llx", static_cast<unsigned long long>(key[first]),
				first < previous.size() ? static_cast<unsigned long long>(previous[first]) : 0ull);
			return std::string(text);
		};

		for (std::size_t i = 0; i < definition.Resources.size(); ++i)
		{
			const auto& r = definition.Resources[i];
			const std::size_t width = r.Kind == GraphKind::Buffer ? 4 : 6;
			at += width;

			if (first < at)
			{
				static constexpr const char* bufferFields[] = { "kind/staging/import/export", "initial/final state", "pooled size",
					"usage/memory" };
				static constexpr const char* textureFields[] = { "kind/staging/import/export", "initial/final state", "width/height",
					"depth/format", "usage/dimension/samples", "mips/layers" };
				const auto field = first - (at - width);
				return std::string(r.Kind == GraphKind::Buffer ? "buffer" : "texture") + " " + std::to_string(i) + " '" + r.Name + "' " +
					(r.Kind == GraphKind::Buffer ? bufferFields[field] : textureFields[field]) + values();
			}
		}

		for (std::size_t i = 0; i < definition.Passes.size(); ++i)
		{
			const auto& pass = definition.Passes[i];
			const std::size_t begin = at;
			at += 1 + 4 * pass.Uses.size() + pass.Dependencies.size();

			if (first < at)
			{
				const auto offset = first - begin;
				const std::string what = offset == 0 ? "type/use count/dependency count"
					: offset <= 4 * pass.Uses.size() ? "use " + std::to_string((offset - 1) / 4) +
							std::string(((offset - 1) % 4) == 0 ? " resource/access" : ((offset - 1) % 4) == 1 ? " state" : " range")
													 : std::string("dependency");
				return "pass " + std::to_string(i) + " '" + pass.Name + "' " + what + values();
			}
		}

		return "key length " + std::to_string(key.size()) + " (was " + std::to_string(previous.size()) + ")";
	}

	CompiledRenderGraph RenderGraph::Compile() const
	{
		CompiledRenderGraph result;
		result.shape = Internal::BuildGraphShape(definition);
		result.definition = std::make_shared<Internal::GraphDefinition>(definition);
		return result;
	}

	Rhi::ShaderStageMask GraphPassShaderStages(Rhi::QueueType type, bool attachments)
	{
		switch (type)
		{
		case Rhi::QueueType::Compute:
			return Rhi::ShaderStageMask::Compute;
		case Rhi::QueueType::Transfer:
			return Rhi::ShaderStageMask::None;
		default:
			return attachments ? Rhi::ShaderStageMask::AllGraphics : Rhi::ShaderStageMask::All;
		}
	}

	void SetRenderGraphWaveGrouping(bool group)
	{
		waveGrouping.store(group, std::memory_order_relaxed);
	}

	CompiledRenderGraph RenderGraph::Compile(RenderGraphCompileCache& cache)
	{
		auto& key = cache.scratch;
		key.clear();
		Internal::AppendGraphShapeKey(definition, key);
		key.push_back(WaveGrouping() ? 1u : 0u); // The pass order depends on it.
		CompiledRenderGraph result;
		std::uint64_t hash = 0xcbf29ce484222325ull;

		for (const auto word : key)
		{
			hash = (hash ^ word) * 0x100000001b3ull;
			hash ^= hash >> 29;
		}

		auto& entries = cache.entries;
		const auto found = std::find_if(entries.rbegin(), entries.rend(),
			[&](const RenderGraphCompileCache::Entry& entry)
			{
				return entry.Hash == hash && entry.Key == key;
			});

		if (found != entries.rend())
		{
			++cache.hits;
			result.shape = found->Shape;
			std::rotate(found.base() - 1, found.base(), entries.end()); // Most recent last.
		}
		else
		{
			result.shape = Internal::BuildGraphShape(definition);
			++cache.misses;

			if (cache.explainMisses)
			{
				// Against the most recent cached shape with the same resource and pass counts, when
				// there is one: that names what changed, not just that the pass set differs.
				const auto similar = std::find_if(entries.rbegin(), entries.rend(),
					[&](const RenderGraphCompileCache::Entry& entry)
					{
						return entry.Key.size() >= 2 && entry.Key[0] == key[0] && entry.Key[1] == key[1];
					});
				cache.lastMissReason = entries.empty()		  ? std::string("first graph")
					: similar != entries.rend() ? Internal::DescribeGraphShapeKeyDifference(definition, key, similar->Key)
												: "a pass and resource count not cached yet (" + std::to_string(entries.size()) + " shapes cached): " +
							  Internal::DescribeGraphShapeKeyDifference(definition, key, entries.back().Key);
			}

			if (entries.size() >= RenderGraphCompileCache::Capacity)
			{
				entries.erase(entries.begin());
			}

			entries.push_back({ hash, std::move(key), result.shape });
			key = {};
		}

		result.definition = std::make_shared<Internal::GraphDefinition>(std::move(definition));
		definition = {};
		return result;
	}

} // namespace Swim::Render
