#include "Tests/Framework/Test.h"

#include "Editor/Core/ViewMode.h"

using namespace SwimEditor;

SWIM_TEST("Editor", "ViewModesLeadBack")
{
	ViewModes modes;
	modes.Toggle(ViewMode::FullScreen);
	SWIM_CHECK(modes.IsFull());
	modes.Toggle(ViewMode::FullScreen);
	SWIM_CHECK(modes.Get() == ViewMode::Normal);

	// Out of the full screen to what was there before it.
	modes.Set(ViewMode::Maximized);
	modes.Set(ViewMode::FullScreen);
	modes.Set(ViewMode::FullScreen);
	modes.Leave();
	SWIM_CHECK(modes.Get() == ViewMode::Maximized);
	modes.Leave();
	SWIM_CHECK(modes.Get() == ViewMode::Normal);

	for (const ViewMode mode : { ViewMode::Normal, ViewMode::Maximized, ViewMode::FullScreen })
	{
		SWIM_CHECK(ReadViewMode(ToString(mode)) == mode);
	}

	SWIM_CHECK(!ReadViewMode("Large"));
}

SWIM_TEST("Editor", "StoppingLeavesTheFullScreen")
{
	const ViewMode all[] = { ViewMode::Normal, ViewMode::Maximized, ViewMode::FullScreen };

	for (const ViewMode start : all)
	{
		for (const ViewMode wanted : all)
		{
			for (const ViewMode chosen : all)
			{
				ViewModes modes;
				modes.Set(start);
				modes.PlayStarted(wanted);
				SWIM_CHECK(modes.Get() == (wanted == ViewMode::Normal ? start : wanted));
				modes.Set(chosen);
				modes.PlayStopped();
				SWIM_CHECK(!modes.IsFull());
			}
		}
	}

	// What Play itself opened is closed again, also from a full screen on top of it.
	ViewModes modes;
	modes.PlayStarted(ViewMode::Maximized);
	modes.Set(ViewMode::FullScreen);
	modes.PlayStopped();
	SWIM_CHECK(modes.Get() == ViewMode::Normal);

	// What a person opened while playing stays.
	modes.PlayStarted(ViewMode::Normal);
	modes.Set(ViewMode::Maximized);
	modes.PlayStopped();
	SWIM_CHECK(modes.Get() == ViewMode::Maximized);
}

SWIM_TEST("Editor", "ViewNoticeComesAndGoes")
{
	ViewNotice notice;
	double now = 10.0;
	const auto run = [&](double seconds, bool wanted)
	{
		for (double t = 0.0; t < seconds; t += 0.01)
		{
			now += 0.01;
			notice.Update(now, 0.01, wanted);
		}
	};
	run(1.0, false);
	SWIM_CHECK(notice.GetStrength() == 0.0f);
	notice.Show(now);
	run(0.1, false);
	SWIM_CHECK(notice.GetStrength() > 0.1f && notice.GetStrength() < 0.6f);
	run(1.0, false);
	SWIM_CHECK(notice.GetStrength() == 1.0f);
	run(3.0, false);
	SWIM_CHECK(notice.GetStrength() == 0.0f);

	// The pointer at the top edge.
	run(5.0, true);
	SWIM_CHECK(notice.GetStrength() == 1.0f);
	run(2.0, false);
	SWIM_CHECK(notice.GetStrength() == 0.0f);
	notice.Show(now);
	run(0.5, false);
	notice.Hide();
	run(0.1, false);
	SWIM_CHECK(notice.GetStrength() == 0.0f);
}
