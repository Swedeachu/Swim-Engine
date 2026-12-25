#include "Editor/App/Editor.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <map>
#include <sstream>

// The Inspector: whatever is selected, drawn from the type descriptions alone. It knows no
// component by name except to choose an icon.
namespace SwimEditor
{

	using Engine::ComponentRecord;
	using Engine::EntityRecord;
	using Engine::FieldDesc;
	using Engine::FieldFlags;
	using Engine::TypeCategory;
	using Engine::TypeDesc;
	using Engine::Value;
	using Engine::ValueKind;
	using Engine::ValueObject;

	namespace
	{

		constexpr float Row = 23.0f;

		bool Contains(std::string text, std::string wanted)
		{
			const auto lower = [](std::string& s)
			{
				std::transform(s.begin(), s.end(), s.begin(),
					[](unsigned char c)
					{
						return static_cast<char>(std::tolower(c));
					});
			};
			lower(text);
			lower(wanted);
			return text.find(wanted) != std::string::npos;
		}

		Icon TypeIcon(const TypeDesc& type)
		{
			constexpr std::pair<const char*, Icon> icons[] = { { "Transform", Icon::Move }, { "Mesh", Icon::Mesh }, { "Model", Icon::Model },
				{ "Light", Icon::Light }, { "Camera", Icon::Camera }, { "Rigidbody", Icon::Physics }, { "Particles", Icon::Particles }, { "Sky", Icon::Sun },
				{ "Look", Icon::Eye }, { "Material", Icon::Material }, { "Spline", Icon::Spline } };

			for (const auto& [name, icon] : icons)
			{
				if (type.Name == name)
				{
					return icon;
				}
			}

			return type.Kind == TypeCategory::Behavior ? Icon::Code : Icon::Settings;
		}

		std::string FileStem(const std::string& path)
		{
			const std::size_t slash = path.rfind('/');
			const std::string name = path.substr(slash == std::string::npos ? 0 : slash + 1);
			return name.substr(0, name.rfind('.'));
		}

		Value WithPart(const Value& whole, int part, float number)
		{
			auto parts = whole.AsVector();
			parts[static_cast<std::size_t>(part)] = number;

			switch (whole.GetKind())
			{
			case ValueKind::Vec2:
				return Value::MakeVec2(parts[0], parts[1]);
			case ValueKind::Vec3:
				return Value::MakeVec3(parts[0], parts[1], parts[2]);
			case ValueKind::Color:
				return Value::MakeColor(parts[0], parts[1], parts[2], parts[3]);
			default:
				return Value::MakeVec4(parts[0], parts[1], parts[2], parts[3]);
			}
		}

		Value MakeEmpty(ValueKind kind, const Engine::FieldOptions& options)
		{
			switch (kind)
			{
			case ValueKind::Bool:
				return Value::MakeBool(false);
			case ValueKind::Int:
				return Value::MakeInt(0);
			case ValueKind::Float:
				return Value::MakeFloat(0.0);
			case ValueKind::Vec2:
				return Value::MakeVec2(0, 0);
			case ValueKind::Vec3:
				return Value::MakeVec3(0, 0, 0);
			case ValueKind::Vec4:
				return Value::MakeVec4(0, 0, 0, 0);
			case ValueKind::Color:
				return Value::MakeColor(1, 1, 1, 1);
			case ValueKind::Enum:
				return Value::MakeEnum(options.Choices.empty() ? std::string() : options.Choices.front());
			case ValueKind::Entity:
				return Value::MakeEntity(0);
			case ValueKind::Asset:
				return Value::MakeAsset({});
			default:
				return Value::MakeString({});
			}
		}

	} // namespace

	// --- One field --------------------------------------------------------------------

	bool Editor::KeepsAlpha(const TypeDesc& type, const FieldDesc& field)
	{
		const std::string key = type.Name + "." + field.Name;
		const auto known = alphaFields.find(key);

		if (known != alphaFields.end())
		{
			return known->second;
		}

		// A colour held in three numbers forgets its alpha: writing one and reading it back tells.
		const auto object = type.Make();
		field.Set(object.get(), Value::MakeColor(0.5f, 0.5f, 0.5f, 0.25f));
		return alphaFields[key] = field.Get(object.get()).AsVector()[3] < 0.9f;
	}

	Editor::FieldEdit Editor::FieldControl(const Rect& area, const TypeDesc& type, const FieldDesc& field, const Value& shown, bool mixed)
	{
		FieldEdit edit;
		edit.New = shown;
		const auto& limits = field.Options;
		const bool radians = Engine::HasFlag(limits.Flags, FieldFlags::Radians);
		const double unit = radians ? 57.29577951308232 : 1.0;
		Gui::NumberOptions number;
		number.Min = std::isfinite(limits.Min) ? limits.Min * unit : -1.0e300;
		number.Max = std::isfinite(limits.Max) ? limits.Max * unit : 1.0e300;
		number.Step = radians ? 0.25 : limits.Step;
		number.Integer = field.Kind == ValueKind::Int;
		number.Mixed = mixed;
		number.Slider = Engine::HasFlag(limits.Flags, FieldFlags::Slider) || radians;
		number.Slider = number.Slider && std::isfinite(limits.Min) && std::isfinite(limits.Max);

		switch (field.Kind)
		{
		case ValueKind::Bool:
		{
			bool on = shown.AsBool();

			if (gui.Checkbox("Value", area, on, mixed))
			{
				edit.New = Value::MakeBool(on);
				edit.Result = { true, true };
			}

			break;
		}
		case ValueKind::Int:
		case ValueKind::Float:
		{
			double value = shown.AsNumber() * unit;
			edit.Result = gui.Number("Value", area, value, number);
			edit.New = number.Integer ? Value::MakeInt(std::llround(value)) : Value::MakeFloat(value / unit);
			break;
		}
		case ValueKind::Vec2:
		case ValueKind::Vec3:
		case ValueKind::Vec4:
		{
			const int count = shown.GetComponentCount() > 0 ? shown.GetComponentCount() : 3;
			const Color* marks[4] = { &Style::AxisX, &Style::AxisY, &Style::AxisZ, &Style::TextDim };
			constexpr const char* names[4] = { "X", "Y", "Z", "W" };
			Rect rest = area;
			const float width = (area.W - 4.0f * static_cast<float>(count - 1)) / static_cast<float>(count);

			for (int i = 0; i < count; ++i)
			{
				double value = static_cast<double>(shown.AsVector()[static_cast<std::size_t>(i)]) * unit;
				number.Mark = marks[i];
				const EditResult result = gui.Number(names[i], rest.CutLeft(width), value, number);
				rest.CutLeft(4);

				if (result.Changed || result.Committed)
				{
					edit.Part = i;
					edit.New = WithPart(shown, i, static_cast<float>(value / unit));
					edit.Result = result;
				}
			}

			break;
		}
		case ValueKind::Color:
		{
			auto color = shown.AsVector({ 1, 1, 1, 1 });
			edit.Result = gui.ColorField("Value", area, color, KeepsAlpha(type, field), mixed);
			edit.New = Value::MakeColor(color[0], color[1], color[2], color[3]);
			break;
		}
		case ValueKind::String:
		{
			std::string text = shown.AsString();
			edit.Result = gui.TextField("Value", area, text, {}, Icon::None, mixed);
			edit.New = Value::MakeString(text);
			break;
		}
		case ValueKind::Enum:
		{
			std::string choice = shown.AsString();

			if (gui.Combo("Value", area, choice, limits.Choices, mixed))
			{
				edit.New = Value::MakeEnum(choice);
				edit.Result = { true, true };
			}

			break;
		}
		case ValueKind::Entity:
		case ValueKind::Asset:
			edit = ReferenceControl(area, field, shown, mixed);
			break;
		case ValueKind::List:
			gui.Text(std::to_string(shown.GetList().size()) + (shown.GetList().size() == 1 ? " item" : " items"), area, Style::TextDim);
			break;
		case ValueKind::Object:
			gui.Text("Not the same", area, Style::TextDim);
			break;
		default:
			gui.Text("Not known to this build; kept as it is", area, Style::TextFaint);
			break;
		}

		return edit;
	}

	// The number of items and a plus; under it each item with a cross, and arrows to move it.
	Editor::FieldEdit Editor::ListControl(Rect& area, Rect row, const TypeDesc& type, const FieldDesc& field, const Value& shown)
	{
		FieldEdit edit;
		edit.New = shown;
		auto items = shown.GetList();
		const auto change = [&](auto&& action)
		{
			action();
			edit.New = Value::MakeList(items);
			edit.Result = { true, true };
		};
		FieldDesc element;
		element.Name = field.Name;
		element.Kind = field.Element;
		element.Options = field.Options;
		element.Target = field.Target;
		const bool add = gui.IconButton("Add", Icon::Plus, row.CutRight(22), "Add one");
		gui.Text(std::to_string(items.size()) + (items.size() == 1 ? " item" : " items"), row, Style::TextDim);

		for (std::size_t i = 0; i < items.size() && !edit.Result.Changed; ++i)
		{
			Rect line = area.CutTop(Row).Inset(0, 1.5f);
			gui.PushId(static_cast<std::uint64_t>(i));
			line.CutLeft(8);
			gui.Text(std::to_string(i + 1), line.CutLeft(22), Style::TextFaint);

			if (gui.IconButton("Remove", Icon::Close, line.CutRight(20), "Take it out"))
			{
				change([&] { items.erase(items.begin() + static_cast<std::ptrdiff_t>(i)); });
				gui.PopId();
				break;
			}

			if (gui.IconButton("Up", Icon::ChevronUp, line.CutRight(20), i > 0 ? "Before the one above" : std::string_view()) && i > 0)
			{
				change([&] { std::swap(items[i], items[i - 1]); });
				gui.PopId();
				break;
			}

			line.CutRight(4);
			const FieldEdit part = FieldControl(line, type, element, items[i], false);
			gui.PopId();

			if (part.Result.Changed || part.Result.Committed)
			{
				items[i] = part.New;
				edit.New = Value::MakeList(items);
				edit.Result = part.Result;
			}
		}

		if (add)
		{
			// Another like the last one: most lists hold things that are alike.
			change([&] { items.push_back(items.empty() ? MakeEmpty(field.Element, field.Options) : items.back()); });
		}

		return edit;
	}

	// A link to an entity or a file: drop one on it, or choose from a list.
	Editor::FieldEdit Editor::ReferenceControl(const Rect& area, const FieldDesc& field, const Value& shown, bool mixed)
	{
		FieldEdit edit;
		edit.New = shown;
		const bool isAsset = field.Kind == ValueKind::Asset;
		const auto choose = [&](Value value)
		{
			edit.New = std::move(value);
			edit.Result = { true, true };
		};
		Rect inner = area;
		const Rect clear = inner.CutRight(18);
		const TypeDesc* wanted = types.GetTarget(field);
		const EntityRecord* target = isAsset ? nullptr : session.GetDocument().Find(shown.AsEntity());
		target = shown.AsEntity() == 0 ? nullptr : target;
		const bool set = isAsset ? !shown.AsString().empty() : shown.AsEntity() != 0;

		if (set && !mixed && gui.Interact("Clear", clear).Clicked)
		{
			choose(isAsset ? Value::MakeAsset({}) : Value::MakeEntity(0));
		}

		const Interaction it = gui.Interact("Value", area);
		gui.Box(area, Style::Field, it.Hovered || gui.IsPopupOpen("Choices") ? Style::Accent : Style::Border, Style::Radius);
		inner = inner.Inset(6, 0);
		std::string text = isAsset ? FileStem(shown.AsString()) : target ? target->Name : std::string("Entity ") + std::to_string(shown.AsEntity());
		bool missing = false;

		if (isAsset && set)
		{
			missing = FindAsset("Assets/" + shown.AsString()) == nullptr;

			if (shown.AsString().ends_with(Engine::MaterialExtension))
			{
				const Color color = MaterialColor("Assets/" + shown.AsString());
				gui.Box(Rect(inner.CutLeft(14)).Center(12, 12), color, Style::BorderStrong, 6.0f);
				inner.CutLeft(5);
			}
			else if (shown.AsString().ends_with(Engine::DataExtension))
			{
				gui.DrawIcon(Icon::Data, inner.CutLeft(14), GetDataColor(GetAssetType("Assets/" + shown.AsString())), 14.0f);
				inner.CutLeft(5);
			}
			else
			{
				gui.DrawIcon(Icon::Model, inner.CutLeft(14), Style::TextDim, 14.0f);
				inner.CutLeft(5);
			}
		}
		else if (target)
		{
			gui.DrawIcon(IconOf(*target), inner.CutLeft(14), Style::AccentBright, 14.0f);
			inner.CutLeft(5);
		}
		else
		{
			missing = set && !isAsset;
		}

		gui.Text(mixed ? std::string("\xE2\x80\x94") : !set ? std::string("None") : missing ? text + " (missing)" : text, inner,
			missing ? Style::Danger : set ? Style::Text : Style::TextFaint);

		if (set && !mixed)
		{
			gui.DrawIcon(Icon::Close, clear, gui.IsHovered(clear) ? Style::TextStrong : Style::TextFaint, 14.0f);
			gui.Tooltip(area, isAsset ? "Assets/" + shown.AsString() : text);
		}

		// Dropping one here.
		if (const DragPayload* drag = gui.GetDrag())
		{
			const std::string data = drag->Data;
			bool fits = false;

			if (isAsset && drag->Type == "asset" && data.starts_with("Assets/"))
			{
				const std::size_t dot = data.rfind('.');
				std::string extension = dot == std::string::npos ? std::string() : data.substr(dot);
				std::transform(extension.begin(), extension.end(), extension.begin(),
					[](unsigned char c)
					{
						return static_cast<char>(std::tolower(c));
					});
				fits = !extension.empty() && (" " + field.Options.Extensions + " ").find(" " + extension + " ") != std::string::npos;
				fits = fits && (!wanted || GetAssetType(data) == wanted);
			}
			else if (!isAsset && drag->Type == "entity")
			{
				fits = !data.empty() && data.find(' ') == data.size() - 1; // One.
			}

			if (fits)
			{
				const int over = gui.DropTarget(area, isAsset ? "asset" : "entity");
				gui.Box(area, WithAlpha(Style::Accent, over ? 0.3f : 0.08f), Style::Accent, Style::Radius, over ? 2.0f : 1.0f);

				if (over == 2)
				{
					choose(isAsset ? Value::MakeAsset(data.substr(7)) : Value::MakeEntity(std::stoull(data)));
				}
			}
		}

		if (it.Clicked)
		{
			gui.OpenPopup("Choices", area);
			choiceFilter.clear();
			choiceFresh = true;
		}

		if (!gui.IsPopupOpen("Choices"))
		{
			return edit;
		}

		struct Choice
		{
			std::string Label;
			std::string Path;
			std::uint64_t Id = 0;
			Icon Symbol = Icon::None;
		};

		std::vector<Choice> choices;

		if (isAsset)
		{
			std::vector<std::string> paths;
			CollectAssets(field.Options.Extensions, paths);

			for (const std::string& path : paths)
			{
				if (path.starts_with("Assets/") && Contains(path, choiceFilter) && (!wanted || GetAssetType(path) == wanted))
				{
					choices.push_back({ FileStem(path), path.substr(7), 0, path.ends_with(Engine::MaterialExtension) ? Icon::Material : path.ends_with(Engine::DataExtension) ? Icon::Data : Icon::Model });
				}
			}
		}
		else
		{
			for (const EntityRecord& record : session.GetDocument().GetEntities())
			{
				if (Contains(record.Name, choiceFilter))
				{
					choices.push_back({ record.Name, {}, record.Id, IconOf(record) });
				}
			}
		}

		const float listHeight = std::clamp(static_cast<float>(choices.size()) * 22.0f, 22.0f, 264.0f);

		if (auto popup = gui.BeginPopup("Choices", std::max(area.W, 220.0f), listHeight + 40))
		{
			gui.PushId("Choices");

			if (std::exchange(choiceFresh, false))
			{
				gui.FocusText("Search");
			}

			gui.LiveTextField("Search", popup->CutTop(24).Inset(1, 1), choiceFilter, "Search", Icon::Search);
			popup->CutTop(4);
			const float total = static_cast<float>(choices.size()) * 22.0f;
			Rect rows = gui.BeginScroll("List", *popup, total);

			if (choices.empty())
			{
				gui.Text(wanted ? "No " + wanted->GetLabel() + " in Assets." : isAsset ? "No file of this kind in Assets." : "No entity by that name.", rows.CutTop(22).Inset(6, 0), Style::TextFaint);
			}

			for (const Choice& choice : choices)
			{
				Rect row = rows.CutTop(22);
				gui.PushId(isAsset ? choice.Path : std::to_string(choice.Id));
				const Interaction pick = gui.Interact(choice.Label, row);
				gui.PopId();
				const bool current = isAsset ? choice.Path == shown.AsString() : choice.Id == shown.AsEntity();

				if (pick.Hovered || current)
				{
					gui.Fill(row, pick.Hovered ? Style::Accent : Style::SelectionQuiet, 2.0f);
				}

				row = row.Inset(6, 0);

				if (choice.Symbol == Icon::Material)
				{
					gui.Box(Rect(row.CutLeft(14)).Center(12, 12), MaterialColor("Assets/" + choice.Path), Style::BorderStrong, 6.0f);
				}
				else
				{
					gui.DrawIcon(choice.Symbol, row.CutLeft(14), Style::TextDim, 14.0f);
				}

				row.CutLeft(6);
				gui.Text(choice.Label, row, pick.Hovered ? Style::TextStrong : Style::Text);

				if (pick.Clicked)
				{
					choose(isAsset ? Value::MakeAsset(choice.Path) : Value::MakeEntity(choice.Id));
					gui.ClosePopup();
				}
			}

			gui.EndScroll(total);
			gui.PopId();
			gui.EndPopup();
		}

		return edit;
	}

	// The fields of one type, for one or several things at once.
	std::optional<Editor::FieldEdit> Editor::Fields(Rect& area, const TypeDesc& type, std::span<const ValueObject> values)
	{
		std::optional<FieldEdit> changed;
		const float labels = std::clamp(area.W * 0.4f, 70.0f, 170.0f);

		for (const FieldDesc& field : type.Fields)
		{
			if (Engine::HasFlag(field.Options.Flags, FieldFlags::Hidden) || !type.IsShown(field, values.front()))
			{
				continue;
			}

			const Value* first = FindField(values.front(), field.Name);
			const Value* standard = FindField(type.GetDefaults(), field.Name);

			if (!first || !standard)
			{
				continue;
			}

			const bool mixed = std::any_of(values.begin() + 1, values.end(),
				[&](const ValueObject& other)
				{
					const Value* value = FindField(other, field.Name);
					return !value || !(*value == *first);
				});
			Rect row = area.CutTop(Row).Inset(0, 1.5f);
			const Rect label = row.CutLeft(labels);
			gui.PushId(field.Name);
			const bool own = mixed || !(*first == *standard);
			const std::string path = type.Name + "." + field.Name;
			const bool overridden = !playing && std::find(inspectedOverrides.begin(), inspectedOverrides.end(), path) != inspectedOverrides.end();

			if (overridden)
			{
				gui.Fill({ label.X - 7, label.Y, 2, label.H }, Style::Accent);
			}

			gui.Text(type.GetFieldLabel(field), { label.X, label.Y, label.W - 6, label.H }, overridden ? Style::AccentBright : own ? Style::Text : Style::TextDim);
			gui.Tooltip(label, overridden ? "Not as in the prefab. " + field.Options.Tooltip : field.Options.Tooltip);

			if (Engine::HasFlag(field.Options.Flags, FieldFlags::ReadOnly))
			{
				gui.Text(first->GetKind() == ValueKind::String ? first->AsString() : std::to_string(first->AsNumber()), row, Style::TextDim);
				gui.PopId();
				continue;
			}

			FieldEdit edit = field.Struct && !mixed ? StructControl(area, row, field, *first) : field.Kind == ValueKind::List && !mixed ? ListControl(area, row, type, field, *first) : FieldControl(row, type, field, *first, mixed);

			if (gui.Interact("Label", label).RightClicked)
			{
				gui.OpenPopup("LabelMenu", { gui.GetMouse().X, gui.GetMouse().Y, 0, 0 });
			}

			std::vector<Gui::MenuItem> menu{ { .Label = "Back to Default", .Enabled = own, .Symbol = Icon::Undo, .Action = [&]
				{
					edit = {};
					edit.New = *standard;
					edit.Result = { true, true };
				} } };

			if (overridden)
			{
				menu.push_back({ .Label = "Revert to Prefab", .Action = [this, id = selection.front(), path]
					{
						Defer([this, id, path] { RevertOverride(session, prefabs, id, path); });
					} });
			}

			gui.Menu("LabelMenu", menu);
			gui.PopId();

			if (edit.Result.Changed || edit.Result.Committed)
			{
				edit.Field = field.Name;
				changed = std::move(edit);
			}
		}

		return changed;
	}

	bool Editor::SectionHeader(Rect& area, const std::string& label, Icon icon, bool menu)
	{
		const Rect bar = area.CutTop(24);
		const Rect full{ bar.X - 8, bar.Y, bar.W + 16, bar.H };
		float& closed = gui.State("Closed", 0.0f);
		Rect inner = bar;

		if (menu)
		{
			const Rect more = inner.CutRight(20);

			if (gui.IconButton("More", Icon::More, more, {}))
			{
				gui.OpenPopup("SectionMenu", more);
			}
		}

		const Interaction it = gui.Interact("Header", full);
		gui.Fill(full, it.Hovered ? Style::Raised : Style::Header);
		gui.Fill({ full.X, full.Y, full.W, 1 }, Style::Border);

		if (menu)
		{
			gui.DrawIcon(Icon::More, { bar.Right() - 20, bar.Y, 20, bar.H }, Style::TextDim);
		}

		gui.DrawIcon(closed > 0.0f ? Icon::ChevronRight : Icon::ChevronDown, inner.CutLeft(14), Style::TextDim, 14.0f);
		inner.CutLeft(4);
		gui.DrawIcon(icon, inner.CutLeft(16), Style::Accent);
		inner.CutLeft(6);
		gui.Text(label, inner, Style::TextStrong, Align::Left, Style::FontSize, Font::Bold);

		if (it.Clicked)
		{
			closed = closed > 0.0f ? 0.0f : 1.0f;
		}

		if (it.RightClicked && menu)
		{
			gui.OpenPopup("SectionMenu", { gui.GetMouse().X, gui.GetMouse().Y, 0, 0 });
		}

		area.CutTop(4);
		return closed <= 0.0f;
	}

	// --- What is selected -------------------------------------------------------------

	void Editor::InspectorPanel(Rect area)
	{
		if (playing)
		{
			const Rect note = area.CutTop(22);
			gui.Fill(note, WithAlpha(Style::AccentDeep, 0.6f));
			gui.Text(selectedAsset.ends_with(Engine::DataExtension) ? "The game follows. This stays when you stop." : "Live values. They go back when you stop.", note.Inset(10, 0), Style::Text, Align::Left, Style::SmallSize);
		}

		// One scroll place for each thing looked at.
		const std::string key = !selectedAsset.empty() ? selectedAsset : selection.empty() ? std::string("Scene") : "E" + std::to_string(selection.front());
		gui.PushRoot("Inspector");
		const Rect rows = gui.BeginScroll(key, area);
		const Rect content{ rows.X + 8, rows.Y + 4, rows.W - 18, rows.H };
		const float height = !selectedAsset.empty() ? InspectAsset(content) : InspectEntities(content);
		gui.EndScroll(height + 12.0f);
		gui.PopRoot();
	}

	float Editor::InspectEntities(Rect area)
	{
		const float top = area.Y;
		const auto& document = session.GetDocument();
		const bool isScene = selection.empty();
		const EntityIds ids = isScene ? EntityIds{ 0 } : selection;
		std::vector<const EntityRecord*> records;

		for (const std::uint64_t id : ids)
		{
			records.push_back(document.Find(id));
		}

		if (isScene)
		{
			Rect head = area.CutTop(28);
			gui.DrawIcon(Icon::Scene, head.CutLeft(24), Style::Accent, 24.0f);
			head.CutLeft(8);
			gui.Text(GetSceneTitle(), head, Style::TextStrong, Align::Left, 14.0f, Font::Bold);
			area.CutTop(4);

			if (scenePath.ends_with(Engine::PrefabExtension))
			{
				// Sky, look and streaming belong to scenes.
				gui.Text("Choose something in it to change it.", area.CutTop(Row), Style::TextDim);
				return area.Y - top;
			}

			Rect row = area.CutTop(Row).Inset(0, 1.5f);
			const Rect label = row.CutLeft(std::clamp(area.W * 0.4f, 70.0f, 170.0f));
			gui.Text("Streaming Cell", label, document.CellSize > 0.0f ? Style::Text : Style::TextDim);
			gui.Tooltip(label, "Metres. With a size, the scene is saved in square cells that can be loaded as the player comes near. 0: one piece.");

			if (!playing)
			{
				double cell = document.CellSize;
				const EditResult result = gui.Number("Streaming Cell", row, cell, { .Min = 0.0, .Max = 100000.0, .Step = 1.0 });

				if (result.Changed)
				{
					Defer(
						[this, cell]
						{
							const EditScope scope(session, "Change Streaming Cell", "Scene.CellSize");
							session.SetInfo({ session.GetDocument().Name, static_cast<float>(cell) });
						});
				}

				if (result.Committed)
				{
					Defer([this] { session.Seal(); });
				}
			}

			area.CutTop(6);
		}
		else
		{
			// Name, on or off, tags.
			const EntityRecord& first = *records.front();
			const bool several = ids.size() > 1;
			Rect head = area.CutTop(28);
			gui.DrawIcon(several ? Icon::Entity : IconOf(first), head.CutLeft(24), Style::Accent, 24.0f);
			head.CutLeft(6);
			Rect box = head.CutLeft(20);
			bool on = first.Enabled;
			const bool mixed = std::any_of(records.begin(), records.end(),
				[&](const EntityRecord* record)
				{
					return record->Enabled != first.Enabled;
				});

			if (playing)
			{
				gui.Text(several ? std::to_string(ids.size()) + " entities" : first.Name, head, Style::TextStrong, Align::Left, 14.0f, Font::Bold);
			}
			else
			{
				if (gui.Checkbox("Enabled", box, on, mixed))
				{
					Defer([this, ids, on] { SetEntityEnabled(session, ids, on); });
				}

				gui.Tooltip(box, "On: it is in the scene");

				if (several)
				{
					gui.Text(std::to_string(ids.size()) + " entities", head, Style::TextStrong, Align::Left, 14.0f, Font::Bold);
				}
				else
				{
					std::string name = first.Name;

					if (gui.TextField("Name", head.Inset(0, 3), name).Changed && !name.empty())
					{
						Defer([this, id = first.Id, name] { RenameEntity(session, id, name); });
					}

					Rect row = area.CutTop(Row).Inset(0, 1.5f);
					const Rect label = row.CutLeft(30);
					gui.Text("Tags", label, first.Tags.empty() ? Style::TextDim : Style::Text);
					gui.Tooltip(label, "Words game code finds entities by, with commas between them. \"Always Loaded\" keeps it out of the streaming cells.");
					std::string tags;

					for (const std::string& tag : first.Tags)
					{
						tags += (tags.empty() ? "" : ", ") + tag;
					}

					if (gui.TextField("Tags", row, tags, "none").Changed)
					{
						std::vector<std::string> list;
						std::istringstream stream(tags);

						for (std::string tag; std::getline(stream, tag, ',');)
						{
							tag.erase(0, tag.find_first_not_of(' '));
							tag.erase(tag.find_last_not_of(' ') + 1);

							if (!tag.empty() && std::find(list.begin(), list.end(), tag) == list.end())
							{
								list.push_back(tag);
							}
						}

						Defer([this, id = first.Id, list] { SetEntityTags(session, id, list); });
					}
				}
			}

			area.CutTop(4);
		}

		// The types all of them have, in the order of the first. Settings that were never
		// touched are shown at their defaults.
		std::vector<std::string> names;

		if (isScene)
		{
			if (const auto state = std::pair(session.GetRevision(), types.GetRevision()); usefulState != state)
			{
				usefulState = state;
				usefulSettings.clear();

				for (const TypeDesc* type : GetUsefulSettings(types, session.GetDocument()))
				{
					usefulSettings.push_back(type->Name);
				}
			}

			names = usefulSettings;
		}

		for (const ComponentRecord& component : records.front()->Components)
		{
			if (isScene && types.Find(component.Type))
			{
				continue; // Not of use here: it is kept, and shown again where it is.
			}

			const bool all = std::all_of(records.begin(), records.end(),
				[&](const EntityRecord* record)
				{
					return record->Find(component.Type) != nullptr;
				});

			if (all && std::find(names.begin(), names.end(), component.Type) == names.end())
			{
				names.push_back(component.Type);
			}
		}

		if (!isScene && ids.size() == 1)
		{
			PrefabBar(area, ids.front());
		}

		for (const std::string& name : names)
		{
			if (name == PrefabLinkType)
			{
				continue; // The bar above.
			}

			const TypeDesc* type = types.Find(name);
			gui.PushId(name);

			if (!type)
			{
				if (SectionHeader(area, name, Icon::Warning, !playing))
				{
					area.CutTop(gui.TextBlock("This build does not know the type. What it holds is kept and saved as it is.", area, Style::TextDim) + 6);
				}
			}
			else if (SectionHeader(area, type->GetLabel(), TypeIcon(*type), !playing && !type->Options.Required))
			{
				InspectType(area, *type, ids, records);

				if (!playing)
				{
					plugins.Inspect(name, gui, area, ids);
				}

				if (name == "Spline" && !playing)
				{
					InspectSpline(area);
				}

				area.CutTop(6);
			}

			std::vector<Gui::MenuItem> menu{ { .Label = "Back to Defaults", .Enabled = type != nullptr, .Symbol = Icon::Undo,
				.Action =
					[this, ids, name]
				{
					Defer([this, ids, name] { ResetComponent(session, types, ids, name); });
				} } };

			if (!isScene)
			{
				menu.push_back({ .Label = "Remove", .Symbol = Icon::Trash,
					.Action =
						[this, ids, name]
					{
						Defer([this, ids, name] { RemoveComponent(session, ids, name); });
					} });
			}

			gui.Menu("SectionMenu", menu);
			gui.PopId();
		}

		if (!isScene && !playing)
		{
			AddComponentButton(area, ids, records);
		}

		return area.Y - top;
	}

	Engine::ValueObject Editor::GetShownFields(const TypeDesc& type, const EntityRecord& record) const
	{
		ValueObject fields = type.GetDefaults();

		if (const ComponentRecord* component = record.Find(type.Name))
		{
			for (const Engine::ValueField& field : component->Fields)
			{
				SetField(fields, field.Name, field.Item);
			}
		}

		return fields;
	}

	// Of thousands of entities only those matter that show a field is not the same for all: the
	// first, and for each field one that differs. Found once, until something changes.
	const std::vector<ValueObject>& Editor::GetShownValues(const TypeDesc& type, const EntityIds& ids, const std::vector<const EntityRecord*>& records)
	{
		if (inspectedRevision != session.GetRevision() || inspectedIds != ids)
		{
			inspectedRevision = session.GetRevision();
			inspectedIds = ids;
			inspectedValues.clear();
			inspectedOverrides = ids.size() == 1 && ids.front() != 0 ? GetOverrides(prefabs, session.GetDocument(), ids.front()) : std::vector<std::string>();
		}

		const auto [found, isNew] = inspectedValues.try_emplace(type.Name);

		if (!isNew)
		{
			return found->second;
		}

		auto& values = found->second;
		values.push_back(GetShownFields(type, *records.front()));
		std::unordered_set<std::string> differs;

		for (std::size_t i = 1; i < records.size() && differs.size() < type.Fields.size(); ++i)
		{
			ValueObject fields = GetShownFields(type, *records[i]);
			bool shows = false;

			for (const FieldDesc& field : type.Fields)
			{
				const Value* own = FindField(fields, field.Name);
				const Value* first = FindField(values.front(), field.Name);
				shows |= own && first && !(*own == *first) && differs.insert(field.Name).second;
			}

			if (shows)
			{
				values.push_back(std::move(fields));
			}
		}

		return values;
	}

	void Editor::PrefabBar(Rect& area, std::uint64_t id)
	{
		const std::uint64_t root = GetInstanceRoot(session.GetDocument(), id);

		if (root == 0)
		{
			return;
		}

		const std::string file = GetPrefabLink(*session.GetDocument().Find(root))->File;
		const bool known = prefabs.Get(file) != nullptr;
		gui.PushId("Prefab");
		Rect row = area.CutTop(24);
		gui.Fill({ row.X - 8, row.Y, row.W + 16, row.H }, WithAlpha(Style::AccentDeep, 0.5f));
		const Rect more = row.CutRight(20);

		if (gui.IconButton("More", Icon::More, more, "Open, apply, revert, unlink"))
		{
			gui.OpenPopup("PrefabMenu", more);
		}

		const std::string note = !known ? std::string("missing")
			: inspectedOverrides.empty() ? std::string()
										 : std::to_string(inspectedOverrides.size()) + (inspectedOverrides.size() == 1 ? " change" : " changes");
		gui.Text(note, row.CutRight(gui.MeasureText(note) + 8), known ? Style::AccentBright : Style::Danger, Align::Left, Style::SmallSize);
		gui.Text("Prefab  " + FileStem(file), row, Style::TextStrong);
		gui.Tooltip(row, "Assets/" + file + (root == id ? "" : ", a part of " + session.GetDocument().Find(root)->Name));
		gui.Menu("PrefabMenu", MakePrefabMenu(id));
		gui.PopId();
		area.CutTop(4);
	}

	void Editor::InspectType(Rect& area, const TypeDesc& type, const EntityIds& ids, const std::vector<const EntityRecord*>& records)
	{
		std::vector<ValueObject> values;
		const bool live = playing && spawner && ids.front() != 0 && !PlaysAnother();

		if (live)
		{
			for (std::size_t i = 0; i < ids.size() && i < 64; ++i)
			{
				std::optional<ValueObject> running = spawner->ReadLive(ids[i], type.Name);
				values.push_back(running ? std::move(*running) : GetShownFields(type, *records[i]));
			}
		}
		else
		{
			values = GetShownValues(type, ids, records);
		}

		if (live && !spawner->ReadLive(ids.front(), type.Name))
		{
			gui.Text("Not there any more", area.CutTop(Row), Style::TextFaint);
			return;
		}

		if (playing && !live)
		{
			// Settings, or another scene plays: shown, but they belong to the file.
			gui.Text("Stop to change these.", area.CutTop(Row), Style::TextFaint);
			return;
		}

		const auto edit = Fields(area, type, values);

		if (!edit)
		{
			return;
		}

		if (edit->Result.Changed)
		{
			Defer(
				[this, ids, name = type.Name, field = edit->Field, value = edit->New, part = edit->Part, live]
				{
					const TypeDesc* known = types.Find(name);

					if (!known)
					{
						return;
					}

					// Each keeps its own other parts when one number of a vector was changed.
					const auto resultFor = [&](std::uint64_t id) -> std::optional<Value>
					{
						if (part < 0)
						{
							return value;
						}

						const EntityRecord* record = session.GetDocument().Find(id);
						const auto own = live ? spawner->ReadLive(id, name) : record ? std::optional(GetShownFields(*known, *record)) : std::nullopt;
						const Value* old = own ? FindField(*own, field) : nullptr;
						return old ? std::optional(WithPart(*old, part, value.AsVector()[static_cast<std::size_t>(part)])) : std::nullopt;
					};

					if (live)
					{
						for (std::size_t i = 0; spawner && i < ids.size(); ++i)
						{
							if (auto result = resultFor(ids[i]))
							{
								spawner->WriteLive(ids[i], name, { { field, std::move(*result) } });
							}
						}

						return;
					}

					if (ids.size() == 1)
					{
						if (auto result = resultFor(ids.front()))
						{
							SetComponentField(session, types, ids, name, field, *result, true);
						}

						return;
					}

					std::string key = name + "." + field;

					for (const std::uint64_t id : ids)
					{
						key += "/" + std::to_string(id);
					}

					const EditScope scope(session, "Change " + Engine::MakeLabel(field) + " of " + std::to_string(ids.size()) + " entities", key);

					for (const std::uint64_t id : ids)
					{
						if (auto result = resultFor(id))
						{
							SetComponentField(session, types, std::array{ id }, name, field, *result, false);
						}
					}
				});
		}

		if (edit->Result.Committed && !live)
		{
			Defer([this] { session.Seal(); });
		}
	}

	void Editor::AddComponentButton(Rect& area, const EntityIds& ids, const std::vector<const EntityRecord*>& records)
	{
		area.CutTop(8);
		const Rect button = area.CutTop(26).Center(std::min(200.0f, area.W), 24);

		if (gui.Button("Add Component", button))
		{
			gui.OpenPopup("AddComponent", button);
			componentFilter.clear();
			choiceFresh = true;
		}

		if (!gui.IsPopupOpen("AddComponent"))
		{
			return;
		}

		std::map<std::string, std::vector<const TypeDesc*>> groups;
		std::size_t rowCount = 0;

		for (const auto& type : types.GetTypes())
		{
			const bool fits = (type->Kind == TypeCategory::Component || type->Kind == TypeCategory::Behavior) && !type->Options.Hidden;
			const bool there = std::all_of(records.begin(), records.end(),
				[&](const EntityRecord* record)
				{
					return record->Find(type->Name) != nullptr;
				});

			if (fits && !there && Contains(type->GetLabel(), componentFilter))
			{
				auto& group = groups[!type->Module.empty() ? project->Name : type->Options.Category.empty() ? std::string("Behaviours") : type->Options.Category];
				rowCount += group.empty() ? 2 : 1;
				group.push_back(type.get());
			}
		}

		const float total = static_cast<float>(rowCount) * 22.0f;

		if (auto popup = gui.BeginPopup("AddComponent", 250, std::clamp(total, 22.0f, 330.0f) + 40))
		{
			gui.PushId("AddComponent");

			if (std::exchange(choiceFresh, false))
			{
				gui.FocusText("Search");
			}

			gui.LiveTextField("Search", popup->CutTop(24).Inset(1, 1), componentFilter, "Search", Icon::Search);
			popup->CutTop(4);
			Rect rows = gui.BeginScroll("List", *popup, total);
			const TypeDesc* only = rowCount == 2 ? groups.begin()->second.front() : nullptr;
			const TypeDesc* chosen = only && gui.KeyPressed(Swim::Platform::KeyCode::Enter) ? only : nullptr;

			for (const auto& [group, members] : groups)
			{
				gui.Text(group, rows.CutTop(22).Inset(6, 0), Style::TextFaint, Align::Left, Style::SmallSize);

				for (const TypeDesc* type : members)
				{
					Rect row = rows.CutTop(22);
					const Interaction it = gui.Interact(type->Name, row);

					if (it.Hovered)
					{
						gui.Fill(row, Style::Accent, 2.0f);
					}

					gui.Tooltip(row, type->Options.Tooltip);
					row = row.Inset(10, 0);
					gui.DrawIcon(TypeIcon(*type), row.CutLeft(16), it.Hovered ? Style::TextStrong : Style::AccentBright, 14.0f);
					row.CutLeft(6);
					gui.Text(type->GetLabel(), row, it.Hovered ? Style::TextStrong : Style::Text);
					chosen = it.Clicked ? type : chosen;
				}
			}

			gui.EndScroll(total);

			if (chosen)
			{
				Defer([this, ids, name = chosen->Name] { AddComponent(session, types, ids, name); });
				gui.ClosePopup();
			}

			gui.PopId();
			gui.EndPopup();
		}
	}

	float Editor::InspectAsset(Rect area)
	{
		const float top = area.Y;
		const Asset* asset = FindAsset(selectedAsset);

		if (!asset)
		{
			gui.Text("The file is not there any more.", area.CutTop(28), Style::TextDim);
			return area.Y - top;
		}

		Rect head = area.CutTop(28);
		const bool isMaterial = asset->Extension == Engine::MaterialExtension;
		const TypeDesc* known = GetAssetType(asset->Path);
		const bool isData = asset->Extension == Engine::DataExtension;
		gui.DrawIcon(isMaterial ? Icon::Material : asset->IsFolder ? Icon::Folder : asset->Extension == Engine::SceneExtension ? Icon::Scene : isData ? Icon::Data : Icon::File,
			head.CutLeft(24), Style::Accent, 24.0f);
		head.CutLeft(8);
		gui.Text(FileStem(asset->Path), head, Style::TextStrong, Align::Left, 14.0f, Font::Bold);
		gui.Text(asset->Path, area.CutTop(18), Style::TextDim, Align::Left, Style::SmallSize);
		area.CutTop(6);

		if (isData && !known)
		{
			const std::string name = GetDataTypeName(asset->Path);
			area.CutTop(gui.TextBlock(name.empty() ? std::string("It does not say what type it is of, or cannot be read.")
										 : "It is a " + name + ". No code that is loaded has this type: build the game's code. The file is kept as it is.", area, Style::TextDim) + 4);
			return area.Y - top;
		}

		if (!known || !asset->Path.starts_with("Assets/"))
		{
			const bool seen = !asset->IsFolder && thumbnails.Inspect(area, asset->Path);

			if (!asset->IsFolder && !plugins.InspectAsset(asset->Path, asset->Extension, gui, area))
			{
				std::error_code code;
				const auto size = std::filesystem::file_size(project->Resolve(asset->Path), code);
				gui.Text(code ? std::string() : std::to_string((size + 1023) / 1024) + " KB", area.CutTop(20), Style::TextDim, Align::Left, seen ? Style::SmallSize : Style::FontSize);
			}

			return area.Y - top;
		}

		const std::string path = asset->Path.substr(7);
		const TypeDesc& type = *known;
		std::string error;
		ValueObject onDisk;

		if (const ValueObject* edited = session.FindAsset(path))
		{
			onDisk = *edited;
		}
		else if (auto loaded = content.LoadFields(path, &error))
		{
			onDisk = std::move(*loaded);
		}
		else
		{
			area.CutTop(gui.TextBlock("It cannot be read: " + error, area, Style::Danger) + 4);
			return area.Y - top;
		}

		if (isData)
		{
			std::vector<std::string> problems;
			UpgradeData(type, onDisk);
			CheckFields(type, onDisk, path, false, problems);

			for (const std::string& problem : problems)
			{
				area.CutTop(gui.TextBlock(problem, area, Style::Warning, Style::SmallSize) + 2);
			}
		}

		ValueObject fields = type.GetDefaults();

		for (const Engine::ValueField& field : onDisk)
		{
			SetField(fields, field.Name, field.Item);
		}

		// What is being changed, as it looks.
		if (isMaterial)
		{
			thumbnails.Inspect(area, asset->Path, &fields);
		}
		else
		{
			gui.Text(type.GetLabel(), area.CutTop(20), Style::AccentBright);
			area.CutTop(4);
		}

		gui.PushId(type.Name);

		if (playing && !isData)
		{
			gui.Text("Stop to change it.", area.CutTop(Row), Style::TextFaint);
		}
		else if (const auto edit = Fields(area, type, std::span(&fields, 1)))
		{
			if (edit->Result.Changed)
			{
				Defer(
					[this, path, onDisk, field = edit->Field, value = edit->New]
					{
						const EditScope scope(session, "Change " + Engine::MakeLabel(field) + " of " + FileStem(path), "Asset." + path + "." + field);
						const ValueObject* now = session.FindAsset(path);
						ValueObject next = now ? *now : onDisk;
						SetField(next, field, value);
						session.PutAsset(path, onDisk, std::move(next));
					});
			}

			if (edit->Result.Committed)
			{
				Defer([this] { session.Seal(); });
			}
		}

		if (!playing)
		{
			plugins.Inspect(type.Name, gui, area, {});
		}

		gui.PopId();
		return area.Y - top;
	}

} // namespace SwimEditor
