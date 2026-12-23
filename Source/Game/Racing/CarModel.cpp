#include "Game/Racing/CarModel.h"

#include "Game/Racing/CarBody.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>

namespace Game::Racing
{

	namespace
	{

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

		// Smooth noise in -1..1, about `size` metres a lump.
		float Lumps(const glm::vec3& p, float size, std::uint32_t seed)
		{
			const auto corner = [seed](const glm::ivec3& q)
			{
				std::uint32_t h = seed * 0x9E3779B1u;
				h ^= static_cast<std::uint32_t>(q.x) * 0x85EBCA77u;
				h = (h << 13) | (h >> 19);
				h ^= static_cast<std::uint32_t>(q.y) * 0xC2B2AE3Du;
				h = (h << 13) | (h >> 19);
				h ^= static_cast<std::uint32_t>(q.z) * 0x27D4EB2Fu;
				h ^= h >> 15;
				h *= 0x2C1B3C6Du;
				h ^= h >> 12;
				return static_cast<float>(h & 0xffffu) / 32767.5f - 1.0f;
			};
			const glm::vec3 s = p / size;
			const glm::ivec3 b = glm::ivec3(glm::floor(s));
			glm::vec3 f = s - glm::floor(s);
			f = f * f * (3.0f - 2.0f * f);
			float sum = 0.0f;

			for (int k = 0; k < 8; ++k)
			{
				const glm::ivec3 o(k & 1, (k >> 1) & 1, (k >> 2) & 1);
				sum += corner(b + o) * (o.x ? f.x : 1.0f - f.x) * (o.y ? f.y : 1.0f - f.y) * (o.z ? f.z : 1.0f - f.z);
			}

			return sum;
		}

		// A surface of revolution round +X from (radius, x) points.
		void LatheX(FlatMesh& mesh, const std::vector<glm::vec2>& profile, int segments, int swatch)
		{
			for (std::size_t k = 0; k + 1 < profile.size(); ++k)
			{
				const glm::vec2 a = profile[k];
				const glm::vec2 b = profile[k + 1];
				const glm::vec2 normal(a.y - b.y, b.x - a.x); // (radial, x): left of the path.

				for (int i = 0; i < segments; ++i)
				{
					const float t0 = glm::two_pi<float>() * static_cast<float>(i) / static_cast<float>(segments);
					const float t1 = glm::two_pi<float>() * static_cast<float>(i + 1) / static_cast<float>(segments);
					const glm::vec3 d0(0.0f, std::cos(t0), std::sin(t0));
					const glm::vec3 d1(0.0f, std::cos(t1), std::sin(t1));
					const glm::vec3 out = (d0 + d1) * 0.5f * normal.x + glm::vec3(normal.y, 0.0f, 0.0f);
					mesh.Quad(d0 * a.x + glm::vec3(a.y, 0, 0), d1 * a.x + glm::vec3(a.y, 0, 0), d1 * b.x + glm::vec3(b.y, 0, 0), d0 * b.x + glm::vec3(b.y, 0, 0), swatch, &out);
				}
			}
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
		// Whole, as a wreck, dented and as traffic: every model starts from the same shell, and
		// that is what takes the time.
		struct Made
		{
			std::once_flag Once;
			FlatMesh Shell;
		};

		static std::array<Made, static_cast<std::size_t>(BodyStyle::Count)> shells;
		Made& made = shells[static_cast<std::size_t>(style)];
		std::call_once(made.Once, [&] { made.Shell = BuildBodyShell(style); });
		FlatMesh mesh = made.Shell;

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
			// The front folds back toward the cabin, in creases.
			const float front = std::clamp((-p.z - he.z * 0.3f) / (he.z * 0.75f), 0.0f, 1.0f);
			const float n = 0.5f + 0.5f * Lumps(p, 0.42f, seed);
			const float m = 0.5f + 0.5f * Lumps(p, 0.36f, seed + 7u);
			const glm::vec3 ripple(Lumps(p, 0.2f, seed + 13u), Lumps(p, 0.24f, seed + 19u), Lumps(p, 0.2f, seed + 23u));
			p.z += front * front * he.z * (0.32f + 0.12f * n);
			p.y += front * (0.16f * std::sin(p.z * 9.0f) * std::clamp(p.y + 0.2f, 0.0f, 1.0f) - 0.08f * (0.5f + m));
			p.x *= 1.0f + front * 0.08f * (n - 0.3f);

			// The roof dips and the panels buckle.
			if (p.y > he.y * 0.6f)
			{
				p.y -= 0.16f * (0.4f + 0.6f * m) * std::clamp((p.y - he.y * 0.6f) / 0.6f, 0.0f, 1.0f);
			}

			p += ripple * (0.035f + 0.06f * front);
		}

		mesh.RecomputeNormals();
		mesh.SmoothNormals(26.0f);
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
		const bool heavy = style == BodyStyle::Bus || style == BodyStyle::Truck;
		const bool sporty = style == BodyStyle::Super || style == BodyStyle::Coupe || style == BodyStyle::GrandTourer || style == BodyStyle::Hatch ||
			style == BodyStyle::Rally || style == BodyStyle::Muscle;
		const int segments = 40;
		const float half = width * 0.5f;
		const float bead = r * (sporty ? 0.72f : (monster ? 0.5f : (heavy ? 0.6f : 0.66f)));
		const glm::vec3 axis(1, 0, 0);

		// The tyre: bulged sidewalls and grooves round the tread.
		std::vector<glm::vec2> tyre{ { bead, -half + 0.012f }, { bead + (r - bead) * 0.35f, -half - 0.004f }, { bead + (r - bead) * 0.75f, -half + 0.004f }, { r * 0.985f, -half * 0.86f } };

		for (const float g : { -0.5f, 0.0f, 0.5f })
		{
			const float x = g * half * 0.95f;
			tyre.insert(tyre.end(), { { r, x - 0.012f }, { r - 0.012f, x - 0.006f }, { r - 0.012f, x + 0.006f }, { r, x + 0.012f } });
		}

		tyre.insert(tyre.end(), { { r * 0.985f, half * 0.86f }, { bead + (r - bead) * 0.75f, half - 0.004f }, { bead + (r - bead) * 0.35f, half + 0.004f }, { bead, half - 0.012f } });
		std::reverse(tyre.begin(), tyre.end());
		LatheX(mesh, tyre, segments, SwTire);

		if (monster)
		{
			for (int i = 0; i < 24; ++i)
			{
				const glm::mat3 turn = glm::mat3(glm::rotate(glm::mat4(1.0f), glm::two_pi<float>() * static_cast<float>(i) / 24.0f, axis));

				for (const float side : { 1.0f, -1.0f })
				{
					const float skew = static_cast<float>(i % 2) * 0.35f;
					mesh.Box(turn * glm::vec3(side * half * 0.56f, r + 0.02f, side * skew * 0.12f), { half * 0.42f, 0.045f, r * 0.055f }, turn, SwTire);
				}
			}
		}

		// The rim: a rolled lip, the barrel behind it and the back plate.
		LatheX(mesh, { { r * 0.1f, -half * 0.55f }, { bead * 0.92f, -half * 0.55f }, { bead * 0.92f, half - 0.05f }, { bead * 0.97f, half - 0.014f }, { bead + 0.004f, half - 0.004f }, { bead + 0.008f, half - 0.014f } }, segments, SwRim);
		// A vented disc shows through the spokes.
		LatheX(mesh, { { bead * 0.74f, -half * 0.1f }, { bead * 0.74f, half * 0.12f }, { bead * 0.28f, half * 0.12f } }, 32, SwMetalDark);

		const float face = half - (heavy ? 0.0f : 0.03f);

		if (heavy)
		{
			// Dished steel with hand holes and a ring of nuts.
			LatheX(mesh, { { bead * 0.92f, half - 0.09f }, { bead * 0.62f, half - 0.07f }, { bead * 0.44f, half + (rear ? -0.09f : 0.02f) }, { bead * 0.3f, half + (rear ? -0.1f : 0.045f) }, { 0.0f, half + (rear ? -0.1f : 0.05f) } }, 32, SwRim);

			for (int k = 0; k < 10; ++k)
			{
				const float t = glm::two_pi<float>() * static_cast<float>(k) / 10.0f;
				const glm::vec3 d(0.0f, std::cos(t), std::sin(t));
				mesh.Cylinder(d * bead * 0.5f + glm::vec3(half - 0.045f, 0, 0), axis, 0.014f, 0.03f, 6, SwChrome, SwChrome);
				mesh.Cylinder(d * bead * 0.77f + glm::vec3(half - 0.078f, 0, 0), axis, 0.032f, 0.004f, 12, SwInterior, SwInterior);
			}
		}
		else
		{
			// Spokes: tapered blades dished from the lip in to the hub.
			const int spokes = style == BodyStyle::Muscle || style == BodyStyle::HotRod ? 5 : (monster ? 8 : (style == BodyStyle::Super || style == BodyStyle::GrandTourer ? 10 : (sporty ? 7 : 9)));
			const float wide = style == BodyStyle::Muscle || style == BodyStyle::HotRod ? 0.2f : (spokes >= 9 ? 0.075f : 0.11f);
			const float dish = monster ? 0.12f : 0.03f;

			for (int k = 0; k < spokes; ++k)
			{
				const float t = glm::two_pi<float>() * static_cast<float>(k) / static_cast<float>(spokes);
				const glm::mat3 turn = glm::mat3(glm::rotate(glm::mat4(1.0f), t, axis));
				std::vector<std::vector<glm::vec3>> sections;

				for (const float s : { 0.12f, 0.35f, 0.62f, 0.95f })
				{
					const float x = face - dish * (1.0f - s) - 0.006f;
					const float w = bead * wide * (0.85f + 0.35f * s * s);
					const float d = 0.022f;
					sections.push_back({ turn * glm::vec3(x, bead * s, -w * 0.5f), turn * glm::vec3(x + 0.007f, bead * s, -w * 0.28f), turn * glm::vec3(x + 0.007f, bead * s, w * 0.28f),
						turn * glm::vec3(x, bead * s, w * 0.5f), turn * glm::vec3(x - d, bead * s, w * 0.4f), turn * glm::vec3(x - d, bead * s, -w * 0.4f) });
				}

				mesh.Loft(sections, SwRim, true, true);
			}

			const float hub = face - dish;
			LatheX(mesh, { { bead * 0.25f, hub - 0.03f }, { bead * 0.24f, hub + 0.004f }, { bead * 0.14f, hub + 0.012f } }, 24, SwRim);
			mesh.Cylinder({ hub + 0.012f, 0.0f, 0.0f }, axis, bead * 0.14f, 0.008f, 20, SwChrome, SwAccent);

			for (int k = 0; k < 5; ++k)
			{
				const float t = glm::two_pi<float>() * (static_cast<float>(k) + 0.5f) / 5.0f;
				mesh.Cylinder(glm::vec3(hub + 0.006f, std::cos(t) * bead * 0.19f, std::sin(t) * bead * 0.19f), axis, bead * 0.024f, 0.008f, 6, SwChrome, SwChrome);
			}
		}

		mesh.SmoothNormals(38.0f);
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
				return { paint * 0.92f, 0.1f, 0.22f, {} };
			case SwPaintDark:
				return { paint * 0.45f, 0.12f, 0.12f, {} };
			case SwGlass:
				return { { 0.012f, 0.016f, 0.02f }, 0.03f, 0.0f, {} };
			case SwChrome:
				return { { 0.86f, 0.87f, 0.9f }, 0.1f, 1.0f, {} };
			case SwTrim:
				return { { 0.05f, 0.05f, 0.06f }, 0.55f, 0.0f, {} };
			case SwTire:
				return { { 0.06f, 0.06f, 0.06f }, 0.9f, 0.0f, {} };
			case SwRim:
				return { { 0.72f, 0.72f, 0.75f }, 0.22f, 0.9f, {} };
			case SwHeadlight:
				return { { 0.9f, 0.92f, 0.95f }, 0.08f, 0.0f, { 0.5f, 0.5f, 0.48f } };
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
				return { { 0.82f, 0.83f, 0.82f }, 0.38f, 0.0f, {} };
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
				return Grain::Plain; // The world is reflected in it; nothing is painted on.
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

	namespace
	{

		// The surface of a finish: metal, roughness, how much flake.
		glm::vec3 SurfaceOf(PaintFinish finish)
		{
			switch (finish)
			{
			case PaintFinish::Metallic:
				return { 0.5f, 0.2f, 1.0f };
			case PaintFinish::Pearl:
				return { 0.18f, 0.12f, 0.5f };
			case PaintFinish::Candy:
				return { 0.78f, 0.13f, 0.3f };
			case PaintFinish::Satin:
				return { 0.4f, 0.4f, 0.0f };
			case PaintFinish::Matte:
				return { 0.0f, 0.68f, 0.0f };
			case PaintFinish::Chrome:
				return { 1.0f, 0.07f, 0.0f };
			case PaintFinish::Shift:
				return { 0.55f, 0.16f, 0.6f };
			default:
				return { 0.0f, 0.06f, 0.0f };
			}
		}

		SwatchPaint RimPaint(RimColor rims, const glm::vec3& body, const glm::vec3& accent)
		{
			switch (rims)
			{
			case RimColor::Gunmetal:
				return { { 0.36f, 0.37f, 0.4f }, 0.24f, 0.95f };
			case RimColor::Black:
				return { { 0.045f, 0.045f, 0.05f }, 0.16f, 0.2f };
			case RimColor::Gold:
				return { { 0.93f, 0.68f, 0.25f }, 0.2f, 1.0f };
			case RimColor::Bronze:
				return { { 0.62f, 0.4f, 0.24f }, 0.26f, 1.0f };
			case RimColor::Body:
				return { body, 0.14f, 0.25f };
			case RimColor::Accent:
				return { accent, 0.14f, 0.25f };
			default:
				return { { 0.84f, 0.85f, 0.88f }, 0.15f, 1.0f };
			}
		}

		float Linear(float srgb) { return srgb <= 0.04045f ? srgb / 12.92f : std::pow((srgb + 0.055f) / 1.055f, 2.4f); }

		// Whether a look shows an accent there (SwLivery on).
		bool Accented(int swatch, CarAccents accents)
		{
			const int bits = swatch - SwLivery + 1;

			switch (accents)
			{
			case CarAccents::Factory:
				return (bits & LiveryFactory) != 0;
			case CarAccents::Stripes:
				return (bits & LiveryStripes) != 0;
			case CarAccents::Flash:
				return (bits & LiveryFlash) != 0;
			case CarAccents::TwoTone:
				return (bits & LiveryTwoTone) != 0;
			case CarAccents::StripesAndFlash:
				return (bits & (LiveryStripes | LiveryFlash)) != 0;
			default:
				return false;
			}
		}

		SwatchPaint PaintOfLook(int swatch, const SwatchLook& look)
		{
			SwatchPaint p;
			p.Color = look.Color;
			p.Roughness = look.Roughness;
			p.Metallic = look.Metallic;
			p.Emissive = look.Emissive;
			p.Pattern = GrainOf(swatch);
			return p;
		}

		void LightTails(SwatchPaint& p, bool brake)
		{
			p.Emissive = brake ? glm::vec3(1.0f, 0.1f, 0.06f) : p.Emissive * 0.45f;
		}

	} // namespace

	glm::vec4 PaintEffectOf(const CarLook& look)
	{
		const PaintFinish finish = FinishOf(look);
		const glm::vec3 paint = GetPaint(look.Paint);
		glm::vec3 edge = paint;

		switch (finish)
		{
		case PaintFinish::Metallic:
			edge = paint * 0.5f;
			break;
		case PaintFinish::Pearl:
			// Toward a cool pink on light and cold colours, toward gold on warm ones.
			edge = glm::mix(paint, paint.r > paint.b + 0.2f ? glm::vec3(1.0f, 0.78f, 0.3f) : glm::vec3(0.7f, 0.62f, 0.95f), 0.5f);
			break;
		case PaintFinish::Candy:
			edge = paint * 0.38f;
			break;
		case PaintFinish::Satin:
			edge = paint * 0.75f;
			break;
		case PaintFinish::Shift:
			edge = glm::vec3(paint.b, paint.r, paint.g); // Round the colour wheel by a third.
			break;
		case PaintFinish::Gloss:
			edge = paint * 0.8f;
			break;
		default:
			break;
		}

		return { Linear(edge.r), Linear(edge.g), Linear(edge.b), SurfaceOf(finish).z };
	}

	PaletteImages MakeCarPalette(const CarLook& look, bool brake)
	{
		const PaintFinish finish = FinishOf(look);
		const glm::vec3 surface = SurfaceOf(finish);
		const glm::vec3 body = finish == PaintFinish::Chrome ? glm::mix(GetPaint(look.Paint), glm::vec3(0.95f), 0.25f) : GetPaint(look.Paint) * 0.96f;
		const glm::vec3 accent = AccentColorOf(look);
		// The accents lie under the same lacquer, but stay flat colour.
		const float accentRough = std::max(surface.y, 0.08f);
		std::vector<SwatchPaint> swatches;

		for (int s = 0; s < SwCount; ++s)
		{
			SwatchPaint p = PaintOfLook(s, LookOf(s, body, accent));
			const bool livery = s >= SwLivery;

			if (s == SwDuo || (livery && Accented(s, look.Accents)))
			{
				p = { accent, accentRough, 0.0f, {}, Grain::Lacquer, 0.0f };
			}
			else if (s == SwPaint || livery)
			{
				p = { body, surface.y, surface.x, {}, Grain::Lacquer, 1.0f };
			}
			else if (s == SwPaintDark)
			{
				p = { body * 0.5f, surface.y, surface.x * 0.5f, {}, Grain::Lacquer, 0.5f };
			}
			else if (s == SwStripe || s == SwAccent)
			{
				p.Pattern = Grain::Lacquer;
			}
			else if (s == SwBadge)
			{
				p = { { 0.03f, 0.06f, 0.2f }, 0.12f, 0.0f, {}, Grain::Lacquer, 0.0f };
			}
			else if (s == SwRim)
			{
				p = RimPaint(RimsOf(look), body, accent);
				p.Pattern = Grain::Lacquer;
			}
			else if (s == SwTaillight)
			{
				LightTails(p, brake);
			}

			swatches.push_back(p);
		}

		return MakePaletteImages(PaletteSize, swatches, 0.1f, static_cast<std::uint32_t>(look.Paint) * 977u + 5u);
	}

	PaletteImages MakeBurntPalette()
	{
		std::vector<SwatchPaint> swatches;

		for (int s = 0; s < SwCount; ++s)
		{
			SwatchPaint p;
			p.Color = { 0.075f, 0.066f, 0.06f };
			p.Roughness = 0.92f;
			p.Metallic = 0.1f;
			p.Pattern = Grain::Burnt;
			p.Emissive = glm::vec3(0.0f);

			switch (s)
			{
			case SwInterior:
			case SwGrille:
				p.Color = { 0.02f, 0.016f, 0.014f };
				p.Emissive = { 0.62f, 0.15f, 0.018f }; // Still going in there.
				break;
			case SwGlass:
				p.Color = { 0.012f, 0.011f, 0.01f };
				p.Emissive = { 0.2f, 0.045f, 0.005f };
				break;
			case SwTire:
			case SwTrim:
				p.Color = { 0.022f, 0.02f, 0.02f };
				p.Emissive = { 0.16f, 0.035f, 0.004f };
				break;
			case SwRim:
			case SwChrome:
			case SwMetalDark:
				p.Color = { 0.17f, 0.15f, 0.135f };
				break;
			default:
				p.Emissive = { 0.1f, 0.02f, 0.002f };
				break;
			}

			swatches.push_back(p);
		}

		return MakePaletteImages(PaletteSize, swatches, 0.0f, 4177u);
	}

	PaletteImages MakeCarPalette(const glm::vec3& paint, const glm::vec3& stripe, bool brake, float dirt)
	{
		std::vector<SwatchPaint> swatches;

		for (int s = 0; s < SwCount; ++s)
		{
			// Plain bodywork wherever another palette would show an accent.
			const int shown = s >= SwLivery ? static_cast<int>(SwPaint) : s == SwDuo ? static_cast<int>(SwStripe) : s;
			SwatchPaint p = PaintOfLook(shown, LookOf(shown, paint, stripe));

			if (s == SwTaillight)
			{
				LightTails(p, brake);
			}

			swatches.push_back(p);
		}

		// Seeded by the paint so every car's wear differs a little.
		const auto seed = static_cast<std::uint32_t>(paint.r * 1000.0f) * 31u + static_cast<std::uint32_t>(paint.g * 1000.0f) * 17u +
			static_cast<std::uint32_t>(paint.b * 1000.0f);
		return MakePaletteImages(PaletteSize, swatches, dirt, seed);
	}

} // namespace Game::Racing
