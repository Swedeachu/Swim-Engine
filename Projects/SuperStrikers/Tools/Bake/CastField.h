#pragma once

#include "Tools/Bake/CastSculpt.h"

#include <cmath>
#include <span>
#include <vector>

// The solids of the cast as numbers: how far each is, folded together, and looked up fast. Shared by
// the mesher and the baker, which between them ask some ten million times a character.
namespace SuperStrikers::Art
{

	inline float SoftMin(float a, float b, float k)
	{
		const float h = std::max(k - std::abs(a - b), 0.0f) / std::max(k, 1.0e-5f);
		return std::min(a, b) - h * h * k * 0.25f;
	}

	// How far `p` (sculpted space) is from one solid. `own`: p in the solid's coordinates.
	float SolidDistance(const Solid& solid, const glm::vec3& p, glm::vec3* own = nullptr);

	// Which bones a solid hands to a point on it: up to two and the share of the second.
	struct Bond
	{
		int First = 0;
		int Second = 0;
		float Share = 0.0f;
	};

	Bond SolidBond(const Solid& solid, const glm::vec3& p);

	// One group with its solids sorted into boxes of space.
	class Field
	{

	  public:

		// Exact up to `margin` from the surface; past that it only says "at least this far".
		Field(const Group& group, float margin);

		std::span<const std::uint16_t> Near(const glm::vec3& p) const;

		float Distance(const glm::vec3& p) const { return Distance(p, Near(p)); }

		// `top`: the solid whose skin this is.
		float Distance(const glm::vec3& p, std::span<const std::uint16_t> near, int* top = nullptr) const;

		// How far outside the box round everything.
		float Outside(const glm::vec3& p) const { return glm::length(glm::max(glm::max(low - p, p - high), glm::vec3(0.0f))); }

		const Group& Of;
		glm::vec3 low{ 0.0f };
		glm::vec3 high{ 0.0f };

	  private:

		static constexpr int Bins = 14;

		float margin;
		glm::vec3 bin{ 1.0f };
		std::vector<std::uint32_t> starts;
		std::vector<std::uint16_t> lists;

	};

} // namespace SuperStrikers::Art
