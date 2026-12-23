// SwimCinema: shoots the engine's films from their source code. docs/Cinema.md.

#include "Tools/Cinema/CinemaStudio.h"
#include "Tools/Cinema/Scenes/BoostFire.h"
#include "Tools/Cinema/Scenes/SwimIntro.h"

#include "Engine/Systems/Tooling/ImageEncoding.h"
#include "Engine/Systems/Video/VideoEncoder.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>

namespace
{

	constexpr const char* Usage = R"(SwimCinema <command> [--option=value ...]

  bake     Simulate the scene's water into the cache (reused until --force).
  frame    Shoot single frames:  --at=1.8,4.5  --out=picture.png  (several times make a sheet)
  render   Shoot every frame into the cache; frames already there are kept. --from= --to= (seconds)
  encode   The rendered frames and the soundtrack into a video:  --out=film.mp4
  sound    The soundtrack alone:  --out=sound.wav
  boost-fire  Takedown Rush's boost meter: --out=Assets/Textures/Racing

  --width= --height= --fps=   1920 x 1080 at 60
  --samples=   a pixel (64)            --shutters=  water surfaces a frame (4)
  --cell=      water cell, metres (0.025; larger is a faster draft)
  --cache=     folder for baked water and frames (default: Cinema beside the program)
  --raw=1      no denoiser             --water=0    leave the water out
  --validate=1 graphics API validation
)";

	using Options = std::map<std::string, std::string>;

	double Number(const Options& options, const std::string& name, double fallback)
	{
		const auto found = options.find(name);
		return found == options.end() ? fallback : std::atof(found->second.c_str());
	}

	std::string Text(const Options& options, const std::string& name, const std::string& fallback)
	{
		const auto found = options.find(name);
		return found == options.end() ? fallback : found->second;
	}

	Swim::Tooling::Image Picture(const std::vector<std::uint32_t>& pixels, std::uint32_t width, std::uint32_t height)
	{
		Swim::Tooling::Image image{ width, height, std::vector<std::uint8_t>(pixels.size() * 4) };
		std::memcpy(image.Rgba.data(), pixels.data(), image.Rgba.size());
		return image;
	}

	std::vector<std::byte> ReadFile(const std::filesystem::path& path)
	{
		std::ifstream file(path, std::ios::binary | std::ios::ate);

		if (!file)
		{
			throw std::runtime_error("Cannot read " + path.string());
		}

		std::vector<std::byte> bytes(static_cast<std::size_t>(file.tellg()));
		file.seekg(0);
		file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		return bytes;
	}

	// BT.709, limited range, chroma averaged over 2x2.
	std::vector<std::byte> ToNv12(const std::uint32_t* pixels, std::uint32_t width, std::uint32_t height)
	{
		std::vector<std::byte> out(std::size_t(width) * height * 3 / 2);
		const auto channel = [&](std::uint32_t x, std::uint32_t y, int c) { return float((pixels[std::size_t(y) * width + x] >> (8 * c)) & 255u) / 255.0f; };

		for (std::uint32_t y = 0; y < height; ++y)
		{
			for (std::uint32_t x = 0; x < width; ++x)
			{
				const float l = 0.2126f * channel(x, y, 0) + 0.7152f * channel(x, y, 1) + 0.0722f * channel(x, y, 2);
				out[std::size_t(y) * width + x] = static_cast<std::byte>(std::lround(16.0f + 219.0f * l));
			}
		}

		auto* chroma = out.data() + std::size_t(width) * height;

		for (std::uint32_t y = 0; y + 1 < height; y += 2)
		{
			for (std::uint32_t x = 0; x + 1 < width; x += 2)
			{
				float c[3];

				for (int k = 0; k < 3; ++k)
				{
					c[k] = (channel(x, y, k) + channel(x + 1, y, k) + channel(x, y + 1, k) + channel(x + 1, y + 1, k)) * 0.25f;
				}

				const float l = 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
				*chroma++ = static_cast<std::byte>(std::lround(128.0f + 224.0f * (c[2] - l) / 1.8556f));
				*chroma++ = static_cast<std::byte>(std::lround(128.0f + 224.0f * (c[0] - l) / 1.5748f));
			}
		}

		return out;
	}

	void WriteWav(const std::filesystem::path& path, const std::vector<float>& samples)
	{
		std::ofstream file(path, std::ios::binary);
		const auto word = [&](std::uint32_t value, int bytes) { file.write(reinterpret_cast<const char*>(&value), bytes); };
		const auto bytes = static_cast<std::uint32_t>(samples.size() * 2);
		file.write("RIFF", 4);
		word(36 + bytes, 4);
		file.write("WAVEfmt ", 8);
		word(16, 4);
		word(1, 2);
		word(2, 2);
		word(48000, 4);
		word(48000 * 4, 4);
		word(4, 2);
		word(16, 2);
		file.write("data", 4);
		word(bytes, 4);

		for (const float sample : samples)
		{
			const auto value = static_cast<std::int16_t>(std::lround(std::clamp(sample, -1.0f, 1.0f) * 32767.0f));
			file.write(reinterpret_cast<const char*>(&value), 2);
		}
	}

	int Run(int argc, char** argv)
	{
		if (argc < 2)
		{
			std::fputs(Usage, stdout);
			return 2;
		}

		const std::string command = argv[1];
		Options options;

		for (int i = 2; i < argc; ++i)
		{
			const std::string argument = argv[i];
			const auto equals = argument.find('=');

			if (!argument.starts_with("--"))
			{
				throw std::runtime_error("Unknown argument " + argument);
			}

			options[argument.substr(2, equals == std::string::npos ? equals : equals - 2)] = equals == std::string::npos ? "1" : argument.substr(equals + 1);
		}

		if (command == "boost-fire")
		{
			Cinema::BakeBoostFire(Text(options, "out", "."));
			return 0;
		}

		const auto here = std::filesystem::absolute(argv[0]).parent_path();
		const auto scene = Cinema::MakeSwimIntro();
		Cinema::StudioSettings settings;
		settings.Width = static_cast<std::uint32_t>(Number(options, "width", 1920)) & ~1u;
		settings.Height = static_cast<std::uint32_t>(Number(options, "height", 1080)) & ~1u;
		settings.Fps = Number(options, "fps", 60);
		settings.Samples = static_cast<std::uint32_t>(Number(options, "samples", 64));
		settings.Shutters = static_cast<std::uint32_t>(Number(options, "shutters", 4));
		settings.Cell = static_cast<float>(Number(options, "cell", 0.025));
		settings.Denoise = Number(options, "raw", 0) == 0;
		settings.Water = Number(options, "water", 1) != 0;
		settings.Cache = Text(options, "cache", (here / "Cinema").string());
		const std::string out = Text(options, "out", "");
		const auto frames = settings.Cache / std::format("frames_{}x{}", settings.Width, settings.Height);
		const int count = static_cast<int>(std::lround(scene->Duration() * settings.Fps));
		const auto framePath = [&](int index) { return frames / std::format("{:05}.nv12", index); };

		if (command == "sound")
		{
			WriteWav(out.empty() ? "sound.wav" : out, scene->Sound());
			return 0;
		}

		if (command == "encode")
		{
			Engine::VideoEncoderDesc desc;
			desc.Output = out.empty() ? "film.mp4" : out;
			desc.Width = settings.Width;
			desc.Height = settings.Height;
			desc.Fps = settings.Fps;
			desc.Audio = true;
			desc.Preset.Width = settings.Width;
			desc.Preset.Height = settings.Height;
			desc.Preset.Fps = settings.Fps;
			desc.Preset.BitrateKbps = static_cast<std::uint32_t>(Number(options, "bitrate", 14000));
			desc.Preset.MaxBitrateKbps = desc.Preset.BitrateKbps * 2;
			desc.Preset.AudioBitrateKbps = 192;
			std::string error;
			const auto encoder = Engine::CreateVideoEncoder(desc, error);

			if (!encoder || encoder->GetInputFormat() != Engine::VideoPixelFormat::Nv12)
			{
				throw std::runtime_error("No encoder: " + error);
			}

			std::printf("Encoder: %s\n", encoder->GetName().c_str());
			const auto sound = scene->Sound();
			std::size_t heard = 0;

			for (int i = 0; i < count; ++i)
			{
				const auto until = std::min(sound.size(), static_cast<std::size_t>((i + 1) * 48000.0 / settings.Fps) * 2);

				if (!encoder->WriteVideo(ReadFile(framePath(i)), static_cast<std::uint64_t>(i), error) ||
					!encoder->WriteAudio(std::span(sound).subspan(heard, until - heard), error))
				{
					throw std::runtime_error("Encoding failed: " + error);
				}

				heard = until;
			}

			if (!encoder->Finish(error))
			{
				throw std::runtime_error("Encoding failed: " + error);
			}

			return 0;
		}

		Cinema::Gpu gpu(SWIM_CINEMA_SHADER_DIR, Number(options, "validate", 0) != 0);
		Cinema::Studio studio(gpu, *scene, settings);

		if (command == "bake")
		{
			studio.Bake(Number(options, "until", scene->Duration()), Number(options, "force", 0) != 0);
			return 0;
		}

		if (command == "frame")
		{
			std::vector<double> times;
			std::stringstream list(Text(options, "at", "0"));

			for (std::string item; std::getline(list, item, ',');)
			{
				times.push_back(std::atof(item.c_str()));
			}

			std::vector<Swim::Tooling::Image> pictures;

			for (const double time : times)
			{
				const auto begin = std::chrono::steady_clock::now();
				pictures.push_back(Picture(studio.Shoot(time, static_cast<std::uint32_t>(std::lround(time * settings.Fps))), settings.Width, settings.Height));
				std::printf("%.2f s: shot in %.2f s\n", time, std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count());
			}

			const auto image = pictures.size() == 1 ? pictures[0] :
				Swim::Tooling::TileImages(pictures, settings.Width, settings.Height, static_cast<std::uint32_t>(Number(options, "columns", 2)));
			return Swim::Tooling::WritePng(out.empty() ? "frame.png" : out, image) ? 0 : 1;
		}

		if (command == "render")
		{
			std::filesystem::create_directories(frames);
			const int from = static_cast<int>(Number(options, "from", 0) * settings.Fps);
			const int to = std::min(count, static_cast<int>(std::ceil(Number(options, "to", scene->Duration()) * settings.Fps)));
			const auto begin = std::chrono::steady_clock::now();
			int shot = 0;

			for (int i = from; i < to; ++i)
			{
				if (Number(options, "force", 0) == 0 && std::filesystem::exists(framePath(i)))
				{
					continue;
				}

				const auto pixels = studio.Shoot(i / settings.Fps, static_cast<std::uint32_t>(i));
				const auto bytes = ToNv12(pixels.data(), settings.Width, settings.Height);
				const auto part = frames / "part";
				std::ofstream(part, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
				std::filesystem::rename(part, framePath(i));

				if (++shot % 10 == 0)
				{
					const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
					std::printf("Frame %d of %d, %.2f s each\n", i + 1, to, seconds / shot);
					std::fflush(stdout);
				}
			}

			return 0;
		}

		std::fputs(Usage, stdout);
		return 2;
	}

} // namespace

int main(int argc, char** argv)
{
	try
	{
		return Run(argc, argv);
	}
	catch (const std::exception& error)
	{
		std::fprintf(stderr, "SwimCinema: %s\n", error.what());
		return 1;
	}
}
