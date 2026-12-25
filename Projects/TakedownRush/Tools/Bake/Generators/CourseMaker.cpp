#include "Tools/Bake/Generators/CourseMaker.h"

#include "Engine/Runtime/Procedural/UvMesh.h"
#include "Racing/CourseFile.h"
#include "Racing/TrackScenery.h"
#include "Tools/Bake/Generators/ClipCheck.h"
#include "Tools/Bake/Generators/DriveCheck.h"
#include "Tools/Bake/Generators/FlickerCheck.h"
#include "Tools/Bake/Generators/Tunnels.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <set>
#include <utility>

namespace TakedownRush
{

	namespace
	{

		constexpr float ChunkSize = 192.0f;
		constexpr float TunnelHeight = 7.0f;

		std::int64_t ChunkKey(const glm::vec3& p)
		{
			const auto cx = static_cast<std::int64_t>(std::floor(p.x / ChunkSize));
			const auto cz = static_cast<std::int64_t>(std::floor(p.z / ChunkSize));
			return (cx + 100000) * 1000003 + (cz + 100000);
		}

		// Barrier look by environment.
		enum class BarrierKind
		{
			Jersey,
			Guardrail,
			Stone,
		};

		BarrierKind BarrierFor(Scenery kind)
		{
			switch (kind)
			{
			case Scenery::City:
			case Scenery::Harbor:
			case Scenery::Refinery:
			case Scenery::Freeway:
				return BarrierKind::Jersey;
			case Scenery::Italian:
			case Scenery::Eastern:
				return BarrierKind::Stone;
			default:
				return BarrierKind::Guardrail;
			}
		}

		struct ChunkGeometry
		{
			FlatMesh Flat;
			UvMesh Facade;
			UvMesh Rock;
			UvMesh Leaf;
			UvMesh Sign;
			UvMesh Screen;
			UvMesh Crowd;
			UvMesh Arrows;
		};

	} // namespace

	ThemeGround GroundFor(const TrackTheme& theme)
	{
		switch (theme.Kind)
		{
		case Scenery::City:
			return { GroundKind::Pavement, GroundKind::Grass, GroundKind::Rock, { 1.0f, 1.0f, 1.0f }, 6.0f };
		case Scenery::Harbor:
			return { GroundKind::Pavement, GroundKind::Gravel, GroundKind::Rock, { 0.7f, 0.72f, 0.74f }, 6.0f };
		case Scenery::Canyon:
			return { GroundKind::Sand, GroundKind::Dirt, GroundKind::RedRock, { 1.0f, 0.88f, 0.75f }, 10.0f };
		case Scenery::Alpine:
			return { GroundKind::Grass, GroundKind::Snow, GroundKind::Rock, { 0.86f, 0.9f, 0.93f }, 8.0f };
		case Scenery::Eastern:
			return { GroundKind::Pavement, GroundKind::Grass, GroundKind::Rock, { 0.78f, 0.74f, 0.72f }, 5.0f };
		case Scenery::Tropical:
			return { GroundKind::Grass, GroundKind::Sand, GroundKind::Rock, { 1.05f, 1.1f, 0.9f }, 8.0f };
		case Scenery::Refinery:
			return { GroundKind::Dirt, GroundKind::Gravel, GroundKind::Rock, { 1.0f, 0.88f, 0.75f }, 8.0f };
		case Scenery::Forest:
			return { GroundKind::Grass, GroundKind::Dirt, GroundKind::Rock, { 0.85f, 1.0f, 0.85f }, 8.0f };
		case Scenery::Italian:
			return { GroundKind::Grass, GroundKind::DryGrass, GroundKind::Rock, { 1.05f, 1.0f, 0.82f }, 8.0f };
		case Scenery::Freeway:
			return { GroundKind::DryGrass, GroundKind::Gravel, GroundKind::Rock, { 0.7f, 0.75f, 0.7f }, 8.0f };
		}

		return {};
	}

	const CourseMaker::Cell& CourseMaker::CellAt(float x, float z) const
	{
		const int ix = std::clamp(static_cast<int>(std::round((x - fieldOrigin.x) / fieldCell)), 0, fieldW - 1);
		const int iz = std::clamp(static_cast<int>(std::round((z - fieldOrigin.y) / fieldCell)), 0, fieldH - 1);
		return field[static_cast<std::size_t>(iz * fieldW + ix)];
	}

	namespace
	{

		glm::mat3 TurnOf(float yaw) { return glm::mat3_cast(glm::angleAxis(yaw, glm::vec3(0, 1, 0))); }

		// From the world into the space of something that stands at `at`.
		void MoveHome(FlatMesh& mesh, const glm::vec3& at, float yaw)
		{
			mesh.Transform(glm::mat4(glm::transpose(TurnOf(yaw))) * glm::translate(glm::mat4(1.0f), -at));
		}

		void MoveHome(UvMesh& mesh, const glm::vec3& at, float yaw)
		{
			const glm::mat3 back = glm::transpose(TurnOf(yaw));

			for (UvMesh::Vertex& vertex : mesh.Vertices())
			{
				vertex.Position = back * (vertex.Position - at);
				vertex.Normal = back * vertex.Normal;
			}
		}

		// And back out to where it stands.
		void MoveOut(FlatMesh& mesh, const glm::vec3& at, float yaw, float scale)
		{
			mesh.Transform(glm::translate(glm::mat4(1.0f), at) * glm::mat4(TurnOf(yaw)) * glm::scale(glm::mat4(1.0f), glm::vec3(scale)));
		}

		void MoveOut(UvMesh& mesh, const glm::vec3& at, float yaw, float scale)
		{
			const glm::mat3 turn = TurnOf(yaw);

			for (UvMesh::Vertex& vertex : mesh.Vertices())
			{
				vertex.Position = at + turn * vertex.Position * scale;
				vertex.Normal = turn * vertex.Normal;
			}
		}

		// The chunk's meshes, handed over one by one.
		template <typename F> void TakeApart(ChunkGeometry& part, F&& add)
		{
			UvMesh none;
			add("Props", none, part.Flat, MatProps);
			FlatMesh flat;
			add("Facade", part.Facade, flat, MatFacade);
			add("Rock", part.Rock, flat, MatRock);
			add("Foliage", part.Leaf, flat, MatFoliage);
			add("Signs", part.Sign, flat, MatSigns);
			add("Screens", part.Screen, flat, MatScreens);
			add("Arrows", part.Arrows, flat, MatArrows);
			add("Crowd", part.Crowd, flat, MatPeople);
		}

		// A sink for one thing alone, on ground a little below it.
		PropSink SinkFor(ChunkGeometry& part)
		{
			PropSink sink;
			sink.Flat = [&part](const glm::vec3&) -> FlatMesh& { return part.Flat; };
			sink.Facade = [&part](const glm::vec3&) -> UvMesh& { return part.Facade; };
			sink.Rock = [&part](const glm::vec3&) -> UvMesh& { return part.Rock; };
			sink.Leaf = [&part](const glm::vec3&) -> UvMesh& { return part.Leaf; };
			sink.Sign = [&part](const glm::vec3&) -> UvMesh& { return part.Sign; };
			sink.Screen = [&part](const glm::vec3&) -> UvMesh& { return part.Screen; };
			sink.Crowd = [&part](const glm::vec3&) -> UvMesh& { return part.Crowd; };
			sink.Move = [](SceneryMover&&) {};
			sink.Burst = [](const SceneryBurst&) {};
			sink.WaterLevel = [](float, float) { return -1e9f; };
			sink.Fault = [](const std::string&) {};
			sink.Parked = [](const glm::vec3&, float) {};
			sink.Fire = [](const glm::vec4&) {};
			sink.Light = [](const glm::vec3&, const glm::vec3&, float, float) { return true; };
			sink.Ground = [](float, float) { return -4.5f; };
			sink.Clear = [](const glm::vec3&, float) { return true; };
			return sink;
		}

		CourseData::Parked ParkedAt(const glm::vec3& p, float yaw)
		{
			static const BodyStyle styles[] = { BodyStyle::Sedan, BodyStyle::Hatch, BodyStyle::Van, BodyStyle::Sedan, BodyStyle::Pickup, BodyStyle::Taxi, BodyStyle::Coupe };
			const std::uint32_t pick = static_cast<std::uint32_t>(std::abs(p.x * 13.7f + p.z * 7.3f));
			return { p, yaw, styles[pick % std::size(styles)], static_cast<int>(pick / 7u % 97u) };
		}

		// What comes with a prop besides its shape, as it is at the origin.
		struct Attached
		{
			std::vector<CourseData::Lamp> Lamps;
			std::vector<SceneryMover> Movers;
			std::vector<glm::vec4> Parked; // xyz and yaw.
			std::vector<glm::vec4> Fires;
			bool Moves = false; // Its movers' meshes have been handed over.
		};

		bool IsSame(const FlatMesh& a, const FlatMesh& b)
		{
			return std::equal(a.Vertices().begin(), a.Vertices().end(), b.Vertices().begin(), b.Vertices().end(),
				[](const auto& x, const auto& y) { return x.Swatch == y.Swatch && glm::distance(x.Position, y.Position) < 0.002f; });
		}

		CourseData::Mover MakeMover(const SceneryMover& mover, const std::string& file, const std::string& node)
		{
			CourseData::Mover made;
			made.What = mover;
			made.What.Path.clear();
			made.File = file;
			made.Node = node;
			made.Line = mover.Cue >= 0 ? mover.Path : SmoothPath(mover.Path, mover.Closed, 6.0f);

			if (mover.Closed && !made.Line.empty())
			{
				made.Line.push_back(made.Line.front());
			}

			float along = 0.0f;

			for (std::size_t k = 0; k < made.Line.size(); ++k)
			{
				along += k > 0 ? glm::length(made.Line[k] - made.Line[k - 1]) : 0.0f;
				made.Along.push_back(along);
			}

			return made;
		}

	} // namespace

	std::vector<CourseMaker::Shape> MakeProp(const PropModel& prop)
	{
		ChunkGeometry part;
		PropSink sink = SinkFor(part);
		const glm::vec3 at = prop.At();
		prop.Make(sink, at);
		std::vector<CourseMaker::Shape> shapes;
		TakeApart(part,
			[&](const char* name, UvMesh& uv, FlatMesh& flat, std::size_t material)
			{
				if (!uv.Empty() || flat.TriangleCount() > 0)
				{
					MoveHome(uv, at, 0.0f);
					MoveHome(flat, at, 0.0f);
					shapes.push_back({ prop.Name, name, std::move(uv), std::move(flat), material });
				}
			});
		return shapes;
	}

	bool CourseMaker::InWater(float x, float z, float margin) const
	{
		return WaterDistance(track->GetDesign(), x, z) < margin;
	}

	void CourseMaker::Make(const Track& t, Part part, const CourseMaker* place)
	{
		track = &t;
		kind = t.GetTheme().Kind;
		shapes.clear();
		stood.clear();
		data = {};
		stats = {};
		faults.clear();
		const TrackTheme& theme = t.GetTheme();
		const std::uint32_t seed = theme.Seed;
		BuildField(t);
		land = place ? place->land : &own;
		const ThemeGround ground = GroundFor(theme);
		std::string model; // Which one the geometry goes into.
		int counter = 0;
		// Where two roads run as one, one of them builds the edge (both have its collider).
		const auto built = [&](int pi, const glm::vec3& e, bool wall)
		{
			for (int q = 0; q < pi; ++q)
			{
				const TrackPath& other = t.GetPath(q);
				const TrackLocation on = t.LocateNear(q, e);

				if (!on.Valid || std::abs(on.Height) > 0.4f)
				{
					continue;
				}

				const TrackSample& there = other.Samples[static_cast<std::size_t>(on.Index)];

				if (std::abs(std::abs(on.Lateral) - there.HalfWidth) < (wall ? 0.25f : 0.6f) && !(wall && (there.Flags & (on.Lateral > 0.0f ? TrackNoWallRight : TrackNoWallLeft))))
				{
					return true;
				}
			}

			return false;
		};
		const auto add = [&](const std::string& to, const std::string& name, UvMesh&& uv, FlatMesh&& flat, std::size_t material)
		{
			if (uv.Empty() && flat.TriangleCount() == 0)
			{
				return;
			}

			stats.Triangles += static_cast<int>(uv.TriangleCount() + flat.TriangleCount());
			shapes.push_back({ to, name + " " + std::to_string(++counter), std::move(uv), std::move(flat), material });
			uv = UvMesh();
			flat = FlatMesh();
		};
		const auto addUv = [&](const std::string& name, UvMesh& mesh, std::size_t material) { add(model, name, std::move(mesh), {}, material); };
		const auto staticHull = [&](const glm::vec3& centre, std::vector<glm::vec3> points, std::uint32_t layer, std::uint64_t tag, bool wall)
		{
			data.Colliders.push_back({ centre, glm::vec3(0.0f), std::move(points), layer, tag, wall });
		};
		const CourseExtras extras = PlaceExtras(t);
		faults.insert(faults.end(), extras.Faults.begin(), extras.Faults.end());

		// --- Road, barriers and tunnels per path -----------------------------------------------
		const BarrierKind barrier = BarrierFor(kind);
		// A model that stands somewhere is one piece; what lies all over the course is cut into chunks.
		struct Home
		{
			bool Whole = false;
			glm::vec3 At{ 0.0f };
			float Yaw = 0.0f;
			std::size_t Stands = 0; // In `stood`.
		};
		std::map<std::string, Home> homes;
		std::map<std::pair<std::string, std::int64_t>, ChunkGeometry> chunks;
		const auto chunk = [&](const glm::vec3& p) -> ChunkGeometry& { return chunks[{ model, homes[model].Whole ? 0 : ChunkKey(p) }]; };
		int lights = 0;
		// Which of the place's are lit is for the race to say (CourseProps).
		const int most = part == Part::Place ? std::numeric_limits<int>::max() : MostLamps(theme.Night);
		const auto addLight = [&](const glm::vec3& position, const glm::vec3& color, float intensity, float range)
		{
			if (lights >= most)
			{
				return false;
			}

			++lights;

			if (const Home& home = homes[model]; home.Whole && part == Part::Place)
			{
				Stood& owner = stood[home.Stands];
				owner.Lamps.push_back({ glm::transpose(TurnOf(owner.Yaw)) * (position - owner.At), color, intensity, range });
			}
			else
			{
				data.Lamps.push_back({ position, color, intensity, range });
			}

			return true;
		};
		model = part == Part::Place ? "Dressing" : "Road";

		for (int pi = 0; pi < t.GetRoadCount(); ++pi)
		{
			const TrackPath& path = t.GetPath(pi);
			const auto& samples = path.Samples;
			const int n = static_cast<int>(samples.size());
			const int last = path.Closed ? n : n - 1;
			constexpr float lift = 0.0f;
			const float usual = t.GetUsualHalfWidth();
			const bool way = pi > 0 && pi <= 3 && !path.Shut && path.Style != WayStyle::Street;
			const std::size_t material = way ? MatWays + static_cast<std::size_t>(path.Style) : pi == 0 || path.Shut ? MatRoad : MatBranch;
			const auto at = [&](int i) -> const TrackSample&
			{
				return samples[static_cast<std::size_t>(((i % n) + n) % n)];
			};
			const auto isTunnel = [&](int i)
			{
				return (at(i).Flags & TrackTunnel) != 0;
			};
			// Against a cliff the outer side is a gallery: pillars, and the view between them.
			const auto isGallery = [&](int i, float side)
			{
				const float corner = pi == 0 ? t.CornerAt(at(i).Distance) : 0.0f;
				return pi == 0 && theme.Kind != Scenery::Tropical && ZoneAt(t.GetDesign(), corner, -side) == ZoneKind::Cliff && ZoneAt(t.GetDesign(), corner, side) != ZoneKind::Cliff;
			};

			// Road surface (chunks of 40 samples), the kerb verge and a skirt down to the ground.
			UvMesh road;
			UvMesh verge;
			int inChunk = 0;

			for (int i = 0; i < last; ++i)
			{
				const TrackSample& a = at(i);
				const TrackSample& b = at(i + 1);
				const float va = a.Distance / RoadRepeat;
				float vb = b.Distance / RoadRepeat;

				if (vb < va)
				{
					vb = va + path.Spacing / RoadRepeat; // Across the loop's seam.
				}

				// Only what is its own: where it runs into the main road that road is drawn.
				const glm::vec3 la = a.Position + a.Right * a.OpenLeft;
				const glm::vec3 ra = a.Position + a.Right * a.OpenRight;
				const glm::vec3 lb = b.Position + b.Right * b.OpenLeft;
				const glm::vec3 rb = b.Position + b.Right * b.OpenRight;
				const auto u = [](const TrackSample& s, float side) { return 0.5f + 0.5f * side / s.HalfWidth; };

				if ((a.Flags & b.Flags & TrackGap) == 0 && std::max(a.OpenRight - a.OpenLeft, b.OpenRight - b.OpenLeft) > 0.05f)
				{
					// Counter-clockwise from above: left-a, right-a... forward is -Z-ish; order la, lb, rb, ra.
					constexpr float Tile = 4.0f; // Of paving, boards and dirt.
					const float slope = (b.Position.y - a.Position.y) / path.Spacing;

					if (way && path.Style == WayStyle::Stairs && std::abs(slope) > 0.03f && a.OpenRight - a.OpenLeft > a.HalfWidth * 1.9f)
					{
						// Steps, half above and half below the slope the cars drive on.
						constexpr int Steps = 2;
						const float rise = slope * path.Spacing / static_cast<float>(Steps);
						const glm::vec3 forward = glm::normalize(glm::vec3(a.Forward.x, 0.0f, a.Forward.z));

						for (int k = 0; k < Steps; ++k)
						{
							const float t0 = static_cast<float>(k) / Steps;
							const float t1 = static_cast<float>(k + 1) / Steps;
							const glm::vec3 half(0.0f, rise * 0.5f, 0.0f);
							const glm::vec3 l0 = glm::mix(la, lb, t0);
							const glm::vec3 r0 = glm::mix(ra, rb, t0);
							const glm::vec3 l1 = glm::mix(la, lb, t1);
							const glm::vec3 r1 = glm::mix(ra, rb, t1);
							const float w = 2.0f * a.HalfWidth / Tile;
							const float d0 = (a.Distance + path.Spacing * t0) / Tile;
							const float d1 = (a.Distance + path.Spacing * t1) / Tile;
							road.Quad(l0 + half, l1 - half, r1 - half, r0 + half, { 0.0f, -d0 }, { 0.0f, -d1 }, { w, -d1 }, { w, -d0 }, a.Up);
							road.Quad(l0 - half, r0 - half, r0 + half, l0 + half, { 0.0f, 0.0f }, { w, 0.0f }, { w, 0.05f }, { 0.0f, 0.05f }, rise > 0.0f ? -forward : forward);
							// A pale edge on every step, so they read as steps at speed.
							const float edge = rise > 0.0f ? 1.0f : -1.0f;
							const glm::vec3 nose = (rise > 0.0f ? l0 + r0 : l1 + r1) * 0.5f + glm::vec3(0.0f, std::abs(rise) * 0.5f, 0.0f) + forward * edge * 0.13f;
							chunk(nose).Flat.Box(nose, { glm::length(r0 - l0) * 0.5f - 0.05f, 0.012f, 0.12f }, Basis(a.Right, a.Up), EnvStucco);
						}
					}
					else if (way)
					{
						road.Quad(la, lb, rb, ra, { a.OpenLeft / Tile, -a.Distance / Tile }, { b.OpenLeft / Tile, -b.Distance / Tile }, { b.OpenRight / Tile, -b.Distance / Tile }, { a.OpenRight / Tile, -a.Distance / Tile }, a.Up);
					}
					else if (pi > 0 || (std::abs(a.HalfWidth - usual) < 0.01f && std::abs(b.HalfWidth - usual) < 0.01f))
					{
						road.Quad(la, lb, rb, ra, { u(a, a.OpenLeft), -va }, { u(b, b.OpenLeft), -vb }, { u(b, b.OpenRight), -vb }, { u(a, a.OpenRight), -va }, a.Up);
					}
					else
					{
						// Wider or narrower here: the lanes keep their width, and what is over is shoulder.
						const auto across = [&](const TrackSample& s, float lateral) { return s.Position + s.Right * lateral; };
						const auto along = [&](float lateral) { return std::clamp(0.5f + 0.5f * lateral / usual, 0.004f, 0.996f); };
						const float cuts[4] = { -1e9f, -usual, usual, 1e9f };

						for (int k = 0; k < 3; ++k)
						{
							const float a0 = std::clamp(cuts[k], a.OpenLeft, a.OpenRight);
							const float a1 = std::clamp(cuts[k + 1], a.OpenLeft, a.OpenRight);
							const float b0 = std::clamp(cuts[k], b.OpenLeft, b.OpenRight);
							const float b1 = std::clamp(cuts[k + 1], b.OpenLeft, b.OpenRight);

							if (std::max(a1 - a0, b1 - b0) > 0.001f)
							{
								road.Quad(across(a, a0), across(b, b0), across(b, b1), across(a, a1), { along(a0), -va }, { along(b0), -vb }, { along(b1), -vb }, { along(a1), -va }, a.Up);
							}
						}
					}
				}

				for (const float side : { -1.0f, 1.0f })
				{
					// No kerb over a gap, nor along the edge that lies in the main road.
					if ((a.Flags & b.Flags & TrackGap) || (side > 0.0f ? a.OpenRight < a.HalfWidth - 0.1f || b.OpenRight < b.HalfWidth - 0.1f : a.OpenLeft > 0.1f - a.HalfWidth || b.OpenLeft > 0.1f - b.HalfWidth) ||
						a.OpenRight - a.OpenLeft < 0.1f)
					{
						continue;
					}

					// Where two roads run into each other the kerb of one would be paved across the lanes
					// of the other.
					const std::uint16_t open = side > 0.0f ? TrackNoWallRight | TrackArrowsRight : TrackNoWallLeft | TrackArrowsLeft;

					if ((a.Flags & open) && (b.Flags & open))
					{
						const auto onRoad = [&](const TrackSample& s, float out)
						{
							const glm::vec3 point = s.Position + s.Right * side * (s.HalfWidth + out);

							for (int q = 0; q < t.GetRoadCount(); ++q)
							{
								const auto& samples = t.GetPath(q).Samples;

								if (q == pi)
								{
									continue;
								}

								const TrackLocation on = t.LocateNear(q, point);

								if (on.Valid && std::abs(on.Height) < 1.0f && std::abs(on.Lateral) < samples[static_cast<std::size_t>(on.Index)].HalfWidth && on.Along > 0.5f && (q == 0 || on.Along < t.GetPath(q).Length - 0.5f))
								{
									return true;
								}
							}

							return false;
						};

						if (onRoad(a, 1.2f) && onRoad(b, 1.2f))
						{
							continue;
						}
					}

					const TrackSample& s0 = a;
					const TrackSample& s1 = b;
					// Another road has this edge already; where it takes over, this one dips under it.
					const auto had = [&](const TrackSample& s) { return pi > 0 && built(pi, s.Position + s.Right * side * s.HalfWidth, false); };
					const bool had0 = had(s0);
					const bool had1 = had(s1);

					if (had0 && had1)
					{
						continue;
					}

					const glm::vec3 e0 = s0.Position + s0.Right * side * s0.HalfWidth - s0.Up * (had0 ? 0.4f : 0.0f);
					const glm::vec3 e1 = s1.Position + s1.Right * side * s1.HalfWidth - s1.Up * (had1 ? 0.4f : 0.0f);
					const glm::vec3 o0 = e0 + glm::normalize(glm::vec3(s0.Right.x, 0, s0.Right.z)) * side * 2.2f - glm::vec3(0, 0.25f, 0);
					const glm::vec3 o1 = e1 + glm::normalize(glm::vec3(s1.Right.x, 0, s1.Right.z)) * side * 2.2f - glm::vec3(0, 0.25f, 0);
					// Down into the ground, however far that is; a bridge has the edge of its deck.
					const auto foot = [&](const TrackSample& s, const glm::vec3& o)
					{
						const glm::vec3 beyond = o + glm::normalize(glm::vec3(s.Right.x, 0, s.Right.z)) * side * 1.5f;
						return s.Flags & TrackBridge ? 1.3f : std::max(3.0f, o.y - std::min(GroundHeight(beyond.x, beyond.z), GroundHeight(o.x, o.z)) + 1.5f);
					};
					const glm::vec3 d0 = o0 - glm::vec3(0, foot(s0, o0), 0);
					const glm::vec3 d1 = o1 - glm::vec3(0, foot(s1, o1), 0);

					const float u0 = s0.Distance / 4.0f;
					const float u1 = u0 + glm::length(e1 - e0) / 4.0f;

					if (side > 0.0f)
					{
						verge.Quad(e0, e1, o1, o0, { u0, 0.0f }, { u1, 0.0f }, { u1, 0.5f }, { u0, 0.5f }, s0.Up);
						verge.Quad(o0, o1, d1, d0, { u0, 0.1f }, { u1, 0.1f }, { u1, 0.8f }, { u0, 0.8f }, s0.Right * side);
					}
					else
					{
						verge.Quad(e1, e0, o0, o1, { u1, 0.0f }, { u0, 0.0f }, { u0, 0.5f }, { u1, 0.5f }, s0.Up);
						verge.Quad(o1, o0, d0, d1, { u1, 0.1f }, { u0, 0.1f }, { u0, 0.8f }, { u1, 0.8f }, s0.Right * side);
					}
				}

				if ((a.Flags & b.Flags & TrackBridge) && !((a.Flags | b.Flags) & TrackGap))
				{
					const auto edge = [&](const TrackSample& s, float side)
					{
						return s.Position + s.Right * side * s.HalfWidth + glm::normalize(glm::vec3(s.Right.x, 0, s.Right.z)) * side * 2.2f - glm::vec3(0, 1.5f, 0);
					};
					verge.Quad(edge(a, -1.0f), edge(a, 1.0f), edge(b, 1.0f), edge(b, -1.0f), { 0, a.Distance / 4.0f }, { 5, a.Distance / 4.0f }, { 5, a.Distance / 4.0f + 0.5f },
						{ 0, a.Distance / 4.0f + 0.5f }, glm::vec3(0, -1, 0));

					if (i % 13 == 6)
					{
						// A pier: a crosshead on two columns, down to the bed.
						const glm::vec3 across = glm::normalize(glm::vec3(a.Right.x, 0, a.Right.z));
						const glm::vec3 head = a.Position - glm::vec3(0, 2.2f, 0);
						FlatMesh& m = chunk(head).Flat;
						m.Box(head, { a.HalfWidth + 1.4f, 0.7f, 0.9f }, Basis(across, glm::vec3(0, 1, 0)), EnvConcrete);

						for (const float side : { -0.62f, 0.62f })
						{
							const glm::vec3 column = head + across * side * a.HalfWidth;
							const float bed = GroundHeight(column.x, column.z) - 1.5f;
							const float tall = std::max(head.y - 0.6f - bed, 0.5f) * 0.5f;
							m.Cylinder({ column.x, bed + tall, column.z }, { 0, 1, 0 }, 1.0f, tall, 14, EnvConcrete, EnvConcrete);
						}
					}
				}

				if (++inChunk >= 40 || i == last - 1)
				{
					addUv(pi == 0 ? "Road" : "Branch", road, material);
					addUv("Verge", verge, MatConcrete);
					road = UvMesh();
					verge = UvMesh();
					inChunk = 0;
				}

				// Collider: a slab under the road every two samples. Nobody gets onto a shut road.
				if (i % 2 == 0 && !path.Shut)
				{
					// Right up to the lip of a gap and from its far edge on: one sample there, if two reach over.
					int from = i;
					int to = path.Closed ? i + 2 : std::min(i + 2, n - 1);
					from += (at(from).Flags & TrackGap) && !(at(from + 1).Flags & TrackGap) ? 1 : 0;
					to -= (at(to).Flags & TrackGap) && !(at(to - 1).Flags & TrackGap) ? 1 : 0;
					const TrackSample& a = at(from);
					const TrackSample& c = at(std::max(to, from));
					const glm::vec3 along = c.Position - a.Position;
					const float len = glm::length(along);
					const bool own = std::max(a.OpenRight - a.OpenLeft, c.OpenRight - c.OpenLeft) > 0.05f;

					if (len > 0.1f && own && !((a.Flags | c.Flags) & TrackGap))
					{
						// A hull through the road's own corners at both ends: neighbouring slabs share
						// their edges exactly, so there is no lip where the road banks or crests
						// (tilted boxes left centimetre steps that caught the cars and threw them up).
						const glm::vec3 centre = (a.Position + c.Position) * 0.5f;
						std::vector<glm::vec3> points;
						points.reserve(8);

						for (const TrackSample* s : { &a, &c })
						{
							for (const float side : { -1.0f, 1.0f })
							{
								// A shoulder of 2 m past the edge. The edge that lies in the main road reaches
								// a little way under it instead, a hair lower: no slot and no lip.
								const float edge = side > 0.0f ? s->OpenRight : s->OpenLeft;
								const bool joined = std::abs(edge - side * s->HalfWidth) > 0.05f;
								const glm::vec3 corner = s->Position - centre + s->Right * (edge + side * (joined ? 0.6f : 2.0f)) - s->Up * (joined ? 0.02f : 0.0f);
								points.push_back(corner);
								// Chamfered sides and ends: the bottom reaches 2.5 m past the top, so where two
								// slabs overlap any leftover lip is an 18 degree ramp the car rides over, not a
								// vertical face that stops it dead.
								const glm::vec3 outward = s->Right * side * 2.5f + along / len * (s == &a ? -2.5f : 2.5f);
								points.push_back(corner + outward - s->Up * 0.8f);
							}
						}

						staticHull(centre, points, RaceLayers::Road, RaceTags::Road | static_cast<std::uint64_t>(pi), false);
					}
				}
			}

			// Barriers: visual runs and tall invisible colliders.
			for (const float side : { -1.0f, 1.0f })
			{
				const std::uint16_t noWall = side > 0.0f ? TrackNoWallRight : TrackNoWallLeft;
				UvMesh concrete;
				UvMesh shell; // Of tunnels.
				const TunnelStyle tunnelStyle = TunnelStyleFor(theme.Kind);
				const std::vector<glm::vec3> lining = TunnelProfile(samples.front().HalfWidth);
				int run = 0;

				for (int i = 0; i < last; ++i)
				{
					const TrackSample& a = at(i);
					const TrackSample& b = at(i + 1);

					if ((a.Flags & noWall) || (b.Flags & noWall))
					{
						continue;
					}

					const std::uint16_t arrows = side > 0.0f ? TrackArrowsRight : TrackArrowsLeft;
					const bool shutOff = (a.Flags & arrows) && (b.Flags & arrows);
					const glm::vec3 ra = glm::normalize(glm::vec3(a.Right.x, 0, a.Right.z)) * side;
					const glm::vec3 rb = glm::normalize(glm::vec3(b.Right.x, 0, b.Right.z)) * side;
					const glm::vec3 ea = a.Position + a.Right * side * a.HalfWidth + a.Up * lift;
					const glm::vec3 eb = b.Position + b.Right * side * b.HalfWidth + b.Up * lift;
					const float u0 = a.Distance / 4.0f;
					const float u1 = u0 + glm::length(eb - ea) / 4.0f;
					const bool tunnelHere = isTunnel(i);

					const bool twice = pi > 0 && !tunnelHere && built(pi, ea, true) && built(pi, eb, true);

					const bool gallery = tunnelHere && isGallery(i, side);

					if (tunnelHere)
					{
						// A clean concrete box: the wall inside, the wall outside down into the ground, and
						// a parapet round a flat roof.
						constexpr float Thick = 1.1f;
						constexpr float Parapet = 1.0f;
						const glm::vec3 up(0, 1, 0);
						const auto line = [&](const glm::vec3& e, const glm::vec3& r, float out, float y) { return e + r * out + up * y; };
						const glm::vec3 oa = line(ea, ra, 0.6f + Thick, 0.0f);
						const glm::vec3 ob = line(eb, rb, 0.6f + Thick, 0.0f);
						const float footA = std::max(ea.y - GroundHeight(oa.x, oa.z), 0.0f) + 2.0f;
						const float footB = std::max(eb.y - GroundHeight(ob.x, ob.z), 0.0f) + 2.0f;

						if (!gallery)
						{
							// The arched lining.
							for (int k = 0; k + 1 < static_cast<int>(lining.size()); ++k)
							{
								const auto point = [&](const glm::vec3& e, const glm::vec3& r, int sample, int q)
								{
									const glm::vec3& p = lining[static_cast<std::size_t>(q)];
									const int numbered = (((sample % n) + n) % n) * 2 + (side > 0.0f ? 1 : 0);
									return line(e, r, 0.6f - p.x - TunnelBulge(tunnelStyle, numbered, q), p.y);
								};
								const auto normal = [&](const glm::vec3& r, int q)
								{
									const glm::vec2 before(lining[static_cast<std::size_t>(std::max(q - 1, 0))]);
									const glm::vec2 after(lining[std::min(static_cast<std::size_t>(q + 1), lining.size() - 1)]);
									const glm::vec2 way = glm::normalize(after - before);
									return -r * way.y - up * way.x;
								};
								const float vk = lining[static_cast<std::size_t>(k)].z;
								const float vq = lining[static_cast<std::size_t>(k + 1)].z;
								const float t0 = a.Distance / TunnelBay;
								const float t1 = t0 + glm::length(eb - ea) / TunnelBay;
								const UvMesh::Vertex p0{ point(ea, ra, i, k), normal(ra, k), { t0, vk } };
								const UvMesh::Vertex p1{ point(eb, rb, i + 1, k), normal(rb, k), { t1, vk } };
								const UvMesh::Vertex p2{ point(eb, rb, i + 1, k + 1), normal(rb, k + 1), { t1, vq } };
								const UvMesh::Vertex p3{ point(ea, ra, i, k + 1), normal(ra, k + 1), { t0, vq } };

								if (side > 0.0f)
								{
									shell.QuadSmooth(p1, p0, p3, p2);
								}
								else
								{
									shell.QuadSmooth(p0, p1, p2, p3);
								}
							}

							concrete.Quad(oa - up * footA, ob - up * footB, ob + up * (TunnelHeight + Parapet), oa + up * (TunnelHeight + Parapet), { u0, (TunnelHeight + footA) / 4.0f },
								{ u1, (TunnelHeight + footB) / 4.0f }, { u1, 0.0f }, { u0, 0.0f }, ra);
						}
						else
						{
							// A deep beam on pillars.
							for (const float out : { 0.6f, 0.6f + Thick })
							{
								concrete.Quad(line(ea, ra, out, TunnelHeight - 0.9f), line(eb, rb, out, TunnelHeight - 0.9f), line(eb, rb, out, TunnelHeight + Parapet),
									line(ea, ra, out, TunnelHeight + Parapet), { u0, 0.45f }, { u1, 0.45f }, { u1, 0.0f }, { u0, 0.0f }, out < 1.0f ? -ra : ra);
							}

							concrete.Quad(line(ea, ra, 0.6f, TunnelHeight - 0.9f), line(eb, rb, 0.6f, TunnelHeight - 0.9f), line(eb, rb, 0.6f + Thick, TunnelHeight - 0.9f),
								line(ea, ra, 0.6f + Thick, TunnelHeight - 0.9f), { u0, 0.0f }, { u1, 0.0f }, { u1, 0.25f }, { u0, 0.25f }, -up);

							if (i % 4 == 0)
							{
								const float top = TunnelHeight - 0.88f; // Just into the beam, whose faces are flush with it.
								const float tall = (top + footA) * 0.5f;
								concrete.Box(line(ea, ra, 0.6f + Thick * 0.5f, top - tall), { Thick * 0.5f, tall, 0.55f }, Basis(ra, up), 4.0f, glm::vec2(0.0f), glm::vec2(1.0f), false);
							}
						}

						// The parapet's top and inner face.
						concrete.Quad(line(ea, ra, 0.6f, TunnelHeight + Parapet), line(eb, rb, 0.6f, TunnelHeight + Parapet), line(eb, rb, 0.6f + Thick, TunnelHeight + Parapet),
							line(ea, ra, 0.6f + Thick, TunnelHeight + Parapet), { u0, 0.0f }, { u1, 0.0f }, { u1, 0.2f }, { u0, 0.2f }, up);

						if (!gallery) // A gallery's beam has that face already.
						{
							concrete.Quad(line(ea, ra, 0.6f, TunnelHeight + 0.5f), line(eb, rb, 0.6f, TunnelHeight + 0.5f), line(eb, rb, 0.6f, TunnelHeight + Parapet), line(ea, ra, 0.6f, TunnelHeight + Parapet),
								{ u0, 0.1f }, { u1, 0.1f }, { u1, 0.0f }, { u0, 0.0f }, -ra);
						}

						if (side > 0.0f)
						{
							// The ceiling, and the roof over it.
							const glm::vec3 la = a.Position - a.Right * a.HalfWidth - ra * 0.6f;
							const glm::vec3 lb = b.Position - b.Right * b.HalfWidth - rb * 0.6f;
							const glm::vec3 wa = line(ea, ra, 0.6f, 0.0f);
							const glm::vec3 wb = line(eb, rb, 0.6f, 0.0f);
							const bool openLeft = isGallery(i, -1.0f);
							const float inRight = gallery ? 0.0f : lining.back().x + TunnelBulge(tunnelStyle, 1, 0);
							const float inLeft = openLeft ? 0.0f : lining.back().x;
							const float t0 = a.Distance / TunnelBay;
							const float t1 = t0 + glm::length(b.Position - a.Position) / TunnelBay;
							const auto bulge = [&](int sample, int s) { return TunnelBulge(tunnelStyle, (((sample % n) + n) % n) * 2 + s, static_cast<int>(lining.size()) - 1); };
							const glm::vec3 ca = (la + wa) * 0.5f + up * TunnelHeight;
							const glm::vec3 cb = (lb + wb) * 0.5f + up * TunnelHeight;
							const glm::vec3 r0 = wa - ra * (inRight + (gallery ? 0.0f : bulge(i, 1))) + up * TunnelHeight;
							const glm::vec3 r1 = wb - rb * (inRight + (gallery ? 0.0f : bulge(i + 1, 1))) + up * TunnelHeight;
							const glm::vec3 l0 = la + ra * (inLeft + (openLeft ? 0.0f : bulge(i, 0))) + up * TunnelHeight;
							const glm::vec3 l1 = lb + rb * (inLeft + (openLeft ? 0.0f : bulge(i + 1, 0))) + up * TunnelHeight;
							shell.Quad(ca, r0, r1, cb, { t0, 0.0f }, { t0, TunnelHaunch }, { t1, TunnelHaunch }, { t1, 0.0f }, -up);
							shell.Quad(l0, ca, cb, l1, { t0, TunnelHaunch }, { t0, 0.0f }, { t1, 0.0f }, { t1, TunnelHaunch }, -up);
							concrete.Quad(la + up * (TunnelHeight + 0.5f), wa + up * (TunnelHeight + 0.5f), wb + up * (TunnelHeight + 0.5f), lb + up * (TunnelHeight + 0.5f), { 0, u0 }, { 4, u0 },
								{ 4, u1 }, { 0, u1 }, up);

							if (const int bay = static_cast<int>(a.Distance / TunnelBay); bay != static_cast<int>((a.Distance + path.Spacing) / TunnelBay))
							{
								TunnelSection section;
								section.Position = (a.Position + b.Position) * 0.5f;
								section.Right = ra;
								section.Forward = glm::normalize(b.Position - a.Position);
								section.HalfWidth = a.HalfWidth;
								section.OpenRight = gallery;
								section.OpenLeft = openLeft;
								section.Number = bay;
								TunnelFittings(tunnelStyle, chunk(section.Position).Flat, section, addLight);
							}
						}
					}

					if (tunnelHere && !gallery)
					{
						// The wall is the barrier.
					}
					else if ((a.Flags | b.Flags) & TrackGap)
					{
						// Nothing to stand on: the walls that guide a jump are not to be seen.
					}
					else if (twice)
					{
					}
					else if (shutOff)
					{
						// The mouth of a road that is not in this race: big arrows of light across it, that
						// show the road behind them and point the way the race goes.
						constexpr float Foot = 0.35f;
						constexpr float Tall = 2.9f;
						const glm::vec3 f0 = ea + ra * 0.5f + glm::vec3(0, Foot, 0);
						const glm::vec3 f1 = eb + rb * 0.5f + glm::vec3(0, Foot, 0);
						const float v0 = a.Distance / (Tall * ArrowsAcross);
						const float v1 = v0 + glm::length(f1 - f0) / (Tall * ArrowsAcross);
						chunk(ea).Arrows.Quad(f0, f1, f1 + glm::vec3(0, Tall, 0), f0 + glm::vec3(0, Tall, 0), { v0, 1.0f }, { v1, 1.0f }, { v1, 0.0f }, { v0, 0.0f }, -ra);
						FlatMesh& m = chunk(ea).Flat;
						const glm::vec3 way = f1 - f0;

						for (const float y : { 0.0f, Tall })
						{
							m.Cylinder((f0 + f1) * 0.5f + glm::vec3(0, y, 0), glm::normalize(way), 0.05f, glm::length(way) * 0.5f, 6, EnvBlackPaint, EnvBlackPaint);
						}

						if (i % 3 == 0)
						{
							m.Box(f0 + glm::vec3(0, (Tall - Foot) * 0.5f, 0), { 0.05f, (Tall + Foot) * 0.5f, 0.05f }, glm::mat3(1.0f), EnvBlackPaint);
						}
					}
					else if (way && (path.Style == WayStyle::Dirt || path.Style == WayStyle::Boardwalk))
					{
						// Posts and two rails.
						FlatMesh& m = chunk(ea).Flat;
						const glm::vec3 p0 = ea + ra * 0.4f;
						const glm::vec3 p1 = eb + rb * 0.4f;
						const glm::vec3 along = p1 - p0;
						const int wood = path.Style == WayStyle::Boardwalk ? EnvWhitePaint : EnvWood;

						for (const float y : { 0.45f, 0.95f })
						{
							m.Cylinder((p0 + p1) * 0.5f + glm::vec3(0, y, 0), glm::normalize(along), 0.055f, glm::length(along) * 0.52f, 6, wood, wood);
						}

						m.Box(p0 + glm::vec3(0, 0.35f, 0), { 0.075f, 0.8f, 0.075f }, Basis(ra, glm::vec3(0, 1, 0)), wood);
					}
					else if (way && path.Style == WayStyle::Yard)
					{
						// A sheet fence on a frame.
						FlatMesh& m = chunk(ea).Flat;
						const glm::vec3 inward = -ra;

						for (int k = 0; k < 4; ++k)
						{
							const glm::vec3 p0 = glm::mix(ea + ra * 0.5f, eb + rb * 0.5f, static_cast<float>(k) / 4.0f) + ra * (k % 2 ? 0.1f : 0.0f);
							const glm::vec3 p1 = glm::mix(ea + ra * 0.5f, eb + rb * 0.5f, static_cast<float>(k + 1) / 4.0f) + ra * (k % 2 ? 0.0f : 0.1f);
							const int sheet = (i / 3) % 5 == 0 ? EnvRust : (i / 3) % 5 == 3 ? EnvContainer1 : EnvMetal;
							const glm::vec3 low(0, -0.4f, 0);
							const glm::vec3 high(0, 1.9f, 0);
							m.Quad(p0 + low, p1 + low, p1 + high, p0 + high, sheet, &inward);
							m.Quad(p0 + low + ra * 0.03f, p1 + low + ra * 0.03f, p1 + high + ra * 0.03f, p0 + high + ra * 0.03f, sheet, &ra);
						}

						if (i % 2 == 0)
						{
							m.Box(ea + ra * 0.75f + glm::vec3(0, 0.75f, 0), { 0.05f, 1.2f, 0.05f }, glm::mat3(1.0f), EnvMetalDark);
						}
					}
					else if (barrier == BarrierKind::Jersey || barrier == BarrierKind::Stone || gallery || way)
					{
						// A sloped concrete (or stone) barrier: inner face, top, outer face.
						const float height = barrier == BarrierKind::Stone ? 0.9f : 1.05f;
						const glm::vec3 i0 = ea + ra * 0.15f;
						const glm::vec3 i1 = eb + rb * 0.15f;
						const glm::vec3 t0 = ea + ra * 0.45f + glm::vec3(0, height, 0);
						const glm::vec3 t1 = eb + rb * 0.45f + glm::vec3(0, height, 0);
						const glm::vec3 t0o = ea + ra * 0.75f + glm::vec3(0, height, 0);
						const glm::vec3 t1o = eb + rb * 0.75f + glm::vec3(0, height, 0);
						const glm::vec3 o0 = ea + ra * 1.05f - glm::vec3(0, 0.6f, 0);
						const glm::vec3 o1 = eb + rb * 1.05f - glm::vec3(0, 0.6f, 0);

						// The knee: a short batter at the foot, then nearly upright.
						const glm::vec3 k0 = ea + ra * 0.34f + glm::vec3(0, barrier == BarrierKind::Stone ? 0.1f : 0.34f, 0);
						const glm::vec3 k1 = eb + rb * 0.34f + glm::vec3(0, barrier == BarrierKind::Stone ? 0.1f : 0.34f, 0);

						if (side > 0.0f)
						{
							concrete.Quad(i1, i0, k0, k1, { u1, 1.0f }, { u0, 1.0f }, { u0, 0.68f }, { u1, 0.68f }, -ra);
							concrete.Quad(k1, k0, t0, t1, { u1, 0.68f }, { u0, 0.68f }, { u0, 0.0f }, { u1, 0.0f }, -ra);
							concrete.Quad(t1, t0, t0o, t1o, { u1, 0.0f }, { u0, 0.0f }, { u0, 0.08f }, { u1, 0.08f }, glm::vec3(0, 1, 0));
							concrete.Quad(t1o, t0o, o0, o1, { u1, 0.1f }, { u0, 0.1f }, { u0, 1.0f }, { u1, 1.0f }, ra);
						}
						else
						{
							concrete.Quad(i0, i1, k1, k0, { u0, 1.0f }, { u1, 1.0f }, { u1, 0.68f }, { u0, 0.68f }, -ra);
							concrete.Quad(k0, k1, t1, t0, { u0, 0.68f }, { u1, 0.68f }, { u1, 0.0f }, { u0, 0.0f }, -ra);
							concrete.Quad(t0, t1, t1o, t0o, { u0, 0.0f }, { u1, 0.0f }, { u1, 0.08f }, { u0, 0.08f }, glm::vec3(0, 1, 0));
							concrete.Quad(t0o, t1o, o1, o0, { u0, 0.1f }, { u1, 0.1f }, { u1, 1.0f }, { u0, 1.0f }, ra);
						}

						if (kind == Scenery::Harbor || kind == Scenery::Freeway || kind == Scenery::Refinery || (kind == Scenery::City && (i / 90) % 2 == 0))
						{
							// A steel rail on stanchions along the top.
							FlatMesh& m = chunk(ea).Flat;
							const glm::vec3 a0 = ea + ra * 0.6f + glm::vec3(0, height + 0.42f, 0);
							const glm::vec3 a1 = eb + rb * 0.6f + glm::vec3(0, height + 0.42f, 0);
							const glm::vec3 d = a1 - a0;
							m.Cylinder((a0 + a1) * 0.5f, glm::normalize(d), 0.055f, glm::length(d) * 0.5f, 6, EnvMetal, EnvMetal);

							if (i % 2 == 0)
							{
								m.Box(a0 - glm::vec3(0, 0.22f, 0), { 0.04f, 0.22f, 0.04f }, glm::mat3(1.0f), EnvMetalDark);
							}
						}
					}
					else
					{
						// Guardrail: a steel band on posts.
						FlatMesh& m = chunk(ea).Flat;
						const glm::vec3 r0 = ea + ra * 0.35f + glm::vec3(0, 0.55f, 0);
						const glm::vec3 r1 = eb + rb * 0.35f + glm::vec3(0, 0.55f, 0);
						const glm::vec3 inward = -ra;
						const glm::vec3 outward = ra;
						// The W-beam: two ridges and a valley pressed out of one strip of steel.
						const glm::vec2 beam[] = { { 0.02f, -0.17f }, { -0.06f, -0.13f }, { -0.06f, -0.07f }, { 0.02f, -0.02f }, { 0.02f, 0.02f }, { -0.06f, 0.07f }, { -0.06f, 0.13f }, { 0.02f, 0.17f } };

						for (std::size_t k = 0; k + 1 < std::size(beam); ++k)
						{
							const auto edge = [&](const glm::vec3& at, const glm::vec3& out, const glm::vec2& point)
							{
								return at + out * point.x + glm::vec3(0, point.y, 0);
							};
							m.Quad(edge(r0, ra, beam[k]), edge(r1, rb, beam[k]), edge(r1, rb, beam[k + 1]), edge(r0, ra, beam[k + 1]), EnvMetal, &inward);
						}

						m.Quad(r0 - glm::vec3(0, 0.17f, 0), r1 - glm::vec3(0, 0.17f, 0), r1 + glm::vec3(0, 0.17f, 0), r0 + glm::vec3(0, 0.17f, 0), EnvMetalDark, &outward);

						if (i % 2 == 0)
						{
							m.Box(ea + ra * 0.45f + glm::vec3(0, 0.2f, 0), { 0.06f, 0.65f, 0.06f }, glm::mat3(1.0f), EnvMetalDark);
						}
					}

					if (++run >= 40)
					{
						addUv("Barrier", concrete, MatConcrete);
						addUv("Tunnel", shell, MatTunnel);
						concrete = UvMesh();
						shell = UvMesh();
						run = 0;
					}

					// Wall collider every two samples (a wide, tall slab beyond the edge).
					if (i % 2 == 0 && !path.Shut)
					{
						const TrackSample& c = at(std::min(i + 2, path.Closed ? i + 2 : n - 1));

						if ((c.Flags & noWall) == 0)
						{
							// A hull through the barrier line at both ends: neighbouring pieces meet edge
							// to edge, so the inside of a bend has no box corners poking into the lane
							// (those stopped cars dead and counted as head-on wall crashes).
							const glm::vec3 p0 = a.Position + a.Right * side * (a.HalfWidth + 0.4f);
							const glm::vec3 p1 = c.Position + c.Right * side * (c.HalfWidth + 0.4f);

							if (glm::length(p1 - p0) > 0.1f)
							{
								const glm::vec3 centre = (p0 + p1) * 0.5f;
								std::vector<glm::vec3> points;
								points.reserve(8);

								for (const TrackSample* s : { &a, &c })
								{
									const glm::vec3 out = glm::normalize(glm::vec3(s->Right.x, 0.0f, s->Right.z)) * side;
									const glm::vec3 inner = s->Position + s->Right * side * (s->HalfWidth + 0.4f) - centre;
									const glm::vec3 outer = inner + out * 1.6f;
									points.push_back(inner + glm::vec3(0, -2.5f, 0));
									points.push_back(inner + glm::vec3(0, 6.5f, 0));
									points.push_back(outer + glm::vec3(0, -2.5f, 0));
									points.push_back(outer + glm::vec3(0, 6.5f, 0));
								}

								staticHull(centre, points, RaceLayers::Wall, RaceTags::Wall | static_cast<std::uint64_t>(pi), true);
							}
						}
					}
				}

				addUv("Barrier", concrete, MatConcrete);
				addUv("Tunnel", shell, MatTunnel);
			}

			// Tunnel portals: a façade around each entrance.
			for (int i = 1; i < n; ++i)
			{
				const bool here = isTunnel(i);
				const bool before = isTunnel(i - 1);

				if (here == before)
				{
					continue;
				}

				const TrackSample& s = here ? at(i) : at(i - 1);
				const glm::vec3 right = glm::normalize(glm::vec3(s.Right.x, 0, s.Right.z));
				const glm::vec3 fwd = glm::normalize(glm::vec3(s.Forward.x, 0, s.Forward.z));
				const glm::mat3 r = Basis(right, glm::vec3(0, 1, 0));
				const float hw = s.HalfWidth;
				const float base = s.Position.y - 2.0f;
				UvMesh portal;
				const glm::vec3 c = glm::vec3(s.Position.x, base, s.Position.z) + fwd * (here ? -0.8f : 0.8f);

				for (const float sd : { -1.0f, 1.0f })
				{
					portal.Box(c + right * sd * (hw + 1.5f) + glm::vec3(0, 3.6f, 0), { 1.0f, 6.0f, 0.9f }, r, 4.0f);
				}

				portal.Box(c + glm::vec3(0, 2.0f + TunnelHeight + 0.95f, 0), { hw + 2.6f, 1.15f, 1.0f }, r, 4.0f);
				addUv("Portal", portal, MatConcrete);

				// Between the arch and the square frame round it.
				const std::vector<glm::vec3> arch = TunnelProfile(hw);
				const glm::vec3 out = here ? -fwd : fwd;
				const glm::vec3 face = glm::vec3(s.Position) + out * 1.62f;
				UvMesh spandrel;

				for (const float sd : { -1.0f, 1.0f })
				{
					for (std::size_t k = 2; k + 1 < arch.size(); ++k)
					{
						const auto at2 = [&](float in, float y) { return face + right * sd * (hw + 0.6f - in) + glm::vec3(0, y, 0); };
						const glm::vec3& p = arch[k];
						const glm::vec3& q = arch[k + 1];
						spandrel.Quad(at2(p.x, p.y), at2(q.x, q.y), at2(q.x, TunnelHeight + 0.1f), at2(p.x, TunnelHeight + 0.1f), glm::vec2(p.x, -p.y) / 4.0f, glm::vec2(q.x, -q.y) / 4.0f,
							glm::vec2(q.x, -TunnelHeight) / 4.0f, glm::vec2(p.x, -TunnelHeight) / 4.0f, out);
						// The step back to the lining.
						spandrel.Quad(at2(p.x, p.y), at2(q.x, q.y), at2(q.x, q.y) - out * 1.7f, at2(p.x, p.y) - out * 1.7f, glm::vec2(0.0f, p.z), glm::vec2(0.0f, q.z), glm::vec2(0.4f, q.z), glm::vec2(0.4f, p.z),
							-right * sd - glm::vec3(0, 1, 0));
					}
				}

				addUv("Portal", spandrel, MatConcrete);

				TunnelSection mouth;
				mouth.Position = s.Position;
				mouth.Forward = -out;
				mouth.Right = here ? right : -right;
				mouth.HalfWidth = hw;
				TunnelMouth(TunnelStyleFor(theme.Kind), chunk(s.Position).Flat, mouth, !here ? "" : pi > 0 ? "SHORTCUT" : t.GetDesign().TunnelName, addLight);
			}
		}

		// The bumpers where shortcuts part from the road.
		for (const TrackSplit& split : t.GetSplits())
		{
			const glm::vec3 right = glm::normalize(glm::cross(split.Forward, glm::vec3(0, 1, 0)));
			const float hw = std::clamp(split.HalfGap - 0.1f, 0.9f, 1.5f);
			std::vector<glm::vec3> points;

			for (const float y : { -1.0f, 4.0f })
			{
				for (const glm::vec2& p : { glm::vec2(-0.2f, -1.1f), glm::vec2(0.2f, -1.1f), glm::vec2(1.0f, 0.0f), glm::vec2(1.0f, 5.0f / hw), glm::vec2(-1.0f, 5.0f / hw), glm::vec2(-1.0f, 0.0f) })
				{
					points.push_back(right * (p.x * hw) + split.Forward * (p.y * hw) + glm::vec3(0, y, 0));
				}
			}

			staticHull(split.Position, points, RaceLayers::Wall, RaceTags::Wall, true);
		}

		const int ownLights = lights; // Of the roads, which a place does not keep.

		if (part == Part::Place)
		{
			shapes.clear();
			chunks.clear();
			data = {};
			stats.Triangles = 0;
		}

		// --- Terrain -------------------------------------------------------------------------
		if (part != Part::Route)
		{
			AddLand([&](const char* name, UvMesh& mesh, int which) { add("Land", name, std::move(mesh), {}, MatGround + static_cast<std::size_t>(which)); }, ground.Tile, ChunkSize);
			AddWater([&](const char* name, UvMesh& mesh) { add("Land", name, std::move(mesh), {}, std::string_view(name) == "Sea" ? MatSea : MatRiver); });
		}

		// --- Props ---------------------------------------------------------------------------
		PropSink sink;
		sink.Flat = [&](const glm::vec3& p) -> FlatMesh& { return chunk(p).Flat; };
		sink.Facade = [&](const glm::vec3& p) -> UvMesh& { return chunk(p).Facade; };
		sink.Rock = [&](const glm::vec3& p) -> UvMesh& { return chunk(p).Rock; };
		sink.Leaf = [&](const glm::vec3& p) -> UvMesh& { return chunk(p).Leaf; };
		sink.Sign = [&](const glm::vec3& p) -> UvMesh& { return chunk(p).Sign; };
		sink.Screen = [&](const glm::vec3& p) -> UvMesh& { return chunk(p).Screen; };
		sink.Crowd = [&](const glm::vec3& p) -> UvMesh& { return chunk(p).Crowd; };
		sink.WaterLevel = [&t](float x, float z)
		{
			float level = 0.0f;
			int which = -1;
			const float d = WaterDistance(t.GetDesign(), x, z, &level, &which);
			return d < 0.0f && which >= 0 && t.GetDesign().Waters[static_cast<std::size_t>(which)].Wet ? level : -1e9f;
		};
		sink.Fault = [this](const std::string& what) { faults.push_back(what); };
		std::map<std::string, int> movers; // How many of a name there are in a file.
		const auto move = [&](SceneryMover&& mover, const std::string& file, std::string node, bool shape)
		{
			if (shape)
			{
				stats.Triangles += static_cast<int>(mover.Mesh.TriangleCount());
				const auto same = std::find_if(shapes.begin(), shapes.end(), [&](const Shape& other) { return other.Moves && other.Model == file && IsSame(other.Flat, mover.Mesh); });

				if (same != shapes.end())
				{
					node = same->Name;
				}
				else
				{
					const int number = ++movers[file + "/" + node];
					node += number > 1 ? " " + std::to_string(number) : "";
					shapes.push_back({ file, node, {}, std::move(mover.Mesh), MatProps, true });
				}
			}

			data.Movers.push_back(MakeMover(mover, file, node));
			return node;
		};
		sink.Move = [&](SceneryMover&& mover)
		{
			if (mover.Mesh.TriangleCount() > 0)
			{
				const std::string name = mover.Name;
				move(std::move(mover), part == Part::Route ? model : "Moving", name, true);
			}
		};
		sink.Burst = [&](const SceneryBurst& burst) { data.Bursts.push_back(burst); };
		sink.Parked = [&](const glm::vec3& p, float yaw) { data.ParkedCars.push_back(ParkedAt(p, yaw)); };
		sink.Light = addLight;
		sink.Fire = [&](const glm::vec4& fire) { data.Fires.push_back(fire); };
		sink.Ground = [this](float x, float z) { return GroundHeight(x, z); };
		sink.Clear = [&](const glm::vec3& p, float radius)
		{
			if (InWater(p.x, p.z, std::max(radius, 0.0f) + 1.0f))
			{
				return false;
			}

			float hw = 0.0f;

			// The bends of the other routes are not quite those of the shut roads that stand for them here.
			for (const Track* other : others)
			{
				if (other->DistanceToRoad(p, &hw) - hw <= radius + 3.0f)
				{
					return false;
				}
			}

			const float d = t.DistanceToRoad(p, &hw);

			if (d >= 1e5f)
			{
				const Cell& cell = CellAt(p.x, p.z);
				return cell.Distance - cell.HalfWidth > radius + 3.0f;
			}

			return d - hw > radius + 3.0f;
		};

		struct Kept
		{
			PropModel Prop;
			std::unique_ptr<Attached> With; // Once one of it stands.
			std::vector<std::string> Nodes; // Of its movers.
		};
		std::map<std::string, Kept> props;

		sink.Into = [&, usual = model](const std::string& name, const glm::vec3& at, float yaw, int landmark)
		{
			model = name.empty() ? usual : name;

			if (Home& home = homes[model]; !name.empty() && !home.Whole)
			{
				home = { true, at, yaw, stood.size() };
				stood.push_back({ name, at, yaw, 1.0f, landmark, {} });
			}
		};

		for (PropModel& prop : GetPropModels(theme))
		{
			if (prop.Road == (part == Part::Route))
			{
				const std::string name = prop.Name;
				props[name].Prop = std::move(prop);
			}
		}

		sink.Stand = [&](const std::string& name, const glm::vec3& at, float yaw, float scale)
		{
			const auto found = props.find(name);

			if (found == props.end())
			{
				return false;
			}

			Kept& kept = found->second;

			if (!kept.With)
			{
				kept.With = std::make_unique<Attached>();
				Attached& with = *kept.With;
				ChunkGeometry unused;
				PropSink alone = SinkFor(unused);
				const glm::vec3 home = kept.Prop.At();
				alone.Light = [&](const glm::vec3& position, const glm::vec3& color, float intensity, float range)
				{
					with.Lamps.push_back({ position - home, color, intensity, range });
					return true;
				};
				alone.Move = [&](SceneryMover&& mover)
				{
					if (mover.Mesh.TriangleCount() > 0)
					{
						mover.At -= home;

						for (glm::vec3& point : mover.Path)
						{
							point -= home;
						}

						with.Movers.push_back(std::move(mover));
					}
				};
				alone.Parked = [&](const glm::vec3& p, float turn) { with.Parked.emplace_back(p - home, turn); };
				alone.Fire = [&](const glm::vec4& fire) { with.Fires.push_back(fire - glm::vec4(home, 0.0f)); };
				kept.Prop.Make(alone, home);
			}

			const glm::mat3 turn = TurnOf(yaw);
			const auto there = [&](const glm::vec3& p) { return at + turn * p * scale; };
			Stood& here = stood.emplace_back(Stood{ "Props/" + name, at, yaw, scale, -1, {} });

			for (const CourseData::Lamp& lamp : kept.With->Lamps)
			{
				++lights;
				here.Lamps.push_back({ lamp.Position * scale, lamp.Color, lamp.Intensity, lamp.Range });
			}

			for (std::size_t k = 0; k < kept.With->Movers.size(); ++k)
			{
				SceneryMover mover = kept.With->Movers[k];
				const bool first = kept.Nodes.size() <= k;
				mover.At = there(mover.At);
				mover.Yaw += yaw;

				for (glm::vec3& point : mover.Path)
				{
					point = there(point);
				}

				const std::string node = move(std::move(mover), "Moving", first ? kept.With->Movers[k].Name : kept.Nodes[k], first);

				if (first)
				{
					kept.Nodes.push_back(node);
				}
			}

			for (const glm::vec4& car : kept.With->Parked)
			{
				data.ParkedCars.push_back(ParkedAt(there(car), car.w + yaw));
			}

			for (const glm::vec4& fire : kept.With->Fires)
			{
				data.Fires.emplace_back(there(fire), fire.w);
			}

			return true;
		};

		sink.Taken = place ? place->taken : std::vector<glm::vec3>();
		sink.Others = others;
		const PropCounts counts = ScatterProps(t, sink, seed * 7u + 1u, part != Part::Route, part != Part::Place);
		stats.Props = counts.Props;
		data.Places = std::move(sink.Places);
		taken = std::move(sink.Taken);

		if (part != Part::Route)
		{
			BuildBackdrop(t, sink, own.Origin, own.Size());
		}

		for (auto& [key, geometry] : chunks)
		{
			const Home& home = homes[key.first];
			TakeApart(geometry,
				[&](const char* name, UvMesh& uv, FlatMesh& flat, std::size_t material)
				{
					if (home.Whole)
					{
						MoveHome(uv, home.At, home.Yaw);
						MoveHome(flat, home.At, home.Yaw);
					}

					add(key.first, name, std::move(uv), std::move(flat), material);
				});
		}

		stats.Lights = part == Part::Place ? lights - ownLights : lights;
		stats.Meshes = static_cast<int>(shapes.size());

		// --- Safety floor and the weather field ------------------------------------------------
		data.Design = HashDesign(t.GetDesign());
		data.Road = HashRoad(t.GetDesign());
		data.Place = GetPlaceName(t.GetDesign());
		data.Land = *land;
		data.HasSea = hasSea;
		data.SeaLevel = seaLevel;
		data.SeaWaves = seaWaves;

		if (part == Part::Place)
		{
			return;
		}

		const glm::vec2 size = glm::vec2(static_cast<float>(fieldW), static_cast<float>(fieldH)) * fieldCell;
		const float lowest = *std::min_element(land->Values.begin(), land->Values.end());
		data.Colliders.push_back({ glm::vec3(fieldOrigin.x + size.x * 0.5f, lowest - 30.0f, fieldOrigin.y + size.y * 0.5f), glm::vec3(size.x * 0.5f + 500.0f, 2.0f, size.y * 0.5f + 500.0f), {},
			RaceLayers::Floor, RaceTags::Floor, false });
		stats.Bodies = static_cast<int>(data.Colliders.size());
		data.RoofSize = 256;
		data.RoofCell = std::max(fieldW, fieldH) * fieldCell / static_cast<float>(data.RoofSize);
		data.RoofOrigin = fieldOrigin;
		data.Roofs.reserve(static_cast<std::size_t>(data.RoofSize * data.RoofSize));

		for (int iz = 0; iz < data.RoofSize; ++iz)
		{
			for (int ix = 0; ix < data.RoofSize; ++ix)
			{
				const float x = data.RoofOrigin.x + (static_cast<float>(ix) + 0.5f) * data.RoofCell;
				const float z = data.RoofOrigin.y + (static_cast<float>(iz) + 0.5f) * data.RoofCell;
				const Cell& cell = CellAt(x, z);
				float h = GroundHeight(x, z);

				if (cell.Distance < cell.HalfWidth + 1.0f)
				{
					h = cell.RoadHeight + (cell.Cover > 0.5f ? TunnelHeight + 0.5f : 0.0f);
				}

				float level = 0.0f;

				if (WaterDistance(t.GetDesign(), x, z, &level) < 0.0f)
				{
					h = std::max(h, level);
				}

				data.Roofs.push_back(h);
			}
		}
	}

	void CourseMaker::Inspect(const Track& t, const CourseMaker& place)
	{
		Make(t, Part::Route, &place);
		faults.insert(faults.end(), place.faults.begin(), place.faults.end());
		data.Colliders.insert(data.Colliders.end(), place.data.Colliders.begin(), place.data.Colliders.end());

		// What stands somewhere is a model of its own: here all of it lies where it is seen.
		std::map<std::string, std::vector<Shape>> models;

		for (const PropModel& prop : GetPropModels(t.GetTheme()))
		{
			models["Props/" + prop.Name] = MakeProp(prop);
		}

		std::set<std::pair<std::string, std::string>> actors;

		for (const CourseData::Mover& mover : data.Movers)
		{
			actors.emplace(mover.File, mover.Node);
		}

		std::vector<Shape> all;
		const auto lay = [&](const std::vector<Shape>& from, const std::vector<Stood>& stands)
		{
			std::set<std::string> alone;

			for (const Stood& each : stands)
			{
				alone.insert(each.Model);
			}

			for (const Shape& shape : from)
			{
				if (actors.contains({ shape.Model, shape.Name }))
				{
					continue; // Lies where its path begins from, not where it is seen.
				}

				if (alone.contains(shape.Model))
				{
					models[shape.Model].push_back(shape);
				}
				else
				{
					all.push_back(shape);
				}
			}

			for (const Stood& each : stands)
			{
				for (Shape shape : models[each.Model])
				{
					shape.Model = each.Model;
					shape.Name = each.Model + " " + shape.Name;
					MoveOut(shape.Uv, each.At, each.Yaw, each.Scale);
					MoveOut(shape.Flat, each.At, each.Yaw, each.Scale);
					all.push_back(std::move(shape));
				}
			}

			for (const std::string& model : alone)
			{
				if (!model.starts_with("Props/"))
				{
					models.erase(model); // The other part may have one of the same name.
				}
			}
		};
		lay(shapes, stood);
		lay(place.shapes, place.stood);
		shapes = std::move(all);
		Check();
	}

	CoursePlace::CoursePlace(int place)
	{
		std::vector<const Track*> others;

		for (int route = 0; route < GetRouteCount(place); ++route)
		{
			Tracks.push_back(std::make_unique<Track>());
			Tracks.back()->Generate(GetCourse(place + route * TrackCount));

			if (route > 0)
			{
				others.push_back(Tracks.back().get());
			}
		}

		Shared.SetOthers(std::move(others));
		Shared.Make(*Tracks.front(), CourseMaker::Part::Place);
	}

	void CourseMaker::Check()
	{
		const Track& t = *track;
		// Whatever stands in a road where cars drive. Overpasses, gantries and lanterns are above.
		for (const Shape& shape : shapes)
		{
			const bool prop = shape.Material == MatProps || shape.Material == MatFacade || shape.Material == MatRock || shape.Material == MatSigns;

			if (!prop || shape.Model == "Moving")
			{
				continue;
			}

			int swatch = -1;
			const auto blocks = [&](const glm::vec3& p)
			{
				float hw = 0.0f;

				if (t.DistanceToRoad(p, &hw) > hw - 0.3f)
				{
					return false;
				}

				for (int q = 0; q < t.GetPathCount(); ++q)
				{
					const auto& samples = t.GetPath(q).Samples;
					const TrackLocation on = t.LocateOnPath(q, p, 0, static_cast<int>(samples.size()));

					// The last metres of a shortcut lie on the main road, behind its barrier.
					if (q > 0 && (on.Along < 8.0f || on.Along > t.GetPath(q).Length - 8.0f))
					{
						continue;
					}

					if (on.Valid && !(samples[static_cast<std::size_t>(on.Index)].Flags & TrackGap) && std::abs(on.Lateral) < samples[static_cast<std::size_t>(on.Index)].HalfWidth - (q == 0 ? 0.6f : 1.2f) && on.Height > 0.25f && on.Height < 3.9f + t.FlightHeight(q, on.Along))
					{
						char where[128];
						std::snprintf(where, sizeof(where), q == 0 ? " stands in the road at corner %.2f (%.0f m across, %.1f m up, colour %d)" : " stands in shortcut %.0f, %.0f m in (%.1f m up, colour %d)", q == 0 ? t.CornerAt(on.Along) : static_cast<float>(q),
							q == 0 ? on.Lateral : on.Along, on.Height, swatch);
						std::snprintf(where + std::strlen(where), sizeof(where) - std::strlen(where), " at %.0f, %.0f", p.x, p.z);
						faults.push_back(shape.Name + where);
						return true;
					}
				}

				return false;
			};
			const auto triangle = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c)
			{
				const int steps = std::clamp(static_cast<int>(std::max({ glm::length(b - a), glm::length(c - b), glm::length(a - c) }) / 5.0f) + 1, 1, 12);

				for (int i = 0; i <= steps; ++i)
				{
					for (int k = 0; k <= steps - i; ++k)
					{
						if (blocks(a + (b - a) * (static_cast<float>(i) / static_cast<float>(steps)) + (c - a) * (static_cast<float>(k) / static_cast<float>(steps))))
						{
							return true;
						}
					}
				}

				return false;
			};
			const auto& flat = shape.Flat.Vertices();
			const auto& textured = shape.Uv.Vertices();

			for (std::size_t i = 0; i + 2 < flat.size(); i += 3)
			{
				swatch = flat[i].Swatch;
				if (triangle(flat[i].Position, flat[i + 1].Position, flat[i + 2].Position))
				{
					break;
				}
			}

			for (std::size_t i = 0; i + 2 < textured.size(); i += 3)
			{
				if (triangle(textured[i].Position, textured[i + 1].Position, textured[i + 2].Position))
				{
					break;
				}
			}
		}

		std::vector<DriveShape> solid;

		for (const CourseData::Collider& collider : data.Colliders)
		{
			if (collider.Points.size() == 8)
			{
				DriveShape shape;
				shape.Points = collider.Points;
				shape.Road = static_cast<int>(collider.Tag & 0xffffu);
				shape.Wall = collider.Wall;

				for (glm::vec3& point : shape.Points)
				{
					point += collider.Centre;
				}

				solid.push_back(std::move(shape));
			}
		}

		CheckDriving(t, solid, faults);

		// Hoardings, screens and arrows that something cuts into.
		std::vector<ClipShape> signs;
		std::vector<ClipShape> solids;

		for (const Shape& shape : shapes)
		{
			const bool sign = shape.Material == MatSigns || shape.Material == MatScreens || shape.Material == MatArrows;

			const bool land = shape.Material >= MatGround && shape.Material < MatConcrete;

			if (shape.Model == "Moving" || (!sign && !land && shape.Material != MatFacade && shape.Material != MatRock))
			{
				continue;
			}

			ClipShape& to = (sign ? signs : solids).emplace_back();
			to.Name = shape.Name;

			for (const auto& vertex : shape.Uv.Vertices())
			{
				to.Points.push_back(vertex.Position);
			}
		}

		// Walls and props that share a plane.
		std::vector<FlickerFace> faces;
		std::vector<std::string> names;

		for (const Shape& shape : shapes)
		{
			if (shape.Model == "Moving" ||
				(shape.Material != MatProps && shape.Material != MatFacade && shape.Material != MatSigns && shape.Material != MatScreens && shape.Material != MatConcrete))
			{
				continue;
			}

			const int index = static_cast<int>(names.size());
			names.push_back(shape.Name);
			const auto& flat = shape.Flat.Vertices();
			const auto& textured = shape.Uv.Vertices();

			for (std::size_t i = 0; i + 2 < flat.size(); i += 3)
			{
				faces.push_back({ { flat[i].Position, flat[i + 1].Position, flat[i + 2].Position }, index, flat[i].Swatch });
			}

			for (std::size_t i = 0; i + 2 < textured.size(); i += 3)
			{
				// A picture over the same picture shows too where they do not line up: each counts alone.
				faces.push_back({ { textured[i].Position, textured[i + 1].Position, textured[i + 2].Position }, index, -1 - static_cast<int>(i / 3) });
			}
		}

		CheckFlicker(faces, names,
			[&t](const glm::vec3& at, float area)
			{
				const float seen = 60.0f * std::sqrt(area); // A square metre at 60 m: about 15 pixels across.

				for (int p = 0; p < t.GetPathCount(); ++p)
				{
					for (const TrackSample& s : t.GetPath(p).Samples)
					{
						if (glm::distance(s.Position, at) < seen)
						{
							return true;
						}
					}
				}

				return false;
			},
			faults);
		CheckClipping(signs, solids, [this](float x, float z) { return GroundHeight(x, z); }, faults);
	}

} // namespace TakedownRush
