#pragma once

#include "Engine/Systems/UI/UiDocument.h"
#include "Sim/MatchTypes.h"

#include <cstdint>
#include <string>

namespace Engine
{
	class Scene;
	class UiRuntime;
} // namespace Engine

// The poster art of Super Strikers' screens: pictures in Assets/Textures/Interface, white and grey, so
// that any colour can be laid over them. The prefabs name the files themselves; this is for what code
// hangs up.
namespace SuperStrikers::Art
{

	enum class Piece : std::uint8_t
	{
		Strip, // A strip of torn paper: any width, 40-160 high.
		Card,  // A torn sheet: any size from 120 up.
		Brush, // One stroke of a dry, wide brush.
		Splat, // Spray paint: a cloud, speckles and runs. Square.
		Dots,  // Halftone, large on the left to nothing on the right.
		Wall,  // Old posters on a wall: grain, creases, scraps. Repeats.
		Slant, // A crisp leaning bar.
		Count,
		DotsBack = Count, // Dots the other way round.
	};

	enum class Icon : std::uint8_t
	{
		// The power-ups, in their own order (PowerUp - 1).
		NitroBoots,
		GreaseSlick,
		PowderKeg,
		SeekerCans,
		FreezeFizz,
		IronHide,
		MagnetGlove,
		WreckingBall,

		// The captains' moves, in the order of AbilityKind.
		RamRaid,
		Undertow,
		GhostStep,
		GraveChill,
		HotFoot,
		WarDrum,
		IceWall,
		ArcLash,
		DustDevil,
		RoyalFlight,
		MudBath,
		ZeroG,

		// The teams' mascots, in their order.
		Ram,
		Kraken,
		Fox,
		Ghoul,
		Saint,
		Tiger,
		Frost,
		Volt,
		Viper,
		King,
		Moss,
		Comet,

		// The hardware.
		Trigger,
		Pad,
		PadUp,
		PadDown,
		PadLeft,
		PadRight,

		// The rest.
		Crest, // A shield, for a mascot to sit on.
		Ball,
		Card,
		Whistle,
		Trophy,
		Star,
		Chevron, // Points down.
		Arrow,	 // Points right.
		ArrowLeft,
		ArrowUp,
		ArrowDown,
		Note,
		Eye,
		Check,
		Sun,
		Moon,
		Rain,
		Snow,
		Fog,
		Wind,
		Storm,
		Glove,
		Crown,
		Fist,
		Count
	};

	// Reads the pictures and keeps hold of them. Every frame.
	void Update(Engine::Scene& scene);

	// Every piece can be drawn.
	bool Ready();

	// What was published for another UI (the device was rebuilt) is no longer good.
	void Check(const Engine::UiRuntime& ui);

	// Empty (no texture) until Ready.
	Swim::UI::UiImage Get(Piece piece, const Swim::UI::UiColor& tint);
	Swim::UI::UiImage Get(Icon icon, const Swim::UI::UiColor& tint);

	// "Strip", "Ball".
	const char* NameOf(Piece piece);
	const char* NameOf(Icon icon);

	// "Textures/Interface/Icons/Ball.png".
	std::string FileOf(Piece piece);
	std::string FileOf(Icon icon);

	Icon PowerIcon(PowerUp power);
	Icon AbilityIcon(AbilityKind ability);
	Icon Mascot(int team);

} // namespace SuperStrikers::Art
