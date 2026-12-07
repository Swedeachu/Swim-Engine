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
namespace Game::Racing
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

	enum class Layout : std::uint8_t
	{
		Flowing,	// Sweeping bends around a centre.
		Blocks,		// City blocks: straights and right angles, rounded.
		Switchback, // Long straights joined by tight hairpins.
	};

	struct TrackTheme
	{
		const char* Name;
		const char* Region;
		Scenery Kind;
		Layout Shape;
		std::uint32_t Seed;
		float Radius;		 // Rough size of the loop (m).
		int ControlPoints;
		float Roughness;	 // 0..1: how far the outline wanders.
		float HillHeight;	 // Elevation amplitude (m).
		int LanesPerSide;
		float LaneWidth;
		int Shortcuts;
		int Tunnels;
		int Jumps;
		bool Night;
		// Look (sRGB 0..1 unless noted).
		glm::vec3 SkyZenith;
		glm::vec3 SkyHorizon;
		glm::vec3 SunColor;	 // Linear radiance scale.
		float SunElevation;	 // Degrees.
		float SunAzimuth;	 // Degrees.
		glm::vec3 Fog;
		float FogDensity;
		glm::vec3 Ground;
		glm::vec3 Wall;
		glm::vec3 Accent; // Signs, stripes, lights.
		float Exposure;	  // EV compensation.
		float Saturation;
		float Temperature;
		float Rain = 0.0f; // Weather: 0..1 rain intensity.
		float Snow = 0.0f; // Weather: 0..1 snowfall.
	};

	inline constexpr int TrackCount = 10;
	const TrackTheme& GetTrackTheme(int index);

	enum TrackFlags : std::uint8_t
	{
		TrackTunnel = 1u << 0,
		TrackBridge = 1u << 1,
		TrackJump = 1u << 2,   // The lip: cars leave the ground here.
		TrackNoWallLeft = 1u << 3,
		TrackNoWallRight = 1u << 4,
		TrackStart = 1u << 5,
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
		std::uint8_t Flags = 0;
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
		std::uint8_t Flags = 0;
	};

	class Track
	{

	  public:
		// Deterministic for a theme. Retries other seeds internally until the loop does not
		// cross itself.
		void Generate(const TrackTheme& theme);

		const TrackTheme& GetTheme() const { return *theme; }

		const TrackPath& Main() const { return paths[0]; }

		const TrackPath& GetPath(int path) const { return paths[static_cast<std::size_t>(path)]; }

		int GetPathCount() const { return static_cast<int>(paths.size()); }

		float GetLength() const { return paths[0].Length; }

		int GetLanesPerSide() const { return lanesPerSide; }

		// One more shortcut than the theme lists (up to four): more lines to choose between.
		int WantedShortcuts() const { return theme && theme->Shortcuts > 0 ? std::min(theme->Shortcuts + 1, 4) : 0; }

		float GetLaneWidth() const { return laneWidth; }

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

		// The main-loop distance a branch distance stands for.
		float ToMainDistance(int path, float along) const;

		// Distance from a point to the nearest road centre line, and that road's half width
		// (for scenery placement). Uses a grid, cheap.
		float DistanceToRoad(const glm::vec3& position, float* halfWidth = nullptr, float* roadHeight = nullptr) const;

		// Branches that leave the main loop between these main distances (for AI decisions).
		int FindBranchAhead(float mainDistance, float lookAhead) const;

		// Number of attempts the generator needed (diagnostics).
		int GetAttempts() const { return attempts; }

		// True when the ground just past this sample's edge on `side` (+1 right, -1 left) is on
		// no road: a car leaving there would go off the course, so it needs a barrier.
		bool OpenEdge(int path, int index, float side) const;

		// Barriers put back by the generator where a junction gap opened onto nothing (diagnostics).
		int GetRestoredWalls() const { return restoredWalls; }

		std::uint32_t GetSeed() const { return seed; }

		// Why attempts were rejected (diagnostics).
		struct Failures
		{
			int TooShort = 0;
			int SelfClose = 0;
			int NoShortcut = 0;
		};

		const Failures& GetFailures() const { return failures; }

	  private:
		bool TryGenerate(std::uint32_t attemptSeed);
		void BuildMainCenterline(std::uint32_t attemptSeed, std::vector<glm::vec2>& outline) const;
		bool BuildBranches(std::uint32_t attemptSeed);
		void FinishPath(TrackPath& path, float halfWidth);
		void ComputeRacingLine(TrackPath& path) const;
		void ComputeSpeeds(TrackPath& path) const;
		void BuildGrid();

		const TrackTheme* theme = nullptr;
		std::vector<TrackPath> paths;
		int lanesPerSide = 2;
		float laneWidth = 4.0f;
		int attempts = 0;
		int restoredWalls = 0;
		bool requireShortcuts = true;
		Failures failures;
		std::uint32_t seed = 0;
		// Spatial grid of samples (path << 20 | index) by 32 m cell.
		float cellSize = 32.0f;
		std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> grid;
	};

} // namespace Game::Racing
