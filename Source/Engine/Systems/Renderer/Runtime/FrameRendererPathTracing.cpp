#include "Engine/Systems/Renderer/Runtime/FrameRendererImpl.h"

#include "Engine/Systems/Renderer/RHI/RhiRayTracing.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <unordered_map>

namespace Engine
{

	namespace
	{

		// PathTrace.slang's PathTraceView.
		struct PathTraceView
		{
			std::array<float, 16> InverseViewProjection{};
			std::array<float, 4> CameraPosition{};
			std::array<float, 4> Jitter{};
			std::array<float, 4> Ambient{};
			std::uint32_t Width = 0;
			std::uint32_t Height = 0;
			std::uint32_t Frame = 0;
			std::uint32_t MaxBounces = 0;
			std::uint32_t SamplesPerPixel = 1;
			std::uint32_t LightCandidates = 8;
			std::uint32_t Flags = 0;
			std::uint32_t DebugView = 0;
			float IndirectClamp = 0.0f;
			float SunAngularRadius = 0.0f;
			float RayDistance = 0.0f;
			float SkyIntensity = 1.0f;
			std::uint32_t MaxLightHistory = 20;
			std::uint32_t EnvironmentMip = 0;
			float RainRate = 0.0f;
			float RainSeconds = 0.0f;
			float TextureBias = 0.0f; // Added to the mip of what the camera sees: the upscaler sharpens it back.
			float CameraStep = 0.0f;  // How far the camera went since the last frame.
			float Reserved0 = 0.0f;
			float Reserved1 = 0.0f;
		};

		static_assert(sizeof(PathTraceView) == 192);

		struct AccumulateConstants
		{
			std::uint32_t Width = 0;
			std::uint32_t Height = 0;
			float MaxHistory = 1.0f;
			std::uint32_t Flags = 0;
			float CameraStep = 0.0f;
		};

		// PathTrace.slang's LightGuide. Which lights matter from here: of the hundreds along a road
		// a handful light what is on screen, and picking among all alike mostly picks the others
		// (in a tunnel, black with sparks). Words: how many picks, lights and last frame's lights;
		// the picks (rows, each as often as it matters); every light's chance; where each light of
		// the last frame is now, as rows move when lights come and go.
		std::vector<std::uint32_t> GuideLights(const R::GpuLightGraphResources& lights, const std::vector<std::uint64_t>& before, const RenderCamera& camera)
		{
			constexpr std::uint32_t Picks = 1024;
			constexpr float Everywhere = 0.3f; // This part of the picks is from all lights alike.
			const auto count = static_cast<std::uint32_t>(lights.LocalRows.size());
			std::vector<double> weights(count);
			double sum = 0.0;

			for (std::uint32_t i = 0; i < count; ++i)
			{
				const auto& light = lights.LocalRows[i];
				float squared = 0.0f;

				for (int k = 0; k < 3; ++k)
				{
					// What the camera looks at lies some way ahead of it.
					const float d = light.Position[k] - (camera.Position[k] + camera.Forward[k] * 12.0f);
					squared += d * d;
				}

				const double bright = 0.2126 * light.Color[0] + 0.7152 * light.Color[1] + 0.0722 * light.Color[2];
				weights[i] = std::max(bright, 0.0) / (squared + 100.0);
				sum += weights[i];
			}

			std::vector<std::uint32_t> out(4 + Picks + count + before.size());
			out[0] = count ? Picks : 0;
			out[1] = count;
			out[2] = static_cast<std::uint32_t>(before.size());
			std::uint32_t next = 0;
			double reached = 0.0;

			for (std::uint32_t i = 0; i < count; ++i)
			{
				reached += sum > 0.0 ? weights[i] / sum : 1.0 / count;
				const auto until = i + 1 == count ? Picks : std::min(static_cast<std::uint32_t>(reached * Picks + 0.5), Picks);
				const auto from = next;

				for (; next < until; ++next)
				{
					out[4 + next] = i;
				}

				const float chance = Everywhere / static_cast<float>(count) + (1.0f - Everywhere) * static_cast<float>(next - from) / Picks;
				out[4 + Picks + i] = std::bit_cast<std::uint32_t>(chance);
			}

			std::unordered_map<std::uint64_t, std::uint32_t> now;

			for (std::uint32_t i = 0; i < count; ++i)
			{
				now.emplace(lights.LocalOwners[i], i);
			}

			for (std::size_t i = 0; i < before.size(); ++i)
			{
				const auto found = now.find(before[i]);
				out[4 + Picks + count + i] = found == now.end() ? UINT32_MAX : found->second;
			}

			return out;
		}

		constexpr std::uint32_t FlagKeepRaster = 1u << 0;
		constexpr std::uint32_t FlagTemporalLights = 1u << 1;
		constexpr std::uint32_t FlagReference = 1u << 2;
		constexpr std::uint32_t FlagLightHistory = 1u << 3;
		constexpr std::uint32_t FlagVoxelSurfaceMaps = 1u << 4;

		std::optional<std::array<float, 16>> Inverse(const std::array<float, 16>& m)
		{
			std::array<double, 16> a{};
			std::array<double, 16> inv{};

			for (std::size_t i = 0; i < 16; ++i)
			{
				a[i] = m[i];
				inv[i] = (i % 5 == 0) ? 1.0 : 0.0;
			}

			for (std::size_t c = 0; c < 4; ++c)
			{
				std::size_t pivot = c;

				for (std::size_t r = c + 1; r < 4; ++r)
				{
					if (std::abs(a[r * 4 + c]) > std::abs(a[pivot * 4 + c]))
					{
						pivot = r;
					}
				}

				if (std::abs(a[pivot * 4 + c]) < 1.0e-20)
				{
					return std::nullopt;
				}

				for (std::size_t k = 0; k < 4; ++k)
				{
					std::swap(a[c * 4 + k], a[pivot * 4 + k]);
					std::swap(inv[c * 4 + k], inv[pivot * 4 + k]);
				}

				const double scale = 1.0 / a[c * 4 + c];

				for (std::size_t k = 0; k < 4; ++k)
				{
					a[c * 4 + k] *= scale;
					inv[c * 4 + k] *= scale;
				}

				for (std::size_t r = 0; r < 4; ++r)
				{
					if (r == c)
					{
						continue;
					}

					const double factor = a[r * 4 + c];

					for (std::size_t k = 0; k < 4; ++k)
					{
						a[r * 4 + k] -= factor * a[c * 4 + k];
						inv[r * 4 + k] -= factor * inv[c * 4 + k];
					}
				}
			}

			std::array<float, 16> out{};

			for (std::size_t i = 0; i < 16; ++i)
			{
				out[i] = static_cast<float>(inv[i]);
			}

			return out;
		}

		const RuntimeBinding& Named(const RuntimeComputeProgram& program, std::string_view name)
		{
			for (const auto& binding : program.Bindings)
			{
				if (binding.Name == name)
				{
					return binding;
				}
			}

			throw std::runtime_error("Path tracing: program has no binding " + std::string(name));
		}

		S::DescriptorWrite BufferAt(const RuntimeComputeProgram& program, std::string_view name, R::RenderCommandContext& c, R::GraphBuffer buffer)
		{
			const auto range = c.GetRange(buffer);
			S::DescriptorWrite write{};
			write.Binding = Named(program, name).Binding;
			write.BufferResource = range.Buffer;
			write.BufferOffset = range.Offset;
			write.BufferRange = range.Size;
			return write;
		}

		S::DescriptorWrite TextureAt(const RuntimeComputeProgram& program, std::string_view name, R::RenderCommandContext& c,
			R::GraphTexture texture, S::Format format, S::TextureAspect aspect = S::TextureAspect::Automatic,
			S::TextureViewDimension dimension = S::TextureViewDimension::Texture2D, std::uint32_t layers = 1)
		{
			S::TextureViewDesc view;
			view.Dimension = dimension;
			view.PixelFormat = format;
			view.Aspect = aspect;
			view.ArrayLayerCount = dimension == S::TextureViewDimension::TextureCube ? 6u : layers;
			S::DescriptorWrite write{};
			write.Binding = Named(program, name).Binding;
			write.TextureResource = &c.CreateView(texture, view);
			return write;
		}

		S::DescriptorWrite SamplerAt(const RuntimeComputeProgram& program, std::string_view name, S::Sampler& sampler)
		{
			S::DescriptorWrite write{};
			write.Binding = Named(program, name).Binding;
			write.SamplerResource = &sampler;
			return write;
		}

		bool Moved(const std::optional<std::array<float, 16>>& previous, const std::array<float, 16>& current)
		{
			if (!previous)
			{
				return true;
			}

			for (std::size_t i = 0; i < 16; ++i)
			{
				if (std::abs((*previous)[i] - current[i]) > 1.0e-5f * std::max(1.0f, std::abs(current[i])))
				{
					return true;
				}
			}

			return false;
		}

	} // namespace

	bool FrameRenderer::Impl::PathTracingActive(const RenderSettings& settings) const
	{
		return settings.Lighting == R::LightingTier::PathTraced && pathTracing.Error.empty() && device.GetRayTracing() &&
			shaders.Contains("PathTrace") && shaders.Contains("PathTraceAccumulate") && shaders.Contains("RtMeshImport");
	}

	void FrameRenderer::Impl::RecordPathTracing(const SceneInputs& in, R::GraphTexture color, R::GraphTexture depth)
	{
		auto& state = pathTracing;
		state.FrameGuides.reset();
		state.FrameDetail.reset();
		auto& graph = in.Graph;
		const auto& settings = in.Settings;
		const auto& pt = settings.PathTracing;

		if (!in.Environment)
		{
			return;
		}

		try
		{
			auto* rayTracing = device.GetRayTracing();

			if (!state.Scene)
			{
				state.Scene = std::make_unique<R::RtScene>(device, *rayTracing, pt);
				const auto bindlessSpace = R::ForwardPlusBindlessSpace(desc.BindlessTextures, desc.BindlessSamplers);
				state.Import = std::make_unique<RuntimeComputeProgram>(shaders.LoadCompute("RtMeshImport"));
				state.Trace = std::make_unique<RuntimeComputeProgram>(shaders.LoadCompute("PathTrace", { &bindlessSpace, 1 }));
				state.Accumulate = std::make_unique<RuntimeComputeProgram>(shaders.LoadCompute("PathTraceAccumulate"));

				if (shaders.Contains("PathTraceDetail") && shaders.Contains("PathTraceDetailApply"))
				{
					state.Detail = std::make_unique<RuntimeComputeProgram>(shaders.LoadCompute("PathTraceDetail"));
					state.DetailApply = std::make_unique<RuntimeComputeProgram>(shaders.LoadCompute("PathTraceDetailApply"));
				}
			}

			auto& rt = *state.Scene;
			rt.BeginFrame(pt, in.Input.Camera.Cut);
			rt.AddGpuScene(*scene, in.Scene.RowCount, *geometry, *materialTable);

			// Lives until Record has run the fills that use it.
			RenderFeatureContext featureContext(graph, RenderFeatureStage::BeforeTemporal, in.FeatureView, settings, color, depth, FeatureServices());

			for (const auto& feature : in.Features)
			{
				if (feature && feature->Enabled)
				{
					feature->PrepareRayTracing(rt, featureContext);
				}
			}

			const auto frameRt = rt.Record(graph, in.Geometry, *state.Import->Pipeline, *state.Import->Layout, state.Import->Space);
			const auto rtStats = rt.GetStats();
			in.Stats.RtInstances = rtStats.Instances;
			in.Stats.RtGeometries = rtStats.Geometries;
			in.Stats.RtBuilds = rtStats.BuildsThisFrame;
			in.Stats.RtBlasBytes = rtStats.BlasBytes;
			in.Stats.RtPoolBytes = rtStats.PoolVertexBytes + rtStats.PoolIndexBytes;

			if (!frameRt.Tlas || !frameRt.Records || !frameRt.BuildPass)
			{
				return;
			}

			const auto width = in.Width;
			const auto height = in.Height;

			if (state.Width != width || state.Height != height)
			{
				for (std::size_t i = 0; i < 2; ++i)
				{
					S::TextureDesc texture;
					texture.Extent = { width, height, 1 };
					texture.PixelFormat = S::Format::RGBA16Float;
					texture.Usage = S::TextureUsage::Sampled | S::TextureUsage::Storage;
					texture.DebugName = "Path trace history";
					state.History[i] = device.CreateTexture(texture);
					texture.DebugName = "Path trace surface";
					state.Surfaces[i] = device.CreateTexture(texture);
					state.Reservoirs[i] = device.CreateBuffer({ std::uint64_t(width) * height * 16, S::BufferUsage::Storage,
						S::MemoryPreference::DeviceLocal, "Path trace reservoirs" });

					if (!state.History[i] || !state.Surfaces[i] || !state.Reservoirs[i])
					{
						throw std::runtime_error("cannot allocate the history targets");
					}
				}

				state.Initialized = {};
				state.Width = width;
				state.Height = height;
				state.HistoryValid = false;
			}

			const bool moved = Moved(state.PreviousViewProjection, in.ViewProjection) || in.Input.Camera.Cut;
			// From the camera, not from the world's origin: a kilometre out a world position has too few
			// digits left to aim a ray at a pixel.
			auto turn = in.Input.Camera.View;
			turn[3] = turn[7] = turn[11] = 0.0f;
			const auto inverse = Inverse(R::MultiplyRowMajor(in.Input.Camera.Projection, turn));

			if (!inverse)
			{
				return;
			}

			const auto current = state.Current;
			const auto previous = 1u - current;
			const bool history = state.HistoryValid && state.Initialized[previous] && !in.Input.Camera.Cut && pt.Accumulate;

			PathTraceView view;
			view.InverseViewProjection = *inverse;
			const auto& camera = in.Input.Camera;
			view.CameraPosition = { camera.Position[0], camera.Position[1], camera.Position[2], settings.EnvironmentRotation };
			view.Jitter = { in.Jitter[0], in.Jitter[1], settings.Rain.Wetness, settings.Rain.Puddles };
			view.RainRate = settings.Rain.Rate;
			view.RainSeconds = static_cast<float>(std::fmod(std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(), 3600.0));
			view.Ambient = { settings.Ambient[0], settings.Ambient[1], settings.Ambient[2], settings.EnvironmentIntensity };
			view.Width = width;
			view.Height = height;
			view.Frame = state.Frame++;
			view.MaxBounces = pt.MaxBounces;
			view.SamplesPerPixel = pt.SamplesPerPixel;
			view.LightCandidates = pt.LightCandidates;
			view.Flags = (pt.KeepRasterWhereMissing ? FlagKeepRaster : 0u) | (pt.TemporalLightReuse ? FlagTemporalLights : 0u) |
				(pt.ReferenceMode ? FlagReference : 0u) | (history && pt.TemporalLightReuse ? FlagLightHistory : 0u);
			view.DebugView = static_cast<std::uint32_t>(pt.Debug);
			view.IndirectClamp = pt.IndirectClamp;
			view.SunAngularRadius = pt.SunAngularRadius;
			view.RayDistance = pt.RayDistance;
			view.SkyIntensity = pt.SkyIntensity;
			view.MaxLightHistory = pt.MaxLightHistory;

			if (in.Upscale && in.Upscale->Active && in.Upscale->OutputWidth > 0)
			{
				view.TextureBias = std::log2(static_cast<float>(width) / static_cast<float>(in.Upscale->OutputWidth)) - 0.5f;
			}

			if (state.PreviousCamera && !camera.Cut)
			{
				const auto& was = *state.PreviousCamera;
				view.CameraStep = std::hypot(camera.Position[0] - was[0], camera.Position[1] - was[1], camera.Position[2] - was[2]);
			}

			const auto guide = GuideLights(in.Lights, state.LightOwners, camera);
			const auto guideBuffer = graph.CreateUpload(std::as_bytes(std::span(guide)), "Path trace light guide", S::BufferUsage::Storage, 16, sizeof(std::uint32_t));

			const auto palette = rt.GetVoxelPalette();
			const R::RtPaletteEntry defaultEntry{};
			const auto paletteBytes = palette.empty() ? std::as_bytes(std::span(&defaultEntry, 1)) : std::as_bytes(palette);
			const auto paletteBuffer = graph.CreateUpload(paletteBytes, "Path trace palette", S::BufferUsage::Storage, 16, sizeof(R::RtPaletteEntry));

			// The voxel texture arrays: the provider's (this frame's graph), or a 1x1 stand-in.
			struct VoxelArray
			{
				R::GraphTexture Texture{};
				S::Format Format = S::Format::RGBA8Unorm;
				std::uint32_t Layers = 1;
			};

			std::optional<R::GraphTexture> voxelStandIn;
			const auto resolveVoxel = [&](std::optional<R::GraphTexture> provided)
			{
				if (!provided || provided->Graph != depth.Graph)
				{
					if (!voxelStandIn)
					{
						S::TextureDesc standIn;
						standIn.Extent = { 1, 1, 1 };
						standIn.PixelFormat = S::Format::RGBA8Unorm;
						standIn.Usage = S::TextureUsage::Sampled | S::TextureUsage::TransferDestination;
						standIn.DebugName = "Path trace voxel stand-in";
						voxelStandIn = graph.CreateTexture(standIn);
						constexpr std::uint32_t white = 0xFFFFFFFFu;
						R::AddTextureUpload(
							graph, "Path trace voxel stand-in", std::as_bytes(std::span(&white, 1)), *voxelStandIn, { 0, {}, {}, { 1, 1, 1 } });
					}

					return VoxelArray{ *voxelStandIn, S::Format::RGBA8Unorm, 1 };
				}

				const auto& desc = graph.GetDesc(*provided);
				return VoxelArray{ *provided, desc.PixelFormat, desc.ArrayLayers };
			};
			const bool surfaceMaps = rt.GetVoxelSurface() && rt.GetVoxelSurface()->Graph == depth.Graph && rt.GetVoxelNormal() &&
				rt.GetVoxelNormal()->Graph == depth.Graph;
			const auto voxelAlbedo = resolveVoxel(rt.GetVoxelTextures());
			const auto voxelSurface = resolveVoxel(surfaceMaps ? rt.GetVoxelSurface() : std::nullopt);
			const auto voxelNormal = resolveVoxel(surfaceMaps ? rt.GetVoxelNormal() : std::nullopt);

			if (surfaceMaps)
			{
				view.Flags |= FlagVoxelSurfaceMaps;
			}

			const auto viewBuffer =
				graph.CreateUpload(std::as_bytes(std::span(&view, 1)), "Path trace view", S::BufferUsage::Storage, 16, sizeof(PathTraceView));

			if (!in.Targets.Velocity)
			{
				throw std::runtime_error("the raster pass wrote no motion vectors");
			}

			// Before the first frame has written them, the previous history and surface are this
			// frame's own (the shaders ignore them while the history is invalid).
			const bool previousReady = state.Initialized[previous];
			const auto historyOut = graph.ImportTexture(*state.History[current], S::ResourceState::Undefined);
			const auto surfaceOut = graph.ImportTexture(*state.Surfaces[current], S::ResourceState::Undefined);
			std::optional<R::GraphTexture> historyPrevious;
			std::optional<R::GraphTexture> surfacePrevious;

			if (previousReady)
			{
				historyPrevious = graph.ImportTexture(*state.History[previous], S::ResourceState::ShaderRead);
				surfacePrevious = graph.ImportTexture(*state.Surfaces[previous], S::ResourceState::ShaderRead);
				graph.Export(*historyPrevious, S::ResourceState::ShaderRead);
				graph.Export(*surfacePrevious, S::ResourceState::ShaderRead);
			}

			const auto reservoirsIn = graph.ImportBuffer(*state.Reservoirs[previous], S::ResourceState::ShaderRead);
			const auto reservoirsOut = graph.ImportBuffer(*state.Reservoirs[current], S::ResourceState::ShaderRead);
			graph.Export(historyOut, S::ResourceState::ShaderRead);
			graph.Export(surfaceOut, S::ResourceState::ShaderRead);

			graph.Export(reservoirsIn, S::ResourceState::ShaderRead);
			graph.Export(reservoirsOut, S::ResourceState::ShaderRead);

			S::TextureDesc target;
			target.Extent = { width, height, 1 };
			target.PixelFormat = S::Format::RGBA16Float;
			target.Usage = S::TextureUsage::Sampled | S::TextureUsage::Storage;
			target.DebugName = "Path trace radiance";
			const auto radiance = graph.CreateTexture(target);
			target.DebugName = "Path trace diffuse albedo";
			const auto albedo = graph.CreateTexture(target);
			target.DebugName = "Path trace specular albedo";
			const auto specularAlbedo = graph.CreateTexture(target);
			target.DebugName = "Path trace normal roughness";
			const auto normalRoughness = graph.CreateTexture(target);
			target.DebugName = "Path trace specular hit distance";
			target.PixelFormat = S::Format::R16Float;
			const auto specularHitDistance = graph.CreateTexture(target);
			const auto velocity = *in.Targets.Velocity;

			if (!in.Targets.Normal)
			{
				throw std::runtime_error("the raster pass wrote no normals");
			}

			const auto rasterNormal = *in.Targets.Normal;
			const auto colorFormat = graph.GetDesc(color).PixelFormat;
			const auto normalFormat = graph.GetDesc(rasterNormal).PixelFormat;
			const auto velocityFormat = graph.GetDesc(velocity).PixelFormat;
			const auto depthFormat = graph.GetDesc(depth).PixelFormat;
			const auto& environment = *in.Environment;
			const auto& lights = in.Lights;
			const auto materialsBuffer = in.Materials.Materials;
			const auto buildPass = *frameRt.BuildPass;
			const auto* trace = state.Trace.get();
			auto* bindlessTable = &bindless->GetTable();
			auto* linear = linearClamp.get();
			auto* point = pointRepeat.get();
			const auto* tlas = frameRt.Tlas;
			auto* records = const_cast<S::Buffer*>(frameRt.Records);
			const auto recordBytes = frameRt.RecordBytes;
			const auto rtVertices = frameRt.Vertices;
			const auto rtIndices = frameRt.Indices;

			graph.AddPass(
				"Path trace", S::QueueType::Compute,
				[&](R::RenderGraphBuilder& b)
				{
					b.DependsOn(buildPass);
					b.Read(rtVertices, S::ResourceState::ShaderRead);
					b.Read(rtIndices, S::ResourceState::ShaderRead);
					b.Read(materialsBuffer, S::ResourceState::ShaderRead);
					b.Read(lights.Lights, S::ResourceState::ShaderRead);
					b.Read(lights.Header, S::ResourceState::ShaderRead);
					b.Read(environment.Prefiltered, S::ResourceState::ShaderRead);
					b.Read(depth, S::ResourceState::ShaderRead);

					b.Read(velocity, S::ResourceState::ShaderRead);
					b.Read(color, S::ResourceState::ShaderRead);
					b.Read(rasterNormal, S::ResourceState::ShaderRead);

					b.Read(viewBuffer, S::ResourceState::ShaderRead);
					b.Read(guideBuffer, S::ResourceState::ShaderRead);
					b.Read(paletteBuffer, S::ResourceState::ShaderRead);

					b.Read(voxelAlbedo.Texture, S::ResourceState::ShaderRead);

					for (const auto picture : frameLiveTextures)
					{
						b.Read(picture, S::ResourceState::ShaderRead); // Screens: sampled through the bindless table.
					}

					if (surfaceMaps)
					{
						b.Read(voxelSurface.Texture, S::ResourceState::ShaderRead);
						b.Read(voxelNormal.Texture, S::ResourceState::ShaderRead);
					}
					else if (voxelStandIn && voxelStandIn->Index != voxelAlbedo.Texture.Index)
					{
						b.Read(*voxelStandIn, S::ResourceState::ShaderRead);
					}

					b.Read(reservoirsIn, S::ResourceState::ShaderRead);
					b.Write(reservoirsOut, S::ResourceState::ShaderWrite);
					b.Write(radiance, S::ResourceState::ShaderWrite);
					b.Write(surfaceOut, S::ResourceState::ShaderWrite);
					b.Write(albedo, S::ResourceState::ShaderWrite);
					b.Write(specularAlbedo, S::ResourceState::ShaderWrite);
					b.Write(normalRoughness, S::ResourceState::ShaderWrite);
					b.Write(specularHitDistance, S::ResourceState::ShaderWrite);
				},
				[=](R::RenderCommandContext& c)
				{
					const auto& p = *trace;
					auto table = c.CreateDescriptorTable({ p.Layout.get(), p.Space, 0, "Path trace" });

					if (!table)
					{
						throw std::runtime_error("Path trace descriptor table could not be created");
					}

					S::DescriptorWrite scene{};
					scene.Binding = Named(p, "Scene").Binding;
					scene.AccelerationStructureResource = tlas;
					S::DescriptorWrite instances{};
					instances.Binding = Named(p, "RtInstances").Binding;
					instances.BufferResource = records;
					instances.BufferRange = recordBytes;
					const auto voxelAt = [&](const char* name, const VoxelArray& array)
					{
						return TextureAt(
							p, name, c, array.Texture, array.Format, S::TextureAspect::Automatic, S::TextureViewDimension::Texture2DArray, array.Layers);
					};
					const auto voxel = voxelAt("VoxelTextures", voxelAlbedo);

					const std::array<S::DescriptorWrite, 28> writes{ BufferAt(p, "LightGuide", c, guideBuffer), voxelAt("VoxelSurface", voxelSurface), voxelAt("VoxelNormal", voxelNormal), scene, BufferAt(p, "RtVertices", c, rtVertices),
						BufferAt(p, "RtIndices", c, rtIndices), instances, BufferAt(p, "Materials", c, materialsBuffer),
						BufferAt(p, "Lights", c, lights.Lights), BufferAt(p, "LightHeader", c, lights.Header),
						TextureAt(p, "Environment", c, environment.Prefiltered, S::Format::RGBA16Float, S::TextureAspect::Automatic,
							S::TextureViewDimension::TextureCube),
						SamplerAt(p, "LinearSampler", *linear), SamplerAt(p, "PointSampler", *point),
						TextureAt(p, "Depth", c, depth, depthFormat, S::TextureAspect::Depth),
						TextureAt(p, "Velocity", c, velocity, velocityFormat),
						BufferAt(p, "Views", c, viewBuffer), voxel, BufferAt(p, "Palette", c, paletteBuffer),
						BufferAt(p, "PreviousReservoirs", c, reservoirsIn), BufferAt(p, "Reservoirs", c, reservoirsOut),
						TextureAt(p, "Radiance", c, radiance, S::Format::RGBA16Float), TextureAt(p, "Surface", c, surfaceOut, S::Format::RGBA16Float),
						TextureAt(p, "DiffuseAlbedo", c, albedo, S::Format::RGBA16Float),
						TextureAt(p, "SpecularAlbedo", c, specularAlbedo, S::Format::RGBA16Float),
						TextureAt(p, "NormalRoughness", c, normalRoughness, S::Format::RGBA16Float),
						TextureAt(p, "SpecularHitDistance", c, specularHitDistance, S::Format::R16Float),
						TextureAt(p, "RasterColor", c, color, colorFormat), TextureAt(p, "RasterNormal", c, rasterNormal, normalFormat) };
					table->WriteIfChanged(writes);
					auto& retained = static_cast<S::DescriptorTable&>(c.Retain(std::move(table)));
					auto& list = c.Commands();
					list.BindComputePipeline(*p.Pipeline);
					list.BindDescriptorTable(p.Space, retained);
					list.BindDescriptorTable(R::ForwardPlusDrawBindings::BindlessSpace, *bindlessTable);
					list.Dispatch((width + 7) / 8, (height + 7) / 8, 1);
				});

			// The voxel textures traced again at the output size, after the upscaler.
			if (state.Detail && in.Upscale && in.Upscale->Active && pt.TexelDetail > 0.0f && pt.Debug == R::PathTracingDebugView::None &&
				voxelAlbedo.Texture.Index != (voxelStandIn ? voxelStandIn->Index : ~0u))
			{
				PathTracingState::DetailScene detail;
				detail.Graph = depth.Graph;
				detail.Tlas = tlas;
				detail.Records = records;
				detail.RecordBytes = recordBytes;
				detail.BuildPass = buildPass;
				detail.Vertices = rtVertices;
				detail.Indices = rtIndices;
				detail.Palette = paletteBuffer;
				detail.Voxel = voxelAlbedo.Texture;
				detail.VoxelFormat = voxelAlbedo.Format;
				detail.VoxelLayers = voxelAlbedo.Layers;
				detail.InverseViewProjection = *inverse;
				detail.Camera = view.CameraPosition;
				detail.Strength = std::min(pt.TexelDetail, 1.0f);
				// The projection's vertical scale (row-major clip = M * v) is 1 / tan(half the fov).
				const auto& m = in.ViewProjection;
				const float scale = std::sqrt(m[4] * m[4] + m[5] * m[5] + m[6] * m[6]);
				detail.Magnify = std::clamp(scale * 0.7f, 1.0f, 2.0f);
				state.FrameDetail = detail;
			}

			AccumulateConstants constants;
			constants.Width = width;
			constants.Height = height;
			constants.CameraStep = view.CameraStep;
			constants.MaxHistory = static_cast<float>(pt.ReferenceMode ? 1u << 20 : (moved ? pt.MaxHistoryMoving : pt.MaxHistory));
			constants.Flags = (history ? 1u : 0u) | (moved ? 2u : 0u) |
				(pt.Debug == R::PathTracingDebugView::HistoryLength ? 4u : 0u);

			if (pt.Debug != R::PathTracingDebugView::None && pt.Debug != R::PathTracingDebugView::HistoryLength)
			{
				constants.Flags &= ~1u; // Debug views show one frame.
			}

			// Ray reconstruction denoises the single frame as the upscaler resolves it.
			const auto* upscaler = in.Upscale && in.Upscale->Active ? in.Upscale->Upscaler : nullptr;
			const bool denoise = upscaler && pt.RayReconstruction && pt.Debug == R::PathTracingDebugView::None &&
				upscaler->GetCapabilities().RayReconstruction;

			if (denoise)
			{
				constants.Flags = 8u;
				state.FrameGuides = PathTracingState::Guides{ radiance.Graph, albedo, specularAlbedo, normalRoughness, specularHitDistance, historyOut };
			}

			const auto* accumulate = state.Accumulate.get();
			graph.AddPass(
				"Path trace accumulate", S::QueueType::Compute,
				[&](R::RenderGraphBuilder& b)
				{
					b.Read(radiance, S::ResourceState::ShaderRead);
					b.Read(surfaceOut, S::ResourceState::ShaderRead);
					b.Read(velocity, S::ResourceState::ShaderRead);
					if (historyPrevious)
					{
						b.Read(*historyPrevious, S::ResourceState::ShaderRead);
						b.Read(*surfacePrevious, S::ResourceState::ShaderRead);
					}

					b.Write(historyOut, S::ResourceState::ShaderWrite);
					b.ReadWrite(color, S::ResourceState::ShaderWrite);
				},
				[=](R::RenderCommandContext& c)
				{
					const auto& p = *accumulate;
					auto table = c.CreateDescriptorTable({ p.Layout.get(), p.Space, 0, "Path trace accumulate" });

					if (!table)
					{
						throw std::runtime_error("Path trace accumulate descriptor table could not be created");
					}

					const std::array<S::DescriptorWrite, 8> writes{ TextureAt(p, "Radiance", c, radiance, S::Format::RGBA16Float),
						TextureAt(p, "Surface", c, surfaceOut, S::Format::RGBA16Float),
						TextureAt(p, "Velocity", c, velocity, velocityFormat),
						TextureAt(p, "History", c, historyPrevious ? *historyPrevious : radiance, S::Format::RGBA16Float),
						TextureAt(p, "HistorySurface", c, surfacePrevious ? *surfacePrevious : surfaceOut, S::Format::RGBA16Float),
						TextureAt(p, "OutHistory", c, historyOut, S::Format::RGBA16Float),
						TextureAt(p, "Color", c, color, S::Format::RGBA16Float), SamplerAt(p, "LinearSampler", *linear) };
					table->WriteIfChanged(writes);
					auto& retained = static_cast<S::DescriptorTable&>(c.Retain(std::move(table)));
					auto& list = c.Commands();
					list.BindComputePipeline(*p.Pipeline);
					list.BindDescriptorTable(p.Space, retained);
					list.PushConstants(S::ShaderStageMask::Compute, 0, std::as_bytes(std::span(&constants, 1)));
					list.Dispatch((width + 7) / 8, (height + 7) / 8, 1);
				});

			graph.OnAbandoned(
				[this, current]
				{
					pathTracing.Initialized[current] = false;
					pathTracing.HistoryValid = false;
				});
			state.Initialized[current] = true;
			state.HistoryValid = true;
			state.Current = previous;
			state.PreviousViewProjection = in.ViewProjection;
			state.PreviousCamera = camera.Position;
			state.LightOwners = in.Lights.LocalOwners;
			in.Stats.PathTraced = true;
			in.Stats.PathTracingDenoised = denoise;
		}
		catch (const std::exception& error)
		{
			state.Error = error.what();
			std::cerr << "[Render] Path tracing disabled: " << state.Error << '\n';
		}
	}

	R::GraphTexture FrameRenderer::Impl::RecordTexelDetail(R::RenderGraph& graph, R::GraphTexture color, R::GraphTexture depth, std::uint32_t width,
		std::uint32_t height, std::uint32_t renderWidth)
	{
		auto& state = pathTracing;
		const auto detail = state.FrameDetail;
		state.FrameDetail.reset();

		if (!detail || detail->Graph != color.Graph || !state.Detail || !state.DetailApply || width == 0 || height == 0)
		{
			return color;
		}

		struct DetailConstants
		{
			std::array<float, 16> InverseViewProjection{};
			std::array<float, 4> CameraPosition{};
			std::uint32_t Width = 0;
			std::uint32_t Height = 0;
			std::uint32_t Reserved0 = 0;
			std::uint32_t Reserved1 = 0;
		};

		struct ApplyConstants
		{
			std::uint32_t Width = 0;
			std::uint32_t Height = 0;
			float Sigma = 1.0f;
			float Strength = 1.0f;
		};

		DetailConstants trace;
		trace.InverseViewProjection = detail->InverseViewProjection;
		trace.CameraPosition = detail->Camera;
		trace.Width = width;
		trace.Height = height;
		ApplyConstants apply;
		apply.Width = width;
		apply.Height = height;
		// About one render pixel (what the upscaled frame's textures are blurred by), wider as the
		// view narrows: zoom magnifies the denoiser's wobble along with everything else.
		apply.Sigma = (0.5f * static_cast<float>(width) / static_cast<float>(std::max(renderWidth, 1u)) + 0.25f) * detail->Magnify;
		apply.Strength = detail->Strength;

		S::TextureDesc target;
		target.Extent = { width, height, 1 };
		target.PixelFormat = S::Format::RGBA32Float;
		target.Usage = S::TextureUsage::Sampled | S::TextureUsage::Storage;
		target.DebugName = "Texel detail albedo";
		const auto albedo = graph.CreateTexture(target);
		auto outputDesc = graph.GetDesc(color);
		outputDesc.DebugName = "Upscaled color with texel detail";
		const auto output = graph.CreateTexture(outputDesc);
		const auto depthFormat = graph.GetDesc(depth).PixelFormat;
		const auto colorFormat = outputDesc.PixelFormat;
		const auto* program = state.Detail.get();
		const auto* applyProgram = state.DetailApply.get();
		auto* point = pointRepeat.get();
		const auto d = *detail;

		graph.AddPass(
			"Texel detail", S::QueueType::Compute,
			[&](R::RenderGraphBuilder& b)
			{
				b.DependsOn(d.BuildPass);
				b.Read(d.Vertices, S::ResourceState::ShaderRead);
				b.Read(d.Indices, S::ResourceState::ShaderRead);
				b.Read(d.Palette, S::ResourceState::ShaderRead);
				b.Read(d.Voxel, S::ResourceState::ShaderRead);
				b.Read(depth, S::ResourceState::ShaderRead);
				b.Write(albedo, S::ResourceState::ShaderWrite);
			},
			[=](R::RenderCommandContext& c)
			{
				const auto& p = *program;
				auto table = c.CreateDescriptorTable({ p.Layout.get(), p.Space, 0, "Texel detail" });

				if (!table)
				{
					throw std::runtime_error("Texel detail descriptor table could not be created");
				}

				S::DescriptorWrite scene{};
				scene.Binding = Named(p, "Scene").Binding;
				scene.AccelerationStructureResource = d.Tlas;
				S::DescriptorWrite instances{};
				instances.Binding = Named(p, "RtInstances").Binding;
				instances.BufferResource = const_cast<S::Buffer*>(d.Records);
				instances.BufferRange = d.RecordBytes;
				const std::array<S::DescriptorWrite, 9> writes{ scene, BufferAt(p, "RtVertices", c, d.Vertices), BufferAt(p, "RtIndices", c, d.Indices),
					instances, BufferAt(p, "Palette", c, d.Palette),
					TextureAt(p, "VoxelTextures", c, d.Voxel, d.VoxelFormat, S::TextureAspect::Automatic, S::TextureViewDimension::Texture2DArray,
						d.VoxelLayers),
					SamplerAt(p, "PointSampler", *point), TextureAt(p, "Depth", c, depth, depthFormat, S::TextureAspect::Depth),
					TextureAt(p, "Albedo", c, albedo, S::Format::RGBA32Float) };
				table->WriteIfChanged(writes);
				auto& retained = static_cast<S::DescriptorTable&>(c.Retain(std::move(table)));
				auto& list = c.Commands();
				list.BindComputePipeline(*p.Pipeline);
				list.BindDescriptorTable(p.Space, retained);
				list.PushConstants(S::ShaderStageMask::Compute, 0, std::as_bytes(std::span(&trace, 1)));
				list.Dispatch((width + 7) / 8, (height + 7) / 8, 1);
			});

		graph.AddPass(
			"Texel detail apply", S::QueueType::Compute,
			[&](R::RenderGraphBuilder& b)
			{
				b.Read(albedo, S::ResourceState::ShaderRead);
				b.Read(color, S::ResourceState::ShaderRead);
				b.Write(output, S::ResourceState::ShaderWrite);
			},
			[=](R::RenderCommandContext& c)
			{
				const auto& p = *applyProgram;
				auto table = c.CreateDescriptorTable({ p.Layout.get(), p.Space, 0, "Texel detail apply" });

				if (!table)
				{
					throw std::runtime_error("Texel detail apply descriptor table could not be created");
				}

				const std::array<S::DescriptorWrite, 3> writes{ TextureAt(p, "Albedo", c, albedo, S::Format::RGBA32Float),
					TextureAt(p, "Color", c, color, colorFormat), TextureAt(p, "Output", c, output, colorFormat) };
				table->WriteIfChanged(writes);
				auto& retained = static_cast<S::DescriptorTable&>(c.Retain(std::move(table)));
				auto& list = c.Commands();
				list.BindComputePipeline(*p.Pipeline);
				list.BindDescriptorTable(p.Space, retained);
				list.PushConstants(S::ShaderStageMask::Compute, 0, std::as_bytes(std::span(&apply, 1)));
				list.Dispatch((width + 7) / 8, (height + 7) / 8, 1);
			});
		return output;
	}

} // namespace Engine
