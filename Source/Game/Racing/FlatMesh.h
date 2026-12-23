#pragma once

#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

// Meshes built from triangles (flat, or smoothed across gentle edges) textured from a palette atlas: a 16 x 16 grid of swatches,
// each a small grimy texture (dirty paint, scratched chrome, rust, bark, streaked glass), and
// every face samples a patch of its swatch. One atlas and one material colour a whole car
// (or a whole prop set), the way cars of the PS2 era were textured.
namespace Game::Racing
{

	inline constexpr int PaletteGrid = 16;

	// Swatches of the vehicle palette (CarModel.cpp paints them).
	enum Swatch : std::uint8_t
	{
		SwPaint = 0,
		SwPaintDark,
		SwGlass,
		SwChrome,
		SwTrim,
		SwTire,
		SwRim,
		SwHeadlight,
		SwTaillight,
		SwIndicator,
		SwInterior,
		SwGrille,
		SwStripe,
		SwMetalDark,
		SwLightRed,
		SwLightBlue,
		SwGold,
		SwSilver,
		SwBronze,
		SwWood,
		SwTaxiSign,
		SwTrailer,
		SwPlate,
		SwAccent,
		SwCarbon,
		SwFlame,
		SwDuo,		 // The second colour of a car that always has two (the Interceptor's doors).
		SwBadge,	 // Its shield.
		SwLivery,	 // Body panels under accents: SwLivery + (LiveryBits - 1) says which patterns run over them.
		SwCount = SwLivery + 15
	};

	// The accent patterns cut into a car's paint; the palette shows some and not others (CarAccents).
	enum LiveryBits : std::uint8_t
	{
		LiveryFactory = 1,
		LiveryStripes = 2,
		LiveryFlash = 4,
		LiveryTwoTone = 8,
	};

	glm::vec2 SwatchUv(int swatch);

	class FlatMesh
	{

	  public:
		struct Vertex
		{
			glm::vec3 Position;
			glm::vec3 Normal;
			int Swatch;
		};

		// A triangle; with `outward` it is turned to face that way.
		void Tri(glm::vec3 a, glm::vec3 b, glm::vec3 c, int swatch, const glm::vec3* outward = nullptr);

		// a b c d around the quad; with `outward` it is turned to face that way.
		void Quad(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d, int swatch, const glm::vec3* outward = nullptr);

		// The same with a normal at each corner: rolling ground, distant hills.
		void QuadSmooth(const std::array<glm::vec3, 4>& p, const std::array<glm::vec3, 4>& n, int swatch);

		// A quad shrunk toward its centre by `inset` (fraction) and lifted `lift` metres along
		// its normal: windows over painted frames, stripes, decals.
		void InsetQuad(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d, int swatch, float inset, float lift,
			const glm::vec3& outward);

		void Box(const glm::vec3& centre, const glm::vec3& half, const glm::mat3& rotation, int swatch);

		// +X, -X, +Y, -Y, +Z, -Z faces.
		void BoxFaces(const glm::vec3& centre, const glm::vec3& half, const glm::mat3& rotation, const int (&swatches)[6]);

		// A capped cylinder around `axis` (unit), smooth or faceted sides.
		void Cylinder(const glm::vec3& centre, const glm::vec3& axis, float radius, float halfLength, int segments, int sideSwatch,
			int capSwatch, bool smooth = false);

		// A cone (or a frustum with topRadius > 0) up `axis` from base centre.
		void Cone(const glm::vec3& base, const glm::vec3& axis, float baseRadius, float topRadius, float height, int segments, int swatch);

		// A surface of revolution around +Y from (radius, height) points, bottom to top.
		void Lathe(const std::vector<glm::vec2>& profile, int segments, int swatch, const glm::vec3& centre = glm::vec3(0.0f));

		// A loft along a chain of closed sections of the same point count (each section's
		// centre is used to turn faces outward). Ends capped when asked.
		void Loft(const std::vector<std::vector<glm::vec3>>& sections, int swatch, bool capStart, bool capEnd);

		void Append(const FlatMesh& other, const glm::mat4& transform = glm::mat4(1.0f));

		void Transform(const glm::mat4& transform);

		// Flat normals again after positions moved (crumpling).
		void RecomputeNormals();

		// Averages normals across edges gentler than the crease angle: curved bodywork, tyres,
		// anything that should not show its facets.
		void SmoothNormals(float creaseDegrees);

		// Paints a shape onto the surface: every triangle `swatchFor` gives another swatch is cut along
		// the outline and only the part inside changes. Nothing is laid on top, so nothing flickers,
		// and the shading stays as it was. `shape`: convex; `flat` lays a point onto its plane.
		void Recolour(const std::vector<glm::vec2>& shape, const std::function<glm::vec2(const glm::vec3&)>& flat,
			const std::function<int(const Vertex* triangle)>& swatchFor);

		// After the last Recolour: triangles left whole beside cut ones get the cut's corners too, or
		// light shows through the hairline between them.
		void CloseSeams();

		// Mirror of every triangle across x = 0 (for symmetric parts built on one side).
		void MirrorX();

		std::size_t TriangleCount() const { return vertices.size() / 3; }

		std::vector<Vertex>& Vertices() { return vertices; }

		const std::vector<Vertex>& Vertices() const { return vertices; }

		glm::vec3 BoundsMin() const;
		glm::vec3 BoundsMax() const;

		// `tileMetres`: how much surface one swatch texture covers before it repeats.
		Engine::ProceduralMeshes::MeshData ToMeshData(float tileMetres = 1.2f) const;

	  private:
		std::vector<Vertex> vertices;
		std::vector<bool> smooth; // Per triangle: keep the given normals.
		std::vector<glm::vec3> cuts; // Corners Recolour made on edges.
	};

	// Rotation that turns +X to `x` and +Y toward `y` (both need not be unit).
	glm::mat3 Basis(const glm::vec3& x, const glm::vec3& y);

} // namespace Game::Racing
