#include "Racing/RacePause.h"

#include "Engine/Systems/Scene/Scene.h"
#include "Racing/RaceCommands.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace TakedownRush
{

	using namespace Swim::UI;
	using Kind = Engine::PauseRow::Kind;

	namespace
	{

		constexpr float Lean = 7.0f; // Each row begins a little further to the right.

		int Wrap(int value, int count) { return ((value % count) + count) % count; }

		const char* NameOf(const Engine::PauseRow& row)
		{
			switch (row.Type)
			{
			case Kind::Slider:
				return row.Format ? "Choice" : "Slider";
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

	} // namespace

	void RacePause::Build(Engine::Scene& scene, const std::string& event, std::vector<Engine::PausePage> value)
	{
		Reset();
		pages = std::move(value);
		screen = std::make_unique<Engine::UiPage>(scene, "Assets/Ui/Pause.swimprefab");
		screen->SetVisible(false);
		screen->GetView().SetText("Event", event);
		Select(0, 0, false);
		Refresh(false);
	}

	void RacePause::Reset()
	{
		screen.reset();
		pages.clear();
		list = {};
		tabs.clear();
		tracks.clear();
		page = row = 0;
		clickedTab = -1;
		clickedStep = 0;
		clickedShare = -1.0f;
		open = pausedHere = seenPaused = left = false;
	}

	void RacePause::Show(Engine::Scene& scene, int pageIndex, int rowIndex)
	{
		if (!screen || pages.empty())
		{
			return;
		}

		if (!open)
		{
			open = true;
			seenPaused = false;
			pausedHere = scene.GetExecutionState() == Engine::EngineState::Playing;

			if (pausedHere)
			{
				scene.DispatchCommand("pause");
			}
		}

		Select(pageIndex, rowIndex, false);
		Refresh(false);
		screen->SetVisible(true);
	}

	void RacePause::Hide(Engine::Scene&)
	{
		open = false;
		screen->SetVisible(false);
		screen->GetDocument()->Focus({});
	}

	void RacePause::Close(Engine::Scene& scene)
	{
		if (!open)
		{
			return;
		}

		Hide(scene);

		if (pausedHere)
		{
			scene.DispatchCommand("resume");
		}
	}

	void RacePause::Leave(Engine::Scene& scene, const std::string& command)
	{
		if (left)
		{
			return;
		}

		// It stays up until the picture has gone.
		left = true;
		const auto go = [this, &scene, command]
		{
			if (screen)
			{
				Hide(scene);
			}

			scene.DispatchCommand("play");
			scene.DispatchCommand(command);
		};

		if (OnLeave)
		{
			OnLeave(go);
		}
		else
		{
			go();
		}
	}

	void RacePause::Select(int pageIndex, int rowIndex, bool sound)
	{
		if (pages.empty())
		{
			return;
		}

		pageIndex = Wrap(pageIndex, static_cast<int>(pages.size()));
		rowIndex = std::clamp(rowIndex, 0, std::max(static_cast<int>(pages[static_cast<std::size_t>(pageIndex)].Rows.size()) - 1, 0));

		if ((pageIndex != page || rowIndex != row) && sound && OnSound)
		{
			OnSound(false);
		}

		page = pageIndex;
		row = rowIndex;
	}

	void RacePause::SetValue(Engine::PauseRow& data, float value)
	{
		if (data.Type == Kind::Slider && data.Get && data.Set && value != data.Get())
		{
			data.Set(value);

			if (OnSound)
			{
				OnSound(false);
			}
		}
	}

	void RacePause::Change(int direction)
	{
		Engine::PauseRow& data = pages[static_cast<std::size_t>(page)].Rows[static_cast<std::size_t>(row)];

		if (data.Type == Kind::Slider && data.Get)
		{
			SetValue(data, std::clamp(data.Get() + data.Step * static_cast<float>(direction), 0.0f, 1.0f));
		}
		else
		{
			Select(page + direction, 0, true);
		}
	}

	void RacePause::Activate()
	{
		const Engine::PauseRow& data = pages[static_cast<std::size_t>(page)].Rows[static_cast<std::size_t>(row)];

		if (data.Type != Kind::Button || !data.Press)
		{
			return;
		}

		if (OnSound)
		{
			OnSound(true);
		}

		const auto press = data.Press; // It may close this screen.
		press();
	}

	void RacePause::ListenToSlider(Engine::UiView& view, const std::string& kind, std::size_t index)
	{
		const UiNodeId track = view.Find(kind + "/Track");

		if (std::find(tracks.begin(), tracks.end(), track) != tracks.end())
		{
			return;
		}

		std::erase_if(tracks, [this](UiNodeId node) { return !screen->GetDocument()->Contains(node); });
		tracks.push_back(track);
		UiDocument& document = *screen->GetDocument();
		const auto step = [&](const char* name, int by)
		{
			if (const UiNodeId node = view.Find(kind + "/" + name))
			{
				document.On(node, UiEventKind::Enter, [this, index](const UiEvent&) { list.Hover(index); });
				document.On(node, UiEventKind::Click,
					[this, by, index](const UiEvent&)
					{
						list.Click(index);
						clickedStep = by;
					});
			}
		};
		step("Less", -1);
		step("More", 1);

		if (track)
		{
			document.On(track, UiEventKind::Enter, [this, index](const UiEvent&) { list.Hover(index); });
			document.On(track, UiEventKind::Click,
				[this, track, index](const UiEvent& event)
				{
					list.Click(index);

					if (const UiRect at = screen->GetDocument()->GetBounds(track); at.Width > 0.0f)
					{
						clickedShare = std::clamp((event.Position.X - at.X) / at.Width, 0.0f, 1.0f);
					}
				});
		}
	}

	void RacePause::Refresh(bool gamepad)
	{
		Engine::UiView& view = screen->GetView();
		tabs.resize(pages.size());
		FillRows(view, "Tab", pages.size(),
			[this](Engine::UiView& tab, std::size_t i)
			{
				const bool chosen = static_cast<int>(i) == page;
				tab.SetText("Quiet/Name", pages[i].Name);
				tab.SetText("Chosen/Name", pages[i].Name);
				tab.SetVisible("Quiet", !chosen);
				tab.SetVisible("Chosen", chosen);

				if (const UiNodeId node = tab.Find(""); node != tabs[i])
				{
					tabs[i] = node;
					screen->GetDocument()->OnClick(node, [this, i] { clickedTab = static_cast<int>(i); });
				}
			});

		const Engine::PausePage& shown = pages[static_cast<std::size_t>(page)];
		list.Fill(*screen, shown.Rows.size(),
			[&](Engine::UiView& one, std::size_t i)
			{
				const Engine::PauseRow& data = shown.Rows[i];
				const std::string kind = list.Pick(one, { "Button", "Slider", "Choice", "Info" }, NameOf(data), static_cast<int>(i) == row);
				one.SetWidth("", one.GetParts().Items.front().Element.Width - Lean * static_cast<float>(i));
				one.SetText(kind + "/Label", data.Label);
				one.SetText(kind + "/Value", ValueOf(data));

				if (data.Type == Kind::Slider && data.Get)
				{
					one.SetValue(kind + "/Track", std::clamp(data.Get(), 0.0f, 1.0f));
					ListenToSlider(one, kind, i);
				}
			});

		const Engine::PauseRow* data = shown.Rows.empty() ? nullptr : &shown.Rows[static_cast<std::size_t>(row)];
		const bool about = data && data->Type != Kind::Info;
		const bool slider = data && data->Type == Kind::Slider;
		view.SetVisible("About", about);
		view.SetText("About/Title", about ? data->Label : shown.Name);
		view.SetText("About/Text", about && !data->Detail.empty() ? data->Detail : " ");
		view.SetText("Keys", gamepad ? (slider ? "D-PAD  SELECT      LEFT / RIGHT  ADJUST      LB / RB  SECTION      B  RESUME"
											   : "D-PAD  SELECT      LB / RB  SECTION      A  CONFIRM      B  RESUME")
									 : (slider ? "W S  SELECT      A D  ADJUST      Q E  SECTION      ESC  RESUME"
											   : "W S  SELECT      Q E  SECTION      ENTER  CONFIRM      ESC  RESUME"));
	}

	bool RacePause::Update(Engine::Scene& scene, const RaceInput& input, float dt)
	{
		const bool escaped = escape.Pressed(scene);

		if (!screen || pages.empty())
		{
			return false;
		}

		if (left)
		{
			screen->Update(dt);
			return true;
		}

		if (const auto asked = TakePausePage())
		{
			Show(scene, asked->first, asked->second);
			return true;
		}

		if (!open)
		{
			if (escaped || input.Pressed(Pad::Pause))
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
				Hide(scene); // Resumed some other way (the console, a hotkey).
				return true;
			}
		}

		const int hovered = list.TakeHovered();
		const int clicked = list.TakeClicked();
		const int tab = std::exchange(clickedTab, -1);
		const int step = std::exchange(clickedStep, 0);
		const float share = std::exchange(clickedShare, -1.0f);

		if (hovered >= 0)
		{
			Select(page, hovered, true);
		}

		if (escaped || input.Pressed(Pad::Back) || input.Pressed(Pad::Pause))
		{
			Close(scene);
			return true;
		}

		if (tab >= 0)
		{
			Select(tab, 0, true);
		}
		else if (clicked >= 0)
		{
			Select(page, clicked, true);

			if (step != 0)
			{
				Change(step);
			}
			else if (share >= 0.0f)
			{
				SetValue(pages[static_cast<std::size_t>(page)].Rows[static_cast<std::size_t>(row)], share);
			}
			else
			{
				Activate();
			}
		}
		else if (input.Pressed(Pad::PagePrev) || input.Pressed(Pad::PageNext))
		{
			Select(page + (input.Pressed(Pad::PageNext) ? 1 : -1), 0, true);
		}
		else if (input.Pressed(Pad::Up) || input.Pressed(Pad::Down))
		{
			Select(page, Wrap(row + (input.Pressed(Pad::Down) ? 1 : -1), static_cast<int>(pages[static_cast<std::size_t>(page)].Rows.size())), true);
		}
		else if (input.Pressed(Pad::Left) || input.Pressed(Pad::Right))
		{
			Change(input.Pressed(Pad::Right) ? 1 : -1);
		}
		else if (input.Pressed(Pad::Confirm))
		{
			Activate();
		}

		if (open)
		{
			Refresh(input.UsingGamepad());
			screen->Update(dt);
		}

		return true;
	}

} // namespace TakedownRush
