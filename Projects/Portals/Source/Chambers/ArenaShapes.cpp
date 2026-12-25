#include "Chambers/Arena.h"

#include <algorithm>
#include <cmath>
#include <utility>

// The shapes chambers are carved in. Each sets floors, ceilings and water; walls are where
// those change. A shape has as much freedom as it can take, so two of one kind differ too.
// How large it gets is up to Arena::Size.
namespace Portals
{

	namespace
	{

		class Carver
		{

		  public:

			Carver(Arena& arena, std::mt19937& random, std::uint32_t difficulty)
				: arena(arena), random(random), difficulty(static_cast<int>(std::min(difficulty, 6u)))
			{
			}

			bool Carve()
			{
				switch (arena.Form)
				{
				case Arena::Shape::Archipelago:
					Archipelago();
					break;
				case Arena::Shape::Shaft:
					Shaft();
					break;
				case Arena::Shape::Ring:
					Ring();
					break;
				case Arena::Shape::Canyon:
					Canyon();
					break;
				case Arena::Shape::Bowl:
					Bowl();
					break;
				case Arena::Shape::Warren:
					Warren();
					break;
				case Arena::Shape::Hub:
					Hub();
					break;
				case Arena::Shape::Split:
					Split();
					break;
				case Arena::Shape::Range:
					Range();
					break;
				case Arena::Shape::Cavern:
					Cavern();
					break;
				case Arena::Shape::Switchback:
					Switchback();
					break;
				default:
					Pillars();
					break;
				}

				return Finish();
			}

		  private:

			using Cell = Arena::Cell;

			int Pick(int low, int high) { return low + static_cast<int>(random() % static_cast<std::uint32_t>(std::max(high - low + 1, 1))); }

			// How long something is, from a medium chamber's to a large one's.
			int Span(int medium, int large)
			{
				const float at = float(medium) + float(large - medium) * (float(arena.Size) + Unit()) / float(Arena::SizeCount);
				return std::clamp(static_cast<int>(at + 0.5f), medium, large);
			}

			float Unit() { return float(random() & 0xffffu) / 65536.0f; }

			bool Chance(float share) { return Unit() < share; }

			void Size(int width, int depth)
			{
				arena.Width = std::clamp(width, 3, Arena::MaxSide);
				arena.Depth = std::clamp(depth, 3, Arena::MaxSide);
				arena.Cells.assign(std::size_t(arena.Width * arena.Depth), {});
			}

			void Set(int x, int z, int floor, int ceiling)
			{
				if (arena.Inside({ x, z }))
				{
					Cell& cell = arena.At({ x, z });
					cell.Open = true;
					cell.Water = false;
					cell.Floor = floor;
					cell.Ceiling = ceiling;
				}
			}

			void SetWater(int x, int z, int ceiling)
			{
				Set(x, z, arena.Water, ceiling);

				if (arena.Inside({ x, z }))
				{
					arena.At({ x, z }).Water = true;
				}
			}

			void Fill(int x0, int z0, int x1, int z1, int floor, int ceiling)
			{
				for (int z = z0; z <= z1; ++z)
				{
					for (int x = x0; x <= x1; ++x)
					{
						Set(x, z, floor, ceiling);
					}
				}
			}

			void Flood(int x0, int z0, int x1, int z1, int ceiling)
			{
				for (int z = z0; z <= z1; ++z)
				{
					for (int x = x0; x <= x1; ++x)
					{
						SetWater(x, z, ceiling);
					}
				}
			}

			// Islands in what is flooded, apart from each other. Keeps clear of x0..z1's edges.
			void Islands(int count, int smallest, int largest, int low, int high, int x0, int z0, int x1, int z1)
			{
				for (int tries = 0; tries < 200 && count > 0; ++tries)
				{
					const int w = Pick(smallest, largest);
					const int d = Pick(smallest, largest);
					const int x = Pick(x0, x1 - w + 1);
					const int z = Pick(z0, z1 - d + 1);
					bool clear = x >= x0 && z >= z0;

					for (int cz = z - 1; cz <= z + d && clear; ++cz)
					{
						for (int cx = x - 1; cx <= x + w; ++cx)
						{
							clear = clear && (!arena.IsOpen({ cx, cz }) || arena.At({ cx, cz }).Water);
						}
					}

					if (!clear)
					{
						continue;
					}

					const int floor = low + 2 * Pick(0, (high - low) / 2);
					const bool cut = w > 2 && d > 2 && Chance(0.5f);
					const int cutX = Chance(0.5f) ? x : x + w - 1;
					const int cutZ = Chance(0.5f) ? z : z + d - 1;

					for (int cz = z; cz < z + d; ++cz)
					{
						for (int cx = x; cx < x + w; ++cx)
						{
							if (arena.IsOpen({ cx, cz }) && !(cut && cx == cutX && cz == cutZ))
							{
								Set(cx, cz, floor, arena.At({ cx, cz }).Ceiling);
							}
						}
					}

					--count;
				}
			}

			// A lake of any outline, with a shore to come in and islands.
			void Archipelago()
			{
				const int w = Span(9, 18 + difficulty / 3);
				const int d = Span(9, 19 + difficulty / 3);
				const int ceiling = Span(16, 34);
				Size(w, d);
				const float cx = float(w - 1) * 0.5f;
				const float cz = float(d - 1) * 0.5f;
				const float power = 1.6f + Unit() * 4.0f;
				const float phase = Unit() * 6.28f;
				const int lobes = Pick(2, 5);

				for (int z = 0; z < d; ++z)
				{
					for (int x = 0; x < w; ++x)
					{
						const float u = std::abs(float(x) - cx) / (cx + 0.5f);
						const float v = std::abs(float(z) - cz) / (cz + 0.5f);
						const float angle = std::atan2(float(z) - cz, float(x) - cx);

						if (std::pow(u, power) + std::pow(v, power) < 1.0f + 0.18f * std::sin(angle * float(lobes) + phase))
						{
							SetWater(x, z, ceiling);
						}
					}
				}

				// The way in.
				const int start = Pick(w / 3, w * 2 / 3);
				Fill(start - 1, 0, start + 1, Pick(1, 2), 0, ceiling);
				Islands(5 + difficulty / 2 + Pick(0, 3), 2, 4, -2, 12, 1, 4, w - 2, d - 1);

				if (Chance(0.5f))
				{
					// A shelf along one side.
					const int side = Chance(0.5f) ? 0 : w - 2;
					const int from = Pick(d / 2, d - 5);
					const int height = 2 * Pick(2, 6);

					for (int z = from; z < std::min(from + Pick(3, 6), d); ++z)
					{
						for (int x = side; x < side + 2; ++x)
						{
							if (arena.IsOpen({ x, z }))
							{
								Set(x, z, height, ceiling);
							}
						}
					}
				}
			}

			// Ledges around a well, one above the other.
			void Shaft()
			{
				const int w = Span(6, 10);
				const int d = Span(6, 10);
				const int levels = Span(3, 5 + difficulty / 2);
				const int rise = Pick(5, 7);
				const int ceiling = levels * rise + Pick(8, 12);
				Size(w, d);
				Flood(0, 0, w - 1, d - 1, ceiling);
				Fill(w / 2 - 1, 0, w / 2 + 1, 1, 0, ceiling);

				// Around it clockwise, or back and forth, or anywhere.
				const int style = Pick(0, 2);
				const bool clockwise = Chance(0.5f);
				int side = 0;

				for (int level = 1; level <= levels; ++level)
				{
					side = style == 0 ? (clockwise ? level : 400 - level) % 4 : style == 1 ? (level % 2 == 1 ? 2 : 0) : (side + Pick(1, 3)) % 4;
					const int length = Pick(2, 4);
					const int deep = Pick(1, 2);
					const int floor = level * rise + Pick(-1, 1);
					const bool along = side % 2 == 0;
					const int span = along ? w : d;
					const int from = Pick(0, span - length);

					for (int i = from; i < from + length; ++i)
					{
						for (int k = 0; k < deep; ++k)
						{
							const int x = along ? i : side == 1 ? w - 1 - k : k;
							const int z = along ? (side == 2 ? d - 1 - k : k) : i;

							if (arena.IsOpen({ x, z }) && arena.At({ x, z }).Water)
							{
								Set(x, z, floor, ceiling);
							}
						}
					}
				}

				if (Chance(0.6f))
				{
					Islands(Pick(1, 2), 1, 2, 2, levels * rise / 2, 2, 3, w - 3, d - 3);
				}
			}

			// A walk around a moat, in pieces, and a tower in it.
			void Ring()
			{
				const int half = Span(5, 8 + difficulty / 4);
				const int w = half * 2 + 1;
				const int d = w + Pick(-1, 1 + arena.Size);
				const int ceiling = Span(18, 36);
				Size(w, d);
				const float cx = float(w - 1) * 0.5f;
				const float cz = float(d - 1) * 0.5f;
				const bool round = Chance(0.6f);
				const int pieces = Pick(4, 7);
				const int tower = 2 * Pick(3, 8);
				const float turn = Unit();
				std::vector<int> heights;

				for (int i = 0; i < pieces; ++i)
				{
					heights.push_back(i == 0 ? 0 : 2 * Pick(-1, 5));
				}

				for (int z = 0; z < d; ++z)
				{
					for (int x = 0; x < w; ++x)
					{
						const float u = (float(x) - cx) / (cx + 0.5f);
						const float v = (float(z) - cz) / (cz + 0.5f);
						const float out = round ? std::sqrt(u * u + v * v) : std::max(std::abs(u), std::abs(v));

						if (out > 1.0f)
						{
							continue;
						}

						const float around = std::atan2(u, -v) / 6.2831853f + 1.0f + 0.5f / float(pieces);
						const float along = around * float(pieces);
						const int piece = static_cast<int>(along) % pieces;
						const float within = along - std::floor(along);
						SetWater(x, z, ceiling);

						if (out > 0.7f && (piece == 0 || (within > 0.14f + 0.1f * turn && within < 0.9f)))
						{
							Set(x, z, heights[std::size_t(piece)], ceiling);
						}
						else if (out < 0.26f)
						{
							Set(x, z, tower, ceiling);
						}
					}
				}

				Islands(Pick(0, 3), 1, 2, 0, 8, w / 4, d / 4, w * 3 / 4, d * 3 / 4);
			}

			// A river that winds, between shelves at all heights.
			void Canyon()
			{
				const int w = Span(10, 17);
				const int d = Span(12, 22);
				const int top = Span(16, 34);
				Size(w, d);
				float x = float(w) * (0.3f + 0.4f * Unit());
				float drift = Unit() * 2.0f - 1.0f;
				int half = Pick(2, 4);

				for (int z = 0; z < d; ++z)
				{
					drift = std::clamp(drift + (Unit() - 0.5f) * 1.1f, -1.4f, 1.4f);
					x = std::clamp(x + (z > 2 ? drift : 0.0f), float(half) + 1.0f, float(w - half) - 2.0f);
					half = std::clamp(half + (Chance(0.4f) ? Pick(-1, 1) : 0), 2, 5);

					for (int cx = int(x) - half; cx <= int(x) + half; ++cx)
					{
						SetWater(cx, z, top);
					}
				}

				// Shelves on one side, then mostly the other.
				int z = 0;
				bool right = Chance(0.5f);
				int height = 0;

				while (z < d)
				{
					const int length = z == 0 ? 3 : Pick(2, 5);
					const int deep = Pick(1, 3);

					for (int row = z; row < std::min(z + length, d); ++row)
					{
						int first = w;
						int last = -1;

						for (int cx = 0; cx < w; ++cx)
						{
							if (arena.IsOpen({ cx, row }))
							{
								first = std::min(first, cx);
								last = std::max(last, cx);
							}
						}

						for (int k = 0; k < deep + (z == 0 ? 1 : 0); ++k)
						{
							if (const int cx = right ? last - k : first + k; arena.IsOpen({ cx, row }))
							{
								Set(cx, row, height, top);
							}
						}
					}

					z += length + Pick(0, 2);
					right = Chance(0.75f) ? !right : right;
					height = std::clamp(height + 2 * Pick(-2, 3), -2, top - 10);
				}
			}

			// Terraces, down to a pool or up to a peak.
			void Bowl()
			{
				const bool peak = Chance(0.5f);
				const int rings = Span(2, 4 + difficulty / 4);
				const int wide = 2;
				const int w = (rings * wide + Pick(1, 3)) * 2 + 1;
				const int d = w + Pick(-3, 3);
				const int step = Pick(4, 7);
				const int ceiling = (peak ? rings * step : 0) + Pick(14, 24);
				Size(w, d);
				const float cx = float(arena.Width - 1) * 0.5f;
				const float cz = float(arena.Depth - 1) * 0.5f;
				const bool round = Chance(0.5f);
				const int gap = Pick(0, 3);
				arena.Water = peak ? -4 : -rings * step - 4;

				for (int z = 0; z < arena.Depth; ++z)
				{
					for (int x = 0; x < arena.Width; ++x)
					{
						const float u = std::abs(float(x) - cx);
						const float v = std::abs(float(z) - cz) * cx / cz;
						const float out = round ? std::sqrt(u * u + v * v) : std::max(u, v);

						if (out > cx + 0.45f)
						{
							continue;
						}

						const int ring = static_cast<int>((cx + 0.45f - out) / float(wide));

						if (ring >= rings && !peak)
						{
							SetWater(x, z, ceiling);
						}
						else if (ring == 1 && peak && gap > 0)
						{
							SetWater(x, z, ceiling);
						}
						else
						{
							Set(x, z, (peak ? 1 : -1) * std::min(ring, rings) * step, ceiling);
						}
					}
				}

				// Cut through the terraces, so nobody walks all the way around.
				for (int cut = Pick(2, 4); cut > 0; --cut)
				{
					const bool along = Chance(0.5f);
					const int at = Pick(3, (along ? arena.Width : arena.Depth) - 4);
					const bool first = Chance(0.5f);

					for (int i = 0; i < (along ? arena.Depth : arena.Width) / 2; ++i)
					{
						const int k = first && along ? arena.Depth - 1 - i : first ? arena.Width - 1 - i : i;
						const int x = along ? at : k;
						const int z = along ? k : at;

						if (z > 2 && arena.IsOpen({ x, z }))
						{
							SetWater(x, z, ceiling);
						}
					}
				}
			}

			// Rooms that split and split, each its own height.
			void Warren()
			{
				const int w = Span(10, 17);
				const int d = Span(11, 20);
				Size(w, d);

				struct Room
				{
					int X0, Z0, X1, Z1, Floor, Ceiling;
					bool Wet;
				};
				std::vector<Room> rooms{ { 0, 0, w - 1, d - 1, 0, 0, false } };
				const std::size_t wanted = std::size_t(5 + difficulty / 2 + Pick(0, 2));

				for (int tries = 0; tries < 100 && rooms.size() < wanted; ++tries)
				{
					const std::size_t pick = random() % rooms.size();
					const Room room = rooms[pick];
					const int width = room.X1 - room.X0 + 1;
					const int depth = room.Z1 - room.Z0 + 1;
					const bool across = width > depth ? true : width < depth ? false : Chance(0.5f);
					const int size = across ? width : depth;

					if (size < 9)
					{
						continue;
					}

					const int at = Pick(4, size - 5);
					Room a = room;
					Room b = room;

					if (across)
					{
						a.X1 = room.X0 + at - 1;
						b.X0 = room.X0 + at + 1;
					}
					else
					{
						a.Z1 = room.Z0 + at - 1;
						b.Z0 = room.Z0 + at + 1;
					}

					rooms[pick] = a;
					rooms.push_back(b);
				}

				for (Room& room : rooms)
				{
					room.Floor = room.Z0 == 0 ? 0 : 2 * Pick(-1, 6);
					room.Wet = room.Z0 != 0 && Chance(0.5f);
					room.Ceiling = room.Floor + Pick(8, 22);

					if (room.Wet)
					{
						Flood(room.X0, room.Z0, room.X1, room.Z1, room.Ceiling);
						// A ground on one side, sometimes two.
						const int width = room.X1 - room.X0 + 1;
						const int cut = Pick(1, std::max(width / 2, 1));
						Fill(Chance(0.5f) ? room.X0 : room.X1 - cut + 1, room.Z0, room.X0 + width - 1, room.Z1, room.Floor, room.Ceiling);
						const int channel = room.X0 + Pick(1, std::max(width - 2, 1));

						for (int z = room.Z0; z <= room.Z1; ++z)
						{
							SetWater(channel, z, room.Ceiling);
						}
					}
					else
					{
						Fill(room.X0, room.Z0, room.X1, room.Z1, room.Floor, room.Ceiling);
					}
				}

				// Windows through the walls between them.
				for (std::size_t i = 0; i < rooms.size(); ++i)
				{
					for (std::size_t k = i + 1; k < rooms.size(); ++k)
					{
						const Room& a = rooms[i];
						const Room& b = rooms[k];
						const bool beside = a.X1 + 2 == b.X0 || b.X1 + 2 == a.X0;
						const bool behind = a.Z1 + 2 == b.Z0 || b.Z1 + 2 == a.Z0;
						const int from = beside ? std::max(a.Z0, b.Z0) : std::max(a.X0, b.X0);
						const int to = beside ? std::min(a.Z1, b.Z1) : std::min(a.X1, b.X1);

						if ((!beside && !behind) || to - from < 1)
						{
							continue;
						}

						const int wall = beside ? std::min(a.X1, b.X1) + 1 : std::min(a.Z1, b.Z1) + 1;
						const int size = Pick(1, std::min(to - from + 1, 4));
						const int start = Pick(from, to - size + 1);
						const int sill = std::max(a.Floor, b.Floor) + (Chance(0.4f) ? 0 : Pick(2, 4));
						const int top = std::max(std::min({ a.Ceiling, b.Ceiling, sill + Pick(5, 9) }), sill + 4);

						for (int at = start; at < start + size; ++at)
						{
							Set(beside ? wall : at, beside ? at : wall, sill, top);
						}
					}
				}
			}

			// A middle with wings on up to four sides.
			void Hub()
			{
				const int side = Span(5, 8);
				const int wing = Span(3, 6);
				const int narrow = Pick(3, std::min(side, 5));
				const int high = Span(16, 32);
				Size(side + wing * 2, side + wing * 2);
				const int low = wing;
				const int last = wing + side - 1;
				const bool lake = Chance(0.65f);

				if (lake)
				{
					Flood(low, low, last, last, high);
					Islands(Pick(1, 3), 2, 3, 0, 8, low + 1, low + 1, last - 1, last - 1);
				}
				else
				{
					Fill(low, low, last, last, 2 * Pick(-3, -1), high);
					SetWater(low + Pick(1, side - 2), low + Pick(1, side - 2), high);
				}

				for (int way = 0; way < 4; ++way)
				{
					if (way != 3 && way != 2 && Chance(0.15f))
					{
						continue;
					}

					const int floor = way == 3 ? 0 : 2 * Pick(0, 7);
					const int ceiling = floor + Pick(8, 16);
					const int from = low + Pick(0, side - narrow);
					const bool trench = way != 3 && Chance(0.6f);
					const int trenchAt = Pick(1, wing - 2);

					for (int out = 0; out < wing; ++out)
					{
						for (int k = 0; k < narrow; ++k)
						{
							const int x = way == 0 ? last + 1 + out : way == 1 ? low - 1 - out : from + k;
							const int z = way == 2 ? last + 1 + out : way == 3 ? low - 1 - out : from + k;

							if (trench && (out == trenchAt || out == trenchAt + 1))
							{
								SetWater(x, z, ceiling);
							}
							else
							{
								Set(x, z, floor + (trench && out > trenchAt ? 2 : 0), ceiling);
							}
						}
					}
				}
			}

			// Two halls side by side, or one behind the other, that see each other through windows.
			void Split()
			{
				const bool beside = Chance(0.5f);
				const int w = beside ? Span(12, 18) : Span(8, 12);
				const int d = beside ? Span(9, 15) : Span(12, 20);
				Size(w, d);
				const int wall = beside ? w / 2 + Pick(-2, 2) : d / 2 + Pick(-2, 2);
				const std::array<int, 2> ceilings{ Pick(14, 26), Pick(14, 26) };
				const std::array<int, 2> floors{ 0, 2 * Pick(-1, 5) };

				for (int z = 0; z < d; ++z)
				{
					for (int x = 0; x < w; ++x)
					{
						const int along = beside ? x : z;

						if (along != wall)
						{
							const int half = along < wall ? 0 : 1;
							// Grounds and water by turns.
							const int other = beside ? z : x;
							const int stripe = (other + half * 2) / 3;
							const bool wet = stripe % 2 == 1;

							if (wet)
							{
								SetWater(x, z, ceilings[std::size_t(half)]);
							}
							else
							{
								Set(x, z, floors[std::size_t(half)] + (z < 3 && half == 0 ? 0 : (stripe / 2) * Pick(1, 1) * 3),
									ceilings[std::size_t(half)]);
							}
						}
					}
				}

				const int length = beside ? d : w;

				for (int at = 1; at < length - 1;)
				{
					const int size = Pick(1, 3);
					const int sill = std::max(floors[0], floors[1]) + Pick(1, 6);

					for (int i = at; i < std::min(at + size, length - 1); ++i)
					{
						Set(beside ? wall : i, beside ? i : wall, sill, std::min({ sill + 6, ceilings[0], ceilings[1] }));
					}

					at += size + Pick(1, 3);
				}
			}

			// A run-up, a very wide gap with a few things in it, and what is past that.
			void Range()
			{
				const int w = Span(6, 12);
				const int near = Span(4, 7);
				const int gap = Span(6, 12);
				const int past = Span(3, 5);
				const int ceiling = Span(20, 40);
				const int drop = 2 * Pick(-2, 5);
				Size(w, near + gap + past);
				Fill(0, 0, w - 1, near - 1, 0, ceiling);
				Flood(0, near, w - 1, near + gap - 1, ceiling);
				Fill(0, near + gap, w - 1, near + gap + past - 1, drop, ceiling);

				// A balcony over the start, to fall from.
				const int high = 2 * Pick(5, 9);
				const int side = Chance(0.5f) ? 0 : w - 2;
				Fill(side, near - Pick(3, 4), side + 1, near - 1, high, ceiling);
				Islands(Pick(2, 4), 1, 3, 0, 14, 0, near + 2, w - 1, near + gap - 3);

				if (Chance(0.5f))
				{
					Fill(0, near + gap + past - 2, w / 2, near + gap + past - 1, drop + 2 * Pick(2, 5), ceiling);
				}
			}

			void Cavern()
			{
				const int w = Span(11, 18);
				const int d = Span(11, 20);
				Size(w, d);
				std::vector<bool> open(std::size_t(w * d));
				const auto at = [&](int x, int z)
				{
					return x >= 0 && z >= 0 && x < w && z < d && open[std::size_t(z * w + x)];
				};

				for (std::size_t i = 0; i < open.size(); ++i)
				{
					open[i] = Chance(0.6f);
				}

				for (int pass = 0; pass < 4; ++pass)
				{
					auto next = open;

					for (int z = 0; z < d; ++z)
					{
						for (int x = 0; x < w; ++x)
						{
							int count = 0;

							for (int dz = -1; dz <= 1; ++dz)
							{
								for (int dx = -1; dx <= 1; ++dx)
								{
									count += at(x + dx, z + dz) ? 1 : 0;
								}
							}

							next[std::size_t(z * w + x)] = count >= 5;
						}
					}

					open = std::move(next);
				}

				// Hills and hollows: a few waves, in steps.
				const float a = 0.25f + Unit() * 0.35f;
				const float b = 0.25f + Unit() * 0.35f;
				const float phase = Unit() * 6.28f;
				const float high = 4.0f + Unit() * 4.0f;
				const int step = Pick(3, 5);
				const int top = Pick(18, 30);

				for (int z = 0; z < d; ++z)
				{
					for (int x = 0; x < w; ++x)
					{
						const bool entry = z < 3 && std::abs(x - w / 2) < 2;

						if (!at(x, z) && !entry)
						{
							continue;
						}

						const float wave = std::sin(float(x) * a + phase) + std::cos(float(z) * b - phase) + std::sin(float(x + z) * 0.2f);
						const int floor = entry ? 0 : static_cast<int>(std::floor(wave * high / float(step))) * step;
						const int ceiling = top + 2 * static_cast<int>(std::floor(2.0f * std::sin(float(x - z) * 0.35f + phase)));

						if (floor < -2)
						{
							SetWater(x, z, ceiling);
						}
						else
						{
							Set(x, z, floor, std::max(ceiling, floor + 7));
						}
					}
				}
			}

			// Long galleries, folded back and forth, with low walls and gaps between them.
			void Switchback()
			{
				const int lanes = Span(2, 5);
				const int wide = Pick(3, 4);
				const int length = Span(9, 17);
				const bool across = Chance(0.5f);
				const int rise = 2 * Pick(1, 3);
				const int ceiling = lanes * rise + Pick(12, 18);
				const int total = lanes * (wide + 1) - 1;
				Size(across ? length : total, across ? total : length);

				for (int lane = 0; lane < lanes; ++lane)
				{
					const int floor = lane * rise;
					const int from = lane * (wide + 1);
					const int trench = Pick(3, length - 6);
					const int size = Pick(2, 4);

					for (int along = 0; along < length; ++along)
					{
						for (int k = 0; k <= wide; ++k)
						{
							const int x = across ? along : from + k;
							const int z = across ? from + k : along;

							if (k == wide)
							{
								// Between two galleries there is a parapet, or a gap to look through.
								if (lane + 1 < lanes && (along + lane) % 5 != 0)
								{
									SetWater(x, z, ceiling);
								}
							}
							else if (along >= trench && along < trench + size)
							{
								SetWater(x, z, ceiling);
							}
							else
							{
								Set(x, z, floor + (along > trench && lane > 0 ? 2 : 0), ceiling);
							}
						}
					}
				}
			}

			void Pillars()
			{
				const int w = Span(8, 16);
				const int d = Span(9, 19);
				const int ceiling = Span(20, 42);
				const int apart = Pick(3, 4);
				const bool climb = Chance(0.5f);
				Size(w, d);
				Flood(0, 0, w - 1, d - 1, ceiling);
				const int start = w / 2;
				Fill(start - 1, 0, start + 1, 1, 0, ceiling);

				for (int z = 3; z < d; z += apart)
				{
					for (int x = Pick(0, 2); x < w; x += apart)
					{
						if (Chance(0.4f))
						{
							continue;
						}

						const int px = std::min(x + Pick(0, 1), w - 1);
						const int pz = std::min(z + Pick(0, 1), d - 1);
						const int size = Chance(0.45f) ? 2 : 1;
						const int floor = climb ? z * 14 / d + 2 * Pick(-1, 2) : 2 * Pick(-1, 7);
						Fill(px, pz, std::min(px + size - 1, w - 1), std::min(pz + size - 1, d - 1), floor, ceiling);
					}
				}

				Fill(Pick(0, w - 5), d - 2, Pick(w / 2, w - 1), d - 1, climb ? 16 : 2 * Pick(0, 6), ceiling);
			}

			// Grounds that can be walked, by cell (-1: none), and how large each is.
			std::vector<int> Label(std::vector<int>& sizes) const
			{
				std::vector<int> labels(arena.Cells.size(), -1);
				const auto at = [&](const glm::ivec2& c) -> int&
				{
					return labels[std::size_t(c.y * arena.Width + c.x)];
				};
				sizes.clear();

				for (int z = 0; z < arena.Depth; ++z)
				{
					for (int x = 0; x < arena.Width; ++x)
					{
						if (!arena.IsGround({ x, z }) || at({ x, z }) >= 0)
						{
							continue;
						}

						const int label = static_cast<int>(sizes.size());
						std::vector<glm::ivec2> found{ { x, z } };
						at(found.front()) = label;

						for (std::size_t i = 0; i < found.size(); ++i)
						{
							for (const glm::ivec2& way : Arena::Ways)
							{
								const glm::ivec2 next = found[i] + way;

								if (arena.IsGround(next) && at(next) < 0 && std::abs(arena.At(next).Floor - arena.At(found[i]).Floor) <= 1)
								{
									at(next) = label;
									found.push_back(next);
								}
							}
						}

						sizes.push_back(static_cast<int>(found.size()));
					}
				}

				return labels;
			}

			// Water that a ground could spread to and stay at least two cells from all others
			// (-1: not).
			int SpreadsTo(const std::vector<int>& labels, const glm::ivec2& c, int only = -1) const
			{
				int found = -1;

				for (const glm::ivec2& way : Arena::Ways)
				{
					if (const glm::ivec2 beside = c + way; arena.IsGround(beside))
					{
						const int label = labels[std::size_t(beside.y * arena.Width + beside.x)];
						found = found < 0 && (only < 0 || only == label) ? label : found;
					}
				}

				for (int z = c.y - 2; z <= c.y + 2 && found >= 0; ++z)
				{
					for (int x = c.x - 2; x <= c.x + 2; ++x)
					{
						if (arena.IsGround({ x, z }) && labels[std::size_t(z * arena.Width + x)] != found)
						{
							return -1;
						}
					}
				}

				return found;
			}

			// Adds a cell of water to the ground next to it.
			bool Spread(std::vector<int>& labels, const glm::ivec2& c, int only = -1)
			{
				Cell& cell = arena.At(c);
				const int label = cell.Open && cell.Water ? SpreadsTo(labels, c, only) : -1;

				for (const glm::ivec2& way : Arena::Ways)
				{
					if (const glm::ivec2 beside = c + way; label >= 0 && arena.IsGround(beside) && cell.Ceiling > arena.At(beside).Floor + 4)
					{
						cell.Water = false;
						cell.Floor = arena.At(beside).Floor;
						labels[std::size_t(c.y * arena.Width + c.x)] = label;
						return true;
					}
				}

				return false;
			}

			// Grounds too small to do anything on get larger, join the one beside them, or go.
			void Tidy()
			{
				constexpr int Least = 4;

				// Their small ones are what one looks through.
				if (arena.Form == Arena::Shape::Warren || arena.Form == Arena::Shape::Split)
				{
					return;
				}

				for (int pass = 0; pass < 3; ++pass)
				{
					std::vector<int> sizes;
					std::vector<int> labels = Label(sizes);

					for (int label = 0; label < int(sizes.size()); ++label)
					{
						if (sizes[std::size_t(label)] >= Least || labels[std::size_t(arena.Entry.Cell.x)] == label)
						{
							continue;
						}

						for (bool grew = true; grew && sizes[std::size_t(label)] < Least;)
						{
							grew = false;

							for (int i = 0; i < int(arena.Cells.size()) && !grew; ++i)
							{
								grew = Spread(labels, { i % arena.Width, i / arena.Width }, label);
							}

							sizes[std::size_t(label)] += grew ? 1 : 0;
						}

						if (sizes[std::size_t(label)] >= Least)
						{
							continue;
						}

						// The closest in height beside it.
						int best = 1000;
						int own = 0;

						for (int i = 0; i < int(labels.size()); ++i)
						{
							for (const glm::ivec2& way : Arena::Ways)
							{
								const glm::ivec2 beside = glm::ivec2(i % arena.Width, i / arena.Width) + way;

								if (labels[std::size_t(i)] == label && arena.IsGround(beside)
									&& labels[std::size_t(beside.y * arena.Width + beside.x)] != label)
								{
									own = arena.Cells[std::size_t(i)].Floor;
									const int floor = arena.At(beside).Floor;
									best = best == 1000 || std::abs(floor - own) < std::abs(best - own) ? floor : best;
								}
							}
						}

						for (int i = 0; i < int(labels.size()); ++i)
						{
							if (Cell& cell = arena.Cells[std::size_t(i)]; labels[std::size_t(i)] == label)
							{
								cell.Water = best == 1000;
								cell.Floor = cell.Water ? arena.Water : best;
							}
						}
					}
				}
			}

			// Some water is enough: grounds get larger, up to each other's jumping distance, and
			// one side of what is left is dry, below all of them.
			void Drain()
			{
				const auto share = [this]
				{
					int open = 0;
					int water = 0;

					for (const Cell& cell : arena.Cells)
					{
						open += cell.Open ? 1 : 0;
						water += cell.Open && cell.Water ? 1 : 0;
					}

					return float(water) / float(std::max(open, 1));
				};
				const float target = 0.08f + 0.14f * Unit();
				const float between = Chance(0.35f) ? 1.0f : glm::mix(target, share(), Unit() * 0.7f);
				std::vector<int> sizes;
				std::vector<int> labels = Label(sizes);
				std::vector<int> order(arena.Cells.size());

				for (std::size_t i = 0; i < order.size(); ++i)
				{
					order[i] = int(i);
				}

				for (bool grew = true; grew && share() > between;)
				{
					grew = false;
					std::shuffle(order.begin(), order.end(), random);

					for (std::size_t i = 0; i < order.size() && share() > between; ++i)
					{
						grew = Spread(labels, { order[i] % arena.Width, order[i] / arena.Width }) || grew;
					}
				}

				if (share() <= target + 0.04f)
				{
					return;
				}

				int lowest = 1000;

				for (const Cell& cell : arena.Cells)
				{
					lowest = cell.Open && !cell.Water ? std::min(lowest, cell.Floor) : lowest;
				}

				const int floor = lowest - Pick(5, 7);
				const bool along = Chance(0.5f);
				const bool last = Chance(0.5f);
				const int lines = along ? arena.Depth : arena.Width;
				const int width = along ? arena.Width : arena.Depth;

				for (int line = 0; line < lines && share() > target; ++line)
				{
					for (int i = 0; i < width; ++i)
					{
						const int at = last ? lines - 1 - line : line;

						if (Cell& cell = arena.At(along ? glm::ivec2(i, at) : glm::ivec2(at, i)); cell.Open && cell.Water)
						{
							cell.Water = false;
							cell.Floor = floor;
						}
					}
				}
			}

			// The same in all: turned around, trimmed, with a way in at the first row.
			bool Finish()
			{
				// Mirrored, half of the time.
				if (Chance(0.5f))
				{
					for (int z = 0; z < arena.Depth; ++z)
					{
						const auto row = arena.Cells.begin() + z * arena.Width;
						std::reverse(row, row + arena.Width);
					}
				}

				// The way in.
				std::vector<int> starts;

				for (int x = 0; x < arena.Width; ++x)
				{
					if (arena.IsGround({ x, 0 }) && arena.IsGround({ x, 1 }) && arena.At({ x, 0 }).Floor == arena.At({ x, 1 }).Floor)
					{
						starts.push_back(x);
					}
				}

				if (starts.empty())
				{
					return false;
				}

				const int start = starts[random() % starts.size()];
				arena.Entry = { { start, 0 }, 3 };
				const int level = arena.At({ start, 0 }).Floor;
				arena.Water -= level;

				for (Cell& cell : arena.Cells)
				{
					cell.Floor -= level;
					cell.Ceiling -= level;
				}

				Tidy();
				Drain();
				Tidy();

				// All ground is above the water.
				for (const Cell& cell : arena.Cells)
				{
					arena.Water = cell.Open && !cell.Water ? std::min(arena.Water, cell.Floor - 3) : arena.Water;
				}

				for (Cell& cell : arena.Cells)
				{
					cell.Floor = cell.Water ? arena.Water : cell.Floor;
				}

				int lowest = arena.Water - Arena::WaterDepth;

				for (Cell& cell : arena.Cells)
				{
					if (cell.Open)
					{
						cell.Ceiling = std::max(cell.Ceiling, cell.Floor + (cell.Water ? 6 : 5));
						lowest = std::min(lowest, cell.Floor);
					}
				}

				arena.Base = lowest;
				arena.Base -= ((arena.Base % Arena::BandHeight) + Arena::BandHeight) % Arena::BandHeight;
				return true;
			}

			Arena& arena;
			std::mt19937& random;
			int difficulty;

		};

	} // namespace

	bool CarveArena(Arena& arena, std::mt19937& random, std::uint32_t difficulty)
	{
		return Carver(arena, random, difficulty).Carve();
	}

} // namespace Portals
