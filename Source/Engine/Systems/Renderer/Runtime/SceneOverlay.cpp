#include "Engine/Systems/Renderer/Runtime/SceneOverlay.h"
#include "Engine/Systems/Renderer/Visibility/RenderViewDesc.h"

#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

namespace Engine
{

	namespace
	{

		using Vec4 = std::array<float, 4>;

		constexpr float NearW = 1.0e-5f;

		Vec4 Transform(const std::array<float, 16>& m, const OverlayVec3& p)
		{
			Vec4 out{};

			for (std::size_t r = 0; r < 4; ++r)
			{
				out[r] = m[r * 4 + 0] * p[0] + m[r * 4 + 1] * p[1] + m[r * 4 + 2] * p[2] + m[r * 4 + 3];
			}

			return out;
		}

		Vec4 Lerp(const Vec4& a, const Vec4& b, float t)
		{
			return { a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t, a[3] + (b[3] - a[3]) * t };
		}

		// Cuts a clip-space segment at the near plane (w = NearW); false when wholly behind.
		bool ClipSegment(Vec4& a, Vec4& b)
		{
			if (a[3] < NearW && b[3] < NearW)
			{
				return false;
			}

			if (a[3] < NearW)
			{
				a = Lerp(a, b, (NearW - a[3]) / (b[3] - a[3]));
			}
			else if (b[3] < NearW)
			{
				b = Lerp(b, a, (NearW - b[3]) / (a[3] - b[3]));
			}

			return true;
		}

		std::array<float, 2> Pixels(const Vec4& clip, float width, float height)
		{
			return { (clip[0] / clip[3] + 1.0f) * 0.5f * width, (1.0f - clip[1] / clip[3]) * 0.5f * height };
		}

		float SegmentDistance(const std::array<float, 2>& p, const std::array<float, 2>& a, const std::array<float, 2>& b)
		{
			const float dx = b[0] - a[0];
			const float dy = b[1] - a[1];
			const float length = dx * dx + dy * dy;
			const float t = length > 0.0f ? std::clamp(((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / length, 0.0f, 1.0f) : 0.0f;
			return std::hypot(p[0] - (a[0] + dx * t), p[1] - (a[1] + dy * t));
		}

		std::array<float, 16> ViewProjection(const OverlayView& view)
		{
			return Swim::Render::MultiplyRowMajor(view.Projection, view.View);
		}

		glm::mat4 ToGlm(const std::array<float, 16>& rowMajor)
		{
			return glm::transpose(glm::make_mat4(rowMajor.data()));
		}

		OverlayVec3 Add(const OverlayVec3& a, const OverlayVec3& b, float scale = 1.0f)
		{
			return { a[0] + b[0] * scale, a[1] + b[1] * scale, a[2] + b[2] * scale };
		}

		OverlayVec3 Sub(const OverlayVec3& a, const OverlayVec3& b)
		{
			return { a[0] - b[0], a[1] - b[1], a[2] - b[2] };
		}

		float Dot(const OverlayVec3& a, const OverlayVec3& b)
		{
			return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
		}

		OverlayVec3 Cross(const OverlayVec3& a, const OverlayVec3& b)
		{
			return { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
		}

		OverlayVec3 Normalize(const OverlayVec3& v)
		{
			const float length = std::sqrt(Dot(v, v));
			return length > 1.0e-12f ? OverlayVec3{ v[0] / length, v[1] / length, v[2] / length } : OverlayVec3{};
		}

		// The camera's forward direction in world space (the view matrix's third row is the
		// camera's back axis).
		OverlayVec3 Forward(const OverlayView& view)
		{
			return Normalize({ -view.View[8], -view.View[9], -view.View[10] });
		}

		constexpr std::array<OverlayVec3, 3> Axes{ { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } } };

		std::size_t AxisOf(GizmoHandle handle)
		{
			return handle == GizmoHandle::X ? 0 : handle == GizmoHandle::Y ? 1 : 2;
		}

		bool IsAxis(GizmoHandle handle)
		{
			return handle == GizmoHandle::X || handle == GizmoHandle::Y || handle == GizmoHandle::Z;
		}

		// The normal of a plane handle's plane.
		OverlayVec3 PlaneNormal(GizmoHandle handle, const OverlayView& view)
		{
			switch (handle)
			{
			case GizmoHandle::XY:
				return Axes[2];
			case GizmoHandle::YZ:
				return Axes[0];
			case GizmoHandle::XZ:
				return Axes[1];
			default:
				return Forward(view);
			}
		}

		// Where the pointer's ray meets a handle's line (closest point) or plane.
		std::optional<OverlayVec3> Intersect(
			GizmoHandle handle, const OverlayVec3& origin, const OverlayView& view, float pointerX, float pointerY)
		{
			const OverlayRay ray = PointerRay(view, pointerX, pointerY);

			if (IsAxis(handle))
			{
				const OverlayVec3& axis = Axes[AxisOf(handle)];
				const OverlayVec3 w0 = Sub(origin, ray.Origin);
				const float b = Dot(axis, ray.Direction);
				const float denominator = 1.0f - b * b;

				if (denominator < 1.0e-6f)
				{
					return std::nullopt; // The axis points at the camera.
				}

				const float s = (b * Dot(ray.Direction, w0) - Dot(axis, w0)) / denominator;
				return Add(origin, axis, s);
			}

			const OverlayVec3 normal = PlaneNormal(handle, view);
			const float facing = Dot(ray.Direction, normal);

			if (std::abs(facing) < 1.0e-6f)
			{
				return std::nullopt; // Edge on.
			}

			const float t = Dot(Sub(origin, ray.Origin), normal) / facing;
			return Add(ray.Origin, ray.Direction, t);
		}

	} // namespace

	void SceneOverlay::Line(const OverlayVec3& a, const OverlayVec3& b, const OverlayColor& color, float width, std::uint32_t id)
	{
		OverlayPrimitive primitive;
		primitive.Type = OverlayPrimitive::Kind::Line;
		primitive.P = { a, b, b };
		primitive.Color = color;
		primitive.Size = width;
		primitive.Id = id;
		primitives.push_back(primitive);
	}

	void SceneOverlay::Polyline(std::span<const OverlayVec3> points, const OverlayColor& color, float width, bool closed, std::uint32_t id)
	{
		for (std::size_t i = 1; i < points.size(); ++i)
		{
			Line(points[i - 1], points[i], color, width, id);
		}

		if (closed && points.size() > 2)
		{
			Line(points.back(), points.front(), color, width, id);
		}
	}

	void SceneOverlay::Point(const OverlayVec3& p, const OverlayColor& color, float size, OverlayPointShape shape, std::uint32_t id)
	{
		OverlayPrimitive primitive;
		primitive.Type = OverlayPrimitive::Kind::Point;
		primitive.P = { p, p, p };
		primitive.Color = color;
		primitive.Size = size;
		primitive.Shape = shape;
		primitive.Id = id;
		primitives.push_back(primitive);
	}

	void SceneOverlay::Triangle(
		const OverlayVec3& a, const OverlayVec3& b, const OverlayVec3& c, const OverlayColor& color, std::uint32_t id)
	{
		OverlayPrimitive primitive;
		primitive.Type = OverlayPrimitive::Kind::Triangle;
		primitive.P = { a, b, c };
		primitive.Color = color;
		primitive.Id = id;
		primitives.push_back(primitive);
	}

	void SceneOverlay::Grid(const OverlayVec3& center, float halfExtent, float spacing, const OverlayColor& color, std::uint32_t majorEvery,
		const OverlayColor& majorColor)
	{
		if (!(spacing > 0.0f) || !(halfExtent > 0.0f) || !std::isfinite(halfExtent / spacing))
		{
			return;
		}

		const int lines = static_cast<int>(std::min(halfExtent / spacing, 512.0f));

		for (int i = -lines; i <= lines; ++i)
		{
			const bool major = majorEvery > 0 && i % static_cast<int>(majorEvery) == 0;
			const OverlayColor& c = major ? majorColor : color;
			const float offset = static_cast<float>(i) * spacing;
			Line({ center[0] + offset, center[1], center[2] - halfExtent }, { center[0] + offset, center[1], center[2] + halfExtent }, c,
				1.0f);
			Line({ center[0] - halfExtent, center[1], center[2] + offset }, { center[0] + halfExtent, center[1], center[2] + offset }, c,
				1.0f);
		}
	}

	void SceneOverlay::Append(const SceneOverlay& other)
	{
		primitives.insert(primitives.end(), other.primitives.begin(), other.primitives.end());
	}

	std::optional<OverlayPick> PickOverlay(
		const SceneOverlay& overlay, const OverlayView& view, float pointerX, float pointerY, float tolerancePixels)
	{
		const auto viewProjection = ViewProjection(view);
		const std::array<float, 2> pointer{ pointerX, pointerY };
		std::optional<OverlayPick> best;
		const auto& primitives = overlay.GetPrimitives();

		for (std::size_t i = 0; i < primitives.size(); ++i)
		{
			const auto& primitive = primitives[i];

			if (primitive.Id == 0)
			{
				continue;
			}

			float distance = std::numeric_limits<float>::infinity();
			Vec4 a = Transform(viewProjection, primitive.P[0]);
			Vec4 b = Transform(viewProjection, primitive.P[1]);
			const Vec4 c = Transform(viewProjection, primitive.P[2]);

			switch (primitive.Type)
			{
			case OverlayPrimitive::Kind::Line:
				if (ClipSegment(a, b))
				{
					distance = std::max(0.0f,
						SegmentDistance(pointer, Pixels(a, view.Width, view.Height), Pixels(b, view.Width, view.Height)) -
							primitive.Size * 0.5f);
				}
				break;
			case OverlayPrimitive::Kind::Point:
				if (a[3] >= NearW)
				{
					const auto p = Pixels(a, view.Width, view.Height);
					distance = std::max(0.0f, std::hypot(p[0] - pointerX, p[1] - pointerY) - primitive.Size * 0.5f);
				}
				break;
			case OverlayPrimitive::Kind::Triangle:
				if (a[3] >= NearW && b[3] >= NearW && c[3] >= NearW)
				{
					const auto pa = Pixels(a, view.Width, view.Height);
					const auto pb = Pixels(b, view.Width, view.Height);
					const auto pc = Pixels(c, view.Width, view.Height);
					const auto side = [&pointer](const std::array<float, 2>& u, const std::array<float, 2>& v)
					{
						return (v[0] - u[0]) * (pointer[1] - u[1]) - (v[1] - u[1]) * (pointer[0] - u[0]);
					};
					const float s0 = side(pa, pb);
					const float s1 = side(pb, pc);
					const float s2 = side(pc, pa);
					const bool inside = (s0 >= 0 && s1 >= 0 && s2 >= 0) || (s0 <= 0 && s1 <= 0 && s2 <= 0);
					distance = inside ? 0.0f
									  : std::min({ SegmentDistance(pointer, pa, pb), SegmentDistance(pointer, pb, pc),
											SegmentDistance(pointer, pc, pa) });
				}
				break;
			}

			if (distance <= tolerancePixels && (!best || distance <= best->DistancePixels))
			{
				best = OverlayPick{ primitive.Id, i, distance };
			}
		}

		return best;
	}

	std::optional<std::array<float, 2>> ProjectToPixels(const OverlayView& view, const OverlayVec3& point)
	{
		const Vec4 clip = Transform(ViewProjection(view), point);

		if (clip[3] < NearW)
		{
			return std::nullopt;
		}

		return Pixels(clip, view.Width, view.Height);
	}

	OverlayRay PointerRay(const OverlayView& view, float pointerX, float pointerY)
	{
		const glm::mat4 inverse = glm::inverse(ToGlm(ViewProjection(view)));
		const float x = pointerX / std::max(view.Width, 1.0f) * 2.0f - 1.0f;
		const float y = 1.0f - pointerY / std::max(view.Height, 1.0f) * 2.0f;
		// Reverse-Z: depth 1 is the near plane, 0.5 lies beyond it.
		const glm::vec4 nearPoint = inverse * glm::vec4(x, y, 1.0f, 1.0f);
		const glm::vec4 farPoint = inverse * glm::vec4(x, y, 0.5f, 1.0f);
		const glm::vec3 a = glm::vec3(nearPoint) / nearPoint.w;
		const glm::vec3 b = glm::vec3(farPoint) / farPoint.w;
		const glm::vec3 direction = glm::normalize(b - a);
		OverlayRay ray;
		ray.Origin = { a.x, a.y, a.z };

		if (std::isfinite(direction.x) && std::isfinite(direction.y) && std::isfinite(direction.z))
		{
			ray.Direction = { direction.x, direction.y, direction.z };
		}

		return ray;
	}

	float WorldPerPixel(const OverlayView& view, const OverlayVec3& point)
	{
		const Vec4 clip = Transform(ViewProjection(view), point);
		const float scale = std::abs(view.Projection[5]) * std::max(view.Height, 1.0f);
		return scale > 0.0f ? std::max(clip[3], NearW) * 2.0f / scale : 0.0f;
	}

	void BuildOverlayRecords(const SceneOverlay& overlay, const std::array<float, 16>& viewProjection, std::vector<OverlayRecord>& out)
	{
		for (const auto& primitive : overlay.GetPrimitives())
		{
			OverlayRecord record;
			Vec4 a = Transform(viewProjection, primitive.P[0]);
			Vec4 b = Transform(viewProjection, primitive.P[1]);
			const Vec4 c = Transform(viewProjection, primitive.P[2]);

			if (primitive.Type == OverlayPrimitive::Kind::Line		  ? !ClipSegment(a, b)
					: primitive.Type == OverlayPrimitive::Kind::Point ? a[3] < NearW
																	  : (a[3] < NearW || b[3] < NearW || c[3] < NearW))
			{
				continue;
			}

			record.Clip[0] = a;
			record.Clip[1] = b;
			record.Clip[2] = c;
			record.Color = primitive.Color;
			record.Size = std::max(primitive.Size, 0.0f);
			record.Kind = static_cast<std::uint32_t>(primitive.Type);
			record.Shape = static_cast<std::uint32_t>(primitive.Shape);
			out.push_back(record);
		}
	}

	void TranslateGizmo::Draw(SceneOverlay& overlay, const OverlayVec3& position, const OverlayView& view) const
	{
		static constexpr std::array<OverlayColor, 3> Colors{ { { 0.9f, 0.2f, 0.2f, 1.0f }, { 0.3f, 0.85f, 0.3f, 1.0f },
			{ 0.25f, 0.45f, 1.0f, 1.0f } } };
		static constexpr OverlayColor Highlight{ 1.0f, 0.85f, 0.2f, 1.0f };
		const GizmoHandle lit = active != GizmoHandle::None ? active : hovered;
		const float length = AxisPixels * WorldPerPixel(view, position);
		const OverlayVec3 forward = Forward(view);
		const auto color = [&](GizmoHandle handle, const OverlayColor& base, float alpha)
		{
			OverlayColor c = handle == lit ? Highlight : base;
			c[3] = handle == lit ? std::min(1.0f, alpha * 2.0f) : alpha;
			return c;
		};

		// Plane squares (coloured as the axis they move across), then axes, then the centre.
		static constexpr std::array<std::pair<GizmoHandle, std::array<std::size_t, 3>>, 3> Planes{ {
			{ GizmoHandle::XY, { 0, 1, 2 } },
			{ GizmoHandle::YZ, { 1, 2, 0 } },
			{ GizmoHandle::XZ, { 0, 2, 1 } },
		} };

		for (const auto& [handle, axes] : Planes)
		{
			const auto corner = [&](float u, float v)
			{
				return Add(Add(position, Axes[axes[0]], u * length), Axes[axes[1]], v * length);
			};
			const auto c = color(handle, Colors[axes[2]], 0.35f);
			const std::uint32_t id = IdBase + static_cast<std::uint32_t>(handle);
			overlay.Triangle(corner(0.25f, 0.25f), corner(0.45f, 0.25f), corner(0.45f, 0.45f), c, id);
			overlay.Triangle(corner(0.25f, 0.25f), corner(0.45f, 0.45f), corner(0.25f, 0.45f), c, id);
		}

		for (std::size_t i = 0; i < 3; ++i)
		{
			const auto handle = static_cast<GizmoHandle>(static_cast<std::size_t>(GizmoHandle::X) + i);
			const auto c = color(handle, Colors[i], 1.0f);
			const std::uint32_t id = IdBase + static_cast<std::uint32_t>(handle);
			const OverlayVec3 base = Add(position, Axes[i], length * 0.8f);
			overlay.Line(position, base, c, 3.0f, id);
			const OverlayVec3 side = Normalize(Cross(Axes[i], forward));

			if (Dot(side, side) > 0.0f)
			{
				overlay.Triangle(Add(base, side, length * 0.07f), Add(base, side, -length * 0.07f), Add(position, Axes[i], length), c, id);
			}
			else
			{
				overlay.Point(Add(position, Axes[i], length * 0.9f), c, 10.0f, OverlayPointShape::Circle, id);
			}
		}

		overlay.Point(position, color(GizmoHandle::Screen, { 1, 1, 1, 1 }, 0.9f), 12.0f, OverlayPointShape::Square,
			IdBase + static_cast<std::uint32_t>(GizmoHandle::Screen));
	}

	GizmoHandle TranslateGizmo::Hit(const OverlayVec3& position, const OverlayView& view, float pointerX, float pointerY) const
	{
		SceneOverlay shapes;
		Draw(shapes, position, view);
		const auto pick = PickOverlay(shapes, view, pointerX, pointerY, 4.0f);

		if (!pick || pick->Id < IdBase + 1 || pick->Id > IdBase + static_cast<std::uint32_t>(GizmoHandle::Screen))
		{
			return GizmoHandle::None;
		}

		return static_cast<GizmoHandle>(pick->Id - IdBase);
	}

	void TranslateGizmo::Hover(const OverlayVec3& position, const OverlayView& view, float pointerX, float pointerY)
	{
		if (!IsDragging())
		{
			hovered = Hit(position, view, pointerX, pointerY);
		}
	}

	bool TranslateGizmo::Begin(const OverlayVec3& position, const OverlayView& view, float pointerX, float pointerY)
	{
		return Begin(Hit(position, view, pointerX, pointerY), position, view, pointerX, pointerY);
	}

	bool TranslateGizmo::Begin(GizmoHandle handle, const OverlayVec3& position, const OverlayView& view, float pointerX, float pointerY)
	{
		if (handle == GizmoHandle::None)
		{
			return false;
		}

		const auto hit = Intersect(handle, position, view, pointerX, pointerY);

		if (!hit)
		{
			return false;
		}

		start = position;
		grab = *hit;
		active = handle;
		hovered = handle;
		return true;
	}

	OverlayVec3 TranslateGizmo::Drag(const OverlayView& view, float pointerX, float pointerY) const
	{
		if (!IsDragging())
		{
			return start;
		}

		const auto hit = Intersect(active, start, view, pointerX, pointerY);

		if (!hit)
		{
			return start;
		}

		OverlayVec3 moved = Add(start, Sub(*hit, grab));

		if (SnapStep > 0.0f)
		{
			// Snap the components the handle moves along to the world grid.
			const OverlayVec3 normal = IsAxis(active) ? OverlayVec3{} : PlaneNormal(active, view);

			for (std::size_t i = 0; i < 3; ++i)
			{
				const bool along = IsAxis(active) ? AxisOf(active) == i : active == GizmoHandle::Screen || std::abs(normal[i]) < 0.5f;

				if (along)
				{
					moved[i] = std::round(moved[i] / SnapStep) * SnapStep;
				}
			}
		}

		return moved;
	}

} // namespace Engine
