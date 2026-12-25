#pragma once

#include "Engine/Systems/Renderer/Runtime/SceneOverlay.h"

#include <glm/glm.hpp>

#include <cstdint>

namespace SwimEditor
{

	enum class Tool : std::uint8_t
	{
		Select,
		Move,
		Rotate,
		Scale,
	};

	// The handles over the selection, for moving, turning and scaling it with the pointer. It
	// works in one frame (a point and three unit axes: the world's or the entity's own) and
	// answers how far the drag has come since it began; what that does to entities is the
	// caller's business.
	class Gizmo
	{

	  public:

		struct Frame
		{
			glm::vec3 Origin{ 0.0f };
			glm::mat3 Axes{ 1.0f };
		};

		struct Snapping
		{
			float Move = 0.0f; // Metres; 0: freely.
			float Angle = 0.0f; // Degrees.
			float Scale = 0.0f; // Steps of the factor.
		};

		struct Change
		{
			glm::vec3 Move{ 0.0f }; // In the world.
			glm::vec3 Axis{ 0.0f, 1.0f, 0.0f };
			float Degrees = 0.0f;
			glm::vec3 Scale{ 1.0f }; // Along the frame's axes.
		};

		void Draw(Engine::SceneOverlay& overlay, const Engine::OverlayView& view, const Frame& frame, Tool tool) const;

		// The handle under the pointer (pixels in the view), highlighted by Draw. False: none.
		bool Hover(const Engine::OverlayView& view, const Frame& frame, Tool tool, float x, float y);

		void ClearHover() { hovered = 0; }

		bool IsHovered() const { return hovered != 0; }

		void Begin(const Engine::OverlayView& view, const Frame& frame, Tool tool, float x, float y);

		Change Drag(const Engine::OverlayView& view, float x, float y, const Snapping& snapping);

		void End() { active = 0; }

		bool IsDragging() const { return active != 0; }

		// Pixels from the centre to the end of an axis.
		static constexpr float Length = 92.0f;

	  private:

		// 1 to 3: the axes; 4 to 6: the planes across them; 7: the middle; 8: the ring facing the viewer.
		std::uint32_t hovered = 0;
		std::uint32_t active = 0;
		Tool dragTool = Tool::Move;
		Frame start;
		glm::vec3 grab{ 0.0f };
		float grabX = 0.0f;
		float grabY = 0.0f;
		float lastAngle = 0.0f;
		float turned = 0.0f; // Degrees, whole turns counted.
		float shownTurn = 0.0f;

	};

	glm::vec3 ToVec(const Engine::OverlayVec3& v);

	Engine::OverlayVec3 ToOverlay(const glm::vec3& v);

} // namespace SwimEditor
