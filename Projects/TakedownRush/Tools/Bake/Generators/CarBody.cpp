#include "Tools/Bake/Generators/CarBody.h"

#include "Tools/Bake/Generators/ZFightCheck.h"
#include "Tools/Bake/Generators/CarModel.h"
#include "Engine/Math/Easing.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>

namespace TakedownRush
{

	namespace
	{

		constexpr float CreaseDegrees = 34.0f;
		const glm::mat3 Upright(1.0f);

		enum class LampStyle : std::uint8_t
		{
			Slant, // Swept-back slim housings with twin projectors.
			Round, // Two round lamps a side.
			Block, // Plain rectangular units.
			Tall,  // Stacked, vans and trucks.
		};

		enum class TailStyle : std::uint8_t
		{
			Twin, // Two round lamps a side.
			Bar,  // A full-width strip.
			Block,
			Tall,
		};

		// A body's lines. Heights are metres above the bottom of the collision box; u runs 0 at
		// the nose to 1 at the tail; widths are fractions of the collision half width.
		struct Lines
		{
			float NoseTop = 0.5f;	// Leading edge of the bonnet.
			float Cowl = 0.72f;		// Bonnet at the windscreen.
			float Belt = 0.8f;		// Waistline at the back of the doors.
			float Deck = 0.82f;		// Boot lid.
			float TailTop = 0.76f;	// Trailing edge of the boot.
			float Sill = 0.03f;		// Underside.
			float ScreenU = 0.34f;	// Windscreen base.
			float RoofU = 0.5f;		// Its top.
			float RearU = 0.7f;		// Back of the roof.
			float DeckU = 0.87f;	// Foot of the back window.
			float Roof = 1.22f;		// Roof height at its crown.
			float RoofWidth = 0.7f;
			float GlassWidth = 0.86f; // Glasshouse at the waist.
			float NoseWidth = 0.84f;
			float TailWidth = 0.9f;
			float NoseBow = 0.3f; // Metres the front corners are swept back.
			float TailBow = 0.13f;
			float NoseRake = 0.12f; // Metres the bonnet edge sits behind the bumper.
			float TailRake = 0.06f;
			float Tuck = 0.1f;	   // Tumblehome under the waist: how far the sills pull in.
			float Haunch = 0.045f; // Height of the wings over the wheels.
			float Boxy = 0.0f;	   // 0 round shoulders, 1 square ones.
			LampStyle Lamps = LampStyle::Slant;
			TailStyle Tails = TailStyle::Twin;
			int SidePillars = 1;
			float PillarAt = 0.56f; // Where the (first) side pillar stands, 0..1 of the roof.
			int Pipes = 2;
			float PipeX = 0.5f;
			bool Bed = false;	  // Pickups: an open load bed behind the cab.
			float Raise = 0.0f;	  // Monster trucks sit above their wheels.
			bool BareFront = false; // Hot rods: a narrow bonnet between open wheels.
			float ShellEnd = 1.0f; // Trucks: the bodywork ends behind the cab.
		};

		Lines LinesOf(BodyStyle style)
		{
			Lines l;

			switch (style)
			{
			case BodyStyle::Hatch:
				l.NoseTop = 0.5f;
				l.Cowl = 0.76f;
				l.Belt = 0.86f;
				l.Deck = 0.84f;
				l.TailTop = 0.8f;
				l.ScreenU = 0.29f;
				l.RoofU = 0.46f;
				l.RearU = 0.87f;
				l.DeckU = 0.985f;
				l.Roof = 1.31f;
				l.RoofWidth = 0.74f;
				l.Tails = TailStyle::Block;
				l.Pipes = 1;
				l.PipeX = 0.46f;
				l.NoseBow = 0.26f;
				l.PillarAt = 0.5f;
				break;
			case BodyStyle::Rally:
				l.NoseTop = 0.52f;
				l.Cowl = 0.78f;
				l.Belt = 0.88f;
				l.Deck = 0.88f;
				l.TailTop = 0.84f;
				l.ScreenU = 0.31f;
				l.RoofU = 0.47f;
				l.RearU = 0.82f;
				l.DeckU = 0.97f;
				l.Roof = 1.3f;
				l.RoofWidth = 0.74f;
				l.Haunch = 0.07f;
				l.Tails = TailStyle::Block;
				l.Pipes = 1;
				l.PipeX = 0.42f;
				l.NoseBow = 0.24f;
				break;
			case BodyStyle::Coupe:
				l.NoseTop = 0.46f;
				l.Cowl = 0.7f;
				l.Belt = 0.8f;
				l.Deck = 0.82f;
				l.TailTop = 0.79f;
				l.ScreenU = 0.35f;
				l.RoofU = 0.51f;
				l.RearU = 0.66f;
				l.DeckU = 0.88f;
				l.Roof = 1.19f;
				l.RoofWidth = 0.68f;
				l.PillarAt = 0.72f;
				break;
			case BodyStyle::Muscle:
				l.NoseTop = 0.66f;
				l.Cowl = 0.8f;
				l.Belt = 0.86f;
				l.Deck = 0.86f;
				l.TailTop = 0.84f;
				l.ScreenU = 0.38f;
				l.RoofU = 0.5f;
				l.RearU = 0.68f;
				l.DeckU = 0.86f;
				l.Roof = 1.25f;
				l.RoofWidth = 0.72f;
				l.NoseWidth = 0.93f;
				l.TailWidth = 0.95f;
				l.NoseBow = 0.1f;
				l.TailBow = 0.06f;
				l.NoseRake = -0.05f; // A shark nose: the bonnet edge leads.
				l.Boxy = 0.7f;
				l.Haunch = 0.055f;
				l.Lamps = LampStyle::Round;
				l.Tails = TailStyle::Bar;
				l.PillarAt = 0.74f;
				l.PipeX = 0.62f;
				break;
			case BodyStyle::Super:
				l.NoseTop = 0.3f;
				l.Cowl = 0.62f;
				l.Belt = 0.76f;
				l.Deck = 0.8f;
				l.TailTop = 0.78f;
				l.Sill = 0.02f;
				l.ScreenU = 0.25f;
				l.RoofU = 0.45f;
				l.RearU = 0.58f;
				l.DeckU = 0.9f;
				l.Roof = 1.07f;
				l.RoofWidth = 0.6f;
				l.GlassWidth = 0.8f;
				l.NoseWidth = 0.86f;
				l.NoseBow = 0.42f;
				l.TailBow = 0.16f;
				l.NoseRake = 0.3f;
				l.Haunch = 0.09f;
				l.PillarAt = 0.86f;
				l.PipeX = 0.24f;
				break;
			case BodyStyle::GrandTourer:
				l.NoseTop = 0.44f;
				l.Cowl = 0.72f;
				l.Belt = 0.8f;
				l.Deck = 0.8f;
				l.TailTop = 0.73f;
				l.ScreenU = 0.41f;
				l.RoofU = 0.55f;
				l.RearU = 0.68f;
				l.DeckU = 0.93f;
				l.Roof = 1.2f;
				l.RoofWidth = 0.66f;
				l.NoseWidth = 0.82f;
				l.TailWidth = 0.86f;
				l.NoseBow = 0.36f;
				l.TailBow = 0.18f;
				l.Haunch = 0.06f;
				l.PillarAt = 0.8f;
				l.PipeX = 0.55f;
				break;
			case BodyStyle::HotRod:
				l.NoseTop = 0.72f;
				l.Cowl = 0.84f;
				l.Belt = 0.88f;
				l.Deck = 0.88f;
				l.TailTop = 0.7f;
				l.ScreenU = 0.5f;
				l.RoofU = 0.57f;
				l.RearU = 0.72f;
				l.DeckU = 0.82f;
				l.Roof = 1.17f;
				l.RoofWidth = 0.74f;
				l.GlassWidth = 0.84f;
				l.NoseWidth = 0.5f;
				l.TailWidth = 0.86f;
				l.NoseBow = 0.04f;
				l.TailBow = 0.12f;
				l.NoseRake = 0.05f;
				l.TailRake = 0.2f;
				l.Haunch = 0.1f;
				l.Boxy = 0.25f;
				l.Lamps = LampStyle::Round;
				l.Tails = TailStyle::Twin;
				l.BareFront = true;
				l.SidePillars = 0;
				l.PipeX = 0.98f;
				break;
			case BodyStyle::Interceptor:
				l.NoseTop = 0.6f;
				l.Cowl = 0.84f;
				l.Belt = 0.94f;
				l.Deck = 0.94f;
				l.TailTop = 0.9f;
				l.ScreenU = 0.33f;
				l.RoofU = 0.46f;
				l.RearU = 0.7f;
				l.DeckU = 0.84f;
				l.Roof = 1.42f;
				l.RoofWidth = 0.74f;
				l.NoseWidth = 0.9f;
				l.TailWidth = 0.93f;
				l.NoseBow = 0.18f;
				l.TailBow = 0.08f;
				l.NoseRake = 0.06f;
				l.Boxy = 0.45f;
				l.Tails = TailStyle::Block;
				l.PipeX = 0.6f;
				break;
			case BodyStyle::Sedan:
			case BodyStyle::Taxi:
				l.NoseTop = 0.62f;
				l.Cowl = 0.88f;
				l.Belt = 0.97f;
				l.Deck = 0.98f;
				l.TailTop = 0.93f;
				l.Sill = 0.06f;
				l.ScreenU = 0.31f;
				l.RoofU = 0.45f;
				l.RearU = 0.7f;
				l.DeckU = 0.85f;
				l.Roof = 1.46f;
				l.RoofWidth = 0.73f;
				l.NoseBow = 0.2f;
				l.TailBow = 0.09f;
				l.Boxy = 0.3f;
				l.Tails = TailStyle::Block;
				l.Lamps = LampStyle::Block;
				l.Pipes = 1;
				break;
			case BodyStyle::Pickup:
			case BodyStyle::Monster:
				l.NoseTop = 0.92f;
				l.Cowl = 1.05f;
				l.Belt = 1.1f;
				l.Deck = 1.08f;
				l.TailTop = 1.07f;
				l.Sill = 0.1f;
				l.ScreenU = 0.3f;
				l.RoofU = 0.4f;
				l.RearU = 0.565f;
				l.DeckU = 0.585f;
				l.Roof = 1.68f;
				l.RoofWidth = 0.76f;
				l.GlassWidth = 0.88f;
				l.NoseWidth = 0.94f;
				l.TailWidth = 0.97f;
				l.NoseBow = 0.12f;
				l.TailBow = 0.02f;
				l.NoseRake = 0.04f;
				l.TailRake = 0.0f;
				l.Boxy = 0.8f;
				l.Haunch = 0.03f;
				l.Lamps = LampStyle::Block;
				l.Tails = TailStyle::Tall;
				l.Bed = true;
				l.PillarAt = 0.62f;
				l.PipeX = 0.7f;
				break;
			case BodyStyle::Van:
				l.NoseTop = 0.82f;
				l.Cowl = 1.06f;
				l.Belt = 1.14f;
				l.Deck = 1.14f;
				l.TailTop = 1.14f;
				l.Sill = 0.05f;
				l.ScreenU = 0.13f;
				l.RoofU = 0.27f;
				l.RearU = 0.97f;
				l.DeckU = 0.992f;
				l.Roof = 1.98f;
				l.RoofWidth = 0.86f;
				l.GlassWidth = 0.95f;
				l.NoseWidth = 0.92f;
				l.TailWidth = 0.97f;
				l.NoseBow = 0.16f;
				l.TailBow = 0.03f;
				l.TailRake = 0.0f;
				l.Boxy = 0.7f;
				l.Haunch = 0.0f;
				l.Lamps = LampStyle::Block;
				l.Tails = TailStyle::Tall;
				l.SidePillars = 2;
				l.PillarAt = 0.24f;
				l.Pipes = 0;
				break;
			case BodyStyle::Bus:
				l.NoseTop = 1.02f;
				l.Cowl = 1.08f;
				l.Belt = 1.12f;
				l.Deck = 1.12f;
				l.TailTop = 1.12f;
				l.Sill = 0.02f;
				l.ScreenU = 0.004f;
				l.RoofU = 0.035f;
				l.RearU = 0.982f;
				l.DeckU = 0.998f;
				l.Roof = 2.92f;
				l.RoofWidth = 0.93f;
				l.GlassWidth = 0.985f;
				l.NoseWidth = 0.97f;
				l.TailWidth = 0.98f;
				l.NoseBow = 0.1f;
				l.TailBow = 0.03f;
				l.NoseRake = 0.03f;
				l.TailRake = 0.0f;
				l.Tuck = 0.02f;
				l.Boxy = 1.0f;
				l.Haunch = 0.0f;
				l.Lamps = LampStyle::Tall;
				l.Tails = TailStyle::Tall;
				l.SidePillars = 7;
				l.PillarAt = 0.125f;
				l.Pipes = 0;
				break;
			case BodyStyle::Truck:
				l.NoseTop = 1.2f;
				l.Cowl = 1.26f;
				l.Belt = 1.3f;
				l.Deck = 1.3f;
				l.TailTop = 1.3f;
				l.Sill = 0.05f;
				l.ScreenU = 0.02f;
				l.RoofU = 0.055f;
				l.RearU = 0.225f;
				l.DeckU = 0.23f;
				l.Roof = 2.6f;
				l.RoofWidth = 0.84f;
				l.GlassWidth = 0.95f;
				l.NoseWidth = 0.95f;
				l.TailWidth = 0.98f;
				l.NoseBow = 0.14f;
				l.TailBow = 0.0f;
				l.NoseRake = 0.05f;
				l.TailRake = 0.0f;
				l.Tuck = 0.03f;
				l.Boxy = 0.9f;
				l.Haunch = 0.0f;
				l.Lamps = LampStyle::Tall;
				l.Tails = TailStyle::Tall;
				l.SidePillars = 1;
				l.PillarAt = 0.68f;
				l.Pipes = 0;
				l.ShellEnd = 0.235f;
				break;
			default:
				break;
			}

			return l;
		}

		// Fritsch-Carlson monotone cubic through (u, value) keys: smooth lines that never overshoot.
		float Curve(const std::vector<glm::vec2>& keys, float u)
		{
			const std::size_t n = keys.size();

			if (n == 0)
			{
				return 0.0f;
			}

			if (n == 1 || u <= keys.front().x)
			{
				return keys.front().y;
			}

			if (u >= keys.back().x)
			{
				return keys.back().y;
			}

			std::size_t i = 0;

			while (i + 2 < n && u > keys[i + 1].x)
			{
				++i;
			}

			const auto slope = [&](std::size_t k)
			{
				return (keys[k + 1].y - keys[k].y) / std::max(keys[k + 1].x - keys[k].x, 1e-5f);
			};
			const auto tangent = [&](std::size_t k)
			{
				if (k == 0)
				{
					return slope(0);
				}

				if (k == n - 1)
				{
					return slope(n - 2);
				}

				const float a = slope(k - 1);
				const float b = slope(k);
				return a * b <= 0.0f ? 0.0f : 2.0f * a * b / (a + b);
			};
			const float h = keys[i + 1].x - keys[i].x;
			const float t = (u - keys[i].x) / std::max(h, 1e-5f);
			const float t2 = t * t;
			const float t3 = t2 * t;
			return (2.0f * t3 - 3.0f * t2 + 1.0f) * keys[i].y + (t3 - 2.0f * t2 + t) * h * tangent(i) + (3.0f * t2 - 2.0f * t3) * keys[i + 1].y +
				(t3 - t2) * h * tangent(i + 1);
		}

		// The surfaces of one body and everything hung on them.
		class Shell
		{

		  public:
			explicit Shell(BodyStyle value) : style(value), l(LinesOf(value))
			{
				he = BodyHalfExtents(style);
				radius = BodyWheelRadius(style);
				wheels = WheelPositions(style);
				floor = -he.y + (style == BodyStyle::Monster ? 0.5f : 0.0f);
				const float mid = l.ScreenU + (l.DeckU - l.ScreenU) * 0.5f;
				top = { { 0.0f, l.NoseTop }, { l.ScreenU * 0.35f, glm::mix(l.NoseTop, l.Cowl, 0.55f) }, { l.ScreenU, l.Cowl }, { mid, glm::mix(l.Cowl, l.Belt, 0.8f) },
					{ l.DeckU, l.Deck }, { 1.0f, l.TailTop } };
				std::sort(top.begin(), top.end(), [](const glm::vec2& a, const glm::vec2& b) { return a.x < b.x; });
				width = { { 0.0f, l.NoseWidth }, { 0.05f, glm::mix(l.NoseWidth, 1.0f, 0.55f) }, { 0.16f, 0.985f }, { 0.5f, 0.99f }, { 0.8f, 1.0f },
					{ 0.95f, glm::mix(l.TailWidth, 1.0f, 0.5f) }, { 1.0f, l.TailWidth } };

				if (l.BareFront)
				{
					width = { { 0.0f, l.NoseWidth * 0.92f }, { 0.34f, l.NoseWidth * 1.08f }, { 0.52f, 0.86f }, { 0.75f, 0.96f }, { 1.0f, l.TailWidth } };
				}
			}

			FlatMesh Build()
			{
				BuildPanels();
				BuildArches();
				BuildGlasshouse();
				BuildSeams();
				BuildFront();
				BuildRear();
				BuildSides();
				BuildCharacter();
				Bow();
				SeparateLayers(mesh); // Stripes, lamps and linings a hair off the panels flicker otherwise.
				mesh.SmoothNormals(CreaseDegrees);
				Accents();
				mesh.CloseSeams();
				return std::move(mesh);
			}

			std::vector<glm::vec3> Pipes() const
			{
				std::vector<glm::vec3> out;

				if (l.Pipes == 0)
				{
					return out;
				}

				if (l.BareFront)
				{
					// Side pipes, ending ahead of the rear wheels.
					const float z = wheels[3].z - radius * 1.08f - 0.1f;
					return { { -he.x * l.PipeX, floor + 0.14f, z }, { he.x * l.PipeX, floor + 0.14f, z } };
				}

				const float z = he.z + 0.1f;
				const float x = he.x * l.TailWidth * l.PipeX;
				const float y = style == BodyStyle::Super ? floor + 0.3f : floor + l.Sill + 0.1f;
				out.push_back(Bowed({ x, y, z }));

				if (l.Pipes > 1)
				{
					out.push_back(Bowed({ -x, y, z }));
				}

				return out;
			}

		  private:
			float Z(float u) const { return -he.z + 2.0f * he.z * u; }

			float U(float z) const { return (z + he.z) / (2.0f * he.z); }

			bool Covered(const glm::vec3& wheel) const { return style != BodyStyle::Monster && !(l.BareFront && wheel.z < 0.0f); }

			float ArchRadius() const { return radius + (style == BodyStyle::Bus || style == BodyStyle::Truck ? 0.1f : 0.065f); }

			// 1 over an axle, 0 clear of the arch.
			float Haunch(float z) const
			{
				float best = 0.0f;

				for (const auto& wheel : wheels)
				{
					if (Covered(wheel))
					{
						const float d = std::abs(z - wheel.z) / (ArchRadius() * 1.75f);
						best = std::max(best, d < 1.0f ? 0.5f + 0.5f * std::cos(d * glm::pi<float>()) : 0.0f);
					}
				}

				return best;
			}

			float Top(float u) const
			{
				float y = floor + Curve(top, u);
				const float z = Z(u);

				// The wings always clear the tyres.
				for (const auto& wheel : wheels)
				{
					if (!Covered(wheel))
					{
						continue;
					}

					const float d = std::abs(z - wheel.z) / (ArchRadius() * 1.5f);

					if (d < 1.0f)
					{
						const float need = wheel.y + ArchRadius() + 0.09f;
						y = std::max(y, glm::mix(y, need, Engine::SmoothStep(1.0f, 0.35f, d)));
					}
				}

				return y;
			}

			float Width(float u) const
			{
				float w = he.x * Curve(width, u);
				const float z = Z(u);

				for (const auto& wheel : wheels)
				{
					if (!Covered(wheel))
					{
						continue;
					}

					const float d = std::abs(z - wheel.z) / (ArchRadius() * 1.6f);

					if (d < 1.0f)
					{
						const float outer = std::abs(wheel.x) + WheelWidth(style, wheel.z > 0.0f) * 0.5f + 0.02f;
						w = std::max(w, glm::mix(w, outer, Engine::SmoothStep(1.0f, 0.4f, d)));
					}
				}

				return w;
			}

			// The right half of a section, q from 0 at the sill to 1 on the centre line.
			glm::vec3 Point(float u, float q) const
			{
				static constexpr int Count = 11;
				const float box = l.Boxy;
				const float tuck = l.Tuck;
				// Sill, rocker, lower door, swage line, shoulder, wing crown, bonnet.
				const glm::vec2 keys[Count] = {
					{ 1.0f - tuck, 0.0f },
					{ 1.0f - tuck * 0.55f, 0.07f },
					{ 1.0f - tuck * 0.22f, 0.26f },
					{ 0.985f, 0.5f },
					{ 1.0f, 0.655f },
					{ glm::mix(0.975f, 0.99f, box), 0.79f },
					{ glm::mix(0.925f, 0.965f, box), glm::mix(0.92f, 0.94f, box) },
					{ glm::mix(0.82f, 0.9f, box), 0.99f },
					{ 0.6f, 1.0f },
					{ 0.3f, 1.0f },
					{ 0.0f, 1.0f },
				};
				const float s = std::clamp(q, 0.0f, 1.0f) * static_cast<float>(Count - 1);
				const int i = std::min(static_cast<int>(s), Count - 2);
				const float t = s - static_cast<float>(i);
				const glm::vec2 p0 = i > 0 ? keys[i - 1] : keys[0] * 2.0f - keys[1];
				const glm::vec2 p1 = keys[i];
				const glm::vec2 p2 = keys[i + 1];
				const glm::vec2 p3 = i + 2 < Count ? keys[i + 2] : glm::vec2(-keys[Count - 2].x, keys[Count - 2].y);
				const glm::vec2 c = 0.5f * ((2.0f * p1) + (p2 - p0) * t + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t * t + (3.0f * p1 - p0 - 3.0f * p2 + p3) * t * t * t);
				const float z = Z(u);
				const float y0 = floor + l.Sill;
				const float y1 = Top(u);
				float x = Width(u) * std::max(c.x, 0.0f);
				float y = y0 + (y1 - y0) * c.y;
				// The bonnet's crown between raised wings.
				const float across = std::max(c.x, 0.0f);
				y += Engine::SmoothStep(0.75f, 1.0f, c.y) * (0.028f * (1.0f - across * across) + l.Haunch * Haunch(z) * std::exp(-std::pow((across - 0.8f) / 0.17f, 2.0f)));

				// Rounded ends: the last few centimetres turn in all round.
				const float end = std::min(u, 1.0f - u) * 2.0f * he.z;
				const float round = glm::mix(0.075f, 0.045f, l.Boxy);

				if (end < round && l.ShellEnd >= 1.0f)
				{
					const float k = 1.0f - end / round;
					const float in = round * (1.0f - std::sqrt(std::max(0.0f, 1.0f - k * k)));
					x = std::max(0.0f, x - in * std::min(1.0f, across * 1.4f));
					y += c.y > 0.5f ? -in * 0.8f : in * 0.5f;
				}

				return { x, y, z };
			}

			// How high the arch cuts into the side at z (the plain sill elsewhere).
			float Cut(float z) const
			{
				float cut = floor + l.Sill;

				for (const auto& wheel : wheels)
				{
					if (Covered(wheel))
					{
						const float a = ArchRadius();
						const float d = std::abs(z - wheel.z);

						if (d < a)
						{
							cut = std::max(cut, wheel.y + std::sqrt(a * a - d * d));
						}
					}
				}

				return cut;
			}

			// The q where the side reaches height y.
			float AtHeight(float u, float y) const
			{
				float lo = 0.0f;
				float hi = 0.72f;

				for (int k = 0; k < 18; ++k)
				{
					const float mid = (lo + hi) * 0.5f;
					(Point(u, mid).y < y ? lo : hi) = mid;
				}

				return (lo + hi) * 0.5f;
			}

			static glm::vec3 Mirror(const glm::vec3& p) { return { -p.x, p.y, p.z }; }

			// A quad and its mirror image, facing `out`.
			void Both(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d, int swatch, const glm::vec3& out)
			{
				mesh.Quad(a, b, c, d, swatch, &out);
				const glm::vec3 m = Mirror(out);
				mesh.Quad(Mirror(a), Mirror(b), Mirror(c), Mirror(d), swatch, &m);
			}

			void BoxBoth(const glm::vec3& centre, const glm::vec3& half, int swatch)
			{
				mesh.Box(centre, half, Upright, swatch);
				mesh.Box(Mirror(centre), half, Upright, swatch);
			}

			// A bar right across, in pieces, so that it follows the bow of the nose or the tail.
			void Bar(const glm::vec3& centre, const glm::vec3& half, int swatch)
			{
				constexpr int Pieces = 14;
				std::vector<std::vector<glm::vec3>> rings;

				for (int i = 0; i <= Pieces; ++i)
				{
					const float x = centre.x + half.x * (2.0f * static_cast<float>(i) / static_cast<float>(Pieces) - 1.0f);
					rings.push_back({ { x, centre.y - half.y, centre.z - half.z }, { x, centre.y + half.y, centre.z - half.z }, { x, centre.y + half.y, centre.z + half.z },
						{ x, centre.y - half.y, centre.z + half.z } });
				}

				mesh.Loft(rings, swatch, true, true);
			}

			std::vector<float> Stations() const
			{
				std::vector<float> us;
				const float end = l.ShellEnd;
				const int steps = he.z > 4.0f ? 64 : 52;

				for (int i = 0; i <= steps; ++i)
				{
					us.push_back(end * static_cast<float>(i) / static_cast<float>(steps));
				}

				for (const float d : { 0.006f, 0.016f, 0.03f, 0.05f, 0.075f })
				{
					us.push_back(d / (2.0f * he.z));

					if (end >= 1.0f)
					{
						us.push_back(1.0f - d / (2.0f * he.z));
					}
				}

				std::vector<float> fixed;

				for (const auto& wheel : wheels)
				{
					if (wheel.x < 0.0f || !Covered(wheel))
					{
						continue;
					}

					const float a = ArchRadius();
					const float c = U(wheel.z);

					// Drop the even stations under the arch, then follow the circle.
					us.erase(std::remove_if(us.begin(), us.end(), [&](float u) { return std::abs(Z(u) - wheel.z) < a + 0.012f; }), us.end());

					for (int k = 0; k <= 20; ++k)
					{
						const float angle = glm::pi<float>() * static_cast<float>(k) / 20.0f;
						fixed.push_back(c - a * 0.9999f * std::cos(angle) / (2.0f * he.z));
					}

					fixed.push_back(c - (a + 0.002f) / (2.0f * he.z));
					fixed.push_back(c + (a + 0.002f) / (2.0f * he.z));
				}

				us.insert(us.end(), fixed.begin(), fixed.end());
				us.erase(std::remove_if(us.begin(), us.end(), [&](float u) { return u < 0.0f || u > end + 1e-5f; }), us.end());
				std::sort(us.begin(), us.end());
				us.erase(std::unique(us.begin(), us.end(), [](float a, float b) { return std::abs(a - b) < 1e-5f; }), us.end());
				return us;
			}

			void BuildPanels()
			{
				constexpr int Side = 13;
				constexpr int Upper = 9;
				constexpr float Split = 0.7f; // Where the wing turns into the bonnet.
				const std::vector<float> us = Stations();
				std::vector<std::vector<glm::vec3>> rows;

				for (const float u : us)
				{
					std::vector<glm::vec3> row;
					const float q0 = AtHeight(u, Cut(Z(u)));

					for (int k = 0; k < Side; ++k)
					{
						row.push_back(Point(u, glm::mix(q0, Split, static_cast<float>(k) / static_cast<float>(Side))));
					}

					for (int k = 0; k <= Upper; ++k)
					{
						row.push_back(Point(u, glm::mix(Split, 1.0f, static_cast<float>(k) / static_cast<float>(Upper))));
					}

					rows.push_back(std::move(row));
				}

				const bool lowTrim = style == BodyStyle::Rally || style == BodyStyle::Pickup || style == BodyStyle::Monster || style == BodyStyle::Van;

				for (std::size_t r = 0; r + 1 < rows.size(); ++r)
				{
					const float u = (us[r] + us[r + 1]) * 0.5f;

					for (std::size_t k = 0; k + 1 < rows[r].size(); ++k)
					{
						const glm::vec3& a = rows[r][k];
						const glm::vec3& b = rows[r + 1][k];
						const glm::vec3& c = rows[r + 1][k + 1];
						const glm::vec3& d = rows[r][k + 1];
						const glm::vec3 centre(0.0f, floor + l.Sill + 0.25f, a.z);
						const glm::vec3 out = (a + b + c + d) * 0.25f - centre + glm::vec3(0.02f, 0.02f, 0.0f);

						// The bed of a pickup is open: no lid behind the cab.
						if (l.Bed && u > l.DeckU + 0.008f && u < 0.965f && a.x < Width(u) * 0.885f && k > static_cast<std::size_t>(Side))
						{
							continue;
						}

						const bool dark = lowTrim && std::max(a.y, d.y) < floor + l.Sill + 0.16f;
						Both(a, b, c, d, dark ? SwTrim : SwPaint, out);
					}

					// The floor pan, dark, a hand's breadth up inside the sills.
					const float inner = std::max(rows[r][0].x, rows[r + 1][0].x);
					const glm::vec3 down(0, -1, 0);
					const float y = floor + l.Sill;
					const bool arch = Cut(Z(u)) > y + 0.01f;
					const float x = arch ? inner - WheelWidth(style, Z(u) > 0.0f) - 0.12f : inner;
					mesh.Quad({ -x, y, Z(us[r]) }, { x, y, Z(us[r]) }, { x, y, Z(us[r + 1]) }, { -x, y, Z(us[r + 1]) }, SwInterior, &down);
				}

				// The end faces.
				const auto cap = [&](const std::vector<glm::vec3>& row, const glm::vec3& out)
				{
					for (std::size_t k = 0; k + 1 < row.size(); ++k)
					{
						Both({ 0.0f, row[k].y, row[k].z }, row[k], row[k + 1], { 0.0f, row[k + 1].y, row[k + 1].z }, SwPaint, out);
					}
				};
				cap(rows.front(), { 0, 0, -1 });
				cap(rows.back(), { 0, 0, 1 });

				if (l.Bed)
				{
					BuildBed();
				}
			}

			void BuildBed()
			{
				const float z0 = Z(l.DeckU + 0.008f);
				const float z1 = Z(0.965f);
				const float w = Width(0.8f) * 0.87f;
				const float rim = Top(0.8f);
				const float base = rim - 0.42f;
				const glm::vec3 up(0, 1, 0);
				mesh.Quad({ -w, base, z0 }, { w, base, z0 }, { w, base, z1 }, { -w, base, z1 }, SwMetalDark, &up);
				Both({ w, base, z0 }, { w, base, z1 }, { w, rim, z1 }, { w, rim, z0 }, SwMetalDark, { -1, 0, 0 });
				const glm::vec3 back(0, 0, 1);
				const glm::vec3 front(0, 0, -1);
				mesh.Quad({ -w, base, z0 }, { w, base, z0 }, { w, rim, z0 }, { -w, rim, z0 }, SwMetalDark, &back);
				mesh.Quad({ -w, base, z1 }, { w, base, z1 }, { w, rim, z1 }, { -w, rim, z1 }, SwMetalDark, &front);

				for (int k = 0; k < 7; ++k)
				{
					const float x = w * (-0.84f + 0.28f * static_cast<float>(k));
					mesh.Box({ x, base + 0.012f, (z0 + z1) * 0.5f }, { 0.035f, 0.012f, (z1 - z0) * 0.48f }, Upright, SwTrim);
				}

				BoxBoth({ w + 0.045f, rim + 0.012f, (z0 + z1) * 0.5f }, { 0.05f, 0.014f, (z1 - z0) * 0.5f }, SwTrim);
			}

			void BuildArches()
			{
				const bool flares = style == BodyStyle::Rally || style == BodyStyle::Pickup || style == BodyStyle::Hatch;

				for (const auto& wheel : wheels)
				{
					if (wheel.x < 0.0f || !Covered(wheel))
					{
						continue;
					}

					const float a = ArchRadius();
					constexpr int Steps = 26;
					const float drop = std::asin(std::clamp((wheel.y - floor - l.Sill) / a, 0.0f, 0.95f));
					const float deep = WheelWidth(style, wheel.z > 0.0f) + 0.16f;

					const auto at = [&](int k, float r)
					{
						const float angle = -drop * 0.98f + (glm::pi<float>() + drop * 1.96f) * static_cast<float>(k) / static_cast<float>(Steps);
						return glm::vec3(0.0f, wheel.y + std::sin(angle) * r, wheel.z - std::cos(angle) * r);
					};
					const auto skin = [&](const glm::vec3& p)
					{
						const float u = std::clamp(U(p.z), 0.004f, 0.996f);
						return Point(u, AtHeight(u, p.y)).x;
					};

					for (int k = 0; k < Steps; ++k)
					{
						const float lip = flares ? 0.075f : 0.035f;
						const float proud = flares ? 0.03f : 0.012f;
						glm::vec3 a0 = at(k, a);
						glm::vec3 a1 = at(k + 1, a);
						glm::vec3 m0 = at(k, a + lip * 0.55f);
						glm::vec3 m1 = at(k + 1, a + lip * 0.55f);
						glm::vec3 b0 = at(k, a + lip);
						glm::vec3 b1 = at(k + 1, a + lip);
						a0.x = skin(a0) + proud;
						a1.x = skin(a1) + proud;
						m0.x = skin(m0) + proud * 0.95f;
						m1.x = skin(m1) + proud * 0.95f;
						b0.x = skin(b0) - 0.002f;
						b1.x = skin(b1) - 0.002f;
						const int swatch = flares ? SwTrim : SwPaint;
						Both(a0, a1, m1, m0, swatch, { 1, 0, 0 });
						Both(m0, m1, b1, b0, swatch, { 1, 0, 0 });
						// The well behind it.
						const glm::vec3 i0(a0.x - deep, a0.y, a0.z);
						const glm::vec3 i1(a1.x - deep, a1.y, a1.z);
						const glm::vec3 in = glm::vec3(0.0f, wheel.y, wheel.z) - glm::vec3(0.0f, a0.y, a0.z);
						Both(a0, a1, i1, i0, SwInterior, in);
						Both({ i0.x, wheel.y, wheel.z }, i0, i1, { i0.x, wheel.y, wheel.z }, SwInterior, { 1, 0, 0 });
					}
				}
			}

			struct CabinSection
			{
				glm::vec3 Belt, Rail, Centre;
			};

			// t: 0 windscreen base, 1 its top, 2 back of the roof, 3 foot of the back window.
			CabinSection Cabin(float t) const
			{
				const float us[4] = { l.ScreenU, l.RoofU, l.RearU, l.DeckU };
				const int i = std::clamp(static_cast<int>(t), 0, 2);
				const float f = t - static_cast<float>(i);
				const float u = glm::mix(us[i], us[i + 1], f);
				CabinSection s;
				const float w = Width(u);
				const float belt = Top(u) - 0.035f;
				const float roof = floor + l.Roof;
				float rise = 1.0f;

				if (i == 0)
				{
					rise = 1.0f - std::pow(1.0f - f, 1.35f);
				}
				else if (i == 2)
				{
					rise = 1.0f - std::pow(f, 1.45f);
				}

				// The roof is a shallow arc, highest a third of the way back.
				const float arc = i == 1 ? 0.035f * (1.0f - std::pow((f - 0.35f) / 0.65f, 2.0f)) : 0.035f * rise * (i == 0 ? 0.7f : 0.0f);
				const float bw = std::min(w * l.GlassWidth, he.x * l.GlassWidth * 1.02f);
				const float rw = he.x * glm::mix(l.GlassWidth * 0.95f, l.RoofWidth, std::pow(rise, 0.8f));
				s.Belt = { bw, belt, Z(u) };
				s.Rail = { std::min(rw, bw), glm::mix(belt + 0.03f, roof - 0.045f, rise) + arc, Z(u) };
				s.Centre = { 0.0f, glm::mix(belt + 0.06f, roof, rise) + arc, Z(u) };
				// Curved glass: the middle of the screens leads the pillars.
				const float bow = 0.13f * (l.Boxy > 0.8f ? 0.5f : 1.0f);
				s.Centre.z += i == 0 ? -bow * (1.0f - f) : (i == 2 ? bow * f * 0.7f : 0.0f);
				return s;
			}

			// v 0..1 up the side (bellied out a touch), then 1..2 across to the centre.
			glm::vec3 CabinPoint(float t, float v) const
			{
				const CabinSection s = Cabin(t);

				if (v <= 1.0f)
				{
					glm::vec3 p = glm::mix(s.Belt, s.Rail, v);
					p.x += 0.03f * std::sin(v * glm::pi<float>()) * std::min(1.0f, (s.Rail.y - s.Belt.y) * 3.0f);
					return p;
				}

				const float k = v - 1.0f;
				// A quarter ellipse eased from the rail to the centre line.
				const float x = s.Rail.x * (1.0f - k);
				const float e = 1.0f - std::pow(1.0f - k, 2.4f);
				return { x, glm::mix(s.Rail.y, s.Centre.y, e), glm::mix(s.Rail.z, s.Centre.z, 1.0f - (1.0f - k) * (1.0f - k)) };
			}

			void CabinPatch(float t0, float t1, float v0, float v1, int nt, int nv, int swatch, float lift)
			{
				const auto p = [&](float t, float v)
				{
					const glm::vec3 c = CabinPoint(t, v);
					const float e = 0.004f;
					const glm::vec3 dt = CabinPoint(std::min(t + e, 3.0f), v) - CabinPoint(std::max(t - e, 0.0f), v);
					const glm::vec3 dv = CabinPoint(t, std::min(v + e, 2.0f)) - CabinPoint(t, std::max(v - e, 0.0f));
					glm::vec3 n = glm::cross(dt, dv);
					const float length = glm::length(n);
					n = length > 1e-9f ? n / length : glm::vec3(0, 1, 0);

					if (n.y < 0.0f || (std::abs(n.y) < 0.2f && n.x < 0.0f))
					{
						n = -n;
					}

					return c + n * lift;
				};

				for (int i = 0; i < nt; ++i)
				{
					for (int k = 0; k < nv; ++k)
					{
						const float ta = glm::mix(t0, t1, static_cast<float>(i) / static_cast<float>(nt));
						const float tb = glm::mix(t0, t1, static_cast<float>(i + 1) / static_cast<float>(nt));
						const float va = glm::mix(v0, v1, static_cast<float>(k) / static_cast<float>(nv));
						const float vb = glm::mix(v0, v1, static_cast<float>(k + 1) / static_cast<float>(nv));
						const glm::vec3 a = p(ta, va);
						const glm::vec3 b = p(tb, va);
						const glm::vec3 c = p(tb, vb);
						const glm::vec3 d = p(ta, vb);
						const glm::vec3 centre(0.0f, floor + l.Belt * 0.7f, Z((l.RoofU + l.RearU) * 0.5f));
						Both(a, b, c, d, swatch, (a + b + c + d) * 0.25f - centre);
					}
				}
			}

			void BuildGlasshouse()
			{
				// The painted frame: the whole canopy, with the glass laid just proud of it in black
				// rubber (the opening it covers is never seen).
				const int longways = he.z > 4.0f ? 22 : 14;
				CabinPatch(0.0f, 1.0f, 0.0f, 1.0f, 12, 6, SwPaint, 0.0f);
				CabinPatch(1.0f, 2.0f, 0.0f, 1.0f, longways, 6, SwPaint, 0.0f);
				CabinPatch(2.0f, 3.0f, 0.0f, 1.0f, 12, 6, SwPaint, 0.0f);
				CabinPatch(0.0f, 1.0f, 1.0f, 2.0f, 12, 10, SwPaint, 0.0f);
				CabinPatch(1.0f, 2.0f, 1.0f, 2.0f, longways, 10, SwPaint, 0.0f);
				CabinPatch(2.0f, 3.0f, 1.0f, 2.0f, 12, 10, SwPaint, 0.0f);

				const auto pane = [&](float t0, float t1, float v0, float v1, int nt, int nv)
				{
					const float mt = 0.018f * std::min(1.0f, (t1 - t0) * 2.0f);
					const float mv = 0.02f;
					CabinPatch(t0, t1, v0, v1 >= 2.0f ? 2.0f : v1, nt, nv, SwTrim, 0.004f);
					CabinPatch(t0 + mt, t1 - mt, v0 + mv, v1 >= 2.0f ? 2.0f : v1 - mv, nt, nv, SwGlass, 0.008f);
				};
				const bool big = style == BodyStyle::Bus || style == BodyStyle::Truck || style == BodyStyle::Van;
				pane(0.05f, 0.93f, 1.07f, 2.0f, 10, 10); // Windscreen.

				if (style != BodyStyle::Truck)
				{
					pane(big ? 2.1f : 2.07f, big ? 2.55f : 2.88f, 1.1f, 2.0f, 10, 10); // Back window.
				}

				// Side windows between the pillars, with the quarter lights running into the screen
				// and back pillars.
				const float low = style == BodyStyle::Bus ? 0.12f : 0.14f;
				const float high = big ? (style == BodyStyle::Bus ? 0.72f : 0.8f) : 0.88f;
				const bool panel = style == BodyStyle::Van; // Vans are panelled behind the doors.
				float from = big ? 1.03f : 0.62f;
				const int pillars = l.SidePillars;

				for (int k = 0; k <= pillars; ++k)
				{
					const float step = pillars > 1 ? (1.0f - l.PillarAt) / static_cast<float>(pillars) : 0.0f;
					const float at = k < pillars ? 1.0f + l.PillarAt + step * static_cast<float>(k) : (big ? 1.97f : 2.42f);
					const float to = k < pillars ? at - 0.02f : at;

					if (to - from > 0.06f && !(panel && k > 0))
					{
						pane(from, to, low, high, 9, 5);
					}

					from = at + (k < pillars ? 0.02f : 0.0f);
				}

				// Wipers.
				if (style != BodyStyle::HotRod)
				{
					for (const float x : { 0.16f, 0.62f })
					{
						const glm::vec3 a = CabinPoint(0.03f, 2.0f - x) + glm::vec3(0.0f, 0.02f, -0.01f);
						const glm::vec3 b = CabinPoint(0.42f, 2.0f - std::max(x - 0.14f, 0.0f)) + glm::vec3(0.0f, 0.016f, -0.012f);
						const glm::vec3 d = b - a;
						mesh.Cylinder((a + b) * 0.5f, glm::normalize(d), 0.007f, glm::length(d) * 0.5f, 5, SwTrim, SwTrim);
					}
				}
			}

			// Whether a strip this wide runs into the arch there, or its lip.
			bool InArch(const glm::vec3& p, float half) const { return p.x > he.x * 0.8f && Cut(p.z) > floor + l.Sill + 0.001f && Cut(p.z) + 0.04f > p.y - half; }

			// A dark strip along the bodywork through (u, q) points: shut lines.
			void Seam(const std::vector<glm::vec2>& points, float half, int swatch, float lift = 0.0025f)
			{
				std::vector<glm::vec3> path;
				std::vector<glm::vec3> normals;

				for (std::size_t i = 0; i + 1 < points.size(); ++i)
				{
					const int steps = 10;

					for (int s = i == 0 ? 0 : 1; s <= steps; ++s)
					{
						const glm::vec2 p = glm::mix(points[i], points[i + 1], static_cast<float>(s) / static_cast<float>(steps));
						path.push_back(Point(p.x, p.y));
						normals.push_back(Normal(p.x, p.y));
					}
				}

				for (std::size_t i = 0; i + 1 < path.size(); ++i)
				{
					const glm::vec3 along = path[i + 1] - path[i];

					if (glm::length(along) < 1e-5f || (InArch(path[i], half) || InArch(path[i + 1], half)))
					{
						continue;
					}

					const glm::vec3 s0 = glm::normalize(glm::cross(along, normals[i])) * half;
					const glm::vec3 s1 = glm::normalize(glm::cross(along, normals[i + 1])) * half;
					Both(path[i] - s0 + normals[i] * lift, path[i] + s0 + normals[i] * lift, path[i + 1] + s1 + normals[i + 1] * lift,
						path[i + 1] - s1 + normals[i + 1] * lift, swatch, normals[i]);
				}
			}

			glm::vec3 Normal(float u, float q) const
			{
				const float e = 0.004f;
				const glm::vec3 du = Point(std::min(u + e, 0.98f), q) - Point(std::max(u - e, 0.02f), q);
				const glm::vec3 dq = Point(u, std::min(q + e, 1.0f)) - Point(u, std::max(q - e, 0.0f));
				glm::vec3 n = glm::cross(dq, du);
				const float length = glm::length(n);
				n = length > 1e-9f ? n / length : glm::vec3(1, 0, 0);
				const glm::vec3 out = Point(u, q) - glm::vec3(0.0f, floor + 0.2f, Z(u));
				return glm::dot(n, out) < 0.0f ? -n : n;
			}

			void BuildSeams()
			{
				if (style == BodyStyle::Truck || style == BodyStyle::Bus)
				{
					// Ribbed skirts and locker doors.
					for (float u = 0.03f; u < l.ShellEnd - 0.02f; u += 0.062f)
					{
						Seam({ { u, 0.02f }, { u, 0.42f } }, 0.008f, SwInterior);
					}

					Seam({ { 0.01f, 0.45f }, { l.ShellEnd - 0.01f, 0.45f } }, 0.012f, SwInterior);
					Seam({ { 0.01f, 0.36f }, { l.ShellEnd - 0.01f, 0.36f } }, 0.06f, SwStripe, 0.003f);
					return;
				}

				const float half = 0.0055f;
				const float hinge = l.ScreenU + 0.015f;
				const float latch = glm::mix(l.RoofU, l.RearU, std::clamp(l.PillarAt, 0.35f, 0.9f)) + 0.01f;
				const float waist = 0.7f;
				Seam({ { hinge, 0.09f }, { hinge, waist } }, half, SwInterior);
				Seam({ { latch, 0.09f }, { latch, waist } }, half, SwInterior);
				Seam({ { hinge, 0.09f }, { latch, 0.09f } }, half, SwInterior);

				if (style == BodyStyle::Sedan || style == BodyStyle::Taxi || style == BodyStyle::Interceptor)
				{
					Seam({ { l.RearU + 0.02f, 0.3f }, { l.RearU + 0.02f, waist } }, half, SwInterior);
				}

				// Bonnet and boot.
				const float wing = 0.755f;
				Seam({ { 0.05f, wing }, { l.ScreenU - 0.01f, wing } }, half, SwInterior);
				Seam({ { 0.05f, wing }, { 0.05f, 1.0f } }, half, SwInterior);

				if (!l.Bed && l.DeckU < 0.95f)
				{
					Seam({ { l.DeckU + 0.01f, wing }, { 0.975f, wing } }, half, SwInterior);
				}

				// Handles.
				const float h = 0.56f;

				if (style != BodyStyle::HotRod)
				{
					const glm::vec3 p = Point(latch - 0.035f, h);
					BoxBoth(p + glm::vec3(0.012f, 0.0f, 0.0f), { 0.014f, 0.014f, 0.075f }, style == BodyStyle::Van ? SwTrim : SwPaintDark);
				}
			}

			// A flat plate standing just proud of an end face, drawn on both sides of the car.
			// Corners run (inner low, outer low, outer high, inner high) in x, y.
			void Plate(const std::array<glm::vec2, 4>& corners, float z, int swatch, float facing)
			{
				const glm::vec3 out(0.0f, 0.0f, facing);
				constexpr int N = 6;

				for (int i = 0; i < N; ++i)
				{
					const float a = static_cast<float>(i) / static_cast<float>(N);
					const float b = static_cast<float>(i + 1) / static_cast<float>(N);
					const glm::vec2 l0 = glm::mix(corners[0], corners[1], a);
					const glm::vec2 l1 = glm::mix(corners[0], corners[1], b);
					const glm::vec2 h0 = glm::mix(corners[3], corners[2], a);
					const glm::vec2 h1 = glm::mix(corners[3], corners[2], b);
					Both({ l0.x, l0.y, z }, { l1.x, l1.y, z }, { h1.x, h1.y, z }, { h0.x, h0.y, z }, swatch, out);
				}
			}

			static std::array<glm::vec2, 4> Shrunk(const std::array<glm::vec2, 4>& c, float metres)
			{
				const glm::vec2 centre = (c[0] + c[1] + c[2] + c[3]) * 0.25f;
				std::array<glm::vec2, 4> out = c;

				for (auto& p : out)
				{
					const glm::vec2 d = centre - p;
					p += glm::sign(d) * glm::min(glm::abs(d), glm::vec2(metres));
				}

				return out;
			}

			// A lamp: chrome bowl, glowing lens and a dark ring, facing along z.
			void Lamp(const glm::vec3& centre, float r, int lens, float facing)
			{
				const glm::vec3 axis(0.0f, 0.0f, facing);

				for (const float side : { 1.0f, -1.0f })
				{
					const glm::vec3 c(centre.x * side, centre.y, centre.z);
					mesh.Cylinder(c, axis, r, 0.012f, 20, SwTrim, SwChrome);
					mesh.Cylinder(c + axis * 0.006f, axis, r * 0.72f, 0.012f, 20, SwChrome, lens);
				}
			}

			void BuildFront()
			{
				const float z = -he.z;
				const float w = Width(0.0f);
				const float low = floor + l.Sill;
				const float high = Top(0.0f);
				const float tall = high - low;
				const bool big = l.Lamps == LampStyle::Tall;

				if (l.BareFront)
				{
					// The radiator shell of a hot rod.
					Plate({ { { 0.0f, low + 0.1f }, { w * 0.8f, low + 0.1f }, { w * 0.72f, high - 0.08f }, { 0.0f, high - 0.05f } } }, z - 0.012f, SwChrome, -1.0f);
					Plate({ { { 0.0f, low + 0.13f }, { w * 0.7f, low + 0.13f }, { w * 0.62f, high - 0.12f }, { 0.0f, high - 0.09f } } }, z - 0.017f, SwGrille, -1.0f);

					for (int k = 0; k < 7; ++k)
					{
						BoxBoth({ w * 0.095f * static_cast<float>(k), (low + high) * 0.5f, z - 0.02f }, { 0.004f, tall * 0.34f, 0.004f }, SwChrome);
					}

					for (const float side : { 1.0f, -1.0f })
					{
						mesh.Cylinder({ side * (w + 0.16f), high - 0.1f, z + 0.22f }, { 0, 0, 1 }, 0.095f, 0.08f, 20, SwChrome, SwChrome);
						mesh.Cylinder({ side * (w + 0.16f), high - 0.1f, z + 0.15f }, { 0, 0, 1 }, 0.078f, 0.02f, 20, SwChrome, SwHeadlight);
						mesh.Cylinder({ side * (w + 0.06f), high - 0.12f, z + 0.22f }, { 1, 0, 0 }, 0.018f, 0.1f, 8, SwChrome, SwChrome);
					}

					return;
				}

				// The lower intake: a wide mouth with corner ducts and a slatted mesh.
				const float mouthTop = low + tall * (big ? 0.24f : 0.42f);
				const float mouthLow = low + (big ? 0.08f : 0.045f);
				const std::array<glm::vec2, 4> mouth{ { { 0.0f, mouthLow }, { w * 0.6f, mouthLow }, { w * 0.68f, mouthTop }, { 0.0f, mouthTop } } };
				Plate(mouth, z - 0.004f, SwTrim, -1.0f);
				Plate(Shrunk(mouth, 0.022f), z - 0.008f, SwGrille, -1.0f);

				for (int k = 1; k <= 3; ++k)
				{
					const float y = glm::mix(mouthLow, mouthTop, static_cast<float>(k) / 4.0f);
					Bar({ 0.0f, y, z - 0.012f }, { w * 0.6f, 0.006f, 0.008f }, SwTrim);
				}

				if (!big)
				{
					const std::array<glm::vec2, 4> duct{ { { w * 0.76f, mouthLow + 0.01f }, { w * 0.95f, mouthLow + 0.03f }, { w * 0.95f, mouthTop + 0.01f }, { w * 0.79f, mouthTop } } };
					Plate(duct, z - 0.004f, SwGrille, -1.0f);
				}

				// The upper grille.
				const float grilleLow = low + tall * (big ? 0.42f : 0.56f);
				const float grilleHigh = high - (big ? 0.18f : 0.055f);
				const float grilleWide = style == BodyStyle::Muscle ? 0.92f : (l.Boxy > 0.6f ? 0.5f : 0.36f);

				if (style != BodyStyle::Super && grilleHigh - grilleLow > 0.04f)
				{
					const std::array<glm::vec2, 4> grille{ { { 0.0f, grilleLow }, { w * grilleWide * 0.92f, grilleLow }, { w * grilleWide, grilleHigh }, { 0.0f, grilleHigh } } };
					Plate(grille, z - 0.004f, style == BodyStyle::Muscle || l.Boxy < 0.2f ? SwTrim : SwChrome, -1.0f);
					Plate(Shrunk(grille, 0.016f), z - 0.009f, SwGrille, -1.0f);

					for (int k = 1; k <= 3; ++k)
					{
						const float y = glm::mix(grilleLow, grilleHigh, static_cast<float>(k) / 4.0f);
						Bar({ 0.0f, y, z - 0.014f }, { w * grilleWide * 0.9f, 0.004f, 0.005f }, l.Boxy > 0.2f ? SwChrome : SwTrim);
					}

					mesh.Cylinder({ 0.0f, (grilleLow + grilleHigh) * 0.5f, z - 0.016f }, { 0, 0, 1 }, 0.035f, 0.01f, 16, SwChrome, SwAccent);
				}

				// Lamps.
				switch (l.Lamps)
				{
				case LampStyle::Slant:
				{
					const float y = high - tall * 0.17f - (style == BodyStyle::Super ? 0.02f : 0.03f);
					const float t = std::clamp(tall * 0.13f, 0.035f, 0.075f);
					const std::array<glm::vec2, 4> housing{ { { w * 0.46f, y - t * 1.1f }, { w * 0.93f, y - t * 0.35f }, { w * 0.97f, y + t * 1.1f }, { w * 0.5f, y + t * 0.15f } } };
					Plate(housing, z - 0.004f, SwTrim, -1.0f);
					Plate(Shrunk(housing, 0.008f), z - 0.007f, SwChrome, -1.0f);
					Lamp({ w * 0.63f, y - t * 0.28f, z - 0.01f }, t * 0.62f, SwHeadlight, -1.0f);
					Lamp({ w * 0.8f, y + t * 0.12f, z - 0.01f }, t * 0.62f, SwHeadlight, -1.0f);
					Plate({ { { w * 0.885f, y - t * 0.1f }, { w * 0.93f, y }, { w * 0.95f, y + t * 0.75f }, { w * 0.9f, y + t * 0.6f } } }, z - 0.012f, SwIndicator, -1.0f);
					break;
				}
				case LampStyle::Round:
				{
					const float y = (grilleLow + grilleHigh) * 0.5f;
					const float r = std::clamp((grilleHigh - grilleLow) * 0.46f, 0.05f, 0.085f);
					Lamp({ w * 0.6f, y, z - 0.018f }, r, SwHeadlight, -1.0f);
					Lamp({ w * 0.79f, y, z - 0.018f }, r, SwHeadlight, -1.0f);
					Plate({ { { w * 0.72f, mouthTop + 0.02f }, { w * 0.9f, mouthTop + 0.02f }, { w * 0.9f, mouthTop + 0.055f }, { w * 0.72f, mouthTop + 0.055f } } }, z - 0.006f,
						SwIndicator, -1.0f);
					break;
				}
				case LampStyle::Block:
				{
					const float y0 = grilleLow + 0.01f;
					const float y1 = std::max(grilleHigh, y0 + 0.09f);
					const std::array<glm::vec2, 4> housing{ { { w * 0.56f, y0 }, { w * 0.95f, y0 + 0.01f }, { w * 0.96f, y1 }, { w * 0.56f, y1 } } };
					Plate(housing, z - 0.004f, SwTrim, -1.0f);
					Plate(Shrunk(housing, 0.01f), z - 0.007f, SwChrome, -1.0f);
					Lamp({ w * 0.7f, (y0 + y1) * 0.5f, z - 0.01f }, (y1 - y0) * 0.4f, SwHeadlight, -1.0f);
					Plate({ { { w * 0.84f, y0 + 0.015f }, { w * 0.94f, y0 + 0.02f }, { w * 0.945f, y1 - 0.012f }, { w * 0.84f, y1 - 0.012f } } }, z - 0.01f, SwIndicator, -1.0f);
					break;
				}
				case LampStyle::Tall:
				{
					const float y = low + tall * 0.36f;
					const std::array<glm::vec2, 4> housing{ { { w * 0.62f, y - 0.11f }, { w * 0.94f, y - 0.11f }, { w * 0.94f, y + 0.11f }, { w * 0.62f, y + 0.11f } } };
					Plate(housing, z - 0.004f, SwTrim, -1.0f);
					Lamp({ w * 0.7f, y, z - 0.01f }, 0.085f, SwHeadlight, -1.0f);
					Lamp({ w * 0.84f, y, z - 0.01f }, 0.07f, SwHeadlight, -1.0f);
					break;
				}
				}

				// Splitter and plate.
				const bool splitter = style == BodyStyle::Super || style == BodyStyle::Coupe || style == BodyStyle::GrandTourer || style == BodyStyle::Muscle || style == BodyStyle::Rally ||
					style == BodyStyle::Hatch;

				if (splitter)
				{
					const float reach = style == BodyStyle::Super ? 0.11f : 0.07f;
					Bar({ 0.0f, low - 0.004f, z - reach * 0.5f + 0.06f }, { w * 0.97f, 0.012f, reach * 0.5f + 0.06f }, SwCarbon);
				}
				else
				{
					// Between the mouth and the lamps, or under the mouth of a bus or a truck.
					Bar({ 0.0f, big ? low + 0.035f : low + tall * 0.47f, z - 0.02f }, { w * 0.96f, big ? 0.035f : 0.05f, 0.035f }, l.Bed ? SwChrome : big ? SwTrim : SwPaintDark);
				}

				if (style != BodyStyle::Super && !big)
				{
					// On the bumper, where there is one.
					mesh.Box({ 0.0f, splitter ? mouthTop : low + tall * 0.47f, z - (splitter ? 0.02f : 0.058f) }, { 0.2f, splitter ? 0.045f : 0.042f, 0.008f }, Upright, SwPlate);
				}
			}

			void BuildRear()
			{
				if (style == BodyStyle::Truck)
				{
					return;
				}

				const float z = he.z;
				const float w = Width(1.0f);
				const float low = floor + l.Sill;
				const float high = Top(1.0f);
				const float tall = high - low;
				const float y = high - std::min(0.13f, tall * 0.24f);

				switch (l.Tails)
				{
				case TailStyle::Twin:
				{
					const std::array<glm::vec2, 4> panel{ { { 0.0f, y - 0.085f }, { w * 0.96f, y - 0.07f }, { w * 0.95f, y + 0.07f }, { 0.0f, y + 0.075f } } };
					Plate(panel, z + 0.004f, SwTrim, 1.0f);
					Lamp({ w * 0.8f, y, z + 0.01f }, 0.068f, SwTaillight, 1.0f);
					Lamp({ w * 0.6f, y, z + 0.01f }, 0.068f, SwTaillight, 1.0f);
					break;
				}
				case TailStyle::Bar:
				{
					const std::array<glm::vec2, 4> panel{ { { 0.0f, y - 0.075f }, { w * 0.95f, y - 0.075f }, { w * 0.95f, y + 0.065f }, { 0.0f, y + 0.065f } } };
					Plate(panel, z + 0.004f, SwTrim, 1.0f);

					for (int k = 0; k < 3; ++k)
					{
						const float x0 = w * (0.42f + 0.175f * static_cast<float>(k));
						Plate({ { { x0, y - 0.052f }, { x0 + w * 0.15f, y - 0.052f }, { x0 + w * 0.15f, y + 0.045f }, { x0, y + 0.045f } } }, z + 0.01f, SwTaillight, 1.0f);
					}

					break;
				}
				case TailStyle::Block:
				{
					const std::array<glm::vec2, 4> housing{ { { w * 0.56f, y - 0.075f }, { w * 0.96f, y - 0.055f }, { w * 0.95f, y + 0.08f }, { w * 0.52f, y + 0.06f } } };
					Plate(housing, z + 0.004f, SwTrim, 1.0f);
					Plate(Shrunk(housing, 0.011f), z + 0.009f, SwTaillight, 1.0f);
					Plate({ { { w * 0.6f, y - 0.045f }, { w * 0.71f, y - 0.042f }, { w * 0.7f, y - 0.012f }, { w * 0.59f, y - 0.014f } } }, z + 0.013f, SwPlate, 1.0f);
					Plate({ { { w * 0.8f, y - 0.04f }, { w * 0.93f, y - 0.034f }, { w * 0.93f, y - 0.008f }, { w * 0.8f, y - 0.012f } } }, z + 0.013f, SwIndicator, 1.0f);
					break;
				}
				case TailStyle::Tall:
				{
					const float yc = low + tall * 0.7f;
					const std::array<glm::vec2, 4> housing{ { { w * 0.8f, yc - 0.17f }, { w * 0.965f, yc - 0.17f }, { w * 0.965f, yc + 0.17f }, { w * 0.8f, yc + 0.17f } } };
					Plate(housing, z + 0.004f, SwTrim, 1.0f);
					Plate({ { { w * 0.815f, yc - 0.02f }, { w * 0.95f, yc - 0.02f }, { w * 0.95f, yc + 0.155f }, { w * 0.815f, yc + 0.155f } } }, z + 0.009f, SwTaillight, 1.0f);
					Plate({ { { w * 0.815f, yc - 0.09f }, { w * 0.95f, yc - 0.09f }, { w * 0.95f, yc - 0.03f }, { w * 0.815f, yc - 0.03f } } }, z + 0.009f, SwIndicator, 1.0f);
					Plate({ { { w * 0.815f, yc - 0.155f }, { w * 0.95f, yc - 0.155f }, { w * 0.95f, yc - 0.1f }, { w * 0.815f, yc - 0.1f } } }, z + 0.009f, SwPlate, 1.0f);
					break;
				}
				}

				const bool sporty = style == BodyStyle::Super || style == BodyStyle::Coupe || style == BodyStyle::GrandTourer || style == BodyStyle::Hatch ||
					style == BodyStyle::Rally || style == BodyStyle::Muscle;

				if (sporty)
				{
					// The valance and a finned diffuser.
					const float d = style == BodyStyle::Super ? 0.24f : 0.15f;
					Plate({ { { 0.0f, low + 0.01f }, { w * 0.88f, low + 0.01f }, { w * 0.8f, low + d }, { 0.0f, low + d } } }, z + 0.004f, SwCarbon, 1.0f);

					for (int k = 0; k < 4; ++k)
					{
						BoxBoth({ w * (0.08f + 0.15f * static_cast<float>(k)), low + d * 0.42f, z + 0.015f }, { 0.006f, d * 0.42f, 0.045f }, SwCarbon);
					}
				}
				else
				{
					Bar({ 0.0f, low + 0.14f, z + 0.025f }, { w * 0.96f, 0.065f, 0.04f }, l.Bed ? SwChrome : (style == BodyStyle::Bus ? SwTrim : SwPaintDark));
				}

				// Plate, badge and the seam of the boot lid.
				const float plateY = style == BodyStyle::Bus ? low + 0.45f : low + tall * (style == BodyStyle::Super ? 0.6f : sporty ? 0.52f : 0.5f);
				mesh.Box({ 0.0f, plateY, z + 0.004f }, { 0.27f, 0.075f, 0.004f }, Upright, SwTrim);
				mesh.Box({ 0.0f, plateY, z + 0.009f }, { 0.25f, 0.058f, 0.004f }, Upright, SwPlate);

				if (!l.Bed && style != BodyStyle::Bus)
				{
					mesh.Cylinder({ 0.0f, y, z + 0.008f }, { 0, 0, 1 }, 0.032f, 0.008f, 14, SwChrome, SwAccent);
				}

				if (l.Pipes > 0 && !l.BareFront)
				{
					// Drawn before the bow, like every other part.
					const float x = w * l.PipeX;
					const float py = style == BodyStyle::Super ? floor + 0.3f : floor + l.Sill + 0.1f;
					const float r = style == BodyStyle::Hatch || l.Pipes == 1 ? 0.052f : 0.06f;

					for (const float side : { 1.0f, -1.0f })
					{
						if (side < 0.0f && l.Pipes == 1)
						{
							continue;
						}

						for (const float shift : { -0.5f, 0.5f })
						{
							const bool pair = l.Pipes == 2 && l.Boxy < 0.6f;

							if (!pair && shift < 0.0f)
							{
								continue;
							}

							Pipe({ side * x + (pair ? shift * r * 2.3f : 0.0f), py, z + 0.02f }, r);
						}
					}
				}
			}

			// A chrome tip with a black bore.
			void Pipe(const glm::vec3& at, float r)
			{
				constexpr int N = 18;
				const glm::vec3 back(0, 0, 1);

				for (int i = 0; i < N; ++i)
				{
					const float a0 = glm::two_pi<float>() * static_cast<float>(i) / N;
					const float a1 = glm::two_pi<float>() * static_cast<float>(i + 1) / N;
					const glm::vec3 d0(std::cos(a0), std::sin(a0), 0.0f);
					const glm::vec3 d1(std::cos(a1), std::sin(a1), 0.0f);
					const glm::vec3 out = d0 + d1;
					const glm::vec3 in = -out;
					const glm::vec3 tip = at + back * 0.075f;
					mesh.Quad(at - back * 0.12f + d0 * r, at - back * 0.12f + d1 * r, tip + d1 * r, tip + d0 * r, SwChrome, &out);
					mesh.Quad(tip + d0 * r, tip + d1 * r, tip + d1 * r * 0.84f, tip + d0 * r * 0.84f, SwChrome, &back);
					mesh.Quad(tip + d0 * r * 0.84f, tip + d1 * r * 0.84f, at + back * 0.055f + d1 * r * 0.8f, at + back * 0.055f + d0 * r * 0.8f, SwInterior, &in);
					mesh.Tri(at + back * 0.055f, at + back * 0.055f + d0 * r * 0.82f, at + back * 0.055f + d1 * r * 0.82f, SwInterior, &back); // Outside the bumper.
				}
			}

			void Pod(const glm::vec3& centre, const glm::vec3& radii, int swatch)
			{
				constexpr int Rows = 8;
				constexpr int Cols = 14;
				const auto p = [&](int i, int j)
				{
					const float a = glm::pi<float>() * static_cast<float>(i) / Rows;
					const float b = glm::two_pi<float>() * static_cast<float>(j) / Cols;
					return centre + radii * glm::vec3(std::sin(a) * std::cos(b), std::cos(a), std::sin(a) * std::sin(b));
				};

				for (int i = 0; i < Rows; ++i)
				{
					for (int j = 0; j < Cols; ++j)
					{
						const glm::vec3 a = p(i, j);
						const glm::vec3 b = p(i, j + 1);
						const glm::vec3 c = p(i + 1, j + 1);
						const glm::vec3 d = p(i + 1, j);
						const glm::vec3 out = (a + b + c + d) * 0.25f - centre;
						mesh.Quad(a, b, c, d, swatch, &out);
					}
				}
			}

			void BuildSides()
			{
				const bool big = style == BodyStyle::Bus || style == BodyStyle::Truck;

				// Mirrors on stalks, with glass behind.
				if (style != BodyStyle::HotRod)
				{
					const glm::vec3 foot = CabinPoint(big ? 1.02f : 0.72f, big ? 0.55f : 0.1f);
					const glm::vec3 r = big ? glm::vec3(0.07f, 0.17f, 0.05f) : (l.Bed || style == BodyStyle::Van ? glm::vec3(0.11f, 0.11f, 0.06f) : glm::vec3(0.1f, 0.062f, 0.055f));

					for (const float side : { 1.0f, -1.0f })
					{
						const glm::vec3 at(side * (foot.x + r.x + 0.05f), foot.y + 0.07f, foot.z - (big ? 0.12f : 0.0f));
						Pod(at, r, big ? SwTrim : SwPaint);
						mesh.Box(at + glm::vec3(0.0f, 0.0f, r.z * 0.75f), { r.x * 0.8f, r.y * 0.78f, 0.012f }, Upright, SwGlass);
						const glm::vec3 base(side * (foot.x - 0.02f), foot.y + 0.02f, foot.z);
						const glm::vec3 d = at - base;
						mesh.Cylinder((base + at) * 0.5f, glm::normalize(d), 0.016f, glm::length(d) * 0.5f, 8, SwTrim, SwTrim);
					}
				}

				// Sill extensions between the wheels.
				if (style != BodyStyle::Monster && !big && !l.BareFront)
				{
					const float z0 = wheels[1].z + ArchRadius() + 0.05f;
					const float z1 = wheels[3].z - ArchRadius() - 0.05f;
					const float x = Width(0.5f) * (1.0f - l.Tuck * 0.55f);
					BoxBoth({ x, floor + l.Sill + 0.012f, (z0 + z1) * 0.5f }, { 0.03f, 0.022f, (z1 - z0) * 0.5f }, l.Bed ? SwChrome : SwCarbon);
				}
			}

			// --- Accents: shapes cut into the finished paint (FlatMesh::Recolour) --------------------

			static bool Painted(int swatch) { return swatch == SwPaint || swatch >= SwLivery; }

			// The swatch of a panel once `bits` more patterns run over it.
			static int With(int swatch, int bits) { return SwLivery + ((swatch >= SwLivery ? swatch - SwLivery + 1 : 0) | bits) - 1; }

			static glm::vec3 Facing(const FlatMesh::Vertex* t)
			{
				const glm::vec3 n = glm::cross(t[1].Position - t[0].Position, t[2].Position - t[0].Position);
				return glm::length(n) > 1e-12f ? glm::normalize(n) : glm::vec3(0, 1, 0);
			}

			// A band down both sides from u0 to u1 between two heights (metres above the floor) given along it.
			void SideBand(float u0, float u1, int steps, const std::function<glm::vec2(float)>& heights, const std::function<int(int)>& swatchOf, bool flanksOnly = true)
			{
				const auto flat = [](const glm::vec3& p) { return glm::vec2(p.z, p.y); };

				for (int i = 0; i < steps; ++i)
				{
					const float a = glm::mix(u0, u1, static_cast<float>(i) / static_cast<float>(steps));
					const float b = glm::mix(u0, u1, static_cast<float>(i + 1) / static_cast<float>(steps));
					const glm::vec2 ha = heights(a) + floor;
					const glm::vec2 hb = heights(b) + floor;
					mesh.Recolour({ { Z(a), ha.x }, { Z(b), hb.x }, { Z(b), hb.y }, { Z(a), ha.y } }, flat,
						[&](const FlatMesh::Vertex* t)
						{
							const float x = std::abs(t[0].Position.x + t[1].Position.x + t[2].Position.x) / 3.0f;
							return flanksOnly && (x < he.x * 0.5f || std::abs(Facing(t).x) < 0.35f) ? t[0].Swatch : swatchOf(t[0].Swatch);
						});
				}
			}

			void Patch(const std::vector<glm::vec2>& sideShape, const std::function<int(int)>& swatchOf)
			{
				mesh.Recolour(
					sideShape, [](const glm::vec3& p) { return glm::vec2(p.z, p.y); }, [&](const FlatMesh::Vertex* t) { return std::abs(Facing(t).x) < 0.35f ? t[0].Swatch : swatchOf(t[0].Swatch); });
			}

			// Stripes from nose to tail over everything that faces up; x in half widths, on both sides.
			void TopStripes(const std::vector<glm::vec2>& across, int bits)
			{
				for (const glm::vec2& stripe : across)
				{
					for (const float side : { 1.0f, -1.0f })
					{
						const float x0 = side * stripe.x * he.x;
						const float x1 = side * stripe.y * he.x;
						// They end on a line across the nose, not at the first triangles that face forward.
						const float nose = -he.z + 0.2f;
						mesh.Recolour({ { x0, nose }, { x1, nose }, { x1, he.z * 2.0f }, { x0, he.z * 2.0f } }, [](const glm::vec3& p) { return glm::vec2(p.x, p.z); },
							[&](const FlatMesh::Vertex* t)
							{
								const bool front = t[0].Position.z + t[1].Position.z + t[2].Position.z < 0.0f;
								const bool up = Facing(t).y > (front ? 0.04f : 0.3f) && std::min({ t[0].Position.y, t[1].Position.y, t[2].Position.y }) > floor + l.NoseTop * (front ? 0.45f : 0.72f);
								return up && Painted(t[0].Swatch) ? With(t[0].Swatch, bits) : t[0].Swatch;
							});
					}
				}
			}

			void Accents()
			{
				if (static_cast<int>(style) >= static_cast<int>(BodyStyle::Sedan))
				{
					return; // Traffic wears none.
				}

				// What the model has as standard.
				int factory = 0;

				switch (style)
				{
				case BodyStyle::Hatch:
				case BodyStyle::Coupe:
				case BodyStyle::Monster:
					factory = LiveryFlash;
					break;
				case BodyStyle::Muscle:
				case BodyStyle::Super:
					factory = LiveryStripes;
					break;
				case BodyStyle::Rally:
					factory = LiveryStripes | LiveryFlash;
					break;
				case BodyStyle::HotRod:
				case BodyStyle::Pickup:
				case BodyStyle::GrandTourer:
					factory = LiveryTwoTone;
					break;
				default:
					break;
				}

				const auto bitsOf = [&](int pattern) { return pattern | ((factory & pattern) != 0 ? static_cast<int>(LiveryFactory) : 0); };
				const auto wear = [&](int pattern)
				{
					const int bits = bitsOf(pattern);
					return [bits](int swatch) { return Painted(swatch) ? With(swatch, bits) : swatch; };
				};
				const bool police = style == BodyStyle::Interceptor;

				if (police)
				{
					PursuitDoors();
				}

				// --- Stripes.
				std::vector<glm::vec2> stripes = { { 0.07f, 0.25f }, { 0.29f, 0.315f } };

				if (style == BodyStyle::Super)
				{
					stripes = { { 0.05f, 0.17f }, { 0.205f, 0.225f } };
				}
				else if (style == BodyStyle::Rally)
				{
					stripes = { { 0.36f, 0.5f }, { 0.535f, 0.56f } };
				}
				else if (style == BodyStyle::Hatch || style == BodyStyle::GrandTourer)
				{
					stripes = { { 0.0f, 0.15f }, { 0.19f, 0.215f } };
				}

				TopStripes(stripes, bitsOf(LiveryStripes));

				// --- The flash down the sides.
				const auto flash = wear(LiveryFlash);
				const float waist = l.Belt;

				if (style == BodyStyle::Muscle)
				{
					// A thin line that kicks up over the back wheel.
					SideBand(0.1f, 0.97f, 22,
						[&](float u)
						{
							const float kick = Engine::SmoothStep(0.52f, 0.72f, u);
							const float mid = waist * glm::mix(0.55f, 0.84f, kick);
							const float half = glm::mix(0.018f, 0.075f, Engine::SmoothStep(0.48f, 0.76f, u));
							return glm::vec2(mid - half, mid + half);
						},
						flash);
				}
				else if (style == BodyStyle::Monster || style == BodyStyle::Pickup || style == BodyStyle::HotRod)
				{
					// A lightning bolt: long strokes forward, short ones back.
					const float zig[] = { 0.42f, 0.56f, 0.47f, 0.68f, 0.56f, 0.86f };
					const float at[] = { 0.06f, 0.36f, 0.42f, 0.66f, 0.72f, 0.98f };

					for (int k = 0; k < 5; ++k)
					{
						SideBand(at[k], at[k + 1], 1,
							[&](float u)
							{
								const float t = (u - at[k]) / (at[k + 1] - at[k]);
								const float mid = waist * glm::mix(zig[k], zig[k + 1], t);
								const float half = waist * glm::mix(0.015f, 0.12f, u);
								return glm::vec2(mid - half, mid + half);
							},
							flash);
					}
				}
				else
				{
					// A blade that rises and widens to the tail, and a thin one under it.
					SideBand(0.08f, 0.985f, 18,
						[&](float u)
						{
							const float mid = waist * glm::mix(0.42f, 0.78f, std::pow(u, 1.4f));
							const float half = glm::mix(0.006f, 0.085f, u);
							return glm::vec2(mid - half, mid + half);
						},
						flash);
					SideBand(0.2f, 0.985f, 16,
						[&](float u)
						{
							const float under = waist * glm::mix(0.42f, 0.78f, std::pow(u, 1.4f)) - glm::mix(0.006f, 0.085f, u) - 0.03f;
							return glm::vec2(under - 0.014f, under);
						},
						flash);
				}

				// --- Two colours: working trucks below a line, the others the roof.
				const auto two = wear(LiveryTwoTone);

				if (style == BodyStyle::Pickup || style == BodyStyle::Monster)
				{
					SideBand(-0.1f, 1.1f, 1, [&](float) { return glm::vec2(-1.0f, waist * 0.46f); }, two, false);
					SideBand(-0.1f, 1.1f, 1, [&](float) { return glm::vec2(waist * 0.5f, waist * 0.53f); }, two);
				}
				else if (style == BodyStyle::HotRod)
				{
					// The scallop: everything behind a curve through the door.
					SideBand(0.4f, 1.1f, 14, [&](float u) { return glm::vec2(-1.0f, waist * glm::mix(0.2f, 0.72f, Engine::SmoothStep(0.4f, 0.7f, u))); }, two, false); // Round the tail as well.
				}

				else if (police)
				{
					// The roof is white already: the sills and bumpers.
					SideBand(-0.1f, 1.1f, 1, [&](float) { return glm::vec2(-1.0f, waist * 0.42f); }, two, false);
				}

				if (style != BodyStyle::Pickup && style != BodyStyle::Monster && !police)
				{
					Roof(two);
				}
			}

			// All the paint above the waistline.
			void Roof(const std::function<int(int)>& swatchOf)
			{
				SideBand(l.ScreenU - 0.03f, std::min(l.DeckU + 0.012f, 0.995f), 16, [&](float u) { return glm::vec2(Top(u) - floor + 0.035f, 3.0f); }, swatchOf, false);
			}

			// Black and white: the doors from the front shut line to the back one, the roof, and a shield.
			void PursuitDoors()
			{
				const auto duo = [](int swatch) { return Painted(swatch) ? static_cast<int>(SwDuo) : swatch; };
				const float front = l.ScreenU + 0.015f;
				const float back = l.RearU + 0.02f;
				SideBand(front, back, 10, [&](float u) { return glm::vec2(-1.0f, Point(u, 0.7f).y - floor); }, duo);
				Roof(duo);

				const float latch = glm::mix(l.RoofU, l.RearU, std::clamp(l.PillarAt, 0.35f, 0.9f)) + 0.01f;
				const glm::vec2 c(Z(glm::mix(front, latch, 0.5f)), floor + l.Belt * 0.52f);
				constexpr float R = 0.165f;
				// A shield: flat top, sides running in to a point.
				const std::vector<glm::vec2> shield = { { c.x - R * 0.86f, c.y + R }, { c.x + R * 0.86f, c.y + R }, { c.x + R * 0.86f, c.y + R * 0.05f }, { c.x + R * 0.55f, c.y - R * 0.65f }, { c.x, c.y - R * 1.1f },
					{ c.x - R * 0.55f, c.y - R * 0.65f }, { c.x - R * 0.86f, c.y + R * 0.05f } };
				Patch(shield, [](int swatch) { return swatch == SwDuo ? static_cast<int>(SwBadge) : swatch; });

				for (int k = 0; k < 5; ++k)
				{
					const auto at = [&](float turn, float r) { const float a = glm::two_pi<float>() * turn / 5.0f; return c + glm::vec2(std::sin(a), std::cos(a)) * r + glm::vec2(0.0f, 0.01f); };
					const float t = static_cast<float>(k);
					Patch({ at(0.0f, 0.0f), at(t - 0.5f, R * 0.27f), at(t, R * 0.68f), at(t + 0.5f, R * 0.27f) }, [](int swatch) { return swatch == SwBadge ? static_cast<int>(SwGold) : swatch; });
				}
			}

			void Wing(float height, float half, float chord, float forward)
			{
				const float u = 0.955f;
				const float z = Z(u) - forward;
				const float base = Top(u);
				// An aerofoil, slightly tipped, on two struts between end plates.
				constexpr int N = 10;
				const glm::mat3 tilt = glm::mat3(glm::rotate(glm::mat4(1.0f), 0.16f, glm::vec3(1, 0, 0)));
				const auto section = [&](float x)
				{
					std::vector<glm::vec3> ring;

					for (int i = 0; i < N * 2; ++i)
					{
						const float a = glm::two_pi<float>() * static_cast<float>(i) / static_cast<float>(N * 2);
						const float c = std::cos(a);
						const float s = std::sin(a);
						const float thick = 0.022f * std::sqrt(std::max(0.0f, (1.0f - c) * 0.5f)) * 1.3f;
						ring.push_back(glm::vec3(x, base + height, z) + tilt * glm::vec3(0.0f, s * thick, c * chord * 0.5f));
					}

					return ring;
				};
				mesh.Loft({ section(-half), section(-half * 0.33f), section(half * 0.33f), section(half) }, SwCarbon, true, true);
				BoxBoth({ half, base + height, z }, { 0.008f, 0.075f, chord * 0.6f }, SwPaint);

				for (const float side : { 1.0f, -1.0f })
				{
					const glm::vec3 a(side * half * 0.62f, base - 0.03f, z + 0.02f);
					const glm::vec3 b(side * half * 0.62f, base + height, z);
					mesh.Box((a + b) * 0.5f, { 0.01f, glm::length(b - a) * 0.5f, chord * 0.22f }, Upright, SwCarbon);
				}
			}

			void Lip(float height)
			{
				const float w = Width(0.98f) * 0.9f;
				const float z = Z(0.985f);
				const float y = Top(0.98f);
				const glm::vec3 up(0, 1, -0.4f);
				const glm::vec3 back(0, 0, 1);

				for (int i = 0; i < 16; ++i)
				{
					const float a = -1.0f + 2.0f * static_cast<float>(i) / 16.0f;
					const float b = -1.0f + 2.0f * static_cast<float>(i + 1) / 16.0f;
					const float ha = height * (1.0f - std::pow(std::abs(a), 6.0f));
					const float hb = height * (1.0f - std::pow(std::abs(b), 6.0f));
					mesh.Quad({ a * w, y - 0.01f, z - 0.22f }, { b * w, y - 0.01f, z - 0.22f }, { b * w, y + hb, z }, { a * w, y + ha, z }, SwPaint, &up);
					mesh.Quad({ a * w, y - 0.03f, z + 0.02f }, { b * w, y - 0.03f, z + 0.02f }, { b * w, y + hb, z }, { a * w, y + ha, z }, SwPaint, &back);
				}
			}

			void BuildCharacter()
			{
				const float w = he.x;

				switch (style)
				{
				case BodyStyle::Hatch:
				{
					// A roof spoiler, bonnet vents.
					const glm::vec3 r = CabinPoint(2.0f, 1.0f);
					mesh.Box({ 0.0f, r.y + 0.035f, r.z + 0.1f }, { r.x * 0.94f, 0.014f, 0.14f }, glm::mat3(glm::rotate(glm::mat4(1.0f), 0.12f, glm::vec3(1, 0, 0))), SwPaint);
					Vents(0.16f, 0.42f, 3);
					break;
				}
				case BodyStyle::Coupe:
					Wing(0.17f, w * 0.78f, 0.3f, 0.02f);
					Vents(0.17f, 0.36f, 3);
					break;
				case BodyStyle::Super:
				{
					Wing(0.24f, w * 0.9f, 0.36f, 0.0f);
					Vents(0.11f, 0.4f, 4);

					// Side intakes ahead of the rear wheels.
					const float u = U(wheels[3].z - ArchRadius() - 0.24f);
					const glm::vec3 p = Point(u, 0.42f);
					const glm::vec3 out(1, 0, 0);
					Both({ p.x + 0.004f, p.y - 0.12f, p.z - 0.2f }, { p.x + 0.012f, p.y - 0.09f, p.z + 0.2f }, { p.x + 0.012f, p.y + 0.15f, p.z + 0.16f },
						{ p.x + 0.004f, p.y + 0.04f, p.z - 0.2f }, SwGrille, out);
					// The engine cover's louvres.
					for (int k = 0; k < 5; ++k)
					{
						const float t = 2.2f + 0.14f * static_cast<float>(k);
						const glm::vec3 c = CabinPoint(t, 2.0f);
						mesh.Box(c + glm::vec3(0.0f, 0.022f, 0.0f), { w * 0.36f, 0.006f, 0.06f }, glm::mat3(glm::rotate(glm::mat4(1.0f), -0.1f, glm::vec3(1, 0, 0))), SwCarbon);
					}
					break;
				}
				case BodyStyle::Muscle:
				{
					Lip(0.05f);
					Scoop(0.24f, w * 0.24f, 0.1f, 0.42f);
					break;
				}
				case BodyStyle::GrandTourer:
					Vents(0.2f, 0.4f, 4);
					Lip(0.035f);
					break;
				case BodyStyle::Rally:
				{
					const glm::vec3 r = CabinPoint(1.9f, 1.4f);
					mesh.Box({ 0.0f, r.y + 0.14f, r.z + 0.22f }, { w * 0.72f, 0.014f, 0.17f }, glm::mat3(glm::rotate(glm::mat4(1.0f), 0.14f, glm::vec3(1, 0, 0))), SwCarbon);
					BoxBoth({ w * 0.6f, r.y + 0.06f, r.z + 0.2f }, { 0.01f, 0.09f, 0.13f }, SwCarbon);
					const glm::vec3 scoop = CabinPoint(1.2f, 2.0f);
					mesh.Box(scoop + glm::vec3(0.0f, 0.035f, 0.0f), { 0.17f, 0.04f, 0.2f }, Upright, SwPaint);
					mesh.Box(scoop + glm::vec3(0.0f, 0.038f, -0.2f), { 0.14f, 0.026f, 0.006f }, Upright, SwGrille);

					// Lamps on a bar across the bonnet edge, and mud flaps.
					Bar({ 0.0f, Top(0.0f) - 0.05f, -he.z - 0.015f }, { w * 0.56f, 0.02f, 0.03f }, SwTrim);
					for (const float x : { 0.2f, 0.46f })
					{
						Lamp({ w * x, Top(0.0f) - 0.02f, -he.z - 0.05f }, 0.085f, SwHeadlight, -1.0f);
					}

					for (const float z : { wheels[1].z, wheels[3].z })
					{
						BoxBoth({ std::abs(wheels[1].x), floor - 0.02f, z + ArchRadius() + 0.02f }, { 0.13f, 0.12f, 0.006f }, SwAccent);
					}
					break;
				}
				case BodyStyle::HotRod:
					BuildHotRod();
					break;
				case BodyStyle::Interceptor:
				{
					const glm::vec3 r = CabinPoint(1.4f, 2.0f);
					mesh.Box({ 0.0f, r.y + 0.015f, r.z }, { w * 0.62f, 0.04f, 0.15f }, Upright, SwTrim);
					Pod({ w * 0.33f, r.y + 0.09f, r.z }, { w * 0.29f, 0.05f, 0.13f }, SwLightRed);
					Pod({ -w * 0.33f, r.y + 0.09f, r.z }, { w * 0.29f, 0.05f, 0.13f }, SwLightBlue);

					// The push bar.
					const float zf = -he.z - 0.13f;
					BoxBoth({ w * 0.36f, floor + 0.38f, zf }, { 0.03f, 0.27f, 0.03f }, SwTrim);
					BoxBoth({ w * 0.36f, floor + 0.32f, zf + 0.09f }, { 0.02f, 0.05f, 0.1f }, SwTrim); // Its brackets.

					for (const float y : { 0.22f, 0.42f, 0.62f })
					{
						mesh.Cylinder({ 0.0f, floor + y, zf }, { 1, 0, 0 }, 0.026f, w * 0.5f, 10, SwTrim, SwTrim);
					}
					break;
				}
				case BodyStyle::Taxi:
				{
					const glm::vec3 r = CabinPoint(1.35f, 2.0f);
					mesh.Box({ 0.0f, r.y + 0.02f, r.z }, { 0.34f, 0.02f, 0.13f }, Upright, SwTrim);
					mesh.Box({ 0.0f, r.y + 0.12f, r.z }, { 0.3f, 0.085f, 0.09f }, Upright, SwTaxiSign);
					Seam({ { l.ScreenU + 0.03f, 0.47f }, { l.RearU + 0.01f, 0.47f } }, 0.035f, SwTrim, 0.003f);
					break;
				}
				case BodyStyle::Pickup:
				case BodyStyle::Monster:
				{
					// A bull bar, a roll bar with lamps, and side steps.
					const float zf = -he.z - 0.12f;
					mesh.Cylinder({ 0.0f, floor + 0.85f, zf }, { 1, 0, 0 }, 0.035f, w * 0.56f, 12, SwChrome, SwChrome);
					mesh.Cylinder({ 0.0f, floor + 0.32f, zf }, { 1, 0, 0 }, 0.035f, w * 0.7f, 12, SwChrome, SwChrome);

					for (const float side : { 1.0f, -1.0f })
					{
						mesh.Cylinder({ side * w * 0.56f, floor + 0.58f, zf }, { 0, 1, 0 }, 0.035f, 0.28f, 12, SwChrome, SwChrome);
						mesh.Cylinder({ side * w * 0.74f, floor + l.Belt + 0.1f, Z(l.DeckU + 0.05f) }, { 0, 1, 0 }, 0.04f, 0.54f, 12, SwChrome, SwChrome); // Down to the bed.
					}

					const float bar = floor + l.Belt + 0.64f;
					mesh.Cylinder({ 0.0f, bar, Z(l.DeckU + 0.05f) }, { 1, 0, 0 }, 0.04f, w * 0.76f, 12, SwChrome, SwChrome);

					for (int k = -2; k <= 2; ++k)
					{
						const glm::vec3 c(static_cast<float>(k) * w * 0.3f, bar + 0.11f, Z(l.DeckU + 0.05f));
						mesh.Cylinder(c, { 0, 0, 1 }, 0.085f, 0.05f, 18, SwTrim, SwTrim);
						mesh.Cylinder(c - glm::vec3(0.0f, 0.0f, 0.04f), { 0, 0, 1 }, 0.07f, 0.016f, 18, SwChrome, SwHeadlight);
					}

					Scoop(0.17f, w * 0.26f, 0.07f, 0.4f);

					if (style == BodyStyle::Monster)
					{
						BuildMonsterFrame();
					}
					break;
				}
				case BodyStyle::Bus:
				{
					// The destination board, behind the top of the windscreen, and the roof pods.
					CabinPatch(0.7f, 0.92f, 1.2f, 2.0f, 6, 10, SwTrim, 0.013f);
					CabinPatch(0.735f, 0.895f, 1.23f, 2.0f, 6, 10, SwTaxiSign, 0.018f);

					for (const float u : { 0.22f, 0.55f, 0.82f })
					{
						mesh.Box({ 0.0f, floor + l.Roof + 0.09f, Z(u) }, { w * 0.5f, 0.1f, 0.7f }, Upright, SwTrailer);
						mesh.Box({ 0.0f, floor + l.Roof + 0.1f, Z(u) - 0.71f }, { w * 0.42f, 0.06f, 0.01f }, Upright, SwGrille);
					}
					break;
				}
				case BodyStyle::Truck:
					BuildTrailer();
					break;
				default:
					break;
				}
			}

			void Vents(float u, float across, int count)
			{
				for (int k = 0; k < count; ++k)
				{
					const float at = u + 0.016f * static_cast<float>(k);
					const float x = he.x * across;
					const glm::vec3 c(x, Top(at) + 0.022f + l.Haunch * 0.2f * Haunch(Z(at)), Z(at));
					BoxBoth(c, { 0.12f, 0.007f, 0.016f }, SwGrille);
				}
			}

			void Scoop(float u, float half, float height, float length)
			{
				// A teardrop bulge open at the front.
				constexpr int N = 10;
				constexpr int M = 8;
				const auto p = [&](int i, int j)
				{
					const float t = static_cast<float>(i) / N;
					const float a = glm::pi<float>() * static_cast<float>(j) / M;
					const float z = Z(u) - length * 0.4f + length * t;
					const float fade = std::pow(1.0f - t, 0.7f);
					return glm::vec3(std::cos(a) * half * glm::mix(0.8f, 1.0f, fade), Top(U(z)) + 0.015f + std::sqrt(std::max(std::sin(a), 0.0f)) * height * fade, z);
				};

				for (int i = 0; i < N; ++i)
				{
					for (int j = 0; j < M; ++j)
					{
						const glm::vec3 up(0, 1, 0);
						const glm::vec3 a = p(i, j);
						const glm::vec3 d = p(i, j + 1);
						const glm::vec3 out = glm::vec3((a.x + d.x) * 0.5f, 0.0f, 0.0f) + up * 0.2f;
						mesh.Quad(a, p(i + 1, j), p(i + 1, j + 1), d, SwPaint, &out);
					}
				}

				const glm::vec3 front(0, 0, -1);

				for (int j = 0; j < M; ++j)
				{
					const glm::vec3 c(0.0f, p(0, 0).y, p(0, 0).z);
					mesh.Tri(c + glm::vec3(0, 0, 0.01f), p(0, j) + glm::vec3(0, 0, 0.01f), p(0, j + 1) + glm::vec3(0, 0, 0.01f), SwInterior, &front);
				}
			}

			void BuildHotRod()
			{
				const float w = he.x;
				const float hood = Top(0.22f);
				const float z = Z(0.25f);
				// The blown engine: heads, a finned blower, a triple-hole scoop and zoomie headers.
				mesh.Box({ 0.0f, hood + 0.05f, z }, { w * 0.3f, 0.1f, 0.4f }, Upright, SwMetalDark);
				BoxBoth({ w * 0.3f, hood + 0.09f, z }, { 0.075f, 0.055f, 0.38f }, SwChrome);
				mesh.Box({ 0.0f, hood + 0.25f, z }, { w * 0.19f, 0.09f, 0.27f }, Upright, SwRim);

				for (int k = 0; k < 8; ++k)
				{
					mesh.Box({ 0.0f, hood + 0.25f, z - 0.24f + 0.068f * static_cast<float>(k) }, { w * 0.205f, 0.1f, 0.012f }, Upright, SwChrome);
				}

				mesh.Cylinder({ 0.0f, hood + 0.24f, z - 0.33f }, { 0, 0, 1 }, 0.085f, 0.03f, 22, SwChrome, SwMetalDark);
				mesh.Cylinder({ 0.0f, hood + 0.02f, z - 0.42f }, { 0, 0, 1 }, 0.11f, 0.03f, 22, SwChrome, SwMetalDark);
				Pod({ 0.0f, hood + 0.45f, z - 0.02f }, { w * 0.24f, 0.09f, 0.24f }, SwChrome);

				for (int k = -1; k <= 1; ++k)
				{
					mesh.Cylinder({ static_cast<float>(k) * w * 0.13f, hood + 0.45f, z - 0.21f }, { 0, 0, 1 }, 0.05f, 0.03f, 16, SwChrome, SwInterior);
				}

				// The dropped beam axle, spring, radius rods.
				const glm::vec3 hub = wheels[1];
				const float inner = hub.x - WheelWidth(style, false) * 0.5f;
				mesh.Cylinder({ 0.0f, hub.y - 0.02f, hub.z }, { 1, 0, 0 }, 0.035f, inner, 12, SwChrome, SwChrome);
				mesh.Box({ 0.0f, hub.y + 0.1f, hub.z - 0.02f }, { Width(0.14f) * 0.9f, 0.025f, 0.045f }, Upright, SwMetalDark);

				for (const float side : { 1.0f, -1.0f })
				{
					mesh.Cylinder({ side * w * 0.3f, hub.y + 0.05f, hub.z - 0.02f }, { 0, 1, 0 }, 0.018f, 0.09f, 8, SwChrome, SwChrome); // Spring to axle.
					mesh.Cylinder({ side * (inner - 0.02f), hub.y, hub.z }, { 0, 1, 0 }, 0.03f, 0.1f, 10, SwChrome, SwChrome);
					const glm::vec3 from(side * (inner - 0.04f), hub.y, hub.z);
					const glm::vec3 to(side * w * 0.42f, floor + 0.1f, Z(0.44f));
					const glm::vec3 d = to - from;
					mesh.Cylinder((from + to) * 0.5f, glm::normalize(d), 0.02f, glm::length(d) * 0.5f, 10, SwChrome, SwChrome);

					// Headers sweeping down into the side pipes.
					const float z1 = wheels[3].z - radius * 1.08f - 0.1f;
					const float z0 = hub.z + radius + 0.2f;
					const float x = side * w * l.PipeX;
					const float y = floor + 0.14f;

					for (int k = 0; k < 4; ++k)
					{
						const glm::vec3 a(side * w * 0.36f, hood + 0.03f, z - 0.27f + 0.18f * static_cast<float>(k));
						const glm::vec3 b(side * w * 0.72f, hood - 0.03f, a.z + 0.12f);
						const glm::vec3 c(x, y, a.z + 0.4f);

						for (const auto& [p, q] : { std::pair{ a, b }, std::pair{ b, c } })
						{
							const glm::vec3 e = q - p;
							mesh.Cylinder((p + q) * 0.5f, glm::normalize(e), 0.028f, glm::length(e) * 0.5f + 0.012f, 12, SwChrome, SwChrome);
						}
					}

					mesh.Cylinder({ x, y, (z0 + z1) * 0.5f }, { 0, 0, 1 }, 0.058f, (z1 - z0) * 0.5f, 18, SwChrome, SwInterior);
				}

				// Flames licking back from the nose.
				for (int k = 0; k < 4; ++k)
				{
					const float q0 = 0.2f + 0.1f * static_cast<float>(k);
					const float to = 0.34f + 0.05f * static_cast<float>(k % 2) - 0.02f * static_cast<float>(k);

					for (int i = 0; i < 12; ++i)
					{
						const float a = static_cast<float>(i) / 12.0f;
						const float b = static_cast<float>(i + 1) / 12.0f;
						const auto at = [&](float t, float s)
						{
							const float u = glm::mix(0.03f, to, t);
							const float wide = 0.055f * std::pow(1.0f - t, 0.8f);
							const float q = q0 + 0.035f * std::sin(t * 7.0f + static_cast<float>(k)) + s * wide;
							return Point(u, q) + Normal(u, q) * 0.003f;
						};
						Both(at(a, -1.0f), at(b, -1.0f), at(b, 1.0f), at(a, 1.0f), SwFlame, Normal(0.15f, q0));
					}
				}
			}

			void BuildMonsterFrame()
			{
				// The ladder frame, axles, links and coil-overs under a raised body.
				const float w = he.x;
				const float y = floor - 0.16f;
				BoxBoth({ w * 0.42f, y, 0.0f }, { 0.055f, 0.08f, he.z * 0.88f }, SwMetalDark);

				for (const float z : { -0.6f, 0.0f, 0.6f }) // The mounts the body sits on.
				{
					BoxBoth({ w * 0.42f, y + 0.2f, he.z * z }, { 0.05f, 0.18f, 0.07f }, SwMetalDark);
				}

				for (const int i : { 1, 3 })
				{
					const glm::vec3 hub = wheels[static_cast<std::size_t>(i)];
					mesh.Cylinder({ 0.0f, hub.y, hub.z }, { 1, 0, 0 }, 0.09f, hub.x - 0.1f, 14, SwMetalDark, SwMetalDark);
					Pod({ 0.0f, hub.y, hub.z }, { 0.22f, 0.2f, 0.24f }, SwMetalDark);

					for (const float side : { 1.0f, -1.0f })
					{
						const glm::vec3 a(side * w * 0.55f, hub.y + 0.05f, hub.z);
						const glm::vec3 b(side * w * 0.46f, y + 0.12f, hub.z);
						const glm::vec3 d = b - a;
						mesh.Cylinder((a + b) * 0.5f, glm::normalize(d), 0.07f, glm::length(d) * 0.4f, 14, SwAccent, SwChrome);
						mesh.Cylinder((a + b) * 0.5f, glm::normalize(d), 0.03f, glm::length(d) * 0.55f, 10, SwChrome, SwChrome);
						const glm::vec3 c(side * w * 0.42f, y, hub.z * 0.25f);
						const glm::vec3 e = c - a;
						mesh.Cylinder((a + c) * 0.5f, glm::normalize(e), 0.03f, glm::length(e) * 0.5f, 10, SwChrome, SwChrome);
					}
				}
			}

			void BuildTrailer()
			{
				const float w = he.x;
				const float z0 = Z(0.27f);
				const float z1 = Z(1.0f);
				const float low = -he.y + 0.62f;
				const float high = he.y + 0.12f;
				const float yc = (low + high) * 0.5f;
				const float zc = (z0 + z1) * 0.5f;
				mesh.BoxFaces({ 0.0f, yc, zc }, { w, (high - low) * 0.5f, (z1 - z0) * 0.5f }, Upright, { SwTrailer, SwTrailer, SwTrailer, SwMetalDark, SwTrailer, SwTrailer });

				// Pressed ribs down the sides, rails top and bottom, a company stripe.
				const int ribs = 22;

				for (int k = 0; k <= ribs; ++k)
				{
					const float z = glm::mix(z0 + 0.05f, z1 - 0.05f, static_cast<float>(k) / static_cast<float>(ribs));
					BoxBoth({ w + 0.012f, yc, z }, { 0.014f, (high - low) * 0.5f, 0.022f }, SwTrailer);
				}

				for (const float y : { low, high })
				{
					BoxBoth({ w + 0.018f, y, zc }, { 0.022f, 0.045f, (z1 - z0) * 0.5f }, SwRim);
				}

				BoxBoth({ w + 0.02f, yc + 0.25f, zc }, { 0.012f, 0.22f, (z1 - z0) * 0.42f }, SwStripe);

				// The rear doors: a frame, lock rods, hinges, lamps and a bumper bar.
				BoxBoth({ w * 0.5f, yc, z1 + 0.006f }, { w * 0.47f, (high - low) * 0.47f, 0.008f }, SwTrailer);

				for (const float x : { 0.2f, 0.55f })
				{
					for (const float side : { 1.0f, -1.0f })
					{
						mesh.Cylinder({ side * w * x, yc, z1 + 0.035f }, { 0, 1, 0 }, 0.018f, (high - low) * 0.46f, 10, SwChrome, SwChrome);
					}

					BoxBoth({ w * x, yc - 0.35f, z1 + 0.05f }, { 0.09f, 0.018f, 0.014f }, SwChrome);
				}

				mesh.Box({ 0.0f, low - 0.32f, z1 - 0.04f }, { w * 0.94f, 0.06f, 0.05f }, Upright, SwStripe);
				BoxBoth({ w * 0.5f, low - 0.17f, z1 - 0.06f }, { 0.04f, 0.16f, 0.04f }, SwMetalDark);
				BoxBoth({ w * 0.82f, low - 0.045f, z1 + 0.0f }, { 0.16f, 0.05f, 0.02f }, SwTaillight);
				BoxBoth({ w * 0.55f, low - 0.045f, z1 + 0.0f }, { 0.06f, 0.05f, 0.02f }, SwIndicator);
				mesh.Box({ 0.0f, high - 0.06f, z1 + 0.012f }, { w * 0.4f, 0.02f, 0.012f }, Upright, SwTaillight);

				// Frame rails, tanks, side guards, mud flaps, the air deflector and stacks.
				BoxBoth({ w * 0.38f, low - 0.12f, 0.0f }, { 0.06f, 0.11f, he.z * 0.94f }, SwMetalDark);

				for (const float side : { 1.0f, -1.0f })
				{
					mesh.Cylinder({ side * w * 0.74f, low - 0.22f, Z(0.36f) }, { 0, 0, 1 }, 0.25f, 0.55f, 22, SwChrome, SwRim);
					mesh.Cylinder({ side * w * 0.8f, 0.5f, Z(0.247f) }, { 0, 1, 0 }, 0.065f, he.y + 0.2f, 14, SwChrome, SwInterior);

					// Brackets: the stacks to the cab, the side guards to the trailer.
					for (const float y : { 0.0f, he.y * 0.6f })
					{
						mesh.Box({ side * w * 0.8f, y, (Z(l.ShellEnd) + Z(0.247f)) * 0.5f - 0.02f }, { 0.03f, 0.03f, (Z(0.247f) - Z(l.ShellEnd)) * 0.5f + 0.03f }, Upright, SwMetalDark);
					}

					for (const float at : { 0.5f, 0.6f, 0.7f })
					{
						mesh.Box({ side * w * 0.94f, low - 0.18f, Z(at) }, { 0.012f, 0.2f, 0.03f }, Upright, SwMetalDark);
					}
				}

				for (const float y : { low - 0.12f, low - 0.34f })
				{
					BoxBoth({ w * 0.96f, y, Z(0.6f) }, { 0.014f, 0.04f, he.z * 0.24f }, SwRim);
				}

				for (const float side : { 1.0f, -1.0f })
				{
					mesh.Box({ side * wheels[3].x, low - 0.33f, wheels[3].z + radius + 0.16f }, { 0.2f, 0.33f, 0.01f }, Upright, SwTrim);
				}

				const float roof = floor + l.Roof;
				const float zf = Z(0.075f);
				const float zb = Z(0.225f);
				const float drop = std::max(high - roof, 0.1f);
				const glm::vec3 up(0, 1, -0.6f);

				for (int k = 0; k < 8; ++k)
				{
					const float a = static_cast<float>(k) / 8.0f;
					const float b = static_cast<float>(k + 1) / 8.0f;
					const auto y = [&](float t) { return roof + drop * std::sin(t * glm::half_pi<float>()); };
					const glm::vec3 pa(w * 0.76f, y(a), glm::mix(zf, zb, a));
					const glm::vec3 pb(w * 0.76f, y(b), glm::mix(zf, zb, b));
					mesh.Quad(Mirror(pa), pa, pb, Mirror(pb), SwPaint, &up);
					Both({ pa.x, roof - 0.05f, pa.z }, { pb.x, roof - 0.05f, pb.z }, pb, pa, SwPaint, { 1, 0, 0 });
				}

				// Cab marker lamps.
				for (int k = -2; k <= 2; ++k)
				{
					mesh.Box({ static_cast<float>(k) * w * 0.3f, roof - 0.01f, Z(0.05f) }, { 0.05f, 0.022f, 0.03f }, Upright, SwIndicator);
				}
			}

			// The plan shape: corners swept back round the nose and tail, and the ends raked. Bends
			// every part alike, so lamps and grilles wrap round the corners with the panels.
			glm::vec3 Bowed(glm::vec3 p) const
			{
				const float x = std::min(std::abs(p.x) / he.x, 1.15f);
				const float y = std::clamp((p.y - floor - l.Sill) / std::max(l.NoseTop - l.Sill, 0.1f), 0.0f, 1.4f);
				// Only the overhangs bend (the arches stay round their wheels), and never so far that
				// the panels fold over themselves.
				const auto reach = [&](float overhang, float bow, float rake)
				{
					return std::min(1.0f, 0.66f * overhang / std::max(bow + rake * 0.7f, 0.01f));
				};
				const bool covered = Covered(wheels[1]);
				const float ahead = covered ? wheels[1].z - ArchRadius() - 0.03f + he.z : 0.5f;
				const float nose = std::pow(std::clamp(1.0f - (p.z + he.z) / std::max(ahead, 0.05f), 0.0f, 1.3f), 1.35f);
				p.z += nose * reach(ahead, l.NoseBow, l.NoseRake) * (l.NoseBow * std::pow(x, 2.6f) + l.NoseRake * y);

				if (l.ShellEnd >= 1.0f)
				{
					const float behind = he.z - (wheels[3].z + ArchRadius() + 0.03f);
					const float tail = std::pow(std::clamp(1.0f - (he.z - p.z) / std::max(behind, 0.05f), 0.0f, 1.3f), 1.35f);
					const float t = std::clamp((p.y - floor - l.Sill) / std::max(l.TailTop - l.Sill, 0.1f), 0.0f, 1.4f);
					p.z -= tail * reach(behind, l.TailBow, l.TailRake) * (l.TailBow * std::pow(x, 2.6f) + l.TailRake * t);
				}

				return p;
			}

			void Bow()
			{
				for (auto& v : mesh.Vertices())
				{
					v.Position = Bowed(v.Position);
				}
			}

			BodyStyle style;
			Lines l;
			glm::vec3 he{ 1.0f };
			float radius = 0.36f;
			float floor = 0.0f;
			std::vector<glm::vec3> wheels;
			std::vector<glm::vec2> top;
			std::vector<glm::vec2> width;
			FlatMesh mesh;
		};

	} // namespace

	FlatMesh BuildBodyShell(BodyStyle style)
	{
		return Shell(style).Build();
	}

	std::vector<glm::vec3> ExhaustPositions(BodyStyle style)
	{
		return Shell(style).Pipes();
	}

} // namespace TakedownRush
