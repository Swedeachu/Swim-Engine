#include "Engine/Runtime/Procedural/SurfaceTextures.h"

#include "Engine/Jobs/HelperTasks.h"
#include "Engine/Systems/Project/ProjectFiles.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <functional>
#include <iterator>
#include <mutex>

namespace Engine::Procedural
{

	namespace
	{

		std::uint32_t Hash(std::uint32_t x)
		{
			x ^= x >> 16;
			x *= 0x7feb352du;
			x ^= x >> 15;
			x *= 0x846ca68bu;
			x ^= x >> 16;
			return x;
		}

		float Hash2(int x, int y, std::uint32_t seed)
		{
			return static_cast<float>(Hash(static_cast<std::uint32_t>(x) * 73856093u ^ static_cast<std::uint32_t>(y) * 19349663u ^ seed * 83492791u) &
					   0xffffffu) /
				16777215.0f;
		}

		// Value noise that tiles every `period` lattice cells.
		float Noise(float x, float y, int period, std::uint32_t seed)
		{
			const int x0 = static_cast<int>(std::floor(x));
			const int y0 = static_cast<int>(std::floor(y));
			const float fx = x - static_cast<float>(x0);
			const float fy = y - static_cast<float>(y0);
			const auto wrap = [period](int v)
			{
				return ((v % period) + period) % period;
			};
			const float a = Hash2(wrap(x0), wrap(y0), seed);
			const float b = Hash2(wrap(x0 + 1), wrap(y0), seed);
			const float c = Hash2(wrap(x0), wrap(y0 + 1), seed);
			const float d = Hash2(wrap(x0 + 1), wrap(y0 + 1), seed);
			const float sx = fx * fx * (3.0f - 2.0f * fx);
			const float sy = fy * fy * (3.0f - 2.0f * fy);
			return glm::mix(glm::mix(a, b, sx), glm::mix(c, d, sx), sy);
		}

		// Tiling fBm over a texture of `size` pixels, starting at `cells` lattice cells.
		float Fbm(int px, int py, int size, int cells, int octaves, std::uint32_t seed)
		{
			float value = 0.0f;
			float amplitude = 0.5f;
			float total = 0.0f;
			int period = cells;

			for (int o = 0; o < octaves; ++o)
			{
				const float scale = static_cast<float>(period) / static_cast<float>(size);
				value += amplitude * Noise(static_cast<float>(px) * scale, static_cast<float>(py) * scale, period, seed + static_cast<std::uint32_t>(o) * 131u);
				total += amplitude;
				amplitude *= 0.5f;
				period *= 2;
			}

			return value / total;
		}

		// Runs `row(y)` for every row on a few threads (the atlases are big; the content of a row
		// depends on nothing else).
		void EachRow(int rows, const std::function<void(int)>& row)
		{
			constexpr int Batch = 16;
			Swim::Jobs::ForEachTask((rows + Batch - 1) / Batch,
				[&](int batch)
				{
					for (int y = batch * Batch; y < std::min((batch + 1) * Batch, rows); ++y)
					{
						row(y);
					}
				});
		}

		glm::vec3 Clamp01(const glm::vec3& c)
		{
			return glm::clamp(c, glm::vec3(0.0f), glm::vec3(1.0f));
		}

		float SmoothBox(float x, float a, float b, float soft)
		{
			return glm::smoothstep(a - soft, a + soft, x) * (1.0f - glm::smoothstep(b - soft, b + soft, x));
		}

		// The detail images (LoadTextureDetail); empty ones are not loaded.
		struct DetailSet
		{
			std::shared_ptr<const ProjectFiles> Files;
			std::string Folder;
			TextureImage Asphalt;
			TextureImage Concrete;
			TextureImage Grime;
			TextureImage Grit;
			int Found = 0;
		};

		DetailSet& Details()
		{
			static DetailSet set;
			return set;
		}

		// A detail image's multiplier (rgb, 128 = x1) and mask (a) at (u, v) in tiles, averaged
		// over one output pixel's footprint (du, dv tiles) so a dense detail does not alias.
		glm::vec4 DetailAt(const TextureImage& d, float u, float v, float du, float dv)
		{
			if (d.Width == 0)
			{
				return glm::vec4(1.0f, 1.0f, 1.0f, 0.0f);
			}

			const int taps = du * static_cast<float>(d.Width) > 1.5f || dv * static_cast<float>(d.Height) > 1.5f ? 3 : 1;
			glm::vec4 sum(0.0f);

			for (int j = 0; j < taps; ++j)
			{
				for (int i = 0; i < taps; ++i)
				{
					const float su = u + du * ((static_cast<float>(i) + 0.5f) / static_cast<float>(taps) - 0.5f);
					const float sv = v + dv * ((static_cast<float>(j) + 0.5f) / static_cast<float>(taps) - 0.5f);
					const float x = su * static_cast<float>(d.Width) - 0.5f;
					const float y = sv * static_cast<float>(d.Height) - 0.5f;
					const int x0 = static_cast<int>(std::floor(x));
					const int y0 = static_cast<int>(std::floor(y));
					const float fx = x - static_cast<float>(x0);
					const float fy = y - static_cast<float>(y0);
					const auto at = [&d](int px, int py)
					{
						px = ((px % d.Width) + d.Width) % d.Width;
						py = ((py % d.Height) + d.Height) % d.Height;
						const auto* p = &d.Pixels[static_cast<std::size_t>((py * d.Width + px) * 4)];
						return glm::vec4(p[0], p[1], p[2], p[3]);
					};
					sum += glm::mix(glm::mix(at(x0, y0), at(x0 + 1, y0), fx), glm::mix(at(x0, y0 + 1), at(x0 + 1, y0 + 1), fx), fy);
				}
			}

			sum /= static_cast<float>(taps * taps);
			return glm::vec4(glm::vec3(sum) / 127.5f, sum.a / 255.0f);
		}

	} // namespace

	bool ReadTga(const std::filesystem::path& path, TextureImage& out)
	{
		std::ifstream file(path, std::ios::binary);

		if (!file)
		{
			return false;
		}

		const std::vector<char> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
		return ReadTga(std::as_bytes(std::span(bytes)), out);
	}

	bool ReadTga(std::span<const std::byte> file, TextureImage& out)
	{
		const std::span<const std::uint8_t> bytes(reinterpret_cast<const std::uint8_t*>(file.data()), file.size());

		if (bytes.size() < 18)
		{
			return false;
		}

		const int idLength = bytes[0];
		const int width = bytes[12] | (bytes[13] << 8);
		const int height = bytes[14] | (bytes[15] << 8);
		const int bits = bytes[16];
		const int descriptor = bytes[17];

		// Uncompressed true colour only, rows left to right.
		if (bytes[1] != 0 || bytes[2] != 2 || (bits != 24 && bits != 32) || width <= 0 || height <= 0 || width > 8192 || height > 8192 ||
			(descriptor & 0x10) != 0)
		{
			return false;
		}

		const std::size_t stride = static_cast<std::size_t>(bits / 8);
		const std::size_t offset = 18u + static_cast<std::size_t>(idLength);

		if (bytes.size() < offset + stride * static_cast<std::size_t>(width) * static_cast<std::size_t>(height))
		{
			return false;
		}

		const bool topDown = (descriptor & 0x20) != 0;
		out = TextureImage(width, height);

		for (int y = 0; y < height; ++y)
		{
			const int row = topDown ? y : height - 1 - y;
			const std::uint8_t* src = &bytes[offset + stride * static_cast<std::size_t>(row) * static_cast<std::size_t>(width)];
			std::uint8_t* dst = &out.Pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) * 4u];

			for (int x = 0; x < width; ++x, src += stride, dst += 4)
			{
				dst[0] = src[2];
				dst[1] = src[1];
				dst[2] = src[0];
				dst[3] = stride == 4 ? src[3] : 255;
			}
		}

		return true;
	}

	int LoadTextureDetail(const std::shared_ptr<const ProjectFiles>& project, std::string_view folder)
	{
		// Two builders may start at once; whoever is second waits for the images.
		static std::mutex lock;
		const std::lock_guard guard(lock);
		DetailSet& set = Details();

		if (set.Files == project && set.Folder == folder && project)
		{
			return set.Found;
		}

		set = DetailSet{};
		set.Files = project;
		set.Folder = folder;
		const std::pair<const char*, TextureImage*> files[] = { { "asphalt.tga", &set.Asphalt }, { "concrete.tga", &set.Concrete },
			{ "grime.tga", &set.Grime }, { "grit.tga", &set.Grit } };

		for (const auto& [name, image] : files)
		{
			const auto bytes = project ? project->Read(set.Folder + "/" + name) : std::nullopt;

			if (bytes && ReadTga(*bytes, *image))
			{
				++set.Found;
			}
			else
			{
				*image = TextureImage{};
			}
		}

		return set.Found;
	}

	void TextureImage::Set(int x, int y, const glm::vec3& c, float a)
	{
		auto* p = &Pixels[static_cast<std::size_t>((y * Width + x) * 4)];
		const glm::vec3 v = Clamp01(c);
		p[0] = static_cast<std::uint8_t>(v.r * 255.0f + 0.5f);
		p[1] = static_cast<std::uint8_t>(v.g * 255.0f + 0.5f);
		p[2] = static_cast<std::uint8_t>(v.b * 255.0f + 0.5f);
		p[3] = static_cast<std::uint8_t>(std::clamp(a, 0.0f, 1.0f) * 255.0f + 0.5f);
	}

	glm::vec3 TextureImage::Get(int x, int y) const
	{
		const auto* p = &Pixels[static_cast<std::size_t>((y * Width + x) * 4)];
		return glm::vec3(p[0], p[1], p[2]) / 255.0f;
	}

	TextureImage MakeRoadTexture(const std::vector<RoadLine>& lines, const glm::vec3& asphalt, float wear, std::uint32_t seed, float widthMetres,
		float lengthMetres)
	{
		const int w = 1024;
		const int h = 2048;
		TextureImage image(w, h);
		// The detail asphalt tile covers 6 m: it brings the aggregate, cracks, sealant and seams.
		const TextureImage& detail = Details().Asphalt;
		const bool detailed = detail.Width > 0;
		const float tileU = std::max(widthMetres, 1.0f) / 6.0f;
		const float tileV = std::max(lengthMetres, 1.0f) / 6.0f;

		EachRow(h,
			[&](int y)
		{
			const float v = static_cast<float>(y) / static_cast<float>(h);

			for (int x = 0; x < w; ++x)
			{
				const float u = static_cast<float>(x) / static_cast<float>(w);
				// Aggregate speckle, patches and the darker oil band down each lane centre.
				const float grain = Hash2(x, y, seed) - 0.5f;
				const float patches = Fbm(x, y, w, 4, 4, seed + 7u) - 0.5f;
				glm::vec3 c = asphalt * (1.0f + 0.22f * grain + 0.35f * patches);

				if (detailed)
				{
					// The wider-scale wear stays procedural, so neighbouring tracks still differ.
					const glm::vec4 d = DetailAt(detail, u * tileU, v * tileV, tileU / static_cast<float>(w), tileV / static_cast<float>(h));
					c = asphalt * glm::mix(glm::vec3(1.0f), glm::vec3(d), 0.36f) * (1.0f + 0.25f * patches);
				}

				const float cracks = Fbm(x, y, w, 16, 2, seed + 21u);

				if (!detailed && std::abs(cracks - 0.5f) < 0.006f * wear)
				{
					c *= 0.6f;
				}

				for (const auto& line : lines)
				{
					const float half = line.Width * 0.5f;
					float paint = 0.0f;

					if (line.Double)
					{
						const float gap = line.Width * 0.6f;
						paint = std::max(SmoothBox(u, line.Centre - gap - half * 0.6f, line.Centre - gap + half * 0.6f, 0.0015f),
							SmoothBox(u, line.Centre + gap - half * 0.6f, line.Centre + gap + half * 0.6f, 0.0015f));
					}
					else
					{
						paint = SmoothBox(u, line.Centre - half, line.Centre + half, 0.0015f);
					}

					if (line.Dashed)
					{
						// Two dashes per repeat, 40% painted.
						const float phase = std::fmod(v * 2.0f, 1.0f);
						paint *= SmoothBox(phase, 0.05f, 0.45f, 0.01f);
					}

					// Worn paint: noise eats into the line.
					const float scuff = Fbm(x, y, w, 32, 2, seed + 41u);
					paint *= glm::smoothstep(0.18f * wear, 0.45f * wear + 0.05f, scuff);
					c = glm::mix(c, line.Color * (0.92f + 0.12f * grain), paint);
				}

				image.Set(x, y, c);
			}
		});

		// --- Grime pass: everything a busy road collects. ---
		std::vector<float> centres;

		for (const auto& line : lines)
		{
			centres.push_back(line.Centre);
		}

		std::sort(centres.begin(), centres.end());

		EachRow(h,
			[&](int y)
		{
			for (int x = 0; x < w; ++x)
			{
				const float u = static_cast<float>(x) / static_cast<float>(w);
				glm::vec3 c = image.Get(x, y);
				float darken = 0.0f;
				float lighten = 0.0f;

				for (std::size_t k = 0; k + 1 < centres.size(); ++k)
				{
					const float lane = centres[k + 1] - centres[k];
					const float mid = (centres[k] + centres[k + 1]) * 0.5f;
					// Oil dripped down the middle of each lane; tyres polish two tracks either side.
					darken += 0.16f * SmoothBox(u, mid - lane * 0.12f, mid + lane * 0.12f, lane * 0.08f) * (0.6f + 0.4f * Fbm(x, y, w, 8, 3, seed + 51u));
					lighten += 0.06f * SmoothBox(std::abs(u - mid), lane * 0.2f, lane * 0.34f, lane * 0.05f);
				}

				// Dirt and grit in the gutters, outside the edge lines.
				if (!centres.empty())
				{
					const float gutter = std::max(glm::smoothstep(centres.front(), centres.front() - 0.03f, u), glm::smoothstep(centres.back(), centres.back() + 0.03f, u));
					c = glm::mix(c, glm::vec3(0.24f, 0.2f, 0.15f) * (0.7f + 0.6f * Hash2(x, y, seed + 52u)), gutter * 0.55f);
				}

				c *= 1.0f - darken;
				c += lighten * glm::vec3(1.0f, 0.97f, 0.9f);
				image.Set(x, y, c);
			}
		});

		// Skid marks: dark rubber arcs in pairs.
		for (int k = 0; k < 7; ++k)
		{
			const float u0 = 0.15f + 0.7f * Hash2(k, 1, seed + 60u);
			const float v0 = Hash2(k, 2, seed + 60u);
			const float bend = (Hash2(k, 3, seed + 60u) - 0.5f) * 0.12f;
			const float length = 0.08f + 0.2f * Hash2(k, 4, seed + 60u);
			const float strength = 0.25f + 0.35f * Hash2(k, 5, seed + 60u);

			for (int pair = 0; pair < 2; ++pair)
			{
				const float spread = 0.035f * static_cast<float>(pair);
				const int steps = static_cast<int>(length * static_cast<float>(h));

				for (int step = 0; step < steps; ++step)
				{
					const float t = static_cast<float>(step) / static_cast<float>(std::max(steps, 1));
					const float v = std::fmod(v0 + t * length, 1.0f);
					const float u = u0 + spread + bend * t * t;
					const int px = static_cast<int>(u * static_cast<float>(w));
					const int py = std::clamp(static_cast<int>(v * static_cast<float>(h)), 0, h - 1);
					const float fade = strength * std::sin(t * 3.14159f);

					for (int dx = -6; dx <= 6; ++dx)
					{
						const int qx = std::clamp(px + dx, 0, w - 1);
						image.Set(qx, py, image.Get(qx, py) * (1.0f - fade * (1.0f - std::abs(static_cast<float>(dx)) / 7.0f)));
					}
				}
			}
		}

		// Oil stains, and patched repairs of darker asphalt with tar seams.
		for (int k = 0; k < 10; ++k)
		{
			const glm::vec2 centre(0.1f + 0.8f * Hash2(k, 7, seed + 61u), Hash2(k, 8, seed + 61u));
			const float radius = 0.012f + 0.03f * Hash2(k, 9, seed + 61u);
			const bool patch = k % 3 == 0 && !detailed; // The detail tile has its own repairs.
			const int r = std::max(2, static_cast<int>(radius * static_cast<float>(w) * (patch ? 3.0f : 1.0f)));
			const int cx = static_cast<int>(centre.x * static_cast<float>(w));
			const int cy = static_cast<int>(centre.y * static_cast<float>(h));

			for (int dy = -r * 2; dy <= r * 2; ++dy)
			{
				for (int dx = -r; dx <= r; ++dx)
				{
					const int qx = cx + dx;
					const int qy = ((cy + dy) % h + h) % h;

					if (qx < 0 || qx >= w)
					{
						continue;
					}

					if (patch)
					{
						const bool seam = std::abs(dx) >= r - 1 || std::abs(dy) >= 2 * r - 1;
						const glm::vec3 c = image.Get(qx, qy);
						image.Set(qx, qy, seam ? glm::vec3(0.03f) : c * 0.78f);
					}
					else
					{
						const float d = glm::length(glm::vec2(static_cast<float>(dx), static_cast<float>(dy) * 0.5f)) / static_cast<float>(r);
						const float blob = glm::smoothstep(1.0f, 0.3f, d + 0.3f * (Hash2(qx / 3, qy / 3, seed + 62u) - 0.5f));
						image.Set(qx, qy, image.Get(qx, qy) * (1.0f - 0.45f * blob));
					}
				}
			}
		}

		return image;
	}

	TextureImage MakeRoadSurface(const TextureImage& road, float wetness, std::uint32_t seed)
	{
		const int w = road.Width / 2;
		const int h = road.Height / 2;
		TextureImage image(w, h);
		EachRow(h,
			[&](int y)
			{
				for (int x = 0; x < w; ++x)
				{
					const float n = Fbm(x, y, w, 4, 4, seed);
					const float lum = glm::dot(road.Get(x * 2, y * 2), glm::vec3(0.3f, 0.59f, 0.11f));
					// Dry tarmac mirrors nothing: tar and rubber have a dull sheen, dust none. Wet puddles, where the noise is low, shine.
					const float dry = 0.84f + 0.12f * (n - 0.5f) + 0.15f * std::clamp(lum - 0.42f, -0.2f, 0.3f);
					const float puddle = wetness * glm::smoothstep(0.55f, 0.35f, n);
					const float rough = glm::mix(dry, 0.07f, std::max(wetness * 0.6f, puddle));
					image.Set(x, y, glm::vec3(1.0f, rough, 0.0f));
				}
			});
		return image;
	}

	TextureImage MakeGroundTexture(GroundKind kind, const glm::vec3& tint, std::uint32_t seed)
	{
		const int s = 512;
		TextureImage image(s, s);

		for (int y = 0; y < s; ++y)
		{
			for (int x = 0; x < s; ++x)
			{
				const float large = Fbm(x, y, s, 4, 4, seed);
				const float fine = Hash2(x, y, seed + 3u);
				const float mid = Fbm(x, y, s, 16, 3, seed + 5u);
				glm::vec3 c(0.5f);

				switch (kind)
				{
				case GroundKind::Grass:
				{
					const glm::vec3 dark(0.2f, 0.2f, 0.11f);
					const glm::vec3 light(0.43f, 0.41f, 0.24f);
					c = glm::mix(dark, light, large * 0.7f + fine * 0.3f);
					// Blades: short vertical streaks.
					const float blade = 0.6f * Hash2(x / 2, y / 6, seed + 9u) + 0.4f * Hash2(x, y / 3, seed + 10u);
					c *= 0.85f + 0.3f * blade;
					// Clover and dirt specks.
					if (mid > 0.72f)
					{
						c = glm::mix(c, glm::vec3(0.3f, 0.24f, 0.14f), (mid - 0.72f) * 2.0f);
					}
					break;
				}
				case GroundKind::DryGrass:
					c = glm::mix(glm::vec3(0.42f, 0.36f, 0.16f), glm::vec3(0.62f, 0.55f, 0.28f), large * 0.6f + fine * 0.4f);
					c *= 0.85f + 0.3f * Hash2(x, y / 3, seed + 9u);
					break;
				case GroundKind::Sand:
					c = glm::mix(glm::vec3(0.78f, 0.66f, 0.45f), glm::vec3(0.92f, 0.82f, 0.6f), large * 0.6f + fine * 0.25f);
					// Ripples.
					c *= 0.94f + 0.08f * std::sin((static_cast<float>(y) + 24.0f * mid) * 0.196f);
					break;
				case GroundKind::Snow:
					c = glm::mix(glm::vec3(0.78f, 0.82f, 0.9f), glm::vec3(0.97f, 0.98f, 1.0f), large * 0.7f + fine * 0.15f);
					break;
				case GroundKind::Dirt:
					c = glm::mix(glm::vec3(0.25f, 0.18f, 0.11f), glm::vec3(0.45f, 0.34f, 0.22f), large * 0.6f + fine * 0.4f);
					if (fine > 0.93f)
					{
						c = glm::vec3(0.55f, 0.52f, 0.48f); // Pebbles.
					}
					break;
				case GroundKind::Rock:
				{
					const float strata = 0.5f + 0.5f * std::sin(static_cast<float>(y) * 0.0614f + mid * 9.0f);
					c = glm::mix(glm::vec3(0.35f, 0.34f, 0.33f), glm::vec3(0.6f, 0.58f, 0.55f), large * 0.5f + strata * 0.3f + fine * 0.2f);
					break;
				}
				case GroundKind::RedRock:
				{
					const float strata = 0.5f + 0.5f * std::sin(static_cast<float>(y) * 0.0491f + mid * 9.0f);
					c = glm::mix(glm::vec3(0.53f, 0.32f, 0.21f), glm::vec3(0.82f, 0.58f, 0.41f), strata * 0.6f + large * 0.3f + fine * 0.1f);
					break;
				}
				case GroundKind::Pavement:
				{
					// 1 m slabs (32 px) with joints.
					const int gx = x % 128;
					const int gy = y % 128;
					c = glm::mix(glm::vec3(0.42f, 0.405f, 0.375f), glm::vec3(0.58f, 0.56f, 0.515f), large * 0.5f + fine * 0.3f + Hash2(x / 128, y / 128, seed) * 0.2f);
					if (gx < 2 || gy < 2)
					{
						c *= 0.62f;
					}

					if (fine > 0.992f)
					{
						c *= 0.35f; // Gum and grit.
					}

					c *= 1.0f - 0.35f * glm::smoothstep(0.6f, 0.85f, mid); // Stains.
					break;
				}
				case GroundKind::Gravel:
					c = glm::mix(glm::vec3(0.35f, 0.33f, 0.3f), glm::vec3(0.62f, 0.58f, 0.52f), fine * 0.7f + large * 0.3f);
					break;
				}

				if (Details().Grit.Width > 0)
				{
					// Grit and clods: soft ground (snow, sand) takes little, hard ground all of it.
					const float amount = kind == GroundKind::Snow || kind == GroundKind::Sand ? 0.3f : (kind == GroundKind::Grass ? 0.6f : 1.0f);
					const float step = 1.0f / static_cast<float>(s);
					c *= glm::mix(glm::vec3(1.0f), glm::vec3(DetailAt(Details().Grit, static_cast<float>(x) * step, static_cast<float>(y) * step, step, step)), amount);
				}

				image.Set(x, y, c * tint);
			}
		}

		return image;
	}

	TextureImage MakePlankTexture(const glm::vec3& tint, std::uint32_t seed)
	{
		constexpr int s = 512;
		constexpr int Boards = 16;
		TextureImage image(s, s);

		for (int y = 0; y < s; ++y)
		{
			const int board = y * Boards / s;
			const int in = y % (s / Boards);
			const float age = Hash2(board, 3, seed);
			const int joint = static_cast<int>(Hash2(board, 9, seed) * static_cast<float>(s));

			for (int x = 0; x < s; ++x)
			{
				const float grain = Fbm(x / 4, y * 2, s, 32, 3, seed + 7u + static_cast<std::uint32_t>(board));
				glm::vec3 c = glm::mix(glm::vec3(0.36f, 0.25f, 0.16f), glm::vec3(0.62f, 0.5f, 0.37f), 0.25f + 0.45f * age + 0.35f * grain) * tint;
				c *= 0.92f + 0.12f * Hash2(x, y, seed + 2u);
				const int fromJoint = std::min((x - joint + s) % s, (joint - x + s) % s);
				const bool nail = fromJoint > 6 && fromJoint < 11 && (std::abs(in - 9) < 3 || std::abs(in - 23) < 3);
				c *= in < 2 || fromJoint < 2 ? 0.25f : nail ? 0.4f : in < 4 ? 0.8f : 1.0f;
				image.Set(x, y, glm::clamp(c, glm::vec3(0.0f), glm::vec3(1.0f)));
			}
		}

		return image;
	}

	TextureImage MakeConcreteTexture(const glm::vec3& tint, const glm::vec3& band, std::uint32_t seed, bool tags)
	{
		const int s = 512;
		TextureImage image(s, s);
		const TextureImage& detail = Details().Concrete;
		EachRow(s,
			[&](int y)
			{
				for (int x = 0; x < s; ++x)
				{
					const float large = Fbm(x, y, s, 4, 4, seed);
					const float fine = Hash2(x, y, seed + 1u);
					const float v = static_cast<float>(y) / static_cast<float>(s);
					glm::vec3 c = glm::vec3(0.6f, 0.58f, 0.54f) * (0.8f + 0.28f * large + 0.07f * fine);

					if (detail.Width > 0)
					{
						// Pits, pour lines, rain runs and cracks from the detail tile (one per texture).
						const float step = 1.0f / static_cast<float>(s);
						c *= glm::mix(glm::vec3(1.0f), glm::vec3(DetailAt(detail, static_cast<float>(x) * step, v, step, step)), 0.35f);
					}

					// Rain streaks running down from the top edge.
					const float streak = Fbm(x, y / 12, s, 48, 2, seed + 11u);
					c *= 1.0f - 0.34f * glm::smoothstep(0.5f, 0.78f, streak) * (1.0f - 0.7f * v);

					// Cast sections with a chamfered joint.
					const int joint = std::min(x % 256, 255 - x % 256);
					c *= joint < 3 ? 0.4f : (joint < 6 ? 1.12f : 1.0f);
					c *= tint;

					// Grime rising from the road, and long black tyre rubs.
					const float grime = glm::smoothstep(0.55f, 1.0f, v + 0.2f * (large - 0.5f));
					c = glm::mix(c, glm::vec3(0.19f, 0.17f, 0.145f), grime * 0.6f);
					const float rub = Fbm(x / 6, y, s, 32, 2, seed + 13u);
					c *= 1.0f - 0.6f * SmoothBox(v, 0.52f, 0.86f, 0.08f) * glm::smoothstep(0.58f, 0.72f, rub);

					// Scraped paint in the cars' colours, now and then.
					const float swipe = Fbm(x / 10, y * 2, s, 64, 2, seed + 17u);

					if (tags && swipe > 0.76f && v > 0.35f && v < 0.8f)
					{
						c = glm::mix(c, band * 0.7f, 0.35f);
					}

					image.Set(x, y, c);
				}
			});
		return image;
	}

	TunnelImages MakeTunnelTextures(TunnelStyle style, const glm::vec3& accent, const glm::vec3& rock, std::uint32_t seed)
	{
		constexpr int S = 1024;
		constexpr float WallLength = 9.6f; // Metres up the wall and round the arch.
		constexpr float CeilingLength = 5.0f;
		TunnelImages out{ TextureImage(S, S), TextureImage(S, S), 0.6f };
		out.Roughness = style == TunnelStyle::Tiled || style == TunnelStyle::Subway || style == TunnelStyle::Aquarium ? 0.3f : style == TunnelStyle::Ice ? 0.22f : 0.75f;

		EachRow(S,
			[&](int y)
			{
				const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(S);
				const bool wall = v > TunnelHaunch;
				const float up = wall ? (1.0f - v) / (1.0f - TunnelHaunch) * WallLength : WallLength + (TunnelHaunch - v) / TunnelHaunch * CeilingLength;

				for (int x = 0; x < S; ++x)
				{
					const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(S);
					const float along = u * 8.0f;
					const float large = Fbm(x, y, S, 4, 4, seed);
					const float mid = Fbm(x, y, S, 16, 4, seed + 1u);
					const float fine = Hash2(x, y, seed + 2u);
					glm::vec3 c(0.5f);
					glm::vec3 glow(0.0f); // Light falling on it (times the colour), or its own.
					bool own = false;
					// Distance to a joint of a grid of `w` x `h` metres.
					const auto joint = [&](float w, float h, float shift = 0.0f)
					{
						const float a = std::abs(glm::fract((along + shift) / w) - 0.5f) * w;
						const float b = std::abs(glm::fract(up / h) - 0.5f) * h;
						return std::min(w * 0.5f - a, h * 0.5f - b);
					};
					const auto pool = [&](float at, float height, float wide, float tall)
					{
						const float a = std::abs(glm::fract(u - at + 0.5f) - 0.5f) * 8.0f / wide;
						const float b = (up - height) / tall;
						return std::exp(-a * a - b * b);
					};

					switch (style)
					{
					case TunnelStyle::Tiled:
					case TunnelStyle::Subway:
					{
						const bool subway = style == TunnelStyle::Subway;
						const float w = subway ? 0.5f : 1.0f;
						const float h = subway ? 0.25f : 0.5f;

						if (up < 4.6f)
						{
							const float row = std::floor(up / h);
							const float shift = subway && static_cast<int>(row) % 2 ? w * 0.5f : 0.0f;
							const float tone = Hash2(static_cast<int>(std::floor(glm::fract(u + shift / 8.0f) * 8.0f / w)), static_cast<int>(row), seed + 5u);
							c = (subway ? glm::vec3(0.36f, 0.62f, 0.56f) : glm::vec3(0.86f, 0.83f, 0.75f)) * (0.88f + 0.16f * tone);

							if (up > 1.0f && up < 1.5f)
							{
								c = accent * (0.82f + 0.2f * tone);
							}
							else if (up < 0.5f || (up > 4.0f && !subway))
							{
								c = subway ? glm::vec3(0.12f, 0.26f, 0.25f) : glm::mix(accent, glm::vec3(0.16f), 0.7f);
							}

							c *= joint(w, h, shift) < 0.022f ? 0.5f : 1.0f;
						}
						else
						{
							c = glm::vec3(0.4f, 0.39f, 0.37f) * (0.75f + 0.4f * large);
							c *= joint(4.0f, 2.4f) < 0.03f ? 0.45f : 1.0f;
							c *= 1.0f - 0.35f * glm::smoothstep(0.55f, 0.8f, mid); // Soot.
						}

						glow = (subway ? glm::vec3(0.55f, 1.0f, 0.95f) : glm::vec3(1.0f, 0.86f, 0.64f)) * (0.95f * pool(0.0f, 6.4f, 3.6f, 2.8f) + 0.22f);
						break;
					}
					case TunnelStyle::Rock:
					case TunnelStyle::Ice:
					{
						const float ridge = 1.0f - std::abs(Fbm(x, y, S, 6, 5, seed + 7u) * 2.0f - 1.0f);
						const float crack = 1.0f - glm::smoothstep(0.0f, 0.06f, std::abs(Fbm(x, y, S, 8, 4, seed + 9u) - 0.5f));
						const float shape = 0.45f * large + 0.35f * ridge + 0.2f * mid;

						if (style == TunnelStyle::Rock)
						{
							const float strata = 0.5f + 0.5f * std::sin(up * 5.5f + large * 7.0f);
							c = rock * (0.35f + 0.95f * shape) * (0.82f + 0.28f * strata) * (0.92f + 0.12f * fine);
							c *= 1.0f - 0.28f * crack;
							glow = glm::vec3(1.0f, 0.6f, 0.28f) * (1.3f * pool(0.5f, 4.2f, 2.1f, 2.0f) + 0.1f);
						}
						else
						{
							c = glm::mix(glm::vec3(0.2f, 0.42f, 0.6f), glm::vec3(0.82f, 0.93f, 1.0f), glm::smoothstep(0.3f, 0.72f, shape));
							c = glm::mix(c, glm::vec3(0.93f, 0.97f, 1.0f), 0.6f * crack);
							glow = glm::vec3(0.35f, 0.78f, 1.0f) * (0.9f * pool(0.5f, 3.4f, 5.0f, 2.4f) + 0.25f * ridge + 0.08f);
						}
						break;
					}
					case TunnelStyle::Brick:
					{
						const float row = std::floor(up / 0.24f);
						const float shift = static_cast<int>(row) % 2 ? 0.25f : 0.0f;
						const float tone = Hash2(static_cast<int>(std::floor(glm::fract(u + shift / 8.0f) * 16.0f)), static_cast<int>(row), seed + 5u);
						c = glm::mix(glm::vec3(0.5f, 0.27f, 0.16f), glm::vec3(0.74f, 0.48f, 0.28f), tone) * (0.8f + 0.35f * large);
						c = joint(0.5f, 0.24f, shift) < 0.018f ? glm::vec3(0.52f, 0.46f, 0.37f) : c;

						if (up < 1.1f)
						{
							c = glm::vec3(0.56f, 0.5f, 0.4f) * (0.75f + 0.4f * mid) * (joint(1.6f, 0.55f, static_cast<int>(up / 0.55f) % 2 ? 0.8f : 0.0f) < 0.025f ? 0.5f : 1.0f);
						}

						glow = glm::vec3(1.0f, 0.68f, 0.36f) * (1.25f * pool(0.5f, 3.6f, 1.9f, 1.9f) + 0.12f);
						break;
					}
					case TunnelStyle::Steel:
					{
						const float rib = 0.5f + 0.5f * std::sin(along * 3.14159f * 6.0f);
						c = glm::vec3(0.4f, 0.42f, 0.43f) * (0.62f + 0.5f * rib);
						const float rust = glm::smoothstep(0.42f, 0.68f, large * 0.6f + mid * 0.4f + 0.12f * (1.0f - rib));
						c = glm::mix(c, glm::vec3(0.46f, 0.21f, 0.08f) * (0.7f + 0.6f * mid), rust);
						c *= joint(2.0f, 2.2f) < 0.04f ? 0.4f : 1.0f;

						if (up < 1.2f && up > 0.25f)
						{
							c = glm::fract((along + up) / 1.0f) < 0.5f ? glm::vec3(0.86f, 0.62f, 0.05f) : glm::vec3(0.07f);
							c = glm::mix(c, glm::vec3(0.3f, 0.17f, 0.08f), rust * 0.6f);
						}

						glow = glm::vec3(1.0f, 0.55f, 0.24f) * (1.0f * pool(0.0f, 7.4f, 2.6f, 3.4f) + 0.16f);
						break;
					}
					case TunnelStyle::Aquarium:
					{
						if (up > 0.95f)
						{
							// The sea behind the glass: light from above, weed below, and what swims in it.
							own = true;
							const float deep = glm::smoothstep(0.0f, 13.0f, up);
							const float light = std::pow(1.0f - std::abs(Fbm(x, y, S, 8, 3, seed + 3u) * 2.0f - 1.0f), 5.0f);
							glow = glm::mix(glm::vec3(0.0f, 0.1f, 0.2f), glm::vec3(0.05f, 0.5f, 0.68f), deep) + glm::vec3(0.1f, 0.42f, 0.46f) * light * (0.25f + 0.9f * deep);
							const float weed = 1.0f + 1.4f * Fbm(x, 0, S, 24, 2, seed + 4u) + 0.25f * std::sin(along * 14.0f);
							glow = up < weed ? glm::vec3(0.02f, 0.17f, 0.11f) : glow;

							for (int k = 0; k < 15; ++k)
							{
								const float big = k == 0 ? 1.9f : 0.32f + 0.3f * Hash2(k, 3, seed);
								const float way = Hash2(k, 4, seed) > 0.5f ? 1.0f : -1.0f;
								glm::vec2 d((glm::fract(u - Hash2(k, 1, seed) + 0.5f) - 0.5f) * 8.0f * way, up - (k == 0 ? 4.6f : 2.2f + 8.0f * Hash2(k, 2, seed)));
								d /= big;
								const bool body = d.x * d.x + d.y * d.y * (k == 0 ? 11.0f : 5.0f) < 1.0f;
								const bool tail = d.x < -0.75f && d.x > -1.4f && std::abs(d.y) < (-0.75f - d.x) * 0.9f + 0.05f && std::abs(d.y) > (-1.05f - d.x) * 0.8f;
								const bool fin = k == 0 && d.y > 0.15f && d.y < 0.62f && d.x < 0.25f - (d.y - 0.15f) * 0.7f && d.x > -0.2f - (d.y - 0.15f) * 0.6f;

								if (body || tail || fin)
								{
									static constexpr glm::vec3 Fish[] = { { 0.9f, 0.45f, 0.06f }, { 0.85f, 0.78f, 0.14f }, { 0.75f, 0.2f, 0.4f }, { 0.55f, 0.75f, 0.85f } };
									glow = k == 0 ? glm::vec3(0.03f, 0.09f, 0.14f) + (d.y < -0.08f ? glm::vec3(0.12f, 0.2f, 0.24f) : glm::vec3(0.0f)) : Fish[k % 4] * (std::fmod(std::abs(d.x) * 4.0f, 1.0f) < 0.4f ? 0.9f : 0.5f);
								}
							}

							c = glow * 0.4f + 0.02f;
						}
						else
						{
							c = glm::vec3(0.85f, 0.87f, 0.88f) * (joint(1.0f, 0.95f) < 0.02f ? 0.5f : 1.0f);
							glow = glm::vec3(0.2f, 0.7f, 0.9f) * 0.6f;
						}
						break;
					}
					case TunnelStyle::Arcade:
					{
						const bool screen = up > 1.15f && up < 4.4f;
						const float bar = joint(0.8f, 0.65f);
						own = screen && bar > 0.035f;
						c = up < 1.15f ? glm::vec3(0.24f, 0.08f, 0.05f) : glm::vec3(0.42f, 0.07f, 0.04f);
						c *= (0.75f + 0.4f * Fbm(x, y / 8, S, 24, 3, seed + 4u)) * (joint(up < 1.15f ? 0.4f : 1.6f, 8.0f) < 0.02f ? 0.45f : 1.0f);
						glow = glm::vec3(1.0f, 0.55f, 0.26f) * (0.55f * pool(0.0f, 6.0f, 4.0f, 3.0f) + 0.25f);

						if (own)
						{
							c = glm::vec3(0.88f, 0.76f, 0.55f) * (0.86f + 0.2f * mid);
							glow = glm::vec3(1.0f, 0.62f, 0.27f) * (0.35f + 0.4f * std::exp(-std::pow((up - 2.6f) / 1.3f, 2.0f))) * (0.8f + 0.3f * mid);
							// A branch in ink here and there.
							glow *= Fbm(x, y, S, 5, 4, seed + 8u) > 0.62f ? 0.35f : 1.0f;
						}
						break;
					}
					}

					// Exhaust and road dirt, thickest at the foot; tyre rubs where cars have leant on it.
					if (up < 3.4f && !(own && up > 1.0f))
					{
						const float dirt = std::pow(1.0f - up / 3.4f, 2.0f) * (0.35f + 0.8f * large);
						c = glm::mix(c, glm::vec3(0.09f, 0.08f, 0.07f), std::clamp(dirt, 0.0f, 0.7f));
						const float rub = Fbm(x / 8, y, S, 64, 2, seed + 13u);
						c *= 1.0f - 0.5f * SmoothBox(up, 0.35f, 1.0f, 0.15f) * glm::smoothstep(0.6f, 0.72f, rub);
					}

					out.Color.Set(x, y, glm::clamp(c, 0.0f, 1.0f));
					// The colours are sRGB and light is not, near enough.
					out.Glow.Set(x, y, glm::clamp(own ? glow : c * glm::sqrt(glm::clamp(glow, 0.0f, 1.5f)), 0.0f, 1.0f));
				}
			});
		return out;
	}

	namespace
	{

		struct FacadeTexel
		{
			glm::vec3 Color{ 0.5f };
			float Height = 0.5f; // Metres-ish relief, only its slope matters.
			float Rough = 0.8f;
			float Metal = 0.0f;
			glm::vec2 Tilt{ 0.0f }; // Glass panes never hang perfectly true: their reflections break.
			glm::vec3 Glow{ 0.0f };
		};

		float Bar(float x, float centre, float half, float soft)
		{
			return 1.0f - glm::smoothstep(half - soft, half + soft, std::abs(x - centre));
		}

		constexpr int FacadeCells = 8; // Windows across and floors up one module.

		// One texel of a module: u, v in 0..1 (v down). A cell is 3 m wide and a floor 3.5 m high.
		FacadeTexel ShadeFacade(int style, float u, float v, int px, int py, int size, const glm::vec3& stucco, float lit, std::uint32_t seed)
		{
			FacadeTexel t;
			const float cu = u * FacadeCells;
			const float cv = v * FacadeCells;
			const int col = std::min(static_cast<int>(cu), FacadeCells - 1);
			const int floor = std::min(static_cast<int>(cv), FacadeCells - 1);
			const float x = (cu - static_cast<float>(col)) * 3.0f;	 // Metres across the cell.
			const float y = (cv - static_cast<float>(floor)) * 3.5f; // Metres down from the floor line.
			const std::uint32_t s = seed + static_cast<std::uint32_t>(style) * 977u;
			const float fine = Hash2(px, py, s);
			const float large = Fbm(px, py, size, 4, 4, s + 3u);
			const float mid = Fbm(px, py, size, 24, 3, s + 5u);
			const float cell = Hash2(col, floor, s + 99u);
			const float cell2 = Hash2(col, floor, s + 117u);
			const float soft = 0.012f;
			bool glass = false;
			float pane = 0.0f; // Which pane of the window.
			float below = 0.0f; // Under a sill: where the rain runs.

			const auto glaze = [&](float index)
			{
				glass = true;
				pane = index;
			};

			switch (style)
			{
			case 0: // Curtain wall: dark glass between steel mullions, a spandrel at each floor.
			{
				const float mullion = std::max(Bar(x, 0.0f, 0.045f, soft), std::max(Bar(x, 3.0f, 0.045f, soft), Bar(x, 1.5f, 0.03f, soft)));
				const float rail = std::max(Bar(y, 0.0f, 0.05f, soft), std::max(Bar(y, 3.5f, 0.05f, soft), Bar(y, 2.65f, 0.035f, soft)));
				const float frame = std::max(mullion, rail);
				t.Color = glm::vec3(0.3f, 0.31f, 0.32f);
				t.Rough = 0.38f;
				t.Metal = 0.8f;
				t.Height = 0.5f + 0.05f * frame;

				if (frame < 0.5f)
				{
					if (y > 2.65f)
					{
						t.Color = glm::vec3(0.055f, 0.065f, 0.075f); // Back-painted spandrel.
						t.Rough = 0.16f;
						t.Metal = 0.0f;
					}
					else
					{
						glaze(x > 1.5f ? 1.0f : 0.0f);
					}
				}

				break;
			}
			case 1: // Brick, sash windows with stone lintels and sills.
			{
				const float brickH = 0.0875f;
				const float brickW = 0.25f;
				const float yy = v * FacadeCells * 3.5f;
				const float xx = u * FacadeCells * 3.0f;
				const int row = static_cast<int>(yy / brickH);
				const float bx = xx + (row % 2 ? brickW * 0.5f : 0.0f);
				const float ex = std::min(std::fmod(bx, brickW), brickW - std::fmod(bx, brickW));
				const float ey = std::min(std::fmod(yy, brickH), brickH - std::fmod(yy, brickH));
				const float joint = 1.0f - glm::smoothstep(0.004f, 0.011f, std::min(ex, ey));
				const float tone = Hash2(static_cast<int>(bx / brickW), row, s);
				t.Color = glm::mix(glm::vec3(0.27f, 0.115f, 0.075f), glm::vec3(0.44f, 0.215f, 0.14f), tone * 0.75f + 0.25f * mid);
				t.Color = glm::mix(t.Color, glm::vec3(0.12f, 0.08f, 0.07f), tone > 0.9f ? 0.6f : 0.0f);
				t.Color = glm::mix(t.Color, glm::vec3(0.4f, 0.37f, 0.33f), joint * 0.8f);
				t.Height = 0.5f - 0.012f * joint + 0.004f * fine;
				t.Rough = 0.86f;
				const bool opening = x > 0.8f && x < 2.2f && y > 0.75f && y < 2.75f;
				const bool lintel = x > 0.65f && x < 2.35f && y > 0.48f && y <= 0.75f;
				const bool sill = x > 0.65f && x < 2.35f && y >= 2.75f && y < 2.9f;

				if (lintel || sill)
				{
					t.Color = glm::vec3(0.5f, 0.47f, 0.41f) * (0.85f + 0.2f * mid);
					t.Height = 0.5f + (sill ? 0.07f : 0.03f);
				}

				if (opening)
				{
					const float bar = std::max({ Bar(x, 0.8f, 0.07f, soft), Bar(x, 2.2f, 0.07f, soft), Bar(y, 0.75f, 0.07f, soft), Bar(y, 2.75f, 0.07f, soft), Bar(y, 1.75f, 0.035f, soft),
						Bar(x, 1.5f, 0.018f, 0.008f) });
					t.Color = glm::vec3(0.55f, 0.53f, 0.48f);
					t.Rough = 0.55f;
					t.Height = 0.42f + 0.03f * bar;

					if (bar < 0.5f)
					{
						glaze(y > 1.75f ? 1.0f : 0.0f);
					}
				}

				below = Bar(x, 1.5f, 0.8f, 0.1f) * glm::smoothstep(2.9f, 3.0f, y);
				break;
			}
			case 2: // Plaster with louvred shutters.
			{
				t.Color = stucco * (0.72f + 0.2f * large + 0.1f * mid);
				t.Height = 0.5f + 0.006f * mid;
				t.Rough = 0.9f;
				// Plaster fallen away to brick in places.
				const float bare = glm::smoothstep(0.7f, 0.73f, Fbm(px, py, size, 10, 4, s + 31u));
				t.Color = glm::mix(t.Color, glm::vec3(0.38f, 0.24f, 0.17f) * (0.7f + 0.5f * fine), bare * 0.8f);
				t.Height -= bare * 0.012f;
				const bool opening = x > 1.0f && x < 2.0f && y > 0.7f && y < 2.6f;
				const bool shutter = ((x > 0.45f && x <= 1.0f) || (x >= 2.0f && x < 2.55f)) && y > 0.7f && y < 2.6f;
				const bool surround = x > 0.88f && x < 2.12f && y > 0.55f && y < 2.75f;

				if (surround && !shutter)
				{
					t.Color = glm::vec3(0.62f, 0.57f, 0.48f) * (0.85f + 0.2f * mid);
					t.Height = 0.53f;
				}

				if (shutter)
				{
					const float slat = std::fmod(y, 0.075f) / 0.075f;
					const glm::vec3 paint = cell2 > 0.5f ? glm::vec3(0.12f, 0.23f, 0.17f) : glm::vec3(0.19f, 0.22f, 0.24f);
					t.Color = paint * (0.65f + 0.5f * slat) * (0.85f + 0.3f * mid);
					t.Height = 0.545f + 0.012f * slat;
					t.Rough = 0.62f;
				}
				else if (opening)
				{
					const float bar = std::max({ Bar(x, 1.0f, 0.05f, soft), Bar(x, 2.0f, 0.05f, soft), Bar(x, 1.5f, 0.035f, soft), Bar(y, 1.3f, 0.025f, soft), Bar(y, 0.7f, 0.05f, soft) });
					t.Color = glm::vec3(0.42f, 0.38f, 0.32f);
					t.Height = 0.42f + 0.03f * bar;

					if (bar < 0.5f)
					{
						glaze(x > 1.5f ? 1.0f : 0.0f);
					}
				}

				below = Bar(x, 1.5f, 0.65f, 0.12f) * glm::smoothstep(2.75f, 2.85f, y);
				break;
			}
			case 3: // Eastern timber: lacquered posts, paper lattice, a tiled eave line.
			{
				t.Color = glm::vec3(0.11f, 0.062f, 0.04f) * (0.7f + 0.6f * Fbm(px, py * 4, size, 24, 2, s + 13u));
				t.Rough = 0.6f;
				const bool post = x < 0.16f || x > 2.84f;
				const bool beam = y < 0.3f;
				const bool screen = x > 0.35f && x < 2.65f && y > 0.75f && y < 2.85f;

				if (post || beam)
				{
					t.Color = glm::vec3(0.36f, 0.045f, 0.03f) * (0.8f + 0.3f * mid);
					t.Height = 0.56f;
					t.Rough = 0.35f;
				}
				else if (screen)
				{
					const float gx = std::fmod(x - 0.35f, 0.23f);
					const float gy = std::fmod(y - 0.75f, 0.3f);
					const bool bar = gx < 0.028f || gy < 0.028f || std::abs(x - 1.5f) < 0.04f;
					t.Color = bar ? glm::vec3(0.13f, 0.07f, 0.045f) : glm::vec3(0.62f, 0.55f, 0.43f) * (0.85f + 0.2f * mid);
					t.Height = bar ? 0.52f : 0.47f;
					t.Rough = bar ? 0.5f : 0.75f;

					if (!bar && cell < lit * 1.3f)
					{
						t.Glow = glm::vec3(1.0f, 0.58f, 0.24f) * (0.6f + 0.4f * cell2) * (0.75f + 0.25f * mid);
					}
				}

				break;
			}
			case 4: // Raw concrete office: deep ribbon windows between board-marked bands.
			{
				const float board = std::fmod(y, 0.2f);
				t.Color = glm::vec3(0.4f, 0.385f, 0.355f) * (0.72f + 0.3f * large + 0.12f * mid);
				t.Height = 0.5f + (board < 0.012f ? -0.01f : 0.0f) + 0.004f * fine;
				t.Rough = 0.88f;
				const float fin = std::max(Bar(x, 0.0f, 0.14f, soft), Bar(x, 3.0f, 0.14f, soft));

				if (y > 0.9f && y < 2.7f)
				{
					if (fin > 0.5f)
					{
						t.Height = 0.62f;
					}
					else
					{
						const float bar = std::max({ Bar(x, 1.0f, 0.03f, soft), Bar(x, 2.0f, 0.03f, soft), Bar(y, 0.9f, 0.06f, soft), Bar(y, 2.7f, 0.06f, soft) });
						t.Color = glm::vec3(0.16f, 0.15f, 0.14f);
						t.Metal = 0.6f;
						t.Rough = 0.45f;
						t.Height = 0.36f + 0.03f * bar;

						if (bar < 0.5f)
						{
							glaze(std::floor(x));
						}
					}
				}

				below = glm::smoothstep(2.7f, 2.8f, y) * 0.8f;
				break;
			}
			case 5: // Dressed stone: tall piers, bronze spandrels between.
			{
				const float block = std::min(std::fmod(y, 0.7f), 0.7f - std::fmod(y, 0.7f));
				t.Color = glm::vec3(0.52f, 0.47f, 0.385f) * (0.74f + 0.24f * large + 0.12f * mid);
				t.Height = 0.62f - (block < 0.012f ? 0.012f : 0.0f);
				t.Rough = 0.8f;

				if (x > 0.62f && x < 2.38f)
				{
					if (y > 2.45f)
					{
						// Fluted bronze panel.
						const float flute = 0.5f + 0.5f * std::sin(x * 36.0f);
						t.Color = glm::vec3(0.2f, 0.14f, 0.08f) * (0.6f + 0.6f * flute) * (0.8f + 0.3f * mid);
						t.Metal = 0.75f;
						t.Rough = 0.46f;
						t.Height = 0.47f + 0.02f * flute;
					}
					else
					{
						const float bar = std::max({ Bar(x, 0.62f, 0.07f, soft), Bar(x, 2.38f, 0.07f, soft), Bar(x, 1.5f, 0.04f, soft), Bar(y, 0.0f, 0.06f, soft), Bar(y, 0.75f, 0.025f, soft),
							Bar(y, 2.45f, 0.05f, soft) });
						t.Color = glm::vec3(0.13f, 0.1f, 0.07f);
						t.Metal = 0.7f;
						t.Rough = 0.4f;
						t.Height = 0.42f + 0.03f * bar;

						if (bar < 0.5f)
						{
							glaze(x > 1.5f ? 1.0f : 0.0f);
						}
					}
				}

				break;
			}
			case 6: // Apartments: rendered panels, picture windows and railed balconies.
			{
				const bool alt = (col / 2) % 2 == 0;
				t.Color = (alt ? glm::vec3(0.56f, 0.53f, 0.47f) : glm::vec3(0.36f, 0.31f, 0.26f)) * (0.76f + 0.2f * large + 0.1f * mid);
				t.Height = 0.5f;
				t.Rough = 0.85f;

				if (Bar(y, 0.0f, 0.02f, soft) > 0.5f || Bar(x, 0.0f, 0.012f, soft) > 0.5f)
				{
					t.Height = 0.48f;
					t.Color *= 0.55f;
				}

				if (x > 0.4f && x < 2.6f && y > 0.6f && y < 3.1f)
				{
					const float bar = std::max({ Bar(x, 0.4f, 0.05f, soft), Bar(x, 2.6f, 0.05f, soft), Bar(x, 1.5f, 0.035f, soft), Bar(y, 0.6f, 0.05f, soft) });
					t.Color = glm::vec3(0.1f, 0.1f, 0.105f);
					t.Rough = 0.4f;
					t.Height = 0.42f + 0.03f * bar;

					if (bar < 0.5f)
					{
						glaze(x > 1.5f ? 1.0f : 0.0f);
					}
				}

				if (y > 2.1f && x > 0.25f && x < 2.75f)
				{
					// The balcony: rail, bars, slab.
					if (y > 3.12f || y < 2.18f || std::fmod(x, 0.13f) < 0.022f)
					{
						glass = false;
						t.Color = y > 3.12f ? glm::vec3(0.42f, 0.4f, 0.37f) : glm::vec3(0.06f, 0.06f, 0.065f);
						t.Rough = y > 3.12f ? 0.85f : 0.4f;
						t.Metal = 0.0f;
						t.Height = 0.66f;
					}
				}

				below = glm::smoothstep(3.3f, 3.4f, y);
				break;
			}
			default: // Street level: eight rows of shop fronts, two cells a shop.
			{
				const int shop = col / 2;
				const float sx = static_cast<float>(col % 2) * 3.0f + x; // 0..6 across the shop.
				const float pick = Hash2(shop, floor, s + 7u);
				const glm::vec3 brands[] = { { 0.5f, 0.055f, 0.04f }, { 0.05f, 0.16f, 0.3f }, { 0.52f, 0.36f, 0.06f }, { 0.055f, 0.23f, 0.14f }, { 0.1f, 0.1f, 0.11f }, { 0.48f, 0.45f, 0.4f },
					{ 0.42f, 0.17f, 0.05f }, { 0.22f, 0.07f, 0.2f } };
				const glm::vec3 brand = brands[static_cast<int>(pick * 7.99f)];
				t.Color = glm::vec3(0.33f, 0.31f, 0.28f) * (0.75f + 0.3f * large);
				t.Rough = 0.8f;
				t.Height = 0.56f;

				if (sx > 0.28f && sx < 5.72f)
				{
					if (y < 0.85f)
					{
						// The fascia: painted board with raised lettering.
						t.Color = brand * (0.85f + 0.2f * mid);
						t.Rough = 0.42f;
						t.Height = 0.6f;
						const float lx = (sx - 1.1f) / 3.8f;

						if (lx > 0.0f && lx < 1.0f && y > 0.25f && y < 0.62f)
						{
							// Letters: blocky strokes that read as a name at speed.
							const int letters = 5 + static_cast<int>(pick * 5.0f);
							const float at = lx * static_cast<float>(letters);
							const int letter = static_cast<int>(at);
							const float gx = at - static_cast<float>(letter);
							const float gy = (y - 0.25f) / 0.37f;
							const std::uint32_t code = Hash(static_cast<std::uint32_t>(letter) * 131u + static_cast<std::uint32_t>(shop * 17 + floor * 7) + s);
							bool ink = gx > 0.14f && gx < 0.34f;
							ink = ink || ((code & 1u) && gx > 0.62f && gx < 0.82f);
							ink = ink || (gx > 0.14f && gx < 0.82f && (((code & 2u) && gy < 0.22f) || ((code & 4u) && gy > 0.78f) || ((code & 8u) && std::abs(gy - 0.5f) < 0.11f)));

							if (ink && gx < 0.84f)
							{
								const bool pale = glm::dot(brand, glm::vec3(0.34f)) < 0.3f;
								t.Color = pale ? glm::vec3(0.72f, 0.69f, 0.6f) : glm::vec3(0.06f);
								t.Height = 0.62f;

								if (lit > 0.01f && pick > 0.3f)
								{
									t.Glow = glm::vec3(1.0f, 0.86f, 0.62f) * 0.9f;
								}
							}
						}
					}
					else if (y < 1.25f && pick > 0.35f)
					{
						// A striped canvas awning.
						const bool stripe = std::fmod(sx, 0.5f) < 0.25f;
						t.Color = (stripe ? brand * 1.05f : glm::vec3(0.55f, 0.52f, 0.45f)) * (0.72f + 0.35f * (1.25f - y) / 0.4f);
						t.Rough = 0.92f;
						t.Height = 0.72f - 0.1f * (1.25f - y);
					}
					else if (pick < 0.16f)
					{
						// Rolled shutter, down for the day.
						const float slat = std::fmod(y, 0.11f) / 0.11f;
						t.Color = glm::vec3(0.27f, 0.275f, 0.28f) * (0.7f + 0.4f * slat) * (0.8f + 0.3f * mid);
						t.Metal = 0.5f;
						t.Rough = 0.5f;
						t.Height = 0.5f + 0.015f * slat;
					}
					else
					{
						const float door = 4.2f;
						const float bar = std::max({ Bar(sx, 0.28f, 0.06f, soft), Bar(sx, 5.72f, 0.06f, soft), Bar(sx, 2.3f, 0.03f, soft), Bar(sx, door, 0.06f, soft), Bar(sx, 5.3f, 0.05f, soft),
							y > 3.05f && (sx < door || sx > 5.3f) ? 1.0f : 0.0f });
						t.Color = brand * 0.5f + glm::vec3(0.02f);
						t.Rough = 0.42f;
						t.Height = 0.46f + 0.03f * bar;

						if (bar < 0.5f)
						{
							glaze(std::floor(sx));
							// Goods and shelves behind the glass.
							const float shelf = std::fmod(y, 0.55f);
							const float item = Hash2(static_cast<int>(sx * 5.0f), static_cast<int>(y / 0.55f) + floor * 9, s + 23u);
							t.Glow = lit > 0.01f && pick > 0.25f ? glm::vec3(1.0f, 0.8f, 0.52f) * (shelf < 0.06f ? 0.3f : 0.45f + 0.5f * item) : glm::vec3(0.0f);
							t.Color = shelf > 0.2f && item > 0.35f ? glm::vec3(0.1f + 0.18f * item, 0.1f + 0.1f * cell, 0.08f + 0.12f * cell2) : glm::vec3(0.035f);
						}
					}
				}

				break;
			}
			}

			if (glass)
			{
				t.Metal = 0.0f;
				t.Rough = 0.05f + 0.05f * large;
				t.Height = std::min(t.Height, 0.44f);
				const float which = Hash2(col * 8 + static_cast<int>(pane), floor, s + 201u);
				t.Tilt = (glm::vec2(Hash2(col * 8 + static_cast<int>(pane), floor, s + 211u), Hash2(col * 8 + static_cast<int>(pane), floor, s + 223u)) - 0.5f) * 0.05f;

				if (style != 7)
				{
					// Dark rooms, some with blinds half drawn or pale curtains.
					t.Color = glm::vec3(0.022f, 0.027f, 0.032f) * (0.7f + 0.8f * which);

					if (which > 0.72f && y < 0.7f + 2.0f * cell2)
					{
						const float slat = std::fmod(y, 0.09f) / 0.09f;
						t.Color = glm::vec3(0.3f, 0.28f, 0.24f) * (0.55f + 0.4f * slat);
						t.Rough = 0.12f;
					}

					if (cell < lit)
					{
						const glm::vec3 warm = cell2 > 0.7f ? glm::vec3(0.72f, 0.86f, 1.0f) : glm::vec3(1.0f, 0.7f, 0.38f);
						t.Glow = warm * (0.25f + 0.75f * which) * (0.7f + 0.3f * glm::smoothstep(3.0f, 0.4f, y));
					}
				}
			}
			else
			{
				// Rain runs from the sills, soot in the hollows, dust on the ledges.
				const float streak = Fbm(px, py / 14, size, 96, 2, s + 40u);
				const float runs = glm::smoothstep(0.5f, 0.8f, streak);
				t.Color *= 1.0f - 0.34f * below * runs - 0.2f * runs * large;
				t.Color *= 1.0f - 0.3f * glm::smoothstep(0.52f, 0.85f, large);
				t.Color *= 0.93f + 0.12f * fine;
				t.Rough = std::clamp(t.Rough + 0.12f * (mid - 0.5f), 0.05f, 1.0f);
				const TextureImage& grime = Details().Grime;

				if (grime.Width > 0)
				{
					const float step = 1.0f / static_cast<float>(size);
					t.Color *= glm::mix(glm::vec3(1.0f), glm::vec3(DetailAt(grime, u + static_cast<float>(style) * 0.31f, v + static_cast<float>(style) * 0.17f, step, step)), 0.75f);
				}
			}

			return t;
		}

	} // namespace

	FacadeImages MakeFacades(const glm::vec3& stucco, float lit, std::uint32_t seed, int module)
	{
		const int w = module * FacadeColumns;
		const int h = module * FacadeRows;
		FacadeImages images{ TextureImage(w, h), TextureImage(w, h), TextureImage(w, h), TextureImage(w / 2, h / 2) };
		std::vector<float> heights(static_cast<std::size_t>(w * h));
		std::vector<glm::vec2> tilts(static_cast<std::size_t>(w * h));
		EachRow(h,
			[&](int y)
			{
				for (int x = 0; x < w; ++x)
				{
					const int style = (y / module) * FacadeColumns + x / module;
					const int px = x % module;
					const int py = y % module;
					const FacadeTexel t = ShadeFacade(style, (static_cast<float>(px) + 0.5f) / static_cast<float>(module), (static_cast<float>(py) + 0.5f) / static_cast<float>(module), px,
						py, module, stucco, lit, seed);
					// Shaded in linear light; the texture is sRGB.
					images.Color.Set(x, y, glm::pow(glm::max(t.Color, glm::vec3(0.0f)), glm::vec3(1.0f / 2.2f)));
					images.Surface.Set(x, y, glm::vec3(1.0f, std::clamp(t.Rough, 0.03f, 1.0f), t.Metal));
					const std::size_t i = static_cast<std::size_t>(y * w + x);
					heights[i] = t.Height;
					tilts[i] = t.Tilt;

					if (x % 2 == 0 && y % 2 == 0)
					{
						images.Emissive.Set(x / 2, y / 2, glm::pow(glm::max(t.Glow, glm::vec3(0.0f)), glm::vec3(1.0f / 2.2f)));
					}
				}
			});
		const float perMetre = static_cast<float>(module) / FacadeTileWidth;
		EachRow(h,
			[&](int y)
			{
				for (int x = 0; x < w; ++x)
				{
					const int mx = (x / module) * module;
					const int my = (y / module) * module;
					const auto at = [&](int dx, int dy)
					{
						const int qx = mx + ((x - mx + dx) % module + module) % module;
						const int qy = my + ((y - my + dy) % module + module) % module;
						return heights[static_cast<std::size_t>(qy * w + qx)];
					};
					const float dx = (at(1, 0) - at(-1, 0)) * 0.5f * perMetre;
					const float dy = (at(0, 1) - at(0, -1)) * 0.5f * perMetre;
					const glm::vec2 tilt = tilts[static_cast<std::size_t>(y * w + x)];
					const glm::vec3 n = glm::normalize(glm::vec3(-std::clamp(dx, -2.0f, 2.0f) + tilt.x, std::clamp(dy, -2.0f, 2.0f) + tilt.y, 1.0f));
					images.Normal.Set(x, y, n * 0.5f + 0.5f);
				}
			});
		return images;
	}

	TextureImage MakeNormalFromColor(const TextureImage& color, float strength, bool tileV)
	{
		TextureImage out(color.Width, color.Height);
		const int w = color.Width;
		const int h = color.Height;
		std::vector<float> lum(static_cast<std::size_t>(w * h));

		for (int y = 0; y < h; ++y)
		{
			for (int x = 0; x < w; ++x)
			{
				lum[static_cast<std::size_t>(y * w + x)] = std::sqrt(std::max(glm::dot(color.Get(x, y), glm::vec3(0.3f, 0.59f, 0.11f)), 0.0f));
			}
		}

		EachRow(h,
			[&](int y)
			{
				const auto at = [&](int px, int py)
				{
					px = (px + w) % w;
					py = tileV ? (py + h) % h : std::clamp(py, 0, h - 1);
					return lum[static_cast<std::size_t>(py * w + px)];
				};

				for (int x = 0; x < w; ++x)
				{
					// A fine and a broader slope together: grain and undulation.
					const float dx = (at(x + 1, y) - at(x - 1, y)) + 0.7f * (at(x + 3, y) - at(x - 3, y));
					const float dy = (at(x, y + 1) - at(x, y - 1)) + 0.7f * (at(x, y + 3) - at(x, y - 3));
					out.Set(x, y, glm::normalize(glm::vec3(-dx * strength, dy * strength, 1.0f)) * 0.5f + 0.5f);
				}
			});
		return out;
	}

} // namespace Engine::Procedural

namespace Engine::Procedural
{

	namespace
	{

		// Value noise without tiling (cell-local detail).
		float FreeNoise(float x, float y, std::uint32_t seed)
		{
			const int x0 = static_cast<int>(std::floor(x));
			const int y0 = static_cast<int>(std::floor(y));
			const float fx = x - static_cast<float>(x0);
			const float fy = y - static_cast<float>(y0);
			const float sx = fx * fx * (3.0f - 2.0f * fx);
			const float sy = fy * fy * (3.0f - 2.0f * fy);
			return glm::mix(glm::mix(Hash2(x0, y0, seed), Hash2(x0 + 1, y0, seed), sx), glm::mix(Hash2(x0, y0 + 1, seed), Hash2(x0 + 1, y0 + 1, seed), sx), sy);
		}

		float FreeFbm(float x, float y, int octaves, std::uint32_t seed)
		{
			float value = 0.0f;
			float amplitude = 0.5f;
			float total = 0.0f;

			for (int o = 0; o < octaves; ++o)
			{
				value += amplitude * FreeNoise(x, y, seed + static_cast<std::uint32_t>(o) * 101u);
				total += amplitude;
				amplitude *= 0.5f;
				x *= 2.03f;
				y *= 2.03f;
			}

			return value / total;
		}

		struct CellPixel
		{
			glm::vec3 Color;
			float Roughness;
			float Metallic;
			glm::vec3 Emissive;
		};

		CellPixel ShadeCell(const SwatchPaint& paint, float u, float v, float dirt, std::uint32_t seed)
		{
			// u, v in 0..1 across the cell; the cell stands for about a metre of surface.
			const float fine = Hash2(static_cast<int>(u * 512.0f), static_cast<int>(v * 512.0f), seed);
			const float mottle = FreeFbm(u * 6.0f, v * 6.0f, 4, seed + 1u);
			const float blotch = FreeFbm(u * 2.5f + 3.1f, v * 2.5f, 3, seed + 2u);
			const glm::vec3 dust(0.42f, 0.38f, 0.31f);
			const glm::vec3 soot(0.07f, 0.065f, 0.06f);
			glm::vec3 c = paint.Color;
			float rough = paint.Roughness;
			float metal = paint.Metallic;
			glm::vec3 emissive = paint.Emissive;

			switch (paint.Pattern)
			{
			case Grain::Paint:
			{
				// Orange-peel shading, dust settled in patches, chips down to primer.
				c *= 0.9f + 0.14f * mottle + 0.04f * fine;
				const float dusty = glm::smoothstep(0.5f, 0.78f, blotch) * dirt;
				c = glm::mix(c, dust * glm::length(c) * 1.2f + dust * 0.3f, dusty * 0.3f);
				rough = glm::mix(rough, 0.75f, dusty);
				// Fine and rare: one swatch spans a whole car body, so coarse chips read as cheese holes.
				const float chip = FreeNoise(u * 110.0f, v * 110.0f, seed + 9u);

				if (chip > 0.985f - 0.01f * dirt)
				{
					c = glm::mix(glm::vec3(0.32f, 0.31f, 0.3f), glm::vec3(0.5f, 0.28f, 0.16f), fine);
					rough = 0.8f;
					metal *= 0.3f;
				}

				break;
			}
			case Grain::Glass:
			{
				// Sky streaks across the glass, smears and a dust film.
				const float band = 0.5f + 0.5f * std::sin((u * 1.6f - v) * 7.0f + mottle * 2.0f);
				c = glm::mix(c, c + glm::vec3(0.16f, 0.2f, 0.24f), glm::smoothstep(0.75f, 0.98f, band));
				const float smear = glm::smoothstep(0.55f, 0.85f, FreeFbm(u * 4.0f, v * 9.0f, 3, seed + 4u));
				c = glm::mix(c, dust * 0.55f, smear * 0.35f * dirt);
				rough = glm::mix(0.05f, 0.4f, smear * dirt);
				break;
			}
			case Grain::Chrome:
			{
				const float brush = Hash2(0, static_cast<int>(v * 256.0f), seed + 5u);
				c *= 0.85f + 0.2f * brush;
				const float spots = glm::smoothstep(0.62f, 0.8f, mottle);
				c = glm::mix(c, soot * 2.0f, spots * 0.45f * dirt);
				rough = glm::mix(0.08f, 0.45f, spots * dirt + 0.1f * brush);
				break;
			}
			case Grain::Plastic:
				c *= 0.85f + 0.3f * mottle;
				c = glm::mix(c, dust * 0.6f, glm::smoothstep(0.55f, 0.8f, blotch) * 0.5f * dirt);
				rough = std::clamp(rough + 0.15f * mottle, 0.0f, 1.0f);
				break;
			case Grain::Rubber:
				c = glm::vec3(0.045f) * (0.8f + 0.5f * fine) + dust * 0.25f * glm::smoothstep(0.5f, 0.85f, blotch) * dirt;
				rough = 0.92f;
				break;
			case Grain::Rust:
			{
				const glm::vec3 deep(0.17f, 0.105f, 0.07f);
				const glm::vec3 orange(0.46f, 0.3f, 0.18f);
				c = glm::mix(deep, orange, glm::smoothstep(0.3f, 0.75f, mottle)) * (0.85f + 0.3f * fine) * (paint.Color * 2.0f);
				// Weathered, not freshly painted red.
				c = glm::mix(glm::vec3(glm::dot(c, glm::vec3(0.3f, 0.59f, 0.11f))), c, 0.62f);

				// Pitting and streaks running down.
				if (FreeNoise(u * 50.0f, v * 50.0f, seed + 6u) > 0.85f)
				{
					c *= 0.45f;
				}

				c *= 0.85f + 0.25f * FreeNoise(u * 18.0f, v * 2.0f, seed + 7u);
				rough = 0.9f;
				metal = 0.3f;
				break;
			}
			case Grain::Burnt:
			{
				// Soot, with the paint gone to pale ash and the steel to rust in clouds.
				const float ash = glm::smoothstep(0.56f, 0.8f, blotch);
				const float rust = glm::smoothstep(0.5f, 0.72f, mottle) * (1.0f - ash);
				c *= 0.55f + 0.9f * mottle + 0.25f * fine;
				c = glm::mix(c, glm::vec3(0.27f, 0.255f, 0.24f) * (0.6f + 0.6f * mottle), ash * 0.55f);
				c = glm::mix(c, glm::vec3(0.2f, 0.085f, 0.035f) * (0.7f + 0.6f * fine), rust * 0.6f);
				// Embers along thin cracks, in patches.
				const float vein = 1.0f - std::min(std::abs(FreeFbm(u * 9.0f, v * 9.0f, 3, seed + 11u) - 0.5f) * 16.0f, 1.0f);
				emissive *= vein * vein * glm::smoothstep(0.38f, 0.62f, FreeNoise(u * 3.0f, v * 3.0f, seed + 12u)) * (0.6f + 0.4f * fine);
				rough = 0.93f;
				metal = 0.12f * rust;
				break;
			}
			case Grain::Concrete:
			{
				c *= 0.8f + 0.3f * mottle + 0.08f * fine;

				if (FreeNoise(u * 60.0f, v * 60.0f, seed + 8u) > 0.88f)
				{
					c *= 0.6f; // Pits.
				}

				c = glm::mix(c, soot * 3.0f, glm::smoothstep(0.6f, 0.85f, blotch) * 0.4f * dirt);
				rough = 0.85f;
				break;
			}
			case Grain::Wood:
			{
				const float grain = 0.5f + 0.5f * std::sin(v * 60.0f + mottle * 10.0f);
				c *= 0.72f + 0.38f * grain;
				c = glm::mix(c, glm::vec3(0.4f, 0.38f, 0.35f), 0.35f * dirt * blotch); // Weathered grey.
				rough = 0.85f;
				break;
			}
			case Grain::Bark:
			{
				const float groove = 0.5f + 0.5f * std::sin(u * 40.0f + FreeFbm(u * 3.0f, v * 12.0f, 3, seed + 3u) * 8.0f);
				c *= 0.5f + 0.7f * groove * (0.8f + 0.4f * fine);
				rough = 0.95f;
				break;
			}
			case Grain::Leaves:
			{
				// Clumps lit on top, dark gaps between, a few yellowed leaves.
				const float clump = FreeFbm(u * 9.0f, v * 9.0f, 3, seed + 11u);
				c *= 0.45f + 0.9f * glm::smoothstep(0.3f, 0.7f, clump) + 0.15f * fine;

				if (fine > 0.94f)
				{
					c = glm::mix(c, glm::vec3(0.55f, 0.5f, 0.15f), 0.6f);
				}

				rough = 0.85f;
				break;
			}
			case Grain::Metal:
			{
				const float brush = Hash2(static_cast<int>(u * 256.0f), 0, seed + 5u);
				c *= 0.82f + 0.2f * brush + 0.15f * mottle;
				const float rusty = glm::smoothstep(0.62f, 0.85f, blotch) * dirt;
				c = glm::mix(c, glm::vec3(0.4f, 0.2f, 0.08f), rusty * 0.7f);
				rough = glm::mix(rough, 0.85f, rusty);
				metal = glm::mix(metal, 0.3f, rusty);
				break;
			}
			case Grain::Rock:
			{
				c *= 0.7f + 0.45f * mottle + 0.1f * fine;
				const float crack = std::abs(FreeFbm(u * 5.0f, v * 5.0f, 4, seed + 12u) - 0.5f);

				if (crack < 0.015f)
				{
					c *= 0.4f;
				}

				if (Hash2(static_cast<int>(u * 128.0f), static_cast<int>(v * 128.0f), seed + 13u) > 0.97f)
				{
					c = glm::mix(c, glm::vec3(0.55f, 0.6f, 0.3f), 0.5f); // Lichen.
				}

				rough = 0.92f;
				break;
			}
			case Grain::Snow:
				c *= 0.9f + 0.1f * mottle;
				c = glm::mix(c, c * glm::vec3(0.8f, 0.86f, 1.0f), glm::smoothstep(0.4f, 0.7f, blotch) * 0.6f);
				break;
			case Grain::Sand:
				c *= 0.85f + 0.2f * fine + 0.1f * mottle;
				rough = 0.95f;
				break;
			case Grain::Thatch:
			{
				const float straw = Hash2(static_cast<int>(u * 200.0f), static_cast<int>(v * 20.0f), seed + 14u);
				c *= 0.6f + 0.6f * straw;
				rough = 0.95f;
				break;
			}
			case Grain::Tiles:
			{
				const float row = std::fmod(v * 8.0f, 1.0f);
				const float course = std::fmod(u * 6.0f + static_cast<float>(static_cast<int>(v * 8.0f) % 2) * 0.5f, 1.0f);
				c *= (row < 0.15f || course < 0.06f) ? 0.55f : 0.85f + 0.25f * Hash2(static_cast<int>(u * 6.0f), static_cast<int>(v * 8.0f), seed);
				c = glm::mix(c, soot * 2.0f, glm::smoothstep(0.55f, 0.85f, blotch) * 0.35f * dirt);
				break;
			}
			case Grain::Emissive:
			{
				// A lens: brighter in the middle.
				const float r = glm::length(glm::vec2(u, v) - 0.5f) * 2.0f;
				const float lens = 1.1f - 0.35f * r * r;
				c *= lens;
				emissive *= lens * (0.92f + 0.08f * fine);
				rough = 0.2f;
				break;
			}
			case Grain::Lacquer:
				return { c, rough, metal, emissive };
			case Grain::Plain:
				c *= 0.88f + 0.2f * mottle + 0.05f * fine;
				c = glm::mix(c, dust * 0.7f, glm::smoothstep(0.6f, 0.85f, blotch) * 0.3f * dirt);
				break;
			}

			// Everything gets a little grime: darker blotches in the creases.
			if (paint.Pattern != Grain::Emissive)
			{
				const float grime = glm::smoothstep(0.58f, 0.9f, FreeFbm(u * 3.0f + 7.0f, v * 3.0f, 3, seed + 21u));
				c = glm::mix(c, c * 0.55f + soot * 0.3f, grime * 0.5f * dirt);
				rough = glm::mix(rough, std::max(rough, 0.7f), grime * dirt * 0.5f);
			}

			return { c, std::clamp(rough, 0.03f, 1.0f), std::clamp(metal, 0.0f, 1.0f), emissive };
		}

	} // namespace

	PaletteImages MakePaletteImages(int size, const std::vector<SwatchPaint>& swatches, float dirt, std::uint32_t seed)
	{
		PaletteImages images{ TextureImage(size, size), TextureImage(size, size), TextureImage(size, size) };
		const int grid = 16;
		const int cell = size / grid;

		// What is not given stays blank.
		for (int s = 0; s < std::min(grid * grid, static_cast<int>(swatches.size())); ++s)
		{
			const SwatchPaint paint = swatches[static_cast<std::size_t>(s)];
			const int ox = (s % grid) * cell;
			const int oy = (s / grid) * cell;
			const std::uint32_t cellSeed = seed + static_cast<std::uint32_t>(s) * 7919u;

			// Scratches: a few thin bright lines on paint, chrome and metal.
			std::vector<float> scratch(static_cast<std::size_t>(cell * cell), 0.0f);

			if (paint.Pattern == Grain::Paint || paint.Pattern == Grain::Chrome || paint.Pattern == Grain::Metal || paint.Pattern == Grain::Plastic)
			{
				const int lines = dirt < 0.2f ? 0 : static_cast<int>(2.0f + 6.0f * dirt);

				for (int l = 0; l < lines; ++l)
				{
					const float x = Hash2(l, 1, cellSeed) * static_cast<float>(cell);
					const float y = Hash2(l, 2, cellSeed) * static_cast<float>(cell);
					const float a = Hash2(l, 3, cellSeed) * 6.2832f;
					const float len = (0.2f + 0.5f * Hash2(l, 4, cellSeed)) * static_cast<float>(cell);

					for (float t = 0.0f; t < len; t += 0.5f)
					{
						const int px = static_cast<int>(x + std::cos(a) * t + 0.3f * std::sin(t * 0.3f));
						const int py = static_cast<int>(y + std::sin(a) * t);

						if (px >= 0 && py >= 0 && px < cell && py < cell)
						{
							scratch[static_cast<std::size_t>(py * cell + px)] = 1.0f;
						}
					}
				}
			}

			for (int y = 0; y < cell; ++y)
			{
				for (int x = 0; x < cell; ++x)
				{
					const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(cell);
					const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(cell);
					CellPixel p = ShadeCell(paint, u, v, dirt, cellSeed);

					if (scratch[static_cast<std::size_t>(y * cell + x)] > 0.0f)
					{
						p.Color = glm::mix(p.Color, glm::vec3(0.75f, 0.74f, 0.72f), 0.4f);
						p.Roughness = std::min(1.0f, p.Roughness + 0.2f);
					}

					images.Color.Set(ox + x, oy + y, p.Color);
					images.Surface.Set(ox + x, oy + y, glm::vec3(1.0f - paint.Coat, p.Roughness, p.Metallic));
					images.Emissive.Set(ox + x, oy + y, p.Emissive);
				}
			}
		}

		return images;
	}

	TextureImage MakeSurfaceFromColor(const TextureImage& color, float roughness, float variation, bool glass, std::uint32_t seed)
	{
		TextureImage out(color.Width, color.Height);
		double sum = 0.0;

		for (int y = 0; y < color.Height; ++y)
		{
			for (int x = 0; x < color.Width; ++x)
			{
				sum += glm::dot(color.Get(x, y), glm::vec3(0.3f, 0.59f, 0.11f));
			}
		}

		const float mean = static_cast<float>(sum / std::max(1, color.Width * color.Height));

		for (int y = 0; y < color.Height; ++y)
		{
			for (int x = 0; x < color.Width; ++x)
			{
				const glm::vec3 c = color.Get(x, y);
				const float lum = glm::dot(c, glm::vec3(0.3f, 0.59f, 0.11f));
				const float u = static_cast<float>(x) / static_cast<float>(std::max(color.Width, 1));
				const float v = static_cast<float>(y) / static_cast<float>(std::max(color.Height, 1));
				const float mottle = FreeFbm(u * 6.0f, v * 6.0f, 3, seed) - 0.5f;
				// Darker than the average reads as grime, soot or mortar: rougher.
				float rough = roughness + (mean - lum) * variation * 1.6f + mottle * variation;
				float metal = 0.0f;

				if (glass && lum < 0.35f && c.b > c.r * 1.05f)
				{
					rough = 0.06f + 0.06f * (mottle + 0.5f); // Window glass: sharp reflections.
					metal = 0.1f;
				}

				out.Set(x, y, glm::vec3(1.0f, std::clamp(rough, 0.04f, 1.0f), metal));
			}
		}

		return out;
	}

	bool SaveSwatches(const std::filesystem::path& path, const std::vector<SwatchPaint>& swatches)
	{
		std::ofstream file(path);
		file.precision(9);

		for (const SwatchPaint& s : swatches)
		{
			file << s.Color.r << ' ' << s.Color.g << ' ' << s.Color.b << ' ' << s.Roughness << ' ' << s.Metallic << ' ' << s.Emissive.r << ' ' << s.Emissive.g << ' ' << s.Emissive.b << ' ' << static_cast<int>(s.Pattern) << ' ' << s.Coat << '\n';
		}

		return static_cast<bool>(file);
	}

	std::vector<SwatchPaint> LoadSwatches(const std::filesystem::path& path)
	{
		std::ifstream file(path);
		return ReadSwatches(file);
	}

	std::vector<SwatchPaint> ReadSwatches(std::istream& file)
	{
		std::vector<SwatchPaint> out;
		SwatchPaint s;

		for (int pattern = 0; file >> s.Color.r >> s.Color.g >> s.Color.b >> s.Roughness >> s.Metallic >> s.Emissive.r >> s.Emissive.g >> s.Emissive.b >> pattern >> s.Coat;)
		{
			s.Pattern = static_cast<Grain>(std::clamp(pattern, 0, static_cast<int>(Grain::Lacquer)));
			out.push_back(s);
		}

		return out;
	}

} // namespace Engine::Procedural
