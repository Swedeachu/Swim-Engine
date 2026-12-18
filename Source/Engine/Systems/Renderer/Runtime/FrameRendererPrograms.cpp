#include "Engine/Systems/Renderer/Runtime/FrameRendererImpl.h"
#include "Engine/Systems/Renderer/Runtime/PipelineCheck.h"

#include <chrono>
#include <cstdlib>
#include <future>
#include <string_view>

namespace Engine
{

	using namespace FrameRendererDetail;

	void FrameRenderer::Impl::CollectPrograms()
	{
		std::erase_if(retiredPrograms,
			[](const RetiredPrograms& retired)
			{
				return !retired.After.Semaphore || retired.After.Semaphore->GetCompletedValue() >= retired.After.Value;
			});
	}

	RenderFeatureGeometryPipeline FrameRenderer::Impl::GetGeometryPipeline(std::string_view name, RenderGeometryPass pass, bool prepassed,
		const RenderGeometryState& state, S::SampleCount samples, R::ForwardPlusOutputs outputs, bool defer)
	{
		const bool shadow = pass == RenderGeometryPass::Shadow;
		std::scoped_lock lock(geometryMutex);
		auto& program = geometryPrograms[{ std::string(name), shadow }];

		if (!program)
		{
			const auto& spaces = shadow ? geometryShadowSpaces : geometryForwardSpaces;
			program = std::make_unique<RuntimeGraphicsProgram>(shaders.LoadGraphics(name, spaces));
		}

		prepassed = prepassed && pass == RenderGeometryPass::Opaque;
		// Shadow tiles always have one sample; alpha to coverage only where depth and coverage are drawn.
		const auto sampleCount = shadow ? S::SampleCount::X1 : samples;
		const bool coverage = sampleCount != S::SampleCount::X1 && state.AlphaToCoverage &&
			(pass == RenderGeometryPass::DepthPrepass || pass == RenderGeometryPass::Opaque);
		// Shadow tiles keep their own bias (the shadow programs' normal offset); non-finite biases are none.
		const auto bias = [&](float value)
		{
			return !shadow && std::isfinite(value) ? std::clamp(value, -1.0e6f, 1.0e6f) : 0.0f;
		};
		const float depthBias = bias(state.DepthBias);
		const float slopeBias = bias(state.SlopeDepthBias);
		// Only the colour passes have output sets; depth and shadow passes share one pipeline.
		const bool colorPass = pass == RenderGeometryPass::Opaque || pass == RenderGeometryPass::Transparent ||
			pass == RenderGeometryPass::BeforeSceneCopy;
		const auto outputSet = colorPass ? outputs : R::ForwardPlusOutputs::All;
		const decltype(geometryPipelines)::key_type key{ std::string(name), static_cast<std::uint32_t>(pass), prepassed,
			static_cast<std::uint32_t>(state.Cull), static_cast<std::uint32_t>(sampleCount), coverage, depthBias, slopeBias,
			static_cast<std::uint32_t>(outputSet) };
		auto& pipeline = geometryPipelines[key];

		// Keep what the workers finished for this program (rethrowing a failure to its draw, as
		// making it here would).
		for (auto it = pendingPipelines.begin(); it != pendingPipelines.end();)
		{
			const bool needed = it->first == key && !defer;

			if (std::get<0>(it->first) != name || (!needed && it->second.wait_for(std::chrono::seconds(0)) != std::future_status::ready))
			{
				++it;
				continue;
			}

			const auto program = std::get<0>(it->first);
			auto future = std::move(it->second);
			auto made = it->first;
			it = pendingPipelines.erase(it);

			if (--pendingPipelineCounts[program] == 0)
			{
				pendingPipelineCounts.erase(program);
			}

			geometryPipelines[made] = future.get();
		}

		if (!pipeline && defer && !pendingPipelines.contains(key))
		{
			// Launched once per key: draws keep asking every frame until it lands, and each
			// request must not start (and count) another build.
			// Made on a worker: the draw skips until it is there (RenderSettings::DeferFeaturePipelines).
			const auto* source = program.get();
			pendingPipelines.emplace(key,
				std::async(std::launch::async,
					[this, source, key]
					{
						return CreateGeometryPipeline(std::get<0>(key), *source, static_cast<RenderGeometryPass>(std::get<1>(key)),
							std::get<2>(key), static_cast<S::CullMode>(std::get<3>(key)), static_cast<S::SampleCount>(std::get<4>(key)),
							std::get<5>(key), std::get<6>(key), std::get<7>(key), static_cast<R::ForwardPlusOutputs>(std::get<8>(key)));
					}));
			++pendingPipelineCounts[std::string(name)];
		}
		else if (!pipeline && !defer)
		{
			pipeline =
				CreateGeometryPipeline(name, *program, pass, prepassed, state.Cull, sampleCount, coverage, depthBias, slopeBias, outputSet);
		}

		// A program with pipelines still being made skips all its deferred draws, so its depth
		// prepass and opaque draws appear in the same frame.
		if (defer && pendingPipelineCounts.contains(std::string(name)))
		{
			return { nullptr, program.get() };
		}

		return { pipeline.get(), program.get() };
	}

	void FrameRenderer::Impl::FinishPendingPipelines()
	{
		std::scoped_lock lock(geometryMutex);

		for (auto& [key, future] : pendingPipelines)
		{
			try
			{
				geometryPipelines[key] = future.get();
			}
			catch (const std::exception&)
			{
				// The draw that needs it makes it again (and reports the failure) next time.
			}
		}

		pendingPipelines.clear();
		pendingPipelineCounts.clear();
	}

	void FrameRenderer::Impl::DeferredDraws(std::vector<R::ExternalGeometryDraws>& draws, const RenderSettings& settings) const
	{
		// SWIM_DEFER_PIPELINES=off waits for every pipeline (diagnostics: compare the two).
		const char* value = std::getenv("SWIM_DEFER_PIPELINES");
		const bool allowed = !value || std::string_view(value) != "off";

		for (auto& entry : draws)
		{
			entry.DeferPrograms = settings.DeferFeaturePipelines && allowed;
		}
	}

	std::unique_ptr<S::GraphicsPipeline> FrameRenderer::Impl::CreateGeometryPipeline(std::string_view name,
		const RuntimeGraphicsProgram& program, RenderGeometryPass pass, bool prepassed, S::CullMode cull, S::SampleCount samples,
		bool alphaToCoverage, float depthBias, float slopeBias, R::ForwardPlusOutputs outputs)
	{
		auto& p = *program.Program;
		auto& l = *program.Layout;
		S::GraphicsPipelineDesc desc;

		switch (pass)
		{
		case RenderGeometryPass::DepthPrepass:
			desc = R::ForwardPlusRenderer::DepthPrepassPipelineDesc(p, l);
			break;
		case RenderGeometryPass::Opaque:
			desc = prepassed ? R::ForwardPlusRenderer::PrepassedPipelineDesc(p, l)
							 : R::ForwardPlusRenderer::PipelineDesc(R::ForwardPlusBin::Opaque, p, l);
			break;
		case RenderGeometryPass::Transparent:
			desc = R::ForwardPlusRenderer::PipelineDesc(R::ForwardPlusBin::Transparent, p, l);
			break;
		case RenderGeometryPass::BeforeSceneCopy:
			// Blended like transparent, but writing depth: the copy's depth stops at this
			// geometry, so a surface in front measures what lies between (water) up to it.
			desc = R::ForwardPlusRenderer::PipelineDesc(R::ForwardPlusBin::Transparent, p, l);
			desc.DepthStencil.DepthWrite = true;
			break;
		default:
			desc = R::ShadowRenderer::PipelineDesc(p, l);
			break;
		}

		if (outputs == R::ForwardPlusOutputs::CompactColor && pass == RenderGeometryPass::Opaque)
		{
			desc = R::ForwardPlusRenderer::CompactPipelineDesc(desc);
		}
		else if (outputs != R::ForwardPlusOutputs::All)
		{
			desc = R::ForwardPlusRenderer::LeanPipelineDesc(desc,
				pass == RenderGeometryPass::Opaque ? R::ForwardPlusOpaqueTargetCount(outputs) : R::ForwardPlusTransparentTargetCount(outputs));
		}

		desc.Raster.Cull = cull;
		desc.Samples = samples;
		desc.AlphaToCoverage = alphaToCoverage;
		desc.Raster.DepthBiasConstant = depthBias;
		desc.Raster.DepthBiasSlope = slopeBias;
		const std::string label = "Feature " + std::string(name);
		desc.DebugName = label;
		auto pipeline = device.CreateGraphicsPipeline(desc);

		if (!pipeline)
		{
			throw std::runtime_error("FrameRenderer: cannot create the pipeline of feature program " + std::string(name));
		}

		return pipeline;
	}

	// Before recording a frame; after is the last submission (the old programs' last use).
	void FrameRenderer::Impl::ApplyPrograms(S::TimelinePoint after)
	{
		if (!pendingPrograms.empty())
		{
			FinishPendingPipelines(); // The workers read the programs about to be replaced.
		}

		auto pending = std::move(pendingPrograms);
		pendingPrograms.clear();

		for (auto& item : pending)
		{
			const std::string name = item.Desc.Name;
			std::string error;
			const bool compute = featurePrograms.contains(name) && featurePrograms.at(name);
			bool graphics = false;

			for (const auto& [key, program] : geometryPrograms)
			{
				graphics = graphics || (key.first == name && program);
			}

			if (!compute && !graphics && shaders.IsLoaded(name))
			{
				error = "it is used by an engine pass; the change applies after a restart";
			}
			else
			{
				const auto previous = shaders.Find(name);

				try
				{
					shaders.Replace(item.Desc);
					std::unique_ptr<RuntimeComputeProgram> freshCompute;
					std::map<bool, std::unique_ptr<RuntimeGraphicsProgram>> freshGraphics;
					decltype(geometryPipelines) freshPipelines;

					if (compute)
					{
						freshCompute = std::make_unique<RuntimeComputeProgram>(shaders.LoadCompute(name));
					}

					for (const auto& [key, program] : geometryPrograms)
					{
						if (key.first == name && program)
						{
							const auto& spaces = key.second ? geometryShadowSpaces : geometryForwardSpaces;
							freshGraphics[key.second] = std::make_unique<RuntimeGraphicsProgram>(shaders.LoadGraphics(name, spaces));
						}
					}

					for (const auto& [key, pipeline] : geometryPipelines)
					{
						const auto pass = static_cast<RenderGeometryPass>(std::get<1>(key));
						const auto program = freshGraphics.find(pass == RenderGeometryPass::Shadow);

						if (std::get<0>(key) == name && pipeline && program != freshGraphics.end())
						{
							freshPipelines[key] = CreateGeometryPipeline(name, *program->second, pass, std::get<2>(key),
								static_cast<S::CullMode>(std::get<3>(key)), static_cast<S::SampleCount>(std::get<4>(key)), std::get<5>(key),
								std::get<6>(key), std::get<7>(key), static_cast<R::ForwardPlusOutputs>(std::get<8>(key)));
						}
					}

					RetiredPrograms retired;
					retired.After = after;

					if (freshCompute)
					{
						retired.Compute.push_back(std::exchange(featurePrograms[name], std::move(freshCompute)));
					}

					for (auto& [shadow, program] : freshGraphics)
					{
						retired.Graphics.push_back(std::exchange(geometryPrograms[{ name, shadow }], std::move(program)));
					}

					for (auto& [key, pipeline] : freshPipelines)
					{
						retired.Pipelines.push_back(std::exchange(geometryPipelines[key], std::move(pipeline)));
					}

					retiredPrograms.push_back(std::move(retired));

					environmentValid = false;
				}
				catch (const std::exception& failure)
				{
					error = failure.what();

					if (previous)
					{
						shaders.Replace(*previous);
					}
				}
			}

			if (item.Done)
			{
				item.Done(error);
			}
		}
	}

	RuntimeGraphicsProgram FrameRenderer::Impl::LoadDrawProgram(std::string_view name, const S::DescriptorSchemaDesc* bindlessSpace)
	{
		if (bindlessSpace)
		{
			return shaders.LoadGraphics(name, { bindlessSpace, 1 });
		}

		return shaders.LoadGraphics(name);
	}

	void FrameRenderer::ReplaceProgram(RuntimeShaderDesc desc, std::function<void(std::string_view error)> done)
	{
		PipelineCheck::Check("FrameRenderer::ReplaceProgram");
		impl->pendingPrograms.push_back({ std::move(desc), std::move(done) });
	}

	void FrameRenderer::SetConstantsOverride(
		std::function<void(std::string_view, const RuntimeComputeProgram&, std::span<std::byte>)> callback)
	{
		PipelineCheck::Check("FrameRenderer::SetConstantsOverride");
		impl->overrideConstants = std::move(callback);
	}

} // namespace Engine
