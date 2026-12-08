#include "Game/ManCat/ManCatScenes.h"

#include "Game/DemoMenu.h"
#include "Game/ManCat/ManCatPause.h"
#include "Game/ManCat/ManCatUi.h"
#include "Game/SandboxContent.h"

#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Components/Light.h"
#include "Engine/Components/Transform.h"
#include "Engine/Components/UiCanvas.h"
#include "Engine/Input/InputSystem.h"
#include "Engine/Runtime/LoadingScreen.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/UI/Widgets/UiBasicWidgets.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <iterator>

namespace Game::ManCat
{

	namespace
	{

		using namespace Swim::UI;
		using Swim::Platform::GamepadAxis;
		using Swim::Platform::GamepadButton;
		using Swim::Platform::KeyCode;

		struct Tip
		{
			const char* Kind;
			const char* Title;
			const char* Text;
		};

		constexpr Tip Tips[] = {
			{ "COMBAT", "FREEFLOW", "Look at a thug and strike: Man Cat flies to him. Look at the next one and strike again. Keep the beat and the combo climbs." },
			{ "COMBAT", "COUNTER", "Lines flash over a thug about to swing. Right click (or Y) to parry, then strike straight back for a riposte that drops him." },
			{ "COMBAT", "CRITICAL STRIKE", "Strike again just as a blow lands. Critical strikes double the hit and the combo." },
			{ "COMBAT", "CAPE STUN", "Ninjas block what they can see coming. Stun them with the cape (X, or Shift in a fight)." },
			{ "COMBAT", "BEATDOWN", "Mash strike on a stunned thug, eight or more a second, and Man Cat pins him with a flurry that ends in a knockout." },
			{ "COMBAT", "CHAIRS", "A thug lifting a chair means it is coming your way. Counter it to send it straight back." },
			{ "COMBAT", "SPECIAL MOVES", "A long combo charges E, Q, R and T. Caterang Storm takes out everyone already on the floor." },
			{ "GADGETS", "QUICKFIRE", "Double-tap a gadget key to fire it at the nearest thug without stopping the fight." },
			{ "GADGETS", "EXPLOSIVE GEL", "Gadget 3 sticks a gel charge to the floor. Look at it until it glows, then double-tap 3 to blow it and everyone near it." },
			{ "GADGETS", "THE ZAPPER", "A ball of current that locks a thug in a seizure, then jumps to two more nearby." },
			{ "GADGETS", "ICE GRENADE", "Frozen thugs shatter at the next blow. Out cold, no getting up." },
			{ "TRAVEL", "GRAPNEL BOOST", "Hold F (or tap Space) while the grapnel reels you in: Man Cat launches high over the edge straight into a glide." },
			{ "TRAVEL", "DIVE AND PULL UP", "Gliding, W pitches down to build speed and S pulls up to trade it for height. Shift dives steep. Pull out of a fast dive to swoop." },
			{ "TRAVEL", "THE STORM", "Nothing flies past the storm wall over the sea. It turns every glide back to the city." },
			{ "DETECTIVE", "CAT VISION", "Press C. Red is armed, amber unarmed, blue is down for good. Chairs glow green." },
		};

		glm::vec3 Forward(float yaw)
		{
			return { -std::sin(yaw), 0.0f, -std::cos(yaw) };
		}

		glm::vec3 Right(float yaw)
		{
			return { std::cos(yaw), 0.0f, -std::sin(yaw) };
		}

		void Fade(UiDocument& document, UiNodeId node, float opacity)
		{
			if (!document.Contains(node))
			{
				return;
			}

			auto style = document.GetStyle(node);
			style.Opacity = std::clamp(opacity, 0.0f, 1.0f);
			style.Visible = style.Opacity > 0.003f;
			document.SetStyle(node, style);
		}

	} // namespace

	// --- Title screen ---------------------------------------------------------------------------------

	namespace
	{

		enum class Base : std::uint8_t
		{
			Perch,
			Guard,
			Air,
			Grapple,
			Glide,
		};

		// The sets: each moment happens somewhere it makes sense, and the title cuts between them.
		enum class Set : std::uint8_t
		{
			Roof,	// On his stone cat over the square.
			Street, // Mid-brawl, the thugs frozen around him.
			Wall,	// Hanging off a tower on the grapnel line.
			Sky,	// High over the streets.
		};

		// A frozen moment: the clip played fast up to Freeze (a fraction of it) and held there, the
		// body's lean, the air rushing past (right, up, forward: what the cape feels) and the shot.
		struct Tableau
		{
			const char* Name;
			Set Where;
			Base Body;
			ClipId Clip;
			float Freeze;
			float Dive, Bank;
			float Pitch, Roll;
			glm::vec3 Rush;
			float Lift;
			glm::vec4 Shot; // Distance, height above the chest, side, field of view.
		};

		constexpr ClipId None = ClipId::Count;

		const Tableau Tableaux[] = {
			{ "ON WATCH", Set::Roof, Base::Perch, None, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, { 0.0f, 0.0f, 0.0f }, 0.0f, { 2.1f, -0.1f, 0.8f, 40.0f } },
			{ "FREEFLOW", Set::Street, Base::Guard, ClipId::CrossR, 0.5f, 0.0f, 0.0f, -0.16f, 0.05f, { 0.0f, 0.0f, 7.0f }, 0.0f, { 3.6f, -0.15f, 0.75f, 44.0f } },
			{ "FLYING KICK", Set::Street, Base::Air, ClipId::FlyingKick, 0.48f, 0.0f, 0.0f, -0.22f, 0.12f, { 0.0f, 2.0f, 11.0f }, 0.55f, { 4.0f, -0.35f, 0.75f, 46.0f } },
			{ "COUNTER", Set::Street, Base::Guard, ClipId::Counter, 0.55f, 0.0f, 0.0f, -0.05f, -0.12f, { -3.0f, 0.0f, 3.0f }, 0.0f, { 3.4f, -0.1f, 0.75f, 42.0f } },
			{ "UPPERCUT", Set::Street, Base::Guard, ClipId::UppercutR, 0.62f, 0.0f, 0.0f, 0.12f, 0.0f, { 0.0f, 6.0f, 2.0f }, 0.15f, { 3.6f, -0.45f, 0.75f, 44.0f } },
			{ "CAPE STUN", Set::Street, Base::Guard, ClipId::CapeStun, 0.5f, 0.0f, 0.0f, 0.0f, -0.18f, { 5.0f, 0.5f, 0.0f }, 0.0f, { 3.9f, -0.05f, 0.75f, 46.0f } },
			{ "GRAPNEL", Set::Wall, Base::Grapple, None, 0.0f, 0.0f, 0.0f, -0.62f, 0.15f, { 0.0f, 9.0f, 9.0f }, 0.0f, { 3.8f, -0.6f, 0.8f, 50.0f } },
			{ "GLIDE", Set::Sky, Base::Glide, None, 0.0f, 0.15f, 0.35f, -0.32f, 0.28f, { 0.0f, -2.0f, 15.0f }, 0.0f, { 3.6f, 0.7f, 0.7f, 52.0f } },
			{ "DIVE BOMB", Set::Sky, Base::Glide, None, 0.0f, 1.0f, 0.0f, -1.05f, -0.1f, { 0.0f, -14.0f, 10.0f }, 0.0f, { 3.4f, 1.5f, 0.6f, 52.0f } },
			{ "EXPLOSIVE GEL", Set::Street, Base::Guard, ClipId::Throw, 0.45f, 0.0f, 0.0f, -0.08f, 0.0f, { 0.0f, 0.0f, 2.0f }, 0.0f, { 3.4f, -0.2f, 0.75f, 44.0f } },
			{ "GROUND POUND", Set::Street, Base::Air, ClipId::GroundPound, 0.55f, 0.0f, 0.0f, -0.12f, 0.0f, { 0.0f, -9.0f, 1.0f }, 0.35f, { 3.8f, 0.25f, 0.75f, 46.0f } },
		};

		// The thugs in a street moment, frozen with him: where each stands (to the hero's right,
		// ahead of him), what he is caught doing, and how he leans. Look::Count leaves a place empty.
		enum class Stance : std::uint8_t
		{
			Guard,
			Dizzy,
			Down,
			Airborne,
		};

		struct Extra
		{
			Look Kind = Look::Count;
			float Right = 0.0f, Ahead = 0.0f;
			ClipId Clip = ClipId::Count;
			float Freeze = 0.0f;
			Stance Body = Stance::Guard;
			float Pitch = 0.0f;
			float Lift = 0.0f;
		};

		const Extra Crowds[][3] = {
			{},
			{ { Look::Thug, 0.15f, 1.05f, ClipId::Hit, 0.35f, Stance::Guard, 0.3f, 0.0f },
				{ Look::BatThug, 1.3f, -1.8f, ClipId::BatWindup, 0.9f },
				{ Look::Thug, -2.0f, 2.7f, ClipId::PunchWindup, 0.9f } },
			{ { Look::Thug, 0.0f, 1.7f, ClipId::Hit, 0.45f, Stance::Guard, 0.5f, 0.1f },
				{ Look::Thug, 2.2f, 3.2f },
				{ Look::BatThug, -1.8f, -1.6f, ClipId::BatWindup, 0.9f } },
			{ { Look::Thug, 0.1f, 1.0f, ClipId::Punch, 0.55f, Stance::Guard, -0.1f },
				{ Look::BatThug, -1.6f, -1.5f, ClipId::BatWindup, 0.9f },
				{ Look::Thug, 2.4f, 2.5f, ClipId::Taunt, 0.5f } },
			{ { Look::Thug, 0.0f, 0.95f, ClipId::Crit, 0.3f, Stance::Airborne, 0.7f, 0.55f },
				{ Look::Thug, 2.0f, -1.1f, ClipId::PunchWindup, 0.9f },
				{ Look::BatThug, -2.2f, 2.8f } },
			{ { Look::Thug, 0.9f, 1.15f, ClipId::Count, 0.0f, Stance::Dizzy, -0.1f },
				{ Look::Thug, -0.9f, 1.25f, ClipId::Count, 0.0f, Stance::Dizzy, -0.1f },
				{ Look::BatThug, 0.0f, 3.3f, ClipId::BatWindup, 0.9f } },
			{},
			{},
			{},
			{ { Look::Thug, 0.6f, 5.0f, ClipId::Taunt, 0.5f },
				{ Look::BatThug, -0.8f, 5.6f },
				{ Look::Thug, 1.8f, 6.2f } },
			{ { Look::Thug, 0.0f, 1.25f, ClipId::Count, 0.0f, Stance::Down },
				{ Look::Thug, 2.2f, 2.8f, ClipId::Hit, 0.3f, Stance::Guard, 0.25f },
				{ Look::Thug, -2.4f, 2.2f, ClipId::Hit, 0.3f, Stance::Guard, 0.25f } },
		};

		static_assert(std::size(Crowds) == std::size(Tableaux));

		// Is the point clear of the city's solids by margin?
		bool Clear(const CityData& city, const glm::vec3& at, float margin)
		{
			for (const Box& box : city.Solids)
			{
				if (at.x > box.Min.x - margin && at.x < box.Max.x + margin && at.y > box.Min.y - margin && at.y < box.Max.y + margin &&
					at.z > box.Min.z - margin && at.z < box.Max.z + margin)
				{
					return false;
				}
			}

			return true;
		}

		glm::quat AlongLine(const glm::vec3& direction)
		{
			const glm::vec3 z(0.0f, 0.0f, 1.0f);
			const float c = glm::dot(z, direction);

			if (c < -0.9999f)
			{
				return glm::angleAxis(3.14159265f, glm::vec3(0.0f, 1.0f, 0.0f));
			}

			const glm::vec3 axis = glm::cross(z, direction);
			return glm::normalize(glm::quat(1.0f + c, axis.x, axis.y, axis.z));
		}

		float YawToward(const glm::vec3& from, const glm::vec3& to)
		{
			const glm::vec3 d = to - from;
			return std::atan2(-d.x, -d.z);
		}

		constexpr const char* Items[] = { "CONTINUE", "AUTOPILOT DEMO", "CONTROLS", "SETTINGS", "SWIM ENGINE DEMOS" };
		constexpr const char* ItemHints[] = { "Into the storm. Five arenas, nine lives.", "Watch Man Cat fight the city by himself.",
			"Keyboard and mouse, or any controller.", "Audio, camera, sensitivity and effects.", "Back to the engine's demo games." };
		constexpr int ItemPose[] = { 7, 2, 1, 6, 0 };

		// Which moment each settings row shows: the controls show the move they describe.
		constexpr int ControlsPose[] = { 2, 7, 6, 1, 3, 5, 4, 10, 9, 9, 10, 0 };
		constexpr int AudioPose[] = { 0, 7, 1, 8, 3 };
		constexpr int GameplayPose[] = { 6, 2, 4, 5, 8 };

	} // namespace

	int ManCatMenu::Init()
	{
		ApplyVolume(*this);
		city = PrepareCity();
		const bool first = look.Enter(*this);
		night.Enter(*this, *city, first);
		materials = EnsureCharacterAssets(*this);
		cityEntities = SpawnCity(*this, *city);
		player = Player{};
		SpawnActor(player, Look::Hero, city->MenuPerch.Position, city->MenuPerch.Yaw);
		player.Mode = PlayerMode::Perch;
		cape = Cape{};
		FindSets();

		for (std::size_t i = 0; i < crowd.size(); ++i)
		{
			crowd[i] = Actor{};
			SpawnActor(crowd[i], i == 1 ? Look::BatThug : Look::Thug, places[1].At + glm::vec3(0.0f, -400.0f, 0.0f), 0.0f);
		}

		if (auto* render = GetRenderServices(); render && render->Meshes && render->Materials)
		{
			// The grapnel line on the wall set.
			MeshSpawn line;
			line.Name = "Title grapnel line";
			line.Mesh = render->Meshes->Get(Engine::BuiltinMesh::Cube);
			line.Material = Material(*render->Materials, "ManCat.Rope", glm::vec3(0.02f), 0.6f, 0.4f, glm::vec3(0.0f));
			line.Scale = glm::vec3(0.0f);
			line.Flags = Swim::Render::RenderObjectFlags::Visible;
			rope = SpawnMesh(*this, line);
		}

		arenas.assign(city->Arenas.size(), ArenaState::Empty);
		activeArena = -1;
		StartSounds(false);
		BuildMenu();
		BuildSettings();

		for (entt::entity* e : { &keyLight, &rimLight })
		{
			const bool key = e == &keyLight;
			*e = CreateEntity(key ? "Title key light" : "Title rim light");
			AddComponent<Engine::Transform>(*e, Engine::Transform(city->MenuPerch.Position, glm::vec3(1.0f)));
			Engine::Light light;
			light.Kind = Engine::LightKind::Point;
			light.Color = key ? glm::vec3(0.62f, 0.8f, 1.0f) : glm::vec3(1.0f, 0.62f, 0.32f);
			light.Intensity = key ? 9.0f : 2.2f;
			light.Range = key ? 7.0f : 2.6f;
			AddComponent<Engine::Light>(*e, light);
		}

		selected = 0;
		clicked = -1;
		leaving = false;
		settingsWas = false;
		clock = 0.0f;
		pose = -1;
		set = -1;
		capeCut = false;
		focusSet = false;
		punch = 0.0f;
		wind = glm::vec3(0.0f);
		lift = 0.0f;
		shot = Tableaux[0].Shot;
		was.fill(true); // Nothing counts as pressed until it is released once.
		realTime = 0.0f;
		cameraCut = true;
		Strike(0);
		punch = 0.0f;
		UpdateTableau(0.0f, 0.0f);
		UpdateCape(0.0f, true);
		Select(0);
		return 0;
	}

	void ManCatMenu::BuildMenu()
	{
		auto* render = GetRenderServices();

		if (!render || !render->Ui)
		{
			return;
		}

		auto& ui = *render->Ui;
		const Ui::FontSet& type = Ui::GetFonts(ui);
		menu = ui.CreateDocument();
		UiDocument& doc = *menu;
		UiStyle page;
		page.Width = page.Height = UiLength::Percent(1.0f);
		const UiNodeId root = CreateStyledNode(doc, doc.GetRoot(), page);

		// A dark wash up the left side so the type reads over the hero and the storm.
		UiStyle wash = Ui::Pin(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
		wash.AnchorMax = { 0.0f, 1.0f };
		wash.Width = UiLength::Pixels(980.0f);
		wash.Background = UiSrgbHex(Ui::Ink, 0.86f);
		wash.BackgroundEnd = UiSrgbHex(Ui::Ink, 0.0f);
		wash.Gradient = UiGradient::Horizontal;
		CreateStyledNode(doc, root, wash);

		// Letterbox bars: a film still.
		for (const float y : { 0.0f, 1.0f })
		{
			UiStyle bar = Ui::Pin(0.0f, y, 0.0f, y, 0.0f, 0.0f);
			bar.AnchorMax = { 1.0f, y };
			bar.Height = UiLength::Pixels(54.0f);
			bar.Background = UiSrgbHex(0x000000, 0.92f);
			CreateStyledNode(doc, root, bar);
		}

		// The title.
		UiStyle head = Ui::Pin(0.0f, 0.0f, 0.0f, 0.0f, 120.0f, 130.0f);
		head.Gap = 2.0f;
		title = CreateStyledNode(doc, root, head);
		Ui::Label(doc, title, type.Small, Ui::Tracked("THE NIGHT BELONGS TO THE"), 18.0f, Ui::Grey);
		Ui::Label(doc, title, type.Display, "MAN CAT", 132.0f, Ui::White);
		Ui::Rule(doc, title, 520.0f, Ui::Cyan, 0.85f);
		Ui::Label(doc, title, type.Label, Ui::Tracked("PORT FELINE"), 20.0f, Ui::Cyan);

		// The menu, low on the left.
		UiStyle column = Ui::Pin(0.0f, 1.0f, 0.0f, 1.0f, 120.0f, -190.0f);
		column.Gap = 10.0f;
		list = CreateStyledNode(doc, root, column);

		for (std::size_t i = 0; i < items.size(); ++i)
		{
			UiStyle row;
			row.Flow = UiFlow::Row;
			row.AlignItems = UiAlign::Center;
			row.Gap = 16.0f;
			row.HitTest = true;
			row.Padding = { 0.0f, 4.0f, 30.0f, 4.0f };
			const UiNodeId line = CreateStyledNode(doc, list, row);
			UiStyle mark;
			mark.Width = UiLength::Pixels(4.0f);
			mark.Height = UiLength::Pixels(30.0f);
			mark.Background = UiSrgbHex(Ui::Cyan, 1.0f);
			marks[i] = CreateStyledNode(doc, line, mark);
			items[i] = Ui::Label(doc, line, type.Label, Ui::Tracked(Items[i]), 26.0f, Ui::Grey);
			const int index = int(i);
			doc.OnClick(line, [this, index] { clicked = index; });
			doc.On(line, UiEventKind::Enter,
				[this, index](const UiEvent&)
				{
					if (!settings.IsOpen() && index != selected)
					{
						Select(index);
						sounds.Play("ui", 0.4f);
					}
				});
		}

		// The hint under the selection, and the key legend.
		UiStyle foot = Ui::Pin(0.0f, 1.0f, 0.0f, 1.0f, 124.0f, -128.0f);
		fade = Ui::Label(doc, root, type.Small, ItemHints[0], 17.0f, Ui::Grey, foot);
		legend = Ui::Label(doc, root, type.Small, "ENTER / A  SELECT      W S / D-PAD  MOVE      ESC / B  BACK", 14.0f, Ui::Dim,
			Ui::Pin(0.0f, 1.0f, 0.0f, 1.0f, 124.0f, -72.0f));

		// The name of the frozen moment, low on the right like a film's caption.
		UiStyle tag = Ui::Pin(1.0f, 1.0f, 1.0f, 1.0f, -110.0f, -86.0f);
		tag.Gap = 4.0f;
		tag.AlignItems = UiAlign::End;
		caption = CreateStyledNode(doc, root, tag);
		Ui::Label(doc, caption, type.Small, Ui::Tracked("FREEZE FRAME"), 14.0f, Ui::Grey);
		captionName = Ui::Label(doc, caption, type.Label, Ui::Tracked(Tableaux[0].Name), 24.0f, Ui::Cyan);

		Engine::UiCanvas canvas;
		canvas.Document = menu;
		canvas.ReferenceHeight = 1080.0f;
		canvas.Interactive = true;
		canvas.Order = 5;
		AddComponent<Engine::UiCanvas>(CreateEntity("Man Cat menu"), canvas);
	}

	void ManCatMenu::BuildSettings()
	{
		const auto* render = GetRenderServices();

		if (!render || !render->Ui)
		{
			return;
		}

		PauseTheme theme = MakePauseTheme(*render->Ui, "SETTINGS", "");
		theme.Kicker = "MAN CAT";
		theme.TitleSize = 76.0f;
		theme.RowsTop = 250.0f;
		theme.PauseSimulation = false;
		theme.ShowBackdrop = false;
		theme.SidePanel = false;
		settings.Build(*this, std::move(theme), MakeSettingsPages(*this));
		settings.OnSound = [this](bool press) { sounds.Play("ui", press ? 0.9f : 0.45f); };
		settings.OnHighlight = [this](int page, int row)
		{
			const auto pick = [row](const auto& table) { return table[std::clamp(row, 0, int(std::size(table)) - 1)]; };
			Strike(page == 0 ? pick(ControlsPose) : page == 1 ? pick(AudioPose) : pick(GameplayPose));
		};
	}

	void ManCatMenu::Select(int item)
	{
		selected = (item + int(items.size())) % int(items.size());

		if (!menu)
		{
			return;
		}

		const Ui::FontSet& type = Ui::GetFonts(*GetRenderServices()->Ui);

		for (std::size_t i = 0; i < items.size(); ++i)
		{
			const bool on = int(i) == selected;
			Ui::SetColour(*menu, items[i], on ? Ui::White : Ui::Grey, on ? 1.0f : 0.7f);
			auto mark = menu->GetStyle(marks[i]);
			mark.Opacity = on ? 1.0f : 0.0f;
			menu->SetStyle(marks[i], mark);
			auto text = menu->GetStyle(items[i]);
			text.Translate = { on ? 6.0f : 0.0f, 0.0f };
			menu->SetStyle(items[i], text);
		}

		Ui::SetText(*menu, fade, type.Small, ItemHints[selected], 17.0f);
		Strike(ItemPose[selected]);
	}

	void ManCatMenu::Strike(int next)
	{
		next = std::clamp(next, 0, int(std::size(Tableaux)) - 1);

		if (next == pose)
		{
			return;
		}

		const bool first = pose < 0;
		pose = next;
		poseTime = 0.0f;
		const Tableau& t = Tableaux[pose];
		// A new set is a hard cut, the way a racing game's menu cuts between its showrooms: no
		// swing across the city, the body already in its lean, the cape settled.
		const bool cut = int(t.Where) != set;
		set = int(t.Where);

		if (t.Clip != None)
		{
			// Through the move at speed, then frozen on its sharpest frame.
			PlayClip(player, t.Clip, 3.2f, 1.0e6f);
		}
		else
		{
			player.Action = ClipId::Count;
		}

		player.Mode = t.Body == Base::Glide ? PlayerMode::Glide : PlayerMode::Perch;
		player.Dive = t.Dive;
		player.Bank = t.Bank;
		PlaceCrowd();

		if (cut)
		{
			player.Pitch = t.Pitch;
			player.Roll = t.Roll;
			player.PitchRate = player.RollRate = 0.0f;
			lift = t.Lift;
			shot = t.Shot;
			focusSet = false;
			cameraCut = true;
			capeCut = true;
			const float yaw = places[std::size_t(set)].Yaw;
			wind = Right(yaw) * t.Rush.x + glm::vec3(0.0f, t.Rush.y, 0.0f) + Forward(yaw) * t.Rush.z;
			player.Position = places[std::size_t(set)].At + glm::vec3(0.0f, lift, 0.0f);
			player.Yaw = yaw;
		}

		if (!first && cut)
		{
			punch = 0.6f;
			sounds.Play("whoosh", 0.45f, 0.9f);
		}
		else if (!first)
		{
			punch = 1.0f;
			// The burst of motion: the body is flung toward the new lean.
			player.PitchRate += (t.Pitch - player.Pitch) * 6.0f;
			player.RollRate += (t.Roll - player.Roll) * 6.0f;
			sounds.Play("whoosh", 0.55f, 1.0f + 0.05f * float(pose % 3));
		}

		if (menu)
		{
			const Ui::FontSet& type = Ui::GetFonts(*GetRenderServices()->Ui);
			Ui::SetText(*menu, captionName, type.Label, Ui::Tracked(t.Name), 24.0f);
		}
	}

	void ManCatMenu::UpdateTableau(float dt, float realDt)
	{
		const Tableau& t = Tableaux[std::max(pose, 0)];
		poseTime += realDt;

		// Hold the frame once the clip reaches it.
		if (t.Clip != None && player.Action == t.Clip)
		{
			const float stop = GetClip(t.Clip).Duration * t.Freeze;

			if (player.ActionTime >= stop)
			{
				player.ActionTime = stop;
				player.ActionSpeed = 0.0f;
			}
		}

		Pose base;

		switch (t.Body)
		{
		case Base::Guard:
			base = IdlePose(0.35f, true);
			break;
		case Base::Air:
			base = AirPose(0.4f);
			break;
		case Base::Grapple:
			base = GrapplePose(0.35f);
			break;
		case Base::Glide:
			base = GlidePose(t.Dive, t.Bank);
			break;
		default:
			base = PerchPose(clock);
			break;
		}

		AnimateActor(player, dt, base, 1.0f, 100 + pose, 0.14f);

		// The lean: a stiff spring, so the snap overshoots a touch and settles.
		const auto spring = [dt](float& value, float& rate, float target)
		{
			rate += ((target - value) * 90.0f - rate * 13.0f) * dt;
			value += rate * dt;
		};
		spring(player.Pitch, player.PitchRate, t.Pitch);
		spring(player.Roll, player.RollRate, t.Roll);

		// The air rushing past, gusting: what the cape and the rain on him feel.
		const Place& place = places[std::size_t(std::max(set, 0))];
		const float yaw = place.Yaw;
		const float gust = 1.0f + 0.22f * std::sin(clock * 1.9f) + 0.12f * std::sin(clock * 5.3f + 1.0f);
		const glm::vec3 rush = (Right(yaw) * t.Rush.x + glm::vec3(0.0f, t.Rush.y, 0.0f) + Forward(yaw) * t.Rush.z) * gust;
		wind += (rush - wind) * std::min(1.0f, dt * 5.0f);
		player.Velocity = wind;
		lift += (t.Lift - lift) * std::min(1.0f, dt * 9.0f);
		player.Position = place.At + glm::vec3(0.0f, lift, 0.0f);
		player.Yaw = yaw;

		// The thugs, frozen with him (or parked out of sight off the street set).
		const Extra* extras = Crowds[std::size_t(std::max(pose, 0))];

		for (std::size_t i = 0; i < crowd.size(); ++i)
		{
			Actor& thug = crowd[i];
			const Extra& e = extras[i];

			if (thug.Action == e.Clip && e.Clip != ClipId::Count)
			{
				const float stop = GetClip(e.Clip).Duration * e.Freeze;

				if (thug.ActionTime >= stop)
				{
					thug.ActionTime = stop;
					thug.ActionSpeed = 0.0f;
				}
			}

			Pose stance;

			switch (e.Body)
			{
			case Stance::Dizzy:
				stance = DizzyPose(clock + float(i));
				break;
			case Stance::Down:
				stance = LyingPose();
				break;
			case Stance::Airborne:
				stance = AirPose(0.7f);
				break;
			default:
				stance = IdlePose(0.3f + 0.2f * float(i), true);
				break;
			}

			AnimateActor(thug, dt, stance, 1.0f, 200 + pose * 4 + int(i), 0.12f);
		}

		// The grapnel line, from his hand to the cornice.
		if (auto* line = rope != entt::null ? GetRegistry().try_get<Engine::Transform>(rope) : nullptr)
		{
			const glm::vec3 hand = JointWorld(player, HandR);
			const glm::vec3 span = hook - hand;
			const float length = glm::length(span);

			if (t.Where == Set::Wall && length > 0.1f)
			{
				line->SetPosition(hand + span * 0.5f);
				line->SetRotation(AlongLine(span / length));
				line->SetScale(glm::vec3(0.022f, 0.022f, length));
			}
			else
			{
				line->SetScale(glm::vec3(0.0f));
			}
		}
	}

	void ManCatMenu::PlaceCrowd()
	{
		const Extra* extras = Crowds[std::size_t(std::max(pose, 0))];
		const Place& place = places[std::size_t(std::max(set, 0))];
		const glm::vec3 hero = place.At;

		for (std::size_t i = 0; i < crowd.size(); ++i)
		{
			Actor& thug = crowd[i];
			const Extra& e = extras[i];

			if (e.Kind == Look::Count || set != int(Set::Street))
			{
				thug.Position = hero + glm::vec3(0.0f, -400.0f, 0.0f);
				thug.Action = ClipId::Count;
				continue;
			}

			const glm::vec3 feet = hero + Right(place.Yaw) * e.Right + Forward(place.Yaw) * e.Ahead;
			thug.Position = feet + glm::vec3(0.0f, e.Lift, 0.0f);
			thug.Yaw = YawToward(feet, hero);
			thug.Pitch = e.Pitch;
			thug.Roll = 0.0f;
			thug.PitchRate = thug.RollRate = 0.0f;
			thug.Velocity = glm::vec3(0.0f);

			if (e.Clip != ClipId::Count)
			{
				PlayClip(thug, e.Clip, 3.2f, 1.0e6f);
			}
			else
			{
				thug.Action = ClipId::Count;
			}
		}
	}

	void ManCatMenu::FindSets()
	{
		const Perch& roof = city->MenuPerch;
		places[0] = { roof.Position, roof.Yaw };

		// The street: the floor of the first arena down at street level, the hero turned so the
		// lit middle of the city is behind the thugs he faces.
		places[1] = { glm::vec3(roof.Position.x, 0.0f, roof.Position.z) + Forward(roof.Yaw) * 12.0f, roof.Yaw };

		for (const Arena& arena : city->Arenas)
		{
			if (arena.Centre.y < 1.5f && arena.Theme != ArenaTheme::Rooftop)
			{
				places[1].At = arena.Centre;
				places[1].Yaw = std::atan2(arena.Centre.x, arena.Centre.z); // Facing away from the middle.
				break;
			}
		}

		// The wall: hanging in the air a few metres out from a tower, the line up to a stone cat on
		// its cornice. Clear air round him, round the camera and below.
		const glm::vec3 up(0.0f, 1.0f, 0.0f);
		float best = 1.0e9f;
		places[2] = { roof.Position + Forward(roof.Yaw) * 4.0f - up * 8.0f, roof.Yaw + 3.14159265f };
		hook = roof.Position + up * 0.4f;

		for (const Perch& perch : city->Perches)
		{
			if (perch.Position.y < 16.0f || perch.Position.y > 44.0f || glm::length(perch.Position - roof.Position) < 12.0f)
			{
				continue;
			}

			const glm::vec3 out = Forward(perch.Yaw);
			const glm::vec3 across = Right(perch.Yaw);
			const glm::vec3 at = perch.Position + out * 4.2f - up * 7.5f;

			if (!Clear(*city, at + up, 1.3f) || !Clear(*city, at + out * 2.5f + up, 1.0f) || !Clear(*city, at + out * 2.2f + across * 2.6f + up, 1.0f) ||
				!Clear(*city, at + out * 2.2f - across * 2.6f + up, 1.0f) || !Clear(*city, at - up * 3.0f, 0.5f))
			{
				continue;
			}

			const float score = std::abs(perch.Position.y - 28.0f);

			if (score < best)
			{
				best = score;
				places[2] = { at, perch.Yaw + 3.14159265f };
				hook = perch.Position + up * 0.4f;
			}
		}

		// The sky: out over the square from his roof, high above the streets.
		places[3] = { roof.Position + Forward(roof.Yaw) * 22.0f + up * 10.0f, roof.Yaw };
	}

	void ManCatMenu::Choose(int item)
	{
		sounds.Play("ui", 0.9f);
		Session& session = GetSession();

		switch (item)
		{
		case 0:
			session.Autopilot = false;
			session.StartArena = -1;
			session.NextScene = "ManCat";
			leaving = true;
			sounds.PlayAt("meow", player.Position, 0.8f);
			DispatchCommand("load ManCatLoading");
			break;
		case 1:
			session.Autopilot = true;
			session.StartArena = 0;
			session.NextScene = "ManCat";
			leaving = true;
			DispatchCommand("load ManCatLoading");
			break;
		case 2:
			settings.Show(*this, 0, 0);
			break;
		case 3:
			settings.Show(*this, 2, 0);
			break;
		default:
			leaving = true;
			DispatchCommand("load MainMenu");
			break;
		}
	}

	void ManCatMenu::Update(double dtIn)
	{
		const float realDt = std::min(static_cast<float>(GetTime().RealDelta), 0.05f);
		const float dt = std::min(static_cast<float>(dtIn), 0.05f);
		clock += realDt;
		realTime += realDt;
		const bool settingsOpen = settings.Update(*this, false);
		const bool justClosed = settingsWas && !settings.IsOpen();
		settingsWas = settings.IsOpen();

		if (justClosed)
		{
			Strike(ItemPose[selected]);
		}

		// Input: edges on the keyboard, the pad and the left stick.
		if (const auto* input = GetInputSystem(); input && !leaving)
		{
			const float ly = input->GetAnyGamepadAxis(GamepadAxis::LeftY);
			const std::array<bool, 8> now = {
				input->IsKeyDown(KeyCode::Up) || input->IsKeyDown(KeyCode::W) || input->IsAnyGamepadButtonDown(GamepadButton::DpadUp) || ly < -0.5f,
				input->IsKeyDown(KeyCode::Down) || input->IsKeyDown(KeyCode::S) || input->IsAnyGamepadButtonDown(GamepadButton::DpadDown) || ly > 0.5f,
				input->IsKeyDown(KeyCode::Enter) || input->IsKeyDown(KeyCode::Space) || input->IsAnyGamepadButtonDown(GamepadButton::South),
				input->IsKeyDown(KeyCode::Escape) || input->IsAnyGamepadButtonDown(GamepadButton::East),
				false,
				false,
				false,
				false,
			};
			const auto pressed = [&](std::size_t i) { return now[i] && !was[i]; };

			if (settingsOpen || justClosed)
			{
				// The settings screen has the keys (and the press that closed it is not ours).
			}
			else if (pressed(0))
			{
				Select(selected - 1);
				sounds.Play("ui", 0.5f);
			}
			else if (pressed(1))
			{
				Select(selected + 1);
				sounds.Play("ui", 0.5f);
			}
			else if (pressed(2))
			{
				Choose(selected);
			}
			else if (pressed(3))
			{
				Choose(4);
			}

			was = now;
		}

		if (clicked >= 0 && !leaving && !settingsOpen)
		{
			const int item = clicked;
			clicked = -1;
			Select(item);
			Choose(item);
		}

		clicked = -1;

		// Development captures: SWIM_TITLE_POSE=<n> holds one moment.
		if (static const char* forced = std::getenv("SWIM_TITLE_POSE"); forced && clock > 1.0f)
		{
			Strike(std::atoi(forced));
		}

		// The hero frozen mid-move; the storm and his cape still going.
		UpdateTableau(dt, realDt);
		UpdateCape(dt, capeCut);
		capeCut = false;
		const auto thunder = night.Update(*this, dt, cameraEye);

		if (thunder.Delay > 0.0f)
		{
			pending.push_back({ "thunder", thunder.Delay, thunder.Loudness, glm::vec3(0.0f), false });
		}

		if (std::fmod(clock, 23.0f) < realDt)
		{
			pending.push_back({ "meow", 0.0f, 0.35f, player.Position, true });
		}

		UpdateAudio(dt, realDt);

		if (auto* cameras = GetCameraSystem())
		{
			// Face to face, close: the hero on the right third (clear of the menu), the camera a
			// little low so the storm is behind him. Each moment has its own framing, eased.
			const Tableau& t = Tableaux[std::max(pose, 0)];
			shot += (t.Shot - shot) * std::min(1.0f, realDt * 3.0f);
			punch = std::max(0.0f, punch - realDt * 3.2f);
			const float yaw = places[std::size_t(std::max(set, 0))].Yaw;
			// Framed on the body as posed (a dive tips him head down, a crouch sinks him).
			const glm::mat4 world = ActorWorld(player);
			const glm::vec3 aim = glm::mix(glm::vec3(world * player.Joints[Chest][3]), glm::vec3(world * player.Joints[Head][3]), 0.35f);
			focus = focusSet ? focus + (aim - focus) * std::min(1.0f, realDt * 4.0f) : aim;
			focusSet = true;
			const glm::vec3 chest = focus;
			const float sway = std::sin(clock * 0.31f) * 0.1f;
			// Each set has its own angle: face to face on the roof, side-on in the street (the
			// thug he hits beside him in frame), from the open air off the wall, and from behind and
			// above in the sky, the city spread out below him.
			glm::vec2 angle{ 1.0f, -(0.55f + sway) }; // Forward, right.

			switch (Set(std::max(set, 0)))
			{
			case Set::Street:
				angle = { 0.55f, -(1.0f + sway) };
				break;
			case Set::Wall:
				angle = { -0.6f, -(1.0f + sway) };
				break;
			case Set::Sky:
				angle = { -1.0f, -(0.5f + sway) };
				break;
			default:
				break;
			}

			const glm::vec3 toward = glm::normalize(Forward(yaw) * angle.x + Right(yaw) * angle.y);
			const float distance = shot.x * (1.0f - 0.1f * punch);
			const glm::vec3 eye = chest + toward * distance + glm::vec3(0.0f, shot.y + 0.05f * std::sin(clock * 0.23f), 0.0f);
			// Aim to the left of him on screen, so he sits right of centre, clear of the menu.
			const glm::vec3 screenRight = glm::normalize(glm::cross(-toward, glm::vec3(0.0f, 1.0f, 0.0f)));
			const glm::vec3 target = chest - screenRight * shot.z * 0.7f - toward * 0.2f + glm::vec3(0.0f, 0.05f, 0.0f);
			cameraEye = eye;
			auto& camera = cameras->GetCamera();
			camera.LookAt(eye, target);
			camera.SetFieldOfView(shot.w - 5.0f * punch * punch);

			// The lights ride with the shot; the key flares a moment as he snaps into a pose.
			auto& registry = GetRegistry();
			const glm::vec3 side = glm::normalize(glm::cross(target - eye, glm::vec3(0.0f, 1.0f, 0.0f)));

			if (auto* key = registry.try_get<Engine::Transform>(keyLight))
			{
				key->SetPosition(chest + toward * 1.6f - side * 1.1f + glm::vec3(0.0f, 1.3f, 0.0f));
			}

			if (auto* light = registry.try_get<Engine::Light>(keyLight))
			{
				light->Intensity = 9.0f + 22.0f * punch * punch;
			}

			if (auto* rim = registry.try_get<Engine::Transform>(rimLight))
			{
				rim->SetPosition(chest - toward * 0.75f + side * 0.7f + glm::vec3(0.0f, 0.6f, 0.0f));
			}

			if (cameraCut)
			{
				cameras->RequestCameraCut();
				cameraCut = false;
			}
		}

		// The title breathes in on arrival; the menu steps aside for the settings.
		if (menu)
		{
			const float away = settings.IsOpen() ? 0.0f : 1.0f;
			Fade(*menu, title, std::min(1.0f, clock / 1.6f) * away);
			Fade(*menu, list, away);
			Fade(*menu, fade, away);
			Fade(*menu, legend, away);
		}
	}

	int ManCatMenu::Exit()
	{
		settings.Reset();
		sounds.Stop();
		DestroyActor(player);

		for (Actor& thug : crowd)
		{
			DestroyActor(thug);
		}

		night.Leave(*this);
		look.Leave(*this);
		menu.reset();
		return 0;
	}

	// --- Loading screen ---------------------------------------------------------------------------------

	int ManCatLoading::Init()
	{
		ApplyVolume(*this);
		const bool first = look.Enter(*this);
		BuildReel();

		if (reel)
		{
			static const CityData open{}; // No streets to keep the rain off: open sky.
			night.Enter(*this, open, first);
		}

		time = tipTime = shown = 0.0f;
		ready = IsCityReady();
		leaving = false;
		random.seed(static_cast<std::uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count() & 0xffffffff));

		if (!ready)
		{
			building = std::async(std::launch::async, [] { return PrepareCity(); });
		}

		if (auto* render = GetRenderServices(); render && render->Settings)
		{
			// Black, whatever the last scene left.
			render->Settings->Effects.Fade = 1.0f;
			render->Settings->Effects.FadeColor = { 0.0f, 0.0f, 0.0f };
		}

		auto* render = GetRenderServices();

		if (!render || !render->Ui)
		{
			return 0;
		}

		auto& ui = *render->Ui;
		const Ui::FontSet& type = Ui::GetFonts(ui);
		document = ui.CreateDocument();
		UiDocument& doc = *document;
		UiStyle page;
		page.Width = page.Height = UiLength::Percent(1.0f);
		page.Background = UiSrgbHex(0x020304, reel ? 0.0f : 1.0f);
		const UiNodeId root = CreateStyledNode(doc, doc.GetRoot(), page);

		// Letterbox bars and a shade low down, so the tip reads over the reel.
		UiStyle shade;
		shade.Absolute = true;
		shade.AnchorMin = { 0.0f, 0.5f };
		shade.AnchorMax = { 1.0f, 1.0f };
		shade.Background = UiSrgbHex(0x000000, 0.0f);
		shade.BackgroundEnd = UiSrgbHex(0x000000, 0.82f);
		shade.Gradient = UiGradient::Vertical;
		CreateStyledNode(doc, root, shade);

		for (const float edge : { 0.0f, 1.0f })
		{
			UiStyle bar;
			bar.Absolute = true;
			bar.AnchorMin = { 0.0f, edge };
			bar.AnchorMax = { 1.0f, edge };
			bar.Pivot = { 0.0f, edge };
			bar.Height = UiLength::Pixels(64.0f);
			bar.Background = UiSrgbHex(0x000000, 1.0f);
			CreateStyledNode(doc, root, bar);
		}

		// The emblem: two cat ears over a pair of eyes, faint and breathing, bottom right.
		UiStyle mark = Ui::Pin(1.0f, 1.0f, 1.0f, 1.0f, -120.0f, -110.0f);
		mark.AlignItems = UiAlign::Center;
		mark.Gap = 10.0f;
		emblem = CreateStyledNode(doc, root, mark);
		UiStyle ears;
		ears.Flow = UiFlow::Row;
		ears.Gap = 34.0f;
		const UiNodeId earRow = CreateStyledNode(doc, emblem, ears);

		for (int i = 0; i < 2; ++i)
		{
			UiStyle ear;
			ear.Width = UiLength::Pixels(16.0f);
			ear.Height = UiLength::Pixels(26.0f);
			ear.CornerRadius = 3.0f;
			ear.Background = UiSrgbHex(Ui::Cyan, 0.9f);
			CreateStyledNode(doc, earRow, ear);
		}

		UiStyle eyes;
		eyes.Flow = UiFlow::Row;
		eyes.Gap = 10.0f;
		const UiNodeId eyeRow = CreateStyledNode(doc, emblem, eyes);

		for (std::size_t i = 0; i < dots.size(); ++i)
		{
			UiStyle dot;
			dot.Width = UiLength::Pixels(i == 1 ? 8.0f : 22.0f);
			dot.Height = UiLength::Pixels(8.0f);
			dot.CornerRadius = 4.0f;
			dot.Background = UiSrgbHex(i == 1 ? Ui::Dim : Ui::Cyan, 1.0f);
			dots[i] = CreateStyledNode(doc, eyeRow, dot);
		}

		status = Ui::Label(doc, emblem, type.Small, Ui::Tracked("LOADING"), 13.0f, Ui::Grey);
		UiStyle trough;
		trough.Width = UiLength::Pixels(140.0f);
		trough.Height = UiLength::Pixels(2.0f);
		trough.Background = UiSrgbHex(Ui::White, 0.12f);
		const UiNodeId bar = CreateStyledNode(doc, emblem, trough);
		UiStyle fillStyle;
		fillStyle.Width = UiLength::Pixels(0.0f);
		fillStyle.Height = UiLength::Percent(1.0f);
		fillStyle.Background = UiSrgbHex(Ui::Cyan, 1.0f);
		fill = CreateStyledNode(doc, bar, fillStyle);

		// The tip, low on the left.
		UiStyle tipBox = Ui::Pin(0.0f, 1.0f, 0.0f, 1.0f, 120.0f, -110.0f);
		tipBox.Gap = 8.0f;
		const UiNodeId box = CreateStyledNode(doc, root, tipBox);
		tipKind = Ui::Label(doc, box, type.Small, " ", 15.0f, Ui::Cyan);
		tipTitle = Ui::Label(doc, box, type.Display, " ", 42.0f, Ui::White);
		Ui::Rule(doc, box, 380.0f, Ui::Cyan, 0.7f);
		UiStyle text;
		text.Width = UiLength::Pixels(760.0f);
		text.TextWrap = Swim::Text::TextWrap::Word;
		text.LineSpacing = 1.15f;
		tipText = Ui::Label(doc, box, type.Small, " ", 22.0f, Ui::Grey, text);

		Engine::UiCanvas canvas;
		canvas.Document = document;
		canvas.ReferenceHeight = 1080.0f;
		canvas.Order = 50;
		AddComponent<Engine::UiCanvas>(CreateEntity("Man Cat loading"), canvas);
		ShowTip(static_cast<int>(random() % std::size(Tips)));
		return 0;
	}

	void ManCatLoading::ShowTip(int index)
	{
		tip = index % static_cast<int>(std::size(Tips));
		tipTime = 0.0f;

		if (!document)
		{
			return;
		}

		const Ui::FontSet& type = Ui::GetFonts(*GetRenderServices()->Ui);
		Ui::SetText(*document, tipKind, type.Small, Ui::Tracked(Tips[tip].Kind), 15.0f);
		Ui::SetText(*document, tipTitle, type.Display, Tips[tip].Title, 42.0f);
		Ui::SetText(*document, tipText, type.Small, Tips[tip].Text, 22.0f);
	}

	void ManCatLoading::Update(double dt)
	{
		(void)dt;
		const float realDt = std::min(static_cast<float>(GetTime().RealDelta), 0.05f);
		time += realDt;
		UpdateReel(realDt);
		tipTime += realDt;
		constexpr float LeastSeconds = 2.8f;

		if (tipTime > 6.5f)
		{
			ShowTip(tip + 1 + static_cast<int>(random() % (std::size(Tips) - 1)));
		}

		if (!ready && building.valid() && building.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
		{
			building.get();
			ready = true;
		}

		const float target = std::min(time / LeastSeconds, ready ? 1.0f : 0.85f);
		shown += (target - shown) * (1.0f - std::exp(-realDt * 5.0f));

		if (document)
		{
			auto style = document->GetStyle(fill);
			style.Width = UiLength::Pixels(140.0f * std::clamp(shown, 0.0f, 1.0f));
			document->SetStyle(fill, style);
			// The eyes blink now and then; the emblem breathes.
			const bool blink = std::fmod(time, 3.1f) > 2.95f;

			for (std::size_t i = 0; i < dots.size(); i += 2)
			{
				auto eye = document->GetStyle(dots[i]);
				eye.Height = UiLength::Pixels(blink ? 1.5f : 8.0f);
				document->SetStyle(dots[i], eye);
			}

			Fade(*document, emblem, 0.55f + 0.35f * std::sin(time * 1.7f));
		}

		if (!leaving && ready && time >= LeastSeconds)
		{
			leaving = true;
			Engine::LoadingScreen::PlainNext();
			DispatchCommand("load " + GetSession().NextScene);
		}
	}

	int ManCatLoading::Exit()
	{
		if (building.valid())
		{
			building.wait();
		}

		document.reset();

		if (reel)
		{
			DestroyActor(player);
			night.Leave(*this);
		}

		look.Leave(*this);
		return 0;
	}

	// --- The loading reel --------------------------------------------------------------------------------

	namespace
	{
		constexpr float BlockSpacing = 15.0f;
		constexpr std::size_t BlockRows = 14;
		// A street canyon: a row of buildings each side of a four lane road, a taller row behind.
		constexpr float BlockColumns[] = { -31.0f, -17.5f, 17.5f, 31.0f };
		constexpr float FlightSpeed = 17.0f;
		constexpr float FlightHeight = 15.0f;
		constexpr float RoadHalf = 7.0f;  // Kerb to kerb.
		constexpr float WalkWidth = 4.0f; // The pavement each side.

		std::uint32_t ReelHash(std::uint32_t x)
		{
			x ^= x >> 16;
			x *= 0x7feb352du;
			x ^= x >> 15;
			x *= 0x846ca68bu;
			x ^= x >> 16;
			return x;
		}

		// 0..1 from a seed.
		float ReelUnit(std::uint32_t seed)
		{
			return float(ReelHash(seed) & 0xffffu) / 65535.0f;
		}
	} // namespace

	void ManCatLoading::BuildReel()
	{
		auto* render = GetRenderServices();

		if (!render || !render->HasRenderer() || !render->Meshes || !render->Materials)
		{
			return;
		}

		materials = EnsureCharacterAssets(*this);
		auto& library = *render->Materials;
		const auto cube = render->Meshes->Get(Engine::BuiltinMesh::Cube);
		const std::uint32_t facade = Material(library, "ManCat.ReelFacade", glm::vec3(0.16f, 0.085f, 0.07f), 0.0f, 0.75f);
		const std::uint32_t window = Material(library, "ManCat.ReelWindows", glm::vec3(0.9f, 0.62f, 0.32f), 0.0f, 0.4f, glm::vec3(2.6f, 1.6f, 0.7f));
		neon = {
			Material(library, "ManCat.ReelNeonPink", glm::vec3(1.0f, 0.18f, 0.58f), 0.0f, 0.3f, glm::vec3(7.0f, 1.0f, 3.6f)),
			Material(library, "ManCat.ReelNeonCyan", glm::vec3(0.18f, 0.9f, 1.0f), 0.0f, 0.3f, glm::vec3(0.9f, 5.5f, 7.0f)),
			Material(library, "ManCat.ReelNeonAmber", glm::vec3(1.0f, 0.7f, 0.15f), 0.0f, 0.3f, glm::vec3(7.0f, 4.0f, 0.7f)),
			Material(library, "ManCat.ReelNeonViolet", glm::vec3(0.6f, 0.35f, 1.0f), 0.0f, 0.3f, glm::vec3(3.6f, 1.8f, 7.0f)),
		};

		const auto spawn = [&](const char* name, std::uint32_t material)
		{
			MeshSpawn piece;
			piece.Name = name;
			piece.Mesh = cube;
			piece.Material = material;
			piece.Scale = glm::vec3(1.0f);
			return SpawnMesh(*this, piece);
		};

		blocks.assign(BlockRows * std::size(BlockColumns), Block{});

		for (std::size_t i = 0; i < blocks.size(); ++i)
		{
			Block& b = blocks[i];
			b.Body = spawn("Reel building", facade);
			b.BandX = spawn("Reel windows", window);
			b.BandZ = spawn("Reel windows", window);
			b.Sign = spawn("Reel sign", neon[i % neon.size()]);
			b.Glow = CreateEntity("Reel sign light");
			AddComponent<Engine::Transform>(b.Glow, Engine::Transform(glm::vec3(0.0f), glm::vec3(1.0f)));
			Engine::Light light;
			light.Kind = Engine::LightKind::Point;
			light.Intensity = 0.0f;
			light.Range = 18.0f;
			AddComponent<Engine::Light>(b.Glow, light);
			PlaceBlock(i, 20.0f - float(i / std::size(BlockColumns)) * BlockSpacing);
		}

		// The street: wet asphalt that catches the lamps, kerbs, pavements, dashes, lamps, cars.
		streetMaterials = {
			Material(library, "ManCat.ReelAsphalt", glm::vec3(0.035f, 0.036f, 0.04f), 0.0f, 0.22f),
			Material(library, "ManCat.ReelPavement", glm::vec3(0.16f, 0.155f, 0.15f), 0.0f, 0.55f),
			Material(library, "ManCat.ReelKerb", glm::vec3(0.3f, 0.29f, 0.27f), 0.0f, 0.6f),
			Material(library, "ManCat.ReelDash", glm::vec3(0.75f, 0.7f, 0.5f), 0.0f, 0.5f, glm::vec3(0.12f, 0.11f, 0.07f)),
			Material(library, "ManCat.ReelPole", glm::vec3(0.05f, 0.06f, 0.06f), 0.85f, 0.4f),
			Material(library, "ManCat.ReelLampHead", glm::vec3(1.0f, 0.8f, 0.5f), 0.0f, 0.3f, glm::vec3(9.0f, 6.0f, 2.6f)),
			Material(library, "ManCat.ReelCar", glm::vec3(0.08f, 0.1f, 0.14f), 0.7f, 0.25f),
			Material(library, "ManCat.ReelTail", glm::vec3(0.8f, 0.05f, 0.04f), 0.0f, 0.3f, glm::vec3(6.0f, 0.3f, 0.2f)),
		};
		rows.assign(BlockRows, StreetRow{});

		for (std::size_t i = 0; i < rows.size(); ++i)
		{
			StreetRow& row = rows[i];
			// Ground, road, two pavements, two kerbs, two dashes, two poles, two lamp heads.
			const std::uint32_t kinds[12] = { 1, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5 };

			for (std::size_t k = 0; k < row.Pieces.size(); ++k)
			{
				row.Pieces[k] = spawn("Reel street", streetMaterials[kinds[k]]);
			}

			for (entt::entity& lamp : row.Lamps)
			{
				lamp = CreateEntity("Reel street lamp");
				AddComponent<Engine::Transform>(lamp, Engine::Transform(glm::vec3(0.0f), glm::vec3(1.0f)));
				Engine::Light light;
				light.Kind = Engine::LightKind::Point;
				light.Color = glm::vec3(1.0f, 0.78f, 0.5f);
				light.Intensity = 380.0f;
				light.Range = 19.0f;
				AddComponent<Engine::Light>(lamp, light);
			}

			cars.push_back(spawn("Reel car", streetMaterials[6]));
			cars.push_back(spawn("Reel car lights", streetMaterials[7]));
			PlaceRow(i, 20.0f - float(i) * BlockSpacing);
		}

		player = Player{};
		SpawnActor(player, Look::Hero, glm::vec3(0.0f, FlightHeight, 0.0f), 0.0f);
		player.Mode = PlayerMode::Glide;
		cape = Cape{};
		reel = true;
		reelTime = 0.0f;
		shotIndex = -1;
	}

	// A building at row z: a new random height and size, lit window bands, a sign on one in three.
	void ManCatLoading::PlaceBlock(std::size_t index, float z)
	{
		auto& registry = GetRegistry();
		Block& b = blocks[index];
		b.Z = z;
		const std::uint32_t seed = std::uint32_t(index) * 7919u + std::uint32_t(int(std::floor(-z / BlockSpacing)) + 1000) * 104729u;
		const float column = BlockColumns[index % std::size(BlockColumns)];
		const bool front = std::abs(column) < 25.0f;
		// The street row keeps its frontage back of the pavement.
		const float width = front ? 9.5f + ReelUnit(seed + 2) * 3.0f : 10.0f + ReelUnit(seed + 2) * 5.0f;
		const float x = front ? glm::sign(column) * (RoadHalf + WalkWidth + 0.3f + width * 0.5f + ReelUnit(seed + 1) * 1.2f)
							  : column + (ReelUnit(seed + 1) - 0.5f) * 3.0f;
		const float depth = 9.0f + ReelUnit(seed + 3) * 4.0f;
		// The row on the street stands over him; the row behind it taller still.
		const float side = std::abs(x) > 25.0f ? 1.0f : 0.0f;
		const float height = 17.0f + ReelUnit(seed + 4) * 14.0f + side * (6.0f + ReelUnit(seed + 5) * 16.0f);
		const auto set = [&](entt::entity e, const glm::vec3& at, const glm::vec3& size)
		{
			if (auto* t = registry.try_get<Engine::Transform>(e))
			{
				t->SetPosition(at);
				t->SetScale(size);
			}
		};

		set(b.Body, { x, height * 0.5f, z }, { width, height, depth });
		const float band = height - 2.5f - ReelUnit(seed + 6) * 3.0f;
		set(b.BandX, { x, band, z }, { width + 0.08f, 0.9f + ReelUnit(seed + 7) * 1.2f, depth * 0.7f });
		set(b.BandZ, { x, band - 3.2f, z }, { width * 0.7f, 0.9f, depth + 0.08f });
		const bool sign = ReelUnit(seed + 8) < 0.4f;
		const glm::vec3 board(x, height + 1.6f, z + depth * 0.35f);
		set(b.Sign, board, sign ? glm::vec3(width * 0.55f, 1.4f, 0.18f) : glm::vec3(0.0f));
		static const glm::vec3 glow[] = { { 1.0f, 0.25f, 0.6f }, { 0.25f, 0.85f, 1.0f }, { 1.0f, 0.65f, 0.2f }, { 0.6f, 0.4f, 1.0f } };

		if (auto* t = registry.try_get<Engine::Transform>(b.Glow))
		{
			t->SetPosition(board + glm::vec3(0.0f, -0.5f, 2.5f));
		}

		if (auto* light = registry.try_get<Engine::Light>(b.Glow))
		{
			light->Color = glow[index % std::size(glow)];
			light->Intensity = sign ? 650.0f : 0.0f;
		}
	}

	// A length of street at z: lamps staggered each side, a parked car now and then.
	void ManCatLoading::PlaceRow(std::size_t index, float z)
	{
		auto& registry = GetRegistry();
		StreetRow& row = rows[index];
		row.Z = z;
		const std::uint32_t seed = std::uint32_t(int(std::floor(-z / BlockSpacing)) + 1000) * 2654435761u;
		const auto set = [&](entt::entity e, const glm::vec3& at, const glm::vec3& size)
		{
			if (auto* t = registry.try_get<Engine::Transform>(e))
			{
				t->SetPosition(at);
				t->SetScale(size);
			}
		};

		const float walkX = RoadHalf + WalkWidth * 0.5f;
		set(row.Pieces[0], { 0.0f, -0.6f, z }, { 140.0f, 1.0f, BlockSpacing + 0.02f }); // Everything under the blocks.
		set(row.Pieces[1], { 0.0f, -0.05f, z }, { RoadHalf * 2.0f, 0.1f, BlockSpacing + 0.02f });
		set(row.Pieces[2], { -walkX, 0.07f, z }, { WalkWidth, 0.14f, BlockSpacing + 0.02f });
		set(row.Pieces[3], { walkX, 0.07f, z }, { WalkWidth, 0.14f, BlockSpacing + 0.02f });
		set(row.Pieces[4], { -RoadHalf, 0.08f, z }, { 0.25f, 0.16f, BlockSpacing + 0.02f });
		set(row.Pieces[5], { RoadHalf, 0.08f, z }, { 0.25f, 0.16f, BlockSpacing + 0.02f });
		set(row.Pieces[6], { -0.15f, 0.005f, z - 3.0f }, { 0.14f, 0.02f, 3.5f });
		set(row.Pieces[7], { 0.15f, 0.005f, z + 4.5f }, { 0.14f, 0.02f, 3.5f });

		// Lamps: left at the start of the row, right halfway along it, leaning over the road.
		for (int side = 0; side < 2; ++side)
		{
			const float sx = side == 0 ? -1.0f : 1.0f;
			const float lz = z + (side == 0 ? -4.0f : 3.5f);
			set(row.Pieces[8 + side], { sx * (RoadHalf + 0.6f), 3.2f, lz }, { 0.16f, 6.4f, 0.16f });
			set(row.Pieces[10 + side], { sx * (RoadHalf - 0.3f), 6.35f, lz }, { 1.5f, 0.18f, 0.45f });

			if (auto* t = registry.try_get<Engine::Transform>(row.Lamps[std::size_t(side)]))
			{
				t->SetPosition({ sx * (RoadHalf - 0.6f), 5.6f, lz });
			}
		}

		// A parked car against one kerb, or none.
		const float pick = ReelUnit(seed + 11);
		const bool car = pick < 0.6f;
		const float cx = (pick < 0.3f ? -1.0f : 1.0f) * (RoadHalf - 1.3f);
		const float cz = z + (ReelUnit(seed + 12) - 0.5f) * 8.0f;
		set(cars[index * 2], { cx, 0.75f, cz }, car ? glm::vec3(1.9f, 1.1f, 4.4f) : glm::vec3(0.0f));
		set(cars[index * 2 + 1], { cx, 0.85f, cz + 2.21f }, car ? glm::vec3(1.7f, 0.18f, 0.05f) : glm::vec3(0.0f));
	}

	void ManCatLoading::UpdateReel(float dt)
	{
		if (!reel)
		{
			return;
		}

		reelTime += dt;
		const float t = reelTime;

		// The flight: down the street canyon below the rooftops, weaving lane to lane, swooping
		// low over the cars now and then.
		const float weave = std::sin(t * 0.55f);
		const float swoop = std::max(0.0f, std::sin(t * 0.8f - 1.2f));
		player.Position = glm::vec3(4.0f * weave, FlightHeight - 6.0f * swoop * swoop + 0.6f * std::sin(t * 1.7f), -FlightSpeed * t);
		player.Velocity = glm::vec3(4.0f * 0.55f * std::cos(t * 0.55f), -3.0f * swoop, -FlightSpeed);
		player.Yaw = -0.3f * std::cos(t * 0.55f);
		player.Dive = 0.2f + 0.6f * swoop;
		player.Bank = -0.5f * std::cos(t * 0.55f);
		player.Pitch = -0.3f - 0.45f * swoop;
		player.Roll = player.Bank * 0.8f;
		player.PitchRate = player.RollRate = 0.0f;
		AnimateActor(player, dt, GlidePose(player.Dive, player.Bank), 1.0f, 7, 0.2f);
		UpdateCape(dt, t < 0.05f);

		// The street never ends: a row behind him jumps ahead.
		for (std::size_t i = 0; i < blocks.size(); ++i)
		{
			if (blocks[i].Z > player.Position.z + 30.0f)
			{
				PlaceBlock(i, blocks[i].Z - float(BlockRows) * BlockSpacing);
			}
		}

		for (std::size_t i = 0; i < rows.size(); ++i)
		{
			if (rows[i].Z > player.Position.z + 30.0f)
			{
				PlaceRow(i, rows[i].Z - float(BlockRows) * BlockSpacing);
			}
		}

		// The camera: a new angle every few seconds, a hard cut between them.
		const int shotNow = int(t / 3.4f) % 4;
		auto* cameras = GetCameraSystem();

		if (!cameras)
		{
			return;
		}

		const glm::vec3 hero = player.Position + glm::vec3(0.0f, 0.9f, 0.0f);
		const float drift = std::fmod(t, 3.4f);
		glm::vec3 eye;
		glm::vec3 target;
		float fov = 55.0f;

		switch (shotNow)
		{
		case 0: // The chase: behind and above, the street opening ahead.
			eye = hero + glm::vec3(2.4f - drift * 0.3f, 1.5f, 5.8f);
			target = hero + glm::vec3(-0.4f, -0.6f, -5.0f);
			break;
		case 1: // Alongside: the cape flat out, the rooftops streaming past.
			eye = hero + glm::vec3(-5.6f, 0.3f + drift * 0.15f, 1.6f - drift * 0.4f);
			target = hero + glm::vec3(0.0f, -0.2f, -0.8f);
			fov = 50.0f;
			break;
		case 2: // Head on, low: he comes over the camera.
			eye = hero + glm::vec3(1.6f, -0.9f, -7.0f + drift * 0.9f);
			target = hero + glm::vec3(0.0f, 0.2f, 0.0f);
			fov = 48.0f;
			break;
		default: // High and wide: the whole street and the neon below him.
			eye = hero + glm::vec3(7.5f, 5.5f, 9.0f - drift * 0.5f);
			target = hero + glm::vec3(-1.0f, -3.0f, -6.0f);
			fov = 58.0f;
			break;
		}

		// A little buffeting from the storm.
		eye += glm::vec3(std::sin(t * 7.3f), std::sin(t * 9.1f + 1.0f), 0.0f) * 0.035f;
		auto& camera = cameras->GetCamera();
		camera.LookAt(eye, target);
		camera.SetFieldOfView(fov);

		if (shotNow != shotIndex)
		{
			shotIndex = shotNow;
			cameras->RequestCameraCut();
		}

		night.Update(*this, dt, eye);

		if (auto* render = GetRenderServices(); render && render->Settings)
		{
			// Up from black as the reel starts.
			render->Settings->Effects.Fade = std::max(0.0f, 1.0f - t / 0.6f);
		}
	}

	// --- Commands ----------------------------------------------------------------------------------------

	void RegisterCommands(Swim::Commands::CommandRegistry& commands)
	{
		commands.Register({ "mancat", "Opens Man Cat", "ManCat", "[menu|play|autopilot] [arena 0-4]" },
			[&commands](const std::vector<std::string>& arguments)
			{
				Session& session = GetSession();
				const std::string mode = arguments.empty() ? "menu" : arguments[0];
				session.Autopilot = mode == "autopilot";
				session.StartArena = arguments.size() > 1 ? std::atoi(arguments[1].c_str()) : (session.Autopilot ? 0 : -1);
				session.NextScene = mode == "menu" ? "ManCatMenu" : "ManCat";
				std::cout << "[ManCat] " << mode << '\n';
				commands.ParseAndDispatch("load ManCatLoading");
			});

		commands.Register({ "mancat_shots", "Saves Man Cat frames as it plays (development)", "ManCat", "<folder> <every seconds> <count>" },
			[](const std::vector<std::string>& arguments)
			{
				Session& session = GetSession();
				session.ShotFolder = arguments.empty() ? std::string(".") : arguments[0];
				session.ShotEvery = arguments.size() > 1 ? float(std::atof(arguments[1].c_str())) : 2.0f;
				session.ShotCount = arguments.size() > 2 ? std::atoi(arguments[2].c_str()) : 10;
			});
	}

} // namespace Game::ManCat
