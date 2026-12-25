#include "Tools/Bake/CastField.h"
#include "Tools/Bake/CastSculpt.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>
#include <utility>

// Every texel of a character is worked out where it lies on the body: how the solids slope there,
// what they are made of, what is painted on, how deep in a corner it is and how worn.
namespace SuperStrikers::Art
{

	namespace
	{

		glm::vec3 V(const std::array<float, 3>& v) { return { v[0], v[1], v[2] }; }

		// --- Texels -------------------------------------------------------------------------------

		// The pattern a material makes on itself.
		Surface Weave(const Sculpture& sculpture, const Spot& spot)
		{
			const Matter& m = sculpture.Matters[spot.Of];
			Surface s;
			s.Color = m.Color;
			s.Rough = m.Rough;
			s.Metal = m.Metal;
			s.Grime = m.Grime;
			s.Wear = m.Wear;
			const glm::vec3 q = spot.Own / std::max(m.Size, 0.01f);
			const float broad = Cloud(q * 9.0f, 3);
			// Two directions along the surface, whichever way it faces.
			const glm::vec3 n = glm::abs(spot.Normal);
			const glm::vec2 flat = n.x > n.y && n.x > n.z ? glm::vec2(q.z, q.y) : n.y > n.z ? glm::vec2(q.x, q.z) : glm::vec2(q.x, q.y);

			switch (m.Kind)
			{
			case Grain::Smooth:
				s.Color *= 0.94f + 0.12f * broad;
				break;
			case Grain::Knit:
			{
				const glm::vec2 w = flat * 150.0f;
				const float hole = std::max(std::cos(w.x + (static_cast<int>(std::floor(w.y / Pi)) & 1 ? Pi : 0.0f)), 0.0f) * std::abs(std::sin(w.y));
				s.High = -0.0005f * m.Deep * hole;
				s.Color *= (0.9f + 0.18f * broad) * (1.0f - 0.16f * hole);
				s.Rough = m.Rough + 0.1f * (broad - 0.5f);
				break;
			}
			case Grain::Rib:
			{
				const float around = std::atan2(spot.Own.x, spot.Own.z) * std::round(46.0f / std::max(m.Size, 0.1f));
				const float rib = std::abs(std::sin(around * 0.5f));
				s.High = 0.0016f * m.Deep * rib;
				s.Color *= 0.72f + 0.34f * rib;
				break;
			}
			case Grain::Leather:
			{
				const float a = Noise(q * 170.0f);
				const float b = Noise(q * 75.0f + 3.0f);
				const float crease = 1.0f - std::abs(2.0f * b - 1.0f);
				s.High = m.Deep * (0.0006f * a - 0.0009f * crease * crease * crease);
				s.Color = glm::mix(s.Color * (0.84f + 0.3f * broad), m.Other, 0.3f * SmoothStep(0.6f, 0.85f, broad));
				s.Rough = m.Rough + 0.22f * (broad - 0.5f) + 0.1f * crease;
				break;
			}
			case Grain::Skin:
			{
				const float pore = Noise(q * 190.0f);
				const float wrinkle = 1.0f - std::abs(2.0f * Noise(q * glm::vec3(38.0f, 70.0f, 38.0f)) - 1.0f);
				s.High = m.Deep * (0.0004f * pore - 0.0008f * wrinkle * wrinkle * wrinkle);
				s.Color = glm::mix(s.Color * (0.92f + 0.14f * pore), m.Other, 0.55f * SmoothStep(0.42f, 0.78f, broad));
				s.Rough = m.Rough + 0.12f * (pore - 0.5f);
				break;
			}
			case Grain::Fur:
			{
				const float sway = Noise(q * 13.0f) * 3.0f;
				const glm::vec3 strand(q.x * 210.0f + sway, q.y * 22.0f + 3.0f * Noise(q * 30.0f), q.z * 210.0f + sway);
				const float a = Noise(strand);
				const float b = Noise(strand * glm::vec3(0.36f, 0.5f, 0.36f) + 11.0f);
				const float tip = Saturate(a * 0.6f + b * 0.7f - 0.15f);
				s.High = 0.0042f * m.Deep * tip;
				s.Color = glm::mix(s.Color * (0.6f + 0.45f * a), m.Other, SmoothStep(0.45f, 0.95f, tip * (0.7f + 0.6f * broad)));
				s.Rough = m.Rough + 0.1f * (a - 0.5f);
				break;
			}
			case Grain::Scale:
			{
				glm::vec2 w(std::atan2(spot.Own.x, spot.Own.z) * 7.0f / m.Size, q.y * 52.0f);

				if (n.y > 0.75f)
				{
					w = flat * 52.0f;
				}

				const float row = std::floor(w.y);
				const glm::vec2 cell(glm::fract(w.x + (static_cast<int>(row) & 1 ? 0.5f : 0.0f)) - 0.5f, glm::fract(w.y));
				const float edge = glm::length(glm::vec2(cell.x * 1.5f, cell.y * 0.85f));
				const float dome = Saturate(1.0f - edge);
				s.High = 0.0026f * m.Deep * std::sqrt(dome);
				s.Color = glm::mix(m.Other, s.Color, SmoothStep(0.06f, 0.4f, dome)) * (0.8f + 0.35f * broad);
				break;
			}
			case Grain::Feather:
			{
				const glm::vec2 w(flat.x * 26.0f, flat.y * 17.0f);
				const float row = std::floor(w.y);
				const float x = glm::fract(w.x + (static_cast<int>(row) & 1 ? 0.5f : 0.0f)) - 0.5f;
				const float y = glm::fract(w.y);
				const float edge = Saturate(1.0f - glm::length(glm::vec2(x * 1.7f, y)));
				const float barb = Noise({ (x + y * 0.6f * (x > 0.0f ? 1.0f : -1.0f)) * 34.0f, row, y * 6.0f });
				s.High = m.Deep * (0.003f * std::sqrt(edge) + 0.0006f * barb - 0.001f * std::exp(-x * x * 900.0f));
				s.Color = glm::mix(s.Color * 0.55f, glm::mix(s.Color, m.Other, 0.5f * barb * broad), SmoothStep(0.02f, 0.3f, edge)) * (0.88f + 0.2f * barb);
				break;
			}
			case Grain::Brushed:
			{
				const float fine = Noise({ flat.x * 260.0f, flat.y * 9.0f, 1.0f });
				const float scratch = SmoothStep(0.8f, 0.9f, Noise({ flat.x * 33.0f + flat.y * 60.0f, flat.y * 7.0f - flat.x * 11.0f, 4.0f }));
				s.High = m.Deep * (0.00025f * fine - 0.0004f * scratch);
				s.Color = glm::mix(s.Color * (0.78f + 0.34f * broad), m.Other, 0.35f * scratch + 0.4f * SmoothStep(0.62f, 0.8f, broad));
				s.Rough = m.Rough + 0.14f * (fine - 0.5f) + 0.28f * SmoothStep(0.5f, 0.85f, broad);
				break;
			}
			case Grain::Rust:
			{
				const float eaten = SmoothStep(0.44f, 0.6f, Cloud(q * 13.0f, 4));
				const float grit = Noise(q * 150.0f);
				s.Color = glm::mix(s.Color * (0.85f + 0.25f * broad), m.Other * (0.62f + 0.6f * grit), eaten);
				s.Metal = m.Metal * (1.0f - 0.85f * eaten);
				s.Rough = glm::mix(m.Rough, 0.95f, eaten);
				s.High = m.Deep * (0.0009f * grit * eaten - 0.0004f * eaten);
				break;
			}
			case Grain::Rock:
			{
				const float lumps = Cloud(q * 34.0f, 3);
				const float crack = 1.0f - std::abs(2.0f * Cloud(q * 11.0f + 5.0f, 2) - 1.0f);
				s.High = m.Deep * (0.006f * lumps - 0.004f * SmoothStep(0.9f, 1.0f, crack));
				s.Color = glm::mix(s.Color, m.Other, SmoothStep(0.35f, 0.75f, lumps)) * (0.75f + 0.4f * Noise(q * 90.0f)) * (1.0f - 0.5f * SmoothStep(0.92f, 1.0f, crack));
				break;
			}
			case Grain::Bone:
			{
				const float grain = Noise(q * glm::vec3(75.0f, 14.0f, 75.0f));
				const float pit = SmoothStep(0.72f, 0.85f, Noise(q * 120.0f));
				s.High = m.Deep * (0.0008f * grain - 0.0009f * pit);
				s.Color = glm::mix(s.Color * (0.88f + 0.16f * grain), m.Other, 0.6f * SmoothStep(0.45f, 0.8f, broad) + 0.3f * pit);
				break;
			}
			case Grain::Slime:
			{
				const float wart = SmoothStep(0.6f, 0.85f, Noise(q * 42.0f));
				s.High = m.Deep * (0.003f * wart + 0.0006f * Noise(q * 160.0f));
				s.Color = glm::mix(s.Color * (0.8f + 0.35f * broad), m.Other, 0.75f * SmoothStep(0.5f, 0.75f, Cloud(q * 17.0f + 4.0f, 2)) + 0.2f * wart);
				s.Rough = m.Rough + 0.25f * (broad - 0.4f);
				break;
			}
			case Grain::Wood:
			{
				const float ring = Noise({ q.x * 60.0f, q.y * 4.0f, q.z * 60.0f });
				s.High = 0.0012f * m.Deep * ring;
				s.Color = glm::mix(s.Color, m.Other, ring) * (0.85f + 0.25f * broad);
				break;
			}
			case Grain::Moss:
			{
				const float a = Cloud(q * 60.0f, 3);
				s.High = 0.009f * m.Deep * a;
				s.Color = glm::mix(s.Color * 0.55f, m.Other, SmoothStep(0.3f, 0.75f, a)) * (0.8f + 0.4f * broad);
				break;
			}
			case Grain::Wool:
			{
				const glm::vec2 w = flat * glm::vec2(75.0f, 52.0f);
				const float side = glm::fract(w.x) - 0.5f;
				const float loop = std::abs(std::sin((w.y + std::abs(side) * 1.3f) * Pi));
				s.High = 0.0028f * m.Deep * loop * (1.0f - std::abs(side) * 1.3f);
				s.Color *= (0.6f + 0.45f * loop) * (0.9f + 0.2f * broad);
				break;
			}
			case Grain::Canvas:
			{
				const glm::vec2 w = flat * 230.0f;
				const float thread = 0.5f * std::abs(std::sin(w.x)) + 0.5f * std::abs(std::sin(w.y));
				s.High = 0.0005f * m.Deep * thread;
				s.Color = glm::mix(s.Color * (0.82f + 0.2f * thread), m.Other, 0.5f * SmoothStep(0.5f, 0.8f, broad));
				break;
			}
			case Grain::Eye:
			{
				const EyeLook& eye = sculpture.Eyes;
				const glm::vec3 way = glm::normalize(spot.Own);
				const float off = std::acos(std::clamp(-way.z, -1.0f, 1.0f));
				const float turn = std::atan2(way.y, way.x);
				s.Rough = 0.12f;
				s.Grime = 0.0f;
				s.Color = eye.White * (1.0f - 0.25f * SmoothStep(0.8f, 1.5f, off));
				const float iris = SmoothStep(eye.IrisSize + 0.03f, eye.IrisSize - 0.03f, off);
				const float ray = Noise({ std::cos(turn) * 9.0f, std::sin(turn) * 9.0f, off * 3.0f });
				glm::vec3 color = eye.Iris * (0.55f + 0.75f * ray) * (1.0f - 0.65f * SmoothStep(eye.IrisSize - 0.13f, eye.IrisSize, off));
				color = glm::mix(color, eye.Iris * 1.35f, 0.5f * SmoothStep(0.1f, -0.5f, way.y / std::max(std::sin(off), 0.05f)));
				glm::vec2 hole(way.x, way.y);
				hole = eye.Shape == 1 ? hole * glm::vec2(3.4f, 0.85f) : eye.Shape == 2 ? hole * glm::vec2(0.8f, 2.6f) : hole;
				const float dark = eye.Shape == 3 ? 0.0f : SmoothStep(eye.PupilSize + 0.03f, eye.PupilSize - 0.03f, glm::length(hole));
				s.Color = glm::mix(s.Color, color, eye.Shape == 3 ? 1.0f : iris);
				s.Glow = eye.Iris * eye.Glow * (eye.Shape == 3 ? 1.0f : iris) * (1.0f - dark);
				s.Color = glm::mix(s.Color, glm::vec3(0.015f), dark);
				// The light in them, whatever the lamps do.
				const float glint = SmoothStep(0.15f, 0.1f, glm::length(glm::vec2(way.x + 0.2f, way.y - 0.24f))) + 0.5f * SmoothStep(0.08f, 0.04f, glm::length(glm::vec2(way.x - 0.17f, way.y + 0.2f)));
				s.Color = glm::mix(s.Color, glm::vec3(1.0f), Saturate(glint));
				break;
			}
			}

			if (m.Glow > 0.0f)
			{
				s.Glow = s.Color * m.Glow;
			}

			return s;
		}

		Surface Blend(const Surface& a, const Surface& b, float t)
		{
			Surface out;
			out.Color = glm::mix(a.Color, b.Color, t);
			out.Rough = glm::mix(a.Rough, b.Rough, t);
			out.Metal = glm::mix(a.Metal, b.Metal, t);
			out.Glow = glm::mix(a.Glow, b.Glow, t);
			out.High = glm::mix(a.High, b.High, t);
			out.Grime = glm::mix(a.Grime, b.Grime, t);
			out.Wear = glm::mix(a.Wear, b.Wear, t);
			return out;
		}

		std::uint8_t Byte(float v) { return static_cast<std::uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); }

		struct Texel
		{
			glm::vec3 Bump{ 0.0f, 0.0f, 1.0f };
			float High = 0.0f;
			bool Here = false;
		};

		// Everything nobody painted takes the nearest colour there is, so no mip level brings in black.
		void Spread(Picture& picture, const std::vector<std::int32_t>& nearest)
		{
			for (std::size_t i = 0; i < nearest.size(); ++i)
			{
				if (const auto from = static_cast<std::size_t>(nearest[i]); from != i)
				{
					std::copy_n(picture.Rgba.begin() + static_cast<std::ptrdiff_t>(from * 4), 4, picture.Rgba.begin() + static_cast<std::ptrdiff_t>(i * 4));
				}
			}
		}

		struct Oven
		{
			const Sculpture& Model;
			const Skinned& Skin;
			std::vector<Field> Fields;

			Oven(const Sculpture& model, const Skinned& skin) : Model(model), Skin(skin)
			{
				Fields.reserve(model.Groups.size());

				for (const Group& group : model.Groups)
				{
					Fields.emplace_back(group, 0.1f);
				}
			}

			// Every texel of rows `first` to `end` a triangle covers, once: call(index, triangle's first
			// corner, weights of its corners).
			template <typename Call> void Each(int first, int end, const Call& call) const
			{
				const auto& mesh = Skin.Data.Mesh;
				const int size = Skin.Size;
				std::vector<bool> done(static_cast<std::size_t>(size * (end - first)), false);

				for (std::size_t t = 0; t + 2 < mesh.Indices.size(); t += 3)
				{
					std::array<glm::vec2, 3> uv{};

					for (std::size_t k = 0; k < 3; ++k)
					{
						const auto& c = mesh.Vertices[mesh.Indices[t + k]].TexCoord0;
						uv[k] = glm::vec2(c[0], c[1]) * static_cast<float>(size) - glm::vec2(0.5f);
					}

					const float area = (uv[1].x - uv[0].x) * (uv[2].y - uv[0].y) - (uv[2].x - uv[0].x) * (uv[1].y - uv[0].y);

					if (std::abs(area) < 1.0e-6f)
					{
						continue;
					}

					const glm::vec2 low = glm::min(uv[0], glm::min(uv[1], uv[2]));
					const glm::vec2 high = glm::max(uv[0], glm::max(uv[1], uv[2]));
					// A hair over the edge, so that no texel on a seam is missed.
					const float over = -0.75f * std::max(glm::length(uv[1] - uv[0]), glm::length(uv[2] - uv[0])) / std::abs(area);

					for (int y = std::max(static_cast<int>(low.y), first); y <= std::min(static_cast<int>(high.y) + 1, end - 1); ++y)
					{
						for (int x = std::max(static_cast<int>(low.x), 0); x <= std::min(static_cast<int>(high.x) + 1, size - 1); ++x)
						{
							const std::size_t i = static_cast<std::size_t>(y * size + x);

							if (done[i - static_cast<std::size_t>(first * size)])
							{
								continue;
							}

							const glm::vec2 p(x, y);
							const float b = ((p.x - uv[0].x) * (uv[2].y - uv[0].y) - (uv[2].x - uv[0].x) * (p.y - uv[0].y)) / area;
							const float c = ((uv[1].x - uv[0].x) * (p.y - uv[0].y) - (p.x - uv[0].x) * (uv[1].y - uv[0].y)) / area;
							const float a = 1.0f - b - c;

							if (a < over || b < over || c < over)
							{
								continue;
							}

							done[i - static_cast<std::size_t>(first * size)] = true;
							call(i, t, glm::vec3(a, b, c));
						}
					}
				}
			}

			glm::vec3 At(std::size_t t, const glm::vec3& w) const
			{
				const auto& mesh = Skin.Data.Mesh;
				return V(mesh.Vertices[mesh.Indices[t]].Position) * w.x + V(mesh.Vertices[mesh.Indices[t + 1]].Position) * w.y + V(mesh.Vertices[mesh.Indices[t + 2]].Position) * w.z;
			}

			// Where a texel is and what of; `flat`: the mesh's own normal there.
			Spot Find(const Field& field, int group, const glm::vec3& p, const glm::vec3& normal, int& top) const
			{
				const auto near = field.Near(p);
				Spot spot;
				spot.At = p;
				spot.Normal = normal;
				spot.Group = group;
				field.Distance(p, near, &top);

				if (top >= 0)
				{
					const Solid& solid = field.Of.Solids[static_cast<std::size_t>(top)];
					SolidDistance(solid, p, &spot.Own);
					spot.Joint = solid.Bone;
					spot.Left = solid.Flip;
					spot.Of = solid.Of;
					spot.On = glm::vec3(Model.Bones.Unsculpt[solid.Bone] * glm::vec4(p, 1.0f));

					if (solid.Flip)
					{
						spot.On.x = -spot.On.x;
					}
				}

				return spot;
			}

			// Before the kit goes on.
			Surface Look(const Field& field, const Spot& where, int top) const
			{
				Surface surface = Weave(Model, where);

				// Paint and raised patches, in the order they were laid on.
				for (const std::uint16_t i : field.Near(where.At))
				{
					const Solid& solid = field.Of.Solids[i];

					if ((solid.How != Solid::Op::Paint && solid.How != Solid::Op::Raise) || static_cast<int>(i) < top)
					{
						continue;
					}

					if (glm::any(glm::lessThan(where.At, solid.Min - glm::vec3(0.01f))) || glm::any(glm::greaterThan(where.At, solid.Max + glm::vec3(0.01f))))
					{
						continue;
					}

					Spot spot = where;
					const float d = SolidDistance(solid, where.At, &spot.Own);
					const float cover = SmoothStep(0.5f, -0.5f, d / std::max(solid.How == Solid::Op::Raise ? solid.Soft * 0.7f : solid.Soft, 0.0015f));

					if (cover > 0.0f)
					{
						spot.Of = solid.Of;
						surface = Blend(surface, Weave(Model, spot), cover);
					}
				}

				return surface;
			}
		};

		// How deep in a corner (0..1 open) and how sharp an edge (metres) this is.
		glm::vec2 Shade(const Oven& oven, int group, const glm::vec3& p, const glm::vec3& n)
		{
			float shut = 0.0f;
			constexpr std::array<float, 3> Steps{ 0.012f, 0.032f, 0.075f };
			constexpr std::array<float, 3> Weights{ 0.5f, 0.42f, 0.4f };

			for (std::size_t k = 0; k < Steps.size(); ++k)
			{
				const glm::vec3 q = p + n * Steps[k];
				float d = 1.0f;

				for (std::size_t g = 0; g < oven.Fields.size(); ++g)
				{
					if (static_cast<int>(g) == group || oven.Fields[g].Outside(q) < Steps[k])
					{
						d = std::min(d, oven.Fields[g].Distance(q));
					}
				}

				shut += Weights[k] * std::clamp((Steps[k] - d) / Steps[k], 0.0f, 1.0f);
			}

			const float inside = oven.Fields[static_cast<std::size_t>(group)].Distance(p - n * 0.009f) + 0.009f;
			return { std::clamp(1.0f - shut * 0.85f, 0.0f, 1.0f), std::max(inside, 0.0f) };
		}

		void Finish(Surface& s, const glm::vec2& shade, const glm::vec3& p)
		{
			const float blotch = Cloud(p * 21.0f, 3);
			const float dirt = Saturate((1.0f - shade.x) * 1.15f + (blotch - 0.62f) * 0.9f) * s.Grime;
			s.Color = glm::mix(s.Color, s.Color * glm::vec3(0.32f, 0.27f, 0.22f), dirt);
			s.Rough = glm::mix(s.Rough, 0.92f, dirt * 0.7f);
			const float bare = SmoothStep(0.0012f, 0.0042f, shade.y) * SmoothStep(0.25f, 0.6f, blotch) * s.Wear;

			if (bare > 0.0f)
			{
				const float light = glm::dot(s.Color, glm::vec3(0.3f, 0.6f, 0.1f));
				s.Color = glm::mix(s.Color, glm::mix(s.Color, glm::vec3(light), 0.45f) * 1.25f + glm::vec3(0.12f), bare);
				s.Rough = glm::mix(s.Rough, std::max(s.Rough * 0.6f, 0.22f), bare);
			}

			// What little light is left in a corner, in the colour as well: the small sizes need it.
			s.Color *= 0.52f + 0.48f * shade.x;
		}

		std::vector<std::int32_t> Nearest(const std::vector<Texel>& texels, int size)
		{
			std::vector<std::int32_t> from(texels.size(), -1);
			std::vector<std::int32_t> queue;
			queue.reserve(texels.size());

			for (std::size_t i = 0; i < texels.size(); ++i)
			{
				if (texels[i].Here)
				{
					from[i] = static_cast<std::int32_t>(i);
					queue.push_back(static_cast<std::int32_t>(i));
				}
			}

			for (std::size_t at = 0; at < queue.size(); ++at)
			{
				const int i = queue[at];
				const int x = i % size;
				const int y = i / size;

				for (const auto& [nx, ny] : { std::pair{ x - 1, y }, { x + 1, y }, { x, y - 1 }, { x, y + 1 } })
				{
					if (nx >= 0 && ny >= 0 && nx < size && ny < size)
					{
						if (auto& there = from[static_cast<std::size_t>(ny * size + nx)]; there < 0)
						{
							there = from[static_cast<std::size_t>(i)];
							queue.push_back(ny * size + nx);
						}
					}
				}
			}

			for (std::size_t i = 0; i < from.size(); ++i)
			{
				from[i] = from[i] < 0 ? static_cast<std::int32_t>(i) : from[i];
			}

			return from;
		}

		Picture Blank(int size)
		{
			Picture picture;
			picture.Size = size;
			picture.Rgba.assign(static_cast<std::size_t>(size * size * 4), 255);
			return picture;
		}

		void Put(Picture& picture, std::size_t i, const glm::vec3& c)
		{
			picture.Rgba[i * 4] = Byte(c.x);
			picture.Rgba[i * 4 + 1] = Byte(c.y);
			picture.Rgba[i * 4 + 2] = Byte(c.z);
		}

		Baked Cook(const Sculpture& sculpture, const Skinned& skin, const std::vector<int>& shirts, bool colorsOnly, const Share& share)
		{
			const Oven oven(sculpture, skin);
			const int size = skin.Size;
			const auto& mesh = skin.Data.Mesh;
			std::vector<Texel> texels(static_cast<std::size_t>(size * size));
			Baked out;

			for (std::size_t k = 0; k < std::max<std::size_t>(shirts.size(), 1); ++k)
			{
				out.Color.push_back(Blank(size));
			}

			if (!colorsOnly)
			{
				out.Surface = Blank(size);
				out.Normal = Blank(size);

				if (sculpture.Glows)
				{
					out.Glow = Blank(size);
				}
			}

			const auto cook = [&](std::size_t i, std::size_t t, const glm::vec3& w)
			{
				const std::uint32_t corner = mesh.Indices[t];
				const int group = skin.Group[corner];
				const Field& field = oven.Fields[static_cast<std::size_t>(group)];
				glm::vec3 p = oven.At(t, w);
				glm::vec3 flat(0.0f);
				glm::vec3 tangent(0.0f);

				for (std::size_t k = 0; k < 3; ++k)
				{
					const auto& v = mesh.Vertices[mesh.Indices[t + k]];
					flat += V(v.Normal) * w[static_cast<int>(k)];
					tangent += glm::vec3(v.Tangent[0], v.Tangent[1], v.Tangent[2]) * w[static_cast<int>(k)];
				}

				flat = glm::normalize(flat);
				// Onto the solids themselves, and how they slope there.
				const auto near = field.Near(p);
				p -= flat * std::clamp(field.Distance(p, near), -0.012f, 0.012f);
				constexpr float E = 0.0016f;
				const glm::vec3 a(1, -1, -1), b(-1, -1, 1), c(-1, 1, -1), d(1, 1, 1);
				glm::vec3 slope = a * field.Distance(p + a * E, near) + b * field.Distance(p + b * E, near) + c * field.Distance(p + c * E, near) + d * field.Distance(p + d * E, near);
				slope = glm::length(slope) > 1.0e-7f ? glm::normalize(slope) : flat;
				Texel& texel = texels[i];
				texel.Here = true;
				int top = -1;
				const Spot spot = oven.Find(field, group, p, slope, top);
				const glm::vec2 shade = Shade(oven, group, p, slope);

				const Surface bare = oven.Look(field, spot, top);
				Surface before;

				for (std::size_t k = 0; k < out.Color.size(); ++k)
				{
					Surface s = bare;

					if (sculpture.Paint)
					{
						sculpture.Paint(spot, s, k < shirts.size() ? shirts[k] : 0);
					}

					// Nearly all of a shirt is the same whatever the number.
					if (k > 0 && s.Color == before.Color && s.Grime == before.Grime && s.Wear == before.Wear)
					{
						std::copy_n(&out.Color[k - 1].Rgba[i * 4], 4, &out.Color[k].Rgba[i * 4]);
						continue;
					}

					before = s;
					const float high = s.High;
					const glm::vec3 glow = s.Glow;
					Finish(s, shade, p);
					Put(out.Color[k], i, s.Color);

					if (k == 0 && !colorsOnly)
					{
						texel.High = high;
						Put(out.Surface, i, { shade.x, s.Rough, s.Metal });

						if (sculpture.Glows)
						{
							Put(out.Glow, i, glow);
						}
					}
				}

				if (!colorsOnly)
				{
					tangent -= flat * glm::dot(tangent, flat);
					tangent = glm::length(tangent) > 1.0e-5f ? glm::normalize(tangent) : glm::vec3(1, 0, 0);
					const glm::vec3 side = glm::cross(flat, tangent) * mesh.Vertices[corner].Tangent[3];
					texel.Bump = { glm::dot(slope, tangent), glm::dot(slope, side), std::max(glm::dot(slope, flat), 0.2f) };
				}
			};
			constexpr int Strip = 64;
			const int strips = (size + Strip - 1) / Strip;
			const auto bake = [&](int k) { oven.Each(k * Strip, std::min((k + 1) * Strip, size), cook); };

			if (share)
			{
				share(strips, bake);
			}
			else
			{
				for (int k = 0; k < strips; ++k)
				{
					bake(k);
				}
			}

			const std::vector<std::int32_t> nearest = Nearest(texels, size);

			if (!colorsOnly)
			{
				// The grain's own bumps, from texel to texel. Metres of a texel, from the first triangle.
				float metres = 0.002f;

				if (mesh.Indices.size() >= 3)
				{
					float world = 0.0f;
					float image = 0.0f;

					for (std::size_t t = 0; t + 2 < mesh.Indices.size(); t += 51)
					{
						const auto& a = mesh.Vertices[mesh.Indices[t]];
						const auto& b = mesh.Vertices[mesh.Indices[t + 1]];
						world += glm::length(V(b.Position) - V(a.Position));
						image += glm::length(glm::vec2(b.TexCoord0[0] - a.TexCoord0[0], b.TexCoord0[1] - a.TexCoord0[1])) * static_cast<float>(size);
					}

					metres = image > 0.0f ? world / image : metres;
				}

				for (int y = 0; y < size; ++y)
				{
					for (int x = 0; x < size; ++x)
					{
						const std::size_t i = static_cast<std::size_t>(y * size + x);
						const Texel& texel = texels[i];

						if (!texel.Here)
						{
							continue;
						}

						const auto high = [&](int nx, int ny)
						{
							const Texel& there = texels[static_cast<std::size_t>(std::clamp(ny, 0, size - 1) * size + std::clamp(nx, 0, size - 1))];
							return there.Here ? there.High : texel.High;
						};
						const float u = (high(x + 1, y) - high(x - 1, y)) / (2.0f * metres);
						const float v = (high(x, y + 1) - high(x, y - 1)) / (2.0f * metres);
						const glm::vec3 n = glm::normalize(texel.Bump + glm::vec3(-std::clamp(u, -1.2f, 1.2f), std::clamp(v, -1.2f, 1.2f), 0.0f));
						Put(out.Normal, i, n * 0.5f + glm::vec3(0.5f));
					}
				}

				Spread(out.Surface, nearest);
				Spread(out.Normal, nearest);

				if (sculpture.Glows)
				{
					Spread(out.Glow, nearest);
				}
			}

			for (Picture& picture : out.Color)
			{
				Spread(picture, nearest);
			}

			return out;
		}

	} // namespace

	Baked Bake(const Sculpture& sculpture, const Skinned& skin, const std::vector<int>& shirts, const Share& share) { return Cook(sculpture, skin, shirts, false, share); }

	std::vector<Picture> BakeColors(const Sculpture& sculpture, const Skinned& skin, const std::vector<int>& shirts, const Share& share) { return Cook(sculpture, skin, shirts, true, share).Color; }

	std::vector<bool> FindNumbers(const Sculpture& sculpture, const Skinned& skin, const std::vector<int>& shirts)
	{
		const Oven oven(sculpture, skin);
		const auto& mesh = skin.Data.Mesh;
		std::vector<bool> found(mesh.Indices.size() / 3, false);
		constexpr int Steps = 9; // Along an edge: closer together than a number is thick.

		const auto differs = [&](std::size_t t, const glm::vec3& w)
		{
			const int group = skin.Group[mesh.Indices[t]];
			const Field& field = oven.Fields[static_cast<std::size_t>(group)];
			const glm::vec3 p = oven.At(t, w);
			const glm::vec3 normal = glm::normalize(V(mesh.Vertices[mesh.Indices[t]].Normal) * w.x + V(mesh.Vertices[mesh.Indices[t + 1]].Normal) * w.y + V(mesh.Vertices[mesh.Indices[t + 2]].Normal) * w.z);
			int top = -1;
			const Spot spot = oven.Find(field, group, p, normal, top);
			Surface bare;
			sculpture.Paint(spot, bare, 0);
			return std::ranges::any_of(shirts,
				[&](int shirt)
				{
					Surface worn;
					sculpture.Paint(spot, worn, shirt);
					return worn.Color != bare.Color;
				});
		};

		for (std::size_t f = 0; sculpture.Paint && f < found.size(); ++f)
		{
			for (int i = 0; i <= Steps && !found[f]; ++i)
			{
				for (int k = 0; k <= Steps - i && !found[f]; ++k)
				{
					const glm::vec2 at = glm::vec2(i, k) / static_cast<float>(Steps);
					found[f] = differs(f * 3, { at.x, at.y, 1.0f - at.x - at.y });
				}
			}
		}

		return found;
	}

	// --- Letters ----------------------------------------------------------------------------------

	namespace
	{

		// Strokes over a grid three wide and five high, from its foot up; a bar lifts the pen.
		std::string_view Strokes(char c)
		{
			switch (c)
			{
			case '0':
			case 'O':
				return "00 20 24 04 00";
			case '1':
				return "03 14 10|00 20";
			case '2':
				return "04 24 22 02 00 20";
			case '3':
				return "04 24 20 00|02 22";
			case '4':
				return "04 02 22|24 20";
			case '5':
			case 'S':
				return "24 04 02 22 20 00";
			case '6':
				return "24 04 00 20 22 02";
			case '7':
				return "04 24 10";
			case '8':
				return "00 20 24 04 00|02 22";
			case '9':
				return "00 20 24 04 02 22";
			case 'A':
				return "00 03 14 23 20|02 22";
			case 'B':
				return "00 04 14 23 12 02|12 21 10 00";
			case 'C':
				return "24 04 00 20";
			case 'D':
				return "00 04 14 23 21 10 00";
			case 'E':
				return "24 04 00 20|02 12";
			case 'F':
				return "24 04 00|02 12";
			case 'G':
				return "24 04 00 20 22 12";
			case 'H':
				return "00 04|20 24|02 22";
			case 'I':
				return "10 14";
			case 'K':
				return "00 04|24 02 20";
			case 'L':
				return "04 00 20";
			case 'M':
				return "00 04 12 24 20";
			case 'N':
				return "00 04 20 24";
			case 'P':
				return "00 04 24 22 02";
			case 'R':
				return "00 04 24 22 02|12 20";
			case 'T':
				return "04 24|14 10";
			case 'U':
				return "04 00 20 24";
			case 'V':
				return "04 10 24";
			case 'X':
				return "00 24|04 20";
			case 'Y':
				return "04 12 24|12 10";
			default:
				return "";
			}
		}

	} // namespace

	float Glyph(char c, const glm::vec2& p)
	{
		const std::string_view text = Strokes(c);
		float best = 1.0f;
		glm::vec2 from(0.0f);
		bool down = false;

		for (std::size_t i = 0; i + 1 < text.size(); i += 3)
		{
			const glm::vec2 to(static_cast<float>(text[i] - '0') * 0.27f - 0.27f, static_cast<float>(text[i + 1] - '0') * 0.215f - 0.43f);

			if (down)
			{
				const glm::vec2 d = to - from;
				const float t = Saturate(glm::dot(p - from, d) / std::max(glm::dot(d, d), 1.0e-6f));
				// Square ends, as on a shirt.
				const glm::vec2 off = glm::abs(p - from - d * t);
				best = std::min(best, glm::mix(glm::length(off), std::max(off.x, off.y), 0.6f));
			}

			from = to;
			down = i + 2 >= text.size() || text[i + 2] != '|';
		}

		return best - 0.085f;
	}

	float Word(const char* text, const glm::vec2& p, float pitch)
	{
		const std::string_view word(text);
		const float middle = (static_cast<float>(word.size()) - 1.0f) * 0.5f;
		float best = 1.0f;

		for (std::size_t i = 0; i < word.size(); ++i)
		{
			best = std::min(best, Glyph(word[i], { p.x - (static_cast<float>(i) - middle) * pitch, p.y }));
		}

		return best;
	}

} // namespace SuperStrikers::Art
