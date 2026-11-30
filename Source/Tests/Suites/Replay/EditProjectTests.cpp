#include "Engine/Systems/Replay/EditAudio.h"
#include "Engine/Systems/Replay/EditMigration.h"
#include "Engine/Systems/Replay/EditOps.h"
#include "Engine/Systems/Replay/EditPlayer.h"
#include "Engine/Systems/Replay/EditProject.h"
#include "Engine/Systems/Replay/EditThumbnails.h"
#include "Engine/Systems/Replay/EditTools.h"
#include "Engine/Systems/Replay/EditValidation.h"
#include "Engine/Systems/Replay/ReplayRecorder.h"
#include "Tests/Framework/Test.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <thread>

using namespace Swim::Replay;
using Swim::Tooling::Json;

namespace
{

	struct TempDir
	{
		explicit TempDir(const char* name) : Path(std::filesystem::temp_directory_path() / name)
		{
			std::error_code ignored;
			std::filesystem::remove_all(Path, ignored);
			std::filesystem::create_directories(Path);
		}

		~TempDir()
		{
			std::error_code ignored;
			std::filesystem::remove_all(Path, ignored);
		}

		std::filesystem::path Path;
	};

	class SlideSource : public IReplayCaptureSource
	{
	  public:
		void Capture(ReplayCapture& capture) override
		{
			NodeState& node = capture.Node(10);
			node.Kind = capture.Name("mesh");
			node.Pose.Position = { static_cast<float>(capture.GetTime()), 0.0f, 0.0f };
			const std::uint8_t bytes[] = { 1, 2, 3, 4 };
			node.Assets = { capture.Asset(AssetKind::Mesh, "Procedural/box", bytes) };
		}
	};

	void RecordSlide(const std::filesystem::path& path, double seconds)
	{
		SlideSource source;
		ReplayRecorder recorder;
		SWIM_REQUIRE(recorder.Start(path, {}));
		recorder.AddSource(source);

		for (int frame = 0; frame <= static_cast<int>(seconds * 10.0 + 0.5); ++frame)
		{
			recorder.Capture(frame * 0.1);
		}

		SWIM_REQUIRE(recorder.Stop());
	}

	Json Content(const EditProject& project);

	// A project folder with two 4 s recordings and a 10 s audio file in the bin.
	struct Fixture
	{
		explicit Fixture(const char* name) : Dir(name)
		{
			RecordSlide(Dir.Path / "one.swrp", 4.0);
			RecordSlide(Dir.Path / "two.swrp", 4.0);
			std::ofstream(Dir.Path / "song.wav") << "not really audio";
			Project.SetFolder(Dir.Path / "edit");
			SWIM_REQUIRE(Store.Open(Project.AssetFolder()));
			One = ImportMedia(Project, Dir.Path / "one.swrp", BinKind::Recording, &Store).Id;
			Two = ImportMedia(Project, Dir.Path / "two.swrp", BinKind::Recording, &Store).Id;
			Song = ImportMedia(Project, Dir.Path / "song.wav", BinKind::Audio, nullptr, 10.0).Id;
		}

		EditSequence& Main() { return Project.GetMain(); }

		const EditClip& Clip(ClipId id) { return *Main().FindClip(id); }

		// Runs one undoable edit and checks undo restores the project exactly, then redoes it.
		template <typename F> auto Edit(F&& change)
		{
			const Json before = Content(Project);
			decltype(change(Project.GetMain())) result{};
			ApplyEdit(Project,
				[&](EditProject&)
				{
					result = change(Project.GetMain());
				});
			const Json after = Content(Project);
			SWIM_CHECK(ValidateSequence(Main()).empty());
			SWIM_REQUIRE(Project.Undo());
			SWIM_CHECK(Content(Project) == before);
			SWIM_REQUIRE(Project.Redo());
			SWIM_CHECK(Content(Project) == after);
			return result;
		}

		TempDir Dir;
		EditProject Project;
		ReplayAssetStore Store;
		std::string One;
		std::string Two;
		std::string Song;
	};

	// The project without its id counter (ids are never reused, so undo keeps it moving).
	Json Content(const EditProject& project)
	{
		Json j = project.ToJson();
		j["nextId"] = 0;
		return j;
	}

	double TrackLength(const EditTrack& track)
	{
		double end = 0.0;

		for (const EditClip& c : track.Clips)
		{
			end = std::max(end, c.End());
		}

		return end;
	}

} // namespace

SWIM_TEST("Replay.Edit", "ImportInsertOverwriteRazorAndTrim")
{
	Fixture f("swim-edit-ops-a");
	SWIM_CHECK(f.Project.Bin.size() == 3 && f.Project.FindBin(f.One)->Duration == 4.0);
	SWIM_CHECK(std::filesystem::is_regular_file(f.Project.Resolve(f.Project.FindBin(f.One)->Path))); // Copied into media/.
	SWIM_CHECK(f.Store.GetCount() == 1);															 // The shared mesh, once.

	const ClipId a = f.Edit(
		[&](EditSequence& s)
		{
			return InsertClip(f.Project, s, "V1", f.One, 0.0, -1.0, 0.0);
		});
	const ClipId b = f.Edit(
		[&](EditSequence& s)
		{
			return InsertClip(f.Project, s, "V1", f.Two, 1.0, 3.0, 4.0);
		});
	SWIM_CHECK(f.Clip(a).Duration == 4.0 && f.Clip(b).Start == 4.0 && f.Clip(b).Duration == 2.0);
	SWIM_CHECK_THROWS(InsertClip(f.Project, f.Main(), "A1", f.One, 0.0, 1.0, 0.0), EditError);

	// Overwrite across the cut trims both neighbours (b keeps its content in place).
	const ClipId o = f.Edit(
		[&](EditSequence& s)
		{
			return InsertClip(f.Project, s, "V1", f.Two, 0.0, 1.0, 3.5);
		});
	SWIM_CHECK_NEAR(f.Clip(a).Duration, 3.5, 1e-9);
	SWIM_CHECK_NEAR(f.Clip(b).Start, 4.5, 1e-9);
	SWIM_CHECK_NEAR(f.Clip(b).SourceIn, 1.5, 1e-9);
	SWIM_CHECK_NEAR(f.Clip(o).Duration, 1.0, 1e-9);

	// Insert splits what it lands in and pushes the rest right by its length.
	const double before = TrackLength(*f.Main().FindTrack("V1"));
	f.Edit(
		[&](EditSequence& s)
		{
			return InsertClip(f.Project, s, "V1", f.One, 0.0, 1.0, 1.0, true);
		});
	SWIM_CHECK_NEAR(TrackLength(*f.Main().FindTrack("V1")), before + 1.0, 1e-9);
	SWIM_CHECK_NEAR(f.Clip(a).Duration, 1.0, 1e-9);
	SWIM_CHECK(f.Main().FindTrack("V1")->Clips.size() == 5);

	// Razor: the halves add up and the content is continuous.
	const EditClip whole = f.Clip(b);
	const ClipId right = f.Edit(
		[&](EditSequence& s)
		{
			return SplitClip(f.Project, s, b, whole.Start + 0.5);
		});
	SWIM_CHECK_NEAR(f.Clip(b).Duration + f.Clip(right).Duration, whole.Duration, 1e-9);
	SWIM_CHECK_NEAR(f.Clip(right).SourceIn, whole.SourceAt(whole.Start + 0.5), 1e-9);
	SWIM_CHECK_THROWS(SplitClip(f.Project, f.Main(), b, f.Clip(b).Start), EditError);
	const auto cuts = f.Edit(
		[&](EditSequence& s)
		{
			return SplitAt(f.Project, s, 0.5);
		});
	SWIM_CHECK(cuts.size() == 1);

	// Trim: no-ripple stops at the neighbour and the source; ripple moves what follows.
	const EditClip last = f.Clip(right);
	f.Edit(
		[&](EditSequence& s)
		{
			TrimClip(f.Project, s, right, ClipEdge::Out, last.Start + 100.0, false);
			return 0;
		});
	SWIM_CHECK_NEAR(f.Clip(right).SourceHigh(), 4.0, 1e-9); // Source end.
	f.Edit(
		[&](EditSequence& s)
		{
			TrimClip(f.Project, s, right, ClipEdge::In, 0.0, false);
			return 0;
		});
	SWIM_CHECK_NEAR(f.Clip(right).Start, f.Clip(b).End(), 1e-9); // Stopped at the previous clip.
	const ClipId first = f.Main().FindTrack("V1")->Clips.front().Id;
	const EditClip head = f.Clip(first);
	const double rest = TrackLength(*f.Main().FindTrack("V1"));
	f.Edit(
		[&](EditSequence& s)
		{
			TrimClip(f.Project, s, first, ClipEdge::Out, head.Start + 0.25, true);
			return 0;
		});
	SWIM_CHECK_NEAR(TrackLength(*f.Main().FindTrack("V1")), rest - (head.Duration - 0.25), 1e-9);
	f.Edit(
		[&](EditSequence& s)
		{
			TrimClip(f.Project, s, first, ClipEdge::In, -5.0, true);
			return 0;
		});
	SWIM_CHECK_NEAR(f.Clip(first).SourceIn, 0.0, 1e-9); // Can't go before the source.
}

SWIM_TEST("Replay.Edit", "MoveCopyDeleteSlipSlideSpeedFreezeNest")
{
	Fixture f("swim-edit-ops-b");
	ClipId c[3];

	for (int i = 0; i < 3; ++i)
	{
		c[i] = f.Edit(
			[&](EditSequence& s)
			{
				return InsertClip(f.Project, s, "V1", f.One, 1.0, 3.0, 2.0 * i);
			});
	}

	f.Edit(
		[&](EditSequence& s)
		{
			return AddTrack(s, TrackKind::Video);
		});
	SWIM_CHECK(f.Main().FindTrack("V2") && f.Main().Tracks[1].Id == "V2"); // Video tracks stack above V1.

	// Snapping to clip edges, markers and the beat grid.
	SWIM_CHECK(SnapTime(f.Main(), 2.03, 0.05) == 2.0);
	SWIM_CHECK(SnapTime(f.Main(), 2.3, 0.05) == 2.3);
	f.Main().Grid.Bpm = 120.0;
	SWIM_CHECK(SnapTime(f.Main(), 2.48, 0.05) == 2.5);

	// Move across tracks; a group moves together.
	f.Edit(
		[&](EditSequence& s)
		{
			MoveClip(f.Project, s, c[2], 7.0, "V2");
			return 0;
		});
	SWIM_CHECK(f.Main().FindTrack("V2")->Find(c[2]) && f.Clip(c[2]).Start == 7.0);
	f.Edit(
		[&](EditSequence& s)
		{
			return GroupClips(f.Project, s, { c[0], c[2] });
		});
	f.Edit(
		[&](EditSequence& s)
		{
			MoveClip(f.Project, s, c[0], 0.5);
			return 0;
		});
	SWIM_CHECK(f.Clip(c[0]).Start == 0.5 && f.Clip(c[2]).Start == 7.5);
	f.Edit(
		[&](EditSequence& s)
		{
			UngroupClips(s, { c[0], c[2] });
			MoveClip(f.Project, s, c[0], 0.0);
			return 0;
		});

	// Copy and paste carry the clip's keys; duplicate lands after the selection.
	f.Main().FindClip(c[1])->Effects.Floats["flash"].Set(1.5, 0.8f);
	f.Main().FindClip(c[1])->Project.Cameras["cam"].Name = "cam";
	const auto board = CopyClips(f.Main(), { c[1] });
	const auto pasted = f.Edit(
		[&](EditSequence& s)
		{
			return PasteClips(f.Project, s, board, 12.0);
		});
	SWIM_REQUIRE(pasted.size() == 1);
	SWIM_CHECK(pasted[0] != c[1] && f.Clip(pasted[0]).Start == 12.0 && f.Clip(pasted[0]).Effects.Floats.contains("flash"));
	SWIM_CHECK(f.Clip(pasted[0]).Project.Cameras.contains("cam"));
	const auto dup = f.Edit(
		[&](EditSequence& s)
		{
			return DuplicateClips(f.Project, s, { c[1] });
		});
	SWIM_CHECK(f.Clip(dup[0]).Start == f.Clip(c[1]).End());

	// Delete with ripple closes the gap on its track.
	const double duplicated = f.Clip(dup[0]).Start;
	const double gap = f.Clip(c[1]).Duration; // The grouped move overwrote its first half second.
	f.Edit(
		[&](EditSequence& s)
		{
			DeleteClips(f.Project, s, { c[1] }, true);
			return 0;
		});
	SWIM_CHECK(!f.Main().FindClip(c[1]));
	SWIM_CHECK_NEAR(gap, 1.5, 1e-9);
	SWIM_CHECK_NEAR(f.Clip(dup[0]).Start, duplicated - gap, 1e-9);

	// Slip moves the content only, within the source.
	const EditClip before = f.Clip(c[0]);
	f.Edit(
		[&](EditSequence& s)
		{
			SlipClip(f.Project, s, c[0], 5.0);
			return 0;
		});
	SWIM_CHECK(f.Clip(c[0]).Start == before.Start && f.Clip(c[0]).Duration == before.Duration);
	SWIM_CHECK_NEAR(f.Clip(c[0]).SourceHigh(), 4.0, 1e-9);

	// Slide between touching neighbours: they follow, the total stays.
	const ClipId x = f.Edit(
		[&](EditSequence& s)
		{
			return InsertClip(f.Project, s, "V1", f.Two, 0.0, 1.0, 20.0);
		});
	const ClipId y = f.Edit(
		[&](EditSequence& s)
		{
			return InsertClip(f.Project, s, "V1", f.Two, 1.0, 2.0, 21.0);
		});
	const ClipId z = f.Edit(
		[&](EditSequence& s)
		{
			return InsertClip(f.Project, s, "V1", f.Two, 2.0, 3.0, 22.0);
		});
	f.Edit(
		[&](EditSequence& s)
		{
			SlideClip(f.Project, s, y, 0.25);
			return 0;
		});
	SWIM_CHECK_NEAR(f.Clip(x).Duration, 1.25, 1e-9);
	SWIM_CHECK_NEAR(f.Clip(y).Start, 21.25, 1e-9);
	SWIM_CHECK_NEAR(f.Clip(z).Start, 22.25, 1e-9);
	SWIM_CHECK_NEAR(f.Clip(z).Duration, 0.75, 1e-9);
	SWIM_CHECK_NEAR(f.Clip(z).SourceIn, 2.25, 1e-9);
	SWIM_CHECK_NEAR(f.Clip(z).End(), 23.0, 1e-9);

	// Speed keeps the source range; reverse plays it backwards from the end.
	f.Edit(
		[&](EditSequence& s)
		{
			SetClipSpeed(f.Project, s, z, 2.0, true);
			return 0;
		});
	SWIM_CHECK_NEAR(f.Clip(z).Duration, 0.375, 1e-9);
	SWIM_CHECK_NEAR(f.Clip(z).SourceHigh() - f.Clip(z).SourceLow(), 0.75, 1e-9);
	f.Edit(
		[&](EditSequence& s)
		{
			SetClipSpeed(f.Project, s, z, -1.0, true);
			return 0;
		});
	SWIM_CHECK_NEAR(f.Clip(z).SourceAt(f.Clip(z).Start), 3.0, 1e-9);
	SWIM_CHECK_NEAR(f.Clip(z).SourceAt(f.Clip(z).End()), 2.25, 1e-9);

	// Freeze holds one source time.
	const ClipId held = f.Edit(
		[&](EditSequence& s)
		{
			FreezeClip(f.Project, s, x, 20.5);
			return s.FindTrack("V1")->At(20.75)->Id;
		});
	SWIM_CHECK(f.Clip(held).Freeze && f.Clip(held).SourceAt(20.6) == f.Clip(held).SourceAt(21.0));

	// Audio can't change speed; the failed edit leaves nothing behind.
	const ClipId song = f.Edit(
		[&](EditSequence& s)
		{
			return InsertClip(f.Project, s, "A1", f.Song, 0.0, -1.0, 0.0);
		});
	SWIM_CHECK(f.Clip(song).Duration == 10.0);
	const Json unchanged = f.Project.ToJson();
	SWIM_CHECK_THROWS(ApplyEdit(f.Project,
						  [&](EditProject&)
						  {
							  SetClipSpeed(f.Project, f.Main(), song, 2.0, false);
						  }),
		EditError);
	SWIM_CHECK(f.Project.ToJson() == unchanged);

	// Time remap: slow motion makes the clip's source longer.
	f.Edit(
		[&](EditSequence& s)
		{
			Track<float> scale;
			scale.Set(0.0, 0.5f);
			SetClipTimeScale(f.Project, s, x, scale);
			return 0;
		});
	SWIM_CHECK(!f.Clip(x).Project.TimeRemap.empty() && SourceLength(f.Project, f.Clip(x)) > 7.9);

	// Beat markers from the grid.
	SWIM_CHECK(f.Edit(
				   [&](EditSequence& s)
				   {
					   return AddBeatMarkers(s, 0.0, 2.0, false);
				   }) == 5);
	SWIM_CHECK(f.Edit(
				   [&](EditSequence& s)
				   {
					   return AddBeatMarkers(s, 0.0, 4.0, true);
				   }) == 3);
	SWIM_CHECK(f.Main().Markers.front().Name == "1.1" || f.Main().Markers.front().Name == "Bar 1");

	// Nest: the clips become one sequence clip over their range.
	const std::string nest = f.Edit(
		[&](EditSequence& s)
		{
			return NestClips(f.Project, s, { x, y });
		});
	SWIM_REQUIRE(f.Project.FindSequence(nest));
	SWIM_CHECK(!f.Main().FindClip(x) && f.Project.FindSequence(nest)->FindClip(x));
	const EditClip* nested = f.Main().FindTrack("V1")->At(20.1);
	SWIM_REQUIRE(nested);
	SWIM_CHECK(nested->Source == "seq:" + nest && nested->Start == 20.0);

	// The project folder round-trips, and autosave writes only when changed.
	std::string error;
	SWIM_REQUIRE(f.Project.Save(f.Project.GetFolder(), &error));
	EditProject loaded;
	SWIM_REQUIRE(loaded.Load(f.Project.GetFolder(), &error));
	SWIM_CHECK(loaded.ToJson() == f.Project.ToJson());
	SWIM_CHECK(!loaded.Autosave(1000.0));
	ApplyEdit(loaded,
		[](EditProject& p)
		{
			AddMarker(p.GetMain(), { "cue", 1.0, "cue", {} });
		});
	SWIM_CHECK(loaded.Autosave(1000.0) && std::filesystem::is_regular_file(loaded.GetFolder() / EditProject::AutosaveFile));
	SWIM_CHECK(!loaded.Autosave(1001.0));
}

namespace
{

	// 20 s at 120 BPM: a decaying 60 Hz kick on every beat, a noise snare on beats 2 and 4,
	// quiet ticks on the off-beats, and the second half louder.
	std::vector<float> SyntheticSong(double rate)
	{
		const auto count = static_cast<std::size_t>(20.0 * rate);
		std::vector<float> mono(count, 0.0f);
		std::uint32_t noise = 12345;
		const auto random = [&]
		{
			noise = noise * 1664525u + 1013904223u;
			return static_cast<float>(noise >> 8) / static_cast<float>(1u << 24) * 2.0f - 1.0f;
		};

		for (std::size_t i = 0; i < count; ++i)
		{
			const double t = static_cast<double>(i) / rate;
			const double beat = std::fmod(t, 0.5);
			const int index = static_cast<int>(t / 0.5);
			const float loud = t >= 10.0 ? 1.0f : 0.5f;
			float s = 0.8f * static_cast<float>(std::exp(-beat * 20.0) * std::sin(2.0 * 3.14159265 * 60.0 * beat));

			if (index % 2 == 1)
			{
				s += 0.4f * static_cast<float>(std::exp(-beat * 30.0)) * random();
			}

			const double offbeat = std::fmod(t + 0.25, 0.5);
			s += 0.1f * static_cast<float>(std::exp(-offbeat * 80.0)) * (i % 2 ? 1.0f : -1.0f);
			mono[i] = std::clamp(s * loud, -1.0f, 1.0f);
		}

		return mono;
	}

	bool NearAny(double t, const std::vector<double>& times, double tolerance)
	{
		return std::any_of(times.begin(), times.end(),
			[&](double x)
			{
				return std::abs(x - t) <= tolerance;
			});
	}

} // namespace

SWIM_TEST("Replay.Edit", "AudioAnalysisPeaksRhythmAndTimelineTools")
{
	constexpr double rate = 22050.0;
	const std::vector<float> song = SyntheticSong(rate);
	AudioAnalysis a = AnalyzeWaveform(song, rate);
	SWIM_REQUIRE(a.Peaks.size() >= 3);
	SWIM_CHECK_NEAR(a.Peaks[0].BucketsPerSecond, 200.0, 1e-9);
	SWIM_CHECK_NEAR(a.Peaks[1].BucketsPerSecond, 50.0, 1e-9);
	SWIM_CHECK(a.Peaks[0].Min.size() == 4000 && a.Peaks[1].Min.size() == 1000);
	SWIM_CHECK(a.PeakLevel(40.0) == &a.Peaks[1]);
	const AudioPeaks range = a.PeakRange(10.0, 11.0, 10.0);
	SWIM_CHECK(range.Max.size() == 10 && range.Max[0] > 0.5f && range.Min[0] < -0.5f);
	SWIM_CHECK(!a.HasRhythm);

	a.Source = "aud-x";
	AnalyzeRhythm(a, song);
	SWIM_CHECK(a.HasRhythm);
	SWIM_CHECK_NEAR(a.Bpm, 120.0, 2.0);
	SWIM_CHECK(a.Bars.size() * 4 <= a.Beats.size() + 4 && !a.Bars.empty());
	const auto& kicks = a.OnsetsOf(OnsetBand::Low);
	SWIM_CHECK(kicks.size() >= 30 && kicks.size() <= 45);
	std::size_t onBeat = 0;

	for (const double k : kicks)
	{
		onBeat += std::abs(k / 0.5 - std::round(k / 0.5)) * 0.5 < 0.06 ? 1 : 0;
	}

	SWIM_CHECK(onBeat * 10 >= kicks.size() * 9);
	SWIM_CHECK(!a.OnsetsOf(OnsetBand::Mid).empty());
	SWIM_CHECK(a.Energy.size() == 80 && a.Energy[60] > a.Energy[20] * 1.5f);
	SWIM_CHECK(!a.Sections.empty() && a.Sections[0].Time == 0.0 && !a.Sections[0].Name.empty());

	// File round trip (times rounded to 0.1 ms, peaks to thousandths).
	const AudioAnalysis back = AudioAnalysis::FromJson(Json::Parse(a.ToJson().Dump()));
	SWIM_CHECK(back.Peaks.size() == a.Peaks.size() && back.Beats.size() == a.Beats.size());
	SWIM_CHECK_NEAR(back.Beats.back(), a.Beats.back(), 1e-4);
	SWIM_CHECK(back.OnsetsOf(OnsetBand::Low).size() == kicks.size() && back.Sections.size() == a.Sections.size());

	// The drawing summary (the concept UI's shape).
	const Json summary = a.Summary(2.0, 6.0, 25.0);
	SWIM_CHECK(summary["peaks"].Size() == 100 && summary["length"].AsNumber() == 4.0 && summary["offset"].AsNumber() == 2.0);
	SWIM_CHECK(summary["beats"].Size() >= 7 && summary["kicks"].Size() >= 6 && summary["energy"].Size() == 16);
	SWIM_CHECK(summary["sections"].Size() >= 1 && summary["sections"][0]["t"].AsNumber() == 0.0);

	// Tap tempo and nudging.
	double bpm = 0.0;
	double phase = 0.0;
	const double taps[] = { 0.11, 0.6, 1.1, 1.61 };
	SWIM_CHECK(TempoFromTaps(taps, bpm, phase));
	SWIM_CHECK_NEAR(bpm, 120.0, 1.0);
	SWIM_CHECK_NEAR(phase, 0.1, 0.02);
	AudioAnalysis nudged = a;
	nudged.SetRhythm(120.0, 1.0, 4);
	SWIM_CHECK_NEAR(nudged.Phase, 0.0, 1e-9);
	SWIM_CHECK(nudged.Edited && NearAny(1.0, nudged.Bars, 1e-9) && NearAny(3.0, nudged.Bars, 1e-9) && !NearAny(1.5, nudged.Bars, 1e-3));
	nudged.SetDownbeat(1.49);
	SWIM_CHECK(NearAny(1.5, nudged.Bars, 1e-9) && !NearAny(1.0, nudged.Bars, 1e-3));

	// On the timeline: the song from 0.5 s placed at 1 s.
	Fixture f("swim-edit-audio");
	a.Source = f.Song;
	a.SetRhythm(120.0, 0.0, 4); // An exact grid: bars at 0, 2, 4... source seconds.
	f.Project.Analyses[f.Song] = a;
	const ClipId music = f.Edit(
		[&](EditSequence& s)
		{
			return InsertClip(f.Project, s, "A1", f.Song, 0.5, 8.5, 1.0);
		});
	const TimelineGrid grid = ActiveGrid(f.Project, f.Main(), 2.0);
	SWIM_CHECK_NEAR(grid.Bpm, 120.0, 1e-9);
	SWIM_CHECK_NEAR(grid.Offset, 0.5, 1e-9);					 // Source bar 0 lands at 1 - 0.5.
	SWIM_CHECK(ActiveGrid(f.Project, f.Main(), 0.5).Bpm == 0.0); // No clip there, no sequence grid yet.
	const auto kickTimes = ClipAnalysisTimes(f.Project, f.Clip(music), "kick");
	SWIM_CHECK(!kickTimes.empty() && kickTimes.front() >= 1.0 && kickTimes.back() <= 9.0);

	f.Edit(
		[&](EditSequence& s)
		{
			PromoteGrid(f.Project, s, music);
			return 0;
		});
	SWIM_CHECK_NEAR(f.Main().Grid.Bpm, 120.0, 1e-9);
	const std::size_t markers = f.Edit(
		[&](EditSequence& s)
		{
			return MarkersFromAnalysis(f.Project, s, music, { "bars", "section" });
		});
	SWIM_CHECK(markers >= 4);
	SWIM_CHECK(std::count_if(f.Main().Markers.begin(), f.Main().Markers.end(),
				   [](const EditMarker& m)
				   {
					   return m.Kind == "bar";
				   }) == 4); // 2.5, 4.5, 6.5, 8.5.

	// Cut on every bar, then a cut nudged off the grid snaps back with a roll.
	const ClipId video = f.Edit(
		[&](EditSequence& s)
		{
			return InsertClip(f.Project, s, "V1", f.One, 0.0, 4.0, 0.0);
		});
	const auto parts = f.Edit(
		[&](EditSequence& s)
		{
			return CutOnBeats(f.Project, s, video, 4);
		});
	SWIM_REQUIRE(parts.size() == 2); // 0.5 and 2.5.
	SWIM_CHECK_NEAR(f.Clip(parts[0]).Start, 0.5, 1e-9);
	SWIM_CHECK_NEAR(f.Clip(parts[1]).Start, 2.5, 1e-9);
	f.Edit(
		[&](EditSequence& s)
		{
			TrimClip(f.Project, s, parts[1], ClipEdge::In, 2.6, false);
			TrimClip(f.Project, s, parts[0], ClipEdge::Out, 2.6, false);
			return 0;
		});
	const std::size_t snapped = f.Edit(
		[&](EditSequence& s)
		{
			return SnapCutsToBeats(f.Project, s, { parts[1] }, 0.2);
		});
	SWIM_CHECK(snapped == 1);
	SWIM_CHECK_NEAR(f.Clip(parts[1]).Start, 2.5, 1e-9);
	SWIM_CHECK_NEAR(f.Clip(parts[0]).End(), 2.5, 1e-9);

	// Ramps on kicks and FX on snares.
	const double hits[] = { 1.0, 1.1, 3.0 };
	const std::size_t ramps = f.Edit(
		[&](EditSequence& s)
		{
			return RampsOnHits(f.Project, s, parts[1], hits, 0.5f, 0.2);
		});
	SWIM_CHECK(ramps == 1); // Only 3.0 is inside that part.
	SWIM_CHECK(f.Clip(parts[1]).Project.TimeScale.Keys.size() == 3);
	const std::size_t fx = f.Edit(
		[&](EditSequence& s)
		{
			return FxOnHits(s, "F1", hits, FxPreset("impact_small"));
		});
	SWIM_CHECK(fx >= 3 && f.Main().FindTrack("F1")->Fx.size() == fx);

	// The cache saves with the project and comes back.
	SWIM_REQUIRE(f.Project.Save(f.Project.GetFolder()));
	EditProject loaded;
	SWIM_REQUIRE(loaded.Load(f.Project.GetFolder()));
	SWIM_REQUIRE(loaded.Analyses.contains(f.Song));
	SWIM_CHECK(loaded.Analyses[f.Song].Bars.size() == a.Bars.size());

	// A waveform-only analysis (its rhythm still running) is never saved as final: after a
	// reload it is missing, so it is requested again.
	AudioAnalysis partial = AnalyzeWaveform(song, rate);
	partial.Source = f.Song;
	f.Project.Analyses[f.Song] = partial;
	SWIM_REQUIRE(f.Project.Save(f.Project.GetFolder()));
	EditProject reloaded;
	SWIM_REQUIRE(reloaded.Load(f.Project.GetFolder()));
	SWIM_CHECK(!reloaded.Analyses.contains(f.Song));
	f.Project.Analyses[f.Song] = a;

	// The background analyzer: waveform first, then everything.
	AudioAnalyzer analyzer(
		[&](const std::filesystem::path&, std::vector<float>& mono, double& sampleRate, std::string&)
		{
			mono = song;
			sampleRate = rate;
			return true;
		});
	analyzer.Request("aud-bg", "song.wav");
	SWIM_REQUIRE(analyzer.Wait(60.0));
	EditProject target;
	SWIM_CHECK(analyzer.Collect(target) == 1);
	SWIM_CHECK(target.Analyses["aud-bg"].HasRhythm && target.Analyses["aud-bg"].Source == "aud-bg");
	AudioAnalyzer failing(nullptr);
	failing.Request("aud-none", "missing.wav");
	SWIM_REQUIRE(failing.Wait(10.0));
	SWIM_CHECK(!failing.GetError("aud-none").empty());
}

SWIM_TEST("Replay.Edit", "PlayerCompositesTransitionsEffectsAudioAndFx")
{
	Fixture f("swim-edit-player");
	ClipId a = NoClip;
	ClipId b = NoClip;
	ClipId adjust = NoClip;
	ApplyEdit(f.Project,
		[&](EditProject& p)
		{
			EditSequence& s = p.GetMain();
			a = InsertClip(p, s, "V1", f.One, 0.0, 3.0, 0.0);
			const std::string v2 = AddTrack(s, TrackKind::Video);
			b = InsertClip(p, s, v2, f.Two, 0.0, 1.0, 1.0);
			adjust = AddAdjustmentClip(p, s, "X1", 0.0, 4.0);
			s.FindClip(adjust)->Effects.Floats["exposure"].Set(0.0, 1.0f);
			s.FindClip(a)->Effects.Floats["vignette"].Set(0.0, 0.3f);
		});

	auto store = std::make_shared<ReplayAssetStore>();
	SWIM_REQUIRE(store->Open(f.Project.AssetFolder()));
	EditPlayer player({ .Store = store });
	player.Open(f.Project);
	SWIM_CHECK_NEAR(player.GetLength(), 4.0, 1e-9);

	// The top-most clip shows at its source time; adjustments and clip effects layer.
	player.Seek(0.5);
	const EditView* v = &player.GetView();
	SWIM_REQUIRE(v->PrimaryClip == a && v->Primary);
	SWIM_CHECK_NEAR(v->Primary->GetTime(), 0.5, 1e-6);
	SWIM_CHECK(v->Primary->GetAssetStore() == store); // Assets resolve from the project's store, no host needed.
	SWIM_CHECK_NEAR(v->Effects.Exposure, 1.0f, 1e-6f);
	SWIM_CHECK_NEAR(v->Effects.Vignette, 0.3f, 1e-6f);
	SWIM_CHECK(v->NextClip == b && v->Next && std::abs(v->Next->GetTime()) < 1e-6); // Preloaded at its start.
	player.Seek(1.5);
	SWIM_CHECK(v->PrimaryClip == b && v->Primary && std::abs(v->Primary->GetTime() - 0.5) < 1e-6);
	SWIM_CHECK_NEAR(v->Effects.Vignette, 0.0f, 1e-6f); // b has no vignette.
	SWIM_CHECK(player.GetError(b).empty());

	// Background opening: a seek shows the clip once its player is ready, never waiting for it,
	// and an edit while it opens is applied when it arrives.
	{
		EditPlayer background({ .Store = store, .BackgroundOpen = true });
		background.Open(f.Project);
		background.Seek(0.5);
		ApplyEdit(f.Project,
			[&](EditProject& p)
			{
				p.GetMain().FindClip(a)->Effects.Floats["vignette"].Set(0.0, 0.3f); // A revision while it opens.
			});
		const EditView& bv = background.GetView();

		for (int i = 0; i < 2000 && (!bv.Primary || background.GetOpening() > 0); ++i)
		{
			background.Update(0.0);
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}

		SWIM_REQUIRE(bv.PrimaryClip == a && bv.Primary);
		SWIM_CHECK_NEAR(bv.Primary->GetTime(), 0.5, 1e-6);
		SWIM_CHECK(bv.Primary->GetAssetStore() == store);
		SWIM_CHECK(bv.NextClip == b && bv.Next && std::abs(bv.Next->GetTime()) < 1e-6);
		SWIM_CHECK(background.GetPlayer(b) == bv.Next);
	}

	// Playing steps the clip's player forward.
	player.Seek(0.0);
	player.Play();

	for (int i = 0; i < 5; ++i)
	{
		player.Update(0.1);
	}

	SWIM_CHECK_NEAR(player.GetTime(), 0.5, 1e-9);
	SWIM_CHECK(v->PrimaryClip == a && std::abs(v->Primary->GetTime() - 0.5) < 1e-6);
	player.Pause();

	// A crossfade into b blends from what is below it; edits are followed without reopening.
	ApplyEdit(f.Project,
		[&](EditProject& p)
		{
			SetClipTransition(p.GetMain(), b, { TransitionKind::Crossfade, 0.4 });
		});
	player.Seek(1.2);
	SWIM_CHECK(v->PrimaryClip == a && v->SecondaryClip == b && v->Secondary);
	SWIM_CHECK_NEAR(v->Weight, 0.5f, 1e-5f);
	SWIM_CHECK_NEAR(v->Secondary->GetTime(), 0.2, 1e-6);

	// A dip: out to the colour over the first half, in from it over the second.
	ApplyEdit(f.Project,
		[&](EditProject& p)
		{
			SetClipTransition(p.GetMain(), b, { TransitionKind::Fade, 0.4, { 1.0f, 0.0f, 0.0f } });
		});
	player.Seek(1.1);
	SWIM_CHECK(v->PrimaryClip == a && v->SecondaryClip == NoClip);
	SWIM_CHECK_NEAR(v->FadeAmount, 0.5f, 1e-5f);
	SWIM_CHECK_NEAR(v->Effects.Fade, 0.5f, 1e-5f);
	player.Seek(1.3);
	SWIM_CHECK(v->PrimaryClip == b);
	SWIM_CHECK_NEAR(v->FadeAmount, 0.5f, 1e-5f);

	// A flash centred on the cut.
	ApplyEdit(f.Project,
		[&](EditProject& p)
		{
			SetClipTransition(p.GetMain(), b, { TransitionKind::Flash, 0.4 });
		});
	player.Seek(1.0);
	SWIM_CHECK(v->Effects.Flash > 0.9f);
	player.Seek(0.7);
	SWIM_CHECK(v->Effects.Flash == 0.0f);

	// Moving b away: the player follows the new edit.
	ApplyEdit(f.Project,
		[&](EditProject& p)
		{
			MoveClip(p, p.GetMain(), b, 3.0);
		});
	player.Seek(1.5);
	SWIM_CHECK(v->PrimaryClip == a && std::abs(v->Primary->GetTime() - 1.5) < 1e-6);
	player.Seek(3.5);
	SWIM_CHECK(v->PrimaryClip == b);

	// Audio tracks flatten for the timeline audio with volume, pan, solo and crossfades.
	ClipId song = NoClip;
	ClipId second = NoClip;
	ApplyEdit(f.Project,
		[&](EditProject& p)
		{
			EditSequence& s = p.GetMain();
			song = InsertClip(p, s, "A1", f.Song, 0.0, 2.0, 0.0);
			second = InsertClip(p, s, "A1", f.Song, 4.0, 6.0, 2.0);
			SetClipTransition(s, second, { TransitionKind::Crossfade, 0.5 });
			s.FindTrack("A1")->Volume = 0.5f;
			s.FindTrack("A1")->Pan = -0.5f;
		});
	auto clips = player.GetAudioClips();
	SWIM_REQUIRE(clips.size() == 2);
	SWIM_CHECK(std::filesystem::path(clips[0].Path).filename() == "song.wav" && std::filesystem::path(clips[0].Path).is_absolute());
	SWIM_CHECK_NEAR(clips[0].Gain, 0.5f, 1e-6f);
	SWIM_CHECK_NEAR(clips[0].Pan, -0.5f, 1e-6f);
	SWIM_CHECK_NEAR(clips[0].Length, 2.5, 1e-9); // Plays on under the crossfade.
	SWIM_CHECK_NEAR(clips[0].FadeOut, 0.5, 1e-9);
	SWIM_CHECK_NEAR(clips[1].FadeIn, 0.5, 1e-9);
	SWIM_CHECK_NEAR(clips[1].FileOffset, 4.0, 1e-9);
	ApplyEdit(f.Project,
		[&](EditProject& p)
		{
			EditSequence& s = p.GetMain();
			const std::string a2 = AddTrack(s, TrackKind::Audio);
			InsertClip(p, s, a2, f.Song, 0.0, 1.0, 5.0);
			s.FindTrack(a2)->Solo = true;
		});
	clips = player.GetAudioClips();
	SWIM_CHECK(clips.size() == 1 && clips[0].Start == 5.0);

	// FX on the scene clock age with the clip under them: at quarter speed an impact lasts 4x.
	ApplyEdit(f.Project,
		[&](EditProject& p)
		{
			EditSequence& s = p.GetMain();
			SetClipSpeed(p, s, a, 0.25, false);
			FxEvent fx;
			fx.Id = 1;
			fx.Kind = FxKind::Impact;
			fx.Time = 0.5;
			fx.Duration = 0.6;
			s.FindTrack("F1")->Fx.push_back(fx);
		});
	SWIM_CHECK(player.SampleFx(0.7).Active());
	SWIM_CHECK(player.SampleFx(2.0).Active()); // 1.5 edit seconds, 0.375 scene seconds.
	SWIM_CHECK(!player.SampleFx(3.5).Active());
	f.Main().FindTrack("F1")->Fx[0].Clock = FxClock::Edit;
	SWIM_CHECK(!player.SampleFx(2.0).Active());

	// Headless resolution: nested sequences resolve to the clip inside.
	std::string nest;
	ApplyEdit(f.Project,
		[&](EditProject& p)
		{
			nest = NestClips(p, p.GetMain(), { a });
		});
	const EditHit hit = ResolveVideo(f.Project, f.Main(), 1.0);
	SWIM_REQUIRE(hit.Clip);
	SWIM_CHECK(hit.Sequence == f.Project.FindSequence(nest));
	SWIM_CHECK_NEAR(hit.Source, 0.25, 1e-6);
	player.Seek(1.0);
	SWIM_CHECK(v->PrimaryClip == hit.Clip->Id && v->Primary && std::abs(v->Primary->GetTime() - 0.25) < 1e-6);
}

SWIM_TEST("Replay.Edit", "SectionDropLandsOnItsBarAfterARiser")
{
	// 40 s at 120 BPM (2 s bars): ten quiet bars, a two-bar riser climbing toward the drop
	// (bar energy about 0.43, 0.57 of the drop's), then the drop at bar 12 (24 s) with the
	// snares coming back.
	constexpr double rate = 22050.0;
	const auto count = static_cast<std::size_t>(40.0 * rate);
	std::vector<float> mono(count, 0.0f);
	std::uint32_t noise = 777;
	const auto random = [&]
	{
		noise = noise * 1664525u + 1013904223u;
		return static_cast<float>(noise >> 8) / static_cast<float>(1u << 24) * 2.0f - 1.0f;
	};

	for (std::size_t i = 0; i < count; ++i)
	{
		const double t = static_cast<double>(i) / rate;
		const double beat = std::fmod(t, 0.5);
		const int index = static_cast<int>(t / 0.5);
		const double kick = std::exp(-beat * 20.0) * std::sin(2.0 * 3.14159265 * 60.0 * beat);
		float s = 0.0f;

		const float bed = 0.15f * random(); // A steady pad under everything.

		if (t < 20.0)
		{
			s = 0.3f * static_cast<float>(kick) + bed;
		}
		else if (t < 24.0)
		{
			const float climb = static_cast<float>((t - 20.0) / 4.0);
			s = 0.3f * static_cast<float>(kick) + bed + 0.2f * climb * climb * random();
		}
		else
		{
			s = 0.9f * static_cast<float>(kick) + 3.0f * bed;

			if (index % 2 == 1)
			{
				s += 0.4f * static_cast<float>(std::exp(-beat * 30.0)) * random();
			}
		}

		mono[i] = std::clamp(s, -1.0f, 1.0f);
	}

	AudioAnalysis a = AnalyzeWaveform(mono, rate);
	a.Source = "aud-drop";
	AnalyzeRhythm(a, mono);
	SWIM_CHECK_NEAR(a.Bpm, 120.0, 2.0);
	const auto drop = std::find_if(a.Sections.begin(), a.Sections.end(),
		[](const AudioSection& s)
		{
			return s.Name == "drop";
		});
	SWIM_REQUIRE(drop != a.Sections.end());
	SWIM_CHECK_NEAR(drop->Time, 24.0, 0.05); // On the drop's own bar, not two bars late.
	SWIM_CHECK(drop->Confidence > 0.5f);
	SWIM_CHECK(NearAny(drop->Time, a.Bars, 1e-6)); // Snapped to a downbeat.

	for (const AudioSection& s : a.Sections)
	{
		SWIM_CHECK(s.Time <= 20.5 || s.Time >= 23.9); // Nothing inside the riser.
		SWIM_CHECK(s.Confidence >= 0.0f && s.Confidence <= 1.0f);
	}

	const AudioAnalysis back = AudioAnalysis::FromJson(Json::Parse(a.ToJson().Dump()));
	SWIM_CHECK(back.Sections.size() == a.Sections.size());
	SWIM_CHECK_NEAR(back.Sections.back().Confidence, a.Sections.back().Confidence, 1e-3f);
	SWIM_CHECK(a.Summary()["sections"][std::size_t{ 0 }].Contains("confidence"));
}

SWIM_TEST("Replay.Edit", "ToolsEditByIdOrTrackTimeWithOneUndoStepEach")
{
	Fixture f("swim-edit-tools");
	constexpr double rate = 22050.0;
	const std::vector<float> song = SyntheticSong(rate);
	Swim::Tooling::ToolServer server;
	EditToolsDesc desc;
	desc.Project = &f.Project;
	desc.Store = &f.Store;
	desc.Decoder = [&](const std::filesystem::path&, std::vector<float>& mono, double& sampleRate, std::string&)
	{
		mono = song;
		sampleRate = rate;
		return true;
	};
	RegisterEditTools(server, desc);
	const auto call = [&](const char* name, const std::string& args)
	{
		return server.Call(name, Json::Parse(args));
	};

	// Placing, by id and by track and time.
	const auto a = static_cast<ClipId>(call("clip.insert", R"({"track":"V1","source":")" + f.One + R"(","at":0})")["id"].AsInt());
	const auto b = static_cast<ClipId>(call("clip.insert", R"({"track":"V1","source":")" + f.Two + R"(","at":4})")["id"].AsInt());
	const Json byTime = call("clip.get", R"({"track":"V1","time":5})");
	SWIM_CHECK(static_cast<ClipId>(byTime["id"].AsInt()) == b && byTime["start"].AsNumber() == 4.0);
	SWIM_CHECK_THROWS(call("clip.get", R"({"track":"V1","time":9})"), Swim::Tooling::ToolError);
	SWIM_CHECK_THROWS(call("clip.insert", R"({"track":"V1","source":"nope","at":0})"), Swim::Tooling::ToolError);

	// Each change is one undo step; a failed one changes nothing.
	const Json before = Content(f.Project);
	const Json parts = call("clip.split", R"({"track":"V1","time":2})")["parts"];
	SWIM_REQUIRE(parts.Size() == 1);
	SWIM_CHECK(f.Main().FindTrack("V1")->Clips.size() == 3);
	call("project.undo", "{}");
	SWIM_CHECK(Content(f.Project) == before);
	call("project.redo", "{}");
	const Json split = Content(f.Project);
	SWIM_CHECK_THROWS(call("clip.trim", R"({"clip":999,"edge":"in","to":1})"), Swim::Tooling::ToolError);
	SWIM_CHECK(Content(f.Project) == split);

	// Speed, transition, effects, cameras.
	const std::string bArg = R"({"clip":)" + std::to_string(b);
	SWIM_CHECK_NEAR(call("clip.speed", bArg + R"(,"speed":2})")["duration"].AsNumber(), 2.0, 1e-9);
	call("transition.set", bArg + R"(,"kind":"fade","duration":0.4,"color":[1,1,1]})");
	SWIM_CHECK(f.Clip(b).Enter.Kind == TransitionKind::Fade && f.Clip(b).Enter.Duration == 0.4);
	call("effect.key", bArg + R"(,"channel":"vignette","at":4.5,"value":0.7})");
	SWIM_CHECK(f.Clip(b).Effects.Floats.contains("vignette"));
	SWIM_CHECK_THROWS(call("grade.key", bArg + R"(,"channel":"vignette","at":4.5,"value":0.7})"), Swim::Tooling::ToolError);
	call("camera.key", bArg + R"(,"camera":"orbit","at":4.0,"position":[0,5,10],"lookAt":[0,0,0]})");
	const Json cams = call("camera.list", bArg + "}");
	SWIM_CHECK(cams["cameras"].Size() == 1 && cams["cuts"].Size() == 1);
	SWIM_CHECK_NEAR(cams["cuts"][std::size_t{ 0 }]["time"].AsNumber(), 4.0, 1e-9);

	// Audio: analysis, grid, markers and cuts on beats.
	const auto music = static_cast<ClipId>(call("clip.insert", R"({"track":"A1","source":")" + f.Song + R"(","at":0})")["id"].AsInt());
	const std::string musicArg = R"({"clip":)" + std::to_string(music);
	const Json analyzed = call("audio.analyze", musicArg + "}");
	SWIM_CHECK(analyzed["analyzed"].AsBool() && std::abs(analyzed["bpm"].AsNumber() - 120.0) < 2.0);
	const Json summary = call("audio.analysis", musicArg + R"(,"peaksPerSecond":10})");
	SWIM_CHECK(summary["beats"].Size() >= 15 && summary["timelineOffset"].AsNumber() == 0.0);
	call("audio.promote_grid", musicArg + "}");
	SWIM_CHECK_NEAR(f.Main().Grid.Bpm, 120.0, 2.0);
	SWIM_CHECK(call("marker.from_analysis", musicArg + "}")["added"].AsInt() >= 2);
	SWIM_CHECK(call("marker.list", R"({"kind":"bar"})").Size() >= 2);
	const std::size_t clipsBefore = f.Main().FindTrack("V1")->Clips.size();
	SWIM_CHECK(call("audio.cut_on_beats", R"({"clip":)" + std::to_string(a) + R"(,"every":2})")["parts"].Size() >= 1);
	SWIM_CHECK(f.Main().FindTrack("V1")->Clips.size() > clipsBefore);
	SWIM_CHECK(call("fx.on_hits", R"({"audioClip":)" + std::to_string(music) + R"(,"kind":"bar"})")["events"].AsInt() >= 2);

	// The text dump names every track and clip.
	const std::string text = call("timeline.describe", "{}")["text"].AsString();
	SWIM_CHECK(text.find("V1 video") != std::string::npos && text.find("#" + std::to_string(b)) != std::string::npos);
	SWIM_CHECK(text.find("in:fade") != std::string::npos && text.find("analysed") != std::string::npos);
	SWIM_CHECK(text.find("markers:") != std::string::npos && text.find("fx#") != std::string::npos);

	// Copy and paste; save and load.
	call("clip.copy", bArg + "}");
	SWIM_CHECK(call("clip.paste", R"({"at":20})")["clips"].Size() == 1);
	call("project.save", "{}");
	EditProject loaded;
	SWIM_REQUIRE(loaded.Load(f.Project.GetFolder()));
	SWIM_CHECK(
		loaded.Analyses.contains(f.Song) && loaded.GetMain().FindTrack("V1")->Clips.size() == f.Main().FindTrack("V1")->Clips.size());
	SWIM_CHECK_THROWS(call("playback.play", "{}"), Swim::Tooling::ToolError); // No player given.
}

namespace
{

	// Node 10 walks along x at 1 unit/s and jumps 60 units at 2 s.
	class JumpSource : public IReplayCaptureSource
	{
	  public:
		void Capture(ReplayCapture& capture) override
		{
			NodeState& node = capture.Node(10);
			node.Kind = capture.Name("mesh");
			const double t = capture.GetTime();
			node.Pose.Position = { static_cast<float>(t + (t >= 2.0 ? 60.0 : 0.0)), 0.0f, 0.0f };
		}
	};

	// Players for lint: one per clip, opened from the bin, given the clip's current project.
	struct LintPlayers
	{
		explicit LintPlayers(EditProject& project) : Project(project) {}

		ReplayPlayer* operator()(const EditClip& clip)
		{
			auto& player = Players[clip.Id];

			if (!player)
			{
				player = std::make_unique<ReplayPlayer>();

				if (!player->Open(Project.Resolve(Project.FindBin(clip.Source)->Path)))
				{
					return nullptr;
				}
			}

			player->GetProject() = clip.Project;
			return player.get();
		}

		EditProject& Project;
		std::map<ClipId, std::unique_ptr<ReplayPlayer>> Players;
	};

	const CameraShotLint* ShotOf(const CameraLintReport& report, ClipId clip)
	{
		for (const CameraShotLint& shot : report.Shots)
		{
			if (shot.Clip == clip)
			{
				return &shot;
			}
		}

		return nullptr;
	}

	bool Has(const CameraShotLint* shot, const char* check)
	{
		return shot &&
			std::any_of(shot->Issues.begin(), shot->Issues.end(),
				[&](const CameraLintIssue& issue)
				{
					return issue.Check == check;
				});
	}

} // namespace

SWIM_TEST("Replay.Edit", "CameraLintFindsStopsSecondMovesTrackingBadSubjectsEmptyWorldAndCutMismatch")
{
	Fixture f("swim-edit-lint");
	const ClipId a = f.Edit(
		[&](EditSequence& s)
		{
			return InsertClip(f.Project, s, "V1", f.One, 0.0, 4.0, 0.0);
		});
	const ClipId b = f.Edit(
		[&](EditSequence& s)
		{
			return InsertClip(f.Project, s, "V1", f.Two, 0.0, 4.0, 4.0);
		});
	LintPlayers players(f.Project);
	CameraLintDesc desc;
	desc.Player = std::ref(players);

	// One single move per clip: clean, one acceleration change at most.
	f.Edit(
		[&](EditSequence& s)
		{
			SingleMove(f.Project, s, a, "dolly", { { 0, 2, 10 }, { 3, 2.5f, 9 }, { 6, 3, 9 }, { 9, 3, 10 } }, { { 4, 0, 0 } });
			SingleMove(f.Project, s, b, "crane", { { 9, 3, 10 }, { 9.5f, 7, 10 }, { 10, 11, 10.5f } }, { { 12, 0, 0 } });
			return 0;
		});
	CameraLintReport report = LintCameras(f.Project, f.Main(), desc);
	SWIM_REQUIRE(report.Shots.size() == 2);
	const CameraShotLint* shot = ShotOf(report, a);
	SWIM_REQUIRE(shot != nullptr);
	SWIM_CHECK(shot->Camera == "dolly" && shot->Carrier == "travel" && shot->PeakSpeed > 1.0f);
	SWIM_CHECK(!Has(shot, "speed_floor") && !Has(shot, "multi_move") && !Has(shot, "tracking") && !Has(shot, "edge_speed"));
	SWIM_CHECK_NEAR(shot->Start, 0.0, 1e-9);
	SWIM_CHECK_NEAR(shot->End, 4.0, 1e-9);
	SWIM_CHECK(!Has(ShotOf(report, b), "speed_floor") && !Has(ShotOf(report, b), "multi_move"));
	SWIM_CHECK(Has(ShotOf(report, b), "cut_mismatch")); // b climbs after a's sideways move.

	// match_cut: b leaves at a's end velocity, so the cut matches.
	f.Edit(
		[&](EditSequence& s)
		{
			MatchCut(f.Project, s, b, desc);
			return 0;
		});
	report = LintCameras(f.Project, f.Main(), desc);
	shot = ShotOf(report, b);
	SWIM_CHECK(!Has(shot, "cut_mismatch"));
	const CameraShotLint* before = ShotOf(report, a);
	SWIM_CHECK_NEAR(Swim::Animation::Length(shot->StartVelocity), Swim::Animation::Length(before->EndVelocity),
		0.25f * Swim::Animation::Length(before->EndVelocity));

	// A move, a hold, another move: speed_floor in the middle and two moves.
	f.Edit(
		[&](EditSequence& s)
		{
			EditClip& clip = *s.FindClip(b);
			CameraRig& rig = clip.Project.Cameras["crane"];
			rig.Path.clear();
			rig.Position = {};
			rig.Position.Set(0.0, { 9, 3, 10 }, Ease::CubicInOut);
			rig.Position.Set(1.5, { 13, 3, 10 }, Ease::Linear);
			rig.Position.Set(2.5, { 13, 3, 10 }, Ease::CubicInOut);
			rig.Position.Set(4.0, { 17, 3, 10 });
			s.FindClip(b)->Enter = { TransitionKind::Flash, 0.2 };
			return 0;
		});
	report = LintCameras(f.Project, f.Main(), desc);
	shot = ShotOf(report, b);
	SWIM_CHECK(Has(shot, "speed_floor") && Has(shot, "multi_move"));
	SWIM_CHECK(!Has(shot, "cut_mismatch")); // The flash covers the cut.

	SWIM_CHECK(std::any_of(shot->Issues.begin(), shot->Issues.end(),
		[](const CameraLintIssue& issue)
		{
			return issue.Check == "speed_floor" && issue.From > 5.0 && issue.To < 7.0; // Around the hold, 5.5-6.5.
		}));

	SWIM_CHECK(FormatCameraLint(report).find("multi_move") != std::string::npos);

	// Tracking: a still camera turning to keep the walking node in view.
	f.Edit(
		[&](EditSequence& s)
		{
			CameraRig& rig = s.FindClip(a)->Project.Cameras["dolly"];
			rig.Path.clear();
			rig.Position = {};
			rig.Position.Set(0.0, { 2.0f, 0.0f, 1.5f });
			rig.Aim = CameraAim::Node;
			rig.LookAtNode = 10;
			return 0;
		});

	// The subject dies at 3 s; the world is unloaded from 1 to 1.5 s.
	desc.SubjectState = [](const EditClip&, NodeId, const NodeState*, double source)
	{
		return source > 3.0 ? std::string("dead") : std::string();
	};
	desc.WorldReady = [&](const EditClip& clip, const Vec3&, double source)
	{
		return clip.Id != a || source < 1.0 || source > 1.5;
	};
	report = LintCameras(f.Project, f.Main(), desc);
	shot = ShotOf(report, a);
	SWIM_CHECK(Has(shot, "tracking") && !Has(shot, "speed_floor"));
	SWIM_CHECK(shot->Carrier == "turn");
	SWIM_CHECK(Has(shot, "subject_invalid") && Has(shot, "empty_world"));

	for (const CameraLintIssue& issue : shot->Issues)
	{
		if (issue.Check == "empty_world")
		{
			SWIM_CHECK(issue.From >= 1.0 && issue.To <= 1.5);
		}

		if (issue.Check == "subject_invalid")
		{
			SWIM_CHECK(issue.From >= 3.0 && issue.Detail.find("dead") != std::string::npos);
		}
	}

	// A subject that teleports inside the clip.
	{
		JumpSource source;
		ReplayRecorder recorder;
		SWIM_REQUIRE(recorder.Start(f.Dir.Path / "jump.swrp", {}));
		recorder.AddSource(source);

		for (int frame = 0; frame <= 40; ++frame)
		{
			recorder.Capture(frame * 0.1);
		}

		SWIM_REQUIRE(recorder.Stop());
	}

	const std::string jump = ImportMedia(f.Project, f.Dir.Path / "jump.swrp", BinKind::Recording).Id;
	const ClipId c = f.Edit(
		[&](EditSequence& s)
		{
			const ClipId id = InsertClip(f.Project, s, "V1", jump, 0.0, 4.0, 8.0);
			SingleMove(f.Project, s, id, "follow", { { 0, 2, 5 }, { 3, 2, 5 }, { 6, 2, 5 } }, { { 3, 0, 0 } });
			s.FindClip(id)->Project.Cameras["follow"].FocusNode = 10;
			return id;
		});
	desc.SubjectState = {};
	desc.WorldReady = {};
	report = LintCameras(f.Project, f.Main(), desc);
	shot = ShotOf(report, c);
	SWIM_REQUIRE(Has(shot, "subject_invalid"));
	SWIM_CHECK(std::any_of(shot->Issues.begin(), shot->Issues.end(),
		[](const CameraLintIssue& issue)
		{
			return issue.Check == "subject_invalid" && issue.Value > 15.0f && issue.From > 9.9 && issue.To < 10.1;
		}));

	// No player: skipped with a warning.
	CameraLintDesc blind;
	report = LintCameras(f.Project, f.Main(), blind);
	SWIM_CHECK(report.Shots.empty() && report.Warnings.size() == 3);
}

SWIM_TEST("Replay.Edit", "CameraLintAndSingleMoveTools")
{
	Fixture f("swim-edit-lint-tools");
	LintPlayers players(f.Project);
	Swim::Tooling::ToolServer server;
	EditToolsDesc desc;
	desc.Project = &f.Project;
	desc.Lint.Player = std::ref(players);
	RegisterEditTools(server, desc);
	const auto call = [&](const char* name, const std::string& args)
	{
		return server.Call(name, Json::Parse(args));
	};

	call("clip.insert", R"({"track":"V1","source":")" + f.One + R"(","at":0})");
	call("clip.insert", R"({"track":"V1","source":")" + f.Two + R"(","at":4})");
	call("camera.single_move", R"({"track":"V1","time":1,"camera":"a","points":[[0,2,10],[3,2,10],[6,2,10]],"lookAt":[[3,0,0]]})");
	call("camera.single_move", R"({"track":"V1","time":5,"camera":"b","points":[[6,2,10],[6,6,10],[6,10,10]],"lookAt":[[6,0,0]]})");
	SWIM_CHECK_THROWS(call("camera.single_move", R"({"track":"V1","time":5,"points":[[0,0,0],[1,1,1]]})"), Swim::Tooling::ToolError);

	Json lint = call("camera.lint", "{}");
	SWIM_REQUIRE(lint["shots"].Size() == 2);
	SWIM_CHECK(lint["shots"][std::size_t{ 1 }]["issues"].Size() == 1);
	SWIM_CHECK(lint["shots"][std::size_t{ 1 }]["issues"][std::size_t{ 0 }]["check"].AsString() == "cut_mismatch");
	SWIM_CHECK(call("timeline.describe", R"({"lint":true})")["text"].AsString().find("cut_mismatch") != std::string::npos);

	// One undo step undoes the match.
	call("camera.match_cut", R"({"track":"V1","time":5})");
	const Json matched = call("camera.lint", "{}");
	SWIM_CHECK(matched["shots"][std::size_t{ 1 }].Dump().find("cut_mismatch") == std::string::npos);
	call("project.undo", "{}");
	SWIM_CHECK(call("camera.lint", "{}")["issues"].AsInt() == 1);
}

SWIM_TEST("Replay.Edit", "CoalesceIssuesMergesTouchingFramesOfOneCheckAndClip")
{
	const auto issue = [](const char* check, ClipId clip, std::int64_t first, std::int64_t last, EditSeverity severity)
	{
		EditIssue i;
		i.Check = check;
		i.Clip = clip;
		i.FirstFrame = first;
		i.LastFrame = last;
		i.From = first / 30.0;
		i.To = last / 30.0;
		i.Severity = severity;
		i.Text = "x";
		return i;
	};
	const auto merged =
		CoalesceIssues({ issue("speed_floor", 1, 1, 3, EditSeverity::Warning), issue("speed_floor", 1, 4, 4, EditSeverity::Warning),
			issue("speed_floor", 1, 6, 7, EditSeverity::Warning), issue("speed_floor", 2, 4, 5, EditSeverity::Warning),
			issue("empty_world", 1, 2, 2, EditSeverity::Error), issue("empty_world", 1, 3, 9, EditSeverity::Error) });
	SWIM_REQUIRE(merged.size() == 4);
	SWIM_CHECK(merged[0].Check == "empty_world" && merged[0].FirstFrame == 2 && merged[0].LastFrame == 9); // Errors first.
	SWIM_CHECK(merged[1].Check == "speed_floor" && merged[1].Clip == 1 && merged[1].FirstFrame == 1 && merged[1].LastFrame == 4);
	SWIM_CHECK(merged[0].Format() == "frames 2-9 (t 0.07-0.30), clip 1: empty_world: x");
	EditValidation v;
	v.Issues = merged;
	SWIM_CHECK(v.Errors() == 1 && v.Worst() == &v.Issues[0]);
	SWIM_CHECK(v.Summary() == "issues: 4 (1 error) (worst: error empty_world at t 0.07, clip 1)");
}

SWIM_TEST("Replay.Edit", "ValidateEditReportsRangesDuplicatesHandlesUnreachableFxAndRunsIncrementally")
{
	Fixture f("swim-edit-validate");
	// a shows source 0-3 (no handle before it), b source 1-3 (handles both sides), c freezes.
	const ClipId a = f.Edit(
		[&](EditSequence& s)
		{
			return InsertClip(f.Project, s, "V1", f.One, 0.0, 3.0, 0.0);
		});
	const ClipId b = f.Edit(
		[&](EditSequence& s)
		{
			return InsertClip(f.Project, s, "V1", f.Two, 1.0, 3.0, 3.0);
		});
	const ClipId c = f.Edit(
		[&](EditSequence& s)
		{
			const ClipId id = InsertClip(f.Project, s, "V1", f.Two, 1.0, 2.0, 6.0);
			FreezeClip(f.Project, s, id, 6.0, 1.0);
			return id;
		});
	LintPlayers players(f.Project);
	EditValidateDesc desc;
	desc.Lint.Player = std::ref(players);
	EditValidator validator;
	EditValidation v = validator.Validate(f.Project, f.Main(), desc);
	SWIM_CHECK(validator.GetRechecked() == 3);
	const auto find = [&](const char* check, ClipId clip) -> const EditIssue*
	{
		for (const EditIssue& issue : v.Issues)
		{
			if (issue.Check == check && issue.Clip == clip)
			{
				return &issue;
			}
		}

		return nullptr;
	};
	const auto count = [&](const char* check)
	{
		return std::count_if(v.Issues.begin(), v.Issues.end(),
			[&](const EditIssue& i)
			{
				return i.Check == check;
			});
	};
	SWIM_REQUIRE(find("handles", a) != nullptr);
	SWIM_CHECK(find("handles", a)->Text.find("in-point 0.00 s") != std::string::npos);
	SWIM_CHECK(find("handles", b) == nullptr);

	// Doubled FX (a build script run twice), an FX after the end, one on a freeze frame.
	f.Edit(
		[&](EditSequence& s)
		{
			EditTrack& fx = *s.FindTrack("F1");
			std::uint32_t id = 1;

			for (const double t : { 1.0, 1.0, 1.0, 2.0, 2.0, 6.5, 50.0 })
			{
				FxEvent e = FxPreset("impact_small").front();
				e.Time = t;
				e.Id = id++;
				e.Clock = FxClock::Scene;
				fx.Fx.push_back(e);
			}

			AddMarker(s, { "drop", 4.0, "cue", {} });
			AddMarker(s, { "drop", 4.0, "cue", {} });
			return 0;
		});
	v = validator.Validate(f.Project, f.Main(), desc);
	SWIM_CHECK(validator.GetRechecked() == 0); // No clip changed.
	const EditIssue* doubled = find("duplicate_events", NoClip);
	SWIM_REQUIRE(doubled != nullptr);
	SWIM_CHECK(doubled->Text.find("duplicate") != std::string::npos);
	SWIM_CHECK(count("duplicate_events") == 2); // The FX and the markers.
	bool fxDoubles = false;

	for (const EditIssue& issue : v.Issues)
	{
		if (issue.Check == "duplicate_events" && issue.Text.find("3 duplicate FX on F1") == 0)
		{
			fxDoubles = issue.Severity == EditSeverity::Error && std::abs(issue.From - 1.0) < 1e-9 && std::abs(issue.To - 2.0) < 1e-9;
		}
	}

	SWIM_CHECK(fxDoubles);
	SWIM_CHECK(count("fx_unreachable") == 2);
	bool afterEnd = false;
	bool frozen = false;

	for (const EditIssue& issue : v.Issues)
	{
		afterEnd = afterEnd || (issue.Check == "fx_unreachable" && issue.Text.find("after the end") != std::string::npos);
		frozen = frozen || (issue.Check == "fx_unreachable" && issue.Text.find("freeze frame") != std::string::npos);
	}

	SWIM_CHECK(afterEnd && frozen);

	// a's subject dies 2 s into its recording and the world is unloaded 0.5-1 s: one issue each
	// over its whole range; b's subject leaves play right after its out-point.
	f.Edit(
		[&](EditSequence& s)
		{
			SingleMove(f.Project, s, a, "a", { { 0, 2, 10 }, { 3, 2, 10 }, { 6, 2, 10 } }, { { 3, 0, 0 } });
			s.FindClip(a)->Project.Cameras["a"].FocusNode = 10;
			SingleMove(f.Project, s, b, "b", { { 6, 2, 10 }, { 9, 2, 10 }, { 12, 2, 10 } }, { { 9, 0, 0 } });
			s.FindClip(b)->Project.Cameras["b"].FocusNode = 10;
			return 0;
		});
	desc.Lint.SubjectState = [&](const EditClip& clip, NodeId, const NodeState*, double source)
	{
		return (clip.Id == a && source > 2.0) || (clip.Id == b && source > 3.2) ? std::string("dead") : std::string();
	};
	desc.Lint.WorldReady = [&](const EditClip& clip, const Vec3&, double source)
	{
		return clip.Id != a || source < 0.5 || source > 1.0;
	};
	validator.Invalidate();
	v = validator.Validate(f.Project, f.Main(), desc);
	const EditIssue* gone = find("pov_subject_gone", a);
	SWIM_REQUIRE(gone != nullptr);
	SWIM_CHECK(count("pov_subject_gone") == 1 && gone->Severity == EditSeverity::Error);
	SWIM_CHECK(gone->FirstFrame == 60 && gone->LastFrame == 89); // 2.0 s to the end of a (3 s).
	SWIM_CHECK(gone->Format().find("frames 60-89 (t 2.0") == 0);
	const EditIssue* empty = find("empty_world", a);
	SWIM_REQUIRE(empty != nullptr);
	SWIM_CHECK(count("empty_world") == 1 && empty->FirstFrame == 15 && empty->LastFrame == 29);
	bool subjectHandle = false;

	for (const EditIssue& issue : v.Issues)
	{
		subjectHandle =
			subjectHandle || (issue.Check == "handles" && issue.Clip == b && issue.Text.find("the subject leaves play 0.2") == 0);
	}

	SWIM_CHECK(subjectHandle);
	SWIM_CHECK(v.Summary().find("worst: error") != std::string::npos);

	// Incremental: changing c re-checks c alone.
	f.Edit(
		[&](EditSequence& s)
		{
			s.FindClip(c)->Name = "renamed";
			return 0;
		});
	v = validator.Validate(f.Project, f.Main(), desc);
	SWIM_CHECK(validator.GetRechecked() == 1);

	// Through the tools: a change that alters the issues reports them in one line.
	Swim::Tooling::ToolServer server;
	EditToolsDesc tools;
	tools.Project = &f.Project;
	tools.Lint = desc.Lint;
	RegisterEditTools(server, tools);
	const Json listed = server.Call("timeline.validate", Json::MakeObject());
	SWIM_CHECK(listed["issues"].Size() == v.Issues.size() && listed["summary"].AsString() == v.Summary());
	const Json removed = server.Call("fx.remove", Json::Parse(R"({"ids":[2,3,5]})"));
	SWIM_CHECK(removed["validation"].AsString().find("issues: ") == 0);
	SWIM_CHECK(removed["validation"].AsString() != v.Summary());
	server.Call("marker.add", Json::Parse(R"({"time":9.0,"name":"x"})"));
	const Json again = server.Call("marker.add", Json::Parse(R"({"time":9.5,"name":"y"})"));
	SWIM_CHECK(!again.Contains("validation")); // The issues did not change.
	SWIM_CHECK(
		server.Call("timeline.describe", Json::Parse(R"({"lint":true})"))["text"].AsString().find("pov_subject_gone") != std::string::npos);
}

SWIM_TEST("Replay.Edit", "ImportSequenceBringsItemsAudioEffectsAndFxIntoTracks")
{
	TempDir dir("swim-edit-migrate");
	RecordSlide(dir.Path / "one.swrp", 4.0);
	RecordSlide(dir.Path / "two.swrp", 4.0);
	std::ofstream(dir.Path / "song.wav") << "not really audio";
	std::ofstream(dir.Path / "hit.wav") << "not really audio either";

	// The older format: two items with a 1 s crossfade, overlapping audio, effects, a LUT that
	// is missing, FX, and an item whose recording is gone.
	ReplaySequence old;
	old.Items = { { "first", "one.swrp", {}, 0.0, -1.0, {} }, { "second", "two.swrp", {}, 1.0, 3.0, { TransitionKind::Crossfade, 1.0 } },
		{ "lost", "missing.swrp", {}, 0.0, -1.0, {} } };
	AudioClip music;
	music.Path = "song.wav";
	music.Gain = 0.5f;
	music.FadeOut = 1.0;
	AudioClip hit;
	hit.Path = "hit.wav";
	hit.Start = 2.0;
	hit.Length = 0.5;
	hit.Pan = -0.5f;
	old.Audio = { music, hit };
	old.Effects.Floats["vignette"].Set(1.0, 0.6f);
	old.Lut = "look.cube";
	FxEvent fx = FxPreset("impact_small").front();
	fx.Time = 3.5;
	fx.Id = 7;
	old.Fx = { fx };
	SWIM_REQUIRE(old.Save(dir.Path / "old.sequence.json"));
	ReplaySequence loaded; // Old files still load as before.
	SWIM_REQUIRE(loaded.Load(dir.Path / "old.sequence.json"));

	EditProject project;
	project.SetFolder(dir.Path / "edit");
	SequenceImportDesc desc;
	desc.Root = dir.Path;
	desc.ProbeAudio = [](const std::filesystem::path& path)
	{
		return path.filename() == "song.wav" ? 10.0 : 1.0;
	};
	const SequenceImportReport report = ImportSequence(project, loaded, desc);
	SWIM_CHECK(report.Items == 2 && report.Audio == 2);
	SWIM_CHECK(report.Warnings.size() == 2); // The missing recording and the missing LUT.
	SWIM_CHECK(ValidateSequence(project.GetMain()).empty());

	// Items back to back: the crossfade starts the second clip a second early, the first ends there.
	const EditTrack& video = *project.GetMain().FindTrack("V1");
	SWIM_REQUIRE(video.Clips.size() == 2);
	SWIM_CHECK_NEAR(video.Clips[0].Start, 0.0, 1e-9);
	SWIM_CHECK_NEAR(video.Clips[0].End(), 3.0, 1e-6);
	SWIM_CHECK_NEAR(video.Clips[1].Start, 3.0, 1e-6);
	SWIM_CHECK_NEAR(video.Clips[1].SourceIn, 1.0, 1e-9);
	SWIM_CHECK_NEAR(video.Clips[1].Duration, 2.0, 1e-6);
	SWIM_CHECK(video.Clips[1].Enter.Kind == TransitionKind::Crossfade && video.Clips[1].Name == "second");

	// Audio: the music on A1, the panned hit on its own track.
	const EditTrack& a1 = *project.GetMain().FindTrack("A1");
	SWIM_REQUIRE(a1.Clips.size() == 1);
	SWIM_CHECK(a1.Clips[0].Gain == 0.5f && a1.Clips[0].FadeOut == 1.0);
	SWIM_CHECK_NEAR(a1.Clips[0].Duration, 10.0, 1e-9);
	const EditTrack* a2 = project.GetMain().FindTrack("A2");
	SWIM_REQUIRE(a2 != nullptr);
	SWIM_CHECK(a2->Pan == -0.5f);
	SWIM_REQUIRE(a2->Clips.size() == 1);
	SWIM_CHECK(a2->Clips[0].Start == 2.0);

	// Effects on one adjustment clip over the whole length; FX on F1.
	const EditTrack& x1 = *project.GetMain().FindTrack("X1");
	SWIM_REQUIRE(x1.Clips.size() == 1);
	SWIM_CHECK(x1.Clips[0].Effects.Floats.contains("vignette") && x1.Clips[0].Start == 0.0);
	SWIM_CHECK_NEAR(x1.Clips[0].Duration, 10.0, 1e-9);
	SWIM_CHECK(x1.Clips[0].Lut.find("look.cube") != std::string::npos); // Kept as a path.
	SWIM_CHECK(project.GetMain().FindTrack("F1")->Fx.size() == 1 && project.GetMain().FindTrack("F1")->Fx[0].Time == 3.5);

	// One undo step; a second import into a full sequence refuses.
	SWIM_CHECK_THROWS(ImportSequence(project, loaded, desc), EditError);
	SWIM_REQUIRE(project.Undo());
	SWIM_CHECK(project.GetMain().FindTrack("V1")->Clips.empty() && project.Bin.empty());
}

SWIM_TEST("Replay.Edit", "EdgeSpeedFlagsShotsThatStartOrEndFromRestUnlessATransitionTakesTheDip")
{
	Fixture f("swim-edit-edge");
	const ClipId a = f.Edit(
		[&](EditSequence& s)
		{
			return InsertClip(f.Project, s, "V1", f.One, 0.0, 4.0, 0.0);
		});
	const ClipId b = f.Edit(
		[&](EditSequence& s)
		{
			return InsertClip(f.Project, s, "V1", f.Two, 0.0, 4.0, 4.0);
		});
	LintPlayers players(f.Project);
	CameraLintDesc desc;
	desc.Player = std::ref(players);
	const auto lint = [&](ClipId clip)
	{
		const CameraLintReport report = LintCameras(f.Project, f.Main(), desc);
		std::vector<CameraLintIssue> edges;

		for (const CameraShotLint& shot : report.Shots)
		{
			for (const CameraLintIssue& issue : shot.Issues)
			{
				if (shot.Clip == clip && issue.Check == "edge_speed")
				{
					edges.push_back(issue);
				}
			}
		}

		return edges;
	};

	// The default single move satisfies it at both ends.
	f.Edit(
		[&](EditSequence& s)
		{
			SingleMove(f.Project, s, a, "a", { { 0, 2, 10 }, { 4, 2, 10 }, { 8, 2, 10 } }, { { 4, 0, 0 } });
			SingleMove(f.Project, s, b, "b", { { 8, 2, 10 }, { 12, 2, 10 }, { 16, 2, 10 } }, { { 12, 0, 0 } });
			return 0;
		});
	SWIM_CHECK(lint(a).empty() && lint(b).empty());

	// Easing in from zero: flagged at the start.
	f.Edit(
		[&](EditSequence& s)
		{
			CameraRig& rig = s.FindClip(a)->Project.Cameras["a"];
			rig.Path.clear();
			rig.Position = {};
			rig.Position.Set(0.0, { 0, 2, 10 }, Ease::CubicIn);
			rig.Position.Set(4.0, { 8, 2, 10 });
			return 0;
		});
	auto edges = lint(a);
	SWIM_REQUIRE(edges.size() == 1);
	SWIM_CHECK(edges[0].From < 0.05 && edges[0].Value < 0.1f && edges[0].Detail.find("starts at") == 0);

	// Constant speed with a hard stop in the last 0.1 s (3 frames): flagged at the end on a cut...
	f.Edit(
		[&](EditSequence& s)
		{
			CameraRig& rig = s.FindClip(a)->Project.Cameras["a"];
			rig.Position = {};
			rig.Position.Set(0.0, { 0, 2, 10 }, Ease::Linear);
			rig.Position.Set(3.9, { 7.8f, 2, 10 }, Ease::Linear);
			rig.Position.Set(4.0, { 7.81f, 2, 10 });
			return 0;
		});
	edges = lint(a);
	SWIM_REQUIRE(edges.size() == 1);
	SWIM_CHECK(edges[0].From > 3.9 && edges[0].Detail.find("ends at") == 0);

	// ...but not into a flash, which may take a dip of up to 3 frames.
	f.Edit(
		[&](EditSequence& s)
		{
			s.FindClip(b)->Enter = { TransitionKind::Flash, 0.2 };
			return 0;
		});
	SWIM_CHECK(lint(a).empty());

	// ValidateEdit reports it with the other checks.
	f.Edit(
		[&](EditSequence& s)
		{
			s.FindClip(b)->Enter = {};
			return 0;
		});
	EditValidateDesc validate;
	validate.Lint = desc;
	const EditValidation v = ValidateEdit(f.Project, f.Main(), validate);
	SWIM_CHECK(std::any_of(v.Issues.begin(), v.Issues.end(),
		[&](const EditIssue& issue)
		{
			return issue.Check == "edge_speed" && issue.Clip == a && issue.Severity == EditSeverity::Warning;
		}));
}

SWIM_TEST("Replay.Edit", "ClipPeaksFollowSourceInSpeedReverseAndEnvelope")
{
	Fixture f("swim-edit-clip-peaks");
	// 10 s: quiet (0.1) before 5 s, loud (0.9) after.
	constexpr double rate = 8000.0;
	std::vector<float> samples(static_cast<std::size_t>(10.0 * rate));

	for (std::size_t i = 0; i < samples.size(); ++i)
	{
		const double t = static_cast<double>(i) / rate;
		samples[i] = static_cast<float>((t < 5.0 ? 0.1 : 0.9) * std::sin(t * 2.0 * 3.14159265 * 220.0));
	}

	AudioAnalysis analysis = AnalyzeWaveform(samples, rate);
	analysis.Source = f.Song;
	f.Project.Analyses[f.Song] = analysis;
	// Source 3-7 at timeline 2-6: loud from timeline 4.
	const ClipId clip = f.Edit(
		[&](EditSequence& s)
		{
			return InsertClip(f.Project, s, "A1", f.Song, 3.0, 7.0, 2.0);
		});
	ClipWaveform w = ClipPeaks(f.Project, f.Clip(clip), 0.0, 10.0, 10.0);
	SWIM_CHECK_NEAR(w.From, 2.0, 1e-9);
	SWIM_REQUIRE(w.Peaks.Max.size() == 40);
	SWIM_CHECK(w.Peaks.Max[5] < 0.15f && w.Peaks.Max[5] > 0.05f && w.Peaks.Min[5] < -0.05f);
	SWIM_CHECK(w.Peaks.Max[30] > 0.85f);

	// Buckets line up on the clip's start whatever the window.
	w = ClipPeaks(f.Project, f.Clip(clip), 3.05, 3.5, 10.0);
	SWIM_CHECK_NEAR(w.From, 3.0, 1e-9);
	SWIM_CHECK(w.Peaks.Max.size() == 5);

	// Reversed: loud first.
	EditClip reversed = f.Clip(clip);
	reversed.Speed = -1.0;
	reversed.SourceIn = 7.0;
	w = ClipPeaks(f.Project, reversed, 0.0, 10.0, 10.0);
	SWIM_REQUIRE(w.Peaks.Max.size() == 40);
	SWIM_CHECK(w.Peaks.Max[5] > 0.85f && w.Peaks.Max[30] < 0.15f);

	// Twice as fast covers source 3-11 (past the end is silent) and reads a coarser level.
	EditClip fast = f.Clip(clip);
	fast.Speed = 2.0;
	w = ClipPeaks(f.Project, fast, 0.0, 10.0, 10.0);
	SWIM_CHECK(w.Peaks.Max[10] > 0.85f && w.Peaks.Max[39] == 0.0f);

	// Gain and fades as played; without the envelope the raw peaks.
	EditClip faded = f.Clip(clip);
	faded.Gain = 0.5f;
	faded.FadeIn = 1.0;
	w = ClipPeaks(f.Project, faded, 0.0, 10.0, 10.0);
	SWIM_CHECK(w.Peaks.Max[0] < 0.01f);
	SWIM_CHECK_NEAR(w.Peaks.Max[30], 0.45f, 0.03f);
	w = ClipPeaks(f.Project, faded, 0.0, 10.0, 10.0, false);
	SWIM_CHECK(w.Peaks.Max[30] > 0.85f && w.Peaks.Max[0] > 0.05f);

	// Frozen, or without an analysis: nothing.
	EditClip frozen = f.Clip(clip);
	frozen.Freeze = true;
	SWIM_CHECK(ClipPeaks(f.Project, frozen, 0.0, 10.0, 10.0).Peaks.Max.empty());
	f.Project.Analyses.clear();
	SWIM_CHECK(ClipPeaks(f.Project, f.Clip(clip), 0.0, 10.0, 10.0).Peaks.Max.empty());
}

SWIM_TEST("Replay.Edit", "ThumbnailsRenderOneAtATimeNewestFirstAndPersistInTheProject")
{
	Fixture f("swim-edit-thumbnails");
	std::vector<PreviewRequest> seen;
	std::vector<PreviewReply> replies;
	bool immediate = false;
	const auto image = [](const PreviewRequest& request)
	{
		Swim::Tooling::Image i;
		i.Width = request.Width;
		i.Height = request.Height;
		i.Rgba.assign(std::size_t(i.Width) * i.Height * 4, static_cast<std::uint8_t>(request.Time * 40.0));
		return i;
	};
	EditThumbnailsDesc desc;
	desc.Project = &f.Project;
	desc.Width = 8;
	desc.Height = 4;
	desc.StaleUpdates = 3;
	desc.Render = [&](const PreviewRequest& request, PreviewReply reply)
	{
		seen.push_back(request);

		if (immediate)
		{
			reply(image(request), {});
		}
		else
		{
			replies.push_back(std::move(reply));
		}
	};
	auto thumbs = std::make_unique<EditThumbnails>(desc);

	// A poster: queued, rendered by the host later, then resident and saved.
	SWIM_CHECK(thumbs->Poster(f.One).Image == nullptr);
	SWIM_CHECK(thumbs->GetPending() == 1);
	thumbs->Update();
	SWIM_REQUIRE(seen.size() == 1);
	SWIM_CHECK(seen[0].Options["source"] == f.One && std::filesystem::exists(seen[0].Options["file"]));
	SWIM_CHECK_NEAR(seen[0].Time, 1.25, 1e-9); // A third of 4 s, on the 0.25 s step.
	SWIM_CHECK(seen[0].Width == 8 && seen[0].Height == 4 && !seen[0].Options.contains("clip"));
	thumbs->Update(); // In flight: nothing new.
	SWIM_CHECK(seen.size() == 1);
	const std::uint64_t generation = thumbs->GetGeneration();
	replies[0](image(seen[0]), {});
	SWIM_CHECK(thumbs->GetGeneration() > generation);
	const Thumbnail poster = thumbs->Poster(f.One);
	SWIM_REQUIRE(poster.Image != nullptr);
	SWIM_CHECK(poster.Image->Width == 8 && poster.Image->Rgba[0] == 50);
	SWIM_CHECK(std::filesystem::exists(thumbs->GetFolder(f.One) / "stamp"));

	// A clip bar: cells on the clip's start, rendered newest first, one per Update.
	const ClipId a = f.Edit(
		[&](EditSequence& s)
		{
			return InsertClip(f.Project, s, "V1", f.One, 1.0, 4.0, 0.0);
		});
	immediate = true;
	seen.clear();
	std::vector<Thumbnail> strip = thumbs->Strip(f.Clip(a), 0.2, 2.0, 0.5);
	SWIM_REQUIRE(strip.size() == 4);
	SWIM_CHECK(strip[0].At == 0.0 && strip[3].At == 1.5 && strip[1].Time == 1.5); // Source 1 + 0.5.
	thumbs->Update();
	SWIM_REQUIRE(seen.size() == 1);
	SWIM_CHECK_NEAR(seen[0].Time, 2.5, 1e-9); // The last cell asked for.

	for (int i = 0; i < 3; ++i)
	{
		thumbs->Strip(f.Clip(a), 0.2, 2.0, 0.5);
		thumbs->Update();
	}

	strip = thumbs->Strip(f.Clip(a), 0.2, 2.0, 0.5);
	SWIM_CHECK(seen.size() == 4);
	SWIM_CHECK(std::all_of(strip.begin(), strip.end(),
		[](const Thumbnail& t)
		{
			return t.Image != nullptr;
		}));

	// Scrolling over: the frames already made are reused.
	strip = thumbs->Strip(f.Clip(a), 1.0, 3.0, 0.5);
	SWIM_CHECK(strip.size() == 4 && strip[0].Image && strip[1].Image && !strip[2].Image && !strip[3].Image);

	for (int i = 0; i < 6; ++i)
	{
		thumbs->Update();
	}

	SWIM_CHECK(seen.size() == 6 && thumbs->GetStats().Dropped == 0);

	// Zoomed in once (five new frames between those: source 1.25 is the poster, which a clip
	// without its own cameras shares), then scrolled away: what is still queued after
	// StaleUpdates is dropped, not rendered.
	thumbs->Strip(f.Clip(a), 0.0, 3.0, 0.25);

	for (int i = 0; i < 6; ++i)
	{
		thumbs->Update();
	}

	SWIM_CHECK(seen.size() == 9 && thumbs->GetStats().Dropped == 2);

	// The clip's own camera renders other frames, through that camera.
	f.Edit(
		[&](EditSequence& s)
		{
			SingleMove(f.Project, s, a, "dolly", { { 0, 2, 10 }, { 3, 2.5f, 9 }, { 6, 3, 9 } }, { { 4, 0, 0 } });
			return 0;
		});
	seen.clear();
	SWIM_CHECK(thumbs->Strip(f.Clip(a), 0.0, 0.5, 0.5)[0].Image == nullptr);
	thumbs->Update();
	SWIM_REQUIRE(seen.size() == 1);
	SWIM_CHECK(seen[0].Options["clip"] == std::to_string(a));
	SWIM_CHECK(std::abs(seen[0].Camera.Position[0] - 0.0f) < 0.5f && std::abs(seen[0].Camera.Position[2] - 10.0f) < 0.5f);

	// A reopened project reads them back without rendering.
	thumbs = std::make_unique<EditThumbnails>(desc);
	seen.clear();
	SWIM_CHECK(thumbs->Poster(f.One).Image == nullptr);
	thumbs->Update();
	SWIM_CHECK(thumbs->Poster(f.One).Image != nullptr && thumbs->GetStats().Loaded == 1 && seen.empty());

	// A changed recording file makes its thumbnails stale; Invalidate forgets them.
	const auto file = f.Project.Resolve(f.Project.FindBin(f.One)->Path);
	std::filesystem::last_write_time(file, std::filesystem::last_write_time(file) + std::chrono::hours(1));
	thumbs = std::make_unique<EditThumbnails>(desc);
	thumbs->Poster(f.One);
	thumbs->Update();
	SWIM_CHECK(seen.size() == 1 && thumbs->GetStats().Loaded == 0);
	thumbs->Invalidate(f.One);
	SWIM_CHECK(!std::filesystem::exists(thumbs->GetFolder(f.One)) && thumbs->GetCount() == 0);

	// Not a recording: failed at once.
	SWIM_CHECK(thumbs->Poster(f.Song).Failed);
}

SWIM_TEST("Replay.Edit", "MeterLevelsFollowClipsVolumePanMuteAndSolo")
{
	Fixture f("swim-edit-meters");
	constexpr double rate = 8000.0;
	std::vector<float> samples(static_cast<std::size_t>(10.0 * rate));

	for (std::size_t i = 0; i < samples.size(); ++i)
	{
		samples[i] = static_cast<float>(0.5 * std::sin(static_cast<double>(i) / rate * 2.0 * 3.14159265 * 220.0));
	}

	AudioAnalysis analysis = AnalyzeWaveform(samples, rate);
	analysis.Source = f.Song;
	f.Project.Analyses[f.Song] = analysis;
	std::string second;
	f.Edit(
		[&](EditSequence& s)
		{
			InsertClip(f.Project, s, "A1", f.Song, 0.0, 4.0, 0.0);
			second = AddTrack(s, TrackKind::Audio);
			return InsertClip(f.Project, s, second, f.Song, 0.0, 2.0, 1.0);
		});
	const auto find = [](const std::vector<TrackLevel>& levels, const std::string& track) -> const TrackLevel&
	{
		return *std::find_if(levels.begin(), levels.end(),
			[&](const TrackLevel& l)
			{
				return l.Track == track;
			});
	};

	auto levels = MeterLevels(f.Project, f.Main(), 2.0);
	SWIM_CHECK_NEAR(find(levels, "A1").Left, 0.5f, 0.03f);
	SWIM_CHECK_NEAR(find(levels, second).Right, 0.5f, 0.03f);
	SWIM_CHECK_NEAR(find(levels, "Master").Left, 1.0f, 0.03f);
	levels = MeterLevels(f.Project, f.Main(), 3.5); // A2 ended at 3.
	SWIM_CHECK(find(levels, second).Left == 0.0f && find(levels, "A1").Left > 0.4f);

	// Volume and pan, then mute and solo.
	EditTrack& a1 = *f.Main().FindTrack("A1");
	a1.Volume = 0.5f;
	a1.Pan = 1.0f;
	levels = MeterLevels(f.Project, f.Main(), 2.0);
	SWIM_CHECK(find(levels, "A1").Left == 0.0f);
	SWIM_CHECK_NEAR(find(levels, "A1").Right, 0.25f, 0.03f);
	f.Main().FindTrack(second)->Solo = true;
	levels = MeterLevels(f.Project, f.Main(), 2.0);
	SWIM_CHECK(!find(levels, "A1").Audible && find(levels, "A1").Right == 0.0f && find(levels, second).Left > 0.4f);
}
