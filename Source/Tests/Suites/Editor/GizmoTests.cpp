#include "Tests/Framework/Test.h"

#include "Editor/Core/Gizmo.h"
#include "Engine/Systems/Camera/Camera.h"

#include <cmath>

using namespace SwimEditor;

namespace
{

	// Ten metres in front of the origin, looking along -Z, 1000 x 800.
	Engine::OverlayView MakeView()
	{
		Engine::Camera camera;
		camera.SetFieldOfView(60.0f);
		camera.SetClipPlanes(0.1f, 100.0f);
		camera.SetAspect(1000.0f / 800.0f);
		camera.SetPosition({ 0.0f, 0.0f, 10.0f });
		camera.SetYawPitch(0.0f, 0.0f);
		return { camera.GetViewRowMajor(), camera.GetProjectionRowMajor(), 1000.0f, 800.0f };
	}

	bool Close(const glm::vec3& a, const glm::vec3& b, float slack)
	{
		return glm::length(a - b) < slack;
	}

} // namespace

SWIM_TEST("Gizmo", "AHandleFollowsThePointer")
{
	const Engine::OverlayView view = MakeView();
	const Gizmo::Frame frame;
	Gizmo gizmo;

	// Three quarters out on the X axis, right of the middle.
	const float x = 500.0f + Gizmo::Length * 0.75f;
	SWIM_REQUIRE(gizmo.Hover(view, frame, Tool::Move, x, 400.0f));
	gizmo.Begin(view, frame, Tool::Move, x, 400.0f);
	SWIM_CHECK(gizmo.IsDragging());

	// As far as the pointer went, and only along the axis.
	const float metresPerPixel = 2.0f * 10.0f * std::tan(glm::radians(30.0f)) / 800.0f;
	auto change = gizmo.Drag(view, x + 100.0f, 430.0f, {});
	SWIM_CHECK(Close(change.Move, { 100.0f * metresPerPixel, 0.0f, 0.0f }, 0.02f));

	change = gizmo.Drag(view, x + 100.0f, 400.0f, { .Move = 0.5f });
	SWIM_CHECK(Close(change.Move, { 1.5f, 0.0f, 0.0f }, 0.001f));
	change = gizmo.Drag(view, x, 400.0f, {});
	SWIM_CHECK(Close(change.Move, glm::vec3(0.0f), 0.001f));
	gizmo.End();
	SWIM_CHECK(!gizmo.IsDragging());

	SWIM_CHECK(!gizmo.Hover(view, frame, Tool::Move, 900.0f, 100.0f));
}

SWIM_TEST("Gizmo", "TurningCountsWholeTurnsAndSnaps")
{
	const Engine::OverlayView view = MakeView();
	const Gizmo::Frame frame;
	Gizmo gizmo;
	// The Z ring faces the viewer: a point on it, half way between two axes.
	float radius = 0.0f;

	for (float r = 40.0f; r < 140.0f && radius == 0.0f; r += 1.0f)
	{
		const float d = r * 0.70710678f;
		radius = gizmo.Hover(view, frame, Tool::Rotate, 500.0f + d, 400.0f - d) ? r + 2.0f : 0.0f;
	}

	SWIM_REQUIRE(radius > 0.0f);
	const auto at = [&](float degrees)
	{
		return glm::vec2(500.0f + radius * std::cos(glm::radians(degrees)), 400.0f - radius * std::sin(glm::radians(degrees)));
	};
	glm::vec2 point = at(45.0f);
	SWIM_REQUIRE(gizmo.Hover(view, frame, Tool::Rotate, point.x, point.y));
	gizmo.Begin(view, frame, Tool::Rotate, point.x, point.y);
	Gizmo::Change change;

	for (int i = 1; i <= 45; ++i)
	{
		point = at(45.0f + static_cast<float>(i) * 10.0f);
		change = gizmo.Drag(view, point.x, point.y, { .Angle = 15.0f });
	}

	SWIM_CHECK(std::abs(std::abs(change.Degrees) - 450.0f) < 0.5f);
	SWIM_CHECK(std::abs(std::abs(change.Axis.z) - 1.0f) < 0.01f);
}
