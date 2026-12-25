#pragma once

#include "Art/CastRig.h"
#include "Sim/MatchTypes.h"

#include "Engine/Systems/Animation/ChannelClip.h"

#include <array>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

// Everything the cast can do: files under Assets/Animations, made by Tools/Bake/CastMoves*.cpp and
// edited in the editor since. An action's keys lie on beats, not seconds: 0 is where it starts, 1 the
// moment of contact, 2 where it ends, so the foot is at the ball when the match says so however long
// the action is. All are drawn for the right foot; the left mirrors them.
namespace SuperStrikers::Art
{

	// What of the body goes to the ball around the contact.
	enum class Meets : std::uint8_t
	{
		Nothing,
		Foot,
		Head,
		Hands, // Both.
		Chest,
		Count
	};

	std::string_view ToString(Meets with);

	struct Clip
	{
		std::shared_ptr<const Swim::Animation::ChannelClip> File; // Null: there is none, which stands as Ready.
		Swim::Animation::ChannelBinding Bound;
		float Loop = 0.0f;	 // Seconds round; 0: once, by beats.
		float Quick = 0.0f;	 // The first beat takes this many seconds at most (falls: the length is how long they lie).
		float Gaze = 1.0f;	 // How much the head follows the ball.
		float Blend = 0.14f; // Seconds from whatever was before into it.
		Meets With = Meets::Nothing;
		float Window = 0.55f; // Beats before contact over which it goes there.
		bool Lies = false;	 // Some of it is on the ground that is not a foot.
	};

	// The settings of a file by those names; Loop and Blend are its own.
	Clip ToClip(std::shared_ptr<const Swim::Animation::ChannelClip> file);

	Figure Sample(const Clip& clip, float at);

	// The channels of a Figure as the files call them, in its order: "Left Arm Swing".
	const std::array<std::string_view, FigureChannels>& ChannelNames();

	void Arm(ArmPose& arm, float swing, float raise, float elbow, float twist = 0.0f, float curl = 30.0f);
	void Leg(LegPose& leg, float swing, float spread, float knee, float point = 0.0f, float stand = 0.0f, float twist = 0.0f);

	// A clip for all there is to do. `C` is Clip, or what the baker draws them with.
	template <typename C> struct BookOf
	{
		std::array<C, static_cast<std::size_t>(Action::Count)> Of;
		std::array<C, static_cast<std::size_t>(SkillMove::Count)> Skills;
		std::array<C, static_cast<std::size_t>(AbilityKind::Count)> Abilities;
		std::array<C, static_cast<std::size_t>(PowerUp::Count)> Powers;
		std::array<C, 3> Volleys; // By Variant: plain, VolleyScissors, VolleyScorpion.
		std::array<C, 2> Headers; // Plain, HeaderDiving.
		std::array<C, 3> Traps;	  // Sole, thigh, chest.
		std::array<C, 3> Dives;	  // To the right: low, middle, high.
		std::array<C, 3> Catches;
		C FallBack, FallFront, UpBack, UpFront;
		std::array<C, CelebrationCount> Parties;
		std::array<C, 12> CaptainParties;
		std::array<C, RageCount> Rages; // 0 is plain sorrow.
		std::array<C, ProtestCount> Protests;
		std::array<C, AgonyCount> Agonies;
		std::array<C, WarmUpCount> WarmUps;
		std::array<C, 12> Idles; // Habits, by club: played over the stance now and then; Loop is their length.
		C Ready;				 // Knees soft, arms ready: where everything on the pitch starts from.
		C Easy;					 // Upright, arms hanging.
	};

	struct Book : BookOf<Clip>
	{
		Figure ReadyPose;
		Figure EasyPose;
	};

	// Every clip of a book with its file under Assets/Animations, without the ending: take(name, clip).
	template <typename B, typename F> void EachMove(B& book, F&& take)
	{
		const auto of = [&](Action action, std::string_view name) { take(name, book.Of[static_cast<std::size_t>(action)]); };
		const auto row = [&](auto& list, std::string_view folder, const auto& names)
		{
			static_assert(std::extent_v<std::remove_cvref_t<decltype(names)>> == std::tuple_size_v<std::remove_cvref_t<decltype(list)>>);

			for (std::size_t i = 0; i < list.size(); ++i)
			{
				if (names[i][0] != '\0')
				{
					take(std::string(folder) + "/" + names[i], list[i]);
				}
			}
		};
		static constexpr const char* clubs[]{ "Gantry", "Marlow", "Vixa", "Mort", "Ember", "Tamba", "Yrsa", "Ohma", "Zephra", "Barnaby", "Moss", "Nova" };
		of(Action::ShortPass, "Kicks/Short Pass");
		of(Action::LongPass, "Kicks/Long Pass");
		of(Action::Shot, "Kicks/Shot");
		of(Action::Finesse, "Kicks/Finesse");
		of(Action::Chip, "Kicks/Chip");
		of(Action::BicycleKick, "Kicks/Bicycle Kick");
		of(Action::ChargeShot, "Kicks/Charge");
		of(Action::SuperCharge, "Kicks/Super Charge");
		of(Action::SuperStrike, "Kicks/Super Strike");
		static constexpr const char* volleys[]{ "Volley", "Scissors Kick", "Scorpion Kick" };
		row(book.Volleys, "Kicks", volleys);
		static constexpr const char* headers[]{ "Header", "Diving Header" };
		row(book.Headers, "Kicks", headers);
		static constexpr const char* traps[]{ "Sole", "Thigh", "Chest" };
		row(book.Traps, "Traps", traps);
		static constexpr const char* skills[]{ "", "Step Over", "Body Feint", "Drag Back", "Roulette", "Elastico", "Heel Flick", "Rainbow", "Nutmeg", "Ball Roll", "Fake Shot", "Heel To Heel", "Scoop", "Wall Pop", "Around The World", "Sombrero Flick" };
		row(book.Skills, "Skills", skills);
		static constexpr const char* abilities[]{ "Ram Raid", "Undertow", "Ghost Step", "Grave Chill", "Hot Foot", "War Drum", "Ice Wall", "Arc Lash", "Dust Devil", "Royal Flight", "Mud Bath", "Zero G" };
		row(book.Abilities, "Abilities", abilities);
		static constexpr const char* powers[]{ "", "Nitro Boots", "Grease Slick", "Powder Keg", "Seeker Cans", "Freeze Fizz", "Iron Hide", "Magnet Glove", "Wrecking Ball" };
		row(book.Powers, "Powers", powers);
		of(Action::StandTackle, "Body/Stand Tackle");
		of(Action::SlideTackle, "Body/Slide Tackle");
		of(Action::BigHit, "Body/Big Hit");
		of(Action::Stumble, "Body/Stumble");
		take("Body/Fall On The Back", book.FallBack);
		take("Body/Fall On The Front", book.FallFront);
		take("Body/Up From The Back", book.UpBack);
		take("Body/Up From The Front", book.UpFront);
		of(Action::Stunned, "Body/Stunned");
		of(Action::Floating, "Body/Floating");
		static constexpr const char* agonies[]{ "Holding The Shin", "Rolling Away", "Last Breath" };
		row(book.Agonies, "Agony", agonies);
		static constexpr const char* dives[]{ "Dive Low", "Dive Middle", "Dive High" };
		row(book.Dives, "Keeper", dives);
		static constexpr const char* catches[]{ "Catch Low", "Catch Middle", "Catch High" };
		row(book.Catches, "Keeper", catches);
		of(Action::KeeperSmother, "Keeper/Smother");
		of(Action::KeeperHold, "Keeper/Hold");
		of(Action::KeeperThrow, "Keeper/Throw");
		of(Action::KeeperPunt, "Keeper/Punt");
		of(Action::KeeperBeaten, "Keeper/Beaten");
		of(Action::ThrowInHold, "Set Pieces/Throw In Hold");
		of(Action::ThrowIn, "Set Pieces/Throw In");
		of(Action::SetPieceWait, "Set Pieces/Wait");
		static constexpr const char* parties[]{ "Fist Pump", "Arms Wide", "Robot", "Knee Slide", "Samba", "Backflip", "Chicken", "Rowing Boat", "Lawnmower", "Sleeping Beauty", "Worm", "Rocket", "Weightlifter", "Phone Call" };
		row(book.Parties, "Celebrations", parties);
		row(book.CaptainParties, "Celebrations/Captains", clubs);
		static constexpr const char* rages[]{ "Sorrow", "Stamping", "Boot Throw", "Kicks The Turf", "Head In The Grass", "Fist At The Sky", "Blames A Mate", "Tears The Shirt" };
		row(book.Rages, "Rage", rages);
		static constexpr const char* protests[]{ "Who Me", "Begging", "Get Some Glasses", "Counting Fouls" };
		row(book.Protests, "Protest", protests);
		static constexpr const char* warm[]{ "Quad Stretch", "High Knees", "Side Lunge", "Arm Circles", "Tuck Jumps", "Heel Flicks", "Toe Touch" };
		row(book.WarmUps, "Warm Up", warm);
		of(Action::Off, "Body/Sent Off");
		row(book.Idles, "Habits", clubs);
		take("Stance/Ready", book.Ready);
		take("Stance/Easy", book.Easy);
	}

	// Begins to read the files of GetGameFiles(). Cheap when that is done or under way.
	void PrepareMoves();

	bool AreMovesReady();

	// Once a frame, by the main thread: files that were changed since. Books given before are kept a while.
	void UpdateMoves();

	// Waits when they are still being read. Any thread.
	const Book& Moves();

	// Another clip than the file holds, while somebody works on it; null: the file's again. Main thread.
	void PutMove(const std::string& name, std::shared_ptr<const Swim::Animation::ChannelClip> clip);

} // namespace SuperStrikers::Art
