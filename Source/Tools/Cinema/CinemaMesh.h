#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace Cinema
{

	// As the shaders read it: octahedral normal in 24 bits, material in the top byte.
	struct Vertex
	{
		glm::vec3 Position{ 0.0f };
		std::uint32_t Packed = 0;
	};

	std::uint32_t PackNormal(const glm::vec3& normal, std::uint32_t top);

	// Modelling, in code: shapes are added to one mesh, each with a material.
	class Mesh
	{

	  public:
		std::vector<Vertex> Vertices;
		std::vector<std::uint32_t> Indices;

		// A box with its edges cut back by `bevel`, shaded round there.
		void Box(const glm::vec3& low, const glm::vec3& high, float bevel, std::uint32_t material);

		// A round bar; capped ends, rounded over by `bevel`.
		void Cylinder(const glm::vec3& from, const glm::vec3& to, float radius, float bevel, std::uint32_t material, int sides = 24);

		// A six-sided bolt head on a washer, pointing along `axis`.
		void Bolt(const glm::vec3& at, const glm::vec3& axis, float radius, float turn, std::uint32_t material);

		// A round tube along a path, with domed ends.
		void Sweep(std::span<const glm::vec3> path, float radius, std::uint32_t material, int sides = 14, bool closed = false);

		// A grid over [0,1]^2 through a function of (u, v).
		void Surface(int columns, int rows, const std::function<glm::vec3(float, float)>& at, std::uint32_t material);

	  private:
		void Ring(const glm::vec3& center, const glm::vec3& u, const glm::vec3& v, float radius, const glm::vec3& along, float lean, int sides, std::uint32_t material);

		void Bridge(std::uint32_t first, std::uint32_t second, int sides);
	};

	// A polyline with its corners rounded off by arcs of up to `radius`, points `step` apart.
	std::vector<glm::vec3> Rounded(std::span<const glm::vec3> corners, float radius, float step);

	// The closed outline around a path at `offset`, with round ends, in the plane facing `normal`.
	std::vector<glm::vec3> Outline(std::span<const glm::vec3> path, float offset, const glm::vec3& normal, float step);

	// Repeatable noise in 0..1.
	float Hash01(std::uint32_t seed);

	float Noise(glm::vec3 p);

	float Fbm(glm::vec3 p, int octaves);

} // namespace Cinema
