#include "Engine/Systems/Renderer/Runtime/FrameRendererImpl.h"
#include "Engine/Systems/Renderer/Runtime/PipelineCheck.h"

#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

// The views through portals (RenderPortals.h). Each one is an opaque Forward+ render of the
// scene from the camera carried across the link. Deeper views are recorded first, and the
// openings are drawn into their parent's opaque pass sampling them, so ordinary depth testing
// decides what covers an opening at every level.
namespace Engine
{

	using namespace FrameRendererDetail;

	namespace
	{

		constexpr float ClipOffset = 0.003f;		// The clip plane sits just in front of the exit's surface.
		constexpr float MinClipDistance = 0.05f;	// Nearer the exit than this, the plain near plane is used.
		constexpr float FullscreenDistance = 0.35f; // Nearer than this, an opening's quad could be near-clipped.

		// PortalSurface.slang's PortalRecord.
		struct PortalRecord
		{
			glm::vec3 Position;
			float Open;
			glm::vec3 Right;
			float HalfWidth;
			glm::vec3 Up;
			float HalfHeight;
			glm::vec3 Normal;
			float HasView;
			glm::vec3 Color;
			float Ripple;
			glm::vec3 Accent;
			float Time;
			glm::vec2 Viewport; // Of the view the opening is drawn in.
			glm::vec2 Reserved;
		};

		static_assert(sizeof(PortalRecord) == 112);

		struct PortalDrawConstants
		{
			std::uint32_t Index = 0;
			std::uint32_t Fullscreen = 0;
			std::uint32_t Count = 0; // Of the records.
			std::uint32_t Reserved = 0;
		};

		struct PortalDraw
		{
			PortalDrawConstants Constants;
			R::GraphTexture Scene;
			R::GraphTexture Velocity;
		};

		struct PortalShared
		{
			RenderFeatureView View;
			RenderFeatureContext::Services Services;
		};

		glm::vec3 ToVec3(const std::array<float, 3>& v)
		{
			return { v[0], v[1], v[2] };
		}

		std::array<float, 3> ToArray(const glm::vec3& v)
		{
			return { v.x, v.y, v.z };
		}

		glm::mat4 FromRowMajor(const std::array<float, 16>& m)
		{
			return glm::transpose(glm::make_mat4(m.data()));
		}

		std::array<float, 16> RowMajor(const glm::mat4& m)
		{
			std::array<float, 16> rows{};

			for (int row = 0; row < 4; ++row)
			{
				for (int column = 0; column < 4; ++column)
				{
					rows[row * 4 + column] = m[column][row];
				}
			}

			return rows;
		}

		// A portal's frame as a matrix; turned: facing into the surface.
		glm::mat4 PortalMatrix(const RenderPortal& portal, bool turned)
		{
			const float side = turned ? -1.0f : 1.0f;
			return glm::mat4(glm::vec4(ToVec3(portal.Right) * side, 0.0f), glm::vec4(ToVec3(portal.Up), 0.0f),
				glm::vec4(ToVec3(portal.Normal) * side, 0.0f), glm::vec4(ToVec3(portal.Position), 1.0f));
		}

		// Puts the near plane of a reverse-Z projection on a view-space plane (positive in front
		// of it). The far side keeps depth above zero everywhere in the frustum.
		void SetNearPlane(glm::mat4& projection, const glm::vec4& plane)
		{
			float steepest = 0.0f;

			for (float x : { -1.0f, 1.0f })
			{
				for (float y : { -1.0f, 1.0f })
				{
					const glm::vec3 corner(x / projection[0][0], y / projection[1][1], -1.0f);
					steepest = std::max(steepest, glm::dot(glm::vec3(plane), corner));
				}
			}

			if (steepest <= 1.0e-4f)
			{
				return; // Looking away from it: nothing in front is visible.
			}

			const float scale = 0.999f / steepest;

			for (int column = 0; column < 4; ++column)
			{
				projection[column][2] = projection[column][3] - scale * plane[column];
			}
		}

	} // namespace

	struct FrameRenderer::Impl::PortalView
	{
		glm::mat4 View{ 1.0f };
		glm::mat4 Projection{ 1.0f }; // Without the exit's clip plane.
		glm::mat4 ViewProjection{ 1.0f };
		glm::mat4 PreviousViewProjection{ 1.0f };
		glm::vec3 Position{ 0.0f };
		glm::vec4 Bounds{ -1.0f, -1.0f, 1.0f, 1.0f }; // NDC min, max: what of the view is visible.
		std::uint32_t Exit = UINT32_MAX;			  // The portal it looks out of.
		std::uint32_t Depth = 0;
	};

	struct FrameRenderer::Impl::PortalPass
	{
		const SceneInputs& In;
		const ScenePasses& Scene;
		std::shared_ptr<const PortalShared> Shared;
		R::GraphTexture Empty;
		std::uint32_t ViewsLeft = 0;
	};

	void FrameRenderer::Impl::RecordPortals(const SceneInputs& in, ScenePasses& out)
	{
		in.Stats.PortalViews = 0;

		if (portals.Portals.empty() || portalsFailed)
		{
			return;
		}

		const auto empty = CreateTarget(in.Graph, 1, 1, "", S::Format::RGBA8Unorm,
			S::TextureUsage::Sampled | S::TextureUsage::TransferDestination, "No portal view");
		static const std::array<std::uint8_t, 4> black{ 0, 0, 0, 255 };
		R::AddTextureUpload(in.Graph, "No portal view", std::as_bytes(std::span(black)), empty, { 0, {}, {}, { 1, 1, 1 } });

		const auto& camera = in.Input.Camera;
		PortalView main;
		main.View = FromRowMajor(camera.View);
		main.Projection = FromRowMajor(camera.Projection);
		main.ViewProjection = main.Projection * main.View;
		main.PreviousViewProjection = previousViewProjection ? FromRowMajor(*previousViewProjection) : main.ViewProjection;
		main.Position = ToVec3(camera.Position);
		PortalPass pass{ in, out, std::make_shared<const PortalShared>(PortalShared{ in.FeatureView, FeatureServices() }), empty,
			portals.MaxViews };
		out.Forward.External.push_back(DrawPortals(pass, main, in.Width, in.Height));
		in.Stats.PortalViews = portals.MaxViews - pass.ViewsLeft;
	}

	R::ExternalGeometryDraws FrameRenderer::Impl::DrawPortals(
		PortalPass& pass, const PortalView& view, std::uint32_t viewWidth, std::uint32_t viewHeight)
	{
		auto& graph = pass.In.Graph;
		std::vector<PortalRecord> records;
		std::vector<PortalDraw> draws;
		R::ExternalGeometryDraws result;
		result.Passes = RenderGeometryPassBit(RenderGeometryPass::Opaque);
		result.Textures.push_back(pass.Empty);

		for (std::uint32_t i = 0; i < portals.Portals.size(); ++i)
		{
			const auto& portal = portals.Portals[i];
			const glm::vec3 position = ToVec3(portal.Position);
			const glm::vec3 normal = ToVec3(portal.Normal);
			const float distance = glm::dot(view.Position - position, normal);

			if (i == view.Exit || distance <= 0.0f)
			{
				continue;
			}

			const bool fullscreen = view.Depth == 0 && distance < FullscreenDistance;
			PortalDraw draw;
			draw.Constants.Index = static_cast<std::uint32_t>(records.size());
			draw.Constants.Fullscreen = fullscreen ? 1u : 0u;
			draw.Scene = pass.Empty;
			draw.Velocity = pass.Empty;
			const auto bounds = portal.Open > 0.0f && portal.Link < portals.Portals.size() && view.Depth < portals.MaxDepth &&
					pass.ViewsLeft > 0
				? VisiblePortalBounds(portal, view)
				: std::nullopt;

			if (bounds)
			{
				--pass.ViewsLeft;
				const auto targets = RecordPortalView(pass, view, i, *bounds);
				draw.Scene = targets.Color;
				draw.Velocity = *targets.Velocity;
				result.Textures.push_back(draw.Scene);
				result.Textures.push_back(draw.Velocity);
			}

			PortalRecord record{};
			record.Position = position;
			record.Open = std::clamp(portal.Open, 0.0f, 1.0f);
			record.Right = ToVec3(portal.Right);
			record.HalfWidth = portal.HalfExtents[0];
			record.Up = ToVec3(portal.Up);
			record.HalfHeight = portal.HalfExtents[1];
			record.Normal = normal;
			record.HasView = bounds ? 1.0f : 0.0f;
			record.Color = ToVec3(portal.Color);
			record.Ripple = portal.Ripple;
			record.Accent = ToVec3(portal.Accent);
			record.Time = pass.In.FeatureView.Time;
			record.Viewport = { float(viewWidth), float(viewHeight) };
			records.push_back(record);
			draws.push_back(draw);
		}

		if (draws.empty())
		{
			result.Textures.clear();
			result.Passes = 0;
			return result;
		}

		for (auto& draw : draws)
		{
			draw.Constants.Count = static_cast<std::uint32_t>(records.size());
		}

		const auto buffer =
			graph.CreateUpload(std::as_bytes(std::span(records)), "Portal records", S::BufferUsage::Storage, 16, sizeof(PortalRecord));
		result.Buffers.push_back(buffer);
		result.Draw = [this, shared = pass.Shared, draws = std::move(draws), buffer](R::ExternalDrawContext& external)
		{
			if (portalsFailed)
			{
				return;
			}

			try
			{
				RenderFeatureDrawContext context(external, shared->View, shared->Services);
				RenderGeometryState state;
				state.SkipsPrepass = true;

				for (const auto& draw : draws)
				{
					context.Program("PortalSurface", state)
						.Buffer("Portals", buffer)
						.Texture("PortalScene", draw.Scene)
						.Texture("PortalVelocity", draw.Velocity)
						.Sampler("PortalSampler", "LinearClamp")
						.Constants(draw.Constants)
						.Draw(draw.Constants.Fullscreen ? 3 : 6);
				}
			}
			catch (const std::exception& error)
			{
				portalsFailed = true;
				std::cerr << "[Render] Portals disabled: " << error.what() << '\n';
			}
		};
		return result;
	}

	std::optional<std::array<float, 4>> FrameRenderer::Impl::VisiblePortalBounds(const RenderPortal& portal, const PortalView& view) const
	{
		constexpr float MinW = 0.02f;
		glm::vec2 low(1.0e9f);
		glm::vec2 high(-1.0e9f);
		int inFront = 0;
		bool pastExit = view.Exit >= portals.Portals.size();

		for (float x : { -1.0f, 1.0f })
		{
			for (float y : { -1.0f, 1.0f })
			{
				const glm::vec3 corner = ToVec3(portal.Position) + ToVec3(portal.Right) * (x * portal.HalfExtents[0]) +
					ToVec3(portal.Up) * (y * portal.HalfExtents[1]);

				if (!pastExit)
				{
					const auto& exit = portals.Portals[view.Exit];
					pastExit = glm::dot(corner - ToVec3(exit.Position), ToVec3(exit.Normal)) > ClipOffset;
				}

				const glm::vec4 clip = view.ViewProjection * glm::vec4(corner, 1.0f);

				if (clip.w > MinW)
				{
					++inFront;
					low = glm::min(low, glm::vec2(clip) / clip.w);
					high = glm::max(high, glm::vec2(clip) / clip.w);
				}
			}
		}

		if (inFront == 0 || !pastExit)
		{
			return std::nullopt;
		}

		if (inFront < 4)
		{
			low = glm::vec2(view.Bounds.x, view.Bounds.y);
			high = glm::vec2(view.Bounds.z, view.Bounds.w);
		}

		low = glm::max(low, glm::vec2(view.Bounds.x, view.Bounds.y));
		high = glm::min(high, glm::vec2(view.Bounds.z, view.Bounds.w));

		if (low.x >= high.x || low.y >= high.y)
		{
			return std::nullopt;
		}

		return std::array<float, 4>{ low.x, low.y, high.x, high.y };
	}

	R::ForwardPlusTargets FrameRenderer::Impl::RecordPortalView(
		PortalPass& pass, const PortalView& parent, std::uint32_t entryIndex, const std::array<float, 4>& bounds)
	{
		const auto& in = pass.In;
		auto& graph = in.Graph;
		const auto& settings = in.Settings;
		const auto& camera = in.Input.Camera;
		const auto& entry = portals.Portals[entryIndex];
		const auto& exit = portals.Portals[entry.Link];
		const glm::mat4 warp = PortalMatrix(exit, true) * glm::inverse(PortalMatrix(entry, false));
		const glm::mat4 unwarp = glm::inverse(warp);

		PortalView view;
		view.View = parent.View * unwarp;
		view.Projection = parent.Projection;
		view.PreviousViewProjection = parent.PreviousViewProjection * unwarp;
		view.Position = glm::vec3(warp * glm::vec4(parent.Position, 1.0f));
		view.Bounds = { bounds[0], bounds[1], bounds[2], bounds[3] };
		view.Exit = entry.Link;
		view.Depth = parent.Depth + 1;

		glm::mat4 projection = view.Projection;
		const glm::vec3 planeNormal = glm::mat3(view.View) * ToVec3(exit.Normal);
		const glm::vec3 planePoint =
			glm::vec3(view.View * glm::vec4(ToVec3(exit.Position) + ToVec3(exit.Normal) * ClipOffset, 1.0f));
		const glm::vec4 plane(planeNormal, -glm::dot(planeNormal, planePoint));

		if (plane.w < -MinClipDistance)
		{
			SetNearPlane(projection, plane);
		}

		view.ViewProjection = projection * view.View;
		const auto viewProjection = RowMajor(view.ViewProjection);
		const auto viewRows = RowMajor(view.View);
		const glm::vec3 right(viewRows[0], viewRows[1], viewRows[2]);
		const glm::vec3 up(viewRows[4], viewRows[5], viewRows[6]);
		const glm::vec3 viewDirection(-viewRows[8], -viewRows[9], -viewRows[10]);
		const bool half = view.Depth > portals.HalfResolutionDepth;
		const std::uint32_t viewWidth = half ? std::max(in.Width / 2, 1u) : in.Width;
		const std::uint32_t viewHeight = half ? std::max(in.Height / 2, 1u) : in.Height;

		// The deeper views first: this one draws them.
		auto external = DrawPortals(pass, view, viewWidth, viewHeight);

		auto targets = CreateForwardTargets(graph, viewWidth, viewHeight, "Portal ");
		const float tanY = std::tan(camera.VerticalFov * 0.5f);
		RecordSky(graph, settings, targets, ToArray(right * (tanY * camera.Aspect)), ToArray(up * tanY), ToArray(viewDirection), viewWidth,
			viewHeight, "Portal sky");

		R::RenderViewDesc viewDesc;
		viewDesc.ViewProjection = viewProjection;
		viewDesc.CameraPosition = ToArray(view.Position);
		viewDesc.LodScale = LodScale(camera, viewHeight);
		viewDesc.Flags = std::uint32_t(R::GpuViewFlags::ResetLodHistory); // One instance serves every portal view.
		R::VisibilityFrameDesc visibilityFrame;
		visibilityFrame.View = R::BuildGpuViewRecord(viewDesc);

		if (parent.Depth == 0)
		{
			visibilityFrame.View.Flags |= R::ExcludeViewGroups(entry.HiddenViewGroups);
		}

		const glm::vec2 pad(8.0f / float(viewWidth), 8.0f / float(viewHeight));
		const glm::vec4 padded(glm::max(glm::vec2(view.Bounds.x, view.Bounds.y) - pad, glm::vec2(-1.0f)),
			glm::min(glm::vec2(view.Bounds.z, view.Bounds.w) + pad, glm::vec2(1.0f)));
		const auto setPlane = [&](int index, int axis, float edge, float sign)
		{
			glm::vec4 side;

			for (int c = 0; c < 4; ++c)
			{
				side[c] = sign * (viewProjection[axis * 4 + c] - edge * viewProjection[12 + c]);
			}

			side /= std::max(glm::length(glm::vec3(side)), 1.0e-12f);

			for (int c = 0; c < 4; ++c)
			{
				visibilityFrame.View.FrustumPlanes[index * 4 + c] = side[c];
			}
		};
		setPlane(0, 0, padded.x, 1.0f);
		setPlane(1, 0, padded.z, -1.0f);
		setPlane(2, 1, padded.y, 1.0f);
		setPlane(3, 1, padded.w, -1.0f);

		// Depth never reaches zero inside the frustum, so nothing is culled for being far.
		for (int c = 0; c < 4; ++c)
		{
			visibilityFrame.View.FrustumPlanes[4 * 4 + c] = c == 3 ? 1.0f : 0.0f;
		}

		visibilityFrame.IndexPages = in.IndexPages;
		visibilityFrame.ReadStats = false;
		visibilityFrame.ZeroUnusedCommands = R::NeedsZeroedCommands(drawPath);
		visibilityFrame.Empty = scene->GetStats().LiveObjects == 0;
		const auto visible = portalVisibility->Record(graph, in.Scene, in.Geometry, visibilityFrame);

		R::ClusterGridDesc grid = pass.Scene.Grid;
		grid.ViewportWidth = viewWidth;
		grid.ViewportHeight = viewHeight;
		R::ClusterView clusterView;
		clusterView.View = viewRows;
		clusterView.Projection = camera.Projection;
		const auto viewClusters = (in.Lights.LocalCount == 0 ? clusters->RecordEmpty(graph, in.Lights, grid, clusterView) : clusters->Record(graph, in.Lights, grid, clusterView));

		R::ForwardPlusFrame frame = pass.Scene.Forward;
		std::erase_if(frame.External,
			[](const R::ExternalGeometryDraws& draws)
			{
				return !draws.InPortals;
			});

		for (auto& draws : frame.External)
		{
			draws.Passes &= RenderGeometryPassBit(RenderGeometryPass::Opaque) | RenderGeometryPassBit(RenderGeometryPass::Transparent);
		}

		const bool clearFeatures = R::DrawsIn(frame.External, RenderGeometryPass::Transparent);

		if (external.Passes != 0)
		{
			frame.External.push_back(std::move(external));
		}

		frame.BeforeOpaque = {};
		frame.BeforeTransparent = {};
		frame.BeforeTransparentLayers = {}; // The main view's features (its camera, depth and history): not a portal view's.
		frame.Visibility = &visible;
		frame.Clusters = &viewClusters;
		frame.View.ViewProjection = viewProjection;
		frame.View.PreviousViewProjection = RowMajor(view.PreviousViewProjection);
		frame.View.CameraPosition = ToArray(view.Position);
		frame.View.CameraForward = ToArray(viewDirection);
		// Glass straight through the opening only, or one level deeper with feature draws.
		frame.Transparent = frame.Transparent && view.Depth <= (clearFeatures ? 2u : 1u);
		frame.DeferLocalLights = false;
		frame.DepthPrepass = false;
		frame.DebugName = "Portal Forward+";
		const auto pixel = [](float ndc, std::uint32_t size)
		{
			return static_cast<std::int32_t>(std::clamp(ndc * 0.5f + 0.5f, 0.0f, 1.0f) * float(size));
		};
		const std::int32_t x0 = pixel(padded.x, viewWidth);
		const std::int32_t x1 = std::min(pixel(padded.z, viewWidth) + 1, std::int32_t(viewWidth));
		const std::int32_t y0 = pixel(-padded.w, viewHeight);
		const std::int32_t y1 = std::min(pixel(-padded.y, viewHeight) + 1, std::int32_t(viewHeight));
		frame.Scissor = S::ScissorRect{ x0, y0, std::uint32_t(std::max(x1 - x0, 1)), std::uint32_t(std::max(y1 - y0, 1)) };
		forward->Record(graph, frame, targets);
		return targets;
	}

	void FrameRenderer::SetPortals(RenderPortalFrame frame)
	{
		PipelineCheck::Check("FrameRenderer::SetPortals");
		impl->portals = std::move(frame);
	}

	const RenderPortalFrame& FrameRenderer::GetPortals() const
	{
		return impl->portals;
	}

	void FrameRenderer::Impl::ApplyCameraWarp()
	{
		if (const auto warp = std::exchange(portals.CameraWarp, std::nullopt); warp && previousViewProjection)
		{
			previousViewProjection = RowMajor(FromRowMajor(*previousViewProjection) * glm::inverse(FromRowMajor(*warp)));
		}
	}

} // namespace Engine
