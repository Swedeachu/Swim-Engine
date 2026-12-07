#include "Game/Racing/TrackMap.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

namespace Game::Racing
{

	glm::vec2 TrackMapTransform::ToPixel(const glm::vec3& world) const
	{
		return (glm::vec2(world.x, world.z) - Min) * Scale;
	}

	TrackMapTransform MakeTrackMapTransform(const Track& track, int size)
	{
		glm::vec2 lo(std::numeric_limits<float>::max());
		glm::vec2 hi(-std::numeric_limits<float>::max());

		for (int p = 0; p < track.GetPathCount(); ++p)
		{
			for (const auto& sample : track.GetPath(p).Samples)
			{
				lo = glm::min(lo, glm::vec2(sample.Position.x, sample.Position.z) - sample.HalfWidth);
				hi = glm::max(hi, glm::vec2(sample.Position.x, sample.Position.z) + sample.HalfWidth);
			}
		}

		const float margin = 0.06f;
		const glm::vec2 extent = hi - lo;
		const float side = std::max(extent.x, extent.y) * (1.0f + margin * 2.0f);
		TrackMapTransform transform;
		transform.Size = size;
		transform.Scale = static_cast<float>(size) / side;
		// Centred.
		transform.Min = (lo + hi) * 0.5f - glm::vec2(side * 0.5f);
		return transform;
	}

	namespace
	{

		struct Canvas
		{
			TrackImage& Image;

			void Blend(int x, int y, const glm::vec4& color)
			{
				if (x < 0 || y < 0 || x >= Image.Width || y >= Image.Height)
				{
					return;
				}

				auto* p = &Image.Rgba[static_cast<std::size_t>((y * Image.Width + x) * 4)];
				const float a = color.a;
				const float da = static_cast<float>(p[3]) / 255.0f;
				const float outA = a + da * (1.0f - a);

				for (int c = 0; c < 3; ++c)
				{
					const float dst = static_cast<float>(p[c]) / 255.0f;
					const float value = outA > 0.0f ? (color[c] * a + dst * da * (1.0f - a)) / outA : 0.0f;
					p[c] = static_cast<std::uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
				}

				p[3] = static_cast<std::uint8_t>(std::clamp(outA, 0.0f, 1.0f) * 255.0f + 0.5f);
			}

			// A thick antialiased segment.
			void Line(glm::vec2 a, glm::vec2 b, float width, const glm::vec4& color)
			{
				const glm::vec2 lo = glm::floor(glm::min(a, b) - width);
				const glm::vec2 hi = glm::ceil(glm::max(a, b) + width);
				const glm::vec2 ab = b - a;
				const float length2 = std::max(glm::dot(ab, ab), 1e-6f);

				for (int y = static_cast<int>(lo.y); y <= static_cast<int>(hi.y); ++y)
				{
					for (int x = static_cast<int>(lo.x); x <= static_cast<int>(hi.x); ++x)
					{
						const glm::vec2 p(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);
						const float t = std::clamp(glm::dot(p - a, ab) / length2, 0.0f, 1.0f);
						const float d = glm::length(p - (a + ab * t));
						const float coverage = std::clamp(width * 0.5f - d + 0.5f, 0.0f, 1.0f);

						if (coverage > 0.0f)
						{
							Blend(x, y, glm::vec4(glm::vec3(color), color.a * coverage));
						}
					}
				}
			}
		};

		glm::vec3 SpeedColor(float speed)
		{
			// Red for slow corners through yellow to green for flat-out.
			const float t = std::clamp((speed - 20.0f) / 70.0f, 0.0f, 1.0f);
			return t < 0.5f ? glm::mix(glm::vec3(1.0f, 0.1f, 0.05f), glm::vec3(1.0f, 0.9f, 0.1f), t * 2.0f)
							: glm::mix(glm::vec3(1.0f, 0.9f, 0.1f), glm::vec3(0.1f, 1.0f, 0.3f), t * 2.0f - 1.0f);
		}

	} // namespace

	TrackImage RenderTrackMap(const Track& track, const TrackMapOptions& options)
	{
		TrackImage image;
		image.Width = image.Height = options.Size;
		image.Rgba.assign(static_cast<std::size_t>(options.Size * options.Size * 4), 0);
		Canvas canvas{ image };
		const auto transform = MakeTrackMapTransform(track, options.Size);
		const auto& theme = track.GetTheme();

		if (options.Background)
		{
			const glm::vec3 ground = theme.Ground * 0.35f + glm::vec3(0.02f, 0.03f, 0.05f);

			for (int y = 0; y < options.Size; ++y)
			{
				for (int x = 0; x < options.Size; ++x)
				{
					auto* p = &image.Rgba[static_cast<std::size_t>((y * options.Size + x) * 4)];
					const float vignette = 1.0f - 0.35f * glm::length(glm::vec2(x, y) / static_cast<float>(options.Size) - 0.5f);
					p[0] = static_cast<std::uint8_t>(std::clamp(ground.r * vignette, 0.0f, 1.0f) * 255.0f);
					p[1] = static_cast<std::uint8_t>(std::clamp(ground.g * vignette, 0.0f, 1.0f) * 255.0f);
					p[2] = static_cast<std::uint8_t>(std::clamp(ground.b * vignette, 0.0f, 1.0f) * 255.0f);
					p[3] = 255;
				}
			}
		}

		const auto drawPath = [&](int pathIndex, float widthScale, const glm::vec4& color)
		{
			const auto& path = track.GetPath(pathIndex);
			const std::size_t n = path.Samples.size();
			const std::size_t segments = path.Closed ? n : n - 1;

			for (std::size_t i = 0; i < segments; ++i)
			{
				const auto& a = path.Samples[i];
				const auto& b = path.Samples[(i + 1) % n];
				const float width = std::max(2.0f, a.HalfWidth * 2.0f * transform.Scale * widthScale * options.RoadScale);
				glm::vec4 c = color;

				if (options.Details && (a.Flags & TrackTunnel))
				{
					c = glm::vec4(glm::vec3(color) * 0.55f, color.a);
				}

				canvas.Line(transform.ToPixel(a.Position), transform.ToPixel(b.Position), width, c);
			}
		};

		// Outlines first, then the roads, then the details.
		for (int p = track.GetPathCount() - 1; p >= 0; --p)
		{
			drawPath(p, 1.0f, glm::vec4(0.02f, 0.02f, 0.03f, 0.9f));
		}

		for (int p = track.GetPathCount() - 1; p >= 1; --p)
		{
			drawPath(p, 0.8f, glm::vec4(1.0f, 0.55f, 0.1f, 1.0f));
		}

		drawPath(0, 0.8f, glm::vec4(0.88f, 0.9f, 0.95f, 1.0f));

		if (options.RacingLine)
		{
			for (int p = 0; p < track.GetPathCount(); ++p)
			{
				const auto& path = track.GetPath(p);
				const std::size_t n = path.Samples.size();
				const std::size_t segments = path.Closed ? n : n - 1;

				for (std::size_t i = 0; i < segments; ++i)
				{
					const auto& a = path.Samples[i];
					const auto& b = path.Samples[(i + 1) % n];
					const glm::vec3 pa = a.Position + a.Right * a.RacingOffset;
					const glm::vec3 pb = b.Position + b.Right * b.RacingOffset;
					canvas.Line(transform.ToPixel(pa), transform.ToPixel(pb), std::max(1.2f, options.Size / 500.0f),
						glm::vec4(SpeedColor(a.MaxSpeed), 1.0f));
				}
			}
		}

		if (options.Details)
		{
			const auto& main = track.Main();
			const auto& start = main.Samples[0];
			const float half = start.HalfWidth * transform.Scale * options.RoadScale;
			const glm::vec2 centre = transform.ToPixel(start.Position);
			const glm::vec2 across = glm::normalize(glm::vec2(start.Right.x, start.Right.z));
			canvas.Line(centre - across * half, centre + across * half, std::max(2.0f, options.Size / 160.0f), glm::vec4(1.0f, 0.15f, 0.1f, 1.0f));

			for (const auto& sample : main.Samples)
			{
				if (sample.Flags & TrackJump)
				{
					const glm::vec2 c = transform.ToPixel(sample.Position);
					const glm::vec2 a = glm::normalize(glm::vec2(sample.Right.x, sample.Right.z)) * sample.HalfWidth * transform.Scale;
					canvas.Line(c - a, c + a, std::max(2.0f, options.Size / 220.0f), glm::vec4(1.0f, 0.85f, 0.0f, 1.0f));
				}
			}
		}

		return image;
	}

	bool WritePpm(const TrackImage& image, const char* path)
	{
		std::FILE* file = nullptr;
#ifdef _MSC_VER
		if (fopen_s(&file, path, "wb") != 0)
		{
			file = nullptr;
		}
#else
		file = std::fopen(path, "wb");
#endif

		if (!file)
		{
			return false;
		}

		std::fprintf(file, "P6\n%d %d\n255\n", image.Width, image.Height);

		for (std::size_t i = 0; i < image.Rgba.size(); i += 4)
		{
			std::fwrite(&image.Rgba[i], 1, 3, file);
		}

		std::fclose(file);
		return true;
	}

} // namespace Game::Racing
