#include "Engine/Systems/Renderer/Features/IndirectCuller.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>
#include <span>
#include <stdexcept>
#include <utility>

namespace Engine
{

	namespace
	{
		// More than any frame-in-flight count: a replaced buffer outlives every frame that used it.
		constexpr std::uint32_t RetireFrames = 8;
	} // namespace

	namespace
	{

		struct CullView
		{
			std::array<float, 24> Planes{};
			// The view's projective centre (x, y, z, 1) for a perspective view, or for an
			// orthographic one the unit direction towards the viewer (x, y, z, 0), for
			// IndirectCullGroup::ShadowFacePlanes.
			std::array<float, 4> Eye{};
		};

		struct EarlyConstants
		{
			std::uint32_t Count = 0;
			std::uint32_t ViewCount = 0;
			std::uint32_t Cut = 0;
			std::uint32_t Stride = 0; // Items per list (the capacity).
			std::array<float, 3> Eye{};
			std::uint32_t Flags = 0; // 1: face planes.
		};

		struct LateConstants
		{
			std::array<float, 16> ViewProjection{};
			std::uint32_t HzbWidth = 0;
			std::uint32_t HzbHeight = 0;
			std::uint32_t HzbMipCount = 0;
			std::uint32_t NextCountSize = 0; // Entries of NextCounts the late pass zeroes.
			std::uint32_t Count = 0;
			std::uint32_t ViewCount = 0;
			std::uint32_t Cut = 0;
			std::uint32_t Stride = 0;
			std::array<float, 3> Eye{};
			std::uint32_t Flags = 0;
		};

		// Capacity for count items: at least 1024, then the next power of two. Capacity only
		// grows, and every growth changes the frame graph's buffer sizes (a recompile), so a
		// streaming count crosses few sizes on its way up.
		std::uint32_t RoundCapacity(std::uint32_t count)
		{
			return count <= 1024 ? 1024u : std::bit_ceil(count);
		}

		constexpr std::uint32_t CommandBytes = sizeof(Swim::Rhi::DrawIndirectCommand);

		// The frustum of a row-major reverse-Z view-projection (clip = M * p): inside where
		// -w <= x, y <= w and 0 <= z <= w.
		CullView FrustumOf(const std::array<float, 16>& m)
		{
			const auto row = [&](int r, int c)
			{
				return m[r * 4 + c];
			};
			CullView view;

			for (int c = 0; c < 4; ++c)
			{
				view.Planes[0 + c] = row(3, c) + row(0, c);
				view.Planes[4 + c] = row(3, c) - row(0, c);
				view.Planes[8 + c] = row(3, c) + row(1, c);
				view.Planes[12 + c] = row(3, c) - row(1, c);
				view.Planes[16 + c] = row(2, c);
				view.Planes[20 + c] = row(3, c) - row(2, c);
			}

			// The point every ray of the view starts from is where clip x, y and w all vanish:
			// the homogeneous null vector of rows 0, 1 and 3 (a 4D cross product). Its w is 0
			// for an orthographic view, leaving the view direction up to sign; reverse-Z depth
			// (row 2) grows towards the viewer, which fixes the sign.
			const auto det3 = [&](int a, int b, int c, int r0, int r1, int r2)
			{
				return row(r0, a) * (row(r1, b) * row(r2, c) - row(r1, c) * row(r2, b)) -
					row(r0, b) * (row(r1, a) * row(r2, c) - row(r1, c) * row(r2, a)) +
					row(r0, c) * (row(r1, a) * row(r2, b) - row(r1, b) * row(r2, a));
			};
			std::array<float, 4> centre{ det3(1, 2, 3, 0, 1, 3), -det3(0, 2, 3, 0, 1, 3), det3(0, 1, 3, 0, 1, 3), -det3(0, 1, 2, 0, 1, 3) };
			const float scale = std::max({ std::abs(centre[0]), std::abs(centre[1]), std::abs(centre[2]) });

			if (std::abs(centre[3]) > 1.0e-6f * scale && std::isfinite(centre[3]))
			{
				view.Eye = { centre[0] / centre[3], centre[1] / centre[3], centre[2] / centre[3], 1.0f };
			}
			else if (scale > 0.0f)
			{
				const float length = std::sqrt(centre[0] * centre[0] + centre[1] * centre[1] + centre[2] * centre[2]);
				const float towards = row(2, 0) * centre[0] + row(2, 1) * centre[1] + row(2, 2) * centre[2];
				const float sign = towards < 0.0f ? -1.0f : 1.0f;
				view.Eye = { sign * centre[0] / length, sign * centre[1] / length, sign * centre[2] / length, 0.0f };
			}

			return view;
		}

	} // namespace

	void IndirectCullList::Draw(RenderFeatureDraw& draw) const
	{
		if (ClusterVertices > 0)
		{
			draw.DrawIndirect(Counts, CountOffset, 1);
			return;
		}

		if (Indexed)
		{
			draw.DrawIndexedIndirectCount(Arguments, Offset, Counts, CountOffset, MaxCount);
			return;
		}

		draw.DrawIndirectCount(Arguments, Offset, Counts, CountOffset, MaxCount);
	}

	IndirectCuller::IndirectCuller(std::string debugName) : name(std::move(debugName)) {}

	IndirectCuller::~IndirectCuller() = default;

	void IndirectCuller::Early(RenderFeatureContext& context, const IndirectCullItems& items)
	{
		count = items.Count;
		facePlanes = items.FacePlanes;
		eye = context.View().Position;
		std::vector<CullView> cullViews{ FrustumOf(context.View().ViewProjection) };
		shadowSlots.clear();
		std::uint32_t lists = 1;

		if (items.ShadowViews)
		{
			lists += static_cast<std::uint32_t>(context.ShadowViews().size());

			for (const auto& shadow : context.ShadowViews())
			{
				if (shadowSlots.size() <= shadow.Index)
				{
					shadowSlots.resize(shadow.Index + 1, -1);
				}

				if (shadow.Rendered)
				{
					shadowSlots[shadow.Index] = static_cast<int>(cullViews.size());
					cullViews.push_back(FrustumOf(shadow.ViewProjection));
				}
			}
		}

		viewCount = static_cast<std::uint32_t>(cullViews.size());
		// Every shadow view has a list whether or not it renders this frame: the buffers keep
		// their sizes (and the frame graph its shape) as tiles come and go.
		viewCapacity = std::max({ viewCapacity, lists, viewCount });
		std::erase_if(retired,
			[](auto& entry)
			{
				return entry.second-- == 0;
			});
		const std::uint32_t needed = RoundCapacity(count);
		std::optional<Swim::Render::GraphBuffer> previous;
		std::uint64_t previousBytes = 0;

		if (!history || needed > capacity)
		{
			if (!context.Device())
			{
				throw std::runtime_error("IndirectCuller needs a device");
			}

			capacity = std::max(needed, capacity);
			Swim::Rhi::BufferDesc desc;
			desc.Size = std::uint64_t(capacity) * sizeof(std::uint32_t);
			desc.Usage = Swim::Rhi::BufferUsage::Storage | Swim::Rhi::BufferUsage::TransferSource | Swim::Rhi::BufferUsage::TransferDestination;
			desc.DebugName = name;

			if (history)
			{
				// Copied into the new buffer below; earlier frames on other slots may still read it.
				previousBytes = history->GetDesc().Size;
				previous = context.Graph().ImportBuffer(*history, Swim::Rhi::ResourceState::ShaderRead);
				retired.emplace_back(std::move(history), RetireFrames);
			}
			else
			{
				cut = true;
			}

			history = context.Device()->CreateBuffer(desc);
		}

		const std::array<std::uint32_t, 2> size{ context.View().Width, context.View().Height };
		cut = cut || context.View().Cut || !lateRan || size != viewport || !Occlusion;
		viewport = size;
		lateRan = false;
		bounds = items.Bounds;
		commands = items.Commands;
		visibility = context.Graph().ImportBuffer(*history, Swim::Rhi::ResourceState::ShaderRead);

		if (previous)
		{
			// History by item index survives growth: items past the old capacity start from
			// whatever the new buffer holds, and the late phase draws any of them it finds visible.
			const auto from = *previous;
			const auto to = visibility;
			context.Graph().AddPass(
				name + " history growth", Swim::Rhi::QueueType::Graphics,
				[&](Swim::Render::RenderGraphBuilder& b)
				{
					b.Read(from, Swim::Rhi::ResourceState::CopySource);
					b.ReadWrite(to, Swim::Rhi::ResourceState::CopyDestination);
				},
				[from, to, previousBytes](Swim::Render::RenderCommandContext& c)
				{
					const auto source = c.GetRange(from);
					const auto destination = c.GetRange(to);
					c.Commands().CopyBuffer(*source.Buffer, *destination.Buffer, { source.Offset, destination.Offset, previousBytes });
				});
		}
		views = context.Graph().CreateUpload(std::as_bytes(std::span(cullViews)), name + " views", Swim::Rhi::BufferUsage::Storage, 16);
		const std::uint64_t countBytes = std::max<std::uint64_t>(std::uint64_t(viewCapacity + 1) * sizeof(std::uint32_t), 16);
		countParity ^= 1u;
		bool zeroed = countsZeroed;
		countsZeroed = false;

		if (!countBuffers[countParity] || countBuffers[countParity]->GetDesc().Size != countBytes)
		{
			if (!context.Device())
			{
				throw std::runtime_error("IndirectCuller needs a device");
			}

			Swim::Rhi::BufferDesc countDesc;
			countDesc.Size = countBytes;
			countDesc.Usage = Swim::Rhi::BufferUsage::Storage | Swim::Rhi::BufferUsage::Indirect | Swim::Rhi::BufferUsage::TransferDestination;
			const std::string countName = name + " counts";
			countDesc.DebugName = countName;

			for (auto& buffer : countBuffers)
			{
				if (buffer)
				{
					retired.emplace_back(std::move(buffer), RetireFrames);
				}

				buffer = context.Device()->CreateBuffer(countDesc);
			}

			zeroed = false;
		}

		counts = context.Graph().ImportBuffer(*countBuffers[countParity], Swim::Rhi::ResourceState::ShaderRead);
		arguments = context.CreateBuffer(std::uint64_t(viewCapacity + 1) * capacity * CommandBytes, name + " arguments");
		EarlyConstants constants;
		constants.Count = count;
		constants.ViewCount = viewCount;
		constants.Cut = cut ? 1u : 0u;
		constants.Stride = capacity;
		constants.Eye = eye;
		constants.Flags = facePlanes ? 1u : 0u;
		if (!zeroed)
		{
			// First use, new buffers, or the last frame's late pass did not run.
			context.Compute("IndirectCullReset").WriteBuffer("Counts", counts).Constants(constants).Dispatch(viewCount + 1, 1);
		}

		if (count > 0)
		{
			context.Compute("IndirectCullEarly")
				.Buffer("Bounds", bounds)
				.Buffer("Commands", commands)
				.Buffer("Views", views)
				.Buffer("History", visibility)
				.StorageBuffer("Counts", counts)
				.WriteBuffer("Arguments", arguments)
				.Constants(constants)
				.Dispatch(count, viewCount);
		}
	}

	void IndirectCuller::Late(RenderFeatureContext& context, const RenderFeatureOcclusion& occlusion)
	{
		if (viewCount == 0)
		{
			return;
		}

		lateRan = true;

		// The late pass also zeroes the next frame's count buffer (every list it may use, up to
		// viewCapacity), so it runs even with no items.
		const auto next = context.Graph().ImportBuffer(*countBuffers[countParity ^ 1u], Swim::Rhi::ResourceState::ShaderRead);
		countsZeroed = true;
		// A graph that never runs zeroes nothing.
		context.Graph().OnAbandoned(
			[this]
			{
				countsZeroed = false;
			});

		{
			LateConstants constants;
			constants.ViewProjection = occlusion.ViewProjection;
			constants.HzbWidth = occlusion.Width;
			constants.HzbHeight = occlusion.Height;
			constants.HzbMipCount = Occlusion ? occlusion.MipCount : 0u;
			constants.Count = count;
			constants.ViewCount = viewCount;
			constants.Cut = cut ? 1u : 0u;
			constants.Stride = capacity;
			constants.Eye = eye;
			constants.Flags = facePlanes ? 1u : 0u;
			constants.NextCountSize = viewCapacity + 1;
			context.Compute("IndirectCullLate")
				.Buffer("Bounds", bounds)
				.Buffer("Commands", commands)
				.Buffer("Views", views)
				.StorageBuffer("History", visibility)
				.StorageBuffer("Counts", counts)
				.StorageBuffer("Arguments", arguments)
				.Texture("Hzb", occlusion.Pyramid)
				.WriteBuffer("NextCounts", next)
				.Constants(constants)
				.Dispatch(std::max(count, viewCapacity + 1), 1);
		}

		cut = false;
	}

	void IndirectCuller::Declare(RenderGeometryResources& resources) const
	{
		resources.IndirectBuffers.push_back(arguments);
		resources.IndirectBuffers.push_back(counts);
	}

	IndirectCullList IndirectCuller::Slot(std::uint32_t slot) const
	{
		return { arguments, std::uint64_t(slot) * capacity * CommandBytes, counts, std::uint64_t(slot) * sizeof(std::uint32_t), count };
	}

	std::optional<IndirectCullList> IndirectCuller::List(const RenderFeatureDrawContext& context) const
	{
		if (context.Pass() != RenderGeometryPass::Shadow)
		{
			return Slot(0);
		}

		const int slot = ShadowSlot(context.ShadowView());

		if (slot < 0)
		{
			return std::nullopt;
		}

		return Slot(static_cast<std::uint32_t>(slot));
	}

	IndirectCullList IndirectCuller::LateList() const
	{
		return Slot(viewCount);
	}

	IndirectCullStore::IndirectCullStore(std::string debugName) : name(std::move(debugName)) {}

	IndirectCullStore::~IndirectCullStore() = default;

	std::uint32_t IndirectCullStore::Allocate()
	{
		std::uint32_t slot = 0;

		if (!freeSlots.empty())
		{
			std::pop_heap(freeSlots.begin(), freeSlots.end(), std::greater<>());
			slot = freeSlots.back();
			freeSlots.pop_back();
		}
		else
		{
			slot = static_cast<std::uint32_t>(live.size());
			live.push_back(false);
			dirtyFlags.push_back(false);
			slotGroups.push_back(0);
			bounds.emplace_back();
			commands.emplace_back();
		}

		live[slot] = true;
		++liveCount;
		slotGroups[slot] = 0;

		if (groupCounts.empty())
		{
			groupCounts.push_back(0);
		}

		++groupCounts[0];

		if (groupVertices.empty())
		{
			groupVertices.push_back(0);
		}
		highWater = std::max(highWater, slot + 1);
		bounds[slot] = {};
		commands[slot] = {};
		MarkDirty(slot);
		return slot;
	}

	void IndirectCullStore::Set(std::uint32_t slot, const IndirectCullItem& item)
	{
		if (!IsLive(slot))
		{
			throw std::out_of_range("IndirectCullStore::Set: the slot is not allocated");
		}

		if (item.Group >= (1u << 20))
		{
			throw std::out_of_range("IndirectCullStore::Set: the group is too large");
		}

		if (groupCounts.size() <= item.Group)
		{
			groupCounts.resize(item.Group + 1, 0);
		}

		if (groupVertices.size() <= item.Group)
		{
			groupVertices.resize(item.Group + 1, 0);
		}

		--groupCounts[slotGroups[slot]];
		groupVertices[slotGroups[slot]] -= commands[slot].VertexCount;
		++groupCounts[item.Group];
		groupVertices[item.Group] += item.Command.VertexCount;
		slotGroups[slot] = item.Group;
		// Exact in a float: face + 8 * group stays below 2^24.
		const auto code = static_cast<std::uint32_t>(item.Face) + 8u * item.Group;
		bounds[slot] = { item.Min[0], item.Min[1], item.Min[2], static_cast<float>(code), item.Max[0], item.Max[1], item.Max[2], item.PlaneW };
		commands[slot] = item.Command;
		MarkDirty(slot);
	}

	void IndirectCullStore::Free(std::uint32_t slot)
	{
		if (!IsLive(slot))
		{
			throw std::out_of_range("IndirectCullStore::Free: the slot is not allocated");
		}

		live[slot] = false;
		--liveCount;
		--groupCounts[slotGroups[slot]];
		groupVertices[slotGroups[slot]] -= commands[slot].VertexCount;
		slotGroups[slot] = 0;
		bounds[slot] = {};
		commands[slot] = {};
		MarkDirty(slot);
		freeSlots.push_back(slot);
		std::push_heap(freeSlots.begin(), freeSlots.end(), std::greater<>());

		while (highWater > 0 && !live[highWater - 1])
		{
			--highWater;
		}
	}

	void IndirectCullStore::MarkDirty(std::uint32_t slot)
	{
		if (!dirtyFlags[slot])
		{
			dirtyFlags[slot] = true;
			dirty.push_back(slot);
		}
	}

	IndirectCullItems IndirectCullStore::Import(RenderFeatureContext& context, bool shadowViews, bool facePlanes)
	{
		namespace R = Swim::Render;
		using State = Swim::Rhi::ResourceState;
		std::erase_if(retired,
			[](auto& entry)
			{
				return entry.second-- == 0;
			});

		if (!boundsBuffer || highWater > capacity)
		{
			if (!context.Device())
			{
				throw std::runtime_error("IndirectCullStore needs a device");
			}

			capacity = std::max(1024u, std::bit_ceil(std::max(highWater, 1u)));

			for (auto* buffer : { &boundsBuffer, &commandBuffer })
			{
				if (*buffer)
				{
					retired.emplace_back(std::move(*buffer), RetireFrames);
				}
			}

			Swim::Rhi::BufferDesc desc;
			desc.Usage = Swim::Rhi::BufferUsage::Storage | Swim::Rhi::BufferUsage::TransferDestination;
			desc.Size = std::uint64_t(capacity) * sizeof(bounds[0]);
			const std::string boundsName = name + " bounds";
			desc.DebugName = boundsName;
			boundsBuffer = context.Device()->CreateBuffer(desc);
			desc.Size = std::uint64_t(capacity) * CommandBytes;
			const std::string commandsName = name + " commands";
			desc.DebugName = commandsName;
			commandBuffer = context.Device()->CreateBuffer(desc);
			full = true;
		}

		// Runs of consecutive slots: one copy per run and buffer.
		struct Run
		{
			std::uint32_t First = 0;
			std::uint32_t Count = 0;
		};

		std::vector<std::uint32_t> slots;

		if (full)
		{
			slots.resize(highWater);

			for (std::uint32_t i = 0; i < highWater; ++i)
			{
				slots[i] = i;
			}
		}
		else
		{
			std::erase_if(dirty,
				[&](std::uint32_t slot)
				{
					return slot >= capacity;
				});
			slots = dirty;
			std::sort(slots.begin(), slots.end());
		}

		for (const auto slot : dirty)
		{
			dirtyFlags[slot] = false;
		}

		dirty.clear();
		full = false;

		if (slots.empty())
		{
			// Nothing changed: copy slot 0 again anyway, so every frame records the same passes.
			if (bounds.empty())
			{
				bounds.emplace_back();
				commands.emplace_back();
				live.push_back(false);
				dirtyFlags.push_back(false);
				slotGroups.push_back(0);
				freeSlots.push_back(0);
			}

			slots.push_back(0);
		}

		uploaded = static_cast<std::uint32_t>(slots.size());
		auto runs = std::make_shared<std::vector<Run>>();

		for (const auto slot : slots)
		{
			if (!runs->empty() && runs->back().First + runs->back().Count == slot)
			{
				++runs->back().Count;
			}
			else
			{
				runs->push_back({ slot, 1 });
			}
		}

		const std::uint64_t boundsBytes = std::uint64_t(slots.size()) * sizeof(bounds[0]);
		auto staged = std::make_shared<std::vector<std::byte>>(boundsBytes + std::uint64_t(slots.size()) * CommandBytes);

		for (std::size_t i = 0; i < slots.size(); ++i)
		{
			std::memcpy(staged->data() + i * sizeof(bounds[0]), &bounds[slots[i]], sizeof(bounds[0]));
			std::memcpy(staged->data() + boundsBytes + i * CommandBytes, &commands[slots[i]], CommandBytes);
		}

		auto& graph = context.Graph();
		const std::string stagingName = name + " staging";
		const auto staging = graph.CreateUpload({ staged->size(), Swim::Rhi::BufferUsage::TransferSource, 16, stagingName },
			[staged](std::span<std::byte> bytes)
			{
				std::memcpy(bytes.data(), staged->data(), staged->size());
			});
		const auto boundsResource = graph.ImportBuffer(*boundsBuffer, State::ShaderRead);
		const auto commandResource = graph.ImportBuffer(*commandBuffer, State::ShaderRead);
		graph.AddPass(
			name + " upload", Swim::Rhi::QueueType::Graphics,
			[&](R::RenderGraphBuilder& b)
			{
				b.Read(staging, State::CopySource);
				b.ReadWrite(boundsResource, State::CopyDestination);
				b.ReadWrite(commandResource, State::CopyDestination);
			},
			[staging, boundsResource, commandResource, runs, boundsBytes](R::RenderCommandContext& c)
			{
				const auto source = c.GetRange(staging);
				const auto toBounds = c.GetRange(boundsResource);
				const auto toCommands = c.GetRange(commandResource);
				constexpr std::uint64_t BoundsSize = sizeof(std::array<float, 8>);
				std::uint64_t at = 0;

				for (const auto& run : *runs)
				{
					c.Commands().CopyBuffer(*source.Buffer, *toBounds.Buffer,
						{ source.Offset + at * BoundsSize, toBounds.Offset + std::uint64_t(run.First) * BoundsSize, std::uint64_t(run.Count) * BoundsSize });
					c.Commands().CopyBuffer(*source.Buffer, *toCommands.Buffer,
						{ source.Offset + boundsBytes + at * CommandBytes, toCommands.Offset + std::uint64_t(run.First) * CommandBytes,
							std::uint64_t(run.Count) * CommandBytes });
					at += run.Count;
				}
			});
		// Not executed: those slots go out again with the next Import.
		graph.OnAbandoned(
			[this, slots]
			{
				for (const auto slot : slots)
				{
					if (slot < dirtyFlags.size())
					{
						MarkDirty(slot);
					}
				}
			});

		IndirectCullItems items;
		items.Bounds = boundsResource;
		items.Commands = commandResource;
		items.Count = highWater;
		items.ShadowViews = shadowViews;
		items.FacePlanes = facePlanes;
		items.GroupCounts = groupCounts;
		items.GroupVertices = groupVertices;
		return items;
	}

	int IndirectCuller::ShadowSlot(std::uint32_t shadowView) const
	{
		return shadowView < shadowSlots.size() ? shadowSlots[shadowView] : -1;
	}

	namespace
	{

		struct BatchEarlyConstants
		{
			std::uint32_t Count = 0;
			std::uint32_t ViewCount = 0;
			std::uint32_t Cut = 0;
			std::uint32_t Lists = 0; // Count entries per group.
			std::array<float, 3> Eye{};
			std::uint32_t GroupCount = 0;
			std::array<float, 4> Limits{}; // x: MaxDistance.
		};

		struct BatchLateConstants
		{
			std::array<float, 16> ViewProjection{};
			std::uint32_t HzbWidth = 0;
			std::uint32_t HzbHeight = 0;
			std::uint32_t HzbMipCount = 0;
			std::uint32_t NextCountSize = 0;
			std::uint32_t Count = 0;
			std::uint32_t ViewCount = 0;
			std::uint32_t Cut = 0;
			std::uint32_t Lists = 0;
			std::array<float, 3> Eye{};
			std::uint32_t GroupCount = 0;
			std::array<float, 4> Limits{}; // x: MaxDistance.
		};

		// IndirectCullBatch.slang's CullGroup.
		struct BatchGroupRow
		{
			std::uint32_t Base = 0;
			std::uint32_t Capacity = 0;
			std::uint32_t Flags = 0;
			std::uint32_t ClusterVertices = 0;
		};

		constexpr std::uint32_t GroupCamera = 1;
		constexpr std::uint32_t GroupShadows = 2;
		constexpr std::uint32_t GroupOcclusion = 4;
		constexpr std::uint32_t GroupFacePlanes = 8;
		constexpr std::uint32_t GroupIndexedQuads = 16;
		constexpr std::uint32_t GroupShadowFacePlanes = 32;
		constexpr std::uint64_t IndexedBytes = sizeof(Swim::Rhi::DrawIndexedIndirectCommand);

	} // namespace

	IndirectCullBatch::IndirectCullBatch(std::string debugName) : name(std::move(debugName)) {}

	IndirectCullBatch::~IndirectCullBatch() = default;

	bool IndirectCullBatch::LateTest(std::uint32_t group) const
	{
		const auto& desc = groups[group].Desc;
		return occlusionUsed && desc.Camera && desc.Occlusion;
	}

	void IndirectCullBatch::Early(RenderFeatureContext& context, const IndirectCullItems& items, std::span<const IndirectCullGroup> descs)
	{
		std::erase_if(retired,
			[](auto& entry)
			{
				return entry.second-- == 0;
			});
		count = items.Count;
		eye = context.View().Position;
		viewCount = 0;
		shadowSlots.clear();

		if (descs.empty())
		{
			groups.clear();
			return;
		}

		// Which groups had the late test last frame: a change invalidates their history.
		std::vector<bool> lateBefore(groups.size());

		for (std::uint32_t g = 0; g < groups.size(); ++g)
		{
			lateBefore[g] = LateTest(g);
		}

		occlusionUsed = Occlusion;
		const bool anyShadows = std::any_of(descs.begin(), descs.end(),
			[](const IndirectCullGroup& desc)
			{
				return desc.ShadowViews;
			});
		std::vector<CullView> cullViews{ FrustumOf(context.View().ViewProjection) };
		std::uint32_t lists = 1;

		if (anyShadows)
		{
			lists += static_cast<std::uint32_t>(context.ShadowViews().size());

			for (const auto& shadow : context.ShadowViews())
			{
				if (shadowSlots.size() <= shadow.Index)
				{
					shadowSlots.resize(shadow.Index + 1, -1);
				}

				if (shadow.Rendered)
				{
					shadowSlots[shadow.Index] = static_cast<int>(cullViews.size());
					cullViews.push_back(FrustumOf(shadow.ViewProjection));
				}
			}
		}

		viewCount = static_cast<std::uint32_t>(cullViews.size());
		viewCapacity = std::max({ viewCapacity, lists, viewCount });
		const std::uint32_t listsPerGroup = viewCapacity + 1; // The views and the late list.
		bool groupsChanged = groups.size() != descs.size();
		groups.resize(descs.size());
		std::vector<BatchGroupRow> rows(groups.size());
		std::uint64_t base = 0;		   // Records in arguments.
		std::uint64_t clusterBase = 0; // Records in clusters.
		std::uint64_t indexedBase = 0; // Records in indexed.

		for (std::uint32_t g = 0; g < groups.size(); ++g)
		{
			auto& group = groups[g];
			group.Desc = descs[g];
			if (group.Desc.ClusterVertices % 3 != 0)
			{
				throw std::invalid_argument("IndirectCullBatch: ClusterVertices must be a multiple of 3");
			}

			if (group.Desc.IndexedQuads && group.Desc.ClusterVertices > 0)
			{
				throw std::invalid_argument("IndirectCullBatch: a group is either clusters or indexed quads");
			}

			const bool modeChanged = group.ClusterVertices != group.Desc.ClusterVertices || group.Indexed != group.Desc.IndexedQuads;
			group.ClusterVertices = group.Desc.ClusterVertices;
			group.Indexed = group.Desc.IndexedQuads;
			group.MaxCount = items.GroupCounts.empty() ? count : (g < items.GroupCounts.size() ? std::min(items.GroupCounts[g], count) : 0u);
			std::uint64_t records = group.MaxCount;

			if (group.ClusterVertices > 0)
			{
				// Each item makes ceil(vertices / size) clusters: at most one more than its share.
				if (items.GroupVertices.empty())
				{
					throw std::invalid_argument("IndirectCullBatch: cluster groups need IndirectCullItems::GroupVertices");
				}

				const std::uint64_t vertices = g < items.GroupVertices.size() ? items.GroupVertices[g] : 0;
				records += (vertices + group.ClusterVertices - 1) / group.ClusterVertices;
			}

			if (records > std::numeric_limits<std::uint32_t>::max() / 2)
			{
				throw std::length_error("IndirectCullBatch: a list needs too many records");
			}

			if (modeChanged)
			{
				group.Capacity = 0; // Commands and clusters count differently.
			}

			group.Capacity = std::max(group.Capacity, RoundCapacity(static_cast<std::uint32_t>(records)));
			auto& next = group.ClusterVertices > 0 ? clusterBase : (group.Indexed ? indexedBase : base);
			group.Base = static_cast<std::uint32_t>(next);
			next += std::uint64_t(group.Capacity) * listsPerGroup;
			groupsChanged = groupsChanged || (g < lateBefore.size() && lateBefore[g] != LateTest(g));
			rows[g].Base = group.Base;
			rows[g].Capacity = group.Capacity;
			rows[g].ClusterVertices = group.ClusterVertices;
			rows[g].Flags = (group.Desc.Camera ? GroupCamera : 0u) | (group.Desc.ShadowViews ? GroupShadows : 0u) | (LateTest(g) ? GroupOcclusion : 0u) |
				(group.Desc.FacePlanes ? GroupFacePlanes : 0u) | (group.Indexed ? GroupIndexedQuads : 0u) |
				(group.Desc.ShadowFacePlanes ? GroupShadowFacePlanes : 0u);
		}

		if (base > std::numeric_limits<std::uint32_t>::max() || clusterBase > std::numeric_limits<std::uint32_t>::max() ||
			indexedBase > std::numeric_limits<std::uint32_t>::max())
		{
			throw std::length_error("IndirectCullBatch: the lists need more than 2^32 commands");
		}

		const std::uint32_t needed = RoundCapacity(count);
		std::optional<Swim::Render::GraphBuffer> previous;
		std::uint64_t previousBytes = 0;

		if (!history || needed > capacity)
		{
			if (!context.Device())
			{
				throw std::runtime_error("IndirectCullBatch needs a device");
			}

			capacity = std::max(needed, capacity);
			Swim::Rhi::BufferDesc desc;
			desc.Size = std::uint64_t(capacity) * sizeof(std::uint32_t);
			desc.Usage = Swim::Rhi::BufferUsage::Storage | Swim::Rhi::BufferUsage::TransferSource | Swim::Rhi::BufferUsage::TransferDestination;
			desc.DebugName = name;

			if (history)
			{
				previousBytes = history->GetDesc().Size;
				previous = context.Graph().ImportBuffer(*history, Swim::Rhi::ResourceState::ShaderRead);
				retired.emplace_back(std::move(history), RetireFrames);
			}
			else
			{
				cut = true;
			}

			history = context.Device()->CreateBuffer(desc);
		}

		const std::array<std::uint32_t, 2> size{ context.View().Width, context.View().Height };
		cut = cut || context.View().Cut || !lateRan || size != viewport || groupsChanged;
		viewport = size;
		lateRan = false;
		bounds = items.Bounds;
		commands = items.Commands;
		visibility = context.Graph().ImportBuffer(*history, Swim::Rhi::ResourceState::ShaderRead);

		if (previous)
		{
			const auto from = *previous;
			const auto to = visibility;
			context.Graph().AddPass(
				name + " history growth", Swim::Rhi::QueueType::Graphics,
				[&](Swim::Render::RenderGraphBuilder& b)
				{
					b.Read(from, Swim::Rhi::ResourceState::CopySource);
					b.ReadWrite(to, Swim::Rhi::ResourceState::CopyDestination);
				},
				[from, to, previousBytes](Swim::Render::RenderCommandContext& c)
				{
					const auto source = c.GetRange(from);
					const auto destination = c.GetRange(to);
					c.Commands().CopyBuffer(*source.Buffer, *destination.Buffer, { source.Offset, destination.Offset, previousBytes });
				});
		}

		views = context.Graph().CreateUpload(std::as_bytes(std::span(cullViews)), name + " views", Swim::Rhi::BufferUsage::Storage, 16);
		groupTable = context.Graph().CreateUpload(std::as_bytes(std::span(rows)), name + " groups", Swim::Rhi::BufferUsage::Storage, 16);
		const std::uint32_t countEntries = static_cast<std::uint32_t>(groups.size()) * listsPerGroup;
		const std::uint64_t countBytes = std::max<std::uint64_t>(std::uint64_t(countEntries) * CommandBytes, 16);
		countParity ^= 1u;
		bool zeroed = countsZeroed;
		countsZeroed = false;

		if (!countBuffers[countParity] || countBuffers[countParity]->GetDesc().Size != countBytes)
		{
			if (!context.Device())
			{
				throw std::runtime_error("IndirectCullBatch needs a device");
			}

			Swim::Rhi::BufferDesc countDesc;
			countDesc.Size = countBytes;
			countDesc.Usage = Swim::Rhi::BufferUsage::Storage | Swim::Rhi::BufferUsage::Indirect | Swim::Rhi::BufferUsage::TransferDestination;
			const std::string countName = name + " counts";
			countDesc.DebugName = countName;

			for (auto& buffer : countBuffers)
			{
				if (buffer)
				{
					retired.emplace_back(std::move(buffer), RetireFrames);
				}

				buffer = context.Device()->CreateBuffer(countDesc);
			}

			zeroed = false;
		}

		counts = context.Graph().ImportBuffer(*countBuffers[countParity], Swim::Rhi::ResourceState::ShaderRead);
		arguments = context.CreateBuffer(std::max<std::uint64_t>(base, 1) * CommandBytes, name + " arguments");
		clusters = context.CreateBuffer(std::max<std::uint64_t>(clusterBase, 1) * CommandBytes, name + " clusters");
		indexed = context.CreateBuffer(std::max<std::uint64_t>(indexedBase, 1) * IndexedBytes, name + " indexed");
		BatchEarlyConstants constants;
		constants.Count = count;
		constants.ViewCount = viewCount;
		constants.Cut = cut ? 1u : 0u;
		constants.Lists = listsPerGroup;
		constants.Eye = eye;
		constants.GroupCount = static_cast<std::uint32_t>(groups.size());
		constants.Limits[0] = std::max(MaxDistance, 0.0f);

		if (!zeroed)
		{
			context.Compute("IndirectCullBatchReset").Buffer("Groups", groupTable).WriteBuffer("Counts", counts).Constants(constants).Dispatch(countEntries * 4, 1);
		}

		if (count > 0)
		{
			context.Compute("IndirectCullBatchEarly")
				.Buffer("Bounds", bounds)
				.Buffer("Commands", commands)
				.Buffer("Views", views)
				.Buffer("Groups", groupTable)
				.Buffer("History", visibility)
				.StorageBuffer("Counts", counts)
				.WriteBuffer("Arguments", arguments)
				.WriteBuffer("Clusters", clusters)
				.WriteBuffer("Indexed", indexed)
				.Constants(constants)
				.Dispatch(count, viewCount);
		}
	}

	void IndirectCullBatch::Late(RenderFeatureContext& context, const RenderFeatureOcclusion& occlusion)
	{
		if (viewCount == 0)
		{
			return;
		}

		lateRan = true;
		const auto next = context.Graph().ImportBuffer(*countBuffers[countParity ^ 1u], Swim::Rhi::ResourceState::ShaderRead);
		countsZeroed = true;
		context.Graph().OnAbandoned(
			[this]
			{
				countsZeroed = false;
			});
		const std::uint32_t listsPerGroup = viewCapacity + 1;
		const std::uint32_t countEntries = static_cast<std::uint32_t>(groups.size()) * listsPerGroup;
		BatchLateConstants constants;
		constants.ViewProjection = occlusion.ViewProjection;
		constants.HzbWidth = occlusion.Width;
		constants.HzbHeight = occlusion.Height;
		constants.HzbMipCount = occlusionUsed ? occlusion.MipCount : 0u;
		constants.NextCountSize = countEntries;
		constants.Count = count;
		constants.ViewCount = viewCount;
		constants.Cut = cut ? 1u : 0u;
		constants.Lists = listsPerGroup;
		constants.Eye = eye;
		constants.GroupCount = static_cast<std::uint32_t>(groups.size());
		constants.Limits[0] = std::max(MaxDistance, 0.0f);
		context.Compute("IndirectCullBatchLate")
			.Buffer("Bounds", bounds)
			.Buffer("Commands", commands)
			.Buffer("Views", views)
			.Buffer("Groups", groupTable)
			.StorageBuffer("History", visibility)
			.StorageBuffer("Counts", counts)
			.StorageBuffer("Arguments", arguments)
			.StorageBuffer("Clusters", clusters)
			.StorageBuffer("Indexed", indexed)
			.Texture("Hzb", occlusion.Pyramid)
			.WriteBuffer("NextCounts", next)
			.Constants(constants)
			.Dispatch(std::max(count, countEntries), 1);
		cut = false;
	}

	void IndirectCullBatch::Declare(RenderGeometryResources& resources) const
	{
		if (viewCount == 0)
		{
			return;
		}

		resources.IndirectBuffers.push_back(arguments);
		resources.IndirectBuffers.push_back(counts);

		if (std::any_of(groups.begin(), groups.end(),
				[](const Group& group)
				{
					return group.Indexed;
				}))
		{
			resources.IndirectBuffers.push_back(indexed);
		}

		if (std::any_of(groups.begin(), groups.end(),
				[](const Group& group)
				{
					return group.ClusterVertices > 0;
				}))
		{
			resources.Buffers.push_back(clusters);
		}
	}

	IndirectCullList IndirectCullBatch::Slot(std::uint32_t group, std::uint32_t list) const
	{
		const auto& g = groups[group];
		const std::uint64_t first = std::uint64_t(g.Base) + std::uint64_t(list) * g.Capacity;
		const std::uint64_t entry = (std::uint64_t(group) * (viewCapacity + 1) + list) * CommandBytes;

		if (g.ClusterVertices > 0)
		{
			return { clusters, first * CommandBytes, counts, entry, g.Capacity, g.ClusterVertices, static_cast<std::uint32_t>(first) };
		}

		if (g.Indexed)
		{
			return { indexed, first * IndexedBytes, counts, entry + sizeof(std::uint32_t), g.MaxCount, 0, 0, true };
		}

		// The count is the entry's second word.
		return { arguments, first * CommandBytes, counts, entry + sizeof(std::uint32_t), g.MaxCount };
	}

	std::optional<IndirectCullList> IndirectCullBatch::List(const RenderFeatureDrawContext& context, std::uint32_t group) const
	{
		if (viewCount == 0 || group >= groups.size())
		{
			return std::nullopt;
		}

		if (context.Pass() != RenderGeometryPass::Shadow)
		{
			return groups[group].Desc.Camera ? std::optional(Slot(group, 0)) : std::nullopt;
		}

		const int slot = ShadowSlot(context.ShadowView());

		if (slot < 0 || !groups[group].Desc.ShadowViews)
		{
			return std::nullopt;
		}

		return Slot(group, static_cast<std::uint32_t>(slot));
	}

	std::optional<IndirectCullList> IndirectCullBatch::LateList(std::uint32_t group) const
	{
		if (viewCount == 0 || group >= groups.size() || !LateTest(group))
		{
			return std::nullopt;
		}

		return Slot(group, viewCount);
	}

	int IndirectCullBatch::ShadowSlot(std::uint32_t shadowView) const
	{
		return shadowView < shadowSlots.size() ? shadowSlots[shadowView] : -1;
	}

	QuadIndexBuffer::QuadIndexBuffer(std::uint32_t quadCount, std::array<std::uint32_t, 6> pattern, std::string debugName)
		: quadCount(std::max(quadCount, 1u)), pattern(pattern), name(std::move(debugName))
	{
		if (std::uint64_t(this->quadCount) * 4 > std::numeric_limits<std::uint32_t>::max())
		{
			throw std::length_error("QuadIndexBuffer: too many quads");
		}
	}

	QuadIndexBuffer::~QuadIndexBuffer() = default;

	Swim::Render::GraphBuffer QuadIndexBuffer::Import(RenderFeatureContext& context)
	{
		using State = Swim::Rhi::ResourceState;
		const std::uint64_t bytes = std::uint64_t(quadCount) * 6 * sizeof(std::uint32_t);

		if (!buffer)
		{
			if (!context.Device())
			{
				throw std::runtime_error("QuadIndexBuffer needs a device");
			}

			Swim::Rhi::BufferDesc desc;
			desc.Size = bytes;
			desc.Usage = Swim::Rhi::BufferUsage::Index | Swim::Rhi::BufferUsage::TransferDestination;
			desc.DebugName = name;
			buffer = context.Device()->CreateBuffer(desc);
		}

		auto& graph = context.Graph();
		imported = graph.ImportBuffer(*buffer, State::IndexBuffer);

		if (!uploaded)
		{
			const auto quads = quadCount;
			const auto corners = pattern;
			const std::string stagingName = name + " staging";
			const auto staging = graph.CreateUpload({ bytes, Swim::Rhi::BufferUsage::TransferSource, 16, stagingName },
				[quads, corners](std::span<std::byte> out)
				{
					auto* indices = reinterpret_cast<std::uint32_t*>(out.data());

					for (std::uint32_t q = 0; q < quads; ++q)
					{
						for (std::uint32_t i = 0; i < 6; ++i)
						{
							indices[q * 6 + i] = q * 4 + corners[i];
						}
					}
				});
			const auto target = imported;
			graph.AddPass(
				name + " upload", Swim::Rhi::QueueType::Graphics,
				[&](Swim::Render::RenderGraphBuilder& b)
				{
					b.Read(staging, State::CopySource);
					b.ReadWrite(target, State::CopyDestination);
				},
				[staging, target, bytes](Swim::Render::RenderCommandContext& c)
				{
					const auto source = c.GetRange(staging);
					const auto destination = c.GetRange(target);
					c.Commands().CopyBuffer(*source.Buffer, *destination.Buffer, { source.Offset, destination.Offset, bytes });
				});
			uploaded = true;
			graph.OnAbandoned(
				[this]
				{
					uploaded = false;
				});
		}

		return imported;
	}

} // namespace Engine
