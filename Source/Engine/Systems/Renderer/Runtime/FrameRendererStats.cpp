#include "Engine/Systems/Renderer/Runtime/FrameRendererImpl.h"

#include <algorithm>

namespace Engine
{

	using namespace FrameRendererDetail;

	void FrameRenderer::GatherTimings()
	{
		auto& executor = device.GetExecutor();
		executor.Wait();

		// Timings of the frame that just completed (none before the first submission).
		std::vector<R::GraphPassTiming> timings;

		if (lastCompletion.Semaphore)
		{
			try
			{
				timings = executor.ReadTimings();
			}
			catch (const std::exception&)
			{
				timings.clear(); // The last graph failed or was never executed.
			}
		}

		// Each pass's exclusive GPU time: the step of its end timestamp (begin timestamps are
		// written before the pass's barriers and can overlap earlier work, so summing the
		// begin-to-end spans counts overlap twice). The last end is the frame's GPU time.
		std::vector<RenderStats::PassTiming> passes;
		double total = 0.0;
		double previousEnd = 0.0;
		bool haveEnds = true;
		bool anyEnds = false;

		bool sampled = false;

		for (const auto& timing : timings)
		{
			// Async compute passes run on another clock: they have a duration but no end offset
			// (RenderGraph.md), and do not decide how the graphics passes are attributed.
			haveEnds = haveEnds && (timing.EndOffsetNanoseconds.has_value() || timing.Nanoseconds.has_value());
			anyEnds = anyEnds || timing.EndOffsetNanoseconds.has_value();
			sampled = sampled || timing.Nanoseconds.has_value() || timing.EndOffsetNanoseconds.has_value();
		}

		if (!sampled && !timings.empty())
		{
			// A frame between timestamp samples (RenderSettings::GpuTimingInterval): the GPU
			// figures stay those of the last sampled frame.
			stats.Passes = static_cast<std::uint32_t>(timings.size());
			return;
		}

		for (const auto& timing : timings)
		{
			if (haveEnds && anyEnds && !timing.EndOffsetNanoseconds)
			{
				// Overlapped with the graphics passes: listed, not added to the frame's total.
				passes.push_back({ timing.Name, *timing.Nanoseconds * 1.0e-6 });
			}
			else if (haveEnds && anyEnds)
			{
				const double end = *timing.EndOffsetNanoseconds * 1.0e-6;
				const double ms = std::max(end - previousEnd, 0.0);
				previousEnd = std::max(previousEnd, end);
				passes.push_back({ timing.Name, ms });
				total = previousEnd;
			}
			else if (timing.Nanoseconds)
			{
				const double ms = *timing.Nanoseconds * 1.0e-6;
				total += ms;
				passes.push_back({ timing.Name, ms });
			}
		}

		stats.GpuSamples += passes.empty() ? 0u : 1u;
		stats.GpuPasses = passes;
		stats.GpuTimingsAvailable = !passes.empty();
		stats.GpuMilliseconds = total;
		stats.Passes = static_cast<std::uint32_t>(timings.size());
		std::sort(passes.begin(), passes.end(),
			[](const auto& a, const auto& b)
			{
				return a.Milliseconds > b.Milliseconds;
			});
		stats.TopPassCount = static_cast<std::uint32_t>(std::min(passes.size(), stats.TopPasses.size()));

		for (std::uint32_t i = 0; i < stats.TopPassCount; ++i)
		{
			stats.TopPasses[i] = passes[i];
		}
	}

	bool FrameRenderer::WriteCapture(const std::filesystem::path& path) const
	{
		if (capture.empty() || !captureWidth || !captureHeight)
		{
			return false;
		}

		if (path.has_parent_path())
		{
			std::error_code ignored;
			std::filesystem::create_directories(path.parent_path(), ignored);
		}

		std::ofstream file(path, std::ios::binary | std::ios::trunc);

		if (!file)
		{
			return false;
		}

		file << "P6\n" << captureWidth << ' ' << captureHeight << "\n255\n";
		std::vector<char> row(std::size_t(captureWidth) * 3);

		for (std::uint32_t y = 0; y < captureHeight; ++y)
		{
			for (std::uint32_t x = 0; x < captureWidth; ++x)
			{
				const std::size_t source = (std::size_t(y) * captureWidth + x) * 4;
				row[x * 3] = static_cast<char>(capture[source]);
				row[x * 3 + 1] = static_cast<char>(capture[source + 1]);
				row[x * 3 + 2] = static_cast<char>(capture[source + 2]);
			}

			file.write(row.data(), static_cast<std::streamsize>(row.size()));
		}

		return static_cast<bool>(file);
	}

	void FrameRenderer::Impl::AbortFrame(const FramePending& pending)
	{
		if (pending.Residency)
		{
			residency->AbortUploads();
		}

		if (pending.Materials)
		{
			materialTable->AbortUploads();
		}

		if (pending.Scene)
		{
			scene->AbortUploads();
		}

		if (pending.Lights)
		{
			lights->AbortUploads();
		}

		if (pending.Particles)
		{
			particles->AbortFrame();
		}

		if (pending.Skinning)
		{
			skinning->AbortFrame();
		}

		if (pending.Atlas)
		{
			atlasTextures->AbortFrame();
		}

		if (pending.Viewports)
		{
			viewports->AbortFrame();
		}

		// A live view's job keeps Committed unset: it is due again.
	}

	void FrameRenderer::Impl::CommitFrame(const FramePending& pending, const S::TimelinePoint& completion)
	{
		residency->CommitUploads(completion);
		materialTable->CommitUploads();
		scene->CommitUploads();
		lights->CommitUploads();

		if (pending.Particles)
		{
			particles->CommitFrame();
		}

		if (pending.Skinning)
		{
			skinning->CommitFrame();
		}

		if (pending.Atlas)
		{
			atlasTextures->CommitFrame();
		}

		if (pending.Viewports)
		{
			viewports->CommitFrame();
		}

		if (pending.LiveView)
		{
			liveViews->GetJob()->Committed = true;
		}

		viewports->RetireAfter(completion);
	}

	void FrameRenderer::Impl::FillFrameStats(RenderStats& stats, std::uint32_t width, std::uint32_t height)
	{
		const auto sceneStats = scene->GetStats();
		const auto lightStats = lights->GetStats();
		stats.Frame = frameIndex;
		stats.Width = width;
		stats.Height = height;
		stats.RenderObjects = sceneStats.LiveObjects;
		stats.Materials = frameMaterials;
		stats.DirectionalLights = lightStats.DirectionalLights;
		stats.LocalLights = lightStats.LocalLights;
		stats.SkinnedInstances = skinning->GetStats().Instances;
		stats.ResidentMeshes = residentMeshes;
		const auto heap = geometry->GetStats();
		stats.GeometryVertexBytes = heap.Vertex.AllocatedBytes;
		stats.GeometryIndexBytes = heap.Index.AllocatedBytes;
		{
			std::scoped_lock lock(geometryMutex);
			stats.PendingFeaturePipelines = static_cast<std::uint32_t>(pendingPipelines.size());
		}
		stats.ResidentTextures = residentTextures;
		stats.PendingAssets = (frameRequestedMeshes - std::min(stats.ResidentMeshes, frameRequestedMeshes)) +
			(frameRequestedTextures - std::min(stats.ResidentTextures, frameRequestedTextures));
	}

	void FrameRenderer::Impl::ExtractLibraries()
	{
		framePageSlots = meshes->CollectPageSlots();
		frameMaterials = materials->GetCount();
		frameRequestedMeshes = meshes->GetRequestedMeshCount();
		frameRequestedTextures = meshes->GetRequestedTextureCount();

		const std::array<std::uint32_t, 2> requests{ frameRequestedMeshes, frameRequestedTextures };
		const bool settled = requests == countedRequests && residentMeshes >= frameRequestedMeshes && residentTextures >= frameRequestedTextures;

		if (libraryExtractions++ % (settled ? 1024 : 32) == 0)
		{
			countedRequests = requests;
			residentMeshes = meshes->GetResidentMeshCount();
			residentTextures = meshes->GetResidentTextureCount();
		}
	}

} // namespace Engine
