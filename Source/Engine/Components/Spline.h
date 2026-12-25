#pragma once

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace Engine
{

	// How a spline runs from point to point.
	enum class SplineShape : std::uint8_t
	{
		Corners, // Straight lines, each corner rounded with its radius: roads, tracks, walls.
		Smooth,	 // Through every point, nothing to set.
		Handles, // Through every point, bent by two handles at each (cubic Bezier).
	};

	// A line through the scene: a road, a river, the way of a train. Points are in the entity's own
	// space. The lists beside Points may be shorter; what is missing is 0, which means "as usual".
	struct Spline
	{
		SplineShape Shape = SplineShape::Smooth;
		bool Closed = false;
		float Width = 0.0f; // Metres from edge to edge where a point has none of its own; 0: it is a line.
		std::vector<glm::vec3> Points;
		std::vector<float> Radii;  // Corners: metres.
		std::vector<float> Widths; // Metres from edge to edge.
		std::vector<float> Banks;  // Degrees, the right side down.
		std::vector<glm::vec3> In; // Handles: from the point back...
		std::vector<glm::vec3> Out; // ...and on.

		bool operator==(const Spline&) const = default;

		float GetRadius(std::size_t point) const { return point < Radii.size() ? Radii[point] : 0.0f; }

		float GetWidth(std::size_t point) const { return point < Widths.size() && Widths[point] > 0.0f ? Widths[point] : Width; }

		float GetBank(std::size_t point) const { return point < Banks.size() ? Banks[point] : 0.0f; }

		glm::vec3 GetIn(std::size_t point) const { return point < In.size() ? In[point] : glm::vec3(0.0f); }

		glm::vec3 GetOut(std::size_t point) const { return point < Out.size() ? Out[point] : glm::vec3(0.0f); }

		// Between points: as many as there are, or one less when it is open.
		std::size_t GetSegmentCount() const { return Points.size() < 2 ? 0 : Closed ? Points.size() : Points.size() - 1; }

		// Every list exactly as long as Points (those that are all "as usual" become empty).
		void Trim();

		// A new point on the line, `part` of the way along a segment (0..1). The line keeps its
		// course as well as its shape allows: Handles exactly. The new point's number.
		std::size_t Insert(std::size_t segment, float part);

		void Remove(std::size_t point);

		void Reverse();

		// Handles for the shape Handles that leave the line about as a smooth one.
		void MakeHandles();
	};

	// A spline laid out in short steps. Any thread; it keeps no link to what it was made from.
	class SplineCurve
	{

	  public:

		struct Sample
		{
			glm::vec3 Position{ 0.0f };
			glm::vec3 Forward{ 0.0f, 0.0f, -1.0f };
			float Distance = 0.0f; // Along the line.
			float Width = 0.0f;
			float Bank = 0.0f; // Degrees.

			// Level across, then banked.
			glm::vec3 GetRight() const;
		};

		SplineCurve() = default;

		explicit SplineCurve(const Spline& spline, float spacing = 1.0f);

		const std::vector<Sample>& GetSamples() const { return samples; }

		float GetLength() const { return length; }

		bool IsClosed() const { return closed; }

		Sample At(float distance) const;

		// Places are written as point numbers: 3 is point 3, or where the line passes it, and 3.5
		// half way along to the next.
		float ToDistance(float place) const;

		float ToPlace(float distance) const;

		// How far along the line the nearest spot to a point is.
		float FindNearest(const glm::vec3& point) const;

	  private:

		std::vector<Sample> samples; // Of a closed line without the first one again.
		std::vector<float> pointDistances;
		float length = 0.0f;
		bool closed = false;

	};

} // namespace Engine
