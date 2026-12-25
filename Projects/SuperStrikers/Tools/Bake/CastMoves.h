#pragma once

#include "Art/CastPoses.h"

#include <vector>

// Draws the first version of every file under Assets/Animations, as key poses. Once a file has been
// changed in the editor it is no longer this code's: the baker leaves it alone.
namespace SuperStrikers::Bake
{

	using namespace Art;

	struct Key
	{
		float At = 0.0f;
		Figure Shape;
	};

	// Art::Clip while it is drawn.
	struct Drawn
	{
		std::vector<Key> Keys;
		float Loop = 0.0f;
		float Quick = 0.0f;
		float Gaze = 1.0f;
		float Blend = 0.14f;
		Meets With = Meets::Nothing;
		float Window = 0.55f;
		bool Lies = false;
	};

	using DrawnBook = BookOf<Drawn>;

	// Writes keys one after another: change `F`, then Key(beat).
	class Take
	{

	  public:

		Figure F;

		explicit Take(const Figure& from) : F(from) {}

		Take& Key(float at);
		Drawn Done(Meets with = Meets::Nothing, float gaze = 1.0f, float blend = 0.14f);

	  private:

		std::vector<Bake::Key> keys;

	};

	// Knees soft, arms ready: where everything on the pitch starts from.
	Figure Ready();

	// Upright, arms hanging.
	Figure Easy();

	void AddPlay(DrawnBook& book);	 // Kicks, tackles, falls.
	void AddAir(DrawnBook& book);	 // Off the ground: after AddPlay.
	void AddTricks(DrawnBook& book); // Skill moves, abilities, power-ups.
	void AddKeeper(DrawnBook& book);
	void AddShow(DrawnBook& book);	 // Celebrations, sulking, habits.
	void AddFun(DrawnBook& book);	 // More celebrations.
	void AddTemper(DrawnBook& book); // Rage, protest, agony.
	void AddWarmUp(DrawnBook& book); // Before the match.

	Swim::Animation::ChannelClip ToFile(const Drawn& drawn);

} // namespace SuperStrikers::Bake
