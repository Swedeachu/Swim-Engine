#include "Editor/Core/Gizmo.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace SwimEditor
{

	using Engine::OverlayColor;
	using Engine::OverlayView;
	using Engine::SceneOverlay;

	glm::vec3 ToVec(const Engine::OverlayVec3& v)
	{
		return { v[0], v[1], v[2] };
	}

	Engine::OverlayVec3 ToOverlay(const glm::vec3& v)
	{
		return { v.x, v.y, v.z };
	}

	namespace
	{

		constexpr float Pi = 3.14159265f;
		constexpr OverlayColor AxisColors[3] = { { 1.0f, 0.07f, 0.09f, 1.0f }, { 0.2f, 0.71f, 0.045f, 1.0f }, { 0.045f, 0.24f, 1.0f, 1.0f } };
		constexpr OverlayColor Bright{ 1.0f, 0.78f, 0.1f, 1.0f };
		constexpr OverlayColor White{ 0.85f, 0.88f, 0.95f, 1.0f };

		OverlayColor Fade(OverlayColor color, float alpha)
		{
			color[3] *= alpha;
			return color;
		}

		glm::vec3 RayOnPlane(const Engine::OverlayRay& ray, const glm::vec3& point, const glm::vec3& normal, const glm::vec3& fallback)
		{
			const glm::vec3 origin = ToVec(ray.Origin);
			const glm::vec3 direction = ToVec(ray.Direction);
			const float slope = glm::dot(direction, normal);

			if (std::abs(slope) < 1.0e-4f)
			{
				return fallback;
			}

			const float t = glm::dot(point - origin, normal) / slope;
			return t > 0.0f ? origin + direction * t : fallback;
		}

		// The point of a line nearest to the ray.
		glm::vec3 RayOnLine(const Engine::OverlayRay& ray, const glm::vec3& point, const glm::vec3& axis, const glm::vec3& fallback)
		{
			const glm::vec3 direction = ToVec(ray.Direction);
			// The plane that holds the line and faces the viewer most.
			const glm::vec3 side = glm::cross(axis, direction);
			const glm::vec3 normal = glm::cross(side, axis);

			if (glm::length(normal) < 1.0e-3f)
			{
				return fallback; // Looking straight along it.
			}

			const glm::vec3 hit = RayOnPlane(ray, point, glm::normalize(normal), fallback);
			return point + axis * glm::dot(hit - point, axis);
		}

		glm::vec3 ToViewer(const OverlayView& view, const glm::vec3& point)
		{
			// The rows of the view matrix are the camera's axes.
			const glm::vec3 right(view.View[0], view.View[1], view.View[2]);
			const glm::vec3 up(view.View[4], view.View[5], view.View[6]);
			const glm::vec3 back(view.View[8], view.View[9], view.View[10]);
			const glm::vec3 eye = -(right * view.View[3] + up * view.View[7] + back * view.View[11]);
			const glm::vec3 offset = eye - point;
			return glm::length(offset) > 1.0e-6f ? glm::normalize(offset) : back;
		}

		// Two directions across a normal.
		void Basis(const glm::vec3& normal, glm::vec3& u, glm::vec3& v)
		{
			u = glm::normalize(glm::cross(std::abs(normal.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0), normal));
			v = glm::cross(normal, u);
		}

		void Cone(SceneOverlay& overlay, const glm::vec3& tip, const glm::vec3& direction, float length, float radius, const OverlayColor& color, std::uint32_t id)
		{
			glm::vec3 u;
			glm::vec3 v;
			Basis(direction, u, v);
			const glm::vec3 base = tip - direction * length;
			constexpr int sides = 16;

			for (int i = 0; i < sides; ++i)
			{
				const float a = static_cast<float>(i) / sides * 2.0f * Pi;
				const float b = static_cast<float>(i + 1) / sides * 2.0f * Pi;
				const glm::vec3 p = base + (u * std::cos(a) + v * std::sin(a)) * radius;
				const glm::vec3 q = base + (u * std::cos(b) + v * std::sin(b)) * radius;
				// A little light, so that it reads as round.
				const float shade = 0.72f + 0.28f * std::sin(a + 0.8f);
				overlay.Triangle(ToOverlay(tip), ToOverlay(p), ToOverlay(q), { color[0] * shade, color[1] * shade, color[2] * shade, color[3] }, id);
			}
		}

	} // namespace

	void Gizmo::Draw(SceneOverlay& overlay, const OverlayView& view, const Frame& frame, Tool tool) const
	{
		if (tool == Tool::Select)
		{
			return;
		}

		const float pixel = Engine::WorldPerPixel(view, ToOverlay(frame.Origin));

		if (!(pixel > 0.0f) || !std::isfinite(pixel))
		{
			return;
		}

		const std::uint32_t lit = active != 0 ? active : hovered;
		const glm::vec3 viewer = ToViewer(view, frame.Origin);
		const auto colorOf = [&](std::uint32_t id, const OverlayColor& own)
		{
			// While one is dragged the others stand back.
			return id == lit ? Bright : active != 0 ? Fade(own, 0.25f) : own;
		};
		const float reach = Length * pixel;

		if (tool == Tool::Rotate)
		{
			for (std::uint32_t axis = 0; axis < 4; ++axis)
			{
				const std::uint32_t id = axis < 3 ? axis + 1 : 8;
				const glm::vec3 normal = axis < 3 ? frame.Axes[static_cast<int>(axis)] : viewer;
				const float radius = axis < 3 ? reach * 0.86f : reach;
				glm::vec3 u;
				glm::vec3 v;
				Basis(normal, u, v);
				constexpr int steps = 96;
				glm::vec3 last = frame.Origin + u * radius;

				for (int i = 1; i <= steps; ++i)
				{
					const float a = static_cast<float>(i) / steps * 2.0f * Pi;
					const glm::vec3 direction = u * std::cos(a) + v * std::sin(a);
					const glm::vec3 next = frame.Origin + direction * radius;
					// The far half is hinted at and cannot be grabbed.
					const bool front = axis == 3 || glm::dot(direction, viewer) > -0.06f;
					const OverlayColor color = colorOf(id, axis < 3 ? AxisColors[axis] : Fade(White, 0.45f));
					overlay.Line(ToOverlay(last), ToOverlay(next), front ? color : Fade(color, 0.16f), id == lit ? 3.5f : 2.4f, front ? id : 0);
					last = next;
				}
			}

			if (active != 0 && dragTool == Tool::Rotate && std::abs(shownTurn) > 0.01f)
			{
				// What has been turned, as a slice.
				const glm::vec3 normal = active == 8 ? viewer : start.Axes[static_cast<int>(active) - 1];
				const glm::vec3 from = grab - start.Origin - normal * glm::dot(grab - start.Origin, normal);

				if (glm::length(from) > 1.0e-6f)
				{
					const glm::vec3 u = glm::normalize(from);
					const glm::vec3 v = glm::cross(normal, u);
					const float radius = (active == 8 ? reach : reach * 0.86f);
					const float total = glm::radians(std::clamp(shownTurn, -360.0f, 360.0f));
					const int steps = std::max(2, static_cast<int>(std::abs(total) * 14.0f));

					for (int i = 0; i < steps; ++i)
					{
						const float a = total * static_cast<float>(i) / static_cast<float>(steps);
						const float b = total * static_cast<float>(i + 1) / static_cast<float>(steps);
						overlay.Triangle(ToOverlay(frame.Origin), ToOverlay(frame.Origin + (u * std::cos(a) + v * std::sin(a)) * radius),
							ToOverlay(frame.Origin + (u * std::cos(b) + v * std::sin(b)) * radius), Fade(Bright, 0.2f));
					}
				}
			}

			return;
		}

		for (std::uint32_t axis = 0; axis < 3; ++axis)
		{
			const glm::vec3 direction = frame.Axes[static_cast<int>(axis)];
			const float facing = std::abs(glm::dot(direction, viewer));

			if (facing > 0.985f && active != axis + 1)
			{
				continue; // End on: there is nothing to drag along.
			}

			const OverlayColor color = colorOf(axis + 1, AxisColors[axis]);
			const glm::vec3 tip = frame.Origin + direction * reach;

			if (tool == Tool::Move)
			{
				overlay.Line(ToOverlay(frame.Origin + direction * (12.0f * pixel)), ToOverlay(tip - direction * (16.0f * pixel)), color, 3.2f, axis + 1);
				Cone(overlay, tip, direction, 19.0f * pixel, 6.5f * pixel, color, axis + 1);
			}
			else
			{
				overlay.Line(ToOverlay(frame.Origin + direction * (12.0f * pixel)), ToOverlay(tip), color, 3.2f, axis + 1);
				overlay.Point(ToOverlay(tip), color, 13.0f, Engine::OverlayPointShape::Square, axis + 1);
			}
		}

		if (tool == Tool::Move)
		{
			for (std::uint32_t axis = 0; axis < 3; ++axis)
			{
				const glm::vec3 normal = frame.Axes[static_cast<int>(axis)];
				const std::uint32_t id = axis + 4;

				if (std::abs(glm::dot(normal, viewer)) < 0.12f && active != id)
				{
					continue;
				}

				// Towards the viewer, where the square is not behind the arrows.
				glm::vec3 u = frame.Axes[static_cast<int>((axis + 1) % 3)];
				glm::vec3 v = frame.Axes[static_cast<int>((axis + 2) % 3)];
				u *= glm::dot(u, viewer) < 0.0f ? -1.0f : 1.0f;
				v *= glm::dot(v, viewer) < 0.0f ? -1.0f : 1.0f;
				const float near = 20.0f * pixel;
				const float far = 40.0f * pixel;
				const glm::vec3 a = frame.Origin + u * near + v * near;
				const glm::vec3 b = frame.Origin + u * far + v * near;
				const glm::vec3 c = frame.Origin + u * far + v * far;
				const glm::vec3 d = frame.Origin + u * near + v * far;
				const OverlayColor color = colorOf(id, AxisColors[axis]);
				overlay.Triangle(ToOverlay(a), ToOverlay(b), ToOverlay(c), Fade(color, 0.4f), id);
				overlay.Triangle(ToOverlay(a), ToOverlay(c), ToOverlay(d), Fade(color, 0.4f), id);
				const std::array<Engine::OverlayVec3, 4> outline{ ToOverlay(a), ToOverlay(b), ToOverlay(c), ToOverlay(d) };
				overlay.Polyline(outline, color, 1.5f, true, id);
			}
		}

		overlay.Point(ToOverlay(frame.Origin), colorOf(7, White), 12.0f,
			tool == Tool::Move ? Engine::OverlayPointShape::Circle : Engine::OverlayPointShape::Square, 7);
	}

	bool Gizmo::Hover(const OverlayView& view, const Frame& frame, Tool tool, float x, float y)
	{
		if (active == 0)
		{
			SceneOverlay overlay;
			const std::uint32_t before = hovered;
			hovered = 0;
			Draw(overlay, view, frame, tool);
			hovered = before;
			const auto hit = Engine::PickOverlay(overlay, view, x, y, 7.0f);
			hovered = hit ? hit->Id : 0;
		}

		return hovered != 0;
	}

	void Gizmo::Begin(const OverlayView& view, const Frame& frame, Tool tool, float x, float y)
	{
		if (hovered == 0)
		{
			return;
		}

		active = hovered;
		dragTool = tool;
		start = frame;
		grabX = x;
		grabY = y;
		turned = 0.0f;
		shownTurn = 0.0f;
		const auto ray = Engine::PointerRay(view, x, y);
		const glm::vec3 viewer = ToViewer(view, frame.Origin);

		if (tool == Tool::Rotate)
		{
			const glm::vec3 normal = active == 8 ? viewer : frame.Axes[static_cast<int>(active) - 1];
			grab = RayOnPlane(ray, frame.Origin, normal, frame.Origin);
			lastAngle = 0.0f;
		}
		else if (active <= 3)
		{
			grab = RayOnLine(ray, frame.Origin, frame.Axes[static_cast<int>(active) - 1], frame.Origin);
		}
		else
		{
			grab = RayOnPlane(ray, frame.Origin, active <= 6 ? frame.Axes[static_cast<int>(active) - 4] : viewer, frame.Origin);
		}
	}

	Gizmo::Change Gizmo::Drag(const OverlayView& view, float x, float y, const Snapping& snapping)
	{
		Change change;

		if (active == 0)
		{
			return change;
		}

		const auto ray = Engine::PointerRay(view, x, y);
		const glm::vec3 viewer = ToViewer(view, start.Origin);
		const auto snap = [](float value, float step)
		{
			return step > 0.0f ? std::round(value / step) * step : value;
		};

		if (dragTool == Tool::Move)
		{
			if (active <= 3)
			{
				const glm::vec3 axis = start.Axes[static_cast<int>(active) - 1];
				const glm::vec3 now = RayOnLine(ray, start.Origin, axis, grab);
				change.Move = axis * snap(glm::dot(now - grab, axis), snapping.Move);
			}
			else
			{
				const glm::vec3 now = RayOnPlane(ray, start.Origin, active <= 6 ? start.Axes[static_cast<int>(active) - 4] : viewer, grab);
				const glm::vec3 moved = now - grab;

				for (int i = 0; i < 3; ++i)
				{
					if (active == 7 || i != static_cast<int>(active) - 4)
					{
						change.Move += start.Axes[i] * snap(glm::dot(moved, start.Axes[i]), snapping.Move);
					}
				}
			}
		}
		else if (dragTool == Tool::Rotate)
		{
			change.Axis = active == 8 ? viewer : start.Axes[static_cast<int>(active) - 1];
			float angle = lastAngle;
			const glm::vec3 from = grab - start.Origin;

			if (std::abs(glm::dot(change.Axis, viewer)) > 0.15f && glm::length(from) > 1.0e-6f)
			{
				const glm::vec3 to = RayOnPlane(ray, start.Origin, change.Axis, grab) - start.Origin;
				angle = glm::degrees(std::atan2(glm::dot(glm::cross(from, to), change.Axis), glm::dot(from, to)));
			}
			else
			{
				// The ring is seen from its edge: the way along it on the screen turns it.
				const glm::vec3 along = glm::cross(change.Axis, viewer) * Engine::WorldPerPixel(view, ToOverlay(start.Origin));
				const auto a = Engine::ProjectToPixels(view, ToOverlay(start.Origin));
				const auto b = Engine::ProjectToPixels(view, ToOverlay(start.Origin + along * 100.0f));

				if (a && b)
				{
					glm::vec2 direction((*b)[0] - (*a)[0], (*b)[1] - (*a)[1]);
					direction = glm::length(direction) > 1.0e-3f ? glm::normalize(direction) : glm::vec2(1.0f, 0.0f);
					angle = -(direction.x * (x - grabX) + direction.y * (y - grabY)) / Length * 57.29578f;
					lastAngle = angle;
					turned = angle;
				}
			}

			// The short way from the last one, so that several turns add up.
			float step = angle - lastAngle;
			step -= 360.0f * std::round(step / 360.0f);
			turned += step;
			lastAngle = angle;
			change.Degrees = shownTurn = snap(turned, snapping.Angle);
		}
		else
		{
			const float reach = Length * Engine::WorldPerPixel(view, ToOverlay(start.Origin));

			if (active <= 3)
			{
				const glm::vec3 axis = start.Axes[static_cast<int>(active) - 1];
				const glm::vec3 now = RayOnLine(ray, start.Origin, axis, grab);
				change.Scale[static_cast<int>(active) - 1] = std::max(0.001f, snap(1.0f + glm::dot(now - grab, axis) / reach, snapping.Scale));
			}
			else
			{
				change.Scale = glm::vec3(std::max(0.001f, snap(1.0f + ((x - grabX) - (y - grabY)) / Length, snapping.Scale)));
			}
		}

		return change;
	}

} // namespace SwimEditor
