#include "Game/Racing/RacingTextures.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>

namespace Game::Racing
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
			std::filesystem::path Folder;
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

		const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());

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

	int LoadTextureDetail(const std::filesystem::path& folder)
	{
		DetailSet& set = Details();

		if (set.Folder == folder && !folder.empty())
		{
			return set.Found;
		}

		set = DetailSet{};
		set.Folder = folder;
		const std::pair<const char*, TextureImage*> files[] = { { "asphalt.tga", &set.Asphalt }, { "concrete.tga", &set.Concrete },
			{ "grime.tga", &set.Grime }, { "grit.tga", &set.Grit } };

		for (const auto& [name, image] : files)
		{
			if (ReadTga(folder / name, *image))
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
		const int w = 512;
		const int h = 1024;
		TextureImage image(w, h);
		// The detail asphalt tile covers 6 m: it brings the aggregate, cracks, sealant and seams.
		const TextureImage& detail = Details().Asphalt;
		const bool detailed = detail.Width > 0;
		const float tileU = std::max(widthMetres, 1.0f) / 6.0f;
		const float tileV = std::max(lengthMetres, 1.0f) / 6.0f;

		for (int y = 0; y < h; ++y)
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
					c = asphalt * glm::vec3(d) * (1.0f + 0.25f * patches);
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
		}

		// --- Grime pass: everything a busy road collects. ---
		std::vector<float> centres;

		for (const auto& line : lines)
		{
			centres.push_back(line.Centre);
		}

		std::sort(centres.begin(), centres.end());

		for (int y = 0; y < h; ++y)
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
					darken += 0.22f * SmoothBox(u, mid - lane * 0.12f, mid + lane * 0.12f, lane * 0.08f) * (0.6f + 0.4f * Fbm(x, y, w, 8, 3, seed + 51u));
					lighten += 0.06f * SmoothBox(std::abs(u - mid), lane * 0.2f, lane * 0.34f, lane * 0.05f);
				}

				// Dirt and grit in the gutters, outside the edge lines.
				if (!centres.empty())
				{
					const float gutter = std::max(glm::smoothstep(centres.front(), centres.front() - 0.03f, u), glm::smoothstep(centres.back(), centres.back() + 0.03f, u));
					c = glm::mix(c, glm::vec3(0.24f, 0.2f, 0.15f) * (0.7f + 0.6f * Hash2(x, y, seed + 52u)), gutter * 0.55f);
				}

				c *= 1.0f - darken;
				c += lighten * glm::vec3(1.0f);
				image.Set(x, y, c);
			}
		}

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

					for (int dx = -3; dx <= 3; ++dx)
					{
						const int qx = std::clamp(px + dx, 0, w - 1);
						image.Set(qx, py, image.Get(qx, py) * (1.0f - fade * (1.0f - std::abs(static_cast<float>(dx)) / 4.0f)));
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

	TextureImage MakeRoadSurface(float wetness, std::uint32_t seed)
	{
		const int s = 256;
		TextureImage image(s, s);

		for (int y = 0; y < s; ++y)
		{
			for (int x = 0; x < s; ++x)
			{
				const float n = Fbm(x, y, s, 4, 3, seed);
				// Dry asphalt is rough; wet puddles (where the noise is low) shine.
				const float puddle = wetness * glm::smoothstep(0.55f, 0.35f, n);
				const float rough = glm::mix(0.82f - 0.1f * n, 0.12f, std::max(wetness * 0.55f, puddle));
				image.Set(x, y, glm::vec3(1.0f, rough, 0.0f));
			}
		}

		return image;
	}

	TextureImage MakeGroundTexture(GroundKind kind, const glm::vec3& tint, std::uint32_t seed)
	{
		const int s = 256;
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
					const glm::vec3 dark(0.12f, 0.26f, 0.07f);
					const glm::vec3 light(0.3f, 0.48f, 0.13f);
					c = glm::mix(dark, light, large * 0.7f + fine * 0.3f);
					// Blades: short vertical streaks.
					const float blade = Hash2(x, y / 3, seed + 9u);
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
					c *= 0.94f + 0.08f * std::sin((static_cast<float>(y) + 12.0f * mid) * 0.39f);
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
					const float strata = 0.5f + 0.5f * std::sin(static_cast<float>(y) * 0.12f + mid * 6.0f);
					c = glm::mix(glm::vec3(0.35f, 0.34f, 0.33f), glm::vec3(0.6f, 0.58f, 0.55f), large * 0.5f + strata * 0.3f + fine * 0.2f);
					break;
				}
				case GroundKind::RedRock:
				{
					const float strata = 0.5f + 0.5f * std::sin(static_cast<float>(y) * 0.1f + mid * 5.0f);
					c = glm::mix(glm::vec3(0.5f, 0.22f, 0.1f), glm::vec3(0.82f, 0.48f, 0.26f), strata * 0.6f + large * 0.3f + fine * 0.1f);
					break;
				}
				case GroundKind::Pavement:
				{
					// 1 m slabs (32 px) with joints.
					const int gx = x % 64;
					const int gy = y % 64;
					c = glm::mix(glm::vec3(0.5f, 0.49f, 0.47f), glm::vec3(0.62f, 0.61f, 0.58f), large * 0.5f + fine * 0.3f + Hash2(x / 64, y / 64, seed) * 0.2f);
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

	TextureImage MakeConcreteTexture(const glm::vec3& tint, const glm::vec3& band, std::uint32_t seed, bool tags)
	{
		const int s = 256;
		TextureImage image(s, s);

		for (int y = 0; y < s; ++y)
		{
			for (int x = 0; x < s; ++x)
			{
				const float large = Fbm(x, y, s, 4, 4, seed);
				const float fine = Hash2(x, y, seed + 1u);
				glm::vec3 c = glm::vec3(0.62f, 0.61f, 0.58f) * (0.82f + 0.25f * large + 0.1f * fine);
				const TextureImage& detail = Details().Concrete;

				if (detail.Width > 0)
				{
					// Pits, pour lines, rain runs and cracks from the detail tile (one per texture).
					const float step = 1.0f / static_cast<float>(s);
					c = glm::vec3(0.62f, 0.61f, 0.58f) * glm::vec3(DetailAt(detail, static_cast<float>(x) * step, static_cast<float>(y) * step, step, step)) *
						(0.9f + 0.2f * large);
				}
				else
				{
					// Streaks running down from the top.
					const float streak = Fbm(x, y / 8, s, 32, 2, seed + 11u);
					c *= 1.0f - 0.18f * glm::smoothstep(0.55f, 0.8f, streak) * (1.0f - static_cast<float>(y) / s);
				}
				// Panel joints every half texture.
				if (x % 128 < 2)
				{
					c *= 0.7f;
				}

				c *= tint;
				const float v = static_cast<float>(y) / static_cast<float>(s);
				// Grime rising from the road, black tyre rubs low down, chipped corners.
				const float grime = glm::smoothstep(0.55f, 1.0f, v + 0.12f * (large - 0.5f));
				c = glm::mix(c, glm::vec3(0.16f, 0.13f, 0.1f), grime * 0.65f);
				const float rub = Fbm(x, y / 6, s, 16, 2, seed + 13u);

				if (v > 0.6f && v < 0.9f && rub > 0.66f)
				{
					c *= 0.35f;
				}

				if (Hash2(x / 3, y / 3, seed + 14u) > 0.985f)
				{
					c = glm::vec3(0.72f, 0.7f, 0.66f); // Chips through to fresh aggregate.
				}

				// The painted band along the top (hazard stripes on yellow).
				if (y < 22)
				{
					const bool stripe = ((x + y) / 22) % 2 == 0;
					c = stripe ? band * (0.9f + 0.1f * fine) : glm::vec3(0.06f) + 0.04f * fine;
				}

				image.Set(x, y, c);
			}
		}

		// Graffiti tags: loose scribbles in a few spray colours, low on the wall.
		if (tags)
		{
			const glm::vec3 sprays[] = { { 0.85f, 0.1f, 0.35f }, { 0.1f, 0.55f, 0.9f }, { 0.95f, 0.85f, 0.15f }, { 0.9f, 0.9f, 0.9f }, { 0.15f, 0.8f, 0.3f } };

			for (int tag = 0; tag < 3; ++tag)
			{
				const glm::vec3 spray = sprays[static_cast<int>(Hash2(tag, 1, seed + 70u) * 4.99f)];
				float x = 20.0f + Hash2(tag, 2, seed + 70u) * static_cast<float>(s - 80);
				float y = 70.0f + Hash2(tag, 3, seed + 70u) * 90.0f;
				float angle = 0.0f;

				for (int step = 0; step < 260; ++step)
				{
					angle += (Hash2(tag, step, seed + 71u) - 0.5f) * 1.2f + std::sin(static_cast<float>(step) * 0.35f) * 0.5f;
					x += std::cos(angle) * 1.2f + 0.25f;
					y += std::sin(angle) * 1.4f;
					y = std::clamp(y, 40.0f, static_cast<float>(s) - 30.0f);

					for (int dy = -1; dy <= 1; ++dy)
					{
						for (int dx = -1; dx <= 1; ++dx)
						{
							const int px = ((static_cast<int>(x) + dx) % s + s) % s;
							const int py = std::clamp(static_cast<int>(y) + dy, 0, s - 1);
							image.Set(px, py, glm::mix(image.Get(px, py), spray, 0.75f));
						}
					}
				}
			}
		}

		return image;
	}

	namespace
	{

		// One facade module, drawn into the quadrant at (ox, oy), size 512.
		void FacadeModule(TextureImage& image, int ox, int oy, int style, const glm::vec3& stucco, std::uint32_t seed, bool emissive, float lit)
		{
			const int size = 512;
			const int cols = 4;
			const int floors = 4;
			const int cw = size / cols;
			const int fh = size / floors;

			for (int y = 0; y < size; ++y)
			{
				for (int x = 0; x < size; ++x)
				{
					const int col = x / cw;
					const int floor = y / fh;
					const float lx = static_cast<float>(x % cw) / static_cast<float>(cw);
					const float ly = static_cast<float>(y % fh) / static_cast<float>(fh);
					const float fine = Hash2(x + ox, y + oy, seed);
					const float large = Fbm(x, y, size, 4, 3, seed + 3u);
					const float litCell = Hash2(col + ox, floor + oy, seed + 99u);
					const bool on = litCell < lit;
					const glm::vec3 warm = glm::mix(glm::vec3(1.0f, 0.72f, 0.38f), glm::vec3(0.75f, 0.85f, 1.0f), Hash2(col + ox, floor + oy, seed + 7u) > 0.75f ? 1.0f : 0.0f);
					glm::vec3 c(0.0f);
					bool window = false;

					switch (style)
					{
					case 0: // Glass tower: full-height panes between thin mullions and floor bands.
					{
						window = lx > 0.04f && lx < 0.96f && ly > 0.1f && ly < 0.96f;
						if (window)
						{
							// Sky reflection: lighter at the top of each pane, a diagonal sheen.
							const float sheen = 0.5f + 0.5f * std::sin((lx * 0.7f - ly) * 6.0f + static_cast<float>(col));
							c = glm::mix(glm::vec3(0.1f, 0.2f, 0.32f), glm::vec3(0.42f, 0.6f, 0.75f), (1.0f - ly) * 0.5f + sheen * 0.25f);
						}
						else
						{
							c = glm::vec3(0.55f, 0.58f, 0.62f) * (0.9f + 0.1f * fine);
						}
						break;
					}
					case 1: // Brick with framed windows and sills.
					{
						const int brickH = 8;
						const int row = y / brickH;
						const int bx = (x + (row % 2) * 12) % 24;
						const bool mortar = y % brickH < 1 || bx < 1;
						c = mortar ? glm::vec3(0.55f, 0.52f, 0.48f)
								   : glm::mix(glm::vec3(0.45f, 0.17f, 0.1f), glm::vec3(0.62f, 0.28f, 0.16f), Hash2(row, (x + (row % 2) * 12) / 24, seed) * 0.7f + fine * 0.3f);
						const bool frame = lx > 0.2f && lx < 0.8f && ly > 0.22f && ly < 0.86f;
						window = lx > 0.24f && lx < 0.76f && ly > 0.26f && ly < 0.82f;
						if (frame && !window)
						{
							c = glm::vec3(0.85f, 0.83f, 0.78f);
						}
						else if (window)
						{
							c = glm::mix(glm::vec3(0.08f, 0.1f, 0.14f), glm::vec3(0.3f, 0.38f, 0.45f), 1.0f - ly);
							// Glazing bars.
							if (std::abs(lx - 0.5f) < 0.012f || std::abs(ly - 0.54f) < 0.01f)
							{
								c = glm::vec3(0.85f, 0.83f, 0.78f);
							}
						}
						if (ly > 0.86f && ly < 0.9f && lx > 0.18f && lx < 0.82f)
						{
							c = glm::vec3(0.7f, 0.68f, 0.64f); // Sill.
						}
						break;
					}
					case 2: // Stucco with green shutters.
					{
						c = stucco * (0.88f + 0.16f * large + 0.05f * fine);
						window = lx > 0.34f && lx < 0.66f && ly > 0.25f && ly < 0.8f;
						const bool shutter = (lx > 0.18f && lx <= 0.34f || lx >= 0.66f && lx < 0.82f) && ly > 0.25f && ly < 0.8f;
						if (window)
						{
							c = glm::vec3(0.1f, 0.09f, 0.08f);
						}
						else if (shutter)
						{
							const float slat = std::fmod(ly * 40.0f, 1.0f);
							c = glm::vec3(0.16f, 0.38f, 0.24f) * (slat < 0.3f ? 0.75f : 1.0f);
						}
						else if (ly > 0.8f && ly < 0.84f && lx > 0.15f && lx < 0.85f)
						{
							c = glm::vec3(0.85f, 0.82f, 0.75f);
						}
						// Weathering toward the bottom of each floor.
						c *= 1.0f - 0.12f * glm::smoothstep(0.6f, 1.0f, ly) * large;
						break;
					}
					default: // Eastern shophouse: dark timber, red posts, paper screens.
					{
						c = glm::vec3(0.18f, 0.1f, 0.06f) * (0.85f + 0.3f * Fbm(x, y * 4, size, 8, 2, seed + 13u));
						const bool post = lx < 0.07f || lx > 0.93f;
						const bool beam = ly < 0.08f;
						window = lx > 0.14f && lx < 0.86f && ly > 0.22f && ly < 0.85f;
						if (post || beam)
						{
							c = glm::vec3(0.6f, 0.08f, 0.05f) * (0.9f + 0.1f * fine);
						}
						else if (window)
						{
							c = glm::vec3(0.9f, 0.84f, 0.7f);
							const float gx = std::fmod((lx - 0.14f) * 12.0f, 1.0f);
							const float gy = std::fmod((ly - 0.22f) * 10.0f, 1.0f);
							if (gx < 0.1f || gy < 0.1f)
							{
								c = glm::vec3(0.22f, 0.12f, 0.07f); // Lattice.
							}
						}
						break;
					}
					}

					// Soot streaks running down from each sill, a dark band at the floor line,
					// and rain staining over the whole wall.
					{
						const float under = window ? 0.0f : glm::smoothstep(0.86f, 0.9f, ly) * SmoothBox(lx, 0.25f, 0.75f, 0.05f);
						const float streak = Fbm(x, y / 10, size, 32, 2, seed + 40u);
						const float runs = glm::smoothstep(0.55f, 0.8f, streak) * (1.0f - ly);
						c *= 1.0f - 0.35f * under - 0.25f * runs * (window ? 0.3f : 1.0f);
						c *= 1.0f - 0.25f * glm::smoothstep(0.55f, 0.85f, large);
						c = glm::mix(c, glm::vec3(0.12f, 0.1f, 0.08f), 0.2f * glm::smoothstep(0.92f, 1.0f, ly));
						const TextureImage& grime = Details().Grime;

						if (grime.Width > 0 && !emissive)
						{
							// Soot runs and water stains over the whole wall, offset per style; glass
							// takes half (it gets cleaned now and then).
							const float step = 1.0f / static_cast<float>(size);
							const glm::vec3 g(DetailAt(grime, static_cast<float>(x + style * 131) * step, static_cast<float>(y + style * 77) * step, step, step));
							c *= glm::mix(glm::vec3(1.0f), g * 0.82f, window ? 0.5f : 1.0f); // Nothing in town is clean.
						}
					}

					if (emissive)
					{
						glm::vec3 e(0.0f);

						if (window && on)
						{
							e = warm * (style == 3 ? 0.9f : 0.75f) * (0.8f + 0.2f * fine);

							// Blinds: some lit windows half covered.
							if (litCell < lit * 0.3f && ly < 0.45f)
							{
								e *= 0.3f;
							}
						}

						c = e;
					}

					image.Set(ox + x, oy + y, c);
				}
			}
		}

	} // namespace

	TextureImage MakeFacadeAtlas(const glm::vec3& stucco, std::uint32_t seed)
	{
		TextureImage image(1024, 1024);

		for (int style = 0; style < 4; ++style)
		{
			FacadeModule(image, (style % 2) * 512, (style / 2) * 512, style, stucco, seed + static_cast<std::uint32_t>(style), false, 0.0f);
		}

		return image;
	}

	TextureImage MakeFacadeEmissive(float lit, std::uint32_t seed)
	{
		TextureImage image(1024, 1024);

		for (int style = 0; style < 4; ++style)
		{
			FacadeModule(image, (style % 2) * 512, (style / 2) * 512, style, glm::vec3(1.0f), seed + static_cast<std::uint32_t>(style), true, lit);
		}

		return image;
	}

} // namespace Game::Racing

namespace Game::Racing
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
				const glm::vec3 deep(0.22f, 0.09f, 0.04f);
				const glm::vec3 orange(0.62f, 0.3f, 0.1f);
				c = glm::mix(deep, orange, glm::smoothstep(0.3f, 0.75f, mottle)) * (0.85f + 0.3f * fine) * (paint.Color * 2.0f);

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

		for (int s = 0; s < grid * grid; ++s)
		{
			const SwatchPaint paint = s < static_cast<int>(swatches.size()) ? swatches[static_cast<std::size_t>(s)] : SwatchPaint{};
			const int ox = (s % grid) * cell;
			const int oy = (s / grid) * cell;
			const std::uint32_t cellSeed = seed + static_cast<std::uint32_t>(s) * 7919u;

			// Scratches: a few thin bright lines on paint, chrome and metal.
			std::vector<float> scratch(static_cast<std::size_t>(cell * cell), 0.0f);

			if (paint.Pattern == Grain::Paint || paint.Pattern == Grain::Chrome || paint.Pattern == Grain::Metal || paint.Pattern == Grain::Plastic)
			{
				const int lines = static_cast<int>(2.0f + 6.0f * dirt);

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
					images.Surface.Set(ox + x, oy + y, glm::vec3(1.0f, p.Roughness, p.Metallic));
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

} // namespace Game::Racing
