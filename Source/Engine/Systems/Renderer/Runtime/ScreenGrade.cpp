#include "Engine/Systems/Renderer/Runtime/ScreenGrade.h"

#include "Engine/Systems/Renderer/PostProcess/PostProcessReference.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

namespace Engine
{

	namespace
	{

		using Float3 = std::array<float, 3>;

		float SrgbToLinear(float c)
		{
			c = std::clamp(c, 0.0f, 1.0f);
			return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
		}

		float LinearToSrgb(float c)
		{
			c = std::clamp(c, 0.0f, 1.0f);
			return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
		}

		float Luma(const Float3& c)
		{
			return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
		}

		std::uint32_t Hash(std::uint32_t x)
		{
			x ^= x >> 16;
			x *= 0x7feb352du;
			x ^= x >> 15;
			x *= 0x846ca68bu;
			x ^= x >> 16;
			return x;
		}

		float Unit(std::uint32_t seed, std::uint32_t index, std::uint32_t channel)
		{
			return float(Hash(seed * 0x9e3779b9u + index * 0x85ebca6bu + channel * 0xc2b2ae35u) >> 8) / 16777216.0f;
		}

		bool Fail(std::string* error, std::string text)
		{
			if (error)
			{
				*error = std::move(text);
			}

			return false;
		}

	} // namespace

	std::array<float, 3> ColorLut::Sample(const std::array<float, 3>& encoded) const
	{
		if (Size < 2 || Data.size() != std::size_t(Size) * Size * Size)
		{
			return encoded;
		}

		std::array<float, 3> f{};
		std::array<std::uint32_t, 3> i0{};
		std::array<std::uint32_t, 3> i1{};

		for (int c = 0; c < 3; ++c)
		{
			const float range = DomainMax[c] - DomainMin[c];
			const float u = range > 0.0f ? std::clamp((encoded[c] - DomainMin[c]) / range, 0.0f, 1.0f) : 0.0f;
			const float x = u * float(Size - 1);
			i0[c] = std::min(static_cast<std::uint32_t>(x), Size - 2);
			i1[c] = i0[c] + 1;
			f[c] = x - float(i0[c]);
		}

		const auto at = [&](std::uint32_t r, std::uint32_t g, std::uint32_t b)
		{
			return Data[(std::size_t(b) * Size + g) * Size + r];
		};
		std::array<float, 3> out{};

		for (int c = 0; c < 3; ++c)
		{
			const auto lerp = [](float a, float b, float t)
			{
				return a + (b - a) * t;
			};
			const float c00 = lerp(at(i0[0], i0[1], i0[2])[c], at(i1[0], i0[1], i0[2])[c], f[0]);
			const float c10 = lerp(at(i0[0], i1[1], i0[2])[c], at(i1[0], i1[1], i0[2])[c], f[0]);
			const float c01 = lerp(at(i0[0], i0[1], i1[2])[c], at(i1[0], i0[1], i1[2])[c], f[0]);
			const float c11 = lerp(at(i0[0], i1[1], i1[2])[c], at(i1[0], i1[1], i1[2])[c], f[0]);
			out[c] = lerp(lerp(c00, c10, f[1]), lerp(c01, c11, f[1]), f[2]);
		}

		return out;
	}

	std::shared_ptr<const ColorLut> ParseCubeLut(std::string_view text, std::string* error)
	{
		auto lut = std::make_shared<ColorLut>();
		std::istringstream in{ std::string(text) };
		std::string line;

		while (std::getline(in, line))
		{
			if (const auto hash = line.find('#'); hash != std::string::npos)
			{
				line.resize(hash);
			}

			std::istringstream words(line);
			std::string first;

			if (!(words >> first))
			{
				continue;
			}

			if (first == "TITLE")
			{
				continue;
			}

			if (first == "LUT_1D_SIZE")
			{
				Fail(error, "1D LUTs are not supported");
				return nullptr;
			}

			if (first == "LUT_3D_SIZE")
			{
				int size = 0;

				if (!(words >> size) || size < 2 || size > 65)
				{
					Fail(error, "LUT_3D_SIZE must be 2..65");
					return nullptr;
				}

				lut->Size = static_cast<std::uint32_t>(size);
				lut->Data.reserve(std::size_t(size) * size * size);
				continue;
			}

			if (first == "DOMAIN_MIN" || first == "DOMAIN_MAX")
			{
				auto& domain = first == "DOMAIN_MIN" ? lut->DomainMin : lut->DomainMax;

				if (!(words >> domain[0] >> domain[1] >> domain[2]))
				{
					Fail(error, first + " needs three numbers");
					return nullptr;
				}

				continue;
			}

			std::array<float, 3> rgb{};
			std::istringstream values(line);

			if (!(values >> rgb[0] >> rgb[1] >> rgb[2]) || !std::isfinite(rgb[0]) || !std::isfinite(rgb[1]) || !std::isfinite(rgb[2]))
			{
				Fail(error, "unexpected line '" + line + "'");
				return nullptr;
			}

			lut->Data.push_back(rgb);
		}

		if (lut->Size == 0 || lut->Data.size() != std::size_t(lut->Size) * lut->Size * lut->Size)
		{
			Fail(error, "expected LUT_3D_SIZE and size^3 entries");
			return nullptr;
		}

		return lut;
	}

	std::shared_ptr<const ColorLut> LoadCubeLut(const std::filesystem::path& path, std::string* error)
	{
		std::ifstream file(path, std::ios::binary);

		if (!file)
		{
			Fail(error, "cannot open " + path.string());
			return nullptr;
		}

		std::ostringstream text;
		text << file.rdbuf();
		return ParseCubeLut(text.str(), error);
	}

	std::shared_ptr<const ColorLut> IdentityLut(std::uint32_t size)
	{
		auto lut = std::make_shared<ColorLut>();
		lut->Size = std::clamp(size, 2u, 65u);
		const float scale = 1.0f / float(lut->Size - 1);

		for (std::uint32_t b = 0; b < lut->Size; ++b)
		{
			for (std::uint32_t g = 0; g < lut->Size; ++g)
			{
				for (std::uint32_t r = 0; r < lut->Size; ++r)
				{
					lut->Data.push_back({ float(r) * scale, float(g) * scale, float(b) * scale });
				}
			}
		}

		return lut;
	}

	GpuScreenGrade BuildScreenGrade(const RenderSettings::ColorGradeSettings& g)
	{
		GpuScreenGrade p{};
		const bool lut = g.Lut && g.LutBlend > 0.0f && g.Lut->Size >= 2;

		for (int c = 0; c < 3; ++c)
		{
			p.Lift[c] = g.Lift[c] + g.LiftMaster;
			p.InvGamma[c] = 1.0f / std::max(g.Gamma[c] * g.GammaMaster, 0.01f);
			p.Gain[c] = g.Gain[c] * g.GainMaster;
			p.Shadow[c] = g.ShadowTint[c];
			p.Mid[c] = g.MidTint[c];
			p.High[c] = g.HighlightTint[c];
		}

		const auto wb = Swim::Render::Post::WhiteBalanceMatrix(g.Temperature, g.Tint);

		for (int r = 0; r < 3; ++r)
		{
			for (int c = 0; c < 3; ++c)
			{
				p.WhiteBalance[r * 4 + c] = wb[r * 3 + c];
			}
		}

		p.Tone[0] = g.Saturation;
		p.Tone[1] = g.Vibrance;
		p.Tone[2] = g.Contrast;
		p.Tone[3] = g.Pivot;
		p.Misc[0] = g.Shoulder;
		p.Misc[1] = lut ? g.LutBlend : 0.0f;
		p.Misc[2] = lut ? float(g.Lut->Size) : 0.0f;
		p.Misc[3] = g.Grain;

		for (int c = 0; c < 3; ++c)
		{
			p.LutMin[c] = lut ? g.Lut->DomainMin[c] : 0.0f;
			p.LutMax[c] = lut ? g.Lut->DomainMax[c] : 1.0f;
		}

		p.Misc2[0] = g.Sharpen;
		p.Misc2[1] = float(g.GrainSeed % 65536u);
		p.Misc2[2] = std::max(g.RetroPixel, 1.0f);
		p.Misc2[3] = g.Scanlines;
		p.Counts[3] = g.ColorLevels;
		p.Misc3[0] = std::max(g.Downscale, 1.0f);
		p.Misc3[1] = g.Composite;
		p.Misc3[2] = g.Crisp;
		p.Misc3[3] = g.PhosphorMask;
		p.Misc4[0] = g.Curve;
		p.Misc4[1] = g.DotCrawl;
		p.Misc4[2] = g.ScanPitch;
		p.Counts[0] = (g.IsNeutral() ? 0u : ScreenGradeColorFlag) | (lut ? ScreenGradeLutFlag : 0u);
		return p;
	}

	std::array<float, 3> ApplyColorGrade(const GpuScreenGrade& p, const ColorLut* lut, const std::array<float, 3>& linear)
	{
		if ((p.Counts[0] & ScreenGradeColorFlag) == 0)
		{
			return linear;
		}

		Float3 c = linear;
		// White balance.
		Float3 w{};

		for (int r = 0; r < 3; ++r)
		{
			w[r] = p.WhiteBalance[r * 4] * c[0] + p.WhiteBalance[r * 4 + 1] * c[1] + p.WhiteBalance[r * 4 + 2] * c[2];
		}

		c = w;

		// Lift, gain, gamma.
		for (int i = 0; i < 3; ++i)
		{
			const float lifted = c[i] + p.Lift[i] * (1.0f - c[i]);
			c[i] = std::pow(std::max(lifted * p.Gain[i], 0.0f), p.InvGamma[i]);
		}

		// Contrast around the pivot.
		const float pivot = p.Tone[3];

		for (float& v : c)
		{
			v = v > 0.0f ? pivot * std::pow(v / pivot, p.Tone[2]) : 0.0f;
		}

		// Saturation and vibrance.
		const float luma = Luma(c);
		const float chroma = std::clamp(std::max({ c[0], c[1], c[2] }) - std::min({ c[0], c[1], c[2] }), 0.0f, 1.0f);
		const float saturation = p.Tone[0] * (1.0f + p.Tone[1] * (1.0f - chroma));

		for (float& v : c)
		{
			v = std::max(luma + (v - luma) * saturation, 0.0f);
		}

		// Split toning by luminance.
		const float l = std::clamp(Luma(c), 0.0f, 1.0f);
		const float ws = (1.0f - l) * (1.0f - l);
		const float wh = l * l;
		const float wm = std::max(1.0f - ws - wh, 0.0f);

		for (int i = 0; i < 3; ++i)
		{
			c[i] = std::max(c[i] + p.Shadow[i] * ws + p.Mid[i] * wm + p.High[i] * wh, 0.0f);
		}

		// The LUT on the display encoding.
		if ((p.Counts[0] & ScreenGradeLutFlag) != 0 && lut)
		{
			const Float3 encoded{ LinearToSrgb(c[0]), LinearToSrgb(c[1]), LinearToSrgb(c[2]) };
			const Float3 mapped = lut->Sample(encoded);

			for (int i = 0; i < 3; ++i)
			{
				c[i] += (SrgbToLinear(mapped[i]) - c[i]) * p.Misc[1];
			}
		}

		// Highlight roll-off by the brightest channel.
		const float shoulder = p.Misc[0];

		if (shoulder > 0.0f)
		{
			const float knee = 1.0f - shoulder;
			const float m = std::max({ c[0], c[1], c[2] });

			if (m > knee)
			{
				const float span = 1.0f - knee;
				const float rolled = knee + span * (1.0f - std::exp(-(m - knee) / span));

				for (float& v : c)
				{
					v *= rolled / m;
				}
			}
		}

		return c;
	}

	void BuildSparkSegments(const RenderSettings::ScreenSparkBurst& burst, std::array<float, 2> origin, std::uint32_t width,
		std::uint32_t height, std::vector<GpuSparkSegment>& out)
	{
		(void)width;
		const float h = float(height);
		const std::uint32_t count = std::min(burst.Count, 128u);
		const float age = burst.Age;

		if (!(age >= 0.0f) || !(burst.Lifetime > 0.0f) || !(burst.Strength > 0.0f))
		{
			return;
		}

		constexpr float Tail = 0.035f; // Seconds of motion each streak shows.
		const float widthPx = std::max(burst.Width * h / 1080.0f, 0.5f);

		for (std::uint32_t i = 0; i < count && out.size() < MaxScreenSparks; ++i)
		{
			const float life = burst.Lifetime * (0.5f + 0.5f * Unit(burst.Seed, i, 2));

			if (age >= life)
			{
				continue;
			}

			const float angle = (burst.Direction + (Unit(burst.Seed, i, 0) - 0.5f) * burst.Spread) * 0.017453292f;
			const float speed = burst.Speed * h * (0.35f + 0.65f * Unit(burst.Seed, i, 1));
			const float vx = std::cos(angle) * speed;
			const float vy = -std::sin(angle) * speed; // Screen y grows downward.
			const float g = burst.Gravity * h;
			const auto at = [&](float t)
			{
				t = std::max(t, 0.0f);
				return std::array<float, 2>{ origin[0] + vx * t, origin[1] + vy * t + 0.5f * g * t * t };
			};
			const auto head = at(age);
			const auto tail = at(age - Tail);
			const float u = age / life;
			const float fade = (1.0f - u * u) * burst.Strength;
			GpuSparkSegment s{};
			s.Points[0] = tail[0];
			s.Points[1] = tail[1];
			s.Points[2] = head[0];
			s.Points[3] = head[1];

			for (int c = 0; c < 3; ++c)
			{
				s.Color[c] = (burst.ColorStart[c] + (burst.ColorEnd[c] - burst.ColorStart[c]) * u) * fade;
			}

			s.Color[3] = widthPx;
			out.push_back(s);
		}
	}

} // namespace Engine
