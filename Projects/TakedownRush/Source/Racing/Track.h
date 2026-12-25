#pragma once

#include <glm/glm.hpp>

#include <algorithm>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

// The procedural tracks: a closed main loop with banking, hills, jumps and tunnels, and
// shortcut branches that leave it and join it again. Pure data (no engine), so the scene, the
// tools and the tests share it. Distances are metres along a path; +Y is up; a sample's Right
// points to the right of travel and the right-hand lanes go with it (left-hand lanes are
// oncoming traffic).
namespace TakedownRush
{

	enum class Scenery : std::uint8_t
	{
		City,	   // Modern downtown: towers, glass, billboards.
		Harbor,	   // Rain-soaked docks: containers, cranes, warehouses.
		Canyon,	   // Desert badlands: mesas, rock arches, cacti.
		Alpine,	   // Mountains: snowy peaks, pines, chalets.
		Eastern,   // East Asian old town at night: pagodas, lanterns, gates, neon.
		Tropical,  // Palm coast: beaches, palms, beach huts, sea.
		Refinery,  // Rusty oil works: tanks, pumpjacks, flare stacks, pipes.
		Forest,	   // Pine valley: logging, cabins, rivers.
		Italian,   // Hill country: terracotta villas, cypresses, vineyards.
		Freeway,   // Night interstate: overpasses, sodium lights, signs.
	};

	struct TrackTheme
	{
		const char* Name = nullptr;
		const char* Region = nullptr;
		int Course = 0; // Which one it is.
		Scenery Kind = Scenery::City;
		std::uint32_t Seed = 1;
		int LanesPerSide = 2;
		float LaneWidth = 4.2f;
		int Shortcuts = 0;
		int Tunnels = 0;
		int Jumps = 0;
		bool Night = false;
		// Look. Colours as light (linear, 1 is a white wall in the sun) unless noted.
		glm::vec3 SkyZenith{ 0.0f };
		glm::vec3 SkyHorizon{ 0.0f };
		glm::vec3 SunColor{ 0.0f };
		float SunElevation = 30.0f; // Degrees.
		float SunAzimuth = 0.0f;	// Degrees.
		float SunStrength = 1.0f;
		float Fill = 1.0f; // Light in the shadows.
		glm::vec3 Fog{ 0.0f };
		float FogDensity = 0.0f;
		glm::vec3 Ground{ 0.0f }; // sRGB, like the next two.
		glm::vec3 Wall{ 0.0f };
		glm::vec3 Accent{ 0.0f }; // Signs, stripes, lights.
		float Exposure = 0.0f;	  // EV.
		float Saturation = 1.0f;
		float Clouds = 0.4f; // 0 a clear sky .. 1 overcast.
		float Temperature = 0.0f;
		float Rain = 0.0f; // Weather: 0..1 rain intensity.
		float Snow = 0.0f; // Weather: 0..1 snowfall.

		bool operator==(const TrackTheme&) const = default;
	};

	inline constexpr int TrackCount = 10;
	// Ways round each course: route r of course k is number k + r * TrackCount.
	inline constexpr int RoutesMax = 3;
	inline constexpr int CourseCount = TrackCount * RoutesMax;
	const TrackTheme& GetTrackTheme(int index);

	struct CourseDesign; // CourseFile.h.

	enum TrackFlags : std::uint16_t
	{
		TrackTunnel = 1u << 0,
		TrackBridge = 1u << 1,
		TrackJump = 1u << 2,   // The lip: cars leave the ground here.
		TrackNoWallLeft = 1u << 3,
		TrackNoWallRight = 1u << 4,
		TrackStart = 1u << 5,
		TrackGap = 1u << 6,		  // No road here: the cars fly over whatever lies in it.
		TrackArrowsLeft = 1u << 7, // A closed road leaves here: a wall of moving arrows, not a barrier.
		TrackArrowsRight = 1u << 8,
	};

	// What a shortcut is like: more than another piece of road.
	enum class WayStyle : std::uint8_t
	{
		Street,
		Market,	  // Stalls and strings of lamps on paving.
		Stairs,	  // Up a flight of steps, across a square and down again.
		Dirt,	  // A track between fences.
		Workshop, // Through a shed.
		Boardwalk,
		Yard,
	};

	struct TrackSample
	{
		glm::vec3 Position{ 0.0f };
		glm::vec3 Forward{ 0.0f, 0.0f, -1.0f };
		glm::vec3 Right{ 1.0f, 0.0f, 0.0f };
		glm::vec3 Up{ 0.0f, 1.0f, 0.0f };
		float Distance = 0.0f;
		float HalfWidth = 9.0f;
		float Curvature = 0.0f; // Signed, 1/m (positive turns right).
		float RacingOffset = 0.0f; // Lateral metres of the racing line.
		float MaxSpeed = 90.0f;	   // m/s the racing line allows for a car of average grip.
		// The part of the road that is its own, metres across: where a shortcut leaves or joins, the
		// rest lies in the main road and is that road's.
		float OpenLeft = -9.0f;
		float OpenRight = 9.0f;
		std::uint16_t Flags = 0;
	};

	struct TrackPath
	{
		std::vector<TrackSample> Samples;
		float Length = 0.0f;
		float Spacing = 2.0f;
		bool Closed = false;
		// Branches only: where they leave and rejoin the main loop (main sample indices), on
		// which side they leave (+1 right, -1 left) and how much shorter they are.
		int EntryIndex = 0;
		int ExitIndex = 0;
		int Side = 1;
		float MainSpan = 0.0f; // Main-loop distance from entry to exit.
		bool Covered = false;  // An alley or tunnel: the whole branch is roofed.
		bool Shut = false;	   // Not part of this race: a wall of arrows closes it.
		WayStyle Style = WayStyle::Street;
		bool Joins = true;	   // Comes back to the main loop (a shut road may run off into the distance).
	};

	// Where something is on the track.
	struct TrackLocation
	{
		int Path = 0;  // 0 main, 1.. branches.
		int Index = 0; // The sample before the point.
		float T = 0.0f; // 0..1 toward the next sample.
		float Along = 0.0f;	  // Distance along that path.
		float Lateral = 0.0f; // Signed metres right of the centre line.
		float Height = 0.0f;  // Metres above the road surface.
		float MainDistance = 0.0f; // Progress mapped onto the main loop.
		bool Valid = false;
	};

	struct TrackFrame
	{
		glm::vec3 Position{ 0.0f };
		glm::vec3 Forward{ 0.0f, 0.0f, -1.0f };
		glm::vec3 Right{ 1.0f, 0.0f, 0.0f };
		glm::vec3 Up{ 0.0f, 1.0f, 0.0f };
		float HalfWidth = 9.0f;
		float RacingOffset = 0.0f;
		float MaxSpeed = 90.0f;
		float Curvature = 0.0f;
		std::uint16_t Flags = 0;
	};

	// The point where a shortcut parts from the main road: a striped bumper stands between the two.
	struct TrackSplit
	{
		int Path = 0; // The shortcut.
		int Side = 1; // It leaves to the right (+1) or the left (-1).
		float MainDistance = 0.0f;
		glm::vec3 Position{ 0.0f }; // On the road's level, midway between the two edges.
		glm::vec3 Forward{ 0.0f, 0.0f, -1.0f };
		float HalfGap = 1.0f;
	};

	// A jump over a gap in the main road.
	struct TrackStunt
	{
		float Lip = 0.0f; // Distance along the main road.
		float Gap = 0.0f; // Metres of missing road.
		float HalfWidth = 9.0f;
		glm::vec3 Centre{ 0.0f }; // The middle of the gap, at the road's height.
		glm::vec3 Forward{ 0.0f, 0.0f, -1.0f };
		glm::vec3 Right{ 1.0f, 0.0f, 0.0f };
		std::string Piece;
		std::string Name;
		int Camera = 1;
		glm::vec3 Film{ 13.0f, 2.2f, 1.0f };

		// Where the flight of a car at `car` is filmed from, going along with it, and what is looked at.
		glm::vec3 FilmedFrom(const glm::vec3& car) const
		{
			const float along = glm::dot(car - Centre, Forward);
			return Centre + Right * static_cast<float>(Camera) * (HalfWidth + 12.0f) + Forward * (Film.x + along * 0.65f) + glm::vec3(0.0f, Film.y, 0.0f);
		}

		glm::vec3 FilmedAt(const glm::vec3& car) const { return glm::mix(car, Centre + glm::vec3(0.0f, Film.z, 0.0f), 0.2f); }
	};

	class Track
	{

	  public:
		// The course as it is drawn (CourseFile.h), which has to outlive this.
		void Generate(const CourseDesign& course);

		const CourseDesign& GetDesign() const { return *design; }

		// Corner numbers, as the course files count them (2.5: between the third corner and the
		// next one), from a distance along the main loop.
		float CornerAt(float mainDistance) const;

		const TrackTheme& GetTheme() const { return *theme; }

		const TrackPath& Main() const { return paths[0]; }

		const TrackPath& GetPath(int path) const { return paths[static_cast<std::size_t>(path)]; }

		// The roads the race runs on. The shut ones come after them.
		int GetPathCount() const { return open; }

		int GetRoadCount() const { return static_cast<int>(paths.size()); }

		float GetLength() const { return paths[0].Length; }

		int GetLanesPerSide() const { return lanesPerSide; }

		float GetLaneWidth() const { return laneWidth; }

		// Half the width of the course where nothing says otherwise: its lanes, and shoulders wide
		// enough to swing out round traffic and keep clear of the barriers.
		float GetUsualHalfWidth() const { return static_cast<float>(lanesPerSide) * laneWidth + 3.6f; }

		// Lane centre offset: lane 0 .. LanesPerSide-1 are the right-hand (with travel) lanes from
		// the centre out; negative lanes -1 .. -LanesPerSide the oncoming ones.
		float LaneOffset(int lane) const;

		// Interpolated frame `distance` metres along a path (wraps on the closed loop, clamps
		// on branches).
		TrackFrame Sample(int path, float distance) const;

		// Nearest point on the track. With a hint (the last location) it searches nearby first.
		TrackLocation Locate(const glm::vec3& position, const TrackLocation* hint = nullptr) const;

		// Nearest point on one path, searching `count` segments from sample `from` (wraps on the
		// closed loop). MainDistance is filled in.
		TrackLocation LocateOnPath(int path, const glm::vec3& position, int from, int count) const;

		// The same from anywhere, near that path only (invalid when it is not within some 30 m).
		TrackLocation LocateNear(int path, const glm::vec3& position) const;

		// The other road that also runs under a car where two of them split or join (invalid
		// elsewhere).
		TrackLocation OtherRoad(const TrackLocation& on, const glm::vec3& position) const;

		// The main-loop distance a branch distance stands for.
		float ToMainDistance(int path, float along) const;

		// Distance from a point to the nearest road centre line, and that road's half width
		// (for scenery placement). Uses a grid, cheap.
		float DistanceToRoad(const glm::vec3& position, float* halfWidth = nullptr, float* roadHeight = nullptr) const;

		// Branches that leave the main loop between these main distances (for AI decisions).
		int FindBranchAhead(float mainDistance, float lookAhead) const;

		// True when the ground just past this sample's edge on `side` (+1 right, -1 left) is on
		// no road: a car leaving there would go off the course, so it needs a barrier.
		bool OpenEdge(int path, int index, float side) const;

		// Where the shortcuts of this race part from the main road.
		const std::vector<TrackSplit>& GetSplits() const { return splits; }

		const std::vector<TrackStunt>& GetStunts() const { return stunts; }

		// Where along the main road a corner number of the course file is.
		float AlongCorner(float corner) const { return static_cast<float>(SampleOf(corner, static_cast<int>(paths[0].Samples.size()))) * paths[0].Spacing; }

		// Coming up to, in or just past a place where two roads of this race split or join: which one to
		// take is the driver's business there.
		bool NearFork(const TrackLocation& on) const;

		// Metres along a path to the next missing stretch of road within `range`, or a negative number.
		float GapAhead(int path, float along, float range) const;

		// The furthest a car may fly off a jump, metres from its lip: over the gap with something to
		// spare, and down again before the road turns, however fast it came.
		static float FlightReach(float gap) { return gap > 0.0f ? gap + 65.0f : 68.0f; }

		// Speed upward off the lip at `along` for a car that would leave it at `rise`: less when that
		// would carry it past FlightReach.
		float LimitRise(int path, float along, float speed, float rise) const;

		// How high over the road here the wheels of the highest flight pass, 0 where nobody flies.
		float FlightHeight(int path, float along) const;

		// Inside the run-up, the gap or the landing of a stunt jump (traffic keeps out).
		bool InStunt(float mainDistance) const;

		// Barriers put back by the generator where a junction gap opened onto nothing (diagnostics).
		int GetRestoredWalls() const { return restoredWalls; }

		std::uint32_t GetSeed() const { return seed; }

	  private:
		void BuildBranches();
		void AddBranch(int entry, int exit, const std::vector<glm::vec2>& via, float radius, float halfWidth, bool covered, bool shut);
		// Lays a branch's ends into the surface of the main road.
		void JoinBranch(int path);
		// The main sample a corner number stands for.
		int SampleOf(float corner, int count) const;
		void FinishPath(TrackPath& path, float halfWidth);
		// The widths and extra banking some corners have of their own, eased from corner to corner.
		void ShapeMain(int count, float halfWidth);
		void ComputeRacingLine(TrackPath& path) const;
		void ComputeSpeeds(TrackPath& path) const;
		void BuildGrid();
		void FindSplits();

		const CourseDesign* design = nullptr;
		const TrackTheme* theme = nullptr;
		std::vector<int> cornerSamples;
		std::vector<float> mainWidths; // Half widths and radians of the main loop's samples; empty when
		std::vector<float> mainBanks;  // no corner says anything about them.
		std::vector<int> branchDesigns; // Which shortcut of the design each branch is, or which road when it is shut.
		std::vector<TrackPath> paths;
		int open = 0;
		std::vector<TrackSplit> splits;
		struct FlightZone
		{
			int Path = 0;
			float Lip = 0.0f;
			std::vector<float> Height; // Every two metres from the lip.
		};

		void FindFlights();

		std::vector<TrackStunt> stunts;
		std::vector<FlightZone> flights;
		void FindStunts();
		int lanesPerSide = 2;
		float laneWidth = 4.0f;
		int restoredWalls = 0;
		std::uint32_t seed = 0;
		// Spatial grid of samples (path << 20 | index) by 32 m cell.
		float cellSize = 32.0f;
		std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> grid;
	};

} // namespace TakedownRush
