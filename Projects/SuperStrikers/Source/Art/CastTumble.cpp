#include "Art/CastTumble.h"

namespace SuperStrikers::Art
{

	namespace
	{

		// The points of a body: joints, but for the head's middle.
		enum Point
		{
			PPelvis,
			PChest,
			PNeck,
			PHead,
			PArmL,
			PArmR,
			PElbowL,
			PElbowR,
			PHandL,
			PHandR,
			PHipL,
			PHipR,
			PKneeL,
			PKneeR,
			PFootL,
			PFootR,
			PToeL,
			PToeR
		};

		constexpr std::array<int, 18> JointOf{ Pelvis, Chest, Neck, Head, ArmL, ArmR, ForearmL, ForearmR, HandL, HandR, ThighL, ThighR, ShinL, ShinR, FootL, FootR, ToeL, ToeR };
		constexpr std::array<float, 18> Heavy{ 11, 14, 4, 5, 4, 4, 2, 2, 1, 1, 7, 7, 4, 4, 2, 2, 0.8f, 0.8f };

		struct Rod
		{
			int A;
			int B;
			float Firm; // 1: a bone.
		};

		constexpr Rod Rods[]{
			{ PPelvis, PHipL, 1 }, { PPelvis, PHipR, 1 }, { PHipL, PHipR, 1 }, // The pelvis.
			{ PChest, PNeck, 1 }, { PChest, PArmL, 1 }, { PChest, PArmR, 1 }, { PArmL, PArmR, 1 }, { PNeck, PArmL, 1 }, { PNeck, PArmR, 1 }, // The ribs.
			{ PPelvis, PChest, 0.8f }, { PHipL, PArmL, 0.10f }, { PHipR, PArmR, 0.10f }, { PHipL, PArmR, 0.14f }, { PHipR, PArmL, 0.14f }, // The belly bends.
			{ PNeck, PHead, 1 }, { PHead, PArmL, 0.12f }, { PHead, PArmR, 0.12f }, { PHead, PChest, 0.2f },
			{ PArmL, PElbowL, 1 }, { PElbowL, PHandL, 1 }, { PArmR, PElbowR, 1 }, { PElbowR, PHandR, 1 },
			{ PHipL, PKneeL, 1 }, { PKneeL, PFootL, 1 }, { PHipR, PKneeR, 1 }, { PKneeR, PFootR, 1 }, { PFootL, PToeL, 1 }, { PFootR, PToeR, 1 }, { PKneeL, PToeL, 0.25f }, { PKneeR, PToeR, 0.25f },
		};

		glm::vec3 PlaceOf(const glm::mat4& m) { return glm::vec3(m[3]); }

		glm::quat TurnOf(const glm::mat4& m) { return glm::normalize(glm::quat_cast(glm::mat3(m))); }

		glm::vec3 UnitOr(const glm::vec3& v, const glm::vec3& other)
		{
			const float l = glm::length(v);
			return l > 1.0e-5f ? v / l : other;
		}

		// A turn from two directions: `along` as it is, `aside` as near as it goes.
		glm::quat Basis(const glm::vec3& along, const glm::vec3& aside)
		{
			const glm::vec3 y = UnitOr(along, { 0, 1, 0 });
			const glm::vec3 x = UnitOr(aside - y * glm::dot(aside, y), std::abs(y.x) < 0.9f ? UnitOr(glm::vec3(1, 0, 0) - y * y.x, { 0, 0, 1 }) : glm::vec3(0, 0, 1));
			return glm::normalize(glm::quat_cast(glm::mat3(x, y, glm::cross(x, y))));
		}

		// How the leg folds: round this line, to the figure's right.
		glm::vec3 Hinge(const glm::vec3& hip, const glm::vec3& knee, const glm::vec3& foot, const glm::vec3& right)
		{
			const glm::vec3 down = UnitOr(knee - hip, { 0, -1, 0 });
			const glm::vec3 fold = glm::cross(UnitOr(foot - knee, down), down); // To the right, of a knee that points ahead.
			const float bent = glm::length(fold);
			const glm::vec3 side = UnitOr(right - down * glm::dot(right, down), right);
			return UnitOr(glm::mix(side, glm::dot(fold, side) < 0.0f ? side : fold / std::max(bent, 1.0e-4f), Saturate((bent - 0.1f) / 0.3f)), side);
		}

	} // namespace

	void Tumble::Update(const Skeleton& skeleton, Pose& pose, Joints& joints, const glm::mat4& world, float scale, float dt, float ground, const Push& push)
	{
		const Build& b = skeleton.Body;
		std::array<glm::vec3, Points> now{};

		for (int i = 0; i < Points; ++i)
		{
			const auto k = static_cast<std::size_t>(i);
			const glm::mat4& joint = joints[static_cast<std::size_t>(JointOf[k])];
			now[k] = glm::vec3(world * (i == PHead ? joint * glm::vec4(0.0f, b.HeadUp, 0.0f, 1.0f) : joint[3]));
		}

		const bool hit = glm::dot(push.Blow, push.Blow) > 0.25f;
		since = hit ? 0.0f : since + dt;

		if (!ready || dt <= 0.0f)
		{
			at = want = ready ? want : now;
			at = now;
			speed.fill(glm::vec3(0.0f));
			want = now;
			weight = 0.0f;
			ready = true;
			return;
		}

		for (int i = 0; i < Points; ++i)
		{
			at[static_cast<std::size_t>(i)] += push.Shifted;
			want[static_cast<std::size_t>(i)] += push.Shifted;
		}

		std::array<glm::vec3, Points> flow{}; // How fast the pose itself moves.

		for (int i = 0; i < Points; ++i)
		{
			const auto k = static_cast<std::size_t>(i);
			flow[k] = (now[k] - want[k]) / dt;
			const float most = 9.0f;
			flow[k] *= glm::length(flow[k]) > most ? most / glm::length(flow[k]) : 1.0f;
		}

		falling += ((push.Falls ? 1.0f : 0.0f) - falling) * (1.0f - std::exp(-dt * (push.Falls ? 60.0f : 9.0f)));
		const bool on = push.Falls || since < 0.45f;

		if (weight <= 0.001f && !on)
		{
			// Nothing the matter: it only remembers where it is and how fast.
			at = want = now;
			speed = flow;
			weight = 0.0f;
			return;
		}

		weight += ((on ? 1.0f : 0.0f) - weight) * (1.0f - std::exp(-dt * (on ? 50.0f : 11.0f)));

		if (hit)
		{
			for (int i = 0; i < Points; ++i)
			{
				const auto k = static_cast<std::size_t>(i);
				const float d = glm::distance(at[k], push.Where) / std::max(scale, 0.1f);
				const float near = std::exp(-d * d / (0.32f * 0.32f));
				speed[k] += push.Blow * (0.85f * near + (push.Falls ? 0.12f : 0.05f)) * std::min(1.0f, 6.0f / Heavy[k]);
			}
		}

		// The muscles: slack in the air and at the first knock on the ground, then more and more what the pose is.
		const float slack = push.Falls ? 1.0f - 0.55f * SmoothStep(0.35f, 1.1f, since) : 0.0f;
		const float grip = push.Falls ? Mix(9.0f, 3.6f, slack) : 17.0f;
		const float calm = push.Falls ? 0.55f : 0.62f;
		const int steps = std::clamp(static_cast<int>(std::ceil(dt * 120.0f)), 1, 8);
		const float h = dt / static_cast<float>(steps);
		std::array<float, std::size(Rods)> lengths{};

		for (std::size_t r = 0; r < std::size(Rods); ++r)
		{
			lengths[r] = glm::distance(now[static_cast<std::size_t>(Rods[r].A)], now[static_cast<std::size_t>(Rods[r].B)]);
		}

		std::array<float, Points> thick{};
		thick.fill(b.HandRadius * scale);
		thick[PPelvis] = b.BodyRadius * 0.80f * scale;
		thick[PChest] = thick[PNeck] = b.BodyRadius * 0.85f * scale;
		thick[PHead] = b.HeadRadius * scale;
		thick[PArmL] = thick[PArmR] = b.HandRadius * 1.5f * scale;
		thick[PHipL] = thick[PHipR] = b.BodyRadius * 0.6f * scale;
		thick[PFootL] = thick[PFootR] = b.Ankle * 0.6f * scale;
		thick[PToeL] = thick[PToeR] = b.Ankle * 0.38f * scale;
		const float leg = b.Leg() * scale;

		for (int step = 0; step < steps; ++step)
		{
			const std::array<glm::vec3, Points> before = at;
			const float share = static_cast<float>(step + 1) / static_cast<float>(steps);

			for (int i = 0; i < Points; ++i)
			{
				const auto k = static_cast<std::size_t>(i);
				const glm::vec3 goal = glm::mix(want[k], now[k], share);
				// The match says where the body is, not how it lies: the hips are held to it a good deal harder.
				const float w = i == PPelvis ? std::max(grip, 11.0f) : i == PHipL || i == PHipR || i == PChest ? std::max(grip, 6.0f) : grip;
				speed[k] += ((goal - at[k]) * (w * w) + (flow[k] - speed[k]) * (2.0f * calm * w)) * h;
				speed[k].y -= falling * slack * 7.0f * h;
				at[k] += speed[k] * h;
			}

			for (int round = 0; round < 5; ++round)
			{
				const auto pull = [&](int a, int c, float length, float firm)
				{
					const auto i = static_cast<std::size_t>(a);
					const auto j = static_cast<std::size_t>(c);
					const glm::vec3 gap = at[j] - at[i];
					const float d = std::max(glm::length(gap), 1.0e-4f);
					const float of = 1.0f / Heavy[i] / (1.0f / Heavy[i] + 1.0f / Heavy[j]);
					const glm::vec3 move = gap * ((d - length) / d * firm);
					at[i] += move * of;
					at[j] -= move * (1.0f - of);
				};

				for (std::size_t r = 0; r < std::size(Rods); ++r)
				{
					pull(Rods[r].A, Rods[r].B, lengths[r], Rods[r].Firm);
				}

				const auto apart = [&](int a, int c, float least)
				{
					if (glm::distance(at[static_cast<std::size_t>(a)], at[static_cast<std::size_t>(c)]) < least)
					{
						pull(a, c, least, 0.8f);
					}
				};
				// A calf stops at the thigh, a thigh at the belly, a hand at the chest; legs do not pass through each other.
				apart(PHipL, PFootL, leg * 0.42f);
				apart(PHipR, PFootR, leg * 0.42f);
				apart(PChest, PKneeL, leg * 0.42f);
				apart(PChest, PKneeR, leg * 0.42f);
				apart(PKneeL, PKneeR, leg * 0.17f);
				apart(PFootL, PFootR, leg * 0.17f);
				apart(PChest, PHandL, b.BodyRadius * scale);
				apart(PChest, PHandR, b.BodyRadius * scale);
				apart(PPelvis, PHandL, b.BodyRadius * scale);
				apart(PPelvis, PHandR, b.BodyRadius * scale);

				// Knees and elbows bend one way.
				const glm::vec3 right = UnitOr(at[PHipR] - at[PHipL], { 1, 0, 0 });
				const glm::vec3 front = UnitOr(glm::cross(UnitOr(at[PChest] - at[PPelvis], { 0, 1, 0 }), right), { 0, 0, -1 });

				for (const int side : { 0, 1 })
				{
					const auto hip = static_cast<std::size_t>(PHipL + side);
					const auto knee = static_cast<std::size_t>(PKneeL + side);
					const auto foot = static_cast<std::size_t>(PFootL + side);
					const glm::vec3 line = UnitOr(at[foot] - at[hip], { 0, -1, 0 });
					const glm::vec3 out = at[knee] - at[hip] - line * glm::dot(at[knee] - at[hip], line);
					// Ahead of the line from hip to ankle, as that is turned.
					const glm::vec3 ahead = UnitOr(front - line * glm::dot(front, line), UnitOr(glm::cross(right, line), front));

					if (const float wrong = glm::dot(out, ahead); wrong < 0.01f * leg)
					{
						const glm::vec3 fix = ahead * ((0.01f * leg - wrong) * 0.7f);
						at[knee] += fix * 0.66f;
						at[hip] -= fix * 0.10f;
						at[foot] -= fix * 0.34f;
					}
				}

				for (int i = 0; i < Points; ++i)
				{
					const auto k = static_cast<std::size_t>(i);

					if (const float least = ground + thick[k]; at[k].y < least)
					{
						at[k].y = least;
						// Grass holds on to what is dragged over it, but not to what still flies along.
						glm::vec3 slip = at[k] - before[k];
						slip.y = 0.0f;
						at[k] -= slip * 0.05f;
					}
				}
			}

			for (int i = 0; i < Points; ++i)
			{
				const auto k = static_cast<std::size_t>(i);
				speed[k] = (at[k] - before[k]) / h;
				const float most = 11.0f;
				speed[k] *= glm::length(speed[k]) > most ? most / glm::length(speed[k]) : 1.0f;
			}
		}

		want = now;

		// --- Back into turns: what the points did to each bone, on top of how the pose had it. ---------
		const glm::mat4 inverse = glm::inverse(world);
		std::array<glm::vec3, Points> was{};
		std::array<glm::vec3, Points> is{};

		for (int i = 0; i < Points; ++i)
		{
			const auto k = static_cast<std::size_t>(i);
			was[k] = glm::vec3(inverse * glm::vec4(now[k], 1.0f));
			is[k] = glm::vec3(inverse * glm::vec4(at[k], 1.0f));
		}

		std::array<glm::quat, CoreJoints> turns{};

		for (std::size_t j = 0; j < CoreJoints; ++j)
		{
			turns[j] = TurnOf(joints[j]);
		}

		const std::array<glm::quat, CoreJoints> drawn = turns;
		const auto change = [&](std::size_t joint, const glm::quat& from, const glm::quat& to) { turns[joint] = glm::normalize(to * glm::inverse(from) * drawn[joint]); };
		const glm::vec3 rightWas = was[PHipR] - was[PHipL];
		const glm::vec3 rightIs = is[PHipR] - is[PHipL];
		change(Pelvis, Basis(was[PChest] - was[PPelvis], rightWas), Basis(is[PChest] - is[PPelvis], rightIs));
		change(Chest, Basis(was[PNeck] - was[PChest], was[PArmR] - was[PArmL]), Basis(is[PNeck] - is[PChest], is[PArmR] - is[PArmL]));
		{
			// Half of what either end of the belly did.
			const glm::quat low = turns[Pelvis] * glm::inverse(drawn[Pelvis]);
			const glm::quat high = turns[Chest] * glm::inverse(drawn[Chest]);
			turns[Spine] = glm::normalize(glm::slerp(low, high, 0.5f) * drawn[Spine]);
		}
		const glm::quat ribs = turns[Chest] * glm::inverse(drawn[Chest]);
		const glm::quat nod = TurnBetween(ribs * UnitOr(was[PHead] - was[PNeck], { 0, 1, 0 }), UnitOr(is[PHead] - is[PNeck], { 0, 1, 0 })) * ribs;
		turns[Neck] = glm::normalize(glm::slerp(ribs, nod, 0.6f) * drawn[Neck]);
		turns[Head] = glm::normalize(nod * drawn[Head]);

		for (const std::size_t part : { std::size_t(Jaw), std::size_t(Lids), std::size_t(EyeL), std::size_t(EyeR), std::size_t(BrowL), std::size_t(BrowR) })
		{
			turns[part] = glm::normalize(nod * drawn[part]);
		}

		for (const int side : { 0, 1 })
		{
			const std::size_t shoulder = side == 0 ? ShoulderL : ShoulderR;
			const auto root = static_cast<std::size_t>(PArmL + side);
			const auto elbow = static_cast<std::size_t>(PElbowL + side);
			const auto hand = static_cast<std::size_t>(PHandL + side);
			turns[shoulder] = glm::normalize(ribs * drawn[shoulder]);
			const glm::quat upper = TurnBetween(ribs * UnitOr(was[elbow] - was[root], { 0, -1, 0 }), UnitOr(is[elbow] - is[root], { 0, -1, 0 })) * ribs;
			const glm::quat fore = TurnBetween(upper * UnitOr(was[hand] - was[elbow], { 0, -1, 0 }), UnitOr(is[hand] - is[elbow], { 0, -1, 0 })) * upper;
			turns[shoulder + 1] = glm::normalize(upper * drawn[shoulder + 1]);

			for (std::size_t j = shoulder + 2; j <= shoulder + 5; ++j)
			{
				turns[j] = glm::normalize(fore * drawn[j]);
			}

			const std::size_t thigh = side == 0 ? ThighL : ThighR;
			const auto hip = static_cast<std::size_t>(PHipL + side);
			const auto knee = static_cast<std::size_t>(PKneeL + side);
			const auto foot = static_cast<std::size_t>(PFootL + side);
			const auto toe = static_cast<std::size_t>(PToeL + side);
			const glm::vec3 foldWas = Hinge(was[hip], was[knee], was[foot], rightWas);
			const glm::vec3 foldIs = Hinge(is[hip], is[knee], is[foot], rightIs);
			change(thigh, Basis(was[hip] - was[knee], foldWas), Basis(is[hip] - is[knee], foldIs));
			change(thigh + 1, Basis(was[knee] - was[foot], foldWas), Basis(is[knee] - is[foot], foldIs));
			const glm::quat calf = turns[thigh + 1] * glm::inverse(drawn[thigh + 1]);
			const glm::quat boot = TurnBetween(calf * UnitOr(was[toe] - was[foot], { 0, 0, -1 }), UnitOr(is[toe] - is[foot], { 0, 0, -1 })) * calf;
			turns[thigh + 2] = glm::normalize(boot * drawn[thigh + 2]);
			turns[thigh + 3] = glm::normalize(boot * drawn[thigh + 3]);
		}

		// Standing, the feet stay the ground's: only what is over the hips gives.
		const float legs = weight * falling;
		const float hips = weight * std::max(falling, 0.0f);
		const std::array<int, CoreJoints>& parents = Parents();
		std::array<glm::quat, CoreJoints> out{};

		for (std::size_t j = 0; j < CoreJoints; ++j)
		{
			const float w = j == Pelvis ? hips : j >= ThighL ? legs : weight;
			out[j] = glm::normalize(glm::slerp(drawn[j], turns[j], w));
			pose.Turn[j] = parents[j] < 0 ? out[j] : glm::normalize(glm::inverse(out[static_cast<std::size_t>(parents[j])]) * out[j]);
		}

		pose.Hips += (is[PPelvis] - was[PPelvis]) * hips;
		ComputeJoints(skeleton, pose, joints);
	}

	float KeepLegs(const Skeleton& skeleton, Pose& pose, Joints& joints, const std::array<float, 2>& kicks)
	{
		float worst = 0.0f;
		bool moved = false;

		for (const std::size_t thigh : { std::size_t(ThighL), std::size_t(ThighR) })
		{
			const float side = thigh == ThighR ? 1.0f : -1.0f;
			const float kick = Saturate(kicks[thigh == ThighR ? 1 : 0]);
			const float mostBack = Mix(52.0f, 80.0f, kick);
			const float mostOut = Mix(68.0f, 90.0f, kick);
			const float mostPoint = Mix(68.0f, 80.0f, kick);
			const float mostYaw = Mix(58.0f, 75.0f, kick);
			// The thigh, seen from the pelvis: ahead is -z, out is the side.
			const glm::vec3 down = glm::normalize(pose.Turn[thigh] * glm::vec3(0, -1, 0));
			glm::vec3 to(std::clamp(down.x * side, std::sin(glm::radians(Mix(-30.0f, -50.0f, kick))), std::sin(glm::radians(mostOut))) * side, down.y, std::min(down.z, std::sin(glm::radians(mostBack))));

			if (to != down)
			{
				const float flat = to.x * to.x + to.z * to.z;
				to *= flat > 1.0f ? 1.0f / std::sqrt(flat) : 1.0f;
				to.y = std::sqrt(std::max(0.0f, 1.0f - to.x * to.x - to.z * to.z)) * (down.y > 0.0f ? 1.0f : -1.0f);
				worst = std::max(worst, glm::degrees(std::acos(std::clamp(glm::dot(down, to), -1.0f, 1.0f))));
				pose.Turn[thigh] = glm::normalize(TurnBetween(down, to) * pose.Turn[thigh]);
				moved = true;
			}

			// A knee folds back, to the seat, and not to the side.
			glm::vec3 calf = pose.Turn[thigh + 1] * glm::vec3(0, -1, 0);
			const float fold = glm::degrees(std::atan2(calf.z, -calf.y));
			const float foldTo = std::clamp(fold < -120.0f ? fold + 360.0f : fold, -4.0f, 148.0f);
			const float aside = glm::degrees(std::asin(std::clamp(calf.x, -1.0f, 1.0f)));
			const float asideTo = std::clamp(aside, -12.0f, 12.0f);

			if (std::abs(foldTo - fold) > 0.01f || aside != asideTo)
			{
				worst = std::max({ worst, std::min(std::abs(foldTo - fold), 180.0f), std::abs(aside - asideTo) });
				const float a = glm::radians(foldTo);
				const float o = glm::radians(asideTo);
				const glm::vec3 to(std::sin(o), -std::cos(a) * std::cos(o), std::sin(a) * std::cos(o));
				pose.Turn[thigh + 1] = glm::normalize(TurnBetween(UnitOr(calf, { 0, -1, 0 }), to) * pose.Turn[thigh + 1]);
				moved = true;
			}

			// The foot on the end of the calf: some way down, less up, a little to the sides.
			glm::vec3 toe = pose.Turn[thigh + 2] * glm::vec3(0, 0, -1);
			const float up = glm::degrees(std::asin(std::clamp(toe.y, -1.0f, 1.0f)));
			const float yaw = glm::degrees(std::atan2(toe.x, -toe.z));
			const float upTo = std::clamp(up, -mostPoint, Mix(42.0f, 60.0f, kick));
			const float yawTo = std::clamp(yaw, -mostYaw, mostYaw);

			if (up != upTo || (yaw != yawTo && std::abs(up) < 75.0f))
			{
				worst = std::max({ worst, std::abs(up - upTo), std::abs(yaw - yawTo) * std::cos(glm::radians(up)) });
				const float a = glm::radians(upTo);
				const float o = glm::radians(yawTo);
				const glm::vec3 to(std::sin(o) * std::cos(a), std::sin(a), -std::cos(o) * std::cos(a));
				pose.Turn[thigh + 2] = glm::normalize(TurnBetween(UnitOr(toe, { 0, 0, -1 }), to) * pose.Turn[thigh + 2]);
				moved = true;
			}
		}

		if (moved)
		{
			ComputeJoints(skeleton, pose, joints);
		}

		return worst;
	}

} // namespace SuperStrikers::Art
