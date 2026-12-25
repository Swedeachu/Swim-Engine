#include "Art/CastRig.h"

#include <glm/gtc/matrix_transform.hpp>

#include <utility>

namespace SuperStrikers::Art
{

	namespace
	{

		constexpr std::array<int, CoreJoints> ParentTable = {
			-1,		   // Pelvis
			Pelvis,	   // Spine
			Spine,	   // Chest
			Chest,	   // Neck
			Neck,	   // Head
			Head,	   // Jaw
			Head,	   // Lids
			Head,	   // EyeL
			Head,	   // EyeR
			Head,	   // BrowL
			Head,	   // BrowR
			Chest,	   // ShoulderL
			ShoulderL, // ArmL
			ArmL,	   // ForearmL
			ForearmL,  // HandL
			HandL,	   // FingersL
			HandL,	   // ThumbL
			Chest,	   // ShoulderR
			ShoulderR, // ArmR
			ArmR,	   // ForearmR
			ForearmR,  // HandR
			HandR,	   // FingersR
			HandR,	   // ThumbR
			Pelvis,	   // ThighL
			ThighL,	   // ShinL
			ShinL,	   // FootL
			FootL,	   // ToeL
			Pelvis,	   // ThighR
			ThighR,	   // ShinR
			ShinR,	   // FootR
			FootR,	   // ToeR
		};
		static_assert(ParentTable.size() == CoreJoints);

		glm::vec3 Place(const glm::mat4& m) { return glm::vec3(m[3]); }

		glm::quat TurnOf(const glm::mat4& m)
		{
			return glm::normalize(glm::quat_cast(glm::mat3(m)));
		}

		glm::mat4 Frame(const glm::vec3& at, const glm::quat& turn)
		{
			glm::mat4 m = glm::mat4_cast(turn);
			m[3] = glm::vec4(at, 1.0f);
			return m;
		}

		glm::vec3 UnitOr(const glm::vec3& v, const glm::vec3& otherwise)
		{
			const float l = glm::length(v);
			return l > 1.0e-6f ? v / l : otherwise;
		}

		// Recomputes everything below `from` (itself included) from the pose.
		void Below(const Skeleton& skeleton, const Pose& pose, Joints& joints, int from)
		{
			std::array<bool, MostJoints> moved{};

			for (int j = from; j < skeleton.Count; ++j)
			{
				const std::size_t i = static_cast<std::size_t>(j);
				const int parent = skeleton.Parent[i];

				if (j != from && (parent < 0 || !moved[static_cast<std::size_t>(parent)]))
				{
					continue;
				}

				moved[i] = true;
				const glm::quat turn = j < CoreJoints ? pose.Turn[i] : glm::quat(1, 0, 0, 0);
				joints[i] = joints[static_cast<std::size_t>(parent)] * Frame(skeleton.Offset[i], turn);
			}
		}

		// Two bones from `root` to `target`: where the middle joint goes, on the side it is now.
		glm::vec3 Bend(const glm::vec3& root, const glm::vec3& middle, const glm::vec3& target, float a, float b, const glm::vec3& side)
		{
			const glm::vec3 to = target - root;
			const float d = std::clamp(glm::length(to), std::abs(a - b) + 1.0e-3f, (a + b) * 0.9995f);
			const glm::vec3 along = UnitOr(to, glm::vec3(0, -1, 0));
			glm::vec3 out = middle - root;
			out -= along * glm::dot(out, along);

			if (glm::length(out) < 0.02f * (a + b))
			{
				out += side - along * glm::dot(side, along);
			}

			out = UnitOr(out, UnitOr(side - along * glm::dot(side, along), glm::vec3(0, 0, -1)));
			const float x = (a * a - b * b + d * d) / (2.0f * d);
			const float h = std::sqrt(std::max(a * a - x * x, 0.0f));
			return root + along * x + out * h;
		}

	} // namespace

	const std::array<int, CoreJoints>& Parents() { return ParentTable; }

	Joint Opposite(Joint joint)
	{
		const auto swap = [joint](int left, int right, int count)
		{
			const int j = joint;
			return j >= left && j < left + count ? right + j - left : j >= right && j < right + count ? left + j - right : -1;
		};

		for (const auto& [left, right, count] : { std::array<int, 3>{ EyeL, EyeR, 1 }, { BrowL, BrowR, 1 }, { ShoulderL, ShoulderR, 6 }, { ThighL, ThighR, 4 } })
		{
			if (const int other = swap(left, right, count); other >= 0)
			{
				return static_cast<Joint>(other);
			}
		}

		return joint;
	}

	glm::quat AboutX(float degrees) { return glm::angleAxis(glm::radians(degrees), glm::vec3(1, 0, 0)); }

	glm::quat AboutY(float degrees) { return glm::angleAxis(glm::radians(degrees), glm::vec3(0, 1, 0)); }

	glm::quat AboutZ(float degrees) { return glm::angleAxis(glm::radians(degrees), glm::vec3(0, 0, 1)); }

	glm::quat TurnBetween(const glm::vec3& from, const glm::vec3& to)
	{
		const float c = glm::dot(from, to);

		if (c < -0.99999f)
		{
			const glm::vec3 axis = UnitOr(glm::cross(std::abs(from.x) < 0.8f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0), from), glm::vec3(0, 0, 1));
			return glm::angleAxis(Pi, axis);
		}

		const glm::vec3 axis = glm::cross(from, to);
		return glm::normalize(glm::quat(1.0f + c, axis.x, axis.y, axis.z));
	}

	Pose::Pose() { Turn.fill(glm::quat(1, 0, 0, 0)); }

	Skeleton MakeSkeleton(const Build& build, std::vector<Chain> chains)
	{
		Skeleton s;
		s.Body = build;
		s.Body.Eye *= build.HeadSize;
		s.Body.HeadUp *= build.HeadSize;
		s.Body.HeadRadius *= build.HeadSize;
		const Build& b = s.Body;
		s.Parent.fill(-1);
		s.Offset.fill(glm::vec3(0.0f));

		for (int j = 0; j < CoreJoints; ++j)
		{
			s.Parent[static_cast<std::size_t>(j)] = static_cast<std::int16_t>(ParentTable[static_cast<std::size_t>(j)]);
		}

		s.Offset[Pelvis] = { 0.0f, b.HipHeight() + 0.02f, 0.0f };
		s.Offset[Spine] = { 0.0f, b.Waist, 0.0f };
		s.Offset[Chest] = { 0.0f, b.Belly, 0.0f };
		s.Offset[Neck] = { 0.0f, b.Bust, 0.0f };
		s.Offset[Head] = { 0.0f, b.Neck, 0.0f };
		s.Offset[Jaw] = { 0.0f, b.Eye.y * 0.35f, b.Eye.z * 0.25f };
		s.Offset[Lids] = { 0.0f, b.Eye.y, b.Eye.z };

		for (int side = 0; side < 2; ++side)
		{
			const float x = side == 0 ? -1.0f : 1.0f;
			const int arm = side == 0 ? ShoulderL : ShoulderR;
			const int leg = side == 0 ? ThighL : ThighR;
			const auto at = [&s](int joint) -> glm::vec3& { return s.Offset[static_cast<std::size_t>(joint)]; };
			at(side == 0 ? EyeL : EyeR) = { x * b.Eye.x, b.Eye.y, b.Eye.z };
			at(side == 0 ? BrowL : BrowR) = { x * b.Eye.x, b.Eye.y + b.HeadRadius * 0.4f, b.Eye.z };
			at(arm) = { x * b.ShoulderWide * 0.35f, b.ShoulderUp, 0.0f };
			at(arm + 1) = { x * b.ShoulderWide * 0.65f, 0.0f, 0.0f };
			at(arm + 2) = { 0.0f, -b.UpperArm, 0.0f };
			at(arm + 3) = { 0.0f, -b.Forearm, 0.0f };
			at(arm + 4) = { 0.0f, -b.Palm, 0.0f };
			at(arm + 5) = { 0.0f, -b.Palm * 0.3f, -b.Palm * 0.42f };
			at(leg) = { x * b.HipWide, -0.02f, 0.0f };
			at(leg + 1) = { 0.0f, -b.Thigh, 0.0f };
			at(leg + 2) = { 0.0f, -b.Shin, 0.0f };
			at(leg + 3) = { 0.0f, -b.Ankle * 0.62f, -b.Instep };
		}

		for (Chain& chain : chains)
		{
			chain.First = s.Count;

			if (chain.Root >= Head && chain.Root <= BrowR)
			{
				for (glm::vec3& point : chain.Points)
				{
					point *= build.HeadSize;
				}
			}

			const int joints = static_cast<int>(chain.Points.size()) - 1;

			for (int k = 0; k < joints && s.Count < MostJoints; ++k)
			{
				const std::size_t i = static_cast<std::size_t>(s.Count);
				s.Parent[i] = static_cast<std::int16_t>(k == 0 ? static_cast<int>(chain.Root) : s.Count - 1);
				s.Offset[i] = k == 0 ? chain.Points[0] : chain.Points[static_cast<std::size_t>(k)] - chain.Points[static_cast<std::size_t>(k - 1)];
				++s.Count;
			}
		}

		s.Chains = std::move(chains);

		// Modelled with the arms halfway up and the legs a little apart: skin and sleeves then stretch
		// least over everything the poses ask of them.
		Pose sculpted;
		sculpted.Hips = s.Offset[Pelvis];
		sculpted.Turn[ArmL] = AboutZ(-48.0f);
		sculpted.Turn[ArmR] = AboutZ(48.0f);
		sculpted.Turn[ThighL] = AboutZ(-7.0f);
		sculpted.Turn[ThighR] = AboutZ(7.0f);
		sculpted.Turn[FootL] = AboutZ(7.0f);
		sculpted.Turn[FootR] = AboutZ(-7.0f);
		Joints joints;
		ComputeJoints(s, sculpted, joints);

		for (int j = 0; j < s.Count; ++j)
		{
			const std::size_t i = static_cast<std::size_t>(j);
			s.Sculpted[i] = joints[i];
			s.Unsculpt[i] = glm::inverse(joints[i]);
		}

		s.Height = b.HipHeight() + 0.02f + b.Waist + b.Belly + b.Bust + b.Neck + b.HeadUp + b.HeadRadius;
		return s;
	}

	Figure Mix(const Figure& a, const Figure& b, float t)
	{
		Figure out;
		const float* from = Channels(a);
		const float* to = Channels(b);
		float* into = Channels(out);

		for (int i = 0; i < FigureChannels; ++i)
		{
			into[i] = from[i] + (to[i] - from[i]) * t;
		}

		return out;
	}

	Figure Mirror(const Figure& f)
	{
		Figure out = f;
		std::swap(out.LeftArm, out.RightArm);
		std::swap(out.LeftLeg, out.RightLeg);
		out.Turn.x = -f.Turn.x;
		out.Turn.z = -f.Turn.z;
		out.Shift.x = -f.Shift.x;
		out.Hips.x = -f.Hips.x;
		out.Hips.z = -f.Hips.z;

		for (glm::vec3* bend : { &out.Spine, &out.Chest, &out.Head })
		{
			bend->y = -bend->y;
			bend->z = -bend->z;
		}

		return out;
	}

	Pose ToPose(const Skeleton& skeleton, const Figure& f)
	{
		const Build& b = skeleton.Body;
		Pose pose;
		pose.Hips = skeleton.Offset[Pelvis] + glm::vec3(f.Shift.x, f.Shift.y, -f.Shift.z) * b.Leg();
		pose.Turn[Pelvis] = AboutY(f.Turn.x) * AboutX(-f.Turn.y) * AboutZ(-f.Turn.z) * AboutY(f.Hips.x) * AboutX(-f.Hips.y) * AboutZ(-f.Hips.z);
		const auto bend = [](const glm::vec3& v) { return AboutY(v.y) * AboutX(-v.x) * AboutZ(-v.z); };
		pose.Turn[Spine] = bend(f.Spine);
		pose.Turn[Chest] = bend(f.Chest);
		pose.Turn[Neck] = bend(f.Head * 0.4f);
		pose.Turn[Head] = bend(f.Head * 0.6f);
		pose.Turn[Jaw] = AboutX(-26.0f * f.Mouth);
		pose.Turn[Lids] = AboutX(-88.0f * f.Lids);
		pose.Turn[BrowL] = AboutZ(-22.0f * f.Brow);
		pose.Turn[BrowR] = AboutZ(22.0f * f.Brow);
		pose.Wings = f.Wings;

		for (int side = 0; side < 2; ++side)
		{
			const float x = side == 0 ? -1.0f : 1.0f;
			const ArmPose& arm = side == 0 ? f.LeftArm : f.RightArm;
			const LegPose& leg = side == 0 ? f.LeftLeg : f.RightLeg;
			const std::size_t a = side == 0 ? ShoulderL : ShoulderR;
			const std::size_t l = side == 0 ? ThighL : ThighR;
			pose.Turn[a] = AboutZ(x * arm.Shrug);
			pose.Turn[a + 1] = AboutX(arm.Swing) * AboutZ(x * (arm.Raise + b.ArmsOut)) * AboutY(x * arm.Twist);
			pose.Turn[a + 2] = AboutX(std::max(arm.Elbow, 0.0f)) * AboutY(-x * arm.Roll);
			pose.Turn[a + 3] = AboutZ(-x * arm.Wrist);
			pose.Turn[a + 4] = AboutZ(-x * arm.Curl);
			pose.Turn[a + 5] = AboutZ(-x * arm.Curl * 0.45f) * AboutX(-arm.Curl * 0.3f);
			pose.Turn[l] = AboutX(leg.Swing) * AboutZ(x * (leg.Spread + b.LegsOut)) * AboutY(-x * leg.Twist);
			pose.Turn[l + 1] = AboutX(-std::max(leg.Knee, 0.0f));
			pose.Turn[l + 2] = AboutX(-leg.Point) * AboutZ(-x * b.LegsOut);
			pose.Turn[l + 3] = AboutX(leg.Toe);
		}

		return pose;
	}

	void ComputeJoints(const Skeleton& skeleton, const Pose& pose, Joints& out)
	{
		out[Pelvis] = Frame(pose.Hips, pose.Turn[Pelvis]);

		for (int j = 1; j < skeleton.Count; ++j)
		{
			const std::size_t i = static_cast<std::size_t>(j);
			const glm::quat turn = j < CoreJoints ? pose.Turn[i] : glm::quat(1, 0, 0, 0);
			out[i] = out[static_cast<std::size_t>(skeleton.Parent[i])] * Frame(skeleton.Offset[i], turn);
		}
	}

	void ReachLeg(const Skeleton& skeleton, Pose& pose, Joints& joints, bool right, const glm::vec3& ankle, const glm::quat& foot, float weight)
	{
		if (weight <= 0.001f)
		{
			return;
		}

		const std::size_t thigh = right ? ThighR : ThighL;
		const glm::vec3 hip = Place(joints[thigh]);
		const glm::vec3 knee = Place(joints[thigh + 1]);
		const glm::vec3 was = Place(joints[thigh + 2]);
		// Halfway there is halfway round the hip, not through it.
		const glm::vec3 down(0, -1, 0);
		const glm::quat round = TurnBetween(UnitOr(was - hip, down), UnitOr(ankle - hip, down));
		glm::vec3 target = weight > 0.999f ? ankle : hip + glm::slerp(glm::quat(1, 0, 0, 0), round, weight) * UnitOr(was - hip, down) * glm::mix(glm::length(was - hip), glm::length(ankle - hip), weight);
		// A calf stops at the thigh.
		const float least = std::sqrt(std::max(skeleton.Body.Thigh * skeleton.Body.Thigh + skeleton.Body.Shin * skeleton.Body.Shin - 1.6f * skeleton.Body.Thigh * skeleton.Body.Shin, 0.0f));

		if (glm::length(target - hip) < least)
		{
			target = hip + UnitOr(target - hip, glm::vec3(0, -1, 0)) * least;
		}

		const glm::quat footWas = TurnOf(joints[thigh + 2]);
		const glm::quat pelvis = TurnOf(joints[Pelvis]);
		// The knee goes to the front, wherever the leg is swung to: where it was only counts as far as that is in front.
		const glm::vec3 along = UnitOr(target - hip, glm::vec3(0, -1, 0));
		const glm::vec3 front = TurnBetween(pelvis * glm::vec3(0, -1, 0), along) * (pelvis * glm::vec3(0, 0, -1));
		glm::vec3 out = knee - hip;
		out -= along * glm::dot(out, along);
		const float bends = glm::length(out) / (0.1f * skeleton.Body.Leg());
		out = UnitOr(out, front);
		const glm::vec3 side = front + out * (1.5f * std::min(bends, 1.0f) * std::max(glm::dot(out, front), 0.0f));
		const glm::vec3 bent = Bend(hip, hip + UnitOr(side - along * glm::dot(side, along), front) * skeleton.Body.Leg(), target, skeleton.Body.Thigh, skeleton.Body.Shin, front);
		glm::quat upper = TurnBetween(UnitOr(knee - hip, glm::vec3(0, -1, 0)), UnitOr(bent - hip, glm::vec3(0, -1, 0))) * TurnOf(joints[thigh]);
		// And the thigh turns with its knee, or the skin between them is wrung.
		const glm::vec3 up = UnitOr(hip - bent, glm::vec3(0, 1, 0));
		const glm::vec3 knees = side - along * glm::dot(side, along);
		const glm::vec3 back = UnitOr(up * glm::dot(knees, up) - knees, upper * glm::vec3(0, 0, 1));
		upper = glm::slerp(upper, glm::quat_cast(glm::mat3(glm::cross(up, back), up, back)), weight);
		pose.Turn[thigh] = glm::normalize(glm::inverse(pelvis) * upper);
		const glm::quat shinWas = upper * pose.Turn[thigh + 1];
		const glm::quat shin = TurnBetween(shinWas * glm::vec3(0, -1, 0), UnitOr(target - bent, glm::vec3(0, -1, 0))) * shinWas;
		pose.Turn[thigh + 1] = glm::normalize(glm::inverse(upper) * shin);
		pose.Turn[thigh + 2] = glm::normalize(glm::inverse(shin) * glm::slerp(footWas, foot, weight));
		Below(skeleton, pose, joints, static_cast<int>(thigh));
	}

	void ReachArm(const Skeleton& skeleton, Pose& pose, Joints& joints, bool right, const glm::vec3& palm, float weight)
	{
		if (weight <= 0.001f)
		{
			return;
		}

		const std::size_t arm = right ? ArmR : ArmL;
		const float reach = skeleton.Body.Forearm + skeleton.Body.Palm * 0.75f;
		const glm::vec3 root = Place(joints[arm]);
		const glm::vec3 elbow = Place(joints[arm + 1]);
		const glm::vec3 was = Place(joints[arm + 2]) + glm::vec3(joints[arm + 2] * glm::vec4(0, -skeleton.Body.Palm * 0.75f, 0, 0));
		const glm::vec3 target = glm::mix(was, palm, weight);
		const glm::vec3 side = glm::vec3(joints[Chest] * glm::vec4(right ? 0.7f : -0.7f, -0.7f, 0.25f, 0.0f));
		const glm::vec3 bent = Bend(root, elbow, target, skeleton.Body.UpperArm, reach, side);
		const glm::quat shoulder = TurnOf(joints[arm - 1]);
		const glm::quat upper = TurnBetween(UnitOr(elbow - root, glm::vec3(0, -1, 0)), UnitOr(bent - root, glm::vec3(0, -1, 0))) * TurnOf(joints[arm]);
		pose.Turn[arm] = glm::normalize(glm::inverse(shoulder) * upper);
		const glm::quat foreWas = upper * pose.Turn[arm + 1];
		const glm::quat fore = TurnBetween(foreWas * glm::vec3(0, -1, 0), UnitOr(target - bent, glm::vec3(0, -1, 0))) * foreWas;
		pose.Turn[arm + 1] = glm::normalize(glm::inverse(upper) * fore);
		// The hand comes into line with the forearm the more it is sent somewhere.
		pose.Turn[arm + 2] = glm::normalize(glm::slerp(pose.Turn[arm + 2], glm::quat(1, 0, 0, 0), weight * 0.85f));
		Below(skeleton, pose, joints, static_cast<int>(arm));
	}

	namespace
	{

		// Where cloth at `p` (model space) goes that must not lie in the trunk or the thighs.
		glm::vec3 OutOfTheBody(const Chain& chain, const Joints& joints, glm::vec3 p)
		{
			const auto place = [&](Joint joint) { return glm::vec3(joints[joint][3]); };
			const auto along = [](const glm::vec3& a, const glm::vec3& b, const glm::vec3& at)
			{
				const glm::vec3 line = b - a;
				return Saturate(glm::dot(at - a, line) / std::max(glm::dot(line, line), 1.0e-6f));
			};
			const float way = chain.Points.back().z < 0.0f ? -1.0f : 1.0f; // Behind, or before.

			if (chain.Body > 0.0f)
			{
				const bool high = along(place(Spine), place(Chest), p) > 0.0f;
				const Joint a = high ? Spine : Pelvis;
				const Joint b = high ? Chest : Spine;
				const float t = along(place(a), place(b), p);
				const glm::vec3 out = UnitOr(glm::mix(glm::vec3(joints[a][2]), glm::vec3(joints[b][2]), t), glm::vec3(0, 0, 1)) * way;
				p += out * std::max(chain.Body - glm::dot(p - glm::mix(place(a), place(b), t), out), 0.0f);
			}

			if (chain.Legs > 0.0f)
			{
				for (const auto& [hip, knee] : { std::pair{ ThighL, ShinL }, std::pair{ ThighR, ShinR } })
				{
					const glm::vec3 middle = glm::mix(place(hip), place(knee), along(place(hip), place(knee), p));
					const glm::vec3 off = p - middle;

					if (const float d = glm::length(off); d < chain.Legs)
					{
						// Out the side the cloth hangs on, never through to the other.
						const glm::vec3 out = UnitOr(glm::vec3(joints[Pelvis][2]), glm::vec3(0, 0, 1)) * way;
						const glm::vec3 to = UnitOr(off + out * (chain.Legs * 0.5f + std::max(-glm::dot(off, out), 0.0f)), out);
						p = middle + to * chain.Legs;
					}
				}
			}

			return p;
		}

	} // namespace

	void Swinging::Update(const Skeleton& skeleton, Joints& joints, const glm::mat4& world, float scale, float dt, float time, float wings, float excite)
	{
		if (skeleton.Count == CoreJoints)
		{
			return;
		}

		const glm::mat4 inverse = glm::inverse(world);
		const bool still = !ready || dt <= 0.0f;
		const int steps = std::clamp(static_cast<int>(std::ceil(dt * 120.0f)), 1, 8);
		const float h = std::min(dt, 0.066f) / static_cast<float>(steps);

		for (const Chain& chain : skeleton.Chains)
		{
			const int count = static_cast<int>(chain.Points.size()) - 1;
			const float side = chain.Points.back().x < 0.0f ? -1.0f : 1.0f;

			for (int k = 0; k < count; ++k)
			{
				const std::size_t j = static_cast<std::size_t>(chain.First + k);

				if (j >= static_cast<std::size_t>(skeleton.Count))
				{
					break;
				}

				const std::size_t e = j - CoreJoints;
				const glm::mat4& parent = joints[static_cast<std::size_t>(skeleton.Parent[j])];
				const glm::vec3 origin = glm::vec3(parent * glm::vec4(skeleton.Offset[j], 1.0f));
				glm::quat turn = TurnOf(parent);
				const float n = static_cast<float>(k);

				switch (chain.Alive)
				{
				case Chain::Life::Wave:
					turn = turn * AboutY((9.0f + 9.0f * excite) * std::sin(time * (1.7f + 4.5f * excite) - n * 0.8f)) * AboutX(4.0f * std::sin(time * 1.1f - n));
					break;
				case Chain::Life::Ear:
				{
					const float beat = std::fmod(time + side * 1.3f + 7.0f, 4.3f);
					turn = turn * AboutZ(side * (beat < 0.3f ? 16.0f * std::sin(beat * 21.0f) * (1.0f - beat / 0.3f) : 0.0f));
					break;
				}
				case Chain::Life::Writhe:
					turn = turn * AboutX((8.0f + 8.0f * excite) * std::sin(time * 1.9f + side * 1.1f - n * 1.1f)) * AboutZ((7.0f + 6.0f * excite) * std::sin(time * 1.3f + side * 2.3f - n * 0.9f));
					break;
				case Chain::Life::Wing:
				{
					const float open = Saturate(wings);
					const float beat = std::max(wings - 1.0f, 0.0f) * std::sin(time * 17.0f - n * 0.9f);
					// Modelled folded: opening lifts the shoulder and straightens the rest.
					const float lift = open * (k == 0 ? 34.0f : k == 1 ? 62.0f : 12.0f);
					turn = turn * AboutZ(side * (lift + 38.0f * beat));
					break;
				}
				case Chain::Life::None:
					break;
				}

				const glm::vec3 bone = chain.Points[static_cast<std::size_t>(k + 1)] - chain.Points[static_cast<std::size_t>(k)];
				const float length = std::max(glm::length(bone), 1.0e-4f);
				const glm::vec3 along = turn * (bone / length);
				const glm::vec3 from = glm::vec3(world * glm::vec4(origin, 1.0f));
				const glm::vec3 rest = glm::vec3(world * glm::vec4(origin + along * length, 1.0f));

				if (still || glm::dot(rest - tip[e], rest - tip[e]) > 2.25f)
				{
					tip[e] = !ready || glm::dot(rest - tip[e], rest - tip[e]) > 2.25f ? rest : tip[e];
					speed[e] = still && ready ? speed[e] : glm::vec3(0.0f);
				}
				else
				{
					glm::vec3 p = tip[e];
					glm::vec3 v = speed[e];
					// The way there is walked in steps: at a low frame rate it swings the same. It is
					// carried along with the body but for a little that the air holds back.
					const glm::vec3 carried = (rest - home[e]) / dt * 0.93f;
					const float keep = std::exp(-chain.Damp * h);

					for (int s = 0; s < steps; ++s)
					{
						const glm::vec3 there = glm::mix(home[e], rest, static_cast<float>(s + 1) / static_cast<float>(steps));
						v += ((there - p) * chain.Stiff - glm::vec3(0.0f, 9.8f * chain.Weight, 0.0f)) * h;
						v = carried + (v - carried) * keep;
						p += v * h;
					}

					const float reach = length * scale;
					glm::vec3 way = UnitOr(p - from, UnitOr(rest - from, glm::vec3(0, -1, 0)));
					const glm::vec3 shape = UnitOr(rest - from, way);
					const float bent = std::acos(std::clamp(glm::dot(way, shape), -1.0f, 1.0f));

					if (bent > chain.Most)
					{
						way = UnitOr(glm::mix(shape, way, chain.Most / bent), shape);
						v *= 0.6f;
					}

					// Tails and tapes lie on the turf, not in it.
					const float floor = 0.02f - from.y;

					if (way.y * reach < floor && from.y > 0.03f)
					{
						way = UnitOr(glm::vec3(way.x, 0.0f, way.z), glm::vec3(1, 0, 0)) * std::sqrt(std::max(1.0f - floor * floor / (reach * reach), 0.0f)) + glm::vec3(0.0f, floor / reach, 0.0f);
						v.y = std::max(v.y, 0.0f);
					}

					tip[e] = from + way * reach;
					speed[e] = v;
				}

				home[e] = rest;

				glm::vec3 local = UnitOr(glm::vec3(inverse * glm::vec4(tip[e], 1.0f)) - origin, along);

				if (chain.Body > 0.0f || chain.Legs > 0.0f)
				{
					local = UnitOr(OutOfTheBody(chain, joints, origin + local * length) - origin, local);
					tip[e] = glm::vec3(world * glm::vec4(origin + local * length, 1.0f));
				}

				joints[j] = Frame(origin, TurnBetween(along, local) * turn);
			}
		}

		ready = true;
	}

	void ComputePalette(const Skeleton& skeleton, const Joints& joints, std::vector<std::array<float, 12>>& palette)
	{
		palette.resize(static_cast<std::size_t>(skeleton.Count));

		for (std::size_t j = 0; j < palette.size(); ++j)
		{
			const glm::mat4 m = joints[j] * skeleton.Unsculpt[j];

			for (int row = 0; row < 3; ++row)
			{
				for (int column = 0; column < 4; ++column)
				{
					palette[j][static_cast<std::size_t>(row * 4 + column)] = m[column][row];
				}
			}
		}
	}

} // namespace SuperStrikers::Art
