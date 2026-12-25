#pragma once

namespace Swim::Commands
{
	class ConsoleVariable;
} // namespace Swim::Commands

// The volumes a player sets: all of it, and by group. Saved console variables. Their names
// (demo_volume, demo_volume_music, ...) are older than this file and stay: settings are saved under
// them.
namespace Engine
{

	class Scene;

	inline constexpr const char* MasterVolumeName = "demo_volume";

	// Null without commands.
	Swim::Commands::ConsoleVariable* FindMasterVolume(Scene& scene);

	// The game's own volume: starts in the middle, and is kept. Every scene applies it.
	void ApplyVolume(Scene& scene);

	// Sets the master volume and keeps it (so the next scene's ApplyVolume does not undo it).
	void SetMasterVolume(Scene& scene, float volume);

	// The kept volume of a group of sounds (0 .. 1, starting at 1), applied with the master.
	enum class VolumeGroup
	{
		Music,
		Effects, // The world and the players.
		Ambience,
		Interface,
	};

	float GetGroupVolume(Scene& scene, VolumeGroup group);

	void SetGroupVolume(Scene& scene, VolumeGroup group, float volume);

} // namespace Engine
