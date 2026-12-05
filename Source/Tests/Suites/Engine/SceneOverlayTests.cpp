#include "Engine/Systems/Renderer/Runtime/SceneOverlay.h"
#include "Engine/Systems/Renderer/Runtime/ViewportCamera.h"
#include "Engine/Systems/Renderer/Visibility/RenderViewDesc.h"
#include "Tests/Framework/Test.h"

#include <cmath>

using namespace Engine;

SWIM_TEST("Engine.ViewportCamera", "OrbitAndTopDownViewsCentreTheTargetAndKeepNorthUp")
{
	OrbitCamera camera;
	camera.Target = { 1.0f, 2.0f, 3.0f };
	const auto centre = ProjectToPixels(camera.Build(200.0f, 100.0f), camera.Target);
	SWIM_REQUIRE(centre.has_value());
	SWIM_CHECK_NEAR((*centre)[0], 100.0f, 1.0e-3f);
	SWIM_CHECK_NEAR((*centre)[1], 50.0f, 1.0e-3f);

	const float distance = camera.Distance;
	camera.Zoom(1.0f);
	SWIM_CHECK(camera.Distance < distance);

	// Top-down: +X to the right, -Z up, the ray straight down; the target stays centred.
	camera.SetTopDown();
	const auto view = camera.Build(200.0f, 100.0f);
	const auto east = ProjectToPixels(view, { 2.0f, 2.0f, 3.0f });
	const auto north = ProjectToPixels(view, { 1.0f, 2.0f, 2.0f });
	SWIM_REQUIRE(east && north);
	SWIM_CHECK((*east)[0] > 100.5f && std::abs((*east)[1] - 50.0f) < 1.0e-3f);
	SWIM_CHECK((*north)[1] < 49.5f && std::abs((*north)[0] - 100.0f) < 1.0e-3f);
	const auto ray = PointerRay(view, 100.0f, 50.0f);
	SWIM_CHECK_NEAR(ray.Direction[1], -1.0f, 1.0e-4f);
}

SWIM_TEST("Engine.SceneOverlay", "PicksPrimitivesAndTheGizmoDragsAlongItsHandles")
{
	OrbitCamera camera;
	camera.Yaw = 30.0f;
	camera.Pitch = 20.0f;
	const auto view = camera.Build(400.0f, 300.0f);
	const auto pixels = [&view](const OverlayVec3& p)
	{
		return ProjectToPixels(view, p).value_or(std::array<float, 2>{ -1.0e6f, -1.0e6f });
	};

	SceneOverlay overlay;
	overlay.Line({ -1.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 1, 1, 1, 1 }, 2.0f, 7);
	overlay.Point({ 0.0f, 1.0f, 0.0f }, { 1, 0, 0, 1 }, 10.0f, OverlayPointShape::Circle, 9);
	overlay.Line({ 0.0f, 0.0f, 0.0f }, camera.Eye(), { 1, 1, 1, 1 }); // Reaches the eye: cut at the near plane.
	const auto onPoint = pixels({ 0.0f, 1.0f, 0.0f });
	const auto onLine = pixels({ 0.5f, 0.0f, 0.0f });
	SWIM_CHECK(PickOverlay(overlay, view, onPoint[0] + 3.0f, onPoint[1]).value_or(OverlayPick{}).Id == 9u);
	SWIM_CHECK(PickOverlay(overlay, view, onLine[0], onLine[1] + 2.0f).value_or(OverlayPick{}).Id == 7u);
	SWIM_CHECK(!PickOverlay(overlay, view, 5.0f, 5.0f));
	std::vector<OverlayRecord> records;
	BuildOverlayRecords(overlay, Swim::Render::MultiplyRowMajor(view.Projection, view.View), records);
	SWIM_CHECK_EQUAL(records.size(), std::size_t(3));

	// The X arrow: grabbed, dragged one unit along X; the move never leaves the axis.
	TranslateGizmo gizmo;
	const float length = gizmo.AxisPixels * WorldPerPixel(view, { 0, 0, 0 });
	const auto grab = pixels({ 0.5f * length, 0.0f, 0.0f });
	SWIM_CHECK(gizmo.Hit({ 0, 0, 0 }, view, grab[0], grab[1]) == GizmoHandle::X);
	SWIM_REQUIRE(gizmo.Begin({ 0, 0, 0 }, view, grab[0], grab[1]));
	const auto to = pixels({ 0.5f * length + 1.0f, 0.0f, 0.0f });
	const auto moved = gizmo.Drag(view, to[0], to[1] + 15.0f);
	SWIM_CHECK(std::abs(moved[0] - 1.0f) < 0.6f && moved[1] == 0.0f && moved[2] == 0.0f);
	const auto exact = gizmo.Drag(view, to[0], to[1]);
	SWIM_CHECK_NEAR(exact[0], 1.0f, 1.0e-3f);
	gizmo.End();

	// The XZ square moves across the ground and snaps to the grid.
	gizmo.SnapStep = 0.5f;
	const auto square = pixels({ 0.35f * length, 0.0f, 0.35f * length });
	SWIM_REQUIRE(gizmo.Begin({ 0, 0, 0 }, view, square[0], square[1]));
	SWIM_CHECK(gizmo.GetActive() == GizmoHandle::XZ);
	const auto target = pixels({ 0.35f * length + 1.1f, 0.0f, 0.35f * length - 2.1f });
	const auto snapped = gizmo.Drag(view, target[0], target[1]);
	SWIM_CHECK_NEAR(snapped[0], 1.0f, 1.0e-4f);
	SWIM_CHECK_NEAR(snapped[2], -2.0f, 1.0e-4f);
	SWIM_CHECK(std::abs(snapped[1]) < 1.0e-4f);
}
