#include "Game/ManCat/ManCatRig.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>

namespace Game::ManCat
{

	namespace
	{

		using Swim::Render::SkinInfluence;
		using Engine::ProceduralMeshes::SkinnedMeshData;

		constexpr float Pi = std::numbers::pi_v<float>;

		// --- Skeleton -------------------------------------------------------------------------

		const std::array<int, JointCount> ParentTable = {
			-1,			  // Pelvis
			Pelvis,		  // Spine
			Spine,		  // Chest
			Chest,		  // Neck
			Neck,		  // Head
			Chest,		  // ShoulderL
			ShoulderL,	  // ArmL
			ArmL,		  // ForearmL
			ForearmL,	  // HandL
			Chest,		  // ShoulderR
			ShoulderR,	  // ArmR
			ArmR,		  // ForearmR
			ForearmR,	  // HandR
			Pelvis,		  // ThighL
			ThighL,		  // ShinL
			ShinL,		  // FootL
			Pelvis,		  // ThighR
			ThighR,		  // ShinR
			ShinR,		  // FootR
			Pelvis,		  // Tail1
			Tail1,		  // Tail2
			Tail2,		  // Tail3
			Tail3,		  // Tail4
			Head,		  // EarL
			Head,		  // EarR
		};

		const std::array<glm::vec3, JointCount> BindTable = {
			glm::vec3(0.0f, 0.98f, 0.0f),	   // Pelvis
			glm::vec3(0.0f, 1.12f, 0.0f),	   // Spine
			glm::vec3(0.0f, 1.32f, 0.0f),	   // Chest
			glm::vec3(0.0f, 1.52f, 0.0f),	   // Neck
			glm::vec3(0.0f, 1.62f, 0.0f),	   // Head
			glm::vec3(-0.08f, 1.46f, 0.0f),	   // ShoulderL
			glm::vec3(-0.2f, 1.45f, 0.0f),	   // ArmL
			glm::vec3(-0.2f, 1.17f, 0.0f),	   // ForearmL
			glm::vec3(-0.2f, 0.92f, 0.0f),	   // HandL
			glm::vec3(0.08f, 1.46f, 0.0f),	   // ShoulderR
			glm::vec3(0.2f, 1.45f, 0.0f),	   // ArmR
			glm::vec3(0.2f, 1.17f, 0.0f),	   // ForearmR
			glm::vec3(0.2f, 0.92f, 0.0f),	   // HandR
			glm::vec3(-0.1f, 0.95f, 0.0f),	   // ThighL
			glm::vec3(-0.1f, 0.52f, 0.0f),	   // ShinL
			glm::vec3(-0.1f, 0.09f, 0.0f),	   // FootL
			glm::vec3(0.1f, 0.95f, 0.0f),	   // ThighR
			glm::vec3(0.1f, 0.52f, 0.0f),	   // ShinR
			glm::vec3(0.1f, 0.09f, 0.0f),	   // FootR
			glm::vec3(0.0f, 0.93f, 0.11f),	   // Tail1
			glm::vec3(0.0f, 0.84f, 0.36f),	   // Tail2
			glm::vec3(0.0f, 0.82f, 0.62f),	   // Tail3
			glm::vec3(0.0f, 0.88f, 0.86f),	   // Tail4
			glm::vec3(-0.055f, 1.79f, 0.01f),  // EarL
			glm::vec3(0.055f, 1.79f, 0.01f),   // EarR
		};

		float Smooth(float t)
		{
			t = std::clamp(t, 0.0f, 1.0f);
			return t * t * (3.0f - 2.0f * t);
		}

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

		float Hash(int x, int y, int seed)
		{
			std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u + static_cast<std::uint32_t>(y) * 668265263u + static_cast<std::uint32_t>(seed) * 2246822519u;
			h = (h ^ (h >> 13)) * 1274126177u;
			h ^= h >> 16;
			return float(h & 0xffffffu) / float(0xffffff);
		}

		float ValueNoise(float x, float y, int seed)
		{
			const int ix = int(std::floor(x));
			const int iy = int(std::floor(y));
			const float fx = Smooth(x - float(ix));
			const float fy = Smooth(y - float(iy));
			const float a = Hash(ix, iy, seed);
			const float b = Hash(ix + 1, iy, seed);
			const float c = Hash(ix, iy + 1, seed);
			const float d = Hash(ix + 1, iy + 1, seed);
			return glm::mix(glm::mix(a, b, fx), glm::mix(c, d, fx), fy);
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
				const float weight = jointB >= 0 ? 0.5f * Smooth((t - 0.75f) / 0.25f + std::max(push, 0.0f)) : 0.0f;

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

		glm::vec3 B(Joint joint) { return BindTable[joint]; }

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
			const float n = ValueNoise(std::cos(angle) * 1.3f + along * frequency * 0.22f + 7.0f, along * frequency + std::sin(angle + float(seed)) * 1.25f + 90.0f, seed);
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
					return Two(Pelvis, Spine, Smooth(std::clamp((p.y - 0.94f) / 0.1f, 0.0f, 1.0f)));
				}

				if (p.y < 1.32f)
				{
					return Two(Spine, Chest, Smooth(std::clamp((p.y - 1.12f) / 0.18f, 0.0f, 1.0f)));
				}

				return Two(Chest, Neck, Smooth(std::clamp((p.y - 1.47f) / 0.08f, 0.0f, 1.0f)));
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
						return Two(shoulder, arm, Smooth(std::clamp((std::abs(p.x) - 0.09f) / 0.1f, 0.0f, 1.0f)));
					}

					if (p.y > 1.05f)
					{
						return Two(arm, fore, Smooth(std::clamp((1.225f - p.y) / 0.11f, 0.0f, 1.0f)));
					}

					return Two(fore, hand, 0.5f * Smooth(std::clamp((0.97f - p.y) / 0.04f, 0.0f, 1.0f)));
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
						return Two(Pelvis, thigh, Smooth(std::clamp((1.0f - p.y) / 0.13f, 0.0f, 1.0f)));
					}

					if (p.y > 0.3f)
					{
						return Two(thigh, shin, Smooth(std::clamp((0.585f - p.y) / 0.13f, 0.0f, 1.0f)));
					}

					return Two(shin, foot, 0.4f * Smooth(std::clamp((0.18f - p.y) / 0.05f, 0.0f, 1.0f)));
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
			shaft.Skin = [shin, foot](const glm::vec3& p) { return Two(shin, foot, Smooth(std::clamp((0.16f - p.y) / 0.08f, 0.0f, 1.0f))); };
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

			head.Skin = [](const glm::vec3& p) { return p.y < 1.54f ? Two(Chest, Neck, Smooth(std::clamp((p.y - 1.49f) / 0.05f, 0.0f, 1.0f))) : Two(Neck, Head, Smooth(std::clamp((p.y - 1.55f) / 0.05f, 0.0f, 1.0f))); };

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
				hood.Open = [](float s) { return glm::mix(0.12f, 0.8f, Smooth(std::clamp((s - 1.0f) / 2.0f, 0.0f, 1.0f))) * (1.0f - Smooth(std::clamp((s - 6.6f) / 1.6f, 0.0f, 1.0f))); };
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

		// --- Pose helpers ---------------------------------------------------------------------

		Pose Guard()
		{
			return MakePose({ { ThighL, 22, 10, -4 }, { ShinL, -32, 0, 0 }, { ThighR, -6, -8, 4 }, { ShinR, -24, 0, 0 }, { FootL, 8, 0, 0 },
								{ Spine, -8, 6, 0 }, { Chest, -4, 12, 0 }, { ArmL, 58, 0, 12 }, { ForearmL, 104, 0, 0 }, { ArmR, 46, 0, -14 },
								{ ForearmR, 112, 0, 0 }, { Head, 10, -16, 0 }, { Neck, 0, -6, 0 } },
				{ 0.0f, -0.07f, 0.0f });
		}

		Pose With(Pose pose, std::initializer_list<JointAngles> angles, glm::vec3 offset = glm::vec3(1e9f))
		{
			for (const auto& a : angles)
			{
				pose.Rotation[a.Which] = Euler(a.X, a.Y, a.Z);
			}

			if (offset.x < 1e8f)
			{
				pose.Offset = offset;
			}

			return pose;
		}

		Clip Strike(float duration, float impact, const Pose& chamber, const Pose& extended, const Pose& from)
		{
			Clip clip;
			clip.Duration = duration;
			clip.Impact = impact;
			clip.Keys = { { 0.0f, from }, { impact * 0.55f, chamber }, { impact, extended }, { impact + 0.07f, extended }, { duration, Guard() } };
			return clip;
		}

		std::array<Clip, static_cast<std::size_t>(ClipId::Count)> BuildClips()
		{
			std::array<Clip, static_cast<std::size_t>(ClipId::Count)> clips;
			const Pose guard = Guard();
			const auto set = [&](ClipId id, Clip clip) { clips[static_cast<std::size_t>(id)] = std::move(clip); };

			set(ClipId::JabL, Strike(0.34f, 0.13f, With(guard, { { ArmL, 40, 0, 6 }, { ForearmL, 120, 0, 0 }, { Chest, -4, 0, 0 } }),
								  With(guard, { { Chest, -6, -24, 0 }, { Spine, -10, -8, 0 }, { ArmL, 88, 0, 6 }, { ForearmL, 6, 0, 0 } },
									  { 0.0f, -0.08f, -0.08f }),
								  guard));
			set(ClipId::CrossR, Strike(0.36f, 0.14f, With(guard, { { Chest, -4, -14, 0 }, { ArmR, 30, 0, -10 }, { ForearmR, 120, 0, 0 } }),
									 With(guard, { { Chest, -8, 34, 0 }, { Spine, -10, 12, 0 }, { ArmR, 88, 0, -4 }, { ForearmR, 4, 0, 0 },
													 { ThighR, -18, 0, 0 }, { ShinR, -10, 0, 0 } },
										 { 0.0f, -0.09f, -0.1f }),
									 guard));
			set(ClipId::HookL, Strike(0.38f, 0.15f, With(guard, { { Chest, 0, 20, 0 }, { ArmL, 40, 0, -50 }, { ForearmL, 90, 0, 0 } }),
									With(guard, { { Chest, -6, -40, 0 }, { Spine, -8, -14, 0 }, { ArmL, 80, -20, -60 }, { ForearmL, 80, 0, 0 },
													{ Head, 4, 20, 0 } },
										{ 0.0f, -0.1f, -0.06f }),
									guard));
			set(ClipId::UppercutR, Strike(0.42f, 0.17f,
									   With(guard, { { Spine, -18, 8, 0 }, { Chest, -10, -10, 0 }, { ArmR, 10, 0, -8 }, { ForearmR, 125, 0, 0 } },
										   { 0.0f, -0.17f, 0.0f }),
									   With(guard, { { Spine, 8, 14, 0 }, { Chest, 8, 26, 0 }, { ArmR, 150, 0, -12 }, { ForearmR, 40, 0, 0 },
													   { Head, 14, 0, 0 }, { ThighR, -10, 0, 0 }, { ShinR, -5, 0, 0 } },
										   { 0.0f, 0.03f, -0.06f }),
									   guard));
			set(ClipId::FrontKickR, Strike(0.44f, 0.18f,
										With(guard, { { ThighR, 95, 0, 0 }, { ShinR, -105, 0, 0 }, { ThighL, 8, 0, 0 }, { ShinL, -16, 0, 0 } },
											{ 0.0f, -0.04f, 0.0f }),
										With(guard, { { ThighR, 98, 0, 0 }, { ShinR, -4, 0, 0 }, { FootR, -25, 0, 0 }, { Spine, 14, 0, 0 },
														{ ThighL, 4, 0, 0 }, { ShinL, -10, 0, 0 }, { ArmL, 40, 0, 30 }, { ArmR, 20, 0, -30 } },
											{ 0.0f, -0.02f, 0.05f }),
										guard));
			set(ClipId::RoundhouseL, Strike(0.48f, 0.2f,
										 With(guard, { { Pelvis, 0, -40, 0 }, { ThighL, 60, 0, -40 }, { ShinL, -100, 0, 0 } }, { 0.0f, -0.03f, 0.0f }),
										 With(guard, { { Pelvis, 0, -80, 0 }, { ThighL, 30, 0, -88 }, { ShinL, -8, 0, 0 }, { Spine, 0, 20, 18 },
														 { ThighR, 0, 0, -6 }, { ShinR, -10, 0, 0 }, { ArmR, 30, 0, 40 }, { ArmL, 30, 0, 10 } },
											 { 0.0f, 0.0f, 0.0f }),
										 guard));
			set(ClipId::KneeR, Strike(0.4f, 0.16f, With(guard, { { Chest, -10, 0, 0 }, { ArmL, 90, 0, 14 }, { ForearmL, 70, 0, 0 }, { ArmR, 90, 0, -14 }, { ForearmR, 70, 0, 0 } }),
									With(guard, { { ThighR, 115, 0, 0 }, { ShinR, -125, 0, 0 }, { Chest, -22, 0, 0 }, { Spine, -14, 0, 0 },
													{ ArmL, 70, 0, 18 }, { ForearmL, 50, 0, 0 }, { ArmR, 70, 0, -18 }, { ForearmR, 50, 0, 0 } },
										{ 0.0f, 0.02f, -0.1f }),
									guard));
			set(ClipId::ElbowL, Strike(0.36f, 0.15f, With(guard, { { Chest, 0, 20, 0 }, { ArmL, 30, 0, -40 }, { ForearmL, 140, 0, 0 } }),
									 With(guard, { { Chest, -8, -42, 0 }, { Spine, -6, -14, 0 }, { ArmL, 70, -10, -65 }, { ForearmL, 150, 0, 0 } },
										 { 0.0f, -0.1f, -0.08f }),
									 guard));

			{
				Clip whip;
				whip.Duration = 0.5f;
				whip.Impact = 0.22f;
				const Pose a = With(guard, { { Pelvis, 0, -120, 0 }, { Spine, -10, 0, 0 } }, { 0.0f, -0.12f, 0.0f });
				const Pose b = With(guard, { { Pelvis, 0, -240, 0 }, { Spine, -14, 0, 0 }, { ArmL, 20, 0, -50 }, { ArmR, 20, 0, 50 } }, { 0.0f, -0.18f, 0.0f });
				const Pose c = With(guard, { { Pelvis, 0, -360, 0 } });
				whip.Keys = { { 0.0f, guard }, { 0.12f, a }, { 0.22f, b }, { 0.34f, c }, { 0.5f, guard } };
				set(ClipId::TailWhip, whip);
			}

			{
				Clip fly;
				fly.Duration = 0.62f;
				fly.Impact = 0.3f;
				const Pose leap = With(guard, { { ThighR, 60, 0, 0 }, { ShinR, -90, 0, 0 }, { ThighL, -10, 0, 0 }, { ShinL, -100, 0, 0 }, { Spine, 4, 0, 0 },
												  { ArmL, -30, 0, -30 }, { ArmR, -40, 0, 30 } },
					{ 0.0f, 0.35f, 0.0f });
				const Pose kick = With(guard, { { ThighR, 88, 0, 0 }, { ShinR, 0, 0, 0 }, { FootR, -30, 0, 0 }, { ThighL, -24, 0, 0 }, { ShinL, -105, 0, 0 },
												  { Spine, 18, 0, 0 }, { ArmL, -35, 0, -40 }, { ArmR, -45, 0, 40 } },
					{ 0.0f, 0.25f, 0.0f });
				fly.Keys = { { 0.0f, guard }, { 0.16f, leap }, { 0.3f, kick }, { 0.4f, kick }, { 0.62f, guard } };
				set(ClipId::FlyingKick, fly);
			}

			set(ClipId::BackfistR, Strike(0.4f, 0.16f, With(guard, { { Chest, 0, 30, 0 }, { ArmR, 50, 0, -30 }, { ForearmR, 130, 0, 0 } }),
									   With(guard, { { Chest, -4, -55, 0 }, { Spine, 0, -20, 0 }, { ArmR, 20, 0, 88 }, { ForearmR, 12, 0, 0 },
													   { Head, 0, -40, 0 } },
										   { 0.0f, -0.08f, 0.0f }),
									   guard));

			{
				Clip drop;
				drop.Duration = 0.6f;
				drop.Impact = 0.26f;
				const Pose air = With(guard, { { Pelvis, 50, 0, 0 }, { ThighL, 80, 0, 0 }, { ShinL, -20, 0, 0 }, { ThighR, 85, 0, 0 }, { ShinR, -10, 0, 0 },
												 { ArmL, -40, 0, -50 }, { ArmR, -40, 0, 50 } },
					{ 0.0f, 0.3f, 0.0f });
				drop.Keys = { { 0.0f, guard }, { 0.14f, air }, { 0.32f, air }, { 0.6f, guard } };
				set(ClipId::DropKick, drop);
			}

			{
				Clip counter;
				counter.Duration = 0.5f;
				counter.Impact = 0.22f;
				const Pose block = With(guard, { { ArmL, 95, 0, 25 }, { ForearmL, 95, 0, 0 }, { Chest, -2, -24, 0 }, { Head, 4, 10, 0 } });
				const Pose hit = With(guard, { { ArmL, 70, 0, 20 }, { ForearmL, 60, 0, 0 }, { Chest, -10, 38, 0 }, { Spine, -10, 12, 0 },
												 { ArmR, 90, 0, -2 }, { ForearmR, 2, 0, 0 } },
					{ 0.0f, -0.1f, -0.06f });
				counter.Keys = { { 0.0f, guard }, { 0.06f, block }, { 0.14f, block }, { 0.22f, hit }, { 0.3f, hit }, { 0.5f, guard } };
				set(ClipId::Counter, counter);
			}

			{
				Clip stun;
				stun.Duration = 0.5f;
				stun.Impact = 0.18f;
				const Pose wind = With(guard, { { Chest, 0, 40, 0 }, { ArmR, 30, 0, -20 }, { ForearmR, 40, 0, 0 }, { ArmL, 20, 0, -30 } });
				const Pose sweep = With(guard, { { Chest, -6, -50, 0 }, { Spine, 0, -14, 0 }, { ArmR, 80, 0, 85 }, { ForearmR, 10, 0, 0 }, { ArmL, 30, 0, -60 } },
					{ 0.0f, -0.1f, 0.0f });
				stun.Keys = { { 0.0f, guard }, { 0.08f, wind }, { 0.18f, sweep }, { 0.28f, sweep }, { 0.5f, guard } };
				set(ClipId::CapeStun, stun);
			}

			{
				Clip pound;
				pound.Duration = 0.7f;
				pound.Impact = 0.36f;
				const Pose kneel = With(guard, { { ThighL, 95, 0, -10 }, { ShinL, -110, 0, 0 }, { ThighR, 30, 0, 8 }, { ShinR, -135, 0, 0 }, { FootR, 40, 0, 0 },
												   { Spine, -28, 0, 0 }, { Chest, -14, 0, 0 }, { ArmR, 160, 0, -10 }, { ForearmR, 40, 0, 0 } },
					{ 0.0f, -0.46f, -0.05f });
				const Pose punch = With(kneel, { { ArmR, 25, 0, -6 }, { ForearmR, 0, 0, 0 }, { Spine, -40, 0, 0 }, { Head, -20, 0, 0 } });
				pound.Keys = { { 0.0f, guard }, { 0.2f, kneel }, { 0.36f, punch }, { 0.5f, punch }, { 0.7f, guard } };
				set(ClipId::GroundPound, pound);
			}

			set(ClipId::Throw, Strike(0.42f, 0.18f, With(guard, { { ArmR, 165, 0, -10 }, { ForearmR, 70, 0, 0 }, { Chest, 4, -20, 0 } }),
									With(guard, { { ArmR, 75, 0, -4 }, { ForearmR, 10, 0, 0 }, { Chest, -8, 30, 0 }, { Spine, -6, 10, 0 } }), guard));
			set(ClipId::Fire, Strike(0.4f, 0.1f, With(guard, { { ArmR, 70, 0, -4 }, { ForearmR, 30, 0, 0 } }),
								   With(guard, { { ArmR, 92, 0, -2 }, { ForearmR, 0, 0, 0 }, { Chest, -2, 22, 0 } }), guard));

			{
				Clip hit;
				hit.Duration = 0.45f;
				hit.Impact = 0.0f;
				const Pose recoil = With(guard, { { Spine, 18, 0, 6 }, { Chest, 14, -10, 0 }, { Head, 24, 18, 0 }, { ArmL, 20, 0, -40 }, { ArmR, 20, 0, 40 },
													{ ForearmL, 40, 0, 0 }, { ForearmR, 40, 0, 0 } },
					{ 0.0f, -0.05f, 0.12f });
				hit.Keys = { { 0.0f, guard }, { 0.07f, recoil }, { 0.2f, recoil }, { 0.45f, guard } };
				set(ClipId::Hit, hit);
			}

			{
				Clip crit = clips[static_cast<std::size_t>(ClipId::UppercutR)];
				crit.Keys[2].second.Offset.y += 0.12f;
				crit.Keys[2].second.Rotation[ThighL] = Euler(30, 0, 0);
				crit.Keys[2].second.Rotation[ShinL] = Euler(-70, 0, 0);
				set(ClipId::Crit, crit);
			}

			{
				Clip spin;
				spin.Duration = 0.6f;
				spin.Impact = 0.3f;
				const Pose a = With(guard, { { Pelvis, 0, -130, 0 }, { ThighR, 40, 0, 30 }, { ShinR, -60, 0, 0 } }, { 0.0f, 0.15f, 0.0f });
				const Pose b = With(guard, { { Pelvis, 0, -250, 0 }, { ThighR, 70, 0, 80 }, { ShinR, -4, 0, 0 }, { Spine, 0, 0, -20 }, { ArmL, 30, 0, -60 },
											   { ArmR, 20, 0, 30 } },
					{ 0.0f, 0.3f, 0.0f });
				const Pose c = With(guard, { { Pelvis, 0, -360, 0 } });
				spin.Keys = { { 0.0f, guard }, { 0.16f, a }, { 0.3f, b }, { 0.42f, c }, { 0.6f, guard } };
				set(ClipId::SpinKick, spin);
			}

			{
				Clip flip;
				flip.Duration = 0.6f;
				const Pose tuck = MakePose({ { ThighL, 110, 0, 0 }, { ShinL, -125, 0, 0 }, { ThighR, 110, 0, 0 }, { ShinR, -125, 0, 0 }, { ArmL, 40, 0, -20 },
					{ ArmR, 40, 0, 20 }, { ForearmL, 90, 0, 0 }, { ForearmR, 90, 0, 0 }, { Spine, -20, 0, 0 } });
				flip.Keys = { { 0.0f, guard }, { 0.12f, With(tuck, { { Pelvis, -100, 0, 0 } }, { 0.0f, 0.5f, 0.0f }) },
					{ 0.26f, With(tuck, { { Pelvis, -210, 0, 0 } }, { 0.0f, 0.8f, 0.0f }) },
					{ 0.42f, With(tuck, { { Pelvis, -320, 0, 0 } }, { 0.0f, 0.45f, 0.0f }) }, { 0.6f, guard } };
				set(ClipId::Flip, flip);
			}

			{
				Clip up;
				up.Duration = 0.9f;
				const Pose kneel = With(guard, { { ThighL, 95, 0, -10 }, { ShinL, -110, 0, 0 }, { ThighR, 30, 0, 8 }, { ShinR, -135, 0, 0 },
												   { Spine, -30, 0, 0 }, { ArmL, 30, 0, -20 }, { ArmR, 40, 0, 20 } },
					{ 0.0f, -0.48f, 0.0f });
				up.Keys = { { 0.0f, kneel }, { 0.45f, kneel }, { 0.9f, guard } };
				set(ClipId::GetUp, up);
			}

			{
				Clip windup;
				windup.Duration = 0.7f;
				const Pose raised = With(guard, { { ArmR, 168, 0, -16 }, { ForearmR, 40, 0, 0 }, { ArmL, 160, 0, 18 }, { ForearmL, 40, 0, 0 }, { HandR, 20, 0, 0 },
													{ Spine, 14, 0, 0 }, { Chest, 6, 20, 0 } },
					{ 0.0f, -0.05f, 0.05f });
				windup.Keys = { { 0.0f, guard }, { 0.35f, raised }, { 0.7f, raised } };
				set(ClipId::BatWindup, windup);
				Clip swing;
				swing.Duration = 0.55f;
				swing.Impact = 0.12f;
				const Pose down = With(guard, { { ArmR, 62, 0, -10 }, { ForearmR, 0, 0, 0 }, { ArmL, 58, 0, 14 }, { ForearmL, 6, 0, 0 }, { HandR, -60, 0, 0 },
												  { Spine, -26, 0, 0 }, { Chest, -12, -10, 0 } },
					{ 0.0f, -0.12f, -0.12f });
				// Over and through: down onto the target and on past it, the body folding after it.
				const Pose mid = With(guard, { { ArmR, 125, 0, -14 }, { ForearmR, 10, 0, 0 }, { ArmL, 118, 0, 16 }, { ForearmL, 14, 0, 0 }, { HandR, -20, 0, 0 },
												 { Spine, -6, 0, 0 }, { Chest, -2, 4, 0 } },
					{ 0.0f, -0.08f, -0.06f });
				const Pose through = With(guard, { { ArmR, 28, 0, -6 }, { ForearmR, 0, 0, 0 }, { ArmL, 26, 0, 10 }, { ForearmL, 6, 0, 0 }, { HandR, -70, 0, 0 },
													 { Spine, -34, 0, 0 }, { Chest, -16, -22, 0 }, { ThighL, 44, 0, -4 }, { ShinL, -44, 0, 0 } },
					{ 0.0f, -0.18f, -0.18f });
				swing.Duration = 0.65f;
				swing.Keys = { { 0.0f, raised }, { 0.07f, mid }, { 0.12f, down }, { 0.22f, through }, { 0.38f, through }, { 0.65f, guard } };
				set(ClipId::BatSwing, swing);
			}

			{
				// A street punch: weight rocks back and the shoulder turns away to load it, then a
				// step in, the hips drive round, the fist snaps out past the target, recoils.
				Clip windup;
				windup.Duration = 0.6f;
				const Pose load = With(guard, { { ArmR, -10, 0, -16 }, { ForearmR, 118, 0, 0 }, { Chest, 2, -22, 0 }, { Spine, 4, -8, 0 }, { Head, 14, -8, 0 },
												  { ThighL, 18, 10, -4 }, { ThighR, 4, -8, 4 }, { ShinR, -34, 0, 0 } },
					{ 0.0f, -0.1f, 0.05f });
				const Pose cocked = With(guard, { { ArmR, -32, 0, -16 }, { ForearmR, 122, 0, 0 }, { ArmL, 72, 0, 14 }, { Chest, 4, -38, 0 }, { Spine, 6, -14, 0 },
													{ Head, 16, 10, 0 }, { ThighL, 26, 10, -4 }, { ShinL, -38, 0, 0 }, { ThighR, 8, -8, 4 }, { ShinR, -40, 0, 0 } },
					{ 0.0f, -0.13f, 0.08f });
				windup.Keys = { { 0.0f, guard }, { 0.2f, load }, { 0.45f, cocked }, { 0.6f, cocked } };
				set(ClipId::PunchWindup, windup);
				Clip punch;
				punch.Duration = 0.6f;
				punch.Impact = 0.13f;
				const Pose drive = With(guard, { { ArmR, 40, 0, -10 }, { ForearmR, 70, 0, 0 }, { ArmL, 60, 0, 18 }, { Chest, -6, 6, 0 }, { Spine, -6, 4, 0 },
												   { ThighL, 34, 6, -4 }, { ShinL, -30, 0, 0 }, { ThighR, -10, -6, 4 }, { ShinR, -20, 0, 0 } },
					{ 0.0f, -0.1f, -0.06f });
				const Pose extended = With(guard, { { Chest, -12, 40, 0 }, { Spine, -12, 16, 0 }, { ArmR, 90, 0, -4 }, { ForearmR, 0, 0, 0 }, { ArmL, 50, 0, 24 },
													  { ForearmL, 120, 0, 0 }, { Head, 6, -18, 0 }, { ThighL, 40, 4, -4 }, { ShinL, -36, 0, 0 }, { ThighR, -22, -4, 4 },
													  { ShinR, -8, 0, 0 }, { FootR, 22, 0, 0 } },
					{ 0.0f, -0.12f, -0.2f });
				const Pose past = With(extended, { { Chest, -14, 48, 0 }, { Spine, -14, 20, 0 }, { ArmR, 86, 6, -2 } }, { 0.0f, -0.13f, -0.24f });
				const Pose recoil = With(guard, { { ArmR, 60, 0, -12 }, { ForearmR, 90, 0, 0 }, { Chest, -6, 14, 0 }, { ThighL, 28, 8, -4 } },
					{ 0.0f, -0.09f, -0.1f });
				punch.Keys = { { 0.0f, cocked }, { 0.065f, drive }, { 0.13f, extended }, { 0.2f, past }, { 0.36f, recoil }, { 0.6f, guard } };
				set(ClipId::Punch, punch);
			}

			{
				Clip lift;
				lift.Duration = 0.6f;
				const Pose bend = With(guard, { { Spine, -45, 0, 0 }, { Chest, -20, 0, 0 }, { ArmL, 70, 0, -10 }, { ArmR, 70, 0, 10 } }, { 0.0f, -0.25f, 0.0f });
				const Pose up = With(guard, { { ArmL, 165, 0, 25 }, { ForearmL, 30, 0, 0 }, { ArmR, 165, 0, -25 }, { ForearmR, 30, 0, 0 }, { Spine, 10, 0, 0 } });
				lift.Keys = { { 0.0f, guard }, { 0.25f, bend }, { 0.6f, up } };
				set(ClipId::ChairLift, lift);
				Clip throwing;
				throwing.Duration = 0.55f;
				throwing.Impact = 0.15f;
				const Pose out = With(guard, { { ArmL, 75, 0, 10 }, { ForearmL, 10, 0, 0 }, { ArmR, 75, 0, -10 }, { ForearmR, 10, 0, 0 }, { Spine, -24, 0, 0 } },
					{ 0.0f, -0.05f, -0.1f });
				throwing.Keys = { { 0.0f, up }, { 0.15f, out }, { 0.3f, out }, { 0.55f, guard } };
				set(ClipId::ChairThrow, throwing);
			}

			{
				Clip windup;
				windup.Duration = 0.45f;
				const Pose low = With(guard, { { ArmR, 30, 0, -10 }, { ForearmR, 125, 0, 0 }, { ArmL, 80, 0, 20 }, { ForearmL, 20, 0, 0 }, { ThighL, 45, 0, -6 },
												 { ShinL, -60, 0, 0 }, { ThighR, -10, 0, 6 }, { ShinR, -40, 0, 0 }, { Chest, -6, -30, 0 } },
					{ 0.0f, -0.18f, 0.0f });
				windup.Keys = { { 0.0f, guard }, { 0.2f, low }, { 0.45f, low } };
				set(ClipId::NinjaWindup, windup);
				set(ClipId::NinjaStrike, Strike(0.4f, 0.09f, low,
											With(guard, { { ArmR, 92, 0, -2 }, { ForearmR, 0, 0, 0 }, { HandR, -40, 0, 0 }, { Chest, -10, 40, 0 },
															{ ThighR, -25, 0, 0 }, { ThighL, 50, 0, 0 }, { ShinL, -50, 0, 0 } },
												{ 0.0f, -0.15f, -0.2f }),
											low));
			}

			{
				Clip block;
				block.Duration = 0.4f;
				const Pose cross = With(guard, { { ArmL, 92, 0, 28 }, { ForearmL, 112, 0, 0 }, { ArmR, 92, 0, -28 }, { ForearmR, 112, 0, 0 }, { Spine, -6, 0, 0 } },
					{ 0.0f, -0.1f, 0.06f });
				block.Keys = { { 0.0f, guard }, { 0.06f, cross }, { 0.25f, cross }, { 0.4f, guard } };
				set(ClipId::Block, block);
			}

			{
				Clip perch;
				perch.Duration = 1.0f;
				perch.Keys = { { 0.0f, PerchPose(0.0f) }, { 1.0f, PerchPose(0.0f) } };
				set(ClipId::Perch, perch);
				Clip taunt;
				taunt.Duration = 1.1f;
				const Pose point = With(guard, { { ArmR, 100, 0, -6 }, { ForearmR, 0, 0, 0 }, { Head, 14, 0, 0 }, { Chest, 8, 20, 0 } });
				taunt.Keys = { { 0.0f, guard }, { 0.25f, point }, { 0.8f, point }, { 1.1f, guard } };
				set(ClipId::Taunt, taunt);
			}

			// --- More blows -------------------------------------------------------------------

			// A hammer fist: the arm up over the head, then down onto the collarbone.
			set(ClipId::HammerfistR, Strike(0.46f, 0.19f,
										 With(guard, { { ArmR, 168, 0, -12 }, { ForearmR, 70, 0, 0 }, { Spine, 10, -6, 0 }, { Chest, 6, -18, 0 },
														 { ArmL, 60, 0, 20 }, { ForearmL, 90, 0, 0 } },
											 { 0.0f, 0.02f, 0.04f }),
										 With(guard, { { ArmR, 58, 0, -6 }, { ForearmR, 12, 0, 0 }, { HandR, -30, 0, 0 }, { Spine, -24, 10, 0 },
														 { Chest, -14, 22, 0 }, { ThighL, 42, 0, -4 }, { ShinL, -42, 0, 0 }, { ThighR, -16, 0, 4 },
														 { ArmL, 30, 0, 26 }, { ForearmL, 60, 0, 0 } },
											 { 0.0f, -0.17f, -0.12f }),
										 guard));
			// A side kick: knee to the chest, the hips turn side on, the heel driven out.
			set(ClipId::SideKickL, Strike(0.5f, 0.21f,
									   With(guard, { { Pelvis, 0, -50, 0 }, { ThighL, 100, 0, -30 }, { ShinL, -130, 0, 0 }, { Chest, 0, 30, 0 },
													   { ThighR, 6, 0, 4 }, { ShinR, -18, 0, 0 } },
										   { 0.0f, -0.04f, 0.0f }),
									   With(guard, { { Pelvis, 0, -85, 0 }, { ThighL, 14, 0, -82 }, { ShinL, -4, 0, 0 }, { FootL, -18, 0, 0 },
													   { Spine, 0, 26, -26 }, { Chest, 0, 34, -10 }, { Head, 0, 30, 14 }, { ThighR, 0, 0, 8 },
													   { ShinR, -14, 0, 0 }, { ArmL, 40, 0, -20 }, { ArmR, 20, 0, 50 } },
										   { 0.04f, -0.02f, 0.0f }),
									   guard));
			{
				// An axe kick: the leg swung up straight past the head and chopped down.
				Clip axe;
				axe.Duration = 0.58f;
				axe.Impact = 0.26f;
				const Pose up = With(guard, { { ThighR, 155, 0, 14 }, { ShinR, -8, 0, 0 }, { FootR, -10, 0, 0 }, { Spine, 14, 0, 0 }, { Chest, 6, 0, 0 },
												{ ThighL, 4, 0, -4 }, { ShinL, -8, 0, 0 }, { ArmL, 40, 0, -40 }, { ArmR, 30, 0, 50 } },
					{ 0.0f, 0.05f, 0.06f });
				const Pose chop = With(guard, { { ThighR, 46, 0, 4 }, { ShinR, -6, 0, 0 }, { FootR, -30, 0, 0 }, { Spine, -20, 0, 0 }, { Chest, -10, 0, 0 },
												  { ThighL, 10, 0, -4 }, { ShinL, -24, 0, 0 }, { ArmL, 50, 0, -24 }, { ArmR, 40, 0, 30 } },
					{ 0.0f, -0.1f, -0.06f });
				axe.Keys = { { 0.0f, guard }, { 0.16f, up }, { 0.26f, chop }, { 0.34f, chop }, { 0.58f, guard } };
				set(ClipId::AxeKickR, axe);
			}
			// A hook to the ribs: dipped low, the hips turning the fist round into the body.
			set(ClipId::BodyHookR, Strike(0.4f, 0.16f,
									   With(guard, { { Chest, 0, -22, 0 }, { Spine, -10, -8, 0 }, { ArmR, 28, 0, 30 }, { ForearmR, 100, 0, 0 } },
										   { 0.0f, -0.16f, 0.0f }),
									   With(guard, { { Spine, -18, 22, 0 }, { Chest, -10, 32, 0 }, { ArmR, 52, 28, 60 }, { ForearmR, 88, 0, 0 },
													   { ThighL, 36, 0, -6 }, { ShinL, -50, 0, 0 }, { ThighR, -6, 0, 6 }, { ShinR, -40, 0, 0 },
													   { Head, 6, -16, 0 } },
										   { 0.0f, -0.22f, -0.1f }),
									   guard));
			// A headbutt: both hands take him by the collar, the head snaps forward.
			set(ClipId::Headbutt, Strike(0.44f, 0.18f,
									  With(guard, { { Spine, 16, 0, 0 }, { Chest, 8, 0, 0 }, { Neck, 10, 0, 0 }, { Head, 22, 0, 0 }, { ArmL, 82, 0, 12 },
													  { ForearmL, 40, 0, 0 }, { ArmR, 82, 0, -12 }, { ForearmR, 40, 0, 0 } },
										  { 0.0f, 0.0f, 0.06f }),
									  With(guard, { { Spine, -26, 0, 0 }, { Chest, -16, 0, 0 }, { Neck, -14, 0, 0 }, { Head, -26, 0, 0 },
													  { ArmL, 70, 0, 8 }, { ForearmL, 70, 0, 0 }, { ArmR, 70, 0, -8 }, { ForearmR, 70, 0, 0 },
													  { ThighL, 30, 0, -4 }, { ShinL, -30, 0, 0 } },
										  { 0.0f, -0.06f, -0.2f }),
									  guard));
			{
				// A leg sweep: down on one knee, the other leg scything round at the ankles.
				Clip sweep;
				sweep.Duration = 0.6f;
				sweep.Impact = 0.25f;
				const Pose crouch = With(guard, { { ThighR, 115, 0, 10 }, { ShinR, -145, 0, 0 }, { FootR, 30, 0, 0 }, { ThighL, 40, 0, -50 }, { ShinL, -30, 0, 0 },
													{ Spine, -30, 0, 0 }, { ArmL, 40, 0, -30 }, { ArmR, 50, 0, 20 }, { ForearmR, 30, 0, 0 } },
					{ 0.0f, -0.52f, 0.0f });
				const Pose round = With(crouch, { { Pelvis, 0, -150, 0 }, { ThighL, 6, 0, -84 }, { ShinL, -4, 0, 0 } }, { 0.0f, -0.58f, 0.0f });
				const Pose done = With(crouch, { { Pelvis, 0, -300, 0 }, { ThighL, 20, 0, -70 } }, { 0.0f, -0.5f, 0.0f });
				const Pose rise = With(guard, { { Pelvis, 0, -360, 0 } }, { 0.0f, -0.2f, 0.0f });
				sweep.Keys = { { 0.0f, guard }, { 0.12f, crouch }, { 0.25f, round }, { 0.36f, done }, { 0.48f, rise }, { 0.6f, guard } };
				set(ClipId::SweepL, sweep);
			}
			{
				// A flying knee: a hop, the knee driven up into his chest, the hands pulling him onto it.
				Clip knee;
				knee.Duration = 0.55f;
				knee.Impact = 0.22f;
				const Pose load = With(guard, { { ThighL, 40, 0, -4 }, { ShinL, -64, 0, 0 }, { ThighR, 30, 0, 4 }, { ShinR, -60, 0, 0 }, { Spine, -10, 0, 0 } },
					{ 0.0f, -0.16f, 0.0f });
				const Pose fly = With(guard, { { ThighL, 122, 0, -4 }, { ShinL, -132, 0, 0 }, { FootL, 20, 0, 0 }, { ThighR, -18, 0, 4 }, { ShinR, -70, 0, 0 },
												 { ArmL, 96, 0, 12 }, { ForearmL, 70, 0, 0 }, { ArmR, 96, 0, -12 }, { ForearmR, 70, 0, 0 },
												 { Chest, -16, 0, 0 }, { Spine, -10, 0, 0 } },
					{ 0.0f, 0.32f, -0.1f });
				knee.Keys = { { 0.0f, guard }, { 0.1f, load }, { 0.22f, fly }, { 0.3f, fly }, { 0.55f, guard } };
				set(ClipId::JumpKneeL, knee);
			}
			{
				// A spinning back elbow: a quick turn away and the elbow whips round into his jaw.
				Clip spin;
				spin.Duration = 0.5f;
				spin.Impact = 0.21f;
				const Pose a = With(guard, { { Pelvis, 0, -90, 0 }, { ArmR, 40, 0, -20 }, { ForearmR, 140, 0, 0 }, { Head, 0, -50, 0 } }, { 0.0f, -0.06f, 0.0f });
				const Pose b = With(guard, { { Pelvis, 0, -190, 0 }, { ArmR, 72, -10, 70 }, { ForearmR, 150, 0, 0 }, { Chest, -6, 20, 0 }, { Head, 0, 60, 0 } },
					{ 0.0f, -0.1f, 0.0f });
				const Pose c = With(guard, { { Pelvis, 0, -360, 0 } });
				spin.Keys = { { 0.0f, guard }, { 0.1f, a }, { 0.21f, b }, { 0.3f, b }, { 0.5f, c } };
				set(ClipId::SpinElbowR, spin);
			}
			// A haymaker: wound right back, the whole body thrown round behind the fist.
			set(ClipId::Haymaker, Strike(0.54f, 0.23f,
									  With(guard, { { Chest, 4, -46, 0 }, { Spine, 6, -16, 0 }, { ArmR, -30, 0, -62 }, { ForearmR, 100, 0, 0 },
													  { ArmL, 70, 0, 20 }, { ThighR, 10, -8, 4 }, { ShinR, -40, 0, 0 } },
										  { 0.0f, -0.06f, 0.08f }),
									  With(guard, { { Chest, -12, 56, 0 }, { Spine, -14, 22, 0 }, { ArmR, 94, 0, -22 }, { ForearmR, 16, 0, 0 },
													  { ArmL, 30, 0, 30 }, { ForearmL, 90, 0, 0 }, { ThighL, 46, 0, -4 }, { ShinL, -40, 0, 0 },
													  { ThighR, -26, 0, 4 }, { ShinR, -8, 0, 0 }, { FootR, 24, 0, 0 }, { Head, 6, -20, 0 } },
										  { 0.0f, -0.16f, -0.24f }),
									  guard));
			// Both palms driven into his chest, the wrists bent back.
			set(ClipId::DoublePalm, Strike(0.44f, 0.17f,
										With(guard, { { ArmL, 34, 0, 12 }, { ForearmL, 130, 0, 0 }, { ArmR, 34, 0, -12 }, { ForearmR, 130, 0, 0 },
														{ Spine, 6, 0, 0 } },
											{ 0.0f, -0.1f, 0.05f }),
										With(guard, { { ArmL, 88, 0, 10 }, { ForearmL, 6, 0, 0 }, { HandL, -60, 0, 0 }, { ArmR, 88, 0, -10 },
														{ ForearmR, 6, 0, 0 }, { HandR, -60, 0, 0 }, { Spine, -16, 0, 0 }, { Chest, -8, 0, 0 },
														{ ThighL, 40, 0, -4 }, { ShinL, -40, 0, 0 }, { ThighR, -20, 0, 4 } },
											{ 0.0f, -0.14f, -0.18f }),
										guard));

			// A low round kick into the thigh.
			set(ClipId::LowKickR, Strike(0.42f, 0.17f,
									  With(guard, { { Pelvis, 0, 18, 0 }, { ThighR, 40, 0, 24 }, { ShinR, -76, 0, 0 }, { ThighL, 12, 0, -4 }, { ShinL, -24, 0, 0 } },
										  { 0.0f, -0.06f, 0.0f }),
									  With(guard, { { Pelvis, 0, 46, 0 }, { ThighR, 34, 0, 52 }, { ShinR, -6, 0, 0 }, { FootR, -20, 0, 0 }, { Spine, 0, -18, 12 },
													  { Chest, 0, -14, 0 }, { ArmR, 20, 0, 44 }, { ArmL, 64, 0, -8 }, { ForearmL, 100, 0, 0 },
													  { ThighL, 14, 0, -6 }, { ShinL, -26, 0, 0 } },
										  { 0.0f, -0.06f, 0.0f }),
									  guard));
			// A push kick: the sole of the foot driven flat into his belly.
			set(ClipId::PushKickL, Strike(0.46f, 0.18f,
									   With(guard, { { ThighL, 104, 0, 0 }, { ShinL, -118, 0, 0 }, { Spine, 10, 0, 0 }, { ThighR, 8, 0, 4 }, { ShinR, -18, 0, 0 } },
										   { 0.0f, -0.03f, 0.04f }),
									   With(guard, { { ThighL, 92, 0, 0 }, { ShinL, -2, 0, 0 }, { FootL, -38, 0, 0 }, { Spine, 22, 0, 0 }, { Chest, 6, 0, 0 },
													   { ThighR, 4, 0, 4 }, { ShinR, -12, 0, 0 }, { ArmL, 30, 0, -34 }, { ArmR, 40, 0, 30 } },
										   { 0.0f, -0.02f, 0.1f }),
									   guard));
			// An elbow brought straight down, the knees dropping behind it.
			set(ClipId::ElbowDownR, Strike(0.46f, 0.19f,
										With(guard, { { ArmR, 162, 0, -20 }, { ForearmR, 150, 0, 0 }, { Spine, 8, 0, 0 }, { Chest, 4, -10, 0 } },
											{ 0.0f, 0.05f, 0.0f }),
										With(guard, { { ArmR, 72, 0, -10 }, { ForearmR, 150, 0, 0 }, { Spine, -32, 10, 0 }, { Chest, -16, 16, 0 },
														{ ThighL, 54, 0, -6 }, { ShinL, -66, 0, 0 }, { ThighR, 10, 0, 6 }, { ShinR, -50, 0, 0 },
														{ Head, -10, 0, 0 } },
											{ 0.0f, -0.26f, -0.1f }),
										guard));
			{
				// A jumping spin kick: down, up and round in the air, the back leg whipping through.
				Clip jump;
				jump.Duration = 0.7f;
				jump.Impact = 0.32f;
				const Pose crouch = With(guard, { { ThighL, 50, 0, -4 }, { ShinL, -80, 0, 0 }, { ThighR, 40, 0, 4 }, { ShinR, -76, 0, 0 }, { Spine, -12, 0, 0 } },
					{ 0.0f, -0.18f, 0.0f });
				const Pose a = With(guard, { { Pelvis, 0, -150, 0 }, { ThighL, 64, 0, -10 }, { ShinL, -104, 0, 0 }, { ThighR, 20, 0, 20 }, { ShinR, -60, 0, 0 },
											   { ArmL, 30, 0, -50 }, { ArmR, 30, 0, 50 } },
					{ 0.0f, 0.42f, 0.0f });
				const Pose b = With(guard, { { Pelvis, 0, -270, 0 }, { ThighR, 76, 0, 86 }, { ShinR, -4, 0, 0 }, { FootR, -20, 0, 0 }, { ThighL, 70, 0, -10 },
											   { ShinL, -110, 0, 0 }, { Spine, 0, 0, -22 }, { ArmL, 30, 0, -70 }, { ArmR, 20, 0, 30 } },
					{ 0.0f, 0.52f, 0.0f });
				const Pose c = With(guard, { { Pelvis, 0, -360, 0 }, { ThighL, 30, 0, -4 }, { ShinL, -50, 0, 0 } }, { 0.0f, 0.12f, 0.0f });
				jump.Keys = { { 0.0f, guard }, { 0.1f, crouch }, { 0.2f, a }, { 0.32f, b }, { 0.44f, c }, { 0.7f, guard } };
				set(ClipId::JumpSpinKick, jump);
			}

			// --- The thugs' other attacks -----------------------------------------------------

			{
				// A looping left hook: the shoulder winds round, then the hips whip it through.
				Clip windup;
				windup.Duration = 0.6f;
				const Pose load = With(guard, { { Chest, 2, 26, 0 }, { Spine, 4, 10, 0 }, { ArmL, 38, 0, -48 }, { ForearmL, 96, 0, 0 }, { Head, 10, 8, 0 },
												  { ThighR, 20, -10, 4 }, { ShinR, -36, 0, 0 } },
					{ 0.0f, -0.1f, 0.04f });
				windup.Keys = { { 0.0f, guard }, { 0.3f, load }, { 0.6f, load } };
				set(ClipId::ThugHookWindup, windup);
				Clip hook;
				hook.Duration = 0.62f;
				hook.Impact = 0.14f;
				const Pose mid = With(guard, { { Chest, -4, -8, 0 }, { Spine, -4, -4, 0 }, { ArmL, 70, -10, -62 }, { ForearmL, 86, 0, 0 } }, { 0.0f, -0.1f, -0.04f });
				const Pose hit = With(guard, { { Chest, -8, -46, 0 }, { Spine, -8, -16, 0 }, { ArmL, 86, -26, -66 }, { ForearmL, 80, 0, 0 }, { Head, 4, 20, 0 },
												 { ThighL, 32, 0, -4 }, { ShinL, -32, 0, 0 }, { ThighR, -14, 0, 4 } },
					{ 0.0f, -0.11f, -0.12f });
				const Pose past = With(hit, { { Chest, -10, -58, 0 }, { Spine, -10, -20, 0 } }, { 0.0f, -0.12f, -0.15f });
				hook.Keys = { { 0.0f, load }, { 0.07f, mid }, { 0.14f, hit }, { 0.22f, past }, { 0.4f, With(guard, { { Chest, -4, -14, 0 } }) }, { 0.62f, guard } };
				set(ClipId::ThugHook, hook);
			}
			{
				// A front kick: the knee comes up, a hop on the standing foot, the boot thrust out.
				Clip windup;
				windup.Duration = 0.6f;
				const Pose chamber = With(guard, { { ThighR, 72, 0, 0 }, { ShinR, -102, 0, 0 }, { ThighL, 10, 0, -4 }, { ShinL, -22, 0, 0 }, { Spine, 8, 0, 0 },
													 { ArmL, 40, 0, 30 }, { ArmR, 40, 0, -30 } },
					{ 0.0f, -0.03f, 0.05f });
				windup.Keys = { { 0.0f, guard }, { 0.32f, chamber }, { 0.6f, chamber } };
				set(ClipId::ThugKickWindup, windup);
				Clip kick;
				kick.Duration = 0.66f;
				kick.Impact = 0.13f;
				const Pose out = With(guard, { { ThighR, 94, 0, 0 }, { ShinR, -6, 0, 0 }, { FootR, -26, 0, 0 }, { Spine, 18, 0, 0 }, { Chest, 4, 0, 0 },
												 { ThighL, 4, 0, -4 }, { ShinL, -12, 0, 0 }, { ArmL, 30, 0, 42 }, { ArmR, 20, 0, -42 } },
					{ 0.0f, -0.02f, 0.03f });
				kick.Keys = { { 0.0f, chamber }, { 0.13f, out }, { 0.22f, out }, { 0.38f, chamber }, { 0.66f, guard } };
				set(ClipId::ThugKick, kick);
			}
			{
				// The bat swung flat from the side, both hands, the body turning through it.
				Clip windup;
				windup.Duration = 0.7f;
				const Pose back = With(guard, { { ArmR, 22, -40, -52 }, { ForearmR, 62, 0, 0 }, { ArmL, 60, -30, 30 }, { ForearmL, 72, 0, 0 }, { HandR, 10, 0, 0 },
												  { Chest, 4, -52, 0 }, { Spine, 4, -20, 0 }, { ThighR, 16, -8, 4 }, { ShinR, -34, 0, 0 } },
					{ 0.0f, -0.08f, 0.05f });
				windup.Keys = { { 0.0f, guard }, { 0.36f, back }, { 0.7f, back } };
				set(ClipId::BatSideWindup, windup);
				Clip swing;
				swing.Duration = 0.66f;
				swing.Impact = 0.12f;
				const Pose mid = With(guard, { { ArmR, 70, 0, -30 }, { ForearmR, 20, 0, 0 }, { ArmL, 70, 0, 30 }, { ForearmL, 30, 0, 0 }, { Chest, 0, -6, 0 } },
					{ 0.0f, -0.1f, 0.0f });
				const Pose through = With(guard, { { Chest, -6, 52, 0 }, { Spine, -6, 22, 0 }, { ArmR, 86, 40, -20 }, { ForearmR, 10, 0, 0 }, { ArmL, 86, 40, 20 },
													 { ForearmL, 20, 0, 0 }, { ThighL, 36, 0, -4 }, { ShinL, -36, 0, 0 } },
					{ 0.0f, -0.12f, -0.1f });
				const Pose past = With(through, { { Chest, -8, 72, 0 }, { Spine, -8, 28, 0 } });
				swing.Keys = { { 0.0f, back }, { 0.06f, mid }, { 0.12f, through }, { 0.24f, past }, { 0.4f, past }, { 0.66f, guard } };
				set(ClipId::BatSide, swing);
			}
			{
				// The ninja's spinning hook kick, out of a low turned crouch.
				Clip windup;
				windup.Duration = 0.45f;
				const Pose coil = With(guard, { { Pelvis, 0, 40, 0 }, { ThighL, 40, 0, -6 }, { ShinL, -60, 0, 0 }, { ThighR, 10, 0, 6 }, { ShinR, -40, 0, 0 },
												  { Chest, -6, 20, 0 }, { ArmR, 40, 0, -30 } },
					{ 0.0f, -0.15f, 0.0f });
				windup.Keys = { { 0.0f, guard }, { 0.2f, coil }, { 0.45f, coil } };
				set(ClipId::NinjaSpinWindup, windup);
				Clip spin;
				spin.Duration = 0.5f;
				spin.Impact = 0.12f;
				const Pose a = With(guard, { { Pelvis, 0, -90, 0 }, { ThighR, 50, 0, 40 }, { ShinR, -70, 0, 0 } }, { 0.0f, 0.04f, 0.0f });
				const Pose b = With(guard, { { Pelvis, 0, -200, 0 }, { ThighR, 80, 0, 86 }, { ShinR, -5, 0, 0 }, { Spine, 0, 0, -20 }, { ArmL, 30, 0, -60 } },
					{ 0.0f, 0.12f, 0.0f });
				const Pose c = With(guard, { { Pelvis, 0, -360, 0 } });
				spin.Keys = { { 0.0f, coil }, { 0.06f, a }, { 0.12f, b }, { 0.25f, c }, { 0.5f, guard } };
				set(ClipId::NinjaSpin, spin);
			}

			// --- More hit reactions -------------------------------------------------------------

			{
				// Rocked on the chin: the head snaps back, the arms fly up and out.
				Clip hit;
				hit.Duration = 0.5f;
				const Pose recoil = With(guard, { { Head, 32, 0, 0 }, { Neck, 16, 0, 0 }, { Spine, 14, 0, 0 }, { Chest, 12, 0, 0 }, { ArmL, 36, 0, -34 },
													{ ArmR, 36, 0, 34 }, { ForearmL, 50, 0, 0 }, { ForearmR, 50, 0, 0 }, { ThighL, -10, 0, 0 } },
					{ 0.0f, -0.02f, 0.15f });
				hit.Keys = { { 0.0f, guard }, { 0.06f, recoil }, { 0.18f, recoil }, { 0.5f, guard } };
				set(ClipId::HitHead, hit);
			}
			{
				// Winded: folded over the blow, both arms clutching the belly, the knees giving.
				Clip hit;
				hit.Duration = 0.58f;
				const Pose fold = With(guard, { { Spine, -32, 0, 0 }, { Chest, -20, 0, 0 }, { Head, -12, 0, 0 }, { ArmL, 50, 0, 12 }, { ForearmL, 104, 0, 0 },
												  { ArmR, 50, 0, -12 }, { ForearmR, 104, 0, 0 }, { ThighL, 26, 0, -4 }, { ShinL, -36, 0, 0 },
												  { ThighR, 22, 0, 4 }, { ShinR, -36, 0, 0 } },
					{ 0.0f, -0.15f, 0.09f });
				hit.Keys = { { 0.0f, guard }, { 0.07f, fold }, { 0.27f, fold }, { 0.58f, guard } };
				set(ClipId::HitGut, hit);
			}
			{
				// Spun half round by a blow to the side of the head.
				Clip hit;
				hit.Duration = 0.52f;
				const Pose twist = With(guard, { { Pelvis, 0, 28, 0 }, { Spine, 6, 30, 10 }, { Chest, 4, 30, 0 }, { Head, 10, 40, 6 }, { ArmL, 40, 0, -60 },
												   { ArmR, 20, 0, 50 }, { ForearmL, 30, 0, 0 }, { ThighR, 16, 0, 6 }, { ShinR, -30, 0, 0 } },
					{ 0.06f, -0.04f, 0.06f });
				hit.Keys = { { 0.0f, guard }, { 0.08f, twist }, { 0.22f, twist }, { 0.52f, guard } };
				set(ClipId::HitSpin, hit);
			}

			return clips;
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
			const float x = u * float(cells);
			const float y = v * float(cells);
			const int ix = int(std::floor(x));
			const int iy = int(std::floor(y));
			const float fx = Smooth(x - float(ix));
			const float fy = Smooth(y - float(iy));
			const auto h = [&](int a, int b) { return Hash(((a % cells) + cells) % cells, ((b % cells) + cells) % cells, seed); };
			return glm::mix(glm::mix(h(ix, iy), h(ix + 1, iy), fx), glm::mix(h(ix, iy + 1), h(ix + 1, iy + 1), fx), fy);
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

	} // namespace

	// --- Pose -----------------------------------------------------------------------------------

	Pose::Pose()
	{
		Rotation.fill(glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
	}

	glm::quat Euler(float x, float y, float z)
	{
		// X first, then Y, then Z (applied to the joint's frame in that order).
		const glm::quat qx = glm::angleAxis(glm::radians(x), glm::vec3(1, 0, 0));
		const glm::quat qy = glm::angleAxis(glm::radians(y), glm::vec3(0, 1, 0));
		const glm::quat qz = glm::angleAxis(glm::radians(z), glm::vec3(0, 0, 1));
		return qy * qz * qx;
	}

	Pose MakePose(std::initializer_list<JointAngles> angles, const glm::vec3& offset)
	{
		Pose pose;
		pose.Rotation[ArmL] = Euler(4, 0, -7);
		pose.Rotation[ArmR] = Euler(4, 0, 7);
		pose.Rotation[ForearmL] = Euler(14, 0, 0);
		pose.Rotation[ForearmR] = Euler(14, 0, 0);
		pose.Rotation[ThighL] = Euler(0, 0, -2);
		pose.Rotation[ThighR] = Euler(0, 0, 2);
		pose.Rotation[Tail1] = Euler(-10, 0, 0);
		pose.Rotation[Tail2] = Euler(-30, 0, 0);
		pose.Rotation[Tail3] = Euler(-30, 0, 0);
		pose.Rotation[Tail4] = Euler(-25, 0, 0);

		for (const auto& a : angles)
		{
			pose.Rotation[a.Which] = Euler(a.X, a.Y, a.Z);
		}

		pose.Offset = offset;
		return pose;
	}

	Pose Lerp(const Pose& a, const Pose& b, float t)
	{
		Pose out;

		for (std::size_t i = 0; i < JointCount; ++i)
		{
			out.Rotation[i] = glm::slerp(a.Rotation[i], b.Rotation[i], t);
		}

		out.Offset = glm::mix(a.Offset, b.Offset, t);
		return out;
	}

	Pose Add(const Pose& a, const Pose& b, float weight)
	{
		Pose out = a;

		for (std::size_t i = 0; i < JointCount; ++i)
		{
			out.Rotation[i] = a.Rotation[i] * glm::slerp(glm::quat(1.0f, 0.0f, 0.0f, 0.0f), b.Rotation[i], weight);
		}

		out.Offset += b.Offset * weight;
		return out;
	}

	const std::array<int, JointCount>& Parents()
	{
		return ParentTable;
	}

	const std::array<glm::vec3, JointCount>& BindPositions()
	{
		return BindTable;
	}

	JointMatrices ComputeJoints(const Pose& pose)
	{
		JointMatrices joints;

		for (std::size_t i = 0; i < JointCount; ++i)
		{
			const int parent = ParentTable[i];
			const glm::mat4 rotation = glm::mat4_cast(pose.Rotation[i]);

			if (parent < 0)
			{
				joints[i] = glm::translate(glm::mat4(1.0f), BindTable[i] + pose.Offset) * rotation;
			}
			else
			{
				joints[i] = joints[parent] * glm::translate(glm::mat4(1.0f), BindTable[i] - BindTable[parent]) * rotation;
			}
		}

		return joints;
	}

	namespace
	{
		// The rotation taking unit vector a onto unit vector b.
		glm::quat Between(const glm::vec3& a, const glm::vec3& b)
		{
			const float d = glm::clamp(glm::dot(a, b), -1.0f, 1.0f);

			if (d > 0.99999f)
			{
				return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
			}

			glm::vec3 axis = glm::cross(a, b);

			if (glm::length(axis) < 1e-6f)
			{
				axis = std::abs(a.x) < 0.9f ? glm::cross(a, glm::vec3(1, 0, 0)) : glm::cross(a, glm::vec3(0, 1, 0));
			}

			return glm::angleAxis(std::acos(d), glm::normalize(axis));
		}

		glm::quat RotationOf(const glm::mat4& m)
		{
			return glm::normalize(glm::quat_cast(glm::mat3(m)));
		}

		// One limb: its end onto `target` (model space). The middle joint bends in the limb's
		// own plane (it never turns sideways), then the root aims the limb; the end keeps its
		// orientation. Knees and elbows bend opposite ways about the side axis: `bend` is +1
		// for a knee, -1 for an elbow.
		void SolveLimb(Pose& pose, Joint thigh, Joint shin, Joint foot, const glm::vec3& target, float bend)
		{
			JointMatrices j = ComputeJoints(pose);
			const glm::vec3 hip(j[thigh][3]);
			const glm::vec3 knee(j[shin][3]);
			const glm::vec3 ankle(j[foot][3]);
			const glm::quat footWorld = RotationOf(j[foot]);
			const float upper = glm::length(knee - hip);
			const float lower = glm::length(ankle - knee);
			const float reach = glm::clamp(glm::length(target - hip), std::abs(upper - lower) + 1e-3f, upper + lower - 1e-3f);

			// The knee: from its interior angle now to the one that gives the reach.
			const glm::vec3 toHip = glm::normalize(hip - knee);
			const glm::vec3 toAnkle = glm::normalize(ankle - knee);
			const float now = std::acos(glm::clamp(glm::dot(toHip, toAnkle), -1.0f, 1.0f));
			const float wanted = std::acos(glm::clamp((upper * upper + lower * lower - reach * reach) / (2.0f * upper * lower), -1.0f, 1.0f));
			// The hinge: the thigh's own side axis (a straight leg has no plane of its own). A
			// knee only bends one way: a turn of -angle about it bends the shin back.
			const glm::vec3 hinge = glm::normalize(glm::vec3(j[thigh][0]));
			const glm::quat kneeTurn = glm::angleAxis((wanted - now) * bend, hinge);
			const glm::quat thighWorld = RotationOf(j[thigh]);
			const glm::quat shinWorld = RotationOf(j[shin]);
			pose.Rotation[shin] = glm::normalize(glm::inverse(thighWorld) * kneeTurn * shinWorld);

			// The hip: aim the leg's new reach at the target.
			j = ComputeJoints(pose);
			const glm::vec3 newAnkle(j[foot][3]);
			const glm::quat aim = Between(glm::normalize(newAnkle - hip), glm::normalize(target - hip));
			const glm::quat parentWorld = RotationOf(j[Parents()[thigh]]);
			pose.Rotation[thigh] = glm::normalize(glm::inverse(parentWorld) * aim * RotationOf(j[thigh]));

			// The foot as it was.
			j = ComputeJoints(pose);
			pose.Rotation[foot] = glm::normalize(glm::inverse(RotationOf(j[shin])) * footWorld);
		}
	} // namespace

	void PlantFeet(Pose& pose, float groundL, float groundR, float weight)
	{
		weight = glm::clamp(weight, 0.0f, 1.0f);
		groundL = glm::clamp(groundL, -0.45f, 0.45f) * weight;
		groundR = glm::clamp(groundR, -0.45f, 0.45f) * weight;

		if (std::abs(groundL) < 0.005f && std::abs(groundR) < 0.005f)
		{
			return;
		}

		JointMatrices j = ComputeJoints(pose);
		const glm::vec3 ankleL(j[FootL][3]);
		const glm::vec3 ankleR(j[FootR][3]);
		// The pelvis drops by the lower foot's ground, so that leg can reach it.
		const float drop = std::min(0.0f, std::min(groundL, groundR));
		pose.Offset.y += drop;
		SolveLimb(pose, ThighL, ShinL, FootL, ankleL + glm::vec3(0.0f, groundL, 0.0f), 1.0f);
		SolveLimb(pose, ThighR, ShinR, FootR, ankleR + glm::vec3(0.0f, groundR, 0.0f), 1.0f);
	}

	void ReachHand(Pose& pose, bool left, const glm::vec3& target, float weight)
	{
		weight = glm::clamp(weight, 0.0f, 1.0f);

		if (weight < 0.001f)
		{
			return;
		}

		const Joint arm = left ? ArmL : ArmR;
		const Joint forearm = left ? ForearmL : ForearmR;
		const Joint hand = left ? HandL : HandR;
		const JointMatrices j = ComputeJoints(pose);
		const glm::vec3 now(j[hand][3]);
		SolveLimb(pose, arm, forearm, hand, glm::mix(now, target, weight), -1.0f);
	}

	void ComputePalette(const JointMatrices& joints, Palette& palette, const glm::mat4& space)
	{
		palette.resize(JointCount);

		for (std::size_t i = 0; i < JointCount; ++i)
		{
			const glm::mat4 m = space * joints[i] * glm::translate(glm::mat4(1.0f), -BindTable[i]);

			for (int r = 0; r < 3; ++r)
			{
				for (int c = 0; c < 4; ++c)
				{
					palette[i][static_cast<std::size_t>(r * 4 + c)] = m[c][r];
				}
			}
		}
	}

	namespace
	{

		glm::vec3 LogOf(const glm::quat& from, const glm::quat& to)
		{
			glm::quat d = glm::conjugate(from) * to;
			d = d.w < 0.0f ? -d : d;
			const glm::vec3 v(d.x, d.y, d.z);
			const float s = glm::length(v);
			return s > 1e-6f ? v * (2.0f * std::atan2(s, d.w) / s) : v * 2.0f;
		}

		glm::quat ExpOf(const glm::vec3& r)
		{
			const float angle = glm::length(r);
			return angle > 1e-6f ? glm::angleAxis(angle, r / angle) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
		}

		// The speed through a key from the slopes on either side: none where the motion turns back
		// on itself, otherwise their harmonic mean, which cannot overshoot either key.
		glm::vec3 KeySpeed(const glm::vec3& before, const glm::vec3& after)
		{
			const float a = glm::length(before);
			const float b = glm::length(after);
			const float along = glm::dot(before, after);

			if (along <= 0.0f || a < 1e-5f || b < 1e-5f)
			{
				return glm::vec3(0.0f);
			}

			return glm::normalize(before / a + after / b) * (2.0f * a * b / (a + b)) * (along / (a * b));
		}

		// One segment of a clip as a cubic through its keys, so every joint keeps its speed across
		// them: no stop, no kink. A blow lands with speed and carries on through its impact key.
		Pose Through(const Clip& clip, std::size_t i, float s)
		{
			const auto& [t0, a] = clip.Keys[i];
			const auto& [t1, b] = clip.Keys[i + 1];
			const float dt = std::max(t1 - t0, 1e-4f);
			const bool struck = clip.Impact > 0.0f && std::abs(t0 - clip.Impact) < 1e-4f;
			const auto* before = i > 0 ? &clip.Keys[i - 1] : nullptr;
			const auto* after = i + 2 < clip.Keys.size() ? &clip.Keys[i + 2] : nullptr;
			const float s2 = s * s;
			const float s3 = s2 * s;
			const float h10 = (s3 - 2.0f * s2 + s) * dt;
			const float h01 = 3.0f * s2 - 2.0f * s3;
			const float h11 = (s3 - s2) * dt;
			const auto curve = [&](const glm::vec3& step, const glm::vec3& previous, const glm::vec3& next)
			{
				const glm::vec3 slope = step / dt;
				glm::vec3 in = before ? KeySpeed(previous, slope) : glm::vec3(0.0f);
				in = struck ? in * 1.25f : in;
				const glm::vec3 outSpeed = after ? KeySpeed(slope, next) : glm::vec3(0.0f);
				return in * h10 + step * h01 + outSpeed * h11;
			};
			const float dtBefore = before ? std::max(t0 - before->first, 1e-4f) : 1.0f;
			const float dtAfter = after ? std::max(after->first - t1, 1e-4f) : 1.0f;
			Pose out;

			for (std::size_t k = 0; k < JointCount; ++k)
			{
				const glm::vec3 step = LogOf(a.Rotation[k], b.Rotation[k]);
				const glm::vec3 previous = before ? LogOf(before->second.Rotation[k], a.Rotation[k]) / dtBefore : glm::vec3(0.0f);
				const glm::vec3 next = after ? LogOf(b.Rotation[k], after->second.Rotation[k]) / dtAfter : glm::vec3(0.0f);
				out.Rotation[k] = glm::normalize(a.Rotation[k] * ExpOf(curve(step, previous, next)));
			}

			out.Offset = a.Offset + curve(b.Offset - a.Offset, before ? (a.Offset - before->second.Offset) / dtBefore : glm::vec3(0.0f),
											  after ? (after->second.Offset - b.Offset) / dtAfter : glm::vec3(0.0f));
			return out;
		}

	} // namespace

	Pose Sample(const Clip& clip, float time)
	{
		if (clip.Keys.empty())
		{
			return MakePose({});
		}

		if (time <= clip.Keys.front().first)
		{
			return clip.Keys.front().second;
		}

		for (std::size_t i = 0; i + 1 < clip.Keys.size(); ++i)
		{
			const auto& [t0, a] = clip.Keys[i];
			const auto& [t1, b] = clip.Keys[i + 1];

			if (time <= t1)
			{
				// Easing at every key stops the limbs dead on each one (robotic). Ease out of
				// the first key and into the last; accelerate into the impact; in between,
				// mostly carry the motion through the key.
				const float s = t1 > t0 ? (time - t0) / (t1 - t0) : 1.0f;

				if (!(clip.Impact > 0.0f && std::abs(t1 - clip.Impact) < 1e-4f))
				{
					return Through(clip, i, s);
				}

				const bool first = i == 0;
				const bool last = i + 2 == clip.Keys.size();
				float shaped;

				if (clip.Impact > 0.0f && std::abs(t1 - clip.Impact) < 1e-4f)
				{
					shaped = glm::mix(s * s, Smooth(s), 0.3f); // Whipping into the blow.
				}
				else if (first && last)
				{
					shaped = Smooth(s);
				}
				else if (first)
				{
					shaped = glm::mix(s * s, Smooth(s), 0.5f); // Starting from rest, carrying on.
				}
				else if (last)
				{
					shaped = glm::mix(s * (2.0f - s), Smooth(s), 0.5f); // Settling into the end.
				}
				else
				{
					shaped = glm::mix(s, Smooth(s), 0.35f);
				}

				return Lerp(a, b, shaped);
			}
		}

		return clip.Keys.back().second;
	}

	const Clip& GetClip(ClipId id)
	{
		static const auto clips = BuildClips();
		return clips[static_cast<std::size_t>(id)];
	}

	Pose IdlePose(float time, bool guard)
	{
		const float breathe = std::sin(time * 1.7f);

		if (!guard)
		{
			// Standing at ease, never a mannequin: the weight drifts from one leg to the other
			// (the loaded leg straight, the hip out over it, the other knee soft), the shoulders
			// rise and fall with the breath, the arms hang loose and sway, the head looks about.
			const float shift = std::sin(time * 0.42f) + 0.35f * std::sin(time * 0.91f + 1.3f);
			const float w = std::clamp(shift, -1.0f, 1.0f); // +1: on the left leg.
			const float sway = std::sin(time * 0.77f + 0.4f);
			Pose pose = MakePose({ { ThighL, 2.0f + 4.0f * std::max(0.0f, -w), 0, -2.0f - 2.0f * w }, { ShinL, -2.0f - 12.0f * std::max(0.0f, -w), 0, 0 },
				{ FootL, 6.0f * std::max(0.0f, -w), 0, 0 }, { ThighR, 2.0f + 4.0f * std::max(0.0f, w), 0, 2.0f - 2.0f * w },
				{ ShinR, -2.0f - 12.0f * std::max(0.0f, w), 0, 0 }, { FootR, 6.0f * std::max(0.0f, w), 0, 0 }, { Pelvis, 0, 3.0f * sway, 4.0f * w },
				{ Spine, 1.5f * breathe, -2.0f * sway, -3.0f * w }, { Chest, 2.0f * breathe, -2.0f * sway, -1.5f * w },
				{ ShoulderL, 0, 0, -2.0f * breathe }, { ShoulderR, 0, 0, 2.0f * breathe }, { ArmL, 4.0f + 3.0f * sway, 0, -6.0f - 1.5f * breathe },
				{ ForearmL, 12.0f + 4.0f * std::sin(time * 0.6f), 0, 0 }, { ArmR, 4.0f - 3.0f * sway, 0, 6.0f + 1.5f * breathe },
				{ ForearmR, 14.0f + 4.0f * std::sin(time * 0.53f + 2.0f), 0, 0 },
				{ Head, 2.0f + 3.0f * std::sin(time * 0.29f), 9.0f * std::sin(time * 0.37f) + 6.0f * std::sin(time * 0.13f + 2.0f), 2.0f * w } },
				{ 0.03f * w, 0.004f * breathe - 0.01f * std::abs(w), 0.0f });
			return pose;
		}

		// A fighter on his toes: a bounce, the weight rocking front to back, the guard hands
		// circling a little, the head never still.
		Pose pose = Guard();
		const float bounce = std::sin(time * 6.0f);
		const float rock = std::sin(time * 1.9f);
		pose.Rotation[Chest] = pose.Rotation[Chest] * Euler(1.5f * breathe, 3.0f * std::sin(time * 1.1f), 0.0f);
		pose.Rotation[Head] = pose.Rotation[Head] * Euler(2.0f * std::sin(time * 0.8f), 5.0f * std::sin(time * 0.37f), 0.0f);
		pose.Rotation[Spine] = pose.Rotation[Spine] * Euler(3.0f * rock, 4.0f * std::sin(time * 1.3f), 0.0f);
		pose.Rotation[ArmL] = pose.Rotation[ArmL] * Euler(4.0f * std::sin(time * 2.3f), 0.0f, 3.0f * std::cos(time * 2.3f));
		pose.Rotation[ArmR] = pose.Rotation[ArmR] * Euler(4.0f * std::sin(time * 2.1f + 1.0f), 0.0f, 3.0f * std::cos(time * 2.1f + 1.0f));
		pose.Rotation[ThighL] = pose.Rotation[ThighL] * Euler(3.0f * rock, 0.0f, 0.0f);
		pose.Rotation[ThighR] = pose.Rotation[ThighR] * Euler(-3.0f * rock, 0.0f, 0.0f);
		pose.Offset.y += 0.006f * breathe + 0.014f * bounce;
		pose.Offset.z += 0.015f * rock;
		return pose;
	}

	Pose StridePose(float phase, float speed, float turn)
	{
		// A run with weight: the hips roll and sway over the planted foot, the shoulders swing
		// against them, the knees drive up and the trailing foot kicks back, the arms pump with
		// the elbows bent, the head stays level. Two bounces a stride, lowest as a foot lands.
		const float sprint = std::clamp(speed - 1.0f, 0.0f, 1.0f);
		const float jog = std::clamp(speed, 0.0f, 1.0f);
		const float s = std::sin(phase);
		const float c = std::cos(phase);
		const float s2 = std::sin(phase * 2.0f);
		const float amp = 12.0f + 28.0f * jog + 20.0f * sprint;
		const float lift = 22.0f + 50.0f * jog + 45.0f * sprint;
		const float drive = 10.0f * sprint;					 // The knee drives higher at a sprint.
		const float turnLean = std::clamp(turn, -1.0f, 1.0f); // Into the turn.
		Pose pose = MakePose({});
		pose.Rotation[ThighL] = Euler(amp * s + drive * std::max(0.0f, s) + 6.0f * sprint, 0, -2.0f - 3.0f * turnLean);
		pose.Rotation[ThighR] = Euler(-amp * s + drive * std::max(0.0f, -s) + 6.0f * sprint, 0, 2.0f - 3.0f * turnLean);
		// The shin folds as the leg swings through (behind the body), the foot kicking up.
		pose.Rotation[ShinL] = Euler(-(8.0f + lift * Smooth(std::max(0.0f, -c)) + 12.0f * sprint * std::max(0.0f, -s)), 0, 0);
		pose.Rotation[ShinR] = Euler(-(8.0f + lift * Smooth(std::max(0.0f, c)) + 12.0f * sprint * std::max(0.0f, s)), 0, 0);
		pose.Rotation[FootL] = Euler(14.0f * std::max(0.0f, -c) - 12.0f * s * jog, 0, 0);
		pose.Rotation[FootR] = Euler(14.0f * std::max(0.0f, c) + 12.0f * s * jog, 0, 0);
		const float pump = amp * (0.9f + 0.25f * sprint);
		pose.Rotation[ArmL] = Euler(-pump * s - 8.0f * sprint, 6.0f * s * jog, -9.0f - 6.0f * sprint + 4.0f * std::max(0.0f, s));
		pose.Rotation[ArmR] = Euler(pump * s - 8.0f * sprint, 6.0f * s * jog, 9.0f + 6.0f * sprint - 4.0f * std::max(0.0f, -s));
		// Elbows tighten on the forward swing.
		pose.Rotation[ForearmL] = Euler(30.0f + 45.0f * jog + 25.0f * sprint + 22.0f * std::max(0.0f, -s), 0, 0);
		pose.Rotation[ForearmR] = Euler(30.0f + 45.0f * jog + 25.0f * sprint + 22.0f * std::max(0.0f, s), 0, 0);
		pose.Rotation[Pelvis] = Euler(2.0f * s2 * jog, -9.0f * s * jog, 4.5f * s * jog + 6.0f * turnLean);
		pose.Rotation[Spine] = Euler(-5.0f * jog - 12.0f * sprint, 7.0f * s * jog + 8.0f * turnLean, -3.0f * s * jog + 5.0f * turnLean);
		pose.Rotation[Chest] = Euler(-3.0f * jog - 6.0f * sprint, 9.0f * s * jog + 6.0f * turnLean, -2.0f * s * jog);
		// The head holds steady against the body and looks into the turn.
		pose.Rotation[Neck] = Euler(0.0f, -7.0f * s * jog, 2.0f * s * jog);
		pose.Rotation[Head] = Euler(5.0f * jog + 14.0f * sprint, -5.0f * s * jog + 18.0f * turnLean, -6.0f * turnLean);
		pose.Offset.y = -0.025f * jog - 0.06f * sprint + (0.03f + 0.03f * sprint) * (0.5f - 0.5f * std::cos(phase * 2.0f));
		pose.Offset.x = 0.012f * s * jog;
		return pose;
	}

	Pose SlidePose()
	{
		return MakePose({ { Pelvis, 38, 0, 0 }, { ThighL, 30, 0, -4 }, { ShinL, -12, 0, 0 }, { ThighR, 70, 0, 8 }, { ShinR, -115, 0, 0 },
							{ ArmL, 30, 0, -45 }, { ForearmL, 10, 0, 0 }, { ArmR, 40, 0, 30 }, { ForearmR, 60, 0, 0 }, { Head, -32, 0, 0 },
							{ Spine, -14, 0, 0 } },
			{ 0.0f, -0.5f, 0.0f });
	}

	Pose SlidePose(float progress)
	{
		// Dropping in (a beat of crouch first), the long slide, then the legs gathering under him
		// and the body coming up so he runs straight out of it.
		const float p = std::clamp(progress, 0.0f, 1.0f);
		const Pose slide = SlidePose();
		const Pose crouch = MakePose({ { Pelvis, 10, 0, 0 }, { ThighL, 60, 0, -4 }, { ShinL, -80, 0, 0 }, { ThighR, 30, 0, 4 }, { ShinR, -70, 0, 0 },
			{ Spine, -18, 0, 0 }, { ArmL, 30, 0, -30 }, { ArmR, 30, 0, 30 }, { ForearmL, 40, 0, 0 }, { ForearmR, 40, 0, 0 }, { Head, -6, 0, 0 } },
			{ 0.0f, -0.32f, 0.0f });
		const float in = Smooth(p / 0.12f);
		const float out = Smooth((p - 0.72f) / 0.28f);
		Pose pose = Lerp(crouch, slide, in);
		pose = Lerp(pose, crouch, out);
		// The trailing hand skims the ground.
		pose.Rotation[ArmL] = pose.Rotation[ArmL] * Euler(0.0f, 0.0f, -6.0f * std::sin(p * 18.0f) * (1.0f - out));
		return pose;
	}

	Pose AirPose(float rising)
	{
		const float up = std::clamp(rising, 0.0f, 1.0f);
		return MakePose({ { ThighL, 45.0f + 15.0f * up, 0, -4 }, { ShinL, -70, 0, 0 }, { ThighR, 10, 0, 4 }, { ShinR, -50, 0, 0 }, { ArmL, 30, 0, -45 },
			{ ArmR, 30, 0, 45 }, { ForearmL, 40, 0, 0 }, { ForearmR, 40, 0, 0 }, { Spine, -6, 0, 0 }, { Head, 6, 0, 0 } });
	}

	Pose GlidePose(float dive, float bank)
	{
		const float d = std::clamp(dive, 0.0f, 1.0f);
		const float spread = 1.0f - d;
		return MakePose({ { Pelvis, -72.0f - 18.0f * d, 0.0f, bank * 22.0f }, { ThighL, -4, 0, -3 }, { ThighR, -4, 0, 3 }, { ShinL, -8, 0, 0 },
			{ ShinR, -8, 0, 0 }, { FootL, -30, 0, 0 }, { FootR, -30, 0, 0 }, { ArmL, -10.0f - 10.0f * d, 0, -84.0f * spread - 8.0f },
			{ ArmR, -10.0f - 10.0f * d, 0, 84.0f * spread + 8.0f }, { ForearmL, 6, 0, 0 }, { ForearmR, 6, 0, 0 }, { Head, 55.0f + 15.0f * d, 0, 0 },
			{ Neck, 15, 0, 0 } });
	}

	Pose GlidePose(float dive, float bank, float time, float speed)
	{
		Pose pose = GlidePose(dive, 0.0f);
		const float b = std::clamp(bank, -1.0f, 1.0f); // Positive: turning left.
		const float wind = std::clamp((speed - 8.0f) / 26.0f, 0.0f, 1.0f);
		const float d = std::clamp(dive, 0.0f, 1.0f);
		// Shivering in the rush of air: quick and small, harder the faster he flies, never in step.
		const float f1 = std::sin(time * 23.0f) + 0.6f * std::sin(time * 37.0f + 1.1f);
		const float f2 = std::sin(time * 19.0f + 2.0f) + 0.6f * std::sin(time * 41.0f + 0.3f);
		const float shiver = 1.5f + 4.5f * wind;
		// Slow drift: the legs never hang dead straight, the feet paddle a little.
		const float drift = std::sin(time * 1.3f);
		const float drift2 = std::sin(time * 0.9f + 1.7f);
		const auto add = [&](Joint j, float x, float y, float z) { pose.Rotation[j] = pose.Rotation[j] * Euler(x, y, z); };
		add(ThighL, 6.0f * drift + shiver * 0.5f * f1 - 6.0f * std::max(0.0f, b), 0.0f, -4.0f * b);
		add(ThighR, -6.0f * drift + shiver * 0.5f * f2 - 6.0f * std::max(0.0f, -b), 0.0f, -4.0f * b);
		add(ShinL, -6.0f - 8.0f * std::max(0.0f, drift2) - 18.0f * std::max(0.0f, b) + shiver * f2, 0.0f, 0.0f);
		add(ShinR, -6.0f - 8.0f * std::max(0.0f, -drift2) - 18.0f * std::max(0.0f, -b) + shiver * f1, 0.0f, 0.0f);
		add(FootL, 8.0f * std::sin(time * 2.1f) + shiver * 1.2f * f1, 0.0f, 0.0f);
		add(FootR, 8.0f * std::sin(time * 2.4f + 1.0f) + shiver * 1.2f * f2, 0.0f, 0.0f);
		// The wings: the inside one dips and folds a touch, the outside one lifts and spreads; both
		// tremble with the air on them.
		const float spread = 1.0f - d;
		// (Face down, a forward swing points an arm at the ground.)
		add(ArmL, 14.0f * b * spread + shiver * 0.4f * f2, 0.0f, shiver * 0.6f * f1);
		add(ArmR, -14.0f * b * spread + shiver * 0.4f * f1, 0.0f, shiver * 0.6f * f2);
		add(ForearmL, 10.0f * std::max(0.0f, b) * spread, 0.0f, 0.0f);
		add(ForearmR, 10.0f * std::max(0.0f, -b) * spread, 0.0f, 0.0f);
		// The body rolls and twists into the turn; the head looks into it.
		add(Pelvis, 0.0f, 10.0f * b, 26.0f * b);
		add(Spine, 0.0f, 8.0f * b, -10.0f * b);
		add(Chest, 2.0f * drift2, 6.0f * b, -6.0f * b);
		add(Head, 2.0f * std::sin(time * 1.7f), 22.0f * b, -10.0f * b);
		return pose;
	}

	Pose Mirror(const Pose& pose)
	{
		// Left for right: each joint takes its twin's rotation reflected through the body's
		// middle (the bind pose is symmetric and every bind rotation is identity, so a reflection
		// keeps x and negates y and z).
		static constexpr Joint Twin[JointCount] = { Pelvis, Spine, Chest, Neck, Head, ShoulderR, ArmR, ForearmR, HandR, ShoulderL, ArmL, ForearmL, HandL,
			ThighR, ShinR, FootR, ThighL, ShinL, FootL, Tail1, Tail2, Tail3, Tail4, EarR, EarL };
		Pose out;

		for (std::size_t i = 0; i < JointCount; ++i)
		{
			const glm::quat& q = pose.Rotation[i];
			out.Rotation[Twin[i]] = glm::quat(q.w, q.x, -q.y, -q.z);
		}

		out.Offset = glm::vec3(-pose.Offset.x, pose.Offset.y, pose.Offset.z);
		return out;
	}

	Pose LifeLayer(float time, float seed, float amount)
	{
		// Sums of incommensurate sines: smooth, never repeating, different per character.
		const auto n = [&](float rate, float phase) { return std::sin(time * rate + seed * 1.37f + phase) * 0.6f + std::sin(time * rate * 2.31f + seed * 0.71f + phase * 1.9f) * 0.4f; };
		const float a = std::clamp(amount, 0.0f, 1.0f);
		Pose pose; // Identity: added on top.
		pose.Rotation[Spine] = Euler(1.6f * a * n(0.7f, 0.0f), 2.0f * a * n(0.5f, 1.0f), 1.4f * a * n(0.6f, 2.0f));
		pose.Rotation[Chest] = Euler(1.2f * a * n(0.9f, 3.0f), 1.6f * a * n(0.65f, 4.0f), 1.0f * a * n(0.8f, 5.0f));
		pose.Rotation[Neck] = Euler(2.0f * a * n(0.8f, 6.0f), 3.0f * a * n(0.55f, 7.0f), 0.0f);
		pose.Rotation[Head] = Euler(2.5f * a * n(1.1f, 8.0f), 4.0f * a * n(0.7f, 9.0f), 2.0f * a * n(0.9f, 10.0f));
		pose.Rotation[ArmL] = Euler(3.0f * a * n(0.75f, 11.0f), 0.0f, 2.5f * a * n(0.6f, 12.0f));
		pose.Rotation[ArmR] = Euler(3.0f * a * n(0.8f, 13.0f), 0.0f, 2.5f * a * n(0.62f, 14.0f));
		pose.Rotation[ForearmL] = Euler(4.0f * a * n(1.0f, 15.0f), 0.0f, 0.0f);
		pose.Rotation[ForearmR] = Euler(4.0f * a * n(0.95f, 16.0f), 0.0f, 0.0f);
		pose.Rotation[HandL] = Euler(6.0f * a * n(1.3f, 17.0f), 0.0f, 4.0f * a * n(1.1f, 18.0f));
		pose.Rotation[HandR] = Euler(6.0f * a * n(1.25f, 19.0f), 0.0f, 4.0f * a * n(1.15f, 20.0f));
		return pose;
	}

	Pose GrapplePose(float time)
	{
		const float sway = std::sin(time * 5.0f);
		return MakePose({ { ArmR, 172, 0, -6 }, { ForearmR, 4, 0, 0 }, { ArmL, 30, 0, -34 }, { ForearmL, 40, 0, 0 }, { ThighL, 34.0f + 6.0f * sway, 0, -4 },
			{ ShinL, -46, 0, 0 }, { ThighR, -6.0f - 6.0f * sway, 0, 4 }, { ShinR, -30, 0, 0 }, { Spine, 8, 0, 0 }, { Head, 16, 0, 0 } });
	}

	Pose LaunchPose(float time, float over)
	{
		// The bullet: arms pinned tight down the sides, legs together, toes pointed, chin up into
		// the climb, the whole body spinning one corkscrew turn as it rockets up.
		const float flutter = std::sin(time * 23.0f) * 1.5f;
		const float turn = 360.0f * Smooth(std::clamp(time / 0.42f, 0.0f, 1.0f));
		Pose bullet = MakePose({ { ArmL, -6, 0, 3 }, { ArmR, -6, 0, -3 }, { ForearmL, 4, 0, 0 }, { ForearmR, 4, 0, 0 }, { ThighL, -2, 0, 1.5f },
			{ ThighR, -2, 0, -1.5f }, { ShinL, -3.0f + flutter, 0, 0 }, { ShinR, -4.0f - flutter, 0, 0 }, { FootL, -45, 0, 0 }, { FootR, -45, 0, 0 },
			{ Spine, 2, 0, 0 }, { Neck, -6, 0, 0 }, { Head, -14, 0, 0 } });
		bullet.Rotation[Pelvis] = Euler(0.0f, turn, 0.0f);
		// Nosing over at the top into the glide's shape, the arms starting to open.
		const float o = Smooth(std::clamp(over, 0.0f, 1.0f));
		return Lerp(bullet, GlidePose(0.55f, 0.0f), o * 0.9f);
	}

	Pose LeapPose(float progress)
	{
		// Launch, flight, and gathering for the blow as he arrives.
		const float gather = Smooth(std::clamp((progress - 0.55f) / 0.45f, 0.0f, 1.0f));
		const Pose flight = MakePose({ { Pelvis, -18, 0, 0 }, { Spine, -20, 0, 0 }, { Chest, -10, 0, 0 }, { Neck, 8, 0, 0 }, { Head, 22, 0, 0 },
			{ ArmL, -55, 0, -22 }, { ForearmL, 20, 0, 0 }, { ArmR, -48, 0, 24 }, { ForearmR, 26, 0, 0 }, { ThighL, 62, 0, -4 }, { ShinL, -96, 0, 0 },
			{ FootL, 20, 0, 0 }, { ThighR, -26, 0, 4 }, { ShinR, -42, 0, 0 }, { FootR, 30, 0, 0 } });
		const Pose gathered = MakePose({ { Pelvis, -8, 0, 0 }, { Spine, -10, 12, 0 }, { Chest, -4, 10, 0 }, { Head, 10, -10, 0 }, { ArmL, 40, 0, -20 },
			{ ForearmL, 90, 0, 0 }, { ArmR, 10, 0, 30 }, { ForearmR, 110, 0, 0 }, { ThighL, 40, 0, -6 }, { ShinL, -60, 0, 0 }, { ThighR, -10, 0, 6 },
			{ ShinR, -30, 0, 0 } });
		return Lerp(flight, gathered, gather);
	}

	Pose PerchPose(float time)
	{
		Pose pose = MakePose({ { ThighL, 118, 0, -14 }, { ShinL, -142, 0, 0 }, { FootL, 26, 0, 0 }, { ThighR, 118, 0, 14 }, { ShinR, -142, 0, 0 },
								 { FootR, 26, 0, 0 }, { Spine, -34, 0, 0 }, { Chest, -14, 0, 0 }, { Head, 38, 0, 0 }, { Neck, 10, 0, 0 },
								 { ArmL, 58, 0, 8 }, { ForearmL, 30, 0, 0 }, { ArmR, 58, 0, -8 }, { ForearmR, 30, 0, 0 } },
			{ 0.0f, -0.6f, 0.0f });
		pose.Rotation[Head] = pose.Rotation[Head] * Euler(0.0f, 10.0f * std::sin(time * 0.23f), 0.0f);
		pose.Rotation[Chest] = pose.Rotation[Chest] * Euler(1.2f * std::sin(time * 1.5f), 0.0f, 0.0f);
		return pose;
	}

	Pose DizzyPose(float time)
	{
		const float s = std::sin(time * 3.1f);
		const float c = std::cos(time * 2.3f);
		return MakePose({ { Spine, -12, 0, 8.0f * s }, { Chest, -6, 0, 6.0f * c }, { Head, -10.0f + 8.0f * c, 12.0f * s, 14.0f * s }, { ArmL, 12, 0, -10 },
							{ ArmR, 16, 0, 12 }, { ForearmL, 20, 0, 0 }, { ForearmR, 26, 0, 0 }, { ThighL, 10, 0, -6 }, { ShinL, -20, 0, 0 },
							{ ThighR, 4, 0, 6 }, { ShinR, -16, 0, 0 } },
			{ 0.04f * s, -0.06f, 0.03f * c });
	}

	Pose FrozenPose()
	{
		return With(Guard(), { { Head, 20, 0, 0 }, { ArmL, 100, 0, 30 }, { ArmR, 100, 0, -30 }, { ForearmL, 90, 0, 0 }, { ForearmR, 90, 0, 0 } });
	}

	Pose LyingPose()
	{
		return MakePose({ { Pelvis, 90, 0, 0 }, { ArmL, 20, 0, -40 }, { ArmR, 20, 0, 40 } }, { 0.0f, -0.82f, 0.0f });
	}

	void AnimateTail(Pose& pose, float time, float speed, float alert)
	{
		const float stream = std::clamp(speed / 10.0f, 0.0f, 1.0f);
		const float curl = 1.0f - stream;

		for (int i = 0; i < 4; ++i)
		{
			const float fi = float(i);
			const float sway = std::sin(time * (1.6f + 0.6f * stream) - fi * 0.7f) * (8.0f + 6.0f * fi) * (0.4f + 0.6f * curl);
			const float lift = -(10.0f + 18.0f * fi) * curl * 0.5f - 25.0f * alert * (fi == 0 ? 1.0f : 0.3f) + 10.0f * stream * (fi == 0 ? -1.0f : 0.2f);
			pose.Rotation[Tail1 + i] = pose.Rotation[Tail1 + i] * Euler(lift * 0.5f, sway, 0.0f);
		}

		const float twitchL = std::pow(std::max(0.0f, std::sin(time * 0.9f)), 30.0f);
		const float twitchR = std::pow(std::max(0.0f, std::sin(time * 0.7f + 2.0f)), 30.0f);
		pose.Rotation[EarL] = Euler(-6.0f * alert, -10.0f * twitchL, -14.0f * twitchL);
		pose.Rotation[EarR] = Euler(-6.0f * alert, 10.0f * twitchR, 14.0f * twitchR);
	}

	const char* MeshName(Look look)
	{
		switch (look)
		{
		case Look::Hero:
			return "ManCat.Hero";
		case Look::Thug:
			return "ManCat.Thug";
		case Look::BatThug:
			return "ManCat.BatThug";
		case Look::Ninja:
			return "ManCat.Ninja";
		default:
			return "ManCat.Thug";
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

	TextureImage BuildAtlas()
	{
		TextureImage image;
		image.Width = image.Height = AtlasTiles * TileSize;
		image.Rgba.resize(std::size_t(image.Width) * image.Height * 4);

		for (std::uint32_t y = 0; y < image.Height; ++y)
		{
			for (std::uint32_t x = 0; x < image.Width; ++x)
			{
				const int tile = int(y / TileSize) * AtlasTiles + int(x / TileSize);
				const TileLook look = Describe(tile, float(x % TileSize), float(y % TileSize));
				const std::size_t i = (std::size_t(y) * image.Width + x) * 4;
				image.Rgba[i + 0] = static_cast<std::uint8_t>(std::clamp(look.Color.r, 0.0f, 255.0f));
				image.Rgba[i + 1] = static_cast<std::uint8_t>(std::clamp(look.Color.g, 0.0f, 255.0f));
				image.Rgba[i + 2] = static_cast<std::uint8_t>(std::clamp(look.Color.b, 0.0f, 255.0f));
				image.Rgba[i + 3] = 255;
			}
		}

		return image;
	}

	TextureImage BuildAtlasSurface()
	{
		TextureImage image;
		image.Width = image.Height = AtlasTiles * TileSize;
		image.Rgba.resize(std::size_t(image.Width) * image.Height * 4);

		for (std::uint32_t y = 0; y < image.Height; ++y)
		{
			for (std::uint32_t x = 0; x < image.Width; ++x)
			{
				const int tile = int(y / TileSize) * AtlasTiles + int(x / TileSize);
				const TileLook look = Describe(tile, float(x % TileSize), float(y % TileSize));
				const std::size_t i = (std::size_t(y) * image.Width + x) * 4;
				image.Rgba[i + 0] = 255;
				image.Rgba[i + 1] = static_cast<std::uint8_t>(std::clamp(look.Roughness, 0.04f, 1.0f) * 255.0f);
				image.Rgba[i + 2] = static_cast<std::uint8_t>(std::clamp(look.Metal, 0.0f, 1.0f) * 255.0f);
				image.Rgba[i + 3] = 255;
			}
		}

		return image;
	}

	AtlasImages BuildAtlasImages()
	{
		AtlasImages out;
		const std::uint32_t size = AtlasTiles * TileSize;

		for (TextureImage* image : { &out.Color, &out.Surface, &out.Normal })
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

	TextureImage BuildFurTexture()
	{
		TextureImage image;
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
					const float stripe = 0.5f + 0.5f * std::sin(v * 40.0f + 2.5f * ValueNoise(float(sx) * 0.05f, v * 6.0f, 5));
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

} // namespace Game::ManCat
