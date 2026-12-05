#include "Engine/Systems/Replay/EditExport.h"
#include "Engine/Systems/Replay/EditOps.h"
#include "Engine/Systems/Replay/EditProject.h"
#include "Tests/Framework/Test.h"

#include <set>

using namespace Swim::Replay;

SWIM_TEST("Replay.Export", "BuiltInPresetsAreValidAndRoundTrip")
{
	const auto presets = BuiltInExportPresets();
	SWIM_REQUIRE(presets.size() >= 10u);
	std::set<std::string> ids;

	for (const ExportPreset& preset : presets)
	{
		SWIM_CHECK(ids.insert(preset.Id).second);
		const ExportPreset back = ExportPresetFromJson(ToJson(preset), {});
		SWIM_CHECK_EQUAL(back.Id, preset.Id);
		SWIM_CHECK_EQUAL(back.Codec, preset.Codec);
		SWIM_CHECK_EQUAL(back.Width, preset.Width);
		SWIM_CHECK_EQUAL(back.Samples, preset.Samples);
		SWIM_CHECK(back.RateControl == preset.RateControl);
	}
}

SWIM_TEST("Replay.Export", "PresetsStartFromABaseAndRejectBadSizes")
{
	const auto presets = BuiltInExportPresets();
	auto json = Swim::Tooling::Json::Parse(R"({ "id": "mine", "base": "youtube-1080p60", "fps": 30, "samples": 4 })");
	const ExportPreset mine = ExportPresetFromJson(json, presets);
	SWIM_CHECK_EQUAL(mine.Id, std::string("mine"));
	SWIM_CHECK_EQUAL(mine.Width, 1920u);
	SWIM_CHECK_EQUAL(mine.Fps, 30.0);
	SWIM_CHECK_EQUAL(mine.Samples, 4u);

	bool threw = false;

	try
	{
		ExportPresetFromJson(Swim::Tooling::Json::Parse(R"({ "id": "odd", "width": 1921, "height": 1080 })"), presets);
	}
	catch (const EditError&)
	{
		threw = true;
	}

	SWIM_CHECK(threw);
}

SWIM_TEST("Replay.Export", "ProfilesAndLevelsAreChecked")
{
	const auto presets = BuiltInExportPresets();
	const auto parse = [&](const char* text)
	{
		return ExportPresetFromJson(Swim::Tooling::Json::Parse(text), presets);
	};
	const auto throws = [&](const char* text)
	{
		try
		{
			parse(text);
		}
		catch (const EditError&)
		{
			return true;
		}

		return false;
	};

	const ExportPreset vertical = parse(R"({ "id": "v", "base": "vertical-1080x1920-60" })");
	SWIM_CHECK_EQUAL(vertical.Width, 1080u);
	SWIM_CHECK_EQUAL(vertical.Height, 1920u);
	SWIM_CHECK_EQUAL(ExportVideoProfile(parse(R"({ "id": "b", "base": "youtube-1080p60", "profile": "baseline", "level": "4.1" })")),
		std::string("baseline"));
	SWIM_CHECK_EQUAL(ExportVideoProfile(parse(R"({ "id": "h", "base": "youtube-4k60-hevc" })")), std::string("main10"));
	SWIM_CHECK(throws(R"({ "id": "x", "base": "youtube-1080p60", "profile": "main10" })"));
	SWIM_CHECK(throws(R"({ "id": "x", "base": "youtube-4k60-hevc", "profile": "main" })"));
	SWIM_CHECK(throws(R"({ "id": "x", "base": "youtube-1080p60", "level": "7" })"));
	SWIM_CHECK(throws(R"({ "id": "x", "base": "av1-1080p60", "level": "5.1" })"));
}

SWIM_TEST("Replay.Export", "RangesResolveAndEmptyOnesThrow")
{
	const EditSequence sequence;
	const ExportRange inOut = ResolveExportRange(sequence, ExportRangeKind::InOut, 1.5, 4.0);
	SWIM_CHECK_EQUAL(inOut.Start, 1.5);
	SWIM_CHECK_EQUAL(inOut.End, 4.0);

	const auto throws = [&](ExportRangeKind kind, std::optional<double> start, std::optional<double> end)
	{
		try
		{
			ResolveExportRange(sequence, kind, start, end);
		}
		catch (const EditError&)
		{
			return true;
		}

		return false;
	};

	SWIM_CHECK(throws(ExportRangeKind::Timeline, {}, {})); // Nothing on the timeline.
	SWIM_CHECK(throws(ExportRangeKind::InOut, 2.0, 2.0));
	SWIM_CHECK(throws(ExportRangeKind::InOut, 2.0, {}));
	SWIM_CHECK(throws(ExportRangeKind::Selection, {}, {}));
}
