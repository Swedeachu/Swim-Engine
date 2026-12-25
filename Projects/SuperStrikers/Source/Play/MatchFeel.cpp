#include "Play/MatchFeel.h"

#include "Engine/Input/InputSystem.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace SuperStrikers
{

	namespace
	{

		constexpr float BeatsASecond = 2.2f; // Of thousands who jump.

		float Unit01(float value) { return std::clamp(value, 0.0f, 1.0f); }

	} // namespace

	float Stakes(const MatchSnapshot& view, int team, int worth, const MatchWeight& weight)
	{
		if (team < 0 || team > 1)
		{
			return 0.2f;
		}

		const int margin = static_cast<int>(view.Teams[static_cast<std::size_t>(team)].Score) - static_cast<int>(view.Teams[static_cast<std::size_t>(1 - team)].Score);
		const bool turns = margin >= 0 && margin <= std::max(worth, 1); // Level, or in front only since now.
		const bool last = view.Half >= 2 || !weight.Halves;
		const float late = view.Half >= 3 ? 1.0f : last ? 1.0f - Unit01((view.ClockLeft - 12.0f) / 48.0f) : 0.0f;
		float stakes = 0.2f + (turns ? 0.15f + 0.5f * late : std::abs(margin) == 1 ? 0.1f * late : 0.0f);
		stakes += weight.Knockout ? (turns ? 0.12f : 0.04f) : 0.0f;
		stakes += weight.Final ? (turns ? 0.13f : 0.06f) : 0.0f;
		return Unit01(stakes);
	}

	void MatchFeel::OnEvent(const MatchEvent& event, const MatchSnapshot& view, int side, float stakes, Swim::Input::InputSystem* input)
	{
		const auto mine = [&](int player) { return player >= 0 && player < MaxPlayers && side >= 0 && view.Players[static_cast<std::size_t>(player)].Controlled; };
		const bool own = mine(event.Player);
		const bool other = mine(event.Other);
		const float value = event.Value;
		const auto shake = [&](float low, float high, float seconds)
		{
			if (input)
			{
				input->Rumble(low, high, seconds);
			}
		};

		switch (event.Kind)
		{
		case MatchEventKind::Goal:
		case MatchEventKind::OwnGoal:
			quake = std::max(quake, Unit01((stakes - 0.15f) * 1.25f));
			fall = 0.34f - 0.18f * stakes; // The bigger, the longer it goes on.
			clock = 0.0f;
			shake(0.55f + 0.45f * stakes, 0.4f + 0.4f * stakes, 0.5f + 0.7f * stakes);
			break;
		case MatchEventKind::PostHit:
			shake(0.45f + 0.4f * Unit01(value / 24.0f), 0.9f, 0.28f); // Metal: sharp.
			break;
		case MatchEventKind::SuperStrike:
			shake(1.0f, 0.8f, 0.55f);
			break;
		case MatchEventKind::Explosion:
			shake(0.9f, 0.5f, 0.45f);
			break;
		case MatchEventKind::NetHit:
			shake(0.3f, 0.2f, 0.18f);
			break;
		case MatchEventKind::NearMiss:
			shake(0.0f, 0.35f, 0.2f);
			break;
		case MatchEventKind::Shot:

			if (own)
			{
				shake(0.18f + 0.42f * value, 0.25f, 0.14f + 0.08f * value);
			}

			break;
		case MatchEventKind::BigHit:

			if (own || other)
			{
				shake(0.6f + 0.4f * value, other ? 0.7f : 0.35f, 0.26f + 0.16f * value); // To be hit is worse.
			}
			else
			{
				shake(0.16f * value, 0.0f, 0.15f);
			}

			break;
		case MatchEventKind::WallSlam:

			if (own || other)
			{
				shake(0.85f, 0.5f, 0.32f);
			}

			break;
		case MatchEventKind::Tackle:

			if (own || other)
			{
				shake(other ? 0.5f : 0.35f, 0.4f, 0.18f);
			}

			break;
		case MatchEventKind::Fell:
		case MatchEventKind::Trip:

			if (own)
			{
				shake(0.45f, 0.15f, 0.22f);
			}

			break;
		case MatchEventKind::Bump:

			if (own || other)
			{
				shake(0.12f + 0.3f * value, 0.1f, 0.12f);
			}

			break;
		case MatchEventKind::Foul:

			if (own || other)
			{
				shake(0.3f + 0.5f * value, 0.5f * value, 0.3f);
			}

			break;
		case MatchEventKind::Card:

			if (event.Team == side)
			{
				shake(0.0f, 0.5f, 0.35f);
			}

			break;
		case MatchEventKind::Save:

			if (event.Team == side || value > 0.6f)
			{
				shake(0.2f + 0.35f * value, 0.3f, 0.2f);
			}

			break;
		case MatchEventKind::AbilityReady:
		case MatchEventKind::HypeFull:

			if (event.Team == side)
			{
				shake(0.0f, 0.4f, 0.25f);
			}

			break;
		case MatchEventKind::Ability:
			shake(0.4f, 0.4f, 0.3f);
			break;
		case MatchEventKind::FullTime:
			quake = std::max(quake, 0.35f);
			fall = 0.12f;
			clock = 0.0f;
			break;
		default:
			break;
		}
	}

	float MatchFeel::Beat() const
	{
		// Up slowly, down hard.
		const float share = clock * BeatsASecond - std::floor(clock * BeatsASecond);
		return share < 0.18f ? 1.0f - 2.0f * share / 0.18f : -1.0f + 2.0f * (share - 0.18f) / 0.82f;
	}

	void MatchFeel::Update(const MatchSnapshot& view, int side, float realDt, Swim::Input::InputSystem* input)
	{
		const float before = std::floor(clock * BeatsASecond);
		clock += realDt;
		quake = std::max(0.0f, quake - fall * realDt);

		if (quake > 0.12f && input && std::floor(clock * BeatsASecond) > before)
		{
			input->Rumble(0.12f + 0.5f * quake, 0.0f, 0.2f); // Every landing of theirs.
		}

		// A click in the fingers once a shot is at full power.
		bool full = false;

		for (const PlayerView& player : view.Players)
		{
			full = full || (player.Active && player.Controlled && player.Charge >= 0.98f);
		}

		if (full && !ready && side >= 0 && input)
		{
			input->Rumble(0.0f, 0.45f, 0.12f);
		}

		ready = full;
	}

} // namespace SuperStrikers
