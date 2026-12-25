#include "Tools/Bake/Bake.h"

#include "Tools/Bake/Paint.h"

#include "Cast/ManCatCape.h"
#include "Cast/ManCatRig.h"
#include "Engine/Math/Easing.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <numbers>
#include <utility>
#include <vector>

// Who is in Port Feline: the hero in his armour and fur, thugs and ninjas, each one skin on the
// skeleton of Cast/ManCatRig.h; and the cape, whose joints are the points of the cloth.
namespace ManCat::Bake
{

	namespace
	{

		using Engine::ProceduralMeshes::SkinnedMeshData;
		using Swim::Render::SkinInfluence;

		constexpr float Pi = std::numbers::pi_v<float>;

		struct CharacterMeshes
		{
			SkinnedMeshData Body;
			SkinnedMeshData Fur;  // Shells (empty but for the hero).
			SkinnedMeshData Eyes; // Glowing lenses (hero only).
		};

		struct AtlasImages
		{
			Picture Color;
			Picture Surface;
			Picture Normal;
		};

		// --- Atlas tiles ----------------------------------------------------------------------

		enum Tile : int
		{
			ArmorBlack,
			ArmorGrey,
			Fabric,
			Belt,
			FurGrey,
			FurCream,
			Nose,
			Mouth,
			Emblem,
			Skin,
			Jeans,
			Bomber,
			Hoodie,
			Tank,
			Boots,
			Wood,
			NinjaCloth,
			NinjaRed,
			Hair,
			Lens,
			Steel,
			Whisker,
			Beanie,
			Cargo,
			Rib,	// Ribbed knit: cuffs, hems, masks.
			Glove,	// Worn leather.
			Rubber, // Soles and pads.
			Eye,
			TileCount
		};

		constexpr int AtlasTiles = 8; // Per side.
		constexpr int TileSize = 256;

		glm::vec2 TileUv(int tile, glm::vec2 uv)
		{
			const float x = float(tile % AtlasTiles);
			const float y = float(tile / AtlasTiles);
			// The middle of the tile, so mips and filtering never bleed in a neighbour.
			const glm::vec2 inner = glm::vec2(0.12f) + glm::fract(uv) * 0.76f;
			return (glm::vec2(x, y) + inner) / float(AtlasTiles);
		}

		// --- Geometry parts -------------------------------------------------------------------

		struct Part
		{
			std::vector<glm::vec3> P;
			std::vector<glm::vec3> N;
			std::vector<glm::vec2> Uv;
			std::vector<SkinInfluence> W;
			std::vector<std::uint32_t> I;
		};

		SkinInfluence One(int joint)
		{
			SkinInfluence influence;
			influence.Joints = { static_cast<std::uint16_t>(joint), 0, 0, 0 };
			influence.Weights = { 1.0f, 0.0f, 0.0f, 0.0f };
			return influence;
		}

		SkinInfluence Two(int a, int b, float t)
		{
			if (b < 0 || t <= 0.0f)
			{
				return One(a);
			}

			SkinInfluence influence;
			influence.Joints = { static_cast<std::uint16_t>(a), static_cast<std::uint16_t>(b), 0, 0 };
			influence.Weights = { 1.0f - t, t, 0.0f, 0.0f };
			return influence;
		}

		// A grid of rings x segments; quads between, seam duplicated.
		void Grid(Part& part, std::uint32_t base, int rings, int segments)
		{
			for (int r = 0; r < rings; ++r)
			{
				for (int s = 0; s < segments; ++s)
				{
					const std::uint32_t a = base + std::uint32_t(r * (segments + 1) + s);
					const std::uint32_t b = a + 1;
					const std::uint32_t c = a + std::uint32_t(segments + 1);
					const std::uint32_t d = c + 1;
					part.I.insert(part.I.end(), { a, c, b, b, c, d });
				}
			}
		}

		// `blendTo` > 0: weight toward jointB grows from the ellipsoid's middle to its top (local +Y).
		Part Ellipsoid(const glm::vec3& centre, const glm::vec3& radii, const glm::mat3& rotation, int joint, int jointB = -1,
			float blendTo = 0.0f, int segments = 16, int rings = 10)
		{
			Part part;

			for (int r = 0; r <= rings; ++r)
			{
				const float v = float(r) / float(rings);
				const float phi = v * Pi;

				for (int s = 0; s <= segments; ++s)
				{
					const float u = float(s) / float(segments);
					const float theta = u * 2.0f * Pi;
					const glm::vec3 unit(std::sin(phi) * std::cos(theta), std::cos(phi), std::sin(phi) * std::sin(theta));
					part.P.push_back(centre + rotation * (unit * radii));
					part.N.push_back(glm::normalize(rotation * (unit / radii)));
					part.Uv.push_back({ u, v });
					part.W.push_back(Two(joint, jointB, blendTo * std::clamp(unit.y, 0.0f, 1.0f)));
				}
			}

			Grid(part, 0, rings, segments);
			return part;
		}

		glm::mat3 Basis(const glm::vec3& axis)
		{
			const glm::vec3 y = glm::normalize(axis);
			const glm::vec3 helper = std::abs(y.y) > 0.9f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
			const glm::vec3 x = glm::normalize(glm::cross(helper, y));
			const glm::vec3 z = glm::cross(x, y);
			return glm::mat3(x, y, z);
		}

		// A tapered tube from a to b, rounded at both ends. The far end's last fifth blends half
		// way to jointB (so a bending elbow or knee stays joined).
		Part Tube(const glm::vec3& a, const glm::vec3& b, float ra, float rb, int jointA, int jointB, int segments = 14, int rings = 8)
		{
			Part part;
			const glm::vec3 axis = b - a;
			const float length = glm::length(axis);
			const glm::mat3 frame = Basis(axis);
			// Cap rings at each end (hemispheres squashed to a third of the radius).
			const int capRings = 3;
			const int total = rings + 2 * capRings;

			for (int r = 0; r <= total; ++r)
			{
				float t;
				float radiusScale = 1.0f;
				float push = 0.0f; // Along the axis, beyond the ends.

				if (r < capRings)
				{
					const float angle = (1.0f - float(r) / float(capRings)) * 0.5f * Pi;
					radiusScale = std::cos(angle);
					push = -std::sin(angle);
					t = 0.0f;
				}
				else if (r > capRings + rings)
				{
					const float angle = float(r - capRings - rings) / float(capRings) * 0.5f * Pi;
					radiusScale = std::cos(angle);
					push = std::sin(angle);
					t = 1.0f;
				}
				else
				{
					t = float(r - capRings) / float(rings);
				}

				const float radius = glm::mix(ra, rb, t);
				const float along = t * length + push * radius * 0.6f;
				const float weight = jointB >= 0 ? 0.5f * Engine::Smooth01((t - 0.75f) / 0.25f + std::max(push, 0.0f)) : 0.0f;

				for (int s = 0; s <= segments; ++s)
				{
					const float u = float(s) / float(segments);
					const float theta = u * 2.0f * Pi;
					const glm::vec3 ring(std::cos(theta), 0.0f, std::sin(theta));
					const glm::vec3 local = ring * radius * radiusScale + glm::vec3(0.0f, along, 0.0f);
					part.P.push_back(a + frame * local);
					const glm::vec3 normal = glm::normalize(ring * radiusScale + glm::vec3(0.0f, push, 0.0f) + glm::vec3(0.0f, (ra - rb) / length, 0.0f));
					part.N.push_back(glm::normalize(frame * normal));
					part.Uv.push_back({ u, float(r) / float(total) });
					part.W.push_back(Two(jointA, jointB, weight));
				}
			}

			Grid(part, 0, total, segments);
			return part;
		}

		Part Cone(const glm::vec3& base, const glm::vec3& tip, float radius, int joint, int segments = 10)
		{
			Part part;
			const glm::vec3 axis = tip - base;
			const glm::mat3 frame = Basis(axis);
			const float length = glm::length(axis);

			for (int r = 0; r <= 2; ++r)
			{
				const float t = float(r) / 2.0f;

				for (int s = 0; s <= segments; ++s)
				{
					const float u = float(s) / float(segments);
					const float theta = u * 2.0f * Pi;
					const glm::vec3 ring(std::cos(theta), 0.0f, std::sin(theta));
					part.P.push_back(base + frame * (ring * radius * (1.0f - t) + glm::vec3(0.0f, t * length, 0.0f)));
					part.N.push_back(glm::normalize(frame * (ring + glm::vec3(0.0f, radius / length, 0.0f))));
					part.Uv.push_back({ u, t });
					part.W.push_back(One(joint));
				}
			}

			Grid(part, 0, 2, segments);
			return part;
		}

		Part Box(const glm::vec3& centre, const glm::vec3& half, const glm::mat3& rotation, int joint)
		{
			Part part;
			static const glm::vec3 normals[6] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };

			for (const glm::vec3& n : normals)
			{
				const glm::vec3 u = std::abs(n.y) > 0.5f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0);
				const glm::vec3 v = glm::cross(n, u);
				const auto base = static_cast<std::uint32_t>(part.P.size());

				for (int i = 0; i < 4; ++i)
				{
					const float su = (i == 1 || i == 2) ? 1.0f : -1.0f;
					const float sv = (i >= 2) ? 1.0f : -1.0f;
					part.P.push_back(centre + rotation * ((n + u * su + v * sv) * half));
					part.N.push_back(glm::normalize(rotation * n));
					part.Uv.push_back({ su * 0.5f + 0.5f, sv * 0.5f + 0.5f });
					part.W.push_back(One(joint));
				}

				part.I.insert(part.I.end(), { base, base + 1, base + 2, base, base + 2, base + 3 });
			}

			return part;
		}

		void Append(SkinnedMeshData& mesh, const Part& part, int tile, float uvScale = 1.0f)
		{
			const auto base = static_cast<std::uint32_t>(mesh.Mesh.Vertices.size());

			for (std::size_t i = 0; i < part.P.size(); ++i)
			{
				const glm::vec2 uv = TileUv(tile, part.Uv[i] * uvScale);
				mesh.Mesh.AddVertex({ part.P[i].x, part.P[i].y, part.P[i].z }, { part.N[i].x, part.N[i].y, part.N[i].z }, { uv.x, uv.y });
				mesh.Influences.push_back(part.W[i]);
			}

			// Ellipsoids, tubes and cones wind their quads one way, boxes the other: check each
			// triangle against its normals and flip what faces inward.
			for (std::size_t i = 0; i + 2 < part.I.size(); i += 3)
			{
				std::uint32_t a = part.I[i];
				std::uint32_t b = part.I[i + 1];
				std::uint32_t c = part.I[i + 2];
				const glm::vec3 face = glm::cross(part.P[b] - part.P[a], part.P[c] - part.P[a]);

				if (glm::dot(face, part.N[a] + part.N[b] + part.N[c]) < 0.0f)
				{
					std::swap(b, c);
				}

				mesh.Mesh.AddTriangle(base + a, base + b, base + c);
			}
		}

		// Fur: the part again in FurShells layers pushed out along the normals, each layer on its
		// own column of the strand texture (rows vStart..vEnd pick the fur's colour).
		void AppendShells(SkinnedMeshData& mesh, const Part& part, float length, float vStart, float vEnd, float repeatU = 1.0f)
		{
			for (int k = 0; k < FurShells; ++k)
			{
				const float lift = length * float(k + 1) / float(FurShells);
				const auto base = static_cast<std::uint32_t>(mesh.Mesh.Vertices.size());

				for (std::size_t i = 0; i < part.P.size(); ++i)
				{
					const glm::vec3 p = part.P[i] + part.N[i] * lift;
					// Strands droop a little toward their tips.
					const glm::vec3 droop = p - glm::vec3(0.0f, lift * lift * 4.0f, 0.0f);
					const float u = (float(k) + 0.02f + 0.96f * glm::fract(part.Uv[i].x * repeatU * 0.999f)) / float(FurShells);
					const float v = glm::mix(vStart, vEnd, part.Uv[i].y);
					mesh.Mesh.AddVertex({ droop.x, droop.y, droop.z }, { part.N[i].x, part.N[i].y, part.N[i].z }, { u, v });
					mesh.Influences.push_back(part.W[i]);
				}

				for (std::size_t i = 0; i + 2 < part.I.size(); i += 3)
				{
					std::uint32_t a = part.I[i];
					std::uint32_t b = part.I[i + 1];
					std::uint32_t c = part.I[i + 2];
					const glm::vec3 face = glm::cross(part.P[b] - part.P[a], part.P[c] - part.P[a]);

					if (glm::dot(face, part.N[a] + part.N[b] + part.N[c]) < 0.0f)
					{
						std::swap(b, c);
					}

					mesh.Mesh.AddTriangle(base + a, base + b, base + c);
				}
			}
		}

		glm::mat3 RotX(float degrees)
		{
			return glm::mat3(glm::rotate(glm::mat4(1.0f), glm::radians(degrees), glm::vec3(1, 0, 0)));
		}

		glm::mat3 RotZ(float degrees)
		{
			return glm::mat3(glm::rotate(glm::mat4(1.0f), glm::radians(degrees), glm::vec3(0, 0, 1)));
		}

		glm::mat3 RotY(float degrees)
		{
			return glm::mat3(glm::rotate(glm::mat4(1.0f), glm::radians(degrees), glm::vec3(0, 1, 0)));
		}

		const glm::mat3 Id(1.0f);

		glm::vec3 B(Joint joint) { return BindPositions()[joint]; }

		// --- Sculpted bodies ------------------------------------------------------------------------

		// One continuous surface lofted through stations: limbs, trunks and heads with cloth folds and
		// muscle shaped into the mesh itself. Angle 0 faces forward (away from Back).
		struct Loft
		{
			struct Station
			{
				glm::vec3 C;
				float Side;	 // Half width.
				float Depth; // Half depth.
			};

			std::vector<Station> Stations;
			std::function<float(float, const glm::vec3&)> Relief;	 // Metres out along the ring, from the angle and the centre line.
			std::function<glm::vec3(glm::vec3)> Shape;				 // Last say on a point (a flat sole).
			std::function<SkinInfluence(const glm::vec3&)> Skin;	 // From the centre line.
			std::function<float(float)> Open;						 // Half angle left open at the front, by station.
			glm::vec3 Back{ 0.0f, 0.0f, 1.0f };
			float Square = 1.0f; // Below 1 squares the rings off.

			Station Mid(float s) const
			{
				const int last = static_cast<int>(Stations.size()) - 1;
				const int i = std::clamp(static_cast<int>(std::floor(s)), 0, last - 1);
				const float t = std::clamp(s - static_cast<float>(i), 0.0f, 1.0f);
				const auto& a = Stations[static_cast<std::size_t>(std::max(i - 1, 0))];
				const auto& b = Stations[static_cast<std::size_t>(i)];
				const auto& c = Stations[static_cast<std::size_t>(i + 1)];
				const auto& d = Stations[static_cast<std::size_t>(std::min(i + 2, last))];
				const auto curve = [t](auto p0, auto p1, auto p2, auto p3)
				{ return 0.5f * (2.0f * p1 + (p2 - p0) * t + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * (t * t) + (3.0f * p1 - p0 - 3.0f * p2 + p3) * (t * t * t)); };
				return { curve(a.C, b.C, c.C, d.C), std::max(curve(a.Side, b.Side, c.Side, d.Side), 0.0f), std::max(curve(a.Depth, b.Depth, c.Depth, d.Depth), 0.0f) };
			}

			glm::vec3 At(float s, float angle, float lift) const
			{
				const float last = static_cast<float>(Stations.size() - 1);
				const Station m = Mid(s);
				const glm::vec3 t = glm::normalize(Mid(std::min(s + 0.05f, last)).C - Mid(std::max(s - 0.05f, 0.0f)).C + glm::vec3(0.0f, 1e-6f, 0.0f));
				const glm::vec3 z = glm::normalize(Back - t * glm::dot(Back, t));
				const glm::vec3 x = glm::cross(t, z);
				const auto bend = [this](float v) { return Square == 1.0f ? v : std::copysign(std::pow(std::abs(v), Square), v); };
				const glm::vec3 ring = x * (bend(std::sin(angle)) * m.Side) - z * (bend(std::cos(angle)) * m.Depth);
				const glm::vec3 out = x * std::sin(angle) - z * std::cos(angle);
				const float relief = Relief ? Relief(angle, m.C) : 0.0f;
				const float pinch = std::min(1.0f, std::max(m.Side, m.Depth) / 0.02f); // Nothing sticks out of a closed end.
				const glm::vec3 p = m.C + ring + out * ((relief + lift) * pinch);
				return Shape ? Shape(p) : p;
			}
		};

		float Mirrored(float t)
		{
			const float f = t - 2.0f * std::floor(t * 0.5f);
			return std::min(f > 1.0f ? 2.0f - f : f, 0.999f);
		}

		// The surface as a grid. A panel (a part of it, raised) turns its rim in with a bevel.
		Part Surface(const Loft& loft, int segments, int rings, const glm::vec2& repeat, float lift = 0.0f, glm::vec2 stations = { 0.0f, -1.0f },
			glm::vec2 angles = { 0.0f, 2.0f * Pi })
		{
			Part part;
			const bool panel = stations.y >= 0.0f;
			const float s0 = stations.x;
			const float s1 = panel ? stations.y : static_cast<float>(loft.Stations.size() - 1);
			const bool closed = !loft.Open && angles.y - angles.x > 2.0f * Pi - 1e-3f;
			// Half the panel's rings and segments beside its rim make the bevel crisp.
			const auto spread = [panel](int i, int count)
			{
				if (!panel)
				{
					return static_cast<float>(i) / static_cast<float>(count);
				}

				if (i <= 1 || i >= count - 1)
				{
					return i == 0 ? 0.0f : i == 1 ? 0.035f : i == count ? 1.0f : 0.965f;
				}

				return 0.035f + 0.93f * static_cast<float>(i - 1) / static_cast<float>(count - 2);
			};

			for (int r = 0; r <= rings; ++r)
			{
				const float s = glm::mix(s0, s1, spread(r, rings));
				const float open = loft.Open ? loft.Open(s) : 0.0f;

				for (int k = 0; k <= segments; ++k)
				{
					const float u = closed ? static_cast<float>(k) / static_cast<float>(segments) : spread(k, segments);
					const float angle = loft.Open ? glm::mix(open, 2.0f * Pi - open, u) : glm::mix(angles.x, angles.y, u);
					const bool rim = panel && (r == 0 || r == rings || (!closed && (k == 0 || k == segments)));
					part.P.push_back(loft.At(s, angle, rim ? -0.004f : lift));
					part.Uv.push_back({ Mirrored(u * repeat.x), Mirrored(static_cast<float>(r) / static_cast<float>(rings) * repeat.y) });
					part.W.push_back(loft.Skin(loft.Mid(s).C));
				}
			}

			Grid(part, 0, rings, segments);
			const auto at = [&](int r, int k) { return part.P[static_cast<std::size_t>(r * (segments + 1) + k)]; };

			for (int r = 0; r <= rings; ++r)
			{
				const float s = glm::mix(s0, s1, spread(r, rings));
				const glm::vec3 centre = loft.Mid(s).C;

				for (int k = 0; k <= segments; ++k)
				{
					const int k0 = k > 0 ? k - 1 : closed ? segments - 1 : 0;
					const int k1 = k < segments ? k + 1 : closed ? 1 : segments;
					const glm::vec3 across = at(r, k1) - at(r, k0);
					const glm::vec3 along = at(std::min(r + 1, rings), k) - at(std::max(r - 1, 0), k);
					glm::vec3 n = glm::cross(across, along);

					if (glm::dot(across, across) < 1e-9f || glm::dot(n, n) < 1e-16f)
					{
						// A closed end: it faces along the centre line.
						n = r > rings / 2 ? centre - loft.Mid(std::max(s - 0.2f, 0.0f)).C : centre - loft.Mid(s + 0.2f).C;
					}
					else if (glm::dot(n, at(r, k) - centre) < 0.0f)
					{
						n = -n;
					}

					part.N.push_back(glm::normalize(n));
				}
			}

			return part;
		}

		// The same surface seen from inside (a hood, a collar).
		Part Lining(Part part, float thickness)
		{
			for (std::size_t i = 0; i < part.P.size(); ++i)
			{
				part.P[i] -= part.N[i] * thickness;
				part.N[i] = -part.N[i];
			}

			return part;
		}

		float Bump(float x, float width) { return std::exp(-(x / width) * (x / width)); }

		// Cloth gathered across a limb: uneven ridges that wrap round it.
		float Folds(float angle, float along, float frequency, int seed)
		{
			const float n = Noise(std::cos(angle) * 1.3f + along * frequency * 0.22f + 7.0f, along * frequency + std::sin(angle + float(seed)) * 1.25f + 90.0f, seed);
			const float ridge = 1.0f - std::abs(2.0f * n - 1.0f);
			return ridge * ridge - 0.35f;
		}

		// How a body is dressed: tiles, and how loosely the cloth hangs (0 a tight suit .. 1 baggy).
		struct Dress
		{
			int Top = Hoodie;
			int Sleeve = Hoodie;
			int Cuff = Rib;
			int Legs = Cargo;
			int Shoes = Boots;
			int Hands = Glove;
			float Loose = 1.0f;
			float Muscle = 0.0f;
			float Bulk = 1.0f;
			bool Hem = true; // A jacket's ribbed hem and cuffs.
		};

		struct BodyLofts
		{
			Loft Trunk, Hips;
			std::array<Loft, 2> Arm, Leg;
		};

		BodyLofts MakeBody(const Dress& d)
		{
			BodyLofts body;
			const float loose = d.Loose;
			const float muscle = d.Muscle;
			const float k = d.Bulk;
			const float slack = 0.012f * loose;
			body.Trunk.Stations = { { { 0, 0.895f, 0 }, 0.12f * k, 0.09f * k }, { { 0, 0.9f, 0 }, 0.158f * k + slack, 0.112f * k + slack }, { { 0, 0.96f, 0 }, 0.16f * k + slack, 0.114f * k + slack },
				{ { 0, 1.07f, 0 }, 0.146f * k + slack * 1.6f, 0.106f * k + slack * 1.6f }, { { 0, 1.2f, -0.002f }, 0.166f * k + slack, 0.116f * k + slack },
				{ { 0, 1.32f, -0.004f }, 0.192f * k + slack * 0.6f, 0.128f * k + slack * 0.6f }, { { 0, 1.4f, 0.0f }, 0.192f * k, 0.124f * k }, { { 0, 1.46f, 0.006f }, 0.158f * k, 0.103f * k },
				{ { 0, 1.5f, 0.01f }, 0.1f * k, 0.082f * k }, { { 0, 1.535f, 0.008f }, 0.066f, 0.068f }, { { 0, 1.57f, 0.004f }, 0.056f, 0.06f } };
			body.Trunk.Square = 0.9f;
			body.Trunk.Skin = [](const glm::vec3& p)
			{
				if (p.y < 1.04f)
				{
					return Two(Pelvis, Spine, Engine::Smooth01(std::clamp((p.y - 0.94f) / 0.1f, 0.0f, 1.0f)));
				}

				if (p.y < 1.32f)
				{
					return Two(Spine, Chest, Engine::Smooth01(std::clamp((p.y - 1.12f) / 0.18f, 0.0f, 1.0f)));
				}

				return Two(Chest, Neck, Engine::Smooth01(std::clamp((p.y - 1.47f) / 0.08f, 0.0f, 1.0f)));
			};
			body.Trunk.Relief = [loose, muscle](float angle, const glm::vec3& p)
			{
				const float a = std::abs(std::remainder(angle, 2.0f * Pi)); // 0 front .. Pi back.
				float r = loose * (0.024f * Folds(angle, p.y, 13.0f, 3) + 0.009f * Folds(angle, p.y, 31.0f, 5)) * (0.45f + 0.55f * Bump(p.y - 1.05f, 0.12f)) * (p.y > 0.93f && p.y < 1.45f ? 1.0f : 0.0f);
				const float chest = 0.5f * loose + muscle;
				r += chest * 0.017f * Bump(a - 0.5f, 0.4f) * Bump(p.y - 1.375f, 0.055f);
				r -= muscle * 0.009f * Bump(a, 0.09f) * Bump(p.y - 1.25f, 0.17f);
				r += muscle * 0.007f * Bump(a - 0.26f, 0.17f) * Bump(p.y - 1.15f, 0.12f) * (0.4f + 0.6f * std::abs(std::sin((p.y - 1.04f) * 52.0f)));
				r += muscle * 0.012f * Bump(a - 1.7f, 0.4f) * Bump(p.y - 1.29f, 0.09f);						// Lats.
				r += chest * 0.012f * Bump(a - 2.5f, 0.35f) * Bump(p.y - 1.39f, 0.06f);						// Shoulder blades.
				r -= chest * 0.01f * Bump(a - Pi, 0.14f) * Bump(p.y - 1.22f, 0.2f);							// The spine.
				return r;
			};
			body.Hips.Stations = { { { 0, 0.825f, 0 }, 0.0f, 0.0f }, { { 0, 0.85f, 0 }, 0.09f * k, 0.07f * k }, { { 0, 0.9f, 0.002f }, 0.15f * k, 0.105f * k }, { { 0, 0.97f, 0.002f }, 0.163f * k, 0.115f * k },
				{ { 0, 1.04f, 0 }, 0.15f * k, 0.105f * k } };
			body.Hips.Skin = [](const glm::vec3& p) { return Two(Pelvis, Spine, 0.4f * std::clamp((p.y - 0.98f) / 0.06f, 0.0f, 1.0f)); };

			for (int side = 0; side < 2; ++side)
			{
				const float x = side == 0 ? -1.0f : 1.0f;
				const Joint shoulder = side == 0 ? ShoulderL : ShoulderR;
				const Joint arm = side == 0 ? ArmL : ArmR;
				const Joint fore = side == 0 ? ForearmL : ForearmR;
				const Joint hand = side == 0 ? HandL : HandR;
				const Joint thigh = side == 0 ? ThighL : ThighR;
				const Joint shin = side == 0 ? ShinL : ShinR;
				const Joint foot = side == 0 ? FootL : FootR;
				const float cloth = 0.009f * loose;
				Loft& sleeve = body.Arm[static_cast<std::size_t>(side)];
				sleeve.Stations = { { { x * 0.05f, 1.462f, 0.004f }, 0.05f * k, 0.07f * k }, { { x * 0.12f, 1.462f, 0.002f }, 0.062f * k, 0.082f * k }, { { x * 0.183f, 1.437f, 0 }, 0.069f * k, 0.077f * k },
					{ { x * 0.204f, 1.375f, 0 }, 0.06f * k + cloth, 0.068f * k + cloth }, { { x * 0.204f, 1.3f, 0 }, 0.05f * k + cloth, 0.06f * k + cloth }, { { x * 0.202f, 1.23f, 0 }, 0.045f * k + cloth, 0.05f * k + cloth },
					{ { x * 0.2f, 1.17f, 0 }, 0.043f * k + cloth, 0.047f * k + cloth }, { { x * 0.2f, 1.11f, 0 }, 0.047f * k + cloth, 0.05f * k + cloth }, { { x * 0.2f, 1.03f, 0 }, 0.041f * k + cloth, 0.043f * k + cloth },
					{ { x * 0.2f, 0.965f, 0 }, 0.033f * k + cloth, 0.036f * k + cloth }, { { x * 0.2f, 0.935f, 0 }, 0.03f * k, 0.033f * k } };
				sleeve.Skin = [shoulder, arm, fore, hand](const glm::vec3& p)
				{
					if (p.y > 1.4f)
					{
						return Two(shoulder, arm, Engine::Smooth01(std::clamp((std::abs(p.x) - 0.09f) / 0.1f, 0.0f, 1.0f)));
					}

					if (p.y > 1.05f)
					{
						return Two(arm, fore, Engine::Smooth01(std::clamp((1.225f - p.y) / 0.11f, 0.0f, 1.0f)));
					}

					return Two(fore, hand, 0.5f * Engine::Smooth01(std::clamp((0.97f - p.y) / 0.04f, 0.0f, 1.0f)));
				};
				sleeve.Relief = [loose, muscle, side](float angle, const glm::vec3& p)
				{
					const float a = std::remainder(angle, 2.0f * Pi);
					float r = loose * Folds(angle, p.y, 24.0f, 11 + side) * (0.019f * Bump(p.y - 1.17f, 0.11f) + 0.015f * Bump(p.y - 0.99f, 0.05f) + 0.01f * Bump(p.y - 1.36f, 0.06f));
					r += muscle * 0.011f * Bump(a, 0.7f) * Bump(p.y - 1.3f, 0.055f);				   // Biceps.
					r += muscle * 0.009f * Bump(std::abs(a) - Pi, 0.7f) * Bump(p.y - 1.33f, 0.06f); // Triceps.
					r += muscle * 0.006f * Bump(p.y - 1.1f, 0.05f);
					return r;
				};
				Loft& leg = body.Leg[static_cast<std::size_t>(side)];
				const float trouser = 0.011f * loose;
				leg.Stations = { { { x * 0.075f, 0.99f, 0.004f }, 0.07f * k, 0.09f * k }, { { x * 0.092f, 0.92f, 0.004f }, 0.082f * k, 0.1f * k }, { { x * 0.1f, 0.83f, 0 }, 0.081f * k + trouser, 0.093f * k + trouser },
					{ { x * 0.102f, 0.72f, -0.002f }, 0.07f * k + trouser, 0.08f * k + trouser }, { { x * 0.101f, 0.61f, -0.002f }, 0.057f * k + trouser, 0.063f * k + trouser },
					{ { x * 0.1f, 0.52f, -0.002f }, 0.052f * k + trouser, 0.057f * k + trouser }, { { x * 0.1f, 0.42f, 0.008f }, 0.055f * k + trouser, 0.062f * k + trouser },
					{ { x * 0.1f, 0.31f, 0.006f }, 0.048f * k + trouser, 0.052f * k + trouser }, { { x * 0.1f, 0.21f, 0.002f }, 0.042f * k + trouser * 1.5f, 0.045f * k + trouser * 1.5f },
					{ { x * 0.1f, 0.15f, 0 }, 0.043f * k + trouser * 1.7f, 0.047f * k + trouser * 1.7f }, { { x * 0.1f, 0.135f, 0 }, 0.03f, 0.03f } };
				leg.Skin = [thigh, shin, foot](const glm::vec3& p)
				{
					if (p.y > 0.75f)
					{
						return Two(Pelvis, thigh, Engine::Smooth01(std::clamp((1.0f - p.y) / 0.13f, 0.0f, 1.0f)));
					}

					if (p.y > 0.3f)
					{
						return Two(thigh, shin, Engine::Smooth01(std::clamp((0.585f - p.y) / 0.13f, 0.0f, 1.0f)));
					}

					return Two(shin, foot, 0.4f * Engine::Smooth01(std::clamp((0.18f - p.y) / 0.05f, 0.0f, 1.0f)));
				};
				leg.Relief = [loose, muscle, side](float angle, const glm::vec3& p)
				{
					const float a = std::remainder(angle, 2.0f * Pi);
					float r = loose * Folds(angle, p.y, 19.0f, 31 + side) * (0.02f * Bump(p.y - 0.5f, 0.12f) + 0.022f * Bump(p.y - 0.2f, 0.08f) + 0.014f * Bump(p.y - 0.86f, 0.07f) + 0.005f);
					r += muscle * 0.012f * Bump(std::abs(a) - 0.35f, 0.5f) * Bump(p.y - 0.72f, 0.12f);	  // Quads.
					r += muscle * 0.014f * Bump(std::abs(a) - Pi, 0.7f) * Bump(p.y - 0.41f, 0.07f); // Calves.
					r += muscle * 0.005f * Bump(a, 0.6f) * Bump(p.y - 0.53f, 0.03f);
					return r;
				};
			}

			return body;
		}

		// A clenched fist: the palm, four curled fingers and the thumb across them.
		void AddFist(SkinnedMeshData& mesh, int side, int tile)
		{
			const float x = side == 0 ? -1.0f : 1.0f;
			const Joint hand = side == 0 ? HandL : HandR;
			const auto skin = [hand](const glm::vec3&) { return One(hand); };
			Loft palm;
			palm.Stations = { { { x * 0.2f, 0.965f, 0 }, 0.026f, 0.03f }, { { x * 0.2f, 0.925f, 0 }, 0.026f, 0.031f }, { { x * 0.203f, 0.89f, 0 }, 0.022f, 0.041f }, { { x * 0.205f, 0.85f, 0 }, 0.02f, 0.044f },
				{ { x * 0.203f, 0.835f, 0 }, 0.012f, 0.036f }, { { x * 0.203f, 0.83f, 0 }, 0.0f, 0.0f } };
			palm.Skin = skin;
			Append(mesh, Surface(palm, 14, 12, { 2, 1 }), tile);

			for (int f = 0; f < 4; ++f)
			{
				const float z = -0.031f + 0.0205f * static_cast<float>(f);
				const float r = f == 3 ? 0.0095f : 0.0112f;
				Loft finger;
				finger.Stations = { { { x * 0.209f, 0.862f, z }, r, r }, { { x * 0.211f, 0.834f, z }, r * 1.08f, r * 1.08f }, { { x * 0.192f, 0.822f, z }, r, r }, { { x * 0.175f, 0.831f, z }, r, r },
					{ { x * 0.176f, 0.853f, z }, r * 0.9f, r * 0.9f }, { { x * 0.181f, 0.862f, z }, 0.0f, 0.0f } };
				finger.Skin = skin;
				Append(mesh, Surface(finger, 8, 11, { 1, 1 }), tile);
			}

			Loft thumb;
			thumb.Stations = { { { x * 0.193f, 0.91f, -0.026f }, 0.013f, 0.013f }, { { x * 0.182f, 0.882f, -0.044f }, 0.0135f, 0.0135f }, { { x * 0.169f, 0.858f, -0.038f }, 0.012f, 0.012f },
				{ { x * 0.163f, 0.848f, -0.016f }, 0.0105f, 0.0105f }, { { x * 0.164f, 0.846f, -0.006f }, 0.0f, 0.0f } };
			thumb.Back = { 0.0f, 1.0f, 0.0f };
			thumb.Skin = skin;
			Append(mesh, Surface(thumb, 8, 10, { 1, 1 }), tile);
		}

		void AddBoot(SkinnedMeshData& mesh, int side, int tile, float top)
		{
			const float x = (side == 0 ? -1.0f : 1.0f) * 0.1f;
			const Joint shin = side == 0 ? ShinL : ShinR;
			const Joint foot = side == 0 ? FootL : FootR;
			Loft shaft;
			shaft.Stations = { { { x, top, 0.004f }, 0.048f, 0.052f }, { { x, top - 0.005f, 0.004f }, 0.054f, 0.058f }, { { x, glm::mix(top, 0.1f, 0.5f), 0.003f }, 0.049f, 0.053f }, { { x, 0.1f, 0.002f }, 0.045f, 0.055f },
				{ { x, 0.05f, 0.0f }, 0.044f, 0.06f } };
			shaft.Skin = [shin, foot](const glm::vec3& p) { return Two(shin, foot, Engine::Smooth01(std::clamp((0.16f - p.y) / 0.08f, 0.0f, 1.0f))); };
			shaft.Relief = [side](float a, const glm::vec3& p) { return 0.006f * Folds(a, p.y, 34.0f, 51 + side) * Bump(p.y - 0.12f, 0.05f); };
			Append(mesh, Surface(shaft, 18, 12, { 2, 1 }), tile);
			Loft shoe;
			shoe.Back = { 0.0f, -1.0f, 0.0f };
			shoe.Skin = [foot](const glm::vec3&) { return One(foot); };
			shoe.Stations = { { { x, 0.05f, 0.072f }, 0.0f, 0.0f }, { { x, 0.05f, 0.066f }, 0.034f, 0.044f }, { { x, 0.055f, 0.03f }, 0.043f, 0.052f }, { { x, 0.056f, -0.03f }, 0.044f, 0.054f }, { { x, 0.046f, -0.09f }, 0.05f, 0.042f },
				{ { x, 0.04f, -0.145f }, 0.046f, 0.034f }, { { x, 0.037f, -0.178f }, 0.03f, 0.024f }, { { x, 0.036f, -0.187f }, 0.0f, 0.0f } };
			shoe.Relief = [](float a, const glm::vec3& p) { return 0.0035f * std::sin(p.z * 190.0f) * Bump(std::remainder(a, 2.0f * Pi), 0.9f) * Bump(p.z + 0.075f, 0.03f); };
			shoe.Shape = [](glm::vec3 p) { return glm::vec3(p.x, std::max(p.y, 0.016f), p.z); };
			Append(mesh, Surface(shoe, 18, 22, { 2, 1 }), tile);
			Loft sole = shoe;
			sole.Relief = {};

			for (auto& station : sole.Stations)
			{
				station.C.y = 0.014f;
				station.Side = station.Side > 0.0f ? station.Side + 0.005f : 0.0f;
				station.Depth = station.Depth > 0.0f ? 0.014f : 0.0f;
			}

			sole.Square = 0.6f;
			sole.Shape = {};
			Append(mesh, Surface(sole, 18, 18, { 2, 2 }), Rubber);
		}

		Loft HeadLoft(float grow, bool face)
		{
			Loft head;
			head.Stations = { { { 0, 1.5f, 0.006f }, 0.056f, 0.06f }, { { 0, 1.555f, 0.002f }, 0.053f, 0.057f }, { { 0, 1.592f, -0.006f }, 0.051f, 0.066f }, { { 0, 1.618f, -0.016f }, 0.053f, 0.079f }, { { 0, 1.65f, -0.009f }, 0.063f, 0.088f },
				{ { 0, 1.69f, -0.002f }, 0.071f, 0.093f }, { { 0, 1.73f, 0.004f }, 0.076f, 0.097f }, { { 0, 1.77f, 0.009f }, 0.075f, 0.095f }, { { 0, 1.803f, 0.012f }, 0.062f, 0.08f }, { { 0, 1.824f, 0.013f }, 0.036f, 0.048f },
				{ { 0, 1.831f, 0.013f }, 0.0f, 0.0f } };

			for (auto& station : head.Stations)
			{
				station.Side += station.Side > 0.0f ? grow : 0.0f;
				station.Depth += station.Depth > 0.0f ? grow : 0.0f;
				station.C.y += grow * std::clamp((station.C.y - 1.7f) / 0.12f, 0.0f, 1.0f);
			}

			head.Skin = [](const glm::vec3& p) { return p.y < 1.54f ? Two(Chest, Neck, Engine::Smooth01(std::clamp((p.y - 1.49f) / 0.05f, 0.0f, 1.0f))) : Two(Neck, Head, Engine::Smooth01(std::clamp((p.y - 1.55f) / 0.05f, 0.0f, 1.0f))); };

			if (face)
			{
				head.Relief = [](float angle, const glm::vec3& p)
				{
					const float a = std::remainder(angle, 2.0f * Pi);
					const float side = std::abs(a);
					const float y = p.y;
					float r = 0.024f * Bump(a, 0.12f) * Bump(y - 1.684f, y < 1.684f ? 0.009f : 0.022f); // The nose, cut under its tip.
					r += 0.006f * Bump(side - 0.15f, 0.07f) * Bump(y - 1.678f, 0.008f);
					r -= 0.012f * Bump(side - 0.36f, 0.17f) * Bump(y - 1.714f, 0.013f); // Eye sockets under the brow.
					r += 0.007f * Bump(side - 0.25f, 0.32f) * Bump(y - 1.737f, 0.009f);
					r += 0.006f * Bump(side - 0.66f, 0.24f) * Bump(y - 1.69f, 0.017f); // Cheekbones.
					r -= 0.005f * Bump(side - 0.75f, 0.25f) * Bump(y - 1.655f, 0.016f);
					r += 0.006f * Bump(a, 0.27f) * (Bump(y - 1.656f, 0.005f) + Bump(y - 1.643f, 0.006f)); // Lips.
					r += 0.009f * Bump(a, 0.3f) * Bump(y - 1.62f, 0.011f); // The chin.
					r += 0.005f * Bump(side - 1.0f, 0.3f) * Bump(y - 1.622f, 0.012f); // The jaw's corner.
					r += 0.008f * Bump(a, 0.12f) * Bump(y - 1.565f, 0.012f);
					return r;
				};
			}

			return head;
		}

		void AddFace(SkinnedMeshData& m, bool ears)
		{
			Append(m, Surface(HeadLoft(0.0f, true), 40, 64, { 2, 2 }), Skin);

			for (int side = 0; side < 2; ++side)
			{
				const float s = side == 0 ? -1.0f : 1.0f;
				Append(m, Ellipsoid({ s * 0.031f, 1.7135f, -0.0755f }, glm::vec3(0.0112f), Id, Head, -1, 0.0f, 10, 8), Eye);
				Append(m, Ellipsoid({ s * 0.0315f, 1.7135f, -0.0845f }, { 0.0052f, 0.0052f, 0.0032f }, Id, Head, -1, 0.0f, 8, 6), Hair);
				Append(m, Ellipsoid({ s * 0.031f, 1.7185f, -0.0775f }, { 0.0135f, 0.0075f, 0.0115f }, RotX(-12.0f), Head, -1, 0.0f, 10, 6), Skin); // The lid.
				Append(m, Box({ s * 0.034f, 1.7355f, -0.0905f }, { 0.0165f, 0.0028f, 0.004f }, RotZ(s * 9.0f) * RotY(s * -20.0f), Head), Hair);

				if (ears)
				{
					Append(m, Ellipsoid({ s * 0.0785f, 1.697f, 0.012f }, { 0.007f, 0.029f, 0.018f }, RotY(s * 18.0f), Head, -1, 0.0f, 10, 8), Skin);
				}
			}

			Append(m, Box({ 0.0f, 1.6495f, -0.0985f }, { 0.019f, 0.0011f, 0.004f }, Id, Head), Mouth);
		}

		void AddBody(SkinnedMeshData& m, const BodyLofts& body, const Dress& d)
		{
			Append(m, Surface(body.Trunk, 36, 44, { 4, 4 }), d.Top);
			Append(m, Surface(body.Hips, 24, 10, { 4, 2 }), d.Legs);

			for (int side = 0; side < 2; ++side)
			{
				const auto i = static_cast<std::size_t>(side);
				Append(m, Surface(body.Arm[i], 22, 40, { 2, 4 }), d.Sleeve);
				Append(m, Surface(body.Leg[i], 24, 44, { 2, 4 }), d.Legs);
				AddFist(m, side, d.Hands);
				AddBoot(m, side, d.Shoes, d.Loose > 0.0f ? 0.2f : 0.36f);

				if (d.Hem)
				{
					Append(m, Surface(body.Arm[i], 20, 5, { 2, 1 }, 0.003f, { 8.7f, 9.85f }), d.Cuff);
				}
			}

			if (d.Hem)
			{
				Append(m, Surface(body.Trunk, 36, 5, { 6, 1 }, 0.004f, { 0.95f, 1.95f }), d.Cuff);
			}
		}

		void BuildHero(CharacterMeshes& out)
		{
			auto& m = out.Body;
			Dress dress;
			dress.Top = dress.Sleeve = dress.Legs = Fabric;
			dress.Shoes = ArmorBlack;
			dress.Loose = 0.0f;
			dress.Muscle = 1.0f;
			dress.Bulk = 1.06f;
			dress.Hem = false;
			const BodyLofts body = MakeBody(dress);
			AddBody(m, body, dress);

			// Armour, plate by plate, each cut from the body's own surface and raised off it.
			const auto plate = [&](const Loft& loft, float s0, float s1, float a0, float a1, float lift, int tile, int across = 10, int along = 8)
			{ Append(m, Surface(loft, across, along, { 1, 1 }, lift, { s0, s1 }, { a0, a1 }), tile); };
			const Loft& trunk = body.Trunk;

			for (const float s : { -1.0f, 1.0f })
			{
				const auto pair = [&](float s0, float s1, float near, float far, float lift, int tile, int across = 10, int along = 8)
				{ s < 0.0f ? plate(trunk, s0, s1, -far, -near, lift, tile, across, along) : plate(trunk, s0, s1, near, far, lift, tile, across, along); };
				pair(5.2f, 6.85f, 0.035f, 1.12f, 0.01f, ArmorBlack, 14, 12); // Breastplates.
				pair(4.55f, 5.12f, 0.035f, 0.42f, 0.008f, ArmorGrey, 8, 6);	 // The abdomen.
				pair(3.95f, 4.48f, 0.035f, 0.39f, 0.008f, ArmorGrey, 8, 6);
				pair(3.35f, 3.88f, 0.035f, 0.36f, 0.008f, ArmorGrey, 8, 6);
				pair(4.4f, 5.15f, 0.5f, 1.25f, 0.007f, ArmorBlack);			// Ribs.
				pair(3.4f, 4.3f, 0.47f, 1.2f, 0.006f, ArmorBlack);
				pair(5.0f, 6.9f, 1.95f, 3.05f, 0.009f, ArmorBlack, 12, 12); // The back.
				pair(3.6f, 4.9f, 2.2f, 3.05f, 0.007f, ArmorBlack);
			}

			Append(m, Ellipsoid({ 0.0f, 1.388f, -0.146f }, { 0.075f, 0.032f, 0.01f }, Id, Chest, -1, 0.0f, 16, 6), Emblem);
			Append(m, Cone({ -0.042f, 1.398f, -0.148f }, { -0.06f, 1.448f, -0.142f }, 0.017f, Chest), Emblem);
			Append(m, Cone({ 0.042f, 1.398f, -0.148f }, { 0.06f, 1.448f, -0.142f }, 0.017f, Chest), Emblem);
			Append(m, Surface(trunk, 36, 5, { 8, 1 }, 0.012f, { 2.0f, 2.45f }), Belt);

			for (int i = 0; i < 8; ++i)
			{
				const float a = glm::radians(-84.0f + 24.0f * float(i));
				const glm::vec3 at(std::sin(a) * 0.186f, 0.985f, -std::cos(a) * 0.139f);
				Append(m, Box(at, { 0.02f, 0.027f, 0.012f }, RotY(-glm::degrees(a)), Pelvis), Belt);
			}

			for (int side = 0; side < 2; ++side)
			{
				const float s = side == 0 ? -1.0f : 1.0f;
				const Joint fore = side == 0 ? ForearmL : ForearmR;
				const Loft& arm = body.Arm[static_cast<std::size_t>(side)];
				const Loft& leg = body.Leg[static_cast<std::size_t>(side)];
				// Shoulder caps, upper arms, and gauntlets closed round the forearm.
				Append(m, Ellipsoid({ s * 0.212f, 1.447f, 0.0f }, { 0.072f, 0.062f, 0.088f }, RotZ(-s * 26.0f), side == 0 ? ArmL : ArmR, -1, 0.0f, 18, 10), ArmorBlack);
				plate(arm, 3.3f, 4.8f, 0.7f, 2.5f, 0.007f, ArmorGrey);
				plate(arm, 3.3f, 4.8f, -2.5f, -0.7f, 0.007f, ArmorGrey);
				Append(m, Surface(arm, 20, 10, { 2, 2 }, 0.008f, { 6.55f, 9.7f }), ArmorBlack);
				plate(arm, 6.9f, 9.3f, 0.5f, 2.6f, 0.013f, ArmorGrey);
				plate(arm, 6.9f, 9.3f, -2.6f, -0.5f, 0.013f, ArmorGrey);
				// Thighs, knees and greaves.
				plate(leg, 1.9f, 3.9f, -0.85f, 0.85f, 0.008f, ArmorBlack, 12, 10);
				plate(leg, 1.9f, 3.7f, 1.1f, 2.4f, 0.006f, ArmorBlack);
				plate(leg, 1.9f, 3.7f, -2.4f, -1.1f, 0.006f, ArmorBlack);
				plate(leg, 4.5f, 5.45f, -0.95f, 0.95f, 0.016f, ArmorGrey);
				plate(leg, 5.6f, 8.4f, -1.0f, 1.0f, 0.011f, ArmorBlack, 12, 10);
				plate(leg, 5.7f, 7.6f, 1.35f, 4.93f, 0.007f, ArmorBlack, 12, 8);

				// Three fins along the outside of each gauntlet, swept back.
				for (int f = 0; f < 3; ++f)
				{
					const float y = 1.11f - 0.055f * float(f);
					const glm::vec3 base(s * 0.25f, y, 0.0f);
					Append(m, Cone(base, base + glm::vec3(s * 0.045f, 0.04f, 0.022f), 0.014f, fore, 8), ArmorBlack);
				}
			}

			// The cowl: a helmet over the head with pointed cat ears; the muzzle, chin and a ruff of
			// fur show below it.
			Append(m, Ellipsoid({ 0.0f, 1.725f, 0.005f }, { 0.098f, 0.112f, 0.112f }, Id, Head, -1, 0.0f, 22, 14), ArmorBlack);
			Append(m, Ellipsoid({ 0.0f, 1.7f, -0.045f }, { 0.088f, 0.055f, 0.07f }, RotX(-10.0f), Head, -1, 0.0f, 18, 10), ArmorBlack);
			Append(m, Cone(B(EarL) + glm::vec3(0, -0.01f, 0), B(EarL) + glm::vec3(-0.035f, 0.115f, 0.015f), 0.04f, EarL, 12), ArmorBlack);
			Append(m, Cone(B(EarR) + glm::vec3(0, -0.01f, 0), B(EarR) + glm::vec3(0.035f, 0.115f, 0.015f), 0.04f, EarR, 12), ArmorBlack);
			Append(m, Ellipsoid({ 0.0f, 1.648f, -0.075f }, { 0.062f, 0.046f, 0.055f }, Id, Head, -1, 0.0f, 16, 10), FurCream);
			Append(m, Ellipsoid({ 0.0f, 1.684f, -0.127f }, { 0.017f, 0.011f, 0.012f }, Id, Head, -1, 0.0f, 10, 6), Nose);
			Append(m, Box({ 0.0f, 1.632f, -0.122f }, { 0.024f, 0.003f, 0.004f }, RotX(10.0f), Head), Mouth);

			for (int side = 0; side < 2; ++side)
			{
				const float s = side == 0 ? -1.0f : 1.0f;

				for (int w = 0; w < 3; ++w)
				{
					const glm::vec3 base(s * 0.042f, 1.662f - 0.008f * float(w), -0.112f);
					Append(m, Box(base + glm::vec3(s * 0.05f, 0.0f, 0.01f), { 0.05f, 0.0012f, 0.0012f }, RotZ(s * (6.0f - 6.0f * float(w))), Head),
						Whisker);
				}
			}

			// The cowl's neck: from inside the helmet down over the collar in one piece, bending with
			// the neck, so no pose opens a gap under his chin.
			Loft neck = HeadLoft(0.0f, false);
			neck.Stations = { { { 0, 1.465f, 0.02f }, 0.15f, 0.112f }, { { 0, 1.5f, 0.018f }, 0.122f, 0.1f }, { { 0, 1.54f, 0.012f }, 0.094f, 0.09f }, { { 0, 1.585f, 0.006f }, 0.083f, 0.087f },
				{ { 0, 1.635f, 0.006f }, 0.083f, 0.094f }, { { 0, 1.69f, 0.006f }, 0.087f, 0.1f } };
			neck.Relief = [](float angle, const glm::vec3& p)
			{
				const float a = std::abs(std::remainder(angle, 2.0f * Pi));
				return 0.007f * Bump(a - 0.75f, 0.16f) * Bump(p.y - 1.56f, 0.06f) - 0.004f * Bump(a, 0.2f) * Bump(p.y - 1.56f, 0.05f); // The two cords either side of the throat.
			};
			Append(m, Surface(neck, 36, 24, { 3, 2 }), ArmorBlack);
			Append(m, Ellipsoid({ 0.0f, 1.512f, 0.004f }, { 0.122f, 0.03f, 0.108f }, Id, Neck, -1, 0.0f, 22, 8), FurGrey);

			// The cape's mantle: a collar of armour over the shoulders and the upper back that the
			// cloth hangs from (no tail: it would cut through the cape).
			Append(m, Ellipsoid({ 0.0f, 1.49f, 0.04f }, { 0.2f, 0.055f, 0.1f }, Id, Chest, -1, 0.0f, 20, 8), ArmorBlack);

			for (int side = 0; side < 2; ++side)
			{
				const float s = side == 0 ? -1.0f : 1.0f;
				Append(m, Ellipsoid({ s * 0.17f, 1.5f, 0.035f }, { 0.09f, 0.045f, 0.09f }, RotZ(-s * 16.0f), side == 0 ? ShoulderL : ShoulderR, -1, 0.0f, 14, 6),
					ArmorBlack);
			}

			// Eyes: white lenses narrowed to an angry slant.
			for (int side = 0; side < 2; ++side)
			{
				const float s = side == 0 ? -1.0f : 1.0f;
				Append(out.Eyes, Ellipsoid({ s * 0.04f, 1.728f, -0.1f }, { 0.027f, 0.0105f, 0.012f }, RotZ(s * 14.0f) * RotY(s * 18.0f), Head, -1, 0.0f, 12, 6),
					Lens);
			}

			// Fur shells: the muzzle (cream rows), the ruff and the tail (grey tabby rows).
			AppendShells(out.Fur, Ellipsoid({ 0.0f, 1.648f, -0.075f }, { 0.062f, 0.046f, 0.055f }, Id, Head, -1, 0.0f, 16, 10), 0.008f, 0.0f, 0.22f);
			AppendShells(out.Fur, Ellipsoid({ 0.0f, 1.512f, 0.004f }, { 0.122f, 0.03f, 0.108f }, Id, Neck, -1, 0.0f, 22, 8), 0.02f, 0.3f, 0.5f, 2.0f);
		}

		// A collar or hood edge standing round the neck.
		void AddHoodDown(SkinnedMeshData& m, int tile)
		{
			Loft roll;
			roll.Stations = { { { 0, 1.485f, 0.02f }, 0.1f, 0.095f }, { { 0, 1.515f, 0.03f }, 0.112f, 0.112f }, { { 0, 1.55f, 0.034f }, 0.098f, 0.105f }, { { 0, 1.565f, 0.03f }, 0.078f, 0.085f }, { { 0, 1.54f, 0.02f }, 0.064f, 0.07f } };
			roll.Skin = [](const glm::vec3&) { return Two(Chest, Neck, 0.4f); };
			roll.Relief = [](float a, const glm::vec3& p) { return 0.014f * Folds(a, p.y, 26.0f, 71) + 0.022f * Bump(std::abs(std::remainder(a, 2.0f * Pi)) - Pi, 0.9f); };
			Append(m, Surface(roll, 30, 16, { 4, 1 }), tile);
		}

		void BuildThug(CharacterMeshes& out, bool bat)
		{
			auto& m = out.Body;
			Dress dress;
			dress.Top = dress.Sleeve = bat ? Bomber : Hoodie;
			dress.Bulk = bat ? 1.12f : 1.05f;
			const BodyLofts body = MakeBody(dress);
			AddBody(m, body, dress);
			AddFace(m, bat);
			// The zip down the front, chest pocket flaps, a belt's worth of pouches.
			Append(m, Surface(body.Trunk, 4, 26, { 1, 6 }, 0.004f, { 1.0f, 7.3f }, { -0.035f, 0.035f }), Steel);

			for (const float s : { -1.0f, 1.0f })
			{
				const glm::vec2 pocket = s < 0.0f ? glm::vec2(-0.95f, -0.16f) : glm::vec2(0.16f, 0.95f);
				Append(m, Surface(body.Trunk, 8, 6, { 1, 1 }, 0.007f, bat ? glm::vec2(4.6f, 5.4f) : glm::vec2(2.1f, 3.6f), pocket), dress.Top);
			}

			for (int side = 0; side < 2; ++side)
			{
				// Cargo pockets on the thighs; pads on the knees of the ones who came prepared.
				const Loft& leg = body.Leg[static_cast<std::size_t>(side)];
				const glm::vec2 outside = side == 0 ? glm::vec2(1.0f, 2.2f) : glm::vec2(-2.2f, -1.0f);
				Append(m, Surface(leg, 8, 6, { 1, 1 }, 0.012f, { 2.6f, 3.8f }, outside), Cargo);

				if (bat)
				{
					Append(m, Surface(leg, 10, 8, { 1, 1 }, 0.017f, { 4.4f, 5.6f }, { -1.0f, 1.0f }), Rubber);
				}
			}

			if (bat)
			{
				// A wool hat pulled down to the brows, its edge turned up, and a scarf.
				Loft hat = HeadLoft(0.007f, false);
				hat.Relief = [](float a, const glm::vec3& p) { return 0.006f * Folds(a, p.y, 30.0f, 81) * Bump(p.y - 1.8f, 0.03f); };
				hat.Stations.back().C.y += 0.012f;
				Append(m, Surface(hat, 28, 14, { 6, 2 }, 0.0f, { 6.25f, 10.0f }), Beanie);
				Append(m, Surface(hat, 28, 5, { 6, 1 }, 0.006f, { 6.15f, 6.95f }), Beanie);
				AddHoodDown(m, Rib);
				Append(m, Tube({ 0.186f, 0.843f, 0.03f }, { 0.186f, 0.75f, -0.8f }, 0.014f, 0.034f, HandR, -1, 16, 10), Wood);
			}
			else
			{
				// The hood up, shadowing the face, and a mask over the mouth.
				Loft hood = HeadLoft(0.026f, false);
				hood.Stations[0] = { { 0, 1.47f, 0.02f }, 0.105f, 0.095f };
				hood.Stations[1] = { { 0, 1.53f, 0.018f }, 0.094f, 0.094f };
				hood.Stations[2].Side += 0.018f;
				hood.Stations[3].Side += 0.012f;
				hood.Open = [](float s) { return glm::mix(0.12f, 0.8f, Engine::Smooth01(std::clamp((s - 1.0f) / 2.0f, 0.0f, 1.0f))) * (1.0f - Engine::Smooth01(std::clamp((s - 6.6f) / 1.6f, 0.0f, 1.0f))); };
				hood.Relief = [](float a, const glm::vec3& p)
				{ return 0.01f * Folds(a, p.y, 19.0f, 83) + 0.014f * Bump(std::abs(std::remainder(a, 2.0f * Pi)) - Pi, 0.6f) * Bump(p.y - 1.8f, 0.05f) + 0.012f * Bump(std::remainder(a, 2.0f * Pi), 0.7f) * Bump(p.y - 1.79f, 0.03f); };
				const Part shell = Surface(hood, 34, 34, { 4, 4 });
				Append(m, shell, Hoodie);
				Append(m, Lining(shell, 0.006f), Hoodie);
				Loft mask = HeadLoft(0.005f, true);
				Append(m, Surface(mask, 24, 14, { 4, 2 }, 0.004f, { 1.7f, 4.78f }, { -1.75f, 1.75f }), Rib);
			}
		}

		void BuildNinja(CharacterMeshes& out)
		{
			auto& m = out.Body;
			Dress dress;
			dress.Top = dress.Sleeve = dress.Legs = dress.Hands = dress.Shoes = NinjaCloth;
			dress.Loose = 0.55f;
			dress.Muscle = 0.35f;
			dress.Bulk = 0.97f;
			dress.Hem = false;
			const BodyLofts body = MakeBody(dress);
			AddBody(m, body, dress);
			AddFace(m, false);
			Append(m, Surface(body.Trunk, 34, 7, { 6, 1 }, 0.01f, { 1.9f, 2.9f }), NinjaRed);
			Append(m, Tube({ 0.06f, 1.0f, 0.125f }, { 0.1f, 0.74f, 0.17f }, 0.022f, 0.014f, Pelvis, -1, 10, 6), NinjaRed);
			// The cowl leaves only the eyes.
			Loft cowl = HeadLoft(0.008f, true);
			Append(m, Surface(cowl, 34, 20, { 4, 3 }, 0.003f, { 0.0f, 5.25f }), NinjaCloth);
			Append(m, Surface(cowl, 34, 14, { 4, 2 }, 0.003f, { 6.05f, 10.0f }), NinjaCloth);
			Append(m, Surface(cowl, 20, 8, { 3, 1 }, 0.002f, { 5.0f, 6.3f }, { 1.0f, 2.0f * Pi - 1.0f }), NinjaCloth);
			Append(m, Surface(cowl, 34, 5, { 6, 1 }, 0.008f, { 6.1f, 6.75f }), NinjaRed);
			Append(m, Tube({ 0.0f, 1.75f, 0.11f }, { 0.04f, 1.58f, 0.24f }, 0.014f, 0.008f, Head, -1, 8, 6), NinjaRed);

			for (int side = 0; side < 2; ++side)
			{
				const Loft& arm = body.Arm[static_cast<std::size_t>(side)];
				const Loft& leg = body.Leg[static_cast<std::size_t>(side)];
				Append(m, Surface(arm, 18, 8, { 2, 1 }, 0.007f, { 7.0f, 9.2f }), ArmorGrey);
				Append(m, Surface(leg, 14, 10, { 2, 1 }, 0.008f, { 5.6f, 8.2f }, { -1.5f, 1.5f }), ArmorGrey);
				Append(m, Surface(body.Trunk, 12, 10, { 1, 1 }, 0.008f, { 4.6f, 6.7f }, side == 0 ? glm::vec2(-1.1f, -0.03f) : glm::vec2(0.03f, 1.1f)), ArmorBlack);
			}

			// A blade across the back: scabbard, guard and a bound grip.
			Append(m, Tube({ -0.17f, 1.08f, 0.165f }, { 0.13f, 1.48f, 0.175f }, 0.017f, 0.019f, Chest, -1, 10, 6), ArmorBlack);
			Append(m, Ellipsoid({ 0.138f, 1.49f, 0.175f }, { 0.034f, 0.007f, 0.034f }, RotZ(-37.0f), Chest, -1, 0.0f, 14, 6), Steel);
			Append(m, Tube({ 0.14f, 1.495f, 0.175f }, { 0.25f, 1.64f, 0.18f }, 0.013f, 0.013f, Chest, -1, 8, 6), NinjaRed);
		}

		// --- Textures -------------------------------------------------------------------------

		struct TileLook
		{
			glm::vec3 Color; // sRGB 0..255.
			float Roughness;
			float Metal;
			float Height = 0.5f; // Relief for the normal map, 0..1.
		};

		// Noise that wraps across one tile (a tile repeats over a part, so its edges must meet):
		// u, v in 0..1 of the tile, `cells` lattice cells across it.
		float TileNoise(float u, float v, int cells, int seed)
		{
			return Bake::TileNoise(u * float(cells), v * float(cells), cells, seed);
		}

		float TileFbm(float u, float v, int cells, int seed)
		{
			float sum = 0.0f;
			float amp = 0.5f;

			for (int o = 0; o < 4; ++o)
			{
				sum += amp * TileNoise(u, v, cells, seed + o * 31);
				cells *= 2;
				amp *= 0.5f;
			}

			return sum / 0.9375f;
		}

		// Distance to the nearest line of a grid of `count` lines across the tile (0 on a line).
		float GridLine(float t, float count)
		{
			const float f = std::fmod(t * count, 1.0f);
			return std::min(f, 1.0f - f) / count;
		}

		// Thin random scratches along one direction (brushed metal, worn leather).
		float Scratches(float u, float v, int seed)
		{
			const float row = v * 160.0f;
			const int line = int(row);
			const float along = Hash(line, 0, seed);
			const float lengthwise = TileNoise(u + along, float(line) / 160.0f, 6, seed + 1);
			return (std::fmod(row, 1.0f) < 0.35f && lengthwise > 0.72f) ? 1.0f : 0.0f;
		}

		// A real material per tile: colour, roughness, metal and relief, all of it tiling.
		TileLook Describe(int tile, float x, float y)
		{
			const float u = x / float(TileSize);
			const float v = y / float(TileSize);
			const float grain = TileFbm(u, v, 8, tile * 7 + 1);			// Broad mottling.
			const float micro = TileNoise(u, v, 64, tile * 7 + 2);		// Fine surface grain.
			const float wear = std::clamp((TileFbm(u, v, 4, tile * 7 + 3) - 0.55f) * 4.0f, 0.0f, 1.0f); // Scuffed patches.

			switch (tile)
			{
			case ArmorBlack:
			{
				// Ballistic plates in staggered rows, bevelled seams, a rubberised matte skin with
				// fine pebbling; edges of the plates scuffed glossier.
				const float rows = 4.0f;
				const float row = std::floor(v * rows);
				const float shifted = u + (std::fmod(row, 2.0f) * 0.5f) / rows;
				const float seam = std::min(GridLine(shifted, rows), GridLine(v, rows)) * float(TileSize);
				const float bevel = std::clamp(seam / 3.0f, 0.0f, 1.0f);
				const float pebble = TileNoise(u, v, 96, 5);
				const float colour = 17.0f + 7.0f * grain + 4.0f * pebble - 9.0f * (1.0f - bevel) + 10.0f * wear * bevel;
				return { glm::vec3(colour, colour, colour * 1.08f), 0.72f - 0.14f * wear * bevel + 0.08f * pebble + 0.1f * (1.0f - bevel), 0.0f,
					0.25f + 0.6f * bevel + 0.08f * pebble };
			}
			case ArmorGrey:
			{
				// Gunmetal plating: brushed, scratched, its edges rubbed bright.
				const float scratch = Scratches(u, v, 11);
				const float seam = std::min(GridLine(u, 2.0f), GridLine(v, 3.0f)) * float(TileSize);
				const float bevel = std::clamp(seam / 2.5f, 0.0f, 1.0f);
				const float c = 34.0f + 12.0f * grain + 5.0f * micro + 26.0f * scratch + 18.0f * wear;
				return { glm::vec3(c, c * 1.02f, c * 1.12f) * (0.6f + 0.4f * bevel), 0.42f - 0.12f * wear + 0.08f * micro - 0.12f * scratch, 0.75f,
					0.3f + 0.6f * bevel - 0.05f * scratch };
			}
			case Fabric:
			{
				// Tight twill weave (the undersuit), threads catching the light.
				const float tx = x * 0.5f;
				const float ty = y * 0.5f;
				const float diagonal = std::fmod(tx + ty, 4.0f) < 2.0f ? 1.0f : 0.0f;
				const float thread = 0.5f + 0.5f * std::sin((diagonal > 0.5f ? tx : ty) * 3.14159f * 2.0f);
				const float c = 15.0f + 6.0f * thread + 6.0f * grain + 4.0f * micro;
				return { glm::vec3(c, c, c * 1.1f), 0.74f - 0.1f * thread, 0.0f, 0.35f + 0.4f * thread };
			}
			case Belt:
			{
				// Utility pouches in brushed brass, worn bright on the corners.
				const float scratch = Scratches(u, v, 13);
				const float stitch = (GridLine(v, 2.0f) * float(TileSize) < 1.2f) ? 1.0f : 0.0f;
				const glm::vec3 brass(160.0f, 118.0f, 50.0f);
				return { brass * (0.75f + 0.25f * grain + 0.2f * scratch + 0.15f * wear) * (1.0f - 0.45f * stitch),
					0.36f - 0.14f * scratch - 0.08f * wear + 0.08f * micro, 1.0f - 0.8f * stitch, 0.55f - 0.35f * stitch + 0.05f * micro };
			}
			case FurGrey:
			{
				const float strand = TileNoise(u * 0.25f, v, 64, 9);
				const float stripe = 0.5f + 0.5f * std::sin(v * 3.14159f * 8.0f + 2.0f * (TileFbm(u, v, 4, 9) - 0.5f) * 3.14159f);
				const glm::vec3 c = glm::mix(glm::vec3(56, 56, 62), glm::vec3(150, 148, 152), stripe) * (0.8f + 0.3f * strand);
				return { c, 0.86f, 0.0f, 0.3f + 0.5f * strand };
			}
			case FurCream:
			{
				const float strand = TileNoise(u * 0.25f, v, 64, 10);
				return { glm::vec3(214, 204, 186) * (0.85f + 0.2f * strand), 0.86f, 0.0f, 0.3f + 0.5f * strand };
			}
			case Nose:
				return { glm::vec3(196, 112, 122) * (0.9f + 0.15f * micro), 0.35f + 0.15f * micro, 0.0f, 0.4f + 0.3f * micro };
			case Mouth:
				return { glm::vec3(28, 12, 14), 0.6f, 0.0f, 0.5f };
			case Emblem:
			{
				const float scratch = Scratches(u, v, 17);
				return { glm::vec3(190, 196, 204) * (0.85f + 0.1f * grain + 0.1f * scratch), 0.24f - 0.08f * scratch + 0.06f * micro, 1.0f, 0.6f };
			}
			case Skin:
			{
				// Pores and a little blotching.
				const float pore = TileNoise(u, v, 96, 19) < 0.18f ? 1.0f : 0.0f;
				return { glm::vec3(178, 128, 102) * (0.78f + 0.3f * grain) * (1.0f - 0.06f * pore), 0.52f + 0.1f * pore - 0.08f * grain, 0.0f, 0.55f - 0.2f * pore };
			}
			case Jeans:
			{
				// Denim twill: diagonal ribs, faded where it creases.
				const float twill = 0.5f + 0.5f * std::sin((x + y) * 3.14159f * 0.5f);
				const float fade = std::clamp(TileFbm(u, v, 3, 21) * 1.4f - 0.4f, 0.0f, 1.0f);
				const glm::vec3 c = glm::mix(glm::vec3(38, 50, 78), glm::vec3(96, 112, 140), fade * 0.6f + twill * 0.15f);
				return { c * (0.9f + 0.15f * micro), 0.86f, 0.0f, 0.3f + 0.45f * twill };
			}
			case Bomber:
			{
				// Nylon: soft wrinkles, a slight sheen.
				const float wrinkle = TileFbm(u * 0.7f, v, 4, 23);
				return { glm::vec3(50, 54, 38) * (0.6f + 0.6f * wrinkle), 0.56f + 0.15f * micro, 0.0f, 0.25f + 0.6f * wrinkle };
			}
			case Hoodie:
			{
				// Cotton jersey knit: little vertical loops.
				const float loop = 0.5f + 0.5f * std::sin(x * 3.14159f * 0.5f) * std::cos(y * 3.14159f * 0.25f);
				return { glm::vec3(74, 26, 25) * (0.66f + 0.12f * loop + 0.5f * grain - 0.2f * wear), 0.9f, 0.0f, 0.3f + 0.45f * loop };
			}
			case Tank:
			{
				const float rib = 0.5f + 0.5f * std::sin(x * 3.14159f * 0.5f);
				return { glm::vec3(200, 196, 186) * (0.82f + 0.1f * rib + 0.12f * grain - 0.2f * wear), 0.9f, 0.0f, 0.35f + 0.35f * rib };
			}
			case Boots:
			{
				// Leather: creases and scuffs.
				const float crease = std::abs(TileFbm(u, v, 4, 27) - 0.5f) < 0.03f ? 1.0f : 0.0f;
				return { glm::vec3(44, 32, 24) * (0.8f + 0.3f * grain + 0.35f * wear) * (1.0f - 0.3f * crease), 0.42f + 0.2f * wear + 0.1f * micro, 0.0f,
					0.55f - 0.35f * crease + 0.1f * micro };
			}
			case Wood:
			{
				const float rings = 0.5f + 0.5f * std::sin(u * 3.14159f * 18.0f + 4.0f * TileFbm(u, v, 4, 3));
				return { glm::mix(glm::vec3(150, 102, 58), glm::vec3(196, 150, 96), rings) * (0.9f + 0.15f * micro), 0.55f, 0.0f, 0.35f + 0.4f * rings };
			}
			case NinjaCloth:
			{
				const float weave = 0.5f + 0.5f * std::sin(x * 3.14159f) * std::sin(y * 3.14159f);
				return { glm::vec3(26, 26, 32) * (0.8f + 0.25f * grain + 0.1f * weave), 0.86f, 0.0f, 0.35f + 0.35f * weave };
			}
			case NinjaRed:
			{
				const float weave = 0.5f + 0.5f * std::sin(x * 3.14159f) * std::sin(y * 3.14159f);
				return { glm::vec3(150, 18, 20) * (0.8f + 0.25f * grain + 0.1f * weave), 0.7f, 0.0f, 0.35f + 0.35f * weave };
			}
			case Hair:
			{
				const float strand = TileNoise(u * 0.2f, v, 96, 29);
				return { glm::vec3(30, 22, 18) * (0.7f + 0.6f * strand), 0.6f + 0.2f * strand, 0.0f, 0.3f + 0.5f * strand };
			}
			case Lens:
				return { glm::vec3(235, 240, 255), 0.1f, 0.0f, 0.5f };
			case Steel:
			{
				const float scratch = Scratches(u, v, 31);
				return { glm::vec3(170, 174, 182) * (0.9f + 0.1f * grain + 0.1f * scratch), 0.3f - 0.1f * scratch + 0.08f * micro, 1.0f, 0.5f - 0.05f * scratch };
			}
			case Whisker:
				return { glm::vec3(232, 232, 226), 0.5f, 0.0f, 0.5f };
			case Beanie:
			{
				const float rib = 0.5f + 0.5f * std::sin(x * 3.14159f * 0.5f);
				return { glm::vec3(108, 82, 34) * (0.65f + 0.3f * rib + 0.25f * grain), 0.92f, 0.0f, 0.3f + 0.5f * rib };
			}
			case Cargo:
			{
				// Heavy ripstop: a fine diagonal weave, faded and grubby.
				const float twill = 0.5f + 0.5f * std::sin((x + y) * 3.14159f * 0.5f);
				const float rip = std::min(GridLine(u, 24.0f), GridLine(v, 24.0f)) * float(TileSize) < 0.8f ? 1.0f : 0.0f;
				return { glm::mix(glm::vec3(35, 37, 40), glm::vec3(66, 66, 64), grain * 0.7f) * (0.88f + 0.12f * twill + 0.1f * micro) * (1.0f - 0.25f * wear), 0.86f, 0.0f, 0.35f + 0.2f * twill + 0.25f * rip };
			}
			case Rib:
			{
				const float rib = 0.5f + 0.5f * std::sin(x * 3.14159f * 0.125f);
				const float knit = 0.5f + 0.5f * std::sin(y * 3.14159f * 0.5f);
				return { glm::vec3(30, 29, 31) * (0.6f + 0.45f * rib + 0.1f * knit + 0.15f * grain), 0.9f, 0.0f, 0.2f + 0.6f * rib + 0.1f * knit };
			}
			case Glove:
			{
				const float crease = std::abs(TileFbm(u, v, 7, 43) - 0.5f) < 0.02f ? 1.0f : 0.0f;
				return { glm::vec3(30, 26, 24) * (0.8f + 0.35f * grain + 0.6f * wear) * (1.0f - 0.35f * crease), 0.5f + 0.12f * micro - 0.08f * wear, 0.0f, 0.55f - 0.3f * crease + 0.12f * micro };
			}
			case Rubber:
			{
				const float tread = GridLine(u, 8.0f) * float(TileSize) < 3.0f ? 0.0f : 1.0f;
				return { glm::vec3(22, 22, 23) * (0.8f + 0.3f * grain + 0.3f * wear), 0.7f + 0.1f * micro, 0.0f, 0.2f + 0.6f * tread };
			}
			case Eye:
				return { glm::vec3(196, 188, 180), 0.12f, 0.0f, 0.5f };
			default:
				return { glm::vec3(128), 0.5f, 0.0f, 0.5f };
			}
		}

		CharacterMeshes BuildCharacter(Look look)
		{
			CharacterMeshes meshes;

			switch (look)
			{
			case Look::Hero:
				BuildHero(meshes);
				break;
			case Look::Thug:
				BuildThug(meshes, false);
				break;
			case Look::BatThug:
				BuildThug(meshes, true);
				break;
			case Look::Ninja:
				BuildNinja(meshes);
				break;
			default:
				break;
			}

			for (auto* mesh : { &meshes.Body, &meshes.Fur, &meshes.Eyes })
			{
				mesh->JointCount = JointCount;
				mesh->Height = 1.9f;

				if (!mesh->Mesh.Vertices.empty())
				{
					Engine::ProceduralMeshes::GenerateTangents(mesh->Mesh);
				}
			}

			return meshes;
		}

		AtlasImages BuildAtlasImages()
		{
			AtlasImages out;
			const std::uint32_t size = AtlasTiles * TileSize;

			for (Picture* image : { &out.Color, &out.Surface, &out.Normal })
			{
				image->Width = image->Height = size;
				image->Rgba.resize(std::size_t(size) * size * 4);
			}

			std::vector<float> height(std::size_t(size) * size);

			for (std::uint32_t y = 0; y < size; ++y)
			{
				for (std::uint32_t x = 0; x < size; ++x)
				{
					const int tile = int(y / TileSize) * AtlasTiles + int(x / TileSize);
					const TileLook look = Describe(tile, float(x % TileSize), float(y % TileSize));
					const std::size_t i = (std::size_t(y) * size + x) * 4;
					out.Color.Rgba[i + 0] = static_cast<std::uint8_t>(std::clamp(look.Color.r, 0.0f, 255.0f));
					out.Color.Rgba[i + 1] = static_cast<std::uint8_t>(std::clamp(look.Color.g, 0.0f, 255.0f));
					out.Color.Rgba[i + 2] = static_cast<std::uint8_t>(std::clamp(look.Color.b, 0.0f, 255.0f));
					out.Color.Rgba[i + 3] = 255;
					out.Surface.Rgba[i + 0] = 255;
					out.Surface.Rgba[i + 1] = static_cast<std::uint8_t>(std::clamp(look.Roughness, 0.04f, 1.0f) * 255.0f);
					out.Surface.Rgba[i + 2] = static_cast<std::uint8_t>(std::clamp(look.Metal, 0.0f, 1.0f) * 255.0f);
					out.Surface.Rgba[i + 3] = 255;
					height[std::size_t(y) * size + x] = look.Height;
				}
			}

			// Normals from the relief, wrapping inside each tile (a tile repeats over its part).
			for (std::uint32_t y = 0; y < size; ++y)
			{
				for (std::uint32_t x = 0; x < size; ++x)
				{
					const std::uint32_t tx = x / TileSize * TileSize;
					const std::uint32_t ty = y / TileSize * TileSize;
					const auto at = [&](int dx, int dy)
					{
						const std::uint32_t px = tx + std::uint32_t((int(x - tx) + dx + TileSize) % TileSize);
						const std::uint32_t py = ty + std::uint32_t((int(y - ty) + dy + TileSize) % TileSize);
						return height[std::size_t(py) * size + px];
					};
					constexpr float Strength = 3.0f;
					const float gx = (at(1, 0) - at(-1, 0)) * Strength;
					const float gy = (at(0, 1) - at(0, -1)) * Strength;
					const glm::vec3 n = glm::normalize(glm::vec3(-gx, gy, 1.0f)) * 0.5f + 0.5f;
					const std::size_t i = (std::size_t(y) * size + x) * 4;
					out.Normal.Rgba[i + 0] = static_cast<std::uint8_t>(n.x * 255.0f + 0.5f);
					out.Normal.Rgba[i + 1] = static_cast<std::uint8_t>(n.y * 255.0f + 0.5f);
					out.Normal.Rgba[i + 2] = static_cast<std::uint8_t>(n.z * 255.0f + 0.5f);
					out.Normal.Rgba[i + 3] = 255;
				}
			}

			return out;
		}

		Picture BuildFurTexture()
		{
			Picture image;
			constexpr std::uint32_t Tile = 128;
			image.Width = Tile * FurShells;
			image.Height = Tile;
			image.Rgba.resize(std::size_t(image.Width) * image.Height * 4);

			for (std::uint32_t y = 0; y < image.Height; ++y)
			{
				const float v = float(y) / float(image.Height);

				for (std::uint32_t x = 0; x < image.Width; ++x)
				{
					const int layer = int(x / Tile);
					const int sx = int(x % Tile);
					// Each texel a strand of its own length; the outer layers keep only the long ones.
					const float strand = Hash(sx, int(y), 77);
					const float height = float(layer + 1) / float(FurShells + 1);
					const bool keep = strand > height * 0.95f && strand > 0.18f;
					const float tip = float(layer) / float(FurShells - 1);
					glm::vec3 colour;

					if (v < 0.25f)
					{
						colour = glm::mix(glm::vec3(170, 160, 146), glm::vec3(236, 228, 214), tip);
					}
					else
					{
						const float stripe = 0.5f + 0.5f * std::sin(v * 40.0f + 2.5f * Noise(float(sx) * 0.05f, v * 6.0f, 5));
						colour = glm::mix(glm::vec3(46, 46, 52), glm::vec3(150, 148, 154), stripe) * (0.7f + 0.45f * tip);
					}

					colour *= 0.85f + 0.3f * Hash(sx, int(y), 3);
					const std::size_t i = (std::size_t(y) * image.Width + x) * 4;
					image.Rgba[i + 0] = static_cast<std::uint8_t>(std::clamp(colour.r, 0.0f, 255.0f));
					image.Rgba[i + 1] = static_cast<std::uint8_t>(std::clamp(colour.g, 0.0f, 255.0f));
					image.Rgba[i + 2] = static_cast<std::uint8_t>(std::clamp(colour.b, 0.0f, 255.0f));
					image.Rgba[i + 3] = keep ? 255 : 0;
				}
			}

			return image;
		}

		std::array<Picture, 3> MakeCape()
		{
			std::array<Picture, 3> out;
			// The cape: ballistic ripstop, a raised grid in a fine weave, soft creases, a heavier
			// hem round the edge. Glossier on the grid threads, matte between.
			constexpr std::uint32_t S = 512;
			Image base(S, S);
			Image surface(S, S);
			std::vector<float> relief(std::size_t(S) * S);

			for (std::uint32_t y = 0; y < S; ++y)
			{
				for (std::uint32_t x = 0; x < S; ++x)
				{
					const float u = float(x) / float(S);
					const float v = float(y) / float(S);
					// Ripstop squares about 4 mm across: fine enough to read as texture up close and
					// to melt into a soft sheen further off (the mips average it).
					const bool grid = (x % 5) == 0 || (y % 5) == 0;
					const float weave = ((x + y) % 2 == 0) ? 1.0f : 0.0f;
					const float crease = Fbm(u * 3.0f, v * 5.0f, 3, 91);
					const float edge = std::min(std::min(u, 1.0f - u), 1.0f - v);
					const float hem = edge < 0.03f ? 1.0f : 0.0f;
					const float tone = 0.085f + 0.03f * crease + (grid ? 0.006f : 0.0f) + 0.004f * weave + 0.015f * hem; // sRGB: deep charcoal, not void black.
					base.Set(x, y, glm::vec3(tone, tone * 1.02f, tone * 1.15f));
					surface.Surface(x, y, (grid ? 0.6f : 0.72f) - 0.08f * crease, 0.0f);
					relief[std::size_t(y) * S + x] = 0.5f * crease + (grid ? 0.06f : 0.0f) + 0.02f * weave + 0.3f * hem;
				}
			}

			Image normal(S, S);

			for (std::uint32_t y = 0; y < S; ++y)
			{
				for (std::uint32_t x = 0; x < S; ++x)
				{
					const auto at = [&](int px, int py) { return relief[std::size_t((py + int(S)) % int(S)) * S + std::size_t((px + int(S)) % int(S))]; };
					const float gx = (at(int(x) + 1, int(y)) - at(int(x) - 1, int(y))) * 2.0f;
					const float gy = (at(int(x), int(y) + 1) - at(int(x), int(y) - 1)) * 2.0f;
					normal.Set(x, y, glm::normalize(glm::vec3(-gx, gy, 1.0f)) * 0.5f + 0.5f);
				}
			}

			out[0] = std::move(base.Data);
			out[1] = std::move(surface.Data);
			out[2] = std::move(normal.Data);
			return out;
		}

		SkinnedMeshData MakeCapeMesh()
		{
			SkinnedMeshData data;

			for (int r = 0; r < Cape::Rows; ++r)
			{
				for (int c = 0; c < Cape::Columns; ++c)
				{
					const glm::vec3 p = Cape::GetBindPosition(r, c);
					data.Mesh.AddVertex({ p.x, p.y, p.z }, { 0.0f, 0.0f, 1.0f }, { float(c) / float(Cape::Columns - 1), float(r) / float(Cape::Rows - 1) });
					Swim::Render::SkinInfluence influence;
					influence.Joints = { static_cast<std::uint16_t>(Cape::GetIndex(r, c)), 0, 0, 0 };
					influence.Weights = { 1.0f, 0.0f, 0.0f, 0.0f };
					data.Influences.push_back(influence);
				}
			}

			for (int r = 0; r + 1 < Cape::Rows; ++r)
			{
				for (int c = 0; c + 1 < Cape::Columns; ++c)
				{
					const auto a = static_cast<std::uint32_t>(Cape::GetIndex(r, c));
					const auto b = static_cast<std::uint32_t>(Cape::GetIndex(r, c + 1));
					const auto d = static_cast<std::uint32_t>(Cape::GetIndex(r + 1, c));
					const auto e = static_cast<std::uint32_t>(Cape::GetIndex(r + 1, c + 1));
					// Facing +Z (out of the wearer's back).
					data.Mesh.AddTriangle(a, d, b);
					data.Mesh.AddTriangle(b, d, e);
				}
			}

			Engine::ProceduralMeshes::GenerateTangents(data.Mesh);
			data.JointCount = Cape::Count;
			data.Height = 1.5f;
			return data;
		}

		const AtlasImages& GetAtlas()
		{
			static const AtlasImages atlas = BuildAtlasImages();
			return atlas;
		}

		const std::array<Picture, 3>& GetCape()
		{
			static const std::array<Picture, 3> cape = MakeCape();
			return cape;
		}

		// Fur and cloth as other programs show them; the engine takes the material files.
		std::uint32_t AddCastMaterial(Swim::AssetBaker::ModelBuilder& model, const char* name)
		{
			return model.AddMaterial("Materials/Cast/" + std::string(name) + ".swimmat");
		}

		void MakeCharacter(Swim::AssetBaker::ModelBuilder& model, Look look)
		{
			static const char* const names[JointCount] = { "Pelvis", "Spine", "Chest", "Neck", "Head", "ShoulderL", "ArmL", "ForearmL", "HandL", "ShoulderR", "ArmR",
				"ForearmR", "HandR", "ThighL", "ShinL", "FootL", "ThighR", "ShinR", "FootR", "Tail1", "Tail2", "Tail3", "Tail4", "EarL", "EarR" };
			const CharacterMeshes meshes = BuildCharacter(look);
			std::vector<std::uint32_t> joints;

			for (std::size_t i = 0; i < JointCount; ++i)
			{
				const int parent = Parents()[i];
				const glm::vec3 at = BindPositions()[i] - (parent < 0 ? glm::vec3(0.0f) : BindPositions()[std::size_t(parent)]);
				joints.push_back(model.AddNode(names[i], Swim::AssetBaker::None, at, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(1.0f),
					parent < 0 ? Swim::AssetBaker::None : joints[std::size_t(parent)]));
			}

			const std::uint32_t skin = model.AddSkin("Skeleton", joints);

			for (const auto& [name, material, mesh] : { std::tuple{ "Body", "Body", &meshes.Body }, std::tuple{ "Fur", "Fur", &meshes.Fur }, std::tuple{ "Eyes", "Eyes", &meshes.Eyes } })
			{
				if (!mesh->Mesh.Vertices.empty())
				{
					model.SetSkin(model.AddNode(name, model.AddMesh(name, *mesh, AddCastMaterial(model, material))), skin);
				}
			}
		}

	} // namespace

	void AddCast(Swim::AssetBaker::Baker& baker)
	{
		baker.AddModel("Models/Cast/Hero.glb", [](auto& model) { MakeCharacter(model, Look::Hero); });
		baker.AddModel("Models/Cast/Thug.glb", [](auto& model) { MakeCharacter(model, Look::Thug); });
		baker.AddModel("Models/Cast/BatThug.glb", [](auto& model) { MakeCharacter(model, Look::BatThug); });
		baker.AddModel("Models/Cast/Ninja.glb", [](auto& model) { MakeCharacter(model, Look::Ninja); });
		baker.AddModel("Models/Cast/Cape.glb",
			[](Swim::AssetBaker::ModelBuilder& model)
			{
				std::vector<std::uint32_t> joints;

				for (int row = 0; row < Cape::Rows; ++row)
				{
					for (int column = 0; column < Cape::Columns; ++column)
					{
						joints.push_back(model.AddNode("Cloth " + std::to_string(row) + " " + std::to_string(column), Swim::AssetBaker::None, Cape::GetBindPosition(row, column)));
					}
				}

				const std::uint32_t skin = model.AddSkin("Cloth", joints);
				model.SetSkin(model.AddNode("Cape", model.AddMesh("Cape", MakeCapeMesh(), AddCastMaterial(model, "Cape"))), skin);
			});
		baker.AddPicture("Textures/Cast/Body.png", [] { return GetAtlas().Color; });
		baker.AddPicture("Textures/Cast/BodySurface.png", [] { return GetAtlas().Surface; });
		baker.AddPicture("Textures/Cast/BodyNormal.png", [] { return GetAtlas().Normal; });
		baker.AddPicture("Textures/Cast/Fur.png", [] { return BuildFurTexture(); });
		baker.AddPicture("Textures/Cast/Cape.png", [] { return GetCape()[0]; });
		baker.AddPicture("Textures/Cast/CapeSurface.png", [] { return GetCape()[1]; });
		baker.AddPicture("Textures/Cast/CapeNormal.png", [] { return GetCape()[2]; });
		Engine::MaterialAsset body = Plain(glm::vec3(1.0f), 1.0f, 1.0f);
		body.BaseColorTexture.Path = "Textures/Cast/Body.png";
		body.SurfaceTexture.Path = "Textures/Cast/BodySurface.png";
		body.NormalTexture.Path = "Textures/Cast/BodyNormal.png";
		body.Rain = Engine::MaterialRain::Body;
		AddMaterial(baker, "Materials/Cast/Body.swimmat", body);
		Engine::MaterialAsset cape = Plain(glm::vec3(1.0f), 1.0f, 1.0f);
		cape.BaseColorTexture.Path = "Textures/Cast/Cape.png";
		cape.SurfaceTexture.Path = "Textures/Cast/CapeSurface.png";
		cape.NormalTexture.Path = "Textures/Cast/CapeNormal.png";
		cape.DoubleSided = true;
		cape.Rain = Engine::MaterialRain::Body;
		AddMaterial(baker, "Materials/Cast/Cape.swimmat", cape);
		Engine::MaterialAsset fur = Plain(glm::vec3(1.0f), 0.0f, 0.9f);
		fur.BaseColorTexture.Path = "Textures/Cast/Fur.png";
		fur.Surface = Engine::MaterialSurface::CutOut;
		fur.DoubleSided = true;
		AddMaterial(baker, "Materials/Cast/Fur.swimmat", fur);
		AddMaterial(baker, "Materials/Cast/Eyes.swimmat", Plain({ 0.9f, 0.95f, 1.0f }, 0.0f, 0.1f, { 2.2f, 2.5f, 3.0f }));
		AddMaterial(baker, "Materials/Cast/Ice.swimmat", Plain({ 0.55f, 0.8f, 1.0f }, 0.0f, 0.08f, { 0.05f, 0.18f, 0.35f }));
	}

} // namespace ManCat::Bake
