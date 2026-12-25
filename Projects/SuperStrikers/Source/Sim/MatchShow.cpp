#include "Sim/MatchCore.h"

// The show: hype, the ball's heat is in MatchPlay; here are the power-ups, the captains' own moves
// and what they leave on the pitch, and the super strike with its timing bar.
namespace SuperStrikers
{

	namespace
	{

		constexpr float AbilitySeconds = 32.0f; // From empty to ready.

		/// How fast each kind comes back against the others: the ones that win matches wait longer.
		/// Set from simulated leagues, in the order of AbilityKind.
		constexpr float AbilityPace[] = { 0.72f, 1.2f, 0.65f, 1.4f, 1.7f, 0.55f, 1.7f, 0.75f, 0.95f, 1.55f, 0.9f, 0.68f };
		constexpr float NeedleSweep = 0.90f;	// Once across.

		// The needle's place: out and back.
		float Swing(float t)
		{
			const float phase = std::fmod(t / NeedleSweep, 2.0f);
			return phase < 1.0f ? phase : 2.0f - phase;
		}

	} // namespace

	void MatchCore::AddHype(int team, float amount)
	{
		if (!Setup.Rules.SuperStrikesOn() || team < 0)
		{
			return;
		}

		Side& side = Sides[static_cast<std::size_t>(team)];
		side.Hype = Saturate(side.Hype + amount * Tune(Slider::HypeGain) * 1.85f);

		if (side.Hype >= 1.0f && !side.HypeTold)
		{
			side.HypeTold = true;
			TellAt(MatchEventKind::HypeFull, Ball.Position, -1, -1, 0.0f, 0, team);
		}
	}

	void MatchCore::EarnPower(int team, float odds)
	{
		if (!Setup.Rules.PowerUpsOn() || !Dice.Chance(std::min(1.0f, odds * Tune(Slider::PowerRate))))
		{
			return;
		}

		Side& side = Sides[static_cast<std::size_t>(team)];
		PowerUp* slot = nullptr;

		for (PowerUp& power : side.Powers)
		{
			if (power == PowerUp::None)
			{
				slot = &power;
				break;
			}
		}

		if (!slot)
		{
			return;
		}

		// Whoever is behind digs deeper: everybody can see it, nothing else bends for them.
		const int behind = std::clamp(Score[static_cast<std::size_t>(1 - team)] - Score[static_cast<std::size_t>(team)], 0, 4);
		const float good = 1.0f + 0.45f * static_cast<float>(behind);
		const std::array<float, static_cast<std::size_t>(PowerUp::Count)> weights = { 0.0f, 1.2f, 1.3f, 1.1f, 1.1f, 1.0f, 0.55f * good, 0.55f * good, 0.18f * good * good };
		float all = 0.0f;

		for (const float weight : weights)
		{
			all += weight;
		}

		float pick = Dice.Range(0.0f, all);

		for (std::size_t i = 1; i < weights.size(); ++i)
		{
			pick -= weights[i];

			if (pick <= 0.0f || i + 1 == weights.size())
			{
				*slot = static_cast<PowerUp>(i);
				break;
			}
		}

		TellAt(MatchEventKind::PowerEarned, Ball.Position, -1, -1, 0.0f, static_cast<int>(*slot), team);
	}

	void MatchCore::UsePower(Runner& runner)
	{
		Side& side = Sides[static_cast<std::size_t>(runner.Team)];

		if (!Setup.Rules.PowerUpsOn() || !runner.Free() || runner.Kind == Role::Keeper || side.Powers[0] == PowerUp::None)
		{
			return;
		}

		const PowerUp power = side.Powers[0];
		side.Powers[0] = side.Powers[1];
		side.Powers[1] = PowerUp::None;
		runner.Charge = runner.SuperHold = 0.0f;
		Begin(runner, Action::UsePower, 0.36f, 0.45f, static_cast<int>(power));
		++Stats[static_cast<std::size_t>(runner.Team)].PowerUps;
		TellAt(MatchEventKind::PowerUsed, Ground(runner.At, 1.0f), runner.Index, -1, 0.0f, static_cast<int>(power));
	}

	void MatchCore::UseAbility(Runner& runner)
	{
		Side& side = Sides[static_cast<std::size_t>(runner.Team)];

		if (!Setup.Rules.AbilitiesOn() || runner.Kind != Role::Captain || !runner.Free() || side.Ability < 1.0f)
		{
			return;
		}

		const AbilityKind kind = GetTeam(Setup.Teams[static_cast<std::size_t>(runner.Team)]).Ability;
		side.Ability = 0.0f;
		runner.Charge = runner.SuperHold = 0.0f;
		const bool quick = kind == AbilityKind::GhostStep || kind == AbilityKind::RoyalFlight || kind == AbilityKind::RamRaid || kind == AbilityKind::HotFoot;
		Begin(runner, Action::Ability, quick ? 0.30f : 0.62f, 0.55f, static_cast<int>(kind));
		TellAt(MatchEventKind::Ability, Ground(runner.At, 1.0f), runner.Index, -1, 0.0f, static_cast<int>(kind));
	}

	Hazard* MatchCore::AddHazard(const Hazard& hazard)
	{
		if (Hazards.size() >= static_cast<std::size_t>(MaxHazards))
		{
			Hazards.erase(Hazards.begin());
		}

		Hazards.push_back(hazard);
		return &Hazards.back();
	}

	void MatchCore::FirePower(Runner& runner)
	{
		const int team = runner.Team;
		const int enemy = 1 - team;
		const float strength = Strength();
		const glm::vec2 way = HeadingVector(runner.Heading);

		switch (static_cast<PowerUp>(runner.Variant))
		{
		case PowerUp::NitroBoots:
			Each(team, [&](Runner& mate) { mate.Nitro = std::max(mate.Nitro, (mate.Kind == Role::Keeper ? 2.0f : 5.0f) * strength); });
			break;
		case PowerUp::GreaseSlick:
		{
			// Where they are heading, not where they stand.
			int laid = 0;
			Each(enemy,
				[&](const Runner& other)
				{
					if (laid < 4 && other.Kind != Role::Keeper)
					{
						Hazard h;
						h.Kind = HazardKind::Grease;
						h.Team = team;
						h.User = runner.Index;
						h.At = Ground(glm::clamp(other.At + other.Velocity * 0.75f + glm::vec2(Dice.Range(-1.0f, 1.0f), Dice.Range(-1.0f, 1.0f)), glm::vec2(-Field.HalfLength + 1.5f, -Field.HalfWidth + 1.5f),
							glm::vec2(Field.HalfLength - 1.5f, Field.HalfWidth - 1.5f)));
						h.Radius = 1.35f;
						h.Life = 9.0f * strength;
						AddHazard(h);
						++laid;
					}
				});
			break;
		}
		case PowerUp::PowderKeg:
		{
			Hazard h;
			h.Kind = HazardKind::Keg;
			h.Team = team;
			h.User = runner.Index;
			h.At = Ground(runner.At + way * 0.9f, 0.45f);
			h.Velocity = Ground(way * 8.5f);
			h.Heading = runner.Heading;
			h.Radius = 3.4f * std::sqrt(strength);
			h.Life = 1.9f;
			AddHazard(h);
			break;
		}
		case PowerUp::SeekerCans:
		{
			for (int i = 0; i < 3; ++i)
			{
				Hazard h;
				h.Kind = HazardKind::Can;
				h.Team = team;
				h.User = runner.Index;
				const float turn = runner.Heading + (static_cast<float>(i) - 1.0f) * 0.6f;
				h.At = Ground(runner.At + HeadingVector(turn) * 0.8f, 0.6f);
				h.Velocity = Ground(HeadingVector(turn) * 10.0f);
				h.Heading = turn;
				h.Radius = 0.7f;
				h.Life = 3.6f * std::sqrt(strength);
				// Each its own: the nearest that way first.
				float nearest = 1.0e9f;
				Each(enemy,
					[&](const Runner& other)
					{
						if (other.Kind == Role::Keeper)
						{
							return;
						}

						float d = Dist(other.At, runner.At + HeadingVector(turn) * 5.0f);

						for (const Hazard& mine : Hazards)
						{
							d += mine.Kind == HazardKind::Can && mine.Prey == other.Index ? 30.0f : 0.0f;
						}

						if (d < nearest)
						{
							nearest = d;
							h.Prey = other.Index;
						}
					});
				AddHazard(h);
			}

			break;
		}
		case PowerUp::FreezeFizz:
		{
			Hazard h;
			h.Kind = HazardKind::Frost;
			h.Team = team;
			h.User = runner.Index;
			h.At = Ground(runner.At + way * 0.6f, 0.8f);
			h.Velocity = Ground(way * 13.0f);
			h.Heading = runner.Heading;
			h.Radius = 0.8f;
			h.Life = 0.75f * std::sqrt(strength);
			AddHazard(h);
			break;
		}
		case PowerUp::IronHide:
			runner.Iron = 5.5f * strength;
			break;
		case PowerUp::MagnetGlove:
			runner.Magnet = 2.4f * strength;
			break;
		case PowerUp::WreckingBall:
		{
			Hazard h;
			h.Kind = HazardKind::Swing;
			h.Team = team;
			h.User = runner.Index;
			const float row = std::clamp(R(PlayerIndex(enemy, 1)).At.y, -Field.HalfWidth * 0.6f, Field.HalfWidth * 0.6f);
			h.At = { -Pitch::Side(team) * (Field.HalfLength + 4.0f), 9.0f, row };
			h.Target = { Pitch::Side(team) * (Field.HalfLength + 4.0f), 9.0f, row };
			h.Heading = team == 0 ? 0.0f : Pi;
			h.Radius = 2.1f * std::sqrt(strength);
			h.Life = 2.6f;
			AddHazard(h);
			break;
		}
		default:
			break;
		}
	}

	void MatchCore::FireAbility(Runner& runner)
	{
		const int team = runner.Team;
		const int enemy = 1 - team;
		const glm::vec2 way = HeadingVector(runner.Heading);
		const float strength = std::sqrt(Strength());
		Hazard h;
		h.Team = team;
		h.User = runner.Index;
		h.Heading = runner.Heading;

		switch (static_cast<AbilityKind>(runner.Variant))
		{
		case AbilityKind::RamRaid:
			runner.Iron = 1.9f * strength;
			runner.Nitro = 1.9f * strength;
			runner.Velocity = way * 11.0f;
			break;
		case AbilityKind::Undertow:
		{
			// Everything within reach, the ball first.
			Each(enemy,
				[&](Runner& other)
				{
					const glm::vec2 to = runner.At + way * 0.8f - other.At;

					if (const float d = Length(to); d < 8.0f * strength && other.Kind != Role::Keeper && !other.Down())
					{
						if (Owner == other.Index)
						{
							Loose(&other);
						}

						other.Velocity = Unit(to) * std::min(9.0f, d * 2.0f);
						Begin(other, Action::Stumble, 0.75f, 0.5f);
						TellAt(MatchEventKind::HazardHit, Ground(other.At), runner.Index, other.Index, 0.0f, static_cast<int>(HazardKind::Shockwave));
					}
				});

			if (Owner < 0 && Dist(Flat(Ball.Position), runner.At) < 9.0f * strength && !(Shooter >= 0 && TeamOf(Shooter) == team))
			{
				const glm::vec2 to = runner.At + way * 0.5f - Flat(Ball.Position);
				Ball.Velocity = Ground(to / 0.45f, 1.0f);
				Shooter = -1;
				SuperShot = false;
				PathAge = 1.0f;
				runner.Magnet = 0.6f;
			}

			h.Kind = HazardKind::Shockwave;
			h.At = Ground(runner.At);
			h.Radius = 8.0f * strength;
			h.Life = 0.5f;
			h.Struck = ~0u; // Only for show.
			AddHazard(h);
			break;
		}
		case AbilityKind::GhostStep:
		{
			const glm::vec2 most(Field.HalfLength - 0.8f, Field.HalfWidth - 0.8f);
			runner.At = glm::clamp(runner.At + way * 5.5f * strength, -most, most);
			runner.Ghost = 0.55f;
			runner.Velocity = way * TopSpeed(runner, true);

			if (Owner == runner.Index)
			{
				Ball.Position = FootPoint(runner);
			}

			break;
		}
		case AbilityKind::GraveChill:
			Each(enemy,
				[&](Runner& other)
				{
					if (Dist(other.At, runner.At) < 7.5f * strength)
					{
						other.Chill = (other.Kind == Role::Keeper ? 2.2f : 4.0f) * strength;
						TellAt(MatchEventKind::HazardHit, Ground(other.At), runner.Index, other.Index, 0.0f, static_cast<int>(HazardKind::Frost));
					}
				});
			h.Kind = HazardKind::Shockwave;
			h.At = Ground(runner.At);
			h.Radius = 7.5f * strength;
			h.Life = 0.7f;
			h.Struck = ~0u;
			AddHazard(h);
			break;
		case AbilityKind::HotFoot:
			runner.HotFoot = 7.0f * strength;
			break;
		case AbilityKind::WarDrum:
			h.Kind = HazardKind::Shockwave;
			h.At = Ground(runner.At);
			h.Radius = 6.5f * strength;
			h.Life = 0.55f;
			AddHazard(h);
			break;
		case AbilityKind::IceWall:
		{
			// Across the way to our goal when they have it, across theirs when we do... in front either way.
			h.Kind = HazardKind::IceWallBlock;
			h.At = Ground(runner.At + way * 2.4f);
			h.Heading = WrapAngle(runner.Heading + Pi * 0.5f);
			h.Radius = 2.5f * strength;
			h.Life = 5.0f * strength;
			AddHazard(h);
			// It throws back whoever stands where it bursts out.
			Each(enemy,
				[&](Runner& other)
				{
					if (other.Kind != Role::Keeper && !other.Down() && other.Iron <= 0.0f && Dist(other.At, Flat(h.At)) < 2.6f * strength)
					{
						if (Owner == other.Index)
						{
							Loose(&other);
						}

						other.Velocity = Unit(other.At - runner.At) * 5.0f;
						other.Chill = 2.0f * strength;
						Begin(other, Action::Stumble, 0.8f, 0.5f);
						TellAt(MatchEventKind::HazardHit, Ground(other.At), runner.Index, other.Index, 0.0f, static_cast<int>(HazardKind::Frost));
					}
				});
			break;
		}
		case AbilityKind::ArcLash:
		{
			glm::vec2 from = runner.At;
			std::uint32_t had = 0;

			for (int i = 0; i < 3; ++i)
			{
				int next = -1;
				float nearest = (i == 0 ? 8.5f : 6.0f) * strength;
				Each(enemy,
					[&](const Runner& other)
					{
						if (const float d = Dist(other.At, from); !(had & (1u << other.Index)) && d < nearest && other.Kind != Role::Keeper && other.Iron <= 0.0f && other.Ghost <= 0.0f)
						{
							nearest = d;
							next = other.Index;
						}
					});

				if (next < 0)
				{
					break;
				}

				Runner& other = R(next);
				had |= 1u << next;
				Hazard bolt = h;
				bolt.Kind = HazardKind::Bolt;
				bolt.At = Ground(from, 1.2f);
				bolt.Target = Ground(other.At, 1.0f);
				bolt.Life = 0.45f;
				AddHazard(bolt);

				if (Owner == next)
				{
					Loose(&other);
				}

				Begin(other, Action::Stunned, 1.35f * strength * Tune(Slider::DownTime), 0.5f);
				other.Velocity = { 0.0f, 0.0f };
				other.Shock = 2.6f;
				other.Safe = other.Length + 1.2f;
				TellAt(MatchEventKind::HazardHit, Ground(other.At, 1.0f), runner.Index, next, 0.0f, static_cast<int>(HazardKind::Bolt));
				from = other.At;
			}

			break;
		}
		case AbilityKind::DustDevil:
			h.Kind = HazardKind::Whirlwind;
			h.At = Ground(runner.At + way * 1.6f);
			h.Velocity = Ground(way * 4.6f);
			h.Radius = 1.5f * strength;
			h.Life = 5.5f * strength;
			AddHazard(h);
			break;
		case AbilityKind::RoyalFlight:
			runner.Flying = 2.0f * strength;
			break;
		case AbilityKind::MudBath:
			h.Kind = HazardKind::Mud;
			h.At = Ground(runner.At + way * 4.0f);
			h.Radius = 4.4f * strength;
			h.Life = 7.5f * strength;
			AddHazard(h);
			break;
		case AbilityKind::ZeroG:
		{
			for (int i = 0; i < 2; ++i)
			{
				int next = -1;
				float nearest = 7.5f * strength;
				Each(enemy,
					[&](const Runner& other)
					{
						if (const float d = Dist(other.At, runner.At); d < nearest && other.Kind != Role::Keeper && !other.Down() && other.Safe <= 0.0f && other.Iron <= 0.0f)
						{
							nearest = d;
							next = other.Index;
						}
					});

				if (next < 0)
				{
					break;
				}

				Runner& other = R(next);

				if (Owner == next)
				{
					Loose(&other);
				}

				Begin(other, Action::Floating, 1.9f * strength * Tune(Slider::DownTime), 0.5f);
				other.Velocity *= 0.3f;
				other.Safe = other.Length + 1.6f;
				TellAt(MatchEventKind::HazardHit, Ground(other.At, 1.0f), runner.Index, next, 0.0f, static_cast<int>(HazardKind::Bolt));
			}

			break;
		}
		default:
			break;
		}
	}

	void MatchCore::StepHazards(float dt)
	{
		std::vector<Hazard> born;

		for (std::size_t i = 0; i < Hazards.size();)
		{
			Hazard& h = Hazards[i];
			h.Age += dt;
			bool done = h.Age >= h.Life;
			const glm::vec2 at = Flat(h.At);
			const auto hit = [&](Runner& victim, const glm::vec2& push, float force)
			{
				if (h.Struck & (1u << victim.Index))
				{
					return;
				}

				h.Struck |= 1u << victim.Index;

				if (Floor(victim, push, force, h.User, true))
				{
					TellAt(MatchEventKind::HazardHit, Ground(victim.At, 0.8f), h.User, victim.Index, force, static_cast<int>(h.Kind));

					if (h.Kind == HazardKind::Can || h.Kind == HazardKind::Keg)
					{
						AddHype(h.Team, 0.015f);
					}
				}
			};

			switch (h.Kind)
			{
			case HazardKind::Grease:
				Everyone(
					[&](Runner& runner)
					{
						if (Dist(runner.At, at) < h.Radius && runner.Height < 0.2f && !(h.Struck & (1u << runner.Index)))
						{
							if (Length(runner.Velocity) > 4.2f && runner.Iron <= 0.0f && runner.Safe <= 0.0f)
							{
								hit(runner, Unit(runner.Velocity), 0.18f);
							}
							else
							{
								runner.Slow = std::max(runner.Slow, 0.25f);
							}
						}
					});
				break;
			case HazardKind::Keg:
			{
				h.At += h.Velocity * dt;
				h.Velocity *= std::max(0.0f, 1.0f - 0.35f * dt);

				if (std::abs(h.At.x) > Field.HalfLength - 0.5f)
				{
					h.At.x = std::clamp(h.At.x, -Field.HalfLength + 0.5f, Field.HalfLength - 0.5f);
					h.Velocity.x *= -0.5f;
				}

				if (std::abs(h.At.z) > Field.HalfWidth - 0.5f)
				{
					h.At.z = std::clamp(h.At.z, -Field.HalfWidth + 0.5f, Field.HalfWidth - 0.5f);
					h.Velocity.z *= -0.5f;
				}

				bool touched = false;
				Each(1 - h.Team, [&](const Runner& other) { touched = touched || (Dist(other.At, at) < 0.85f && !other.Down()); });

				if (done || (touched && h.Age > 0.15f))
				{
					Everyone(
						[&](Runner& runner)
						{
							const glm::vec2 out = runner.At - at;

							if (Length(out) < h.Radius && runner.Index != h.User)
							{
								hit(runner, Unit(out, HeadingVector(h.Heading)), 1.15f * (1.0f - 0.5f * Length(out) / h.Radius));
							}
						});

					if (Owner < 0 && Dist(Flat(Ball.Position), at) < h.Radius)
					{
						Ball.Velocity += Ground(Unit(Flat(Ball.Position) - at) * 9.0f, 5.0f);
						PathAge = 1.0f;
					}

					TellAt(MatchEventKind::Explosion, h.At, h.User, -1, h.Radius);
					Hazard blast;
					blast.Kind = HazardKind::Blast;
					blast.Team = h.Team;
					blast.User = h.User;
					blast.At = h.At;
					blast.Radius = h.Radius;
					blast.Life = 0.7f;
					born.push_back(blast);
					done = true;
				}

				break;
			}
			case HazardKind::Can:
			{
				if (h.Prey >= 0 && R(h.Prey).Playing() && h.Age > 0.12f)
				{
					const glm::vec2 want = Unit(R(h.Prey).At - at) * 11.5f;
					h.Heading = TurnToward(HeadingOf(Flat(h.Velocity)), HeadingOf(want), 4.2f * dt);
					h.Velocity = Ground(HeadingVector(h.Heading) * 11.5f);
				}

				h.At += h.Velocity * dt;
				Each(1 - h.Team,
					[&](Runner& other)
					{
						if (!done && Dist(other.At, Flat(h.At)) < h.Radius && other.Height < 1.2f && !other.Down())
						{
							hit(other, Unit(Flat(h.Velocity)), 0.5f);
							TellAt(MatchEventKind::Explosion, h.At, h.User, -1, 0.9f);
							Hazard blast;
							blast.Kind = HazardKind::Blast;
							blast.Team = h.Team;
							blast.At = h.At;
							blast.Radius = 1.1f;
							blast.Life = 0.45f;
							born.push_back(blast);
							done = true;
						}
					});
				done = done || std::abs(h.At.x) > Field.HalfLength || std::abs(h.At.z) > Field.HalfWidth;
				break;
			}
			case HazardKind::Frost:
				h.At += h.Velocity * dt;
				h.Radius += 3.6f * dt;
				Each(1 - h.Team,
					[&](Runner& other)
					{
						if (!(h.Struck & (1u << other.Index)) && Dist(other.At, Flat(h.At)) < h.Radius && other.Height < 1.4f)
						{
							h.Struck |= 1u << other.Index;

							if (other.Iron > 0.0f || other.Ghost > 0.0f || other.Safe > 0.0f)
							{
								return;
							}

							if (Owner == other.Index)
							{
								Loose(&other);
							}

							Begin(other, Action::Frozen, (other.Kind == Role::Keeper ? 1.0f : 1.8f) * std::sqrt(Strength()) * Tune(Slider::DownTime), 0.5f);
							other.Velocity = { 0.0f, 0.0f };
							other.Safe = other.Length + 1.5f;
							other.Chill = other.Length + 1.0f;
							TellAt(MatchEventKind::HazardHit, Ground(other.At, 0.9f), h.User, other.Index, 0.0f, static_cast<int>(HazardKind::Frost));
						}
					});
				break;
			case HazardKind::Swing:
			{
				// Down out of the sky, along the grass, up again.
				const float share = Saturate(h.Age / h.Life);
				const float x = Mix(-Pitch::Side(h.Team), Pitch::Side(h.Team), share) * (Field.HalfLength + 4.0f);
				const glm::vec2 before = at;
				h.At = { x, 1.5f + 9.0f * std::pow(std::abs(share - 0.5f) * 2.0f, 3.0f), h.Target.z };
				const glm::vec2 way = Unit(Flat(h.At) - before, { Pitch::Side(h.Team), 0.0f });

				if (h.At.y < 3.4f)
				{
					Everyone(
						[&](Runner& runner)
						{
							if (Dist(runner.At, Flat(h.At)) < h.Radius && runner.Index != h.User)
							{
								const float off = runner.At.y - h.At.z;
								hit(runner, Unit(way + glm::vec2(0.0f, off * 0.4f)), 1.6f);
							}
						});

					if (Owner < 0 && !SuperShot && glm::distance(Ball.Position, h.At) < h.Radius)
					{
						Ball.Velocity = Ground(way * 24.0f, 4.0f);
						LastTouch = h.User;
						LastTeam = h.Team;
						PathAge = 1.0f;
					}
				}

				break;
			}
			case HazardKind::IceWallBlock:
			{
				const glm::vec2 along = HeadingVector(h.Heading);
				const glm::vec2 normal(-along.y, along.x);
				const float grown = Saturate(h.Age / 0.25f);
				Everyone(
					[&](Runner& runner)
					{
						const glm::vec2 to = runner.At - at;
						const float across = glm::dot(to, normal);

						if (std::abs(glm::dot(to, along)) < h.Radius + 0.3f && std::abs(across) < 0.62f && runner.Height < 1.6f && runner.Ghost <= 0.0f)
						{
							if (runner.Iron > 0.0f)
							{
								done = true; // Straight through it.
								TellAt(MatchEventKind::Explosion, Ground(at, 0.8f), runner.Index, -1, 1.5f);
								return;
							}

							const float side = across >= 0.0f ? 1.0f : -1.0f;
							runner.At += normal * (side * 0.62f - across);
							runner.Velocity -= normal * std::min(0.0f, side * glm::dot(runner.Velocity, normal)) * side;
						}
					});

				if (Owner < 0 && Ball.Position.y < 2.0f * grown)
				{
					const glm::vec2 to = Flat(Ball.Position) - at;
					const float across = glm::dot(to, normal);
					const float next = across + glm::dot(Flat(Ball.Velocity), normal) * dt;

					if (std::abs(glm::dot(to, along)) < h.Radius && (std::abs(across) < 0.36f || across * next < 0.0f))
					{
						if (SuperShot || Burning)
						{
							done = true;
							TellAt(MatchEventKind::Explosion, Ground(at, 0.8f), LastTouch, -1, 1.5f);
						}
						else
						{
							const float side = across >= 0.0f ? 1.0f : -1.0f;
							const float into = glm::dot(Flat(Ball.Velocity), normal);
							TellAt(MatchEventKind::WallHit, Ball.Position, -1, -1, std::abs(into));
							const glm::vec2 back = Flat(Ball.Velocity) - normal * into * (into * side < 0.0f ? 1.7f : 0.0f);
							const glm::vec2 out = at + along * glm::dot(to, along) + normal * side * 0.38f;
							Ball.Position = Ground(out, Ball.Position.y);
							Ball.Velocity = Ground(back, Ball.Velocity.y);
							Shooter = -1;
							PathAge = 1.0f;
						}
					}
				}

				break;
			}
			case HazardKind::Whirlwind:
			{
				// Wanders towards wherever they are most.
				int nearest = -1;
				float d = 12.0f;
				Each(1 - h.Team,
					[&](const Runner& other)
					{
						if (const float l = Dist(other.At, at); l < d && !(h.Struck & (1u << other.Index)) && other.Kind != Role::Keeper)
						{
							d = l;
							nearest = other.Index;
						}
					});
				const float sway = std::sin(h.Age * 2.3f) * 1.4f;
				h.Heading = nearest >= 0 ? TurnToward(h.Heading, HeadingOf(R(nearest).At - at), 1.6f * dt) : h.Heading;
				h.At += Ground(HeadingVector(h.Heading + sway * 0.4f) * 4.8f * dt);
				h.At.x = std::clamp(h.At.x, -Field.HalfLength + 1.0f, Field.HalfLength - 1.0f);
				h.At.z = std::clamp(h.At.z, -Field.HalfWidth + 1.0f, Field.HalfWidth - 1.0f);
				Each(1 - h.Team,
					[&](Runner& other)
					{
						const glm::vec2 out = other.At - Flat(h.At);

						if (Length(out) < h.Radius)
						{
							hit(other, Unit(glm::vec2(-out.y, out.x) + out * 0.5f, { 1.0f, 0.0f }), 0.75f);
						}
					});
				break;
			}
			case HazardKind::Mud:
				Everyone(
					[&](Runner& runner)
					{
						if (runner.Team != h.Team && Dist(runner.At, at) < h.Radius && runner.Height < 0.3f)
						{
							runner.Slow = std::max(runner.Slow, 0.2f);
						}
					});

				if (Owner < 0 && Ball.Position.y < Ball.Radius + 0.05f && Dist(Flat(Ball.Position), at) < h.Radius)
				{
					Ball.Velocity *= std::max(0.0f, 1.0f - 2.2f * dt);
				}

				break;
			case HazardKind::Shockwave:
				if (h.Struck != ~0u)
				{
					const float radius = h.Radius * Saturate(h.Age / h.Life);
					Each(1 - h.Team,
						[&](Runner& other)
						{
							const glm::vec2 out = other.At - at;

							if (Length(out) < radius && other.Height < 0.5f)
							{
								hit(other, Unit(out), 0.7f * (1.0f - 0.4f * Length(out) / h.Radius));
							}
						});
				}

				break;
			default:
				break;
			}

			if (done)
			{
				Hazards.erase(Hazards.begin() + static_cast<std::ptrdiff_t>(i));
			}
			else
			{
				++i;
			}
		}

		for (const Hazard& hazard : born)
		{
			AddHazard(hazard);
		}
	}

	void MatchCore::StepShow(float dt)
	{
		for (int team = 0; team < 2; ++team)
		{
			Side& side = Sides[static_cast<std::size_t>(team)];
const float had = side.Ability;
			side.Ability = Setup.Rules.AbilitiesOn() ? std::min(1.0f, side.Ability + dt / AbilitySeconds * AbilityPace[static_cast<std::size_t>(GetTeam(Setup.Teams[static_cast<std::size_t>(team)]).Ability)] * Tune(Slider::AbilityRecharge)) : 0.0f;

			if (had < 1.0f && side.Ability >= 1.0f)
			{
				const Runner& captain = R(PlayerIndex(team, 1));
				TellAt(MatchEventKind::AbilityReady, Ground(captain.At), captain.Index, -1, 0.0f, static_cast<int>(GetTeam(Setup.Teams[static_cast<std::size_t>(team)]).Ability), team);
			}
			side.Hype = Setup.Rules.SuperStrikesOn() ? side.Hype : 0.0f;
			AddHype(team, 0.0022f * dt);
			ThinkShow(team, dt);
		}

		StepHazards(dt);

		// Iron men bowl over whoever they run into.
		Everyone(
			[&](Runner& runner)
			{
				if (runner.Iron > 0.0f && Length(runner.Velocity) > 3.0f)
				{
					Each(1 - runner.Team,
						[&](Runner& other)
						{
							if (!other.Down() && Dist(other.At, runner.At) < 0.95f && Floor(other, Unit(other.At - runner.At + runner.Velocity * 0.1f), 0.7f, runner.Index))
							{
								TellAt(MatchEventKind::BigHit, Ground(other.At, 1.0f), runner.Index, other.Index, 0.75f);
								++Stats[static_cast<std::size_t>(runner.Team)].BigHits;
								++Numbers[static_cast<std::size_t>(runner.Index)].BigHits;
							}
						});
				}

				if (runner.Magnet > 0.0f && Owner != runner.Index && !SuperShot && Now == Phase::Play)
				{
					const glm::vec2 to = runner.At - Flat(Ball.Position);
					const float d = Length(to);

					if (d > 11.0f || (Owner >= 0 && (TeamOf(Owner) == runner.Team || R(Owner).Doing == Action::KeeperHold || (d > 4.5f && !Dice.Chance(1.5f * dt)))))
					{
						return;
					}

					if (Owner >= 0)
					{
						R(Owner).NoTouch = 0.6f;
						Loose(&R(Owner));
					}

					const glm::vec2 want = Unit(to) * std::min(15.0f, 5.0f + d * 2.5f);
					Ball.Velocity += (Ground(want, Ball.Velocity.y * 0.5f) - Ball.Velocity) * std::min(1.0f, 7.0f * dt);
					Shooter = Shooter >= 0 && TeamOf(Shooter) != runner.Team ? -1 : Shooter;
					PathAge = 1.0f;
				}
			});
	}

	void MatchCore::ThinkShow(int team, float dt)
	{
		if (Setup.Controls[static_cast<std::size_t>(team)] == Control::Person)
		{
			return;
		}

		Side& side = Sides[static_cast<std::size_t>(team)];
		side.PowerWait -= dt;

		if (side.PowerWait > 0.0f)
		{
			return;
		}

		const float mind = Skillful(team);
		side.PowerWait = Dice.Range(0.35f, 0.8f) * Mix(1.6f, 0.8f, mind);
		const int enemy = 1 - team;
		const bool ours = Owner >= 0 && TeamOf(Owner) == team;
		const bool theirs = Owner >= 0 && TeamOf(Owner) == enemy;
		Runner& captain = R(PlayerIndex(team, 1));

		if (Setup.Rules.AbilitiesOn() && side.Ability >= 1.0f && captain.Playing() && captain.Free())
		{
			int near = 0;
			Each(enemy, [&](const Runner& other) { near += Dist(other.At, captain.At) < 6.0f && !other.Down() ? 1 : 0; });
			const bool has = Owner == captain.Index;
			const float along = Pitch::Side(team) * captain.At.x / Field.HalfLength;
			bool now = false;

			switch (GetTeam(Setup.Teams[static_cast<std::size_t>(team)]).Ability)
			{
			case AbilityKind::RamRaid:
				now = near >= 1 && (has || theirs) && SpaceAt(team, captain.At + HeadingVector(captain.Heading) * 2.5f) < 2.5f;
				break;
			case AbilityKind::Undertow:
				now = !ours && (near >= 2 || (theirs && Dist(R(Owner).At, captain.At) < 6.0f));
				break;
			case AbilityKind::GhostStep:
				now = has && along > -0.2f && SpaceAt(team, captain.At) < 3.0f;
				break;
			case AbilityKind::RoyalFlight:
				now = has && along > -0.1f && near >= 1;
				break;
			case AbilityKind::HotFoot:
				now = has && along > 0.15f;
				break;
			case AbilityKind::GraveChill:
			case AbilityKind::WarDrum:
			case AbilityKind::ZeroG:
			case AbilityKind::ArcLash:
				now = near >= 2 && (theirs || ours);
				break;
			case AbilityKind::IceWall:
				now = theirs && Dist(R(Owner).At, captain.At) < 6.0f && glm::dot(R(Owner).At - captain.At, HeadingVector(captain.Heading)) > 0.0f;
				break;
			case AbilityKind::DustDevil:
			case AbilityKind::MudBath:
				now = near >= 1 && Owner >= 0;
				break;
			default:
				break;
			}

			if (now && Dice.Chance(Mix(0.35f, 0.95f, mind)))
			{
				UseAbility(captain);
				return;
			}
		}

		if (!Setup.Rules.PowerUpsOn() || side.Powers[0] == PowerUp::None)
		{
			return;
		}

		// Who uses it: whoever has the ball, or the one nearest to it.
		int user = ours && R(Owner).Kind != Role::Keeper ? Owner : side.Chaser;

		if (user < 0 || !R(user).Free() || R(user).Doing == Action::ChargeShot)
		{
			return;
		}

		Runner& runner = R(user);
		const glm::vec2 way = HeadingVector(runner.Heading);
		int ahead = 0;
		Each(enemy,
			[&](const Runner& other)
			{
				const glm::vec2 to = other.At - runner.At;
				ahead += Length(to) < 9.0f && glm::dot(Unit(to), way) > 0.75f && !other.Down() ? 1 : 0;
			});
		bool now = false;

		switch (side.Powers[0])
		{
		case PowerUp::NitroBoots:
			now = ours;
			break;
		case PowerUp::GreaseSlick:
			now = true;
			break;
		case PowerUp::PowderKeg:
		case PowerUp::FreezeFizz:
			now = ahead >= 1;
			break;
		case PowerUp::SeekerCans:
			now = ours || theirs;
			break;
		case PowerUp::IronHide:
			now = Owner == user;
			break;
		case PowerUp::MagnetGlove:
			now = !ours && Dist(Flat(Ball.Position), runner.At) < 9.0f;
			break;
		case PowerUp::WreckingBall:
			now = theirs || Pitch::Side(team) * Ball.Position.x > 0.0f;
			break;
		default:
			break;
		}

		if (now && Dice.Chance(Mix(0.3f, 0.85f, mind)))
		{
			UsePower(runner);
		}
		else if (side.Powers[1] != PowerUp::None && Dice.Chance(0.3f))
		{
			std::swap(side.Powers[0], side.Powers[1]);
		}
	}

	bool MatchCore::SuperReady(const Runner& runner) const
	{
		return Setup.Rules.SuperStrikesOn() && runner.Kind == Role::Captain && Sides[static_cast<std::size_t>(runner.Team)].Hype >= 1.0f && Owner == runner.Index
			&& Pitch::Side(runner.Team) * runner.At.x > 0.0f && Now == Phase::Play && runner.Height < 0.5f;
	}

	void MatchCore::BeginSuper(Runner& runner)
	{
		Side& side = Sides[static_cast<std::size_t>(runner.Team)];
		side.Hype = 0.0f;
		side.HypeTold = false;
		runner.Charge = 1.0f;
		runner.SuperHold = 0.0f;
		runner.Velocity = { 0.0f, 0.0f };
		runner.Heading = HeadingOf(glm::vec2(Field.AttackX(runner.Team), 0.0f) - runner.At);
		Begin(runner, Action::SuperCharge, 60.0f, 0.5f);
		Meter = {};
		Meter.On = true;
		Meter.Player = static_cast<std::int8_t>(runner.Index);
		const float width = std::clamp(0.13f * Tune(Slider::SuperWindow), 0.03f, 0.45f);
		Meter.SweetTo = 0.93f;
		Meter.SweetFrom = Meter.SweetTo - width;
		NeedleClock = 0.0f;
		SuperWait = 0.0f;
		++Stats[static_cast<std::size_t>(runner.Team)].SuperStrikes;
		TellAt(MatchEventKind::SuperChargeBegin, Ground(runner.At, 1.0f), runner.Index);
		Enter(Phase::SuperMoment);
	}

	void MatchCore::StepSuper(float dt, const std::array<PlayerInput, 2>& inputs)
	{
		if (Meter.Player < 0)
		{
			Meter = {};
			Enter(Phase::Play);
			return;
		}

		Runner& runner = R(Meter.Player);
		const int team = runner.Team;
		Side& side = Sides[static_cast<std::size_t>(team)];
		const PlayerInput& input = inputs[static_cast<std::size_t>(team)];
		const bool person = Setup.Controls[static_cast<std::size_t>(team)] == Control::Person;
		runner.Time += dt;
		runner.Height += (0.55f - runner.Height) * std::min(1.0f, 4.0f * dt);
		// It rises to hang in front of the foot.
		const glm::vec3 hang = FootPoint(runner) + glm::vec3(0.0f, 0.25f, 0.0f) - Ball.Position;
		const float pull = glm::length(hang);
		Ball.Position += hang * (pull > 6.0f * dt ? 6.0f * dt / pull : 1.0f);
		Ball.Velocity = glm::vec3(0.0f);

		// The force of it slides everybody back, out of the way and out of the picture.
		for (Runner& other : Runners)
		{
			constexpr float Clear = 3.4f;
			const glm::vec2 gap = other.At - runner.At;

			if (const float d = Length(gap); other.Index != runner.Index && other.Playing() && d < Clear)
			{
				const glm::vec2 most(Field.HalfLength - 0.6f, Field.HalfWidth - 0.6f);
				const glm::vec2 way = d > 0.05f ? gap / d : glm::vec2(Pitch::Side(team), 0.0f);
				other.At = glm::clamp(other.At + way * std::min(Clear - d, 7.0f * dt), -most, most);
				other.Velocity = { 0.0f, 0.0f };
			}
		}

		if (Meter.Stage >= 2)
		{
			// The swing. The ball hangs there until the foot comes through it.
			runner.Height += (0.75f - runner.Height) * std::min(1.0f, 5.0f * dt);

			if (runner.Time >= runner.Length * runner.Contact)
			{
				LaunchSuper();
			}

			return;
		}

		// The camera gets there first.
		if (PhaseTime < (Setup.Fast ? 0.05f : 0.55f))
		{
			side.Before = input;
			return;
		}

		NeedleClock += dt;
		Meter.Needle = Swing(NeedleClock);
		bool stop = false;

		if (person)
		{
			stop = (input.Shoot && !side.Before.Shoot) || (input.Pass && !side.Before.Pass);
			side.Before = input;
		}
		else
		{
			// The computer aims for the middle of the sweet spot and its nerves do the rest.
			if (SuperWait <= 0.0f)
			{
				const float middle = 0.5f * (Meter.SweetFrom + Meter.SweetTo);
				SuperWait = std::max(0.1f, (middle + Dice.Bell() * Mix(0.24f, 0.045f, Skillful(team))) * NeedleSweep);
			}

			stop = NeedleClock >= SuperWait;
		}

		if (NeedleClock > NeedleSweep * 4.0f)
		{
			stop = true;
		}

		if (!stop)
		{
			return;
		}

		const float middle = 0.5f * (Meter.SweetFrom + Meter.SweetTo);
		const float half = 0.5f * (Meter.SweetTo - Meter.SweetFrom);
		const float miss = std::max(0.0f, std::abs(Meter.Needle - middle) - half);
		const float score = Saturate(1.0f - miss / 0.45f);

		if (Meter.Stage == 0)
		{
			Meter.Power = score;
			Meter.Stage = 1;
			NeedleClock = 0.0f;
			SuperWait = 0.0f;
			return;
		}

		Meter.Aim = score;
		// Both are stopped: now it is hit.
		Meter.Stage = 2;
		Begin(runner, Action::SuperStrike, Setup.Fast ? 0.2f : SuperSwing, SuperContact);
	}

	void MatchCore::LaunchSuper()
	{
		Runner& runner = R(Meter.Player);
		const int team = runner.Team;
		SuperQuality = Saturate(0.5f * Meter.Power + 0.5f * Meter.Aim);
		SuperQuality *= SuperQuality;
		runner.Rise = 0.0f;
		runner.Struck = true;
		runner.NoTouch = 1.0f;
		runner.Charge = 0.0f;
		runner.WantsSuper = false;
		PickShot(runner, runner.ShotAim, runner.ShotHeight);
		// A bad aim is a bad aim: towards the middle, or past the post.
		const float stray = (1.0f - Meter.Aim) * Dice.Range(-1.0f, 1.0f) * Field.GoalHalfWidth * 0.55f;
		const glm::vec3 target(Field.AttackX(team), std::clamp(runner.ShotHeight, 0.4f, Field.GoalHeight - 0.35f), runner.ShotAim * Mix(0.55f, 1.0f, Meter.Aim) + stray);
		Owner = -1;
		LastTouch = runner.Index;
		LastTeam = team;
		PassFrom = PassTo = -1;
		OffsideMarks = 0;
		Shooter = LastShot = runner.Index;
		ShotAge = 0.0f;
		ShotCounted = ShotNear = false;
		ShotChance = Mix(0.35f, 0.95f, SuperQuality);
		SuperShot = true;
		Burning = false;
		Ball.Spin = glm::vec3(0.0f);
		Ball.Velocity = SolveShot(Ball.Position, target, Mix(28.0f, 40.0f, Meter.Power) * std::sqrt(std::max(0.2f, Tune(Slider::SuperPower, team))), World);
		++Stats[static_cast<std::size_t>(team)].Shots;
		++Numbers[static_cast<std::size_t>(runner.Index)].Shots;
		Stats[static_cast<std::size_t>(team)].ExpectedGoals += ShotChance;
		TellAt(MatchEventKind::SuperStrike, Ball.Position, runner.Index, -1, SuperQuality);
		Meter = {};
		PathAge = 1.0f;

		Each(1 - team,
			[](Runner& other)
			{
				other.Reacting = false;
				other.Reaction = 0.0f;
			});
		Enter(Phase::Play);
	}

} // namespace SuperStrikers
