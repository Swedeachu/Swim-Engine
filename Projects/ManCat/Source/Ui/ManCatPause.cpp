#include "Ui/ManCatPause.h"

#include "City/ManCatLook.h"

#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Input/InputSystem.h"
#include "Engine/Systems/Scene/Scene.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace ManCat
{

	using namespace Swim::UI;
	using Kind = Engine::PauseRow::Kind;

	namespace
	{

		constexpr const char* Kinds[] = { "Button", "Slider", "Choice", "Toggle", "Info" };

		int Wrap(int value, int count) { return ((value % count) + count) % count; }

		const char* NameOf(const Engine::PauseRow& row)
		{
			switch (row.Type)
			{
			case Kind::Slider:
				return row.Format ? "Choice" : "Slider";
			case Kind::Toggle:
				return "Toggle";
			case Kind::Info:
				return "Info";
			default:
				return "Button";
			}
		}

		std::string ValueOf(const Engine::PauseRow& row)
		{
			if (row.Type == Kind::Slider && row.Get)
			{
				const float value = std::clamp(row.Get(), 0.0f, 1.0f);
				return row.Format ? row.Format(value) : std::to_string(std::lround(value * 100.0f)) + "%";
			}

			return row.Text ? row.Text() : row.Type == Kind::Info ? row.Detail : std::string();
		}

		// "CASE FILE" -> "C A S E    F I L E".
		std::string Spaced(const std::string& text)
		{
			std::string spaced;

			for (const char letter : text)
			{
				spaced += letter == ' ' ? std::string("   ") : std::string(1, letter) + ' ';
			}

			return spaced.empty() ? spaced : spaced.substr(0, spaced.size() - 1);
		}

		std::array<bool, 9> ReadPad(const Swim::Input::InputSystem& input)
		{
			using Swim::Platform::GamepadAxis;
			using Swim::Platform::GamepadButton;
			const float x = input.GetAnyGamepadAxis(GamepadAxis::LeftX);
			const float y = input.GetAnyGamepadAxis(GamepadAxis::LeftY);
			const auto down = [&](GamepadButton button) { return input.IsAnyGamepadButtonDown(button); };
			return { down(GamepadButton::DpadUp) || y < -0.5f, down(GamepadButton::DpadDown) || y > 0.5f, down(GamepadButton::DpadLeft) || x < -0.5f,
				down(GamepadButton::DpadRight) || x > 0.5f, down(GamepadButton::South), down(GamepadButton::East), down(GamepadButton::Start),
				down(GamepadButton::LeftShoulder), down(GamepadButton::RightShoulder) };
		}

	} // namespace

	Settings& GetSettings()
	{
		static Settings settings;
		return settings;
	}

	// --- The screen -------------------------------------------------------------------

	void PauseScreen::Build(Engine::Scene& scene, const std::string& prefab, std::vector<Engine::PausePage> list, bool pauses)
	{
		Reset();
		pages = std::move(list);
		pausing = pauses;
		screen = std::make_unique<Engine::UiPage>(scene, prefab);
		screen->SetVisible(false);

		if (!pages.empty())
		{
			Refresh();
		}
	}

	void PauseScreen::Reset()
	{
		screen.reset();
		pages.clear();
		heard.clear();
		page = row = 0;
		overRow = clickedRow = clickedTab = -1;
		clickedStep = held = 0;
		clickedShare = -1.0f;
		open = pausedHere = seenPaused = false;
	}

	Engine::PauseRow* PauseScreen::Picked()
	{
		auto& rows = pages[static_cast<std::size_t>(page)].Rows;
		return rows.empty() ? nullptr : &rows[static_cast<std::size_t>(row)];
	}

	void PauseScreen::Show(Engine::Scene& scene, int pageIndex, int rowIndex)
	{
		if (!screen || pages.empty())
		{
			return;
		}

		if (!open)
		{
			open = true;
			seenPaused = false;
			pausedHere = pausing && scene.GetExecutionState() == Engine::EngineState::Playing;

			if (pausedHere)
			{
				scene.DispatchCommand("pause");
			}

			if (const auto* input = scene.GetInputSystem())
			{
				padWas = ReadPad(*input); // What is held now is not a press here.
			}

			screen->SetVisible(true);
			screen->GetView().Show();
		}

		overRow = clickedRow = clickedTab = -1;
		Select(pageIndex, rowIndex, false);
		Refresh();

		if (OnHighlight)
		{
			OnHighlight(page, row);
		}
	}

	void PauseScreen::Close(Engine::Scene& scene)
	{
		if (!open)
		{
			return;
		}

		open = false;
		screen->SetVisible(false);
		screen->GetDocument()->Focus({});

		if (std::exchange(pausedHere, false))
		{
			scene.DispatchCommand("resume");
		}
	}

	void PauseScreen::Leave(Engine::Scene& scene, const std::string& command)
	{
		pausedHere = false;
		Close(scene);
		scene.DispatchCommand("play");
		scene.DispatchCommand(command);
	}

	void PauseScreen::Select(int pageIndex, int rowIndex, bool sound)
	{
		pageIndex = Wrap(pageIndex, static_cast<int>(pages.size()));
		rowIndex = std::clamp(rowIndex, 0, std::max(static_cast<int>(pages[static_cast<std::size_t>(pageIndex)].Rows.size()) - 1, 0));

		if (pageIndex == page && rowIndex == row)
		{
			return;
		}

		page = pageIndex;
		row = rowIndex;

		if (sound && OnSound)
		{
			OnSound(false);
		}

		if (sound && OnHighlight)
		{
			OnHighlight(page, row);
		}
	}

	void PauseScreen::SetValue(Engine::PauseRow& data, float value)
	{
		if (data.Get && data.Set && value != data.Get())
		{
			data.Set(value);

			if (OnSound)
			{
				OnSound(false);
			}
		}
	}

	void PauseScreen::Change(int direction)
	{
		Engine::PauseRow* data = Picked();

		if (data && data->Type == Kind::Slider && data->Get)
		{
			SetValue(*data, std::clamp(data->Get() + data->Step * static_cast<float>(direction), 0.0f, 1.0f));
		}
		else if (data && data->Type == Kind::Toggle && data->Get)
		{
			SetValue(*data, data->Get() > 0.5f ? 0.0f : 1.0f);
		}
		else
		{
			Select(page + direction, 0, true);
		}
	}

	void PauseScreen::Activate()
	{
		const Engine::PauseRow* data = Picked();

		if (data && data->Type == Kind::Toggle)
		{
			Change(1);
		}
		else if (data && data->Type == Kind::Button && data->Press)
		{
			if (OnSound)
			{
				OnSound(true);
			}

			const auto press = data->Press; // It may close this screen.
			press();
		}
	}

	void PauseScreen::Listen(Engine::UiView& view, const std::string& kind, std::size_t index)
	{
		UiDocument& document = *screen->GetDocument();
		const int at = static_cast<int>(index);
		const auto fresh = [&](UiNodeId node)
		{
			if (!node || std::find(heard.begin(), heard.end(), node) != heard.end())
			{
				return false;
			}

			heard.push_back(node);
			return true;
		};

		if (const UiNodeId whole = view.Find(""); fresh(whole))
		{
			document.On(whole, UiEventKind::Enter, [this, at](const UiEvent&) { overRow = at; });
			document.OnClick(whole, [this, at] { clickedRow = at; });
		}

		for (const auto& [name, by] : { std::pair{ "/Less", -1 }, std::pair{ "/More", 1 } })
		{
			if (const UiNodeId arrow = view.Find(kind + name); fresh(arrow))
			{
				document.On(arrow, UiEventKind::Enter, [this, at](const UiEvent&) { overRow = at; });
				document.On(arrow, UiEventKind::Click,
					[this, at, by](const UiEvent&)
					{
						clickedRow = at;
						clickedStep = by;
					});
			}
		}

		if (const UiNodeId track = view.Find(kind + "/Track"); fresh(track))
		{
			document.On(track, UiEventKind::Enter, [this, at](const UiEvent&) { overRow = at; });
			document.On(track, UiEventKind::Click,
				[this, at, track](const UiEvent& event)
				{
					clickedRow = at;

					if (const UiRect bounds = screen->GetDocument()->GetBounds(track); bounds.Width > 0.0f)
					{
						clickedShare = std::clamp((event.Position.X - bounds.X) / bounds.Width, 0.0f, 1.0f);
					}
				});
		}
	}

	void PauseScreen::Refresh()
	{
		Engine::UiView& view = screen->GetView();
		std::erase_if(heard, [this](UiNodeId node) { return !screen->GetDocument()->Contains(node); });

		if (view.GetParts().Items.empty())
		{
			return; // The prefab could not be read.
		}

		view.Repeat("Tab", pages.size());

		for (std::size_t i = 0; i < pages.size(); ++i)
		{
			Engine::UiView& tab = view.GetRow("Tab", i);
			const bool chosen = static_cast<int>(i) == page;
			tab.SetText("Quiet/Name", Spaced(pages[i].Name));
			tab.SetText("Chosen/Name", Spaced(pages[i].Name));
			tab.SetVisible("Quiet", !chosen);
			tab.SetVisible("Chosen", chosen);

			if (const UiNodeId node = tab.Find(""); node && std::find(heard.begin(), heard.end(), node) == heard.end())
			{
				heard.push_back(node);
				screen->GetDocument()->OnClick(node, [this, i] { clickedTab = static_cast<int>(i); });
			}
		}

		const Engine::PausePage& shown = pages[static_cast<std::size_t>(page)];
		view.Repeat("Row", shown.Rows.size());

		for (std::size_t i = 0; i < shown.Rows.size(); ++i)
		{
			const Engine::PauseRow& data = shown.Rows[i];
			Engine::UiView& one = view.GetRow("Row", i);
			const bool chosen = static_cast<int>(i) == row;
			const std::string kind = std::string(NameOf(data)) + (chosen ? " chosen" : "");

			for (const char* name : Kinds)
			{
				one.SetVisible(name, name == kind);
				one.SetVisible(std::string(name) + " chosen", std::string(name) + " chosen" == kind);
			}

			one.SetText(kind + "/Label", data.Label);
			one.SetText(kind + "/Value", ValueOf(data));

			if (data.Get)
			{
				const float value = std::clamp(data.Get(), 0.0f, 1.0f);
				one.SetValue(kind + "/Track", value);
				one.SetVisible(kind + "/On", value > 0.5f);
				one.SetVisible(kind + "/Off", value <= 0.5f);
			}

			Listen(one, kind, i);
		}

		const Engine::PauseRow* data = Picked();
		const bool about = data && data->Type != Kind::Info;
		const bool slider = data && data->Type == Kind::Slider;
		view.SetText("About/Title", about ? data->Label : shown.Name);
		view.SetText("About/Text", about && !data->Detail.empty() ? data->Detail : " ");
		view.SetText("Keys", gamepad ? (slider ? "D-PAD  SELECT      LEFT / RIGHT  ADJUST      LB / RB  SECTION      B  BACK"
											   : "D-PAD  SELECT      LB / RB  SECTION      A  CONFIRM      B  BACK")
									 : (slider ? "W S  SELECT      A D  ADJUST      Q E  SECTION      ESC  BACK"
											   : "W S  SELECT      Q E  SECTION      ENTER  CONFIRM      ESC  BACK"));
	}

	bool PauseScreen::Update(Engine::Scene& scene, float dt, bool escapeOpens)
	{
		using Swim::Platform::KeyCode;
		const bool escaped = escape.Pressed(scene);
		const auto* input = scene.GetInputSystem();

		if (!screen || pages.empty() || !input)
		{
			return false;
		}

		if (!open)
		{
			if (escaped && escapeOpens)
			{
				Show(scene);
			}

			return open;
		}

		if (pausedHere)
		{
			const auto state = scene.GetExecutionState();
			seenPaused = seenPaused || state == Engine::EngineState::Paused;

			if (seenPaused && state == Engine::EngineState::Playing)
			{
				pausedHere = false;
				Close(scene); // Resumed some other way (the console, a hotkey).
				return true;
			}
		}

		const std::array<bool, 9> pad = ReadPad(*input);
		const std::array<bool, 9> before = std::exchange(padWas, pad);
		const auto tapped = [&](std::size_t button) { return pad[button] && !before[button]; };
		const auto key = [&](KeyCode code) { return input->IsKeyTriggered(code); };
		const auto down = [&](KeyCode a, KeyCode b, std::size_t button) { return input->IsKeyDown(a) || input->IsKeyDown(b) || pad[button]; };

		if (pad != before)
		{
			gamepad = true;
		}

		for (const KeyCode code : { KeyCode::W, KeyCode::S, KeyCode::A, KeyCode::D, KeyCode::Up, KeyCode::Down, KeyCode::Left, KeyCode::Right, KeyCode::Q, KeyCode::E, KeyCode::Enter })
		{
			gamepad = gamepad && !key(code);
		}

		// Held directions repeat after a moment.
		const int vertical = (down(KeyCode::Down, KeyCode::S, 1) ? 1 : 0) - (down(KeyCode::Up, KeyCode::W, 0) ? 1 : 0);
		const int sideways = (down(KeyCode::Right, KeyCode::D, 3) ? 1 : 0) - (down(KeyCode::Left, KeyCode::A, 2) ? 1 : 0);
		const int direction = vertical != 0 ? vertical * 2 : sideways;
		int step = 0;
		repeat -= dt;

		if (direction != held || (direction != 0 && repeat <= 0.0f))
		{
			repeat = direction != held ? 0.38f : 0.075f;
			step = held = direction;
		}

		const int over = std::exchange(overRow, -1);
		const int clicked = std::exchange(clickedRow, -1);
		const int tab = std::exchange(clickedTab, -1);
		const int arrow = std::exchange(clickedStep, 0);
		const float share = std::exchange(clickedShare, -1.0f);

		if (over >= 0)
		{
			Select(page, over, true);
		}

		if (escaped || key(KeyCode::Backspace) || tapped(5) || tapped(6))
		{
			Close(scene);
			return true;
		}

		const int section = (key(KeyCode::E) || tapped(8) ? 1 : 0) - (key(KeyCode::Q) || tapped(7) ? 1 : 0);

		if (tab >= 0)
		{
			Select(tab, 0, true);
		}
		else if (clicked >= 0)
		{
			Select(page, clicked, true);

			if (arrow != 0)
			{
				Change(arrow);
			}
			else if (share >= 0.0f)
			{
				SetValue(*Picked(), share);
			}
			else
			{
				Activate();
			}
		}
		else if (section != 0)
		{
			Select(page + section, 0, true);
		}
		else if (step == 2 || step == -2)
		{
			Select(page, Wrap(row + step / 2, std::max(static_cast<int>(pages[static_cast<std::size_t>(page)].Rows.size()), 1)), true);
		}
		else if (step != 0)
		{
			Change(step);
		}
		else if (key(KeyCode::Enter) || key(KeyCode::Space) || tapped(4))
		{
			Activate();
		}

		if (open)
		{
			Refresh();
			screen->Update(dt);
		}

		return true;
	}

	// --- The pages --------------------------------------------------------------------

	std::vector<Engine::PausePage> MakeSettingsPages(Engine::Scene& scene)
	{
		std::vector<Engine::PausePage> pages;

		Engine::PausePage controls;
		controls.Name = "CONTROLS";
		const auto info = [&](const char* action, const char* keys)
		{
			Engine::PauseRow row;
			row.Type = Engine::PauseRow::Kind::Info;
			row.Label = action;
			row.Detail = keys;
			controls.Rows.push_back(std::move(row));
		};
		info("Move  /  run  /  jump", "WASD   hold Space   tap Space");
		info("Glide", "Space in the air   W dive   S pull up");
		info("Grapple  /  boost", "F   hold F or tap Space to launch");
		info("Strike  /  critical", "Left mouse   in rhythm for a critical");
		info("Counter  /  riposte", "Right mouse or V   then left mouse");
		info("Cape stun  /  ultra", "Middle mouse, X, or Shift   three quickly");
		info("Hurdle  /  stun slam", "Double-tap Space at a thug / a stunned one");
		info("Beatdown", "Mash strike on a stunned thug");
		info("Evade", "Double-tap Space in a fight");
		info("Gadgets", "1-5 aim, left mouse fire   double-tap: quickfire");
		info("Explosive gel", "3 to stick it   look at it, double-tap 3");
		info("Specials  /  Cat Vision", "E Q R T   C");
		info("Gamepad", "A jump   X strike   Y counter   B stun   RB grapple");
		pages.push_back(std::move(controls));

		pages.push_back(Engine::MakeGraphicsPage(ManCat::GraphicsSettings()));
		pages.push_back(Engine::MakeAudioPage(scene));

		Engine::PausePage gameplay;
		gameplay.Name = "GAMEPLAY";
		Settings* settings = &GetSettings();
		const auto slider = [&](const char* label, const char* detail, float Settings::*field, auto format)
		{
			Engine::PauseRow row;
			row.Type = Engine::PauseRow::Kind::Slider;
			row.Label = label;
			row.Detail = detail;
			row.Get = [settings, field] { return settings->*field; };
			row.Set = [settings, field](float value) { settings->*field = value; };
			row.Format = format;
			gameplay.Rows.push_back(std::move(row));
		};
		const auto toggle = [&](const char* label, const char* detail, bool Settings::*field)
		{
			Engine::PauseRow row;
			row.Type = Engine::PauseRow::Kind::Toggle;
			row.Label = label;
			row.Detail = detail;
			row.Get = [settings, field] { return settings->*field ? 1.0f : 0.0f; };
			row.Set = [settings, field](float value) { settings->*field = value > 0.5f; };
			gameplay.Rows.push_back(std::move(row));
		};
		slider("Look sensitivity", "How fast the mouse and the right stick turn the camera.", &Settings::Look,
			[](float value)
			{
				char text[16];
				std::snprintf(text, sizeof(text), "%.2fx", 0.3f + value * 1.4f);
				return std::string(text);
			});
		toggle("Invert look", "Mouse and stick up look down.", &Settings::InvertY);
		const auto percent = [](float value)
		{
			char text[16];
			std::snprintf(text, sizeof(text), "%d%%", static_cast<int>(std::lround(value * 100.0f)));
			return std::string(text);
		};
		slider("Camera shake", "How hard the camera shakes on hits, landings and explosions.", &Settings::Shake, percent);

		if (auto* commands = scene.GetServices().Commands; auto* rumble = commands ? commands->FindVariable("input_rumble") : nullptr)
		{
			Engine::PauseRow row;
			row.Type = Engine::PauseRow::Kind::Slider;
			row.Label = "Controller vibration";
			row.Detail = "How hard a controller shakes on hits, hard landings and the grapnel's pull.";
			row.Get = [rumble] { return rumble->GetFloat(); };
			row.Set = [rumble](float value) { rumble->SetFloat(value); };
			row.Format = percent;
			gameplay.Rows.push_back(std::move(row));
		}

		slider("Screen effects", "Impact zooms, flashes and lens kicks. Turn down for a calmer screen.", &Settings::Effects, percent);
		toggle("Slow motion", "Last blows, counters and gel blasts slow time for a moment.", &Settings::SlowMotion);
		pages.push_back(std::move(gameplay));
		return pages;
	}

} // namespace ManCat
