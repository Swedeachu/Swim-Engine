#pragma once

#include <glm/glm.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace Portals
{

	// A chamber as plain data: its real shape, what is in it, and everything that can be done
	// there. MakeArena carves a shape out of a grid, joins its grounds with things to fly,
	// bounce, ride and climb with, and hides what opens the exit among them.
	//
	// None of that is taken on trust. FindMoves works out what is possible in the finished
	// room: what can be seen from where, where a rift would put one, and where every flight
	// comes down, by stepping it through the grid with the player's own speeds and gravity. A
	// fling is wherever there is a drop, a white floor below it and a white face that sends one
	// somewhere, whether it was planned or not. SolveArena then plays it. A chamber is only used
	// if it can be finished, not without rifts, not without several kinds of move, and if
	// nobody can get stuck in it. Of those, the one that is least like the last few is taken.
	// A fling only counts if it works out of several panels, and a slow way out of a wall out
	// of two, each with some room to miss. A panel only counts as seen from an angle it can
	// be aimed at, with nothing in between.
	//
	// Everything that is placed has a box that nothing else may reach into, beams along their
	// whole length, and free cells all around it. What has no room is left out.
	//
	// Positions are metres: x, up, and how far in. The grid starts at zero.
	struct Arena
	{
		static constexpr float CellSize = 4.0f;
		static constexpr int BandHeight = 4; // Of what a wall is made of.
		static constexpr int MaxSide = 30;
		static constexpr int None = -1;
		static constexpr int WaterDepth = 3;

		// The directions: +x, -x, further in, back.
		static constexpr std::array<glm::ivec2, 4> Ways{ { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } } };

		static constexpr int Opposite(int way) { return way ^ 1; }

		static glm::vec3 Along(int way) { return { float(Ways[std::size_t(way)].x), 0.0f, float(Ways[std::size_t(way)].y) }; }

		enum class Shape : std::uint8_t
		{
			Archipelago, // Islands in a lake.
			Shaft,		 // Ledges around a deep well, all the way up.
			Ring,		 // A moat around a tower.
			Canyon,		 // A winding gorge with shelves.
			Bowl,		 // Terraces down to a pool, or up to a peak.
			Warren,		 // Rooms of all heights, joined by windows.
			Hub,		 // Wings around a middle.
			Split,		 // Two halls with a wall of windows between them.
			Range,		 // One very long flight.
			Cavern,		 // Nothing straight.
			Switchback,	 // Galleries folded over each other.
			Pillars,	 // A forest of columns over water.
			Count,
		};

		// What a small room is about (ArenaPockets.cpp).
		enum class Puzzle : std::uint8_t
		{
			None, // It is a large one.
			Crossing,
			LongJump,
			Ramp,
			Ray,
			Current,
			Bridge,
			Climb,
			Plunge,
			Suction,
			Runway,
			Relay,
			Count,
		};

		// How it is lit and what it is made of.
		enum class Biome : std::uint8_t
		{
			Clinic,
			Nightshift,
			Overgrown,
			Foundry,
			Reactor,
			Cryo,
			Archive,
			Dusk,
			Count,
		};

		struct Cell
		{
			bool Open = false;
			bool Water = false; // Its floor is the surface.
			bool WhiteFloor = false;
			bool WhiteCeiling = false;
			bool Taken = false; // Something stands here.
			int Floor = 0;
			int Ceiling = 0;
			int Region = None;
			int Slant = None; // The side a slanted panel here leans on.
			// For the wall on each side, as seen from here, by BandHeight above Base: white, or
			// left out for a room behind it.
			std::array<std::uint32_t, 4> White{};
			std::array<std::uint32_t, 4> Window{};
		};

		// Where a rift fits.
		struct Spot
		{
			glm::ivec2 Cell{ 0 };
			int Way = None; // The side its wall is on. None: a floor, ceiling or slant.
			int Band = 0;
			int Slant = None;
			glm::vec3 Position{ 0.0f };
			glm::vec3 Normal{ 0.0f, 1.0f, 0.0f };
		};

		enum class Move : std::uint8_t
		{
			Walk,	  // Also down, and over small gaps.
			Hop,	  // Through a rift to a spot that can be seen.
			Fling,	  // Out of a wall, after a fall.
			SlantFling, // The same out of a slanted panel: much further.
			Pad,	  // Thrown.
			Bounce,	  // Off red gel, up or from one to the next.
			Run,	  // A leap from green gel.
			Leap,	  // The same off red gel at its end.
			Paint,	  // Up off red gel that rifts bring there.
			Stream,	  // Carried along a stream.
			TurnedStream, // Once rifts turn it.
			Bridge,
			Platform,
			Walkway,
			Updraft,
			Vent,	  // Into a suction tube and out of the other end.
			Count,
		};

		enum class DeviceKind : std::uint8_t
		{
			Pad,	  // From, To: where it throws.
			RedPool,  // At From.
			GreenRun, // From From to To.
			LeapRun,  // The same, with red gel in its last cell.
			GelSource, // A nozzle over From that drips red gel, or green.
			Stream,	  // From From along Way.
			Bridge,
			Platform, // Between From and To.
			Walkway,
			Updraft,  // At From, up to To's height.
			Vent,	  // In at From (its mouth looks along Way), through its tube, out at To with Velocity.
			Slant,	  // At From, with its back to Way.
		};

		struct Device
		{
			// Where the middle of what a vent blows out starts.
			glm::vec3 Outlet() const { return To + Along(OutWay) * 0.8f; }

			DeviceKind Kind = DeviceKind::Pad;
			glm::ivec2 Cell{ 0 };	 // On the ground it is used from,
			glm::ivec2 EndCell{ 0 }; // and the one it goes to.
			int Way = 0;
			int OutWay = 0; // A vent's other end.
			bool Green = false; // A nozzle. The solver leaves these out: they only add to what can be done.
			glm::vec3 From{ 0.0f };
			glm::vec3 To{ 0.0f };
			glm::vec3 Velocity{ 0.0f };
			std::uint32_t Needs = 0;
			std::vector<glm::vec3> Path; // The middle of a vent's tube, From to To: straight pieces.
		};

		// What turns a signal on. All but plates do it for good.
		enum class JobKind : std::uint8_t
		{
			Button,
			Plate,	  // A cube stays on it.
			Basket,	  // A cube gets into it: carried, or thrown there.
			Ray,	  // Rifts turn it into its receiver.
			Sentries, // All of them are down.
			Count,
		};

		struct Job
		{
			JobKind Kind = JobKind::Button;
			int Region = None;
			glm::ivec2 Cell{ 0 };
			glm::vec3 Position{ 0.0f };
			glm::vec3 Normal{ 0.0f, 0.0f, -1.0f };
			glm::vec3 Source{ 0.0f }; // Where a ray starts,
			glm::vec3 SourceNormal{ 0.0f, 0.0f, -1.0f };
			std::array<glm::vec3, 2> Turns{}; // and the white where rifts turn it.
			bool Works = true;				 // That is still there, and can be seen.
			std::vector<glm::vec3> Points;	 // Sentries,
			std::vector<glm::vec3> Facings;	 // and which way they face.
			std::vector<int> Regions;		 // It also takes getting to these.
			std::vector<int> ThrowFrom;		 // Where a cube can be sent into it from.
		};

		struct Door
		{
			glm::ivec2 Cell{ 0 };
			int Way = 3;
		};

		// One thing that can be done: from one ground to another.
		struct Edge
		{
			int From = 0;
			int To = 0;
			Move Kind = Move::Walk;
			std::uint32_t Needs = 0;
			std::vector<glm::vec3> Path; // Of a flight.
			float Length = 0.0f;
			int Spot = None;   // It comes out there,
			int Device = None; // or is this one's.
			int Ways = 1;	   // How many spots do it (it stops counting at ArenaLeastSpots).
		};

		struct Box
		{
			glm::vec3 Min{ 0.0f };
			glm::vec3 Max{ 0.0f };

			bool Meets(const Box& other) const
			{
				return glm::all(glm::lessThan(Min, other.Max)) && glm::all(glm::lessThan(other.Min, Max));
			}
		};

		struct Region
		{
			std::vector<glm::ivec2> Cells;
			int Floor = 0;
			glm::vec3 Middle{ 0.0f };
		};

		// What it is like, to compare it with others.
		struct Traits
		{
			Shape Form = Shape::Archipelago;
			Biome Style = Biome::Clinic;
			int Size = 0;
			std::array<float, 64> Plan{}; // 8 x 8: how high its floors are, or that there are none.
			std::array<float, 8> Sizes{};
			std::array<float, std::size_t(Move::Count)> Moves{};
			std::array<float, std::size_t(JobKind::Count)> Jobs{};
		};

		static constexpr int SizeCount = 3; // From medium to large.

		int Width = 0;
		int Depth = 0;
		int Size = SizeCount - 1; // How large it should be.
		int Water = -4;
		int Base = -8; // Where bands count from.
		Shape Form = Shape::Archipelago;
		Puzzle Idea = Puzzle::None;
		Biome Style = Biome::Clinic;
		std::vector<Cell> Cells;
		std::vector<Region> Regions;
		std::vector<Spot> Spots; // That are white.
		std::vector<Device> Devices;
		std::vector<Box> Ducts; // Vents' tubes, bridges, walkways and where platforms go: no flight may need to pass them.
		std::vector<Job> Jobs; // Signal i is on once job i is done.
		std::vector<glm::ivec2> Dispensers;
		std::vector<glm::vec3> Windows; // Of the rooms behind walls: their middle.
		std::vector<int> WindowWays;
		Door Entry;
		Door Exit;
		std::uint32_t ExitNeeds = 0;
		std::vector<Edge> Edges;
		std::uint32_t Required = 0; // Kinds of move it cannot be done without, as bits.
		float LongestFlight = 0.0f;
		int Steps = 0;
		float Score = 0.0f;
		Traits Like;

		bool Inside(const glm::ivec2& c) const { return c.x >= 0 && c.y >= 0 && c.x < Width && c.y < Depth; }

		Cell& At(const glm::ivec2& c) { return Cells[std::size_t(c.y * Width + c.x)]; }

		const Cell& At(const glm::ivec2& c) const { return Cells[std::size_t(c.y * Width + c.x)]; }

		bool IsOpen(const glm::ivec2& c) const { return Inside(c) && At(c).Open; }

		bool IsGround(const glm::ivec2& c) const { return IsOpen(c) && !At(c).Water; }

		int RegionOf(const glm::ivec2& c) const { return IsGround(c) ? At(c).Region : None; }

		static glm::ivec2 CellOf(const glm::vec3& p)
		{
			return glm::ivec2(glm::floor(glm::vec2(p.x, p.z) / CellSize));
		}

		// The middle of a cell's floor.
		glm::vec3 Middle(const glm::ivec2& c) const
		{
			return { (float(c.x) + 0.5f) * CellSize, float(IsOpen(c) ? At(c).Floor : 0), (float(c.y) + 0.5f) * CellSize };
		}

		// A vent's tube, and how far from the wall it goes up and where it opens.
		static constexpr float DuctRadius = 0.95f;
		static constexpr float DuctWall = 0.12f; // Around that.
		static constexpr float DuctFromWall = 1.2f;
		static constexpr float MouthFromWall = 2.6f;

		// Floors and ceilings are this thick: next to higher ground, the top of a wall is their side.
		static constexpr float SlabHeight = 0.5f;

		// A slanted panel is this high where it meets the wall. It is too steep to stand on.
		static constexpr float SlantHeight = 5.0f;

		static glm::vec3 SlantNormal(int way) { return glm::normalize(-Along(way) * SlantHeight + glm::vec3(0.0f, CellSize, 0.0f)); }

		// What is solid below a position in an open cell.
		float GroundAt(const glm::vec3& p) const;

		int BandOf(float y) const { return static_cast<int>(glm::floor((y - float(Base)) / float(BandHeight))); }

		// In the slab of a cell's floor or ceiling. Nothing else fills that.
		bool IsSlab(const glm::ivec2& c, float y) const
		{
			if (!IsOpen(c))
			{
				return false;
			}

			const float bottom = float(At(c).Floor - (At(c).Water ? WaterDepth : 0));
			const float top = float(At(c).Ceiling);
			return (y < bottom && y > bottom - SlabHeight) || (y > top && y < top + SlabHeight);
		}

		// Free air.
		bool IsAir(const glm::vec3& p) const
		{
			const glm::ivec2 c = CellOf(p);
			return IsOpen(c) && p.y > GroundAt(p) && p.y < float(At(c).Ceiling);
		}

		// What is solid of the wall on one side of a cell: from and to these heights (none: zero
		// or less of it). The first starts at the floor, the second ends at the ceiling.
		std::array<glm::ivec2, 2> WallOf(const glm::ivec2& c, int way) const;

		bool Sees(const glm::vec3& from, const glm::vec3& to) const;

		// Feet on the ground, or where a flight comes down.
		struct Flight
		{
			int Region = None; // None: in the water, or nowhere.
			glm::vec3 End{ 0.0f };
			bool Clean = true; // It hit nothing on the way.
			std::vector<glm::vec3> Path;
		};

		Flight Fly(glm::vec3 feet, glm::vec3 velocity) const;

		// The same, and it must come down on the same ground somewhat slower and faster too.
		Flight FlySafely(const glm::vec3& feet, const glm::vec3& velocity) const;
	};

	// Grounds that can be walked, after the cells changed.
	void FindRegions(Arena& arena);

	void FindSpots(Arena& arena);

	// A fling that fewer spots do does not count.
	inline constexpr int ArenaLeastSpots = 3;

	// The same for walking out of a wall or a ceiling. Onto a white floor there only has to be one.
	inline constexpr int ArenaLeastHops = 2;

	// How much further than onto a floor somebody falls until they are through a rift in it.
	inline constexpr float ArenaFallsOn = 0.9f;

	// Everything that can be done.
	void FindMoves(Arena& arena);

	// Whether the rays can still be turned.
	void CheckRays(Arena& arena);

	// What a piece of a vent's tube takes up, and all of them, with their corners.
	Arena::Box ArenaDuct(const glm::vec3& from, const glm::vec3& to);
	std::vector<Arena::Box> ArenaTube(const std::vector<glm::vec3>& path);

	// Nothing white right beside these any more: rift shots go through them, but what comes out
	// of a rift there does not.
	void DarkenBeside(Arena& arena, const std::vector<Arena::Box>& tube);

	// A vent's tube: up the wall behind its mouth, level across the room, and down to its other
	// end. False when there is no room for one. `clashes`: something else is there.
	bool LayArenaTube(const Arena& arena, Arena::Device& vent, const std::function<bool(const Arena::Box&)>& clashes);

	struct ArenaResult
	{
		bool Solvable = false;
		bool NeverStuck = false;
		std::vector<int> Stuck; // Where one could not get back from.
		std::uint32_t Signals = 0;
		std::vector<int> Reached; // Regions, in order.
		std::uint32_t Used = 0;	  // Kinds of move of one way to do it, as bits.
		int Steps = 0;
	};

	// `without`: kinds of move left out, as bits.
	ArenaResult SolveArena(const Arena& arena, std::uint32_t without = 0);

	// The speed a pad throws at, on the same arc the built one uses.
	glm::vec3 ArenaArc(const glm::vec3& from, const glm::vec3& to);

	// 0 (the same) and up.
	float HowDifferent(const Arena::Traits& a, const Arena::Traits& b);

	// Unlike the ones before it (`last`: the most recent last, five are enough). Takes
	// seconds on a few threads: not to be waited for, except the very first (nothing comes
	// before it, so any will do). `stats`, if any, gets what was tried. Once `cancel` is set,
	// what comes back may be empty.
	struct ArenaStats
	{
		int Carved = 0;
		int Solvable = 0;
		int Used = 0;
		float Seconds = 0.0f;
		std::array<int, 10> Rejected{};
	};

	Arena MakeArena(std::uint32_t seed, std::uint32_t difficulty, const std::deque<Arena::Traits>& last, ArenaStats* stats = nullptr,
		const std::atomic<bool>* cancel = nullptr);

	// A small room around one idea, none of the last ones, with things to play with: quick. Empty when none worked
	// out, or it was cancelled.
	Arena MakePocket(std::uint32_t seed, const std::deque<Arena::Puzzle>& last, const std::deque<Arena::Traits>& lastLarge,
		const std::atomic<bool>* cancel = nullptr);

	const char* GetName(Arena::Puzzle puzzle);
	const char* GetName(Arena::Shape shape);
	const char* GetName(Arena::Biome biome);
	const char* GetName(Arena::Move move);
	const char* GetName(Arena::JobKind job);

	// What a device alone makes possible.
	void FindDeviceMoves(const Arena& arena, int device, std::vector<Arena::Edge>& edges);

	// Out of a spot at some speed, for a person, or for a cube.
	Arena::Flight LeaveSpot(const Arena& arena, const Arena::Spot& spot, float speed, bool cube = false);

	// Spots that can be seen from somewhere in a region.
	std::vector<char> FindSeen(const Arena& arena, int region);

	// How far one can fall onto white floor from a region.
	struct ArenaDrop
	{
		glm::ivec2 Cell{ 0 }; // The floor's.
		float Height = 0.0f;
	};

	std::vector<ArenaDrop> FindDrops(const Arena& arena, int region);

	// Internal: carves the cells of a shape. False when it did not work out.
	bool CarveArena(Arena& arena, std::mt19937& random, std::uint32_t difficulty);

} // namespace Portals
