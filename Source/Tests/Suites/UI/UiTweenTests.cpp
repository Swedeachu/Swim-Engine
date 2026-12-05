#include "Engine/Systems/UI/UiDocument.h"
#include "Tests/Framework/Test.h"

#include <stdexcept>

using namespace Swim::UI;

SWIM_TEST("UI.Tweens", "SizeOpacityAndTranslateEaseWithStaggerTakeoverAndOneCompletion")
{
	SWIM_CHECK_NEAR(UiEaseValue(UiEase::OutCubic, 0.0f), 0.0f, 1e-6f);
	SWIM_CHECK_NEAR(UiEaseValue(UiEase::OutCubic, 1.0f), 1.0f, 1e-6f);
	SWIM_CHECK_NEAR(UiEaseValue(UiEase::InOutQuad, 0.5f), 0.5f, 1e-6f);
	SWIM_CHECK(UiEaseValue(UiEase::OutBack, 0.6f) > 1.0f); // Overshoots.

	UiDocument ui;
	const auto panel = ui.Create(ui.GetRoot());
	UiStyle panelStyle;
	panelStyle.Width = UiLength::Pixels(40.0f);
	panelStyle.Height = UiLength::Pixels(40.0f);
	panelStyle.Background = { 1.0f, 1.0f, 1.0f, 1.0f };
	ui.SetStyle(panel, panelStyle);
	UiNodeId children[3];

	for (auto& child : children)
	{
		child = ui.Create(panel);
		UiStyle style;
		style.Width = UiLength::Pixels(10.0f);
		style.Height = UiLength::Pixels(10.0f);
		ui.SetStyle(child, style);
	}

	ui.Layout({ 400, 400 });

	// The panel grows linearly; a size tween relays the document out as it moves.
	int completed = 0;
	UiTweenDesc grow;
	grow.Seconds = 1.0f;
	grow.Ease = UiEase::Linear;
	grow.OnComplete = [&]
	{
		++completed;
	};
	ui.Tween(panel, { .Width = 140.0f, .Height = 240.0f }, grow);
	SWIM_CHECK(ui.IsTweening(panel) && ui.IsAnimating());
	SWIM_CHECK(ui.Update(0.5f));
	SWIM_CHECK_NEAR(ui.GetBounds(panel).Width, 90.0f, 1e-3f);
	SWIM_CHECK_NEAR(ui.GetBounds(panel).Height, 140.0f, 1e-3f);

	// Children fade in staggered: `from` applies at once, each starts 0.1 s after the last.
	UiTweenDesc fade;
	fade.Seconds = 0.2f;
	fade.Ease = UiEase::Linear;
	fade.Stagger = 0.1f;
	fade.OnComplete = [&]
	{
		completed += 10;
	};
	ui.TweenChildren(
		panel, { .Translate = UiPoint{ 0.0f, 0.0f }, .Opacity = 1.0f }, fade, { .Translate = UiPoint{ 0.0f, 20.0f }, .Opacity = 0.0f });
	SWIM_CHECK_NEAR(ui.GetStyle(children[2]).Opacity, 0.0f, 1e-6f);
	SWIM_CHECK_NEAR(ui.GetStyle(children[2]).Translate.Y, 20.0f, 1e-6f);
	ui.Update(0.1f);
	SWIM_CHECK_NEAR(ui.GetStyle(children[0]).Opacity, 0.5f, 1e-4f);
	SWIM_CHECK_NEAR(ui.GetStyle(children[1]).Opacity, 0.0f, 1e-4f);
	SWIM_CHECK_NEAR(ui.GetStyle(children[2]).Opacity, 0.0f, 1e-4f);

	// Translate is paint-only: the quads move, the layout and hit boxes do not.
	Swim::Text::GlyphAtlas atlas;
	const auto bounds = ui.GetBounds(children[0]);
	ui.Paint(atlas);
	UiStyle childStyle = ui.GetStyle(children[0]);
	childStyle.Background = { 1.0f, 0.0f, 0.0f, 1.0f };
	childStyle.Opacity = 1.0f;
	ui.SetStyle(children[0], childStyle); // Takes nothing over: Opacity is a style write, the tween keeps running.
	bool found = false;

	for (const auto& quad : ui.Paint(atlas))
	{
		if (quad.Node == children[0])
		{
			found = true;
			SWIM_CHECK_NEAR(quad.Bounds.Y, bounds.Y + ui.GetStyle(children[0]).Translate.Y, 1e-3f);
		}
	}

	SWIM_CHECK(found && ui.GetStyle(children[0]).Translate.Y > 0.0f);
	SWIM_CHECK_NEAR(ui.GetBounds(children[0]).Y, bounds.Y, 1e-6f);

	// Taking the panel's height over mid-way cancels the first tween's completion and starts
	// from where it is.
	UiTweenDesc shrink;
	shrink.Seconds = 0.5f;
	shrink.Ease = UiEase::Linear;
	ui.Tween(panel, { .Height = 40.0f }, shrink);
	ui.Update(0.25f);
	SWIM_CHECK_NEAR(ui.GetBounds(panel).Height, 100.0f, 1e-3f); // From 160 (taken over at 0.6 s) halfway to 40.
	ui.Update(1.0f);
	SWIM_CHECK(!ui.IsTweening(panel));
	SWIM_CHECK_NEAR(ui.GetBounds(panel).Width, 140.0f, 1e-3f);
	SWIM_CHECK_NEAR(ui.GetBounds(panel).Height, 40.0f, 1e-3f);
	SWIM_CHECK_EQUAL(completed, 10); // The children's group once; the panel's was taken over.

	// Removed nodes drop their tweens; StopTweens(finish) jumps to the target.
	ui.Tween(children[1], { .Scale = 2.0f }, shrink);
	ui.Remove(children[2]);
	ui.Tween(children[0], { .Opacity = 0.0f }, shrink);
	ui.StopTweens(children[0], true);
	SWIM_CHECK_NEAR(ui.GetStyle(children[0]).Opacity, 0.0f, 1e-6f);
	ui.Update(1.0f);
	SWIM_CHECK(!ui.IsAnimating());
	SWIM_CHECK_THROWS(ui.Tween(panel, { .Opacity = 2.0f }), std::invalid_argument);
}
