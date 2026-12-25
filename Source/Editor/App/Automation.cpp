#include "Editor/App/Editor.h"
#include "Engine/Commands/CommandRegistry.h"
#include "Engine/Input/InputNames.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/Runtime/EngineStateMachine.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/SceneFile/SceneFile.h"
#include "Engine/SwimEngine.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <iostream>
#include <sstream>

// Using the editor without hands, the way a person does: real pointer and key events, one
// step a frame, aimed at widgets by name (docs/Editor.md, "Driving the editor").
namespace SwimEditor
{

	using Engine::EntityRecord;
	using Swim::Platform::InputEvent;
	using Swim::Platform::InputEventType;
	using Swim::Platform::KeyCode;
	using Swim::Platform::MouseButton;

	namespace
	{

		// Words with spaces in them stand in quotes.
		std::vector<std::string> SplitWords(const std::string& line)
		{
			std::vector<std::string> words;
			std::string word;
			bool quoted = false;
			bool any = false;

			for (const char c : line)
			{
				if (c == '"')
				{
					quoted = !quoted;
					any = true;
				}
				else if (!quoted && (c == ' ' || c == '\t' || c == '\r'))
				{
					if (any)
					{
						words.push_back(std::exchange(word, {}));
						any = false;
					}
				}
				else if (!quoted && c == '#' && !any)
				{
					break;
				}
				else
				{
					word += c;
					any = true;
				}
			}

			if (any)
			{
				words.push_back(word);
			}

			return words;
		}

		// "0.5,2,-1"
		std::vector<float> ReadNumbers(const std::string& text)
		{
			std::vector<float> numbers;
			std::istringstream stream(text);

			for (std::string part; std::getline(stream, part, ',');)
			{
				numbers.push_back(std::stof(part));
			}

			return numbers;
		}

	} // namespace

	void Editor::RunScriptFile(const std::filesystem::path& file)
	{
		const auto text = Swim::Platform::ReadWholeTextFile(file);

		if (!text)
		{
			std::cerr << "[Script] " << Swim::Platform::PathToUtf8(file) << " cannot be read\n";
			quitting = true;
			return;
		}

		std::istringstream stream(*text);

		for (std::string line; std::getline(stream, line);)
		{
			if (auto words = SplitWords(line); !words.empty())
			{
				script.push_back(std::move(words));
			}
		}

		scripted = true;
		gui.SetRecording(true);
	}

	void Editor::ScriptFailed(const std::string& what)
	{
		++scriptFailures;
		std::cerr << "[Script] FAILED: " << what << '\n';
	}

	void Editor::RunScript()
	{
		if (!scripted || opening)
		{
			return;
		}

		if (scriptWait > 0)
		{
			--scriptWait;
			return;
		}

		if (!scriptSteps.empty())
		{
			auto step = std::move(scriptSteps.front());
			scriptSteps.pop_front();

			try
			{
				step();
			}
			catch (const std::exception& error)
			{
				ScriptFailed(error.what());
			}

			return;
		}

		if (script.empty())
		{
			std::cout << "[Script] done, " << scriptFailures << " failed\n";
			scripted = false;
			quitting = true;
			return;
		}

		const auto words = std::move(script.front());
		script.pop_front();

		try
		{
			ScriptLine(words);
		}
		catch (const std::exception& error)
		{
			ScriptFailed(words.front() + ": " + error.what());
		}
	}

	std::optional<Point> Editor::ScriptPoint(const std::string& text, Point from)
	{
		if (text.starts_with('+'))
		{
			const auto numbers = ReadNumbers(text.substr(1));
			return Point{ from.X + numbers.at(0), from.Y + numbers.at(1) };
		}

		if (text.starts_with('='))
		{
			const auto numbers = ReadNumbers(text.substr(1));
			return Point{ numbers.at(0), numbers.at(1) };
		}

		bool visible = false;

		if (text.starts_with("world:"))
		{
			const auto numbers = ReadNumbers(text.substr(6));
			const Point point = Project({ numbers.at(0), numbers.at(1), numbers.at(2) }, visible);
			return visible ? std::optional(point) : std::nullopt;
		}

		if (text.starts_with("gizmo:"))
		{
			// The outer part of a handle: "gizmo:x", "gizmo:y", "gizmo:z", "gizmo:center"; "gizmo:x@1" is
			// its end, where the rings are when turning.
			const auto frame = animation.IsOpen() ? animation.GetJointFrame() : GetGizmoFrame();

			if (!frame)
			{
				return std::nullopt;
			}

			const auto overlayView = GetOverlayView();
			const std::size_t place = text.find('@');
			const float part = place == std::string::npos ? 0.75f : ReadNumbers(text.substr(place + 1)).at(0);
			const float reach = Gizmo::Length * part * Engine::WorldPerPixel(overlayView, ToOverlay(frame->Origin));
			const std::string axis = text.substr(6, place == std::string::npos ? place : place - 6);
			const glm::vec3 along = axis == "x" ? frame->Axes[0] : axis == "y" ? frame->Axes[1] : axis == "z" ? frame->Axes[2] : glm::vec3(0.0f);
			const Point point = Project(frame->Origin + along * reach, visible);
			return visible ? std::optional(point) : std::nullopt;
		}

		if (text.starts_with("joint:"))
		{
			const auto place = animation.FindJoint(text.substr(6)); // Of the animation that is open.
			const Point point = place ? Project(*place, visible) : Point{};
			return visible ? std::optional(point) : std::nullopt;
		}

		if (text.starts_with("spline:"))
		{
			return FindSplinePoint(text.substr(7));
		}

		if (text.starts_with("ui:"))
		{
			// An element of an interface, by its entity's name: "ui:Resume@1,1" is its lower right corner.
			const std::size_t at = text.rfind('@');
			const auto place = at == std::string::npos ? std::vector<float>{ 0.5f, 0.5f } : ReadNumbers(text.substr(at + 1));
			const std::string wanted = text.substr(3, at == std::string::npos ? at : at - 3);

			for (const EntityRecord& record : session.GetDocument().GetEntities())
			{
				if (const auto rect = record.Name == wanted ? GetUiRect(record.Id) : std::nullopt)
				{
					return Point{ rect->X + rect->W * place.at(0), rect->Y + rect->H * place.at(1) };
				}
			}

			return std::nullopt;
		}

		// A widget, and where on it: "Inspector/Light/Intensity/Value@0.5,0.5".
		std::string name = text;
		float x = 0.5f;
		float y = 0.5f;

		if (const std::size_t at = text.rfind('@'); at != std::string::npos)
		{
			const auto numbers = ReadNumbers(text.substr(at + 1));
			x = numbers.at(0);
			y = numbers.at(1);
			name = text.substr(0, at);
		}

		const auto& names = gui.GetNames();
		auto found = names.find(name);

		// Or the only one that ends like this.
		if (found == names.end())
		{
			for (auto it = names.begin(); it != names.end(); ++it)
			{
				if (it->first.ends_with("/" + name))
				{
					if (found != names.end())
					{
						throw std::runtime_error("more than one '" + name + "': " + found->first + ", " + it->first);
					}

					found = it;
				}
			}
		}

		// An entity's row is named by its number; its name is easier to write.
		if (found == names.end())
		{
			for (auto it = names.begin(); it != names.end(); ++it)
			{
				if (it->first.starts_with("Entities/Row/" + name + "/") &&
					it->first.find_first_not_of("0123456789", 14 + name.size()) == std::string::npos)
				{
					found = it;
					break;
				}
			}
		}

		if (found == names.end())
		{
			return std::nullopt;
		}

		return Point{ found->second.X + found->second.W * x, found->second.Y + found->second.H * y };
	}

	void Editor::ScriptPointer(InputEventType type, Point at, MouseButton button, float wheel)
	{
		auto& input = *engine.GetInputSystem();
		InputEvent event;
		event.Type = type;
		event.Mouse = button;
		event.Position = { at.X * interfaceScale, at.Y * interfaceScale };
		event.Delta = type == InputEventType::MouseWheel ? Swim::Platform::Float2{ 0.0f, wheel }
														 : Swim::Platform::Float2{ event.Position.X - input.GetMousePosition().X, event.Position.Y - input.GetMousePosition().Y };
		input.ProcessInputEvent(event);
	}

	KeyCode Editor::ScriptKeyCode(const std::string& name)
	{
		Swim::Input::InputBinding binding;

		if (!Swim::Input::ParseBinding(name, binding) || binding.Type != Swim::Input::InputBindingType::ScanCode ||
			binding.PhysicalKey > Swim::Platform::ScanCode::Grave)
		{
			return KeyCode::Unknown;
		}

		// The two lists agree but for the two Super keys, which only the layout's has.
		return static_cast<KeyCode>(static_cast<int>(binding.PhysicalKey) + (binding.PhysicalKey >= Swim::Platform::ScanCode::Up ? 2 : 0));
	}

	void Editor::ScriptKey(const std::string& chord, bool down)
	{
		std::vector<KeyCode> keys;
		std::istringstream stream(chord);

		for (std::string part; std::getline(stream, part, '+');)
		{
			const KeyCode key = part == "Ctrl" ? KeyCode::LeftControl
				: part == "Shift"			   ? KeyCode::LeftShift
				: part == "Alt"				   ? KeyCode::LeftAlt
											   : ScriptKeyCode(part);

			if (key == KeyCode::Unknown)
			{
				throw std::runtime_error("no key '" + part + "'");
			}

			keys.push_back(key);
		}

		if (!down)
		{
			std::reverse(keys.begin(), keys.end());
		}

		for (const KeyCode key : keys)
		{
			InputEvent event;
			event.Type = down ? InputEventType::KeyDown : InputEventType::KeyUp;
			event.Key = key;
			// The two lists agree but for the two Super keys, whose places come at the end.
			event.PhysicalKey = static_cast<Swim::Platform::ScanCode>(static_cast<int>(key) - (key >= KeyCode::Up ? 2 : 0));
			engine.GetInputSystem()->ProcessInputEvent(event);
		}
	}

	void Editor::ScriptLine(const std::vector<std::string>& words)
	{
		const std::string& verb = words.front();
		const auto word = [&](std::size_t i)
		{
			return i < words.size() ? words[i] : std::string();
		};
		const auto later = [this](auto step)
		{
			scriptSteps.push_back(step);
		};
		const auto pointer = [this, later](InputEventType type, auto where, MouseButton button = MouseButton::Left)
		{
			later(
				[this, type, where, button]
				{
					ScriptPointer(type, where(), button);
				});
		};

		if (verb == "wait")
		{
			scriptWait = std::stoi(words.at(1));
		}
		else if (verb == "move" || verb == "click" || verb == "doubleclick" || verb == "rightclick")
		{
			// click <where> [Ctrl|Shift|Alt]
			const auto at = ScriptPoint(words.at(1), gui.GetMouse());

			if (!at)
			{
				ScriptFailed(verb + ": there is no '" + words[1] + "'");
				return;
			}

			const auto where = [at]
			{
				return *at;
			};
			const MouseButton button = verb == "rightclick" ? MouseButton::Right : MouseButton::Left;
			pointer(InputEventType::MouseMove, where);

			if (verb == "move")
			{
				return;
			}

			if (words.size() > 2)
			{
				later([this, key = words[2]] { ScriptKey(key, true); });
			}

			for (int i = 0; i < (verb == "doubleclick" ? 2 : 1); ++i)
			{
				pointer(InputEventType::MouseButtonDown, where, button);
				pointer(InputEventType::MouseButtonUp, where, button);
			}

			if (words.size() > 2)
			{
				later([this, key = words[2]] { ScriptKey(key, false); });
			}

			later([] {}); // The frame that shows what it did.
			later([] {});
		}
		else if (verb == "drag" || verb == "rightdrag" || verb == "middledrag")
		{
			// drag <from> <to> [hold | Ctrl | Shift | Alt]: in ten steps; "hold" keeps the button down.
			const auto from = ScriptPoint(words.at(1), gui.GetMouse());
			const auto to = from ? ScriptPoint(words.at(2), *from) : std::nullopt;

			if (!from || !to)
			{
				ScriptFailed("drag: there is no '" + words[from ? 2 : 1] + "'");
				return;
			}

			const MouseButton button = verb == "rightdrag" ? MouseButton::Right : verb == "middledrag" ? MouseButton::Middle : MouseButton::Left;
			const bool hold = word(3) == "hold";
			const std::string key = hold ? std::string() : word(3);

			if (!key.empty())
			{
				later([this, key] { ScriptKey(key, true); });
			}

			pointer(InputEventType::MouseMove, [from] { return *from; });
			later([] {});
			pointer(InputEventType::MouseButtonDown, [from] { return *from; }, button);
			later([] {}); // Buttons count from the next frame, the place of the pointer at once.

			for (int i = 1; i <= 10; ++i)
			{
				const float part = static_cast<float>(i) / 10.0f;
				pointer(InputEventType::MouseMove, [=] { return Point{ from->X + (to->X - from->X) * part, from->Y + (to->Y - from->Y) * part }; });
			}

			later([] {});

			if (!hold)
			{
				pointer(InputEventType::MouseButtonUp, [to] { return *to; }, button);
				later([] {});
			}

			if (!key.empty())
			{
				later([this, key] { ScriptKey(key, false); });
			}

			later([] {});
		}
		else if (verb == "release")
		{
			// release [right]
			pointer(InputEventType::MouseButtonUp, [this] { return gui.GetMouse(); }, word(1) == "right" ? MouseButton::Right : MouseButton::Left);
			later([] {});
			later([] {});
		}
		else if (verb == "wheel")
		{
			later([this, amount = std::stof(words.at(1))] { ScriptPointer(InputEventType::MouseWheel, gui.GetMouse(), MouseButton::Unknown, amount); });
			later([] {});
		}
		else if (verb == "key")
		{
			later([this, chord = words.at(1)] { ScriptKey(chord, true); });
			later([this, chord = words.at(1)] { ScriptKey(chord, false); });
			later([] {});
		}
		else if (verb == "pad")
		{
			// pad <button> down|up, pad <axis> <value>: of a controller that is there from then on.
			later(
				[this, name = words.at(1), what = words.at(2)]
				{
					InputEvent event;
					event.Device = 1;
					event.Type = InputEventType::GamepadAdded;
					engine.GetInputSystem()->ProcessInputEvent(event);
					Swim::Input::InputBinding binding;

					if (!Swim::Input::ParseBinding(name, binding))
					{
						ScriptFailed("pad: there is no '" + name + "'");
						return;
					}

					if (binding.Type == Swim::Input::InputBindingType::GamepadButton)
					{
						event.Type = what == "down" ? InputEventType::GamepadButtonDown : InputEventType::GamepadButtonUp;
						event.Gamepad = binding.Gamepad;
					}
					else
					{
						event.Type = InputEventType::GamepadAxisMotion;
						event.Axis = binding.Axis;
						event.AxisValue = std::stof(what);
					}

					engine.GetInputSystem()->ProcessInputEvent(event);
				});
			later([] {});
		}
		else if (verb == "focus")
		{
			// focus lost|gained: as when somebody goes to another program and comes back.
			Swim::Platform::WindowEvent event;
			event.Type = words.at(1) == "lost" ? Swim::Platform::WindowEventType::FocusLost : Swim::Platform::WindowEventType::FocusGained;
			engine.GetInputSystem()->ProcessWindowEvent(event);
		}
		else if (verb == "hold" || verb == "letgo")
		{
			ScriptKey(words.at(1), verb == "hold");
		}
		else if (verb == "type")
		{
			later(
				[this, text = words.at(1)]
				{
					InputEvent event;
					event.Type = InputEventType::TextInput;
					event.Text = text;
					engine.GetInputSystem()->ProcessInputEvent(event);
				});
			later([] {});
		}
		else if (verb == "shot")
		{
			engine.RequestCapture(Swim::Platform::PathFromUtf8(words.at(1)));
			scriptWait = 2;
		}
		else if (verb == "exec")
		{
			std::string line;

			for (std::size_t i = 1; i < words.size(); ++i)
			{
				line += (i > 1 ? " " : "") + words[i];
			}

			if (!engine.GetCommandRegistry()->ParseAndDispatch(line))
			{
				ScriptFailed("exec: no command '" + line + "'");
			}
		}
		else if (verb == "list")
		{
			for (const auto& [name, rect] : gui.GetNames())
			{
				if (name.find(word(1)) != std::string::npos)
				{
					std::cout << "[Script] " << name << "  " << rect.X << ',' << rect.Y << ' ' << rect.W << 'x' << rect.H << '\n';
				}
			}
		}
		else if (verb == "print" || verb == "expect")
		{
			// expect <what...> <value>
			const std::string got = ScriptValue({ words.begin() + 1, words.end() - (verb == "expect" ? 1 : 0) });
			std::string what;

			for (std::size_t i = 1; i + (verb == "expect" ? 1 : 0) < words.size(); ++i)
			{
				what += (i > 1 ? " " : "") + words[i];
			}

			if (verb == "print" || got == words.back())
			{
				std::cout << "[Script] " << what << " = " << got << '\n';
			}
			else
			{
				ScriptFailed("expected " + what + " = " + words.back() + ", got " + got);
			}
		}
		else if (verb == "waitfor")
		{
			// waitfor <what...> <value>: looks every frame, for two minutes at most.
			const auto until = std::chrono::steady_clock::now() + std::chrono::minutes(2);
			const auto look = [this, words, until](const auto& self) -> void
			{
				const std::string got = ScriptValue({ words.begin() + 1, words.end() - 1 });

				if (got == words.back())
				{
					return;
				}

				if (std::chrono::steady_clock::now() > until)
				{
					ScriptFailed("waited for " + words[1] + " = " + words.back() + ", it is " + got);
					return;
				}

				scriptSteps.push_front([self] { self(self); });
			};
			look(look);
		}
		else if (verb == "copy")
		{
			std::filesystem::copy_file(Swim::Platform::PathFromUtf8(words.at(1)), Swim::Platform::PathFromUtf8(words.at(2)),
				std::filesystem::copy_options::overwrite_existing);
		}
		else if (verb == "throw")
		{
			// After the frame: what a script does is guarded, what the editor does is not.
			Defer([] { throw std::runtime_error("the script asked for it"); });
		}
		else if (verb == "quit")
		{
			script.clear();
		}
		else
		{
			throw std::runtime_error("unknown");
		}
	}

	std::string Editor::ScriptValue(const std::vector<std::string>& what) const
	{
		const auto& document = session.GetDocument();
		const auto find = [&](const std::string& name) -> const EntityRecord*
		{
			for (const EntityRecord& record : document.GetEntities())
			{
				if (record.Name == name)
				{
					return &record;
				}
			}

			return nullptr;
		};
		const auto flag = [](bool value)
		{
			return std::string(value ? "true" : "false");
		};
		const std::string& key = what.at(0);

		if (key == "project")
		{
			return project ? project->Name : std::string("none");
		}

		if (key == "thumbnails") // Being made.
		{
			return std::to_string(thumbnails.GetWaitingCount());
		}

		if (key == "scene")
		{
			return scenePath.empty() ? std::string("none") : scenePath;
		}

		if (key == "entities")
		{
			return std::to_string(document.GetCount());
		}

		if (key == "dirty")
		{
			return flag(session.IsDirty());
		}

		if (key == "playing")
		{
			return flag(playing);
		}

		if (key == "paused")
		{
			return flag(engine.IsFrozen());
		}

		if (key == "hears")
		{
			// hears keyboard: the game has it. hears <key, button or axis>: it is down for the game.
			if (what.at(1) == "keyboard")
			{
				return flag(gameHasInput);
			}

			if (what.at(1) == "pointer")
			{
				return flag(IsMouseCaptured());
			}

			Swim::Input::InputBinding binding;

			if (!Swim::Input::ParseBinding(what.at(1), binding))
			{
				return "unknown";
			}

			switch (binding.Type)
			{
			case Swim::Input::InputBindingType::ScanCode:
				return flag(gameInput.IsScanCodeDown(binding.PhysicalKey));
			case Swim::Input::InputBindingType::MouseButton:
				return flag(gameInput.IsMouseButtonDown(binding.Mouse));
			case Swim::Input::InputBindingType::GamepadButton:
				return flag(gameInput.IsAnyGamepadButtonDown(binding.Gamepad));
			case Swim::Input::InputBindingType::GamepadAxis:
				return flag(std::abs(gameInput.GetAnyGamepadAxis(binding.Axis)) > 0.1f);
			default:
				return "unknown";
			}
		}

		if (key == "camera")
		{
			// What the picture is taken from.
			const glm::vec3 at = engine.GetCameraSystem()->GetCamera().GetPosition();
			char text[96];
			std::snprintf(text, sizeof(text), "%.2f,%.2f,%.2f", at.x + 0.0, at.y + 0.0, at.z + 0.0);
			return text;
		}

		if (key == "dialog")
		{
			return dialog == Dialog::None ? std::string("none") : dialog == Dialog::Confirm ? dialogTitle : dialog == Dialog::Unsaved ? std::string("unsaved") : "other";
		}

		if (key == "full")
		{
			return flag(modes.IsFull());
		}

		if (key == "mode")
		{
			return std::string(ToString(modes.Get()));
		}

		if (key == "notice")
		{
			return flag(modes.Get() != ViewMode::Normal && notice.GetStrength() > 0.5f);
		}

		if (key == "exporting")
		{
			return flag(exporter.IsRunning() || exportWaits);
		}

		if (key == "exported")
		{
			return !exportResult ? std::string("never") : exportResult->Ok ? "ok" : exportResult->Cancelled ? "cancelled" : exportResult->Problem;
		}

		if (key == "reading")
		{
			return std::to_string(content.GetPendingCount());
		}

		if (key == "building")
		{
			return flag(build.IsRunning());
		}

		if (key == "built")
		{
			return buildResult ? buildResult->Ok ? std::string("ok") : "failed " + std::to_string(buildResult->Errors) : std::string("never");
		}

		if (key == "type")
		{
			return flag(types.Find(what.at(1)) != nullptr);
		}

		if (key == "log")
		{
			// Whether a line of the console has this in it.
			return flag(std::any_of(log.GetLines().begin(), log.GetLines().end(),
				[&](const LogLine& line)
				{
					return line.Text.find(what.at(1)) != std::string::npos;
				}));
		}

		if (key == "state")
		{
			return std::string(Engine::ToString(engine.GetStateMachine().Get()));
		}

		if (key == "animation")
		{
			return animation.GetValue({ what.begin() + 1, what.end() });
		}

		if (key == "undo")
		{
			return session.GetPosition() == 0 ? std::string("none") : session.GetHistory()[session.GetPosition() - 1].Label;
		}

		if (key == "steps")
		{
			return std::to_string(session.GetPosition());
		}

		if (key == "selected")
		{
			std::string names = selectedAsset;

			for (const std::uint64_t id : selection)
			{
				names += (names.empty() ? "" : ",") + document.Find(id)->Name;
			}

			return names.empty() ? std::string("none") : names;
		}

		if (key == "points")
		{
			// The chosen points of the spline.
			std::string numbers;

			for (const std::size_t point : splinePoints)
			{
				numbers += (numbers.empty() ? "" : ",") + std::to_string(point);
			}

			return numbers.empty() ? std::string("none") : numbers;
		}

		if (key == "point")
		{
			// point <n>: x,y,z of the selected spline's, then its own width, bank and radius.
			const auto curve = curves.find(splineEntity);
			const auto point = static_cast<std::size_t>(std::stoul(what.at(1)));

			if (curve == curves.end() || point >= curve->second.Source.Points.size())
			{
				return "missing";
			}

			const Engine::Spline& spline = curve->second.Source;
			const glm::vec3 at = spline.Points[point];
			char text[160];
			std::snprintf(text, sizeof(text), "%.2f,%.2f,%.2f w%.2f b%.1f r%.1f", at.x + 0.0, at.y + 0.0, at.z + 0.0,
				point < spline.Widths.size() ? spline.Widths[point] : 0.0f, spline.GetBank(point), spline.GetRadius(point));
			return text;
		}

		if (key == "panel")
		{
			// Where a panel is: closed, floating, or with whom it shares its tabs.
			const DockNode* node = settings.Layout.FindNode(what.at(1));

			if (!node)
			{
				return "closed";
			}

			std::string tabs;

			for (const std::string& tab : node->Tabs)
			{
				tabs += (tabs.empty() ? "" : ",") + tab;
			}

			const auto& floats = const_cast<DockLayout&>(settings.Layout).GetFloats();
			return (std::any_of(floats.begin(), floats.end(),
						[&](const auto& entry)
						{
							return &entry->Node == node;
						})
						   ? "floating "
						   : "docked ") +
				tabs;
		}

		if (key == "parent")
		{
			const EntityRecord* record = find(what.at(1));
			const EntityRecord* parent = record && record->Parent ? document.Find(record->Parent) : nullptr;
			return !record ? "missing" : parent ? parent->Name : std::string("none");
		}

		if (key == "field" || key == "live")
		{
			// field <entity> <Type> <Field>
			const EntityRecord* record = what.at(1) == "Scene" ? &document.Settings : find(what[1]);
			std::optional<Engine::ValueObject> fields;

			if (record && key == "live" && spawner)
			{
				fields = spawner->ReadLive(record->Id, what.at(2));
			}
			else if (record && record->Find(what.at(2)))
			{
				fields = record->Find(what[2])->Fields;
			}

			const Engine::Value* value = fields ? FindField(*fields, what.at(3)) : nullptr;

			if (!value)
			{
				return "missing";
			}

			char text[128];

			if (value->GetComponentCount() > 0)
			{
				const auto parts = value->AsVector();
				std::string joined;

				for (int i = 0; i < value->GetComponentCount(); ++i)
				{
					std::snprintf(text, sizeof(text), "%s%.3g", i > 0 ? "," : "", static_cast<double>(parts[static_cast<std::size_t>(i)]) + 0.0);
					joined += text;
				}

				return joined;
			}

			switch (value->GetKind())
			{
			case Engine::ValueKind::List:
			{
				std::string joined;

				for (const Engine::Value& item : value->GetList())
				{
					joined += (joined.empty() ? "" : "; ") + (item.GetKind() == Engine::ValueKind::String || item.GetKind() == Engine::ValueKind::Asset ? item.AsString() : std::to_string(item.AsNumber()));
				}

				return joined;
			}
			case Engine::ValueKind::Bool:
				return flag(value->AsBool());
			case Engine::ValueKind::Int:
				return std::to_string(value->AsInt());
			case Engine::ValueKind::Float:
				std::snprintf(text, sizeof(text), "%.4g", value->AsNumber());
				return text;
			case Engine::ValueKind::Entity:
			{
				const EntityRecord* target = document.Find(value->AsEntity());
				return target && target->Id ? target->Name : std::string("none");
			}
			default:
				return value->AsString();
			}
		}

		throw std::runtime_error("nothing is called '" + key + "'");
	}

} // namespace SwimEditor
