#include "Racing/CourseData.h"

#include "Racing/CourseFile.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <type_traits>

namespace TakedownRush
{

	namespace
	{

		constexpr std::uint32_t FileMark = 0x43525254; // "TRRC".
		constexpr std::uint32_t FileVersion = 1;

		struct Writer
		{
			std::vector<std::byte> Out;

			void Bytes(void* data, std::size_t size)
			{
				const auto* from = static_cast<const std::byte*>(data);
				Out.insert(Out.end(), from, from + size);
			}

			static constexpr bool Reads = false;
		};

		struct Reader
		{
			std::span<const std::byte> In;

			void Bytes(void* data, std::size_t size)
			{
				if (size > In.size())
				{
					throw std::runtime_error("the course file ends too early");
				}

				std::memcpy(data, In.data(), size);
				In = In.subspan(size);
			}

			static constexpr bool Reads = true;
		};

		// Everything passes the same way in and out: numbers and vectors as they lie in memory, one by
		// one, so that no gap between them gets into the file.
		template <typename A, typename T>
			requires(std::is_arithmetic_v<T> || std::is_enum_v<T>)
		void Pass(A& file, T& value)
		{
			file.Bytes(&value, sizeof(value));
		}

		template <typename A, glm::length_t N> void Pass(A& file, glm::vec<N, float>& value) { file.Bytes(&value, sizeof(value)); }

		template <typename A> std::size_t PassCount(A& file, std::size_t count)
		{
			auto number = static_cast<std::uint32_t>(count);
			Pass(file, number);

			if constexpr (A::Reads)
			{
				if (number > file.In.size()) // Nothing in it is smaller than a byte.
				{
					throw std::runtime_error("the course file is broken");
				}
			}

			return number;
		}

		template <typename A> void Pass(A& file, std::string& text)
		{
			text.resize(PassCount(file, text.size()));
			file.Bytes(text.data(), text.size());
		}

		template <typename A, typename T> void Pass(A& file, std::vector<T>& list)
		{
			list.resize(PassCount(file, list.size()));

			for (T& item : list)
			{
				Pass(file, item);
			}
		}

		template <typename A, typename... T> void All(A& file, T&... values) { (Pass(file, values), ...); }

		// Heights to a few millimetres.
		template <typename A> void PassHeights(A& file, std::vector<float>& values)
		{
			constexpr float Nowhere = -1e8f;
			const std::size_t count = PassCount(file, values.size());
			float low = 0.0f;
			float step = 1.0f;

			if constexpr (!A::Reads)
			{
				low = values.empty() ? 0.0f : 1e9f;
				float high = -low;

				for (const float value : values)
				{
					low = value > Nowhere ? std::min(low, value) : low;
					high = value > Nowhere ? std::max(high, value) : high;
				}

				step = std::max(high - low, 1.0f) / 65534.0f;
			}

			All(file, low, step);
			values.resize(count);

			for (float& value : values)
			{
				std::uint16_t whole = A::Reads || value <= Nowhere ? 65535 : static_cast<std::uint16_t>(std::lround((value - low) / step));
				Pass(file, whole);
				value = whole == 65535 ? -1e9f : low + step * static_cast<float>(whole);
			}
		}

		template <typename A> void Pass(A& file, SceneryMotion& m)
		{
			All(file, m.Name, m.At, m.Yaw, m.Axis, m.Spin, m.Path, m.Closed, m.Speed, m.Count, m.Gap, m.Lift, m.Bob, m.Upright, m.Cue, m.Begin, m.Step, m.Lag, m.Fixed, m.Facing, m.Turns);
		}

		template <typename A> void Pass(A& file, SceneryBurst& b) { All(file, b.Cue, b.At, b.Kind, b.Position, b.Velocity, b.Size, b.Color); }

		template <typename A> void Pass(A& file, CourseData::Model& m) { All(file, m.File, m.At, m.Yaw); }

		template <typename A> void Pass(A& file, CourseData::Mover& m) { All(file, m.What, m.File, m.Node, m.Line, m.Along); }

		template <typename A> void Pass(A& file, CourseData::Lamp& l) { All(file, l.Position, l.Color, l.Intensity, l.Range); }

		template <typename A> void Pass(A& file, CourseData::Parked& p) { All(file, p.Position, p.Yaw, p.Style, p.Paint); }

		template <typename A> void Pass(A& file, CourseData::Collider& c) { All(file, c.Centre, c.Half, c.Points, c.Layer, c.Tag, c.Wall); }

		template <typename A> void Pass(A& file, CourseData& d)
		{
			All(file, d.Design, d.Road, d.Place, d.Land.Origin, d.Land.Cell, d.Land.Width, d.Land.Height);
			PassHeights(file, d.Land.Values);
			All(file, d.HasSea, d.SeaLevel, d.SeaWaves, d.RoofOrigin, d.RoofCell, d.RoofSize);
			PassHeights(file, d.Roofs);
			All(file, d.Models, d.Movers, d.Bursts, d.Lamps, d.ParkedCars, d.Colliders, d.Fires, d.Places);
		}

		// The parts of a course, for its hash.
		template <typename A> void Pass(A& file, CourseCorner& c) { All(file, c.At, c.Height, c.Radius, c.Width, c.Bank); }

		template <typename A> void Pass(A& file, CourseJump& j) { All(file, j.At, j.Height, j.Gap, j.Piece); }

		template <typename A> void Pass(A& file, CourseTunnel& t) { All(file, t.From, t.To); }

		template <typename A> void Pass(A& file, CourseShortcut& s) { All(file, s.From, s.To, s.Via, s.Covered, s.Jump, s.Style); }

		template <typename A> void Pass(A& file, CourseRoad& r) { All(file, r.From, r.To, r.Via, r.Radius, r.Jumps, r.Heights); }

		template <typename A> void Pass(A& file, CourseZone& z) { All(file, z.From, z.To, z.Side, z.Kind); }

		template <typename A> void Pass(A& file, CourseWater& w) { All(file, w.Points, w.Area, w.Wet, w.Width, w.Bank, w.Depth, w.Waves); }

		template <typename A> void Pass(A& file, CourseHill& h) { All(file, h.At, h.Radius, h.Height, h.Steep); }

		template <typename A> void Pass(A& file, CourseLandmark& l) { All(file, l.Kind, l.At, l.Yaw, l.Size, l.Path, l.Speed); }

		template <typename A> void Pass(A& file, CourseTarget& t) { All(file, t.At, t.Name); }

		// The names and the sky change nothing that is baked.
		template <typename A> void Pass(A& file, CourseDesign& d)
		{
			TrackTheme& t = d.Theme;
			CourseRelief& r = d.Relief;
			All(file, t.Kind, t.Seed, t.LanesPerSide, t.LaneWidth, t.Night, t.Ground, t.Wall, t.Accent, t.Rain, d.Start, d.Corners, d.Jumps, d.Tunnels, d.TunnelName, d.Shortcuts, d.Roads, d.Zones,
				d.Waters, d.Hills, d.Landmarks, r.Rough, r.Rise, r.From, r.To, r.Horizon, r.Sharp, d.Boards, d.Targets);
		}

		std::uint64_t Hash(const std::vector<std::byte>& bytes)
		{
			std::uint64_t hash = 0xcbf29ce484222325ull;

			for (const std::byte byte : bytes)
			{
				hash = (hash ^ static_cast<std::uint64_t>(byte)) * 0x100000001b3ull;
			}

			return hash;
		}

	} // namespace

	float LandHeights::At(float x, float z) const
	{
		if (Values.empty())
		{
			return 0.0f;
		}

		const float fx = std::clamp((x - Origin.x) / Cell, 0.0f, static_cast<float>(Width - 1) - 0.001f);
		const float fz = std::clamp((z - Origin.y) / Cell, 0.0f, static_cast<float>(Height - 1) - 0.001f);
		const int ix = static_cast<int>(fx);
		const int iz = static_cast<int>(fz);
		const float tx = fx - static_cast<float>(ix);
		const float tz = fz - static_cast<float>(iz);
		const auto h = [&](int a, int b) { return Values[static_cast<std::size_t>(b * Width + a)]; };
		const float h00 = h(ix, iz);
		const float h11 = h(ix + 1, iz + 1);
		return tz > tx ? h00 + (h(ix, iz + 1) - h00) * tz + (h11 - h(ix, iz + 1)) * tx : h00 + (h(ix + 1, iz) - h00) * tx + (h11 - h(ix + 1, iz)) * tz;
	}

	std::vector<std::byte> WriteCourseData(const CourseData& data)
	{
		Writer file;
		std::uint32_t mark = FileMark;
		std::uint32_t version = FileVersion;
		CourseData copy = data; // Pass takes what it may write to.
		All(file, mark, version, copy);
		return std::move(file.Out);
	}

	CourseData ReadCourseData(std::span<const std::byte> bytes)
	{
		Reader file{ bytes };
		std::uint32_t mark = 0;
		std::uint32_t version = 0;
		All(file, mark, version);

		if (mark != FileMark || version != FileVersion)
		{
			throw std::runtime_error("the course file is of another version of the game: Build > Make Assets makes it again");
		}

		CourseData data;
		Pass(file, data);

		if (data.Land.Width < 2 || data.Land.Height < 2 || data.Land.Values.size() != static_cast<std::size_t>(data.Land.Width) * static_cast<std::size_t>(data.Land.Height) ||
			data.Roofs.size() != static_cast<std::size_t>(data.RoofSize) * static_cast<std::size_t>(data.RoofSize))
		{
			throw std::runtime_error("the course file is broken");
		}

		return data;
	}

	std::uint64_t GetMadeFrom(std::span<const std::byte> bytes)
	{
		std::array<std::uint64_t, 2> head{}; // The mark and version, then Design.
		std::memcpy(head.data(), bytes.data(), std::min(bytes.size(), sizeof(head)));
		return bytes.size() >= sizeof(head) ? head[1] : 0;
	}

	std::uint64_t HashDesign(const CourseDesign& design)
	{
		Writer file;
		CourseDesign copy = design;
		Pass(file, copy);
		return Hash(file.Out);
	}

	std::uint64_t HashRoad(const CourseDesign& design)
	{
		Writer file;
		CourseDesign copy = design;
		All(file, copy.Theme.LanesPerSide, copy.Theme.LaneWidth, copy.Start, copy.Corners, copy.Jumps, copy.Tunnels, copy.Shortcuts, copy.Roads);
		return Hash(file.Out);
	}

	std::string GetPlaceName(const CourseDesign& design)
	{
		std::string name;
		bool capital = true;
		const std::string file = design.File.substr(design.File.find_last_of('/') + 1);

		for (const char letter : file.substr(0, file.find('.')))
		{
			if (std::isalpha(static_cast<unsigned char>(letter)))
			{
				name += capital ? static_cast<char>(std::toupper(static_cast<unsigned char>(letter))) : letter;
				capital = false;
			}
			else
			{
				capital = true;
			}
		}

		return name;
	}

	std::string GetCourseDataPath(const CourseDesign& design, int route) { return "Courses/" + GetPlaceName(design) + "/" + std::to_string(route) + ".course"; }

} // namespace TakedownRush
