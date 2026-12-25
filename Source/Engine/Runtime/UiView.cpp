#include "Engine/Runtime/UiView.h"

#include "Engine/Runtime/UiLibrary.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace Engine
{

	using namespace Swim::UI;

	namespace
	{

		UiPoint ToPoint(const glm::vec2& value) { return { value.x, value.y }; }

		UiEdges ToEdges(const glm::vec4& value) { return { value.x, value.y, value.z, value.w }; }

		UiColor ToColor(const glm::vec4& value) { return { value.r, value.g, value.b, value.a }; }

		UiLength ToLength(UiFit fit, float value)
		{
			switch (fit)
			{
			case UiFit::Pixels:
				return UiLength::Pixels(std::max(value, 0.0f));
			case UiFit::Share:
				return UiLength::Percent(std::max(value, 0.0f) / 100.0f);
			default:
				return {};
			}
		}

		float WaveAt(UiWave wave, float turn) // Turn: 0 to 1. How far out it is.
		{
			switch (wave)
			{
			case UiWave::Blink:
				return turn < 0.5f ? 0.0f : 1.0f;
			case UiWave::Run:
				return turn;
			default:
				return 0.5f - 0.5f * std::cos(turn * 2.0f * std::numbers::pi_v<float>);
			}
		}

	} // namespace

	UiView::UiView(std::shared_ptr<UiDocument> document, UiNodeId parent, UiLibrary& library)
		: document(std::move(document)), parent(parent), library(library), looks(library.GetLookSerial())
	{
	}

	UiView::~UiView()
	{
		for (auto& [id, one] : said)
		{
			one.Rows.clear(); // Before what they stand in.
		}

		for (const auto& [id, one] : live)
		{
			if (document->Contains(one.Node))
			{
				document->Remove(one.Node);
			}
		}
	}

	bool UiView::Load(std::string file)
	{
		path = std::move(file);
		revision = library.GetRevision();
		const auto prefab = library.Get(path);
		SetParts(prefab ? *prefab : UiParts());
		return prefab != nullptr;
	}

	bool UiView::IsInPattern(const UiPart& part) const
	{
		for (const UiPart* at = &part; at; at = parts.Find(at->Parent))
		{
			if (const auto found = said.find(at->Id); found != said.end() && found->second.IsPattern)
			{
				return true;
			}
		}

		return false;
	}

	void UiView::SetParts(UiParts value)
	{
		const UiParts before = std::exchange(parts, std::move(value));
		std::unordered_set<std::uint64_t> wanted;

		for (const UiPart& part : parts.Items)
		{
			if (!IsInPattern(part))
			{
				wanted.insert(part.Id);
			}
		}

		for (auto it = live.begin(); it != live.end();)
		{
			if (wanted.contains(it->first) && document->Contains(it->second.Node))
			{
				++it;
				continue;
			}

			if (document->Contains(it->second.Node))
			{
				document->Remove(it->second.Node); // Its children with it: they are made again below.
			}

			it = live.erase(it);
		}

		std::erase_if(live, [this](const auto& entry) { return !document->Contains(entry.second.Node); });
		std::vector<const UiPart*> changed;

		for (std::size_t i = 0; i < parts.Items.size(); ++i)
		{
			const UiPart& part = parts.Items[i];

			if (!wanted.contains(part.Id))
			{
				continue;
			}

			const auto above = live.find(part.Parent);
			const UiNodeId in = above == live.end() ? parent : above->second.Node;
			const auto [entry, isNew] = live.try_emplace(part.Id);
			entry->second.Index = i;

			if (isNew)
			{
				entry->second.Node = document->Create(in);
			}
			else
			{
				document->Reparent(entry->second.Node, in);
			}

			const UiPart* old = isNew ? nullptr : before.Find(part.Id);

			if (!old || !(*old == part))
			{
				changed.push_back(&part);
			}
		}

		for (const UiPart* part : changed)
		{
			Restyle(*part);
			Retext(*part);
			Repaint(*part, live.at(part->Id));
			Relook(*part);
		}

		// A control names its children, so it comes after all of them.
		for (const UiPart& part : parts.Items)
		{
			if (const auto found = live.find(part.Id); found != live.end() && (part.Button || found->second.HasControl))
			{
				Control(part, found->second);
				Listen(part);
			}
		}

		for (auto& [id, one] : said)
		{
			if (one.IsPattern && parts.Find(id))
			{
				for (auto& row : one.Rows)
				{
					MakeRow(*row, id);
				}
			}
		}

		Order();
	}

	void UiView::MakeRow(UiView& row, std::uint64_t pattern)
	{
		const UiPart& part = *parts.Find(pattern);
		const auto above = live.find(part.Parent);
		const UiNodeId in = above == live.end() ? parent : above->second.Node;

		if (row.parent != in)
		{
			row.SetParts({}); // They went with what they stood in, or go now.
			row.parent = in;
		}

		row.looping = looping;
		row.SetParts(parts.Take(pattern));
	}

	void UiView::Order()
	{
		// Parents come before what is in them, so each group ends up in its order.
		for (const UiPart& part : parts.Items)
		{
			if (const auto found = live.find(part.Id); found != live.end())
			{
				document->MoveToEnd(found->second.Node);
			}
			else if (const auto pattern = said.find(part.Id); pattern != said.end() && pattern->second.IsPattern)
			{
				for (const auto& row : pattern->second.Rows)
				{
					if (const UiNodeId node = row->Find(""); node)
					{
						document->MoveToEnd(node);
					}
				}
			}
		}
	}

	// --- Names -------------------------------------------------------------------------

	const UiPart* UiView::PartOf(std::string_view name) const
	{
		if (name.empty())
		{
			return parts.Items.empty() ? nullptr : &parts.Items.front();
		}

		const std::size_t cut = name.rfind('/');
		const std::string_view last = cut == std::string_view::npos ? name : name.substr(cut + 1);

		for (const UiPart& part : parts.Items)
		{
			if (part.Name != last)
			{
				continue;
			}

			// What is before it, from the inside out; there may be others between.
			std::string_view rest = cut == std::string_view::npos ? std::string_view() : name.substr(0, cut);

			for (const UiPart* at = parts.Find(part.Parent); at && !rest.empty(); at = parts.Find(at->Parent))
			{
				const std::size_t next = rest.rfind('/');

				if (at->Name == (next == std::string_view::npos ? rest : rest.substr(next + 1)))
				{
					rest = next == std::string_view::npos ? std::string_view() : rest.substr(0, next);
				}
			}

			if (rest.empty())
			{
				return &part;
			}
		}

		return nullptr;
	}

	UiNodeId UiView::Find(std::string_view name) const
	{
		const UiPart* part = PartOf(name);
		return part ? FindPart(part->Id) : UiNodeId{};
	}

	UiNodeId UiView::FindPart(std::uint64_t id) const
	{
		const auto found = live.find(id);
		return found == live.end() ? UiNodeId{} : found->second.Node;
	}

	std::uint64_t UiView::GetPart(UiNodeId node) const
	{
		for (const auto& [id, one] : live)
		{
			if (one.Node == node)
			{
				return id;
			}
		}

		return 0;
	}

	UiView::Said* UiView::SaidOf(std::string_view name)
	{
		const UiPart* part = PartOf(name);
		return part ? &said[part->Id] : nullptr;
	}

	// --- How it looks ------------------------------------------------------------------

	UiStyle UiView::MakeStyle(const UiPart& part, const Said* over, float loop) const
	{
		const UiElement& e = part.Element;
		UiStyle style;
		style.Absolute = e.Placement == UiPlacement::Anchored;
		style.AnchorMin = ToPoint(e.AnchorMin);
		style.AnchorMax = ToPoint(e.AnchorMax);
		style.Pivot = ToPoint(e.Pivot);
		style.Offset = ToPoint(e.Offset + (over && over->Offset ? *over->Offset : glm::vec2(0.0f)));
		style.Width = ToLength(e.WidthFit, e.Width);
		style.Height = ToLength(e.HeightFit, e.Height);
		style.MinSize = ToPoint(e.MinSize);
		style.MaxSize = { e.MaxSize.x > 0.0f ? e.MaxSize.x : style.MaxSize.X, e.MaxSize.y > 0.0f ? e.MaxSize.y : style.MaxSize.Y };
		style.Margin = ToEdges(e.Margin);
		style.Padding = ToEdges(e.Padding);
		style.Flow = e.Flow;
		style.Gap = e.Gap;
		style.Justify = e.Justify;
		style.AlignItems = e.AlignItems;
		style.AlignSelf = e.AlignSelf;
		style.Grow = e.Grow;
		style.Shrink = e.Shrink;
		style.Background = ToColor(over && over->Background ? *over->Background : e.Background);
		style.Gradient = e.Gradient;
		style.BackgroundEnd = ToColor(e.BackgroundEnd);
		style.CornerRadius = e.CornerRadius;
		style.BorderWidth = e.BorderWidth;
		style.BorderColor = ToColor(over && over->BorderColor ? *over->BorderColor : e.BorderColor);
		style.Opacity = e.Opacity * (over && over->Opacity ? *over->Opacity : 1.0f);
		style.Scale = e.Scale;
		style.Clip = e.Clip;
		style.Visible = (over && over->Visible ? *over->Visible : e.Visible) && (part.Parent != 0 || shown);
		style.HitTest = e.TakesPointer;
		style.Layer = e.Layer;

		if (part.Label)
		{
			style.TextColor = ToColor(over && over->TextColor ? *over->TextColor : part.Label->Color);
			style.TextAlign = part.Label->Align;
			style.TextWrap = part.Label->Wrap ? Swim::Text::TextWrap::Word : Swim::Text::TextWrap::None;
			style.LineSpacing = part.Label->LineSpacing;
		}

		if (part.Button)
		{
			style.Enabled = over && over->Enabled ? *over->Enabled : part.Button->Enabled;
			style.HitTest = style.HitTest || part.Button->Kind != UiButtonKind::Bar;
		}

		if (part.Looks)
		{
			style.TransitionSeconds = std::max(part.Looks->Seconds, 0.0f);
		}

		if (over && over->Width)
		{
			style.Width = UiLength::Pixels(std::max(*over->Width, 0.0f));
		}

		if (const UiPart* above = parts.Find(part.Parent); above && above->Button)
		{
			if (above->Button->Kind == UiButtonKind::Bar && part.Name == "Fill")
			{
				const UiButton& bar = *above->Button;
				const auto other = said.find(above->Id);
				const float value = other != said.end() && other->second.Value ? *other->second.Value : bar.Value;
				const float share = bar.Max > bar.Min ? std::clamp((value - bar.Min) / (bar.Max - bar.Min), 0.0f, 1.0f) : 0.0f;
				(bar.Vertical ? style.Height : style.Width) = UiLength::Percent(share);
			}
			else if (above->Button->Kind == UiButtonKind::Checkbox && part.Name == "Mark")
			{
				style.Opacity = 0.0f; // Relook brings it back while it is on.
			}
		}

		if (part.Loop && loop > 0.0f)
		{
			style.Translate = ToPoint(part.Loop->Offset * loop);
			style.Scale *= glm::mix(1.0f, part.Loop->Scale, loop);
			style.Opacity *= glm::mix(1.0f, part.Loop->Opacity, loop);
		}

		return style;
	}

	void UiView::Restyle(const UiPart& part)
	{
		const auto found = live.find(part.Id);

		if (found == live.end())
		{
			return;
		}

		const auto over = said.find(part.Id);
		const float seconds = part.Loop ? std::max(part.Loop->Seconds, 0.01f) : 1.0f;
		const float turn = static_cast<float>(std::fmod(time + (part.Loop ? part.Loop->Delay + part.Loop->Stagger * static_cast<float>(PlaceOf(part)) : 0.0), seconds)) / seconds;
		const float loop = part.Loop && looping ? UiEaseValue(part.Loop->Wave == UiWave::Run ? part.Loop->Ease : UiEase::Linear, WaveAt(part.Loop->Wave, turn)) : 0.0f;
		document->SetStyle(found->second.Node, MakeStyle(part, over == said.end() ? nullptr : &over->second, loop));
	}

	void UiView::Retext(const UiPart& part)
	{
		const auto found = live.find(part.Id);

		if (found == live.end())
		{
			return;
		}

		if (!part.Label)
		{
			if (!document->GetText(found->second.Node).empty())
			{
				document->SetText(found->second.Node, std::shared_ptr<const Swim::Text::FontCollection>(), {}, 16.0f);
			}

			return;
		}

		const UiLabel& label = *part.Label;
		UiTextOptions options;
		UiTextStyleSpan span;
		span.Format = (label.Italic ? UiTextFormat::Italic : UiTextFormat::None) | (label.Shadow ? UiTextFormat::Shadow : UiTextFormat::None);

		if (span.Format != UiTextFormat::None)
		{
			options.Styles.push_back(span);
		}

		options.Shadow.Offset = ToPoint(label.ShadowOffset);
		options.Shadow.Color = ToColor(label.ShadowColor);
		options.Shadow.MultiplyTextColor = false;
		const auto over = said.find(part.Id);
		document->SetText(found->second.Node, library.GetFont(label.Font), over != said.end() && over->second.Text ? *over->second.Text : label.Text,
			std::max(label.Size, 1.0f), options);
	}

	void UiView::Repaint(const UiPart& part, Live& one)
	{
		const auto over = said.find(part.Id);
		one.WantsImage = false;

		if (over != said.end() && over->second.Image)
		{
			document->SetImage(one.Node, *over->second.Image);
			return;
		}

		if (!part.Picture)
		{
			document->ClearImage(one.Node);
			return;
		}

		auto image = library.GetImage(*part.Picture);

		if (!image)
		{
			document->ClearImage(one.Node);
			one.WantsImage = !part.Picture->Image.Path.empty() || !part.Picture->Made.empty();
			return;
		}

		if (part.Picture->Tile.x > 0.0f && part.Picture->Tile.y > 0.0f)
		{
			const auto at = document->GetBounds(one.Node);
			one.Tiled = { at.Width, at.Height };
			image->Size = { 1.0f, 1.0f }; // It takes the size it is given.
			image->Uv = { one.Scrolled.x, one.Scrolled.y, std::max(at.Width / part.Picture->Tile.x, 0.001f),
				std::max(at.Height / part.Picture->Tile.y, 0.001f) };
		}

		document->SetImage(one.Node, *image);
	}

	void UiView::Relook(const UiPart& part)
	{
		const auto found = live.find(part.Id);

		if (found == live.end())
		{
			return;
		}

		std::vector<UiStateRule> rules;
		const auto rule = [&rules](UiState when, const glm::vec4& background, const glm::vec4& text) -> UiVisual&
		{
			UiStateRule& made = rules.emplace_back();
			made.When = when;
			made.Unless = when == UiState::Disabled ? UiState::None : UiState::Disabled;

			if (text.a > 0.0f)
			{
				made.Visual.TextColor = ToColor(text);
			}

			if (background.a > 0.0f)
			{
				made.Visual.Background = ToColor(background);
			}

			return made.Visual;
		};

		if (part.Looks)
		{
			const UiLooks& looks = *part.Looks;

			// The later ones win.
			if (looks.Focus)
			{
				rule(UiState::Focused, looks.FocusBackground, looks.FocusText).BorderColor =
					looks.FocusBorder.a > 0.0f ? std::optional(ToColor(looks.FocusBorder)) : std::nullopt;
			}

			if (looks.Hover)
			{
				rule(UiState::Hovered, looks.HoverBackground, looks.HoverText).BorderColor =
					looks.HoverBorder.a > 0.0f ? std::optional(ToColor(looks.HoverBorder)) : std::nullopt;
			}

			if (looks.Press)
			{
				rule(UiState::Pressed, looks.PressBackground, looks.PressText);
			}

			if (looks.Disabled)
			{
				UiStateRule& off = rules.emplace_back();
				off.When = UiState::Disabled;
				off.Visual.Opacity = part.Element.Opacity * looks.DisabledOpacity;
			}
		}

		if (const UiPart* above = parts.Find(part.Parent); above && above->Button && above->Button->Kind == UiButtonKind::Checkbox && part.Name == "Mark")
		{
			UiStateRule& on = rules.emplace_back();
			on.When = UiState::Checked;
			on.Visual.Opacity = part.Element.Opacity;
		}

		document->SetStateRules(found->second.Node, std::move(rules));
	}

	void UiView::Control(const UiPart& part, Live& one)
	{
		one.HasControl = part.Button && part.Button->Kind != UiButtonKind::Bar;

		if (!one.HasControl)
		{
			document->SetControl(one.Node, UiControl{});
			return;
		}

		const UiButton& button = *part.Button;
		UiControl control;
		control.Kind = button.Kind == UiButtonKind::Checkbox ? UiControlKind::Checkbox : button.Kind == UiButtonKind::Slider ? UiControlKind::Slider : UiControlKind::Button;
		control.Orientation = button.Vertical ? UiOrientation::Vertical : UiOrientation::Horizontal;
		control.Min = button.Min;
		control.Max = std::max(button.Max, button.Min + 0.0001f);
		control.Step = std::max(button.Step, 0.0f);
		const auto over = said.find(part.Id);
		control.Value = std::clamp(over != said.end() && over->second.Value ? *over->second.Value : button.Value, control.Min, control.Max);
		control.Check = control.Value > 0.5f ? UiCheckState::Checked : UiCheckState::Unchecked;

		for (const UiPart& child : parts.Items)
		{
			if (child.Parent == part.Id && live.contains(child.Id))
			{
				const UiNodeId node = live.at(child.Id).Node;

				if (control.Kind == UiControlKind::Checkbox && child.Name == "Mark")
				{
					control.Parts.Mark = node;
				}
				else if (control.Kind == UiControlKind::Slider)
				{
					(child.Name == "Track" ? control.Parts.Track : child.Name == "Fill" ? control.Parts.Fill : child.Name == "Thumb" ? control.Parts.Thumb : control.Parts.Label) = node;
				}
			}
		}

		try
		{
			document->SetControl(one.Node, control);
		}
		catch (const std::exception& error)
		{
			one.HasControl = false;
			std::cerr << "[Ui] " << part.Name << " cannot be a control: " << error.what() << '\n';
		}
	}

	void UiView::Listen(const UiPart& part)
	{
		const UiNodeId node = FindPart(part.Id);

		if (!node || !part.Button)
		{
			return;
		}

		document->OnClick(node,
			[this, id = part.Id, command = part.Button->Command, runs = &library]
			{
				// Either may take this view away.
				const auto found = said.find(id);
				const auto handler = found == said.end() ? std::function<void()>() : found->second.Clicked;

				if (!command.empty())
				{
					runs->Run(command);
				}

				if (handler)
				{
					handler();
				}
			});
		const auto changed = [this, id = part.Id](float value)
			{
				Said& one = said[id];
				one.Value = value;

				if (const auto handler = one.Changed)
				{
					handler(value);
				}
			};

		if (part.Button->Kind == UiButtonKind::Checkbox)
		{
			document->OnChecked(node, [changed](bool on) { changed(on ? 1.0f : 0.0f); });
		}
		else
		{
			document->OnValue(node, changed);
		}
	}

	// --- What the game shows -----------------------------------------------------------

	void UiView::SetText(std::string_view name, std::string text)
	{
		const UiPart* part = PartOf(name);

		if (part && part->Label && said[part->Id].Text != text)
		{
			said[part->Id].Text = std::move(text);
			Retext(*part);
		}
	}

	void UiView::SetTextColor(std::string_view name, const glm::vec4& color)
	{
		if (Said* one = SaidOf(name); one && one->TextColor != color)
		{
			one->TextColor = color;
			Restyle(*PartOf(name));
		}
	}

	void UiView::SetBackground(std::string_view name, const glm::vec4& color)
	{
		if (Said* one = SaidOf(name); one && one->Background != color)
		{
			one->Background = color;
			Restyle(*PartOf(name));
		}
	}

	void UiView::SetBorderColor(std::string_view name, const glm::vec4& color)
	{
		if (Said* one = SaidOf(name); one && one->BorderColor != color)
		{
			one->BorderColor = color;
			Restyle(*PartOf(name));
		}
	}

	void UiView::SetVisible(std::string_view name, bool visible)
	{
		if (Said* one = SaidOf(name); one && one->Visible != visible)
		{
			one->Visible = visible;
			Restyle(*PartOf(name));
		}
	}

	void UiView::SetEnabled(std::string_view name, bool enabled)
	{
		if (Said* one = SaidOf(name); one && one->Enabled != enabled)
		{
			one->Enabled = enabled;
			Restyle(*PartOf(name));
		}
	}

	void UiView::SetOpacity(std::string_view name, float opacity)
	{
		if (Said* one = SaidOf(name); one && one->Opacity != opacity)
		{
			one->Opacity = opacity;
			Restyle(*PartOf(name));
		}
	}

	void UiView::SetOffset(std::string_view name, const glm::vec2& offset)
	{
		if (Said* one = SaidOf(name); one && one->Offset != offset)
		{
			one->Offset = offset;
			Restyle(*PartOf(name));
		}
	}

	void UiView::SetWidth(std::string_view name, float pixels)
	{
		if (Said* one = SaidOf(name); one && one->Width != pixels)
		{
			one->Width = pixels;
			Restyle(*PartOf(name));
		}
	}

	void UiView::SetValue(std::string_view name, float value)
	{
		const UiPart* part = PartOf(name);

		if (!part || !part->Button || said[part->Id].Value == value)
		{
			return;
		}

		said[part->Id].Value = value;

		if (part->Button->Kind == UiButtonKind::Bar)
		{
			for (const UiPart& child : parts.Items)
			{
				if (child.Parent == part->Id && child.Name == "Fill")
				{
					Restyle(child);
				}
			}
		}
		else if (const UiNodeId node = FindPart(part->Id))
		{
			if (part->Button->Kind == UiButtonKind::Checkbox)
			{
				document->SetChecked(node, value > 0.5f ? UiCheckState::Checked : UiCheckState::Unchecked);
			}
			else if (part->Button->Kind == UiButtonKind::Slider)
			{
				document->SetValue(node, value);
			}
		}
	}

	void UiView::SetImage(std::string_view name, const UiImage& image)
	{
		const UiPart* part = PartOf(name);

		if (part)
		{
			said[part->Id].Image = image;

			if (const auto found = live.find(part->Id); found != live.end())
			{
				Repaint(*part, found->second);
			}
		}
	}

	void UiView::OnClick(std::string_view name, std::function<void()> handler)
	{
		if (Said* one = SaidOf(name))
		{
			one->Clicked = std::move(handler);
		}
	}

	void UiView::OnValue(std::string_view name, std::function<void(float)> handler)
	{
		if (Said* one = SaidOf(name))
		{
			one->Changed = std::move(handler);
		}
	}

	void UiView::Repeat(std::string_view name, std::size_t count)
	{
		const UiPart* part = PartOf(name);

		if (!part)
		{
			return;
		}

		const std::uint64_t id = part->Id;
		Said& one = said[id];

		if (one.IsPattern && one.Rows.size() == count)
		{
			return;
		}

		const bool first = !std::exchange(one.IsPattern, true);

		if (one.Rows.size() > count)
		{
			one.Rows.resize(count);
		}

		if (first)
		{
			SetParts(UiParts(parts)); // The pattern itself goes.
		}

		while (said[id].Rows.size() < count)
		{
			auto row = std::make_unique<UiView>(document, parent, library);
			row->place = said[id].Rows.size();
			MakeRow(*row, id);
			said[id].Rows.push_back(std::move(row));
		}

		Order();
	}

	UiView& UiView::GetRow(std::string_view name, std::size_t index)
	{
		const UiPart* part = PartOf(name);
		const auto found = part ? said.find(part->Id) : said.end();

		if (!part)
		{
			// Somebody took it out of the prefab: a row that nobody sees, as other names that are not there.
			auto& nowhere = said[0].Rows;

			if (nowhere.empty())
			{
				nowhere.push_back(std::make_unique<UiView>(std::make_shared<UiDocument>(), UiNodeId{}, library));
			}

			return *nowhere.front();
		}

		if (found == said.end() || index >= found->second.Rows.size())
		{
			throw std::out_of_range("There is no such row: " + std::string(name));
		}

		return *found->second.Rows[index];
	}

	// --- Movement ----------------------------------------------------------------------

	std::size_t UiView::PlaceOf(const UiPart& part) const
	{
		if (part.Parent == 0 && place > 0)
		{
			return place;
		}

		std::size_t before = 0;

		for (const UiPart& other : parts.Items)
		{
			if (&other == &part || other.Id == part.Id)
			{
				break;
			}

			before += other.Parent == part.Parent ? 1 : 0;
		}

		return before;
	}

	float UiView::Move(const UiPart& part, const UiMotion& motion, bool out)
	{
		const UiNodeId node = FindPart(part.Id);

		if (!node)
		{
			return 0.0f;
		}

		const auto over = said.find(part.Id);
		const UiStyle rest = MakeStyle(part, over == said.end() ? nullptr : &over->second, 0.0f);
		UiTweenValues here;
		UiTweenValues there;

		// Only what it moves, so that a second movement of another kind can go on beside it.
		if (motion.Offset != glm::vec2(0.0f))
		{
			here.Translate = UiPoint{};
			there.Translate = ToPoint(motion.Offset);
		}

		if (motion.Scale != 1.0f)
		{
			here.Scale = rest.Scale;
			there.Scale = std::clamp(rest.Scale * motion.Scale, 0.0f, 1000.0f);
		}

		if (motion.Opacity != 1.0f)
		{
			here.Opacity = rest.Opacity;
			there.Opacity = std::clamp(rest.Opacity * motion.Opacity, 0.0f, 1.0f);
		}

		if (!here.Translate && !here.Scale && !here.Opacity)
		{
			return 0.0f;
		}

		UiTweenDesc desc;
		desc.Seconds = std::clamp(motion.Seconds, 0.0f, 60.0f);
		desc.Delay = std::clamp(motion.Delay + motion.Stagger * static_cast<float>(PlaceOf(part)), 0.0f, 60.0f);
		desc.Ease = motion.Ease;
		document->Tween(node, out ? there : here, desc, out ? here : there);
		return desc.Seconds + desc.Delay;
	}

	void UiView::Show()
	{
		leaving = -1.0f;
		left = {};
		shown = true;

		for (const UiPart& part : parts.Items)
		{
			if (const UiNodeId node = FindPart(part.Id))
			{
				document->StopTweens(node);
				Restyle(part);

				if (part.Enter)
				{
					Move(part, *part.Enter, false);
				}
			}
		}

		for (auto& [id, one] : said)
		{
			for (auto& row : one.Rows)
			{
				row->Show();
			}
		}
	}

	void UiView::Hide(std::function<void()> done)
	{
		float longest = 0.0f;
		const auto leave = [&longest](UiView& view)
		{
			for (const UiPart& part : view.parts.Items)
			{
				if (part.Exit)
				{
					longest = std::max(longest, view.Move(part, *part.Exit, true));
				}
			}
		};
		leave(*this);

		for (auto& [id, one] : said)
		{
			for (auto& row : one.Rows)
			{
				leave(*row);
			}
		}

		leaving = longest;
		left = std::move(done);
	}

	void UiView::Play(std::string_view cue)
	{
		for (const UiPart& part : parts.Items)
		{
			if (part.Cue && part.Cue->Cue == cue)
			{
				Move(part, *part.Cue, false);
			}
		}

		for (auto& [id, one] : said)
		{
			for (auto& row : one.Rows)
			{
				row->Play(cue);
			}
		}
	}

	void UiView::SetLooping(bool value)
	{
		if (looping == value)
		{
			return;
		}

		looping = value;

		for (const UiPart& part : parts.Items)
		{
			if (part.Loop)
			{
				Restyle(part);
			}
		}

		for (auto& [id, one] : said)
		{
			for (auto& row : one.Rows)
			{
				row->SetLooping(value);
			}
		}
	}

	void UiView::Update(float seconds)
	{
		if (!path.empty() && revision != library.GetRevision())
		{
			revision = library.GetRevision();

			if (const auto prefab = library.Get(path); prefab && !(*prefab == parts))
			{
				SetParts(*prefab);
			}
		}

		const bool again = std::exchange(looks, library.GetLookSerial()) != looks;
		time += looping ? seconds : 0.0f;

		for (const UiPart& part : parts.Items)
		{
			const auto found = live.find(part.Id);

			if (found == live.end())
			{
				continue;
			}

			Live& one = found->second;

			if (again)
			{
				Retext(part);
			}

			bool repaint = again || one.WantsImage;

			if (part.Picture && part.Picture->Tile.x > 0.0f && part.Picture->Tile.y > 0.0f && !one.WantsImage)
			{
				if (looping && part.Picture->Scroll != glm::vec2(0.0f))
				{
					one.Scrolled = glm::fract(one.Scrolled + part.Picture->Scroll * seconds);
					repaint = true;
				}

				const auto at = document->GetBounds(one.Node);
				repaint = repaint || std::abs(at.Width - one.Tiled.x) > 0.01f || std::abs(at.Height - one.Tiled.y) > 0.01f;
			}

			if (repaint)
			{
				Repaint(part, one);
			}

			// Where another movement is under way, it goes first.
			if (part.Loop && looping && !document->IsTweening(one.Node))
			{
				Restyle(part);
			}
		}

		for (auto& [id, one] : said)
		{
			for (auto& row : one.Rows)
			{
				row->Update(seconds);
			}
		}

		if (leaving >= 0.0f && (leaving -= seconds) <= 0.0f)
		{
			leaving = -1.0f;
			shown = false;

			for (const UiPart& part : parts.Items)
			{
				if (part.Parent == 0)
				{
					Restyle(part);
				}
			}

			if (const auto done = std::exchange(left, {}))
			{
				done(); // Last: it may take this view away.
			}
		}
	}

} // namespace Engine
