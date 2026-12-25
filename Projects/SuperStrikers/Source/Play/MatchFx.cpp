#include "Play/MatchFx.h"

#include "Engine/Systems/Renderer/Features/AirWarps.h"
#include "Engine/Systems/Renderer/Features/PyroVolumes.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"
#include "Engine/Systems/Renderer/Vfx/VfxDirector.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Runtime/GameGraphics.h"

#include <cmath>

namespace SuperStrikers
{

	namespace
	{

		Engine::VfxDirector::Float3 F3(const glm::vec3& v) { return { v.x, v.y, v.z }; }

		glm::vec3 Linear(const glm::vec3& c) { return glm::pow(glm::max(c, glm::vec3(0.0f)), glm::vec3(2.2f)); }

		constexpr glm::vec3 Hot(1.0f, 0.62f, 0.22f);

		// What the boots throw up, by ground (sRGB-ish, linear).
		constexpr std::array<glm::vec3, StadiumCount> Soil = { glm::vec3(0.30f, 0.26f, 0.21f), glm::vec3(0.34f, 0.34f, 0.33f), glm::vec3(0.30f, 0.31f, 0.36f), glm::vec3(0.16f, 0.13f, 0.12f), glm::vec3(0.36f, 0.33f, 0.28f) };

	} // namespace

	MatchFx::MatchFx() = default;

	MatchFx::~MatchFx() = default;

	void MatchFx::Start(Engine::Scene& scene, const MatchSetup& setup, const Pitch& pitch)
	{
		Stop(scene);
		stadium = std::clamp(setup.Stadium, 0, StadiumCount - 1);
		sky = setup.Sky;
		field = pitch;

		for (std::size_t team = 0; team < 2; ++team)
		{
			accents[team] = Linear(GetTeam(setup.Teams[team]).Accent);
			kits[team] = Linear(GetTeam(setup.Teams[team]).Primary);
		}

		auto* render = scene.GetRenderServices();

		if (!render || !render->HasRenderer())
		{
			return;
		}

		// Kept from one match to the next: the GPU may still be reading it when a scene goes.
		if (!pyro)
		{
			pyro = std::make_shared<Engine::PyroVolumes>();
			air = std::make_shared<Engine::AirWarps>();
		}

		render->Renderer->AddFeature(pyro);
		render->Renderer->AddFeature(air);
		settings = render->Settings;
		Engine::VfxDirector::Targets targets;
		targets.Particles = &render->Renderer->GetParticles();
		targets.Lights = &render->Renderer->GetLights();
		targets.Pyro = pyro;
		director = std::make_unique<Engine::VfxDirector>(std::move(targets));
	}

	void MatchFx::Stop(Engine::Scene& scene)
	{
		if (auto* render = scene.GetRenderServices(); render && render->HasRenderer() && director)
		{
			air->Warps.clear();
			render->Renderer->RemoveFeature(air.get());
			render->Renderer->RemoveFeature(pyro.get());
		}

		if (settings)
		{
			settings->Fx.Sparks.clear();
		}

		director.reset();
		settings = nullptr;
		Cut();
		bursts.clear();
		blows.clear();
		fireworks = 0.0f;
	}

	void MatchFx::Cut()
	{
		ballSeen = playersSeen = false;
		trail = 0.0f;
		owed.fill(0.0f);
		flash = 0.0f;
		bursts.clear();
		blows.clear();
	}

	void MatchFx::Send(Engine::SimpleParticle& particle, const glm::vec3& at)
	{
		if (!director)
		{
			return;
		}

		particle.Seed = seed++;

		if (const int level = Engine::GameGraphics::EffectsLevel(); level != 1 && particle.Count > 1)
		{
			particle.Count = std::max(1u, level == 0 ? particle.Count / 2 : particle.Count * 3 / 2);
		}

		director->SpawnParticles(particle, F3(at));
	}

	void MatchFx::Sparks(const glm::vec3& at, const glm::vec3& way, float amount, const glm::vec3& color)
	{
		if (!director || amount <= 0.02f)
		{
			return;
		}

		Engine::SimpleParticle p;
		p.Hint = Engine::ParticleHint::Spark;
		p.Color = { color.r, color.g, color.b, 1.0f };
		p.Size = 0.034f;
		p.Velocity = F3(way * 6.5f + glm::vec3(0.0f, 1.8f, 0.0f));
		p.Spread = 1.0f;
		p.SpeedVariance = 0.7f;
		p.Lifetime = 0.42f;
		p.LifetimeVariance = 0.6f;
		p.Gravity = { 0.0f, -13.0f, 0.0f };
		p.Count = static_cast<std::uint32_t>(8.0f + 46.0f * std::min(amount, 2.0f));
		p.Emissive = 3.0f;
		Send(p, at);
	}

	void MatchFx::Glitter(const glm::vec3& at, const glm::vec3& way, float amount, const glm::vec3& color, float spread)
	{
		if (!director || amount <= 0.02f)
		{
			return;
		}

		Engine::SimpleParticle p;
		p.Hint = Engine::ParticleHint::Magic;
		p.Color = { color.r, color.g, color.b, 1.0f };
		p.Size = 0.055f;
		p.SizeVariance = 0.6f;
		p.Velocity = F3(way);
		p.Spread = spread;
		p.SpeedVariance = 0.6f;
		p.Area = { 0.25f, 0.25f, 0.25f };
		p.Lifetime = 0.8f;
		p.LifetimeVariance = 0.5f;
		p.Gravity = { 0.0f, -2.5f, 0.0f };
		p.Drag = 1.4f;
		p.Count = static_cast<std::uint32_t>(6.0f + 40.0f * std::min(amount, 2.5f));
		p.Emissive = 2.4f;
		Send(p, at);
	}

	void MatchFx::Ground(const glm::vec3& at, const glm::vec3& way, float amount)
	{
		if (!director || amount <= 0.03f)
		{
			return;
		}

		const float wet = std::max(0.0f, sky.Rain - sky.Snow);
		const glm::vec3 foot(at.x, 0.05f, at.z);
		Engine::SimpleParticle p;

		if (wet > 0.15f && !(stadium == 3))
		{
			// Drops, and the fine spray they leave.
			p.Hint = Engine::ParticleHint::Liquid;
			p.Color = { 0.75f, 0.82f, 0.88f, 0.7f };
			p.Size = 0.035f;
			p.Velocity = F3(way * 0.5f + glm::vec3(0.0f, 2.2f, 0.0f));
			p.Spread = 0.7f;
			p.SpeedVariance = 0.6f;
			p.Area = { 0.12f, 0.02f, 0.12f };
			p.Lifetime = 0.45f;
			p.Gravity = { 0.0f, -9.8f, 0.0f };
			p.Count = static_cast<std::uint32_t>(4.0f + 26.0f * std::min(amount * wet, 1.5f));
			Send(p, foot);
		}

		if (sky.Snow > 0.15f)
		{
			p = {};
			p.Hint = Engine::ParticleHint::Dust;
			p.Color = { 0.92f, 0.95f, 1.0f, 0.8f };
			p.Size = 0.06f;
			p.Velocity = F3(way * 0.45f + glm::vec3(0.0f, 1.9f, 0.0f));
			p.Spread = 0.7f;
			p.Area = { 0.15f, 0.02f, 0.15f };
			p.Lifetime = 0.8f;
			p.Gravity = { 0.0f, -5.0f, 0.0f };
			p.Drag = 0.8f;
			p.Count = static_cast<std::uint32_t>(4.0f + 28.0f * std::min(amount * sky.Snow, 1.5f));
			Send(p, foot);
		}
		else if (wet < 0.4f)
		{
			const glm::vec3& soil = Soil[static_cast<std::size_t>(stadium)];
			p = {};
			p.Hint = Engine::ParticleHint::Smoke;
			p.Color = { soil.r, soil.g, soil.b, 0.22f };
			p.Size = 0.42f;
			p.SizeVariance = 0.4f;
			p.Velocity = F3(way * 0.22f + glm::vec3(0.0f, 0.45f, 0.0f));
			p.Spread = 0.8f;
			p.Area = { 0.16f, 0.03f, 0.16f };
			p.Lifetime = 0.85f;
			p.Drag = 2.0f;
			p.Count = static_cast<std::uint32_t>(1.0f + 7.0f * std::min(amount, 2.0f));
			Send(p, foot);
			// Grit.
			p.Hint = Engine::ParticleHint::Dust;
			p.Color = { soil.r * 0.7f, soil.g * 0.7f, soil.b * 0.7f, 1.0f };
			p.Size = 0.022f;
			p.Velocity = F3(way * 0.5f + glm::vec3(0.0f, 1.7f, 0.0f));
			p.Lifetime = 0.5f;
			p.Drag = 0.0f;
			p.Gravity = { 0.0f, -9.8f, 0.0f };
			p.Count = static_cast<std::uint32_t>(2.0f + 16.0f * std::min(amount, 2.0f));
			Send(p, foot);
		}
	}

	void MatchFx::Star(const glm::vec3& at, const glm::vec3& carry, float amount, const glm::vec3& color)
	{
		if (!settings || amount <= 0.02f)
		{
			return;
		}

		if (bursts.size() >= 3) // Every pixel tests every streak: a short list.
		{
			bursts.erase(bursts.begin());
		}

		bursts.push_back({ at, carry * 0.5f, color, 0.0f, 0.24f + 0.16f * std::min(amount, 1.6f), amount, seed++ });
	}

	void MatchFx::OnEvent(const MatchEvent& event, const MatchSnapshot& view)
	{
		if (!director)
		{
			return;
		}

		const glm::vec3 at = event.Position;
		const auto body = [&](int player) -> const PlayerView* { return player >= 0 ? &view.Players[static_cast<std::size_t>(player)] : nullptr; };
		const PlayerView* who = body(event.Player);
		const PlayerView* other = body(event.Other);
		const int team = event.Team >= 0 ? event.Team : (event.Player >= 0 ? TeamOf(event.Player) : 0);
		const glm::vec3 ballWay = glm::length(view.Ball.Velocity) > 0.5f ? glm::normalize(view.Ball.Velocity) : glm::vec3(0, 1, 0);
		const glm::vec3 up(0, 1, 0);
		// Off the boards, back into the pitch.
		const auto inwards = [&]()
		{
			const bool end = field.HalfLength - std::abs(at.x) < field.HalfWidth - std::abs(at.z);
			return end ? glm::vec3(at.x > 0.0f ? -1.0f : 1.0f, 0.2f, 0.0f) : glm::vec3(0.0f, 0.2f, at.z > 0.0f ? -1.0f : 1.0f);
		};

		switch (event.Kind)
		{
		case MatchEventKind::Shot:
			Ground(at, ballWay * -3.0f, 0.4f + event.Value);

			if (event.Value > 0.45f)
			{
				Glitter(at, ballWay * 4.0f, event.Value * 0.6f, Accent(team), 0.5f);
				Star(at, glm::vec3(0.0f), 0.35f * event.Value, glm::mix(Accent(team), glm::vec3(1.0f), 0.4f));
			}

			break;
		case MatchEventKind::PerfectPass:
			Glitter(at, up * 1.6f, 0.35f, Accent(team), 1.2f);
			break;
		case MatchEventKind::Lob:
			Ground(at, ballWay * -2.0f, 0.5f);
			break;
		case MatchEventKind::Bounce:
			Ground(at, glm::vec3(view.Ball.Velocity.x, 0.0f, view.Ball.Velocity.z) * 0.4f, Saturate((event.Value - 2.0f) / 12.0f));
			break;
		case MatchEventKind::WallHit:
			if (event.Value > 5.0f)
			{
				const float hard = Saturate((event.Value - 5.0f) / 24.0f);
				Sparks(at, inwards(), 0.15f + hard, Hot);
				Ground(at, inwards() * 2.0f, hard * 0.5f);
			}

			break;
		case MatchEventKind::PostHit:
			Sparks(at, glm::vec3(at.x > 0.0f ? -1.0f : 1.0f, 0.4f, 0.0f), 0.9f + event.Value * 0.06f, glm::vec3(1.0f, 0.86f, 0.55f));
			Star(at, glm::vec3(0.0f), 0.7f + 0.03f * event.Value, glm::vec3(1.0f, 0.9f, 0.65f));
			Glitter(at, up * 1.5f, 0.5f, glm::vec3(1.0f), 1.6f); // Paint and rain off the frame.
			flash = std::max(flash, 0.012f);
			break;
		case MatchEventKind::Save:
		case MatchEventKind::Parry:
			Star(at, glm::vec3(0.0f), 0.35f + 0.4f * event.Value, glm::vec3(1.0f));
			Glitter(at, ballWay * 2.0f, 0.4f, glm::vec3(0.9f, 0.95f, 1.0f), 1.2f);
			break;
		case MatchEventKind::Block:
			Star(at, glm::vec3(0.0f), 0.3f, glm::vec3(1.0f));
			break;
		case MatchEventKind::Deflection:
			Star(at, glm::vec3(0.0f), 0.18f + 0.2f * event.Value, glm::vec3(1.0f));
			break;
		case MatchEventKind::Bump:
			if (event.Value > 0.35f)
			{
				Ground(at, up, 0.5f * event.Value);
			}

			break;
		case MatchEventKind::Trip:
			Ground(at, who ? SuperStrikers::Ground(who->Velocity) : up, 0.8f);
			break;
		case MatchEventKind::AbilityReady:
		case MatchEventKind::HypeFull:
		{
			// The captain is lit up: theirs to use.
			const PlayerView& captain = view.Players[static_cast<std::size_t>(PlayerIndex(team & 1, 1))];

			if (captain.Active)
			{
				const float much = event.Kind == MatchEventKind::HypeFull ? 1.5f : 1.0f;
				Glitter(captain.Position + up * 0.2f, up * 3.4f, 1.2f * much, Accent(team), 1.2f);
				Star(captain.Position + up * 1.0f, SuperStrikers::Ground(captain.Velocity), 0.45f * much, glm::mix(Accent(team), glm::vec3(1.0f), 0.4f));
			}

			break;
		}
		case MatchEventKind::Tackle:
			Ground(at, who ? SuperStrikers::Ground(who->Velocity) : up, 0.6f);
			Star(at, glm::vec3(0.0f), 0.28f, glm::vec3(1.0f, 0.92f, 0.7f));
			break;
		case MatchEventKind::SlideStart:
			Ground(at, who ? SuperStrikers::Ground(who->Velocity) : up, 0.9f);
			break;
		case MatchEventKind::BigHit:
		{
			const glm::vec3 hit = other ? other->Position + glm::vec3(0.0f, 0.85f, 0.0f) : at;
			const glm::vec3 carry = other ? SuperStrikers::Ground(other->Velocity) : glm::vec3(0.0f);
			Star(hit, carry, 0.6f + event.Value, glm::vec3(1.0f, 0.93f, 0.72f));
			Sparks(hit, glm::length(carry) > 0.1f ? glm::normalize(carry) : up, 0.3f + 0.4f * event.Value, Hot);
			Ground(hit, carry * 0.6f, 0.8f + event.Value);
			break;
		}
		case MatchEventKind::WallSlam:
			Star(at + up * 0.9f, glm::vec3(0.0f), 0.9f, glm::vec3(1.0f, 0.95f, 0.8f));
			Sparks(at + up * 0.8f, inwards(), 0.8f, Hot);
			Ground(at, inwards() * 2.0f, 1.2f);
			break;
		case MatchEventKind::Fell:
			Ground(at, who ? SuperStrikers::Ground(who->Velocity) * 0.5f : up, 1.0f);
			break;
		case MatchEventKind::SkillBeat:
			Glitter(at + up * 0.5f, up * 2.0f, 0.5f, Accent(team), 1.1f);
			break;
		case MatchEventKind::PowerUsed:
			Glitter((who ? who->Position : at) + up * 1.0f, up * 2.6f, 0.9f, Accent(team), 1.0f);

			if (static_cast<PowerUp>(event.Variant) == PowerUp::FreezeFizz)
			{
				Star((who ? who->Position : at) + up, glm::vec3(0.0f), 0.5f, glm::vec3(0.7f, 0.9f, 1.0f));
			}

			break;
		case MatchEventKind::Ability:
		{
			const glm::vec3 middle = (who ? who->Position : at) + up * 1.0f;
			Star(middle, glm::vec3(0.0f), 1.0f, glm::mix(Accent(team), glm::vec3(1.0f), 0.3f));
			Glitter(middle, up * 4.0f, 1.8f, Accent(team), 1.5f);
			Ground(middle, up, 1.6f);
			flash = std::max(flash, 0.022f);
			break;
		}
		case MatchEventKind::HazardHit:
			if (other)
			{
				const auto kind = static_cast<HazardKind>(event.Variant);
				const glm::vec3 color = kind == HazardKind::Frost ? glm::vec3(0.65f, 0.88f, 1.0f) : (kind == HazardKind::Bolt ? glm::vec3(0.6f, 0.75f, 1.0f) : Accent(team));
				Glitter(other->Position + up * 0.8f, up * 3.0f, 0.9f, color, 1.4f);
				Star(other->Position + up * 0.8f, glm::vec3(0.0f), 0.5f, glm::mix(color, glm::vec3(1.0f), 0.4f));
			}

			break;
		case MatchEventKind::Explosion:
		{
			if (event.Value < 2.0f)
			{
				// A can bursting in its paint, or ice breaking: no fire.
				const glm::vec3 color = event.Value < 1.2f ? kits[static_cast<std::size_t>(team & 1)] : glm::vec3(0.7f, 0.9f, 1.0f);
				Star(at, glm::vec3(0.0f), 0.6f, glm::mix(color, glm::vec3(1.0f), 0.35f));
				Glitter(at, up * 3.5f, 1.6f, color, 1.5f);
				Engine::SimpleParticle p;
				p.Hint = Engine::ParticleHint::Smoke;
				p.Color = { color.r, color.g, color.b, 0.6f };
				p.Size = 0.8f;
				p.Velocity = { 0.0f, 1.8f, 0.0f };
				p.Spread = 1.4f;
				p.Area = { 0.3f, 0.3f, 0.3f };
				p.Lifetime = 0.9f;
				p.Drag = 2.4f;
				p.Count = 14;
				Send(p, at);
				break;
			}

			using Style = Engine::VfxDirector::ExplosionStyle;
			Engine::VfxDirector::ExplosionDesc blast;
			blast.Position = F3(at + up * 0.35f);
			blast.Size = 3.0f;
			blast.Intensity = 0.55f;
			blast.GroundHeight = 0.0f;
			blast.Style = Style::Fiery;
			director->SpawnExplosion(blast);
			Star(at + up * 0.6f, glm::vec3(0.0f), 1.3f, glm::vec3(1.0f, 0.7f, 0.35f));
			Ground(at, up * 3.0f, 2.0f);
			break;
		}
		case MatchEventKind::SuperChargeBegin:
			Glitter(at, up * 3.0f, 2.0f, Accent(team), 1.4f);
			Ground(at, up, 1.4f);
			flash = std::max(flash, 0.03f);
			break;
		case MatchEventKind::SuperStrike:
		{
			blows.push_back({ at, Accent(team), 1.0f });
			Star(at, glm::vec3(0.0f), 1.6f, glm::mix(Accent(team), glm::vec3(1.0f), 0.35f));
			Glitter(at, ballWay * 9.0f, 2.4f, Accent(team), 0.9f);
			Ground(at, ballWay * -4.0f, 2.0f);
			flash = std::max(flash, 0.22f);
			break;
		}
		case MatchEventKind::NetHit:
			if (event.Value > 9.0f)
			{
				// Rain and dust shaken out of the cords.
				Glitter(at, up * 0.6f, 0.25f, glm::vec3(0.75f, 0.8f, 0.85f), 1.5f);
			}

			break;
		case MatchEventKind::Goal:
		case MatchEventKind::OwnGoal:
		{
			const bool super = event.Variant == 1;
			party = team;
			fireworks = super ? 4.5f : 2.6f;
			nextRocket = 0.35f;
			flash = std::max(flash, super ? 0.16f : 0.035f);
			Star(at, glm::vec3(0.0f), super ? 1.6f : 0.9f, glm::mix(Accent(team), glm::vec3(1.0f), 0.5f));

			// Two fountains by the posts.
			for (const float side : { -1.0f, 1.0f })
			{
				const glm::vec3 foot(at.x > 0.0f ? field.HalfLength + 0.5f : -field.HalfLength - 0.5f, 0.1f, side * (field.GoalHalfWidth + 1.1f));
				Engine::SimpleParticle p;
				p.Hint = Engine::ParticleHint::Spark;
				p.Color = { Accent(team).r, Accent(team).g, Accent(team).b, 1.0f };
				p.Size = 0.05f;
				p.Velocity = { 0.0f, 9.0f, 0.0f };
				p.Spread = 0.16f;
				p.SpeedVariance = 0.35f;
				p.Lifetime = 1.1f;
				p.Gravity = { 0.0f, -8.5f, 0.0f };
				p.Rate = 120.0f;
				p.Duration = super ? 3.4f : 2.0f;
				p.Emissive = 3.0f;
				Send(p, foot);
			}

			if (super)
			{
				blows.push_back({ at, Accent(team), 1.7f });
			}

			break;
		}
		default:
			break;
		}
	}

	void MatchFx::Ball(const MatchSnapshot& view, float dt)
	{
		const BallView& ball = view.Ball;
		const glm::vec3 from = ballBefore;
		const bool follows = ballSeen && glm::distance(from, ball.Position) < 4.0f;
		ballBefore = ball.Position;
		ballSeen = true;
		const float speed = glm::length(ball.Velocity);

		if (ball.Super || ball.Burning)
		{
			const glm::vec3 color = ball.Super ? Accent(ball.SuperTeam) : glm::vec3(1.0f, 0.45f, 0.12f);
			const glm::vec3 back = speed > 1.0f ? -ball.Velocity / speed : glm::vec3(0, 1, 0);

			// Fire round the ball and down its wake.
			for (int i = 0; i < 4; ++i)
			{
				const float t = static_cast<float>(i);
				Engine::PyroVolumes::Volume fire;
				fire.Kind = Engine::PyroVolumes::Type::Fireball;
				fire.Position = F3(ball.Position + back * (t * 0.34f));
				fire.Radius = (ball.Super ? 0.52f : 0.34f) * (1.0f - 0.17f * t);
				fire.Age = 0.08f + 0.13f * t;
				fire.Tint = F3(color);
				fire.TintMix = ball.Super ? 0.85f : 0.0f;
				fire.Intensity = ball.Super ? 1.5f : 1.0f;
				fire.Seed = t * 3.7f;
				fire.RiseSpeed = 3.0f;
				pyro->Volumes.push_back(fire);
			}

			air->Warps.push_back({ F3(ball.Position), ball.Super ? 1.3f : 0.7f, ball.Super ? -0.8f : -0.35f, 0.3f, 0.0f });

			if (follows)
			{
				trail += dt * (ball.Super ? 260.0f : 120.0f);

				if (trail >= 3.0f)
				{
					Engine::SimpleParticle p;
					p.Hint = Engine::ParticleHint::Spark;
					p.Color = { color.r, color.g, color.b, 1.0f };
					p.Size = 0.05f;
					p.Velocity = F3(ball.Velocity * 0.12f + glm::vec3(0.0f, 0.6f, 0.0f));
					p.Spread = 1.3f;
					p.SpeedVariance = 0.8f;
					p.Area = { 0.16f, 0.16f, 0.16f };
					p.Lifetime = 0.6f;
					p.Gravity = { 0.0f, -3.0f, 0.0f };
					p.Emissive = 3.4f;
					p.Count = static_cast<std::uint32_t>(trail);
					trail -= static_cast<float>(p.Count);
					Send(p, glm::mix(from, ball.Position, 0.5f));
				}
			}

			return;
		}

		// A warm ball glitters; a hard one draws a line in the air.
		const float hot = SmoothStep(0.25f, 1.0f, ball.Heat) * SmoothStep(3.0f, 10.0f, speed);
		const float fast = SmoothStep(15.0f, 28.0f, speed);

		if (follows && ball.Owner < 0 && hot + fast > 0.05f)
		{
			trail += glm::distance(from, ball.Position) * (hot * 9.0f + fast * 5.0f);

			if (trail >= 2.0f)
			{
				const glm::vec3 color = glm::mix(glm::vec3(0.8f), Accent(ball.LastTouch >= 0 ? TeamOf(ball.LastTouch) : 0), std::max(0.25f, hot));
				Engine::SimpleParticle p;
				p.Hint = hot > 0.1f ? Engine::ParticleHint::Magic : Engine::ParticleHint::Dust;
				p.Color = { color.r, color.g, color.b, 0.35f + 0.5f * hot };
				p.Size = 0.05f + 0.03f * hot;
				p.Velocity = F3(ball.Velocity * 0.05f);
				p.Spread = 1.0f;
				p.Area = { 0.06f, 0.06f, 0.06f };
				p.Lifetime = 0.32f + 0.25f * hot;
				p.Emissive = 1.6f * hot;
				p.Count = static_cast<std::uint32_t>(trail);
				trail -= static_cast<float>(p.Count);
				Send(p, glm::mix(from, ball.Position, 0.5f));
			}
		}
	}

	void MatchFx::Players(const MatchSnapshot& view, float dt)
	{
		const glm::vec3 up(0, 1, 0);

		for (std::size_t i = 0; i < view.Players.size(); ++i)
		{
			const PlayerView& player = view.Players[i];
			const glm::vec3 from = before[i];
			before[i] = player.Position;

			if (!player.Active || !playersSeen || glm::distance(from, player.Position) > 2.0f)
			{
				stride[i] = 0.0f;
				continue;
			}

			const float speed = Length(player.Velocity);
			const glm::vec3 way = SuperStrikers::Ground(player.Velocity);
			const bool sliding = player.Doing == Action::SlideTackle || player.Doing == Action::KnockDown;
			stride[i] += glm::distance(Flat(from), Flat(player.Position)) * (player.Position.y < 0.15f ? 1.0f : 0.0f);

			if (sliding && speed > 1.5f && stride[i] > 0.35f)
			{
				stride[i] = 0.0f;
				Ground(player.Position, way * 0.8f, 0.35f + 0.05f * speed);
			}
			else if (!sliding && stride[i] > 1.45f)
			{
				stride[i] = 0.0f;
				Ground(player.Position - way * 0.03f, way * 0.3f, SmoothStep(5.0f, 9.5f, speed) * 0.28f);
			}

			const auto has = [&](EffectBits bit) { return (player.Effects & bit) != 0; };
			const auto team = TeamOf(static_cast<int>(i));

			// One particle now and then for each second of an effect.
			const auto some = [&](float rate) { return glm::fract(clock * rate + static_cast<float>(i) * 0.37f) < dt * rate; };

			if (has(EffectNitro) && speed > 3.0f && some(26.0f))
			{
				Engine::SimpleParticle p;
				p.Hint = Engine::ParticleHint::Flame;
				p.Color = { 0.35f, 0.6f, 1.0f, 1.0f };
				p.Size = 0.17f;
				p.Velocity = F3(way * -0.15f + up * 0.4f);
				p.Lifetime = 0.26f;
				p.Count = 2;
				p.Emissive = 1.6f;
				p.Area = { 0.1f, 0.04f, 0.1f };
				Send(p, player.Position + up * 0.12f - way * 0.03f);
			}

			if (has(EffectChill) && some(7.0f))
			{
				Engine::SimpleParticle p;
				p.Hint = Engine::ParticleHint::Dust;
				p.Color = { 0.75f, 0.92f, 1.0f, 0.8f };
				p.Size = 0.05f;
				p.Velocity = { 0.0f, -0.25f, 0.0f };
				p.Area = { 0.35f, 0.6f, 0.35f };
				p.Lifetime = 0.9f;
				p.Count = 3;
				Send(p, player.Position + up * 0.9f);
			}

			if ((has(EffectShock) || player.Doing == Action::Stunned) && some(11.0f))
			{
				Sparks(player.Position + up * 0.9f, up * 0.4f, 0.08f, glm::vec3(0.55f, 0.75f, 1.0f));
			}

			if (has(EffectHotFoot) && some(22.0f))
			{
				Engine::SimpleParticle p;
				p.Hint = Engine::ParticleHint::Flame;
				p.Color = { 1.0f, 0.42f, 0.1f, 1.0f };
				p.Size = 0.2f;
				p.Velocity = { 0.0f, 1.1f, 0.0f };
				p.Lifetime = 0.35f;
				p.Count = 2;
				p.Area = { 0.13f, 0.03f, 0.13f };
				Send(p, player.Position + up * 0.12f);
			}

			if (has(EffectGhost) && some(18.0f))
			{
				Glitter(player.Position + up * 0.8f, up * 0.4f, 0.05f, Accent(team), 1.4f);
				// Shreds of them left behind along the way; the cold ones (above) only drop flakes.
				Engine::SimpleParticle p;
				p.Hint = Engine::ParticleHint::Dust;
				p.Color = { Accent(team).x * 0.45f, Accent(team).y * 0.45f, Accent(team).z * 0.45f, 0.42f };
				p.Size = 0.42f;
				p.Velocity = F3(way * -0.12f + up * 0.25f);
				p.Area = { 0.12f, 0.55f, 0.12f };
				p.Lifetime = 0.55f;
				p.Count = 2;
				Send(p, player.Position + up * 0.85f - way * 0.05f);
			}

			if (has(EffectFlying) && some(12.0f))
			{
				Glitter(player.Position, -up, 0.05f, glm::vec3(0.8f, 0.8f, 0.9f), 0.9f);
			}

			if (has(EffectMagnet) && some(16.0f))
			{
				const glm::vec3 pull = player.Position + up * 0.9f - view.Ball.Position;
				Glitter(view.Ball.Position, pull * 1.4f, 0.04f, glm::vec3(1.0f, 0.25f, 0.2f), 0.15f);
			}

			if (player.Doing == Action::ChargeShot && player.Charge > 0.35f && some(20.0f))
			{
				Glitter(view.Ball.Position, up * 1.6f, 0.12f * player.Charge, Accent(team), 0.7f);
			}

			if (player.Doing == Action::Floating && some(8.0f))
			{
				Glitter(SuperStrikers::Ground(Flat(player.Position), 0.1f), up * 2.2f, 0.06f, Accent(team), 0.3f);
			}

			if (player.Doing == Action::SuperCharge)
			{
				// Wreathed in it: fire of their own colour, and everything loose drawn up.
				Engine::PyroVolumes::Volume fire;
				fire.Kind = Engine::PyroVolumes::Type::Flame;
				fire.Position = F3(player.Position + up * -0.35f);
				fire.Height = 2.9f;
				fire.Radius = 0.75f;
				fire.Tint = F3(Accent(team));
				fire.TintMix = 0.9f;
				fire.Intensity = 0.55f;
				fire.Density = 0.6f;
				fire.RiseSpeed = 3.2f;
				fire.Embers = 24;
				fire.Distortion = 0.5f;
				pyro->Volumes.push_back(fire);

				if (some(16.0f))
				{
					Glitter(player.Position, up * 4.5f, 0.35f, Accent(team), 0.45f);
				}
			}
		}

		playersSeen = true;
	}

	void MatchFx::Hazards(const MatchSnapshot& view, float dt)
	{
		const glm::vec3 up(0, 1, 0);

		for (std::size_t i = 0; i < MaxHazards; ++i)
		{
			if (i >= view.HazardCount)
			{
				owed[i] = 0.0f;
				continue;
			}

			const HazardView& h = view.Hazards[i];
			const auto spend = [&](float rate)
			{
				owed[i] += dt * rate;
				const auto whole = static_cast<std::uint32_t>(std::max(owed[i], 0.0f));
				owed[i] -= static_cast<float>(whole);
				return whole;
			};

			switch (h.Kind)
			{
			case HazardKind::Keg:
				if (const std::uint32_t n = spend(60.0f); n > 0)
				{
					Engine::SimpleParticle p;
					p.Hint = Engine::ParticleHint::Spark;
					p.Color = { 1.0f, 0.7f, 0.3f, 1.0f };
					p.Size = 0.025f;
					p.Velocity = { 0.0f, 2.2f, 0.0f };
					p.Spread = 0.8f;
					p.Lifetime = 0.35f;
					p.Gravity = { 0.0f, -7.0f, 0.0f };
					p.Count = n;
					p.Emissive = 3.0f;
					Send(p, h.Position + up * 0.42f);
				}

				break;
			case HazardKind::Can:
				if (const std::uint32_t n = spend(70.0f); n > 0)
				{
					const glm::vec3 color = kits[h.Team & 1u];
					Engine::SimpleParticle p;
					p.Hint = Engine::ParticleHint::Smoke;
					p.Color = { color.r, color.g, color.b, 0.5f };
					p.Size = 0.34f;
					p.Velocity = F3(SuperStrikers::Ground(HeadingVector(h.Heading)) * -2.0f);
					p.Spread = 0.25f;
					p.Lifetime = 0.8f;
					p.Drag = 2.0f;
					p.Count = n;
					Send(p, h.Position - SuperStrikers::Ground(HeadingVector(h.Heading)) * 0.4f);
				}

				break;
			case HazardKind::Frost:
				if (const std::uint32_t n = spend(150.0f); n > 0)
				{
					const glm::vec3 way = SuperStrikers::Ground(HeadingVector(h.Heading));
					Engine::SimpleParticle p;
					p.Hint = Engine::ParticleHint::Smoke;
					p.Color = { 0.72f, 0.88f, 1.0f, 0.4f };
					p.Size = 0.7f;
					p.Velocity = F3(way * 5.0f);
					p.Spread = 0.5f;
					p.Area = { h.Radius * 0.6f, 0.5f, h.Radius * 0.6f };
					p.Lifetime = 0.65f;
					p.Drag = 2.2f;
					p.Count = std::max(1u, n / 3);
					Send(p, h.Position);
					p.Hint = Engine::ParticleHint::Magic;
					p.Color = { 0.75f, 0.92f, 1.0f, 1.0f };
					p.Size = 0.05f;
					p.Velocity = F3(way * 8.0f);
					p.Lifetime = 0.5f;
					p.Count = n;
					p.Emissive = 1.2f;
					Send(p, h.Position);
				}

				break;
			case HazardKind::Swing:
				if (h.Position.y < 2.6f && spend(16.0f) > 0)
				{
					Ground(h.Position, SuperStrikers::Ground(HeadingVector(h.Heading)) * 5.0f, 1.3f);
				}

				break;
			case HazardKind::Whirlwind:
			{
				const std::uint32_t n = spend(230.0f);
				const float life = Saturate((h.Life - h.Age) / 0.5f);
				const glm::vec3& soil = Soil[static_cast<std::size_t>(stadium)];

				for (std::uint32_t k = 0; k < std::min(n, 14u); ++k)
				{
					// Round and round, wider the higher.
					const float high = glm::fract(static_cast<float>(seed) * 0.618f);
					const float a = clock * (9.0f - 3.0f * high) + static_cast<float>(seed) * 2.4f;
					const float r = h.Radius * (0.22f + 0.95f * high * high) * life;
					const glm::vec3 out(std::cos(a), 0.0f, std::sin(a));
					const glm::vec3 round(-out.z, 0.0f, out.x);
					Engine::SimpleParticle p;
					p.Hint = k % 3 == 0 ? Engine::ParticleHint::Dust : Engine::ParticleHint::Smoke;
					p.Color = { soil.r * 1.25f, soil.g * 1.2f, soil.b * 1.05f, k % 3 == 0 ? 0.9f : 0.34f };
					p.Size = k % 3 == 0 ? 0.05f : 0.5f + 0.5f * high;
					p.Velocity = F3(round * (5.0f + 3.0f * high) - out * 2.0f + up * 1.6f);
					p.Spread = 0.15f;
					p.Lifetime = 0.42f;
					p.Count = 1;
					Send(p, glm::vec3(h.Position.x, 0.1f + high * 3.6f, h.Position.z) + out * r);
				}

				air->Warps.push_back({ F3(glm::vec3(h.Position.x, 1.6f, h.Position.z)), 2.4f * h.Radius / 1.5f, 0.35f * life, 1.4f * life, 0.0f });
				break;
			}
			case HazardKind::Mud:
				if (spend(7.0f) > 0)
				{
					const float a = glm::fract(static_cast<float>(seed) * 0.618f) * 2.0f * Pi;
					const float r = std::sqrt(glm::fract(static_cast<float>(seed) * 0.414f)) * h.Radius * 0.85f;
					Engine::SimpleParticle p;
					p.Hint = Engine::ParticleHint::Liquid;
					p.Color = { 0.10f, 0.065f, 0.03f, 0.95f };
					p.Size = 0.05f;
					p.Velocity = { 0.0f, 1.9f, 0.0f };
					p.Spread = 0.5f;
					p.Lifetime = 0.45f;
					p.Gravity = { 0.0f, -9.8f, 0.0f };
					p.Count = 7;
					Send(p, h.Position + glm::vec3(std::cos(a) * r, 0.04f, std::sin(a) * r));
				}

				break;
			case HazardKind::Shockwave:
			{
				Engine::PyroVolumes::Volume wave;
				wave.Kind = Engine::PyroVolumes::Type::Shockwave;
				wave.Position = F3(glm::vec3(h.Position.x, 0.4f, h.Position.z));
				wave.Age = Saturate(h.Age / std::max(h.Life, 0.01f));
				wave.Radius = std::max(0.3f, h.Radius * wave.Age);
				wave.Distortion = 0.7f;
				pyro->Volumes.push_back(wave);
				break;
			}
			default:
				break;
			}
		}
	}

	void MatchFx::Update(const MatchSnapshot& view, float dt, float realDt, const glm::vec3& camera)
	{
		clock += dt;
		flash *= std::exp(-realDt * 9.0f); // A slow motion must not hang in the white.
		flash = flash < 0.002f ? 0.0f : flash;

		if (!director)
		{
			return;
		}

		air->Warps.clear();
		air->Time += dt;
		// The director lists its own volumes anew each time; ours come after.
		director->Update(dt, F3(camera));

		if (dt > 0.0f && fireworks > 0.0f)
		{
			fireworks -= dt;
			nextRocket -= dt;

			if (nextRocket <= 0.0f)
			{
				// Over the far stand, where the camera sees them.
				nextRocket = 0.22f + 0.25f * glm::fract(static_cast<float>(seed) * 0.618f);
				const float x = (glm::fract(static_cast<float>(seed) * 0.414f) - 0.5f) * 1.8f * field.HalfLength;
				const float y = 11.0f + 6.0f * glm::fract(static_cast<float>(seed) * 0.732f);
				const glm::vec3 color = seed % 2 == 0 ? Accent(party) : glm::mix(kits[static_cast<std::size_t>(party & 1)], glm::vec3(1.0f), 0.3f);
				Engine::SimpleParticle p;
				p.Hint = Engine::ParticleHint::Spark;
				p.Color = { color.r, color.g, color.b, 1.0f };
				p.Size = 0.12f;
				p.Velocity = { 0.0f, 7.0f, 0.0f };
				p.Spread = Pi;
				p.SpeedVariance = 0.18f;
				p.Lifetime = 1.3f;
				p.Gravity = { 0.0f, -3.4f, 0.0f };
				p.Drag = 1.1f;
				p.Count = 90;
				p.Emissive = 3.4f;
				Send(p, { x, y, -field.HalfWidth - 9.0f });
			}
		}

		Ball(view, dt);
		Players(view, dt);
		Hazards(view, dt);

		for (Blow& blow : blows)
		{
			constexpr float Life = 0.34f;
			blow.Age += dt;
			const float t = Saturate(blow.Age / Life);
			const float grown = 1.0f - (1.0f - t) * (1.0f - t);
			Engine::PyroVolumes::Volume fire;
			fire.Kind = Engine::PyroVolumes::Type::Fireball;
			fire.Position = F3(blow.At);
			fire.Radius = blow.Radius * (0.45f + 0.55f * grown);
			fire.Age = 0.05f + 0.33f * t; // Older, it would be smoke.
			fire.Tint = F3(blow.Color);
			fire.TintMix = 0.85f;
			fire.Intensity = 1.1f * (1.0f - t);
			fire.Density = (1.0f - t) * (1.0f - t);
			fire.Seed = blow.At.x + blow.At.z;
			pyro->Volumes.push_back(fire);
			Engine::PyroVolumes::Volume wave;
			wave.Kind = Engine::PyroVolumes::Type::Shockwave;
			wave.Position = fire.Position;
			wave.Radius = blow.Radius * (0.5f + 3.2f * grown);
			wave.Age = t;
			wave.Distortion = 0.8f;
			pyro->Volumes.push_back(wave);
		}

		std::erase_if(blows, [](const Blow& blow) { return blow.Age >= 0.34f; });

		if (pyro->Volumes.size() > Engine::PyroVolumes::MaxVolumes)
		{
			pyro->Volumes.resize(Engine::PyroVolumes::MaxVolumes);
		}

		// Streaks over the picture, each from its place in the world.
		auto& list = settings->Fx.Sparks;
		list.clear();

		for (Burst& burst : bursts)
		{
			burst.Age += dt;
			burst.At += burst.Carry * dt;
		}

		std::erase_if(bursts, [](const Burst& burst) { return burst.Age >= burst.Life; });

		for (const Burst& burst : bursts)
		{
			Engine::RenderSettings::ScreenSparkBurst spark;
			spark.World = F3(burst.At);
			spark.Age = burst.Age;
			spark.Lifetime = burst.Life;
			spark.Count = static_cast<std::uint32_t>(std::clamp(16.0f + 16.0f * burst.Amount, 14.0f, 40.0f));
			spark.Speed = 0.42f + 0.22f * std::min(burst.Amount, 1.6f);
			spark.Gravity = 0.5f;
			spark.Direction = 90.0f;
			spark.Spread = 360.0f;
			spark.Width = 1.0f + 0.5f * std::min(burst.Amount, 1.6f);
			spark.Strength = 1.3f;
			spark.ColorStart = F3(glm::mix(burst.Color, glm::vec3(1.0f), 0.4f));
			spark.ColorEnd = F3(burst.Color);
			spark.Seed = burst.Seed;
			list.push_back(spark);
		}
	}

} // namespace SuperStrikers
