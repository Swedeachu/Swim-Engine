#include "Engine/Runtime/PauseMenu.h"

#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Components/UiCanvas.h"
#include "Engine/Input/InputSystem.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Audio/AudioSystem.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/UI/UiWidgets.h"

#include <utility>

namespace Engine
{

	bool EscapeKey::Pressed(const Scene& scene)
	{
		const auto* render = scene.GetRenderServices();
		const auto* ui = render ? render->Ui : nullptr;
		const bool taken = ui && (ui->GetInputFrame().KeyboardCaptured || ui->GetInputFrame().KeysConsumed > 0);
		const bool free = !taken && !std::exchange(keyboardTaken, taken);
		const auto* input = scene.GetInputSystem();
		return free && input && input->IsKeyTriggered(Swim::Platform::KeyCode::Escape);
	}

	void PauseMenu::Build(Scene& scene, Desc value)
	{
		Reset();
		desc = std::move(value);
		auto* render = scene.GetRenderServices();

		if (!render || !render->Ui)
		{
			return;
		}

		using namespace Swim::UI;
		auto& ui = *render->Ui;
		document = ui.CreateDocument();
		UiStyle page;
		page.Width = page.Height = UiLength::Percent(1.0f);
		page.Justify = UiJustify::Center;
		page.AlignItems = UiAlign::Center;
		page.Background = UiSrgbHex(0x04060b, 0.72f);
		page.HitTest = true; // Nothing behind it is clickable.
		const auto root = CreateStyledNode(*document, document->GetRoot(), page);

		UiStyle panel;
		panel.MinSize = { 340, 0 };
		panel.Padding = { 32, 28, 32, 28 };
		panel.Gap = 14.0f;
		panel.AlignItems = UiAlign::Stretch;
		panel.Background = UiSrgbHex(0x0d131d, 0.96f);
		panel.BorderWidth = 1.0f;
		panel.BorderColor = UiSrgbHex(0x2c3a50);
		panel.CornerRadius = 14.0f;
		const auto box = CreateStyledNode(*document, root, panel);
		UiStyle muted;
		muted.TextColor = UiSrgbHex(0x9fb2cc);
		CreateLabel(*document, box, ui.GetBoldFonts(), "Paused", 34.0f);
		CreateLabel(*document, box, ui.GetFonts(), desc.Title, 17.0f, muted);

		for (const std::string& line : desc.Lines)
		{
			if (!line.empty())
			{
				CreateLabel(*document, box, ui.GetFonts(), line, 14.0f, muted);
			}
		}

		const auto add = [&](const char* label, Action action)
		{
			const auto button = CreateButton(*document, box, std::string(label));
			document->OnClick(button,
				[this, action]
				{
					pending = action;
				});
		};
		add("Resume", Action::Resume);
		add("Start over", Action::Restart);

		if (!desc.MenuScene.empty())
		{
			add(desc.MenuTitle.c_str(), Action::Leave);
		}

		if (auto* audio = scene.GetAudio())
		{
			CreateLabel(*document, box, ui.GetFonts(), "Volume", 15.0f, muted);
			UiSliderDesc volume;
			volume.Value = audio->GetBusVolume(AudioBus::Master);
			document->OnValue(CreateSlider(*document, box, volume),
				[audio, variable = desc.Volume](float value)
				{
					audio->SetBusVolume(AudioBus::Master, value);

					if (variable)
					{
						variable->SetFloat(value);
					}
				});
		}

		// The entity holds a canvas only while the menu is up, so a closed menu is not one of the
		// scene's canvases (switches that show or hide every canvas leave it alone).
		canvas = scene.CreateEntity("Pause menu");
	}

	void PauseMenu::Reset()
	{
		document.reset();
		canvas = entt::null;
		pending = Action::None;
		open = pausedHere = seenPaused = false;
	}

	void PauseMenu::SetOpen(Scene& scene, bool value)
	{
		open = value;
		pending = Action::None;
		seenPaused = false;

		if (auto& registry = scene.GetRegistry(); registry.valid(canvas))
		{
			if (value && document)
			{
				UiCanvas component;
				component.Document = document;
				component.BlocksPointer = true;
				component.Order = 1000;
				registry.emplace_or_replace<UiCanvas>(canvas, std::move(component));
			}
			else
			{
				registry.remove<UiCanvas>(canvas);
			}
		}

		if (document)
		{
			// Left focused, a hidden button would use up the next Escape.
			document->Focus({});
		}

		if (value)
		{
			pausedHere = scene.GetExecutionState() == EngineState::Playing;

			if (pausedHere)
			{
				scene.DispatchCommand("pause");
			}
		}
	}

	bool PauseMenu::Update(Scene& scene)
	{
		const bool pressed = escape.Pressed(scene);

		if (!open)
		{
			if (pressed)
			{
				SetOpen(scene, true);
			}

			return open;
		}

		const auto state = scene.GetExecutionState();
		seenPaused = seenPaused || state == EngineState::Paused;

		if (pausedHere && seenPaused && state == EngineState::Playing)
		{
			SetOpen(scene, false); // Resumed some other way (the console, a hotkey).
			return true;
		}

		Action action = std::exchange(pending, Action::None);
		const auto* input = scene.GetInputSystem();

		// Also with one of its own controls focused, which takes the press for itself.
		if (action == Action::None && (pressed || (document && document->GetFocus() && input &&
													 input->IsKeyTriggered(Swim::Platform::KeyCode::Escape))))
		{
			action = Action::Resume;
		}

		if (action == Action::None)
		{
			return true;
		}

		const bool resume = pausedHere;
		SetOpen(scene, false);

		switch (action)
		{
		case Action::Restart:
			scene.DispatchCommand("play");
			scene.DispatchCommand("load " + scene.GetName() + " " + desc.Title);
			break;
		case Action::Leave:
			// Whatever this scene was doing, the next one starts running.
			scene.DispatchCommand("play");
			scene.DispatchCommand("load " + desc.MenuScene + " " + desc.MenuTitle);
			break;
		default:
			if (resume)
			{
				scene.DispatchCommand("resume");
			}

			break;
		}

		return true;
	}

} // namespace Engine
