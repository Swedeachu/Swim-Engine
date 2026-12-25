#include "Art/CastPoses.h"

#include "GameFiles.h"

#include "Engine/Jobs/HelperTasks.h"
#include "Engine/Systems/Project/ClipFolder.h"

#include <algorithm>
#include <atomic>
#include <deque>
#include <iostream>
#include <mutex>
#include <optional>

namespace SuperStrikers::Art
{

	using Swim::Animation::ChannelClip;

	namespace
	{

		struct Library
		{
			std::mutex Lock;
			std::shared_ptr<const Engine::ProjectFiles> From;
			std::optional<Engine::ClipFolder> Files;
			std::deque<std::shared_ptr<const Book>> Books; // The last few: somebody may be reading one.
			std::atomic<const Book*> Now{ nullptr };
		};

		Library& Shared()
		{
			static Library library;
			return library;
		}

		// With the lock.
		void Begin(Library& library)
		{
			const auto files = GetGameFiles();

			if (library.Files && library.From == files)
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
			library.Files.emplace(files, "Assets/Animations");
			library.Now = nullptr;
		}

		// With the lock.
		const Book* Bind(Library& library)
		{
			const auto& clips = *library.Files->Get();
			auto book = std::make_shared<Book>();
			EachMove(*book,
				[&](const auto& name, Clip& clip)
				{
					if (const auto found = clips.find(std::string_view(name)); found != clips.end())
					{
						clip = ToClip(found->second);
					}
				});

			// What has no file of its own does as the first of its kind.
			const auto fill = [](auto& list, std::size_t from)
			{
				for (Clip& clip : list)
				{
					clip = clip.File ? clip : list[from];
				}
			};
			fill(book->Volleys, 0);
			fill(book->Headers, 0);
			fill(book->Traps, 0);
			fill(book->Dives, 1);
			fill(book->Catches, 1);
			fill(book->Parties, 0);
			fill(book->CaptainParties, 0);
			fill(book->Rages, 0);
			fill(book->Protests, 0);
			fill(book->Agonies, 0);
			fill(book->WarmUps, 0);
			fill(book->Idles, 0);
			fill(book->Skills, static_cast<std::size_t>(SkillMove::BodyFeint));
			fill(book->Powers, static_cast<std::size_t>(PowerUp::SeekerCans));
			fill(book->Abilities, 0);

			for (Clip& habit : book->Idles)
			{
				habit.Loop = std::max(habit.Loop, 0.5f);
			}

			book->ReadyPose = book->Ready.File ? Sample(book->Ready, 0.0f) : Figure();
			book->EasyPose = book->Easy.File ? Sample(book->Easy, 0.0f) : book->ReadyPose;
			library.Books.push_back(book);

			while (library.Books.size() > 8)
			{
				library.Books.pop_front();
			}

			library.Now.store(book.get(), std::memory_order_release);
			return book.get();
		}

	} // namespace

	std::string_view ToString(Meets with)
	{
		constexpr std::array<std::string_view, static_cast<std::size_t>(Meets::Count)> names{ "Nothing", "Foot", "Head", "Hands", "Chest" };
		return names[static_cast<std::size_t>(with)];
	}

	const std::array<std::string_view, FigureChannels>& ChannelNames()
	{
		static constexpr std::array<std::string_view, FigureChannels> names{
			"Turn Yaw", "Turn Pitch", "Turn Roll",
			"Shift Right", "Shift Up", "Shift Forward",
			"Hips Twist", "Hips Tip", "Hips Side",
			"Spine Bend", "Spine Twist", "Spine Side",
			"Chest Bend", "Chest Twist", "Chest Side",
			"Head Nod", "Head Turn", "Head Side",
			"Left Arm Swing", "Left Arm Raise", "Left Arm Twist", "Left Arm Elbow", "Left Arm Roll", "Left Arm Wrist", "Left Arm Curl", "Left Arm Shrug",
			"Right Arm Swing", "Right Arm Raise", "Right Arm Twist", "Right Arm Elbow", "Right Arm Roll", "Right Arm Wrist", "Right Arm Curl", "Right Arm Shrug",
			"Left Leg Swing", "Left Leg Spread", "Left Leg Twist", "Left Leg Knee", "Left Leg Point", "Left Leg Toe", "Left Leg Stand",
			"Right Leg Swing", "Right Leg Spread", "Right Leg Twist", "Right Leg Knee", "Right Leg Point", "Right Leg Toe", "Right Leg Stand",
			"Mouth", "Lids", "Brow", "Wings"
		};
		static_assert(!names.back().empty());
		return names;
	}

	Clip ToClip(std::shared_ptr<const ChannelClip> file)
	{
		Clip clip;
		clip.Bound = Swim::Animation::ChannelBinding(*file, ChannelNames());
		clip.Loop = file->Loop;
		clip.Blend = file->Blend;
		clip.Quick = file->GetNumber("Quick", clip.Quick);
		clip.Gaze = file->GetNumber("Gaze", clip.Gaze);
		clip.Window = std::max(file->GetNumber("Window", clip.Window), 0.05f);
		clip.Lies = file->GetFlag("Lies", clip.Lies);
		const std::string with = file->GetText("With", "");

		for (int i = 0; i < static_cast<int>(Meets::Count); ++i)
		{
			clip.With = with == ToString(static_cast<Meets>(i)) ? static_cast<Meets>(i) : clip.With;
		}

		clip.File = std::move(file);
		return clip;
	}

	Figure Sample(const Clip& clip, float at)
	{
		if (!clip.File)
		{
			return Moves().ReadyPose;
		}

		Figure out;
		clip.Bound.Sample(*clip.File, at, { Channels(out), static_cast<std::size_t>(FigureChannels) });
		return out;
	}

	void Arm(ArmPose& arm, float swing, float raise, float elbow, float twist, float curl)
	{
		arm.Swing = swing;
		arm.Raise = raise;
		arm.Elbow = elbow;
		arm.Twist = twist;
		arm.Curl = curl;
	}

	void Leg(LegPose& leg, float swing, float spread, float knee, float point, float stand, float twist)
	{
		leg.Swing = swing;
		leg.Spread = spread;
		leg.Knee = knee;
		leg.Point = point;
		leg.Stand = stand;
		leg.Twist = twist;
	}

	void PrepareMoves()
	{
		Library& library = Shared();
		std::scoped_lock lock(library.Lock);
		Begin(library);
	}

	bool AreMovesReady()
	{
		Library& library = Shared();
		std::scoped_lock lock(library.Lock);
		return library.Files && library.Files->IsReady();
	}

	void UpdateMoves()
	{
		Library& library = Shared();
		std::scoped_lock lock(library.Lock);
		Begin(library);

		if (library.Files->Update())
		{
			Bind(library);
		}
	}

	const Book& Moves()
	{
		Library& library = Shared();

		if (const Book* now = library.Now.load(std::memory_order_acquire))
		{
			return *now;
		}

		std::scoped_lock lock(library.Lock);
		Begin(library);
		const Book* now = library.Now.load(std::memory_order_acquire);
		return now ? *now : *Bind(library);
	}

	void PutMove(const std::string& name, std::shared_ptr<const ChannelClip> clip)
	{
		Library& library = Shared();
		std::scoped_lock lock(library.Lock);
		Begin(library);
		library.Files->Put(name, std::move(clip));
		Bind(library);
	}

} // namespace SuperStrikers::Art
