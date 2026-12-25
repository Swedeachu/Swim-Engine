#include "Sim/BodyParts.h"

namespace SuperStrikers
{

	namespace
	{

		glm::vec2 RightOf(const glm::vec2& way) { return { -way.y, way.x }; }

		glm::vec3 Nearest(const glm::vec3& a, const glm::vec3& b, const glm::vec3& p, float& share)
		{
			const glm::vec3 ab = b - a;
			const float l2 = glm::dot(ab, ab);
			share = l2 > 1.0e-8f ? Saturate(glm::dot(p - a, ab) / l2) : 0.0f;
			return a + ab * share;
		}

		// Nearest points of two segments.
		void Between(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d, glm::vec3& on1, glm::vec3& on2)
		{
			float s = 0.5f;
			float t = 0.5f;

			for (int i = 0; i < 4; ++i)
			{
				on1 = a + (b - a) * s;
				on2 = Nearest(c, d, on1, t);
				on1 = Nearest(a, b, on2, s);
			}
		}

	} // namespace

	float BounceOf(Part part)
	{
		switch (part)
		{
		case Part::Head: return 0.62f;
		case Part::Trunk: return 0.30f;
		case Part::Hips: return 0.34f;
		case Part::ArmL:
		case Part::ArmR: return 0.24f;
		case Part::LegL:
		case Part::LegR: return 0.38f;
		default: return 0.48f;
		}
	}

	float SlideOf(Part part) { return part == Part::Trunk ? 0.66f : part == Part::Head ? 0.86f : 0.78f; }

	const char* PartName(Part part)
	{
		constexpr const char* names[] = { "head", "chest", "hips", "arm", "arm", "thigh", "thigh", "shin", "shin" };
		return names[std::min<std::size_t>(static_cast<std::size_t>(part), std::size(names) - 1)];
	}

	Body BodyOf(const BodyState& state)
	{
		Body body;
		const glm::vec2 ahead = HeadingVector(state.Heading);
		const glm::vec2 right = RightOf(ahead);
		const float speed = Length(state.Velocity);
		const float run = SmoothStep(0.5f, 6.0f, speed);
		const float share = Saturate(state.Share);
		// From behind the ball, to it, and through it.
		const float swing = share < state.Contact ? share / std::max(state.Contact, 0.01f) - 1.0f : (share - state.Contact) / std::max(1.0f - state.Contact, 0.01f);

		// A frame the body is laid out in: `up` from the hips to the head, `front` where the belly looks.
		glm::vec3 up(0.0f, 1.0f, 0.0f);
		glm::vec3 front = Ground(ahead);
		glm::vec3 hips = Ground(state.At, state.Height + 0.94f - 0.05f * run);
		// Feet from the hips: across, along front, along up.
		std::array<glm::vec3, 2> feet{};
		std::array<glm::vec3, 2> hands{};
		std::array<glm::vec3, 2> speeds{}; // Of the feet: along front, the same frame.
		constexpr float Tall = 0.90f;

		for (int i = 0; i < 2; ++i)
		{
			const float side = i == 1 ? 1.0f : -1.0f;
			const float phase = (state.Stride + (i == 1 ? 0.0f : 0.5f)) * 2.0f * Pi;
			const float reach = 0.44f * run;
			feet[static_cast<std::size_t>(i)] = { side * Mix(0.15f, 0.08f, run), std::cos(phase) * reach, -Tall + std::max(0.0f, -std::sin(phase)) * 0.34f * run };
			hands[static_cast<std::size_t>(i)] = { side * 0.32f, -std::cos(phase) * 0.26f * run + 0.05f, 0.08f + 0.12f * run };
		}

		float lean = 0.16f * run;

		const std::size_t k = state.RightFoot ? 1 : 0;
		const float mine = state.RightFoot ? 1.0f : -1.0f;
		const auto lay = [&](const glm::vec2& way, float height, bool face)
		{
			// Flat out along `way`, head first, or feet first when `face` is off.
			up = glm::normalize(Ground(way * (face ? 1.0f : -1.0f), 0.12f));
			front = face ? glm::vec3(0.0f, -1.0f, 0.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
			hips = Ground(state.At, state.Height + height);
		};

		switch (state.Doing)
		{
		case Action::ShortPass:
		case Action::LongPass:
		case Action::Shot:
		case Action::Finesse:
		case Action::Chip:
		case Action::KeeperPunt:
		{
			feet[1 - k] = { -mine * 0.16f, 0.12f, -Tall };
			const float far = state.Doing == Action::ShortPass ? 0.38f : 0.55f;
			feet[k] = { mine * 0.14f, 0.42f + swing * far * (swing < 0.0f ? 1.5f : 0.7f), -Tall + 0.10f + std::abs(swing) * (swing > 0.0f ? 0.7f : 0.35f) * far };
			speeds[k] = { 0.0f, 9.0f * (1.0f - std::abs(swing)), 0.0f };
			break;
		}
		case Action::Volley:
		case Action::BicycleKick:
			if (state.Doing == Action::BicycleKick || state.Variant != 0)
			{
				up = glm::normalize(front * (state.Variant == VolleyScorpion ? 0.9f : -0.85f) + glm::vec3(0.0f, 0.35f, 0.0f));
				front = glm::vec3(0.0f, 1.0f, 0.0f);
				feet[k] = { mine * 0.10f, 0.55f, -0.55f };
				feet[1 - k] = { -mine * 0.12f, 0.10f, -0.72f };
				hips.y = state.Height + 0.85f;
			}
			else
			{
				feet[1 - k] = { -mine * 0.12f, 0.02f, -Tall };
				feet[k] = { mine * 0.16f, 0.48f + swing * 0.4f, -0.45f };
			}

			speeds[k] = { 0.0f, 8.0f * (1.0f - std::abs(swing)), 0.0f };
			break;
		case Action::Header:
			lean = 0.10f + 0.45f * (swing + 1.0f) * 0.5f;

			if (state.Variant == HeaderDiving && share > state.Contact * 0.4f)
			{
				lay(ahead, 0.75f, true);
				lean = 0.0f;
			}

			break;
		case Action::StandTackle:
		{
			const float out = SmoothStep(0.05f, 0.35f, share) * (1.0f - SmoothStep(0.65f, 1.0f, share));
			feet[k] = { mine * 0.06f, 0.20f + 0.62f * out, -Tall + 0.08f };
			feet[1 - k] = { -mine * 0.14f, -0.18f * out, -Tall };
			speeds[k] = { 0.0f, 5.0f * out, 0.0f };
			break;
		}
		case Action::SlideTackle:
			if (share > 0.08f && share < 0.88f)
			{
				lay(state.Way, 0.24f, false);
				up = glm::normalize(Ground(-state.Way, 0.55f)); // Up on an elbow.
				front = glm::normalize(Ground(state.Way * 0.55f, 1.0f));
				feet[k] = { mine * 0.05f, -0.42f, -0.92f };
				feet[1 - k] = { -mine * 0.10f, 0.02f, -0.52f };
			}

			break;
		case Action::BigHit:
			lean = 0.42f;
			break;
		case Action::KnockDown:
		case Action::Agony:
		case Action::KeeperBeaten:
			lay(state.Doing == Action::KnockDown ? state.Way : ahead, 0.20f, state.Variant == 1);
			break;
		case Action::GetUp:
			hips.y -= 0.55f * (1.0f - share);
			feet[0].z = feet[1].z = -Tall + 0.55f * (1.0f - share);
			break;
		case Action::KeeperSmother:
			lay(state.Way, 0.24f, true);
			hands = { glm::vec3{ -0.12f, 0.1f, 1.05f }, glm::vec3{ 0.12f, 0.1f, 1.05f } };
			break;
		case Action::KeeperDive:
		{
			const float out = Saturate(share / std::max(0.05f, state.Contact));
			const float high = state.Variant == 0 ? 0.32f : state.Variant == 1 ? 0.85f : 1.05f;
			up = glm::normalize(glm::mix(glm::vec3(0.0f, 1.0f, 0.0f), glm::normalize(Ground(state.Way, state.Variant == 2 ? 0.75f : 0.12f)), out));
			front = Ground(ahead);
			hips = Ground(state.At, state.Height + Mix(0.9f, high, out));
			hands = { glm::vec3{ -0.14f, 0.12f, Mix(0.4f, 1.18f, out) }, glm::vec3{ 0.14f, 0.12f, Mix(0.4f, 1.18f, out) } };
			break;
		}
		case Action::KeeperReady:
		case Action::Jockey:
			hips.y -= 0.12f;
			feet[0] = { -0.30f, 0.05f, -Tall + 0.12f };
			feet[1] = { 0.30f, 0.05f, -Tall + 0.12f };
			hands = { glm::vec3{ -0.62f, 0.25f, 0.15f }, glm::vec3{ 0.62f, 0.25f, 0.15f } };
			break;
		case Action::KeeperCatch:
			hands = { glm::vec3{ -0.14f, 0.36f, state.Variant == 0 ? -0.6f : (state.Variant == 1 ? 0.25f : 1.1f) }, glm::vec3{ 0.14f, 0.36f, state.Variant == 0 ? -0.6f : (state.Variant == 1 ? 0.25f : 1.1f) } };
			break;
		case Action::KeeperHold:
			hands = { glm::vec3{ -0.14f, 0.34f, 0.2f }, glm::vec3{ 0.14f, 0.34f, 0.2f } };
			break;
		default:
			break;
		}

		const glm::vec3 across = Ground(right);
		const auto place = [&](const glm::vec3& v) { return hips + across * v.x + front * v.y + up * v.z; };
		const glm::vec3 spine = glm::normalize(up + front * lean);
		const glm::vec3 neck = hips + spine * 0.56f;
		body[0] = { Part::Head, hips + spine * 0.70f, hips + spine * (BrowHeight + 0.02f - 0.94f + 0.06f), HeadRadius, {} };
		body[1] = { Part::Trunk, hips + spine * 0.18f, hips + spine * 0.46f, 0.19f, {} };
		body[2] = { Part::Hips, hips - across * 0.06f, hips + across * 0.06f, 0.17f, {} };

		for (int i = 0; i < 2; ++i)
		{
			const std::size_t n = static_cast<std::size_t>(i);
			const float side = i == 1 ? 1.0f : -1.0f;
			body[3 + n] = { i == 1 ? Part::ArmR : Part::ArmL, neck + across * (side * 0.21f) - up * 0.06f, place(hands[n]), 0.06f, {} };
			const glm::vec3 socket = hips + across * (side * 0.10f);
			const glm::vec3 foot = place(feet[n]);
			// The knee goes forward by as much as the leg is short of straight.
			const float gap = glm::length(foot - socket);
			const float bend = std::sqrt(std::max(0.0f, 0.46f * 0.46f - 0.25f * gap * gap));
			const glm::vec3 knee = (socket + foot) * 0.5f + front * bend;
			const glm::vec3 pace = front * speeds[n].y;
			body[5 + n] = { i == 1 ? Part::LegR : Part::LegL, socket, knee, 0.10f, pace * 0.5f };
			body[7 + n] = { i == 1 ? Part::ShinR : Part::ShinL, knee, foot + front * 0.10f + up * 0.03f, 0.075f, pace };
		}

		return body;
	}

	bool FirstTouched(const Body& body, const glm::vec3& a, const glm::vec3& b, float radius, PartHit& hit)
	{
		const float length = glm::length(b - a);
		const int steps = std::clamp(static_cast<int>(length / 0.04f) + 1, 1, 40);

		for (int i = 0; i <= steps; ++i)
		{
			const float share = static_cast<float>(i) / static_cast<float>(steps);
			const glm::vec3 at = glm::mix(a, b, share);
			float deepest = 0.0f;

			for (const Limb& limb : body)
			{
				float along = 0.0f;
				const glm::vec3 off = at - Nearest(limb.From, limb.To, at, along);
				const float d = glm::length(off);

				if (const float depth = limb.Radius + radius - d; depth > deepest && d > 1.0e-4f)
				{
					deepest = depth;
					const glm::vec3 n = off / d;
					hit = { &limb, share, n, at + n * depth, along, depth };
				}
			}

			if (deepest > 0.0f)
			{
				return true;
			}
		}

		return false;
	}

	bool DeepestPair(const Body& one, const Body& two, int& first, int& second, float& depth, glm::vec3& normal)
	{
		depth = 0.0f;

		for (int i = 0; i < PartCount; ++i)
		{
			for (int j = 0; j < PartCount; ++j)
			{
				const Limb& a = one[static_cast<std::size_t>(i)];
				const Limb& b = two[static_cast<std::size_t>(j)];
				glm::vec3 p;
				glm::vec3 q;
				Between(a.From, a.To, b.From, b.To, p, q);
				const glm::vec3 gap = q - p;
				const float d = glm::length(gap);

				if (const float in = a.Radius + b.Radius - d; in > depth)
				{
					depth = in;
					first = i;
					second = j;
					normal = d > 1.0e-4f ? gap / d : glm::vec3(1.0f, 0.0f, 0.0f);
				}
			}
		}

		return depth > 0.0f;
	}

} // namespace SuperStrikers
