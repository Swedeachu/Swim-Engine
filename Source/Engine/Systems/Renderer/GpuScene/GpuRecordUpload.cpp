#include "Engine/Systems/Renderer/GpuScene/GpuRecordUpload.h"
#include "Engine/Systems/Renderer/GpuScene/GpuRetainedBuffer.h"
#include "Engine/Systems/Renderer/RenderGraph/RenderCommandContext.h"

#include <algorithm>
#include <cstring>

namespace Swim::Render
{

	std::vector<GpuRecordRun> BuildRecordRuns(std::span<const std::uint32_t> sortedRows)
	{
		std::vector<GpuRecordRun> runs;

		for (auto row : sortedRows)
		{
			if (runs.empty() || runs.back().FirstRow + runs.back().RowCount != row)
			{
				runs.push_back({ row, 0 });
			}

			++runs.back().RowCount;
		}

		return runs;
	}

	GraphPass RecordRowRunsUpload(RenderGraph& graph, const std::string& label, GraphBuffer target, std::uint32_t recordSize,
		std::vector<GpuRecordRun> runs, std::shared_ptr<const std::vector<std::byte>> snapshot)
	{
		using S = Rhi::ResourceState;
		const auto staging = graph.CreateUpload({ snapshot->size(), Rhi::BufferUsage::TransferSource, 16, label + " staging" },
			[snapshot](std::span<std::byte> bytes)
			{
				std::memcpy(bytes.data(), snapshot->data(), snapshot->size());
			});
		return graph.AddPass(
			label, Rhi::QueueType::Transfer,
			[&](RenderGraphBuilder& b)
			{
				b.Read(staging, S::CopySource);
				b.ReadWrite(target, S::CopyDestination);
			},
			[staging, target, recordSize, runs = std::move(runs)](RenderCommandContext& c)
			{
				const auto source = c.GetRange(staging);
				const auto destination = c.GetRange(target);
				std::uint64_t packed = 0;

				for (const auto& run : runs)
				{
					const std::uint64_t bytes = std::uint64_t(run.RowCount) * recordSize;
					c.Commands().CopyBuffer(*source.Buffer, *destination.Buffer,
						{ source.Offset + packed, destination.Offset + std::uint64_t(run.FirstRow) * recordSize, bytes });
					packed += bytes;
				}

			});
	}

	GraphPass DeclareIdleRowUpload(RenderGraph& graph, const std::string& label, GraphBuffer target)
	{
		using S = Rhi::ResourceState;
		const auto staging = graph.CreateUpload({ 16, Rhi::BufferUsage::TransferSource, 16, label + " staging" },
			[](std::span<std::byte> bytes)
			{
				std::memset(bytes.data(), 0, bytes.size());
			});
		return graph.AddPass(
			label, Rhi::QueueType::Transfer,
			[&](RenderGraphBuilder& b)
			{
				b.Read(staging, S::CopySource);
				b.ReadWrite(target, S::CopyDestination);
			},
			[](RenderCommandContext&)
			{
			});
	}

	GraphBuffer GpuRetainedBuffer::Import(RenderGraph& graph, std::span<const std::byte> bytes)
	{
		using S = Rhi::ResourceState;
		const std::uint64_t size = std::max<std::uint64_t>((bytes.size() + 15) & ~std::uint64_t(15), 16);
		const bool same = buffer && valid && contents.size() == bytes.size() && std::memcmp(contents.data(), bytes.data(), bytes.size()) == 0;

		if (++imports > retiredFrames)
		{
			while (!retired.empty() && retired.front().first + retiredFrames < imports)
			{
				retired.pop_front();
			}
		}

		if (!buffer || capacity < size)
		{
			if (buffer)
			{
				retired.emplace_back(imports, std::move(buffer));
			}

			capacity = std::max(size, capacity * 2);
			buffer = device.CreateBuffer({ capacity, usage | Rhi::BufferUsage::TransferDestination, Rhi::MemoryPreference::DeviceLocal, name });

			if (!buffer)
			{
				throw std::runtime_error(name + " buffer could not be created");
			}

			valid = false;
		}

		const auto imported = graph.ImportBuffer(*buffer, S::ShaderRead);

		// Unchanged: no pass. Data that never changes adds nothing to the frame; data that changes
		// every frame adds its copy every frame, so the graph's shape changes only when data
		// starts or stops changing.
		if (same)
		{
			return imported;
		}

		const std::uint64_t copied = size;
		auto snapshot = std::make_shared<std::vector<std::byte>>(size);
		std::memcpy(snapshot->data(), bytes.data(), bytes.size());
		contents.assign(bytes.begin(), bytes.end());
		valid = true;

		const auto staging = graph.CreateUpload({ snapshot->size(), Rhi::BufferUsage::TransferSource, 16, name + " staging" },
			[snapshot](std::span<std::byte> out)
			{
				std::memcpy(out.data(), snapshot->data(), snapshot->size());
			});
		graph.AddPass(
			name + " upload", Rhi::QueueType::Graphics,
			[&](RenderGraphBuilder& b)
			{
				b.Read(staging, S::CopySource);
				b.Write(imported, S::CopyDestination);
			},
			[staging, imported, copied](RenderCommandContext& c)
			{
				const auto source = c.GetRange(staging);
				const auto target = c.GetRange(imported);
				c.Commands().CopyBuffer(*source.Buffer, *target.Buffer, { source.Offset, target.Offset, copied });
			});
		graph.Export(imported, S::ShaderRead);
		graph.OnAbandoned(
			[this]
			{
				valid = false;
			});

		return imported;
	}

} // namespace Swim::Render
