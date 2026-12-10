#pragma once
#include "Engine/Systems/Renderer/RenderGraph/RenderGraph.h"

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace Swim::Render
{

	// A contiguous range of rows copied by one CopyBuffer.
	struct GpuRecordRun
	{
		std::uint32_t FirstRow = 0;
		std::uint32_t RowCount = 0;
	};

	// Groups sorted, unique rows into maximal contiguous runs.
	std::vector<GpuRecordRun> BuildRecordRuns(std::span<const std::uint32_t> sortedRows);

	// Records one transfer pass copying `runs` of fixed-size records from a
	// snapshot (packed in run order) into `target` at row * recordSize, as
	// preserving partial copies. One staging allocation serves every run.
	// The same declarations as RecordRowRunsUpload (a small staging buffer and a transfer pass
	// that reads it and writes target) with nothing to copy. Uploaders that have no dirty rows
	// declare this, so frames with and without uploads compile to the same graph shape (an upload
	// appearing only on dirty frames would also shift every later resource's index).
	GraphPass DeclareIdleRowUpload(RenderGraph& graph, const std::string& label, GraphBuffer target);

	GraphPass RecordRowRunsUpload(RenderGraph& graph, const std::string& label, GraphBuffer target, std::uint32_t recordSize,
		std::vector<GpuRecordRun> runs, std::shared_ptr<const std::vector<std::byte>> snapshot);

} // namespace Swim::Render
