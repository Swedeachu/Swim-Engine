#include "Ui/StrikersArt.h"
#include "Sim/Teams.h"

#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/SceneFile/SceneContent.h"

#include <algorithm>
#include <array>
#include <iterator>

namespace SuperStrikers::Art
{

	namespace
	{

		constexpr int PieceCount = static_cast<int>(Piece::Count);
		constexpr int IconCount = static_cast<int>(Icon::Count);

		struct State
		{
			std::array<std::uint32_t, PieceCount + IconCount> Index{};
			std::uint32_t Sampler = 0;
			std::uint64_t Serial = 0;
			bool Up = false;
		};

		State& Get()
		{
			static State state;
			return state;
		}

	} // namespace

	bool Ready() { return Get().Up; }

	void Check(const Engine::UiRuntime& ui)
	{
		if (State& state = Get(); state.Serial != ui.GetSerial())
		{
			state.Serial = ui.GetSerial();
			state.Up = false;
		}
	}

	void Update(Engine::Scene& scene)
	{
		State& state = Get();
		const auto* render = scene.GetRenderServices();
		auto* content = scene.GetContent();

		if (!render || !render->Ui || !content)
		{
			return;
		}

		Check(*render->Ui);

		if (state.Up)
		{
			return;
		}

		bool all = true;

		for (int i = 0; i < PieceCount + IconCount; ++i)
		{
			// Every one is asked for, so that they are read together.
			if (const auto picture = content->GetPicture(i < PieceCount ? FileOf(static_cast<Piece>(i)) : FileOf(static_cast<Icon>(i - PieceCount))))
			{
				state.Index[static_cast<std::size_t>(i)] = picture->Texture;
				state.Sampler = picture->Sampler;
			}
			else
			{
				all = false;
			}
		}

		state.Up = all;
	}

	Swim::UI::UiImage Get(Piece piece, const Swim::UI::UiColor& tint)
	{
		const State& state = Get();
		Swim::UI::UiImage image;

		if (!state.Up)
		{
			return image;
		}

		image.Texture = state.Index[static_cast<std::size_t>(piece == Piece::DotsBack ? Piece::Dots : piece)];
		image.Sampler = state.Sampler;
		image.Size = { 1.0f, 1.0f };
		image.Tint = tint;

		switch (piece)
		{
		case Piece::Strip:
			image.Slice = { 36.0f, 0.0f, 36.0f, 0.0f };
			image.SliceUv = { 60.0f / 1024.0f, 0.0f, 60.0f / 1024.0f, 0.0f };
			break;
		case Piece::Card:
			image.Slice = { 28.0f, 28.0f, 28.0f, 28.0f };
			image.SliceUv = { 0.08f, 0.08f, 0.08f, 0.08f };
			break;
		case Piece::Slant:
			image.Slice = { 20.0f, 0.0f, 20.0f, 0.0f };
			image.SliceUv = { 0.18f, 0.0f, 0.18f, 0.0f };
			break;
		case Piece::DotsBack:
			image.Uv = { 1.0f, 0.0f, -1.0f, 1.0f };
			break;
		case Piece::Wall:
			image.Uv = { 0.0f, 0.0f, 1920.0f / 700.0f, 1080.0f / 700.0f }; // The sampler repeats.
			break;
		default:
			break;
		}

		return image;
	}

	Swim::UI::UiImage Get(Icon icon, const Swim::UI::UiColor& tint)
	{
		const State& state = Get();
		Swim::UI::UiImage image;

		if (!state.Up)
		{
			return image;
		}

		image.Texture = state.Index[static_cast<std::size_t>(PieceCount + static_cast<int>(icon))];
		image.Sampler = state.Sampler;
		image.Size = { 1.0f, 1.0f };
		image.Tint = tint;
		image.Fit = Swim::UI::UiImageFit::Contain;
		return image;
	}

	const char* NameOf(Piece piece)
	{
		constexpr const char* All[] = { "Strip", "Card", "Brush", "Splat", "Dots", "Wall", "Slant", "Dots Back" };
		static_assert(std::size(All) == static_cast<std::size_t>(PieceCount) + 1);
		return All[static_cast<std::size_t>(piece)];
	}

	const char* NameOf(Icon icon)
	{
		constexpr const char* All[] = {
			"Nitro Boots", "Grease Slick", "Powder Keg", "Seeker Cans", "Freeze Fizz", "Iron Hide", "Magnet Glove", "Wrecking Ball", "Ram Raid", "Undertow",
			"Ghost Step", "Grave Chill", "Hot Foot", "War Drum", "Ice Wall", "Arc Lash", "Dust Devil", "Royal Flight", "Mud Bath", "Zero G", "Ram", "Kraken",
			"Fox", "Ghoul", "Saint", "Tiger", "Frost", "Volt", "Viper", "King", "Moss", "Comet", "Trigger", "Pad", "Pad Up", "Pad Down", "Pad Left",
			"Pad Right", "Crest", "Ball", "Booking", "Whistle", "Trophy", "Star", "Chevron", "Arrow", "Arrow Left", "Arrow Up", "Arrow Down", "Note", "Eye",
			"Check", "Sun", "Moon", "Rain", "Snow", "Fog", "Wind", "Storm", "Glove", "Crown", "Fist"
		};
		static_assert(std::size(All) == static_cast<std::size_t>(Icon::Count));
		return All[static_cast<std::size_t>(icon)];
	}

	std::string FileOf(Piece piece) { return std::string("Textures/Interface/") + NameOf(piece) + ".png"; }

	std::string FileOf(Icon icon) { return std::string("Textures/Interface/Icons/") + NameOf(icon) + ".png"; }

	Icon PowerIcon(PowerUp power)
	{
		return static_cast<Icon>(static_cast<int>(Icon::NitroBoots) + std::clamp(static_cast<int>(power) - 1, 0, static_cast<int>(PowerUp::Count) - 2));
	}

	Icon AbilityIcon(AbilityKind ability) { return static_cast<Icon>(static_cast<int>(Icon::RamRaid) + std::clamp(static_cast<int>(ability), 0, static_cast<int>(AbilityKind::Count) - 1)); }

	Icon Mascot(int team) { return static_cast<Icon>(static_cast<int>(Icon::Ram) + ClubOf(ClampTeam(team))); }

} // namespace SuperStrikers::Art
