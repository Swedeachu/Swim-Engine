#include "Tools/Cinema/CinemaStudio.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <format>
#include <fstream>
#include <stdexcept>

namespace Cinema
{

	namespace
	{

		constexpr double BakeRate = 30.0;
		constexpr std::uint32_t VertexLimit = 14'000'000;
		constexpr std::uint32_t IndexLimit = 72'000'000;
		constexpr std::uint32_t BloomLevels = 8;

		struct Particle
		{
			glm::vec3 Position;
			float Aeration;
			glm::vec3 Velocity;
			float State;
			float C[12];
		};

		static_assert(sizeof(Particle) == 80);

		struct ShotConstants
		{
			glm::vec4 Eye[2];
			glm::vec4 Right[2];
			glm::vec4 Up[2];
			glm::vec4 Forward[2];
			std::uint32_t Width, Height, Seed, TubeCount;
			std::uint32_t RectCount, MaxBounces;
			float Haze, TubePick;
			glm::vec3 WetOrigin;
			float WetCell;
			glm::uvec3 WetGrid;
			float Damp;
			glm::vec4 Ambient;
		};

		struct TubeRecord
		{
			glm::vec3 A;
			float Radius;
			glm::vec3 B;
			std::uint32_t Group;
			float Cdf, Pick;
			float Padding[2];
		};

		struct BoxRecord
		{
			glm::vec3 Center;
			float Pick;
			glm::vec3 U;
			float Cdf;
			glm::vec3 V;
			float Padding;
			glm::vec3 Emission;
			float Padding2;
		};

		struct FinishConstants
		{
			std::uint32_t Width, Height, Frame, Denoise;
			float Exposure, Bloom, Vignette, Grain;
			float Fringe, Fade;
			float Padding[2];
		};

		std::uint32_t Groups(std::uint64_t count, std::uint32_t size)
		{
			return static_cast<std::uint32_t>((count + size - 1) / size);
		}

		std::uint32_t Bits(float value)
		{
			std::uint32_t bits;
			std::memcpy(&bits, &value, 4);
			return bits;
		}

		// Buffers too long for one row of groups.
		std::array<std::uint32_t, 3> Long(std::uint64_t count)
		{
			const auto groups = Groups(count, 256);
			return { std::min(groups, 65535u), Groups(groups, 65535), 1 };
		}

		float Luminance(const glm::vec3& c)
		{
			return glm::dot(c, glm::vec3(0.2126f, 0.7152f, 0.0722f));
		}

		template <typename T> void WriteOne(Gpu& gpu, const std::string& name, const T& value)
		{
			gpu.Write(name, std::as_bytes(std::span(&value, 1)));
		}

	} // namespace

	struct Studio::WaterParams
	{
		glm::uvec3 Grid;
		std::uint32_t Particles;
		glm::vec3 Origin;
		float Cell;
		glm::vec3 Gravity;
		float RestDensity;
		float SoundSquared, Viscosity, Speed, SubstepTime;
		glm::uvec3 Field;
		float Threshold;
		float Curb;
		std::uint32_t WallNode, Vertices, Indices;
		float Tilt, Clock;
		float Padding[2];
	};

	Studio::Studio(Gpu& device, const Scene& shot, const StudioSettings& options) : gpu(device), scene(shot), settings(options)
	{
		const auto size = scene.Liquid.High - scene.Liquid.Low;
		// Two solid nodes under the wall and the floor.
		grid = glm::uvec3(glm::ceil(size / settings.Cell)) + glm::uvec3(5, 5, 5);
		field = grid * 2u;
		substep = 0.3f * settings.Cell / settings.SoundSpeed;

		const std::uint64_t pixels = std::uint64_t(settings.Width) * settings.Height;

		for (const char* name : { "ColorEven", "ColorOdd", "FeatureNormal", "FeatureAlbedo", "HazeSum", "Light", "Guide", "Paint", "HazeA", "HazeB", "Picture" })
		{
			gpu.Create(name, pixels * 16);
		}

		gpu.Create("Variance", pixels * 4);
		gpu.Create("Output", pixels * 4);
		gpu.Create("Pyramid", pixels * 8);
		gpu.Create("Shot", sizeof(ShotConstants));
		gpu.Create("Finish", sizeof(FinishConstants));
		gpu.Create("Tubes", std::max<std::size_t>(scene.Tubes.size(), 1) * sizeof(TubeRecord));
		gpu.Create("SoftBoxes", 16 * sizeof(BoxRecord));
		gpu.Create("TubeGlow", MaxGroups * 16);
		gpu.Create("Params", sizeof(WaterParams));
		gpu.Create("Wet", (std::uint64_t(grid.x) * grid.y + std::uint64_t(grid.x) * grid.z) * 4);
		gpu.Write("Wet", std::vector<float>((std::size_t(grid.x) * grid.y + std::size_t(grid.x) * grid.z), 0.0f));

		const auto upload = [&](const std::string& prefix, const Mesh& mesh)
		{
			gpu.Create(prefix + "Vertices", mesh.Vertices.size() * sizeof(Vertex), true);
			gpu.Create(prefix + "Indices", mesh.Indices.size() * 4, true);
			gpu.Write(prefix + "Vertices", mesh.Vertices);
			gpu.Write(prefix + "Indices", mesh.Indices);
			gpu.BuildBlas(prefix, prefix + "Vertices", sizeof(Vertex), static_cast<std::uint32_t>(mesh.Vertices.size()), prefix + "Indices",
				static_cast<std::uint32_t>(mesh.Indices.size()), false);
		};
		upload("Static", scene.Solid);
		upload("Tube", scene.Neon);
		const bool water = settings.Water;
		gpu.Create("WaterVertices", water ? std::uint64_t(VertexLimit) * sizeof(Vertex) : 64, true);
		gpu.Create("WaterIndices", water ? std::uint64_t(IndexLimit) * 4 : 64, true);
		gpu.Create("MeshCounts", 16);
		gpu.Submit();
	}

	Studio::WaterParams Studio::Params() const
	{
		WaterParams p{};
		p.Grid = grid;
		p.Particles = particles;
		p.Cell = settings.Cell;
		p.Origin = scene.Liquid.Low - glm::vec3(2.0f * settings.Cell);
		p.Gravity = glm::vec3(0.0f, -9.81f * substep * substep / settings.Cell, 0.0f);
		p.RestDensity = 8.0f;
		p.SoundSquared = 0.3f * 0.3f;
		p.Viscosity = 0.0006f;
		p.Speed = settings.Cell / substep;
		p.SubstepTime = substep;
		p.Field = field;
		p.Threshold = 0.44f;
		p.Curb = scene.Liquid.Curb / settings.Cell;
		p.Vertices = VertexLimit;
		p.Indices = IndexLimit;
		return p;
	}

	std::filesystem::path Studio::StateFile(int index) const
	{
		return settings.Cache / std::format("water_{:.0f}mm", settings.Cell * 1000.0f) / std::format("{:04}.bin", index);
	}

	void Studio::Bake(double until, bool force)
	{
		const double start = scene.Liquid.Start;
		const int frames = static_cast<int>(std::ceil((std::min(until, scene.Liquid.End) - start) * BakeRate)) + 2;

		if (!force && std::filesystem::exists(StateFile(frames - 1)))
		{
			return;
		}

		std::filesystem::create_directories(StateFile(0).parent_path());
		const auto source = scene.Water(settings.Cell * 0.5f);
		particles = static_cast<std::uint32_t>(source.size());
		std::printf("Water: %u particles, %u x %u x %u nodes\n", particles, grid.x, grid.y, grid.z);
		const auto params = Params();
		std::vector<Particle> state(source.size());

		for (std::size_t i = 0; i < source.size(); ++i)
		{
			state[i] = {};
			state[i].Position = (source[i].Position - params.Origin) / settings.Cell;
			state[i].Velocity = source[i].Velocity * (substep / settings.Cell);
			state[i].State = 1.0f;
			state[i].C[3] = params.RestDensity;
		}

		const std::uint64_t nodes = std::uint64_t(grid.x) * grid.y * grid.z;
		gpu.Create("Particles", state.size() * sizeof(Particle));
		gpu.Create("GridSum", nodes * 16);
		gpu.Create("GridVelocity", nodes * 16);
		gpu.Create("GridDrag", nodes * 4);
		gpu.Create("Snapshot", state.size() * 16);
		gpu.Write("Particles", state);
		WriteOne(gpu, "Params", params);

		// Solids stop the water; the thin tubes only slow it.
		std::vector<float> drag(nodes, 0.0f);
		const auto node = [&](const glm::vec3& p) { return (p - params.Origin) / settings.Cell; };
		const auto each = [&](const glm::vec3& low, const glm::vec3& high, float value)
		{
			const auto a = glm::max(glm::ivec3(glm::ceil(node(low))), glm::ivec3(0));
			const auto b = glm::min(glm::ivec3(glm::floor(node(high))), glm::ivec3(grid) - 1);

			for (int z = a.z; z <= b.z; ++z)
			{
				for (int y = a.y; y <= b.y; ++y)
				{
					for (int x = a.x; x <= b.x; ++x)
					{
						auto& d = drag[std::size_t(x) + std::size_t(grid.x) * (std::size_t(y) + std::size_t(grid.y) * z)];
						d = std::max(d, value);
					}
				}
			}
		};

		for (const auto& tube : scene.Tubes)
		{
			each(glm::min(tube.A, tube.B) - settings.Cell, glm::max(tube.A, tube.B) + settings.Cell, 0.05f);
		}

		for (const auto& block : scene.Blocks)
		{
			each(block.Low, block.High, 1.0f);
		}

		gpu.Write("GridDrag", drag);
		std::vector<float> wet(std::size_t(grid.x) * grid.y + std::size_t(grid.x) * grid.z, 0.0f);
		gpu.Write("Wet", wet);
		const std::array<std::uint32_t, 3> volume{ Groups(grid.x, 8), Groups(grid.y, 8), Groups(grid.z, 4) };
		const std::array<std::uint32_t, 3> points{ Groups(particles, 256), 1, 1 };
		const double frameTime = scene.Liquid.TimeScale / BakeRate;
		const int steps = std::max(1, static_cast<int>(std::lround(frameTime / substep)));
		std::vector<std::uint32_t> snapshot(std::size_t(particles) * 4);
		const auto begin = std::chrono::steady_clock::now();

		for (int frame = 0; frame < frames; ++frame)
		{
			if (frame)
			{
				for (int step = 0; step < steps; ++step)
				{
					gpu.Dispatch("CinemaWaterClear", Long(nodes * 4));
					gpu.Dispatch("CinemaWaterMass", points);
					gpu.Dispatch("CinemaWaterMomentum", points);
					gpu.Dispatch("CinemaWaterGrid", volume);
					gpu.Dispatch("CinemaWaterMove", points);

					if (step % 8 == 7)
					{
						gpu.Submit();
					}
				}

				gpu.Dispatch("CinemaWaterWet", { Groups(grid.x, 8), Groups(std::max(grid.y, grid.z), 8), 1 }, { Bits(static_cast<float>(frameTime)), 0, 0, 0 });
			}

			gpu.Dispatch("CinemaWaterSnapshot", points);
			gpu.Read("Snapshot", std::as_writable_bytes(std::span(snapshot)));
			gpu.Read("Wet", std::as_writable_bytes(std::span(wet)));
			const auto path = StateFile(frame);
			std::ofstream file(path, std::ios::binary);
			// Only particles in the tank are kept.
			std::vector<std::uint32_t> live;
			live.reserve(snapshot.size());

			for (std::size_t i = 0; i < snapshot.size(); i += 4)
			{
				if (snapshot[i] != 0xffffffffu || snapshot[i + 1] != 0xffffffffu)
				{
					live.insert(live.end(), snapshot.begin() + i, snapshot.begin() + i + 4);
				}
			}

			const auto count = static_cast<std::uint32_t>(live.size() / 4);
			file.write(reinterpret_cast<const char*>(&count), 4);
			file.write(reinterpret_cast<const char*>(wet.data()), static_cast<std::streamsize>(wet.size() * 4));
			file.write(reinterpret_cast<const char*>(live.data()), static_cast<std::streamsize>(live.size() * 4));

			if (!file)
			{
				throw std::runtime_error("Cinema: cannot write " + path.string());
			}

			if (frame % 20 == 0 || frame + 1 == frames)
			{
				const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
				std::printf("Water %d / %d: %u in the tank, %.1f s\n", frame + 1, frames, count, seconds);
				std::fflush(stdout);
			}
		}

		for (const char* name : { "Particles", "GridSum", "GridVelocity", "GridDrag", "Snapshot" })
		{
			gpu.Release(name);
		}

		gpu.Submit();
		loaded = -1;
	}

	bool Studio::LoadWater(double time)
	{
		if (!settings.Water || time < scene.Liquid.Start)
		{
			return false;
		}

		const int index = static_cast<int>(std::lround((time - scene.Liquid.Start) * BakeRate));

		if (index != loaded)
		{
			std::ifstream file(StateFile(index), std::ios::binary);

			if (!file)
			{
				throw std::runtime_error("Cinema: the water is not baked at this time: " + StateFile(index).string());
			}

			std::vector<float> wet(std::size_t(grid.x) * grid.y + std::size_t(grid.x) * grid.z);
			file.read(reinterpret_cast<char*>(&particles), 4);
			file.read(reinterpret_cast<char*>(wet.data()), static_cast<std::streamsize>(wet.size() * 4));
			std::vector<std::uint32_t> state(std::size_t(particles) * 4);
			file.read(reinterpret_cast<char*>(state.data()), static_cast<std::streamsize>(state.size() * 4));
			gpu.Create("Snapshot", std::max<std::size_t>(state.size() * 4, 16));
			gpu.Write("Snapshot", state);
			gpu.Write("Wet", wet);
			loaded = index;
		}

		return particles > 0;
	}

	void Studio::Surface(float substeps)
	{
		const std::uint64_t nodes = std::uint64_t(field.x) * field.y * field.z;

		if (!gpu.Has("FieldSum"))
		{
			gpu.Create("FieldSum", nodes * 8);
			gpu.Create("FieldA", nodes * 8);
			gpu.Create("FieldB", nodes * 8);
			gpu.Create("CellVertex", nodes * 4);
		}

		WriteOne(gpu, "Params", Params());
		gpu.Write("MeshCounts", std::vector<std::uint32_t>(4, 0));
		const std::array<std::uint32_t, 3> volume{ Groups(field.x, 8), Groups(field.y, 8), Groups(field.z, 4) };
		gpu.Dispatch("CinemaWaterFieldClear", Long(nodes * 2));
		gpu.Dispatch("CinemaWaterSplat", { Groups(particles, 256), 1, 1 }, { Bits(substeps), 0, 0, 0 });

		for (std::uint32_t axis = 0; axis < 3; ++axis)
		{
			gpu.Dispatch("CinemaWaterSmooth", volume, { axis, axis, 0, 0 });
		}

		// Again, along the grid's other way round, for the grain of single particles.
		gpu.Dispatch("CinemaWaterSmooth", volume, { 2, 1, 0, 0 });
		gpu.Dispatch("CinemaWaterSmooth", volume, { 1, 2, 0, 0 });
		gpu.Dispatch("CinemaWaterSmooth", volume, { 0, 1, 0, 0 });
		gpu.Alias("FieldA", "FieldB");
		gpu.Dispatch("CinemaWaterVertices", volume);
		gpu.Dispatch("CinemaWaterTriangles", volume);
		gpu.Alias("FieldA", "FieldA");
		gpu.Dispatch("CinemaWaterDrops", { Groups(particles, 256), 1, 1 }, { Bits(substeps), 0, 0, 0 });
	}

	std::vector<std::uint32_t> Studio::Shoot(double time, std::uint32_t frame)
	{
		const double open = time;
		const double close = time + settings.Shutter / settings.Fps;
		const Moment moments[2] = { scene.At(open), scene.At(close) };
		const auto& now = moments[0];

		// Camera and lights.
		ShotConstants shot{};

		for (int i = 0; i < 2; ++i)
		{
			const auto& view = moments[i].View;
			const auto forward = glm::normalize(view.Target - view.Eye);
			auto right = glm::normalize(glm::cross(forward, glm::vec3(0, 1, 0)));
			auto up = glm::cross(right, forward);
			const float roll = glm::radians(view.Roll);
			const auto tilted = right * std::cos(roll) + up * std::sin(roll);
			up = up * std::cos(roll) - right * std::sin(roll);
			right = tilted;
			shot.Eye[i] = glm::vec4(view.Eye, std::tan(glm::radians(view.FieldOfView) * 0.5f));
			shot.Right[i] = glm::vec4(right, float(settings.Width) / float(settings.Height));
			shot.Up[i] = glm::vec4(up, view.Lens);
			shot.Forward[i] = glm::vec4(forward, view.Focus);
		}

		std::vector<TubeRecord> tubes;
		std::vector<BoxRecord> boxes;
		float tubePower = 0.0f;
		float boxPower = 0.0f;

		for (const auto& tube : scene.Tubes)
		{
			TubeRecord record{};
			record.A = tube.A;
			record.B = tube.B;
			record.Radius = tube.Radius;
			record.Group = tube.Group;
			record.Pick = Luminance(glm::vec3(now.Glow[tube.Group])) * tube.Radius * glm::distance(tube.A, tube.B);
			tubePower += record.Pick;
			record.Cdf = tubePower;
			tubes.push_back(record);
		}

		for (const auto& box : now.SoftBoxes)
		{
			BoxRecord record{};
			record.Center = box.Center;
			record.U = box.U;
			record.V = box.V;
			record.Emission = box.Emission;
			record.Pick = Luminance(box.Emission) * glm::length(glm::cross(box.U, box.V)) * 4.0f / 12.0f;
			boxPower += record.Pick;
			record.Cdf = boxPower;
			boxes.push_back(record);
		}

		for (auto& tube : tubes)
		{
			tube.Pick /= std::max(tubePower, 1e-9f);
			tube.Cdf /= std::max(tubePower, 1e-9f);
		}

		for (auto& box : boxes)
		{
			box.Pick /= std::max(boxPower, 1e-9f);
			box.Cdf /= std::max(boxPower, 1e-9f);
		}

		const float tubeShare = tubePower * 2.0f; // Around the wall tubes light everything from close by.
		shot.Width = settings.Width;
		shot.Height = settings.Height;
		shot.Seed = frame;
		shot.TubeCount = static_cast<std::uint32_t>(tubes.size());
		shot.RectCount = static_cast<std::uint32_t>(boxes.size());
		shot.MaxBounces = settings.Bounces;
		shot.Haze = now.Haze;
		shot.TubePick = tubePower <= 0.0f ? 0.0f : boxPower <= 0.0f ? 1.0f : std::clamp(tubeShare / (tubeShare + boxPower), 0.1f, 0.9f);
		shot.WetOrigin = scene.Liquid.Low - glm::vec3(2.0f * settings.Cell);
		shot.WetCell = settings.Cell;
		shot.WetGrid = grid;
		shot.Damp = now.Damp;
		shot.Ambient = glm::vec4(now.Ambient, 0.0f);
		WriteOne(gpu, "Shot", shot);
		gpu.Write("Tubes", tubes);
		gpu.Write("SoftBoxes", boxes);
		gpu.Write("TubeGlow", std::vector<glm::vec4>(now.Glow, now.Glow + MaxGroups));

		const std::uint64_t pixels = std::uint64_t(settings.Width) * settings.Height;

		for (const char* name : { "ColorEven", "ColorOdd", "FeatureNormal", "FeatureAlbedo", "HazeSum" })
		{
			gpu.Alias("Cleared", name);
			gpu.Dispatch("CinemaClear", Long(pixels), { static_cast<std::uint32_t>(pixels), 0, 0, 0 });
		}

		const std::uint32_t moves = LoadWater(open) ? std::max(settings.Shutters, 1u) : 1u;
		const std::uint32_t perMove = std::max(1u, settings.Samples / moves);
		std::uint32_t sample = 0;

		for (std::uint32_t move = 0; move < moves; ++move)
		{
			const double at = open + (close - open) * (move + 0.5) / moves;
			std::vector<Gpu::Instance> instances{ { "Static", 1 }, { "Tube", 2 } };

			if (LoadWater(at))
			{
				const double baked = scene.Liquid.Start + loaded / BakeRate;
				Surface(static_cast<float>((at - baked) * scene.Liquid.TimeScale / substep));
				std::uint32_t counts[4]{};
				gpu.Read("MeshCounts", std::as_writable_bytes(std::span(counts)));

				if (counts[0] > VertexLimit || counts[1] > IndexLimit)
				{
					std::printf("Water surface over its limit: %u vertices, %u indices\n", counts[0], counts[1]);
				}

				if (counts[1])
				{
					gpu.BuildBlas("Water", "WaterVertices", sizeof(Vertex), std::min(counts[0], VertexLimit), "WaterIndices", std::min(counts[1], IndexLimit), true);
					instances.push_back({ "Water", 4, false });
				}
			}

			gpu.BuildTlas(instances);

			for (std::uint32_t i = 0; i < perMove; ++i, ++sample)
			{
				const float shutter = (float(move) + (float(i) + 0.5f) / float(perMove)) / float(moves);
				gpu.Dispatch("CinemaTrace", { Groups(settings.Width, 8), Groups(settings.Height, 8), 1 }, { sample, Bits(shutter), 0, 0 });
				gpu.Submit();
			}
		}

		Finish(now, frame);
		std::vector<std::uint32_t> output(pixels);
		gpu.Read("Output", std::as_writable_bytes(std::span(output)));
		return output;
	}

	void Studio::Finish(const Moment& moment, std::uint32_t frame)
	{
		FinishConstants finish{};
		finish.Width = settings.Width;
		finish.Height = settings.Height;
		finish.Frame = frame;
		finish.Denoise = settings.Denoise ? 1u : 0u;
		finish.Exposure = moment.Exposure;
		finish.Bloom = moment.Bloom;
		finish.Vignette = 0.11f;
		finish.Grain = 0.018f;
		finish.Fringe = 0.7f;
		finish.Fade = moment.Fade;
		WriteOne(gpu, "Finish", finish);
		const std::array<std::uint32_t, 3> screen{ Groups(settings.Width, 8), Groups(settings.Height, 8), 1 };
		gpu.Dispatch("CinemaResolve", screen);

		for (std::uint32_t i = 0; i < 6; ++i)
		{
			gpu.Dispatch("CinemaHaze", screen, { std::max(1u, (1u << i) * settings.Height / 1080u), i & 1u, 0, 0 });
		}

		gpu.Dispatch("CinemaVariance", screen);

		for (std::uint32_t row = 0; row < settings.Height; row += 136)
		{
			gpu.Dispatch("CinemaDenoise", { screen[0], 17, 1 }, { row, std::min(row + 136, settings.Height), 0, 0 });
			gpu.Submit();
		}

		const auto level = [&](std::uint32_t l) -> std::array<std::uint32_t, 3>
		{ return { Groups(std::max(settings.Width >> l, 1u), 8), Groups(std::max(settings.Height >> l, 1u), 8), 1 }; };

		for (std::uint32_t l = 1; l <= BloomLevels; ++l)
		{
			gpu.Dispatch("CinemaBloomDown", level(l), { l, 0, 0, 0 });
		}

		for (std::uint32_t l = BloomLevels - 1; l >= 1; --l)
		{
			gpu.Dispatch("CinemaBloomUp", level(l), { l, 0, 0, 0 });
		}

		gpu.Dispatch("CinemaGrade", screen);
	}

} // namespace Cinema
