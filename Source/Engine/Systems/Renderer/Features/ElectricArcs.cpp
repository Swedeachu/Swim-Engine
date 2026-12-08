#include "Engine/Systems/Renderer/Features/ElectricArcs.h"

#include <algorithm>
#include <cmath>
#include <random>
#include <span>

#include <glm/glm.hpp>

namespace Engine
{

	namespace
	{

		glm::vec3 ToGlm3(const std::array<float, 3>& v)
		{
			return { v[0], v[1], v[2] };
		}

		glm::vec3 Unit(const glm::vec3& v, const glm::vec3& fallback)
		{
			const float length = glm::length(v);
			return length > 1.0e-6f ? v / length : fallback;
		}

		// Two unit vectors perpendicular to d and to each other.
		void Basis(const glm::vec3& d, glm::vec3& e1, glm::vec3& e2)
		{
			const glm::vec3 reference = std::abs(d.y) < 0.9f ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
			e1 = Unit(glm::cross(d, reference), glm::vec3(1.0f, 0.0f, 0.0f));
			e2 = glm::cross(d, e1);
		}

		struct Generator
		{
			std::minstd_rand Random;

			float Uniform(float low, float high) { return std::uniform_real_distribution<float>(low, high)(Random); }

			// Midpoint displacement: each pass splits every segment and pushes its middle sideways
			// by a share of its length (less each pass, so it is jagged at every scale without
			// fraying). The ends stay put.
			std::vector<glm::vec3> Channel(const glm::vec3& start, const glm::vec3& end, int passes, float jaggedness)
			{
				std::vector<glm::vec3> points{ start, end };
				float share = jaggedness;

				for (int pass = 0; pass < passes; ++pass)
				{
					std::vector<glm::vec3> next;
					next.reserve(points.size() * 2);

					for (std::size_t i = 0; i + 1 < points.size(); ++i)
					{
						const glm::vec3 d = points[i + 1] - points[i];
						glm::vec3 e1;
						glm::vec3 e2;
						Basis(Unit(d, glm::vec3(0.0f, 1.0f, 0.0f)), e1, e2);
						const float extent = glm::length(d) * share;
						next.push_back(points[i]);
						next.push_back((points[i] + points[i + 1]) * 0.5f + e1 * Uniform(-extent, extent) + e2 * Uniform(-extent, extent));
					}

					next.push_back(points.back());
					points = std::move(next);
					share *= 0.82f;
				}

				return points;
			}
		};

		std::uint32_t Mix(std::uint32_t a, std::uint32_t b)
		{
			std::uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u + (a << 6) + (a >> 2));
			h ^= h >> 16;
			h *= 0x85EBCA6Bu;
			h ^= h >> 13;
			return h;
		}

	} // namespace

	void ElectricArcs::Draw(const Arc& arc)
	{
		if (pending.size() < 512)
		{
			pending.push_back(arc);
		}
	}

	void ElectricArcs::Build(const Arc& arc, float time)
	{
		const glm::vec3 start = ToGlm3(arc.Start);
		const glm::vec3 end = ToGlm3(arc.End);
		const float length = glm::distance(start, end);
		const float width = std::max(arc.Width, 0.001f);

		if (length < 1.0e-3f || arc.Intensity <= 0.0f)
		{
			return;
		}

		// A new shape each tick of the arc's rate, the same shape all through the tick.
		const auto tick = static_cast<std::uint32_t>(std::floor(time * std::clamp(arc.Rate, 1.0f, 120.0f)));
		Generator generator{ std::minstd_rand(Mix(arc.Seed, tick) | 1u) };
		// Brightness jumps between shapes, and now and then the arc all but drops out.
		const float flicker = std::clamp(Settings.Flicker, 0.0f, 1.0f);
		float intensity = arc.Intensity * (1.0f - flicker + flicker * generator.Uniform(0.35f, 1.25f));

		if (generator.Uniform(0.0f, 1.0f) < 0.12f * flicker)
		{
			intensity *= 0.2f;
		}

		const int passes = std::clamp(int(std::log2(std::max(length / (width * 4.0f), 1.0f))), 2, 6);
		const std::array<float, 4> colour{ arc.Color[0], arc.Color[1], arc.Color[2], 0.0f };
		const auto emit = [&](const std::vector<glm::vec3>& points, float w, float bright)
		{
			for (std::size_t i = 0; i + 1 < points.size(); ++i)
			{
				// The channel thins toward its far end.
				const float taper = 1.0f - 0.45f * float(i) / float(points.size() - 1);
				upload.push_back({ points[i].x, points[i].y, points[i].z, w * taper });
				upload.push_back({ points[i + 1].x, points[i + 1].y, points[i + 1].z, bright });
				upload.push_back(colour);
			}
		};

		const std::vector<glm::vec3> channel = generator.Channel(start, end, passes, std::clamp(arc.Jaggedness, 0.0f, 0.5f));
		emit(channel, width, intensity);

		// Forks: short, thinner, dimmer, splitting off the channel and dying in the air.
		const float branching = std::clamp(arc.Branching, 0.0f, 1.0f);

		for (std::size_t i = 1; i + 1 < channel.size(); ++i)
		{
			if (generator.Uniform(0.0f, 1.0f) > branching * 0.22f)
			{
				continue;
			}

			const glm::vec3 along = Unit(channel[i + 1] - channel[i], glm::vec3(0.0f, 1.0f, 0.0f));
			glm::vec3 e1;
			glm::vec3 e2;
			Basis(along, e1, e2);
			const glm::vec3 direction = Unit(along + e1 * generator.Uniform(-1.0f, 1.0f) + e2 * generator.Uniform(-1.0f, 1.0f), along);
			const float reach = length * generator.Uniform(0.12f, 0.35f);
			emit(generator.Channel(channel[i], channel[i] + direction * reach, std::max(passes - 2, 1), 0.3f), width * 0.5f, intensity * 0.55f);
		}
	}

	std::uint32_t ElectricArcs::GetGeometryPasses() const
	{
		return RenderGeometryPassBit(RenderGeometryPass::Transparent);
	}

	RenderGeometryResources ElectricArcs::PrepareGeometry(RenderFeatureContext& context)
	{
		upload.clear();
		const float time = context.View().Time;

		for (const Arc& arc : pending)
		{
			Build(arc, time);
		}

		pending.clear();
		segmentCount = static_cast<std::uint32_t>(upload.size() / 3);

		if (segmentCount == 0)
		{
			return {};
		}

		segments = context.Graph().CreateUpload(std::as_bytes(std::span(upload)), "Electric arc segments", Swim::Rhi::BufferUsage::Storage, 16);
		return { { segments }, {}, {} };
	}

	void ElectricArcs::DrawGeometry(RenderFeatureDrawContext& context)
	{
		if (segmentCount == 0 || context.Pass() != RenderGeometryPass::Transparent)
		{
			return;
		}

		struct Constants
		{
			std::array<float, 4> Params; // x: radiance, y: glow width, z: glow intensity, w: core sharpness.
		} constants{};

		constants.Params = { std::max(Settings.Radiance, 0.0f), std::max(Settings.GlowWidth, 1.0f), std::max(Settings.GlowIntensity, 0.0f),
			std::max(Settings.CoreSharpness, 0.1f) };
		context.Program("ElectricArcs").Buffer("Segments", segments).Constants(constants).Draw(segmentCount * 6);
	}

} // namespace Engine
