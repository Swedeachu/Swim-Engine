#pragma once

#include "Editor/Core/EditOperations.h"
#include "Editor/Core/EditSession.h"
#include "Engine/Components/Spline.h"

#include <optional>
#include <span>
#include <string>
#include <vector>

namespace SwimEditor
{

	using PointIds = std::vector<std::size_t>; // Of a spline, in the order they were chosen.

	// None: the record has no Spline.
	std::optional<Engine::Spline> ReadSpline(const Engine::TypeRegistry& types, const Engine::EntityRecord& record);

	// Fields of the component that Spline does not know stay as they are.
	void WriteSpline(const Engine::TypeRegistry& types, Engine::EntityRecord& record, Engine::Spline spline);

	// One transaction; steps with the same key are one (a drag).
	void PutSpline(EditSession& session, const Engine::TypeRegistry& types, std::uint64_t id, Engine::Spline spline, const std::string& label,
		const std::string& mergeKey = {});

	// The spline a field marked FieldFlags::Place counts along: the nearest one above. 0: none.
	std::uint64_t FindSplineAbove(const Engine::SceneDocument& document, std::uint64_t id);

	void MovePoints(Engine::Spline& spline, std::span<const std::size_t> points, const glm::vec3& by);

	// About an axis through a pivot, the handles along with their points.
	void TurnPoints(Engine::Spline& spline, std::span<const std::size_t> points, const glm::vec3& pivot, const glm::vec3& axis, float degrees);

	// What is set for each of the points; the lists grow as they are needed.
	void SetRadii(Engine::Spline& spline, std::span<const std::size_t> points, float radius);

	void SetWidths(Engine::Spline& spline, std::span<const std::size_t> points, float width);

	void SetBanks(Engine::Spline& spline, std::span<const std::size_t> points, float degrees);

	// One handle, relative to its point. `both`: the other one keeps its length and turns to
	// stay in line, so that the line has no kink.
	void SetHandle(Engine::Spline& spline, std::size_t point, bool out, const glm::vec3& handle, bool both);

	void RemovePoints(Engine::Spline& spline, std::span<const std::size_t> points);

	// The same line in the world. Widths and radii are not scaled.
	Engine::Spline ToWorld(Engine::Spline spline, const glm::mat4& matrix);

} // namespace SwimEditor
