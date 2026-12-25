#include "Tools/Bake/Bake.h"

#include "Cast/ManCatMoves.h"
#include "Engine/Math/Easing.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <initializer_list>
#include <numbers>
#include <utility>

// Draws the first version of every file in Assets/Animations. One that was changed in the editor since is
// no longer this code's.
namespace ManCat::Bake
{

	namespace
	{

		// As ManCat::Pose and Clip, but in the degrees they are drawn with: turns of more than half
		// a circle stay what they are.
		struct Pose
		{
			std::array<glm::vec3, JointCount> Rotation{};
			glm::vec3 Offset{ 0.0f };
		};

		struct Clip
		{
			float Duration = 0.5f;
			float Impact = 0.0f;
			std::vector<std::pair<float, Pose>> Keys;
		};

		glm::vec3 Euler(float x, float y, float z) { return { x, y, z }; }

		Pose MakePose(std::initializer_list<JointAngles> angles, const glm::vec3& offset = glm::vec3(0.0f))
		{
			Pose pose;
			pose.Rotation[ArmL] = Euler(4, 0, -7);
			pose.Rotation[ArmR] = Euler(4, 0, 7);
			pose.Rotation[ForearmL] = Euler(14, 0, 0);
			pose.Rotation[ForearmR] = Euler(14, 0, 0);
			pose.Rotation[ThighL] = Euler(0, 0, -2);
			pose.Rotation[ThighR] = Euler(0, 0, 2);
			pose.Rotation[Tail1] = Euler(-10, 0, 0);
			pose.Rotation[Tail2] = Euler(-30, 0, 0);
			pose.Rotation[Tail3] = Euler(-30, 0, 0);
			pose.Rotation[Tail4] = Euler(-25, 0, 0);

			for (const auto& a : angles)
			{
				pose.Rotation[a.Which] = Euler(a.X, a.Y, a.Z);
			}

			pose.Offset = offset;
			return pose;
		}

		Pose Guard()
		{
			return MakePose({ { ThighL, 22, 10, -4 }, { ShinL, -32, 0, 0 }, { ThighR, -6, -8, 4 }, { ShinR, -24, 0, 0 }, { FootL, 8, 0, 0 },
								{ Spine, -8, 6, 0 }, { Chest, -4, 12, 0 }, { ArmL, 58, 0, 12 }, { ForearmL, 104, 0, 0 }, { ArmR, 46, 0, -14 },
								{ ForearmR, 112, 0, 0 }, { Head, 10, -16, 0 }, { Neck, 0, -6, 0 } },
				{ 0.0f, -0.07f, 0.0f });
		}

		Pose With(Pose pose, std::initializer_list<JointAngles> angles, glm::vec3 offset = glm::vec3(1e9f))
		{
			for (const auto& a : angles)
			{
				pose.Rotation[a.Which] = Euler(a.X, a.Y, a.Z);
			}

			if (offset.x < 1e8f)
			{
				pose.Offset = offset;
			}

			return pose;
		}

		Clip Strike(float duration, float impact, const Pose& chamber, const Pose& extended, const Pose& from)
		{
			Clip clip;
			clip.Duration = duration;
			clip.Impact = impact;
			clip.Keys = { { 0.0f, from }, { impact * 0.55f, chamber }, { impact, extended }, { impact + 0.07f, extended }, { duration, Guard() } };
			return clip;
		}

		std::array<Clip, static_cast<std::size_t>(ClipId::Count)> BuildClips()
		{
			std::array<Clip, static_cast<std::size_t>(ClipId::Count)> clips;
			const Pose guard = Guard();
			const auto set = [&](ClipId id, Clip clip) { clips[static_cast<std::size_t>(id)] = std::move(clip); };

			set(ClipId::JabL, Strike(0.34f, 0.13f, With(guard, { { ArmL, 40, 0, 6 }, { ForearmL, 120, 0, 0 }, { Chest, -4, 0, 0 } }),
								  With(guard, { { Chest, -6, -24, 0 }, { Spine, -10, -8, 0 }, { ArmL, 88, 0, 6 }, { ForearmL, 6, 0, 0 } },
									  { 0.0f, -0.08f, -0.08f }),
								  guard));
			set(ClipId::CrossR, Strike(0.36f, 0.14f, With(guard, { { Chest, -4, -14, 0 }, { ArmR, 30, 0, -10 }, { ForearmR, 120, 0, 0 } }),
									 With(guard, { { Chest, -8, 34, 0 }, { Spine, -10, 12, 0 }, { ArmR, 88, 0, -4 }, { ForearmR, 4, 0, 0 },
													 { ThighR, -18, 0, 0 }, { ShinR, -10, 0, 0 } },
										 { 0.0f, -0.09f, -0.1f }),
									 guard));
			set(ClipId::HookL, Strike(0.38f, 0.15f, With(guard, { { Chest, 0, 20, 0 }, { ArmL, 40, 0, -50 }, { ForearmL, 90, 0, 0 } }),
									With(guard, { { Chest, -6, -40, 0 }, { Spine, -8, -14, 0 }, { ArmL, 80, -20, -60 }, { ForearmL, 80, 0, 0 },
													{ Head, 4, 20, 0 } },
										{ 0.0f, -0.1f, -0.06f }),
									guard));
			set(ClipId::UppercutR, Strike(0.42f, 0.17f,
									   With(guard, { { Spine, -18, 8, 0 }, { Chest, -10, -10, 0 }, { ArmR, 10, 0, -8 }, { ForearmR, 125, 0, 0 } },
										   { 0.0f, -0.17f, 0.0f }),
									   With(guard, { { Spine, 8, 14, 0 }, { Chest, 8, 26, 0 }, { ArmR, 150, 0, -12 }, { ForearmR, 40, 0, 0 },
													   { Head, 14, 0, 0 }, { ThighR, -10, 0, 0 }, { ShinR, -5, 0, 0 } },
										   { 0.0f, 0.03f, -0.06f }),
									   guard));
			set(ClipId::FrontKickR, Strike(0.44f, 0.18f,
										With(guard, { { ThighR, 95, 0, 0 }, { ShinR, -105, 0, 0 }, { ThighL, 8, 0, 0 }, { ShinL, -16, 0, 0 } },
											{ 0.0f, -0.04f, 0.0f }),
										With(guard, { { ThighR, 98, 0, 0 }, { ShinR, -4, 0, 0 }, { FootR, -25, 0, 0 }, { Spine, 14, 0, 0 },
														{ ThighL, 4, 0, 0 }, { ShinL, -10, 0, 0 }, { ArmL, 40, 0, 30 }, { ArmR, 20, 0, -30 } },
											{ 0.0f, -0.02f, 0.05f }),
										guard));
			set(ClipId::RoundhouseL, Strike(0.48f, 0.2f,
										 With(guard, { { Pelvis, 0, -40, 0 }, { ThighL, 60, 0, -40 }, { ShinL, -100, 0, 0 } }, { 0.0f, -0.03f, 0.0f }),
										 With(guard, { { Pelvis, 0, -80, 0 }, { ThighL, 30, 0, -88 }, { ShinL, -8, 0, 0 }, { Spine, 0, 20, 18 },
														 { ThighR, 0, 0, -6 }, { ShinR, -10, 0, 0 }, { ArmR, 30, 0, 40 }, { ArmL, 30, 0, 10 } },
											 { 0.0f, 0.0f, 0.0f }),
										 guard));
			set(ClipId::KneeR, Strike(0.4f, 0.16f, With(guard, { { Chest, -10, 0, 0 }, { ArmL, 90, 0, 14 }, { ForearmL, 70, 0, 0 }, { ArmR, 90, 0, -14 }, { ForearmR, 70, 0, 0 } }),
									With(guard, { { ThighR, 115, 0, 0 }, { ShinR, -125, 0, 0 }, { Chest, -22, 0, 0 }, { Spine, -14, 0, 0 },
													{ ArmL, 70, 0, 18 }, { ForearmL, 50, 0, 0 }, { ArmR, 70, 0, -18 }, { ForearmR, 50, 0, 0 } },
										{ 0.0f, 0.02f, -0.1f }),
									guard));
			set(ClipId::ElbowL, Strike(0.36f, 0.15f, With(guard, { { Chest, 0, 20, 0 }, { ArmL, 30, 0, -40 }, { ForearmL, 140, 0, 0 } }),
									 With(guard, { { Chest, -8, -42, 0 }, { Spine, -6, -14, 0 }, { ArmL, 70, -10, -65 }, { ForearmL, 150, 0, 0 } },
										 { 0.0f, -0.1f, -0.08f }),
									 guard));

			{
				Clip whip;
				whip.Duration = 0.5f;
				whip.Impact = 0.22f;
				const Pose a = With(guard, { { Pelvis, 0, -120, 0 }, { Spine, -10, 0, 0 } }, { 0.0f, -0.12f, 0.0f });
				const Pose b = With(guard, { { Pelvis, 0, -240, 0 }, { Spine, -14, 0, 0 }, { ArmL, 20, 0, -50 }, { ArmR, 20, 0, 50 } }, { 0.0f, -0.18f, 0.0f });
				const Pose c = With(guard, { { Pelvis, 0, -360, 0 } });
				whip.Keys = { { 0.0f, guard }, { 0.12f, a }, { 0.22f, b }, { 0.34f, c }, { 0.5f, guard } };
				set(ClipId::TailWhip, whip);
			}

			{
				Clip fly;
				fly.Duration = 0.62f;
				fly.Impact = 0.3f;
				const Pose leap = With(guard, { { ThighR, 60, 0, 0 }, { ShinR, -90, 0, 0 }, { ThighL, -10, 0, 0 }, { ShinL, -100, 0, 0 }, { Spine, 4, 0, 0 },
												  { ArmL, -30, 0, -30 }, { ArmR, -40, 0, 30 } },
					{ 0.0f, 0.35f, 0.0f });
				const Pose kick = With(guard, { { ThighR, 88, 0, 0 }, { ShinR, 0, 0, 0 }, { FootR, -30, 0, 0 }, { ThighL, -24, 0, 0 }, { ShinL, -105, 0, 0 },
												  { Spine, 18, 0, 0 }, { ArmL, -35, 0, -40 }, { ArmR, -45, 0, 40 } },
					{ 0.0f, 0.25f, 0.0f });
				fly.Keys = { { 0.0f, guard }, { 0.16f, leap }, { 0.3f, kick }, { 0.4f, kick }, { 0.62f, guard } };
				set(ClipId::FlyingKick, fly);
			}

			set(ClipId::BackfistR, Strike(0.4f, 0.16f, With(guard, { { Chest, 0, 30, 0 }, { ArmR, 50, 0, -30 }, { ForearmR, 130, 0, 0 } }),
									   With(guard, { { Chest, -4, -55, 0 }, { Spine, 0, -20, 0 }, { ArmR, 20, 0, 88 }, { ForearmR, 12, 0, 0 },
													   { Head, 0, -40, 0 } },
										   { 0.0f, -0.08f, 0.0f }),
									   guard));

			{
				Clip drop;
				drop.Duration = 0.6f;
				drop.Impact = 0.26f;
				const Pose air = With(guard, { { Pelvis, 50, 0, 0 }, { ThighL, 80, 0, 0 }, { ShinL, -20, 0, 0 }, { ThighR, 85, 0, 0 }, { ShinR, -10, 0, 0 },
												 { ArmL, -40, 0, -50 }, { ArmR, -40, 0, 50 } },
					{ 0.0f, 0.3f, 0.0f });
				drop.Keys = { { 0.0f, guard }, { 0.14f, air }, { 0.32f, air }, { 0.6f, guard } };
				set(ClipId::DropKick, drop);
			}

			{
				Clip counter;
				counter.Duration = 0.5f;
				counter.Impact = 0.22f;
				const Pose block = With(guard, { { ArmL, 95, 0, 25 }, { ForearmL, 95, 0, 0 }, { Chest, -2, -24, 0 }, { Head, 4, 10, 0 } });
				const Pose hit = With(guard, { { ArmL, 70, 0, 20 }, { ForearmL, 60, 0, 0 }, { Chest, -10, 38, 0 }, { Spine, -10, 12, 0 },
												 { ArmR, 90, 0, -2 }, { ForearmR, 2, 0, 0 } },
					{ 0.0f, -0.1f, -0.06f });
				counter.Keys = { { 0.0f, guard }, { 0.06f, block }, { 0.14f, block }, { 0.22f, hit }, { 0.3f, hit }, { 0.5f, guard } };
				set(ClipId::Counter, counter);
			}

			{
				Clip stun;
				stun.Duration = 0.5f;
				stun.Impact = 0.18f;
				const Pose wind = With(guard, { { Chest, 0, 40, 0 }, { ArmR, 30, 0, -20 }, { ForearmR, 40, 0, 0 }, { ArmL, 20, 0, -30 } });
				const Pose sweep = With(guard, { { Chest, -6, -50, 0 }, { Spine, 0, -14, 0 }, { ArmR, 80, 0, 85 }, { ForearmR, 10, 0, 0 }, { ArmL, 30, 0, -60 } },
					{ 0.0f, -0.1f, 0.0f });
				stun.Keys = { { 0.0f, guard }, { 0.08f, wind }, { 0.18f, sweep }, { 0.28f, sweep }, { 0.5f, guard } };
				set(ClipId::CapeStun, stun);
			}

			{
				Clip pound;
				pound.Duration = 0.7f;
				pound.Impact = 0.36f;
				const Pose kneel = With(guard, { { ThighL, 95, 0, -10 }, { ShinL, -110, 0, 0 }, { ThighR, 30, 0, 8 }, { ShinR, -135, 0, 0 }, { FootR, 40, 0, 0 },
												   { Spine, -28, 0, 0 }, { Chest, -14, 0, 0 }, { ArmR, 160, 0, -10 }, { ForearmR, 40, 0, 0 } },
					{ 0.0f, -0.46f, -0.05f });
				const Pose punch = With(kneel, { { ArmR, 25, 0, -6 }, { ForearmR, 0, 0, 0 }, { Spine, -40, 0, 0 }, { Head, -20, 0, 0 } });
				pound.Keys = { { 0.0f, guard }, { 0.2f, kneel }, { 0.36f, punch }, { 0.5f, punch }, { 0.7f, guard } };
				set(ClipId::GroundPound, pound);
			}

			set(ClipId::Throw, Strike(0.42f, 0.18f, With(guard, { { ArmR, 165, 0, -10 }, { ForearmR, 70, 0, 0 }, { Chest, 4, -20, 0 } }),
									With(guard, { { ArmR, 75, 0, -4 }, { ForearmR, 10, 0, 0 }, { Chest, -8, 30, 0 }, { Spine, -6, 10, 0 } }), guard));
			set(ClipId::Fire, Strike(0.4f, 0.1f, With(guard, { { ArmR, 70, 0, -4 }, { ForearmR, 30, 0, 0 } }),
								   With(guard, { { ArmR, 92, 0, -2 }, { ForearmR, 0, 0, 0 }, { Chest, -2, 22, 0 } }), guard));

			{
				Clip hit;
				hit.Duration = 0.45f;
				hit.Impact = 0.0f;
				const Pose recoil = With(guard, { { Spine, 18, 0, 6 }, { Chest, 14, -10, 0 }, { Head, 24, 18, 0 }, { ArmL, 20, 0, -40 }, { ArmR, 20, 0, 40 },
													{ ForearmL, 40, 0, 0 }, { ForearmR, 40, 0, 0 } },
					{ 0.0f, -0.05f, 0.12f });
				hit.Keys = { { 0.0f, guard }, { 0.07f, recoil }, { 0.2f, recoil }, { 0.45f, guard } };
				set(ClipId::Hit, hit);
			}

			{
				Clip crit = clips[static_cast<std::size_t>(ClipId::UppercutR)];
				crit.Keys[2].second.Offset.y += 0.12f;
				crit.Keys[2].second.Rotation[ThighL] = Euler(30, 0, 0);
				crit.Keys[2].second.Rotation[ShinL] = Euler(-70, 0, 0);
				set(ClipId::Crit, crit);
			}

			{
				Clip spin;
				spin.Duration = 0.6f;
				spin.Impact = 0.3f;
				const Pose a = With(guard, { { Pelvis, 0, -130, 0 }, { ThighR, 40, 0, 30 }, { ShinR, -60, 0, 0 } }, { 0.0f, 0.15f, 0.0f });
				const Pose b = With(guard, { { Pelvis, 0, -250, 0 }, { ThighR, 70, 0, 80 }, { ShinR, -4, 0, 0 }, { Spine, 0, 0, -20 }, { ArmL, 30, 0, -60 },
											   { ArmR, 20, 0, 30 } },
					{ 0.0f, 0.3f, 0.0f });
				const Pose c = With(guard, { { Pelvis, 0, -360, 0 } });
				spin.Keys = { { 0.0f, guard }, { 0.16f, a }, { 0.3f, b }, { 0.42f, c }, { 0.6f, guard } };
				set(ClipId::SpinKick, spin);
			}

			{
				Clip flip;
				flip.Duration = 0.6f;
				const Pose tuck = MakePose({ { ThighL, 110, 0, 0 }, { ShinL, -125, 0, 0 }, { ThighR, 110, 0, 0 }, { ShinR, -125, 0, 0 }, { ArmL, 40, 0, -20 },
					{ ArmR, 40, 0, 20 }, { ForearmL, 90, 0, 0 }, { ForearmR, 90, 0, 0 }, { Spine, -20, 0, 0 } });
				flip.Keys = { { 0.0f, guard }, { 0.12f, With(tuck, { { Pelvis, -100, 0, 0 } }, { 0.0f, 0.5f, 0.0f }) },
					{ 0.26f, With(tuck, { { Pelvis, -210, 0, 0 } }, { 0.0f, 0.8f, 0.0f }) },
					{ 0.42f, With(tuck, { { Pelvis, -320, 0, 0 } }, { 0.0f, 0.45f, 0.0f }) }, { 0.6f, guard } };
				set(ClipId::Flip, flip);
			}

			{
				Clip up;
				up.Duration = 0.9f;
				const Pose kneel = With(guard, { { ThighL, 95, 0, -10 }, { ShinL, -110, 0, 0 }, { ThighR, 30, 0, 8 }, { ShinR, -135, 0, 0 },
												   { Spine, -30, 0, 0 }, { ArmL, 30, 0, -20 }, { ArmR, 40, 0, 20 } },
					{ 0.0f, -0.48f, 0.0f });
				up.Keys = { { 0.0f, kneel }, { 0.45f, kneel }, { 0.9f, guard } };
				set(ClipId::GetUp, up);
			}

			{
				Clip windup;
				windup.Duration = 0.7f;
				const Pose raised = With(guard, { { ArmR, 168, 0, -16 }, { ForearmR, 40, 0, 0 }, { ArmL, 160, 0, 18 }, { ForearmL, 40, 0, 0 }, { HandR, 20, 0, 0 },
													{ Spine, 14, 0, 0 }, { Chest, 6, 20, 0 } },
					{ 0.0f, -0.05f, 0.05f });
				windup.Keys = { { 0.0f, guard }, { 0.35f, raised }, { 0.7f, raised } };
				set(ClipId::BatWindup, windup);
				Clip swing;
				swing.Duration = 0.55f;
				swing.Impact = 0.12f;
				const Pose down = With(guard, { { ArmR, 62, 0, -10 }, { ForearmR, 0, 0, 0 }, { ArmL, 58, 0, 14 }, { ForearmL, 6, 0, 0 }, { HandR, -60, 0, 0 },
												  { Spine, -26, 0, 0 }, { Chest, -12, -10, 0 } },
					{ 0.0f, -0.12f, -0.12f });
				// Over and through: down onto the target and on past it, the body folding after it.
				const Pose mid = With(guard, { { ArmR, 125, 0, -14 }, { ForearmR, 10, 0, 0 }, { ArmL, 118, 0, 16 }, { ForearmL, 14, 0, 0 }, { HandR, -20, 0, 0 },
												 { Spine, -6, 0, 0 }, { Chest, -2, 4, 0 } },
					{ 0.0f, -0.08f, -0.06f });
				const Pose through = With(guard, { { ArmR, 28, 0, -6 }, { ForearmR, 0, 0, 0 }, { ArmL, 26, 0, 10 }, { ForearmL, 6, 0, 0 }, { HandR, -70, 0, 0 },
													 { Spine, -34, 0, 0 }, { Chest, -16, -22, 0 }, { ThighL, 44, 0, -4 }, { ShinL, -44, 0, 0 } },
					{ 0.0f, -0.18f, -0.18f });
				swing.Duration = 0.65f;
				swing.Keys = { { 0.0f, raised }, { 0.07f, mid }, { 0.12f, down }, { 0.22f, through }, { 0.38f, through }, { 0.65f, guard } };
				set(ClipId::BatSwing, swing);
			}

			{
				// A street punch: weight rocks back and the shoulder turns away to load it, then a
				// step in, the hips drive round, the fist snaps out past the target, recoils.
				Clip windup;
				windup.Duration = 0.6f;
				const Pose load = With(guard, { { ArmR, -10, 0, -16 }, { ForearmR, 118, 0, 0 }, { Chest, 2, -22, 0 }, { Spine, 4, -8, 0 }, { Head, 14, -8, 0 },
												  { ThighL, 18, 10, -4 }, { ThighR, 4, -8, 4 }, { ShinR, -34, 0, 0 } },
					{ 0.0f, -0.1f, 0.05f });
				const Pose cocked = With(guard, { { ArmR, -32, 0, -16 }, { ForearmR, 122, 0, 0 }, { ArmL, 72, 0, 14 }, { Chest, 4, -38, 0 }, { Spine, 6, -14, 0 },
													{ Head, 16, 10, 0 }, { ThighL, 26, 10, -4 }, { ShinL, -38, 0, 0 }, { ThighR, 8, -8, 4 }, { ShinR, -40, 0, 0 } },
					{ 0.0f, -0.13f, 0.08f });
				windup.Keys = { { 0.0f, guard }, { 0.2f, load }, { 0.45f, cocked }, { 0.6f, cocked } };
				set(ClipId::PunchWindup, windup);
				Clip punch;
				punch.Duration = 0.6f;
				punch.Impact = 0.13f;
				const Pose drive = With(guard, { { ArmR, 40, 0, -10 }, { ForearmR, 70, 0, 0 }, { ArmL, 60, 0, 18 }, { Chest, -6, 6, 0 }, { Spine, -6, 4, 0 },
												   { ThighL, 34, 6, -4 }, { ShinL, -30, 0, 0 }, { ThighR, -10, -6, 4 }, { ShinR, -20, 0, 0 } },
					{ 0.0f, -0.1f, -0.06f });
				const Pose extended = With(guard, { { Chest, -12, 40, 0 }, { Spine, -12, 16, 0 }, { ArmR, 90, 0, -4 }, { ForearmR, 0, 0, 0 }, { ArmL, 50, 0, 24 },
													  { ForearmL, 120, 0, 0 }, { Head, 6, -18, 0 }, { ThighL, 40, 4, -4 }, { ShinL, -36, 0, 0 }, { ThighR, -22, -4, 4 },
													  { ShinR, -8, 0, 0 }, { FootR, 22, 0, 0 } },
					{ 0.0f, -0.12f, -0.2f });
				const Pose past = With(extended, { { Chest, -14, 48, 0 }, { Spine, -14, 20, 0 }, { ArmR, 86, 6, -2 } }, { 0.0f, -0.13f, -0.24f });
				const Pose recoil = With(guard, { { ArmR, 60, 0, -12 }, { ForearmR, 90, 0, 0 }, { Chest, -6, 14, 0 }, { ThighL, 28, 8, -4 } },
					{ 0.0f, -0.09f, -0.1f });
				punch.Keys = { { 0.0f, cocked }, { 0.065f, drive }, { 0.13f, extended }, { 0.2f, past }, { 0.36f, recoil }, { 0.6f, guard } };
				set(ClipId::Punch, punch);
			}

			{
				Clip lift;
				lift.Duration = 0.6f;
				const Pose bend = With(guard, { { Spine, -45, 0, 0 }, { Chest, -20, 0, 0 }, { ArmL, 70, 0, -10 }, { ArmR, 70, 0, 10 } }, { 0.0f, -0.25f, 0.0f });
				const Pose up = With(guard, { { ArmL, 165, 0, 25 }, { ForearmL, 30, 0, 0 }, { ArmR, 165, 0, -25 }, { ForearmR, 30, 0, 0 }, { Spine, 10, 0, 0 } });
				lift.Keys = { { 0.0f, guard }, { 0.25f, bend }, { 0.6f, up } };
				set(ClipId::ChairLift, lift);
				Clip throwing;
				throwing.Duration = 0.55f;
				throwing.Impact = 0.15f;
				const Pose out = With(guard, { { ArmL, 75, 0, 10 }, { ForearmL, 10, 0, 0 }, { ArmR, 75, 0, -10 }, { ForearmR, 10, 0, 0 }, { Spine, -24, 0, 0 } },
					{ 0.0f, -0.05f, -0.1f });
				throwing.Keys = { { 0.0f, up }, { 0.15f, out }, { 0.3f, out }, { 0.55f, guard } };
				set(ClipId::ChairThrow, throwing);
			}

			{
				Clip windup;
				windup.Duration = 0.45f;
				const Pose low = With(guard, { { ArmR, 30, 0, -10 }, { ForearmR, 125, 0, 0 }, { ArmL, 80, 0, 20 }, { ForearmL, 20, 0, 0 }, { ThighL, 45, 0, -6 },
												 { ShinL, -60, 0, 0 }, { ThighR, -10, 0, 6 }, { ShinR, -40, 0, 0 }, { Chest, -6, -30, 0 } },
					{ 0.0f, -0.18f, 0.0f });
				windup.Keys = { { 0.0f, guard }, { 0.2f, low }, { 0.45f, low } };
				set(ClipId::NinjaWindup, windup);
				set(ClipId::NinjaStrike, Strike(0.4f, 0.09f, low,
											With(guard, { { ArmR, 92, 0, -2 }, { ForearmR, 0, 0, 0 }, { HandR, -40, 0, 0 }, { Chest, -10, 40, 0 },
															{ ThighR, -25, 0, 0 }, { ThighL, 50, 0, 0 }, { ShinL, -50, 0, 0 } },
												{ 0.0f, -0.15f, -0.2f }),
											low));
			}

			{
				Clip block;
				block.Duration = 0.4f;
				const Pose cross = With(guard, { { ArmL, 92, 0, 28 }, { ForearmL, 112, 0, 0 }, { ArmR, 92, 0, -28 }, { ForearmR, 112, 0, 0 }, { Spine, -6, 0, 0 } },
					{ 0.0f, -0.1f, 0.06f });
				block.Keys = { { 0.0f, guard }, { 0.06f, cross }, { 0.25f, cross }, { 0.4f, guard } };
				set(ClipId::Block, block);
			}

			{
				Clip taunt;
				taunt.Duration = 1.1f;
				const Pose point = With(guard, { { ArmR, 100, 0, -6 }, { ForearmR, 0, 0, 0 }, { Head, 14, 0, 0 }, { Chest, 8, 20, 0 } });
				taunt.Keys = { { 0.0f, guard }, { 0.25f, point }, { 0.8f, point }, { 1.1f, guard } };
				set(ClipId::Taunt, taunt);
			}

			// --- More blows -------------------------------------------------------------------

			// A hammer fist: the arm up over the head, then down onto the collarbone.
			set(ClipId::HammerfistR, Strike(0.46f, 0.19f,
										 With(guard, { { ArmR, 168, 0, -12 }, { ForearmR, 70, 0, 0 }, { Spine, 10, -6, 0 }, { Chest, 6, -18, 0 },
														 { ArmL, 60, 0, 20 }, { ForearmL, 90, 0, 0 } },
											 { 0.0f, 0.02f, 0.04f }),
										 With(guard, { { ArmR, 58, 0, -6 }, { ForearmR, 12, 0, 0 }, { HandR, -30, 0, 0 }, { Spine, -24, 10, 0 },
														 { Chest, -14, 22, 0 }, { ThighL, 42, 0, -4 }, { ShinL, -42, 0, 0 }, { ThighR, -16, 0, 4 },
														 { ArmL, 30, 0, 26 }, { ForearmL, 60, 0, 0 } },
											 { 0.0f, -0.17f, -0.12f }),
										 guard));
			// A side kick: knee to the chest, the hips turn side on, the heel driven out.
			set(ClipId::SideKickL, Strike(0.5f, 0.21f,
									   With(guard, { { Pelvis, 0, -50, 0 }, { ThighL, 100, 0, -30 }, { ShinL, -130, 0, 0 }, { Chest, 0, 30, 0 },
													   { ThighR, 6, 0, 4 }, { ShinR, -18, 0, 0 } },
										   { 0.0f, -0.04f, 0.0f }),
									   With(guard, { { Pelvis, 0, -85, 0 }, { ThighL, 14, 0, -82 }, { ShinL, -4, 0, 0 }, { FootL, -18, 0, 0 },
													   { Spine, 0, 26, -26 }, { Chest, 0, 34, -10 }, { Head, 0, 30, 14 }, { ThighR, 0, 0, 8 },
													   { ShinR, -14, 0, 0 }, { ArmL, 40, 0, -20 }, { ArmR, 20, 0, 50 } },
										   { 0.04f, -0.02f, 0.0f }),
									   guard));
			{
				// An axe kick: the leg swung up straight past the head and chopped down.
				Clip axe;
				axe.Duration = 0.58f;
				axe.Impact = 0.26f;
				const Pose up = With(guard, { { ThighR, 155, 0, 14 }, { ShinR, -8, 0, 0 }, { FootR, -10, 0, 0 }, { Spine, 14, 0, 0 }, { Chest, 6, 0, 0 },
												{ ThighL, 4, 0, -4 }, { ShinL, -8, 0, 0 }, { ArmL, 40, 0, -40 }, { ArmR, 30, 0, 50 } },
					{ 0.0f, 0.05f, 0.06f });
				const Pose chop = With(guard, { { ThighR, 46, 0, 4 }, { ShinR, -6, 0, 0 }, { FootR, -30, 0, 0 }, { Spine, -20, 0, 0 }, { Chest, -10, 0, 0 },
												  { ThighL, 10, 0, -4 }, { ShinL, -24, 0, 0 }, { ArmL, 50, 0, -24 }, { ArmR, 40, 0, 30 } },
					{ 0.0f, -0.1f, -0.06f });
				axe.Keys = { { 0.0f, guard }, { 0.16f, up }, { 0.26f, chop }, { 0.34f, chop }, { 0.58f, guard } };
				set(ClipId::AxeKickR, axe);
			}
			// A hook to the ribs: dipped low, the hips turning the fist round into the body.
			set(ClipId::BodyHookR, Strike(0.4f, 0.16f,
									   With(guard, { { Chest, 0, -22, 0 }, { Spine, -10, -8, 0 }, { ArmR, 28, 0, 30 }, { ForearmR, 100, 0, 0 } },
										   { 0.0f, -0.16f, 0.0f }),
									   With(guard, { { Spine, -18, 22, 0 }, { Chest, -10, 32, 0 }, { ArmR, 52, 28, 60 }, { ForearmR, 88, 0, 0 },
													   { ThighL, 36, 0, -6 }, { ShinL, -50, 0, 0 }, { ThighR, -6, 0, 6 }, { ShinR, -40, 0, 0 },
													   { Head, 6, -16, 0 } },
										   { 0.0f, -0.22f, -0.1f }),
									   guard));
			// A headbutt: both hands take him by the collar, the head snaps forward.
			set(ClipId::Headbutt, Strike(0.44f, 0.18f,
									  With(guard, { { Spine, 16, 0, 0 }, { Chest, 8, 0, 0 }, { Neck, 10, 0, 0 }, { Head, 22, 0, 0 }, { ArmL, 82, 0, 12 },
													  { ForearmL, 40, 0, 0 }, { ArmR, 82, 0, -12 }, { ForearmR, 40, 0, 0 } },
										  { 0.0f, 0.0f, 0.06f }),
									  With(guard, { { Spine, -26, 0, 0 }, { Chest, -16, 0, 0 }, { Neck, -14, 0, 0 }, { Head, -26, 0, 0 },
													  { ArmL, 70, 0, 8 }, { ForearmL, 70, 0, 0 }, { ArmR, 70, 0, -8 }, { ForearmR, 70, 0, 0 },
													  { ThighL, 30, 0, -4 }, { ShinL, -30, 0, 0 } },
										  { 0.0f, -0.06f, -0.2f }),
									  guard));
			{
				// A leg sweep: down on one knee, the other leg scything round at the ankles.
				Clip sweep;
				sweep.Duration = 0.6f;
				sweep.Impact = 0.25f;
				const Pose crouch = With(guard, { { ThighR, 115, 0, 10 }, { ShinR, -145, 0, 0 }, { FootR, 30, 0, 0 }, { ThighL, 40, 0, -50 }, { ShinL, -30, 0, 0 },
													{ Spine, -30, 0, 0 }, { ArmL, 40, 0, -30 }, { ArmR, 50, 0, 20 }, { ForearmR, 30, 0, 0 } },
					{ 0.0f, -0.52f, 0.0f });
				const Pose round = With(crouch, { { Pelvis, 0, -150, 0 }, { ThighL, 6, 0, -84 }, { ShinL, -4, 0, 0 } }, { 0.0f, -0.58f, 0.0f });
				const Pose done = With(crouch, { { Pelvis, 0, -300, 0 }, { ThighL, 20, 0, -70 } }, { 0.0f, -0.5f, 0.0f });
				const Pose rise = With(guard, { { Pelvis, 0, -360, 0 } }, { 0.0f, -0.2f, 0.0f });
				sweep.Keys = { { 0.0f, guard }, { 0.12f, crouch }, { 0.25f, round }, { 0.36f, done }, { 0.48f, rise }, { 0.6f, guard } };
				set(ClipId::SweepL, sweep);
			}
			{
				// A flying knee: a hop, the knee driven up into his chest, the hands pulling him onto it.
				Clip knee;
				knee.Duration = 0.55f;
				knee.Impact = 0.22f;
				const Pose load = With(guard, { { ThighL, 40, 0, -4 }, { ShinL, -64, 0, 0 }, { ThighR, 30, 0, 4 }, { ShinR, -60, 0, 0 }, { Spine, -10, 0, 0 } },
					{ 0.0f, -0.16f, 0.0f });
				const Pose fly = With(guard, { { ThighL, 122, 0, -4 }, { ShinL, -132, 0, 0 }, { FootL, 20, 0, 0 }, { ThighR, -18, 0, 4 }, { ShinR, -70, 0, 0 },
												 { ArmL, 96, 0, 12 }, { ForearmL, 70, 0, 0 }, { ArmR, 96, 0, -12 }, { ForearmR, 70, 0, 0 },
												 { Chest, -16, 0, 0 }, { Spine, -10, 0, 0 } },
					{ 0.0f, 0.32f, -0.1f });
				knee.Keys = { { 0.0f, guard }, { 0.1f, load }, { 0.22f, fly }, { 0.3f, fly }, { 0.55f, guard } };
				set(ClipId::JumpKneeL, knee);
			}
			{
				// A spinning back elbow: a quick turn away and the elbow whips round into his jaw.
				Clip spin;
				spin.Duration = 0.5f;
				spin.Impact = 0.21f;
				const Pose a = With(guard, { { Pelvis, 0, -90, 0 }, { ArmR, 40, 0, -20 }, { ForearmR, 140, 0, 0 }, { Head, 0, -50, 0 } }, { 0.0f, -0.06f, 0.0f });
				const Pose b = With(guard, { { Pelvis, 0, -190, 0 }, { ArmR, 72, -10, 70 }, { ForearmR, 150, 0, 0 }, { Chest, -6, 20, 0 }, { Head, 0, 60, 0 } },
					{ 0.0f, -0.1f, 0.0f });
				const Pose c = With(guard, { { Pelvis, 0, -360, 0 } });
				spin.Keys = { { 0.0f, guard }, { 0.1f, a }, { 0.21f, b }, { 0.3f, b }, { 0.5f, c } };
				set(ClipId::SpinElbowR, spin);
			}
			// A haymaker: wound right back, the whole body thrown round behind the fist.
			set(ClipId::Haymaker, Strike(0.54f, 0.23f,
									  With(guard, { { Chest, 4, -46, 0 }, { Spine, 6, -16, 0 }, { ArmR, -30, 0, -62 }, { ForearmR, 100, 0, 0 },
													  { ArmL, 70, 0, 20 }, { ThighR, 10, -8, 4 }, { ShinR, -40, 0, 0 } },
										  { 0.0f, -0.06f, 0.08f }),
									  With(guard, { { Chest, -12, 56, 0 }, { Spine, -14, 22, 0 }, { ArmR, 94, 0, -22 }, { ForearmR, 16, 0, 0 },
													  { ArmL, 30, 0, 30 }, { ForearmL, 90, 0, 0 }, { ThighL, 46, 0, -4 }, { ShinL, -40, 0, 0 },
													  { ThighR, -26, 0, 4 }, { ShinR, -8, 0, 0 }, { FootR, 24, 0, 0 }, { Head, 6, -20, 0 } },
										  { 0.0f, -0.16f, -0.24f }),
									  guard));
			// Both palms driven into his chest, the wrists bent back.
			set(ClipId::DoublePalm, Strike(0.44f, 0.17f,
										With(guard, { { ArmL, 34, 0, 12 }, { ForearmL, 130, 0, 0 }, { ArmR, 34, 0, -12 }, { ForearmR, 130, 0, 0 },
														{ Spine, 6, 0, 0 } },
											{ 0.0f, -0.1f, 0.05f }),
										With(guard, { { ArmL, 88, 0, 10 }, { ForearmL, 6, 0, 0 }, { HandL, -60, 0, 0 }, { ArmR, 88, 0, -10 },
														{ ForearmR, 6, 0, 0 }, { HandR, -60, 0, 0 }, { Spine, -16, 0, 0 }, { Chest, -8, 0, 0 },
														{ ThighL, 40, 0, -4 }, { ShinL, -40, 0, 0 }, { ThighR, -20, 0, 4 } },
											{ 0.0f, -0.14f, -0.18f }),
										guard));

			// A low round kick into the thigh.
			set(ClipId::LowKickR, Strike(0.42f, 0.17f,
									  With(guard, { { Pelvis, 0, 18, 0 }, { ThighR, 40, 0, 24 }, { ShinR, -76, 0, 0 }, { ThighL, 12, 0, -4 }, { ShinL, -24, 0, 0 } },
										  { 0.0f, -0.06f, 0.0f }),
									  With(guard, { { Pelvis, 0, 46, 0 }, { ThighR, 34, 0, 52 }, { ShinR, -6, 0, 0 }, { FootR, -20, 0, 0 }, { Spine, 0, -18, 12 },
													  { Chest, 0, -14, 0 }, { ArmR, 20, 0, 44 }, { ArmL, 64, 0, -8 }, { ForearmL, 100, 0, 0 },
													  { ThighL, 14, 0, -6 }, { ShinL, -26, 0, 0 } },
										  { 0.0f, -0.06f, 0.0f }),
									  guard));
			// A push kick: the sole of the foot driven flat into his belly.
			set(ClipId::PushKickL, Strike(0.46f, 0.18f,
									   With(guard, { { ThighL, 104, 0, 0 }, { ShinL, -118, 0, 0 }, { Spine, 10, 0, 0 }, { ThighR, 8, 0, 4 }, { ShinR, -18, 0, 0 } },
										   { 0.0f, -0.03f, 0.04f }),
									   With(guard, { { ThighL, 92, 0, 0 }, { ShinL, -2, 0, 0 }, { FootL, -38, 0, 0 }, { Spine, 22, 0, 0 }, { Chest, 6, 0, 0 },
													   { ThighR, 4, 0, 4 }, { ShinR, -12, 0, 0 }, { ArmL, 30, 0, -34 }, { ArmR, 40, 0, 30 } },
										   { 0.0f, -0.02f, 0.1f }),
									   guard));
			// An elbow brought straight down, the knees dropping behind it.
			set(ClipId::ElbowDownR, Strike(0.46f, 0.19f,
										With(guard, { { ArmR, 162, 0, -20 }, { ForearmR, 150, 0, 0 }, { Spine, 8, 0, 0 }, { Chest, 4, -10, 0 } },
											{ 0.0f, 0.05f, 0.0f }),
										With(guard, { { ArmR, 72, 0, -10 }, { ForearmR, 150, 0, 0 }, { Spine, -32, 10, 0 }, { Chest, -16, 16, 0 },
														{ ThighL, 54, 0, -6 }, { ShinL, -66, 0, 0 }, { ThighR, 10, 0, 6 }, { ShinR, -50, 0, 0 },
														{ Head, -10, 0, 0 } },
											{ 0.0f, -0.26f, -0.1f }),
										guard));
			{
				// A jumping spin kick: down, up and round in the air, the back leg whipping through.
				Clip jump;
				jump.Duration = 0.7f;
				jump.Impact = 0.32f;
				const Pose crouch = With(guard, { { ThighL, 50, 0, -4 }, { ShinL, -80, 0, 0 }, { ThighR, 40, 0, 4 }, { ShinR, -76, 0, 0 }, { Spine, -12, 0, 0 } },
					{ 0.0f, -0.18f, 0.0f });
				const Pose a = With(guard, { { Pelvis, 0, -150, 0 }, { ThighL, 64, 0, -10 }, { ShinL, -104, 0, 0 }, { ThighR, 20, 0, 20 }, { ShinR, -60, 0, 0 },
											   { ArmL, 30, 0, -50 }, { ArmR, 30, 0, 50 } },
					{ 0.0f, 0.42f, 0.0f });
				const Pose b = With(guard, { { Pelvis, 0, -270, 0 }, { ThighR, 76, 0, 86 }, { ShinR, -4, 0, 0 }, { FootR, -20, 0, 0 }, { ThighL, 70, 0, -10 },
											   { ShinL, -110, 0, 0 }, { Spine, 0, 0, -22 }, { ArmL, 30, 0, -70 }, { ArmR, 20, 0, 30 } },
					{ 0.0f, 0.52f, 0.0f });
				const Pose c = With(guard, { { Pelvis, 0, -360, 0 }, { ThighL, 30, 0, -4 }, { ShinL, -50, 0, 0 } }, { 0.0f, 0.12f, 0.0f });
				jump.Keys = { { 0.0f, guard }, { 0.1f, crouch }, { 0.2f, a }, { 0.32f, b }, { 0.44f, c }, { 0.7f, guard } };
				set(ClipId::JumpSpinKick, jump);
			}

			// --- The thugs' other attacks -----------------------------------------------------

			{
				// A looping left hook: the shoulder winds round, then the hips whip it through.
				Clip windup;
				windup.Duration = 0.6f;
				const Pose load = With(guard, { { Chest, 2, 26, 0 }, { Spine, 4, 10, 0 }, { ArmL, 38, 0, -48 }, { ForearmL, 96, 0, 0 }, { Head, 10, 8, 0 },
												  { ThighR, 20, -10, 4 }, { ShinR, -36, 0, 0 } },
					{ 0.0f, -0.1f, 0.04f });
				windup.Keys = { { 0.0f, guard }, { 0.3f, load }, { 0.6f, load } };
				set(ClipId::ThugHookWindup, windup);
				Clip hook;
				hook.Duration = 0.62f;
				hook.Impact = 0.14f;
				const Pose mid = With(guard, { { Chest, -4, -8, 0 }, { Spine, -4, -4, 0 }, { ArmL, 70, -10, -62 }, { ForearmL, 86, 0, 0 } }, { 0.0f, -0.1f, -0.04f });
				const Pose hit = With(guard, { { Chest, -8, -46, 0 }, { Spine, -8, -16, 0 }, { ArmL, 86, -26, -66 }, { ForearmL, 80, 0, 0 }, { Head, 4, 20, 0 },
												 { ThighL, 32, 0, -4 }, { ShinL, -32, 0, 0 }, { ThighR, -14, 0, 4 } },
					{ 0.0f, -0.11f, -0.12f });
				const Pose past = With(hit, { { Chest, -10, -58, 0 }, { Spine, -10, -20, 0 } }, { 0.0f, -0.12f, -0.15f });
				hook.Keys = { { 0.0f, load }, { 0.07f, mid }, { 0.14f, hit }, { 0.22f, past }, { 0.4f, With(guard, { { Chest, -4, -14, 0 } }) }, { 0.62f, guard } };
				set(ClipId::ThugHook, hook);
			}
			{
				// A front kick: the knee comes up, a hop on the standing foot, the boot thrust out.
				Clip windup;
				windup.Duration = 0.6f;
				const Pose chamber = With(guard, { { ThighR, 72, 0, 0 }, { ShinR, -102, 0, 0 }, { ThighL, 10, 0, -4 }, { ShinL, -22, 0, 0 }, { Spine, 8, 0, 0 },
													 { ArmL, 40, 0, 30 }, { ArmR, 40, 0, -30 } },
					{ 0.0f, -0.03f, 0.05f });
				windup.Keys = { { 0.0f, guard }, { 0.32f, chamber }, { 0.6f, chamber } };
				set(ClipId::ThugKickWindup, windup);
				Clip kick;
				kick.Duration = 0.66f;
				kick.Impact = 0.13f;
				const Pose out = With(guard, { { ThighR, 94, 0, 0 }, { ShinR, -6, 0, 0 }, { FootR, -26, 0, 0 }, { Spine, 18, 0, 0 }, { Chest, 4, 0, 0 },
												 { ThighL, 4, 0, -4 }, { ShinL, -12, 0, 0 }, { ArmL, 30, 0, 42 }, { ArmR, 20, 0, -42 } },
					{ 0.0f, -0.02f, 0.03f });
				kick.Keys = { { 0.0f, chamber }, { 0.13f, out }, { 0.22f, out }, { 0.38f, chamber }, { 0.66f, guard } };
				set(ClipId::ThugKick, kick);
			}
			{
				// The bat swung flat from the side, both hands, the body turning through it.
				Clip windup;
				windup.Duration = 0.7f;
				const Pose back = With(guard, { { ArmR, 22, -40, -52 }, { ForearmR, 62, 0, 0 }, { ArmL, 60, -30, 30 }, { ForearmL, 72, 0, 0 }, { HandR, 10, 0, 0 },
												  { Chest, 4, -52, 0 }, { Spine, 4, -20, 0 }, { ThighR, 16, -8, 4 }, { ShinR, -34, 0, 0 } },
					{ 0.0f, -0.08f, 0.05f });
				windup.Keys = { { 0.0f, guard }, { 0.36f, back }, { 0.7f, back } };
				set(ClipId::BatSideWindup, windup);
				Clip swing;
				swing.Duration = 0.66f;
				swing.Impact = 0.12f;
				const Pose mid = With(guard, { { ArmR, 70, 0, -30 }, { ForearmR, 20, 0, 0 }, { ArmL, 70, 0, 30 }, { ForearmL, 30, 0, 0 }, { Chest, 0, -6, 0 } },
					{ 0.0f, -0.1f, 0.0f });
				const Pose through = With(guard, { { Chest, -6, 52, 0 }, { Spine, -6, 22, 0 }, { ArmR, 86, 40, -20 }, { ForearmR, 10, 0, 0 }, { ArmL, 86, 40, 20 },
													 { ForearmL, 20, 0, 0 }, { ThighL, 36, 0, -4 }, { ShinL, -36, 0, 0 } },
					{ 0.0f, -0.12f, -0.1f });
				const Pose past = With(through, { { Chest, -8, 72, 0 }, { Spine, -8, 28, 0 } });
				swing.Keys = { { 0.0f, back }, { 0.06f, mid }, { 0.12f, through }, { 0.24f, past }, { 0.4f, past }, { 0.66f, guard } };
				set(ClipId::BatSide, swing);
			}
			{
				// The ninja's spinning hook kick, out of a low turned crouch.
				Clip windup;
				windup.Duration = 0.45f;
				const Pose coil = With(guard, { { Pelvis, 0, 40, 0 }, { ThighL, 40, 0, -6 }, { ShinL, -60, 0, 0 }, { ThighR, 10, 0, 6 }, { ShinR, -40, 0, 0 },
												  { Chest, -6, 20, 0 }, { ArmR, 40, 0, -30 } },
					{ 0.0f, -0.15f, 0.0f });
				windup.Keys = { { 0.0f, guard }, { 0.2f, coil }, { 0.45f, coil } };
				set(ClipId::NinjaSpinWindup, windup);
				Clip spin;
				spin.Duration = 0.5f;
				spin.Impact = 0.12f;
				const Pose a = With(guard, { { Pelvis, 0, -90, 0 }, { ThighR, 50, 0, 40 }, { ShinR, -70, 0, 0 } }, { 0.0f, 0.04f, 0.0f });
				const Pose b = With(guard, { { Pelvis, 0, -200, 0 }, { ThighR, 80, 0, 86 }, { ShinR, -5, 0, 0 }, { Spine, 0, 0, -20 }, { ArmL, 30, 0, -60 } },
					{ 0.0f, 0.12f, 0.0f });
				const Pose c = With(guard, { { Pelvis, 0, -360, 0 } });
				spin.Keys = { { 0.0f, coil }, { 0.06f, a }, { 0.12f, b }, { 0.25f, c }, { 0.5f, guard } };
				set(ClipId::NinjaSpin, spin);
			}

			// --- More hit reactions -------------------------------------------------------------

			{
				// Rocked on the chin: the head snaps back, the arms fly up and out.
				Clip hit;
				hit.Duration = 0.5f;
				const Pose recoil = With(guard, { { Head, 32, 0, 0 }, { Neck, 16, 0, 0 }, { Spine, 14, 0, 0 }, { Chest, 12, 0, 0 }, { ArmL, 36, 0, -34 },
													{ ArmR, 36, 0, 34 }, { ForearmL, 50, 0, 0 }, { ForearmR, 50, 0, 0 }, { ThighL, -10, 0, 0 } },
					{ 0.0f, -0.02f, 0.15f });
				hit.Keys = { { 0.0f, guard }, { 0.06f, recoil }, { 0.18f, recoil }, { 0.5f, guard } };
				set(ClipId::HitHead, hit);
			}
			{
				// Winded: folded over the blow, both arms clutching the belly, the knees giving.
				Clip hit;
				hit.Duration = 0.58f;
				const Pose fold = With(guard, { { Spine, -32, 0, 0 }, { Chest, -20, 0, 0 }, { Head, -12, 0, 0 }, { ArmL, 50, 0, 12 }, { ForearmL, 104, 0, 0 },
												  { ArmR, 50, 0, -12 }, { ForearmR, 104, 0, 0 }, { ThighL, 26, 0, -4 }, { ShinL, -36, 0, 0 },
												  { ThighR, 22, 0, 4 }, { ShinR, -36, 0, 0 } },
					{ 0.0f, -0.15f, 0.09f });
				hit.Keys = { { 0.0f, guard }, { 0.07f, fold }, { 0.27f, fold }, { 0.58f, guard } };
				set(ClipId::HitGut, hit);
			}
			{
				// Spun half round by a blow to the side of the head.
				Clip hit;
				hit.Duration = 0.52f;
				const Pose twist = With(guard, { { Pelvis, 0, 28, 0 }, { Spine, 6, 30, 10 }, { Chest, 4, 30, 0 }, { Head, 10, 40, 6 }, { ArmL, 40, 0, -60 },
												   { ArmR, 20, 0, 50 }, { ForearmL, 30, 0, 0 }, { ThighR, 16, 0, 6 }, { ShinR, -30, 0, 0 } },
					{ 0.06f, -0.04f, 0.06f });
				hit.Keys = { { 0.0f, guard }, { 0.08f, twist }, { 0.22f, twist }, { 0.52f, guard } };
				set(ClipId::HitSpin, hit);
			}

			return clips;
		}

		// --- Moving about -----------------------------------------------------------------

		struct Drawn
		{
			Clip What;
			float Loop = 0.0f; // Seconds for once round.
		};

		Drawn Keys(std::vector<std::pair<float, Pose>> keys)
		{
			Drawn drawn;
			drawn.What.Keys = std::move(keys);
			return drawn;
		}

		Drawn Still(const Pose& pose) { return Keys({ { 0.0f, pose } }); }

		// Once round, `keys` of them, drawn by its angle.
		Drawn Cycle(float seconds, int keys, const std::function<Pose(float angle)>& draw)
		{
			Drawn drawn;
			drawn.Loop = seconds;

			for (int i = 0; i < keys; ++i)
			{
				const float at = static_cast<float>(i) / static_cast<float>(keys);
				drawn.What.Keys.emplace_back(at, draw(at * 2.0f * std::numbers::pi_v<float>));
			}

			return drawn;
		}

		// A run with weight: the hips roll and sway over the planted foot, the shoulders swing
		// against them, the knees drive up and the trailing foot kicks back, the arms pump with
		// the elbows bent, the head stays level. Two bounces a stride, lowest as a foot lands.
		Pose Stride(float phase, float jog, float sprint)
		{
			const float s = std::sin(phase);
			const float c = std::cos(phase);
			const float amp = 12.0f + 28.0f * jog + 20.0f * sprint;
			const float lift = 22.0f + 50.0f * jog + 45.0f * sprint;
			const float drive = 10.0f * sprint; // The knee drives higher at a sprint.
			Pose pose = MakePose({});
			pose.Rotation[ThighL] = Euler(amp * s + drive * std::max(0.0f, s) + 6.0f * sprint, 0, -2.0f);
			pose.Rotation[ThighR] = Euler(-amp * s + drive * std::max(0.0f, -s) + 6.0f * sprint, 0, 2.0f);
			// The shin folds as the leg swings through (behind the body), the foot kicking up.
			pose.Rotation[ShinL] = Euler(-(8.0f + lift * Engine::Smooth01(std::max(0.0f, -c)) + 12.0f * sprint * std::max(0.0f, -s)), 0, 0);
			pose.Rotation[ShinR] = Euler(-(8.0f + lift * Engine::Smooth01(std::max(0.0f, c)) + 12.0f * sprint * std::max(0.0f, s)), 0, 0);
			pose.Rotation[FootL] = Euler(14.0f * std::max(0.0f, -c) - 12.0f * s * jog, 0, 0);
			pose.Rotation[FootR] = Euler(14.0f * std::max(0.0f, c) + 12.0f * s * jog, 0, 0);
			const float pump = amp * (0.9f + 0.25f * sprint);
			pose.Rotation[ArmL] = Euler(-pump * s - 8.0f * sprint, 6.0f * s * jog, -9.0f - 6.0f * sprint + 4.0f * std::max(0.0f, s));
			pose.Rotation[ArmR] = Euler(pump * s - 8.0f * sprint, 6.0f * s * jog, 9.0f + 6.0f * sprint - 4.0f * std::max(0.0f, -s));
			// Elbows tighten on the forward swing.
			pose.Rotation[ForearmL] = Euler(30.0f + 45.0f * jog + 25.0f * sprint + 22.0f * std::max(0.0f, -s), 0, 0);
			pose.Rotation[ForearmR] = Euler(30.0f + 45.0f * jog + 25.0f * sprint + 22.0f * std::max(0.0f, s), 0, 0);
			pose.Rotation[Pelvis] = Euler(2.0f * std::sin(phase * 2.0f) * jog, -9.0f * s * jog, 4.5f * s * jog);
			pose.Rotation[Spine] = Euler(-5.0f * jog - 12.0f * sprint, 7.0f * s * jog, -3.0f * s * jog);
			pose.Rotation[Chest] = Euler(-3.0f * jog - 6.0f * sprint, 9.0f * s * jog, -2.0f * s * jog);
			// The head holds steady against the body.
			pose.Rotation[Neck] = Euler(0.0f, -7.0f * s * jog, 2.0f * s * jog);
			pose.Rotation[Head] = Euler(5.0f * jog + 14.0f * sprint, -5.0f * s * jog, 0.0f);
			pose.Offset.y = -0.025f * jog - 0.06f * sprint + (0.03f + 0.03f * sprint) * (0.5f - 0.5f * std::cos(phase * 2.0f));
			pose.Offset.x = 0.012f * s * jog;
			return pose;
		}

		// Standing at ease, never a mannequin: the weight drifts from one leg to the other (the loaded
		// leg straight, the hip out over it, the other knee soft), the arms hang loose and sway.
		Pose AtEase(float a)
		{
			const float w = std::clamp(std::sin(a) + 0.35f * std::sin(a * 2.0f + 1.3f), -1.0f, 1.0f); // +1: on the left leg.
			const float sway = std::sin(a * 2.0f + 0.4f);
			const float left = std::max(0.0f, -w);
			const float right = std::max(0.0f, w);
			return MakePose({ { ThighL, 2.0f + 4.0f * left, 0, -2.0f - 2.0f * w }, { ShinL, -2.0f - 12.0f * left, 0, 0 }, { FootL, 6.0f * left, 0, 0 },
								{ ThighR, 2.0f + 4.0f * right, 0, 2.0f - 2.0f * w }, { ShinR, -2.0f - 12.0f * right, 0, 0 }, { FootR, 6.0f * right, 0, 0 },
								{ Pelvis, 0, 3.0f * sway, 4.0f * w }, { Spine, 0, -2.0f * sway, -3.0f * w }, { Chest, 0, -2.0f * sway, -1.5f * w },
								{ ArmL, 4.0f + 3.0f * sway, 0, -6 }, { ForearmL, 12.0f + 4.0f * std::sin(a), 0, 0 }, { ArmR, 4.0f - 3.0f * sway, 0, 6 },
								{ ForearmR, 14.0f + 4.0f * std::sin(a + 2.0f), 0, 0 }, { Head, 2, 0, 2.0f * w } },
				{ 0.03f * w, -0.01f * std::abs(w), 0.0f });
		}

		// A fighter on his toes: the weight rocking front to back, the guard hands circling a little.
		Pose OnGuard(float a)
		{
			const float rock = std::sin(a * 2.0f);
			Pose pose = Guard();
			pose.Rotation[Chest] += Euler(1.5f * std::sin(a * 2.0f + 0.7f), 3.0f * std::sin(a), 0);
			pose.Rotation[Spine] += Euler(3.0f * rock, 4.0f * std::sin(a + 0.8f), 0);
			pose.Rotation[ArmL] += Euler(4.0f * std::sin(a * 2.0f + 0.5f), 0, 3.0f * std::cos(a * 2.0f + 0.5f));
			pose.Rotation[ArmR] += Euler(4.0f * std::sin(a * 2.0f + 1.5f), 0, 3.0f * std::cos(a * 2.0f + 1.5f));
			pose.Rotation[ThighL].x += 3.0f * rock;
			pose.Rotation[ThighR].x -= 3.0f * rock;
			pose.Offset += glm::vec3(0.0f, 0.006f * std::sin(a * 2.0f + 0.7f), 0.015f * rock);
			return pose;
		}

		// Dropping in from a crouch, the long slide with a hand skimming the ground, then the legs
		// gathering under him so that he runs straight out of it.
		Drawn Slide()
		{
			const Pose crouch = MakePose({ { Pelvis, 10, 0, 0 }, { ThighL, 60, 0, -4 }, { ShinL, -80, 0, 0 }, { ThighR, 30, 0, 4 }, { ShinR, -70, 0, 0 }, { Spine, -18, 0, 0 },
											 { ArmL, 30, 0, -30 }, { ArmR, 30, 0, 30 }, { ForearmL, 40, 0, 0 }, { ForearmR, 40, 0, 0 }, { Head, -6, 0, 0 } },
				{ 0.0f, -0.32f, 0.0f });
			const Pose down = MakePose({ { Pelvis, 38, 0, 0 }, { ThighL, 30, 0, -4 }, { ShinL, -12, 0, 0 }, { ThighR, 70, 0, 8 }, { ShinR, -115, 0, 0 }, { ArmL, 30, 0, -50 },
										   { ForearmL, 10, 0, 0 }, { ArmR, 40, 0, 30 }, { ForearmR, 60, 0, 0 }, { Head, -32, 0, 0 }, { Spine, -14, 0, 0 } },
				{ 0.0f, -0.5f, 0.0f });
			const Pose skim = With(down, { { ArmL, 30, 0, -39 } });
			return Keys({ { 0.0f, crouch }, { 0.12f, down }, { 0.26f, skim }, { 0.43f, down }, { 0.61f, skim }, { 0.72f, down }, { 1.0f, crouch } });
		}

		Pose Glide(float d)
		{
			const float spread = 1.0f - d;
			return MakePose({ { Pelvis, -72.0f - 18.0f * d, 0, 0 }, { ThighL, -4, 0, -3 }, { ThighR, -4, 0, 3 }, { ShinL, -8, 0, 0 }, { ShinR, -8, 0, 0 },
				{ FootL, -30, 0, 0 }, { FootR, -30, 0, 0 }, { ArmL, -10.0f - 10.0f * d, 0, -84.0f * spread - 8.0f },
				{ ArmR, -10.0f - 10.0f * d, 0, 84.0f * spread + 8.0f }, { ForearmL, 6, 0, 0 }, { ForearmR, 6, 0, 0 }, { Head, 55.0f + 15.0f * d, 0, 0 }, { Neck, 15, 0, 0 } });
		}

		Drawn DrawMotion(Motion motion)
		{
			const Pose none;

			switch (motion)
			{
			case Motion::AtEase:
				return Cycle(15.0f, 16, AtEase);
			case Motion::Breathing:
				return Cycle(3.7f, 4,
					[&](float a)
					{
						const float s = std::sin(a);
						return With(none, { { Spine, 1.5f * s, 0, 0 }, { Chest, 2.0f * s, 0, 0 }, { ShoulderL, 0, 0, -2.0f * s }, { ShoulderR, 0, 0, 2.0f * s },
											  { ArmL, 0, 0, -1.5f * s }, { ArmR, 0, 0, 1.5f * s } },
							{ 0.0f, 0.004f * s, 0.0f });
					});
			case Motion::LookAbout:
				return Cycle(34.0f, 12, [&](float a) { return With(none, { { Head, 3.0f * std::sin(a * 2.0f), 9.0f * std::sin(a * 2.0f) + 6.0f * std::sin(a + 2.0f), 0 } }); });
			case Motion::OnGuard:
				return Cycle(6.6f, 16, OnGuard);
			case Motion::Bounce:
				return Cycle(1.05f, 4, [&](float a) { return With(none, {}, { 0.0f, 0.014f * std::sin(a), 0.0f }); });
			case Motion::Perch:
			{
				const Pose perch = MakePose({ { ThighL, 118, 0, -14 }, { ShinL, -142, 0, 0 }, { FootL, 26, 0, 0 }, { ThighR, 118, 0, 14 }, { ShinR, -142, 0, 0 },
												{ FootR, 26, 0, 0 }, { Spine, -34, 0, 0 }, { Chest, -14, 0, 0 }, { Head, 38, 0, 0 }, { Neck, 10, 0, 0 }, { ArmL, 58, 0, 8 },
												{ ForearmL, 30, 0, 0 }, { ArmR, 58, 0, -8 }, { ForearmR, 30, 0, 0 } },
					{ 0.0f, -0.6f, 0.0f });
				return Cycle(4.2f, 4, [&](float a) { return With(perch, { { Chest, -14.0f + 1.2f * std::sin(a), 0, 0 } }); });
			}
			case Motion::PerchLook:
				return Cycle(27.0f, 4, [&](float a) { return With(none, { { Head, 0, 10.0f * std::sin(a), 0 } }); });
			case Motion::Walk:
				return Cycle(1.1f, 16, [](float a) { return Stride(a, 0.0f, 0.0f); });
			case Motion::Jog:
				return Cycle(0.7f, 16, [](float a) { return Stride(a, 1.0f, 0.0f); });
			case Motion::Sprint:
				return Cycle(0.5f, 16, [](float a) { return Stride(a, 1.0f, 1.0f); });
			case Motion::Brake:
				// The lead leg reaches out and the body sits back over it.
				return Still(MakePose({ { ThighL, 38, 0, -4 }, { ShinL, -18, 0, 0 }, { FootL, -14, 0, 0 }, { ThighR, -24, 0, 4 }, { ShinR, -52, 0, 0 }, { Spine, 12, 0, 0 },
										  { Chest, 6, 0, 0 }, { Head, -10, 0, 0 }, { ArmL, -24, 0, -18 }, { ForearmL, 40, 0, 0 }, { ArmR, 30, 0, 16 }, { ForearmR, 50, 0, 0 } },
					{ 0.0f, -0.1f, 0.06f }));
			case Motion::Pivot:
				// Low, the outside foot dug in, the body already turning.
				return Still(MakePose({ { ThighL, 50, 0, -10 }, { ShinL, -60, 0, 0 }, { ThighR, -10, 0, 10 }, { ShinR, -60, 0, 0 }, { Pelvis, 0, 25, 0 }, { Spine, 8, 20, -10 },
										  { Chest, 4, 15, 0 }, { ArmL, 20, 0, -30 }, { ArmR, 20, 0, 30 }, { ForearmL, 60, 0, 0 }, { ForearmR, 60, 0, 0 } },
					{ 0.0f, -0.2f, 0.0f }));
			case Motion::Slide:
				return Slide();
			case Motion::Air:
			{
				const Pose falling = MakePose({ { ThighL, 45, 0, -4 }, { ShinL, -70, 0, 0 }, { ThighR, 10, 0, 4 }, { ShinR, -50, 0, 0 }, { ArmL, 30, 0, -45 }, { ArmR, 30, 0, 45 },
					{ ForearmL, 40, 0, 0 }, { ForearmR, 40, 0, 0 }, { Spine, -6, 0, 0 }, { Head, 6, 0, 0 } });
				return Keys({ { 0.0f, falling }, { 1.0f, With(falling, { { ThighL, 60, 0, -4 } }) } });
			}
			case Motion::Leap:
			{
				// Flight, and gathering for the blow as he arrives.
				const Pose flight = MakePose({ { Pelvis, -18, 0, 0 }, { Spine, -20, 0, 0 }, { Chest, -10, 0, 0 }, { Neck, 8, 0, 0 }, { Head, 22, 0, 0 }, { ArmL, -55, 0, -22 },
					{ ForearmL, 20, 0, 0 }, { ArmR, -48, 0, 24 }, { ForearmR, 26, 0, 0 }, { ThighL, 62, 0, -4 }, { ShinL, -96, 0, 0 }, { FootL, 20, 0, 0 }, { ThighR, -26, 0, 4 },
					{ ShinR, -42, 0, 0 }, { FootR, 30, 0, 0 } });
				const Pose gathered = MakePose({ { Pelvis, -8, 0, 0 }, { Spine, -10, 12, 0 }, { Chest, -4, 10, 0 }, { Head, 10, -10, 0 }, { ArmL, 40, 0, -20 }, { ForearmL, 90, 0, 0 },
					{ ArmR, 10, 0, 30 }, { ForearmR, 110, 0, 0 }, { ThighL, 40, 0, -6 }, { ShinL, -60, 0, 0 }, { ThighR, -10, 0, 6 }, { ShinR, -30, 0, 0 } });
				return Keys({ { 0.0f, flight }, { 0.55f, flight }, { 1.0f, gathered } });
			}
			case Motion::Grapple:
				return Cycle(1.257f, 4,
					[](float a)
					{
						const float sway = 6.0f * std::sin(a);
						return MakePose({ { ArmR, 172, 0, -6 }, { ForearmR, 4, 0, 0 }, { ArmL, 30, 0, -34 }, { ForearmL, 40, 0, 0 }, { ThighL, 34.0f + sway, 0, -4 }, { ShinL, -46, 0, 0 },
							{ ThighR, -6.0f - sway, 0, 4 }, { ShinR, -30, 0, 0 }, { Spine, 8, 0, 0 }, { Head, 16, 0, 0 } });
					});
			case Motion::Launch:
			{
				// The bullet: arms pinned tight down the sides, toes pointed, chin up into the climb, the
				// whole body spinning one corkscrew turn as it rockets up.
				const Pose bullet = MakePose({ { ArmL, -6, 0, 3 }, { ArmR, -6, 0, -3 }, { ForearmL, 4, 0, 0 }, { ForearmR, 4, 0, 0 }, { ThighL, -2, 0, 1.5f }, { ThighR, -2, 0, -1.5f },
					{ ShinL, -3, 0, 0 }, { ShinR, -4, 0, 0 }, { FootL, -45, 0, 0 }, { FootR, -45, 0, 0 }, { Spine, 2, 0, 0 }, { Neck, -6, 0, 0 }, { Head, -14, 0, 0 } });
				return Keys({ { 0.0f, bullet }, { 0.42f, With(bullet, { { Pelvis, 0, 360, 0 } }) } });
			}
			case Motion::Glide:
				return Still(Glide(0.0f));
			case Motion::Dive:
				return Still(Glide(1.0f));
			case Motion::BankLeft:
				// The inside wing dips and folds a touch, the outside one lifts; the body rolls and twists into
				// the turn, the head looks into it. (Face down, a forward swing points an arm at the ground.)
				return Still(With(none, { { ThighL, -6, 0, -4 }, { ThighR, 0, 0, -4 }, { ShinL, -18, 0, 0 }, { ArmL, 14, 0, 0 }, { ArmR, -14, 0, 0 }, { ForearmL, 10, 0, 0 },
											{ Pelvis, 0, 10, 26 }, { Spine, 0, 8, -10 }, { Chest, 0, 6, -6 }, { Head, 0, 22, -10 } }));
			case Motion::Paddle:
				// The legs never hang dead straight, the feet paddle a little.
				return Cycle(4.8f, 16,
					[&](float a)
					{
						const float s = std::sin(a);
						const float other = std::sin(a + 1.7f);
						return With(none, { { ThighL, 6.0f * s, 0, 0 }, { ThighR, -6.0f * s, 0, 0 }, { ShinL, -6.0f - 8.0f * std::max(0.0f, other), 0, 0 },
											  { ShinR, -6.0f - 8.0f * std::max(0.0f, -other), 0, 0 }, { FootL, 8.0f * std::sin(a * 2.0f), 0, 0 }, { FootR, 8.0f * std::sin(a * 2.0f + 1.0f), 0, 0 },
											  { Chest, 2.0f * other, 0, 0 }, { Head, 2.0f * std::sin(a + 0.5f), 0, 0 } });
					});
			case Motion::Dizzy:
				// Swaying four times while he nods three times.
				return Cycle(8.1f, 32,
					[](float a)
					{
						const float s = std::sin(a * 4.0f);
						const float c = std::cos(a * 3.0f);
						return MakePose({ { Spine, -12, 0, 8.0f * s }, { Chest, -6, 0, 6.0f * c }, { Head, -10.0f + 8.0f * c, 12.0f * s, 14.0f * s }, { ArmL, 12, 0, -10 }, { ArmR, 16, 0, 12 },
											{ ForearmL, 20, 0, 0 }, { ForearmR, 26, 0, 0 }, { ThighL, 10, 0, -6 }, { ShinL, -20, 0, 0 }, { ThighR, 4, 0, 6 }, { ShinR, -16, 0, 0 } },
							{ 0.04f * s, -0.06f, 0.03f * c });
					});
			case Motion::Frozen:
				return Still(With(Guard(), { { Head, 20, 0, 0 }, { ArmL, 100, 0, 30 }, { ArmR, 100, 0, -30 }, { ForearmL, 90, 0, 0 }, { ForearmR, 90, 0, 0 } }));
			case Motion::Lying:
				return Still(MakePose({ { Pelvis, 90, 0, 0 }, { ArmL, 20, 0, -40 }, { ArmR, 20, 0, 40 } }, { 0.0f, -0.82f, 0.0f }));
			default:
				return Still(none);
			}
		}

		// --- As a file --------------------------------------------------------------------

		float Rounded(float value, float steps)
		{
			const float rounded = std::round(value * steps) / steps;
			return rounded == 0.0f ? 0.0f : rounded; // No -0.
		}

		// A channel that keeps one number has one key.
		Swim::Animation::ChannelClip ToFile(const Clip& clip, float loop)
		{
			Swim::Animation::ChannelClip file;
			file.Loop = loop;

			if (clip.Impact > 0.0f)
			{
				file.Events.push_back({ clip.Impact, "Impact" });
			}

			for (std::size_t c = 0; c < ShapeChannels; ++c)
			{
				const std::size_t part = c / 3;
				const int axis = static_cast<int>(c % 3);
				const auto value = [&](const Pose& pose) { return part == JointCount ? Rounded(pose.Offset[axis], 10000.0f) : Rounded(pose.Rotation[part][axis], 100.0f); };
				Swim::Animation::ClipChannel channel{ std::string(GetChannelNames()[c]), {} };
				bool same = true;

				for (const auto& [at, pose] : clip.Keys)
				{
					channel.Keys.push_back({ Rounded(at, 10000.0f), value(pose) });
					same = same && channel.Keys.back().Value == channel.Keys.front().Value;
				}

				if (same && channel.Keys.front().Value == 0.0f)
				{
					continue;
				}

				if (same)
				{
					channel.Keys.resize(1);
				}

				file.Channels.push_back(std::move(channel));
			}

			Swim::Animation::TidyChannelClip(file);
			return file;
		}

	} // namespace

	void AddMoves(Swim::AssetBaker::Baker& baker)
	{
		const auto add = [&baker](std::string_view name, Swim::Animation::ChannelClip file)
		{ baker.AddText("Animations/" + std::string(name) + ".swimanim", [file = std::move(file)] { return Swim::Animation::WriteChannelClip(file); }); };
		const auto clips = BuildClips();

		for (std::size_t i = 0; i < clips.size(); ++i)
		{
			add(GetFileName(static_cast<ClipId>(i)), ToFile(clips[i], 0.0f));
		}

		for (std::size_t i = 0; i < static_cast<std::size_t>(Motion::Count); ++i)
		{
			const Drawn drawn = DrawMotion(static_cast<Motion>(i));
			add(GetFileName(static_cast<Motion>(i)), ToFile(drawn.What, drawn.Loop));
		}
	}

} // namespace ManCat::Bake
