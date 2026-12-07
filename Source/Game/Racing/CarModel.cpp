#include "Game/Racing/CarModel.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace Game::Racing
{

	namespace
	{

		// The side profile of a body. Heights are fractions of the collision box's half
		// height (H, from its centre); u runs 0 at the nose to 1 at the tail.
		struct Profile
		{
			float Nose = 0.0f;
			float Hood = 0.4f;
			float Deck = 0.5f;
			float Tail = 0.45f;
			float HoodFrontU = 0.08f;
			float WindshieldU = 0.38f;
			float RoofFrontU = 0.52f;
			float RoofRearU = 0.72f;
			float RearU = 0.86f;
			float RoofHeight = 0.5f;  // Metres above the highest belt.
			float RoofWidth = 0.76f;  // Of the body width.
			float BeltWidth = 0.9f;
			float NoseWidth = 0.86f;
			float TailWidth = 0.92f;
			float FrontNarrow = 1.0f; // Hot rods: the front is a narrow hood between bare wheels.
			float FrontNarrowU = 0.0f;
			float BottomRaise = 0.0f; // Metres (monster trucks sit high).
			float LowerStartU = 0.0f;
			float LowerEndU = 1.0f;
			int Pillars = 1; // Pillars between the side windows.
			bool Cabin = true;
		};

		float Lerp(float a, float b, float t)
		{
			return a + (b - a) * t;
		}

		// Piecewise linear through (u, value) keys sorted by u.
		float Keys(std::initializer_list<glm::vec2> keys, float u)
		{
			const glm::vec2* previous = nullptr;

			for (const auto& key : keys)
			{
				if (u <= key.x)
				{
					if (!previous)
					{
						return key.y;
					}

					const float t = (u - previous->x) / std::max(key.x - previous->x, 1e-5f);
					return Lerp(previous->y, key.y, std::clamp(t, 0.0f, 1.0f));
				}

				previous = &key;
			}

			return previous ? previous->y : 0.0f;
		}

		Profile ProfileOf(BodyStyle style)
		{
			Profile p;

			switch (style)
			{
			case BodyStyle::Hatch:
				p = { 0.0f, 0.35f, 0.5f, 0.45f, 0.08f, 0.3f, 0.48f, 0.9f, 0.97f, 0.6f, 0.82f };
				break;
			case BodyStyle::Coupe:
				p = { -0.1f, 0.32f, 0.52f, 0.5f, 0.08f, 0.36f, 0.5f, 0.69f, 0.87f, 0.56f, 0.78f };
				break;
			case BodyStyle::Muscle:
				p = { 0.2f, 0.48f, 0.54f, 0.52f, 0.06f, 0.36f, 0.5f, 0.7f, 0.84f, 0.58f, 0.8f };
				break;
			case BodyStyle::Super:
				p = { -0.45f, -0.05f, 0.5f, 0.55f, 0.1f, 0.3f, 0.47f, 0.6f, 0.92f, 0.44f, 0.66f };
				break;
			case BodyStyle::HotRod:
				p = { 0.15f, 0.35f, 0.5f, 0.45f, 0.06f, 0.48f, 0.58f, 0.72f, 0.8f, 0.36f, 0.78f };
				p.FrontNarrow = 0.48f;
				p.FrontNarrowU = 0.42f;
				break;
			case BodyStyle::Monster:
				p = { 0.3f, 0.55f, 0.52f, 0.52f, 0.06f, 0.3f, 0.4f, 0.56f, 0.58f, 0.66f, 0.86f };
				p.BottomRaise = 0.5f;
				break;
			case BodyStyle::Pickup:
				p = { 0.25f, 0.55f, 0.52f, 0.52f, 0.06f, 0.3f, 0.4f, 0.56f, 0.58f, 0.66f, 0.86f };
				break;
			case BodyStyle::Rally:
				p = { 0.0f, 0.35f, 0.5f, 0.48f, 0.08f, 0.32f, 0.48f, 0.86f, 0.96f, 0.58f, 0.82f };
				break;
			case BodyStyle::GrandTourer:
				p = { -0.15f, 0.3f, 0.48f, 0.48f, 0.08f, 0.4f, 0.54f, 0.71f, 0.92f, 0.54f, 0.76f };
				break;
			case BodyStyle::Interceptor:
			case BodyStyle::Sedan:
			case BodyStyle::Taxi:
				p = { 0.1f, 0.45f, 0.5f, 0.45f, 0.07f, 0.38f, 0.5f, 0.7f, 0.82f, 0.52f, 0.8f };
				break;
			case BodyStyle::Van:
				p = { 0.0f, 0.15f, 0.2f, 0.15f, 0.06f, 0.12f, 0.24f, 0.97f, 0.99f, 0.0f, 0.94f };
				p.Pillars = 2;
				break;
			case BodyStyle::Bus:
				p = { 0.0f, -0.2f, -0.2f, -0.2f, 0.02f, 0.015f, 0.035f, 0.985f, 0.995f, 0.0f, 0.97f };
				p.Pillars = 7;
				break;
			case BodyStyle::Truck:
				p = { 0.0f, -0.1f, -0.1f, -0.1f, 0.04f, 0.04f, 0.08f, 0.26f, 0.27f, 0.0f, 0.92f };
				p.LowerEndU = 0.3f;
				break;
			default:
				break;
			}

			return p;
		}

		struct BodyFrame
		{
			glm::vec3 He;
			float H;
			float W;
			float L;
			float Clearance;
			float Radius;
			Profile P;
			BodyStyle Style = BodyStyle::Sedan;
			std::vector<glm::vec3> Wheels;

			float Z(float u) const { return -L + 2.0f * L * u; }

			// Bare wheels on purpose: monster trucks stand outside the body, hot rods' front
			// wheels sit beside a narrow hood.
			bool Exposed(const glm::vec3& wheel) const
			{
				if (P.BottomRaise > 0.0f)
				{
					return true;
				}

				return P.FrontNarrowU > 0.0f && (wheel.z + L) / (2.0f * L) < P.FrontNarrowU;
			}

			// How much the fender over the nearest covered wheel shapes the body at u (1 over
			// the axle, 0 clear of the arch), and that wheel.
			float Fender(float u, const glm::vec3** which = nullptr) const
			{
				const float z = Z(u);
				float best = 0.0f;

				for (const auto& wheel : Wheels)
				{
					if (wheel.x < 0.0f || Exposed(wheel))
					{
						continue;
					}

					const float reach = Radius + 0.32f;
					const float d = std::abs(z - wheel.z) / reach;
					const float weight = d < 1.0f ? 0.5f + 0.5f * std::cos(d * glm::pi<float>()) : 0.0f;

					if (weight > best)
					{
						best = weight;

						if (which)
						{
							*which = &wheel;
						}
					}
				}

				return best;
			}

			float Top(float u) const
			{
				const float lift = P.BottomRaise;
				float top = lift + H * Keys({ { 0.0f, P.Nose }, { P.HoodFrontU, Lerp(P.Nose, P.Hood, 0.65f) }, { P.WindshieldU, P.Hood },
										   { P.RearU, P.Deck }, { 0.95f, P.Tail }, { 1.0f, P.Tail - 0.12f } },
										u);
				// A fender hump over each wheel, so a low hood or deck never leaves the tyre
				// standing out of the bodywork.
				const glm::vec3* wheel = nullptr;
				const float fender = Fender(u, &wheel);

				if (wheel && fender > 0.0f)
				{
					// The arch's top (see Bottom) plus a fender skin over it.
					const float crown = wheel->y + Radius + 0.05f + 0.15f;
					top = std::max(top, glm::mix(top, crown, std::min(1.0f, fender * 1.6f)));
				}

				return top;
			}

			float Width(float u) const
			{
				float w = W * Keys({ { 0.0f, P.NoseWidth }, { 0.07f, 0.98f }, { 0.5f, 1.0f }, { 0.93f, 0.99f }, { 1.0f, P.TailWidth } }, u);

				if (P.FrontNarrowU > 0.0f && u < P.FrontNarrowU)
				{
					const float t = std::clamp((P.FrontNarrowU - u) / 0.06f, 0.0f, 1.0f);
					w *= Lerp(1.0f, P.FrontNarrow, t);
				}

				// Flared arches: the side of the body stays outside the tyre's outer face.
				const glm::vec3* wheel = nullptr;
				const float fender = Fender(u, &wheel);

				if (wheel && fender > 0.0f)
				{
					const bool rear = wheel->z > 0.0f;
					const float outer = wheel->x + WheelWidth(Style, rear) * 0.5f + 0.03f;
					w = std::max(w, glm::mix(w, outer, std::min(1.0f, fender * 1.6f)));
				}

				return w;
			}

			float Bottom(float u) const
			{
				float bottom = -H + 0.04f + P.BottomRaise;
				const float z = Z(u);

				for (const auto& wheel : Wheels)
				{
					if (wheel.x < 0.0f)
					{
						continue;
					}

					const float a = Radius + 0.08f;
					const float d = std::abs(z - wheel.z);

					if (d < a)
					{
						const float archTop = wheel.y + Radius + 0.05f;
						const float t = d / a;
						bottom = std::max(bottom, glm::mix(bottom, archTop, std::sqrt(std::max(0.0f, 1.0f - t * t))));
					}
				}

				return std::min(bottom, Top(u) - 0.08f);
			}
		};

		BodyFrame MakeFrame(BodyStyle style)
		{
			BodyFrame f;
			f.He = BodyHalfExtents(style);
			f.H = f.He.y;
			f.W = f.He.x;
			f.L = f.He.z;
			f.Clearance = BodyClearance(style);
			f.Radius = BodyWheelRadius(style);
			f.P = ProfileOf(style);
			f.Style = style;
			f.Wheels = WheelPositions(style);
			return f;
		}

		std::vector<glm::vec3> Section(const BodyFrame& f, float u)
		{
			const float z = f.Z(u);
			const float t = f.Top(u);
			const float b = f.Bottom(u);
			const float w = f.Width(u);
			const float h = t - b;
			return { { w * 0.93f, b, z }, { w, b + 0.18f * h, z }, { w, b + 0.72f * h, z }, { w * 0.9f, t, z }, { -w * 0.9f, t, z },
				{ -w, b + 0.72f * h, z }, { -w, b + 0.18f * h, z }, { -w * 0.93f, b, z } };
		}

		void BuildLower(FlatMesh& mesh, const BodyFrame& f)
		{
			std::vector<float> us;
			const float from = f.P.LowerStartU;
			const float to = f.P.LowerEndU;
			const int steps = 36;

			for (int i = 0; i <= steps; ++i)
			{
				us.push_back(from + (to - from) * static_cast<float>(i) / static_cast<float>(steps));
			}

			// Extra stations around each arch so it reads round.
			for (const auto& wheel : f.Wheels)
			{
				if (wheel.x < 0.0f)
				{
					continue;
				}

				const float centre = (wheel.z + f.L) / (2.0f * f.L);
				const float a = (f.Radius + 0.08f) / (2.0f * f.L);

				for (int k = -6; k <= 6; ++k)
				{
					const float u = centre + a * static_cast<float>(k) / 6.0f;

					if (u > from && u < to)
					{
						us.push_back(u);
					}
				}

				for (const float edge : { centre - a - 0.002f, centre + a + 0.002f })
				{
					if (edge > from && edge < to)
					{
						us.push_back(edge);
					}
				}
			}

			std::sort(us.begin(), us.end());
			us.erase(std::unique(us.begin(), us.end(),
						 [](float a, float b)
						 {
							 return std::abs(a - b) < 0.003f;
						 }),
				us.end());
			std::vector<std::vector<glm::vec3>> sections;

			for (const float u : us)
			{
				sections.push_back(Section(f, u));
			}

			mesh.Loft(sections, SwPaint, true, true);
		}

		struct CabinStations
		{
			float U[4];
			float Belt[4];
			float Roof[4];
			float BeltW[4];
			float RoofW[4];
		};

		void BuildCabin(FlatMesh& mesh, const BodyFrame& f, BodyStyle style)
		{
			const Profile& p = f.P;
			CabinStations c{};
			c.U[0] = p.WindshieldU;
			c.U[1] = p.RoofFrontU;
			c.U[2] = p.RoofRearU;
			c.U[3] = p.RearU;
			float beltMax = 0.0f;

			for (int i = 0; i < 4; ++i)
			{
				c.Belt[i] = f.Top(c.U[i]) - 0.01f;
				beltMax = std::max(beltMax, c.Belt[i]);
			}

			float roofY = beltMax + p.RoofHeight;

			if (style == BodyStyle::Van || style == BodyStyle::Bus)
			{
				roofY = f.H + p.BottomRaise;
			}
			else if (style == BodyStyle::Truck)
			{
				roofY = f.H * 0.92f;
			}

			for (int i = 0; i < 4; ++i)
			{
				const float w = f.Width(c.U[i]);
				c.BeltW[i] = w * p.BeltWidth;
				c.RoofW[i] = w * p.RoofWidth;
				c.Roof[i] = roofY;
			}

			// The windshield base and the rear window base sit on the belt.
			c.Roof[0] = c.Belt[0] + 0.015f;
			c.RoofW[0] = c.BeltW[0];
			c.Roof[3] = c.Belt[3] + 0.015f;
			c.RoofW[3] = c.BeltW[3];
			const auto z = [&](int i)
			{
				return f.Z(c.U[i]);
			};
			const glm::vec3 up(0, 1, 0);

			for (int s = 0; s < 3; ++s)
			{
				const int i = s;
				const int j = s + 1;
				const glm::vec3 beltRi(c.BeltW[i], c.Belt[i], z(i));
				const glm::vec3 beltRj(c.BeltW[j], c.Belt[j], z(j));
				const glm::vec3 roofRi(c.RoofW[i], c.Roof[i], z(i));
				const glm::vec3 roofRj(c.RoofW[j], c.Roof[j], z(j));
				const glm::vec3 beltLi(-c.BeltW[i], c.Belt[i], z(i));
				const glm::vec3 beltLj(-c.BeltW[j], c.Belt[j], z(j));
				const glm::vec3 roofLi(-c.RoofW[i], c.Roof[i], z(i));
				const glm::vec3 roofLj(-c.RoofW[j], c.Roof[j], z(j));
				const glm::vec3 right(1, 0, 0);
				const glm::vec3 left(-1, 0, 0);
				// Sides: painted frame and inset glass.
				mesh.Quad(beltRi, beltRj, roofRj, roofRi, SwPaint, &right);
				mesh.Quad(beltLi, beltLj, roofLj, roofLi, SwPaint, &left);
				const float inset = s == 1 ? 0.1f : 0.16f;
				mesh.InsetQuad(beltRi, beltRj, roofRj, roofRi, SwGlass, inset, 0.006f, right);
				mesh.InsetQuad(beltLi, beltLj, roofLj, roofLi, SwGlass, inset, 0.006f, left);
				// Top: windshield, roof, rear window.
				const glm::vec3 outward = s == 0 ? glm::vec3(0, 1, -1) : (s == 2 ? glm::vec3(0, 1, 1) : up);
				mesh.Quad(roofRi, roofLi, roofLj, roofRj, SwPaint, &outward);

				if (s != 1)
				{
					mesh.InsetQuad(roofRi, roofLi, roofLj, roofRj, SwGlass, 0.09f, 0.006f, outward);
				}

				// Pillars over the side glass.
				if (s == 1)
				{
					for (int k = 1; k <= p.Pillars; ++k)
					{
						const float t = static_cast<float>(k) / static_cast<float>(p.Pillars + 1);
						const float half = 0.05f;
						const float zc = glm::mix(z(i), z(j), t);
						const float bw = glm::mix(c.BeltW[i], c.BeltW[j], t);
						const float rw = glm::mix(c.RoofW[i], c.RoofW[j], t);
						const float by = glm::mix(c.Belt[i], c.Belt[j], t);
						const float ry = glm::mix(c.Roof[i], c.Roof[j], t);

						for (const float side : { 1.0f, -1.0f })
						{
							const glm::vec3 out(side, 0, 0);
							mesh.Quad({ side * (bw + 0.012f), by, zc - half }, { side * (bw + 0.012f), by, zc + half },
								{ side * (rw + 0.012f), ry, zc + half }, { side * (rw + 0.012f), ry, zc - half }, SwPaint, &out);
						}
					}
				}
			}
		}

		void Lights(FlatMesh& mesh, const BodyFrame& f, BodyStyle style)
		{
			const glm::mat3 I(1.0f);
			const float zf = f.Z(0.0f);
			const float zr = f.Z(1.0f);
			const float noseTop = f.Top(0.02f);
			const float tailTop = f.Top(0.98f);
			const float wf = f.Width(0.02f);
			const float wr = f.Width(0.98f);
			const float bottomFront = f.Bottom(0.0f);
			const float bottomRear = f.Bottom(1.0f);
			const bool big = style == BodyStyle::Bus || style == BodyStyle::Truck || style == BodyStyle::Van;
			const float lightY = big ? bottomFront + 0.45f : noseTop - 0.09f;

			for (const float side : { 1.0f, -1.0f })
			{
				// Headlights, indicators, tail lights.
				mesh.Box({ side * wf * 0.66f, lightY, zf - 0.005f }, { wf * 0.14f, 0.055f, 0.03f }, I, SwHeadlight);
				mesh.Box({ side * wf * 0.9f, lightY, zf + 0.02f }, { wf * 0.05f, 0.04f, 0.03f }, I, SwIndicator);
				const float tailY = big ? bottomRear + 0.5f : tailTop - 0.1f;
				mesh.Box({ side * wr * 0.7f, tailY, zr + 0.005f }, { wr * 0.17f, 0.05f, 0.03f }, I, SwTaillight);
			}

			// Grille, bumpers, plates.
			mesh.Box({ 0.0f, lightY - 0.02f, zf - 0.004f }, { wf * 0.36f, 0.07f, 0.025f }, I, SwGrille);
			mesh.Box({ 0.0f, bottomFront + 0.12f, zf - 0.03f }, { wf * 0.97f, 0.08f, 0.06f }, I, SwTrim);
			mesh.Box({ 0.0f, bottomRear + 0.12f, zr + 0.03f }, { wr * 0.97f, 0.08f, 0.06f }, I, SwTrim);
			mesh.Box({ 0.0f, bottomRear + 0.3f, zr + 0.012f }, { 0.24f, 0.07f, 0.02f }, I, SwPlate);
			// Exhausts.
			if (style != BodyStyle::Bus && style != BodyStyle::Truck)
			{
				const bool twin = style == BodyStyle::Muscle || style == BodyStyle::Super || style == BodyStyle::GrandTourer ||
					style == BodyStyle::Coupe;

				for (const float side : { 1.0f, -1.0f })
				{
					if (!twin && side < 0.0f)
					{
						continue;
					}

					mesh.Cylinder({ side * wr * 0.55f, bottomRear + 0.06f, zr + 0.05f }, { 0, 0, 1 }, 0.045f, 0.08f, 8, SwChrome, SwTrim);
				}
			}
			// Mirrors.
			if (f.P.Cabin)
			{
				const float u = f.P.WindshieldU + 0.02f;
				const float y = f.Top(u) + 0.1f;
				const float w = f.Width(u) * f.P.BeltWidth;

				for (const float side : { 1.0f, -1.0f })
				{
					mesh.Box({ side * (w + 0.1f), y, f.Z(u) }, { 0.08f, 0.05f, 0.04f }, I, SwPaint);
				}
			}
		}

		void Wing(FlatMesh& mesh, const BodyFrame& f, float height, float width, float chord)
		{
			const glm::mat3 I(1.0f);
			const float u = 0.95f;
			const float z = f.Z(u) - 0.05f;
			const float top = f.Top(u);

			for (const float side : { 1.0f, -1.0f })
			{
				mesh.Box({ side * width * 0.75f, top + height * 0.5f, z }, { 0.03f, height * 0.5f, chord * 0.3f }, I, SwCarbon);
				mesh.Box({ side * width, top + height + 0.06f, z }, { 0.02f, 0.09f, chord * 0.55f }, I, SwPaint);
			}

			const glm::mat3 tilt = glm::mat3(glm::rotate(glm::mat4(1.0f), -0.12f, glm::vec3(1, 0, 0)));
			mesh.Box({ 0.0f, top + height, z }, { width, 0.025f, chord * 0.5f }, tilt, SwCarbon);
		}

		// Racing stripes over the top of the body and cabin.
		void Stripes(FlatMesh& mesh, const BodyFrame& f, float centre, float half)
		{
			const glm::vec3 up(0, 1, 0);

			for (const float side : { 1.0f, -1.0f })
			{
				if (centre == 0.0f && side < 0.0f)
				{
					continue;
				}

				const float x0 = side * centre - half;
				const float x1 = side * centre + half;
				const int steps = 28;

				for (int i = 0; i < steps; ++i)
				{
					const float u0 = 0.01f + 0.98f * static_cast<float>(i) / static_cast<float>(steps);
					const float u1 = 0.01f + 0.98f * static_cast<float>(i + 1) / static_cast<float>(steps);

					if (f.P.Cabin && u1 > f.P.WindshieldU && u0 < f.P.RearU)
					{
						continue;
					}

					const float y0 = f.Top(u0) + 0.008f;
					const float y1 = f.Top(u1) + 0.008f;
					mesh.Quad({ x0, y0, f.Z(u0) }, { x1, y0, f.Z(u0) }, { x1, y1, f.Z(u1) }, { x0, y1, f.Z(u1) }, SwStripe, &up);
				}
			}
		}

		void Character(FlatMesh& mesh, const BodyFrame& f, BodyStyle style)
		{
			const glm::mat3 I(1.0f);

			switch (style)
			{
			case BodyStyle::Coupe:
				Wing(mesh, f, 0.12f, f.W * 0.8f, 0.3f);
				break;
			case BodyStyle::Super:
				Wing(mesh, f, 0.26f, f.W * 0.95f, 0.38f);
				// Side intakes.
				for (const float side : { 1.0f, -1.0f })
				{
					mesh.Box({ side * f.W * 1.0f, f.Bottom(0.62f) + 0.3f, f.Z(0.62f) }, { 0.02f, 0.1f, 0.3f }, I, SwGrille);
				}
				Stripes(mesh, f, 0.0f, f.W * 0.06f);
				break;
			case BodyStyle::Muscle:
				// Hood scoop and twin stripes.
				mesh.Box({ 0.0f, f.Top(0.25f) + 0.07f, f.Z(0.25f) }, { f.W * 0.22f, 0.07f, 0.35f }, I, SwPaint);
				mesh.Box({ 0.0f, f.Top(0.25f) + 0.07f, f.Z(0.25f) - 0.36f }, { f.W * 0.18f, 0.04f, 0.01f }, I, SwGrille);
				Stripes(mesh, f, f.W * 0.14f, f.W * 0.06f);
				mesh.Box({ 0.0f, f.Top(0.97f) + 0.05f, f.Z(0.97f) }, { f.W * 0.85f, 0.04f, 0.1f }, I, SwPaint);
				break;
			case BodyStyle::Rally:
				Wing(mesh, f, 0.08f, f.W * 0.75f, 0.28f);
				mesh.Box({ 0.0f, f.P.RoofHeight + f.Top(0.6f) + 0.05f, f.Z(0.55f) }, { 0.18f, 0.05f, 0.22f }, I, SwPaint);
				Stripes(mesh, f, f.W * 0.5f, f.W * 0.08f);
				// Mud flaps and fog lights.
				for (const float side : { 1.0f, -1.0f })
				{
					mesh.Box({ side * f.W * 0.86f, f.Bottom(0.92f) + 0.08f, f.Z(0.92f) }, { 0.14f, 0.12f, 0.01f }, I, SwTrim);
					mesh.Cylinder({ side * f.W * 0.35f, f.Bottom(0.0f) + 0.32f, f.Z(0.0f) - 0.06f }, { 0, 0, 1 }, 0.08f, 0.03f, 10,
						SwTrim, SwHeadlight);
				}
				break;
			case BodyStyle::GrandTourer:
				// Long bonnet vents and a lip.
				for (const float side : { 1.0f, -1.0f })
				{
					mesh.Box({ side * f.W * 0.4f, f.Top(0.2f) + 0.01f, f.Z(0.2f) }, { 0.12f, 0.012f, 0.22f }, I, SwGrille);
				}
				mesh.Box({ 0.0f, f.Top(0.985f) + 0.03f, f.Z(0.985f) }, { f.W * 0.8f, 0.03f, 0.06f }, I, SwPaint);
				Stripes(mesh, f, 0.0f, f.W * 0.03f);
				break;
			case BodyStyle::Interceptor:
			{
				// Light bar and push bar.
				const float roofY = f.Top(0.6f) + f.P.RoofHeight + 0.02f;
				const float z = f.Z((f.P.RoofFrontU + f.P.RoofRearU) * 0.5f);
				mesh.Box({ 0.0f, roofY + 0.04f, z }, { f.W * 0.6f, 0.03f, 0.12f }, I, SwTrim);
				mesh.Box({ f.W * 0.3f, roofY + 0.1f, z }, { f.W * 0.28f, 0.05f, 0.1f }, I, SwLightRed);
				mesh.Box({ -f.W * 0.3f, roofY + 0.1f, z }, { f.W * 0.28f, 0.05f, 0.1f }, I, SwLightBlue);
				const float zf = f.Z(0.0f);

				for (const float side : { 1.0f, -1.0f })
				{
					mesh.Box({ side * f.W * 0.35f, f.Bottom(0.0f) + 0.35f, zf - 0.12f }, { 0.04f, 0.26f, 0.04f }, I, SwTrim);
				}

				mesh.Box({ 0.0f, f.Bottom(0.0f) + 0.5f, zf - 0.12f }, { f.W * 0.42f, 0.04f, 0.04f }, I, SwTrim);
				mesh.Box({ 0.0f, f.Bottom(0.0f) + 0.25f, zf - 0.12f }, { f.W * 0.42f, 0.04f, 0.04f }, I, SwTrim);
				// White doors.
				for (const float side : { 1.0f, -1.0f })
				{
					const float u0 = 0.4f;
					const float u1 = 0.7f;
					const float x = side * (f.Width(0.55f) + 0.006f);
					const float y0 = f.Bottom(0.55f) + 0.15f;
					const float y1 = f.Top(0.55f) - 0.08f;
					const glm::vec3 out(side, 0, 0);
					mesh.Quad({ x, y0, f.Z(u0) }, { x, y0, f.Z(u1) }, { x, y1, f.Z(u1) }, { x, y1, f.Z(u0) }, SwStripe, &out);
				}
				break;
			}
			case BodyStyle::Taxi:
			{
				const float roofY = f.Top(0.6f) + f.P.RoofHeight;
				mesh.Box({ 0.0f, roofY + 0.09f, f.Z(0.6f) }, { 0.32f, 0.09f, 0.12f }, I, SwTaxiSign);
				break;
			}
			case BodyStyle::HotRod:
			{
				// Bare engine: block, blower, intake and side pipes.
				const float hood = f.Top(0.22f);
				mesh.Box({ 0.0f, hood + 0.12f, f.Z(0.24f) }, { f.W * 0.36f, 0.14f, 0.42f }, I, SwChrome);
				mesh.Box({ 0.0f, hood + 0.34f, f.Z(0.24f) }, { f.W * 0.2f, 0.09f, 0.28f }, I, SwMetalDark);
				mesh.Box({ 0.0f, hood + 0.48f, f.Z(0.2f) }, { f.W * 0.16f, 0.06f, 0.1f }, I, SwChrome);

				// The exposed front end: a dropped beam axle between the front hubs, a leaf spring over
				// it and a radius rod from each hub back to the frame, so the wheels hang off the car
				// instead of floating beside the narrow nose.
				const glm::vec3 hub = f.Wheels[1]; // Front right.
				const float frontWidth = WheelWidth(style, false);
				const float inner = hub.x - frontWidth * 0.5f;
				const float rearZ = f.Wheels[3].z;
				mesh.Box({ 0.0f, hub.y - 0.02f, hub.z }, { inner, 0.035f, 0.04f }, I, SwChrome);
				mesh.Box({ 0.0f, hub.y + 0.1f, hub.z - 0.02f }, { f.Width(0.14f) * 0.9f, 0.03f, 0.05f }, I, SwMetalDark);

				for (const float side : { 1.0f, -1.0f })
				{
					// King pin and a radius rod angled back to the frame rail under the cab.
					mesh.Box({ side * (inner - 0.02f), hub.y, hub.z }, { 0.03f, 0.09f, 0.03f }, I, SwChrome);
					const glm::vec3 from(side * (inner - 0.04f), hub.y, hub.z);
					const glm::vec3 to(side * f.W * 0.4f, f.Bottom(0.4f) + 0.04f, f.Z(0.4f));
					const glm::vec3 d = to - from;
					mesh.Cylinder((from + to) * 0.5f, glm::normalize(d), 0.022f, glm::length(d) * 0.5f, 6, SwChrome, SwChrome);
					// Side pipes between the wheels (clear of both tyres).
					const float z0 = hub.z + f.Radius + 0.12f;
					const float z1 = rearZ - f.Radius * 1.08f - 0.12f;
					mesh.Cylinder({ side * f.W * 0.98f, f.Bottom(0.5f) + 0.12f, (z0 + z1) * 0.5f }, { 0, 0, 1 }, 0.06f, (z1 - z0) * 0.5f, 10,
						SwChrome, SwTrim);
					// Flames along the narrow hood sides.
					const float x = side * (f.Width(0.2f) + 0.006f);
					const glm::vec3 out(side, 0, 0);
					for (int k = 0; k < 3; ++k)
					{
						const float u0 = 0.06f + 0.1f * static_cast<float>(k);
						const float y = f.Top(0.2f) - 0.12f;
						mesh.Tri({ x, y - 0.1f, f.Z(u0) }, { x, y + 0.06f, f.Z(u0) }, { x, y - 0.02f, f.Z(u0 + 0.16f) }, SwFlame, &out);
					}
				}
				break;
			}
			case BodyStyle::Monster:
			case BodyStyle::Pickup:
			{
				// The bed: a dark floor sunk between painted rails and a tailgate.
				const float u0 = f.P.RearU + 0.01f;
				const float u1 = 0.95f;
				const float z0 = f.Z(u0);
				const float z1 = f.Z(u1);
				const float floor = f.Top(0.8f);
				const float w = f.Width(0.8f) * 0.97f;
				const float rail = 0.11f;
				const float wallTop = floor + rail;
				const glm::vec3 up(0, 1, 0);
				mesh.Quad({ w - 0.06f, floor + 0.006f, z0 + 0.06f }, { -(w - 0.06f), floor + 0.006f, z0 + 0.06f },
					{ -(w - 0.06f), floor + 0.006f, z1 - 0.06f }, { w - 0.06f, floor + 0.006f, z1 - 0.06f }, SwMetalDark, &up);

				for (const float side : { 1.0f, -1.0f })
				{
					mesh.Box({ side * (w - 0.03f), floor + rail * 0.5f, (z0 + z1) * 0.5f }, { 0.03f, rail * 0.5f, (z1 - z0) * 0.5f }, I, SwPaint);
				}

				mesh.Box({ 0.0f, floor + rail * 0.5f, z1 - 0.03f }, { w, rail * 0.5f, 0.03f }, I, SwPaint);
				mesh.Box({ 0.0f, floor + rail * 0.5f, z0 + 0.03f }, { w, rail * 0.5f, 0.03f }, I, SwPaint);

				if (style == BodyStyle::Monster)
				{
					// Roll bar and a chassis under the raised body.
					const float y = wallTop + 0.4f;

					for (const float side : { 1.0f, -1.0f })
					{
						mesh.Box({ side * (w - 0.1f), (wallTop + y) * 0.5f, z0 + 0.15f }, { 0.05f, (y - wallTop) * 0.5f + 0.05f, 0.05f }, I,
							SwChrome);
					}

					mesh.Box({ 0.0f, y, z0 + 0.15f }, { w - 0.05f, 0.05f, 0.05f }, I, SwChrome);
					mesh.Box({ 0.0f, f.Bottom(0.5f) - 0.15f, 0.0f }, { f.W * 0.45f, 0.12f, f.L * 0.9f }, I, SwMetalDark);
					// Light bar on the cab.
					const float roof = f.Top(0.5f) + f.P.RoofHeight;
					for (int k = -2; k <= 2; ++k)
					{
						mesh.Cylinder({ static_cast<float>(k) * 0.26f, roof + 0.1f, f.Z(f.P.RoofFrontU) + 0.05f }, { 0, 0, 1 }, 0.08f, 0.04f,
							8, SwTrim, SwHeadlight);
					}
				}
				break;
			}
			case BodyStyle::Truck:
			{
				// The trailer and the chassis under it.
				const float z0 = f.Z(0.33f);
				const float z1 = f.Z(1.0f);
				mesh.BoxFaces({ 0.0f, f.H * 0.25f, (z0 + z1) * 0.5f }, { f.W * 1.02f, f.H * 0.75f, (z1 - z0) * 0.5f }, I,
					{ SwTrailer, SwTrailer, SwTrailer, SwTrim, SwTrailer, SwTrailer });
				for (const float side : { 1.0f, -1.0f })
				{
					const float x = side * (f.W * 1.02f + 0.006f);
					const glm::vec3 out(side, 0, 0);
					mesh.Quad({ x, f.H * -0.1f, z0 + 0.3f }, { x, f.H * -0.1f, z1 - 0.3f }, { x, f.H * 0.05f, z1 - 0.3f },
						{ x, f.H * 0.05f, z0 + 0.3f }, SwStripe, &out);
				}
				mesh.Box({ 0.0f, -f.H + 0.35f, 0.0f }, { f.W * 0.5f, 0.15f, f.L * 0.95f }, I, SwMetalDark);
				break;
			}
			case BodyStyle::Bus:
			{
				// Destination board.
				mesh.Box({ 0.0f, f.H * 0.86f, f.Z(0.0f) - 0.01f }, { f.W * 0.6f, 0.1f, 0.02f }, I, SwTaxiSign);
				break;
			}
			default:
				break;
			}
		}

		void BakeWheels(FlatMesh& mesh, BodyStyle style)
		{
			const auto positions = WheelPositions(style);

			for (std::size_t i = 0; i < positions.size(); ++i)
			{
				const bool rear = i >= 2;
				FlatMesh wheel = BuildWheel(style, rear);
				glm::mat4 transform = glm::translate(glm::mat4(1.0f), positions[i]);

				if (positions[i].x < 0.0f)
				{
					transform = glm::scale(transform, glm::vec3(-1.0f, 1.0f, 1.0f));
				}

				mesh.Append(wheel, transform);
			}
		}

		float Hash01(const glm::vec3& p, std::uint32_t seed)
		{
			const auto q = glm::ivec3(glm::round(p * 20.0f));
			std::uint32_t h = seed * 0x9E3779B1u;
			h ^= static_cast<std::uint32_t>(q.x) * 0x85EBCA77u;
			h = (h << 13) | (h >> 19);
			h ^= static_cast<std::uint32_t>(q.y) * 0xC2B2AE3Du;
			h = (h << 13) | (h >> 19);
			h ^= static_cast<std::uint32_t>(q.z) * 0x27D4EB2Fu;
			h ^= h >> 15;
			h *= 0x2C1B3C6Du;
			h ^= h >> 12;
			return static_cast<float>(h & 0xffffu) / 65535.0f;
		}

	} // namespace

	float BodyClearance(BodyStyle style)
	{
		switch (style)
		{
		case BodyStyle::Monster:
			return 0.8f;
		case BodyStyle::Bus:
		case BodyStyle::Truck:
			return 0.32f;
		case BodyStyle::Pickup:
		case BodyStyle::Van:
			return 0.26f;
		case BodyStyle::Rally:
			return 0.2f;
		case BodyStyle::Super:
			return 0.12f;
		default:
			return 0.15f;
		}
	}

	std::vector<glm::vec3> WheelPositions(BodyStyle style)
	{
		const glm::vec3 he = BodyHalfExtents(style);
		const float r = BodyWheelRadius(style);
		const float y = -he.y - BodyClearance(style) + r;
		float track = he.x * 0.86f;
		float frontTrack = -1.0f;
		float front = -he.z * 0.66f;
		float rear = he.z * 0.66f;

		switch (style)
		{
		case BodyStyle::Monster:
			track = he.x + 0.05f;
			front = -he.z * 0.6f;
			rear = he.z * 0.62f;
			break;
		case BodyStyle::HotRod:
			// Front wheels tucked in a little: they stand free beside the narrow nose on the beam
			// axle (see Character), the fat rears fill their fenders.
			track = he.x * 0.92f;
			frontTrack = he.x * 0.82f;
			front = -he.z * 0.84f; // Out at the nose, the grille between them;
			rear = he.z * 0.6f;
			break;
		case BodyStyle::Bus:
			front = -he.z * 0.72f;
			rear = he.z * 0.6f;
			break;
		case BodyStyle::Truck:
			front = -he.z * 0.78f;
			rear = he.z * 0.74f;
			break;
		case BodyStyle::Super:
			front = -he.z * 0.64f;
			rear = he.z * 0.62f;
			break;
		default:
			break;
		}

		if (frontTrack < 0.0f)
		{
			frontTrack = track;
		}

		return { { -frontTrack, y, front }, { frontTrack, y, front }, { -track, y, rear }, { track, y, rear } };
	}

	float WheelWidth(BodyStyle style, bool rear)
	{
		switch (style)
		{
		case BodyStyle::Monster:
			return 0.62f;
		case BodyStyle::HotRod:
			return rear ? 0.42f : 0.2f;
		case BodyStyle::Muscle:
		case BodyStyle::Super:
			return rear ? 0.32f : 0.27f;
		case BodyStyle::Bus:
		case BodyStyle::Truck:
			return 0.32f;
		default:
			return 0.24f;
		}
	}

	FlatMesh BuildCarBody(BodyStyle style, bool wheelsBaked)
	{
		FlatMesh mesh;
		const BodyFrame f = MakeFrame(style);
		BuildLower(mesh, f);

		if (f.P.Cabin)
		{
			BuildCabin(mesh, f, style);
		}

		Lights(mesh, f, style);
		Character(mesh, f, style);

		if (wheelsBaked)
		{
			BakeWheels(mesh, style);
		}

		return mesh;
	}

	FlatMesh CrumpleBody(const FlatMesh& body, BodyStyle style, std::uint32_t seed)
	{
		FlatMesh mesh = body;
		const glm::vec3 he = BodyHalfExtents(style);

		for (auto& v : mesh.Vertices())
		{
			glm::vec3& p = v.Position;
			// The front folds back toward the cabin.
			const float front = std::clamp((-p.z - he.z * 0.3f) / (he.z * 0.75f), 0.0f, 1.0f);
			const float n = Hash01(p, seed);
			const float m = Hash01(p, seed + 7u);
			p.z += front * front * he.z * (0.32f + 0.12f * n);
			p.y -= front * 0.12f * (0.5f + m);
			p.x *= 1.0f + front * 0.08f * (n - 0.3f);
			// The roof dips and the panels ripple.
			if (p.y > he.y * 0.6f)
			{
				p.y -= 0.12f * (0.4f + 0.6f * m) * std::clamp((p.y - he.y * 0.6f) / 0.6f, 0.0f, 1.0f);
			}

			p += (glm::vec3(n, m, Hash01(p, seed + 13u)) - 0.5f) * 0.05f;
		}

		mesh.RecomputeNormals();
		return mesh;
	}

	FlatMesh BuildWheel(BodyStyle style, bool rear)
	{
		FlatMesh mesh;
		float r = BodyWheelRadius(style);
		const float width = WheelWidth(style, rear);

		if (style == BodyStyle::HotRod && rear)
		{
			r *= 1.08f;
		}

		const bool monster = style == BodyStyle::Monster;
		const int segments = monster ? 20 : 16;
		const float half = width * 0.5f;
		const glm::vec3 axis(1, 0, 0);
		// Tyre: faceted tread (monster tyres get chunky lugs).
		for (int i = 0; i < segments; ++i)
		{
			const float t0 = glm::two_pi<float>() * static_cast<float>(i) / static_cast<float>(segments);
			const float t1 = glm::two_pi<float>() * static_cast<float>(i + 1) / static_cast<float>(segments);
			const float lug = monster && (i % 2 == 0) ? 1.05f : 1.0f;
			const glm::vec3 d0(0.0f, std::cos(t0), std::sin(t0));
			const glm::vec3 d1(0.0f, std::cos(t1), std::sin(t1));
			const glm::vec3 out = d0 + d1;
			const float ro = r * lug;
			const float ri = r * 0.62f;
			// Tread.
			mesh.Quad({ -half, d0.y * ro, d0.z * ro }, { half, d0.y * ro, d0.z * ro }, { half, d1.y * ro, d1.z * ro },
				{ -half, d1.y * ro, d1.z * ro }, SwTire, &out);
			// Sidewalls (outer and inner), each from the rim out.
			for (const float side : { 1.0f, -1.0f })
			{
				const glm::vec3 n(side, 0, 0);
				const float x = side * half;
				const float xi = side * (half - 0.02f);
				mesh.Quad({ xi, d0.y * ri, d0.z * ri }, { x, d0.y * ro * 0.97f, d0.z * ro * 0.97f }, { x, d1.y * ro * 0.97f, d1.z * ro * 0.97f },
					{ xi, d1.y * ri, d1.z * ri }, SwTire, &n);
				// Rim face, recessed.
				const float xr = side * (half - 0.05f);
				mesh.Tri({ xr, 0.0f, 0.0f }, { xr, d0.y * ri, d0.z * ri }, { xr, d1.y * ri, d1.z * ri }, side > 0.0f ? SwRim : SwMetalDark, &n);
			}
		}

		// Spokes and a hub cap on the outer face.
		const int spokes = monster ? 6 : 5;

		for (int k = 0; k < spokes; ++k)
		{
			const float t = glm::two_pi<float>() * static_cast<float>(k) / static_cast<float>(spokes);
			const glm::mat3 rotation = glm::mat3(glm::rotate(glm::mat4(1.0f), t, axis));
			mesh.Box(rotation * glm::vec3(half - 0.04f, r * 0.33f, 0.0f), { 0.015f, r * 0.26f, r * 0.06f }, rotation, SwChrome);
		}

		mesh.Cylinder({ half - 0.03f, 0.0f, 0.0f }, axis, r * 0.14f, 0.02f, 10, SwChrome, SwChrome);
		return mesh;
	}

	FlatMesh BuildDebrisPanel(int kind)
	{
		FlatMesh mesh;
		const glm::mat3 I(1.0f);

		switch (kind % 4)
		{
		case 0: // Bonnet.
			mesh.Box({ 0, 0, 0 }, { 0.65f, 0.03f, 0.5f }, glm::mat3(glm::rotate(glm::mat4(1.0f), 0.1f, glm::vec3(1, 0, 0))), SwPaint);
			break;
		case 1: // Bumper.
			mesh.Box({ 0, 0, 0 }, { 0.8f, 0.09f, 0.08f }, I, SwTrim);
			break;
		case 2: // Door.
			mesh.Box({ 0, 0, 0 }, { 0.03f, 0.35f, 0.5f }, I, SwPaint);
			mesh.Box({ 0.035f, 0.18f, 0 }, { 0.005f, 0.14f, 0.38f }, I, SwGlass);
			break;
		default: // Wheel.
			mesh = BuildWheel(BodyStyle::Sedan, false);
			break;
		}

		return mesh;
	}

	FlatMesh BuildTrophy(int swatch)
	{
		FlatMesh mesh;
		const glm::mat3 I(1.0f);
		mesh.Box({ 0.0f, 0.08f, 0.0f }, { 0.22f, 0.08f, 0.22f }, I, SwWood);
		mesh.Box({ 0.0f, 0.19f, 0.0f }, { 0.16f, 0.03f, 0.16f }, I, swatch);
		mesh.Lathe({ { 0.07f, 0.22f }, { 0.04f, 0.3f }, { 0.035f, 0.42f }, { 0.06f, 0.46f }, { 0.16f, 0.55f }, { 0.22f, 0.7f }, { 0.24f, 0.86f },
					   { 0.26f, 0.9f }, { 0.2f, 0.88f }, { 0.04f, 0.6f } },
			18, swatch);

		// Handles.
		for (const float side : { 1.0f, -1.0f })
		{
			for (int k = 0; k < 6; ++k)
			{
				const float a0 = -1.2f + 2.4f * static_cast<float>(k) / 6.0f;
				const float a1 = -1.2f + 2.4f * static_cast<float>(k + 1) / 6.0f;
				const glm::vec3 c(side * 0.24f, 0.72f, 0.0f);
				const glm::vec3 p0 = c + glm::vec3(side * std::cos(a0) * 0.09f, std::sin(a0) * 0.1f, 0.0f);
				const glm::vec3 p1 = c + glm::vec3(side * std::cos(a1) * 0.09f, std::sin(a1) * 0.1f, 0.0f);
				const glm::vec3 mid = (p0 + p1) * 0.5f;
				const glm::vec3 along = p1 - p0;
				mesh.Box(mid, { glm::length(along) * 0.55f, 0.018f, 0.018f }, Basis(along, glm::vec3(0, 0, 1)), swatch);
			}
		}

		return mesh;
	}

	namespace
	{

		struct SwatchLook
		{
			glm::vec3 Color;
			float Roughness;
			float Metallic;
			glm::vec3 Emissive;
		};

		SwatchLook LookOf(int swatch, const glm::vec3& paint, const glm::vec3& stripe)
		{
			switch (swatch)
			{
			// Deep clear-coated paint (the PS2/PS3 racers' signature: the sky and street sliding
			// over the panels), with the grime and scratches of the palette roughening it in places.
			// Clear coat over the colour: a mirror-smooth lacquer (low roughness) with only a hint
			// of metal flake, so reflections stay white and sharp instead of tinting the paint
			// like coloured plastic.
			case SwPaint:
				return { paint * 0.82f, 0.07f, 0.12f, {} };
			case SwPaintDark:
				return { paint * 0.45f, 0.12f, 0.12f, {} };
			case SwGlass:
				return { { 0.04f, 0.06f, 0.09f }, 0.04f, 0.0f, {} };
			case SwChrome:
				return { { 0.86f, 0.87f, 0.9f }, 0.1f, 1.0f, {} };
			case SwTrim:
				return { { 0.05f, 0.05f, 0.06f }, 0.55f, 0.0f, {} };
			case SwTire:
				return { { 0.06f, 0.06f, 0.06f }, 0.9f, 0.0f, {} };
			case SwRim:
				return { { 0.72f, 0.72f, 0.75f }, 0.22f, 0.9f, {} };
			case SwHeadlight:
				return { { 1.0f, 1.0f, 0.95f }, 0.1f, 0.0f, { 1.0f, 0.96f, 0.86f } };
			case SwTaillight:
				return { { 0.8f, 0.04f, 0.03f }, 0.15f, 0.0f, { 0.9f, 0.04f, 0.02f } };
			case SwIndicator:
				return { { 1.0f, 0.55f, 0.05f }, 0.15f, 0.0f, { 0.55f, 0.25f, 0.0f } };
			case SwInterior:
				return { { 0.12f, 0.12f, 0.13f }, 0.8f, 0.0f, {} };
			case SwGrille:
				return { { 0.03f, 0.03f, 0.035f }, 0.5f, 0.3f, {} };
			case SwStripe:
				return { stripe, 0.3f, 0.2f, {} };
			case SwMetalDark:
				return { { 0.22f, 0.22f, 0.24f }, 0.35f, 0.85f, {} };
			case SwLightRed:
				return { { 1.0f, 0.1f, 0.1f }, 0.2f, 0.0f, { 1.0f, 0.05f, 0.05f } };
			case SwLightBlue:
				return { { 0.1f, 0.3f, 1.0f }, 0.2f, 0.0f, { 0.08f, 0.22f, 1.0f } };
			case SwGold:
				return { { 1.0f, 0.74f, 0.24f }, 0.18f, 1.0f, {} };
			case SwSilver:
				return { { 0.86f, 0.87f, 0.92f }, 0.16f, 1.0f, {} };
			case SwBronze:
				return { { 0.78f, 0.47f, 0.24f }, 0.26f, 1.0f, {} };
			case SwWood:
				return { { 0.22f, 0.1f, 0.05f }, 0.6f, 0.0f, {} };
			case SwTaxiSign:
				return { { 1.0f, 0.85f, 0.2f }, 0.3f, 0.0f, { 0.8f, 0.6f, 0.12f } };
			case SwTrailer:
				return { { 0.9f, 0.9f, 0.88f }, 0.5f, 0.0f, {} };
			case SwPlate:
				return { { 0.95f, 0.92f, 0.62f }, 0.4f, 0.0f, {} };
			case SwAccent:
				return { stripe * 0.6f, 0.3f, 0.3f, {} };
			case SwCarbon:
				return { { 0.08f, 0.08f, 0.09f }, 0.3f, 0.2f, {} };
			case SwFlame:
				return { { 1.0f, 0.45f, 0.04f }, 0.3f, 0.0f, { 0.25f, 0.08f, 0.0f } };
			default:
				return { { 0.5f, 0.5f, 0.5f }, 0.5f, 0.0f, {} };
			}
		}

		Grain GrainOf(int swatch)
		{
			switch (swatch)
			{
			case SwPaint:
			case SwPaintDark:
			case SwStripe:
			case SwAccent:
			case SwFlame:
				return Grain::Paint;
			case SwGlass:
				return Grain::Glass;
			case SwChrome:
			case SwGold:
			case SwSilver:
			case SwBronze:
				return Grain::Chrome;
			case SwTrim:
			case SwInterior:
			case SwCarbon:
				return Grain::Plastic;
			case SwTire:
				return Grain::Rubber;
			case SwRim:
			case SwGrille:
			case SwMetalDark:
			case SwTrailer:
				return Grain::Metal;
			case SwHeadlight:
			case SwTaillight:
			case SwIndicator:
			case SwLightRed:
			case SwLightBlue:
			case SwTaxiSign:
				return Grain::Emissive;
			case SwWood:
				return Grain::Wood;
			default:
				return Grain::Plain;
			}
		}

	} // namespace

	PaletteImages MakeCarPalette(const glm::vec3& paint, const glm::vec3& stripe, bool brake)
	{
		std::vector<SwatchPaint> swatches(static_cast<std::size_t>(PaletteGrid * PaletteGrid));

		for (int s = 0; s < PaletteGrid * PaletteGrid; ++s)
		{
			const SwatchLook look = LookOf(s, paint, stripe);
			SwatchPaint& p = swatches[static_cast<std::size_t>(s)];
			p.Color = look.Color;
			p.Roughness = look.Roughness;
			p.Metallic = look.Metallic;
			p.Emissive = look.Emissive;
			p.Pattern = GrainOf(s);

			if (brake && s == SwTaillight)
			{
				p.Emissive = glm::vec3(1.0f, 0.1f, 0.06f);
			}
			else if (s == SwTaillight)
			{
				p.Emissive *= 0.45f;
			}
		}

		// Seeded by the paint so every car's wear differs a little.
		const auto seed = static_cast<std::uint32_t>(paint.r * 1000.0f) * 31u + static_cast<std::uint32_t>(paint.g * 1000.0f) * 17u +
			static_cast<std::uint32_t>(paint.b * 1000.0f);
		return MakePaletteImages(PaletteSize, swatches, 0.7f, seed); // Road grime, dust and chips (lighter: the lacquer still reads).
	}

} // namespace Game::Racing
