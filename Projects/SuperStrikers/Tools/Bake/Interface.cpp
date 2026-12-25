#include "Tools/Bake/Bake.h"
#include "Ui/StrikersArt.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <initializer_list>

// The poster art of the screens: torn paper, dry brush, spray, halftone, pasted-up walls, and the
// icons (power-ups, captains' moves, crests, pad buttons). White and grey, with near-black outlines
// on the icons, so that any colour can be laid over it.
namespace SuperStrikers::Bake
{

	using namespace Art;

	namespace
	{

		using glm::vec2;

		constexpr int PieceCount = static_cast<int>(Piece::Count);
		constexpr int IconCount = static_cast<int>(Icon::Count);
		constexpr int IconSize = 128;

		// --- Shapes, as signed distances (inside is below nothing). x right, y down, -1 .. 1. -----

		float Circle(vec2 p, vec2 c, float r) { return glm::length(p - c) - r; }

		float Box(vec2 p, vec2 c, vec2 half, float round = 0.0f)
		{
			const vec2 q = glm::abs(p - c) - half + round;
			return glm::length(glm::max(q, vec2(0.0f))) + std::min(std::max(q.x, q.y), 0.0f) - round;
		}

		// A line from a to b, r thick at a and s thick at b.
		float Line(vec2 p, vec2 a, vec2 b, float r, float s)
		{
			const vec2 ab = b - a;
			const float t = std::clamp(glm::dot(p - a, ab) / glm::dot(ab, ab), 0.0f, 1.0f);
			return glm::length(p - a - ab * t) - (r + (s - r) * t);
		}

		float Line(vec2 p, vec2 a, vec2 b, float r) { return Line(p, a, b, r, r); }

		float Shape(vec2 p, std::initializer_list<vec2> points)
		{
			const vec2* v = points.begin();
			const int count = static_cast<int>(points.size());
			float d = glm::dot(p - v[0], p - v[0]);
			float sign = 1.0f;

			for (int i = 0, j = count - 1; i < count; j = i, ++i)
			{
				const vec2 e = v[j] - v[i];
				const vec2 w = p - v[i];
				const vec2 b = w - e * std::clamp(glm::dot(w, e) / glm::dot(e, e), 0.0f, 1.0f);
				d = std::min(d, glm::dot(b, b));
				const bool c1 = p.y >= v[i].y;
				const bool c2 = p.y < v[j].y;
				const bool c3 = e.x * w.y > e.y * w.x;

				if ((c1 && c2 && c3) || (!c1 && !c2 && !c3))
				{
					sign = -sign;
				}
			}

			return sign * std::sqrt(d);
		}

		float Ellipse(vec2 p, vec2 c, vec2 r)
		{
			const float nearness = glm::length((p - c) / r);
			const float slope = glm::length((p - c) / (r * r));
			return slope > 1.0e-4f ? nearness * (nearness - 1.0f) / slope : -std::min(r.x, r.y);
		}

		float Ring(vec2 p, vec2 c, float r, float half) { return std::abs(glm::length(p - c) - r) - half; }

		float With(float a, float b) { return std::min(a, b); }

		template <typename... Rest> float With(float a, float b, Rest... rest) { return With(std::min(a, b), rest...); }

		float Without(float a, float b) { return std::max(a, -b); }

		float Both(float a, float b) { return std::max(a, b); }

		vec2 Turn(vec2 p, float angle)
		{
			const float c = std::cos(angle), s = std::sin(angle);
			return { p.x * c + p.y * s, -p.x * s + p.y * c };
		}

		vec2 Mirror(vec2 p) { return { std::abs(p.x), p.y }; }

		// A star or a gear: the radius swings between two values round the circle.
		float StarShape(vec2 p, vec2 c, int points, float outer, float inner, float turn = 0.0f)
		{
			const float sector = 3.14159265f / static_cast<float>(points);
			const vec2 q = p - c;
			float a = std::atan2(q.x, -q.y) + turn;
			a = std::abs(std::fmod(std::fmod(a, 2.0f * sector) + 3.0f * sector, 2.0f * sector) - sector);
			const vec2 at = glm::length(q) * vec2(std::cos(a), std::sin(a));
			const vec2 from(outer, 0.0f);
			const vec2 to = inner * vec2(std::cos(sector), std::sin(sector));
			const vec2 edge = to - from;
			const float side = (at.x - from.x) * edge.y - (at.y - from.y) * edge.x;
			const vec2 w = at - from;
			const float d = glm::length(w - edge * std::clamp(glm::dot(w, edge) / glm::dot(edge, edge), 0.0f, 1.0f));
			return side > 0.0f ? d : -d;
		}

		float Flame(vec2 p, vec2 c, float s)
		{
			const vec2 q = (p - c) / s;
			const float body = Shape(q, { { 0.02f, -0.95f }, { 0.34f, -0.42f }, { 0.44f, -0.62f }, { 0.66f, 0.12f }, { 0.52f, 0.62f }, { 0.0f, 0.88f }, { -0.52f, 0.62f }, { -0.66f, 0.1f }, { -0.42f, -0.36f },
												{ -0.26f, -0.12f } }) - 0.04f;
			const float hollow = Shape(q, { { 0.04f, -0.12f }, { 0.28f, 0.34f }, { 0.0f, 0.62f }, { -0.26f, 0.34f } }) - 0.03f;
			return Without(body, hollow) * s;
		}

		float Skull(vec2 p, vec2 c, float s)
		{
			const vec2 q = Mirror((p - c) / s);
			float d = With(Ellipse(q, { 0.0f, -0.18f }, { 0.68f, 0.62f }), Box(q, { 0.0f, 0.45f }, { 0.36f, 0.26f }, 0.08f));
			d = Without(d, Circle(q, { 0.28f, -0.08f }, 0.18f));
			d = Without(d, Shape(q, { { 0.0f, 0.12f }, { 0.1f, 0.3f }, { -0.1f, 0.3f } }));
			d = Without(d, Line(q, { 0.0f, 0.5f }, { 0.0f, 0.74f }, 0.035f));
			d = Without(d, Line(q, { 0.19f, 0.5f }, { 0.19f, 0.74f }, 0.035f));
			return d * s;
		}

		float Bolt(vec2 p, vec2 c, float s)
		{
			const vec2 q = (p - c) / s;
			return Shape(q, { { 0.2f, -0.9f }, { -0.5f, 0.12f }, { -0.06f, 0.12f }, { -0.24f, 0.9f }, { 0.52f, -0.2f }, { 0.08f, -0.2f }, { 0.44f, -0.9f } }) * s;
		}

		float CrownShape(vec2 p, vec2 c, float s)
		{
			const vec2 q = Mirror((p - c) / s);
			float d = Shape(q, { { 0.0f, -0.72f }, { 0.22f, -0.05f }, { 0.74f, -0.5f }, { 0.58f, 0.34f }, { -0.1f, 0.34f }, { -0.1f, -0.6f } });
			d = With(d, Box(q, { 0.0f, 0.56f }, { 0.58f, 0.1f }, 0.03f), Circle(q, { 0.74f, -0.56f }, 0.11f), Circle(q, { 0.0f, -0.76f }, 0.12f));
			return d * s;
		}

		float Flake(vec2 p, vec2 c, float s)
		{
			vec2 q = (p - c) / s;
			float d = 10.0f;

			for (int i = 0; i < 6; ++i)
			{
				const vec2 r = Mirror(Turn(q, static_cast<float>(i) * 1.04719755f));
				d = With(d, Line(r, { 0.0f, 0.0f }, { 0.0f, -0.84f }, 0.075f), Line(r, { 0.0f, -0.42f }, { 0.24f, -0.64f }, 0.065f));
			}

			return d * s;
		}

		float Boot(vec2 p)
		{
			float d = Shape(p, { { -0.3f, -0.72f }, { 0.12f, -0.72f }, { 0.16f, -0.16f }, { 0.68f, 0.1f }, { 0.76f, 0.4f }, { -0.36f, 0.4f } }) - 0.05f;
			d = Without(d, Line(p, { -0.5f, 0.24f }, { 0.9f, 0.24f }, 0.03f));

			for (const float x : { -0.22f, 0.12f, 0.46f })
			{
				d = With(d, Box(p, { x + 0.04f, 0.58f }, { 0.09f, 0.1f }, 0.02f));
			}

			return d;
		}

		float Wave(vec2 p, float y, float half)
		{
			return (std::abs(p.y - y - 0.1f * std::sin(p.x * 6.5f)) - half) * 0.8f;
		}

		float Draw(Icon icon, vec2 p)
		{
			const vec2 m = Mirror(p);

			switch (icon)
			{
			case Icon::NitroBoots:
			{
				const float streaks = With(Line(p, { -0.84f, -0.3f }, { -0.44f, -0.3f }, 0.0f, 0.07f), Line(p, { -0.92f, 0.02f }, { -0.44f, 0.02f }, 0.0f, 0.07f),
					Line(p, { -0.84f, 0.34f }, { -0.46f, 0.34f }, 0.0f, 0.07f));
				return With(Boot(p - vec2(0.1f, 0.0f)), streaks);
			}
			case Icon::GreaseSlick:
			{
				float d = With(Ellipse(p, { -0.05f, 0.5f }, { 0.76f, 0.26f }), Ellipse(p, { 0.5f, 0.36f }, { 0.3f, 0.16f }));
				d = Without(d, Line(p, { -0.42f, 0.46f }, { -0.1f, 0.4f }, 0.045f));
				const float drop = With(Circle(p, { 0.0f, -0.2f }, 0.27f), Shape(p, { { 0.0f, -0.86f }, { 0.24f, -0.3f }, { -0.24f, -0.3f } }));
				return With(d, drop);
			}
			case Icon::PowderKeg:
			{
				float d = Both(Ellipse(p, { -0.08f, 0.16f }, { 0.62f, 0.86f }), Box(p, { -0.08f, 0.16f }, { 0.6f, 0.62f }, 0.05f));
				d = Without(d, Line(p, { -0.8f, -0.14f }, { 0.64f, -0.14f }, 0.035f));
				d = Without(d, Line(p, { -0.8f, 0.46f }, { 0.64f, 0.46f }, 0.035f));
				d = Without(d, Flame(p, { -0.08f, 0.17f }, 0.2f));
				const float fuse = With(Line(p, { -0.02f, -0.5f }, { 0.24f, -0.72f }, 0.05f), StarShape(p, { 0.46f, -0.66f }, 6, 0.32f, 0.13f));
				return With(d, fuse);
			}
			case Icon::SeekerCans:
			{
				const vec2 q = Turn(p, 0.35f);
				float d = With(Box(q, { 0.0f, 0.22f }, { 0.34f, 0.58f }, 0.06f), Box(q, { 0.0f, -0.46f }, { 0.22f, 0.12f }, 0.06f), Box(q, { 0.0f, -0.68f }, { 0.12f, 0.1f }, 0.03f));
				d = Without(d, Circle(q, { 0.0f, 0.2f }, 0.18f));
				d = With(d, Circle(q, { 0.0f, 0.2f }, 0.08f));

				for (const float a : { -0.35f, 0.0f, 0.35f })
				{
					d = With(d, Line(q, vec2(-0.26f, -0.7f), vec2(-0.26f, -0.7f) + 0.42f * vec2(-std::cos(a), std::sin(a)), 0.03f, 0.06f));
				}

				return d;
			}
			case Icon::FreezeFizz:
			{
				const vec2 q = Turn(p - vec2(-0.06f, 0.0f), -0.25f);
				float d = With(Box(q, { 0.0f, 0.34f }, { 0.34f, 0.5f }, 0.14f), Shape(q, { { -0.3f, -0.05f }, { -0.13f, -0.42f }, { 0.13f, -0.42f }, { 0.3f, -0.05f } }), Box(q, { 0.0f, -0.5f }, { 0.13f, 0.18f }, 0.02f));
				d = Without(d, Flake(q, { 0.0f, 0.36f }, 0.26f));
				return With(d, Circle(p, { 0.42f, -0.62f }, 0.13f), With(Circle(p, { 0.68f, -0.32f }, 0.09f), Circle(p, { 0.12f, -0.82f }, 0.08f)));
			}
			case Icon::IronHide:
			{
				float d = Shape(m, { { -0.1f, -0.84f }, { 0.4f, -0.68f }, { 0.7f, -0.62f }, { 0.66f, 0.14f }, { 0.4f, 0.58f }, { 0.0f, 0.88f }, { -0.1f, 0.82f } }) - 0.02f;
				d = Without(d, Shape(m, { { -0.1f, -0.42f }, { 0.4f, -0.1f }, { 0.4f, 0.1f }, { 0.0f, -0.18f }, { -0.1f, -0.12f } }));
				d = Without(d, Shape(m, { { -0.1f, 0.02f }, { 0.38f, 0.3f }, { 0.3f, 0.46f }, { 0.0f, 0.26f }, { -0.1f, 0.32f } }));
				return d;
			}
			case Icon::MagnetGlove:
			{
				const vec2 q = Turn(p, 0.6f);
				float d = Both(Ring(q, { 0.0f, 0.12f }, 0.46f, 0.18f), q.y < 0.12f ? 1.0f : -1.0f);
				const vec2 a = Mirror(q);
				d = With(q.y < 0.12f ? 1.0f : Ring(q, { 0.0f, 0.12f }, 0.46f, 0.18f), Box(a, { 0.46f, -0.1f }, { 0.18f, 0.26f }), Box(a, { 0.46f, -0.56f }, { 0.18f, 0.1f }));
				return With(d, Line(q, { 0.0f, -0.5f }, { 0.0f, -0.2f }, 0.05f), Line(a, { 0.0f, -0.84f }, { 0.12f, -0.66f }, 0.045f));
			}
			case Icon::WreckingBall:
			{
				float d = Circle(p, { -0.1f, 0.34f }, 0.5f);
				d = Without(d, Both(Ring(p, { -0.1f, 0.34f }, 0.34f, 0.045f), With(p.x + 0.1f, p.y - 0.34f)));

				for (int i = 0; i < 3; ++i)
				{
					d = With(d, Ring(p, vec2(0.18f, -0.28f) + static_cast<float>(i) * vec2(0.17f, -0.22f), 0.11f, 0.045f));
				}

				return d;
			}
			case Icon::RamRaid:
				return With(Shape(p, { { 0.86f, 0.0f }, { 0.2f, -0.58f }, { 0.2f, -0.24f }, { -0.3f, -0.24f }, { -0.3f, 0.24f }, { 0.2f, 0.24f }, { 0.2f, 0.58f } }),
					Line(p, { -0.84f, -0.42f }, { -0.44f, -0.42f }, 0.0f, 0.08f), Line(p, { -0.9f, 0.0f }, { -0.46f, 0.0f }, 0.0f, 0.1f), Line(p, { -0.84f, 0.42f }, { -0.44f, 0.42f }, 0.0f, 0.08f));
			case Icon::Undertow:
			{
				const float r = glm::length(p);
				const float a = std::atan2(p.y, p.x);
				float d = 1.0f;

				for (int i = 0; i < 3; ++i)
				{
					const float turn = (a + r * 3.6f + static_cast<float>(i) * 2.0943951f) / 6.2831853f;
					const float away = std::abs(turn - std::round(turn)) * 6.2831853f * r;
					d = std::min(d, (away - 0.03f - 0.14f * r) * 0.5f);
				}

				return Both(With(d, r - 0.16f), r - 0.86f);
			}
			case Icon::GhostStep:
			{
				float d = With(Circle(p, { 0.12f, -0.26f }, 0.5f), Box(p, { 0.12f, 0.16f }, { 0.5f, 0.44f }));
				d = Without(d, Circle(p, { -0.18f, 0.7f }, 0.18f));
				d = Without(d, Circle(p, { 0.2f, 0.7f }, 0.18f));
				d = Without(d, Circle(p, { 0.56f, 0.7f }, 0.16f));
				d = Without(d, Ellipse(p, { 0.12f, -0.2f }, { 0.1f, 0.16f }));
				d = Without(d, Ellipse(p, { 0.42f, -0.2f }, { 0.1f, 0.16f }));
				return With(d, Line(p, { -0.86f, -0.3f }, { -0.58f, -0.3f }, 0.0f, 0.06f), Line(p, { -0.9f, 0.1f }, { -0.58f, 0.1f }, 0.0f, 0.06f), Line(p, { -0.82f, 0.46f }, { -0.58f, 0.46f }, 0.0f, 0.06f));
			}
			case Icon::GraveChill:
				return With(Skull(p, { 0.0f, -0.2f }, 0.78f), Both(Wave(p, 0.62f, 0.07f), std::abs(p.x) - 0.8f), Both(Wave(p + vec2(0.4f, 0.0f), 0.86f, 0.05f), std::abs(p.x) - 0.5f));
			case Icon::HotFoot:
				return With(Boot((p - vec2(0.08f, 0.24f)) / 0.76f) * 0.76f, Flame(p, { -0.5f, -0.26f }, 0.5f));
			case Icon::WarDrum:
			{
				float d = With(Box(p, { 0.0f, 0.2f }, { 0.5f, 0.42f }, 0.05f), Ellipse(p, { 0.0f, -0.2f }, { 0.54f, 0.2f }));
				d = Without(d, std::abs(Ellipse(p, { 0.0f, -0.2f }, { 0.4f, 0.12f })) - 0.03f);
				const float z = std::abs(std::fmod(p.x + 2.0f, 0.4f) - 0.2f) * 2.0f;
				d = Without(d, Both(std::abs(p.y - 0.08f - z) * 0.6f - 0.03f, std::abs(p.x) - 0.42f));
				return With(d, Both(Ring(m, { 0.0f, 0.1f }, 0.8f, 0.06f), Box(m, { 0.9f, 0.1f }, { 0.4f, 0.3f })), Line(m, { 0.12f, -0.46f }, { 0.46f, -0.86f }, 0.05f));
			}
			case Icon::IceWall:
			{
				float d = Shape(p, { { -0.84f, 0.72f }, { -0.76f, -0.1f }, { -0.56f, -0.42f }, { -0.36f, -0.1f }, { -0.34f, 0.72f } });
				d = With(d, Shape(p, { { -0.24f, 0.72f }, { -0.26f, -0.44f }, { 0.0f, -0.86f }, { 0.24f, -0.44f }, { 0.24f, 0.72f } }));
				d = With(d, Shape(p, { { 0.34f, 0.72f }, { 0.38f, -0.2f }, { 0.6f, -0.52f }, { 0.78f, -0.16f }, { 0.84f, 0.72f } }));
				d = Without(d, Line(p, { -0.08f, -0.4f }, { -0.08f, 0.1f }, 0.03f));
				return Without(d, Line(p, { 0.5f, -0.1f }, { 0.52f, 0.24f }, 0.03f));
			}
			case Icon::ArcLash:
				return With(Bolt(p, { -0.42f, -0.06f }, 0.74f), Bolt(p, { 0.34f, 0.16f }, 0.62f));
			case Icon::DustDevil:
			{
				float d = 1.0f;
				constexpr float widths[] = { 0.8f, 0.62f, 0.44f, 0.28f, 0.14f };

				for (int i = 0; i < 5; ++i)
				{
					const float y = -0.66f + 0.33f * static_cast<float>(i);
					const float x = 0.14f * std::sin(static_cast<float>(i) * 1.5f);
					d = With(d, Line(p, { x - widths[i], y - 0.04f }, { x + widths[i], y + 0.04f }, 0.04f, 0.1f));
				}

				return d;
			}
			case Icon::RoyalFlight:
			{
				float d = Shape(m, { { 0.06f, 0.3f }, { 0.14f, -0.3f }, { 0.5f, -0.64f }, { 0.94f, -0.68f }, { 0.84f, -0.32f }, { 0.62f, -0.2f }, { 0.7f, -0.02f }, { 0.46f, 0.08f }, { 0.5f, 0.28f }, { 0.22f, 0.34f } });
				return With(d, CrownShape(p, { 0.0f, 0.56f }, 0.34f));
			}
			case Icon::MudBath:
			{
				float d = Both(With(Circle(p, { -0.46f, 0.34f }, 0.34f), Circle(p, { 0.0f, 0.16f }, 0.44f), Circle(p, { 0.5f, 0.36f }, 0.32f), Box(p, { 0.0f, 0.6f }, { 0.84f, 0.2f }, 0.18f)), p.y - 0.78f);
				d = Without(d, Circle(p, { -0.1f, 0.2f }, 0.12f));
				d = Without(d, Circle(p, { 0.34f, 0.46f }, 0.08f));
				return With(d, Circle(p, { -0.36f, -0.44f }, 0.15f), Circle(p, { 0.2f, -0.68f }, 0.12f), Circle(p, { 0.58f, -0.24f }, 0.09f));
			}
			case Icon::ZeroG:
			{
				const vec2 q = Turn(p, -0.42f);
				const float ring = std::abs(Ellipse(q, { 0.0f, 0.0f }, { 0.9f, 0.27f })) - 0.055f;
				const float ball = Circle(p, { 0.0f, 0.0f }, 0.46f);
				return With(Without(ball, q.y > 0.0f ? ring - 0.07f : 1.0f), q.y > 0.0f ? ring : Without(ring, ball - 0.08f));
			}
			case Icon::Ram:
			{
				float d = Shape(m, { { -0.1f, -0.5f }, { 0.28f, -0.44f }, { 0.3f, 0.12f }, { 0.16f, 0.76f }, { -0.1f, 0.8f } }) - 0.04f;
				d = Without(d, Line(m, { 0.12f, -0.04f }, { 0.22f, -0.12f }, 0.05f));
				d = Without(d, Circle(m, { 0.09f, 0.6f }, 0.045f));
				const float horn = With(Both(Ring(m, { 0.56f, -0.14f }, 0.34f, 0.13f), -Box(m, { 0.32f, 0.2f }, { 0.16f, 0.24f })), Line(m, { 0.2f, -0.5f }, { 0.5f, -0.5f }, 0.12f));
				return With(d, horn);
			}
			case Icon::Kraken:
			{
				float d = With(Ellipse(p, { 0.0f, -0.3f }, { 0.5f, 0.56f }), Box(m, { 0.0f, 0.1f }, { 0.4f, 0.2f }, 0.1f));
				d = With(d, Line(m, { 0.1f, 0.2f }, { 0.12f, 0.84f }, 0.12f, 0.05f), Line(m, { 0.32f, 0.2f }, { 0.44f, 0.6f }, 0.12f, 0.09f), Line(m, { 0.44f, 0.6f }, { 0.7f, 0.72f }, 0.09f, 0.04f));
				d = With(d, Line(m, { 0.38f, 0.1f }, { 0.74f, 0.22f }, 0.12f, 0.08f), Line(m, { 0.74f, 0.22f }, { 0.86f, -0.06f }, 0.08f, 0.04f));
				return Without(d, Circle(m, { 0.2f, -0.06f }, 0.11f));
			}
			case Icon::Fox:
			{
				float d = Shape(m, { { -0.1f, -0.32f }, { 0.22f, -0.34f }, { 0.7f, -0.86f }, { 0.76f, -0.06f }, { 0.5f, 0.32f }, { 0.12f, 0.8f }, { -0.1f, 0.8f } }) - 0.02f;
				d = Without(d, Shape(m, { { 0.16f, 0.02f }, { 0.46f, -0.16f }, { 0.36f, 0.08f } }));
				d = Without(d, Shape(m, { { 0.5f, -0.5f }, { 0.62f, -0.62f }, { 0.62f, -0.3f } }));
				return Without(d, Line(m, { 0.0f, 0.64f }, { 0.0f, 0.66f }, 0.06f));
			}
			case Icon::Ghoul:
				return With(Skull(p, { 0.0f, 0.12f }, 0.74f), Box(p, { 0.0f, -0.42f }, { 0.7f, 0.08f }, 0.03f), Box(p, { 0.0f, -0.68f }, { 0.4f, 0.24f }, 0.03f));
			case Icon::Saint:
				return With(Flame(p, { 0.0f, 0.14f }, 0.74f), std::abs(Ellipse(p, { 0.0f, -0.7f }, { 0.5f, 0.16f })) - 0.045f);
			case Icon::Tiger:
			{
				float d = With(Ellipse(p, { 0.0f, 0.06f }, { 0.68f, 0.68f }), Circle(m, { 0.5f, -0.54f }, 0.23f));
				d = Without(d, Line(m, { 0.0f, -0.62f }, { 0.0f, -0.3f }, 0.07f, 0.03f));
				d = Without(d, Line(m, { 0.2f, -0.56f }, { 0.13f, -0.3f }, 0.06f, 0.02f));
				d = Without(d, Line(m, { 0.72f, 0.06f }, { 0.44f, 0.14f }, 0.06f, 0.02f));
				d = Without(d, Line(m, { 0.68f, 0.32f }, { 0.42f, 0.3f }, 0.06f, 0.02f));
				d = Without(d, Shape(m, { { 0.14f, -0.06f }, { 0.42f, -0.16f }, { 0.34f, 0.06f } }));
				d = Without(d, Shape(m, { { -0.05f, 0.18f }, { 0.13f, 0.18f }, { 0.0f, 0.32f } }));
				return Without(d, Line(m, { 0.0f, 0.46f }, { 0.24f, 0.42f }, 0.035f));
			}
			case Icon::Frost:
				return Flake(p, { 0.0f, 0.0f }, 1.0f);
			case Icon::Volt:
				return With(Bolt(p, { 0.0f, 0.0f }, 0.94f), Both(Ring(p, { 0.0f, 0.0f }, 0.78f, 0.07f), 0.16f - std::abs(p.x * 0.35f + p.y * 0.9f - 0.35f)));
			case Icon::Viper:
			{
				float d = Shape(m, { { -0.1f, -0.8f }, { 0.26f, -0.7f }, { 0.62f, -0.2f }, { 0.44f, 0.24f }, { 0.16f, 0.48f }, { -0.1f, 0.48f } }) - 0.03f;
				d = Without(d, Shape(m, { { 0.18f, -0.02f }, { 0.44f, -0.24f }, { 0.4f, 0.02f } }));
				d = Without(d, Circle(m, { 0.08f, 0.32f }, 0.035f));
				return With(d, Line(m, { 0.0f, 0.48f }, { 0.0f, 0.68f }, 0.045f), Line(m, { 0.0f, 0.68f }, { 0.14f, 0.88f }, 0.045f, 0.02f));
			}
			case Icon::King:
			case Icon::Crown:
				return CrownShape(p, { 0.0f, 0.06f }, 1.0f);
			case Icon::Moss:
			{
				float d = With(Ellipse(p, { 0.0f, 0.2f }, { 0.78f, 0.5f }), Circle(m, { 0.4f, -0.34f }, 0.27f));
				d = Without(d, Circle(m, { 0.4f, -0.34f }, 0.13f));
				d = Without(d, Both(std::abs(Ellipse(p, { 0.0f, 0.12f }, { 0.52f, 0.3f })) - 0.035f, 0.18f - p.y));
				return Without(d, Circle(m, { 0.1f, 0.0f }, 0.04f));
			}
			case Icon::Comet:
				return With(StarShape(p, { 0.3f, 0.3f }, 5, 0.54f, 0.25f, 0.3f), Line(p, { -0.84f, -0.5f }, { -0.16f, 0.0f }, 0.0f, 0.1f), Line(p, { -0.6f, -0.84f }, { 0.06f, -0.2f }, 0.0f, 0.1f),
					Line(p, { -0.86f, -0.86f }, { -0.1f, -0.12f }, 0.0f, 0.08f));
			case Icon::Trigger:
				return Shape(p, { { -0.62f, 0.62f }, { -0.62f, -0.1f }, { -0.3f, -0.62f }, { 0.3f, -0.62f }, { 0.62f, -0.1f }, { 0.62f, 0.62f } }) - 0.14f;
			case Icon::Pad:
				return With(Box(p, { 0.0f, 0.0f }, { 0.28f, 0.82f }, 0.07f), Box(p, { 0.0f, 0.0f }, { 0.82f, 0.28f }, 0.07f));
			case Icon::PadUp:
				return Box(p, { 0.0f, -0.52f }, { 0.22f, 0.24f }, 0.05f);
			case Icon::PadDown:
				return Box(p, { 0.0f, 0.52f }, { 0.22f, 0.24f }, 0.05f);
			case Icon::PadLeft:
				return Box(p, { -0.52f, 0.0f }, { 0.24f, 0.22f }, 0.05f);
			case Icon::PadRight:
				return Box(p, { 0.52f, 0.0f }, { 0.24f, 0.22f }, 0.05f);
			case Icon::Crest:
				return Shape(m, { { -0.1f, -0.86f }, { 0.3f, -0.86f }, { 0.76f, -0.72f }, { 0.76f, 0.02f }, { 0.6f, 0.42f }, { 0.3f, 0.7f }, { 0.0f, 0.88f }, { -0.1f, 0.84f } }) - 0.02f;
			case Icon::Ball:
			{
				float d = Circle(p, { 0.0f, 0.0f }, 0.8f);
				d = Without(d, StarShape(p, { 0.0f, 0.0f }, 5, 0.3f, 0.243f));

				for (int i = 0; i < 5; ++i)
				{
					const vec2 q = Turn(p, static_cast<float>(i) * 1.25663706f);
					d = Without(d, Line(q, { 0.0f, -0.28f }, { 0.0f, -0.6f }, 0.035f));
					d = Without(d, StarShape(q, { 0.0f, -0.86f }, 5, 0.32f, 0.26f, 0.628f));
				}

				return With(d, Ring(p, { 0.0f, 0.0f }, 0.79f, 0.03f));
			}
			case Icon::Card:
				return Box(Turn(p, 0.2f), { 0.0f, 0.0f }, { 0.48f, 0.7f }, 0.07f);
			case Icon::Whistle:
			{
				float d = With(Circle(p, { -0.24f, 0.2f }, 0.46f), Shape(p, { { -0.3f, -0.26f }, { 0.84f, -0.26f }, { 0.84f, 0.06f }, { 0.12f, 0.12f } }));
				d = Without(d, Circle(p, { -0.24f, 0.2f }, 0.17f));
				return With(d, Line(p, { -0.1f, -0.48f }, { -0.16f, -0.8f }, 0.05f), Line(p, { 0.16f, -0.48f }, { 0.24f, -0.8f }, 0.05f), Line(p, { 0.42f, -0.48f }, { 0.6f, -0.76f }, 0.05f));
			}
			case Icon::Trophy:
			{
				float d = Shape(m, { { -0.1f, -0.8f }, { 0.46f, -0.8f }, { 0.42f, -0.2f }, { 0.2f, 0.14f }, { -0.1f, 0.18f } });
				d = With(d, Ring(m, { 0.46f, -0.44f }, 0.24f, 0.06f), Box(p, { 0.0f, 0.34f }, { 0.09f, 0.24f }));
				d = With(d, Box(p, { 0.0f, 0.7f }, { 0.44f, 0.12f }, 0.03f));
				return Without(d, StarShape(p, { 0.0f, -0.4f }, 5, 0.22f, 0.1f));
			}
			case Icon::Star:
				return StarShape(p, { 0.0f, 0.06f }, 5, 0.88f, 0.38f);
			case Icon::Chevron:
				return Shape(p, { { -0.8f, -0.46f }, { 0.0f, -0.2f }, { 0.8f, -0.46f }, { 0.0f, 0.66f } });
			case Icon::ArrowLeft:
				return Draw(Icon::Arrow, { -p.x, p.y });
			case Icon::ArrowUp:
				return Draw(Icon::Arrow, { -p.y, p.x });
			case Icon::ArrowDown:
				return Draw(Icon::Arrow, { p.y, p.x });
			case Icon::Arrow:
				return Shape(p, { { -0.46f, -0.72f }, { 0.66f, 0.0f }, { -0.46f, 0.72f }, { -0.16f, 0.0f } });
			case Icon::Note:
				return With(Ellipse(Turn(p, -0.3f), { -0.54f, 0.42f }, { 0.28f, 0.21f }), Ellipse(Turn(p, -0.3f), { 0.24f, 0.62f }, { 0.28f, 0.21f }), Line(p, { -0.18f, 0.52f }, { -0.18f, -0.62f }, 0.06f),
					With(Line(p, { 0.62f, 0.46f }, { 0.62f, -0.76f }, 0.06f), Shape(p, { { -0.24f, -0.68f }, { 0.68f, -0.84f }, { 0.68f, -0.52f }, { -0.24f, -0.36f } })));
			case Icon::Eye:
			{
				float d = Both(Circle(p, { 0.0f, 0.42f }, 0.94f), Circle(p, { 0.0f, -0.42f }, 0.94f));
				d = Without(d, Circle(p, { 0.0f, 0.0f }, 0.32f));
				return With(d, Circle(p, { 0.0f, 0.0f }, 0.18f));
			}
			case Icon::Check:
				return With(Line(p, { -0.6f, 0.06f }, { -0.18f, 0.5f }, 0.14f), Line(p, { -0.18f, 0.5f }, { 0.64f, -0.5f }, 0.14f));
			case Icon::Sun:
				return With(Circle(p, { 0.0f, 0.0f }, 0.4f), Without(StarShape(p, { 0.0f, 0.0f }, 8, 0.86f, 0.36f), Circle(p, { 0.0f, 0.0f }, 0.52f)));
			case Icon::Moon:
				return Without(Circle(p, { -0.06f, 0.0f }, 0.74f), Circle(p, { 0.3f, -0.2f }, 0.62f));
			case Icon::Rain:
			case Icon::Snow:
			case Icon::Fog:
			case Icon::Storm:
			{
				float d = With(Circle(p, { -0.36f, -0.26f }, 0.3f), Circle(p, { 0.08f, -0.42f }, 0.38f), Circle(p, { 0.48f, -0.22f }, 0.26f), Box(p, { 0.04f, -0.12f }, { 0.66f, 0.16f }, 0.15f));

				if (icon == Icon::Storm)
				{
					return With(d, Bolt(p, { 0.0f, 0.5f }, 0.42f));
				}

				for (int i = 0; i < 3; ++i)
				{
					const float x = -0.4f + 0.42f * static_cast<float>(i);
					d = With(d, icon == Icon::Rain ? Line(p, { x + 0.08f, 0.26f }, { x - 0.1f, 0.7f }, 0.07f)
							: icon == Icon::Snow ? Circle(p, { x, i == 1 ? 0.66f : 0.4f }, 0.12f)
												 : Line(p, { -0.6f + 0.1f * x, 0.24f + 0.24f * static_cast<float>(i) }, { 0.6f + 0.1f * x, 0.24f + 0.24f * static_cast<float>(i) }, 0.06f));
				}

				return d;
			}
			case Icon::Wind:
				return With(Line(p, { -0.84f, -0.24f }, { 0.36f, -0.24f }, 0.07f), Both(Ring(p, { 0.36f, -0.48f }, 0.24f, 0.07f), -Box(p, { 0.12f, -0.36f }, { 0.24f, 0.12f })), Line(p, { -0.84f, 0.08f }, { 0.6f, 0.08f }, 0.07f),
					With(Line(p, { -0.64f, 0.4f }, { 0.2f, 0.4f }, 0.07f), Both(Ring(p, { 0.2f, 0.6f }, 0.2f, 0.07f), -Box(p, { 0.0f, 0.52f }, { 0.2f, 0.12f }))));
			case Icon::Glove:
			{
				float d = Box(p, { 0.02f, 0.2f }, { 0.44f, 0.36f }, 0.12f);

				for (int i = 0; i < 4; ++i)
				{
					const float x = -0.31f + 0.22f * static_cast<float>(i);
					d = With(d, Line(p, { x, 0.0f }, { x, i == 1 || i == 2 ? -0.66f : -0.5f }, 0.1f));
				}

				d = With(d, Line(p, { 0.42f, 0.24f }, { 0.72f, -0.12f }, 0.12f));
				return With(d, Box(p, { 0.02f, 0.74f }, { 0.36f, 0.1f }, 0.03f));
			}
			case Icon::Fist:
			{
				float d = With(Box(p, { 0.0f, -0.04f }, { 0.62f, 0.46f }, 0.16f), Box(p, { 0.02f, 0.58f }, { 0.34f, 0.24f }, 0.04f));

				for (const float x : { -0.3f, 0.0f, 0.3f })
				{
					d = Without(d, Line(p, { x, -0.5f }, { x, -0.1f }, 0.03f));
				}

				return Without(d, Line(p, { -0.5f, 0.06f }, { 0.3f, 0.06f }, 0.035f));
			}
			case Icon::Count:
				break;
			}

			return 1.0f;
		}

		// --- Noise. ---------------------------------------------------------------------------

		float Hash(int x, int y)
		{
			std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u + static_cast<std::uint32_t>(y) * 668265263u;
			h = (h ^ (h >> 13)) * 1274126177u;
			return static_cast<float>((h ^ (h >> 16)) & 0xffffu) / 65535.0f;
		}

		// Smooth, 0..1; repeats after `wrap` cells.
		float Noise(vec2 p, int wrap = 1 << 20, int seed = 0)
		{
			const int x = static_cast<int>(std::floor(p.x)), y = static_cast<int>(std::floor(p.y));
			vec2 f(p.x - static_cast<float>(x), p.y - static_cast<float>(y));
			f = f * f * (3.0f - 2.0f * f);
			const auto at = [&](int i, int j) { return Hash(((x + i) % wrap + wrap) % wrap + seed * 7919, ((y + j) % wrap + wrap) % wrap); };
			return glm::mix(glm::mix(at(0, 0), at(1, 0), f.x), glm::mix(at(0, 1), at(1, 1), f.x), f.y);
		}

		float Cloud(vec2 p, int wrap = 1 << 20, int seed = 0)
		{
			float sum = 0.0f, much = 0.5f;

			for (int i = 0; i < 4; ++i)
			{
				sum += Noise(p, wrap, seed + i) * much;
				p *= 2.0f;
				wrap = wrap < (1 << 18) ? wrap * 2 : wrap;
				much *= 0.5f;
			}

			return sum / 0.9375f;
		}

		float Step(float low, float high, float v)
		{
			const float t = std::clamp((v - low) / (high - low), 0.0f, 1.0f);
			return t * t * (3.0f - 2.0f * t);
		}

		struct Texel
		{
			float Light = 1.0f;
			float Alpha = 1.0f;
		};

		// How far inside a torn edge a point is, in pixels; the paper's torn lip shows white.
		Texel Torn(float inside, vec2 pixel)
		{
			const float rough = (Cloud(pixel * 0.045f, 1 << 20, 3) - 0.5f) * 13.0f + (Noise(pixel * 0.35f, 1 << 20, 9) - 0.5f) * 2.6f;
			const float top = inside + rough;
			const float lip = inside + rough + 3.0f + 3.0f * Noise(pixel * 0.06f, 1 << 20, 5);
			Texel out;
			out.Alpha = std::clamp(lip + 0.5f, 0.0f, 1.0f);
			const float grain = 0.94f + 0.06f * Noise(pixel * 0.9f, 1 << 20, 11) - 0.06f * Step(0.62f, 0.8f, Cloud(pixel * 0.012f, 1 << 20, 21));
			// Above the lip the printed side, which a tint colours; the lip is a shade darker.
			out.Light = top > 0.0f ? grain : 0.72f + 0.1f * Noise(pixel * 0.7f);
			return out;
		}

		Texel Paint(Piece piece, int x, int y, int w, int h)
		{
			const vec2 pixel(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);
			const vec2 size(static_cast<float>(w), static_cast<float>(h));
			const vec2 uv = pixel / size;

			switch (piece)
			{
			case Piece::Strip:
			{
				// The ends lean, as everything here does.
				const float lean = (0.5f - uv.y) * 26.0f;
				const float inside = std::min({ pixel.y - 9.0f, size.y - 9.0f - pixel.y, pixel.x - 24.0f - lean, size.x - 24.0f + lean - pixel.x });
				return Torn(inside, pixel);
			}
			case Piece::Card:
				return Torn(std::min({ pixel.x, pixel.y, size.x - pixel.x, size.y - pixel.y }) - 10.0f, pixel);
			case Piece::Brush:
			{
				const float across = std::abs(uv.y - 0.5f - 0.03f * std::sin(uv.x * 5.0f)) * 2.0f;
				const float bristle = Noise(vec2(uv.x * 5.0f, pixel.y * 0.42f), 1 << 20, 31);
				const float fine = Noise(vec2(uv.x * 26.0f, pixel.y * 0.9f), 1 << 20, 33);
				const float left = 0.012f + 0.05f * Noise(vec2(3.0f, pixel.y * 0.12f)) + 0.018f * Noise(vec2(7.0f, pixel.y * 0.6f));
				const float right = 0.955f - 0.2f * Noise(vec2(11.0f, pixel.y * 0.16f)) * bristle;
				const float dry = Step(0.45f, 1.0f, uv.x) * 0.42f;
				float ink = Step(0.98f, 0.86f, across + 0.1f * bristle);
				ink *= Step(left - 0.006f, left + 0.006f, uv.x) * Step(right + 0.03f, right - 0.01f, uv.x);
				ink *= 1.0f - Step(1.0f - dry - 0.14f, 1.0f - dry + 0.05f, bristle * 0.72f + fine * 0.34f);
				return { 0.92f + 0.08f * bristle, ink };
			}
			case Piece::Splat:
			{
				const vec2 p = uv * 2.0f - 1.0f;
				const float r = glm::length(p * vec2(1.0f, 1.06f));
				const float body = r + 0.16f * (Cloud(uv * 5.0f, 1 << 20, 41) - 0.5f);
				float ink = Step(0.74f, 0.4f, body);
				const float dust = Hash(x, y);
				ink = std::max(ink, dust > 0.55f + 0.5f * Step(0.5f, 0.98f, r) ? Step(1.0f, 0.62f, r) * 0.8f : 0.0f);

				// Blobs flung out, and runs down from the heavy parts.
				for (int i = 0; i < 26; ++i)
				{
					const float a = Hash(i, 71) * 6.2831853f;
					const float away = 0.6f + 0.36f * Hash(i, 72);
					const float size2 = 0.006f + 0.026f * Hash(i, 73) * Hash(i, 74);
					ink = std::max(ink, Step(size2 + 0.004f, size2 - 0.004f, glm::length(p - away * vec2(std::cos(a), std::sin(a)))));
				}

				for (int i = 0; i < 7; ++i)
				{
					const float px = -0.5f + 0.17f * static_cast<float>(i) + 0.05f * Hash(i, 75);
					const float end = 0.62f + 0.34f * Hash(i, 76);
					const float thick = 0.007f + 0.008f * Hash(i, 77);
					const float d = std::min(p.y > 0.2f && p.y < end ? std::abs(p.x - px) - thick : 1.0f, glm::length(p - vec2(px, end)) - thick * 1.5f);
					ink = std::max(ink, Step(0.004f, -0.004f, d));
				}

				return { 1.0f, ink };
			}
			case Piece::Dots:
			{
				const vec2 q = Turn(pixel, 0.785398f) / 15.0f;
				const vec2 cell = q - glm::floor(q) - 0.5f;
				const float r = 0.68f * (1.0f - uv.x) * (1.0f - 0.25f * std::abs(uv.y - 0.5f));
				return { 1.0f, Step(r + 0.05f, r - 0.05f, glm::length(cell)) * Step(0.0f, 0.05f, r) };
			}
			case Piece::Wall:
			{
				// Everything wraps: the periods divide the size.
				float light = 0.62f + 0.2f * (Cloud(uv * 4.0f, 4, 51) - 0.5f) + 0.1f * (Noise(uv * 128.0f, 128, 52) - 0.5f) + 0.06f * (Hash(x, y) - 0.5f);

				// Sheets pasted one over another, each a shade off, with a torn edge between.
				const float tear = 0.05f * (Cloud(uv * 8.0f, 8, 53) - 0.5f);
				const float sheetX = uv.x * 2.0f + tear * 2.0f;
				const float sheetY = uv.y * 3.0f + tear * 3.0f + (static_cast<int>(std::floor(sheetX)) & 1) * 0.5f;
				const int sx = ((static_cast<int>(std::floor(sheetX)) % 2) + 2) % 2;
				const int sy = ((static_cast<int>(std::floor(sheetY)) % 3) + 3) % 3;
				light += 0.12f * (Hash(sx + 5, sy + 9) - 0.5f);
				const float edge = std::min(sheetX - std::floor(sheetX), sheetY - std::floor(sheetY));
				light += 0.16f * Step(0.02f, 0.0f, edge) - 0.1f * Step(0.02f, 0.05f, edge) * Step(0.1f, 0.05f, edge);
				// Creases.
				light -= 0.1f * Step(0.02f, 0.0f, std::abs(Cloud(uv * 3.0f, 3, 57) - 0.5f));
				return { std::clamp(light, 0.0f, 1.0f), 1.0f };
			}
			case Piece::Slant:
			{
				const float lean = (0.5f - uv.y) * 40.0f;
				const float inside = std::min({ pixel.y - 1.0f, size.y - 1.0f - pixel.y, (pixel.x - 22.0f - lean) * 0.95f, (size.x - 22.0f + lean - pixel.x) * 0.95f });
				return { 0.97f + 0.03f * Noise(pixel * 0.3f), std::clamp(inside + 0.5f, 0.0f, 1.0f) };
			}
			case Piece::Count:
				break;
			}

			return {};
		}

		constexpr std::array<std::array<int, 2>, PieceCount> Sizes{ { { 1024, 128 }, { 512, 512 }, { 1024, 128 }, { 512, 512 }, { 512, 512 }, { 512, 512 }, { 256, 128 } } };

		Swim::Tooling::Image Blank(int width, int height)
		{
			Swim::Tooling::Image out;
			out.Width = static_cast<std::uint32_t>(width);
			out.Height = static_cast<std::uint32_t>(height);
			out.Rgba.resize(std::size_t(width) * height * 4);
			return out;
		}

		// Premultiplied, as the interface draws pictures.
		void Write(Swim::Tooling::Image& image, int x, int y, const Texel& texel)
		{
			std::uint8_t* to = &image.Rgba[(std::size_t(y) * image.Width + x) * 4];
			to[0] = to[1] = to[2] = static_cast<std::uint8_t>(std::clamp(texel.Light * texel.Alpha, 0.0f, 1.0f) * 255.0f + 0.5f);
			to[3] = static_cast<std::uint8_t>(std::clamp(texel.Alpha, 0.0f, 1.0f) * 255.0f + 0.5f);
		}

		Swim::Tooling::Image PaintPiece(Piece piece)
		{
			const auto [w, h] = Sizes[static_cast<std::size_t>(piece)];
			Swim::Tooling::Image out = Blank(w, h);

			for (int y = 0; y < h; ++y)
			{
				for (int x = 0; x < w; ++x)
				{
					Write(out, x, y, Paint(piece, x, y, w, h));
				}
			}

			return out;
		}

		Swim::Tooling::Image PaintIcon(Icon icon)
		{
			constexpr float Pixel = 2.0f * 1.12f / static_cast<float>(IconSize); // A little room round each.
			constexpr float Outline = 0.085f;
			Swim::Tooling::Image out = Blank(IconSize, IconSize);

			for (int y = 0; y < IconSize; ++y)
			{
				for (int x = 0; x < IconSize; ++x)
				{
					const vec2 p((static_cast<float>(x) + 0.5f) * Pixel - 1.12f, (static_cast<float>(y) + 0.5f) * Pixel - 1.12f);
					const float d = Draw(icon, p);
					const float fill = std::clamp(0.5f - d / Pixel, 0.0f, 1.0f);
					const float all = std::clamp(0.5f - (d - Outline) / Pixel, 0.0f, 1.0f);
					// The rim is nearly black whatever colour is laid over it.
					Write(out, x, y, { all > 0.0f ? glm::mix(0.03f, 1.0f, fill) : 0.0f, all });
				}
			}

			return out;
		}

	} // namespace

	void AddInterface(Swim::AssetBaker::Baker& baker)
	{
		for (int i = 0; i < PieceCount; ++i)
		{
			baker.AddPicture(FileOf(static_cast<Piece>(i)), [i] { return PaintPiece(static_cast<Piece>(i)); });
		}

		for (int i = 0; i < IconCount; ++i)
		{
			baker.AddPicture(FileOf(static_cast<Icon>(i)), [i] { return PaintIcon(static_cast<Icon>(i)); });
		}
	}

} // namespace SuperStrikers::Bake
