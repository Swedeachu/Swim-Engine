#pragma once

#include "Engine/Systems/Renderer/RenderGraph/RenderCommandContext.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace Swim::Render
{

	// The engine geometry passes an external drawer can add draws to.
	enum class ExternalGeometryPass : std::uint8_t
	{
		DepthPrepass, // Depth only (D32Float), before the opaque shading pass.
		Opaque,		  // The seven Forward+ opaque targets + depth.
		Transparent,  // The four Forward+ transparent targets, depth tested, not written.
		Shadow,		  // One shadow-atlas tile per call (depth only).
		// Transparent targets like Transparent, drawn before the scene copy is taken: what is
		// seen through a surface that reads the copy (glass under water) is in it.
		BeforeSceneCopy,
		Count
	};

	// Which Forward+ targets a frame's opaque and transparent passes write (ForwardPlusTargets::Outputs).
	// Each set is a prefix of the opaque attachments, so a pipeline drawn in it keeps the first
	// ForwardPlusOpaqueTargetCount colour formats and drops the rest (fragment outputs with no
	// attachment are discarded). Transparent passes write every transparent target with All,
	// otherwise colour alone.
	enum class ForwardPlusOutputs : std::uint8_t
	{
		All,			// Colour, object id, velocity, normal, indirect, reflectance, specular.
		ColorAndNormal, // Colour, object id, velocity, normal.
		Color,			// Colour alone.
		// Colour alone in ForwardPlusRenderer::CompactColorFormat: the multisampled targets with
		// RenderSettings::CompactMultisampledColor (resolved into Color's RGBA16Float).
		CompactColor,
	};

	constexpr std::uint32_t ForwardPlusOpaqueTargetCount(ForwardPlusOutputs outputs)
	{
		return outputs == ForwardPlusOutputs::All ? 7u : (outputs == ForwardPlusOutputs::ColorAndNormal ? 4u : 1u);
	}

	constexpr std::uint32_t ForwardPlusTransparentTargetCount(ForwardPlusOutputs outputs)
	{
		return outputs == ForwardPlusOutputs::All ? 4u : 1u;
	}

	constexpr std::uint32_t ExternalGeometryPassBit(ExternalGeometryPass pass)
	{
		return 1u << static_cast<std::uint32_t>(pass);
	}

	// Copies of the opaque scene taken just before the transparent pass, for transparent
	// draws that look through themselves (refraction, absorption by depth, screen-space
	// reflection): Color is RGBA16Float linear HDR radiance, Depth R32Float reverse-Z (0 = sky).
	struct ExternalSceneCopy
	{
		std::optional<GraphTexture> Color;
		std::optional<GraphTexture> Depth;
	};

	// What a drawer sees inside an engine pass: rendering has begun, the viewport and
	// scissor are set (the tile for shadows), and the engine's own draws are recorded.
	// The drawer binds its pipeline and tables and draws; pipeline bindings are not
	// restored afterwards.
	struct ExternalDrawContext
	{
		RenderCommandContext& Context;
		ExternalGeometryPass Pass = ExternalGeometryPass::Opaque;
		// Opaque: the depth prepass already wrote this frame's depth, so draw with the
		// prepassed state (equal-or-nearer test, no depth writes) and the same vertices.
		bool DepthPrepassed = false;
		std::uint32_t Width = 0; // Render area (the atlas for shadows).
		std::uint32_t Height = 0;
		// The pass's sample count: pipelines drawn in it must be created with it (the depth
		// prepass and opaque passes of a multisampled frame; every other pass has one sample).
		Rhi::SampleCount Samples = Rhi::SampleCount::X1;
		// The targets bound in opaque and transparent passes (ForwardPlusTargets::Outputs):
		// pipelines drawn in them must have that many colour formats
		// (ForwardPlusRenderer::LeanPipelineDesc).
		ForwardPlusOutputs Outputs = ForwardPlusOutputs::All;
		// The engine's space-0 table for a pipeline layout whose space 0 follows
		// ForwardPlusDrawBindings (forward passes) or ShadowDepthBindings (shadows).
		std::function<Rhi::DescriptorTable&(Rhi::PipelineLayout& layout)> FrameTable;
		Rhi::DescriptorTable* Bindless = nullptr; // Space 1 (BindlessResourceTable).
		// Shadow: the row of the shadow views buffer (GpuShadowView) this tile renders.
		std::uint32_t ShadowView = 0;
		std::array<float, 16> ShadowViewProjection{};
		// Transparent: the opaque scene copy, when a drawer asked for one (SceneCopy).
		ExternalSceneCopy Scene;
		// The draw may skip while its pipeline is made on a worker (ExternalGeometryDraws::DeferPrograms).
		bool DeferPrograms = false;
	};

	// Draws added to engine passes by something outside the renderer (a render feature).
	// The listed graph resources are declared as reads in every pass named in Passes.
	struct ExternalGeometryDraws
	{
		std::uint32_t Passes = 0; // ExternalGeometryPassBit mask.
		std::vector<GraphBuffer> Buffers;		  // ShaderRead (vertex and fragment stages).
		std::vector<GraphBuffer> IndirectBuffers; // IndirectArgument (arguments and counts).
		std::vector<GraphBuffer> IndexBuffers;	  // IndexBuffer (indexed draws' index data).
		std::vector<GraphTexture> Textures;		  // ShaderRead.
		bool SceneCopy = false;					  // Transparent draws read ExternalDrawContext::Scene.
		// Shadow draws that cast the same depth until ShadowGeneration changes: a cached
		// cascade keeps them in its static layer instead of redrawing them every frame.
		bool StaticShadow = false;
		std::uint64_t ShadowGeneration = 0;
		// Not StaticShadow: the world box (min xyz, max xyz) of everything its shadow-pass draws
		// cast this frame. Cached cascades then redraw only where it was and is; without one
		// they redraw their whole tiles every time they are due.
		std::optional<std::array<float, 6>> ShadowBounds;
		bool InPortals = false; // Drawn again in each view through a portal (opaque and transparent passes).
		// Drawn again every frame (the main view): a pipeline not made yet is made on a worker
		// while the draws skip (ExternalDrawContext::DeferPrograms). Off for one-off draws
		// (captures, the static shadow layer), which wait for theirs.
		bool DeferPrograms = false;
		std::function<void(ExternalDrawContext&)> Draw;
	};

	inline bool DrawsIn(const std::vector<ExternalGeometryDraws>& draws, ExternalGeometryPass pass)
	{
		for (const auto& draw : draws)
		{
			if ((draw.Passes & ExternalGeometryPassBit(pass)) != 0)
			{
				return true;
			}
		}

		return false;
	}

} // namespace Swim::Render
