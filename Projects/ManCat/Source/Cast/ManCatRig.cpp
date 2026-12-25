#include "Cast/ManCatRig.h"
#include "Engine/Math/Easing.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>

namespace ManCat
{

	namespace
	{

		constexpr float Pi = std::numbers::pi_v<float>;

		// --- Skeleton -------------------------------------------------------------------------

		const std::array<int, JointCount> ParentTable = {
			-1,			  // Pelvis
			Pelvis,		  // Spine
			Spine,		  // Chest
			Chest,		  // Neck
			Neck,		  // Head
			Chest,		  // ShoulderL
			ShoulderL,	  // ArmL
			ArmL,		  // ForearmL
			ForearmL,	  // HandL
			Chest,		  // ShoulderR
			ShoulderR,	  // ArmR
			ArmR,		  // ForearmR
			ForearmR,	  // HandR
			Pelvis,		  // ThighL
			ThighL,		  // ShinL
			ShinL,		  // FootL
			Pelvis,		  // ThighR
			ThighR,		  // ShinR
			ShinR,		  // FootR
			Pelvis,		  // Tail1
			Tail1,		  // Tail2
			Tail2,		  // Tail3
			Tail3,		  // Tail4
			Head,		  // EarL
			Head,		  // EarR
		};

		const std::array<glm::vec3, JointCount> BindTable = {
			glm::vec3(0.0f, 0.98f, 0.0f),	   // Pelvis
			glm::vec3(0.0f, 1.12f, 0.0f),	   // Spine
			glm::vec3(0.0f, 1.32f, 0.0f),	   // Chest
			glm::vec3(0.0f, 1.52f, 0.0f),	   // Neck
			glm::vec3(0.0f, 1.62f, 0.0f),	   // Head
			glm::vec3(-0.08f, 1.46f, 0.0f),	   // ShoulderL
			glm::vec3(-0.2f, 1.45f, 0.0f),	   // ArmL
			glm::vec3(-0.2f, 1.17f, 0.0f),	   // ForearmL
			glm::vec3(-0.2f, 0.92f, 0.0f),	   // HandL
			glm::vec3(0.08f, 1.46f, 0.0f),	   // ShoulderR
			glm::vec3(0.2f, 1.45f, 0.0f),	   // ArmR
			glm::vec3(0.2f, 1.17f, 0.0f),	   // ForearmR
			glm::vec3(0.2f, 0.92f, 0.0f),	   // HandR
			glm::vec3(-0.1f, 0.95f, 0.0f),	   // ThighL
			glm::vec3(-0.1f, 0.52f, 0.0f),	   // ShinL
			glm::vec3(-0.1f, 0.09f, 0.0f),	   // FootL
			glm::vec3(0.1f, 0.95f, 0.0f),	   // ThighR
			glm::vec3(0.1f, 0.52f, 0.0f),	   // ShinR
			glm::vec3(0.1f, 0.09f, 0.0f),	   // FootR
			glm::vec3(0.0f, 0.93f, 0.11f),	   // Tail1
			glm::vec3(0.0f, 0.84f, 0.36f),	   // Tail2
			glm::vec3(0.0f, 0.82f, 0.62f),	   // Tail3
			glm::vec3(0.0f, 0.88f, 0.86f),	   // Tail4
			glm::vec3(-0.055f, 1.79f, 0.01f),  // EarL
			glm::vec3(0.055f, 1.79f, 0.01f),   // EarR
		};

	} // namespace

	// --- Pose -----------------------------------------------------------------------------------

	Pose::Pose()
	{
		Rotation.fill(glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
	}

	glm::quat Euler(float x, float y, float z)
	{
		// X first, then Y, then Z (applied to the joint's frame in that order).
		const glm::quat qx = glm::angleAxis(glm::radians(x), glm::vec3(1, 0, 0));
		const glm::quat qy = glm::angleAxis(glm::radians(y), glm::vec3(0, 1, 0));
		const glm::quat qz = glm::angleAxis(glm::radians(z), glm::vec3(0, 0, 1));
		return qy * qz * qx;
	}

	Pose MakePose(std::initializer_list<JointAngles> angles, const glm::vec3& offset)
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

	Pose Lerp(const Pose& a, const Pose& b, float t)
	{
		Pose out;

		for (std::size_t i = 0; i < JointCount; ++i)
		{
			out.Rotation[i] = glm::slerp(a.Rotation[i], b.Rotation[i], t);
		}

		out.Offset = glm::mix(a.Offset, b.Offset, t);
		return out;
	}

	Pose Add(const Pose& a, const Pose& b, float weight)
	{
		Pose out = a;

		for (std::size_t i = 0; i < JointCount; ++i)
		{
			out.Rotation[i] = a.Rotation[i] * glm::slerp(glm::quat(1.0f, 0.0f, 0.0f, 0.0f), b.Rotation[i], weight);
		}

		out.Offset += b.Offset * weight;
		return out;
	}

	const std::array<int, JointCount>& Parents()
	{
		return ParentTable;
	}

	const std::array<glm::vec3, JointCount>& BindPositions()
	{
		return BindTable;
	}

	JointMatrices ComputeJoints(const Pose& pose)
	{
		JointMatrices joints;

		for (std::size_t i = 0; i < JointCount; ++i)
		{
			const int parent = ParentTable[i];
			const glm::mat4 rotation = glm::mat4_cast(pose.Rotation[i]);

			if (parent < 0)
			{
				joints[i] = glm::translate(glm::mat4(1.0f), BindTable[i] + pose.Offset) * rotation;
			}
			else
			{
				joints[i] = joints[parent] * glm::translate(glm::mat4(1.0f), BindTable[i] - BindTable[parent]) * rotation;
			}
		}

		return joints;
	}

	namespace
	{
		// The rotation taking unit vector a onto unit vector b.
		glm::quat Between(const glm::vec3& a, const glm::vec3& b)
		{
			const float d = glm::clamp(glm::dot(a, b), -1.0f, 1.0f);

			if (d > 0.99999f)
			{
				return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
			}

			glm::vec3 axis = glm::cross(a, b);

			if (glm::length(axis) < 1e-6f)
			{
				axis = std::abs(a.x) < 0.9f ? glm::cross(a, glm::vec3(1, 0, 0)) : glm::cross(a, glm::vec3(0, 1, 0));
			}

			return glm::angleAxis(std::acos(d), glm::normalize(axis));
		}

		glm::quat RotationOf(const glm::mat4& m)
		{
			return glm::normalize(glm::quat_cast(glm::mat3(m)));
		}

		// One limb: its end onto `target` (model space). The middle joint bends in the limb's
		// own plane (it never turns sideways), then the root aims the limb; the end keeps its
		// orientation. Knees and elbows bend opposite ways about the side axis: `bend` is +1
		// for a knee, -1 for an elbow.
		void SolveLimb(Pose& pose, Joint thigh, Joint shin, Joint foot, const glm::vec3& target, float bend)
		{
			JointMatrices j = ComputeJoints(pose);
			const glm::vec3 hip(j[thigh][3]);
			const glm::vec3 knee(j[shin][3]);
			const glm::vec3 ankle(j[foot][3]);
			const glm::quat footWorld = RotationOf(j[foot]);
			const float upper = glm::length(knee - hip);
			const float lower = glm::length(ankle - knee);
			const float reach = glm::clamp(glm::length(target - hip), std::abs(upper - lower) + 1e-3f, upper + lower - 1e-3f);

			// The knee: from its interior angle now to the one that gives the reach.
			const glm::vec3 toHip = glm::normalize(hip - knee);
			const glm::vec3 toAnkle = glm::normalize(ankle - knee);
			const float now = std::acos(glm::clamp(glm::dot(toHip, toAnkle), -1.0f, 1.0f));
			const float wanted = std::acos(glm::clamp((upper * upper + lower * lower - reach * reach) / (2.0f * upper * lower), -1.0f, 1.0f));
			// The hinge: the thigh's own side axis (a straight leg has no plane of its own). A
			// knee only bends one way: a turn of -angle about it bends the shin back.
			const glm::vec3 hinge = glm::normalize(glm::vec3(j[thigh][0]));
			const glm::quat kneeTurn = glm::angleAxis((wanted - now) * bend, hinge);
			const glm::quat thighWorld = RotationOf(j[thigh]);
			const glm::quat shinWorld = RotationOf(j[shin]);
			pose.Rotation[shin] = glm::normalize(glm::inverse(thighWorld) * kneeTurn * shinWorld);

			// The hip: aim the leg's new reach at the target.
			j = ComputeJoints(pose);
			const glm::vec3 newAnkle(j[foot][3]);
			const glm::quat aim = Between(glm::normalize(newAnkle - hip), glm::normalize(target - hip));
			const glm::quat parentWorld = RotationOf(j[Parents()[thigh]]);
			pose.Rotation[thigh] = glm::normalize(glm::inverse(parentWorld) * aim * RotationOf(j[thigh]));

			// The foot as it was.
			j = ComputeJoints(pose);
			pose.Rotation[foot] = glm::normalize(glm::inverse(RotationOf(j[shin])) * footWorld);
		}
	} // namespace

	void PlantFeet(Pose& pose, float groundL, float groundR, float weight)
	{
		weight = glm::clamp(weight, 0.0f, 1.0f);
		groundL = glm::clamp(groundL, -0.45f, 0.45f) * weight;
		groundR = glm::clamp(groundR, -0.45f, 0.45f) * weight;

		if (std::abs(groundL) < 0.005f && std::abs(groundR) < 0.005f)
		{
			return;
		}

		JointMatrices j = ComputeJoints(pose);
		const glm::vec3 ankleL(j[FootL][3]);
		const glm::vec3 ankleR(j[FootR][3]);
		// The pelvis drops by the lower foot's ground, so that leg can reach it.
		const float drop = std::min(0.0f, std::min(groundL, groundR));
		pose.Offset.y += drop;
		SolveLimb(pose, ThighL, ShinL, FootL, ankleL + glm::vec3(0.0f, groundL, 0.0f), 1.0f);
		SolveLimb(pose, ThighR, ShinR, FootR, ankleR + glm::vec3(0.0f, groundR, 0.0f), 1.0f);
	}

	void ReachHand(Pose& pose, bool left, const glm::vec3& target, float weight)
	{
		weight = glm::clamp(weight, 0.0f, 1.0f);

		if (weight < 0.001f)
		{
			return;
		}

		const Joint arm = left ? ArmL : ArmR;
		const Joint forearm = left ? ForearmL : ForearmR;
		const Joint hand = left ? HandL : HandR;
		const JointMatrices j = ComputeJoints(pose);
		const glm::vec3 now(j[hand][3]);
		SolveLimb(pose, arm, forearm, hand, glm::mix(now, target, weight), -1.0f);
	}

	void ComputePalette(const JointMatrices& joints, Palette& palette, const glm::mat4& space)
	{
		palette.resize(JointCount);

		for (std::size_t i = 0; i < JointCount; ++i)
		{
			const glm::mat4 m = space * joints[i] * glm::translate(glm::mat4(1.0f), -BindTable[i]);

			for (int r = 0; r < 3; ++r)
			{
				for (int c = 0; c < 4; ++c)
				{
					palette[i][static_cast<std::size_t>(r * 4 + c)] = m[c][r];
				}
			}
		}
	}

	namespace
	{

		glm::vec3 LogOf(const glm::quat& from, const glm::quat& to)
		{
			glm::quat d = glm::conjugate(from) * to;
			d = d.w < 0.0f ? -d : d;
			const glm::vec3 v(d.x, d.y, d.z);
			const float s = glm::length(v);
			return s > 1e-6f ? v * (2.0f * std::atan2(s, d.w) / s) : v * 2.0f;
		}

		glm::quat ExpOf(const glm::vec3& r)
		{
			const float angle = glm::length(r);
			return angle > 1e-6f ? glm::angleAxis(angle, r / angle) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
		}

		// The speed through a key from the slopes on either side: none where the motion turns back
		// on itself, otherwise their harmonic mean, which cannot overshoot either key.
		glm::vec3 KeySpeed(const glm::vec3& before, const glm::vec3& after)
		{
			const float a = glm::length(before);
			const float b = glm::length(after);
			const float along = glm::dot(before, after);

			if (along <= 0.0f || a < 1e-5f || b < 1e-5f)
			{
				return glm::vec3(0.0f);
			}

			return glm::normalize(before / a + after / b) * (2.0f * a * b / (a + b)) * (along / (a * b));
		}

		// One segment of a clip as a cubic through its keys, so every joint keeps its speed across
		// them: no stop, no kink. A blow lands with speed and carries on through its impact key.
		Pose Through(const Clip& clip, std::size_t i, float s)
		{
			const auto& [t0, a] = clip.Keys[i];
			const auto& [t1, b] = clip.Keys[i + 1];
			const float dt = std::max(t1 - t0, 1e-4f);
			const bool struck = clip.Impact > 0.0f && std::abs(t0 - clip.Impact) < 1e-4f;
			const auto* before = i > 0 ? &clip.Keys[i - 1] : nullptr;
			const auto* after = i + 2 < clip.Keys.size() ? &clip.Keys[i + 2] : nullptr;
			const float s2 = s * s;
			const float s3 = s2 * s;
			const float h10 = (s3 - 2.0f * s2 + s) * dt;
			const float h01 = 3.0f * s2 - 2.0f * s3;
			const float h11 = (s3 - s2) * dt;
			const auto curve = [&](const glm::vec3& step, const glm::vec3& previous, const glm::vec3& next)
			{
				const glm::vec3 slope = step / dt;
				glm::vec3 in = before ? KeySpeed(previous, slope) : glm::vec3(0.0f);
				in = struck ? in * 1.25f : in;
				const glm::vec3 outSpeed = after ? KeySpeed(slope, next) : glm::vec3(0.0f);
				return in * h10 + step * h01 + outSpeed * h11;
			};
			const float dtBefore = before ? std::max(t0 - before->first, 1e-4f) : 1.0f;
			const float dtAfter = after ? std::max(after->first - t1, 1e-4f) : 1.0f;
			Pose out;

			for (std::size_t k = 0; k < JointCount; ++k)
			{
				const glm::vec3 step = LogOf(a.Rotation[k], b.Rotation[k]);
				const glm::vec3 previous = before ? LogOf(before->second.Rotation[k], a.Rotation[k]) / dtBefore : glm::vec3(0.0f);
				const glm::vec3 next = after ? LogOf(b.Rotation[k], after->second.Rotation[k]) / dtAfter : glm::vec3(0.0f);
				out.Rotation[k] = glm::normalize(a.Rotation[k] * ExpOf(curve(step, previous, next)));
			}

			out.Offset = a.Offset + curve(b.Offset - a.Offset, before ? (a.Offset - before->second.Offset) / dtBefore : glm::vec3(0.0f),
											  after ? (after->second.Offset - b.Offset) / dtAfter : glm::vec3(0.0f));
			return out;
		}

	} // namespace

	Pose Sample(const Clip& clip, float time)
	{
		if (clip.Keys.empty())
		{
			return MakePose({});
		}

		if (time <= clip.Keys.front().first)
		{
			return clip.Keys.front().second;
		}

		for (std::size_t i = 0; i + 1 < clip.Keys.size(); ++i)
		{
			const auto& [t0, a] = clip.Keys[i];
			const auto& [t1, b] = clip.Keys[i + 1];

			if (time <= t1)
			{
				// Easing at every key stops the limbs dead on each one (robotic). Ease out of
				// the first key and into the last; accelerate into the impact; in between,
				// mostly carry the motion through the key.
				const float s = t1 > t0 ? (time - t0) / (t1 - t0) : 1.0f;

				if (!(clip.Impact > 0.0f && std::abs(t1 - clip.Impact) < 1e-4f))
				{
					return Through(clip, i, s);
				}

				const bool first = i == 0;
				const bool last = i + 2 == clip.Keys.size();
				float shaped;

				if (clip.Impact > 0.0f && std::abs(t1 - clip.Impact) < 1e-4f)
				{
					shaped = glm::mix(s * s, Engine::Smooth01(s), 0.3f); // Whipping into the blow.
				}
				else if (first && last)
				{
					shaped = Engine::Smooth01(s);
				}
				else if (first)
				{
					shaped = glm::mix(s * s, Engine::Smooth01(s), 0.5f); // Starting from rest, carrying on.
				}
				else if (last)
				{
					shaped = glm::mix(s * (2.0f - s), Engine::Smooth01(s), 0.5f); // Settling into the end.
				}
				else
				{
					shaped = glm::mix(s, Engine::Smooth01(s), 0.35f);
				}

				return Lerp(a, b, shaped);
			}
		}

		return clip.Keys.back().second;
	}

	Joint GetTwin(Joint joint)
	{
		static constexpr Joint twins[JointCount] = { Pelvis, Spine, Chest, Neck, Head, ShoulderR, ArmR, ForearmR, HandR, ShoulderL, ArmL, ForearmL, HandL,
			ThighR, ShinR, FootR, ThighL, ShinL, FootL, Tail1, Tail2, Tail3, Tail4, EarR, EarL };
		return twins[joint];
	}

	Pose Mirror(const Pose& pose)
	{
		// Left for right: each joint takes its twin's rotation reflected through the body's
		// middle (the bind pose is symmetric and every bind rotation is identity, so a reflection
		// keeps x and negates y and z).
		Pose out;

		for (std::size_t i = 0; i < JointCount; ++i)
		{
			const glm::quat& q = pose.Rotation[i];
			out.Rotation[GetTwin(static_cast<Joint>(i))] = glm::quat(q.w, q.x, -q.y, -q.z);
		}

		out.Offset = glm::vec3(-pose.Offset.x, pose.Offset.y, pose.Offset.z);
		return out;
	}

	Pose LifeLayer(float time, float seed, float amount)
	{
		// Sums of incommensurate sines: smooth, never repeating, different per character.
		const auto n = [&](float rate, float phase) { return std::sin(time * rate + seed * 1.37f + phase) * 0.6f + std::sin(time * rate * 2.31f + seed * 0.71f + phase * 1.9f) * 0.4f; };
		const float a = std::clamp(amount, 0.0f, 1.0f);
		Pose pose; // Identity: added on top.
		pose.Rotation[Spine] = Euler(1.6f * a * n(0.7f, 0.0f), 2.0f * a * n(0.5f, 1.0f), 1.4f * a * n(0.6f, 2.0f));
		pose.Rotation[Chest] = Euler(1.2f * a * n(0.9f, 3.0f), 1.6f * a * n(0.65f, 4.0f), 1.0f * a * n(0.8f, 5.0f));
		pose.Rotation[Neck] = Euler(2.0f * a * n(0.8f, 6.0f), 3.0f * a * n(0.55f, 7.0f), 0.0f);
		pose.Rotation[Head] = Euler(2.5f * a * n(1.1f, 8.0f), 4.0f * a * n(0.7f, 9.0f), 2.0f * a * n(0.9f, 10.0f));
		pose.Rotation[ArmL] = Euler(3.0f * a * n(0.75f, 11.0f), 0.0f, 2.5f * a * n(0.6f, 12.0f));
		pose.Rotation[ArmR] = Euler(3.0f * a * n(0.8f, 13.0f), 0.0f, 2.5f * a * n(0.62f, 14.0f));
		pose.Rotation[ForearmL] = Euler(4.0f * a * n(1.0f, 15.0f), 0.0f, 0.0f);
		pose.Rotation[ForearmR] = Euler(4.0f * a * n(0.95f, 16.0f), 0.0f, 0.0f);
		pose.Rotation[HandL] = Euler(6.0f * a * n(1.3f, 17.0f), 0.0f, 4.0f * a * n(1.1f, 18.0f));
		pose.Rotation[HandR] = Euler(6.0f * a * n(1.25f, 19.0f), 0.0f, 4.0f * a * n(1.15f, 20.0f));
		return pose;
	}

	void AnimateTail(Pose& pose, float time, float speed, float alert)
	{
		const float stream = std::clamp(speed / 10.0f, 0.0f, 1.0f);
		const float curl = 1.0f - stream;

		for (int i = 0; i < 4; ++i)
		{
			const float fi = float(i);
			const float sway = std::sin(time * (1.6f + 0.6f * stream) - fi * 0.7f) * (8.0f + 6.0f * fi) * (0.4f + 0.6f * curl);
			const float lift = -(10.0f + 18.0f * fi) * curl * 0.5f - 25.0f * alert * (fi == 0 ? 1.0f : 0.3f) + 10.0f * stream * (fi == 0 ? -1.0f : 0.2f);
			pose.Rotation[Tail1 + i] = pose.Rotation[Tail1 + i] * Euler(lift * 0.5f, sway, 0.0f);
		}

		const float twitchL = std::pow(std::max(0.0f, std::sin(time * 0.9f)), 30.0f);
		const float twitchR = std::pow(std::max(0.0f, std::sin(time * 0.7f + 2.0f)), 30.0f);
		pose.Rotation[EarL] = Euler(-6.0f * alert, -10.0f * twitchL, -14.0f * twitchL);
		pose.Rotation[EarR] = Euler(-6.0f * alert, 10.0f * twitchR, 14.0f * twitchR);
	}

} // namespace ManCat
