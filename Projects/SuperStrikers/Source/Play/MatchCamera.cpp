#include "Play/MatchCamera.h"

#include <cmath>

namespace SuperStrikers
{

	namespace
	{

		// Moves `value` to `goal` in about `time` seconds without ever jerking, at any frame rate.
		void SmoothDamp(glm::vec2& value, glm::vec2& speed, const glm::vec2& goal, float time, float dt)
		{
			const float omega = 2.0f / std::max(time, 1.0e-3f);
			const float x = omega * dt;
			const float decay = 1.0f / (1.0f + x + 0.48f * x * x + 0.235f * x * x * x);
			const glm::vec2 change = value - goal;
			const glm::vec2 temp = (speed + omega * change) * dt;
			speed = (speed - omega * temp) * decay;
			value = goal + (change + temp) * decay;
		}

		float Toward(float rate, float dt) { return 1.0f - std::exp(-rate * dt); }

		float Ease(float t)
		{
			t = Saturate(t);
			return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
		}

		// Smooth noise in -1..1, a different one for each row.
		float Drift(float t, float row)
		{
			return 0.6f * std::sin(t * 1.0f + row * 4.1f) + 0.4f * std::sin(t * 2.37f + row * 7.7f);
		}

		glm::vec3 HeadOf(const Heads& heads, const MatchSnapshot& view, int player)
		{
			const glm::vec3 feet = view.Players[static_cast<std::size_t>(player)].Position;
			const glm::vec3 head = heads[static_cast<std::size_t>(player)];
			// Nobody drew them yet.
			return glm::distance(head, feet) < 4.0f && head.y > feet.y + 0.2f ? head : feet + glm::vec3(0.0f, 1.5f, 0.0f);
		}

	} // namespace

	View Mix(const View& a, const View& b, float t) { return { glm::mix(a.Eye, b.Eye, t), glm::mix(a.Target, b.Target, t), Mix(a.Fov, b.Fov, t) }; }

	// --- Live. ----------------------------------------------------------------------------------

	void MatchCamera::Start(const Pitch& pitch, std::function<glm::vec3(const glm::vec3&)> keep, std::uint32_t seed)
	{
		*this = {};
		field = pitch;
		clamp = std::move(keep);
		dice = seed * 2654435761u + 17u;
	}

	float MatchCamera::Next()
	{
		dice = dice * 1664525u + 1013904223u;
		return static_cast<float>(dice >> 8u) * (1.0f / 16777216.0f);
	}

	glm::vec3 MatchCamera::Clear(const glm::vec3& eye) const
	{
		glm::vec3 at = clamp ? clamp(eye) : eye;
		at.y = std::max(at.y, 0.35f);
		return at;
	}

	bool MatchCamera::TakeCut() { return std::exchange(cut, false); }

	void MatchCamera::To(Shot next, float blend)
	{
		cutBack = false;
		shot = next;
		shotTime = 0.0f;
		part = 0;

		if (blend > 0.0f)
		{
			from = shown;
			blendTime = 0.0f;
			blendLength = blend;
		}
		else
		{
			blendLength = 0.0f;
			cut = true;
		}
	}

	glm::vec2 MatchCamera::ToPitch(const glm::vec2& stick) const
	{
		if (shot != Shot::Behind)
		{
			return stick; // The broadcast camera: what is right on the picture is along the pitch.
		}

		const float way = now.Target.x >= now.Eye.x ? 1.0f : -1.0f;
		return { -stick.y * way, stick.x * way };
	}

	void MatchCamera::OnEvent(const MatchEvent& event, const MatchSnapshot& view)
	{
		const auto close = [&](int player, float seconds)
		{
			// Only while nothing can be missed.
			if (player >= 0 && view.Now == Phase::Stoppage && (shot == Shot::Broadcast || (shot == Shot::Close && who != player)))
			{
				who = player;
				closeLeft = seconds;
				side = view.Players[static_cast<std::size_t>(player)].Position.x > 0.0f ? -1.0f : 1.0f;
				To(Shot::Close, 0.85f); // Goes to them rather than being there.
			}
		};

		switch (event.Kind)
		{
		case MatchEventKind::BigHit:
			Shake(0.22f + 0.3f * event.Value);
			break;
		case MatchEventKind::WallSlam:
			Shake(0.3f);
			break;
		case MatchEventKind::PostHit:
			Shake(0.2f);
			break;
		case MatchEventKind::Shot:
			Shake(0.12f * event.Value);
			break;
		case MatchEventKind::Explosion:
			Shake(0.55f);
			break;
		case MatchEventKind::SuperStrike:
			Shake(0.6f);
			break;
		case MatchEventKind::Ability:
			Shake(0.2f);
			break;
		case MatchEventKind::NetHit:
			Shake(std::min(0.45f, event.Value * 0.012f));
			break;
		case MatchEventKind::Save:
			Shake(0.15f + 0.15f * event.Value);
			push = std::max(push, 0.5f);
			break;
		case MatchEventKind::NearMiss:
			push = std::max(push, 0.5f);

			if (view.Now == Phase::Stoppage)
			{
				// Their face, as television has it.
				close(event.Player, 9.0f);
			}

			break;
		case MatchEventKind::SetPiece:
			if (event.Value < 0.5f)
			{
				break;
			}

			// People were put in their places: the picture is another one from here on.
			fresh = true;

			if ((event.Variant == static_cast<int>(Restart::Corner) || event.Variant == static_cast<int>(Restart::GoalKick) || event.Variant == static_cast<int>(Restart::ThrowIn)) && event.Player >= 0)
			{
				who = event.Player;
				closeLeft = 1.0f;
				side = Next() < 0.5f ? -1.0f : 1.0f;
				To(Shot::Close, 0.0f);
				cutBack = true;
			}
			else
			{
				To(Shot::Broadcast, 0.0f);
			}

			break;
		case MatchEventKind::Goal:
		case MatchEventKind::OwnGoal:
			who = event.Player;
			push = 1.0f;
			break;
		case MatchEventKind::Card:
			close(event.Player, 2.6f);
			break;
		case MatchEventKind::Foul:
			push = std::max(push, 0.8f);

			if (event.Value > 0.75f)
			{
				close(event.Other, 1.5f);
			}

			break;
		default:
			break;
		}
	}

	View MatchCamera::Broadcast(const MatchSnapshot& view, const Tuning& tuning, float dt)
	{
		const float zoom = std::max(0.2f, tuning.Of(Slider::CameraZoom));
		const float height = tuning.Of(Slider::CameraHeight);
		const float swing = tuning.Of(Slider::CameraSwing);
		const glm::vec2 ball = Flat(view.Ball.Position);
		glm::vec2 lead = Flat(view.Ball.Velocity) * 0.4f;
		lead *= std::min(1.0f, 5.5f / std::max(Length(lead), 1.0e-3f));
		glm::vec2 wanted = ball + lead;

		// Whoever the person plays belongs in the picture, and so does the way they attack.
		for (std::size_t i = 0; i < view.Players.size(); ++i)
		{
			const PlayerView& player = view.Players[i];

			if (player.Controlled && player.Active)
			{
				glm::vec2 to = Flat(player.Position) - wanted;
				to *= std::min(1.0f, 11.0f / std::max(Length(to), 1.0e-3f));
				wanted += to * 0.3f;
				wanted.x += Pitch::Side(TeamOf(static_cast<int>(i))) * (view.Ball.Owner == static_cast<int>(i) ? 1.6f : 0.0f);
			}
		}

		if (view.Now == Phase::Goal)
		{
			wanted = ball;
		}

		const float far = std::max(0.0f, field.HalfWidth - 13.0f);
		float distance = (20.5f + 0.42f * far) / zoom;
		near += (SmoothStep(0.4f, 0.85f, std::abs(focus.x) / field.HalfLength) - near) * Toward(1.8f, dt);
		push = std::max(0.0f, push - dt * (view.Now == Phase::Goal ? 0.0f : 0.9f));
		distance *= 1.0f - 0.13f * near - 0.16f * Ease(push);
		const float room = std::max(1.0f, field.HalfLength - distance * 0.24f);
		wanted.x = std::clamp(wanted.x, -room, room);
		// Across the pitch it hardly has to move, and must not sway with every pass.
		wanted.y = std::clamp(wanted.y * 0.62f, -field.HalfWidth * 0.55f, field.HalfWidth * 0.45f);

		if (fresh)
		{
			focus = wanted;
			focusSpeed = { 0.0f, 0.0f };
			near = SmoothStep(0.4f, 0.85f, std::abs(focus.x) / field.HalfLength);
		}
		else
		{
			SmoothDamp(focus, focusSpeed, wanted, 0.42f, dt);
		}

		const float pitch = glm::radians(std::clamp(30.0f * height + 0.12f * far, 9.0f, 74.0f));
		View out;
		out.Target = { focus.x, 0.7f + std::min(view.Ball.Position.y * 0.22f, 1.6f), focus.y };
		// It stays nearer the halfway line than what it looks at, and so turns towards the goals.
		out.Eye = out.Target + glm::vec3(-focus.x * 0.2f * swing, std::sin(pitch) * distance, std::cos(pitch) * distance);
		out.Fov = 34.0f;
		out.Eye = Clear(out.Eye);
		return out;
	}

	View MatchCamera::CloseUp(const MatchSnapshot& view, const Heads& heads, int player, float dt)
	{
		const PlayerView& body = view.Players[static_cast<std::size_t>(player)];
		const glm::vec3 head = HeadOf(heads, view, player);
		const float tall = std::max(0.9f, head.y - body.Position.y);
		const glm::vec3 chest = body.Position + glm::vec3(0.0f, tall * 0.74f, 0.0f);

		if (fresh || shotTime <= dt)
		{
			follow = chest;
			// From the near side, not quite square; from the front should that show their back.
			closeTurn = Pi * 0.5f + side * 0.55f;
			closeTurn = std::cos(closeTurn - body.Heading) > 0.35f ? closeTurn : body.Heading + side * 0.6f;

			// Nobody else may walk through the picture: the nearest free line to them is taken.
			const float reach = tall * 2.3f + 0.6f;
			const auto crowded = [&](float turn)
			{
				const glm::vec2 way{ std::cos(turn), std::sin(turn) };
				float worst = 0.0f;

				for (std::size_t i = 0; i < view.Players.size(); ++i)
				{
					const PlayerView& other = view.Players[i];

					if (!other.Active || static_cast<int>(i) == player)
					{
						continue;
					}

					for (const float later : { 0.0f, 0.6f })
					{
						const glm::vec2 off = glm::vec2(other.Position.x - body.Position.x, other.Position.z - body.Position.z) + (other.Velocity - body.Velocity) * later;
						const float along = glm::dot(off, way);

						if (along > 0.25f && along < reach + 0.8f)
						{
							worst = std::max(worst, 1.3f - std::abs(off.x * way.y - off.y * way.x));
						}
					}
				}

				return worst;
			};
			float best = crowded(closeTurn);
			const float first = closeTurn;

			for (const float step : { 0.35f, -0.35f, 0.7f, -0.7f, 1.05f, -1.05f })
			{
				if (const float here = crowded(first + step); here < best - 0.05f)
				{
					best = here;
					closeTurn = first + step;
				}
			}
		}

		follow += (chest - follow) * Toward(6.0f, dt);
		const float turn = closeTurn + side * 0.05f * shotTime;
		View out;
		out.Eye = Clear(follow + glm::vec3(std::cos(turn), 0.06f, std::sin(turn)) * (tall * 2.3f + 0.6f));
		out.Target = follow;
		out.Fov = 34.0f - 1.2f * std::min(shotTime, 3.0f);
		return out;
	}

	void MatchCamera::Update(const MatchSnapshot& view, const Heads& heads, const Tuning& tuning, float realDt, int person)
	{
		clock += realDt;
		shotTime += realDt;
		const auto valid = [&](int player) { return player >= 0 && view.Players[static_cast<std::size_t>(player)].Active; };
		const bool behind = (view.Dead == Restart::Penalty || (view.Dead == Restart::FreeKick && view.DeadTeam >= 0 && std::abs(view.Ball.Position.x - field.AttackX(view.DeadTeam)) < 13.0f && person == view.DeadTeam))
			&& view.Now == Phase::SetPiece;
		// Which shot it should be.
		const Shot was = shot;

		switch (view.Now)
		{
		case Phase::WalkOn:
			if (shot != Shot::WalkOn)
			{
				To(Shot::WalkOn, 0.0f);
			}

			break;
		case Phase::SuperMoment:
			if (shot != Shot::Super)
			{
				side = Next() < 0.5f ? -1.0f : 1.0f;
				who = view.Super.Player;
				To(Shot::Super, 0.42f);
			}

			break;
		case Phase::Goal:
			if (shot != Shot::Scorer && shot != Shot::Broadcast && shot != Shot::Behind && shot != Shot::Flight)
			{
				To(Shot::Broadcast, 0.4f);
			}
			else if (shot != Shot::Scorer && view.PhaseTime > 1.25f && valid(who))
			{
				side = view.Players[static_cast<std::size_t>(who)].Position.z > 0.0f ? -1.0f : 1.0f;
				To(Shot::Scorer, 0.75f);
			}

			break;
		case Phase::HalfTime:
		case Phase::SuddenDeathBreak:
		case Phase::FullTime:
			if (shot != Shot::Crane && view.PhaseTime > 0.9f)
			{
				To(Shot::Crane, 0.0f);
			}

			break;
		case Phase::KickOff:
			if (shot != Shot::Broadcast)
			{
				To(Shot::Broadcast, 0.0f);
				fresh = true;
			}

			break;
		case Phase::SetPiece:
		case Phase::Stoppage:
		case Phase::Play:
			if (shot == Shot::Super)
			{
				const glm::vec3 way = view.Ball.Velocity;
				flightWay = glm::length(way) > 1.0f ? glm::normalize(way) : glm::vec3(Pitch::Side(view.Ball.SuperTeam), 0.0f, 0.0f);
				To(view.Ball.Super ? Shot::Flight : Shot::Broadcast, 0.22f);
			}
			else if (shot == Shot::Flight)
			{
				if (!view.Ball.Super || shotTime > 4.0f)
				{
					closeLeft += realDt;

					if (closeLeft > 0.45f)
					{
						To(Shot::Broadcast, 0.55f);
					}
				}
				else
				{
					closeLeft = 0.0f;
				}
			}
			else if (shot == Shot::Close)
			{
				closeLeft -= realDt;

				if (view.Now == Phase::Play || closeLeft <= 0.0f || !valid(who))
				{
					To(Shot::Broadcast, cutBack ? 0.0f : 0.8f);
					fresh = true;
				}
			}
			else if (behind)
			{
				if (shot != Shot::Behind && view.PhaseTime > (view.Dead == Restart::Penalty ? 1.0f : 0.6f))
				{
					who = view.DeadTeam;
					To(Shot::Behind, 1.0f);
				}
			}
			else if (shot == Shot::Behind)
			{
				// Stays for the strike and what comes of it.
				closeLeft = view.Now == Phase::Play ? closeLeft + realDt : 0.0f;

				if (closeLeft > 1.3f || view.Now == Phase::SetPiece)
				{
					To(Shot::Broadcast, 0.6f);
				}
			}
			else if (shot != Shot::Broadcast)
			{
				To(Shot::Broadcast, 0.0f);
				fresh = true;
			}

			break;
		}

		if (shot != was && shot == Shot::Behind)
		{
			closeLeft = 0.0f;
		}

		View next = now;

		switch (shot)
		{
		case Shot::Broadcast:
			next = Broadcast(view, tuning, realDt);
			break;
		case Shot::WalkOn:
		{
			// Over the ground, one of each side getting warm, the two captains, and out to all of them.
			const float t0 = view.PhaseTime;
			const int which = t0 < WalkOnGround ? 0 : t0 < WalkOnCaptains ? 1 + static_cast<int>((t0 - WalkOnGround) / WalkOnWarm) : t0 < WalkOnPlaces ? 3 + static_cast<int>((t0 - WalkOnCaptains) / WalkOnCaptain) : 5;

			if (which != part)
			{
				part = which;
				cut = true;
				shotTime = 0.0f;
				fresh = true;
			}

			if (which == 0)
			{
				const float t = view.PhaseTime / WalkOnGround;
				const float turn = Pi * 0.5f + 0.75f - 0.55f * t;
				const float reach = field.HalfLength * 1.02f + 4.0f;
				next.Eye = Clear({ std::cos(turn) * reach, Mix(13.0f, 8.0f, Ease(t)), std::sin(turn) * reach });
				next.Target = { std::cos(turn + Pi) * field.HalfLength * 0.3f, Mix(5.0f, 1.0f, Ease(t)), -field.HalfWidth * 0.4f };
				next.Fov = 48.0f;
			}
			else if (which >= 5)
			{
				// Down behind the centre circle as they take their places.
				const float t = Saturate((view.PhaseTime - WalkOnPlaces) / (WalkOnSeconds - WalkOnPlaces));
				next = Broadcast(view, tuning, realDt);
				next.Eye = Clear(next.Eye + glm::vec3(0.0f, -2.6f, -3.4f) * (1.0f - Ease(t)));
			}
			else if (which <= 2)
			{
				// Whoever of them stretches best to see: low, along the grass.
				side = which == 1 ? -1.0f : 1.0f;

				for (int slot = 2; slot < MaxPerTeam; ++slot)
				{
					if (const int one = PlayerIndex(which - 1, slot); valid(one) && (view.Players[static_cast<std::size_t>(one)].Doing == Action::WarmUp || slot == 2))
					{
						next = CloseUp(view, heads, one, realDt);
						const glm::vec3 back = next.Eye - next.Target;
						next.Eye = Clear(next.Target + back * 1.45f);
						next.Eye.y = std::max(0.4f, next.Target.y - 0.55f);
						next.Target.y -= 0.25f;

						if (view.Players[static_cast<std::size_t>(one)].Doing == Action::WarmUp)
						{
							break;
						}
					}
				}
			}
			else
			{
				side = which == 3 ? 1.0f : -1.0f;
				const int captain = PlayerIndex(which - 3, 1);

				if (valid(captain))
				{
					next = CloseUp(view, heads, captain, realDt);
					next.Eye.y = std::max(0.45f, next.Eye.y - 0.7f); // From below: they are giants.
				}
			}

			break;
		}
		case Shot::Close:
			next = CloseUp(view, heads, who, realDt);
			break;
		case Shot::Behind:
		{
			const float way = Pitch::Side(who);
			const glm::vec3 goal(field.AttackX(who), 0.9f, 0.0f);

			if (shotTime <= realDt || view.Now == Phase::SetPiece)
			{
				follow = view.Ball.Position; // Where it lay.
			}

			const glm::vec3 to = glm::normalize(glm::vec3(goal.x - follow.x, 0.0f, goal.z - follow.z) + glm::vec3(way * 1.0e-3f, 0.0f, 0.0f));
			// From beside and above the taker: a captain is wide enough to hide a keeper.
			next.Eye = Clear(glm::vec3(follow.x, 0.0f, follow.z) - to * 5.4f + glm::vec3(0.0f, 3.0f - 0.1f * std::min(shotTime, 3.0f), 0.0f) + glm::vec3(-to.z, 0.0f, to.x) * 2.5f);
			next.Target = glm::mix(glm::vec3(follow.x, 0.6f, follow.z), goal, 0.72f);
			next.Fov = 42.0f;
			break;
		}
		case Shot::Super:
		{
			if (who < 0)
			{
				break;
			}

			const PlayerView& body = view.Players[static_cast<std::size_t>(who)];
			const float way = Pitch::Side(TeamOf(who));
			const glm::vec3 middle = body.Position + glm::vec3(0.0f, 1.15f, 0.0f);

			if (view.Super.On && view.Super.Stage >= 2)
			{
				if (part != 2)
				{
					// Round to the side of the boot: the whole swing, and the way it goes.
					part = 2;
					from = shown;
					blendTime = 0.0f;
					blendLength = 0.34f;
				}

				next.Eye = Clear(middle + glm::vec3(way * 1.5f, -0.35f, side * 4.3f));
				next.Target = middle + glm::vec3(way * 0.7f, 0.15f, 0.0f);
				next.Fov = 48.0f;
			}
			else if (view.Super.Stage == 0 || !view.Super.On)
			{
				// Round the front, from below.
				const float turn = (way > 0.0f ? 0.0f : Pi) + way * (0.95f - 0.22f * shotTime);
				next.Eye = Clear(middle + glm::vec3(std::cos(turn), -0.2f, std::sin(turn)) * 4.3f);
				next.Target = middle + glm::vec3(0.0f, 0.1f, 0.0f);
				next.Fov = 44.0f - 2.0f * std::min(shotTime, 3.0f);
				part = 0;
			}
			else
			{
				if (part == 0)
				{
					// And round behind for the aim, in one swing.
					part = 1;
					from = shown;
					blendTime = 0.0f;
					blendLength = 0.38f;
				}

				const glm::vec3 goal(field.AttackX(TeamOf(who)), 1.0f, 0.0f);
				const glm::vec3 to = glm::normalize(glm::vec3(goal.x - middle.x, 0.0f, goal.z - middle.z));
				next.Eye = Clear(middle - to * 4.0f + glm::vec3(-to.z, 0.0f, to.x) * 1.5f + glm::vec3(0.0f, 0.75f, 0.0f));
				next.Target = glm::mix(middle, goal, 0.6f);
				next.Fov = 46.0f;
			}

			break;
		}
		case Shot::Flight:
		{
			const glm::vec3 ball = view.Ball.Position;
			next.Eye = Clear(ball - flightWay * (3.4f + 1.8f * Ease(shotTime / 0.5f)) + glm::vec3(0.0f, 0.95f, 0.0f));
			next.Target = ball + flightWay * 5.0f;
			next.Fov = 58.0f;

			if (view.Now == Phase::Goal || !view.Ball.Super)
			{
				next = now; // Hangs back and watches it hit.
				next.Target = glm::mix(now.Target, ball, Toward(5.0f, realDt));
			}

			break;
		}
		case Shot::Scorer:
		{
			const PlayerView& body = view.Players[static_cast<std::size_t>(who)];
			const glm::vec3 head = HeadOf(heads, view, who);
			const float tall = std::max(0.9f, head.y - body.Position.y);
			const glm::vec3 chest = body.Position + glm::vec3(0.0f, tall * 0.66f, 0.0f);
			follow = shotTime <= realDt ? chest : follow + (chest - follow) * Toward(5.0f, realDt);
			// In front of the run, on the near side so that the pitch and the crowd are behind.
			const float turn = Pi * 0.5f + side * (0.75f - 0.12f * shotTime);
			next.Eye = Clear(follow + glm::vec3(std::cos(turn), 0.04f, std::sin(turn)) * (tall * 2.7f + 1.0f));
			next.Eye.y = std::max(0.4f, next.Eye.y - 0.25f * tall);
			next.Target = follow + glm::vec3(0.0f, 0.1f, 0.0f);
			next.Fov = 38.0f;
			break;
		}
		case Shot::Crane:
		{
			// Turns: the ground, then faces.
			constexpr float Each = 4.2f;
			const int which = static_cast<int>(shotTime / Each);

			if (which != part)
			{
				part = which;
				cut = true;
				fresh = true;
				const int team = view.Now == Phase::FullTime && view.Teams[0].Score != view.Teams[1].Score ? (view.Teams[0].Score > view.Teams[1].Score ? 0 : 1) : static_cast<int>(Next() * 2.0f);
				who = PlayerIndex(std::min(team, 1), which % 4 == 1 ? 1 : 1 + static_cast<int>(Next() * static_cast<float>(view.PlayersPerTeam - 1)));
				side = Next() < 0.5f ? -1.0f : 1.0f;
				follow = glm::vec3(0.0f);
			}

			if (which % 2 == 1 && valid(who))
			{
				const float inside = shotTime - static_cast<float>(which) * Each;
				const float keep = shotTime;
				shotTime = inside;
				next = CloseUp(view, heads, who, realDt);
				shotTime = keep;
				// The board has the middle of the picture: they stand beside it.
				const glm::vec3 ahead = glm::normalize(next.Target - next.Eye);
				const glm::vec3 right = glm::normalize(glm::cross(ahead, glm::vec3(0.0f, 1.0f, 0.0f)));
				const float reach = glm::distance(next.Target, next.Eye);
				next.Eye -= ahead * reach * 0.35f;
				next.Target += right * reach * 0.55f * side;
				next.Eye += right * reach * 0.12f * side;
				next.Eye = Clear(next.Eye);
			}
			else
			{
				const float turn = Pi * 0.5f - 0.5f + 0.055f * shotTime * (which % 4 == 0 ? 1.0f : -1.0f);
				const float reach = field.HalfLength * 0.95f + 5.0f;
				next.Eye = Clear({ std::cos(turn) * reach, 7.5f + 0.4f * shotTime, std::sin(turn) * reach });
				next.Target = { 0.0f, 1.5f, -field.HalfWidth * 0.25f };
				next.Fov = 46.0f;
			}

			break;
		}
		}

		fresh = false;
		now = next;
		shown = now;

		if (blendTime < blendLength)
		{
			blendTime += realDt;
			shown = Mix(from, now, Ease(blendTime / blendLength));
			shown.Eye = Clear(shown.Eye);
		}

		// The held breath of the hand on the camera, and what shakes it.
		trauma = std::max(0.0f, trauma - realDt * 1.5f);
		const float hard = trauma * trauma * steady;
		const float reach = glm::distance(shown.Eye, shown.Target);
		const bool hand = shot == Shot::Close || shot == Shot::Scorer;
		const glm::vec3 jolt(Drift(clock * 31.0f, 1.0f), Drift(clock * 37.0f, 2.0f), Drift(clock * 29.0f, 3.0f));
		const glm::vec3 sway(Drift(clock * 1.3f, 4.0f), Drift(clock * 1.7f, 5.0f), 0.0f);
		shown.Target += (jolt * hard * 0.022f + sway * (hand ? 0.006f : 0.0f)) * reach;
		shown.Eye += jolt * hard * 0.05f;
		shown.Eye.y += rock * steady * 0.035f;
		shown.Target.y += rock * steady * 0.0055f * reach;
	}

	// --- Replays. --------------------------------------------------------------------------------

	void ReplayDirector::Begin(const MatchReel& reel, const Highlight& highlight, const Pitch& pitch, std::function<glm::vec3(const glm::vec3&)> keep, std::uint32_t seed)
	{
		Stop();
		what = highlight;
		field = pitch;
		clamp = std::move(keep);

		if (reel.Empty())
		{
			return;
		}

		const double first = reel.First();
		const double last = reel.Last();

		if (what.Fouled >= 0)
		{
			const double when = std::clamp(static_cast<double>(what.Kick), first, last);
			Angle one;
			one.From = Kind::Foul;
			one.Start = std::max(first, when - 70.0);
			one.End = std::min(last, when + 62.0);
			one.Dwell = when;
			one.Slowest = 0.3f;
			angles.push_back(one);

			if (what.Hard)
			{
				one.From = Kind::FoulBack;
				one.Start = std::max(first, when - 34.0);
				one.End = std::min(last, when + 44.0);
				one.Slowest = 0.14f;
				angles.push_back(one);
			}

			tick = angles.front().Start;
			cut = true;
			begun = false;
			return;
		}

		const double goal = std::clamp(static_cast<double>(what.Goal), first, last);
		double kick = std::clamp(static_cast<double>(what.Kick), first, goal);

		if (goal - kick > 180.0)
		{
			kick = goal - 60.0; // Nobody really struck it.
		}

		// The build-up as it was; then the strike again, slowly, and all the way into the net.
		Angle one;
		one.From = seed % 3 == 0 ? Kind::Far : Kind::Touchline;
		one.Start = std::max(first, kick - 126.0);
		one.End = std::min(last, goal + 26.0);
		angles.push_back(one);
		Angle two;
		const bool distant = glm::distance(Flat(what.From), glm::vec2(field.AttackX(what.Team), 0.0f)) > 11.0f;
		constexpr std::array<Kind, 4> close = { Kind::Goal, Kind::Post, Kind::Striker, Kind::High };
		two.From = what.Super ? Kind::Goal : close[(seed / 3) % (distant ? 4 : 3)];
		two.Start = std::max(first, kick - 44.0);
		two.End = std::min(last, goal + 50.0);
		two.Dwell = kick;
		two.Slowest = 0.22f;
		angles.push_back(two);
		tick = angles.front().Start;
		cut = true;
		begun = false;
	}

	void ReplayDirector::BeginLast(const MatchReel& reel, const Pitch& pitch, std::function<glm::vec3(const glm::vec3&)> keep, float seconds)
	{
		Stop();
		field = pitch;
		clamp = std::move(keep);

		if (reel.Empty())
		{
			return;
		}

		what = {};
		what.Team = reel.At(reel.Last()).Ball.Position.x >= 0.0f ? 0 : 1;
		Angle one;
		one.From = Kind::Touchline;
		one.End = reel.Last();
		one.Start = std::max(static_cast<double>(reel.First()), one.End - static_cast<double>(seconds) * 60.0);
		one.Dwell = 0.0;
		one.Slowest = 1.0f;
		angles.push_back(one);
		tick = one.Start;
		cut = true;
		begun = false;
	}

	bool ReplayDirector::TakeCut() { return std::exchange(cut, false); }

	float ReplayDirector::Left() const
	{
		if (!Playing())
		{
			return 0.0f;
		}

		double ticks = std::max(0.0, angles[static_cast<std::size_t>(angle)].End - tick);

		for (std::size_t i = static_cast<std::size_t>(angle) + 1; i < angles.size(); ++i)
		{
			ticks += angles[i].End - angles[i].Start;
		}

		return static_cast<float>(ticks / 60.0);
	}

	View ReplayDirector::Look(const Angle& a, const MatchSnapshot& view, float dt, bool first)
	{
		const glm::vec3 ball = view.Ball.Position;
		const float goalX = field.AttackX(what.Team);
		const float way = Pitch::Side(what.Team);
		// Never quite as quick as the ball: that is what makes it look fast.
		glm::vec3 wanted = ball;
		wanted.y = std::max(0.55f, ball.y * 0.8f);

		if (a.From == Kind::Foul || a.From == Kind::FoulBack)
		{
			const glm::vec3 by = view.Players[static_cast<std::size_t>(std::max(what.Scorer, 0))].Position;
			const glm::vec3 on = view.Players[static_cast<std::size_t>(std::max(what.Fouled, 0))].Position;
			wanted = glm::mix(on, glm::distance(by, on) < 5.0f ? by : on, 0.4f) + glm::vec3(0.0f, 0.75f, 0.0f);
		}

		look = first ? wanted : look + (wanted - look) * Toward(a.From == Kind::Striker ? 5.0f : 9.0f, dt);
		View out;
		out.Target = look;

		switch (a.From)
		{
		case Kind::Touchline:
			out.Eye = { look.x * 0.86f - way * 2.5f, 2.1f, field.HalfWidth + 2.6f };
			out.Fov = std::clamp(320.0f / std::max(glm::distance(out.Eye, look), 7.0f), 17.0f, 42.0f);
			break;
		case Kind::Far:
			out.Eye = { goalX * 0.45f, 5.6f, -field.HalfWidth - 3.0f };
			out.Fov = std::clamp(360.0f / std::max(glm::distance(out.Eye, look), 8.0f), 17.0f, 42.0f);
			break;
		case Kind::Goal:
			// Over the back of the net: it bulges at the viewer.
			out.Eye = { goalX + way * (field.GoalDepth + 1.9f), field.GoalHeight + 0.55f, what.From.z > 0.0f ? -0.9f : 0.9f };
			out.Target = glm::mix(look, glm::vec3(goalX, field.GoalHeight * 0.4f, 0.0f), 0.15f);
			out.Fov = 48.0f;
			break;
		case Kind::Post:
		{
			const float z = what.From.z > 0.0f ? -1.0f : 1.0f;
			// Well in front of the line: nearer to it the end's boards fill the picture.
			out.Eye = { goalX - way * 3.4f, 1.15f, z * (field.GoalHalfWidth + 2.2f) };
			out.Fov = 44.0f;
			break;
		}
		case Kind::Striker:
		{
			const glm::vec3 to = glm::normalize(glm::vec3(goalX - what.From.x, 0.0f, -what.From.z) + glm::vec3(way * 1.0e-3f, 0.0f, 0.0f));
			out.Eye = glm::vec3(what.From.x, 0.0f, what.From.z) - to * 5.4f + glm::vec3(-to.z, 0.0f, to.x) * 1.6f + glm::vec3(0.0f, 1.35f, 0.0f);
			out.Target = glm::mix(look, glm::vec3(goalX, 1.0f, 0.0f), 0.3f);
			out.Fov = 42.0f;
			break;
		}
		case Kind::Foul:
		case Kind::FoulBack:
		{
			// Beside it, a little ahead, going round slowly.
			const float near = a.From == Kind::Foul ? 1.0f : -1.0f;
			const auto gone = static_cast<float>((tick - a.Start) / std::max(a.End - a.Start, 1.0));
			const float turn = near * (Pi * 0.5f + 0.45f - 0.35f * gone);
			const float reach = a.From == Kind::Foul ? 5.6f : 4.4f;
			out.Eye = glm::vec3(what.From.x, 0.0f, what.From.z) + glm::vec3(std::cos(turn) * reach, a.From == Kind::Foul ? 1.25f : 0.75f, std::sin(turn) * reach);
			out.Fov = 38.0f;
			break;
		}
		case Kind::High:
			out.Eye = { goalX + way * 1.5f, 8.2f, 0.4f };
			out.Fov = 46.0f;
			break;
		}

		if (clamp)
		{
			out.Eye = clamp(out.Eye);
		}

		out.Eye.y = std::max(out.Eye.y, 0.35f);

		if (glm::distance(out.Eye, out.Target) < 0.5f)
		{
			out.Target = out.Eye + glm::vec3(-way, -0.1f, 0.0f);
		}

		return out;
	}

	void ReplayDirector::Update(const MatchSnapshot& view, float realDt)
	{
		if (!Playing())
		{
			return;
		}

		const Angle& a = angles[static_cast<std::size_t>(angle)];
		shown = Look(a, view, realDt, !begun);
		begun = true;
		float rate = 1.0f;

		if (a.Dwell > 0.0)
		{
			// Slowest at the strike, quick again before the ball gets where it is going.
			const auto off = static_cast<float>(tick - a.Dwell);
			const float near = off < 0.0f ? SmoothStep(-26.0f, -5.0f, off) : 1.0f - SmoothStep(7.0f, 24.0f, off);
			rate = Mix(0.8f, a.Slowest, near);
		}

		slow = Saturate(1.0f - rate);
		tick += static_cast<double>(std::min(realDt, 0.1f) * rate * 60.0f);

		if (tick >= a.End)
		{
			++angle;
			begun = false;

			if (Playing())
			{
				tick = angles[static_cast<std::size_t>(angle)].Start;
				cut = true;
			}
			else
			{
				tick = a.End;
				slow = 0.0f;
			}
		}
	}

} // namespace SuperStrikers
