#include "Engine/Systems/Replay/EditAudio.h"
#include "Engine/Systems/Replay/EditCameraPaths.h"
#include "Engine/Systems/Replay/EditMarkers.h"
#include "Engine/Systems/Replay/EditMigration.h"
#include "Engine/Systems/Replay/EditOps.h"
#include "Engine/Systems/Replay/EditPlayer.h"
#include "Engine/Systems/Replay/EditProject.h"
#include "Engine/Systems/Replay/EditThumbnails.h"
#include "Engine/Systems/Replay/EditTools.h"
#include "Engine/Systems/Replay/EditValidation.h"
#include "Engine/Systems/Replay/ReplayEditing.h"
#include "Engine/Systems/Replay/ReplayRecorder.h"
#include "Tests/Framework/Test.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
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

			if (after == before)
			{
				return result; // Changed nothing: no undo step.
			}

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

	// Bin folders: normalised, saved, listed; an unknown id changes nothing.
	call("bin.move", R"({"items":[")" + f.One + R"("],"folder":" Fights//Day 2/ "})");
	SWIM_CHECK(f.Project.FindBin(f.One)->Folder == "Fights/Day 2");
	SWIM_CHECK(EditProject::FromJson(f.Project.ToJson()).FindBin(f.One)->Folder == "Fights/Day 2");
	SWIM_CHECK(call("bin.list", "{}")[std::size_t(0)]["folder"].AsString() == "Fights/Day 2");
	SWIM_CHECK_THROWS(call("bin.move", R"({"items":["nope"],"folder":""})"), Swim::Tooling::ToolError);
	call("project.undo", "{}");
	SWIM_CHECK(f.Project.FindBin(f.One)->Folder.empty());
	call("project.redo", "{}");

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
	desc.OpenInBackground = false; // Opens inline, so every Update below is deterministic.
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
	SWIM_CHECK(seen[0].Width == 8 && seen[0].Height == 4 && !seen[0].Options.contains("clip") && !seen[0].Project);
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
	// A snapshot of the clip's project (its camera and node edits), not the live one.
	SWIM_REQUIRE(seen[0].Project != nullptr);
	SWIM_CHECK(seen[0].Project.get() != &f.Clip(a).Project && seen[0].Project->Cameras.size() == f.Clip(a).Project.Cameras.size());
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

SWIM_TEST("Replay.Edit", "ThumbnailUpdatesNeverWaitOnOpeningARecording")
{
	Fixture f("swim-edit-thumbnails-async");
	std::vector<PreviewRequest> seen;
	EditThumbnailsDesc desc;
	desc.Project = &f.Project;
	desc.Width = 8;
	desc.Height = 4;
	desc.SaveToDisk = false;
	desc.Render = [&](const PreviewRequest& request, PreviewReply reply)
	{
		seen.push_back(request);
		Swim::Tooling::Image image;
		image.Width = request.Width;
		image.Height = request.Height;
		image.Rgba.assign(std::size_t(image.Width) * image.Height * 4, 7);
		reply(std::move(image), {});
	};
	auto thumbs = std::make_unique<EditThumbnails>(desc);

	// The Update that starts a thumbnail only hands the open to the worker: no render yet.
	SWIM_CHECK(thumbs->Poster(f.One).Image == nullptr);
	thumbs->Update();
	SWIM_CHECK(seen.empty() && thumbs->GetPending() == 1);

	// A later Update renders it once the worker has found the frame's camera.
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);

	while (!thumbs->Poster(f.One).Image && std::chrono::steady_clock::now() < deadline)
	{
		thumbs->Update();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}

	SWIM_REQUIRE(seen.size() == 1);
	SWIM_CHECK_NEAR(seen[0].Time, 1.25, 1e-9);
	SWIM_CHECK(seen[0].Options["source"] == f.One && seen[0].Options.contains("recordingTime"));
	SWIM_CHECK(thumbs->GetStats().Rendered == 1 && thumbs->GetPending() == 0);

	// Destroyed with an open in flight: the worker stops cleanly.
	thumbs->Invalidate(f.One);
	thumbs->Poster(f.One, 2.0);
	thumbs->Update();
	thumbs.reset();
}

SWIM_TEST("Replay.Edit", "ThumbnailsSeeThroughCameraLayersAndReRenderOnlyTheCellsAPathCovers")
{
	Fixture f("swim-edit-thumbnails-layers");
	std::vector<PreviewRequest> seen;
	EditThumbnailsDesc desc;
	desc.Project = &f.Project;
	desc.Width = 8;
	desc.Height = 4;
	desc.OpenInBackground = false;
	desc.Render = [&](const PreviewRequest& request, PreviewReply reply)
	{
		seen.push_back(request);
		Swim::Tooling::Image image;
		image.Width = request.Width;
		image.Height = request.Height;
		image.Rgba.assign(std::size_t(image.Width) * image.Height * 4, 1);
		reply(std::move(image), {});
	};
	const auto key = [](float x)
	{
		CameraPathKey k;
		k.Position = Vec3{ x, 0.0f, 0.0f };
		return k;
	};
	ClipId a = NoClip;
	ClipId layer = NoClip;
	f.Edit(
		[&](EditSequence& s)
		{
			a = InsertClip(f.Project, s, "V1", f.One, 0.0, 4.0, 0.0);
			layer = AddCameraLayerClip(f.Project, s, "", 1.0, 2.0); // 1..3.
			KeyCameraLayer(*s.FindClip(layer), 1.0, key(0.0f), Ease::Linear);
			KeyCameraLayer(*s.FindClip(layer), 3.0, key(20.0f), Ease::Linear);
			return 0;
		});
	auto thumbs = std::make_unique<EditThumbnails>(desc);
	const auto fill = [&]
	{
		std::vector<Thumbnail> strip;

		for (int i = 0; i < 40; ++i)
		{
			strip = thumbs->Strip(f.Clip(a), 0.0, 4.0, 0.5);
			thumbs->Update();
		}

		return thumbs->Strip(f.Clip(a), 0.0, 4.0, 0.5);
	};

	// Cells evenly from the clip's start to its end; those under the layer see through it.
	std::vector<Thumbnail> strip = fill();
	SWIM_REQUIRE(strip.size() == 8);
	SWIM_CHECK(seen.size() == 8);

	for (const Thumbnail& cell : strip)
	{
		const bool covered = cell.At >= 1.0 - 1e-9 && cell.At < 3.0 - 1e-9;
		SWIM_CHECK(cell.Image != nullptr);
		SWIM_CHECK(cell.CameraLayer == (covered ? layer : NoClip));
	}

	for (const PreviewRequest& request : seen)
	{
		const bool through = request.Options.contains("cameraLayer");
		SWIM_CHECK(through == (request.Time >= 1.0 - 1e-9 && request.Time < 3.0 - 1e-9));

		if (through)
		{
			SWIM_CHECK(request.Options.at("cameraLayer") == std::to_string(layer) && request.Options.at("clip") == std::to_string(a));
			SWIM_CHECK(request.Camera.Valid);
			SWIM_CHECK_NEAR(request.Camera.Position[0], static_cast<float>(10.0 * (request.Time - 1.0)), 1e-3f);
		}
	}

	// A clip poster at a covered time is the same cell, already resident.
	const Thumbnail poster = thumbs->Poster(f.Clip(a), 2.0);
	SWIM_CHECK(poster.Image != nullptr && poster.CameraLayer == layer);

	// Editing the path re-renders only the four cells it covers.
	f.Edit(
		[&](EditSequence& s)
		{
			KeyCameraLayer(*s.FindClip(layer), 3.0, key(40.0f), Ease::Linear);
			return 0;
		});
	strip = thumbs->Strip(f.Clip(a), 0.0, 4.0, 0.5);

	for (const Thumbnail& cell : strip)
	{
		SWIM_CHECK((cell.Image == nullptr) == (cell.CameraLayer != NoClip));
	}

	seen.clear();
	strip = fill();
	SWIM_CHECK(seen.size() == 4);

	for (const PreviewRequest& request : seen)
	{
		SWIM_CHECK_NEAR(request.Camera.Position[0], static_cast<float>(20.0 * (request.Time - 1.0)), 1e-3f);
	}

	// Saved under those names: a reopened project reads every cell back without rendering.
	thumbs = std::make_unique<EditThumbnails>(desc);
	seen.clear();
	strip = fill();
	SWIM_CHECK(seen.empty() && thumbs->GetStats().Loaded == 8);
	SWIM_CHECK(std::all_of(strip.begin(), strip.end(),
		[](const Thumbnail& t)
		{
			return t.Image != nullptr;
		}));

	// The layer moved off the clip: the cells it covered go back to the clip's own camera
	// (rendered now, never made that way before); the others stay as they are.
	f.Edit(
		[&](EditSequence& s)
		{
			s.FindClip(layer)->Start = 10.0;
			return 0;
		});
	strip = fill();
	SWIM_CHECK(seen.size() == 4);
	SWIM_CHECK(std::none_of(seen.begin(), seen.end(),
		[](const PreviewRequest& r)
		{
			return r.Options.contains("cameraLayer");
		}));
	SWIM_CHECK(std::none_of(strip.begin(), strip.end(),
		[](const Thumbnail& t)
		{
			return t.CameraLayer != NoClip;
		}));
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

SWIM_TEST("Replay.Edit", "HistoryKeepsEveryLabelledStepWithinItsByteBudgetAndJumps")
{
	// The line diff turns any text into any other and back.
	std::uint32_t seed = 7;
	const auto next = [&]
	{
		seed = seed * 1664525u + 1013904223u;
		return seed >> 8;
	};

	for (int round = 0; round < 200; ++round)
	{
		HistoryLines older;

		for (std::uint32_t i = next() % 40; i > 0; --i)
		{
			older.push_back(std::to_string(next() % 6));
		}

		HistoryLines newer = older;

		for (std::uint32_t e = next() % 8; e > 0; --e)
		{
			const std::size_t at = newer.empty() ? 0 : next() % newer.size();

			if (next() % 2 && !newer.empty())
			{
				newer.erase(newer.begin() + static_cast<std::ptrdiff_t>(at));
			}
			else
			{
				newer.insert(newer.begin() + static_cast<std::ptrdiff_t>(at), std::to_string(next() % 6));
			}
		}

		const HistoryDelta delta = DiffHistoryLines(older, newer);
		SWIM_REQUIRE(ApplyHistoryDelta(older, delta) == newer);
		SWIM_REQUIRE(RevertHistoryDelta(newer, delta) == older);
	}

	EditProject project;
	const auto rename = [&](int i)
	{
		ApplyEdit(
			project,
			[&](EditProject& p)
			{
				p.GetMain().Markers.push_back({ "m" + std::to_string(i), static_cast<double>(i) });
			},
			"Marker " + std::to_string(i));
	};

	for (int i = 0; i < 300; ++i)
	{
		rename(i);
	}

	std::vector<EditHistoryEntry> history = project.GetHistory();
	SWIM_REQUIRE(history.size() == 300); // Past the old fixed limit.
	SWIM_CHECK(history.front().Label == "Marker 0" && history.back().Label == "Marker 299");
	SWIM_CHECK(project.GetHistoryPosition() == 300 && project.GetHistoryBytes() < (4u << 20));

	// A change that changes nothing leaves no step once the next one starts.
	ApplyEdit(project,
		[](EditProject&)
		{
		});
	SWIM_REQUIRE(project.JumpToHistory(0));
	SWIM_CHECK(project.GetHistory().size() == 300);
	SWIM_CHECK(project.GetMain().Markers.empty() && project.CanRedo() && !project.CanUndo());
	SWIM_REQUIRE(project.JumpToHistory(150));
	SWIM_CHECK(project.GetMain().Markers.size() == 150 && project.GetMain().Markers.back().Name == "m149");
	SWIM_REQUIRE(project.Redo());
	SWIM_CHECK(project.GetMain().Markers.size() == 151);

	// A new change drops the undone steps; a small budget drops the oldest done ones.
	rename(1000);
	SWIM_CHECK(project.GetHistory().size() == 152 && project.GetMain().Markers.back().Name == "m1000");
	SWIM_REQUIRE(project.Undo() && project.Redo()); // Ends the step: the undone ones after it go.
	project.SetHistoryBudget(4096);
	history = project.GetHistory();
	SWIM_CHECK(history.size() < 100 && history.size() >= 2 && history.back().Label == "Marker 1000");
	SWIM_REQUIRE(project.Undo());
	SWIM_CHECK(project.GetMain().Markers.size() == 151 && project.GetMain().Markers.back().Name == "m150");
}

SWIM_TEST("Replay.Edit", "ClipEffectStackAndTransformKeyEvaluateSaveAndUndo")
{
	Fixture f("swim-edit-fx-stack");
	const ClipId a = f.Edit(
		[&](EditSequence& s)
		{
			return InsertClip(f.Project, s, "V1", f.One, 0.0, -1.0, 0.0);
		});
	SWIM_REQUIRE(FindEffect("vignette") && FindEffect("lumetri") && !FindEffect("nope"));
	SWIM_CHECK(ToJson(*FindEffect("vignette"))["folder"].AsString() == "Video Effects");

	// Keyed vignette 0 -> 1 over the clip's first two seconds, a constant transform scale and a label colour.
	f.Edit(
		[&](EditSequence& s)
		{
			EditClip& clip = *s.FindClip(a);
			const std::string id = AddClipEffect(clip, "vignette").Id;
			KeyClipEffect(clip, id, "amount", 0.0, Json(0.0));
			KeyClipEffect(clip, id, "amount", 2.0, Json(5.0)); // Clamped to 1.
			KeyClipTransform(clip, "scale", 0.0, 2.0f, Ease::Linear, true);
			clip.Color = "#ff8800";
			return 0;
		});
	SWIM_CHECK_THROWS(AddClipEffect(*f.Main().FindClip(a), "nope"), std::invalid_argument);
	EditHit hit = ResolveVideo(f.Project, f.Main(), 1.0);
	SWIM_REQUIRE(hit.Clip && hit.Clip->Id == a);
	SWIM_CHECK_NEAR(hit.Effects.Vignette, 0.5f, 1e-4f);
	SWIM_CHECK_NEAR(hit.Transform.Scale, 2.0f, 1e-6f);

	// Disabled effects are skipped; saving keeps the stack, transform and colour.
	f.Main().FindClip(a)->Stack[0].Enabled = false;
	SWIM_CHECK(ResolveVideo(f.Project, f.Main(), 1.0).Effects.Vignette == 0.0f);
	f.Main().FindClip(a)->Stack[0].Enabled = true;
	const EditProject loaded = EditProject::FromJson(f.Project.ToJson());
	const EditClip& copy = *loaded.FindSequence(f.Main().Id)->FindClip(a);
	SWIM_CHECK(copy.Color == "#ff8800" && copy.Stack.size() == 1 && copy.Stack[0].Effect == "vignette");
	SWIM_CHECK(ToJson(copy.Stack[0]) == ToJson(f.Clip(a).Stack[0]) && ToJson(copy.Transform) == ToJson(f.Clip(a).Transform));
}

SWIM_TEST("Replay.Edit", "ShaderTransitionsAlignOnTheirCutAndShowBothSides")
{
	Fixture f("swim-edit-shader-transition");
	const ClipId a = f.Edit(
		[&](EditSequence& s)
		{
			return InsertClip(f.Project, s, "V1", f.One, 0.0, 4.0, 0.0);
		});
	const ClipId b = f.Edit(
		[&](EditSequence& s)
		{
			return InsertClip(f.Project, s, "V1", f.Two, 1.0, 3.0, 4.0);
		});
	SWIM_REQUIRE(
		TransitionLibrary().size() >= 8 && FindTransition("whip_pan") && FindTransition("whip_pan")->Program == "TransitionWhipPan");
	SWIM_CHECK(ToJson(*FindTransition("light_leak"))["folder"].AsString() == "Transitions");

	// Centred on the cut at 4 s over 1 s, eased; colours take three slots.
	f.Edit(
		[&](EditSequence& s)
		{
			ApplyTransition(s, FindJoin(s, "V1", 4.1), "dip_to_white", 1.0, std::nullopt, Json::Parse(R"({"hold":0.5})"), Ease::Smooth);
			return 0;
		});
	SWIM_CHECK(f.Clip(b).Enter.Name == "dip_to_white" && f.Clip(b).Enter.Kind == TransitionKind::Cut);
	SWIM_CHECK_THROWS(ApplyTransition(f.Main(), b, "nope"), std::invalid_argument);
	SWIM_CHECK(!ResolveTransition(f.Project, f.Main(), 3.4).Active);
	EditTransitionView v = ResolveTransition(f.Project, f.Main(), 3.75);
	SWIM_REQUIRE(v.Active);
	SWIM_CHECK(v.FromLive && v.FromClip == a && v.ToClip == b && v.Program == "TransitionDip");
	SWIM_CHECK_NEAR(v.LinearProgress, 0.25f, 1e-5f);
	SWIM_CHECK(v.Progress < v.LinearProgress); // Smooth eases in.
	SWIM_CHECK_NEAR(v.ToSource, 0.75, 1e-9);   // Before b's in-point (1 s): its handle.
	SWIM_CHECK(v.Params[0] == 1.0f && v.Params[1] == 1.0f && v.Params[2] == 1.0f && v.Params[3] == 0.5f);
	v = ResolveTransition(f.Project, f.Main(), 4.25);
	SWIM_CHECK(v.Active && !v.FromLive && std::abs(v.FromSource - 4.25) < 1e-9); // a played on past its end.

	// Start-aligned: all after the cut. Saved and loaded alike.
	f.Main().FindClip(b)->Enter.Align = TransitionAlign::Start;
	SWIM_CHECK(!ResolveTransition(f.Project, f.Main(), 3.75).Active && ResolveTransition(f.Project, f.Main(), 4.9).Active);
	const EditProject loaded = EditProject::FromJson(f.Project.ToJson());
	const Transition& saved = loaded.FindSequence(f.Main().Id)->FindClip(b)->Enter;
	SWIM_CHECK(saved.Name == "dip_to_white" && saved.Align == TransitionAlign::Start && saved.Easing.Kind == Ease::Smooth);
	SWIM_CHECK(saved.Numbers.at("hold") == 0.5f && saved.Duration == 1.0);
}

SWIM_TEST("Replay.Edit", "TextClipsShowOverThePictureAndSave")
{
	Fixture f("swim-edit-text");
	const ClipId a = f.Edit(
		[&](EditSequence& s)
		{
			return InsertClip(f.Project, s, "V1", f.One, 0.0, -1.0, 0.0);
		});
	TextLayer title;
	title.Text = "Final round\nGo";
	title.Stroke = 0.05f;
	title.Shadow.Opacity = 0.5f;
	const ClipId t = f.Edit(
		[&](EditSequence& s)
		{
			AddTrack(s, TrackKind::Video);
			return AddTextClip(f.Project, s, "V2", 0.5, 2.0, title);
		});
	SWIM_CHECK(f.Clip(t).Name == "Final round");

	// The picture comes from V1 under the title; the title is listed with its keyed placement.
	f.Edit(
		[&](EditSequence& s)
		{
			EditClip& clip = *s.FindClip(t);
			KeyClipTransform(clip, "opacity", clip.SourceAt(0.5), 0.0f, Ease::Linear, false);
			KeyClipTransform(clip, "opacity", clip.SourceAt(1.5), 1.0f, Ease::Linear, false);
			clip.Text->WorldPosition.Set(clip.SourceAt(0.5), Vec3{ 1.0f, 2.0f, 3.0f });
			return 0;
		});
	const EditHit hit = ResolveVideo(f.Project, f.Main(), 1.0);
	SWIM_REQUIRE(hit.Clip && hit.Clip->Id == a);
	const auto texts = ResolveTexts(f.Project, f.Main(), 1.0);
	SWIM_REQUIRE(texts.size() == 1 && texts[0].Clip == t);
	SWIM_CHECK_NEAR(texts[0].Transform.Opacity, 0.5f, 1e-4f);
	SWIM_CHECK(texts[0].Position[1] == 2.0f && texts[0].Layer.Text == title.Text);
	SWIM_CHECK(ResolveTexts(f.Project, f.Main(), 3.0).empty());

	// Partial updates keep the rest; saving keeps the layer and its tracks.
	const TextLayer changed = TextLayerFromJson(Json::Parse(R"({"size":0.2,"align":"left"})"), title);
	SWIM_CHECK(changed.Size == 0.2f && changed.Align == TextAlign::Left && changed.Stroke == title.Stroke);
	const EditProject loaded = EditProject::FromJson(f.Project.ToJson());
	const EditClip& copy = *loaded.FindSequence(f.Main().Id)->FindClip(t);
	SWIM_REQUIRE(copy.Text);
	SWIM_CHECK(ToJson(*copy.Text) == ToJson(*f.Clip(t).Text));
	SWIM_CHECK_THROWS(AddTextClip(f.Project, f.Main(), "A1", 0.0, 1.0, title), EditError);
}

SWIM_TEST("Replay.Edit", "ModelImportsPlaceKeyedSceneObjectsInAClip")
{
	Fixture f("swim-edit-objects");
	std::filesystem::create_directories(f.Dir.Path / "crate" / "tex");
	std::ofstream(f.Dir.Path / "crate" / "crate.gltf")
		<< R"({"asset":{"version":"2.0"},"buffers":[{"uri":"crate.bin","byteLength":4}],"images":[{"uri":"tex/wood.png"},{"uri":"data:image/png;base64,AA=="}]})";
	std::ofstream(f.Dir.Path / "crate" / "crate.bin") << "abcd";
	std::ofstream(f.Dir.Path / "crate" / "tex" / "wood.png") << "png";
	const std::string model = ImportMedia(f.Project, f.Dir.Path / "crate" / "crate.gltf", BinKind::Model).Id;
	const BinItem& item = *f.Project.FindBin(model);
	SWIM_CHECK(item.Path == "media/models/crate/crate.gltf");
	SWIM_CHECK(std::filesystem::exists(f.Project.Resolve("media/models/crate/crate.bin")) &&
		std::filesystem::exists(f.Project.Resolve("media/models/crate/tex/wood.png")));

	const ClipId a = f.Edit(
		[&](EditSequence& s)
		{
			return InsertClip(f.Project, s, "V1", f.One, 0.0, -1.0, 0.0);
		});
	const std::string id = f.Edit(
		[&](EditSequence& s)
		{
			EditClip& clip = *s.FindClip(a);
			SceneObject object;
			object.Model = model;
			object.Animation = ObjectAnimation{ "Spin", 1.0, 2.0f, 0.0, true };
			const std::string added = AddObject(f.Project, clip, object);
			SceneObject& o = *FindObject(clip, added);
			KeyObject(o, "position", 0.0, Json::Parse("[0, 0, 0]"));
			KeyObject(o, "position", 2.0, Json::Parse("[4, 0, 0]"));
			KeyObject(o, "scale", 0.0, Json(2.0));
			KeyObject(o, "roughness", 0.0, Json(0.25));
			return added;
		});
	SWIM_CHECK(id == "obj-1" && f.Clip(a).Objects[0].Name == "crate" && f.Clip(a).Objects[0].Material);
	SWIM_CHECK_THROWS(KeyObject(*FindObject(*f.Main().FindClip(a), id), "nope", 0.0, Json(1.0)), std::invalid_argument);

	// Evaluated at the clip's source time, with the model file resolved.
	const EditHit hit = ResolveVideo(f.Project, f.Main(), 1.0);
	const auto objects = ResolveObjects(f.Project, hit);
	SWIM_REQUIRE(objects.size() == 1);
	SWIM_CHECK_NEAR(objects[0].Position[0], 2.0f, 1e-4f);
	SWIM_CHECK(objects[0].Scale[1] == 2.0f && objects[0].Roughness == 0.25f && !objects[0].Tint);
	SWIM_CHECK(objects[0].Animate && objects[0].AnimationClip == "Spin");
	SWIM_CHECK_NEAR(objects[0].AnimationTime, 0.0, 1e-9);
	SWIM_CHECK(std::filesystem::path(objects[0].ModelPath) == f.Project.Resolve(item.Path));

	// Saved with the clip; a null component removes it.
	const EditProject loaded = EditProject::FromJson(f.Project.ToJson());
	const EditClip& copy = *loaded.FindSequence(f.Main().Id)->FindClip(a);
	SWIM_REQUIRE(copy.Objects.size() == 1);
	SWIM_CHECK(ToJson(copy.Objects[0]) == ToJson(f.Clip(a).Objects[0]) && loaded.FindBin(model)->Kind == BinKind::Model);
	SWIM_CHECK(!SceneObjectFromJson(Json::Parse(R"({"material":null})"), copy.Objects[0]).Material);
}

SWIM_TEST("Replay.Edit", "CameraPathsShowOneAtATimeStitchAndMigrateDirectorRigs")
{
	ReplayProject p;
	const auto key = [](float x)
	{
		CameraPathKey k;
		k.Position = Vec3{ x, 0.0f, 0.0f };
		return k;
	};

	// Path A keys 1..5, path B 3..4: B cuts A short, and after B the clip's own camera is back.
	const std::string a = AddCameraPath(p);
	KeyCameraPath(p, a, 1.0, key(0.0f));
	KeyCameraPath(p, a, 5.0, key(1.0f));
	const std::string b = AddCameraPath(p);
	SWIM_CHECK(a == "path-1" && b == "path-2");
	KeyCameraPath(p, b, 3.0, key(2.0f));
	KeyCameraPath(p, b, 4.0, key(3.0f));
	SWIM_CHECK(p.ActiveShot(2.0) && p.ActiveShot(2.0)->Camera == a);
	SWIM_CHECK(p.ActiveShot(3.5) && p.ActiveShot(3.5)->Camera == b);
	SWIM_CHECK(!p.ActiveShot(4.5) && !p.ActiveShot(0.5));
	auto paths = ListCameraPaths(p);
	SWIM_REQUIRE(paths.size() == 2);
	SWIM_CHECK(paths[0].Start == 1.0 && paths[0].End == 3.0 && paths[0].Last == 5.0);

	// Moving and removing keys re-derive the ranges; stitching joins B onto A.
	SWIM_CHECK(MoveCameraPathKey(p, b, 4.0, 6.0) && p.ActiveShot(5.5)->Camera == b);
	SWIM_CHECK(RemoveCameraPathKey(p, b, 6.0) && !p.ActiveShot(5.5));
	StitchCameraPaths(p, a, b);
	paths = ListCameraPaths(p);
	SWIM_REQUIRE(paths.size() == 1);
	SWIM_CHECK(paths[0].Keys.size() == 3 && p.ActiveShot(4.0)->Camera == a && p.Shots.size() == 1);
	SWIM_CHECK_THROWS(StitchCameraPaths(p, a, "path-9"), std::invalid_argument);

	// A director rig with cuts becomes a path; its cuts and the cut back go, others stay.
	ReplayProject old;
	CameraRig& rig = old.Cameras["wide"];
	rig.Name = "wide";
	rig.Position.Set(10.0, Vec3{ 0.0f, 0.0f, 0.0f });
	rig.Position.Set(12.0, Vec3{ 1.0f, 0.0f, 0.0f });
	old.Cameras["still"].Name = "still";
	old.SetCut(10.0, "wide");
	old.SetCut(12.0, "");
	old.SetCut(20.0, "still");
	SWIM_CHECK(MigrateDirectorRigs(old) == 1);
	SWIM_CHECK(old.Cameras.contains("path-1") && !old.Cameras.contains("wide"));
	SWIM_CHECK(old.Cuts.size() == 1 && old.Cuts[0].Camera == "still");
	SWIM_CHECK(old.ActiveShot(11.0) && old.ActiveShot(11.0)->Camera == "path-1");
}

SWIM_TEST("Replay.Edit", "CameraLayersDriveTheClipsBelowTopMostWinsAndResetOutOfRange")
{
	Fixture f("swim-edit-camera-layers");
	const auto at = [](float x, float y)
	{
		CameraPathKey k;
		k.Position = Vec3{ x, y, 0.0f };
		return k;
	};
	ClipId a = NoClip;
	ClipId low = NoClip;
	ClipId high = NoClip;
	f.Edit(
		[&](EditSequence& s)
		{
			a = InsertClip(f.Project, s, "V1", f.One, 0.0, 4.0, 0.0);
			low = AddCameraLayerClip(f.Project, s, "", 1.0, 2.0); // 1..3 on a new camera track on top.
			KeyCameraLayer(*s.FindClip(low), 1.0, at(0.0f, 0.0f), Ease::Linear);
			KeyCameraLayer(*s.FindClip(low), 3.0, at(10.0f, 0.0f), Ease::Linear);
			high = AddCameraLayerClip(f.Project, s, AddTrack(s, TrackKind::Camera), 2.0, 0.5); // 2..2.5, above.
			KeyCameraLayer(*s.FindClip(high), 2.0, at(0.0f, 5.0f), Ease::Linear);
			return 0;
		});
	const EditSequence& s = f.Main();
	const EditTrack* lowTrack = nullptr;
	s.FindClip(low, &lowTrack);
	SWIM_REQUIRE(lowTrack && lowTrack->Kind == TrackKind::Camera && lowTrack->Id == "C1");

	// Only over its own range, the top-most wins, and only for tracks below it.
	SWIM_CHECK(!ResolveCameraLayer(s, 0.5, 0));
	SWIM_CHECK(ResolveCameraLayer(s, 1.5, 0) == s.FindClip(low));
	SWIM_CHECK(ResolveCameraLayer(s, 2.2, 0) == s.FindClip(high));
	SWIM_CHECK(ResolveCameraLayer(s, 2.7, 0) == s.FindClip(low));
	SWIM_CHECK(!ResolveCameraLayer(s, 3.5, 0));
	SWIM_CHECK(!ResolveCameraLayer(s, 1.5, static_cast<int>(lowTrack - s.Tracks.data())));
	const auto keys = ListCameraLayerKeys(*s.FindClip(low));
	SWIM_REQUIRE(keys.size() == 2);
	SWIM_CHECK_NEAR(keys[0].Time, 1.0, 1e-9);
	SWIM_CHECK_NEAR(keys[1].Source, 2.0, 1e-9);
	SWIM_CHECK(keys[1].Position && (*keys[1].Position)[0] == 10.0f);
	SWIM_CHECK(Content(EditProject::FromJson(f.Project.ToJson())) == Content(f.Project)); // Saved and loaded as is.

	auto store = std::make_shared<ReplayAssetStore>();
	SWIM_REQUIRE(store->Open(f.Project.AssetFolder()));
	EditPlayer player({ .Store = store });
	player.Open(f.Project);
	const EditView& v = player.GetView();
	const auto cameraX = [&]
	{
		return v.Primary->GetView().Camera.Position[0];
	};

	player.Seek(1.5);
	SWIM_REQUIRE(v.PrimaryClip == a && v.Primary && v.CameraLayer == low);
	SWIM_CHECK(v.Primary->GetView().Camera.Valid);
	SWIM_CHECK_NEAR(cameraX(), 2.5f, 1e-4f);
	SWIM_CHECK_NEAR(v.CameraLayerSource, 0.5, 1e-9);
	player.Seek(2.2);
	SWIM_CHECK(v.CameraLayer == high && std::abs(v.Primary->GetView().Camera.Position[1] - 5.0f) < 1e-4f);

	// Out of range the clip's own camera is back; seeking back brings the layer back.
	player.Seek(3.5);
	SWIM_CHECK(v.CameraLayer == NoClip && !v.Primary->HasCameraOverride());
	SWIM_CHECK(!v.Primary->GetView().Camera.Valid || v.Primary->GetView().Camera.Camera != "layer");
	player.Seek(1.5);
	SWIM_CHECK(v.CameraLayer == low && v.Primary->HasCameraOverride());
	SWIM_CHECK_NEAR(cameraX(), 2.5f, 1e-4f);

	// Playing through follows the keys.
	player.Play();
	player.Update(0.5);
	player.Pause();
	SWIM_CHECK(v.CameraLayer == high);
	player.Seek(2.75);
	SWIM_CHECK_NEAR(cameraX(), 8.75f, 1e-4f);

	// Closing drops it all: nothing carries over.
	player.Close();
	SWIM_CHECK(v.CameraLayer == NoClip && !v.Primary && !v.Fx.Active());

	ReplayPlayer direct;
	SWIM_REQUIRE(direct.Open(f.Dir.Path / "one.swrp"));
	CameraLayer layer;
	layer.Rig.Position.Set(0.0, Vec3{ 1.0f, 2.0f, 3.0f });
	direct.SetCameraOverride(&layer, 1.0, 0.0);
	SWIM_CHECK(direct.HasCameraOverride() && direct.GetView().Camera.Position[2] == 3.0f);
	direct.Close();
	SWIM_CHECK(!direct.HasCameraOverride());
}

SWIM_TEST("Replay.Edit", "NextClipCarriesTheCameraLayerItWillShowBeforeTheCut")
{
	Fixture f("swim-edit-next-camera-layer");
	ClipId b = NoClip;
	ClipId layer = NoClip;
	f.Edit(
		[&](EditSequence& s)
		{
			InsertClip(f.Project, s, "V1", f.One, 0.0, 2.0, 0.0);
			b = InsertClip(f.Project, s, "V1", f.Two, 0.0, 2.0, 2.0);
			layer = AddCameraLayerClip(f.Project, s, "", 1.5, 2.0); // 1.5..3.5, over the cut at 2.
			CameraPathKey k;
			k.Position = Vec3{ 0.0f, 0.0f, 0.0f };
			KeyCameraLayer(*s.FindClip(layer), 1.5, k, Ease::Linear);
			k.Position = Vec3{ 20.0f, 0.0f, 0.0f };
			KeyCameraLayer(*s.FindClip(layer), 3.5, k, Ease::Linear);
			return 0;
		});

	auto store = std::make_shared<ReplayAssetStore>();
	SWIM_REQUIRE(store->Open(f.Project.AssetFolder()));
	EditPlayer player({ .Store = store });
	player.Open(f.Project);
	const EditView& v = player.GetView();

	// A second before the cut: the next clip already looks through the layer, where it will be at 2.
	player.Seek(1.0);
	SWIM_REQUIRE(v.Next != nullptr);
	SWIM_CHECK(v.NextClip == b);
	SWIM_CHECK(v.CameraLayer == NoClip); // The layer starts at 1.5: the clip showing has its own camera.
	SWIM_CHECK(v.Next->HasCameraOverride());
	SWIM_CHECK(v.Next->GetView().Camera.Valid);
	SWIM_CHECK_NEAR(v.Next->GetView().Camera.Position[0], 5.0f, 1e-3f);

	// At the cut the same camera shows.
	player.Seek(2.0);
	SWIM_REQUIRE(v.PrimaryClip == b && v.Primary);
	SWIM_CHECK(v.CameraLayer == layer);
	SWIM_CHECK_NEAR(v.Primary->GetView().Camera.Position[0], 5.0f, 1e-3f);
}

SWIM_TEST("Replay.Edit", "PlaybackShowsEachClipOnlyFromItsCutWithPrerollAndReachesTheEnd")
{
	for (const bool crossfade : { false, true })
	{
		Fixture f(crossfade ? "swim-edit-cut-timing-xf" : "swim-edit-cut-timing");
		ClipId a = NoClip;
		ClipId b = NoClip;
		ClipId c = NoClip;
		ClipId layer = NoClip;
		f.Edit(
			[&](EditSequence& s)
			{
				a = InsertClip(f.Project, s, "V1", f.One, 0.0, 2.0, 0.0);	// 0..2
				b = InsertClip(f.Project, s, "V1", f.Two, 1.0, 3.0, 2.5);	// 2.5..4.5, after a gap.
				c = InsertClip(f.Project, s, "V1", f.One, 0.0, 2.0, 4.5);	// 4.5..6.5
				s.FindClip(c)->Speed = 1.5;									// Source 0..3.
				layer = AddCameraLayerClip(f.Project, s, "", 4.0, 2.0);		// 4..6, over the cut at 4.5.
				CameraPathKey k;
				k.Position = Vec3{ 1.0f, 2.0f, 3.0f };
				KeyCameraLayer(*s.FindClip(layer), 4.0, k, Ease::Linear);

				if (crossfade)
				{
					s.FindClip(c)->Enter.Kind = TransitionKind::Crossfade;
					s.FindClip(c)->Enter.Duration = 0.5;
				}

				return 0;
			});
		const EditSequence& s = f.Main();
		SWIM_CHECK_NEAR(s.Length(), 6.5, 1e-9);

		auto store = std::make_shared<ReplayAssetStore>();
		SWIM_REQUIRE(store->Open(f.Project.AssetFolder()));
		EditPlayer player({ .Store = store });
		player.Open(f.Project);
		int prerolls = 0;
		// A preroll as a host does it: peek the next clip a second ahead (warming) and look at it.
		player.SetPreroll(1.0,
			[&](ReplayPlayer& next, const EditClip&)
			{
				++prerolls;
				(void)next.Peek(next.GetTime() + 1.0);
				(void)next.GetView();
			});
		const EditView& v = player.GetView();
		SWIM_CHECK_NEAR(player.GetLength(), 6.5, 1e-9);

		// The clip a timeline time shows (the outgoing one through a crossfade) and its source.
		const auto expected = [&](double t, ClipId& id) -> double
		{
			id = NoClip;

			for (const ClipId candidate : { a, b, c })
			{
				const EditClip& clip = *s.FindClip(candidate);

				if (t >= clip.Start - 1e-9 && t < clip.End() - 1e-9)
				{
					id = candidate;
					return clip.SourceAt(t);
				}
			}

			return 0.0;
		};

		// Seeking either side of every cut.
		for (const double cut : { 2.0, 2.5, 4.5 })
		{
			for (const double t : { cut - 0.01, cut + 0.01 })
			{
				player.Seek(t);
				ClipId id = NoClip;
				const double source = expected(t, id);

				if (crossfade && cut == 4.5 && t < cut)
				{
					SWIM_CHECK(v.PrimaryClip == b); // The crossfade comes in over the cut, not before b's frames end.
					continue;
				}

				if (crossfade && cut == 4.5)
				{
					SWIM_CHECK(v.PrimaryClip == c || v.SecondaryClip == c);
					continue;
				}

				SWIM_CHECK_MESSAGE(v.PrimaryClip == id, ("at " + std::to_string(t)).c_str());

				if (id != NoClip && v.Primary)
				{
					SWIM_CHECK_NEAR(v.Primary->GetTime(), source, 1e-6);
				}
			}
		}

		// Playing through: every frame shows the clip under the playhead at its source time, the
		// next clip never shows before its cut, and the playhead reaches the end.
		player.Seek(0.0);
		player.Play();
		int wrong = 0;
		int early = 0;
		double last = 0.0;

		for (int frame = 0; frame < 1000 && player.IsPlaying(); ++frame)
		{
			player.Update(1.0 / 60.0);
			const double t = v.Time;
			last = t;
			ClipId id = NoClip;
			const double source = expected(t, id);
			const bool fading = crossfade && t > 4.5 - 0.5 && t < 4.5 + 0.5;

			for (const ClipId shown : { v.PrimaryClip, v.SecondaryClip })
			{
				if (shown != NoClip && t < s.FindClip(shown)->Start - 1e-6 && !(fading && shown == c))
				{
					++early;
				}
			}

			// On a cut's own frame either side is right (the player holds the outgoing clip's last
			// frame within its epsilon).
			const bool onCut = std::abs(t - 2.0) < 1e-6 || std::abs(t - 2.5) < 1e-6 || std::abs(t - 4.5) < 1e-6 || std::abs(t - 6.5) < 1e-6;

			if (fading || onCut)
			{
				continue;
			}

			if (v.PrimaryClip != id || (id != NoClip && (!v.Primary || std::abs(v.Primary->GetTime() - source) > 1e-6)))
			{
				++wrong;
			}
		}

		SWIM_CHECK_EQUAL(early, 0);
		SWIM_CHECK_EQUAL(wrong, 0);
		SWIM_CHECK_NEAR(last, 6.5, 1e-9);
		SWIM_CHECK(prerolls >= 2);
	}
}

SWIM_TEST("Replay.Edit", "LoadMovesClipCameraPathsOntoCameraLayers")
{
	Fixture f("swim-edit-camera-migrate");
	ClipId a = NoClip;
	ApplyEdit(f.Project,
		[&](EditProject& p)
		{
			EditSequence& s = p.GetMain();
			a = InsertClip(p, s, "V1", f.One, 0.5, 4.0, 2.0); // Source 0.5..4 at 2..5.5.
			ReplayProject& scene = s.FindClip(a)->Project;
			CameraPathKey k;
			k.Position = Vec3{ 1.0f, 0.0f, 0.0f };
			const std::string path = AddCameraPath(scene);
			KeyCameraPath(scene, path, 1.0, k);
			KeyCameraPath(scene, path, 3.0, k);
			CameraRig& wide = scene.Cameras["wide"];
			wide.Name = "wide";
			wide.Position.Set(0.2, Vec3{ 0.0f, 0.0f, 0.0f });
			wide.Position.Set(0.8, Vec3{ 1.0f, 0.0f, 0.0f });
			scene.Cameras["still"].Name = "still";
			scene.SetCut(0.0, "wide");
			scene.SetCut(1.0, "");
			scene.SetCut(3.5, "still");
		});

	// Undo snapshots (FromJson) keep it as it was; loading the saved project moves it.
	SWIM_CHECK(EditProject::FromJson(f.Project.ToJson()).GetMain().FindClip(a)->Project.Cameras.contains("wide"));
	SWIM_REQUIRE(f.Project.Save(f.Dir.Path / "saved"));
	EditProject loaded;
	SWIM_REQUIRE(loaded.Load(f.Dir.Path / "saved"));
	const EditSequence& s = loaded.GetMain();
	const EditClip& clip = *s.FindClip(a);
	SWIM_CHECK(!clip.Project.Cameras.contains("wide") && !clip.Project.Cameras.contains("path-1") && clip.Project.Shots.empty());
	SWIM_REQUIRE(clip.Project.Cuts.size() == 1);
	SWIM_CHECK(clip.Project.Cuts[0].Camera == "still"); // Static cameras stay in the clip.

	// The cut camera over what it showed (source 0.5..1), the path over its span above it.
	const EditTrack* wideTrack = nullptr;
	const EditTrack* pathTrack = nullptr;
	const EditClip* wide = ResolveCameraLayer(s, 2.2);
	const EditClip* path = ResolveCameraLayer(s, 3.0);
	SWIM_REQUIRE(wide && path && wide != path);
	s.FindClip(wide->Id, &wideTrack);
	s.FindClip(path->Id, &pathTrack);
	SWIM_CHECK_NEAR(wide->Start, 2.0, 1e-9);
	SWIM_CHECK_NEAR(wide->End(), 2.5, 1e-9);
	SWIM_CHECK_NEAR(wide->SourceAt(2.2), 0.7, 1e-9);
	SWIM_CHECK(wide->Camera->Rig.Position.Keys.size() == 2 && wide->Camera->Rig.Position.Keys[0].Time == 0.2);
	SWIM_CHECK_NEAR(path->Start, 2.5, 1e-9);
	SWIM_CHECK_NEAR(path->End(), 4.5, 1e-9);
	SWIM_CHECK(wideTrack->Kind == TrackKind::Camera && pathTrack > wideTrack);
	SWIM_CHECK(!ResolveCameraLayer(s, 5.0));
	SWIM_CHECK(ValidateSequence(s).empty());

	// Loading again changes nothing.
	SWIM_REQUIRE(loaded.Save(f.Dir.Path / "again"));
	EditProject again;
	SWIM_REQUIRE(again.Load(f.Dir.Path / "again"));
	SWIM_CHECK(Content(again) == Content(loaded));
}

SWIM_TEST("Replay.Edit", "MagnetSnapsEitherClipEdgeToThePlayheadAndEdges")
{
	Fixture f("swim-edit-magnet");
	ClipId a = NoClip;
	ClipId b = NoClip;
	f.Edit(
		[&](EditSequence& s)
		{
			a = InsertClip(f.Project, s, "V1", f.One, 0.0, 2.0, 0.0);
			b = InsertClip(f.Project, s, "V1", f.Two, 0.0, 1.0, 5.0);
			return 0;
		});

	// b (1 s long) dropped near a's end snaps its start there; near the playhead, its end.
	SWIM_CHECK_NEAR(SnapClipStart(f.Main(), b, 2.05, 0.1), 2.0, 1e-9);
	SWIM_CHECK_NEAR(SnapClipStart(f.Main(), b, 2.96, 0.1, 4.0), 3.0, 1e-9);
	SWIM_CHECK(SnapClipStart(f.Main(), b, 3.5, 0.1, 9.0) == 3.5);
	SWIM_CHECK(SnapClipStart(f.Main(), b, 2.05, 0.0) == 2.05);

	// The razor leaves the rest of the track where it was.
	SplitClip(f.Project, f.Main(), a, 1.0);
	SWIM_CHECK(f.Clip(b).Start == 5.0 && f.Main().FindTrack("V1")->Clips.size() == 3);
}

SWIM_TEST("Replay.Edit", "BeatHitsBurstOnBeatsBarsAndMarkers")
{
	Fixture f("swim-edit-beat-hits");
	const ClipId a = f.Edit(
		[&](EditSequence& s)
		{
			return InsertClip(f.Project, s, "V1", f.One, 0.0, -1.0, 0.0);
		});
	f.Main().Grid.Bpm = 120.0; // Beats every 0.5 s, bars every 2 s.
	SWIM_CHECK(FindEffect("beat_zoom_pulse")->Category == "Beat Hits" && BeatHitPresets().size() == 6);

	BeatHitDesc zoom;
	zoom.Effect = "beat_zoom_pulse";
	zoom.From = 0.0;
	zoom.To = 2.0;
	const BeatHitResult beats = f.Edit(
		[&](EditSequence& s)
		{
			return ApplyBeatHits(f.Project, s, a, zoom);
		});
	SWIM_CHECK(beats.Hits == 4);

	// Full punch on a beat, settled between them; the clip transform carries it.
	SWIM_CHECK_NEAR(ResolveVideo(f.Project, f.Main(), 1.0).Transform.Scale, 1.15f, 1e-4f);
	SWIM_CHECK_NEAR(ResolveVideo(f.Project, f.Main(), 1.45).Transform.Scale, 1.0f, 1e-3f);
	SWIM_CHECK(ResolveVideo(f.Project, f.Main(), 3.0).Transform.Scale == 1.0f);

	// Bars, and marked anchors of a kind; a flash hit lights the frame on its anchor.
	BeatHitDesc flash;
	flash.Effect = "beat_flash_hit";
	flash.Anchor = BeatHitAnchor::Bar;
	SWIM_CHECK(f.Edit(
					[&](EditSequence& s)
					{
						return ApplyBeatHits(f.Project, s, a, flash);
					})
				   .Hits == 2);
	SWIM_CHECK(ResolveVideo(f.Project, f.Main(), 2.0).Effects.Flash > 0.9f);
	f.Main().Markers.push_back({ "drop", 3.25, "cue" });
	flash.Anchor = BeatHitAnchor::Marker;
	flash.MarkerKind = "cue";
	flash.Effect = "beat_spin_hit";
	SWIM_CHECK(ApplyBeatHits(f.Project, f.Main(), a, flash).Hits == 1);
	SWIM_CHECK_NEAR(ResolveVideo(f.Project, f.Main(), 3.25).Transform.Rotation, 360.0f, 1e-3f);
	flash.MarkerKind = "nope";
	SWIM_CHECK_THROWS(ApplyBeatHits(f.Project, f.Main(), a, flash), EditError);
}

SWIM_TEST("Replay.Edit", "RecordedMarkersSurfaceOnClipsSnapSuggestAndRetime")
{
	TempDir dir("swim-edit-recorded-markers");
	const std::filesystem::path path = dir.Path / "fight.swrp";
	{
		SlideSource source;
		ReplayRecorder recorder;
		SWIM_REQUIRE(recorder.Start(path, {}));
		recorder.AddSource(source);

		for (int frame = 0; frame <= 40; ++frame)
		{
			recorder.Capture(frame * 0.1);

			if (frame == 10)
			{
				recorder.RecordMarker(
					{ std::numeric_limits<double>::quiet_NaN(), "hit", 7, { 9 }, 4.0f, { "combo" }, { { "damage", "4" } } });
			}
		}

		recorder.RecordMarker({ 2.5, "kill", 7, { 9 }, 0.0f, {}, {} });
		recorder.RecordMarker({ 2.7, "hit", 9, {}, 1.0f, {}, {} });
		SWIM_REQUIRE(recorder.Stop());
	}

	// Saved in the index (and read back sorted), with their payloads.
	ReplayReader reader;
	SWIM_REQUIRE(reader.Open(path));
	SWIM_REQUIRE(reader.GetMarkers().size() == 3);
	SWIM_CHECK(
		reader.GetMarkers()[0].Time == 1.0 && reader.GetMarkers()[0].Data[0].second == "4" && reader.GetMarkers()[0].Tags[0] == "combo");

	// On a clip trimmed to start at 0.5 s and placed at 10 s: sequence times follow the trim.
	EditProject project;
	project.SetFolder(dir.Path / "edit");
	const std::string rec = ImportMedia(project, path, BinKind::Recording).Id;
	EditSequence& s = project.GetMain();
	const ClipId clip = InsertClip(project, s, "V1", rec, 0.5, 4.0, 10.0);
	auto markers = SequenceMarkers(project, s);
	SWIM_REQUIRE(markers.size() == 3);
	SWIM_CHECK_NEAR(markers[0].Time, 10.5, 1e-6);
	SWIM_CHECK(markers[0].Clip == clip && markers[1].Marker.Kind == "kill");
	MarkerFilter kills;
	kills.Kinds = { "kill" };
	SWIM_CHECK(SequenceMarkers(project, s, kills).size() == 1);
	MarkerFilter about9;
	about9.Subject = 9;
	SWIM_CHECK(SequenceMarkers(project, s, about9).size() == 3);

	// Snap targets, suggestions (the kill weighs most; the hit 0.2 s later is too close).
	const std::vector<double> times = MarkerTimes(markers);
	SWIM_CHECK_NEAR(SnapTime(s, 12.05, 0.1, std::nullopt, NoClip, times), 12.0, 1e-6);
	SuggestDesc desc;
	desc.KindWeights = { { "kill", 10.0f }, { "hit", 1.0f } };
	const auto suggested = SuggestAnchors(markers, desc);
	SWIM_REQUIRE(suggested.size() == 2);
	SWIM_CHECK(suggested[0].Marker.Marker.Kind == "hit" && suggested[1].Marker.Marker.Kind == "kill");

	// Retime: the kill (source 2.5) lands on source 2.8; the clip's remap plays it there.
	AnchorRetimeDesc retime;
	retime.From = 0.5;
	retime.To = 4.0;
	retime.ContentAnchors = { { 2.5, 2.8 } };
	RetimeToAnchors(s.FindClip(clip)->Project, retime, 4.0);
	SWIM_CHECK_NEAR(SourceTimeOfRecording(s.FindClip(clip)->Project, 2.5), 2.8, 2e-3);
}

SWIM_TEST("Replay.Edit", "MontageEffectsMoveFlickerAndGlowOverTime")
{
	const auto stack = [](const char* id)
	{
		return std::vector<ClipEffect>{ ClipEffect{ "fx1", id } };
	};
	const auto moved = [&](const char* id, double source)
	{
		return EvaluateClipTransform({}, stack(id), source);
	};

	for (const char* id : { "montage_twitch", "montage_wiggle", "montage_s_shake", "montage_deep_glow", "montage_optical_flare",
			 "montage_lens_flicker", "montage_chromatic_pulse" })
	{
		const EffectSpec* spec = FindEffect(id);
		SWIM_REQUIRE(spec && spec->Category == "Montage" && spec->FindParam("intensity"));
	}

	// The moving ones move, differently over time, and the same on every evaluation.
	for (const char* id : { "montage_twitch", "montage_wiggle", "montage_s_shake" })
	{
		bool changed = false;

		for (double t = 0.0; t < 1.0; t += 0.07)
		{
			changed = changed || moved(id, t).X != moved(id, t + 0.035).X;
			SWIM_CHECK(moved(id, t) == moved(id, t));
		}

		SWIM_CHECK(changed);
	}

	// Intensity 0 turns an effect off.
	std::vector<ClipEffect> off = stack("montage_s_shake");
	off[0].Numbers["intensity"].Set(0.0, 0.0f);
	SWIM_CHECK(EvaluateClipTransform({}, off, 0.1).IsIdentity());

	// Glow, flare, flicker and pulse drive the screen effects over time.
	SWIM_CHECK(EvaluateEffectStack(stack("montage_deep_glow"), 0.3).Glow > 0.0f);
	const EffectState flare = EvaluateEffectStack(stack("montage_optical_flare"), 0.3);
	SWIM_CHECK(flare.Flare > 0.0f && flare.FlareCenter[0] == 0.7f);
	bool flickers = false;
	float peak = 0.0f;

	for (double t = 0.0; t < 1.0; t += 0.01)
	{
		flickers = flickers || EvaluateEffectStack(stack("montage_lens_flicker"), t).Exposure != 0.0f;
		peak = std::max(peak, EvaluateEffectStack(stack("montage_chromatic_pulse"), t).ChromaticAberration);
	}

	SWIM_CHECK(flickers);
	SWIM_CHECK_NEAR(peak, 0.012f, 0.002f);
}
