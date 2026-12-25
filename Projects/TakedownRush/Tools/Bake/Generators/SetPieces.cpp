#include "Racing/CourseFile.h"
#include "Tools/Bake/Generators/SceneryProps.h"
#include "Tools/Bake/Generators/SetPieceModels.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <map>

// The show every course has at its big jump: a sea monster, a train, a dragon. All of it is timed
// to the player (SceneryMover::Cue): time 0 is the moment their car leaves the lip.
//
// Stage coordinates: the middle of the gap at the road's height, +X to the road's right, +Y up,
// +Z on along the road. The cars cross it 2 to 5 m up, about a third of a second in.
namespace TakedownRush
{

	namespace
	{
		const glm::vec3 Up(0, 1, 0);

		glm::mat3 About(const glm::vec3& axis, float angle)
		{
			return glm::mat3(glm::rotate(glm::mat4(1.0f), angle, axis));
		}

		void Beam(FlatMesh& m, const glm::vec3& a, const glm::vec3& b, float radius, int swatch, int sides = 6)
		{
			const glm::vec3 d = b - a;
			const float length = glm::length(d);

			if (length > 1e-3f)
			{
				m.Cylinder((a + b) * 0.5f, d / length, radius, length * 0.5f, sides, swatch, swatch);
			}
		}

		// A ball with lumps.
		FlatMesh Lump(float radius, float rough, int swatch, int seed)
		{
			FlatMesh m;
			std::vector<std::vector<glm::vec3>> rings;

			for (int k = 0; k <= 7; ++k)
			{
				const float up = glm::pi<float>() * static_cast<float>(k) / 7.0f;
				std::vector<glm::vec3> ring;

				for (int i = 0; i < 10; ++i)
				{
					const float a = glm::two_pi<float>() * static_cast<float>(i) / 10.0f;
					const float r = radius * (1.0f + rough * std::sin(a * 3.0f + static_cast<float>(seed * 7 + k * 2)) * std::sin(up * 2.0f + static_cast<float>(seed)));
					const float flat = std::max(std::sin(up), 0.02f);
					ring.push_back({ std::cos(a) * flat * r, -std::cos(up) * r, std::sin(a) * flat * r });
				}

				rings.push_back(std::move(ring));
			}

			m.Loft(rings, swatch, true, true);
			return m;
		}

		struct Show
		{
			const Track& Road;
			const TrackStunt& At;
			int Index;
			PropSink& S;
			float Half; // Half the road's width.

			glm::vec3 Point(float x, float y, float z) const { return At.Centre + At.Right * x + Up * y + At.Forward * z; }

			glm::vec3 Point(const glm::vec3& p) const { return Point(p.x, p.y, p.z); }

			float Yaw() const { return std::atan2(-At.Forward.x, -At.Forward.z); }

			// Water (or the bottom) under the gap, in stage height.
			float Floor() const
			{
				const float water = S.WaterLevel ? S.WaterLevel(At.Centre.x, At.Centre.z) : -1e9f;
				return (water > -1e8f ? water : S.Ground(At.Centre.x, At.Centre.z)) - At.Centre.y;
			}

			// Something that goes along `path` (0..1 in, stage out) from `begin` for `seconds`.
			template <typename Path> SceneryMover Cued(const char* name, float begin, float seconds, Path&& path) const
			{
				SceneryMover m;
				m.Name = name;
				m.Cue = Index;
				m.Begin = begin;
				const int steps = std::max(8, static_cast<int>(seconds * 16.0f));
				m.Step = seconds / static_cast<float>(steps);

				for (int k = 0; k <= steps; ++k)
				{
					m.Path.push_back(Point(path(static_cast<float>(k) / static_cast<float>(steps))));
				}

				return m;
			}

			// Thrown from a to b, `high` above the straight line between them half way.
			SceneryMover Leap(const char* name, float begin, float seconds, const glm::vec3& a, const glm::vec3& b, float high) const
			{
				return Cued(name, begin, seconds, [=](float t) { return glm::mix(a, b, t) + Up * (4.0f * high * t * (1.0f - t)); });
			}

			void Burst(float at, SceneryBurst::What kind, const glm::vec3& where, const glm::vec3& speed, float size, const glm::vec3& color = glm::vec3(1.0f)) const
			{
				if (S.Burst)
				{
					S.Burst({ Index, at, kind, Point(where), At.Right * speed.x + Up * speed.y + At.Forward * speed.z, size, color });
				}
			}

			// --- The road's ends -----------------------------------------------------------------

			// Reflectors up the ramp, and both ends of the road finished: a steel nose and hazard
			// boards over a proper end beam, girders and a pier under it, blocks where the barriers
			// stop. `Broken`: it was not meant to end here.
			void Ends(bool broken) const
			{
				for (int k = 0; k < 14; ++k)
				{
					const TrackFrame on = Road.Sample(0, At.Lip - 2.0f - 6.0f * static_cast<float>(k));

					for (const float side : { -1.0f, 1.0f })
					{
						const glm::vec3 p = on.Position + on.Right * side * (on.HalfWidth + 0.55f) + Up * 1.02f;
						S.Flat(p).Box(p, { 0.05f, 0.1f, 0.12f }, glm::mat3(on.Right, on.Up, -on.Forward), EnvArrow);
					}
				}

				constexpr float Step = 2.0f; // Of the road's samples: it is drawn to the first one that is gone.

				for (const float way : { 1.0f, -1.0f })
				{
					const float length = Road.GetLength();
					const TrackFrame f = Road.Sample(0, std::fmod(At.Lip + (way > 0.0f ? Step : At.Gap), length));
					const glm::vec3 out = f.Forward * way; // Over the gap.
					const glm::mat3 r(f.Right, f.Up, -f.Forward);
					const auto at = [&](float x, float y, float z) { return f.Position + f.Right * x + f.Up * y + out * z; };
					const float w = f.HalfWidth + 2.15f;
					FlatMesh& m = S.Flat(f.Position);

					// The end beam, a ledge under it, and the steel that takes the wheels.
					m.Box(at(0, -1.0f, -1.0f), { w, 0.72f, 1.04f }, r, EnvConcrete);
					m.Box(at(0, -1.86f, -1.35f), { w - 0.5f, 0.16f, 1.0f }, r, EnvConcreteDark);
					m.Box(at(0, -0.14f, 0.02f), { f.HalfWidth, 0.13f, 0.09f }, r, EnvMetal);

					// Hazard stripes right across.
					const int stripes = static_cast<int>(f.HalfWidth * 2.0f / 0.8f);
					const float wide = f.HalfWidth * 2.0f / static_cast<float>(stripes);
					m.Box(at(0, -0.72f, 0.07f), { f.HalfWidth, 0.36f, 0.05f }, r, EnvBlackPaint);

					for (int k = 0; k < stripes; k += 2)
					{
						const float x = -f.HalfWidth + wide * static_cast<float>(k);
						const float lean = k + 2 >= stripes ? 0.0f : 0.4f;
						m.Quad(at(x, -1.05f, 0.15f), at(x + wide, -1.05f, 0.15f), at(x + wide + lean, -0.39f, 0.15f), at(x + lean, -0.39f, 0.15f), EnvChevronYellow, &out);
					}

					// Girders under the deck, and bolts of light at the corners.
					for (int k = 0; k < 6; ++k)
					{
						const float x = glm::mix(-w + 1.3f, w - 1.3f, static_cast<float>(k) / 5.0f);
						m.Box(at(x, -2.35f, -5.4f), { 0.06f, 0.5f, 5.2f }, r, EnvMetalDark);

						for (const float y : { -1.9f, -2.85f })
						{
							m.Box(at(x, y, -5.4f), { 0.24f, 0.05f, 5.2f }, r, EnvMetalDark);
						}
					}

					// The pier that carries it.
					const glm::vec3 head = at(0, -3.35f, -3.4f);
					const glm::vec3 across = glm::normalize(glm::vec3(f.Right.x, 0, f.Right.z));
					const glm::mat3 flat(across, Up, glm::cross(across, Up));
					m.Box(head, { w - 0.7f, 0.5f, 1.05f }, flat, EnvConcrete);

					for (const float side : { -1.0f, 0.0f, 1.0f })
					{
						const glm::vec3 top = head + across * side * f.HalfWidth * 0.78f;
						const float bed = S.Ground(top.x, top.z) - 1.5f;
						const float tall = std::max(top.y - bed, 1.0f) * 0.5f;
						m.Cylinder({ top.x, bed + tall, top.z }, Up, 0.85f, tall, 18, EnvConcrete, EnvConcrete, true);
						m.Box({ top.x, bed + 1.7f, top.z }, { 1.5f, 0.5f, 1.5f }, flat, EnvConcreteDark);
					}

					for (const float side : { -1.0f, 1.0f })
					{
						// Blocks where the barriers stop.
						const float x = side * (f.HalfWidth + 1.05f);
						m.Box(at(x, 0.55f, -0.75f), { 0.62f, 0.85f, 0.75f }, r, EnvConcrete);
						m.Box(at(x, 0.7f, 0.03f), { 0.5f, 0.55f, 0.03f }, r, EnvBlackPaint);

						for (const float y : { 0.36f, 0.82f })
						{
							m.Quad(at(x - 0.48f, y - 0.16f, 0.09f), at(x + 0.48f, y + 0.06f, 0.09f), at(x + 0.48f, y + 0.3f, 0.09f), at(x - 0.48f, y + 0.08f, 0.09f), EnvChevronYellow, &out);
						}

						m.Cylinder(at(x, 1.52f, -0.6f), f.Up, 0.16f, 0.14f, 12, EnvBeacon, EnvBeacon);
						m.Cylinder(at(x, 1.42f, -0.6f), f.Up, 0.24f, 0.05f, 12, EnvMetalDark, EnvMetalDark);
					}

					if (broken)
					{
						// Slabs hanging off the edge by their irons.
						for (int k = 0; k < 9; ++k)
						{
							const float a = glm::fract(static_cast<float>(k) * 0.618034f + (way > 0.0f ? 0.0f : 0.37f));
							const float b = glm::fract(static_cast<float>(k) * 0.754878f);
							const float x = glm::mix(-w + 0.8f, w - 0.8f, (static_cast<float>(k) + 0.5f * b) / 9.0f);
							const float drop = 1.6f + 1.3f * a;
							FlatMesh slab = Lump(0.55f + 0.45f * b, 0.34f, k % 3 ? EnvConcrete : EnvConcreteDark, k + 3);
							slab.Transform(glm::translate(glm::mat4(1.0f), at(x, -drop, 0.25f + 0.5f * a)) * glm::mat4(r * About(glm::normalize(glm::vec3(a, 0.3f, b)), 5.0f * a)) * glm::scale(glm::mat4(1.0f), { 1.3f, 0.55f, 0.9f }));
							m.Append(slab);
						}

						for (int k = 0; k < 34; ++k)
						{
							const float a = glm::fract(static_cast<float>(k) * 0.618034f);
							const float x = glm::mix(-w + 0.4f, w - 0.4f, static_cast<float>(k) / 33.0f);
							const glm::vec3 from = at(x, -1.25f - 0.35f * static_cast<float>(k % 2), 0.0f);
							const glm::vec3 bend = from + out * (0.4f + 0.5f * a) + f.Right * (a - 0.5f) * 0.4f;
							Beam(m, from, bend, 0.022f, EnvRustDark, 5);
							Beam(m, bend, bend + out * 0.18f - Up * (0.25f + 0.6f * a), 0.022f, EnvRustDark, 5);
						}
					}
				}
			}

			// --- What lies under a dry one -----------------------------------------------------------

			// The middle line of the cutting under the gap, a point every four metres.
			struct Bed
			{
				std::vector<glm::vec3> Line;
				std::vector<glm::vec3> Side;
				float Half = 10.0f; // Of its floor.
				std::size_t Here = 0; // Under the gap.
			};

			Bed Under(float reach) const
			{
				Bed bed;
				int which = -1;
				WaterDistance(Road.GetDesign(), At.Centre.x, At.Centre.z, nullptr, &which);

				if (which < 0 || Road.GetDesign().Waters[static_cast<std::size_t>(which)].Wet)
				{
					S.Fault("nothing dry lies under the jump \"" + At.Name + "\"");
					return bed;
				}

				const CourseWater& cut = Road.GetDesign().Waters[static_cast<std::size_t>(which)];
				bed.Half = cut.Width * 0.5f;
				std::vector<glm::vec3> all;

				for (std::size_t k = 0; k + 1 < cut.Points.size(); ++k)
				{
					const glm::vec3 a(cut.Points[k].x, 0.0f, cut.Points[k].z);
					const glm::vec3 b(cut.Points[k + 1].x, 0.0f, cut.Points[k + 1].z);
					const int steps = std::max(1, static_cast<int>(glm::length(b - a) / 4.0f));

					for (int i = 0; i < steps; ++i)
					{
						all.push_back(glm::mix(a, b, static_cast<float>(i) / static_cast<float>(steps)));
					}
				}

				const glm::vec3 middle(At.Centre.x, 0.0f, At.Centre.z);
				std::size_t near = 0;

				for (std::size_t k = 0; k < all.size(); ++k)
				{
					near = glm::distance(all[k], middle) < glm::distance(all[near], middle) ? k : near;
				}

				const std::size_t count = static_cast<std::size_t>(reach / 4.0f);
				const std::size_t from = near > count ? near - count : 0;
				bed.Here = near - from;

				for (std::size_t k = from; k < std::min(near + count, all.size()); ++k)
				{
					glm::vec3 p = all[k];
					p.y = S.Ground(p.x, p.z);
					bed.Line.push_back(p);
				}

				for (std::size_t k = 0; k < bed.Line.size(); ++k)
				{
					const glm::vec3 on = bed.Line[std::min(k + 2, bed.Line.size() - 1)] - bed.Line[k > 2 ? k - 2 : 0];
					bed.Side.push_back(glm::normalize(glm::vec3(-on.z, 0.0f, on.x)));
				}

				return bed;
			}

			// A strip along it from `x0` to `x1` across, `lift` above the ground.
			void Strip(const Bed& bed, float x0, float x1, float lift, int swatch, std::size_t dash = 0, bool level = false) const
			{
				const int across = std::max(1, static_cast<int>(std::ceil((x1 - x0) / 2.5f)));
				const auto at = [&](std::size_t k, int i)
				{
					glm::vec3 p = bed.Line[k] + bed.Side[k] * glm::mix(x0, x1, static_cast<float>(i) / static_cast<float>(across));
					p.y = (level ? bed.Line[k].y : S.Ground(p.x, p.z)) + lift;
					return p;
				};

				for (std::size_t k = 0; k + 1 < bed.Line.size(); ++k)
				{
					if (dash > 0 && k % dash != 0)
					{
						continue;
					}

					for (int i = 0; i < across; ++i)
					{
						S.Flat(bed.Line[k]).Quad(at(k, i), at(k + 1, i), at(k + 1, i + 1), at(k, i + 1), swatch, &Up);
					}
				}
			}

			// Something that drives along it for good.
			void Traffic(const Bed& bed, const char* name, FlatMesh mesh, float x, float lift, float speed, int count, float gap) const
			{
				SceneryMover m;
				m.Name = name;
				m.Mesh = std::move(mesh);

				for (std::size_t k = 0; k < bed.Line.size(); k += 6)
				{
					m.Path.push_back(bed.Line[k] + bed.Side[k] * x + Up * lift);
				}

				if (speed < 0.0f)
				{
					std::reverse(m.Path.begin(), m.Path.end());
				}

				m.Speed = std::abs(speed);
				m.Count = count;
				m.Gap = gap;
				S.Move(std::move(m));
			}

			// Standing on its floor: `along` metres from under the gap, `x` across, turned by `yaw` from
			// the way it runs.
			void Stand(const Bed& bed, const FlatMesh& mesh, float along, float x, float yaw, float roll = 0.0f, float lift = 0.0f) const
			{
				const std::size_t k = static_cast<std::size_t>(std::clamp(static_cast<int>(bed.Here) + static_cast<int>(std::round(along / 4.0f)), 0, static_cast<int>(bed.Line.size()) - 1));
				glm::vec3 p = bed.Line[k] + bed.Side[k] * x;
				p.y = S.Ground(p.x, p.z) + 0.12f + lift;
				const glm::vec3 on = glm::cross(Up, bed.Side[k]);
				S.Flat(p).Append(mesh, glm::translate(glm::mat4(1.0f), p) * glm::rotate(glm::mat4(1.0f), std::atan2(-on.x, -on.z) + yaw, Up) * glm::rotate(glm::mat4(1.0f), roll, glm::vec3(0, 0, 1)));
			}

			// A storm channel of the city, dry but for a trickle: the film company has parked in it.
			void StormChannel() const
			{
				const Bed bed = Under(420.0f);

				if (bed.Line.empty())
				{
					return;
				}

				Strip(bed, -bed.Half - 7.0f, bed.Half + 7.0f, 0.14f, EnvConcrete);
				Strip(bed, -2.2f, 2.2f, 0.2f, EnvConcreteDark);
				Strip(bed, -1.5f, 1.5f, 0.24f, EnvWater);

				// A row of trailers under the flight, the stars' cars and the lights.
				const int boxes[] = { EnvAeroWhite, EnvAeroRed, EnvContainer1, EnvAeroGrey, EnvContainer4 };

				for (int k = 0; k < 5; ++k)
				{
					Stand(bed, LorryMesh(boxes[(k + 2) % 5], boxes[k], true), k % 2 ? 1.5f : -1.0f, -14.5f + 5.2f * static_cast<float>(k) + (k > 2 ? 4.0f : 0.0f), k % 2 ? 0.02f : 3.16f);
				}

				for (int k = 0; k < 7; ++k)
				{
					Stand(bed, CommuterMesh(k % 3 == 0 ? EnvBlackPaint : k % 3 == 1 ? EnvAeroWhite : EnvAeroRed, false), 22.0f + 3.4f * static_cast<float>(k % 4), k < 4 ? 9.0f : -10.0f, 1.45f + 0.1f * static_cast<float>(k % 3));
				}

				FlatMesh rig; // A bank of lamps on a tower.
				Beam(rig, { 0, 0, 0 }, { 0, 7.0f, 0 }, 0.12f, EnvMetalDark, 8);

				for (const float x : { -1.4f, 1.4f })
				{
					Beam(rig, { x, 0, 0.9f }, { 0, 3.0f, 0 }, 0.06f, EnvMetalDark, 6);
					Beam(rig, { x, 0, -0.9f }, { 0, 3.0f, 0 }, 0.06f, EnvMetalDark, 6);
				}

				rig.Box({ 0, 7.4f, 0 }, { 1.7f, 0.9f, 0.16f }, glm::mat3(1.0f), EnvBlackPaint);

				for (int k = 0; k < 8; ++k)
				{
					rig.Cylinder({ -1.2f + 0.8f * static_cast<float>(k % 4), k < 4 ? 7.0f : 7.8f, -0.17f }, { 0, 0, 1 }, 0.33f, 0.05f, 16, EnvLampHead, EnvLampHead);
				}

				Stand(bed, rig, -24.0f, 13.0f, 2.9f);
				Stand(bed, rig, 26.0f, -14.0f, 0.4f);
				// The chase they are filming.
				Traffic(bed, "Chase car", CommuterMesh(EnvAeroRed, true), 6.5f, 0.3f, 31.0f, 1, 0.0f);
				Traffic(bed, "Chase police", CommuterMesh(EnvAeroWhite, true), 7.5f, 0.3f, 30.0f, 3, 13.0f);
				Traffic(bed, "Camera truck", CommuterMesh(EnvBlackPaint, true), -8.0f, 0.3f, -24.0f, 2, 40.0f);
			}

			// The railway in its cutting, trains both ways.
			void Railway() const
			{
				const Bed bed = Under(700.0f);

				if (bed.Line.empty())
				{
					return;
				}

				Strip(bed, -bed.Half + 0.5f, bed.Half - 0.5f, 0.2f, EnvConcreteDark, 0, false);

				for (const float x : { -7.4f, -2.5f, 2.5f, 7.4f })
				{
					Strip(bed, x - 1.4f, x + 1.4f, 0.42f, EnvEarth, 0, true);

					for (std::size_t k = 0; k + 1 < bed.Line.size(); ++k)
					{
						for (const float rail : { -0.72f, 0.72f })
						{
							Beam(S.Flat(bed.Line[k]), bed.Line[k] + bed.Side[k] * (x + rail) + Up * 0.62f, bed.Line[k + 1] + bed.Side[k + 1] * (x + rail) + Up * 0.62f, 0.07f, EnvMetal, 5);
						}

						if (std::abs(static_cast<int>(k) - static_cast<int>(bed.Here)) < 26)
						{
							for (int i = 0; i < 4; ++i)
							{
								const glm::vec3 p = glm::mix(bed.Line[k], bed.Line[k + 1], static_cast<float>(i) / 4.0f) + bed.Side[k] * x + Up * 0.47f;
								S.Flat(p).Box(p, { 1.25f, 0.07f, 0.13f }, Basis(bed.Side[k], Up), EnvWoodDark);
							}
						}
					}
				}

				// Portals for the wire.
				for (std::size_t k = 4; k < bed.Line.size(); k += 12)
				{
					const glm::vec3 p = bed.Line[k];

					// Not up through the cars that fly by, nor through a bridge.
					if (glm::distance(glm::vec3(p.x, 0, p.z), glm::vec3(At.Centre.x, 0, At.Centre.z)) < At.HalfWidth + 9.0f || !S.Clear(p, 3.0f))
					{
						continue;
					}

					FlatMesh& m = S.Flat(p);
					const glm::vec3 x = bed.Side[k];

					for (const float side : { -11.0f, 0.0f, 11.0f })
					{
						Beam(m, p + x * side - Up * 0.5f, p + x * side + Up * 6.6f, 0.16f, EnvMetalDark, 8);
					}

					for (const float y : { 6.0f, 6.6f })
					{
						Beam(m, p - x * 11.0f + Up * y, p + x * 11.0f + Up * y, 0.1f, EnvMetalDark, 6);
					}

					for (const float lamp : { -5.0f, 5.0f })
					{
						m.Box(p + x * lamp + Up * 5.85f, { 0.5f, 0.07f, 0.16f }, Basis(x, Up), EnvSodium);
					}
				}

				for (const float at : { -20.0f, 20.0f })
				{
					const glm::vec3 lamp = bed.Line[bed.Here] + glm::cross(Up, bed.Side[bed.Here]) * at + Up * 5.5f;
					S.Light(lamp, { 1.0f, 0.68f, 0.35f }, 700.0f, 26.0f);
				}

				FlatMesh train = RailCarMesh(true);

				for (int k = 1; k < 5; ++k)
				{
					train.Append(RailCarMesh(k == 4), glm::translate(glm::mat4(1.0f), { 0, 0, 18.4f * static_cast<float>(k) }) * glm::rotate(glm::mat4(1.0f), k == 4 ? glm::pi<float>() : 0.0f, Up));
				}

				Traffic(bed, "Commuter train", train, 2.5f, 0.66f, 27.0f, 2, 420.0f);
				Traffic(bed, "Commuter train", train, -2.5f, 0.66f, -23.0f, 2, 330.0f);
				Traffic(bed, "Night express", std::move(train), 7.4f, 0.66f, -41.0f, 1, 0.0f);
			}

			// Oil on the bottom, and all of it burning.
			void FirePit() const
			{
				const Bed bed = Under(260.0f);

				if (bed.Line.empty())
				{
					return;
				}

				Strip(bed, -bed.Half * 0.55f, bed.Half * 0.55f, 0.16f, EnvBlackPaint);
				Stand(bed, TankerMesh(EnvAeroRed), -7.0f, -4.5f, 0.9f, 1.45f, 1.2f);
				Stand(bed, TankerMesh(EnvAeroWhite), 9.0f, 5.0f, -2.3f, 0.07f);
				Stand(bed, LorryMesh(EnvRustDark, EnvRust, false), 27.0f, -5.0f, 0.5f, -1.4f, 1.2f);
				Stand(bed, CommuterMesh(EnvBlackPaint, false), -20.0f, 4.0f, 0.8f, 3.1f, 1.35f);
				FlatMesh drum;
				drum.Cylinder({ 0, 0.62f, 0 }, Up, 0.42f, 0.62f, 18, EnvRust, EnvRustDark, true);

				for (const float y : { 0.35f, 0.9f })
				{
					drum.Cylinder({ 0, y, 0 }, Up, 0.45f, 0.03f, 18, EnvRustDark, EnvRustDark, true);
				}

				for (int k = 0; k < 26; ++k)
				{
					const float a = glm::fract(static_cast<float>(k) * 0.618034f);
					const float b = glm::fract(static_cast<float>(k) * 0.754878f);
					Stand(bed, drum, -44.0f + 88.0f * a, (b - 0.5f) * bed.Half * 1.5f, a * 6.0f, k % 3 == 0 ? 1.57f : 0.0f, k % 3 == 0 ? 0.45f : 0.0f);
				}

				if (S.Fire)
				{
					for (int k = 0; k < 13; ++k)
					{
						const float a = glm::fract(static_cast<float>(k) * 0.618034f);
						const float b = glm::fract(static_cast<float>(k) * 0.754878f + 0.2f);
						const int i = static_cast<int>(bed.Here) - 11 + 22 * k / 12;
						const std::size_t n = static_cast<std::size_t>(std::clamp(i, 0, static_cast<int>(bed.Line.size()) - 1));
						const glm::vec3 p = bed.Line[n] + bed.Side[n] * (b - 0.5f) * bed.Half * 1.1f;
						S.Fire({ p.x, S.Ground(p.x, p.z), p.z, 3.4f + 3.2f * a });
					}
				}

				S.Light(bed.Line[bed.Here] + Up * 4.0f, { 1.0f, 0.42f, 0.1f }, 2200.0f, 38.0f);
			}

			// The interstate, sunk below the streets, with its traffic.
			void Interstate() const
			{
				const Bed bed = Under(560.0f);

				if (bed.Line.empty())
				{
					return;
				}

				Strip(bed, -18.5f, 18.5f, 0.16f, EnvAsphalt);

				for (const float side : { -1.0f, 1.0f })
				{
					for (const float x : { 2.6f, 15.2f })
					{
						Strip(bed, side * x - 0.09f, side * x + 0.09f, 0.2f, x < 5.0f ? EnvChevronYellow : EnvWhitePaint);
					}

					for (const float x : { 6.8f, 11.0f })
					{
						Strip(bed, side * x - 0.08f, side * x + 0.08f, 0.2f, EnvWhitePaint, 3);
					}
				}

				for (std::size_t k = 0; k + 1 < bed.Line.size(); ++k)
				{
					const glm::vec3 a = bed.Line[k], b = bed.Line[k + 1];
					S.Flat(a).Box((a + b) * 0.5f + Up * 0.55f, { 0.3f, 0.5f, glm::length(b - a) * 0.5f + 0.02f }, Basis(bed.Side[k], Up), EnvConcrete);

					if (k % 9 == 4 && glm::distance(glm::vec3(a.x, 0, a.z), glm::vec3(At.Centre.x, 0, At.Centre.z)) > At.HalfWidth + 10.0f && S.Clear(a, 3.0f))
					{
						// Lamps down the middle, low enough to stay under the bridges.
						FlatMesh& m = S.Flat(a);
						Beam(m, a, a + Up * 6.4f, 0.11f, EnvMetalDark, 8);

						for (const float side : { -1.0f, 1.0f })
						{
							Beam(m, a + Up * 6.3f, a + bed.Side[k] * side * 2.2f + Up * 6.6f, 0.06f, EnvMetalDark, 6);
							m.Box(a + bed.Side[k] * side * 2.5f + Up * 6.55f, { 0.45f, 0.07f, 0.17f }, Basis(bed.Side[k], Up), EnvSodium);
						}
					}
				}

				for (const float at : { -26.0f, 0.0f, 26.0f })
				{
					S.Light(bed.Line[bed.Here] + glm::cross(Up, bed.Side[bed.Here]) * at + Up * 6.0f, { 1.0f, 0.62f, 0.28f }, 900.0f, 30.0f);
				}

				const struct
				{
					float X, Speed;
					int Paint;
					int Count;
					float Gap;
					bool Lorry;
				} lanes[] = { { 4.7f, 33.0f, EnvAeroWhite, 7, 74.0f, false }, { 8.9f, 27.0f, EnvAeroRed, 9, 51.0f, false }, { 13.1f, 22.0f, EnvAeroGrey, 6, 88.0f, true }, { 8.9f, 27.0f, EnvBlackPaint, 6, 83.0f, false },
					{ -4.7f, -34.0f, EnvAeroGrey, 7, 69.0f, false }, { -8.9f, -28.0f, EnvAeroWhite, 9, 57.0f, false }, { -13.1f, -21.0f, EnvAeroRed, 6, 95.0f, true } };

				for (const auto& lane : lanes)
				{
					Traffic(bed, "Interstate traffic", lane.Lorry ? LorryMesh(lane.Paint, EnvAeroWhite, true) : CommuterMesh(lane.Paint, true), lane.X, 0.2f, lane.Speed, lane.Count, lane.Gap);
				}
			}

			// --- Sharks ----------------------------------------------------------------------------

			void Shark() const
			{
				const float water = Floor();
				const float deep = water - 13.0f;

				// The big one: straight up under the car, mouth open, and over on its side.
				{
					SceneryMover fish = Leap("Great shark", -0.9f, 2.8f, { -7.0f, deep, 3.0f }, { 9.0f, deep, 1.0f }, 1.4f - deep - 3.0f);
					fish.Mesh = SharkMesh();
					fish.Mesh.Transform(glm::scale(glm::mat4(1.0f), glm::vec3(2.5f)));
					S.Move(std::move(fish));
					Burst(-0.45f, SceneryBurst::Splash, { -5.0f, water, 3.0f }, { 1.0f, 14.0f, 0.0f }, 3.2f);
					Burst(-0.2f, SceneryBurst::Splash, { -3.5f, water, 3.0f }, { 1.0f, 11.0f, 0.0f }, 2.6f);
					Burst(1.45f, SceneryBurst::Splash, { 7.0f, water, 1.0f }, { 0.0f, 12.0f, 0.0f }, 3.4f);
				}

				// And others over the road's edges on both sides, seen all the way up the ramp.
				const struct
				{
					float Begin, Side, Z, High, Size;
				} others[] = { { -2.6f, -1.0f, 4.0f, 11.0f, 1.6f }, { -2.0f, 1.0f, -6.0f, 10.0f, 1.5f }, { -1.2f, -1.0f, 9.0f, 12.0f, 1.8f }, { -0.35f, -1.0f, -3.0f, 9.0f, 1.6f } };

				for (const auto& o : others)
				{
					const float x = o.Side * (Half + 4.5f);
					const float under = water - 5.2f * o.Size; // Nose and all.
					SceneryMover fish = Leap("Shark", o.Begin - 0.15f, 2.5f, { x, under, o.Z - 10.0f }, { x + o.Side * 3.0f, under, o.Z + 10.0f }, o.High - under);
					fish.Mesh = SharkMesh();
					fish.Mesh.Transform(glm::scale(glm::mat4(1.0f), glm::vec3(o.Size)));
					S.Move(std::move(fish));
					Burst(o.Begin + 0.2f, SceneryBurst::Splash, { x, water, o.Z - 7.5f }, { 0.0f, 9.0f, 1.0f }, 1.7f);
					Burst(o.Begin + 1.95f, SceneryBurst::Splash, { x + o.Side * 3.0f, water, o.Z + 7.5f }, { 0.0f, 8.0f, 1.0f }, 1.7f);
				}
			}

			// --- The kraken ------------------------------------------------------------------------

			void Kraken() const
			{
				const float water = Floor();
				const struct
				{
					float X, Z, Begin, Length, Turn;
				} arms[] = { { Half + 5.0f, -9.0f, -2.6f, 30.0f, 0.0f }, { -Half - 5.0f, -4.0f, -2.3f, 28.0f, 3.1416f }, { Half + 9.0f, -17.0f, -1.9f, 33.0f, -0.3f }, { -Half - 6.0f, 12.0f, -1.6f, 31.0f, 2.8f },
					{ 2.0f, 17.0f, -1.2f, 17.0f, 1.2f } };

				for (const auto& arm : arms)
				{
					const float low = water - arm.Length * 1.05f;
					const float rest = water - 4.0f;
					SceneryMover m = Cued("Kraken", arm.Begin, 7.0f,
						[&](float t)
						{
							const float s = t * 7.0f;
							const float up = glm::smoothstep(0.0f, 1.2f, s) * (1.0f - glm::smoothstep(4.6f, 6.6f, s));
							return glm::vec3(arm.X, glm::mix(low, rest, up), arm.Z);
						});
					m.Mesh = TentacleMesh(arm.Length, 1.9f, 2.3f);
					m.Fixed = true;
					m.Yaw = Yaw() + arm.Turn;
					m.Axis = { 0, 0, 1 };

					// It feels its way about, then comes down over the road behind the cars.
					for (std::size_t k = 0; k < m.Path.size(); ++k)
					{
						const float s = 7.0f * static_cast<float>(k) / static_cast<float>(m.Path.size() - 1);
						const float at = s + arm.Begin;
						m.Turns.push_back(0.14f * std::sin(s * 2.6f + arm.Z) + 0.55f * glm::smoothstep(0.75f, 1.7f, at) * (arm.Length > 20.0f ? 1.0f : 0.0f));
					}

					S.Move(std::move(m));

					for (int k = 0; k < 4; ++k)
					{
						Burst(arm.Begin + 0.15f + 0.3f * static_cast<float>(k), SceneryBurst::Splash, { arm.X, water, arm.Z }, { 0.0f, 9.0f, 0.0f }, 2.4f);
					}
				}

				Burst(-1.6f, SceneryBurst::Roar, { 0, 0, 0 }, {}, 1.0f);
			}

			// --- Snow ------------------------------------------------------------------------------

			void Avalanche() const
			{
				const float floor = Floor();
				const float high = std::max(S.Ground(Point(75, 0, 0).x, Point(75, 0, 0).z), S.Ground(Point(-75, 0, 0).x, Point(-75, 0, 0).z)) - At.Centre.y;
				const float from = S.Ground(Point(75, 0, 0).x, Point(75, 0, 0).z) >= S.Ground(Point(-75, 0, 0).x, Point(-75, 0, 0).z) ? 1.0f : -1.0f;
				const float reach = std::max(At.Gap * 0.5f - 6.0f, 5.0f);

				for (int k = 0; k < 34; ++k)
				{
					const float a = glm::fract(static_cast<float>(k) * 0.618034f);
					const float b = glm::fract(static_cast<float>(k) * 0.754878f);
					const float size = 1.8f + 3.4f * b * b;
					const float z = (a * 2.0f - 1.0f) * reach;
					const float begin = -2.2f + 3.0f * static_cast<float>(k) / 34.0f;
					const float hop = 3.0f + 5.0f * a;
					SceneryMover m = Cued("Avalanche", begin, 2.4f,
						[&](float t)
						{
							const float x = from * glm::mix(70.0f, -80.0f, t);
							const float slope = glm::mix(high + 6.0f, floor, glm::smoothstep(0.0f, 0.52f, t));
							return glm::vec3(x, slope + size * 0.5f + hop * std::abs(std::sin(t * 11.0f + a * 6.0f)), z + 3.0f * std::sin(t * 5.0f + b * 6.0f));
						});
					m.Fixed = true;
					m.Yaw = a * 6.0f;
					m.Axis = glm::normalize(glm::vec3(b - 0.5f, 0.2f, 1.0f));
					m.Spin = from * (7.0f - size);

					if (k % 6 == 5)
					{
						// A pine it took along.
						m.Mesh.Cylinder({ 0, 0, 0 }, Up, 0.3f, 4.5f, 8, EnvTrunk, EnvWood);
						m.Mesh.Cone({ 0, -1.5f, 0 }, Up, 2.2f, 0.2f, 6.0f, 9, EnvLeafDark);
					}
					else
					{
						m.Mesh = Lump(size, 0.22f, k % 5 == 4 ? EnvRockDark : EnvSnow, k);
					}

					S.Move(std::move(m));
				}

				// The cloud that comes with it.
				for (int k = 0; k < 40; ++k)
				{
					const float t = static_cast<float>(k) / 40.0f;
					const float a = glm::fract(static_cast<float>(k) * 0.618034f);
					const float x = from * glm::mix(55.0f, -45.0f, glm::fract(t * 3.0f));
					const float y = glm::mix(high, floor, glm::smoothstep(-40.0f, 45.0f, -x * from)) + 2.0f;
					Burst(-2.0f + 3.8f * t, SceneryBurst::Snow, { x, y, (a * 2.0f - 1.0f) * reach }, { -from * 24.0f, 5.0f, 0.0f }, 4.2f);
				}

				Burst(-2.4f, SceneryBurst::Rumble, { from * 30.0f, 0, 0 }, {}, 1.0f);
			}

			// --- The dragon -------------------------------------------------------------------------

			void Dragon() const
			{
				Railway();
				const float floor = Floor();
				// Up out of the gap ahead, once round the line the cars fly, and away over the town.
				const auto line = [=, this](float t)
				{
					const float s = t * 5.2f;
					const float round = glm::pi<float>() * (1.35f - 0.72f * s);
					const float wide = Half + 3.0f + 2.0f * s;
					const float climb = glm::smoothstep(0.0f, 1.2f, s);
					const float away = std::max(s - 2.2f, 0.0f);
					return glm::vec3(std::cos(round) * wide, glm::mix(floor - 8.0f, 3.5f, climb) + std::sin(round) * (Half * 0.75f) + away * away * 7.0f, -20.0f + 17.0f * s + away * 14.0f);
				};
				constexpr int Links = 30;
				constexpr float Begin = -2.0f;
				SceneryMover head = Cued("Dragon", Begin, 5.2f, line);
				const glm::mat3 one(1.0f);
				FlatMesh& h = head.Mesh;
				h.Box({ 0, 0.1f, 0.2f }, { 1.05f, 0.85f, 1.5f }, one, EnvLantern);
				h.Box({ 0, 0.25f, -2.0f }, { 0.75f, 0.38f, 1.2f }, one, EnvLantern);
				h.Box({ 0, -0.75f, -1.6f }, { 0.62f, 0.16f, 1.3f }, About({ 1, 0, 0 }, 0.3f), EnvLantern);
				h.Box({ 0, -0.25f, -1.7f }, { 0.55f, 0.2f, 0.9f }, one, EnvFlame);

				for (const float x : { -1.0f, 1.0f })
				{
					Beam(h, { x * 0.6f, 0.8f, 0.4f }, { x * 1.5f, 2.4f, 2.2f }, 0.14f, EnvNeonYellow, 6);
					Beam(h, { x * 1.1f, 1.7f, 1.4f }, { x * 1.9f, 1.9f, 1.2f }, 0.1f, EnvNeonYellow, 5);
					h.Cylinder({ x * 0.62f, 0.72f, -1.25f }, { 0, 0, 1 }, 0.3f, 0.12f, 12, EnvNeonCyan, EnvNeonCyan);
					Beam(h, { x * 0.6f, 0.1f, -3.0f }, { x * 2.6f, 0.9f, -0.6f }, 0.06f, EnvNeonYellow, 4);

					for (int k = 0; k < 4; ++k)
					{
						h.Cone({ x * 0.55f, -0.1f, -3.0f + 0.5f * static_cast<float>(k) }, { 0, -1, 0 }, 0.11f, 0.01f, 0.42f, 5, EnvWhitePaint);
					}

					for (int k = 0; k < 5; ++k)
					{
						h.Cone({ x * 0.9f, 0.6f - 0.35f * static_cast<float>(k), 1.2f }, glm::normalize(glm::vec3(x * 0.8f, 0.2f, 1.0f)), 0.32f, 0.02f, 1.9f, 5, EnvNeonYellow);
					}
				}

				S.Move(std::move(head));
				SceneryMover link = Cued("Dragon's body", Begin, 5.2f, line);
				link.Count = Links;
				link.Gap = 0.062f;
				link.Lag = 0.08f;
				link.Mesh.Cylinder({ 0, 0, 0 }, { 0, 0, 1 }, 0.95f, 0.95f, 14, EnvLantern, EnvRedPaint);
				link.Mesh.Cylinder({ 0, 0, -0.75f }, { 0, 0, 1 }, 1.02f, 0.14f, 14, EnvNeonYellow, EnvNeonYellow);
				link.Mesh.Cylinder({ 0, -0.16f, 0 }, { 0, 0, 1 }, 0.84f, 0.96f, 10, EnvNeonYellow, EnvNeonYellow);
				link.Mesh.Cone({ 0, 0.85f, 0.1f }, glm::normalize(glm::vec3(0, 1, 0.5f)), 0.3f, 0.02f, 1.2f, 4, EnvNeonYellow);
				S.Move(std::move(link));

				for (int k = 0; k < 9; ++k)
				{
					const float a = glm::fract(static_cast<float>(k) * 0.618034f);
					const glm::vec3 colors[] = { { 1.0f, 0.25f, 0.1f }, { 1.0f, 0.8f, 0.2f }, { 0.3f, 1.0f, 0.5f }, { 0.5f, 0.5f, 1.0f } };
					Burst(-1.6f + 0.38f * static_cast<float>(k), SceneryBurst::Firework, { (k % 2 ? 1.0f : -1.0f) * (22.0f + 14.0f * a), 20.0f + 12.0f * a, 26.0f + 18.0f * a }, {}, 1.0f, colors[k % 4]);
				}

				for (int k = 0; k < 7; ++k)
				{
					const float t = 0.3f + 0.055f * static_cast<float>(k);
					Burst(Begin + t * 5.2f, SceneryBurst::Fire, line(t + 0.02f), (line(t + 0.02f) - line(t)) * 5.0f, 0.8f);
				}

				Burst(-1.5f, SceneryBurst::Roar, { 0, 0, 0 }, {}, 0.8f);
			}

			// --- Fire -------------------------------------------------------------------------------

			void Inferno() const
			{
				FirePit();
				const float floor = Floor();

				// Columns of burning gas out of the gap, one after another along both sides.
				for (int k = 0; k < 22; ++k)
				{
					const float side = k % 2 ? 1.0f : -1.0f;
					const float z = -16.0f + 8.0f * static_cast<float>((k / 2) % 5);
					Burst(-2.0f + 0.17f * static_cast<float>(k), SceneryBurst::Fire, { side * (Half + 5.0f), floor + 2.0f, z }, { side * 1.0f, 19.0f, 0.0f }, 1.9f);
				}

				Burst(-0.9f, SceneryBurst::Blast, { Half + 9.0f, floor + 3.0f, 2.0f }, { 0, 8, 0 }, 1.3f);
				Burst(0.12f, SceneryBurst::Blast, { 0.0f, floor + 1.5f, 3.0f }, { 0, 10, 0 }, 1.6f);
				Burst(0.55f, SceneryBurst::Blast, { -Half - 9.0f, floor + 3.0f, 9.0f }, { 0, 8, 0 }, 1.4f);

				// Drums blown over the road.
				for (int k = 0; k < 14; ++k)
				{
					const float a = glm::fract(static_cast<float>(k) * 0.618034f);
					const float side = k % 2 ? 1.0f : -1.0f;
					SceneryMover m = Leap("Oil drum", -1.0f + 0.13f * static_cast<float>(k), 2.6f, { side * (Half + 7.0f), floor, -8.0f + 20.0f * a }, { side * (Half + 26.0f - 10.0f * a), floor - 2.0f, -4.0f + 30.0f * a }, 12.0f + 9.0f * a - floor);
					m.Mesh.Cylinder({ 0, 0, 0 }, Up, 0.62f, 0.9f, 16, k % 3 ? EnvRedPaint : EnvContainer0, EnvRustDark);
					m.Mesh.Cylinder({ 0, 0.32f, 0 }, Up, 0.66f, 0.05f, 16, EnvBlackPaint, EnvBlackPaint);
					m.Mesh.Cylinder({ 0, -0.32f, 0 }, Up, 0.66f, 0.05f, 16, EnvBlackPaint, EnvBlackPaint);
					m.Fixed = true;
					m.Axis = glm::normalize(glm::vec3(1.0f, 0.2f, a - 0.5f));
					m.Spin = side * (6.0f + 5.0f * a);
					S.Move(std::move(m));
				}
			}

			// --- The film set -----------------------------------------------------------------------

			void FilmSet() const
			{
				StormChannel();
				const float floor = Floor();
				// A pink doughnut the size of a house, to be jumped through.
				SceneryMover ring;
				ring.Name = "Doughnut";
				const float hole = Half + 1.6f;
				const float thick = 2.9f;
				ring.At = Point(0, 5.2f, 2.0f);
				ring.Yaw = Yaw();
				ring.Axis = { 0, 0, 1 };
				ring.Spin = 0.22f;
				constexpr int Around = 48;
				constexpr int Round = 14;
				const auto at = [&](int i, int k, float swell)
				{
					const float a = glm::two_pi<float>() * static_cast<float>(i) / Around;
					const float b = glm::two_pi<float>() * static_cast<float>(k) / Round;
					const float r = hole + thick + std::cos(b) * thick * swell;
					return glm::vec3(std::cos(a) * r, std::sin(a) * r, std::sin(b) * thick * 0.8f * swell);
				};

				for (int i = 0; i < Around; ++i)
				{
					for (int k = 0; k < Round; ++k)
					{
						const float a = glm::two_pi<float>() * (static_cast<float>(i) + 0.5f) / Around;
						const float b = glm::two_pi<float>() * (static_cast<float>(k) + 0.5f) / Round;
						const glm::vec3 out(std::cos(a) * std::cos(b), std::sin(a) * std::cos(b), std::sin(b));
						// Icing on the side the cars see (+Z here), running over the edges in drips.
						const bool iced = std::abs(std::sin(b)) > 0.12f + 0.3f * std::sin(a * 9.0f);
						const float swell = iced ? 1.05f : 1.0f;
						ring.Mesh.Quad(at(i, k, swell), at(i + 1, k, swell), at(i + 1, k + 1, swell), at(i, k + 1, swell), iced ? EnvNeonPink : EnvSand, &out);
					}
				}

				for (int k = 0; k < 130; ++k)
				{
					const float a = glm::two_pi<float>() * glm::fract(static_cast<float>(k) * 0.618034f);
					const float b = glm::mix(0.5f, 2.6f, glm::fract(static_cast<float>(k) * 0.754878f));
					const glm::vec3 out(std::cos(a) * std::cos(b), std::sin(a) * std::cos(b), std::sin(b));
					const glm::vec3 p = glm::vec3(std::cos(a) * (hole + thick), std::sin(a) * (hole + thick), 0.0f) + glm::vec3(out.x, out.y, out.z * 0.8f) * thick * 1.07f;
					const int paint[] = { EnvNeonYellow, EnvNeonCyan, EnvWhitePaint, EnvLantern };
					ring.Mesh.Box(p, { 0.13f, 0.5f, 0.13f }, About(glm::normalize(out + glm::vec3(0.01f)), static_cast<float>(k)), paint[k % 4]);
				}

				S.Move(std::move(ring));

				// It hangs between two cranes.
				for (const float side : { -1.0f, 1.0f })
				{
					const float x = side * (hole + thick * 2.0f + 2.2f);
					const glm::vec3 foot = Point(x, 0, 2.0f);
					const glm::vec3 base(foot.x, S.Ground(foot.x, foot.z) - 1.0f, foot.z);
					FlatMesh& m = S.Flat(foot);
					Beam(m, base, Point(x, 5.4f, 2.0f), 0.7f, EnvCraneYellow, 10);
					Beam(m, Point(x, 5.2f, 2.0f), Point(side * (hole + thick * 1.9f), 5.2f, 2.0f), 0.5f, EnvMetalDark, 10);
				}

				// The crew's charges, and a stunt helicopter over it all.
				for (int k = 0; k < 8; ++k)
				{
					const float side = k % 2 ? 1.0f : -1.0f;
					Burst(-1.5f + 0.32f * static_cast<float>(k), k % 3 == 2 ? SceneryBurst::Blast : SceneryBurst::Fire, { side * (Half + 11.0f), floor + 2.0f, -14.0f + 5.0f * static_cast<float>(k) }, { 0, 13, 0 }, 1.5f);
				}
			}

			// --- Saws ------------------------------------------------------------------------------

			static FlatMesh Saw(float radius)
			{
				// Standing in the plane of X and Y.
				FlatMesh m;
				constexpr int Teeth = 36;
				const glm::mat4 stand = glm::rotate(glm::mat4(1.0f), glm::half_pi<float>(), glm::vec3(1, 0, 0));
				const auto turned = [&](const std::vector<glm::vec2>& profile, int around, int swatch)
				{
					FlatMesh part;
					part.Lathe(profile, around, swatch);
					part.SmoothNormals(30.0f);
					m.Append(part, stand);
				};
				// The plate, in rings: thin, its rim ground down.
				std::vector<glm::vec2> plate;

				for (int k = 0; k <= 9; ++k)
				{
					plate.push_back({ radius * (0.26f + 0.67f * static_cast<float>(k) / 9.0f), k < 9 ? -0.12f : -0.08f });
				}

				for (int k = 9; k >= 0; --k)
				{
					plate.push_back({ radius * (0.26f + 0.67f * static_cast<float>(k) / 9.0f), k < 9 ? 0.12f : 0.08f });
				}

				turned(plate, Teeth * 3, EnvMetal);
				turned({ { 0.01f, -0.34f }, { radius * 0.24f, -0.3f }, { radius * 0.29f, -0.22f }, { radius * 0.3f, 0.0f }, { radius * 0.29f, 0.22f }, { radius * 0.24f, 0.3f }, { 0.01f, 0.34f } }, 56, EnvRedPaint);
				turned({ { 0.01f, -0.62f }, { radius * 0.07f, -0.6f }, { radius * 0.09f, -0.5f }, { radius * 0.09f, 0.5f }, { radius * 0.07f, 0.6f }, { 0.01f, 0.62f } }, 32, EnvMetalDark);
				const auto at = [&](float angle, float r, float z) { return glm::vec3(std::cos(angle) * r, std::sin(angle) * r, z); };

				for (int k = 0; k < 8; ++k)
				{
					const float a = glm::two_pi<float>() * static_cast<float>(k) / 8.0f;
					m.Cylinder(at(a, radius * 0.2f, 0), { 0, 0, 1 }, 0.17f, 0.42f, 12, EnvMetalDark, EnvMetalDark, true);
				}

				for (int k = 0; k < Teeth; ++k)
				{
					// A hooked tooth: a steep front, a curved back, a dark hard tip.
					const float step = glm::two_pi<float>() / Teeth;
					const float a = step * static_cast<float>(k);
					std::vector<glm::vec2> back;

					for (int i = 0; i <= 5; ++i)
					{
						const float t = static_cast<float>(i) / 5.0f;
						back.push_back({ a + step * 0.95f * t, radius * (1.08f - 0.16f * std::pow(t, 0.6f)) });
					}

					for (int i = 0; i < 5; ++i)
					{
						const auto n = static_cast<std::size_t>(i);
						const glm::vec2 p = back[n], r = back[n + 1];
						const int swatch = i == 0 ? EnvMetalDark : EnvMetal;

						for (const float z : { -0.1f, 0.1f })
						{
							const glm::vec3 out(0, 0, z);
							m.Tri(at(a, radius * 0.9f, z), at(p.x, p.y, z), at(r.x, r.y, z), swatch, &out);
						}

						const float middle = (p.x + r.x) * 0.5f;
						const glm::vec3 up(std::cos(middle), std::sin(middle), 0.0f);
						m.Quad(at(p.x, p.y, -0.1f), at(r.x, r.y, -0.1f), at(r.x, r.y, 0.1f), at(p.x, p.y, 0.1f), swatch, &up);
					}

					const glm::vec3 front(std::sin(a), -std::cos(a), 0.0f);
					m.Quad(at(a, radius * 0.9f, -0.1f), at(a, radius * 1.08f, -0.1f), at(a, radius * 1.08f, 0.1f), at(a, radius * 0.9f, 0.1f), EnvMetalDark, &front);

					// Curved slots, so that it is seen to turn.
					if (k % 6 == 0)
					{
						const auto along = [&](int i)
						{
							const float t = static_cast<float>(i) / 8.0f;
							return glm::vec2(a + 0.3f * t * t, radius * (0.5f + 0.34f * t));
						};

						for (const float z : { -0.135f, 0.135f })
						{
							const glm::vec3 out(0, 0, z);

							for (int i = 0; i < 8; ++i)
							{
								const glm::vec2 p = along(i), r = along(i + 1);
								const float w = 0.16f / p.y, v = 0.16f / r.y;
								m.Quad(at(p.x - w, p.y, z), at(r.x - v, r.y, z), at(r.x + v, r.y, z), at(p.x + w, p.y, z), EnvBlackPaint, &out);
							}

							for (const int end : { 0, 8 })
							{
								const glm::vec2 p = along(end);
								m.Cylinder(at(p.x, p.y, z * 0.95f), { 0, 0, 1 }, 0.2f, 0.012f, 14, EnvBlackPaint, EnvBlackPaint);
							}
						}
					}
				}

				return m;
			}

			// Lying along Z: uneven bark, sawn ends, the stubs of its branches.
			static FlatMesh Log()
			{
				FlatMesh m, bark;
				std::vector<glm::vec2> profile;

				for (int k = 0; k <= 14; ++k)
				{
					const float t = static_cast<float>(k) / 14.0f;
					profile.push_back({ 0.8f - 0.12f * t + 0.03f * std::sin(static_cast<float>(k) * 2.3f) + 0.02f * std::sin(static_cast<float>(k) * 5.1f), -4.2f + 8.4f * t });
				}

				bark.Lathe(profile, 28, EnvTrunk);
				bark.SmoothNormals(60.0f);
				const glm::mat4 lie = glm::rotate(glm::mat4(1.0f), glm::half_pi<float>(), glm::vec3(1, 0, 0));
				m.Append(bark, lie);
				m.Cylinder({ 0, 0, 0 }, { 0, 0, 1 }, 0.66f, 4.23f, 28, EnvWood, EnvWood);

				for (int k = 0; k < 5; ++k)
				{
					const float a = 2.4f * static_cast<float>(k);
					const glm::vec3 out(std::cos(a), std::sin(a), 0.25f);
					const glm::vec3 from(0, 0, -3.0f + 1.4f * static_cast<float>(k));
					Beam(m, from + out * 0.5f, from + out * (0.98f + 0.08f * static_cast<float>(k % 3)), 0.11f, EnvTrunk, 12);
				}

				return m;
			}

			void Saws() const
			{
				const float floor = Floor();

				// Two blades turn beside the gap all day...
				for (const float side : { -1.0f, 1.0f })
				{
					SceneryMover blade;
					blade.Name = "Saw";
					blade.Mesh = Saw(8.5f);
					blade.At = Point(side * (Half + 10.5f), 1.0f, 1.0f);
					blade.Yaw = Yaw();
					blade.Axis = { 0, 0, 1 };
					blade.Spin = side * 3.4f;
					const glm::vec3 foot = Point(side * (Half + 10.5f), 0, 2.2f);
					Beam(S.Flat(foot), { foot.x, S.Ground(foot.x, foot.z) - 1.0f, foot.z }, foot + Up * 1.0f, 0.8f, EnvWoodDark, 10);
					Beam(S.Flat(foot), foot + Up * 1.0f, Point(side * (Half + 10.5f), 1.0f, 0.7f), 0.35f, EnvMetalDark, 10);
					S.Move(std::move(blade));
				}

				// ...and a third comes up through the gap under the cars.
				SceneryMover big = Cued("Saw", -1.1f, 3.6f,
					[=](float t)
					{
						const float s = t * 3.6f;
						const float up = glm::smoothstep(0.0f, 1.25f, s) * (1.0f - glm::smoothstep(2.5f, 3.6f, s));
						return glm::vec3(glm::mix(-6.0f, 6.0f, t), glm::mix(floor - 11.0f, -6.6f, up), 0.0f);
					});
				big.Mesh = Saw(8.5f);
				big.Fixed = true;
				big.Yaw = Yaw();
				big.Axis = { 0, 0, 1 };
				big.Spin = 9.0f;
				S.Move(std::move(big));

				for (int k = 0; k < 12; ++k)
				{
					Burst(-0.4f + 0.14f * static_cast<float>(k), SceneryBurst::Sparks, { -4.0f + 0.8f * static_cast<float>(k), 0.0f, 0.0f }, { 11.0f, 6.0f, 0.0f }, 1.4f);
				}

				// Logs off the flume, end over end.
				for (int k = 0; k < 9; ++k)
				{
					const float a = glm::fract(static_cast<float>(k) * 0.618034f);
					const float side = k % 2 ? 1.0f : -1.0f;
					SceneryMover m = Leap("Log", -2.0f + 0.3f * static_cast<float>(k), 2.5f, { side * 34.0f, floor + 4.0f, 7.0f + 7.0f * a }, { -side * 34.0f, floor, 8.0f + 6.0f * a }, (k % 3 ? 4.0f : 13.0f) - floor * (k % 3 ? 0.4f : 1.0f));
					m.Mesh = Log();
					m.Fixed = true;
					m.Yaw = Yaw() + a * 2.0f;
					m.Axis = { 1, 0, 0 };
					m.Spin = side * 3.2f;
					S.Move(std::move(m));
				}
			}

			// --- The flying circus --------------------------------------------------------------------

			void Circus() const
			{
				const float under = std::max(Floor() + 4.0f, -7.5f);
				const struct
				{
					float Begin, X0, Y0, Z0, X1, Y1, Z1, High;
					int Paint;
					glm::vec3 Smoke;
				} planes[] = {
					{ -1.75f, 130.0f, 34.0f, 14.0f, -120.0f, 34.0f, -4.0f, under - 34.0f, EnvAeroRed, { 0.95f, 0.12f, 0.08f } },
					{ -1.55f, -130.0f, 36.0f, -10.0f, 120.0f, 34.0f, 14.0f, -25.0f, EnvContainer3, { 0.1f, 0.75f, 0.2f } },
					{ -2.4f, Half + 5.0f, 6.0f, -120.0f, Half + 9.0f, 40.0f, 170.0f, -14.0f, EnvContainer0, { 0.95f, 0.95f, 0.95f } },
				};

				for (const auto& p : planes)
				{
					const glm::vec3 a(p.X0, p.Y0, p.Z0);
					const glm::vec3 b(p.X1, p.Y1, p.Z1);
					SceneryMover m = Leap("Biplane", p.Begin, 4.0f, a, b, p.High);
					m.Mesh = BiplaneMesh(p.Paint);

					for (int k = 0; k < 30; ++k)
					{
						const float t = 0.08f + 0.84f * static_cast<float>(k) / 30.0f;
						Burst(p.Begin + t * 4.0f + 0.07f, SceneryBurst::Smoke, glm::mix(a, b, t) + Up * (4.0f * p.High * t * (1.0f - t)), {}, 1.0f, p.Smoke);
					}

					S.Move(std::move(m));
				}

				Burst(-0.6f, SceneryBurst::Jet, { 0, 12, -30 }, { 0, 0, 45 }, 0.6f);

				// The old aqueduct's broken ends stand on both sides.
				for (const float side : { -1.0f, 1.0f })
				{
					for (int k = 0; k < 3; ++k)
					{
						// Behind the camera on its side: nothing may pass between it and the car.
						const float clear = side == static_cast<float>(At.Camera) ? 17.0f : 9.0f;
						const float x = side * (Half + clear + 11.0f * static_cast<float>(k));
						const glm::vec3 p = Point(x, 0, At.Gap * 0.5f + 7.0f);

						if (!S.Clear(p, 4.0f))
						{
							continue;
						}

						const glm::mat3 r(At.Right, Up, -At.Forward);
						const float ground = S.Ground(p.x, p.z) - 1.0f;
						const float top = At.Centre.y + 13.0f - (k == 0 ? 3.5f : 0.0f);
						FlatMesh& m = S.Flat(p);
						m.Box({ p.x, (ground + top) * 0.5f, p.z }, { 1.6f, (top - ground) * 0.5f, 1.8f }, r, EnvStucco);
						m.Box({ p.x, top + 0.3f, p.z }, { 2.1f, 0.4f, 2.2f }, r, EnvConcrete);

						if (k > 0)
						{
							constexpr int Bits = 9;

							for (int i = 0; i < Bits; ++i)
							{
								const float a0 = glm::pi<float>() * (static_cast<float>(i) + 0.5f) / Bits;
								const glm::vec3 q = Point(x - side * 5.5f + std::cos(a0) * 4.6f, 0, At.Gap * 0.5f + 7.0f);
								m.Box({ q.x, top + std::sin(a0) * 4.2f + 0.3f, q.z }, { 0.95f, 0.75f, 1.5f }, r * About({ 0, 0, 1 }, a0 + glm::half_pi<float>()), EnvStucco);
							}

							m.Box(Point(x - side * 5.5f, 0, At.Gap * 0.5f + 7.0f) * glm::vec3(1, 0, 1) + Up * (top + 5.7f), { 6.4f, 0.7f, 1.7f }, r, EnvConcrete);
						}
					}
				}
			}

			// --- The airliner -----------------------------------------------------------------------

			void Airliner() const
			{
				// It is there long before the jump: down out of the night behind the cars, over their
				// roofs on the way up the ramp, lowest above the gap, and away over the town.
				constexpr float Begin = -9.0f;
				constexpr float Lasts = 18.0f;
				SceneryMover m = Cued("Airliner", Begin, Lasts,
					[](float t)
					{
						const float s = Begin + t * Lasts;
						const float before = std::max(-s, 0.0f);
						const float after = std::max(s - 0.4f, 0.0f);
						return glm::vec3(7.0f * glm::smoothstep(2.0f, 9.0f, before), 13.0f + 8.6f * std::pow(before, 1.42f) + 2.6f * std::pow(after, 1.75f), 26.0f + 76.0f * s);
					});
				m.Mesh = AirlinerMesh();
				m.Facing = At.Forward;
				S.Move(std::move(m));
				Burst(-3.3f, SceneryBurst::Jet, { 0, 60, -225 }, { 0, -10, 76 }, 1.0f);
				Interstate();
			}

			// --- The train --------------------------------------------------------------------------

			void Train() const
			{
				// The cars come with the railway (SceneryLandmarks): here only what the engine lets off.
				const float roof = -3.6f;

				for (int k = 0; k < 16; ++k)
				{
					Burst(-0.7f + 0.17f * static_cast<float>(k), SceneryBurst::Steam, { 0.0f, roof, 0.0f }, { 0.0f, 5.0f, 0.0f }, 1.5f);
				}

				Burst(-1.7f, SceneryBurst::Horn, { 0, 0, 0 }, {}, 1.0f);
			}
		};
	} // namespace

	void LampText(FlatMesh& mesh, const std::string& text, const glm::vec3& centre, const glm::vec3& right, const glm::vec3& up, float width, float height, int swatch)
	{
		// Five columns a letter, the lowest bit on top.
		static constexpr std::uint8_t Letters[26][5] = { { 0x7E, 0x11, 0x11, 0x11, 0x7E }, { 0x7F, 0x49, 0x49, 0x49, 0x36 }, { 0x3E, 0x41, 0x41, 0x41, 0x22 }, { 0x7F, 0x41, 0x41, 0x22, 0x1C },
			{ 0x7F, 0x49, 0x49, 0x49, 0x41 }, { 0x7F, 0x09, 0x09, 0x09, 0x01 }, { 0x3E, 0x41, 0x49, 0x49, 0x7A }, { 0x7F, 0x08, 0x08, 0x08, 0x7F }, { 0x00, 0x41, 0x7F, 0x41, 0x00 },
			{ 0x20, 0x40, 0x41, 0x3F, 0x01 }, { 0x7F, 0x08, 0x14, 0x22, 0x41 }, { 0x7F, 0x40, 0x40, 0x40, 0x40 }, { 0x7F, 0x02, 0x0C, 0x02, 0x7F }, { 0x7F, 0x04, 0x08, 0x10, 0x7F },
			{ 0x3E, 0x41, 0x41, 0x41, 0x3E }, { 0x7F, 0x09, 0x09, 0x09, 0x06 }, { 0x3E, 0x41, 0x51, 0x21, 0x5E }, { 0x7F, 0x09, 0x19, 0x29, 0x46 }, { 0x46, 0x49, 0x49, 0x49, 0x31 },
			{ 0x01, 0x01, 0x7F, 0x01, 0x01 }, { 0x3F, 0x40, 0x40, 0x40, 0x3F }, { 0x1F, 0x20, 0x40, 0x20, 0x1F }, { 0x3F, 0x40, 0x38, 0x40, 0x3F }, { 0x63, 0x14, 0x08, 0x14, 0x63 },
			{ 0x07, 0x08, 0x70, 0x08, 0x07 }, { 0x61, 0x51, 0x49, 0x45, 0x43 } };
		const float cells = static_cast<float>(text.size()) * 6.0f - 1.0f;

		if (text.empty())
		{
			return;
		}

		const float step = std::min(width / cells, height / 7.0f);
		const glm::mat3 turn(right, up, glm::cross(right, up));

		for (std::size_t k = 0; k < text.size(); ++k)
		{
			if (text[k] < 'A' || text[k] > 'Z')
			{
				continue;
			}

			for (int x = 0; x < 5; ++x)
			{
				const int bits = Letters[text[k] - 'A'][x];

				// One bar for each run of lamps.
				for (int y = 0; y < 7; ++y)
				{
					int run = 0;

					while (y + run < 7 && (bits >> (y + run)) & 1)
					{
						++run;
					}

					if (run > 0)
					{
						const float px = (static_cast<float>(k) * 6.0f + static_cast<float>(x) + 0.5f - cells * 0.5f) * step;
						const float py = (3.5f - static_cast<float>(y) - static_cast<float>(run) * 0.5f) * step;
						mesh.Box(centre + right * px + up * py, { step * 0.47f, step * (static_cast<float>(run) * 0.5f - 0.03f), step * 0.18f }, turn, swatch);
						y += run;
					}
				}
			}
		}
	}

	std::string GetSetPieceName(const std::string& piece)
	{
		if (piece.empty())
		{
			return "Nothing";
		}

		std::string name = piece == "filmset" ? "film Set" : piece;
		name[0] = static_cast<char>(name[0] - 'a' + 'A');
		return name;
	}

	std::vector<std::string> GetSetPieceModels(const Track& track)
	{
		std::map<std::string, int> count;
		std::vector<std::string> out;

		for (const TrackStunt& stunt : track.GetStunts())
		{
			const int number = ++count[stunt.Piece];
			out.push_back("SetPieces/" + GetSetPieceName(stunt.Piece) + (number > 1 ? " " + std::to_string(number) : ""));
		}

		return out;
	}

	int BuildSetPieces(const Track& track, PropSink& sink)
	{
		using Make = void (*)(const Show&);
		static const std::map<std::string, Make> makers{
			{ "shark", [](const Show& s) { s.Shark(); } },
			{ "kraken", [](const Show& s) { s.Kraken(); } },
			{ "avalanche", [](const Show& s) { s.Avalanche(); } },
			{ "dragon", [](const Show& s) { s.Dragon(); } },
			{ "inferno", [](const Show& s) { s.Inferno(); } },
			{ "filmset", [](const Show& s) { s.FilmSet(); } },
			{ "saws", [](const Show& s) { s.Saws(); } },
			{ "circus", [](const Show& s) { s.Circus(); } },
			{ "airliner", [](const Show& s) { s.Airliner(); } },
			{ "train", [](const Show& s) { s.Train(); } },
		};
		const std::vector<std::string> models = GetSetPieceModels(track);
		int index = 0;

		for (const TrackStunt& stunt : track.GetStunts())
		{
			const auto maker = makers.find(stunt.Piece);

			if (maker == makers.end())
			{
				sink.Fault("the jump over a gap shows nothing (\"piece\": \"" + stunt.Piece + "\")");
			}
			else
			{
				if (sink.Into)
				{
					sink.Into(models[static_cast<std::size_t>(index)], stunt.Centre, std::atan2(-stunt.Forward.x, -stunt.Forward.z), -1);
				}

				const Show show{ track, stunt, index, sink, stunt.HalfWidth };
				show.Ends(stunt.Piece == "kraken" || stunt.Piece == "avalanche" || stunt.Piece == "circus" || stunt.Piece == "airliner" || stunt.Piece == "shark");
				maker->second(show);

				if (sink.Into)
				{
					sink.Into({}, {}, 0.0f, -1);
				}
			}

			++index;
		}

		if (index == 0)
		{
			sink.Fault("this route has no stunt jump");
		}

		return index;
	}

} // namespace TakedownRush
