#include "Editor/App/Editor.h"
#include "Engine/Input/InputNames.h"
#include "Engine/Platform/Window.h"
#include "Engine/SwimEngine.h"

#include <algorithm>

// The picture larger than its panel: how that is entered and left, by keys that work whoever has
// the keyboard, the sign that names them, and what happens when the window loses the focus.
namespace SwimEditor
{

	using Swim::Input::InputBinding;
	using Swim::Input::InputBindingType;
	using Swim::Platform::KeyCode;

	namespace
	{

		constexpr const char* FullScreenAction = "toggle_fullscreen"; // The engine's own, F11 unless somebody chose another key.
		constexpr const char* MaximizeAction = "editor_maximize";
		constexpr const char* BackKeys = "Shift+Esc";

		const char* ActionOf(ViewMode mode) { return mode == ViewMode::FullScreen ? FullScreenAction : MaximizeAction; }

	} // namespace

	void Editor::RegisterViewKeys()
	{
		Swim::Input::ActionDesc maximize;
		maximize.Name = MaximizeAction;
		maximize.Description = "The editor's picture over the whole window";
		maximize.Category = "Controls/Window";
		maximize.DefaultBindings.push_back({});
		Swim::Input::ParseBinding("Shift+F11", maximize.DefaultBindings.back());
		engine.GetActions()->RegisterAction(std::move(maximize));

		// The engine's command, which would change the window alone and remember it.
		engine.GetCommandRegistry()->Register("fullscreen_toggle",
			[this](const std::vector<std::string>&)
			{
				Defer([this] { ToggleViewMode(ViewMode::FullScreen); });
			});
	}

	std::vector<InputBinding> Editor::GetViewKeys(ViewMode mode) const
	{
		const auto& actions = *engine.GetActions();
		const auto action = actions.FindAction(ActionOf(mode));
		return action == Swim::Input::InvalidAction ? std::vector<InputBinding>() : actions.GetBindings(action);
	}

	std::string Editor::GetViewKeyName(ViewMode mode) const
	{
		const auto keys = GetViewKeys(mode);
		return keys.empty() ? std::string() : Swim::Input::FormatBinding(keys.front());
	}

	bool Editor::IsViewKeyPressed(ViewMode mode) const
	{
		const auto& input = *engine.GetInputSystem();
		using namespace Swim::Input;
		const auto held = static_cast<std::uint8_t>((input.IsControlDown() ? InputModifier::Ctrl : 0) | (input.IsShiftDown() ? InputModifier::Shift : 0) |
			(input.IsAltDown() ? InputModifier::Alt : 0));
		const auto keys = GetViewKeys(mode);
		return std::any_of(keys.begin(), keys.end(),
			[&](const InputBinding& key)
			{
				return key.Type == InputBindingType::ScanCode && input.IsScanCodeTriggered(key.PhysicalKey) && key.Modifiers == held;
			});
	}

	bool Editor::UseViewKeys()
	{
		const auto& input = *engine.GetInputSystem();
		const bool gaveBack = std::exchange(inputGivenBack, false);
		const bool full = IsViewKeyPressed(ViewMode::FullScreen);
		const bool maximize = IsViewKeyPressed(ViewMode::Maximized);

		// The way out never depends on what else is held, such as Shift for running.
		if (modes.IsFull())
		{
			const auto keys = GetViewKeys(ViewMode::FullScreen);
			const bool pressed = maximize || std::any_of(keys.begin(), keys.end(), [&](const InputBinding& key) { return input.IsScanCodeTriggered(key.PhysicalKey); });
			const bool back = input.IsKeyTriggered(KeyCode::Escape) && (input.IsShiftDown() || !playing) && !gui.WantsText();

			if (pressed || back)
			{
				Defer([this] { LeaveViewMode(); });
				return true;
			}

			return false;
		}

		if (full || maximize)
		{
			Defer([this, full] { ToggleViewMode(full ? ViewMode::FullScreen : ViewMode::Maximized); });
			return true;
		}

		// The first one gave the keyboard and mouse back; the tabs are there to be used.
		if (modes.Get() == ViewMode::Maximized && !gaveBack && input.IsKeyTriggered(KeyCode::Escape) && input.IsShiftDown() && !gui.WantsText())
		{
			Defer([this] { LeaveViewMode(); });
			return true;
		}

		return false;
	}

	void Editor::SetViewMode(ViewMode mode)
	{
		ChangeViewMode([mode](ViewModes& modes) { modes.Set(mode); });
	}

	void Editor::ToggleViewMode(ViewMode mode)
	{
		ChangeViewMode([mode](ViewModes& modes) { modes.Toggle(mode); });
	}

	void Editor::LeaveViewMode()
	{
		ChangeViewMode([](ViewModes& modes) { modes.Leave(); });
	}

	void Editor::ChangeViewMode(const std::function<void(ViewModes&)>& change)
	{
		if (!project)
		{
			return;
		}

		const ViewMode was = modes.Get();
		change(modes);

		if (modes.Get() == was)
		{
			return;
		}

		gui.ClosePopups();

		if (modes.Get() == ViewMode::Normal)
		{
			notice.Hide();
		}
		else
		{
			settings.Layout.Show("Scene");
			notice.Hide();
			notice.Show(seconds);
		}

		if (auto* window = engine.GetWindow(); window && modes.IsFull() != (was == ViewMode::FullScreen))
		{
			// Borderless on the screen the window is on, and never above other programs.
			if (modes.IsFull())
			{
				modeBefore = window->GetMode();
			}

			window->SetMode(modes.IsFull() ? Swim::Platform::WindowMode::Borderless : modeBefore);
		}

		// Whoever goes to the large picture of a game wants to play it.
		if (playing && modes.Get() > was)
		{
			SetPlayInput(true);
		}
	}

	void Editor::ShowPanel(const std::string& panel)
	{
		if (modes.Get() != ViewMode::Normal && settings.Layout.FindNode(panel) != settings.Layout.FindNode("Scene"))
		{
			SetViewMode(ViewMode::Normal);
		}

		settings.Layout.Show(panel);
	}

	void Editor::SetPlayView(ViewMode mode)
	{
		settings.PlayView = mode;
		SaveSettings();
	}

	void Editor::DrawNotice(double realDelta)
	{
		if (modes.Get() == ViewMode::Normal)
		{
			return;
		}

		const bool full = modes.IsFull();
		const std::string key = GetViewKeyName(modes.Get());
		std::string text = full ? "Full screen" : "Maximized";
		text += full ? "    " + (key.empty() ? "" : key + " or ") + std::string(BackKeys) + " to leave" : "    " + (key.empty() ? BackKeys : key) + " for the normal size";
		const float width = gui.MeasureText(text, 13.0f) + 58.0f;
		const float strength = notice.GetStrength();
		Rect place{ sceneArea.X + (sceneArea.W - width) * 0.5f, sceneArea.Y + 10.0f - (1.0f - strength) * 8.0f, width, 34.0f };
		const bool pointer = !IsMouseCaptured() && navigation == 0 && !gui.HasPopup();
		const Point mouse = gui.GetMouse();
		const bool top = full && pointer && mouse.Y < 3.0f && mouse.X >= 0.0f && mouse.X < sceneArea.W;
		const bool over = pointer && strength > 0.0f && Rect{ place.X, 0, place.W, place.Bottom() + 4.0f }.Contains(mouse);
		notice.Update(seconds, realDelta, top || (over && strength > 0.5f));

		if (strength <= 0.0f)
		{
			return;
		}

		gui.PushRoot("View Notice");
		gui.BeginFloating(place);
		const Interaction it = gui.Interact("Leave", place);
		gui.Box(place, WithAlpha(it.Hovered ? Style::Raised : Style::Bar, 0.94f * strength), WithAlpha(it.Hovered ? Style::Accent : Style::BorderStrong, strength), 7.0f);
		Rect inner = place.Inset(14, 0);
		gui.DrawIcon(Icon::Close, inner.CutRight(16), WithAlpha(it.Hovered ? Style::TextStrong : Style::TextDim, strength), 14.0f);
		gui.Text(text, inner, WithAlpha(Style::TextStrong, strength), Align::Left, 13.0f);
		gui.EndFloating();
		gui.PopRoot();

		if (it.Clicked)
		{
			Defer([this] { LeaveViewMode(); });
		}
	}

	// Alt+Tab, the Windows key, a click beside the window: the pointer and the keys are free at once,
	// and the game has them again when the window does.
	void Editor::FollowFocus()
	{
		constexpr double Grace = 0.3; // The pointer's place comes a little later than the focus.

		if (!engine.GetInputSystem()->HasFocus())
		{
			if (gameHasInput)
			{
				SetPlayInput(false);
				inputWaits = true;
			}

			focusBack = -1.0;
			return;
		}

		if (!inputWaits)
		{
			return;
		}

		focusBack = focusBack < 0.0 ? seconds : focusBack;

		if (!playing || gameHasInput || dialog != Dialog::None || seconds - focusBack > Grace)
		{
			inputWaits = false;
		}
		else if (modes.IsFull() || sceneHovered)
		{
			// Not when somebody comes back to work on a panel.
			inputWaits = false;
			SetPlayInput(true);
		}
	}

} // namespace SwimEditor
