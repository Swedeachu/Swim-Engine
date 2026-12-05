#include "Engine/Systems/UI/Internal/UiDocumentImpl.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace Swim::UI
{

	float UiEaseValue(UiEase ease, float t)
	{
		t = std::isfinite(t) ? std::clamp(t, 0.0f, 1.0f) : 0.0f;
		constexpr float Pi = std::numbers::pi_v<float>;
		constexpr float Back = 1.70158f;
		const float u = 1.0f - t;

		switch (ease)
		{
		case UiEase::InQuad:
			return t * t;
		case UiEase::OutQuad:
			return 1.0f - u * u;
		case UiEase::InOutQuad:
			return t < 0.5f ? 2.0f * t * t : 1.0f - 2.0f * u * u;
		case UiEase::InCubic:
			return t * t * t;
		case UiEase::OutCubic:
			return 1.0f - u * u * u;
		case UiEase::InOutCubic:
			return t < 0.5f ? 4.0f * t * t * t : 1.0f - 4.0f * u * u * u;
		case UiEase::InQuart:
			return t * t * t * t;
		case UiEase::OutQuart:
			return 1.0f - u * u * u * u;
		case UiEase::InOutQuart:
			return t < 0.5f ? 8.0f * t * t * t * t : 1.0f - 8.0f * u * u * u * u;
		case UiEase::InSine:
			return 1.0f - std::cos(t * Pi * 0.5f);
		case UiEase::OutSine:
			return std::sin(t * Pi * 0.5f);
		case UiEase::InOutSine:
			return 0.5f - 0.5f * std::cos(t * Pi);
		case UiEase::InExpo:
			return t <= 0.0f ? 0.0f : std::exp2(10.0f * t - 10.0f);
		case UiEase::OutExpo:
			return t >= 1.0f ? 1.0f : 1.0f - std::exp2(-10.0f * t);
		case UiEase::InOutExpo:
			if (t <= 0.0f || t >= 1.0f)
			{
				return t;
			}

			return t < 0.5f ? 0.5f * std::exp2(20.0f * t - 10.0f) : 1.0f - 0.5f * std::exp2(-20.0f * t + 10.0f);
		case UiEase::InBack:
			return (Back + 1.0f) * t * t * t - Back * t * t;
		case UiEase::OutBack:
			return 1.0f - ((Back + 1.0f) * u * u * u - Back * u * u);
		case UiEase::InOutBack:
		{
			constexpr float c = Back * 1.525f;
			const float x = 2.0f * t;
			return t < 0.5f ? 0.5f * x * x * ((c + 1.0f) * x - c) : 0.5f * ((x - 2.0f) * (x - 2.0f) * ((c + 1.0f) * (x - 2.0f) + c) + 2.0f);
		}
		case UiEase::OutElastic:
			if (t <= 0.0f || t >= 1.0f)
			{
				return t;
			}

			return std::exp2(-10.0f * t) * std::sin((10.0f * t - 0.75f) * (2.0f * Pi / 3.0f)) + 1.0f;
		case UiEase::OutBounce:
		{
			constexpr float n = 7.5625f;
			constexpr float d = 2.75f;

			if (t < 1.0f / d)
			{
				return n * t * t;
			}

			if (t < 2.0f / d)
			{
				t -= 1.5f / d;
				return n * t * t + 0.75f;
			}

			if (t < 2.5f / d)
			{
				t -= 2.25f / d;
				return n * t * t + 0.9375f;
			}

			t -= 2.625f / d;
			return n * t * t + 0.984375f;
		}
		case UiEase::Smooth:
			return t * t * (3.0f - 2.0f * t);
		case UiEase::Linear:
		default:
			return t;
		}
	}

	namespace
	{

		// Mirrors UiDocument::Impl::TweenProperty (private to the document).
		enum class Property : std::uint8_t
		{
			Width,
			Height,
			Offset,
			Translate,
			Scale,
			Opacity,
		};

		bool InRange(float value, float low, float high)
		{
			return std::isfinite(value) && value >= low && value <= high;
		}

		void ValidateValues(const UiTweenValues& values)
		{
			const float max = Internal::MaxLogical;
			const auto point = [max](const std::optional<UiPoint>& p)
			{
				return !p || (InRange(p->X, -max, max) && InRange(p->Y, -max, max));
			};
			const bool valid = (!values.Width || InRange(*values.Width, 0.0f, max)) &&
				(!values.Height || InRange(*values.Height, 0.0f, max)) && point(values.Offset) && point(values.Translate) &&
				(!values.Scale || InRange(*values.Scale, 0.0f, 1000.0f)) && (!values.Opacity || InRange(*values.Opacity, 0.0f, 1.0f));

			if (!valid)
			{
				throw std::invalid_argument("Invalid UI tween values");
			}
		}

		void ValidateDesc(const UiTweenDesc& desc)
		{
			if (!InRange(desc.Seconds, 0.0f, 60.0f) || !InRange(desc.Delay, 0.0f, 60.0f) || !InRange(desc.Stagger, 0.0f, 60.0f) ||
				static_cast<std::uint8_t>(desc.Ease) > static_cast<std::uint8_t>(UiEase::Smooth))
			{
				throw std::invalid_argument("Invalid UI tween timing");
			}
		}

		// The properties set in values, as (property, value) pairs.
		template <typename Visit> void ForEachValue(const UiTweenValues& values, Visit visit)
		{
			if (values.Width)
			{
				visit(Property::Width, std::array<float, 2>{ *values.Width, 0.0f });
			}

			if (values.Height)
			{
				visit(Property::Height, std::array<float, 2>{ *values.Height, 0.0f });
			}

			if (values.Offset)
			{
				visit(Property::Offset, std::array<float, 2>{ values.Offset->X, values.Offset->Y });
			}

			if (values.Translate)
			{
				visit(Property::Translate, std::array<float, 2>{ values.Translate->X, values.Translate->Y });
			}

			if (values.Scale)
			{
				visit(Property::Scale, std::array<float, 2>{ *values.Scale, 0.0f });
			}

			if (values.Opacity)
			{
				visit(Property::Opacity, std::array<float, 2>{ *values.Opacity, 0.0f });
			}
		}

		std::optional<std::array<float, 2>> ValueOf(const UiTweenValues& values, Property property)
		{
			std::optional<std::array<float, 2>> found;
			ForEachValue(values,
				[&](Property candidate, const std::array<float, 2>& value)
				{
					if (candidate == property)
					{
						found = value;
					}
				});
			return found;
		}

	} // namespace

	std::array<float, 2> UiDocument::Impl::TweenValue(const Node& node, TweenProperty property) const
	{
		const auto& s = node.Style;

		switch (property)
		{
		case TweenProperty::Width:
			return { s.Width.Unit == UiUnit::Logical ? s.Width.Value : node.Bounds.Width, 0.0f };
		case TweenProperty::Height:
			return { s.Height.Unit == UiUnit::Logical ? s.Height.Value : node.Bounds.Height, 0.0f };
		case TweenProperty::Offset:
			return { s.Offset.X, s.Offset.Y };
		case TweenProperty::Translate:
			return { s.Translate.X, s.Translate.Y };
		case TweenProperty::Scale:
			return { s.Scale, 0.0f };
		case TweenProperty::Opacity:
		default:
			return { s.Opacity, 0.0f };
		}
	}

	void UiDocument::Impl::ApplyTween(Node& node, TweenProperty property, const std::array<float, 2>& value)
	{
		// Overshooting eases (Back, Elastic) are clamped into the style's valid range.
		const float max = Internal::MaxLogical;
		auto& s = node.Style;

		switch (property)
		{
		case TweenProperty::Width:
			s.Width = UiLength::Pixels(std::clamp(value[0], 0.0f, max));
			MarkLayoutDirty(node.Id);
			return;
		case TweenProperty::Height:
			s.Height = UiLength::Pixels(std::clamp(value[0], 0.0f, max));
			MarkLayoutDirty(node.Id);
			return;
		case TweenProperty::Offset:
			s.Offset = { std::clamp(value[0], -max, max), std::clamp(value[1], -max, max) };
			MarkLayoutDirty(node.Id);
			return;
		case TweenProperty::Translate:
			s.Translate = { std::clamp(value[0], -max, max), std::clamp(value[1], -max, max) };
			node.PaintDirty = true;
			return;
		case TweenProperty::Scale:
			s.Scale = std::clamp(value[0], 0.0f, 1000.0f);
			node.PaintDirty = true;
			return;
		case TweenProperty::Opacity:
			s.Opacity = std::clamp(value[0], 0.0f, 1.0f);
			node.PaintDirty = true;
			MarkVisualDirty(node);
			return;
		}
	}

	void UiDocument::Impl::EndTween(TweenEntry& entry, bool complete, std::vector<std::function<void()>>& finished)
	{
		if (!entry.Group)
		{
			return;
		}

		// Keeps the group alive: the last entry's reference may be the only one.
		const auto held = std::move(entry.Group);
		auto& group = *held;

		if (!complete)
		{
			group.Cancelled = true;
			return;
		}

		if (group.Remaining > 0 && --group.Remaining == 0 && !group.Cancelled && group.OnComplete)
		{
			finished.push_back(std::move(group.OnComplete));
		}
	}

	void UiDocument::Impl::AddTween(UiNodeId id, const UiTweenValues& to, const UiTweenValues& from, float delay, const UiTweenDesc& desc,
		const std::shared_ptr<TweenGroup>& group)
	{
		auto& node = Get(id);
		std::vector<std::function<void()>> unused; // Cancelling never completes a group.

		ForEachValue(to,
			[&](Property slot, const std::array<float, 2>& target)
			{
				const auto property = static_cast<TweenProperty>(slot);

				for (auto it = Tweens.begin(); it != Tweens.end(); ++it)
				{
					if (it->Node == id && it->Property == property)
					{
						EndTween(*it, false, unused);
						Tweens.erase(it);
						break;
					}
				}

				TweenEntry entry;
				entry.Node = id;
				entry.Property = property;
				entry.To = target;
				entry.Delay = delay;
				entry.Seconds = desc.Seconds;
				entry.Ease = desc.Ease;
				entry.Group = group;

				if (const auto start = ValueOf(from, slot))
				{
					entry.From = *start;
					entry.Started = true;
					ApplyTween(node, property, *start);
				}

				if (group)
				{
					++group->Remaining;
				}

				Tweens.push_back(std::move(entry));
			});
	}

	bool UiDocument::Impl::AdvanceTweens(float seconds)
	{
		if (Tweens.empty())
		{
			return false;
		}

		std::vector<std::function<void()>> finished;

		for (std::size_t i = 0; i < Tweens.size();)
		{
			auto& entry = Tweens[i];
			auto* node = Find(entry.Node);

			if (!node)
			{
				EndTween(entry, false, finished);
				Tweens.erase(Tweens.begin() + static_cast<std::ptrdiff_t>(i));
				continue;
			}

			entry.Elapsed += seconds;

			if (entry.Elapsed < entry.Delay)
			{
				++i;
				continue;
			}

			if (!entry.Started)
			{
				// An Auto or percent size starts from its laid-out size.
				const bool size = entry.Property == TweenProperty::Width || entry.Property == TweenProperty::Height;

				if (size)
				{
					RequireLayout();
				}

				entry.From = TweenValue(*node, entry.Property);
				entry.Started = true;
			}

			const float t = entry.Seconds > 0.0f ? std::min(1.0f, (entry.Elapsed - entry.Delay) / entry.Seconds) : 1.0f;
			const float e = t >= 1.0f ? 1.0f : UiEaseValue(entry.Ease, t);
			ApplyTween(*node, entry.Property,
				{ entry.From[0] + (entry.To[0] - entry.From[0]) * e, entry.From[1] + (entry.To[1] - entry.From[1]) * e });

			if (t >= 1.0f)
			{
				EndTween(entry, true, finished);
				Tweens.erase(Tweens.begin() + static_cast<std::ptrdiff_t>(i));
				continue;
			}

			++i;
		}

		for (auto& callback : finished)
		{
			callback();
		}

		return !Tweens.empty();
	}

	void UiDocument::Tween(UiNodeId node, const UiTweenValues& to, const UiTweenDesc& desc, const UiTweenValues& from)
	{
		impl->Get(node);
		ValidateValues(to);
		ValidateValues(from);
		ValidateDesc(desc);
		std::shared_ptr<Impl::TweenGroup> group;

		if (desc.OnComplete)
		{
			group = std::make_shared<Impl::TweenGroup>();
			group->OnComplete = desc.OnComplete;
		}

		impl->AddTween(node, to, from, desc.Delay, desc, group);

		if (group && group->Remaining == 0)
		{
			group->OnComplete(); // Nothing to animate.
		}
	}

	void UiDocument::TweenChildren(UiNodeId parent, const UiTweenValues& to, const UiTweenDesc& desc, const UiTweenValues& from)
	{
		ValidateValues(to);
		ValidateValues(from);
		ValidateDesc(desc);
		const auto children = impl->Get(parent).Children;
		std::shared_ptr<Impl::TweenGroup> group;

		if (desc.OnComplete)
		{
			group = std::make_shared<Impl::TweenGroup>();
			group->OnComplete = desc.OnComplete;
		}

		const std::size_t count = children.size();

		for (std::size_t i = 0; i < count; ++i)
		{
			const auto rank = static_cast<float>(desc.ReverseStagger ? count - 1 - i : i);
			impl->AddTween(children[i], to, from, desc.Delay + desc.Stagger * rank, desc, group);
		}

		if (group && group->Remaining == 0)
		{
			group->OnComplete();
		}
	}

	void UiDocument::StopTweens(UiNodeId node, bool finish)
	{
		std::vector<std::function<void()>> finished;

		for (std::size_t i = 0; i < impl->Tweens.size();)
		{
			auto& entry = impl->Tweens[i];

			if (entry.Node != node)
			{
				++i;
				continue;
			}

			if (auto* target = impl->Find(node); target && finish)
			{
				impl->ApplyTween(*target, entry.Property, entry.To);
			}

			impl->EndTween(entry, finish, finished);
			impl->Tweens.erase(impl->Tweens.begin() + static_cast<std::ptrdiff_t>(i));
		}

		for (auto& callback : finished)
		{
			callback();
		}
	}

	bool UiDocument::IsTweening(UiNodeId node) const
	{
		return std::any_of(impl->Tweens.begin(), impl->Tweens.end(),
			[&](const Impl::TweenEntry& entry)
			{
				return entry.Node == node;
			});
	}

} // namespace Swim::UI
