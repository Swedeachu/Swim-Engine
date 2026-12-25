#include "Art/CastPoser.h"
#include "Sim/BodyParts.h"
#include "Sim/Teams.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace SuperStrikers::Art
{

	namespace
	{

		glm::quat WorldTurn(float heading) { return AboutY(-glm::degrees(heading) - 90.0f); }

		glm::vec3 Place(const glm::mat4& m) { return glm::vec3(m[3]); }

		// Rotation vector of a unit quaternion, the short way.
		glm::vec3 Log(glm::quat q)
		{
			if (q.w < 0.0f)
			{
				q = -q;
			}

			const glm::vec3 v(q.x, q.y, q.z);
			const float l = glm::length(v);
			return l < 1.0e-6f ? v * 2.0f : v * (2.0f * std::atan2(l, q.w) / l);
		}

		glm::quat Exp(const glm::vec3& v)
		{
			const float angle = glm::length(v);
			return angle < 1.0e-6f ? glm::normalize(glm::quat(1.0f, v.x * 0.5f, v.y * 0.5f, v.z * 0.5f)) : glm::angleAxis(angle, v / angle);
		}

		glm::vec3 Shorten(const glm::vec3& v, float most)
		{
			const float l = glm::length(v);
			return l > most ? v * (most / l) : v;
		}

		constexpr float TouchSeconds = 0.2f; // From the boot on the ball to that foot on the ground.

		float Follow(float rate, float dt) { return 1.0f - std::exp(-rate * dt); }

		// Actions whose legs are the clip's even on the run; the others run on under it.
		bool OwnLegs(Action action)
		{
			switch (action)
			{
			case Action::Celebrate:
			case Action::Protest:
			case Action::Dejected:
			case Action::KeeperHold:
			case Action::KeeperCatch:
			case Action::ThrowInHold:
			case Action::SetPieceWait:
			case Action::Stunned:
			case Action::Off:
			case Action::UsePower:
			case Action::Trap:
			case Action::ChargeShot:
				return false;
			default:
				return true;
			}
		}

		Boot BootOf(const PlayerView& p)
		{
			const bool inside = p.Doing == Action::ShortPass || p.Doing == Action::Finesse || p.Doing == Action::StandTackle || p.Doing == Action::Trap;
			return p.Doing == Action::Volley && p.Variant == VolleyScorpion ? Boot::Heel : inside ? Boot::Inside : Boot::Laces;
		}

		// Kicks with the whole body in the air, which goes to the ball with them.
		bool Flies(const PlayerView& p) { return p.Doing == Action::BicycleKick || (p.Doing == Action::Volley && p.Variant != 0); }

	} // namespace

	bool MeetsBall(Action action)
	{
		switch (action)
		{
		case Action::ShortPass:
		case Action::LongPass:
		case Action::Shot:
		case Action::Finesse:
		case Action::Chip:
		case Action::Volley:
		case Action::Header:
		case Action::BicycleKick:
			return true;
		default:
			return false;
		}
	}

	void Poser::Begin(const Skeleton& bones, const Manner& style, int side, bool leads, std::uint32_t number)
	{
		*this = Poser{};
		skeleton = &bones;
		manner = style;
		team = ClubOf(side);
		captain = leads;
		seed = static_cast<float>((number * 2654435761u) >> 8u) / 16777216.0f;
		time = seed * 60.0f;
		habits = static_cast<int>(number % 5u);
	}

	glm::vec3 Poser::At(Joint joint) const { return Place(world * joints[joint]); }

	glm::vec3 Poser::HeadMiddle() const { return glm::vec3(world * joints[Head] * glm::vec4(0.0f, skeleton->Body.HeadUp, 0.0f, 1.0f)); }

	glm::vec3 Poser::Brow() const { return glm::vec3(world * joints[Head] * glm::vec4(0.0f, skeleton->Body.HeadUp + skeleton->Body.HeadRadius * 0.55f, -skeleton->Body.HeadRadius * 0.8f, 1.0f)); }

	glm::vec3 Poser::Palm(bool right) const { return glm::vec3(world * joints[right ? HandR : HandL] * glm::vec4(0.0f, -skeleton->Body.Palm * 0.75f, 0.0f, 1.0f)); }

	namespace
	{

		glm::vec3 StrikerOf(const Build& b, bool right, Boot with)
		{
			switch (with)
			{
			case Boot::Inside: return { (right ? -1.0f : 1.0f) * b.Ankle * 0.38f, -b.Ankle * 0.5f, -b.Instep * 0.55f };
			case Boot::Sole: return { 0.0f, -b.Ankle, -b.Instep * 0.7f };
			case Boot::Heel: return { 0.0f, -b.Ankle * 0.55f, b.Heel * 0.8f };
			default: return { 0.0f, -b.Ankle * 0.12f, -b.Instep * 0.8f };
			}
		}

	} // namespace

	glm::vec3 Poser::Striker(bool right, Boot with) const { return glm::vec3(world * joints[right ? FootR : FootL] * glm::vec4(StrikerOf(skeleton->Body, right, with), 1.0f)); }

	bool Poser::Holds(glm::vec3& at) const
	{
		if (holding)
		{
			at = held;
		}

		return holding;
	}

	const Clip* Poser::Choose(const Frame& frame, bool& ownLegs)
	{
		const PlayerView& p = frame.Player;
		const Book& book = Moves();
		ownLegs = OwnLegs(p.Doing);
		const auto of = [](const auto& list, int which) { return &list[static_cast<std::size_t>(std::clamp(which, 0, static_cast<int>(list.size()) - 1))]; };

		switch (p.Doing)
		{
		case Action::Move:
		case Action::Jockey:
		case Action::KeeperReady:
		case Action::Frozen:
			return nullptr;
		case Action::Skill:
			return of(book.Skills, p.Variant);
		case Action::Ability:
			return of(book.Abilities, p.Variant);
		case Action::UsePower:
			return of(book.Powers, p.Variant);
		case Action::Volley:
			return of(book.Volleys, p.Variant);
		case Action::Header:
			return of(book.Headers, p.Variant);
		case Action::Trap:
			return of(book.Traps, trap);
		case Action::KnockDown:
			return fellFront ? &book.FallFront : &book.FallBack;
		case Action::GetUp:
			return fellFront ? &book.UpFront : &book.UpBack;
		case Action::KeeperDive:
			return of(book.Dives, p.Variant);
		case Action::KeeperCatch:
			return of(book.Catches, p.Variant);
		case Action::Celebrate:
			// A captain does their own thing for the even ones, and always to the camera.
			return captain && (frame.Show || p.Variant % 2 == 0) ? of(book.CaptainParties, manner.Party) : of(book.Parties, p.Variant);
		case Action::Dejected:
			return of(book.Rages, p.Variant);
		case Action::Protest:
			return of(book.Protests, p.Variant);
		case Action::WarmUp:
			return of(book.WarmUps, p.Variant);
		case Action::Agony:
			return goesDown ? (fellFront ? &book.FallFront : &book.FallBack) : of(book.Agonies, p.Variant);
		default:
			return of(book.Of, static_cast<int>(p.Doing));
		}
	}

	float Poser::Beat(const Frame& frame, const Clip& clip)
	{
		const PlayerView& p = frame.Player;

		if (clip.Loop > 0.0f)
		{
			// Nobody dances in step with the next one.
			return since / clip.Loop + (p.Doing == Action::ChargeShot || p.Doing == Action::Protest || p.Doing == Action::Agony ? 0.0f : seed);
		}

		if (clip.Quick > 0.0f)
		{
			// Falls: in the air as long as the match keeps them there.
			const float height = p.Position.y / std::max(frame.Scale, 0.1f);

			if (grounded < 0.0f)
			{
				const float fell = since / clip.Quick;

				if (height > 0.12f)
				{
					return std::min(fell, 0.8f);
				}

				if (fell < 1.0f)
				{
					return fell;
				}

				grounded = 0.0f;
			}

			return std::max(beat, std::min({ 1.0f + grounded / 0.95f, 2.0f, frame.Cut ? 2.0f : beat + 3.6f * frame.Dt }));
		}

		const float share = Saturate(p.ActionTime / std::max(p.ActionLength, 0.01f));
		const float contact = std::clamp(p.Contact, 0.02f, 0.98f);
		return share < contact ? share / contact : 1.0f + (share - contact) / (1.0f - contact);
	}

	// Standing, walking, running, dribbling, jockeying, on the line: everything but the feet.
	Figure Poser::Running(const Frame& frame, float speed, const glm::vec2& way)
	{
		const PlayerView& p = frame.Player;
		const Build& b = skeleton->Body;
		const float quick = std::sqrt(9.81f * b.Leg());
		const float u = speed / quick; // 0 still, 0.8 walks, 1.4 jogs, 3 flat out.
		const float walk = SmoothStep(0.05f, 0.5f, u);
		const float run = SmoothStep(0.7f, 1.6f, u);
		const float fast = SmoothStep(1.6f, 3.0f, u);
		const float ahead = way.y; // -1 backwards .. 1 forwards.
		const float wave = std::cos(sway * 2.0f * Pi); // 1 when the right foot is far ahead.
		const float twice = std::cos((sway * 2.0f - duty * 0.5f - 0.02f) * 2.0f * Pi); // 1 in the middle of each stance.
		const float tired = (1.0f - SmoothStep(0.12f, 0.5f, p.Stamina)) * (frame.Show ? 0.0f : 1.0f);
		const bool jockey = p.Doing == Action::Jockey;
		const bool line = p.Doing == Action::KeeperReady;
		const bool flying = (p.Effects & EffectFlying) != 0 && p.Position.y > 0.4f;
		Figure f = Moves().EasyPose;

		// On the pitch nobody stands to attention.
		const float alert = frame.Show ? 0.25f : jockey || line ? 1.0f : 0.55f + 0.45f * run;
		f = Mix(f, Moves().ReadyPose, alert);
		const float breath = std::sin(time * (1.7f + 3.6f * tired));
		f.Spine.x += b.Hunch + (0.8f + 3.0f * tired) * breath;
		f.Head.x -= b.Hunch * 0.9f + 0.6f * breath;
		f.LeftArm.Shrug = f.RightArm.Shrug = (0.8f + 3.0f * tired) * breath;

		// Weight from one leg to the other.
		const float idle = 1.0f - walk;
		const float shift = std::sin(time * 0.55f + seed * 9.0f);
		f.Shift.x += idle * 0.035f * shift * manner.Sway;
		f.Hips.z += idle * 3.0f * shift * manner.Sway;
		f.Spine.z -= idle * 3.0f * shift * manner.Sway;

		// The run.
		const float swing = (18.0f * walk + 26.0f * run + 12.0f * fast) * manner.ArmSwing * (0.45f + 0.55f * std::abs(ahead));
		const float bias = 4.0f - 14.0f * run;
		f.LeftArm.Swing += bias * walk + swing * wave * (ahead < 0.0f ? -1.0f : 1.0f);
		f.RightArm.Swing += bias * walk - swing * wave * (ahead < 0.0f ? -1.0f : 1.0f);
		f.LeftArm.Elbow += run * (34.0f + 16.0f * fast) + run * 14.0f * wave;
		f.RightArm.Elbow += run * (34.0f + 16.0f * fast) - run * 14.0f * wave;
		f.LeftArm.Twist += run * (6.0f + 12.0f * wave);
		f.RightArm.Twist += run * (6.0f - 12.0f * wave);
		f.LeftArm.Curl = Mix(f.LeftArm.Curl, 62.0f, run);
		f.RightArm.Curl = Mix(f.RightArm.Curl, 62.0f, run);
		const float twist = (4.0f * walk + 7.0f * run) * manner.Sway;
		f.Hips.x += twist * wave * ahead;
		f.Spine.y -= twist * 1.3f * wave * ahead;
		f.Chest.y -= twist * 1.1f * wave * ahead;
		f.Head.y += twist * 1.4f * wave * ahead;
		const float side = std::sin(sway * 2.0f * Pi + 0.5f); // Over the foot that stands.
		f.Hips.z += (2.0f * walk + 1.5f * run) * side * manner.Sway;
		f.Spine.z -= (2.6f * walk + 2.0f * run) * side * manner.Sway;
		f.Shift.x += (0.03f * walk - 0.012f * run) * side * manner.Wide;
		f.Shift.y += (0.012f * walk * (1.0f - run)) * twice - (0.045f * run) * twice * manner.Bounce - 0.03f * run;
		f.Spine.x += 3.0f * run * twice;
		f.Head.x -= 3.0f * run * twice + 6.0f * run + 5.0f * fast;

		// Against and into it: the lean is what keeps a body over its feet.
		const float c = std::cos(p.Heading);
		const float s = std::sin(p.Heading);
		const glm::vec2 local(-s * push.x + c * push.y, c * push.x + s * push.y); // Right, forward.
		const glm::vec2 leans(std::clamp(local.y * 1.5f, -16.0f, 17.0f) + (5.0f * run + 9.0f * fast) * ahead * manner.Lean, std::clamp(local.x * 1.7f, -20.0f, 20.0f) + 7.0f * p.Lean * run + 3.0f * way.x * run);
		lean += (leans - lean) * (frame.Cut ? 1.0f : Follow(16.0f, frame.Dt));
		const float pitch = lean.x;
		const float roll = lean.y;
		f.Turn.y += pitch;
		f.Turn.z += roll;
		f.Head.x -= pitch * 0.55f;
		f.Head.z -= roll * 0.5f;
		f.Spine.z -= roll * 0.12f;
		f.LeftArm.Raise += std::max(roll, 0.0f) * 0.9f + 7.0f * run;
		f.RightArm.Raise += std::max(-roll, 0.0f) * 0.9f + 7.0f * run;
		// Braking sits back into it.
		const float brake = Saturate(-local.y * ahead / 14.0f) * walk;
		f.Shift.y -= 0.08f * brake;
		f.LeftArm.Raise += 16.0f * brake;
		f.RightArm.Raise += 16.0f * brake;

		if (dribble > 0.01f)
		{
			// Lower, arms out for balance and to hold them off.
			f.Shift.y -= 0.035f * dribble;
			f.Spine.x += 5.0f * dribble;
			f.LeftArm.Raise += 13.0f * dribble;
			f.RightArm.Raise += 13.0f * dribble;
			f.LeftArm.Elbow -= 10.0f * dribble * run;
			f.RightArm.Elbow -= 10.0f * dribble * run;
		}

		if (wobble > 0.01f && !frame.Show)
		{
			const float sway = std::sin(time * 10.5f + seed * 6.0f);
			const float mill = std::cos(time * 10.5f + seed * 6.0f);
			f.Turn.z += 9.0f * wobble * sway;
			f.Turn.y += 5.0f * wobble * mill;
			f.Spine.z -= 12.0f * wobble * sway;
			f.Head.z -= 5.0f * wobble * sway;
			f.LeftArm.Raise += wobble * (42.0f + 22.0f * sway);
			f.RightArm.Raise += wobble * (42.0f - 22.0f * sway);
			f.LeftArm.Swing += 26.0f * wobble * mill;
			f.RightArm.Swing -= 26.0f * wobble * mill;
			f.LeftArm.Curl = Mix(f.LeftArm.Curl, 5.0f, wobble);
			f.RightArm.Curl = Mix(f.RightArm.Curl, 5.0f, wobble);
			f.Mouth = std::max(f.Mouth, 0.5f * wobble);
		}

		if (jockey)
		{
			f.Shift.y -= 0.12f;
			f.Spine.x += 9.0f;
			f.Head.x -= 10.0f;
			f.Turn.x += 16.0f * (p.RightFoot ? 1.0f : -1.0f);
			f.Head.y -= 14.0f * (p.RightFoot ? 1.0f : -1.0f);
			Arm(f.LeftArm, f.LeftArm.Swing * 0.4f + 8.0f, 46.0f, 36.0f, 0.0f, 10.0f);
			Arm(f.RightArm, f.RightArm.Swing * 0.4f + 8.0f, 46.0f, 36.0f, 0.0f, 10.0f);
			f.Brow = 0.5f;
		}
		else if (line)
		{
			const float rock = std::sin(time * 6.2f);
			f.Shift.y -= 0.11f - 0.02f * rock;
			f.Spine.x += 8.0f;
			f.Head.x -= 10.0f;
			Arm(f.LeftArm, 26.0f + 3.0f * rock, 42.0f, 52.0f, 0.0f, 4.0f);
			Arm(f.RightArm, 26.0f + 3.0f * rock, 42.0f, 52.0f, 0.0f, 4.0f);
			f.Brow = 0.4f;
		}

		if (tired > 0.01f)
		{
			f.Spine.x += tired * (7.0f + 24.0f * idle);
			f.Head.x += tired * (4.0f - 10.0f * idle);
			f.Mouth = std::max(f.Mouth, tired * (0.35f + 0.15f * breath));
			f.Lids += 0.22f * tired;
			f.Brow -= 0.5f * tired;
			// Hands on the knees, while nothing happens.
			const float bend = tired * idle * (frame.Owns || jockey || line ? 0.0f : 1.0f);
			f.Spine.x += 14.0f * bend;
			f.Shift.y -= 0.1f * bend;
			f.Shift.z -= 0.1f * bend;

			for (ArmPose* arm : { &f.LeftArm, &f.RightArm })
			{
				arm->Swing = Mix(arm->Swing, 38.0f, bend);
				arm->Raise = Mix(arm->Raise, 14.0f, bend);
				arm->Elbow = Mix(arm->Elbow, 16.0f, bend);
				arm->Twist = Mix(arm->Twist, 26.0f, bend);
			}
		}

		if (flying)
		{
			f.Turn.y += 34.0f;
			f.Head.x -= 34.0f;
			f.Wings = 2.0f;
			Leg(f.LeftLeg, -14.0f, 5.0f, 16.0f + 8.0f * std::sin(time * 9.0f), 38.0f);
			Leg(f.RightLeg, -4.0f, 5.0f, 28.0f - 8.0f * std::sin(time * 9.0f), 38.0f);
			Arm(f.LeftArm, 24.0f, 62.0f, 20.0f, 0.0f, 5.0f);
			Arm(f.RightArm, 24.0f, 62.0f, 20.0f, 0.0f, 5.0f);
		}
		else
		{
			f.Wings = 0.25f * run + 0.5f * brake;
		}

		return f;
	}

	void Poser::Walk(const Frame& frame, const Clip* clip, float speed, const glm::vec2& way, const std::array<glm::vec2, 2>& homes, const std::array<float, 2>& stands)
	{
		const PlayerView& p = frame.Player;
		const Build& b = skeleton->Body;
		const float scale = frame.Scale;
		const float dt = frame.Dt;
		const float leg = b.Leg() * scale;
		const glm::vec2 at = Flat(p.Position);
		const glm::vec2 forward = HeadingVector(p.Heading);
		const glm::vec2 right(-forward.y, forward.x);
		const bool airborne = p.Position.y > 0.06f * scale;
		const float turned = WrapAngle(p.Heading - walkHeading); // Since the last frame.
		walkHeading = p.Heading;
		const float slow = 0.32f * scale;
		const bool wasGoing = going;
		going = speed > (going ? slow : slow * 1.5f) && !airborne;

		// How often the feet come round: longer legs, longer strides.
		const float u = speed / std::sqrt(9.81f * leg);
		float cadence = (0.78f + 0.44f * u) * std::sqrt(0.86f / leg) / manner.Stride * (1.0f + 0.45f * Saturate(0.6f - way.y)); // Short steps sideways and back.
		cadence *= 1.0f + 0.2f * std::abs(way.x);
		cadence *= 1.0f + 0.12f * dribble; // Short steps keep a foot near the ball.
		const float stride = speed / std::max(cadence, 0.1f);
		const float most = leg * (1.02f - 0.25f * Saturate(0.6f - way.y) - 0.3f * std::abs(way.x));
		duty = std::clamp(most / std::max(stride, 0.05f), 0.2f, 0.62f);

		if (going && !wasGoing)
		{
			// The one further behind goes first.
			const glm::vec2 v = Unit(p.Velocity);
			const bool lead = glm::dot(feet[1].At - feet[0].At, v) < 0.0f;
			phase = lead ? duty : duty + 0.5f;
			phase -= std::floor(phase);
			sway = phase;
			debt = 0.0f;
		}

		if (going)
		{
			float step = cadence * dt;

			if (const std::size_t k = p.RightFoot ? 1 : 0; touched < dt * 0.5f + 0.02f && dribble > 0.3f && !feet[k].Timed)
			{
				// The foot on the ball lands when its turn comes round, and the other one is down before that.
				phase = 1.0f - cadence * TouchSeconds - (p.RightFoot ? 0.0f : 0.5f);
				phase -= std::floor(phase);
				debt = 0.0f;

				if (FootState& other = feet[1 - k]; !other.Down && !other.Timed)
				{
					other.Timed = true;
					other.Seconds = 0.1f;
					other.From = other.At;
					other.FromHeight = other.Height;
					other.FromHeel = other.Heel;
					other.FromWay = other.Way;
					other.Step = 0.0f;
				}
			}

			if (clip != nullptr && clip->With == Meets::Foot && beat < 1.0f && p.ActionTime < dt * 1.5f + 0.001f)
			{
				// The other foot is down beside the ball when this one strikes it.
				const float left = std::max(p.Contact * p.ActionLength - p.ActionTime, 0.02f);
				const float wanted = duty * 0.4f + (p.RightFoot ? 0.5f : 0.0f);
				debt = wanted - (phase + cadence * left);
				debt -= std::round(debt);
			}

			const float pay = std::clamp(debt, -0.75f * step, 7.0f * dt);
			debt -= pay;
			phase += step + pay;
			phase -= std::floor(phase);
			// The body rides along, and does not jump when a foot is called to the ball out of turn.
			const float behind = phase - (sway + step + pay);
			sway += step + pay + std::clamp((behind - std::round(behind)) * Follow(9.0f, dt), -0.8f * step, 0.8f * step);
			sway -= std::floor(sway);
		}

		for (int i = 0; i < 2; ++i)
		{
			const std::size_t k = static_cast<std::size_t>(i);
			FootState& foot = feet[k];
			const float side = i == 1 ? 1.0f : -1.0f;

			if (!foot.Down && !frame.Cut)
			{
				// In the air it goes round with the body.
				const glm::vec2 off = foot.From - at;
				const float s = std::sin(turned);
				const float c = std::cos(turned);
				foot.From = at + glm::vec2(off.x * c - off.y * s, off.x * s + off.y * c);
				foot.FromWay += turned;
			}

			const glm::vec2 rest = at + (right * homes[k].x + forward * homes[k].y) * scale;
			const float out = p.Heading + bodyYaw + side * 0.12f;

			if (stands[k] < 0.5f || airborne)
			{
				// Carried by the pose. It comes back from wherever that has it.
				const glm::vec3 now = At(i == 1 ? ToeR : ToeL);
				const float up = std::max((now.y - b.Ankle * 0.38f * scale) / scale, 0.0f);
				// Let go of, not dropped: while it still counts it only follows.
				const float let = stand[k] < 0.06f || frame.Cut ? 1.0f : Follow(30.0f, dt);
				foot.At += (Flat(now) - foot.At) * let;
				foot.Height += (up - foot.Height) * let;
				foot.Way = p.Heading;
				foot.Down = false;
				foot.Timed = true;
				foot.Step = 0.0f;
				foot.Seconds = 0.12f + 0.14f * std::min(Dist(foot.At, rest) / leg, 1.5f);
				foot.From = foot.At;
				foot.FromHeight = foot.Height;
				foot.FromHeel = foot.Heel *= std::exp(-30.0f * dt);
				foot.FromWay = foot.Way;
				continue;
			}

			float in = phase + (i == 1 ? 0.0f : 0.5f);
			in -= std::floor(in);
			const float left = going && in >= duty ? (1.0f - in) / std::max(cadence, 0.1f) : 0.0f; // Seconds until it lands.
			const float travel = duty * stride;
			const auto lift = [&](float seconds)
			{
				foot.Down = false;
				foot.Timed = seconds > 0.0f;
				foot.Seconds = seconds;
				foot.Step = 0.0f;
				foot.From = foot.At;
				foot.FromHeel = foot.Heel;
				foot.FromHeight = foot.Height;
				foot.FromWay = foot.Way;
			};

			if (touched < 0.05f && dribble > 0.3f && !foot.Timed && p.RightFoot == (i == 1) && (going || feet[1 - k].Down))
			{
				lift(TouchSeconds); // It is on the ball now, whatever step it was in.
			}

			if (foot.Down)
			{
				const float away = Dist(foot.At, rest);
				const glm::vec2 past = foot.At - feet[1 - k].At;
				const bool over = side * glm::dot(past, right) < 0.02f * leg && std::abs(glm::dot(past, forward)) < 0.45f * leg;
				foot.Stood += dt;

				if (going && foot.Stood < 0.045f)
				{
					// It has to take the weight first.
				}
				else if (going)
				{
					if (in >= duty && in < 0.35f + 0.65f * duty)
					{
						lift(0.0f); // Later than that it came down out of turn, and waits for the next.
					}
					else if (away > leg * Mix(0.62f, 0.34f, std::abs(way.x)) || (foot.Strained && in > duty * 0.4f))
					{
						lift(0.16f); // Outrun.
					}
					else if (std::abs(WrapAngle(foot.Way - out)) > 0.6f || (over && feet[1 - k].Down))
					{
						lift(0.13f); // The body has turned over it.
					}
				}
				else if (foot.Down)
				{
					const float twisted = std::abs(WrapAngle(foot.Way - out));

					if ((away > 0.13f * leg || twisted > 0.62f) && feet[1 - k].Down)
					{
						lift(away > 0.4f * leg ? 0.15f : 0.24f);
					}
				}
			}

			if (foot.Down)
			{
				// Rolls off over the toes at the end of its stance.
				const float through = going ? in / duty : 0.0f;
				const float roll = SmoothStep(0.5f, 1.0f, through) * (24.0f + 26.0f * SmoothStep(0.6f, 1.8f, u)) * std::max(way.y, 0.25f);
				foot.Heel += (roll - foot.Heel) * Follow(30.0f, dt);
				foot.Height *= std::exp(-30.0f * dt);
				continue;
			}

			// In the air.
			const float swingSeconds = (1.0f - duty) / std::max(cadence, 0.1f);

			if (foot.Timed)
			{
				foot.Step += dt / std::max(foot.Seconds, 0.05f);
			}
			else if (going)
			{
				// With the stride, but no faster than a leg can swing: braking and starting change the stride under it.
				const float with = in >= duty ? (in - duty) / (1.0f - duty) : 1.0f;
				foot.Step = std::clamp(with, foot.Step, foot.Step + dt / 0.15f);
			}
			else
			{
				// Stopped with a foot in the air: put it down.
				foot.Step += dt / std::max(std::min(swingSeconds, 0.26f), 0.1f);
			}

			glm::vec2 landing = rest;

			if (going)
			{
				const float reach = foot.Timed ? (1.0f - foot.Step) * foot.Seconds : left;
				landing = rest + p.Velocity * std::clamp(reach, 0.0f, 0.5f) + Unit(p.Velocity) * travel * (foot.Timed ? 0.2f : Mix(0.43f, 0.25f, std::abs(way.x)));
			}

			const float t = Saturate(foot.Step);
			const float e = t * t * (3.0f - 2.0f * t);
			const float was = Dist(foot.At, rest);
			const glm::vec2 stood = foot.At + p.Velocity * dt; // Where it would be, held still under the body.
			foot.At = glm::mix(foot.From, landing, e);

			// It trails only as far as the leg is long, and less to the side; from further off it is drawn in.
			const float far = leg * Mix(0.72f, 0.28f, std::abs(way.x));

			if (const float off = Dist(foot.At, rest), may = std::max(far, was - 6.0f * leg * dt); off > may)
			{
				foot.At = rest + (foot.At - rest) * (may / off);
			}

			// And it goes round the other foot, not through it.
			const glm::vec2 past = foot.At - feet[1 - k].At;
			const float beside = 1.0f - SmoothStep(0.25f, 0.6f, std::abs(glm::dot(past, forward)) / leg);

			if (const float lacks = 0.14f * leg - side * glm::dot(past, right); lacks > 0.0f)
			{
				foot.At += right * (side * lacks * beside);
			}

			// No leg swings faster than this.
			if (const float moves = Dist(foot.At, stood), may = (0.8f * speed + 4.5f * leg) * dt; moves > may && !frame.Cut)
			{
				foot.At = stood + (foot.At - stood) * (may / moves);
			}

			const float swift = SmoothStep(0.5f, 2.2f, u);
			const float step = Saturate(Dist(foot.From, landing) / (0.5f * leg));
			const float high = b.Leg() * (0.05f + 0.07f * step + 0.3f * swift * manner.Knees);
			const float height = foot.FromHeight * (1.0f - e) + high * std::sin(Pi * std::pow(t, 0.8f));
			foot.Height = std::min(height, foot.Height + 6.0f * b.Leg() * dt);
			// Trails with the toes down, comes through level, reaches with them up.
			const float trail = (14.0f + 62.0f * swift) * std::sin(Pi * std::min(t * 1.5f, 1.0f));
			const float reachUp = -(5.0f + 9.0f * (1.0f - swift)) * SmoothStep(0.55f, 0.9f, t) * (1.0f - SmoothStep(0.93f, 1.0f, t)) * std::max(way.y, 0.0f);
			const float heel = foot.FromHeel * (1.0f - SmoothStep(0.0f, 0.4f, t)) + (going ? trail + reachUp : trail * 0.4f);
			foot.Heel += std::clamp(heel - foot.Heel, -1300.0f * dt, 1300.0f * dt);
			foot.Way = foot.FromWay + WrapAngle(out - foot.FromWay) * SmoothStep(0.05f, 0.8f, t);

			if (foot.Step >= 1.0f)
			{
				foot.Down = true;
				foot.Stood = 0.0f;
				foot.Timed = false;
				foot.Height = 0.0f;
				foot.Heel *= 0.4f;
			}
		}
	}

	void Poser::Gaze(const Frame& frame, float weight)
	{
		const PlayerView& p = frame.Player;
		const Build& b = skeleton->Body;
		const glm::vec3 look = frame.Show ? frame.Watch : frame.Ball.Position;
		const glm::vec3 from = Place(joints[Head]) + glm::vec3(0.0f, b.Eye.y, 0.0f);
		const glm::vec3 to = Local(look) - from;
		const float flat = std::sqrt(to.x * to.x + to.z * to.z);
		// Against where the chest looks.
		const glm::vec3 chest = glm::vec3(joints[Chest] * glm::vec4(0, 0, -1, 0));
		const float bodyYaw = std::atan2(-chest.x, -chest.z);
		const float bodyPitch = std::asin(std::clamp(-chest.y, -1.0f, 1.0f));
		float yaw = glm::degrees(WrapAngle(std::atan2(-to.x, -to.z) - bodyYaw));
		float pitch = glm::degrees(std::atan2(-to.y, std::max(flat, 0.05f)) - bodyPitch);

		if (std::abs(yaw) > 128.0f)
		{
			yaw = pitch = 0.0f; // Behind: he knows.
		}

		if (frame.Owns && !frame.Show)
		{
			// Down at the ball at each touch, up at the pitch between.
			pitch *= 0.45f + 0.3f * std::sin(time * 1.7f + seed * 20.0f);
			yaw *= 0.6f;
		}

		const glm::vec2 want(std::clamp(yaw, -68.0f, 68.0f), std::clamp(pitch, -38.0f, 42.0f));
		gaze += (want * weight - gaze) * Follow(9.0f, frame.Dt > 0.0f ? frame.Dt : (frame.Cut ? 1.0f : 0.0f));
		// What the clip has the head do gives way to it.
		const auto part = [this, weight](Joint joint, float share)
		{
			const glm::quat aim = AboutY(gaze.x * share) * AboutX(-gaze.y * share);
			pose.Turn[joint] = glm::normalize(aim * glm::slerp(pose.Turn[joint], glm::quat(1, 0, 0, 0), 0.6f * weight));
		};
		pose.Turn[Chest] = glm::normalize(AboutY(gaze.x * 0.12f) * pose.Turn[Chest]);
		part(Neck, 0.34f);
		part(Head, 0.54f);
		glm::vec2 eye(std::clamp(yaw - gaze.x, -26.0f, 26.0f), std::clamp(pitch - gaze.y, -16.0f, 16.0f));
		// Darting now and then.
		const float dart = std::floor(time * 0.7f + seed * 7.0f);
		eye += glm::vec2(std::sin(dart * 12.9f), std::sin(dart * 78.2f) * 0.4f) * 7.0f * (1.0f - 0.6f * weight);
		eyes += (eye - eyes) * Follow(24.0f, frame.Dt > 0.0f ? frame.Dt : (frame.Cut ? 1.0f : 0.0f));
		const glm::quat eyeTurn = AboutY(eyes.x) * AboutX(-eyes.y);
		pose.Turn[EyeL] = eyeTurn;
		pose.Turn[EyeR] = eyeTurn;
		(void)p;
	}

	void Poser::StartBlend(float seconds)
	{
		// Turning a whole body round takes its time, whatever it goes into.
		const float round = glm::length(Log(lastTurn[Pelvis] * glm::inverse(WorldTurn(lastHeading) * pose.Turn[Pelvis])));
		const float whole = std::max(seconds + 0.13f * std::max(round - 0.35f, 0.0f), 0.03f);
		hipEase = 4.4f / whole;

		for (std::size_t j = 0; j < CoreJoints; ++j)
		{
			// The pelvis in world space: a heading that jumps is not a body that does.
			offset[j] = Shorten(Log(lastTurn[j] * glm::inverse(j == Pelvis ? WorldTurn(lastHeading) * pose.Turn[j] : pose.Turn[j])), 2.9f);
			offsetSpeed[j] = Shorten(turnSpeed[j], 14.0f) * 0.55f;
			ease[j] = 4.4f / (whole + 0.06f * std::max(glm::length(offset[j]) - 0.5f, 0.0f));
		}

		hipOffset = lastHips - WorldTurn(lastHeading) * pose.Hips;
		hipOffsetSpeed = Shorten(hipSpeed, 4.0f) * 0.5f;
	}

	void Poser::ApplyBlend(float dt)
	{
		const auto settle = [dt](glm::vec3& x, glm::vec3& v, float ease)
		{
			const float decay = std::exp(-ease * dt);
			// Critically damped: gone after `Blend`, starting with the speed it had.
			const glm::vec3 k = v + x * ease;
			x = (x + k * dt) * decay;
			v = (v - k * (ease * dt)) * decay;
		};
		const glm::quat turn = WorldTurn(lastHeading);
		const glm::quat back = glm::inverse(turn);

		for (std::size_t j = 0; j < CoreJoints; ++j)
		{
			settle(offset[j], offsetSpeed[j], ease[j]);

			if (glm::dot(offset[j], offset[j]) > 1.0e-8f)
			{
				pose.Turn[j] = glm::normalize(j == Pelvis ? back * Exp(offset[j]) * turn * pose.Turn[j] : Exp(offset[j]) * pose.Turn[j]);
			}
		}

		settle(hipOffset, hipOffsetSpeed, hipEase);
		pose.Hips += back * hipOffset;
	}

	void Poser::Update(const Frame& given)
	{
		Frame frame = given;
		frame.Dt = std::clamp(frame.Dt, 0.0f, 0.1f);
		frame.Scale = std::max(frame.Scale, 0.05f);
		const bool first = frame.Cut || !ready;
		frame.Cut = first;

		if (frame.Dt <= 0.0f && !first)
		{
			return; // Held: nothing about anybody changes.
		}

		const PlayerView& p = frame.Player;
		const Build& b = skeleton->Body;
		const float scale = frame.Scale;
		const float dt = frame.Dt;
		time += dt;
		++revision;

		world = glm::scale(glm::translate(glm::mat4(1.0f), p.Position) * glm::mat4_cast(WorldTurn(p.Heading)), glm::vec3(scale));
		inverse = glm::inverse(world);
		const float ground = -p.Position.y / scale;

		// --- What is new ----------------------------------------------------------------------------
		const bool changed = first || p.Doing != doing || p.Variant != variant || p.ActionTime < actionTime - 0.05f;
		const bool flipped = !first && std::abs(WrapAngle(p.Heading - lastHeading)) > 1.0f;
		const Action before = doing;

		if (changed)
		{
			since = first ? p.ActionTime : 0.0f;
			beat = 0.0f;
			grounded = -1.0f;
			met = false;
			trap = p.Doing == Action::Trap ? (Local(frame.Ball.Position).y > b.HipHeight() * 1.25f ? 2 : Local(frame.Ball.Position).y > b.HipHeight() * 0.55f ? 1 : 0) : trap;

			// Nobody lies down from standing up straight: hit or tripped, they go on over, and then make the most of it.
			const bool lay = before == Action::KnockDown || before == Action::Agony || before == Action::SlideTackle || before == Action::KeeperDive;
			goesDown = p.Doing == Action::Agony && !first && !lay;

			if (p.Doing == Action::KnockDown || goesDown)
			{
				fellFront = goesDown ? before == Action::Stumble || glm::dot(p.Velocity, HeadingVector(p.Heading)) > -0.3f : p.Variant == 1;
				fallYaw = 0.0f;

				if (Length(p.Velocity) > 0.8f)
				{
					// Along the way they were sent.
					const float facing = HeadingOf(fellFront ? p.Velocity : -p.Velocity);
					fallYaw = -std::clamp(glm::degrees(WrapAngle(facing - p.Heading)), -75.0f, 75.0f);
				}
			}
			else if (p.Doing == Action::Agony && before != Action::KnockDown)
			{
				fellFront = false;
				fallYaw = 0.0f;
			}
			else if (p.Doing == Action::GetUp && before != Action::KnockDown && before != Action::Agony)
			{
				// Off a dive or a slide: from the side, over the front.
				fellFront = before == Action::KeeperDive || before == Action::KeeperSmother || (before == Action::Header && variant == HeaderDiving);
				fallYaw = 0.0f;
			}

			doing = p.Doing;
			variant = p.Variant;
		}
		else
		{
			since += dt;
		}

		actionTime = p.ActionTime;

		if (grounded >= 0.0f)
		{
			grounded += dt;
		}

		if (p.Doing == Action::Frozen && !first)
		{
			// As the ice took them. The bones stay; only the place moves.
			turnSpeed.fill(glm::vec3(0.0f));
			hipSpeed = glm::vec3(0.0f);
			holding = false;
			tumble.Reset();
			lastTurn[Pelvis] = WorldTurn(p.Heading) * free.Turn[Pelvis];
			lastHips = WorldTurn(p.Heading) * free.Hips;
			lastHeading = p.Heading;
			lastVelocity = p.Velocity;
			feet[0].Down = feet[1].Down = false;
			return;
		}

		bool landed = false;

		if (goesDown && since >= Moves().FallFront.Quick)
		{
			goesDown = false;
			landed = true;
			since = 0.0f;
			grounded = -1.0f;
			beat = 0.0f;
		}

		// --- How they move ----------------------------------------------------------------------------
		const float speed = Length(p.Velocity);

		if (first)
		{
			lastVelocity = p.Velocity;
			push = glm::vec2(0.0f);
			phase = sway = seed;
			going = false;
		}

		const glm::vec2 acceleration = dt > 0.0f ? (p.Velocity - lastVelocity) / dt : glm::vec2(0.0f);
		const float hard = Length(acceleration);
		push += ((hard > 26.0f ? acceleration * (26.0f / hard) : acceleration) - push) * Follow(8.0f, dt);
		lastVelocity = p.Velocity;
		const glm::vec2 forward = HeadingVector(p.Heading);
		const glm::vec2 right(-forward.y, forward.x);
		const glm::vec2 way = speed > 0.05f ? glm::vec2(glm::dot(p.Velocity, right), glm::dot(p.Velocity, forward)) / speed : glm::vec2(0.0f, 1.0f);
		const float own = speed / scale;
		dribble += ((frame.Owns && p.Doing == Action::Move && frame.Ball.Position.y < 0.6f ? 1.0f : 0.0f) - dribble) * Follow(8.0f, dt);

		// A touch: the foot that did it comes through now.
		touched = frame.Owns && !first && p.TouchAge < lastTouchAge - 0.02f && p.TouchAge < 0.1f ? p.TouchAge : touched + dt;
		lastTouchAge = p.TouchAge;

		if (touched < dt * 0.5f || first)
		{
			touched = first ? 10.0f : touched;
			// Which way it sent the ball says with what: back or dead with the sole, across with the inside.
			const glm::vec2 sent = Flat(frame.Ball.Velocity) - p.Velocity;
			const float across = glm::dot(sent, right) * (p.RightFoot ? -1.0f : 1.0f);
			const float on = glm::dot(sent, forward);
			touchWith = on < -1.2f && std::abs(across) < -on ? Boot::Sole : across > 0.8f ? Boot::Inside : Boot::Laces;
		}

		// Knocked off balance: it shows before anybody stumbles.
		wobble += (1.0f - SmoothStep(0.15f, 0.55f, p.Balance) - wobble) * Follow(7.0f, dt);

		// --- The pose asked for ------------------------------------------------------------------------
		bool ownLegs = false;
		const Clip* clip = Choose(frame, ownLegs);
		beat = clip != nullptr ? Beat(frame, *clip) : 0.0f;
		bearing += (way - bearing) * (first ? 1.0f : Follow(14.0f, dt));
		Figure figure = Running(frame, own, bearing);
		const float running = SmoothStep(0.5f, 1.6f, own);
		float gazing = p.Doing == Action::Frozen ? 0.0f : 1.0f;

		if (clip != nullptr)
		{
			Figure shape = Sample(*clip, beat);
			gazing = clip->Gaze;
			const bool sided = p.Doing == Action::Skill || p.Doing == Action::KeeperDive || p.Doing == Action::Stumble;
			const bool mirrored = p.Doing == Action::KeeperDive || p.Doing == Action::Stumble ? p.Lean < 0.0f : sided && std::abs(p.Lean) > 0.2f ? p.Lean < 0.0f : !p.RightFoot;
			const bool handed = p.Doing == Action::Ability || p.Doing == Action::UsePower || p.Doing == Action::KeeperThrow || p.Doing == Action::Celebrate || p.Doing == Action::Dejected || p.Doing == Action::WarmUp || p.Doing == Action::Protest || p.Doing == Action::GetUp || p.Doing == Action::KnockDown;

			if (mirrored && !handed)
			{
				shape = Mirror(shape);
			}

			// Everybody's back, whatever they do.
			shape.Spine.x += b.Hunch * 0.6f;
			shape.Head.x -= b.Hunch * 0.5f;

			if (p.Doing == Action::KnockDown || goesDown)
			{
				shape.Turn.x += fallYaw * SmoothStep(0.0f, 0.6f, beat);
			}
			else if (p.Doing == Action::Agony)
			{
				// Off the belly it is a roll: the head stays where it is.
				shape.Turn.x += fallYaw + (fellFront ? 180.0f : 0.0f);
			}
			else if (p.Doing == Action::GetUp)
			{
				shape.Turn.x += fallYaw * (1.0f - SmoothStep(0.5f, 1.7f, beat));
			}

			if (!ownLegs && running > 0.0f)
			{
				// On the run: the arms and back do it, the legs go on running.
				const Figure legs = figure;
				shape.LeftLeg = Mix(shape, legs, running).LeftLeg;
				shape.RightLeg = Mix(shape, legs, running).RightLeg;
				shape.Turn = glm::mix(shape.Turn, legs.Turn, running);
				shape.Shift = glm::mix(shape.Shift, legs.Shift, running);
				shape.Hips = glm::mix(shape.Hips, legs.Hips, running);
			}
			else if (ownLegs && !clip->Lies)
			{
				// Whatever it is, a body on the move leans the way it is pushed.
				shape.Turn.y += (figure.Turn.y) * 0.35f;
				shape.Turn.z += (figure.Turn.z) * 0.35f;
			}

			figure = shape;
			habit = -1.0f;
			quiet = 0.0f;
		}
		else if (own < 0.25f && !frame.Owns && p.Doing == Action::Move && p.Stamina > 0.35f && (frame.Show || glm::length(frame.Ball.Position - p.Position) > 9.0f))
		{
			// Nothing to do: a habit.
			quiet += dt;

			if (habit < 0.0f && quiet > (frame.Show ? 2.2f : 4.0f) + 6.0f * std::abs(std::sin(seed * 40.0f + static_cast<float>(habits) * 2.4f)))
			{
				habit = 0.0f;
				quiet = 0.0f;
				++habits;
			}
		}
		else
		{
			quiet = 0.0f;
		}

		if (habit >= 0.0f)
		{
			// Captains have Idle 1 .. 11 (Gantry's is 1 too): their own is by the club.
			const Clip& doingIt = Moves().Idles[static_cast<std::size_t>(team)];
			const float share = habit / doingIt.Loop;
			const bool still = own < 0.25f && clip == nullptr;
			const float on = SmoothStep(0.0f, 0.12f, share) * (1.0f - SmoothStep(0.86f, 1.0f, share));
			const Figure over = Sample(doingIt, std::min(share, 0.98f));
			const Figure legs = figure;
			figure = Mix(figure, over, still ? on : 0.0f);
			figure.LeftLeg = legs.LeftLeg;
			figure.RightLeg = legs.RightLeg;
			figure.Shift += legs.Shift * (still ? 0.6f * on : 0.0f);
			figure.Spine.x += b.Hunch * (still ? on : 0.0f);
			gazing *= 1.0f - 0.7f * on;
			habit = share >= 1.0f || !still ? -1.0f : habit + dt;
		}

		// Blinks: quick, and never all at once.
		const float blink = std::fmod(time + seed * 3.7f, 3.1f + 1.4f * seed);
		figure.Lids = std::max(figure.Lids, blink < 0.16f ? std::sin(blink / 0.16f * Pi) : 0.0f);

		// Knees that never quite straighten.
		pose = ToPose(*skeleton, figure);

		// --- From what it was ----------------------------------------------------------------------------
		lastHeading = p.Heading;

		if (first)
		{
			offset.fill(glm::vec3(0.0f));
			ease.fill(40.0f);
			offsetSpeed.fill(glm::vec3(0.0f));
			hipOffset = hipOffsetSpeed = glm::vec3(0.0f);
			gaze = eyes = glm::vec2(0.0f);
			drop = 0.0f;
			carry = glm::vec3(0.0f);
		}
		else if (landed)
		{
			StartBlend(0.3f);
		}
		else if (changed || flipped)
		{
			StartBlend(clip != nullptr ? clip->Blend : before == Action::KnockDown || before == Action::KeeperDive ? 0.3f : 0.2f);
		}

		ApplyBlend(dt);
		const glm::quat stood = WorldTurn(p.Heading);

		for (std::size_t j = 0; j < CoreJoints; ++j)
		{
			const glm::quat now = j == Pelvis ? stood * pose.Turn[j] : pose.Turn[j];
			turnSpeed[j] = first || dt <= 0.0f ? glm::vec3(0.0f) : Log(now * glm::inverse(lastTurn[j])) / dt;
			lastTurn[j] = now;
		}

		hipSpeed = first || dt <= 0.0f ? glm::vec3(0.0f) : (stood * pose.Hips - lastHips) / dt;
		lastHips = stood * pose.Hips;
		free = pose;
		ComputeJoints(*skeleton, pose, joints);

		// Dances and tricks turn the body on the spot: the feet go round with it.
		const glm::vec3 front = glm::vec3(joints[Pelvis] * glm::vec4(0, 0, -1, 0));
		bodyYaw = clip != nullptr && Length({ front.x, front.z }) > 0.5f ? WrapAngle(std::atan2(front.x, -front.z)) : 0.0f;

		// --- The feet --------------------------------------------------------------------------------------
		const std::array<float, 2> stands{ figure.LeftLeg.Stand, figure.RightLeg.Stand };
		std::array<glm::vec2, 2> homes{};
		const float aside = std::abs(way.x) * SmoothStep(0.4f, 1.2f, own); // One foot goes out and the other follows: they never cross.

		for (int i = 0; i < 2; ++i)
		{
			const std::size_t k = static_cast<std::size_t>(i);
			const float side = i == 1 ? 1.0f : -1.0f;
			// Standing: where the pose has it. Running: near the middle line.
			const glm::vec3 toe = Place(joints[i == 1 ? ToeR : ToeL]);
			const float wide = clip == nullptr ? ((p.Doing == Action::Jockey || p.Doing == Action::KeeperReady ? 0.3f : 0.15f + 0.12f * aside)) * b.Leg() + b.HipWide * 0.55f : side * toe.x;
			const float narrow = b.HipWide * (Mix(0.95f, 0.72f, SmoothStep(1.8f, 5.0f, own)) * manner.Wide);
			const float gait = SmoothStep(0.4f, 1.8f, own) * (1.0f - aside) * (p.Doing == Action::Jockey ? 0.25f : 1.0f);
			const float along = clip == nullptr ? b.Instep * 0.9f + (p.Doing == Action::Jockey ? side * (p.RightFoot ? -0.12f : 0.12f) * b.Leg() : side * 0.03f) : -toe.z;
			homes[k] = { side * Mix(wide, narrow, gait), Mix(along, b.Instep * 0.9f, gait) };
		}

		if (first)
		{
			for (int i = 0; i < 2; ++i)
			{
				const std::size_t k = static_cast<std::size_t>(i);
				stand[k] = stands[k];
				feet[k] = FootState{};
				feet[k].At = Flat(p.Position) + (right * homes[k].x + forward * homes[k].y) * scale;
				feet[k].Way = p.Heading + (i == 1 ? 0.12f : -0.12f);
			}
		}

		Walk(frame, clip, speed, way, homes, stands);

		// Hips low enough for both feet that stand.
		float wanted = 0.0f;
		std::array<glm::vec3, 2> ankles{};
		std::array<glm::quat, 2> soles{};

		for (int i = 0; i < 2; ++i)
		{
			const std::size_t k = static_cast<std::size_t>(i);
			const FootState& foot = feet[k];
			const glm::quat turn = AboutY(-glm::degrees(WrapAngle(foot.Way - p.Heading)));
			const glm::quat sole = turn * AboutX(-foot.Heel);
			const glm::vec3 toe = Local({ foot.At.x, p.Position.y, foot.At.y });
			const float toesUp = foot.Heel < 0.0f ? std::sin(glm::radians(-foot.Heel)) * (b.Instep + b.Heel) : 0.0f;
			ankles[k] = toe + glm::vec3(0.0f, ground + foot.Height + toesUp, 0.0f) + glm::vec3(0.0f, b.Ankle * 0.38f, 0.0f) + sole * glm::vec3(0.0f, b.Ankle * 0.62f, b.Instep); // It rolls over the ball, on flat toes.

			if (!foot.Down)
			{
				// Heels do not kick higher than the seat, however fast short legs go.
				ankles[k].y = std::min(ankles[k].y, Place(joints[i == 1 ? ThighR : ThighL]).y - 0.4f * b.Leg());
			}

			soles[k] = sole;
			feet[k].Toes += (std::clamp(foot.Down ? foot.Heel : foot.Heel * 0.2f, -5.0f, 55.0f) - foot.Toes) * (first ? 1.0f : Follow(foot.Down ? 45.0f : 18.0f, dt));
			stand[k] += (std::clamp(stands[k], 0.0f, 1.0f) - stand[k]) * Follow(stands[k] > stand[k] ? 26.0f : 34.0f, dt);

			if (p.Position.y > 0.06f * scale)
			{
				stand[k] *= std::exp(-20.0f * dt);
			}

			if (stand[k] > 0.05f)
			{
				const glm::vec3 hip = Place(joints[i == 1 ? ThighR : ThighL]);
				const glm::vec2 flat(hip.x - ankles[k].x, hip.z - ankles[k].z);
				const float long2 = b.Leg() * (0.992f - 0.0009f * b.Stoop);
				const float up = ankles[k].y + std::sqrt(std::max(long2 * long2 - glm::dot(flat, flat), 0.09f * long2 * long2));
				wanted = std::max(wanted, (hip.y - up) * stand[k]);
				feet[k].Strained = hip.y - up > drop + 0.02f * b.Leg();
			}
		}

		const float sink = (std::clamp(wanted, 0.0f, 0.3f * b.Leg()) - drop) * (first ? 1.0f : Follow(wanted > drop ? 45.0f : 14.0f, dt));
		drop += first ? sink : std::clamp(sink, -1.5f * b.Leg() * dt, 2.0f * b.Leg() * dt);
		pose.Hips.y -= drop;
		ComputeJoints(*skeleton, pose, joints);

		if (clip != nullptr && clip->With == Meets::Head)
		{
			// The head first: it is what goes to the ball.
			Gaze(frame, gazing);
			ComputeJoints(*skeleton, pose, joints);
		}

		// --- To the ball --------------------------------------------------------------------------------------
		glm::vec3 pull(0.0f);
		float reachFoot = 0.0f;
		float reachHands = 0.0f;
		glm::vec3 ballAt = Local(frame.Ball.Position);
		const float ballRadius = frame.Ball.Radius / scale;
		const bool strikes = p.RightFoot;
		const Boot with = BootOf(p);
		const bool flies = Flies(p);
		holding = false;

		if (clip != nullptr && clip->With != Meets::Nothing && clip->Loop <= 0.0f)
		{
			const bool hands = clip->With == Meets::Hands;
			const bool body = clip->With == Meets::Head || clip->With == Meets::Chest || flies || p.Doing == Action::KeeperDive || (p.Doing == Action::KeeperCatch && p.Variant == 2);

			// Up to the contact it is where the ball is; then the ball has left and the body follows through.
			if (beat <= 1.0f || !met)
			{
				target = frame.Ball.Position;
				met = beat > 1.0f - clip->Window;

				if (!frame.Owns && beat < 1.0f)
				{
					// On its way here: to where it will be.
					target += frame.Ball.Velocity * std::clamp((p.Contact * p.ActionLength) - p.ActionTime, 0.0f, 0.4f);
				}
			}

			ballAt = Local(target);
			const float to = SmoothStep(flies ? 0.35f : (body ? 0.05f : 1.0f - clip->Window), 0.94f, beat);
			const float after = 1.0f - SmoothStep(1.0f, body ? 1.65f : 1.3f, beat);
			const float w = to * (beat <= 1.0f ? 1.0f : after);
			glm::vec3 touch;
			glm::vec3 from;

			if (clip->With == Meets::Foot)
			{
				const std::size_t ankle = strikes ? FootR : FootL;
				touch = glm::vec3(joints[ankle] * glm::vec4(StrikerOf(b, strikes, with), 1.0f));
				// Behind the ball, seen from where it is to go: over the head, or forward.
				from = p.Doing == Action::BicycleKick ? glm::vec3(0.0f, -0.35f, -0.94f) : glm::vec3(0.0f, p.Doing == Action::Chip || p.Doing == Action::LongPass ? -0.5f : -0.15f, 1.0f);
				reachFoot = w;
			}
			else if (clip->With == Meets::Head)
			{
				touch = Local(Brow());
				from = glm::vec3(0.0f, -0.25f, 0.95f);
			}
			else if (clip->With == Meets::Chest)
			{
				touch = glm::vec3(joints[Chest] * glm::vec4(0.0f, b.Bust * 0.4f, -b.BodyRadius, 1.0f));
				from = glm::vec3(0.0f, 0.0f, 1.0f);
			}
			else
			{
				touch = (Local(Palm(false)) + Local(Palm(true))) * 0.5f;
				from = glm::vec3(0.0f, 0.0f, 0.35f);
				reachHands = w;
			}

			const glm::vec3 goal = ballAt + glm::normalize(from) * (hands ? ballRadius * 0.3f : ballRadius);
			const glm::vec3 lack = goal - touch;
			// Up is what a jump is for: that far they go sooner than sideways.
			const float far = glm::length(body ? lack * glm::vec3(1.0f, 0.5f, 1.0f) : lack);
			// A ball out of anybody's reach is let go by.
			const float can = 1.0f - SmoothStep(1.3f, 2.0f, far);

			if (body)
			{
				pull = glm::vec3(std::clamp(lack.x, -0.75f, 0.75f), std::clamp(lack.y, -0.8f, flies ? 0.9f : 1.6f), std::clamp(lack.z, -0.6f, 0.6f)) * (w * can);
			}
			else if (clip->With == Meets::Foot)
			{
				// What the leg cannot reach, the hips go for.
				const glm::vec3 hip = Place(joints[strikes ? ThighR : ThighL]);
				const glm::quat foot = glm::quat_cast(glm::mat3(joints[strikes ? FootR : FootL]));
				const glm::vec3 ankle = goal - foot * StrikerOf(b, strikes, with);
				const glm::vec3 line = ankle - hip;
				const float over = glm::length(line) - b.Leg() * 0.97f;

				if (over > 0.0f)
				{
					pull = Shorten(glm::normalize(line) * over * 1.02f, 0.4f * b.Leg()) * (w * can);
				}
			}

			reachFoot *= can;
			reachHands *= can;
			ballAt = goal;
		}

		// Never faster than a body goes there, or comes back from there.
		const bool jumps = flies || p.Doing == Action::Header;
		const bool close = beat > 0.8f && beat < 1.02f && glm::dot(pull, pull) > 0.0f;
		carry += first ? pull - carry : Shorten((pull - carry) * Follow(close ? 160.0f : 34.0f, dt), (close ? 18.0f : (jumps ? 11.0f : 7.5f)) * dt);

		if (glm::dot(carry, carry) > 1.0e-7f)
		{
			pose.Hips += carry;
			ComputeJoints(*skeleton, pose, joints);
		}

		// The head, now that it is where it is.
		if (clip == nullptr || clip->With != Meets::Head)
		{
			Gaze(frame, gazing);
			ComputeJoints(*skeleton, pose, joints);
		}

		for (int i = 0; i < 2; ++i)
		{
			const std::size_t k = static_cast<std::size_t>(i);
			ReachLeg(*skeleton, pose, joints, i == 1, ankles[k], soles[k], stand[k]);
			const std::size_t toe = i == 1 ? ToeR : ToeL;
			// The toes stay flat while the heel comes up.
			pose.Turn[toe] = glm::slerp(pose.Turn[toe], AboutX(feet[k].Toes), stand[k]);
			joints[toe] = joints[i == 1 ? FootR : FootL] * glm::translate(glm::mat4(1.0f), skeleton->Offset[toe]) * glm::mat4_cast(pose.Turn[toe]);
		}

		// The touch itself: out to the ball, a little way with it, and back into the step before it lands.
		if (const float kiss = SmoothStep(0.0f, 0.12f, touched + dt) * (1.0f - SmoothStep(0.1f, 0.2f, touched)) * dribble * (feet[p.RightFoot ? 1 : 0].Down ? 0.0f : 1.0f); kiss > 0.01f)
		{
			const std::size_t k = p.RightFoot ? 1 : 0;
			const std::size_t ankleAt = k == 1 ? FootR : FootL;
			const float side = k == 1 ? 1.0f : -1.0f;
			const glm::quat sole = glm::quat_cast(glm::mat3(joints[ankleAt]));
			const glm::quat turned = touchWith == Boot::Inside ? AboutY(-52.0f * side) * AboutX(6.0f) : touchWith == Boot::Sole ? AboutX(24.0f) : AboutX(-24.0f);
			const glm::quat foot = glm::slerp(sole, turned, 0.8f * kiss);
			const glm::vec3 from = touchWith == Boot::Inside ? glm::vec3(side * 0.8f, 0.0f, 0.6f) : touchWith == Boot::Sole ? glm::vec3(0.0f, 1.0f, 0.1f) : glm::vec3(0.0f, 0.1f, 1.0f);
			const glm::vec3 goal = Local(frame.Ball.Position) + glm::normalize(from) * ballRadius;
			const glm::vec3 ankle = goal - foot * StrikerOf(b, k == 1, touchWith);
			const float near = 1.0f - SmoothStep(0.3f, 0.75f, glm::length(ankle - Place(joints[ankleAt])) / b.Leg());
			ReachLeg(*skeleton, pose, joints, k == 1, ankle, foot, near * kiss);
		}

		if (reachFoot > 0.0f)
		{
			const glm::quat foot = glm::quat_cast(glm::mat3(joints[strikes ? FootR : FootL]));
			ReachLeg(*skeleton, pose, joints, strikes, ballAt - foot * StrikerOf(b, strikes, with), foot, reachFoot);
			struck = strikes;
			boot = Place(joints[strikes ? FootR : FootL]) - Place(joints[Pelvis]);
		}

		kicking = first ? reachFoot : std::max(reachFoot, kicking * std::exp(-24.0f * dt));

		if (kicking > reachFoot + 0.01f && reachFoot <= 0.0f && stand[struck ? 1 : 0] < 0.5f)
		{
			ReachLeg(*skeleton, pose, joints, struck, Place(joints[Pelvis]) + boot, glm::quat_cast(glm::mat3(joints[struck ? FootR : FootL])), kicking);
		}

		// --- In the hands -------------------------------------------------------------------------------------
		bool grips = false;
		bool oneHand = false;

		switch (p.Doing)
		{
		case Action::KeeperHold:
		case Action::ThrowInHold:
			grips = true;
			break;
		case Action::ThrowIn:
			grips = beat < 1.0f;
			break;
		case Action::KeeperThrow:
			grips = beat < 1.0f;
			oneHand = beat > 0.12f;
			break;
		case Action::KeeperPunt:
			grips = beat < 0.45f;
			break;
		case Action::KeeperDive:
		case Action::KeeperCatch:
		case Action::KeeperSmother:
			grips = beat >= 1.0f && frame.Owns;
			break;
		case Action::GetUp:
		case Action::Move:
		case Action::KeeperReady:
			grips = frame.Owns && p.Kind == Role::Keeper && frame.Ball.Position.y > p.Position.y + 0.6f;
			break;
		default:
			break;
		}

		if (grips && !oneHand)
		{
			// Where the pose holds it, as near the match's own ball as these arms go.
			const glm::vec3 palms = (Local(Palm(false)) + Local(Palm(true))) * 0.5f;
			const glm::vec3 chest = Place(joints[Chest]);
			glm::vec3 at = palms;

			if (p.Doing == Action::KeeperHold || p.Doing == Action::Move || p.Doing == Action::KeeperReady || p.Doing == Action::GetUp || p.Doing == Action::KeeperPunt)
			{
				at = glm::vec3(joints[Chest] * glm::vec4(0.0f, b.Bust * 0.05f, -(b.BodyRadius + ballRadius * 0.98f + 0.02f), 1.0f));
			}
			else if (p.Doing != Action::ThrowInHold && p.Doing != Action::ThrowIn && grasp > 0.0f)
			{
				// Caught out there, and then gathered in.
				at = glm::mix(chest + (hands[0] + hands[1]) * 0.5f, palms, SmoothStep(1.0f, 1.55f, beat));
			}

			const float arm = b.UpperArm + b.Forearm;
			at = chest + Shorten(at - chest, arm * 1.25f);
			at.y = std::max(at.y, ground + ballRadius);
			const glm::vec3 across = glm::normalize(glm::vec3(joints[Chest] * glm::vec4(1, 0, 0, 0)));
			const float close = p.Doing == Action::KeeperDive || p.Doing == Action::KeeperCatch || p.Doing == Action::KeeperSmother ? 1.0f : SmoothStep(0.0f, 0.12f, since);
			ReachArm(*skeleton, pose, joints, false, at - across * (ballRadius * 0.96f + b.HandRadius * 0.4f), close);
			ReachArm(*skeleton, pose, joints, true, at + across * (ballRadius * 0.96f + b.HandRadius * 0.4f), close);
			held = glm::vec3(world * glm::vec4(at, 1.0f));
			holding = true;
		}
		else if (grips)
		{
			const glm::vec3 grip = glm::vec3(joints[HandR] * glm::vec4(-(ballRadius + b.HandRadius * 0.3f), -b.Palm * 0.9f, 0.0f, 1.0f));
			held = glm::vec3(world * glm::vec4(grip, 1.0f));
			holding = true;
		}
		else if (reachHands > 0.0f)
		{
			const glm::vec3 across = glm::normalize(glm::vec3(joints[Chest] * glm::vec4(1, 0, 0, 0)));
			ReachArm(*skeleton, pose, joints, false, ballAt - across * ballRadius * 0.7f, reachHands);
			ReachArm(*skeleton, pose, joints, true, ballAt + across * ballRadius * 0.7f, reachHands);
		}

		// Hands and boot come away from the ball, they are not switched off it.
		const float gripped = grips && !oneHand ? 1.0f : reachHands;
		grasp = first || oneHand ? gripped : std::max(gripped, grasp * std::exp(-16.0f * dt));
		const auto keep = [&](glm::vec3& where, bool rightHand)
		{
			const glm::vec3 chest = Place(joints[Chest]);
			const std::size_t hand = rightHand ? HandR : HandL;
			const auto palm = [&] { return glm::vec3(joints[hand] * glm::vec4(0.0f, -b.Palm * 0.75f, 0.0f, 1.0f)); };

			if (grasp > gripped + 0.001f)
			{
				ReachArm(*skeleton, pose, joints, rightHand, chest + where, grasp);
			}
			else if (gripped > 0.0f)
			{
				where = palm() - chest;
			}
		};
		keep(hands[0], false);
		keep(hands[1], true);

		// --- The ground ------------------------------------------------------------------------------------------
		float lowest = 1.0e3f;
		const auto under = [&](std::size_t joint, const glm::vec3& at, float radius) { lowest = std::min(lowest, glm::vec3(joints[joint] * glm::vec4(at, 1.0f)).y - radius); };
		under(Pelvis, { 0.0f, 0.02f, 0.0f }, b.BodyRadius * 0.85f);
		under(Chest, { 0.0f, b.Bust * 0.4f, 0.0f }, b.BodyRadius);
		under(Head, { 0.0f, b.HeadUp, 0.0f }, b.HeadRadius);

		for (const std::size_t side : { std::size_t{ 0 }, std::size_t{ 1 } })
		{
			const std::size_t arm = side == 0 ? ArmL : ArmR;
			const std::size_t leg = side == 0 ? ThighL : ThighR;
			under(arm, glm::vec3(0.0f), b.HandRadius * 1.5f);
			under(arm + 1, glm::vec3(0.0f), b.HandRadius);
			under(leg + 1, glm::vec3(0.0f), b.HandRadius * 1.2f);

			if (clip != nullptr && clip->Lies)
			{
				under(leg + 2, { 0.0f, -b.Ankle * 0.7f, b.Heel * 0.6f }, b.Ankle * 0.3f);
				under(leg + 3, glm::vec3(0.0f), b.Ankle * 0.38f);
			}
		}

		float raise = std::max(ground - lowest, 0.0f);

		if (clip != nullptr && clip->Lies && p.Position.y < 0.1f * scale)
		{
			// And down onto it, once the clip is done with the air.
			const float rests = clip->Loop > 0.0f ? SmoothStep(-0.3f, -0.5f, figure.Shift.y) : p.Doing == Action::GetUp ? 1.0f - SmoothStep(0.5f, 1.1f, beat) : p.Doing == Action::KeeperDive || flies || p.Doing == Action::Header ? SmoothStep(1.15f, 1.55f, beat) : p.Doing == Action::SlideTackle ? SmoothStep(0.3f, 1.0f, beat) : SmoothStep(0.8f, 1.05f, beat);
			raise = Mix(raise, ground - lowest, rests);
		}

		if (std::abs(raise - bodyTilt) > 1.0e-5f || std::abs(raise) > 1.0e-5f)
		{
			bodyTilt += (raise - bodyTilt) * (first ? 1.0f : Follow(raise > bodyTilt ? 60.0f : 20.0f, dt));
			pose.Hips.y += bodyTilt;
			ComputeJoints(*skeleton, pose, joints);

			// The feet that stand were right where they were.
			for (int i = 0; i < 2; ++i)
			{
				ReachLeg(*skeleton, pose, joints, i == 1, ankles[static_cast<std::size_t>(i)], soles[static_cast<std::size_t>(i)], stand[static_cast<std::size_t>(i)]);
			}

			if (reachFoot > 0.0f)
			{
				const glm::quat foot = glm::quat_cast(glm::mat3(joints[strikes ? FootR : FootL]));
				ReachLeg(*skeleton, pose, joints, strikes, ballAt - foot * StrikerOf(b, strikes, with), foot, reachFoot);
			}

			if (holding)
			{
				held.y += bodyTilt * scale;
			}
		}

		// No foot in the turf.
		for (int i = 0; i < 2; ++i)
		{
			const std::size_t foot = i == 1 ? FootR : FootL;
			const float toe = Place(joints[i == 1 ? ToeR : ToeL]).y - b.Ankle * 0.38f;
			const float heel = glm::vec3(joints[foot] * glm::vec4(0.0f, -b.Ankle, b.Heel * 0.6f, 1.0f)).y;
			const float into = ground - std::min(toe, heel);

			if (into > 0.001f)
			{
				ReachLeg(*skeleton, pose, joints, i == 1, Place(joints[foot]) + glm::vec3(0.0f, into, 0.0f), glm::quat_cast(glm::mat3(joints[foot])), 1.0f);
			}
		}

		// The clips that swing a leg high mean it.
		const bool swings = clip != nullptr && clip->With == Meets::Foot;
		const std::array<float, 2> wide{ std::max(!struck ? kicking * 2.0f : 0.0f, swings ? 1.0f : 0.0f), std::max(struck ? kicking * 2.0f : 0.0f, swings ? 1.0f : 0.0f) };

		for (std::size_t k = 0; k < 2; ++k)
		{
			loose[k] = first ? wide[k] : std::max(wide[k], loose[k] * std::exp(-7.0f * dt));
		}

		KeepLegs(*skeleton, pose, joints, loose);

		// --- What was done to it --------------------------------------------------------------------------------------
		if (first)
		{
			tumble.Reset();
		}

		Tumble::Push shove;
		shove.Falls = p.Doing == Action::KnockDown || goesDown;

		if (!first && p.BlowAge < lastBlowAge - 0.001f && p.BlowAge < 0.12f)
		{
			constexpr std::array<Joint, 9> Hurt{ Head, Chest, Pelvis, ForearmL, ForearmR, ShinL, ShinR, FootL, FootR };
			shove.Blow = p.Blow;
			shove.Where = At(Hurt[std::min<std::size_t>(p.BlowPart, Hurt.size() - 1)]);
		}

		if (const glm::vec3 put = p.Position - lastPlace - Ground(p.Velocity * dt); glm::length(put) > 0.25f * scale + 0.1f)
		{
			shove.Shifted = put;
		}

		lastPlace = p.Position;
		lastBlowAge = p.BlowAge;
		tumble.Update(*skeleton, pose, joints, world, scale, dt, 0.0f, shove);

		if (tumble.Weight() > 0.01f)
		{
			// What lies on the ground lies on it, not in it.
			for (const bool side : { false, true })
			{
				const std::size_t foot = side ? FootR : FootL;
				const glm::vec3 ankle = Place(joints[foot]);

				if (const float into = b.Ankle * 0.5f - std::min(ankle.y, Place(joints[side ? ToeR : ToeL]).y + b.Ankle * 0.1f); into > 0.0f)
				{
					ReachLeg(*skeleton, pose, joints, side, ankle + glm::vec3(0.0f, into, 0.0f), glm::quat_cast(glm::mat3(joints[foot])), 1.0f);
				}

				const glm::vec3 palm = glm::vec3(joints[side ? HandR : HandL] * glm::vec4(0.0f, -b.Palm * 0.75f, 0.0f, 1.0f));

				if (const float into = b.HandRadius * 0.8f - palm.y; into > 0.0f)
				{
					ReachArm(*skeleton, pose, joints, side, palm + glm::vec3(0.0f, into, 0.0f), 1.0f);
				}
			}

			KeepLegs(*skeleton, pose, joints, loose);
			// A leg too stiff for that takes the hips up with it.
			const float under = b.Ankle * 0.5f - std::min(Place(joints[FootL]).y, Place(joints[FootR]).y);

			if (under > 0.0f)
			{
				pose.Hips.y += under;
				ComputeJoints(*skeleton, pose, joints);
			}
		}

		const float excite = Saturate(own / 7.0f) + (p.Doing == Action::Celebrate ? 0.7f : 0.0f);

		if (first)
		{
			swinging.Reset();
		}

		swinging.Update(*skeleton, joints, world, scale, dt, time, pose.Wings, excite);
		ready = true;
	}

} // namespace SuperStrikers::Art
