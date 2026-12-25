#include "Cast/ManCatMoves.h"

#include "Engine/Jobs/HelperTasks.h"
#include "Engine/Math/Easing.h"
#include "Engine/Systems/Project/ClipFolder.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <deque>
#include <iostream>
#include <mutex>
#include <numbers>
#include <optional>
#include <string>

namespace ManCat
{

	using Swim::Animation::ChannelBinding;
	using Swim::Animation::ChannelClip;

	namespace
	{

		constexpr std::size_t ClipCount = static_cast<std::size_t>(ClipId::Count);
		constexpr std::size_t MotionCount = static_cast<std::size_t>(Motion::Count);

		constexpr std::array<std::string_view, ClipCount> ClipFiles{
			"Fights/Jab Left",
			"Fights/Cross Right",
			"Fights/Hook Left",
			"Fights/Uppercut Right",
			"Fights/Front Kick Right",
			"Fights/Roundhouse Left",
			"Fights/Knee Right",
			"Fights/Elbow Left",
			"Fights/Tail Whip",
			"Fights/Flying Kick",
			"Fights/Backfist Right",
			"Fights/Drop Kick",
			"Fights/Counter",
			"Fights/Cape Stun",
			"Fights/Ground Pound",
			"Fights/Throw Gadget",
			"Fights/Fire Gadget",
			"Hurt/Hit",
			"Fights/Critical Uppercut",
			"Fights/Spin Kick",
			"Fights/Flip",
			"Hurt/Get Up",
			"Thugs/Bat Windup",
			"Thugs/Bat Swing",
			"Thugs/Punch Windup",
			"Thugs/Punch",
			"Thugs/Chair Lift",
			"Thugs/Chair Throw",
			"Thugs/Ninja Windup",
			"Thugs/Ninja Strike",
			"Fights/Block",
			"Fights/Taunt",
			"Fights/Hammerfist Right",
			"Fights/Side Kick Left",
			"Fights/Axe Kick Right",
			"Fights/Body Hook Right",
			"Fights/Headbutt",
			"Fights/Sweep Left",
			"Fights/Jump Knee Left",
			"Fights/Spin Elbow Right",
			"Fights/Haymaker",
			"Fights/Double Palm",
			"Fights/Low Kick Right",
			"Fights/Push Kick Left",
			"Fights/Elbow Down Right",
			"Fights/Jump Spin Kick",
			"Thugs/Hook Windup",
			"Thugs/Hook",
			"Thugs/Kick Windup",
			"Thugs/Kick",
			"Thugs/Bat Side Windup",
			"Thugs/Bat Side",
			"Thugs/Ninja Spin Windup",
			"Thugs/Ninja Spin",
			"Hurt/Hit Head",
			"Hurt/Hit Gut",
			"Hurt/Hit Spin",
		};
		static_assert(!ClipFiles.back().empty());

		constexpr std::array<std::string_view, MotionCount> MotionFiles{
			"Idle/At Ease",
			"Idle/Breathing",
			"Idle/Look About",
			"Idle/On Guard",
			"Idle/Bounce",
			"Idle/Perch",
			"Idle/Perch Look",
			"Movement/Walk",
			"Movement/Jog",
			"Movement/Sprint",
			"Movement/Brake",
			"Movement/Pivot Left",
			"Movement/Slide",
			"Air/Rise and Fall",
			"Air/Leap",
			"Air/Grapple",
			"Air/Launch",
			"Air/Glide",
			"Air/Dive",
			"Air/Bank Left",
			"Air/Paddle",
			"Hurt/Dizzy",
			"Hurt/Frozen",
			"Hurt/Lying",
		};
		static_assert(!MotionFiles.back().empty());

		constexpr std::array<std::string_view, JointCount + 1> Parts{ "Pelvis", "Spine", "Chest", "Neck", "Head", "Left Shoulder", "Left Arm", "Left Forearm",
			"Left Hand", "Right Shoulder", "Right Arm", "Right Forearm", "Right Hand", "Left Thigh", "Left Shin", "Left Foot", "Right Thigh", "Right Shin",
			"Right Foot", "Tail 1", "Tail 2", "Tail 3", "Tail 4", "Left Ear", "Right Ear", "Body" };

		struct BoundClip
		{
			std::shared_ptr<const ChannelClip> File;
			ChannelBinding Bound;

			Shape At(float at) const
			{
				Shape shape;

				if (File)
				{
					Bound.Sample(*File, at, { &shape.Degrees[0].x, ShapeChannels });
				}

				return shape;
			}
		};

		struct Book
		{
			std::array<Clip, ClipCount> Clips;
			std::array<BoundClip, MotionCount> Motions;
		};

		struct Library
		{
			std::mutex Lock;
			std::shared_ptr<const Engine::ProjectFiles> From;
			std::optional<Engine::ClipFolder> Files;
			std::deque<std::shared_ptr<const Book>> Books; // The last few: somebody may hold a clip of one.
			std::atomic<const Book*> Now{ nullptr };
		};

		Library& Shared()
		{
			static Library library;
			return library;
		}

		// All joints at the time of every key: Sample goes on from there.
		Clip ToClip(const BoundClip& from)
		{
			Clip clip;

			for (const float at : from.File->GetTimes())
			{
				clip.Keys.emplace_back(at, ToPose(from.At(at)));
			}

			clip.Duration = std::max(from.File->GetEnd(), 0.05f);

			for (const auto& event : from.File->Events)
			{
				clip.Impact = event.Name == "Impact" ? event.At : clip.Impact;
			}

			return clip;
		}

		// With the lock.
		const Book* Bind(Library& library)
		{
			const auto& clips = *library.Files->Get();
			auto book = std::make_shared<Book>();
			const auto find = [&](std::string_view name)
			{
				BoundClip bound;

				if (const auto found = clips.find(name); found != clips.end())
				{
					std::vector<std::string> unknown;
					bound.File = found->second;
					bound.Bound = ChannelBinding(*bound.File, GetChannelNames(), &unknown);

					for (const std::string& channel : unknown)
					{
						std::cerr << "[ManCat] Assets/Animations/" << name << ".swimanim: nobody has a \"" << channel << "\"\n";
					}
				}
				else
				{
					std::cerr << "[ManCat] Assets/Animations/" << name << ".swimanim is missing\n";
				}

				return bound;
			};

			for (std::size_t i = 0; i < ClipCount; ++i)
			{
				if (const BoundClip bound = find(ClipFiles[i]); bound.File)
				{
					book->Clips[i] = ToClip(bound);
				}
			}

			for (std::size_t i = 0; i < MotionCount; ++i)
			{
				book->Motions[i] = find(MotionFiles[i]);
			}

			for (const std::string& problem : library.Files->GetProblems())
			{
				std::cerr << "[ManCat] " << problem << '\n';
			}

			library.Books.push_back(book);

			while (library.Books.size() > 8)
			{
				library.Books.pop_front();
			}

			library.Now.store(book.get(), std::memory_order_release);
			return book.get();
		}

		const Book& GetBook()
		{
			Library& library = Shared();

			if (const Book* now = library.Now.load(std::memory_order_acquire))
			{
				return *now;
			}

			std::scoped_lock lock(library.Lock);

			if (!library.Files)
			{
				static const Book empty;
				return empty;
			}

			const Book* now = library.Now.load(std::memory_order_acquire);
			return now ? *now : *Bind(library); // Waits until they are read.
		}

	} // namespace

	const std::array<std::string_view, ShapeChannels>& GetChannelNames()
	{
		static const auto names = []
		{
			std::array<std::string, ShapeChannels> made;

			for (std::size_t i = 0; i < ShapeChannels; ++i)
			{
				made[i] = std::string(Parts[i / 3]) + ' ' + "XYZ"[i % 3];
			}

			return made;
		}();
		static const auto views = []
		{
			std::array<std::string_view, ShapeChannels> made;
			std::copy(names.begin(), names.end(), made.begin());
			return made;
		}();
		return views;
	}

	Swim::Animation::ChannelRig DescribeChannels()
	{
		Swim::Animation::ChannelRig rig;

		for (std::size_t i = 0; i < ShapeChannels; ++i)
		{
			const std::size_t part = i / 3;
			const std::size_t axis = i % 3;
			const bool body = part == JointCount;
			const bool limb = part >= ShoulderL && part <= FootR;
			Swim::Animation::RigChannel channel;
			channel.Name = GetChannelNames()[i];
			channel.Group = Parts[part];
			channel.Label = channel.Name.back();
			channel.Least = body ? -2.0f : -180.0f;
			channel.Most = -channel.Least;
			channel.Step = body ? 0.01f : 1.0f;

			if (body)
			{
				constexpr std::array<const char*, 3> tips{ "Metres to the right.", "Metres up.", "Metres back." };
				channel.Tooltip = tips[axis];
				channel.Flips = axis == 0;
			}
			else
			{
				constexpr std::array<const char*, 3> limbs{ "Forward.", "Turned to the left.", "Sideways, to the right." };
				constexpr std::array<const char*, 3> trunk{ "Leaning back.", "Turned to the left.", "Leaning to the left." };
				channel.Tooltip = (limb ? limbs : trunk)[axis];
				channel.Flips = axis != 0;

				if (const Joint twin = GetTwin(static_cast<Joint>(part)); twin != part)
				{
					channel.Mirror = GetChannelNames()[static_cast<std::size_t>(twin) * 3 + axis];
				}
			}

			rig.Channels.push_back(std::move(channel));
		}

		return rig;
	}

	Pose ToPose(const Shape& shape)
	{
		Pose pose;

		for (std::size_t i = 0; i < JointCount; ++i)
		{
			pose.Rotation[i] = Euler(shape.Degrees[i].x, shape.Degrees[i].y, shape.Degrees[i].z);
		}

		pose.Offset = shape.Offset;
		return pose;
	}

	Pose PoseOf(const ChannelClip& file, float at)
	{
		Shape shape;
		ChannelBinding(file, GetChannelNames()).Sample(file, at, { &shape.Degrees[0].x, ShapeChannels });
		return ToPose(shape);
	}

	Shape Mix(const Shape& a, const Shape& b, float t)
	{
		Shape out;

		for (std::size_t i = 0; i < JointCount; ++i)
		{
			out.Degrees[i] = glm::mix(a.Degrees[i], b.Degrees[i], t);
		}

		out.Offset = glm::mix(a.Offset, b.Offset, t);
		return out;
	}

	Shape Sum(const Shape& a, const Shape& b, float weight)
	{
		Shape out = a;

		for (std::size_t i = 0; i < JointCount; ++i)
		{
			out.Degrees[i] += b.Degrees[i] * weight;
		}

		out.Offset += b.Offset * weight;
		return out;
	}

	Shape Mirror(const Shape& shape)
	{
		Shape out;

		for (std::size_t i = 0; i < JointCount; ++i)
		{
			out.Degrees[GetTwin(static_cast<Joint>(i))] = shape.Degrees[i] * glm::vec3(1.0f, -1.0f, -1.0f);
		}

		out.Offset = shape.Offset * glm::vec3(-1.0f, 1.0f, 1.0f);
		return out;
	}

	std::string_view GetFileName(ClipId id) { return ClipFiles[static_cast<std::size_t>(id)]; }

	std::string_view GetFileName(Motion motion) { return MotionFiles[static_cast<std::size_t>(motion)]; }

	Shape SampleMotion(Motion motion, float at) { return GetBook().Motions[static_cast<std::size_t>(motion)].At(at); }

	Shape PlayMotion(Motion motion, float seconds)
	{
		const BoundClip& clip = GetBook().Motions[static_cast<std::size_t>(motion)];
		return clip.At(clip.File && clip.File->Loop > 0.0f ? seconds / clip.File->Loop : seconds);
	}

	const Clip& GetClip(ClipId id) { return GetBook().Clips[static_cast<std::size_t>(id)]; }

	void PrepareMoves(std::shared_ptr<const Engine::ProjectFiles> files)
	{
		Library& library = Shared();
		std::scoped_lock lock(library.Lock);

		if (!files || library.From == files)
		{
			return;
		}

		static const bool stops = (Swim::Jobs::AtShutdown(
									   []
									   {
										   if (Shared().Files)
										   {
											   Shared().Files->Stop();
										   }
									   }),
			true);
		static_cast<void>(stops);
		library.From = files;
		library.Files.emplace(std::move(files), "Assets/Animations");
		library.Now = nullptr;
	}

	bool UpdateMoves()
	{
		Library& library = Shared();
		std::scoped_lock lock(library.Lock);

		if (!library.Files || !library.Files->Update())
		{
			return false;
		}

		Bind(library);
		return true;
	}

	// --- Standing ---------------------------------------------------------------------

	Pose IdlePose(float time, bool guard)
	{
		// At ease the weight drifts from one leg to the other; on guard he bounces on his toes. The
		// cycles differ in length, so together they hardly ever repeat.
		const Shape base = guard ? Sum(PlayMotion(Motion::OnGuard, time), PlayMotion(Motion::Bounce, time))
								 : Sum(PlayMotion(Motion::AtEase, time), PlayMotion(Motion::Breathing, time));
		return Add(ToPose(base), ToPose(PlayMotion(Motion::LookAbout, time)), guard ? 0.5f : 1.0f);
	}

	Pose PerchPose(float time) { return Add(ToPose(PlayMotion(Motion::Perch, time)), ToPose(PlayMotion(Motion::PerchLook, time)), 1.0f); }

	Pose DizzyPose(float time) { return ToPose(PlayMotion(Motion::Dizzy, time)); }

	Pose FrozenPose() { return ToPose(SampleMotion(Motion::Frozen, 0.0f)); }

	Pose LyingPose() { return ToPose(SampleMotion(Motion::Lying, 0.0f)); }

	// --- On the ground ----------------------------------------------------------------

	Pose StridePose(float phase, float speed, float turn)
	{
		const float at = phase / (2.0f * std::numbers::pi_v<float>);
		const Shape jog = SampleMotion(Motion::Jog, at);
		Shape shape = speed < 1.0f ? Mix(SampleMotion(Motion::Walk, at), jog, std::max(speed, 0.0f))
								   : Mix(jog, SampleMotion(Motion::Sprint, at), std::min(speed - 1.0f, 1.0f));
		// Leaning into the turn, the head level and looking where it goes.
		const float lean = std::clamp(turn, -1.0f, 1.0f);
		shape.Degrees[Pelvis].z += 6.0f * lean;
		shape.Degrees[Spine] += glm::vec3(0.0f, 8.0f, 5.0f) * lean;
		shape.Degrees[Chest].y += 6.0f * lean;
		shape.Degrees[Head] += glm::vec3(0.0f, 18.0f, -6.0f) * lean;
		shape.Degrees[ThighL].z -= 3.0f * lean;
		shape.Degrees[ThighR].z -= 3.0f * lean;
		return ToPose(shape);
	}

	Pose BrakePose() { return ToPose(SampleMotion(Motion::Brake, 0.0f)); }

	Pose PivotPose(bool left)
	{
		const Shape shape = SampleMotion(Motion::Pivot, 0.0f);
		return ToPose(left ? shape : Mirror(shape));
	}

	Pose SlidePose(float progress) { return ToPose(SampleMotion(Motion::Slide, std::clamp(progress, 0.0f, 1.0f))); }

	// --- In the air -------------------------------------------------------------------

	Pose AirPose(float rising) { return ToPose(SampleMotion(Motion::Air, std::clamp(rising, 0.0f, 1.0f))); }

	Pose LeapPose(float progress) { return ToPose(SampleMotion(Motion::Leap, std::clamp(progress, 0.0f, 1.0f))); }

	Pose GrapplePose(float time) { return ToPose(PlayMotion(Motion::Grapple, time)); }

	Pose GlidePose(float dive, float bank)
	{
		Shape shape = Mix(SampleMotion(Motion::Glide, 0.0f), SampleMotion(Motion::Dive, 0.0f), std::clamp(dive, 0.0f, 1.0f));
		shape.Degrees[Pelvis].z += bank * 22.0f;
		return ToPose(shape);
	}

	Pose GlidePose(float dive, float bank, float time, float speed)
	{
		const float b = std::clamp(bank, -1.0f, 1.0f); // Positive: turning left.
		const float wind = std::clamp((speed - 8.0f) / 26.0f, 0.0f, 1.0f);
		Shape turn = SampleMotion(Motion::BankLeft, 0.0f);

		for (const Joint wing : { ArmL, ArmR, ForearmL, ForearmR })
		{
			turn.Degrees[wing] *= 1.0f - std::clamp(dive, 0.0f, 1.0f); // Folded in a dive: nothing to bank with.
		}

		Shape layer = Sum(PlayMotion(Motion::Paddle, time), b < 0.0f ? Mirror(turn) : turn, std::abs(b));
		// Shivering in the rush of air: quick and small, harder the faster he flies, never in step.
		const float f1 = std::sin(time * 23.0f) + 0.6f * std::sin(time * 37.0f + 1.1f);
		const float f2 = std::sin(time * 19.0f + 2.0f) + 0.6f * std::sin(time * 41.0f + 0.3f);
		const float shiver = 1.5f + 4.5f * wind;
		layer.Degrees[ThighL].x += shiver * 0.5f * f1;
		layer.Degrees[ThighR].x += shiver * 0.5f * f2;
		layer.Degrees[ShinL].x += shiver * f2;
		layer.Degrees[ShinR].x += shiver * f1;
		layer.Degrees[FootL].x += shiver * 1.2f * f1;
		layer.Degrees[FootR].x += shiver * 1.2f * f2;
		layer.Degrees[ArmL] += glm::vec3(0.4f * f2, 0.0f, 0.6f * f1) * shiver;
		layer.Degrees[ArmR] += glm::vec3(0.4f * f1, 0.0f, 0.6f * f2) * shiver;
		return Add(GlidePose(dive, 0.0f), ToPose(layer), 1.0f);
	}

	Pose LaunchPose(float time, float over)
	{
		Shape bullet = SampleMotion(Motion::Launch, time);
		const float flutter = std::sin(time * 23.0f) * 1.5f; // The wind.
		bullet.Degrees[ShinL].x += flutter;
		bullet.Degrees[ShinR].x -= flutter;
		// Nosing over at the top into the glide's shape, the arms starting to open.
		return Lerp(ToPose(bullet), GlidePose(0.55f, 0.0f), Engine::Smooth01(std::clamp(over, 0.0f, 1.0f)) * 0.9f);
	}

} // namespace ManCat
