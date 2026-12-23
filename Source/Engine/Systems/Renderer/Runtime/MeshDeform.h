#pragma once

#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

// Runtime mesh damage: dents pushed into a mesh's CPU copy (re-register it with MeshLibrary to
// show the change), and glass panes broken into shards along radial cracks. Works on plain
// ProceduralMeshes::MeshData, so cars, props or anything procedural can take damage.
namespace Engine::MeshDeform
{

	struct DentDesc
	{
		glm::vec3 Point{ 0.0f };	// Where the hit landed (mesh space).
		glm::vec3 Push{ 0.0f };		// Direction and depth (metres) at the centre.
		float Radius = 0.8f;		// Nothing beyond this moves.
		float Crumple = 0.35f;		// 0..1 of the depth added back as uneven buckling.
		std::uint32_t Seed = 1;
		// Vertices stay inside these bounds (shrunk by Keep from the mesh's own), so a dent
		// never pokes a panel through the far side. Off when Keep < 0.
		float Keep = 0.05f;
	};

	// Moves every vertex within Radius of Point along Push with a smooth falloff and some
	// buckling. Vertices at the same position move the same way, so flat-shaded meshes (one
	// vertex per face corner) stay closed. Returns how many vertices moved. Call
	// RecomputeFlatNormals (or your own normals) and GenerateTangents after the dents.
	std::size_t Dent(ProceduralMeshes::MeshData& mesh, const DentDesc& desc);

	// Every triangle's vertices get its face normal (for flat-shaded meshes after a dent).
	void RecomputeFlatNormals(ProceduralMeshes::MeshData& mesh);

	// One normal per corner of a triangle list (three positions a triangle, no sharing): corners
	// that meet at a point are averaged when their faces turn less than `creaseDegrees` apart,
	// so curved panels shade smoothly and real edges stay sharp.
	std::vector<glm::vec3> CreaseNormals(const std::vector<glm::vec3>& corners, float creaseDegrees);

	// The same for a mesh whose triangles share no vertices (dented bodywork, for one).
	void RecomputeCreaseNormals(ProceduralMeshes::MeshData& mesh, float creaseDegrees);

	// Drops the triangles `remove` picks (its three vertices); unused vertices are dropped too.
	// Returns how many triangles went.
	std::size_t RemoveTriangles(ProceduralMeshes::MeshData& mesh,
		const std::function<bool(const Swim::Render::StandardVertex&, const Swim::Render::StandardVertex&, const Swim::Render::StandardVertex&)>& remove);

	// One piece of a broken pane: a convex polygon in the pane's plane.
	struct GlassShard
	{
		std::vector<glm::vec3> Points;
		glm::vec3 Centroid{ 0.0f };
		float Area = 0.0f;
		int Ring = 0; // 0 is the piece at the impact; the outermost ring is the rim left in the frame.
	};

	struct ShatterDesc
	{
		glm::vec3 Impact{ 0.0f }; // Where it broke (projected onto the pane).
		int Spokes = 9;			  // Radial cracks.
		int Rings = 3;			  // Concentric cracks between the impact and the pane's far edge.
		float Jitter = 0.35f;	  // 0..1 irregularity of the pattern.
		std::uint32_t Seed = 1;
	};

	// Breaks a convex, planar pane (three or more points, either winding) into shards along
	// radial and concentric cracks around the impact, like toughened glass hit at a point.
	// The shards tile the pane exactly (their areas add up to the pane's).
	std::vector<GlassShard> ShatterPane(std::span<const glm::vec3> pane, const ShatterDesc& desc);

	// Appends a shard as a fan of triangles with the given normal and one uv for all corners
	// (a palette swatch), facing along `normal`.
	void AppendShard(ProceduralMeshes::MeshData& mesh, const GlassShard& shard, const glm::vec3& normal, const glm::vec2& uv, float lift = 0.0f);

} // namespace Engine::MeshDeform
