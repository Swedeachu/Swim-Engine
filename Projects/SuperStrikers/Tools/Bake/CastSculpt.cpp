#include "Tools/Bake/CastSculpt.h"

#include "Tools/Bake/CastField.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace SuperStrikers::Art
{

	namespace
	{

		float Hash(int x, int y, int z)
		{
			std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u + static_cast<std::uint32_t>(y) * 668265263u + static_cast<std::uint32_t>(z) * 2246822519u;
			h = (h ^ (h >> 13)) * 1274126177u;
			h ^= h >> 16;
			return static_cast<float>(h & 0xffffffu) * (1.0f / 16777215.0f);
		}

		float Ease(float t) { return t * t * (3.0f - 2.0f * t); }

		// Smooth through four values, never past them.
		float Through(float y0, float y1, float y2, float y3, float h0, float h1, float h2, float t)
		{
			const float d = (y2 - y1) / h1;
			const float before = (y1 - y0) / h0;
			const float after = (y3 - y2) / h2;
			const float m1 = before * d <= 0.0f ? 0.0f : 2.0f * before * d / (before + d);
			const float m2 = after * d <= 0.0f ? 0.0f : 2.0f * after * d / (after + d);
			const float t2 = t * t;
			const float t3 = t2 * t;
			return (2.0f * t3 - 3.0f * t2 + 1.0f) * y1 + (t3 - 2.0f * t2 + t) * h1 * m1 + (3.0f * t2 - 2.0f * t3) * y2 + (t3 - t2) * h1 * m2;
		}

		// A hull's section at height y: half widths, middle, and which stops it lies between.
		struct Section
		{
			float W, D, X, Z;
			int From;
			float Share;
		};

		Section SectionAt(const std::vector<Stop>& s, float y)
		{
			const int last = static_cast<int>(s.size()) - 1;
			int k = 0;

			while (k < last - 1 && y > s[static_cast<std::size_t>(k + 1)].At.y)
			{
				++k;
			}

			const Stop& b = s[static_cast<std::size_t>(k)];
			const Stop& c = s[static_cast<std::size_t>(k + 1)];
			const Stop& a = s[static_cast<std::size_t>(std::max(k - 1, 0))];
			const Stop& d = s[static_cast<std::size_t>(std::min(k + 2, last))];
			const float h1 = std::max(c.At.y - b.At.y, 1.0e-4f);
			const float h0 = k > 0 ? std::max(b.At.y - a.At.y, 1.0e-4f) : h1;
			const float h2 = k + 2 <= last ? std::max(d.At.y - c.At.y, 1.0e-4f) : h1;
			const float t = std::clamp((y - b.At.y) / h1, 0.0f, 1.0f);
			const auto at = [&](float p0, float p1, float p2, float p3) { return Through(k > 0 ? p0 : p1 - (p2 - p1), p1, p2, k + 2 <= last ? p3 : p2 + (p2 - p1), h0, h1, h2, t); };
			return { at(a.R, b.R, c.R, d.R), at(a.Deep, b.Deep, c.Deep, d.Deep), at(a.At.x, b.At.x, c.At.x, d.At.x), at(a.At.z, b.At.z, c.At.z, d.At.z), k, t };
		}

		float Rough(const Solid& solid, const glm::vec3& q)
		{
			const float f = solid.Often * 10.0f;

			switch (solid.Rough)
			{
			case Relief::Folds:
			{
				const float around = std::atan2(q.x, q.z);
				const float n = Noise({ std::cos(around) * 1.3f + q.y * f * 0.22f + 7.0f, q.y * f + std::sin(around + 0.7f) * 1.25f, std::sin(around) * 0.8f + 3.0f });
				const float ridge = 1.0f - std::abs(2.0f * n - 1.0f);
				return ridge * ridge - 0.4f;
			}
			case Relief::Drape:
			{
				const float n = Noise({ q.x * f + Noise(q * 4.0f) * 0.8f, q.y * f * 0.13f + 5.0f, q.z * f });
				const float ridge = 1.0f - std::abs(2.0f * n - 1.0f);
				return ridge * ridge - 0.4f;
			}
			case Relief::Tufts:
			{
				const glm::vec3 bent(q.x * f + Noise(q * 7.0f) * 1.5f, q.y * f * 0.33f + Noise({ q.x * f, 3.0f, q.z * f }) * 1.7f, q.z * f);
				const float n = Noise(bent);
				return (n * n - 0.3f) * 1.1f + (Noise(bent * 2.3f + 9.0f) - 0.5f) * 0.35f;
			}
			case Relief::Lumps:
				return Cloud(q * f, 3) * 1.6f - 0.8f;
			case Relief::Dents:
			{
				const float n = Noise(q * f);
				return n < 0.45f ? -(0.45f - n) * 2.0f : 0.0f;
			}
			default:
				return 0.0f;
			}
		}

		float RawDistance(const Solid& s, const glm::vec3& q, float* along, int* piece)
		{
			switch (s.What)
			{
			case Solid::Kind::Ball:
			{
				const float k0 = glm::length(q / s.A);
				const float k1 = glm::length(q / (s.A * s.A));
				return k1 > 1.0e-6f ? k0 * (k0 - 1.0f) / k1 : -std::min({ s.A.x, s.A.y, s.A.z });
			}
			case Solid::Kind::Rod:
			{
				const glm::vec3 d = s.B - s.A;
				const float t = std::clamp(glm::dot(q - s.A, d) / std::max(glm::dot(d, d), 1.0e-8f), 0.0f, 1.0f);
				return glm::length(q - s.A - d * t) - glm::mix(s.Ra, s.Rb, t);
			}
			case Solid::Kind::Slab:
			{
				const glm::vec3 o = glm::abs(q) - s.A + glm::vec3(s.Ra);
				return glm::length(glm::max(o, glm::vec3(0.0f))) + std::min(std::max({ o.x, o.y, o.z }), 0.0f) - s.Ra;
			}
			case Solid::Kind::Disc:
			{
				const float x = std::sqrt(q.x * q.x + q.z * q.z) - s.Ra + s.Rb;
				const float y = std::abs(q.y) - s.A.y + s.Rb;
				const float ox = std::max(x, 0.0f);
				const float oy = std::max(y, 0.0f);
				return std::sqrt(ox * ox + oy * oy) + std::min(std::max(x, y), 0.0f) - s.Rb;
			}
			case Solid::Kind::Ring:
			{
				const float x = std::sqrt(q.x * q.x + q.z * q.z) - s.Ra;
				const float y = q.y / s.A.y;
				return (std::sqrt(x * x + y * y) - s.Rb) * std::min(s.A.y, 1.0f);
			}
			case Solid::Kind::Tube:
			{
				float best = 1.0e9f;

				for (std::size_t i = 0; i + 1 < s.Stops.size(); ++i)
				{
					const Stop& a = s.Stops[i];
					const Stop& b = s.Stops[i + 1];
					const glm::vec3 d = b.At - a.At;
					const float t = std::clamp(glm::dot(q - a.At, d) / std::max(glm::dot(d, d), 1.0e-8f), 0.0f, 1.0f);
					const glm::vec3 off = q - a.At - d * t;
					const float here = std::sqrt(glm::dot(off, off)) - glm::mix(a.R, b.R, t);

					if (here < best)
					{
						best = here;

						if (along)
						{
							*along = glm::mix(s.Along[i], s.Along[i + 1], t);
						}
					}
				}

				return best;
			}
			case Solid::Kind::Hull:
			{
				const float y0 = s.Stops.front().At.y;
				const float y1 = s.Stops.back().At.y;
				const float y = std::clamp(q.y, y0, y1);
				const Section c = SectionAt(s.Stops, y);

				if (along)
				{
					*along = c.Share;
					*piece = c.From;
				}

				const float w = std::max(c.W, 1.0e-3f);
				const float d = std::max(c.D, 1.0e-3f);
				const float x = std::max(std::abs(q.x - c.X), 1.0e-5f);
				const float z = std::max(std::abs(q.z - c.Z), 1.0e-5f);
				float side;

				if (s.Ra < 2.05f)
				{
					const glm::vec2 u(x / w, z / d);
					const float k0 = glm::length(u);
					const float k1 = glm::length(glm::vec2(u.x / w, u.y / d));
					side = k0 * (k0 - 1.0f) / std::max(k1, 1.0e-5f);
				}
				else
				{
					const float a = std::pow(x / w, s.Ra);
					const float b = std::pow(z / d, s.Ra);
					const float n = std::pow(a + b, 1.0f / s.Ra);
					const float slope = std::sqrt((a / x) * (a / x) + (b / z) * (b / z));
					side = (n - 1.0f) * std::pow(n, s.Ra - 1.0f) / std::max(slope, 1.0e-4f);
				}

				side = std::max(side, -std::min(w, d)) * 0.93f;
				const float end = std::abs(q.y - y);

				if (s.Rb > 0.0f) // A shell, open at both ends.
				{
					side = std::abs(side + s.Rb) - s.Rb;
				}
				else if (end <= 0.0f)
				{
					// Rounded where it closes.
					side = std::max(side, std::max(y0 - q.y, q.y - y1));
				}

				return end > 0.0f ? std::sqrt(end * end + std::max(side, 0.0f) * std::max(side, 0.0f)) : side;
			}
			case Solid::Kind::Blade:
			{
				const float length = s.A.y;
				const float t = std::clamp(q.y / length, 0.0f, 1.0f);
				const float round = std::sqrt(std::max(1.0f - std::pow(t, 5.0f), 0.0f)) * std::sqrt(std::min((t + 0.02f) * 9.0f, 1.0f));
				const float wide = std::max(glm::mix(s.Ra, s.Rb, t) * round, 1.0e-3f);
				const float x = std::abs(q.x);
				const float u = std::min(x / wide, 1.0f);
				const float thick = s.A.z * (1.0f - 0.75f * u * u) * (1.0f - 0.45f * t);
				const float z = std::abs(q.z - s.A.x * t * t);
				const glm::vec3 out(std::max(x - wide, 0.0f), std::max(std::max(-q.y, q.y - length), 0.0f), std::max(z - thick, 0.0f));
				const float d = glm::length(out);
				return (d > 0.0f ? d : std::max(z - thick, x - wide)) * 0.85f;
			}
			}

			return 1.0e9f;
		}

	} // namespace

	float Noise(const glm::vec3& p)
	{
		const glm::vec3 whole = glm::floor(p);
		const int x = static_cast<int>(whole.x);
		const int y = static_cast<int>(whole.y);
		const int z = static_cast<int>(whole.z);
		const float fx = Ease(p.x - whole.x);
		const float fy = Ease(p.y - whole.y);
		const float fz = Ease(p.z - whole.z);
		const auto plane = [&](int k)
		{
			const float a = Hash(x, y, k);
			const float b = Hash(x + 1, y, k);
			const float c = Hash(x, y + 1, k);
			const float d = Hash(x + 1, y + 1, k);
			return glm::mix(glm::mix(a, b, fx), glm::mix(c, d, fx), fy);
		};
		return glm::mix(plane(z), plane(z + 1), fz);
	}

	float Cloud(const glm::vec3& p, int octaves)
	{
		float sum = 0.0f;
		float weight = 0.5f;
		float total = 0.0f;
		glm::vec3 q = p;

		for (int i = 0; i < octaves; ++i)
		{
			sum += Noise(q) * weight;
			total += weight;
			weight *= 0.5f;
			q = q * 2.03f + glm::vec3(17.3f, 5.1f, 9.7f);
		}

		return sum / total;
	}

	glm::mat3 Tilt(float x, float y, float z) { return glm::mat3_cast(AboutX(x) * AboutY(y) * AboutZ(z)); }

	float SolidDistance(const Solid& solid, const glm::vec3& p, glm::vec3* own)
	{
		const glm::vec3 there(solid.Flip ? -p.x : p.x, p.y, p.z);
		const glm::vec3 q = solid.Back * (there - solid.At);

		if (own)
		{
			*own = q;
		}

		const float d = RawDistance(solid, q, nullptr, nullptr);

		// A shell is moved on both its sides at once, so folds that go in would wear it through: mostly out.
		if (solid.What == Solid::Kind::Hull && solid.Rb > 0.0f && std::abs(d) <= solid.Amount * 4.0f + 0.03f && solid.Rough != Relief::None)
		{
			return d - solid.Amount * (0.6f * Rough(solid, q) + 0.35f);
		}

		// The roughness only matters near the skin.
		return solid.Rough == Relief::None || std::abs(d) > solid.Amount * 4.0f + 0.03f ? d : d - solid.Amount * Rough(solid, q);
	}

	Bond SolidBond(const Solid& solid, const glm::vec3& p)
	{
		if (solid.Stops.empty())
		{
			return { solid.Bone, solid.Bone, 0.0f };
		}

		const glm::vec3 there(solid.Flip ? -p.x : p.x, p.y, p.z);
		const glm::vec3 q = solid.Back * (there - solid.At);
		float along = 0.0f;
		int piece = 0;
		RawDistance(solid, q, &along, &piece);

		if (solid.What == Solid::Kind::Hull)
		{
			return { solid.Stops[static_cast<std::size_t>(piece)].On, solid.Stops[static_cast<std::size_t>(piece + 1)].On, along };
		}

		// Tubes were cut into short pieces; every fourth end is one of the stops as given.
		const int last = static_cast<int>(solid.Stops.size()) - 1;
		const float at = std::clamp(along, 0.0f, static_cast<float>(last / 4));
		const int k = std::min(static_cast<int>(at), std::max(last / 4 - 1, 0));
		return { solid.Stops[static_cast<std::size_t>(k * 4)].On, solid.Stops[static_cast<std::size_t>(std::min(k * 4 + 4, last))].On, at - static_cast<float>(k) };
	}

	// --- Field ------------------------------------------------------------------------------------

	Field::Field(const Group& group, float reach) : Of(group), margin(reach)
	{
		low = glm::vec3(1.0e9f);
		high = glm::vec3(-1.0e9f);

		for (const Solid& solid : group.Solids)
		{
			if (solid.How == Solid::Op::Add)
			{
				low = glm::min(low, solid.Min);
				high = glm::max(high, solid.Max);
			}
		}

		low -= glm::vec3(0.02f);
		high += glm::vec3(0.02f);
		bin = (high - low + glm::vec3(margin * 2.0f)) / static_cast<float>(Bins);
		starts.reserve(static_cast<std::size_t>(Bins * Bins * Bins + 1));

		for (int z = 0; z < Bins; ++z)
		{
			for (int y = 0; y < Bins; ++y)
			{
				for (int x = 0; x < Bins; ++x)
				{
					starts.push_back(static_cast<std::uint32_t>(lists.size()));
					const glm::vec3 from = low - glm::vec3(margin) + glm::vec3(x, y, z) * bin;

					for (std::size_t i = 0; i < group.Solids.size(); ++i)
					{
						const Solid& solid = group.Solids[i];
						const float room = solid.How == Solid::Op::Add ? margin + solid.Soft : solid.Soft + 0.03f;

						if (glm::all(glm::lessThan(solid.Min - glm::vec3(room), from + bin)) && glm::all(glm::greaterThan(solid.Max + glm::vec3(room), from)))
						{
							lists.push_back(static_cast<std::uint16_t>(i));
						}
					}
				}
			}
		}

		starts.push_back(static_cast<std::uint32_t>(lists.size()));
	}

	std::span<const std::uint16_t> Field::Near(const glm::vec3& p) const
	{
		const glm::ivec3 at = glm::clamp(glm::ivec3(glm::floor((p - low + glm::vec3(margin)) / bin)), glm::ivec3(0), glm::ivec3(Bins - 1));
		const std::size_t i = static_cast<std::size_t>((at.z * Bins + at.y) * Bins + at.x);
		return { lists.data() + starts[i], starts[i + 1] - starts[i] };
	}

	float Field::Distance(const glm::vec3& p, std::span<const std::uint16_t> near, int* top) const
	{
		const float outside = Outside(p);

		if (outside > margin)
		{
			return outside;
		}

		float d = margin;
		int skin = -1;

		for (const std::uint16_t i : near)
		{
			const Solid& solid = Of.Solids[i];

			if (solid.How == Solid::Op::Paint)
			{
				continue;
			}

			const glm::vec3 off = glm::max(glm::max(solid.Min - p, p - solid.Max), glm::vec3(0.0f));
			const float reach = solid.How == Solid::Op::Add ? d + solid.Soft : solid.Soft;

			if (reach < 0.0f || glm::dot(off, off) > reach * reach)
			{
				continue;
			}

			const float here = SolidDistance(solid, p);

			switch (solid.How)
			{
			case Solid::Op::Add:
				if (here < d)
				{
					skin = i;
				}

				d = SoftMin(d, here, solid.Soft);
				break;
			case Solid::Op::Cut:
				if (-here > d)
				{
					skin = i;
				}

				d = -SoftMin(-d, here, solid.Soft);
				break;
			case Solid::Op::Raise:
				d -= solid.Amount * SmoothStep(solid.Soft, -solid.Soft, here);
				break;
			case Solid::Op::Paint:
				break;
			}
		}

		if (top)
		{
			*top = skin;
		}

		return d;
	}

	// --- Sculpture --------------------------------------------------------------------------------

	void Sculpture::Begin(float cell, float texels, float bleed)
	{
		Group group;
		group.Cell = cell;
		group.Texels = texels;
		group.Bleed = bleed;
		Groups.push_back(std::move(group));
	}

	Solid& Sculpture::Put(const Brush& brush, Solid solid)
	{
		const std::size_t joint = static_cast<std::size_t>(brush.Extra >= 0 && brush.Extra < Bones.Count ? brush.Extra : brush.On);
		const glm::mat4& frame = Bones.Sculpted[static_cast<std::size_t>(brush.On)];
		solid.Of = brush.Of;
		solid.Soft = brush.Soft;
		solid.Rough = brush.Rough;
		solid.Amount = brush.Amount;
		solid.Often = brush.Often;
		solid.Hug = brush.Hug;
		solid.Bone = static_cast<std::uint8_t>(joint);

		if (const float size = Bones.Body.HeadSize; size != 1.0f && brush.On >= Head && brush.On <= BrowR)
		{
			solid.At *= size;
			solid.B *= size;
			solid.Ra *= solid.What == Solid::Kind::Hull ? 1.0f : size;
			solid.Rb *= size;
			solid.Soft *= size;
			solid.Amount *= size;
			solid.Often /= size;
			// A ring's flatness is no length.
			solid.A = solid.What == Solid::Kind::Ring ? solid.A : solid.A * size;

			for (Stop& stop : solid.Stops)
			{
				stop.At *= size;
				stop.R *= size;
				stop.Deep *= size;
			}
		}

		const glm::mat3 turn = glm::mat3(frame) * solid.Back; // Until here Back is the turn asked for.
		solid.At = glm::vec3(frame * glm::vec4(solid.At, 1.0f));
		solid.Back = glm::transpose(turn);

		for (Stop& stop : solid.Stops)
		{
			stop.On = stop.On < 0 ? static_cast<int>(joint) : stop.On;
		}

		// The box round it, in its own space, then turned.
		glm::vec3 low(0.0f);
		glm::vec3 high(0.0f);

		switch (solid.What)
		{
		case Solid::Kind::Ball:
		case Solid::Kind::Slab:
			low = -solid.A;
			high = solid.A;
			break;
		case Solid::Kind::Rod:
			low = glm::min(solid.A - glm::vec3(solid.Ra), solid.B - glm::vec3(solid.Rb));
			high = glm::max(solid.A + glm::vec3(solid.Ra), solid.B + glm::vec3(solid.Rb));
			break;
		case Solid::Kind::Disc:
			high = { solid.Ra, solid.A.y, solid.Ra };
			low = -high;
			break;
		case Solid::Kind::Ring:
			high = { solid.Ra + solid.Rb, solid.Rb * solid.A.y, solid.Ra + solid.Rb };
			low = -high;
			break;
		case Solid::Kind::Tube:
		case Solid::Kind::Hull:
			low = glm::vec3(1.0e9f);
			high = glm::vec3(-1.0e9f);

			for (const Stop& stop : solid.Stops)
			{
				const glm::vec3 half = solid.What == Solid::Kind::Tube ? glm::vec3(stop.R) : glm::vec3(stop.R, 0.0f, stop.Deep);
				low = glm::min(low, stop.At - half);
				high = glm::max(high, stop.At + half);
			}

			break;
		case Solid::Kind::Blade:
		{
			const float wide = std::max(solid.Ra, solid.Rb);
			low = { -wide, 0.0f, std::min(solid.A.x, 0.0f) - solid.A.z };
			high = { wide, solid.A.y, std::max(solid.A.x, 0.0f) + solid.A.z };
			break;
		}
		}

		const glm::vec3 middle = solid.At + turn * ((low + high) * 0.5f);
		const glm::vec3 half = (high - low) * 0.5f;
		const glm::vec3 reach = glm::abs(turn[0]) * half.x + glm::abs(turn[1]) * half.y + glm::abs(turn[2]) * half.z + glm::vec3(solid.Rough == Relief::None ? 0.0f : solid.Amount);
		solid.Min = middle - reach;
		solid.Max = middle + reach;

		if (Groups.empty())
		{
			Begin(0.024f);
		}

		std::vector<Solid>& into = Groups.back().Solids;
		last = brush.Both ? 2 : 1;

		if (brush.Both)
		{
			Solid other = solid;
			other.Flip = true;
			other.Min.x = -solid.Max.x;
			other.Max.x = -solid.Min.x;
			// A loose joint's other one is the same in the chain after its own.
			const auto across = [this](int j)
			{
				if (j < CoreJoints)
				{
					return static_cast<int>(Opposite(static_cast<Joint>(j)));
				}

				for (const Chain& chain : Bones.Chains)
				{
					const int count = static_cast<int>(chain.Points.size()) - 1;

					if (j >= chain.First && j < chain.First + count)
					{
						return std::min(j + count, Bones.Count - 1);
					}
				}

				return j;
			};
			other.Bone = static_cast<std::uint8_t>(across(other.Bone));

			for (Stop& stop : other.Stops)
			{
				stop.On = across(stop.On);
			}

			into.push_back(std::move(other));
		}

		into.push_back(std::move(solid));
		return into.back();
	}

	Solid& Sculpture::Ball(const Brush& brush, const glm::vec3& at, const glm::vec3& radii, const glm::mat3& turn)
	{
		Solid solid;
		solid.What = Solid::Kind::Ball;
		solid.At = at;
		solid.A = radii;
		solid.Back = turn;
		return Put(brush, std::move(solid));
	}

	Solid& Sculpture::Rod(const Brush& brush, const glm::vec3& a, const glm::vec3& b, float ra, float rb)
	{
		Solid solid;
		solid.What = Solid::Kind::Rod;
		solid.A = a;
		solid.B = b;
		solid.Ra = ra;
		solid.Rb = rb;
		return Put(brush, std::move(solid));
	}

	Solid& Sculpture::Slab(const Brush& brush, const glm::vec3& at, const glm::vec3& half, float round, const glm::mat3& turn)
	{
		Solid solid;
		solid.What = Solid::Kind::Slab;
		solid.At = at;
		solid.A = half;
		solid.Ra = std::min({ round, half.x, half.y, half.z });
		solid.Back = turn;
		return Put(brush, std::move(solid));
	}

	Solid& Sculpture::Disc(const Brush& brush, const glm::vec3& at, float radius, float half, float round, const glm::mat3& turn)
	{
		Solid solid;
		solid.What = Solid::Kind::Disc;
		solid.At = at;
		solid.A = { 0.0f, half, 0.0f };
		solid.Ra = radius;
		solid.Rb = std::min({ round, half, radius });
		solid.Back = turn;
		return Put(brush, std::move(solid));
	}

	Solid& Sculpture::Ring(const Brush& brush, const glm::vec3& at, float radius, float thick, const glm::mat3& turn, float flat)
	{
		Solid solid;
		solid.What = Solid::Kind::Ring;
		solid.At = at;
		solid.A = { 0.0f, flat, 0.0f };
		solid.Ra = radius;
		solid.Rb = thick;
		solid.Back = turn;
		return Put(brush, std::move(solid));
	}

	Solid& Sculpture::Tube(const Brush& brush, std::vector<Stop> stops)
	{
		Solid solid;
		solid.What = Solid::Kind::Tube;
		const int last = static_cast<int>(stops.size()) - 1;

		// Four pieces between each two stops, on a curve through all of them.
		for (int i = 0; i < last; ++i)
		{
			const auto at = [&](int k) -> const Stop& { return stops[static_cast<std::size_t>(std::clamp(k, 0, last))]; };
			const Stop &a = at(i - 1), &b = at(i), &c = at(i + 1), &d = at(i + 2);

			for (int k = 0; k < 4; ++k)
			{
				const float t = static_cast<float>(k) * 0.25f;
				Stop stop = b;
				stop.At = 0.5f * (2.0f * b.At + (c.At - a.At) * t + (2.0f * a.At - 5.0f * b.At + 4.0f * c.At - d.At) * (t * t) + (3.0f * b.At - a.At - 3.0f * c.At + d.At) * (t * t * t));
				stop.R = glm::mix(b.R, c.R, t);
				solid.Stops.push_back(stop);
				solid.Along.push_back(static_cast<float>(i) + t);
			}
		}

		solid.Stops.push_back(stops.back());
		solid.Along.push_back(static_cast<float>(last));
		return Put(brush, std::move(solid));
	}

	Solid& Sculpture::Hull(const Brush& brush, std::vector<Stop> stops, float square, bool open)
	{
		Solid solid;
		solid.What = Solid::Kind::Hull;

		for (Stop& stop : stops)
		{
			stop.Deep = stop.Deep < 0.0f ? stop.R : stop.Deep;
		}

		if (stops.front().At.y > stops.back().At.y)
		{
			std::reverse(stops.begin(), stops.end());
		}

		solid.Stops = std::move(stops);
		solid.Ra = square;
		solid.Rb = open ? 0.011f : 0.0f;
		return Put(brush, std::move(solid));
	}

	Solid& Sculpture::Blade(const Brush& brush, const glm::vec3& root, const glm::vec3& tip, const glm::vec3& across, float wideRoot, float wideTip, float thick, float curl)
	{
		const glm::vec3 y = glm::normalize(tip - root);
		const glm::vec3 x = glm::normalize(across - y * glm::dot(across, y));
		Solid solid;
		solid.What = Solid::Kind::Blade;
		solid.At = root;
		solid.Back = glm::mat3(x, y, glm::cross(x, y));
		solid.A = { curl, glm::length(tip - root), thick };
		solid.Ra = wideRoot;
		solid.Rb = wideTip;
		return Put(brush, std::move(solid));
	}

	void Sculpture::Cut()
	{
		auto& solids = Groups.back().Solids;

		for (int i = 0; i < last; ++i)
		{
			solids[solids.size() - 1 - static_cast<std::size_t>(i)].How = Solid::Op::Cut;
		}
	}

	void Sculpture::Raise(float metres, float soft)
	{
		auto& solids = Groups.back().Solids;

		for (int i = 0; i < last; ++i)
		{
			Solid& solid = solids[solids.size() - 1 - static_cast<std::size_t>(i)];
			solid.How = Solid::Op::Raise;
			solid.Rough = Relief::None;
			solid.Amount = metres;
			solid.Soft = soft;
		}
	}

	void Sculpture::Tint(float soft)
	{
		auto& solids = Groups.back().Solids;

		for (int i = 0; i < last; ++i)
		{
			Solid& solid = solids[solids.size() - 1 - static_cast<std::size_t>(i)];
			solid.How = Solid::Op::Paint;
			solid.Soft = soft;
		}
	}

	float Sculpture::Distance(int group, const glm::vec3& p) const { return Field(Groups[static_cast<std::size_t>(group)], 0.5f).Distance(p); }

} // namespace SuperStrikers::Art
