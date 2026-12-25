#include "Engine/Systems/Renderer/ForwardPlus/ForwardPlusRenderer.h"
#include "Engine/Systems/Renderer/Environment/EnvironmentBindings.h"
#include "Engine/Systems/Renderer/Shadows/ShadowRecords.h"
#include "Engine/Systems/Renderer/RenderGraph/RenderCommandContext.h"
#include "Engine/Systems/Renderer/RenderGraph/RenderGraphTransfers.h"
#include "Engine/Systems/Renderer/Visibility/DepthConvention.h"
#include "Engine/Systems/Renderer/Visibility/GpuVisibility.h"

#include <algorithm>
#include <stdexcept>

namespace Swim::Render
{

	namespace
	{

		using S = Rhi::ResourceState;

		constexpr std::array<Rhi::Format, 7> OpaqueFormats{ ForwardPlusRenderer::ColorFormat, ForwardPlusRenderer::ObjectIdFormat,
			ForwardPlusRenderer::VelocityFormat, ForwardPlusRenderer::NormalFormat, ForwardPlusRenderer::IndirectFormat,
			ForwardPlusRenderer::ReflectanceFormat, ForwardPlusRenderer::SpecularFormat };
		constexpr std::array<Rhi::Format, 4> TransparentFormats{ ForwardPlusRenderer::ColorFormat, ForwardPlusRenderer::IndirectFormat,
			ForwardPlusRenderer::ReflectanceFormat, ForwardPlusRenderer::SpecularFormat };
		constexpr std::array<Rhi::BlendAttachmentState, 7> OpaqueBlends{};
		constexpr std::array<Rhi::Format, 1> CompactFormats{ ForwardPlusRenderer::CompactColorFormat };
		constexpr std::array<Rhi::Format, 8> DeferredFormats{ ForwardPlusRenderer::ColorFormat, ForwardPlusRenderer::ObjectIdFormat,
			ForwardPlusRenderer::VelocityFormat, ForwardPlusRenderer::NormalFormat, ForwardPlusRenderer::IndirectFormat,
			ForwardPlusRenderer::ReflectanceFormat, ForwardPlusRenderer::SpecularFormat, ForwardPlusRenderer::MaterialFormat };
		constexpr std::array<Rhi::BlendAttachmentState, 8> DeferredBlends{};
		// Premultiplied over for color. The indirect, reflectance and specular targets
		// receive (0, 0, 0, alpha), so the same state scales them by the layer's transmittance.
		constexpr Rhi::BlendAttachmentState PremultipliedOver{ true, Rhi::BlendFactor::One, Rhi::BlendFactor::OneMinusSourceAlpha,
			Rhi::BlendOp::Add, Rhi::BlendFactor::One, Rhi::BlendFactor::OneMinusSourceAlpha, Rhi::BlendOp::Add, Rhi::ColorWriteMask::All };
		constexpr std::array<Rhi::BlendAttachmentState, 4> TransparentBlends{ PremultipliedOver, PremultipliedOver, PremultipliedOver,
			PremultipliedOver };

		constexpr std::uint64_t CommandBytes = sizeof(Rhi::DrawIndexedIndirectCommand);

		bool HasUsage(Rhi::TextureUsage usage, Rhi::TextureUsage required)
		{
			return (static_cast<std::uint32_t>(usage) & static_cast<std::uint32_t>(required)) != 0;
		}

		Rhi::DescriptorWrite BufferWrite(RenderCommandContext& c, std::uint32_t binding, GraphBuffer buffer)
		{
			const auto range = c.GetRange(buffer);
			Rhi::DescriptorWrite write{};
			write.Binding = binding;
			write.BufferResource = range.Buffer;
			write.BufferOffset = range.Offset;
			write.BufferRange = range.Size;
			return write;
		}

		Rhi::BufferDesc StorageBuffer(std::uint64_t size, Rhi::BufferUsage extra, const std::string& name)
		{
			Rhi::BufferDesc buffer;
			buffer.Size = size;
			buffer.Usage = Rhi::BufferUsage::Storage | Rhi::BufferUsage::TransferSource | extra;
			buffer.DebugName = name;
			return buffer;
		}

		std::uint32_t NextPowerOfTwo(std::uint32_t value)
		{
			std::uint32_t result = 1;

			while (result < value)
			{
				result <<= 1;
			}

			return result;
		}

		// The graph handles every draw pass binds in space 0 (the vertex page varies per slot).
		struct DrawInputs
		{
			GraphBuffer Instances;
			GraphBuffer Transforms;
			GraphBuffer DrawRecords;
			GraphBuffer View;
			GraphBuffer Materials;
			GraphBuffer Lights;
			GraphBuffer LightHeader;
			GraphBuffer Grid;
			GraphBuffer Records;
			GraphBuffer Indices;
			GraphBuffer Irradiance;
			GraphTexture Prefiltered;
			GraphTexture BrdfLut;
			std::uint32_t PrefilteredMipCount = 1;
			GraphTexture ShadowAtlas;
			bool ShadowAtlasIsDepth = false; // D32 (depth aspect) or the R32Float stand-in.
			GraphBuffer ShadowRecords;
			GraphBuffer ShadowViews;
			std::vector<GraphBuffer> VertexPages; // Per slot.
			std::vector<GraphBuffer> IndexPages;  // Per slot.
			std::vector<GraphTexture> BindlessTextures; // ForwardPlusFrame::BindlessTextures.
		};

		// One set of opaque draws: the Single/early phase, and with two-phase occlusion the late one.
		struct OpaqueSet
		{
			GraphBuffer Commands;
			GraphBuffer Counts;
			GraphBuffer DrawRecords;
		};

		DrawInputs WithDrawRecords(const DrawInputs& inputs, GraphBuffer drawRecords)
		{
			DrawInputs copy = inputs;
			copy.DrawRecords = drawRecords;
			return copy;
		}

		void DeclareDrawReads(RenderGraphBuilder& b, const DrawInputs& inputs)
		{
			for (const auto buffer :
				{ inputs.Instances, inputs.Transforms, inputs.DrawRecords, inputs.View, inputs.Materials, inputs.Lights, inputs.LightHeader,
					inputs.Grid, inputs.Records, inputs.Indices, inputs.Irradiance, inputs.ShadowRecords, inputs.ShadowViews })
			{
				b.Read(buffer, S::ShaderRead);
			}

			b.Read(inputs.Prefiltered, S::ShaderRead);
			b.Read(inputs.BrdfLut, S::ShaderRead);
			b.Read(inputs.ShadowAtlas, S::ShaderRead);

			for (const auto texture : inputs.BindlessTextures)
			{
				b.Read(texture, S::ShaderRead);
			}

			std::vector<GraphBuffer> declared;
			const auto once = [&](GraphBuffer page, S state)
			{
				if (std::find(declared.begin(), declared.end(), page) == declared.end())
				{
					declared.push_back(page);
					b.Read(page, state);
				}
			};

			for (const auto page : inputs.VertexPages)
			{
				once(page, S::ShaderRead);
			}

			for (const auto page : inputs.IndexPages)
			{
				once(page, S::IndexBuffer);
			}
		}

		// Space-0 tables of one program, one per page slot.
		std::vector<Rhi::DescriptorTable*> CreateDrawTables(
			RenderCommandContext& c, const DrawInputs& inputs, Rhi::PipelineLayout& layout, Rhi::Sampler& sampler, const std::string& label)
		{
			using B = ForwardPlusDrawBindings;
			Rhi::TextureViewDesc cubeView;
			cubeView.Dimension = Rhi::TextureViewDimension::TextureCube;
			cubeView.PixelFormat = Rhi::Format::RGBA16Float;
			cubeView.MipLevelCount = inputs.PrefilteredMipCount;
			cubeView.ArrayLayerCount = 6;
			Rhi::TextureViewDesc lutView;
			lutView.PixelFormat = Rhi::Format::RGBA16Float;
			auto& prefiltered = c.CreateView(inputs.Prefiltered, cubeView);
			auto& lut = c.CreateView(inputs.BrdfLut, lutView);
			Rhi::TextureViewDesc shadowView;
			shadowView.PixelFormat = inputs.ShadowAtlasIsDepth ? Rhi::Format::D32Float : Rhi::Format::R32Float;
			shadowView.Aspect = inputs.ShadowAtlasIsDepth ? Rhi::TextureAspect::Depth : Rhi::TextureAspect::Automatic;
			auto& shadowAtlas = c.CreateView(inputs.ShadowAtlas, shadowView);
			std::vector<Rhi::DescriptorTable*> tables;

			for (std::size_t slot = 0; slot < inputs.VertexPages.size(); ++slot)
			{
				auto table = c.CreateDescriptorTable({ &layout, 0, 0, label });

				if (!table)
				{
					throw std::runtime_error(label + " descriptor table could not be created");
				}

				std::array<Rhi::DescriptorWrite, B::Count> writes{ BufferWrite(c, B::Instances, inputs.Instances),
					BufferWrite(c, B::Transforms, inputs.Transforms), BufferWrite(c, B::DrawRecords, inputs.DrawRecords),
					BufferWrite(c, B::Vertices, inputs.VertexPages[slot]), BufferWrite(c, B::View, inputs.View),
					BufferWrite(c, B::Materials, inputs.Materials), BufferWrite(c, B::Lights, inputs.Lights),
					BufferWrite(c, B::LightHeader, inputs.LightHeader), BufferWrite(c, B::ClusterGrid, inputs.Grid),
					BufferWrite(c, B::ClusterRecords, inputs.Records), BufferWrite(c, B::ClusterIndices, inputs.Indices),
					BufferWrite(c, B::EnvironmentIrradiance, inputs.Irradiance) };
				writes[B::ShadowRecords] = BufferWrite(c, B::ShadowRecords, inputs.ShadowRecords);
				writes[B::ShadowViews] = BufferWrite(c, B::ShadowViews, inputs.ShadowViews);
				writes[B::ShadowAtlas].Binding = B::ShadowAtlas;
				writes[B::ShadowAtlas].TextureResource = &shadowAtlas;
				writes[B::EnvironmentPrefiltered].Binding = B::EnvironmentPrefiltered;
				writes[B::EnvironmentPrefiltered].TextureResource = &prefiltered;
				writes[B::EnvironmentBrdfLut].Binding = B::EnvironmentBrdfLut;
				writes[B::EnvironmentBrdfLut].TextureResource = &lut;
				writes[B::EnvironmentSampler].Binding = B::EnvironmentSampler;
				writes[B::EnvironmentSampler].SamplerResource = &sampler;
				table->WriteIfChanged(writes);
				tables.push_back(&static_cast<Rhi::DescriptorTable&>(c.Retain(std::move(table))));
			}

			return tables;
		}

		void DeclareExternal(RenderGraphBuilder& b, const std::vector<ExternalGeometryDraws>& external, ExternalGeometryPass pass)
		{
			for (const auto& draws : external)
			{
				if ((draws.Passes & ExternalGeometryPassBit(pass)) == 0)
				{
					continue;
				}

				for (const auto buffer : draws.Buffers)
				{
					b.Read(buffer, S::ShaderRead);
				}

				for (const auto buffer : draws.IndirectBuffers)
				{
					b.Read(buffer, S::IndirectArgument);
				}

				for (const auto buffer : draws.IndexBuffers)
				{
					b.Read(buffer, S::IndexBuffer);
				}

				for (const auto texture : draws.Textures)
				{
					b.Read(texture, S::ShaderRead);
				}
			}
		}

		void RunExternal(RenderCommandContext& c, const std::vector<ExternalGeometryDraws>& external, ExternalGeometryPass pass,
			bool prepassed, const DrawInputs& inputs, Rhi::Sampler& sampler, Rhi::DescriptorTable* bindless, std::uint32_t width,
			std::uint32_t height, Rhi::SampleCount samples, ForwardPlusOutputs outputs, const std::string& label, const ExternalSceneCopy& scene = {})
		{
			if (!DrawsIn(external, pass))
			{
				return;
			}

			DrawInputs first = inputs;
			first.VertexPages.resize(std::min<std::size_t>(first.VertexPages.size(), 1));
			ExternalDrawContext context{ c };
			context.Pass = pass;
			context.DepthPrepassed = prepassed;
			context.Width = width;
			context.Height = height;
			context.Samples = samples;
			context.Outputs = outputs;
			context.Bindless = bindless;
			context.Scene = scene;
			// One frame table per program layout for every feature drawing in the pass.
			std::vector<std::pair<Rhi::PipelineLayout*, Rhi::DescriptorTable*>> made;
			context.FrameTable = [&](Rhi::PipelineLayout& layout) -> Rhi::DescriptorTable&
			{
				for (const auto& [cached, table] : made)
				{
					if (cached == &layout)
					{
						return *table;
					}
				}

				const auto tables = CreateDrawTables(c, first, layout, sampler, label + " external");

				if (tables.empty())
				{
					throw std::runtime_error(label + ": external draws need at least one page slot");
				}

				made.emplace_back(&layout, tables.front());
				return *tables.front();
			};

			for (const auto& draws : external)
			{
				if ((draws.Passes & ExternalGeometryPassBit(pass)) != 0 && draws.Draw)
				{
					context.DeferPrograms = draws.DeferPrograms;
					draws.Draw(context);
				}
			}
		}

		void ValidateTarget(const RenderGraph& graph, GraphTexture target, Rhi::Format format, Rhi::TextureUsage usage, std::uint32_t width,
			std::uint32_t height, const std::string& what, Rhi::SampleCount samples)
		{
			const auto& desc = graph.GetDesc(target);

			if (desc.Dimension != Rhi::TextureDimension::Texture2D || desc.PixelFormat != format || desc.Samples != samples ||
				desc.Extent.Width != width || desc.Extent.Height != height || desc.ArrayLayers != 1 || !HasUsage(desc.Usage, usage))
			{
				throw std::invalid_argument(what + " must be a viewport-sized 2D attachment of the documented format and sample count");
			}
		}

	} // namespace

	Rhi::GraphicsPipelineDesc ForwardPlusRenderer::PipelineDesc(
		ForwardPlusBin bin, Rhi::ShaderProgram& program, Rhi::PipelineLayout& layout)
	{
		Rhi::GraphicsPipelineDesc pipeline{};
		pipeline.Program = &program;
		pipeline.Layout = &layout;
		pipeline.DepthStencilFormat = CanonicalDepthFormat;
		pipeline.DepthStencil.DepthTest = true;
		pipeline.DepthStencil.DepthCompare = DepthCompareOp(CanonicalDepthConvention);
		pipeline.Raster.Cull = Rhi::CullMode::None;
		pipeline.Raster.Winding = Rhi::FrontFace::CounterClockwise;

		if (bin == ForwardPlusBin::Opaque)
		{
			pipeline.ColorFormats = OpaqueFormats;
			pipeline.BlendAttachments = OpaqueBlends;
			pipeline.DepthStencil.DepthWrite = true;
			pipeline.DebugName = "Forward+ opaque";
		}
		else if (bin == ForwardPlusBin::Transparent)
		{
			pipeline.ColorFormats = TransparentFormats;
			pipeline.BlendAttachments = TransparentBlends;
			pipeline.DepthStencil.DepthWrite = false;
			pipeline.DebugName = "Forward+ transparent";
		}
		else
		{
			throw std::invalid_argument("Unknown Forward+ bin");
		}

		return pipeline;
	}

	Rhi::GraphicsPipelineDesc ForwardPlusRenderer::DepthPrepassPipelineDesc(Rhi::ShaderProgram& program, Rhi::PipelineLayout& layout)
	{
		Rhi::GraphicsPipelineDesc pipeline = PipelineDesc(ForwardPlusBin::Opaque, program, layout);
		pipeline.ColorFormats = {};
		pipeline.BlendAttachments = {};
		pipeline.DepthStencil.DepthWrite = true;
		pipeline.DebugName = "Forward+ depth prepass";
		return pipeline;
	}

	Rhi::GraphicsPipelineDesc ForwardPlusRenderer::PrepassedPipelineDesc(Rhi::ShaderProgram& program, Rhi::PipelineLayout& layout)
	{
		Rhi::GraphicsPipelineDesc pipeline = PipelineDesc(ForwardPlusBin::Opaque, program, layout);
		pipeline.DepthStencil.DepthWrite = false;
		pipeline.DebugName = "Forward+ opaque (prepassed)";
		return pipeline;
	}

	Rhi::GraphicsPipelineDesc ForwardPlusRenderer::LeanPipelineDesc(Rhi::GraphicsPipelineDesc pipeline, std::uint32_t targets)
	{
		pipeline.ColorFormats = pipeline.ColorFormats.first(std::min<std::size_t>(pipeline.ColorFormats.size(), targets));
		pipeline.BlendAttachments = pipeline.BlendAttachments.first(std::min<std::size_t>(pipeline.BlendAttachments.size(), targets));
		return pipeline;
	}

	Rhi::GraphicsPipelineDesc ForwardPlusRenderer::CompactPipelineDesc(Rhi::GraphicsPipelineDesc pipeline)
	{
		pipeline = LeanPipelineDesc(pipeline, 1);
		pipeline.ColorFormats = CompactFormats;
		return pipeline;
	}

	Rhi::GraphicsPipelineDesc ForwardPlusRenderer::DeferredPipelineDesc(Rhi::ShaderProgram& program, Rhi::PipelineLayout& layout)
	{
		Rhi::GraphicsPipelineDesc pipeline = PrepassedPipelineDesc(program, layout);
		pipeline.ColorFormats = DeferredFormats;
		pipeline.BlendAttachments = DeferredBlends;
		pipeline.DebugName = "Forward+ opaque (deferred local lights)";
		return pipeline;
	}

	std::vector<std::uint32_t> ForwardPlusRenderer::VisibilityBinCapacities(std::uint32_t opaque, std::uint32_t transparent)
	{
		if (!opaque || !transparent || transparent > ForwardTransparentSortBindings::MaxDraws)
		{
			throw std::invalid_argument("Forward+ bins need nonzero capacities and at most MaxDraws transparent draws per page slot");
		}

		return { opaque, transparent };
	}

	void ForwardPlusRenderer::RouteMaterial(GpuVisibility& visibility, std::uint32_t materialSet, const StandardPbr::Parameters& parameters)
	{
		visibility.SetMaterialBin(materialSet, static_cast<std::uint32_t>(ForwardPlus::MaterialBin(parameters)));
	}

	ForwardPlusRenderer::ForwardPlusRenderer(Rhi::Device& device, ForwardPlusRendererDesc descInput) : desc(std::move(descInput)), device(&device)
	{
		if (!desc.Opaque.Pipeline || !desc.Opaque.Layout || !desc.Transparent.Pipeline || !desc.Transparent.Layout || !desc.SortPipeline ||
			!desc.SortLayout)
		{
			throw std::invalid_argument(desc.DebugName + " needs the opaque, transparent and sort programs");
		}

		const bool prepass = desc.DepthPrepass.Pipeline && desc.DepthPrepass.Layout;
		const bool prepassed = desc.OpaquePrepassed.Pipeline && desc.OpaquePrepassed.Layout;

		if (prepass != prepassed || (!prepass && (desc.DepthPrepass.Pipeline || desc.OpaquePrepassed.Pipeline)))
		{
			throw std::invalid_argument(desc.DebugName + " depth prepass needs both the depth and the prepassed opaque programs");
		}

		const bool deferred = desc.OpaqueDeferred.Pipeline && desc.OpaqueDeferred.Layout && desc.LocalLightsPipeline && desc.LocalLightsLayout;

		if ((desc.OpaqueDeferred.Pipeline || desc.OpaqueDeferred.Layout || desc.LocalLightsPipeline || desc.LocalLightsLayout) &&
			(!deferred || !prepass))
		{
			throw std::invalid_argument(desc.DebugName + " deferred local lights need both programs and the depth prepass");
		}

		Rhi::SamplerDesc sampler{};
		sampler.AddressU = sampler.AddressV = sampler.AddressW = Rhi::SamplerAddressMode::ClampToEdge;
		environmentSampler = device.CreateSampler(sampler);

		if (!environmentSampler)
		{
			throw std::runtime_error(desc.DebugName + " environment sampler could not be created");
		}

		for (std::size_t i = 0; i < NullTextureCount; ++i)
		{
			Rhi::TextureDesc texture;
			texture.Extent = { 1, 1, 1 };
			texture.Usage = Rhi::TextureUsage::Sampled | Rhi::TextureUsage::TransferDestination;
			texture.PixelFormat = i == NullShadowAtlas ? Rhi::Format::R32Float : Rhi::Format::RGBA16Float;

			if (i == NullEnvironment)
			{
				texture.Dimension = Rhi::TextureDimension::TextureCube;
				texture.ArrayLayers = 6;
			}

			const std::string name =
				desc.DebugName + (i == NullEnvironment ? " null environment" : i == NullBrdfLut ? " null BRDF LUT" : " null shadow atlas");
			texture.DebugName = name;
			nullTextures[i] = device.CreateTexture(texture);

			if (!nullTextures[i])
			{
				throw std::runtime_error(name + " could not be created");
			}
		}
	}

	GraphTexture ForwardPlusRenderer::ImportNullTexture(RenderGraph& graph, NullTexture which) const
	{
		std::scoped_lock lock(nullMutex);

		if (nullGraph != graph.GetId())
		{
			nullGraph = graph.GetId();
			nullHandles = {};
		}

		if (nullHandles[which])
		{
			return *nullHandles[which];
		}

		auto& texture = *nullTextures[which];

		if (nullReady[which])
		{
			nullHandles[which] = graph.ImportTexture(texture, Rhi::ResourceState::ShaderRead);
			return *nullHandles[which];
		}

		const auto handle = graph.ImportTexture(texture, Rhi::ResourceState::Undefined);
		const std::string name =
			desc.DebugName + (which == NullEnvironment ? " null environment" : which == NullBrdfLut ? " null BRDF LUT" : " null shadow atlas");
		const std::array<std::byte, 8> texel{};
		const std::uint32_t texelBytes = which == NullShadowAtlas ? 4u : 8u;
		const std::uint32_t layers = which == NullEnvironment ? 6u : 1u;

		for (std::uint32_t layer = 0; layer < layers; ++layer)
		{
			AddTextureUpload(graph, name + " upload", std::span(texel.data(), texelBytes), handle, { 0, { 0, layer }, {}, { 1, 1, 1 } });
		}

		graph.Export(handle, Rhi::ResourceState::ShaderRead);
		nullReady[which] = true;
		graph.OnAbandoned(
			[this, which]
			{
				std::scoped_lock undo(nullMutex);
				nullReady[which] = false;
			});
		nullHandles[which] = handle;
		return handle;
	}

	ForwardPlusRenderer::~ForwardPlusRenderer() = default;

	// What one Record call builds, shared by its stages.
	struct ForwardPlusRenderer::Recording
	{
		RenderGraph& Graph;
		const ForwardPlusFrame& Frame;
		const ForwardPlusTargets& Targets;
		ForwardPlusGraphResources& Resources;
		const std::string& Name;
		DrawInputs Inputs;
		std::uint32_t Slots = 0;
		const VisibilityBinLayout* Bins = nullptr;
		std::uint32_t Width = 0;
		std::uint32_t Height = 0;
		GraphTexture Velocity;
		GraphTexture Normal;
		GraphTexture Indirect;
		GraphTexture Reflectance;
		GraphTexture Specular;
		std::uint32_t TransparentBin = 0;
		const VisibilityBinRange* FirstRange = nullptr;
		std::uint32_t Capacity = 0;
		GraphBuffer Commands; // The transparent bin's (the opaque sets are in Opaque).
		GraphBuffer Counts;
		std::vector<OpaqueSet> Opaque;
		VisibilityDrawPath Path = VisibilityDrawPath::IndirectCount;
		Rhi::DescriptorTable* Bindless = nullptr;
		Rhi::Sampler* Sampler = nullptr;
		bool Prepass = false;
		bool DeferLocal = false;
		GraphTexture Material;
		ExternalSceneCopy Scene;
	};

	bool ForwardPlusRenderer::SupportsTwoPhaseOcclusion(const RenderGraph& graph, const ForwardPlusTargets& targets) const
	{
		return UsesDepthPrepass() && targets.Samples == Rhi::SampleCount::X1 &&
			HasUsage(graph.GetDesc(targets.Depth).Usage, Rhi::TextureUsage::Sampled);
	}

	ForwardPlusGraphResources ForwardPlusRenderer::Record(
		RenderGraph& graph, const ForwardPlusFrame& frame, const ForwardPlusTargets& targets) const
	{
		// A frame may name its passes (probe captures: "Probe Forward+ opaque" and so on).
		const std::string name = frame.DebugName.empty() ? desc.DebugName : frame.DebugName;
		ForwardPlusGraphResources resources;
		Recording r{ graph, frame, targets, resources, name };
		PrepareFrame(r);

		resources.TransparentCapacity = r.Capacity;
		resources.SortSize = NextPowerOfTwo(r.Capacity);
		resources.ViewRecord = BuildForwardViewRecord(frame.View, frame.Materials->MaterialCount,
			frame.Environment ? frame.Environment->PrefilteredMipCount : 1u, frame.Environment != nullptr, frame.Shadows != nullptr,
			frame.BrdfLut.has_value());
		const bool multisampled = targets.Samples != Rhi::SampleCount::X1;

		if (multisampled)
		{
			resources.ViewRecord.Flags |= ForwardViewFlagAlphaToCoverage;
		}

		resources.View = Retained(graph, name + " view", std::as_bytes(std::span(&resources.ViewRecord, 1)));

		BindEnvironment(r);
		BindShadows(r);

		r.Inputs.BindlessTextures = frame.BindlessTextures;
		r.Inputs.Instances = frame.Scene->Instances;
		r.Inputs.Transforms = frame.Scene->Transforms;
		r.Inputs.DrawRecords = frame.Visibility->DrawRecords;
		r.Inputs.View = resources.View;
		r.Inputs.Materials = frame.Materials->Materials;
		r.Inputs.Lights = frame.Lights->Lights;
		r.Inputs.LightHeader = frame.Lights->Header;
		r.Inputs.Grid = frame.Clusters->Grid;
		r.Inputs.Records = frame.Clusters->Records;
		r.Inputs.Indices = frame.Clusters->Indices;

		r.Commands = frame.Visibility->Commands;
		r.Counts = frame.Visibility->Counts;
		r.Opaque.push_back({ frame.Visibility->Commands, frame.Visibility->Counts, frame.Visibility->DrawRecords });
		r.Path = desc.DrawPath;
		r.Bindless = frame.Bindless;
		r.Sampler = environmentSampler.get();

		// Depth prepass (optional): lays down the nearest opaque depth so the shading pass
		// runs its lighting once per pixel.
		r.Prepass = frame.Opaque && desc.DepthPrepass.Pipeline != nullptr && frame.DepthPrepass;
		// Two-phase occlusion: the early set's depth builds the HZB the late set is tested against.
		// Only an early-phase Visibility takes the late hook: frames copied from the main one for
		// probes, mirrors and portals swap in a Single phase of their own and draw it alone.
		const bool twoPhase = frame.LateVisibility != nullptr && frame.Visibility->Phase == VisibilityPhase::Early;

		if (twoPhase && (!r.Prepass || (frame.Transparent && frame.EngineTransparent && !frame.TransparentVisibility) ||
							 !SupportsTwoPhaseOcclusion(graph, targets)))
		{
			// The early set alone would miss everything not visible last frame.
			throw std::invalid_argument(name + " two-phase occlusion needs the depth prepass, one sample, a sampleable depth "
											   "and TransparentVisibility");
		}

		if (r.Prepass)
		{
			RecordDepthPrepass(r, 0, false);

			if (twoPhase)
			{
				if (const auto* late = frame.LateVisibility(graph, targets.Depth))
				{
					r.Opaque.push_back({ late->Commands, late->Counts, late->DrawRecords });
					RecordDepthPrepass(r, 1, true);
				}
			}
		}

		if (twoPhase && frame.TransparentVisibility)
		{
			r.Commands = frame.TransparentVisibility->Commands;
			r.Counts = frame.TransparentVisibility->Counts;
		}

		if (targets.BackDepth)
		{
			RecordBackDepth(r);
		}

		if (frame.Opaque)
		{
			if (frame.BeforeOpaque)
			{
				frame.BeforeOpaque(graph, r.Prepass ? std::optional<GraphTexture>(targets.Depth) : std::nullopt);
			}

			RecordOpaque(r);

			if (r.DeferLocal)
			{
				RecordLocalLights(r);
			}

			if (frame.AfterOpaque)
			{
				frame.AfterOpaque(graph, targets.Color, targets.Depth);
			}
		}
		else
		{
			// The targets already hold the opaque result (a multisampled frame's resolve).
			resources.Velocity = r.Velocity;
			resources.Normal = r.Normal;
			resources.Indirect = r.Indirect;
			resources.Reflectance = r.Reflectance;
			resources.Specular = r.Specular;
		}

		// Sky effects over the opaque scene, also when the transparent layers are off.
		if (frame.BeforeTransparentLayers)
		{
			frame.BeforeTransparentLayers(graph, targets.Color, targets.Depth);
		}

		if (!frame.Transparent)
		{
			return resources;
		}

		// See-through geometry that belongs in the copy (behind water) goes first.
		if (DrawsIn(frame.External, ExternalGeometryPass::BeforeSceneCopy))
		{
			RecordTransparent(r, ExternalGeometryPass::BeforeSceneCopy);
		}

		// No blended engine material and no external transparent layer: nothing reads the copy,
		// the sort or the pass.
		if (!frame.EngineTransparent && !DrawsIn(frame.External, ExternalGeometryPass::Transparent))
		{
			return resources;
		}

		// The opaque scene, copied for transparent draws that look through themselves.
		if (frame.BeforeTransparent)
		{
			r.Scene = frame.BeforeTransparent(graph, targets.Color, targets.Depth);
		}

		if (frame.EngineTransparent)
		{
			if (twoPhase)
			{
				r.Inputs.DrawRecords = frame.TransparentVisibility->DrawRecords;
			}

			RecordTransparentSort(r);
		}

		RecordTransparent(r);
		return resources;
	}

	// Checks the frame and targets, and fills the page slots, the viewport and the attachments.
	void ForwardPlusRenderer::PrepareFrame(Recording& r) const
	{
		auto& graph = r.Graph;
		const auto& frame = r.Frame;
		const auto& targets = r.Targets;
		auto& inputs = r.Inputs;
		const auto& name = r.Name;
		if (!frame.Scene || !frame.Geometry || !frame.Visibility || !frame.Visibility->Bins || !frame.Materials || !frame.Bindless ||
			!frame.Lights || !frame.Clusters || frame.PageSlots.empty() || (frame.Environment && !frame.BrdfLut))
		{
			throw std::invalid_argument(name +
				" frame needs the scene, geometry, visibility, materials, bindless table, lights, clusters, "
				"page slots and (with an environment) a BRDF LUT");
		}

		const auto slots = static_cast<std::uint32_t>(frame.PageSlots.size());
		const auto& bins = *frame.Visibility->Bins;

		if (bins.GetMaterialBins() != ForwardPlusBinCount || bins.GetPageSlots() != slots)
		{
			throw std::invalid_argument(name + " needs ForwardPlusBinCount material bins over exactly the frame's page slots");
		}


		for (const auto& slot : frame.PageSlots)
		{
			if (slot.IndexPage >= frame.Geometry->Pages.size() || slot.VertexPage >= frame.Geometry->Pages.size() ||
				slot.IndexPage == slot.VertexPage)
			{
				throw std::invalid_argument(name + " page slot names a missing GeometryHeap page");
			}

			inputs.IndexPages.push_back(frame.Geometry->Pages[slot.IndexPage]);
			inputs.VertexPages.push_back(frame.Geometry->Pages[slot.VertexPage]);
		}

		// Targets are the cluster grid's viewport.
		const std::uint32_t width = frame.Clusters->GridRecord.Limits[0];
		const std::uint32_t height = frame.Clusters->GridRecord.Limits[1];
		const auto samples = targets.Samples;
		ValidateTarget(graph, targets.Color, targets.Outputs == ForwardPlusOutputs::CompactColor ? CompactColorFormat : ColorFormat,
			Rhi::TextureUsage::ColorAttachment, width, height, name + " color target", samples);
		ValidateTarget(graph, targets.ObjectId, ObjectIdFormat, Rhi::TextureUsage::ColorAttachment, width, height,
			name + " object-id target", samples);
		ValidateTarget(graph, targets.Depth, CanonicalDepthFormat, Rhi::TextureUsage::DepthStencilAttachment, width, height,
			name + " depth target", samples);
		// Optional attachments: validated when supplied, transient otherwise.
		if (!SupportsLean(targets.Outputs))
		{
			throw std::invalid_argument(name + " has no lean pipelines for lean targets");
		}

		const std::uint32_t opaqueTargets = ForwardPlusOpaqueTargetCount(targets.Outputs);
		const auto attachment = [&](const std::optional<GraphTexture>& supplied, Rhi::Format format, const char* label, std::uint32_t index)
		{
			if (index >= opaqueTargets)
			{
				return targets.Color; // Never attached or read: a placeholder handle.
			}

			if (supplied)
			{
				ValidateTarget(
					graph, *supplied, format, Rhi::TextureUsage::ColorAttachment, width, height, name + " " + label + " target", samples);
				return *supplied;
			}

			Rhi::TextureDesc attachmentDesc;
			attachmentDesc.Extent = { width, height, 1 };
			attachmentDesc.PixelFormat = format;
			attachmentDesc.Samples = samples;
			attachmentDesc.Usage = Rhi::TextureUsage::ColorAttachment | Rhi::TextureUsage::Sampled; // Sampled: deferred local lights read the normal.
			const std::string attachmentName = name + " " + label;
			attachmentDesc.DebugName = attachmentName;
			return graph.CreateTexture(attachmentDesc);
		};
		const GraphTexture velocity = attachment(targets.Velocity, VelocityFormat, "velocity", 2);
		const GraphTexture normal = attachment(targets.Normal, NormalFormat, "normal", 3);
		const GraphTexture indirect = attachment(targets.Indirect, IndirectFormat, "indirect", 4);
		const GraphTexture reflectance = attachment(targets.Reflectance, ReflectanceFormat, "reflectance", 5);
		const GraphTexture specular = attachment(targets.Specular, SpecularFormat, "specular", 6);

		// Transparent bins: equal capacities, consecutive per slot (VisibilityBinLayout).
		const auto transparentBin = static_cast<std::uint32_t>(ForwardPlusBin::Transparent) * slots;
		const auto& firstRange = bins.GetRange(transparentBin);
		const std::uint32_t capacity = firstRange.Capacity;

		for (std::uint32_t slot = 0; slot < slots; ++slot)
		{
			const auto& range = bins.GetRange(transparentBin + slot);

			if (range.Capacity != capacity || range.First != firstRange.First + slot * capacity)
			{
				throw std::invalid_argument(name + " transparent bins must be consecutive with equal capacities");
			}
		}

		if (!capacity || capacity > ForwardTransparentSortBindings::MaxDraws)
		{
			throw std::invalid_argument(name + " transparent capacity must be 1 .. ForwardTransparentSortBindings::MaxDraws per page slot");
		}

		r.Slots = slots;
		r.Bins = &bins;
		r.Width = width;
		r.Height = height;
		r.Velocity = velocity;
		r.Normal = normal;
		r.Indirect = indirect;
		r.Reflectance = reflectance;
		r.Specular = specular;
		r.TransparentBin = transparentBin;
		r.FirstRange = &firstRange;
		r.Capacity = capacity;
	}

	// Environment or 1x1 zero stand-ins (never sampled: the view flag is clear).
	void ForwardPlusRenderer::BindEnvironment(Recording& r) const
	{
		auto& graph = r.Graph;
		const auto& frame = r.Frame;
		auto& resources = r.Resources;
		auto& inputs = r.Inputs;
		const auto& name = r.Name;
		const GraphTexture reflectance = r.Reflectance;
		const GraphTexture specular = r.Specular;
		if (frame.Environment)
		{
			inputs.Irradiance = frame.Environment->Irradiance;
			inputs.Prefiltered = frame.Environment->Prefiltered;
			inputs.BrdfLut = *frame.BrdfLut;
			inputs.PrefilteredMipCount = frame.Environment->PrefilteredMipCount;
		}
		else
		{
			resources.EnvironmentFallback = true;
			const std::array<std::byte, EnvironmentIrradianceBindings::OutputBytes> zeros{};
			inputs.Irradiance = Retained(graph, name + " null irradiance", zeros);
			inputs.Prefiltered = ImportNullTexture(graph, NullEnvironment);

			if (frame.BrdfLut)
			{
				inputs.BrdfLut = *frame.BrdfLut; // Item 76: the specular reflectance still uses it.
			}
			else
			{
				inputs.BrdfLut = ImportNullTexture(graph, NullBrdfLut);
			}
		}
	}

	GraphBuffer ForwardPlusRenderer::Retained(RenderGraph& graph, const std::string& name, std::span<const std::byte> bytes) const
	{
		std::scoped_lock lock(retainedMutex);
		auto& set = retained[name];

		if (set.Graph != graph.GetId())
		{
			set.Graph = graph.GetId();
			set.Used = 0;
		}

		if (set.Used == set.Buffers.size())
		{
			set.Buffers.push_back(std::make_unique<GpuRetainedBuffer>(*device, name));
		}

		return set.Buffers[set.Used++]->Import(graph, bytes);
	}

	// Shadows or stand-ins (never sampled: the view flag is clear).
	void ForwardPlusRenderer::BindShadows(Recording& r) const
	{
		auto& graph = r.Graph;
		const auto& frame = r.Frame;
		auto& resources = r.Resources;
		auto& inputs = r.Inputs;
		const auto& name = r.Name;
		if (frame.Shadows)
		{
			inputs.ShadowAtlas = frame.Shadows->Atlas;
			inputs.ShadowAtlasIsDepth = graph.GetDesc(frame.Shadows->Atlas).PixelFormat == Rhi::Format::D32Float;
			inputs.ShadowRecords = frame.Shadows->Records;
			inputs.ShadowViews = frame.Shadows->Views;
		}
		else
		{
			resources.ShadowFallback = true;
			const std::array<std::byte, sizeof(GpuShadowRecord)> record{};
			inputs.ShadowRecords = Retained(graph, name + " null shadow records", record);
			const std::array<std::byte, sizeof(GpuShadowView)> view{};
			inputs.ShadowViews = Retained(graph, name + " null shadow views", view);
			inputs.ShadowAtlas = ImportNullTexture(graph, NullShadowAtlas);
		}
	}

	// Lays down the nearest opaque depth so the shading pass runs its lighting once per pixel.
	void ForwardPlusRenderer::RecordDepthPrepass(Recording& r, std::size_t set, bool loadDepth) const
	{
		auto& graph = r.Graph;
		const auto& frame = r.Frame;
		auto targets = r.Targets;
		targets.Clear = targets.Clear && !loadDepth;
		auto& resources = r.Resources;
		const auto inputs = WithDrawRecords(r.Inputs, r.Opaque.at(set).DrawRecords);
		const auto& name = r.Name;
		const std::uint32_t slots = r.Slots;
		const auto& bins = *r.Bins;
		const std::uint32_t width = r.Width;
		const std::uint32_t height = r.Height;
		const auto commands = r.Opaque[set].Commands;
		const auto counts = r.Opaque[set].Counts;
		const auto path = r.Path;
		auto* bindless = r.Bindless;
		auto* sampler = r.Sampler;
		// External draws join the first prepass only; the late one adds the newly revealed objects.
		auto external = set == 0 ? frame.External : std::vector<ExternalGeometryDraws>{};
		const std::string passName = name + (set == 0 ? " depth prepass" : " late depth prepass");
		(set == 0 ? resources.DepthPrepass : resources.LateDepthPrepass) = graph.AddPass(
			passName, Rhi::QueueType::Graphics,
			[&](RenderGraphBuilder& b)
			{
				b.ParallelRecording(); // Records from its captures and the context only.
				DeclareDrawReads(b, inputs);
				DeclareExternal(b, external, ExternalGeometryPass::DepthPrepass);
				b.Read(commands, S::IndirectArgument);
				b.Read(counts, S::IndirectArgument);

				if (targets.Clear)
				{
					b.Write(targets.Depth, S::DepthStencilWrite);
				}
				else
				{
					b.ReadWrite(targets.Depth, S::DepthStencilWrite);
				}
			},
			[program = desc.DepthPrepass, label = passName, inputs, targets, commands, counts, bins, path, bindless, sampler, slots, width,
				height, external](RenderCommandContext& c)
			{
				const auto tables = CreateDrawTables(c, inputs, *program.Layout, *sampler, label);
				Rhi::TextureViewDesc depthView;
				depthView.PixelFormat = CanonicalDepthFormat;
				const Rhi::DepthStencilAttachmentDesc depth{ &c.CreateView(targets.Depth, depthView),
					targets.Clear ? Rhi::LoadOp::Clear : Rhi::LoadOp::Load, Rhi::StoreOp::Store, DepthClearValue(CanonicalDepthConvention),
					0 };
				auto& list = c.Commands();
				list.BeginRendering({ {}, &depth, { width, height } });
				list.BindGraphicsPipeline(*program.Pipeline);
				list.SetViewport({ 0, 0, float(width), float(height) });
				list.SetScissor({ 0, 0, width, height });
				auto& commandBuffer = c.Get(commands);
				auto& countBuffer = c.Get(counts);

				for (std::uint32_t slot = 0; slot < slots; ++slot)
				{
					list.BindDescriptorTable(0, *tables[slot]);
					list.BindDescriptorTable(ForwardPlusDrawBindings::BindlessSpace, *bindless);
					list.BindIndexBuffer(c.Get(inputs.IndexPages[slot]), 0, Rhi::IndexType::Uint32);
					DrawVisibilityBin(list, commandBuffer, countBuffer, bins,
						bins.GetBin(static_cast<std::uint32_t>(ForwardPlusBin::Opaque), slot), path);
				}

				RunExternal(
					c, external, ExternalGeometryPass::DepthPrepass, false, inputs, *sampler, bindless, width, height, targets.Samples, ForwardPlusOutputs::All, label);
				list.EndRendering();
			});
	}

	// Back-face depth: the nearest back face per pixel, for surface thickness.
	void ForwardPlusRenderer::RecordBackDepth(Recording& r) const
	{
		auto& graph = r.Graph;
		const auto& targets = r.Targets;
		auto& resources = r.Resources;
		auto& inputs = r.Inputs;
		const auto& name = r.Name;
		const std::uint32_t slots = r.Slots;
		const auto& bins = *r.Bins;
		const std::uint32_t width = r.Width;
		const std::uint32_t height = r.Height;
		const auto sets = r.Opaque;
		const auto path = r.Path;
		auto* bindless = r.Bindless;
		auto* sampler = r.Sampler;
		if (!desc.BackDepth.Pipeline || !desc.BackDepth.Layout)
		{
			throw std::invalid_argument(name + " back depth needs the back-depth program");
		}

		const auto backDepthTarget = *targets.BackDepth;
		const auto& backDesc = graph.GetDesc(backDepthTarget);

		if (backDesc.PixelFormat != CanonicalDepthFormat || backDesc.Extent.Width != width || backDesc.Extent.Height != height ||
			backDesc.Samples != Rhi::SampleCount::X1)
		{
			throw std::invalid_argument(name + " back depth must be a single-sample viewport-sized D32Float target");
		}

		resources.BackDepthPass = graph.AddPass(
			name + " back depth", Rhi::QueueType::Graphics,
			[&](RenderGraphBuilder& b)
			{
				b.ParallelRecording(); // Records from its captures and the context only.
				DeclareDrawReads(b, inputs);
				for (const auto& set : sets)
				{
					if (!(set.DrawRecords == inputs.DrawRecords))
					{
						b.Read(set.DrawRecords, S::ShaderRead); // The first set's are among the draw reads.
					}

					b.Read(set.Commands, S::IndirectArgument);
					b.Read(set.Counts, S::IndirectArgument);
				}
				b.Write(backDepthTarget, S::DepthStencilWrite);
			},
			[program = desc.BackDepth, label = name + " back depth", inputs, backDepthTarget, sets, bins, path, bindless,
				sampler, slots, width, height](RenderCommandContext& c)
			{
				std::vector<std::vector<Rhi::DescriptorTable*>> setTables;

				for (const auto& set : sets)
				{
					setTables.push_back(CreateDrawTables(c, WithDrawRecords(inputs, set.DrawRecords), *program.Layout, *sampler, label));
				}

				Rhi::TextureViewDesc depthView;
				depthView.PixelFormat = CanonicalDepthFormat;
				const Rhi::DepthStencilAttachmentDesc depth{ &c.CreateView(backDepthTarget, depthView), Rhi::LoadOp::Clear,
					Rhi::StoreOp::Store, DepthClearValue(CanonicalDepthConvention), 0 };
				auto& list = c.Commands();
				list.BeginRendering({ {}, &depth, { width, height } });
				list.BindGraphicsPipeline(*program.Pipeline);
				list.SetViewport({ 0, 0, float(width), float(height) });
				list.SetScissor({ 0, 0, width, height });
				for (std::size_t index = 0; index < sets.size(); ++index)
				{
					auto& commandBuffer = c.Get(sets[index].Commands);
					auto& countBuffer = c.Get(sets[index].Counts);
					const auto& tables = setTables[index];

					for (std::uint32_t slot = 0; slot < slots; ++slot)
					{
						list.BindDescriptorTable(0, *tables[slot]);
						list.BindDescriptorTable(ForwardPlusDrawBindings::BindlessSpace, *bindless);
						list.BindIndexBuffer(c.Get(inputs.IndexPages[slot]), 0, Rhi::IndexType::Uint32);
						DrawVisibilityBin(list, commandBuffer, countBuffer, bins,
							bins.GetBin(static_cast<std::uint32_t>(ForwardPlusBin::Opaque), slot), path);
					}
				}

				list.EndRendering();
			});
	}

	// Opaque (with deferred local lights: without them, plus the material target).
	void ForwardPlusRenderer::RecordOpaque(Recording& r) const
	{
		auto& graph = r.Graph;
		const auto& frame = r.Frame;
		const auto& targets = r.Targets;
		auto& resources = r.Resources;
		auto& inputs = r.Inputs;
		const auto& name = r.Name;
		const std::uint32_t slots = r.Slots;
		const auto& bins = *r.Bins;
		const std::uint32_t width = r.Width;
		const std::uint32_t height = r.Height;
		const GraphTexture velocity = r.Velocity;
		const GraphTexture normal = r.Normal;
		const GraphTexture indirect = r.Indirect;
		const GraphTexture reflectance = r.Reflectance;
		const GraphTexture specular = r.Specular;
		const auto sets = r.Opaque;
		const auto path = r.Path;
		auto* bindless = r.Bindless;
		auto* sampler = r.Sampler;
		const bool prepass = r.Prepass;
		const std::uint32_t opaqueTargets = ForwardPlusOpaqueTargetCount(targets.Outputs);
		const auto leanIndex = targets.Outputs == ForwardPlusOutputs::ColorAndNormal ? 0u : 1u;
		const bool lean = targets.Outputs != ForwardPlusOutputs::All;
		r.DeferLocal = !lean && frame.DeferLocalLights && prepass && SupportsDeferredLocalLights() && targets.Samples == Rhi::SampleCount::X1 &&
			!DrawsIn(frame.External, ExternalGeometryPass::Opaque) &&
			HasUsage(graph.GetDesc(targets.Color).Usage, Rhi::TextureUsage::Storage) &&
			HasUsage(graph.GetDesc(targets.Depth).Usage, Rhi::TextureUsage::Sampled) &&
			HasUsage(graph.GetDesc(normal).Usage, Rhi::TextureUsage::Sampled);
		const bool deferLocal = r.DeferLocal;
		GraphTexture material;

		if (deferLocal)
		{
			Rhi::TextureDesc materialDesc;
			materialDesc.Extent = { width, height, 1 };
			materialDesc.PixelFormat = MaterialFormat;
			materialDesc.Usage = Rhi::TextureUsage::ColorAttachment | Rhi::TextureUsage::Sampled;
			const std::string materialName = name + " material";
			materialDesc.DebugName = materialName;
			material = graph.CreateTexture(materialDesc);
			resources.Material = material;
			r.Material = material;
		}

		resources.Velocity = velocity;
		resources.Normal = normal;
		resources.Indirect = indirect;
		resources.Reflectance = reflectance;
		resources.Specular = specular;
		resources.OpaquePass = graph.AddPass(
			name + " opaque", Rhi::QueueType::Graphics,
			[&](RenderGraphBuilder& b)
			{
				b.ParallelRecording(); // Records from its captures and the context only.
				DeclareDrawReads(b, inputs);
				DeclareExternal(b, frame.External, ExternalGeometryPass::Opaque);
				for (const auto& set : sets)
				{
					if (!(set.DrawRecords == inputs.DrawRecords))
					{
						b.Read(set.DrawRecords, S::ShaderRead); // The first set's are among the draw reads.
					}

					b.Read(set.Commands, S::IndirectArgument);
					b.Read(set.Counts, S::IndirectArgument);
				}
				// Cleared targets are only written; the others keep what earlier passes drew.
				const auto colorTarget = [&](GraphTexture texture, bool cleared)
				{
					cleared ? b.Write(texture, S::ColorAttachment) : b.ReadWrite(texture, S::ColorAttachment);
				};
				colorTarget(targets.Color, targets.Clear);

				std::uint32_t index = 1;

				for (const auto texture : { targets.ObjectId, velocity, normal, indirect, reflectance, specular })
				{
					if (index++ < opaqueTargets)
					{
						colorTarget(texture, targets.Clear || targets.ClearAuxiliary);
					}
				}

				if (deferLocal)
				{
					b.Write(material, S::ColorAttachment);
				}

				if (targets.Clear && !prepass)
				{
					b.Write(targets.Depth, S::DepthStencilWrite);
				}
				else
				{
					b.ReadWrite(targets.Depth, S::DepthStencilWrite);
				}
			},
			[program = deferLocal ? desc.OpaqueDeferred
								  : (prepass ? (lean ? desc.OpaquePrepassedLean[leanIndex] : desc.OpaquePrepassed)
											 : (lean ? desc.OpaqueLean[leanIndex] : desc.Opaque)),
				prepass, deferLocal, opaqueTargets,
				label = name + " opaque", inputs, targets, velocity, normal, indirect, reflectance, specular, material, sets,
				bins, path, bindless, sampler, slots, width, height, external = frame.External,
				scissor = frame.Scissor.value_or(Rhi::ScissorRect{ 0, 0, width, height })](RenderCommandContext& c)
			{
				std::vector<std::vector<Rhi::DescriptorTable*>> setTables;

				for (const auto& set : sets)
				{
					setTables.push_back(CreateDrawTables(c, WithDrawRecords(inputs, set.DrawRecords), *program.Layout, *sampler, label));
				}

				const auto load = targets.Clear ? Rhi::LoadOp::Clear : Rhi::LoadOp::Load;
				const auto auxiliaryLoad = targets.Clear || targets.ClearAuxiliary ? Rhi::LoadOp::Clear : Rhi::LoadOp::Load;
				const std::array<GraphTexture, 7> attachments{ targets.Color, targets.ObjectId, velocity, normal, indirect, reflectance,
					specular };
				std::array<Rhi::RenderingAttachmentDesc, 8> colors{};

				for (std::size_t i = 0; i < std::min<std::size_t>(deferLocal ? 8u : opaqueTargets, attachments.size()); ++i)
				{
					colors[i].View = &c.CreateView(attachments[i]);
					colors[i].Load = i == 0 ? load : auxiliaryLoad;
				}

				colors[0].Clear.Value = targets.ClearColor;

				if (deferLocal)
				{
					colors[7].View = &c.CreateView(material);
					colors[7].Load = Rhi::LoadOp::Clear;
				}

				Rhi::TextureViewDesc depthView;
				depthView.PixelFormat = CanonicalDepthFormat;
				const Rhi::DepthStencilAttachmentDesc depth{ &c.CreateView(targets.Depth, depthView), prepass ? Rhi::LoadOp::Load : load,
					Rhi::StoreOp::Store, DepthClearValue(CanonicalDepthConvention), 0 };
				auto& list = c.Commands();
				list.BeginRendering({ std::span(colors.data(), deferLocal ? 8u : opaqueTargets), &depth, { width, height } });
				list.BindGraphicsPipeline(*program.Pipeline);
				list.SetViewport({ 0, 0, float(width), float(height) });
				list.SetScissor(scissor);
				for (std::size_t index = 0; index < sets.size(); ++index)
				{
					auto& commandBuffer = c.Get(sets[index].Commands);
					auto& countBuffer = c.Get(sets[index].Counts);
					const auto& tables = setTables[index];

					for (std::uint32_t slot = 0; slot < slots; ++slot)
					{
						list.BindDescriptorTable(0, *tables[slot]);
						list.BindDescriptorTable(ForwardPlusDrawBindings::BindlessSpace, *bindless);
						list.BindIndexBuffer(c.Get(inputs.IndexPages[slot]), 0, Rhi::IndexType::Uint32);
						DrawVisibilityBin(list, commandBuffer, countBuffer, bins,
							bins.GetBin(static_cast<std::uint32_t>(ForwardPlusBin::Opaque), slot), path);
					}
				}

				RunExternal(c, external, ExternalGeometryPass::Opaque, prepass, inputs, *sampler, bindless, width, height, targets.Samples,
					targets.Outputs, label);

				list.EndRendering();
			});
	}

	// Deferred local lights: added to the colour target, before the transparent layers.
	void ForwardPlusRenderer::RecordLocalLights(Recording& r) const
	{
		auto& graph = r.Graph;
		const auto& targets = r.Targets;
		auto& resources = r.Resources;
		auto& inputs = r.Inputs;
		const auto& name = r.Name;
		const std::uint32_t width = r.Width;
		const std::uint32_t height = r.Height;
		const GraphTexture normal = r.Normal;
		const GraphTexture material = r.Material;
		resources.LocalLightsPass = graph.AddPass(
			name + " local lights", Rhi::QueueType::Compute,
			[&](RenderGraphBuilder& b)
			{
				for (const auto buffer : { inputs.View, inputs.Lights, inputs.LightHeader, inputs.Grid, inputs.Records, inputs.Indices,
						 inputs.ShadowRecords, inputs.ShadowViews })
				{
					b.Read(buffer, S::ShaderRead);
				}

				b.Read(targets.Depth, S::ShaderRead);
				b.Read(normal, S::ShaderRead);
				b.Read(material, S::ShaderRead);
				b.Read(inputs.ShadowAtlas, S::ShaderRead);
				b.ReadWrite(targets.Color, S::ShaderRead | S::ShaderWrite);
			},
			[pipeline = desc.LocalLightsPipeline, layout = desc.LocalLightsLayout, label = name + " local lights", inputs, targets, normal,
				material, width, height](RenderCommandContext& c)
			{
				using B = ForwardLocalLightsBindings;
				auto table = c.CreateDescriptorTable({ layout, 0, 0, label });

				if (!table)
				{
					throw std::runtime_error(label + " descriptor table could not be created");
				}

				const auto texture = [&](std::uint32_t binding, GraphTexture handle, Rhi::Format format,
										 Rhi::TextureAspect aspect = Rhi::TextureAspect::Automatic)
				{
					Rhi::TextureViewDesc view;
					view.PixelFormat = format;
					view.Aspect = aspect;
					Rhi::DescriptorWrite write{};
					write.Binding = binding;
					write.TextureResource = &c.CreateView(handle, view);
					return write;
				};
				const std::array<Rhi::DescriptorWrite, B::Count> writes{ BufferWrite(c, B::View, inputs.View),
					BufferWrite(c, B::Lights, inputs.Lights), BufferWrite(c, B::LightHeader, inputs.LightHeader),
					BufferWrite(c, B::ClusterGrid, inputs.Grid), BufferWrite(c, B::ClusterRecords, inputs.Records),
					BufferWrite(c, B::ClusterIndices, inputs.Indices),
					texture(B::Depth, targets.Depth, CanonicalDepthFormat, Rhi::TextureAspect::Depth),
					texture(B::Normal, normal, NormalFormat), texture(B::Material, material, MaterialFormat),
					texture(B::Color, targets.Color, ColorFormat),
					texture(B::ShadowAtlas, inputs.ShadowAtlas, inputs.ShadowAtlasIsDepth ? Rhi::Format::D32Float : Rhi::Format::R32Float,
						inputs.ShadowAtlasIsDepth ? Rhi::TextureAspect::Depth : Rhi::TextureAspect::Automatic),
					BufferWrite(c, B::ShadowRecords, inputs.ShadowRecords), BufferWrite(c, B::ShadowViews, inputs.ShadowViews) };
				table->WriteIfChanged(writes);
				auto& retained = static_cast<Rhi::DescriptorTable&>(c.Retain(std::move(table)));
				auto& list = c.Commands();
				list.BindComputePipeline(*pipeline);
				list.BindDescriptorTable(0, retained);
				const std::uint32_t group = B::ThreadGroupSize;
				list.Dispatch((width + group - 1) / group, (height + group - 1) / group, 1);
			});
	}

	// Sorts the transparent bins.
	void ForwardPlusRenderer::RecordTransparentSort(Recording& r) const
	{
		auto& graph = r.Graph;
		auto& resources = r.Resources;
		auto& inputs = r.Inputs;
		const auto& name = r.Name;
		const std::uint32_t slots = r.Slots;
		const std::uint32_t transparentBin = r.TransparentBin;
		const auto& firstRange = *r.FirstRange;
		const std::uint32_t capacity = r.Capacity;
		const auto commands = r.Commands;
		const auto counts = r.Counts;
		const auto path = r.Path;
		resources.SortScratch = graph.CreateBuffer(StorageBuffer(
			std::uint64_t(slots) * resources.SortSize * sizeof(ForwardSortEntry), Rhi::BufferUsage::None, name + " sort scratch"));
		resources.SortedCommands = graph.CreateBuffer(
			StorageBuffer(std::uint64_t(slots) * capacity * CommandBytes, Rhi::BufferUsage::Indirect, name + " sorted commands"));
		resources.SortedCounts = graph.CreateBuffer(
			StorageBuffer(std::uint64_t(slots) * sizeof(std::uint32_t), Rhi::BufferUsage::Indirect, name + " sorted counts"));
		const auto rs = resources;
		resources.SortPass = graph.AddPass(
			name + " transparent sort", Rhi::QueueType::Compute,
			[&](RenderGraphBuilder& b)
			{
				b.Read(commands, S::ShaderRead);
				b.Read(inputs.DrawRecords, S::ShaderRead);
				b.Read(counts, S::ShaderRead);
				b.Read(inputs.Instances, S::ShaderRead);
				b.Read(inputs.Transforms, S::ShaderRead);
				b.Read(rs.View, S::ShaderRead);
				b.Write(rs.SortScratch, S::ShaderWrite);
				b.Write(rs.SortedCommands, S::ShaderWrite);
				b.Write(rs.SortedCounts, S::ShaderWrite);
			},
			[pipeline = desc.SortPipeline, layout = desc.SortLayout, label = name + " transparent sort", rs, commands, counts, inputs,
				transparentBin, first = firstRange.First, capacity, slots, path](RenderCommandContext& c)
			{
				using B = ForwardTransparentSortBindings;
				auto table = c.CreateDescriptorTable({ layout, 0, 0, label });

				if (!table)
				{
					throw std::runtime_error(label + " descriptor table could not be created");
				}

				const std::array<Rhi::DescriptorWrite, B::Count> writes{ BufferWrite(c, B::Commands, commands),
					BufferWrite(c, B::DrawRecords, inputs.DrawRecords), BufferWrite(c, B::Counts, counts),
					BufferWrite(c, B::Instances, inputs.Instances), BufferWrite(c, B::Transforms, inputs.Transforms),
					BufferWrite(c, B::View, rs.View), BufferWrite(c, B::Scratch, rs.SortScratch),
					BufferWrite(c, B::SortedCommands, rs.SortedCommands), BufferWrite(c, B::SortedCounts, rs.SortedCounts) };
				table->WriteIfChanged(writes);
				auto& retained = static_cast<Rhi::DescriptorTable&>(c.Retain(std::move(table)));
				auto& list = c.Commands();
				list.BindComputePipeline(*pipeline);
				list.BindDescriptorTable(0, retained);
				// Bit 31: zero-fill every command (the draw has no count buffer).
				const std::uint32_t zeroFill = path == VisibilityDrawPath::IndirectCount ? 0u : 0x80000000u;
				const std::array<std::uint32_t, 4> constants{ transparentBin, first, capacity, rs.SortSize | zeroFill };
				list.PushConstants(Rhi::ShaderStageMask::Compute, 0, std::as_bytes(std::span(constants)));
				list.Dispatch(slots, 1, 1);
			});
	}

	// Transparent, blended over the opaque result.
	void ForwardPlusRenderer::RecordTransparent(Recording& r, ExternalGeometryPass layer) const
	{
		const bool mainLayer = layer == ExternalGeometryPass::Transparent;
		const bool engineDraws = mainLayer && r.Frame.EngineTransparent;
		auto& graph = r.Graph;
		const auto& frame = r.Frame;
		const auto& targets = r.Targets;
		auto& resources = r.Resources;
		auto& inputs = r.Inputs;
		const auto& name = r.Name;
		const std::uint32_t slots = r.Slots;
		const std::uint32_t width = r.Width;
		const std::uint32_t height = r.Height;
		const GraphTexture indirect = r.Indirect;
		const GraphTexture reflectance = r.Reflectance;
		const GraphTexture specular = r.Specular;
		const std::uint32_t capacity = r.Capacity;
		const auto path = r.Path;
		auto* bindless = r.Bindless;
		auto* sampler = r.Sampler;
		const ExternalSceneCopy scene = mainLayer ? r.Scene : ExternalSceneCopy{};
		const auto rs = r.Resources;
		const auto pass = graph.AddPass(
			name + (mainLayer ? " transparent" : " transparent before scene copy"), Rhi::QueueType::Graphics,
			[&](RenderGraphBuilder& b)
			{
				b.ParallelRecording(); // Records from its captures and the context only.
				DeclareDrawReads(b, inputs);
				DeclareExternal(b, frame.External, layer);

				for (const auto copy : { scene.Color, scene.Depth })
				{
					if (copy)
					{
						b.Read(*copy, S::ShaderRead);
					}
				}

				if (engineDraws)
				{
					b.Read(rs.SortedCommands, S::IndirectArgument);
					b.Read(rs.SortedCounts, S::IndirectArgument);
				}

				b.ReadWrite(targets.Color, S::ColorAttachment);

				if (targets.Outputs == ForwardPlusOutputs::All)
				{
					b.ReadWrite(indirect, S::ColorAttachment);
					b.ReadWrite(reflectance, S::ColorAttachment);
					b.ReadWrite(specular, S::ColorAttachment);
				}
				// The attachment layout is the writable one; the pipeline never writes depth.
				b.ReadWrite(targets.Depth, S::DepthStencilWrite);
			},
			[program = targets.Outputs == ForwardPlusOutputs::All ? desc.Transparent : desc.TransparentLean, label = name + " transparent", inputs, targets, indirect, reflectance, specular, rs, path,
				bindless, sampler, capacity, slots, width, height, external = frame.External, scene, layer, engineDraws,
				scissor = frame.Scissor.value_or(Rhi::ScissorRect{ 0, 0, width, height })](RenderCommandContext& c)
			{
				const auto tables = CreateDrawTables(c, inputs, *program.Layout, *sampler, label);
				std::array<Rhi::RenderingAttachmentDesc, 4> attachments{};
				attachments[0].View = &c.CreateView(targets.Color);

				if (targets.Outputs == ForwardPlusOutputs::All)
				{
					attachments[1].View = &c.CreateView(indirect);
					attachments[2].View = &c.CreateView(reflectance);
					attachments[3].View = &c.CreateView(specular);
				}

				for (auto& color : attachments)
				{
					color.Load = Rhi::LoadOp::Load;
				}

				const auto colors = std::span(attachments.data(), ForwardPlusTransparentTargetCount(targets.Outputs));

				Rhi::TextureViewDesc depthView;
				depthView.PixelFormat = CanonicalDepthFormat;
				const Rhi::DepthStencilAttachmentDesc depth{ &c.CreateView(targets.Depth, depthView), Rhi::LoadOp::Load,
					Rhi::StoreOp::Store, DepthClearValue(CanonicalDepthConvention), 0 };
				auto& list = c.Commands();
				list.BeginRendering({ colors, &depth, { width, height } });
				list.BindGraphicsPipeline(*program.Pipeline);
				list.SetViewport({ 0, 0, float(width), float(height) });
				list.SetScissor(scissor);
				for (std::uint32_t slot = 0; engineDraws && slot < slots; ++slot)
				{
					auto& sorted = c.Get(rs.SortedCommands);
					auto& sortedCounts = c.Get(rs.SortedCounts);
					list.BindDescriptorTable(0, *tables[slot]);
					list.BindDescriptorTable(ForwardPlusDrawBindings::BindlessSpace, *bindless);
					list.BindIndexBuffer(c.Get(inputs.IndexPages[slot]), 0, Rhi::IndexType::Uint32);
					const std::uint64_t offset = std::uint64_t(slot) * capacity * CommandBytes;

					if (path == VisibilityDrawPath::IndirectCount)
					{
						list.DrawIndexedIndirectCount(sorted, offset, sortedCounts, std::uint64_t(slot) * sizeof(std::uint32_t), capacity);
					}
					else
					{
						list.DrawIndexedIndirect(sorted, offset, capacity); // The sort zero-fills unused slots.
					}
				}

				RunExternal(c, external, layer, false, inputs, *sampler, bindless, width, height, targets.Samples, targets.Outputs, label, scene);
				list.EndRendering();
			});

		if (mainLayer)
		{
			resources.TransparentPass = pass;
		}
	}

} // namespace Swim::Render
