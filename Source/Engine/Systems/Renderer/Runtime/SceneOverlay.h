#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Engine
{

	using OverlayVec3 = std::array<float, 3>;
	using OverlayColor = std::array<float, 4>; // Linear, straight alpha.

	enum class OverlayPointShape : std::uint8_t
	{
		Circle,
		Square,
		Diamond
	};

	struct OverlayPrimitive
	{
		enum class Kind : std::uint8_t
		{
			Line,	 // P[0] to P[1], Size pixels wide.
			Point,	 // At P[0], Size pixels across, in Shape.
			Triangle // P[0], P[1], P[2], filled.
		};

		Kind Type = Kind::Line;
		std::array<OverlayVec3, 3> P{};
		OverlayColor Color{ 1, 1, 1, 1 };
		float Size = 2.0f;
		OverlayPointShape Shape = OverlayPointShape::Circle;
		std::uint32_t Id = 0; // For PickOverlay; 0 is never picked.
	};

	// World-space lines, points and triangles drawn over a view (editor paths, keys, handles,
	// grids, gizmos). Sizes are in pixels and stay constant on screen; lines and points are
	// antialiased. Fill one each frame for the main view (FrameRenderer::GetOverlay, cleared
	// after the frame records it) or put one in a SceneViewportScene.
	class SceneOverlay
	{
	  public:
		// Viewports only: tested against the scene's depth (hidden behind meshes). The main
		// view always draws its overlay on top.
		bool DepthTest = false;

		void Line(const OverlayVec3& a, const OverlayVec3& b, const OverlayColor& color, float width = 2.0f, std::uint32_t id = 0);

		void Polyline(
			std::span<const OverlayVec3> points, const OverlayColor& color, float width = 2.0f, bool closed = false, std::uint32_t id = 0);

		void Point(const OverlayVec3& p, const OverlayColor& color, float size = 8.0f, OverlayPointShape shape = OverlayPointShape::Circle,
			std::uint32_t id = 0);

		void Triangle(const OverlayVec3& a, const OverlayVec3& b, const OverlayVec3& c, const OverlayColor& color, std::uint32_t id = 0);

		// A ground grid on the XZ plane through center: lines every spacing out to halfExtent,
		// every majorEvery-th one in majorColor (0: none).
		void Grid(const OverlayVec3& center, float halfExtent, float spacing, const OverlayColor& color, std::uint32_t majorEvery = 0,
			const OverlayColor& majorColor = { 1, 1, 1, 0.5f });

		void Append(const SceneOverlay& other);

		void Clear() { primitives.clear(); }

		bool Empty() const { return primitives.empty(); }

		const std::vector<OverlayPrimitive>& GetPrimitives() const { return primitives; }

	  private:
		std::vector<OverlayPrimitive> primitives;
	};

	// The view an overlay is drawn in: row-major View and Projection (as in SceneViewportScene;
	// perspective or orthographic) and its size in pixels. Pointer positions are pixels from
	// the view's top left.
	struct OverlayView
	{
		std::array<float, 16> View{ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
		std::array<float, 16> Projection{ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
		float Width = 1.0f;
		float Height = 1.0f;
	};

	struct OverlayPick
	{
		std::uint32_t Id = 0;
		std::size_t Index = 0;	  // Into GetPrimitives.
		float DistancePixels = 0; // 0 inside a triangle or over a line or point.
	};

	// The primitive with an Id under the pointer (within tolerance pixels of its drawn shape),
	// nearest first; among equals the one drawn last (on top).
	std::optional<OverlayPick> PickOverlay(
		const SceneOverlay& overlay, const OverlayView& view, float pointerX, float pointerY, float tolerancePixels = 6.0f);

	// Projects a world point to view pixels; nullopt behind the camera.
	std::optional<std::array<float, 2>> ProjectToPixels(const OverlayView& view, const OverlayVec3& point);

	// The world ray under a pointer (origin on the near plane, unit direction).
	struct OverlayRay
	{
		OverlayVec3 Origin{};
		OverlayVec3 Direction{ 0, 0, -1 };
	};

	OverlayRay PointerRay(const OverlayView& view, float pointerX, float pointerY);

	// World units per pixel at a point (keeps handles a constant size on screen).
	float WorldPerPixel(const OverlayView& view, const OverlayVec3& point);

	// GPU form of a primitive (Ui/SceneViewport.slang, mode 2): clip-space corners.
	struct OverlayRecord
	{
		std::array<float, 4> Clip[3]{};
		std::array<float, 4> Color{};
		float Size = 0.0f;
		std::uint32_t Kind = 0;
		std::uint32_t Shape = 0;
		float Reserved = 0.0f;
	};

	static_assert(sizeof(OverlayRecord) == 80);

	// Appends the records of overlay seen through viewProjection (row-major); lines crossing the
	// near plane are cut there, points and triangles behind it are dropped.
	void BuildOverlayRecords(const SceneOverlay& overlay, const std::array<float, 16>& viewProjection, std::vector<OverlayRecord>& out);

	enum class GizmoHandle : std::uint8_t
	{
		None,
		X,
		Y,
		Z,
		XY,
		YZ,
		XZ,
		Screen // The centre: moves in the plane facing the camera.
	};

	// A translate gizmo (axis arrows, plane squares and a centre) for dragging points in 3D:
	// draw it into an overlay, hover and pick its handles, and drag. Sizes are in pixels.
	class TranslateGizmo
	{
	  public:
		float AxisPixels = 90.0f;
		float SnapStep = 0.0f;				// World units; 0 moves freely.
		std::uint32_t IdBase = 0xFFFF0000u; // Primitive ids are IdBase + handle.

		void Draw(SceneOverlay& overlay, const OverlayVec3& position, const OverlayView& view) const;

		GizmoHandle Hit(const OverlayVec3& position, const OverlayView& view, float pointerX, float pointerY) const;

		// Sets the highlighted handle (Hit's answer) while not dragging.
		void Hover(const OverlayVec3& position, const OverlayView& view, float pointerX, float pointerY);

		// Starts dragging the handle under the pointer (or the one given); false over none.
		bool Begin(const OverlayVec3& position, const OverlayView& view, float pointerX, float pointerY);

		bool Begin(GizmoHandle handle, const OverlayVec3& position, const OverlayView& view, float pointerX, float pointerY);

		// The dragged position for the pointer (the start position when not dragging).
		OverlayVec3 Drag(const OverlayView& view, float pointerX, float pointerY) const;

		void End() { active = GizmoHandle::None; }

		bool IsDragging() const { return active != GizmoHandle::None; }

		GizmoHandle GetActive() const { return active; }

		GizmoHandle GetHovered() const { return hovered; }

	  private:
		GizmoHandle active = GizmoHandle::None;
		GizmoHandle hovered = GizmoHandle::None;
		OverlayVec3 start{};
		OverlayVec3 grab{}; // Where the pointer met the handle's line or plane at Begin.
	};

} // namespace Engine
