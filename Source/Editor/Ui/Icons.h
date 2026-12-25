#pragma once

#include <cstdint>
#include <vector>

namespace SwimEditor
{

	enum class Icon : std::uint8_t
	{
		None,
		Entity,
		Folder,
		FolderOpen,
		File,
		Scene,
		Material,
		Model,
		Code,
		Light,
		Sun,
		Camera,
		Particles,
		Physics,
		Mesh,
		Search,
		Close,
		Plus,
		Trash,
		Play,
		Pause,
		Stop,
		Step,
		Select,
		Move,
		Rotate,
		Scale,
		World,
		Local,
		Snap,
		Grid,
		Undo,
		Redo,
		Save,
		Eye,
		EyeOff,
		ChevronRight,
		ChevronDown,
		ChevronUp,
		Check,
		Info,
		Warning,
		Error,
		Settings,
		Console,
		Inspector,
		History,
		Refresh,
		More,
		Back,
		Orbit,
		Wave,
		Spline,
		Ground,
		Build,
		Agent,
		Circle, // Filled, for swatches.
		Data,
		Count,
	};

	// The icons drawn from strokes and shapes into one picture, white with alpha, each at every
	// size it is used at so that its pixels land on the screen's. Made once per display scale.
	struct IconAtlas
	{
		static constexpr int Sizes[4] = { 14, 16, 24, 44 }; // Logical units.

		int Width = 0;
		int Height = 0;
		std::vector<std::uint8_t> Rgba;
		float Scale = 1.0f;

		struct Place
		{
			int X = 0;
			int Y = 0;
			int Size = 0; // Pixels.
		};

		Place Places[static_cast<int>(Icon::Count)][4];

		static int SizeIndex(float logicalSize);
	};

	IconAtlas DrawIcons(float scale);

} // namespace SwimEditor
