#include "Engine/Runtime/UiParts.h"

#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"

#include <algorithm>
#include <array>
#include <unordered_map>
#include <unordered_map>
#include <unordered_set>

namespace Engine
{

	namespace
	{

		constexpr const char* ScreenType = "UI Screen";
		constexpr const char* ElementType = "UI Element";
		constexpr const char* LabelType = "UI Text";
		constexpr const char* PictureType = "UI Picture";
		constexpr const char* ButtonType = "UI Button";
		constexpr const char* LooksType = "UI Looks";
		constexpr const char* EnterType = "UI Enter";
		constexpr const char* ExitType = "UI Exit";
		constexpr const char* CueType = "UI Cue";
		constexpr const char* LoopType = "UI Loop";

		template <typename T> bool ReadInto(const EntityRecord& record, const TypeRegistry& types, const char* name, T& object)
		{
			const ComponentRecord* component = record.Find(name);
			const TypeDesc* type = component ? types.Find(name) : nullptr;

			if (!type)
			{
				return false;
			}

			type->Write(&object, component->Fields);
			return true;
		}

		template <typename T> void ReadInto(const EntityRecord& record, const TypeRegistry& types, const char* name, std::optional<T>& object)
		{
			T read;
			object = ReadInto(record, types, name, read) ? std::optional<T>(std::move(read)) : std::nullopt;
		}

		template <typename T> void Copy(const entt::registry& registry, entt::entity entity, std::optional<T>& object)
		{
			const T* found = registry.try_get<T>(entity);
			object = found ? std::optional<T>(*found) : std::nullopt;
		}

	} // namespace

	const UiPart* UiParts::Find(std::uint64_t id) const
	{
		const auto found = id == 0 ? Items.end() : std::find_if(Items.begin(), Items.end(), [id](const UiPart& part) { return part.Id == id; });
		return found == Items.end() ? nullptr : &*found;
	}

	UiParts UiParts::Take(std::uint64_t id) const
	{
		UiParts taken;
		taken.Screen = Screen;
		std::unordered_set<std::uint64_t> in;

		for (const UiPart& part : Items)
		{
			if (part.Id != id && !in.contains(part.Parent))
			{
				continue;
			}

			in.insert(part.Id);
			taken.Items.push_back(part);

			if (part.Id == id)
			{
				taken.Items.back().Parent = 0;
			}
		}

		return taken;
	}

	UiParts ReadUiParts(const SceneDocument& document, const TypeRegistry& types, std::uint64_t root)
	{
		UiParts parts;
		// Once through the entities: asking each for its children would go through all of them each time.
		std::unordered_map<std::uint64_t, std::vector<const EntityRecord*>> children;

		for (const EntityRecord& record : document.GetEntities())
		{
			children[record.Parent].push_back(&record);
		}

		const auto add = [&](const auto& self, const EntityRecord& record, std::uint64_t parent) -> void
		{
			if (!record.Enabled || (record.Id != root && record.Find(ScreenType)))
			{
				return;
			}

			UiPart part;

			if (ReadInto(record, types, ElementType, part.Element))
			{
				part.Id = record.Id;
				part.Parent = parent;
				part.Name = record.Name;
				ReadInto(record, types, LabelType, part.Label);
				ReadInto(record, types, PictureType, part.Picture);
				ReadInto(record, types, ButtonType, part.Button);
				ReadInto(record, types, LooksType, part.Looks);
				ReadInto(record, types, EnterType, part.Enter);
				ReadInto(record, types, ExitType, part.Exit);
				ReadInto(record, types, CueType, part.Cue);
				ReadInto(record, types, LoopType, part.Loop);
				parent = part.Id;
				parts.Items.push_back(std::move(part));
			}

			if (const auto under = children.find(record.Id); under != children.end())
			{
				for (const EntityRecord* child : under->second)
				{
					self(self, *child, parent);
				}
			}
		};

		if (const EntityRecord* record = document.Find(root); record && root != 0)
		{
			ReadInto(*record, types, ScreenType, parts.Screen);
			add(add, *record, 0);
		}

		return parts;
	}

	UiParts ReadUiParts(Scene& scene, entt::entity root)
	{
		UiParts parts;
		auto& registry = scene.GetRegistry();

		if (const UiScreen* screen = registry.try_get<UiScreen>(root))
		{
			parts.Screen = *screen;
		}

		const auto add = [&](const auto& self, entt::entity entity, std::uint64_t parent) -> void
		{
			if (!scene.IsValid(entity) || (entity != root && registry.all_of<UiScreen>(entity)))
			{
				return;
			}

			if (const UiElement* element = registry.try_get<UiElement>(entity))
			{
				UiPart part;
				const std::uint64_t id = scene.GetSerializedEntityId(entity).Value;
				// What code made has no number of a file; its own cannot meet one of those.
				part.Id = id != 0 ? id : (std::uint64_t{ 1 } << 63) | static_cast<std::uint64_t>(entt::to_integral(entity));
				part.Parent = parent;
				part.Name = scene.GetEntityName(entity);
				part.Element = *element;
				Copy(registry, entity, part.Label);
				Copy(registry, entity, part.Picture);
				Copy(registry, entity, part.Button);
				Copy(registry, entity, part.Looks);
				Copy(registry, entity, part.Enter);
				Copy(registry, entity, part.Exit);
				Copy(registry, entity, part.Cue);
				Copy(registry, entity, part.Loop);
				parent = part.Id;
				parts.Items.push_back(std::move(part));
			}

			if (const auto* under = scene.GetChildren(entity))
			{
				for (const entt::entity child : *under)
				{
					self(self, child, parent);
				}
			}
		};
		add(add, root, 0);
		return parts;
	}

	bool IsUiType(std::string_view type)
	{
		constexpr std::array<std::string_view, 10> all{ ScreenType, ElementType, LabelType, PictureType, ButtonType, LooksType, EnterType, ExitType, CueType,
			LoopType };
		return std::find(all.begin(), all.end(), type) != all.end();
	}

	namespace
	{

		template <typename T> void MotionFields(TypeBuilder<T>& type)
		{
			type.Field("Offset", &T::Offset, { .Tooltip = "How far from its place.", .Step = 1.0 })
				.Field("Scale", &T::Scale, { .Tooltip = "Times its own size.", .Min = 0.0, .Max = 100.0, .Step = 0.01 })
				.Field("Opacity", &T::Opacity, { .Tooltip = "Times its own.", .Min = 0.0, .Max = 1.0, .Flags = FieldFlags::Slider })
				.Field("Seconds", &T::Seconds, { .Min = 0.0, .Max = 60.0, .Step = 0.01 })
				.Field("Delay", &T::Delay, { .Min = 0.0, .Max = 60.0, .Step = 0.01 })
				.Field("Stagger", &T::Stagger, { .Tooltip = "More delay for each element before it beside it: a list comes in one by one.", .Min = 0.0, .Max = 10.0, .Step = 0.005 })
				.Field("Ease", &T::Ease,
					{ .Choices = { "Linear", "InQuad", "OutQuad", "InOutQuad", "InCubic", "OutCubic", "InOutCubic", "InQuart", "OutQuart", "InOutQuart", "InSine",
						  "OutSine", "InOutSine", "InExpo", "OutExpo", "InOutExpo", "InBack", "OutBack", "InOutBack", "OutElastic", "OutBounce", "Smooth" } });
		}

	} // namespace

	void RegisterUiTypes(TypeRegistry& types)
	{
		constexpr const char* Group = "Interface";
		const std::vector<std::string> aligns{ "Auto", "Start", "Center", "End", "Stretch" };

		types.Component<UiScreen>(ScreenType, { .Category = Group, .Tooltip = "Shows the UI elements under this entity, on the screen or in the world." })
			.Field("Space", &UiScreen::Space, { .Tooltip = "Billboard: in the world, turned to the camera.", .Choices = { "Screen", "World", "Billboard" } })
			.Field("Reference", &UiScreen::Reference,
				{ .Tooltip = "Laid out as if the screen were at least this wide and exactly this high, then scaled to fit. Height 0: real pixels.", .Min = 0.0, .Step = 1.0,
					.OnlyWhen = "Space", .OnlyValues = { "Screen" } })
			.Field("Size", &UiScreen::Size, { .Min = 1.0, .Max = 8192.0, .Step = 1.0, .OnlyWhen = "Space", .OnlyValues = { "World", "Billboard" } })
			.Field("UnitsPerPixel", &UiScreen::UnitsPerPixel,
				{ .Tooltip = "Metres for one of its units.", .Min = 0.00001, .Max = 10.0, .Step = 0.0001, .OnlyWhen = "Space", .OnlyValues = { "World", "Billboard" } })
			.Field("DepthTest", &UiScreen::DepthTest, { .Tooltip = "Things before it hide it.", .OnlyWhen = "Space", .OnlyValues = { "World", "Billboard" } })
			.Field("Order", &UiScreen::Order, { .Tooltip = "Higher ones lie on top." })
			.Field("Interactive", &UiScreen::Interactive, { .Tooltip = "The mouse, keys and controller reach it." })
			.Field("Visible", &UiScreen::Visible);

		types.Component<UiElement>(ElementType, { .Category = Group, .Tooltip = "A box of an interface: where it is, how large, and its colours." })
			.Field("Placement", &UiElement::Placement, { .Tooltip = "Anchored: at a point of what it is in. In Line: where the row or column puts it.", .Choices = { "Anchored", "InLine" } })
			.Field("AnchorMin", &UiElement::AnchorMin,
				{ .Tooltip = "0 is left and top, 1 right and bottom. Different from the other anchor: stretched between them.", .Step = 0.01, .OnlyWhen = "Placement", .OnlyValues = { "Anchored" } })
			.Field("AnchorMax", &UiElement::AnchorMax, { .Step = 0.01, .OnlyWhen = "Placement", .OnlyValues = { "Anchored" } })
			.Field("Pivot", &UiElement::Pivot, { .Tooltip = "The part of the element that is put at the anchor.", .Step = 0.01, .OnlyWhen = "Placement", .OnlyValues = { "Anchored" } })
			.Field("Offset", &UiElement::Offset, { .Step = 1.0, .OnlyWhen = "Placement", .OnlyValues = { "Anchored" } })
			.Field("WidthFit", &UiElement::WidthFit, { .Label = "Width", .Tooltip = "Content: as wide as what is in it.", .Choices = { "Content", "Pixels", "Share" } })
			.Field("Width", &UiElement::Width, { .Label = " ", .Min = 0.0, .Step = 1.0, .OnlyWhen = "WidthFit", .OnlyValues = { "Pixels", "Share" } })
			.Field("HeightFit", &UiElement::HeightFit, { .Label = "Height", .Choices = { "Content", "Pixels", "Share" } })
			.Field("Height", &UiElement::Height, { .Label = " ", .Min = 0.0, .Step = 1.0, .OnlyWhen = "HeightFit", .OnlyValues = { "Pixels", "Share" } })
			.Field("MinSize", &UiElement::MinSize, { .Min = 0.0, .Step = 1.0 })
			.Field("MaxSize", &UiElement::MaxSize, { .Tooltip = "0: no limit.", .Min = 0.0, .Step = 1.0 })
			.Field("Margin", &UiElement::Margin, { .Tooltip = "Left, top, right, bottom.", .Step = 1.0 })
			.Field("Padding", &UiElement::Padding, { .Tooltip = "Left, top, right, bottom.", .Min = 0.0, .Step = 1.0 })
			.Field("Flow", &UiElement::Flow, { .Label = "Children", .Tooltip = "How those In Line are laid out.", .Choices = { "Overlay", "Row", "Column" } })
			.Field("Gap", &UiElement::Gap, { .Min = 0.0, .Step = 1.0, .OnlyWhen = "Flow", .OnlyValues = { "Row", "Column" } })
			.Field("Justify", &UiElement::Justify,
				{ .Choices = { "Start", "Center", "End", "SpaceBetween", "SpaceAround", "SpaceEvenly" }, .OnlyWhen = "Flow", .OnlyValues = { "Row", "Column" } })
			.Field("AlignItems", &UiElement::AlignItems, { .Label = "Align", .Choices = aligns, .OnlyWhen = "Flow", .OnlyValues = { "Row", "Column" } })
			.Field("AlignSelf", &UiElement::AlignSelf, { .Choices = aligns, .OnlyWhen = "Placement", .OnlyValues = { "InLine" } })
			.Field("Grow", &UiElement::Grow, { .Tooltip = "Its share of the room left over.", .Min = 0.0, .Step = 0.05, .OnlyWhen = "Placement", .OnlyValues = { "InLine" } })
			.Field("Shrink", &UiElement::Shrink, { .Tooltip = "Its share of giving way when there is too little room.", .Min = 0.0, .Step = 0.05, .OnlyWhen = "Placement", .OnlyValues = { "InLine" } })
			.Field("Background", &UiElement::Background, { .Flags = FieldFlags::Color })
			.Field("Gradient", &UiElement::Gradient, { .Choices = { "None", "Horizontal", "Vertical" } })
			.Field("BackgroundEnd", &UiElement::BackgroundEnd, { .OnlyWhen = "Gradient", .OnlyValues = { "Horizontal", "Vertical" }, .Flags = FieldFlags::Color })
			.Field("CornerRadius", &UiElement::CornerRadius, { .Min = 0.0, .Step = 0.5 })
			.Field("BorderWidth", &UiElement::BorderWidth, { .Min = 0.0, .Step = 0.25 })
			.Field("BorderColor", &UiElement::BorderColor, { .Flags = FieldFlags::Color })
			.Field("Opacity", &UiElement::Opacity, { .Min = 0.0, .Max = 1.0, .Flags = FieldFlags::Slider })
			.Field("Scale", &UiElement::Scale, { .Min = 0.0, .Max = 100.0, .Step = 0.01 })
			.Field("Clip", &UiElement::Clip, { .Tooltip = "Cuts off what reaches out of it." })
			.Field("Visible", &UiElement::Visible)
			.Field("TakesPointer", &UiElement::TakesPointer, { .Tooltip = "The mouse does not reach what lies behind it." })
			.Field("Layer", &UiElement::Layer, { .Tooltip = "Higher ones lie on top of those beside them." });

		types.Component<UiLabel>(LabelType, { .Category = Group })
			.Field("Text", &UiLabel::Text)
			.Field("Font", &UiLabel::Font, { .Tooltip = "Empty, Bold, Mono, or a font the game's code has." })
			.Field("Size", &UiLabel::Size, { .Min = 1.0, .Max = 1000.0, .Step = 0.5 })
			.Field("Color", &UiLabel::Color, { .Flags = FieldFlags::Color })
			.Field("Align", &UiLabel::Align, { .Choices = { "Start", "End", "Left", "Right", "Center" } })
			.Field("Wrap", &UiLabel::Wrap, { .Tooltip = "Goes on in the next line where there is no more room." })
			.Field("LineSpacing", &UiLabel::LineSpacing, { .Min = 0.1, .Max = 10.0, .Step = 0.01 })
			.Field("Italic", &UiLabel::Italic)
			.Field("Shadow", &UiLabel::Shadow)
			.Field("ShadowOffset", &UiLabel::ShadowOffset, { .Step = 0.1, .OnlyWhen = "Shadow", .OnlyValues = { "true" } })
			.Field("ShadowColor", &UiLabel::ShadowColor, { .OnlyWhen = "Shadow", .OnlyValues = { "true" }, .Flags = FieldFlags::Color });

		types.Component<UiPicture>(PictureType, { .Category = Group })
			.Field("Image", &UiPicture::Image, { .Extensions = ".png .jpg .jpeg .tga .bmp" })
			.Field("Made", &UiPicture::Made, { .Tooltip = "Instead of a file: the name of a picture the game's code paints." })
			.Field("Tint", &UiPicture::Tint, { .Flags = FieldFlags::Color })
			.Field("Fit", &UiPicture::Fit, { .Choices = { "Stretch", "Contain" } })
			.Field("Part", &UiPicture::Part, { .Tooltip = "Of the picture: left, top, width, height, from 0 to 1.", .Step = 0.005 })
			.Field("Slice", &UiPicture::Slice, { .Tooltip = "Borders that keep their size: left, top, right, bottom, as parts of the picture.", .Min = 0.0, .Max = 1.0, .Step = 0.005 })
			.Field("SliceSize", &UiPicture::SliceSize, { .Tooltip = "How wide those borders are here.", .Min = 0.0, .Step = 0.5 })
			.Field("Tile", &UiPicture::Tile, { .Tooltip = "Repeats at this size. 0: once.", .Min = 0.0, .Step = 1.0 })
			.Field("Scroll", &UiPicture::Scroll, { .Tooltip = "Tiles per second.", .Step = 0.01 });

		types.Component<UiButton>(ButtonType, { .Category = Group, .Tooltip = "Something to press or set, or a bar that shows a value." })
			.Field("Kind", &UiButton::Kind,
				{ .Tooltip = "By their names: a Checkbox shows its child Mark, a Slider has Track, Fill and Thumb, a Bar's Fill is as long as the value.",
					.Choices = { "Button", "Checkbox", "Slider", "Bar" } })
			.Field("Value", &UiButton::Value, { .Step = 0.01, .OnlyWhen = "Kind", .OnlyValues = { "Checkbox", "Slider", "Bar" } })
			.Field("Min", &UiButton::Min, { .Step = 0.01, .OnlyWhen = "Kind", .OnlyValues = { "Slider", "Bar" } })
			.Field("Max", &UiButton::Max, { .Step = 0.01, .OnlyWhen = "Kind", .OnlyValues = { "Slider", "Bar" } })
			.Field("Step", &UiButton::Step, { .Min = 0.0, .Step = 0.01, .OnlyWhen = "Kind", .OnlyValues = { "Slider" } })
			.Field("Vertical", &UiButton::Vertical, { .OnlyWhen = "Kind", .OnlyValues = { "Slider", "Bar" } })
			.Field("Enabled", &UiButton::Enabled)
			.Field("Command", &UiButton::Command, { .Tooltip = "A line for the console, run when it is pressed: \"load Scenes/Main.swimscene\"." });

		types.Component<UiLooks>(LooksType, { .Category = Group, .Tooltip = "How it looks while the button it is, or lies in, is pointed at or pressed. Clear colours change nothing." })
			.Field("Hover", &UiLooks::Hover)
			.Field("HoverBackground", &UiLooks::HoverBackground, { .OnlyWhen = "Hover", .OnlyValues = { "true" }, .Flags = FieldFlags::Color })
			.Field("HoverText", &UiLooks::HoverText, { .OnlyWhen = "Hover", .OnlyValues = { "true" }, .Flags = FieldFlags::Color })
			.Field("HoverBorder", &UiLooks::HoverBorder, { .OnlyWhen = "Hover", .OnlyValues = { "true" }, .Flags = FieldFlags::Color })
			.Field("Press", &UiLooks::Press)
			.Field("PressBackground", &UiLooks::PressBackground, { .OnlyWhen = "Press", .OnlyValues = { "true" }, .Flags = FieldFlags::Color })
			.Field("PressText", &UiLooks::PressText, { .OnlyWhen = "Press", .OnlyValues = { "true" }, .Flags = FieldFlags::Color })
			.Field("Focus", &UiLooks::Focus, { .Tooltip = "Chosen with the keys or a controller." })
			.Field("FocusBackground", &UiLooks::FocusBackground, { .OnlyWhen = "Focus", .OnlyValues = { "true" }, .Flags = FieldFlags::Color })
			.Field("FocusText", &UiLooks::FocusText, { .OnlyWhen = "Focus", .OnlyValues = { "true" }, .Flags = FieldFlags::Color })
			.Field("FocusBorder", &UiLooks::FocusBorder, { .OnlyWhen = "Focus", .OnlyValues = { "true" }, .Flags = FieldFlags::Color })
			.Field("Disabled", &UiLooks::Disabled)
			.Field("DisabledOpacity", &UiLooks::DisabledOpacity, { .Min = 0.0, .Max = 1.0, .OnlyWhen = "Disabled", .OnlyValues = { "true" }, .Flags = FieldFlags::Slider })
			.Field("Seconds", &UiLooks::Seconds, { .Tooltip = "From one look to the other.", .Min = 0.0, .Max = 5.0, .Step = 0.01 });

		auto enter = types.Component<UiEnterMotion>(EnterType, { .Category = Group, .Tooltip = "Comes from there when the interface is shown." });
		MotionFields(enter);
		auto exit = types.Component<UiExitMotion>(ExitType, { .Category = Group, .Tooltip = "Goes there when the interface is hidden." });
		MotionFields(exit);
		auto cue = types.Component<UiCueMotion>(CueType, { .Category = Group, .Tooltip = "Comes from there when the game says the cue: a number that jumps, a bar that shakes." });
		cue.Field("Cue", &UiCueMotion::Cue);
		MotionFields(cue);
		auto loop = types.Component<UiLoopMotion>(LoopType, { .Category = Group, .Tooltip = "Moves there and back all the time." });
		loop.Field("Wave", &UiLoopMotion::Wave, { .Choices = { "Swing", "Blink", "Run" } });
		MotionFields(loop);
	}

} // namespace Engine
