#include "Editor/App/Editor.h"

#include "Editor/Core/EditOperations.h"
#include "Engine/Components/UiElements.h"
#include "Engine/Runtime/SceneUi.h"
#include "Engine/Runtime/UiLibrary.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Runtime/UiView.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/SceneFile/SceneFile.h"
#include "Engine/SwimEngine.h"

#include <algorithm>
#include <cmath>
#include <set>

// Interfaces made of entities (Engine/Components/UiElements.h) in the view: what is under the
// pointer, frames, handles to move and size, how they fit other screens, their movements.
namespace SwimEditor
{

	using Engine::EntityRecord;
	using Engine::Value;
	using Swim::Platform::KeyCode;

	namespace
	{

		constexpr const char* ElementType = "UI Element";
		constexpr const char* ScreenType = "UI Screen";

		struct Aspect
		{
			const char* Name;
			float Ratio; // 0: the panel's own.
		};

		constexpr std::array<Aspect, 6> Aspects{ { { "Fit", 0.0f }, { "16:9", 16.0f / 9.0f }, { "21:9", 21.0f / 9.0f }, { "16:10", 1.6f }, { "4:3", 4.0f / 3.0f },
			{ "9:16", 9.0f / 16.0f } } };

		std::array<float, 4> Numbers(const EntityRecord& record, const char* field)
		{
			const auto* element = record.Find(ElementType);
			const Value* value = element ? Engine::FindField(element->Fields, field) : nullptr;
			return value ? value->AsVector({ 0, 0, 0, 0 }) : std::array<float, 4>{ 0, 0, 0, 0 };
		}

		std::string Word(const EntityRecord& record, const char* field, const char* fallback)
		{
			const auto* element = record.Find(ElementType);
			const Value* value = element ? Engine::FindField(element->Fields, field) : nullptr;
			return value ? value->AsString() : fallback;
		}

		float Whole(float value) { return std::round(value * 2.0f) / 2.0f; }

	} // namespace

	bool Editor::IsUiStage() const
	{
		if (!shownAsset.empty() || !scenePath.ends_with(Engine::PrefabExtension))
		{
			return false;
		}

		const auto top = session.GetDocument().GetChildren(0);
		const EntityRecord* root = top.empty() ? nullptr : session.GetDocument().Find(top.front());
		return root && (root->Find(ScreenType) || root->Find(ElementType));
	}

	// The part of the view the interface fills: all of it, or as wide as another screen would be.
	Rect Editor::GetUiArea() const
	{
		const float ratio = playing || !IsUiStage() ? 0.0f : Aspects[static_cast<std::size_t>(uiAspect)].Ratio;

		if (ratio <= 0.0f || sceneArea.W < 1.0f || sceneArea.H < 1.0f)
		{
			return sceneArea;
		}

		const Rect room = sceneArea.Inset(12, 12);
		const float width = std::min(room.W, room.H * ratio);
		return room.Center(width, width / ratio);
	}

	void Editor::SetUiOptions()
	{
		if (!scene || playing)
		{
			return;
		}

		auto& options = scene->GetRegistry().ctx().emplace<Engine::SceneUiOptions>();
		options.Visible = settings.ShowUi || IsUiStage();
		options.Interactive = false; // A click chooses the button, it does not press it.
		options.Looping = animated;
		options.Document = &session.GetDocument();
		options.Types = &types;
		options.Revision = session.GetRevision();

		if (const auto* render = scene->GetRenderServices(); render && render->Settings && IsUiStage())
		{
			// Behind an interface by itself: dark and even, as most of what it will lie over.
			render->Settings->SkyBackground = false;
			render->Settings->ClearColor = { 0.02f, 0.023f, 0.03f };
		}
	}

	Engine::UiView* Editor::GetUiOf(std::uint64_t id, Swim::UI::UiNodeId& node)
	{
		if (!scene)
		{
			return nullptr;
		}

		for (const entt::entity entity : Engine::GetSceneUis(*scene))
		{
			Engine::UiView* shown = Engine::GetSceneUi(*scene, entity);

			if (shown && (node = shown->FindPart(id)))
			{
				return shown;
			}
		}

		return nullptr;
	}

	std::optional<Rect> Editor::GetUiRect(std::uint64_t id)
	{
		Swim::UI::UiNodeId node;
		const Engine::UiView* shown = GetUiOf(id, node);

		if (!shown || shown->GetParts().Screen.Space != Engine::UiSpace::Screen)
		{
			return std::nullopt;
		}

		const auto& document = shown->GetDocument();
		const float scale = document.GetDpiScale() / interfaceScale;
		const auto bounds = document.GetBounds(node);
		const Rect area = GetUiArea();
		return Rect{ area.X + bounds.X * scale, area.Y + bounds.Y * scale, bounds.Width * scale, bounds.Height * scale };
	}

	std::uint64_t Editor::PickUi(Point at)
	{
		std::uint64_t found = 0;

		if (!scene)
		{
			return found;
		}

		for (const entt::entity entity : Engine::GetSceneUis(*scene))
		{
			const Engine::UiView* shown = Engine::GetSceneUi(*scene, entity);

			for (const Engine::UiPart& part : shown ? shown->GetParts().Items : std::vector<Engine::UiPart>())
			{
				// The last one drawn is the one seen. The whole screen is chosen in the list.
				if (const auto rect = part.Element.Visible ? GetUiRect(part.Id) : std::nullopt; rect && rect->Contains(at))
				{
					found = part.Id;
				}
			}
		}

		return found;
	}

	// Which edges a drag moves: -1 the left or upper one, 1 the right or lower one, 0 0 all of it.
	void Editor::ChangeUi(std::uint64_t id, Point move, int sideX, int sideY, const std::string& key)
	{
		const EntityRecord* before = session.GetDocument().Find(id);
		Swim::UI::UiNodeId node;
		const Engine::UiView* shown = GetUiOf(id, node);

		if (!before || !before->Find(ElementType) || !shown)
		{
			return;
		}

		EntityRecord record = *before;
		auto& fields = record.Find(ElementType)->Fields;
		const auto bounds = shown->GetDocument().GetBounds(node);
		const auto anchorMin = Numbers(record, "AnchorMin");
		const auto anchorMax = Numbers(record, "AnchorMax");
		const auto pivot = Numbers(record, "Pivot");
		auto offset = Numbers(record, "Offset");
		auto margin = Numbers(record, "Margin");
		const bool anchored = Word(record, "Placement", "Anchored") != "InLine";
		const std::array<float, 2> by{ move.X, move.Y };
		const std::array<float, 2> size{ bounds.Width, bounds.Height };
		const std::array<int, 2> side{ sideX, sideY };

		for (std::size_t axis = 0; axis < 2; ++axis)
		{
			const bool stretched = anchored && anchorMin[axis] != anchorMax[axis];
			const bool whole = sideX == 0 && sideY == 0;

			if (by[axis] == 0.0f || (!whole && side[axis] == 0))
			{
				continue;
			}

			if (stretched)
			{
				// Its edges are the parent's: what is between them changes.
				margin[axis] = Whole(margin[axis] + (whole || side[axis] < 0 ? by[axis] : 0.0f));
				margin[axis + 2] = Whole(margin[axis + 2] - (whole || side[axis] > 0 ? by[axis] : 0.0f));
				continue;
			}

			if (whole)
			{
				(anchored ? offset[axis] : margin[axis]) = Whole((anchored ? offset[axis] : margin[axis]) + by[axis]);
				continue;
			}

			const float next = std::max(1.0f, Whole(size[axis] + by[axis] * static_cast<float>(side[axis])));
			const float grown = next - size[axis];
			SetField(fields, axis == 0 ? "WidthFit" : "HeightFit", Value::MakeEnum("Pixels"));
			SetField(fields, axis == 0 ? "Width" : "Height", Value::MakeFloat(next));

			if (anchored)
			{
				// The edge across from it stays where it is.
				offset[axis] += side[axis] > 0 ? pivot[axis] * grown : -(1.0f - pivot[axis]) * grown;
			}
		}

		SetField(fields, "Offset", Value::MakeVec2(offset[0], offset[1]));
		SetField(fields, "Margin", Value::MakeVec4(margin[0], margin[1], margin[2], margin[3]));
		const EditScope scope(session, (sideX == 0 && sideY == 0 ? "Move " : "Resize ") + record.Name, key);
		session.Put(std::move(record));
	}

	// Frames and handles over the picture. True: the pointer is theirs, not the scene's.
	bool Editor::UseUi(const Interaction& it)
	{
		const bool stage = IsUiStage();

		if (playing || (!stage && !settings.ShowUi))
		{
			uiDrag.reset();
			return false;
		}

		const Rect area = GetUiArea();

		if (stage)
		{
			if (uiAspect != 0)
			{
				gui.Box({ area.X - 1, area.Y - 1, area.W + 2, area.H + 2 }, Color{ 0, 0, 0, 0 }, Style::BorderStrong);
			}

			if (const std::uint64_t over = it.Hovered && !uiDrag ? PickUi(gui.GetMouse()) : 0; over != 0)
			{
				if (const auto rect = GetUiRect(over))
				{
					gui.Box(*rect, Color{ 0, 0, 0, 0 }, WithAlpha(Style::Accent, 0.6f));
				}
			}
		}

		for (const std::uint64_t id : selection)
		{
			if (const auto rect = GetUiRect(id))
			{
				gui.Box(*rect, Color{ 0, 0, 0, 0 }, Style::Accent, 0.0f, selection.size() == 1 ? 1.5f : 1.0f);
			}
		}

		const std::uint64_t one = selection.size() == 1 ? selection.front() : 0;
		const auto frame = one != 0 ? GetUiRect(one) : std::nullopt;
		std::optional<std::pair<int, int>> handle;

		if (frame)
		{
			for (int y = -1; y <= 1; ++y)
			{
				for (int x = -1; x <= 1; ++x)
				{
					if (x == 0 && y == 0)
					{
						continue;
					}

					const Point at{ frame->X + frame->W * 0.5f * static_cast<float>(x + 1), frame->Y + frame->H * 0.5f * static_cast<float>(y + 1) };
					const Rect dot{ at.X - 3.5f, at.Y - 3.5f, 7, 7 };
					const bool over = !uiDrag && it.Hovered && Rect{ at.X - 6, at.Y - 6, 12, 12 }.Contains(gui.GetMouse());
					gui.Box(dot, over ? Style::AccentBright : Style::Window, Style::AccentBright, 1.5f);

					if (over)
					{
						handle = std::pair(x, y);
					}
				}
			}

			if (const auto sides = uiDrag ? std::optional(std::pair(uiDrag->SideX, uiDrag->SideY)) : handle; sides && (sides->first != 0 || sides->second != 0))
			{
				using Shape = Swim::Platform::CursorShape;
				gui.SetCursor(sides->first == 0 ? Shape::ResizeVertical : sides->second == 0 ? Shape::ResizeHorizontal : Shape::Move);
			}
		}

		if (it.Pressed && !gui.IsAlt())
		{
			if (handle)
			{
				uiDrag = UiDrag{ one, handle->first, handle->second, gui.GetMouse() };
				return true;
			}

			if (frame && frame->Contains(gui.GetMouse()) && !(stage && session.GetDocument().Find(one)->Parent == 0))
			{
				uiDrag = UiDrag{ one, 0, 0, gui.GetMouse() };
				uiDrag->Waits = true; // A click may mean what is under the pointer instead.
				return true;
			}
		}

		if (uiDrag)
		{
			Swim::UI::UiNodeId node;
			const Engine::UiView* shown = GetUiOf(uiDrag->Id, node);

			if (gui.KeyPressed(KeyCode::Escape) || !shown)
			{
				uiDrag.reset();
				Defer([this] { session.Abandon("ui"); });
				return true;
			}

			const Point mouse = gui.GetMouse();

			if (uiDrag->Waits && std::abs(mouse.X - uiDrag->From.X) + std::abs(mouse.Y - uiDrag->From.Y) > 3.0f)
			{
				uiDrag->Waits = false;
			}

			if (!uiDrag->Waits)
			{
				const float scale = interfaceScale / std::max(0.01f, shown->GetDocument().GetDpiScale());
				Point by{ (mouse.X - uiDrag->From.X) * scale, (mouse.Y - uiDrag->From.Y) * scale };
				by = { Whole(by.X), Whole(by.Y) };

				if (gui.IsShift() && uiDrag->SideX == 0 && uiDrag->SideY == 0)
				{
					(std::abs(by.X) > std::abs(by.Y) ? by.Y : by.X) = 0.0f; // Along one axis.
				}

				if (by.X != uiDrag->Done.X || by.Y != uiDrag->Done.Y)
				{
					const Point step{ by.X - uiDrag->Done.X, by.Y - uiDrag->Done.Y };
					uiDrag->Done = by;
					Defer([this, id = uiDrag->Id, step, x = uiDrag->SideX, y = uiDrag->SideY] { ChangeUi(id, step, x, y, "ui"); });
				}
			}

			if (it.Released || !gui.IsMouseDown())
			{
				const bool click = uiDrag->Waits;
				uiDrag.reset();

				if (click)
				{
					const std::uint64_t id = PickUi(mouse);
					Select(id != 0 ? EntityIds{ id } : EntityIds());
					revealEntity = id;
				}
				else
				{
					Defer([this] { session.Seal(); });
				}
			}

			return true;
		}

		if (!stage)
		{
			return false; // Clicks are for the scene behind it; elements are chosen in the list.
		}

		if (it.Clicked)
		{
			std::uint64_t id = PickUi(gui.GetMouse());

			if (gui.IsAlt() && id != 0)
			{
				id = session.GetDocument().Find(id)->Parent; // What it lies in.
			}

			if (EntityIds next = selection; gui.IsShift() || gui.IsControl())
			{
				const auto found = std::find(next.begin(), next.end(), id);
				found != next.end() ? (void)next.erase(found) : id != 0 ? next.push_back(id) : (void)0;
				Select(std::move(next));
			}
			else
			{
				Select(id != 0 ? EntityIds{ id } : EntityIds());
			}

			revealEntity = id;
		}

		if (!selection.empty() && gui.IsHovered(sceneArea) && !gui.WantsText())
		{
			for (const auto& [key, step] : { std::pair(KeyCode::Left, Point{ -1, 0 }), std::pair(KeyCode::Right, Point{ 1, 0 }), std::pair(KeyCode::Up, Point{ 0, -1 }),
					 std::pair(KeyCode::Down, Point{ 0, 1 }) })
			{
				const bool far = gui.IsShift();

				if (gui.Shortcut(key, false, far))
				{
					Defer(
						[this, step, far]
						{
							const EditScope scope(session, "Move", "ui nudge");

							for (const std::uint64_t id : selection)
							{
								ChangeUi(id, { step.X * (far ? 10.0f : 1.0f), step.Y * (far ? 10.0f : 1.0f) }, 0, 0, "ui nudge");
							}
						});
				}
			}
		}

		return true;
	}

	void Editor::PlayUi(const std::string& cue)
	{
		if (!scene)
		{
			return;
		}

		for (const entt::entity entity : Engine::GetSceneUis(*scene))
		{
			if (Engine::UiView* shown = Engine::GetSceneUi(*scene, entity))
			{
				if (cue == "Enter")
				{
					shown->Show();
				}
				else if (cue == "Exit")
				{
					shown->Hide([shown] { shown->Show(); }); // And back, to go on editing.
				}
				else
				{
					shown->Play(cue);
				}
			}
		}
	}

	std::vector<Gui::MenuItem> Editor::MakeAspectMenu()
	{
		std::vector<Gui::MenuItem> items;

		for (std::size_t i = 0; i < Aspects.size(); ++i)
		{
			items.push_back({ .Label = Aspects[i].Name, .Checked = uiAspect == static_cast<int>(i), .Action = [this, i] { uiAspect = static_cast<int>(i); } });
		}

		return items;
	}

	std::vector<Gui::MenuItem> Editor::MakeMotionMenu()
	{
		std::set<std::string> cues;
		bool enters = false;
		bool leaves = false;

		for (const EntityRecord& record : session.GetDocument().GetEntities())
		{
			enters = enters || record.Find("UI Enter");
			leaves = leaves || record.Find("UI Exit");

			if (const auto* cue = record.Find("UI Cue"))
			{
				const Value* name = Engine::FindField(cue->Fields, "Cue");
				cues.insert(name ? name->AsString() : std::string("Punch"));
			}
		}

		const auto play = [this](std::string cue) { return [this, cue = std::move(cue)] { Defer([this, cue] { PlayUi(cue); }); }; };
		std::vector<Gui::MenuItem> items{ { .Label = "Enter", .Enabled = enters, .Symbol = Icon::Play, .Action = play("Enter") },
			{ .Label = "Exit", .Enabled = leaves, .Symbol = Icon::Play, .Action = play("Exit") } };

		for (const std::string& cue : cues)
		{
			items.push_back({ .Label = cue, .Symbol = Icon::Play, .Action = play(cue) });
		}

		return items;
	}

	const char* Editor::GetAspectName() const { return Aspects[static_cast<std::size_t>(uiAspect)].Name; }

	// --- New ones ----------------------------------------------------------------------

	EntityRecord Editor::MakeUi(const std::string& kind) const
	{
		EntityRecord record = MakeEntity(kind, {});
		const auto add = [&](const char* type, std::vector<std::pair<const char*, Value>> fields)
		{
			record.Components.push_back(MakeComponent(*types.Find(type)));

			for (auto& [field, value] : fields)
			{
				SetField(record.Components.back().Fields, field, value);
			}
		};
		const Value middle = Value::MakeVec2(0.5f, 0.5f);

		if (kind == "Screen")
		{
			add(ScreenType, {});
			add(ElementType, { { "AnchorMax", Value::MakeVec2(1.0f, 1.0f) } });
			return record;
		}

		const bool text = kind == "Text";
		add(ElementType, { { "AnchorMin", middle }, { "AnchorMax", middle }, { "Pivot", middle } });
		auto& fields = record.Components.back().Fields;

		if (!text)
		{
			SetField(fields, "WidthFit", Value::MakeEnum("Pixels"));
			SetField(fields, "HeightFit", Value::MakeEnum("Pixels"));
			SetField(fields, "Width", Value::MakeFloat(kind == "Panel" ? 480.0 : kind == "Bar" ? 360.0 : 240.0));
			SetField(fields, "Height", Value::MakeFloat(kind == "Panel" ? 320.0 : kind == "Bar" ? 14.0 : kind == "Picture" ? 240.0 : 56.0));
		}

		if (kind == "Panel" || kind == "Button" || kind == "Bar")
		{
			SetField(fields, "Background", kind == "Button" ? Value::MakeColor(0.02f, 0.16f, 0.6f, 1.0f) : Value::MakeColor(0.01f, 0.012f, 0.02f, 0.85f));
			SetField(fields, "CornerRadius", Value::MakeFloat(kind == "Bar" ? 7.0 : 8.0));
		}

		if (text || kind == "Button")
		{
			if (!text)
			{
				SetField(fields, "Padding", Value::MakeVec4(16.0f, 12.0f, 16.0f, 12.0f));
			}

			add("UI Text", { { "Text", Value::MakeString(text ? "Text" : "Button") }, { "Align", Value::MakeEnum("Center") }, { "Size", Value::MakeFloat(text ? 32.0 : 24.0) } });
		}

		if (kind == "Picture")
		{
			add("UI Picture", {});
		}

		if (kind == "Button")
		{
			add("UI Button", {});
			add("UI Looks", { { "HoverBackground", Value::MakeColor(0.04f, 0.3f, 1.0f, 1.0f) }, { "Press", Value::MakeBool(true) },
								{ "PressBackground", Value::MakeColor(0.01f, 0.1f, 0.4f, 1.0f) }, { "Focus", Value::MakeBool(true) },
								{ "FocusBackground", Value::MakeColor(0.04f, 0.3f, 1.0f, 1.0f) } });
		}
		else if (kind == "Bar")
		{
			add("UI Button", { { "Kind", Value::MakeEnum("Bar") }, { "Value", Value::MakeFloat(0.6) } });
		}

		return record;
	}

	std::uint64_t Editor::CreateUi(const std::string& kind, std::uint64_t parent)
	{
		if (!CanEdit())
		{
			return 0;
		}

		const EditScope scope(session, "Create " + kind);
		const auto& document = session.GetDocument();
		const auto isUi = [&](std::uint64_t id)
		{
			const EntityRecord* record = document.Find(id);
			return id != 0 && record && (record->Find(ElementType) || record->Find(ScreenType));
		};

		// In what is chosen, else on a screen: one that is there, or a new one.
		if (parent == 0 && selection.size() == 1 && isUi(selection.front()))
		{
			parent = selection.front();
		}

		if (kind != "Screen" && !isUi(parent))
		{
			const auto found = std::find_if(document.GetEntities().begin(), document.GetEntities().end(), [](const EntityRecord& record) { return record.Find(ScreenType) != nullptr; });

			if (found != document.GetEntities().end())
			{
				parent = found->Id;
			}
			else
			{
				parent = Create(MakeUi("Screen"), parent);
			}
		}

		EntityRecord made = MakeUi(kind);

		// A row or a column says where things are.
		if (const EntityRecord* in = document.Find(parent); in && in->Find(ElementType) && Word(*in, "Flow", "Overlay") != "Overlay" && kind != "Screen")
		{
			SetField(made.Find(ElementType)->Fields, "Placement", Value::MakeEnum("InLine"));
		}

		const std::uint64_t id = Create(std::move(made), parent);

		if (kind == "Bar")
		{
			EntityRecord fill = MakeUi("Panel");
			fill.Name = "Fill";
			auto& fields = fill.Find(ElementType)->Fields;
			SetField(fields, "AnchorMin", Value::MakeVec2(0.0f, 0.0f));
			SetField(fields, "AnchorMax", Value::MakeVec2(0.0f, 0.0f));
			SetField(fields, "Pivot", Value::MakeVec2(0.0f, 0.0f));
			SetField(fields, "HeightFit", Value::MakeEnum("Share"));
			SetField(fields, "Height", Value::MakeFloat(100.0));
			SetField(fields, "Background", Value::MakeColor(0.04f, 0.3f, 1.0f, 1.0f));
			SetField(fields, "CornerRadius", Value::MakeFloat(7.0));
			AddEntity(session, std::move(fill), id);
		}

		return id;
	}

	// A prefab file with an empty screen, opened by itself.
	bool Editor::CreateUiPrefab()
	{
		const std::string folder = assetFolder.starts_with("Assets") ? assetFolder : std::string("Assets");
		const std::string path = NewFileName(folder, "New UI", Engine::PrefabExtension);
		Engine::SceneDocument document;
		EntityRecord screen = MakeUi("Screen");
		screen.Id = document.NewId();
		screen.Name = "UI";
		document.Name = "UI";
		document.Insert(std::move(screen));
		std::string error;

		if (!Engine::SaveSceneFile(project->Resolve(path), document, &error))
		{
			Say("Not made: " + error, LogLevel::Error);
			return false;
		}

		ScanAssets();
		SelectAsset(path);
		OpenStage(path);
		return true;
	}

} // namespace SwimEditor
