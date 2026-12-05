#include "Engine/Systems/Replay/EditAudio.h"
#include "Engine/Systems/Replay/EditProject.h"
#include "Engine/Systems/Replay/ReplayEditing.h"
#include "Engine/Systems/Replay/ReplayPreview.h"
#include "Engine/Systems/Replay/ReplayRecorder.h"
#include "Engine/Systems/Replay/ReplaySequence.h"
#include "Engine/Systems/Replay/ReplayTools.h"
#include "Engine/Systems/Tooling/ImageEncoding.h"
#include "Tests/Framework/Test.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <optional>
#include <thread>

using namespace Swim::Replay;
using Swim::Tooling::Image;
using Swim::Tooling::Json;

namespace
{

	struct TempFile
	{
		explicit TempFile(std::filesystem::path name) : Path(std::filesystem::temp_directory_path() / name)
		{
			std::error_code ignored;
			std::filesystem::remove_all(Path, ignored);
		}

		~TempFile()
		{
			std::error_code ignored;
			std::filesystem::remove_all(Path, ignored);
		}

		std::filesystem::path Path;
	};

	// One node sliding along +X at speed m/s for seconds.
	class MoverSource : public IReplayCaptureSource
	{
	  public:
		explicit MoverSource(float speed) : speed(speed) {}

		void Capture(ReplayCapture& capture) override
		{
			NodeState& mover = capture.Node(10);
			mover.Kind = capture.Name("mesh");
			mover.Pose.Position = { static_cast<float>(capture.GetTime()) * speed, 0.0f, 0.0f };
		}

	  private:
		float speed;
	};

	void RecordMover(const std::filesystem::path& path, double seconds = 4.0, float speed = 1.0f)
	{
		MoverSource source(speed);
		ReplayRecorder recorder;
		SWIM_REQUIRE(recorder.Start(path, {}));
		recorder.AddSource(source);

		for (int frame = 0; frame <= static_cast<int>(seconds * 10.0 + 0.5); ++frame)
		{
			recorder.Capture(frame * 0.1);
		}

		SWIM_REQUIRE(recorder.Stop());
	}

	Image Solid(std::uint32_t w, std::uint32_t h, std::uint8_t r, std::uint8_t g, std::uint8_t b)
	{
		Image image{ w, h, {} };

		for (std::uint32_t i = 0; i < w * h; ++i)
		{
			image.Rgba.insert(image.Rgba.end(), { r, g, b, 255 });
		}

		return image;
	}

	const std::uint8_t* Pixel(const Image& image, std::uint32_t x, std::uint32_t y)
	{
		return image.Rgba.data() + (std::size_t(y) * image.Width + x) * 4;
	}

	// A renderer that paints each frame with its time (red, tenths of a second) and fov (green).
	PreviewRenderer FakeRenderer(std::vector<PreviewRequest>& seen)
	{
		return [&seen](const PreviewRequest& request, PreviewReply reply)
		{
			seen.push_back(request);
			reply(Solid(request.Width, request.Height, static_cast<std::uint8_t>(std::lround(request.Time * 10.0)),
					  static_cast<std::uint8_t>(std::lround(request.Camera.Fov)), 7),
				{});
		};
	}

	bool Near(const Vec3& a, const Vec3& b, float tolerance = 1.0e-3f)
	{
		return std::abs(a[0] - b[0]) <= tolerance && std::abs(a[1] - b[1]) <= tolerance && std::abs(a[2] - b[2]) <= tolerance;
	}

} // namespace

SWIM_TEST("Tooling.Images", "PngBase64AndContactSheetTiling")
{
	SWIM_CHECK(Swim::Tooling::EncodeBase64(std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>("Man"), 3)) == "TWFu");
	SWIM_CHECK(Swim::Tooling::EncodeBase64(std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>("Ma"), 2)) == "TWE=");
	SWIM_CHECK(Swim::Tooling::EncodeBase64(std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>("M"), 1)) == "TQ==");

	const std::vector<std::uint8_t> png = Swim::Tooling::EncodePng(Solid(3, 2, 10, 20, 30));
	SWIM_REQUIRE(png.size() > 33);
	SWIM_CHECK(png[0] == 0x89 && png[1] == 'P' && png[2] == 'N' && png[3] == 'G');
	SWIM_CHECK(png[12] == 'I' && png[13] == 'H' && png[14] == 'D' && png[15] == 'R');
	SWIM_CHECK(png[19] == 3 && png[23] == 2 && png[24] == 8 && png[25] == 6);
	SWIM_CHECK(Swim::Tooling::EncodePng(Image{ 2, 2, { 1, 2, 3 } }).empty());

	const std::vector<Image> frames{ Solid(8, 8, 255, 0, 0), Solid(16, 8, 0, 255, 0), Solid(4, 4, 0, 0, 255) };
	const Image sheet = Swim::Tooling::TileImages(frames, 8, 8, 2, 2, 0xFF000000u);
	SWIM_REQUIRE(sheet.IsValid());
	SWIM_CHECK(sheet.Width == 2 * 8 + 3 * 2 && sheet.Height == 2 * 8 + 3 * 2);
	SWIM_CHECK(Pixel(sheet, 2 + 4, 2 + 4)[0] == 255);						// Red fills its cell.
	SWIM_CHECK(Pixel(sheet, 12 + 4, 2 + 4)[1] == 255);						// Green is letterboxed to 8x4, centred...
	SWIM_CHECK(Pixel(sheet, 12 + 4, 2 + 0)[1] == 0);						// ...so the cell's top row is background.
	SWIM_CHECK(Pixel(sheet, 2 + 4, 12 + 4)[2] == 255);						// Blue scaled up into the second row.
	SWIM_CHECK(Pixel(sheet, 0, 0)[3] == 255 && Pixel(sheet, 0, 0)[0] == 0); // Gap.
}

SWIM_TEST("Tooling.Images", "ToolResultsCarryImageContent")
{
	Swim::Tooling::ToolServer server;
	server.Register({ "img", "", {}, [](const Json&)
		{
			Json r = Json::MakeObject();
			r["path"] = "x.png";
			Json content = Json::MakeArray();
			const std::uint8_t bytes[] = { 1, 2, 3 };
			content.Push(Swim::Tooling::ImageContent(bytes));
			r["$content"] = std::move(content);
			return r;
		} });
	Json call = Json::Parse(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"img","arguments":{}}})");
	const auto response = server.HandleMessage(call);
	SWIM_REQUIRE(response.has_value());
	const Json& result = (*response)["result"];
	SWIM_REQUIRE(result["content"].Size() == 2);
	SWIM_CHECK(result["content"][std::size_t{ 1 }]["type"].AsString() == "image");
	SWIM_CHECK(result["content"][std::size_t{ 1 }]["data"].AsString() == "AQID");
	SWIM_CHECK(result["content"][std::size_t{ 0 }]["text"].AsString().find("$content") == std::string::npos);
	SWIM_CHECK(!result["structuredContent"].Contains("$content") && result["structuredContent"]["path"].AsString() == "x.png");
}

SWIM_TEST("Replay.Preview", "PeekLeavesTheTransportAndFrustaAreGeometric")
{
	TempFile file("swim-replay-peek.swrp");
	RecordMover(file.Path);
	ReplayPlayer player;
	SWIM_REQUIRE(player.Open(file.Path));
	player.Seek(1.0);
	const auto discontinuities = player.GetDiscontinuities();
	const ReplayView later = player.Peek(3.0);
	SWIM_CHECK_NEAR(later.Time, 3.0, 1e-9);
	SWIM_REQUIRE(!later.Nodes.empty());
	SWIM_CHECK_NEAR(later.Nodes[0].Pose.Position[0], 3.0f, 1e-3f);
	SWIM_CHECK_NEAR(player.GetTime(), 1.0, 1e-9);
	SWIM_CHECK_NEAR(player.GetView().Nodes[0].Pose.Position[0], 1.0f, 1e-3f);
	SWIM_CHECK(player.GetDiscontinuities() == discontinuities);

	// Playback after a peek still crosses frames normally.
	player.Play();
	player.Update(0.5);
	SWIM_CHECK_NEAR(player.GetView().Nodes[0].Pose.Position[0], 1.5f, 1e-3f);

	CameraPose pose;
	pose.Position = { 1.0f, 2.0f, 3.0f };
	pose.Fov = 90.0f;
	const CameraFrustum f = MakeFrustum(pose, 1.0f, 1.0f, 2.0f);
	SWIM_CHECK(Near(f.Forward, { 0.0f, 0.0f, -1.0f }));
	SWIM_CHECK(Near(f.Far[0], { -1.0f, 0.0f, 1.0f }));
	SWIM_CHECK(Near(f.Far[2], { 3.0f, 4.0f, 1.0f }));
	SWIM_CHECK(Near(f.Near[1], { 2.0f, 1.0f, 2.0f }));

	const auto times = SampleTimes(0.0, 4.0, 4);
	SWIM_REQUIRE(times.size() == 4);
	SWIM_CHECK_NEAR(times[0], 0.5, 1e-12);
	SWIM_CHECK_NEAR(times[3], 3.5, 1e-12);

	CameraPath path;
	path.Kind = PathKind::Bezier;
	path.Points = { { { 0.0f, 0.0f, 0.0f } }, { { 10.0f, 0.0f, 0.0f } } };
	path.AutoTangents();
	const PathViz viz = SamplePathViz(path, 8, 4);
	SWIM_CHECK(viz.Keys.size() == 2 && viz.Handles.size() == 2 && viz.Ticks.size() == 5);
	SWIM_CHECK(Near(viz.Ticks[2], { 5.0f, 0.0f, 0.0f }, 1e-2f));
	SWIM_CHECK(Near(viz.TickDirections[2], { 1.0f, 0.0f, 0.0f }, 1e-2f));
	SWIM_CHECK_NEAR(viz.Length, 10.0f, 1e-2f);
}

SWIM_TEST("Replay.Preview", "RenderAndContactSheetToolsUseTheHostRenderer")
{
	TempFile file("swim-replay-preview.swrp");
	TempFile out("swim-replay-preview-out");
	RecordMover(file.Path);
	ReplayPlayer player;
	SWIM_REQUIRE(player.Open(file.Path));
	ReplayProject& project = player.GetProject();
	CameraRig& rig = project.EditCamera("wide");
	rig.Position.Set(0.0, Vec3{ 0.0f, 2.0f, 8.0f });
	rig.Fov.Set(0.0, 40.0f);
	project.SetShot({ "s1", "wide", 1.0, 3.0 });
	CameraPath& path = project.EditPath("fly");
	path.Points = { { { 0.0f, 1.0f, 0.0f } }, { { 0.0f, 1.0f, -10.0f } } };
	player.Seek(0.5);

	std::vector<PreviewRequest> seen;
	Swim::Tooling::ToolServer server;
	ReplayToolsDesc desc;
	desc.Prefix = "replay.";
	desc.PreviewDirectory = out.Path;
	desc.RenderPreview = FakeRenderer(seen);
	RegisterReplayTools(server, player, desc);

	Json args = Json::MakeObject();
	args["time"] = 2.0;
	args["width"] = 64;
	args["height"] = 32;
	args["options"]["hud"] = "off";
	Json r = server.Call("replay.preview.render", args);
	SWIM_REQUIRE(seen.size() == 1);
	SWIM_CHECK(seen[0].Width == 64 && seen[0].Height == 32 && seen[0].Options.at("hud") == "off");
	SWIM_CHECK_NEAR(seen[0].Time, 2.0, 1e-9);
	SWIM_CHECK(seen[0].Camera.Camera == "wide" && seen[0].Camera.Shot == "s1");
	SWIM_CHECK(std::filesystem::exists(r["path"].AsString()));
	SWIM_CHECK(r["$content"][std::size_t{ 0 }]["mimeType"].AsString() == "image/png");
	SWIM_CHECK_NEAR(player.GetTime(), 0.5, 1e-9); // Previews never move the transport.

	// An explicit pose overrides the camera; inline can be turned off.
	args = Json::MakeObject();
	args["position"] = ToJson(Vec3{ 5.0f, 5.0f, 5.0f });
	args["lookAt"] = ToJson(Vec3{ 0.0f, 0.0f, 0.0f });
	args["fov"] = 75.0;
	args["inline"] = false;
	r = server.Call("replay.preview.render", args);
	SWIM_CHECK(seen.back().Camera.Fov == 75.0f && Near(seen.back().Camera.Position, { 5.0f, 5.0f, 5.0f }));
	SWIM_CHECK(!r.Contains("$content"));

	// A shot sheet: frames spread over the shot, tiled.
	args = Json::MakeObject();
	args["shot"] = "s1";
	args["frames"] = 4;
	args["cellWidth"] = 32;
	args["cellHeight"] = 16;
	seen.clear();
	r = server.Call("replay.preview.contact_sheet", args);
	SWIM_REQUIRE(seen.size() == 4);
	SWIM_CHECK_NEAR(seen[0].Time, 1.25, 1e-9);
	SWIM_CHECK_NEAR(seen[3].Time, 2.75, 1e-9);
	SWIM_CHECK(r["frames"].Size() == 4 && r["width"].AsInt() == 2 * 32 + 3 * 4);
	SWIM_CHECK(std::filesystem::exists(r["path"].AsString()));

	// A path sheet flies along the path, looking along it.
	args = Json::MakeObject();
	args["pathName"] = "fly";
	args["frames"] = 3;
	seen.clear();
	server.Call("replay.preview.contact_sheet", args);
	SWIM_REQUIRE(seen.size() == 3);
	SWIM_CHECK(Near(seen[2].Camera.Position, { 0.0f, 1.0f, -10.0f }));
	SWIM_CHECK(Near(Swim::Animation::Rotate(seen[1].Camera.Rotation, { 0.0f, 0.0f, -1.0f }), { 0.0f, 0.0f, -1.0f }));

	SWIM_CHECK_THROWS(server.Call("replay.preview.contact_sheet", Json::MakeObject()), Swim::Tooling::ToolError);

	// A host answering later (frames from now) completes the call then.
	std::optional<PreviewReply> pending;
	desc.RenderPreview = [&](const PreviewRequest&, PreviewReply reply)
	{
		pending = std::move(reply);
	};
	Swim::Tooling::ToolServer deferred;
	RegisterReplayTools(deferred, player, desc);
	std::optional<std::string> response;
	deferred.HandleAsync(R"({"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"replay.preview.render","arguments":{}}})",
		[&](std::optional<std::string> body)
		{
			response = std::move(body);
		});
	SWIM_CHECK(!response && pending);
	(*pending)(Solid(8, 8, 1, 2, 3), {});
	SWIM_REQUIRE(response.has_value());
	SWIM_CHECK(response->find("\"image\"") != std::string::npos);

	// Failures and a missing renderer are tool errors.
	desc.RenderPreview = [](const PreviewRequest&, PreviewReply reply)
	{
		reply({}, "device lost");
	};
	Swim::Tooling::ToolServer failing;
	RegisterReplayTools(failing, player, desc);
	SWIM_CHECK_THROWS(failing.Call("replay.preview.render"), Swim::Tooling::ToolError);
	desc.RenderPreview = nullptr;
	Swim::Tooling::ToolServer none;
	RegisterReplayTools(none, player, desc);
	SWIM_CHECK_THROWS(none.Call("replay.preview.render"), Swim::Tooling::ToolError);
}

SWIM_TEST("Replay.Preview", "VizToolsDescribePathsCamerasAndKeys")
{
	TempFile file("swim-replay-viz.swrp");
	RecordMover(file.Path);
	ReplayPlayer player;
	SWIM_REQUIRE(player.Open(file.Path));
	ReplayProject& project = player.GetProject();
	project.EditPath("p").Points = { { { 0.0f, 0.0f, 0.0f } }, { { 4.0f, 0.0f, 0.0f } }, { { 4.0f, 0.0f, 4.0f } } };
	CameraRig& rig = project.EditCamera("r");
	rig.Path = "p";
	rig.Progress.Set(0.0, 0.0f);
	rig.Progress.Set(4.0, 1.0f);
	rig.Fov.Set(0.0, 50.0f);
	project.SetCut(0.0, "r");
	player.Refresh();
	Swim::Tooling::ToolServer server;
	RegisterReplayTools(server, player);

	Json args = Json::MakeObject();
	args["name"] = "p";
	args["ticks"] = 2;
	Json r = server.Call("viz.path", args);
	SWIM_CHECK(r["keys"].Size() == 3 && r["ticks"].Size() == 3 && r["curve"].Size() > 3);
	SWIM_CHECK(r["length"].AsNumber() > 7.0 && r["length"].AsNumber() < 8.5);

	args = Json::MakeObject();
	args["time"] = 2.0;
	args["aspect"] = 2.0;
	r = server.Call("viz.camera", args);
	SWIM_CHECK(r["camera"].AsString() == "r" && r["frustum"]["far"].Size() == 4);
	SWIM_CHECK_NEAR(r["fov"].AsNumber(), 50.0, 1e-4);

	args = Json::MakeObject();
	args["from"] = 0.0;
	args["to"] = 4.0;
	args["count"] = 8;
	r = server.Call("viz.shot", args);
	SWIM_REQUIRE(r["samples"].Size() == 8);
	const Vec3 first = Vec3FromJson(r["curve"][std::size_t{ 0 }]);
	const Vec3 last = Vec3FromJson(r["curve"][std::size_t{ 7 }]);
	SWIM_CHECK(first[2] < 1.0f && last[2] > 3.0f); // Along the path from start to end.

	args = Json::MakeObject();
	args["camera"] = "r";
	r = server.Call("viz.keys", args);
	SWIM_CHECK(r["path"].AsString() == "p" && r["progress"].Size() == 2);
	SWIM_CHECK(Near(Vec3FromJson(r["progress"][std::size_t{ 1 }]["position"]), { 4.0f, 0.0f, 4.0f }));
	SWIM_CHECK(r["fov"].Size() == 1);
}

SWIM_TEST("Replay.Sequence", "LayoutAndTransitions")
{
	ReplaySequence sequence;
	sequence.Items = { { "a", "a.swrp" }, { "b", "b.swrp", "", 1.0, 9.0, { TransitionKind::Crossfade, 2.0 } },
		{ "c", "c.swrp", "", 0.0, -1.0, { TransitionKind::Fade, 2.0, { 1.0f, 0.0f, 0.0f } } } };
	const std::vector<double> lengths{ 10.0, 20.0, 6.0 };
	const auto spans = sequence.Layout(lengths);
	SWIM_REQUIRE(spans.size() == 3);
	SWIM_CHECK_NEAR(spans[1].Start, 8.0, 1e-9);
	SWIM_CHECK_NEAR(spans[1].End, 16.0, 1e-9);
	SWIM_CHECK_NEAR(spans[2].Start, 16.0, 1e-9);
	SWIM_CHECK_NEAR(spans[2].End, 22.0, 1e-9);

	SequenceSample s = ReplaySequence::Sample(sequence.Items, spans, 9.0);
	SWIM_CHECK(s.Primary == 0 && s.Secondary == 1);
	SWIM_CHECK_NEAR(s.Weight, 0.5f, 1e-6f);
	SWIM_CHECK_NEAR(s.PrimaryTime, 9.0, 1e-9);
	SWIM_CHECK_NEAR(s.SecondaryTime, 2.0, 1e-9); // In 1 + 1 second.

	s = ReplaySequence::Sample(sequence.Items, spans, 15.5);
	SWIM_CHECK(s.Primary == 1 && s.Secondary == -1);
	SWIM_CHECK_NEAR(s.FadeAmount, 0.5f, 1e-6f);
	SWIM_CHECK(Near(s.FadeColor, { 1.0f, 0.0f, 0.0f }));
	s = ReplaySequence::Sample(sequence.Items, spans, 16.5);
	SWIM_CHECK(s.Primary == 2);
	SWIM_CHECK_NEAR(s.FadeAmount, 0.5f, 1e-6f);
	SWIM_CHECK_NEAR(s.PrimaryTime, 0.5, 1e-9);
	s = ReplaySequence::Sample(sequence.Items, spans, 5.0);
	SWIM_CHECK(s.Primary == 0 && s.FadeAmount == 0.0f);
	s = ReplaySequence::Sample(sequence.Items, spans, 100.0);
	SWIM_CHECK(s.Primary == 2);
	SWIM_CHECK_NEAR(s.PrimaryTime, 6.0, 1e-9);
	SWIM_CHECK(ReplaySequence::Sample({}, {}, 1.0).Primary == -1);

	// A crossfade longer than half an item is limited.
	sequence.Items[1].Enter.Duration = 50.0;
	SWIM_CHECK_NEAR(sequence.Layout(lengths)[1].Start, 6.0, 1e-9);

	const ReplaySequence copy = ReplaySequence::FromJson(Json::Parse(sequence.ToJson().Dump()));
	SWIM_REQUIRE(copy.Items.size() == 3);
	SWIM_CHECK(copy.Items[2].Enter.Kind == TransitionKind::Fade && Near(copy.Items[2].Enter.Color, { 1.0f, 0.0f, 0.0f }));
	SWIM_CHECK_NEAR(copy.Items[1].Out, 9.0, 1e-9);
	SWIM_CHECK_THROWS(ReplaySequence::FromJson(Json::Parse(R"({"items":[{"recording":""}]})")), std::runtime_error);
}

SWIM_TEST("Replay.Sequence", "PlayerAndToolsPlayRecordingsBackToBack")
{
	TempFile dir("swim-replay-sequence");
	std::filesystem::create_directories(dir.Path);
	RecordMover(dir.Path / "one.swrp", 4.0, 1.0f);
	RecordMover(dir.Path / "two.swrp", 4.0, -1.0f);

	ReplayPlayer main;
	SequencePlayer sequence;
	sequence.SetRoot(dir.Path);
	Swim::Tooling::ToolServer server;
	ReplayToolsDesc desc;
	desc.Root = dir.Path;
	desc.Sequence = &sequence;
	RegisterReplayTools(server, main, desc);

	Json args = Json::MakeObject();
	args["recording"] = "one.swrp";
	SWIM_CHECK(server.Call("sequence.add", args)["opened"].AsBool());
	args["recording"] = "two.swrp";
	args["transition"] = "crossfade";
	args["duration"] = 1.0;
	args["in"] = 0.5;
	Json r = server.Call("sequence.add", args);
	SWIM_CHECK_NEAR(r["length"].AsNumber(), 4.0 + 3.5 - 1.0, 1e-6);
	args = Json::MakeObject();
	args["recording"] = "missing.swrp";
	r = server.Call("sequence.add", args);
	SWIM_CHECK(!r["opened"].AsBool() && !r["error"].AsString().empty());
	args = Json::MakeObject();
	args["index"] = 2;
	server.Call("sequence.remove", args);

	// Inside the crossfade both players are positioned at their own times.
	args = Json::MakeObject();
	args["time"] = 3.5;
	r = server.Call("sequence.seek", args);
	SWIM_CHECK(r["primary"].AsInt() == 0 && r["secondary"].AsInt() == 1);
	SWIM_CHECK_NEAR(r["weight"].AsNumber(), 0.5, 1e-6);
	const SequenceView& view = sequence.GetView();
	SWIM_REQUIRE(view.Primary && view.Secondary);
	SWIM_CHECK_NEAR(view.Primary->GetTime(), 3.5, 1e-6);
	SWIM_CHECK_NEAR(view.Secondary->GetTime(), 1.0, 1e-6);
	SWIM_CHECK_NEAR(view.Secondary->GetView().Nodes[0].Pose.Position[0], -1.0f, 1e-3f);

	// Playing steps the players forward (no seeks while in step).
	sequence.Play();
	const auto jumps = view.Primary->GetDiscontinuities();
	sequence.Update(0.25);
	SWIM_CHECK_NEAR(view.Primary->GetTime(), 3.75, 1e-6);
	SWIM_CHECK(view.Primary->GetDiscontinuities() == jumps);

	for (int i = 0; i < 40; ++i)
	{
		sequence.Update(0.25);
	}

	SWIM_CHECK(!sequence.IsPlaying());
	SWIM_CHECK(sequence.GetView().PrimaryIndex == 1 && sequence.GetView().Secondary == nullptr);

	// Reorder, change the transition, save and load.
	args = Json::MakeObject();
	args["from"] = 1;
	args["to"] = 0;
	server.Call("sequence.move", args);
	SWIM_CHECK(sequence.GetSequence().Items[0].Recording == "two.swrp");
	args = Json::MakeObject();
	args["index"] = 1;
	args["transition"] = "fade";
	args["duration"] = 2.0;
	args["color"] = ToJson(Vec3{ 1.0f, 1.0f, 1.0f });
	server.Call("sequence.set_transition", args);
	r = server.Call("sequence.list");
	SWIM_REQUIRE(r["items"].Size() == 2);
	SWIM_CHECK(r["items"][std::size_t{ 1 }]["transition"]["kind"].AsString() == "fade");
	SWIM_CHECK_NEAR(r["items"][std::size_t{ 1 }]["start"].AsNumber(), 3.5, 1e-6);
	args = Json::MakeObject();
	args["path"] = "cut.json";
	server.Call("sequence.save", args);
	const ReplayPlayer* held = sequence.GetPlayer(0);
	SWIM_CHECK(held && sequence.Holds(held));
	sequence.GetSequence().Items.clear();
	sequence.Changed();
	SWIM_CHECK(!sequence.Holds(held)); // Its slot went with the item: a host lets go of the pointer.
	server.Call("sequence.load", args);
	SWIM_CHECK(sequence.GetSequence().Items.size() == 2 && sequence.GetSequence().Items[1].Enter.Kind == TransitionKind::Fade);
	args = Json::MakeObject();
	args["time"] = 3.0;
	r = server.Call("sequence.seek", args);
	SWIM_CHECK(r["primary"].AsInt() == 0);
	SWIM_CHECK_NEAR(r["fadeAmount"].AsNumber(), 0.5, 1e-6);
}

SWIM_TEST("Replay.Sequence", "AudioClipsEffectTracksAndEffectTransitions")
{
	ReplaySequence sequence;
	sequence.Items = { { "a", "a.swrp" }, { "b", "b.swrp", "", 0.0, -1.0, { TransitionKind::WhipPan, 1.0, {}, 0.0f, 30.0f } },
		{ "c", "c.swrp", "", 0.0, -1.0, { TransitionKind::Flash, 0.5 } } };
	const auto spans = sequence.Layout(std::vector<double>{ 10.0, 10.0, 10.0 });
	SWIM_REQUIRE(spans.size() == 3);
	SWIM_CHECK_NEAR(spans[1].Start, 10.0, 1e-9); // Effect transitions do not overlap the items.

	// Centred on the cut: a whip peaks on it, a flash rises into it and decays after.
	EffectState e = TransitionEffects(sequence.Items, spans, 10.0);
	SWIM_CHECK_NEAR(e.MotionBlur, 160.0f, 1e-3f);
	SWIM_CHECK_NEAR(e.MotionBlurAngle, 30.0f, 1e-6f);
	SWIM_CHECK_NEAR(TransitionEffects(sequence.Items, spans, 10.25).MotionBlur, 80.0f, 1e-3f);
	SWIM_CHECK(TransitionEffects(sequence.Items, spans, 10.5).MotionBlur == 0.0f);
	e = TransitionEffects(sequence.Items, spans, 20.0);
	SWIM_CHECK_NEAR(e.Flash, 1.0f, 1e-6f);
	SWIM_CHECK(Near(e.FlashColor, { 1.0f, 1.0f, 1.0f })); // Black means the default white.
	SWIM_CHECK_NEAR(TransitionEffects(sequence.Items, spans, 20.125).Flash, 0.25f, 1e-5f);
	SWIM_CHECK(TransitionEffects(sequence.Items, spans, 5.0) == EffectState{});

	// Clips: placement on the timeline, gain and smooth fades.
	AudioClip clip{ "song", "song.wav", 2.0, 44.234, 10.0, 0.5f, 1.0, 2.0 };
	SWIM_CHECK(clip.GainAt(1.9, 0.0) == 0.0f);
	SWIM_CHECK_NEAR(clip.GainAt(2.5, 0.0), 0.25f, 1e-6f);
	SWIM_CHECK_NEAR(clip.GainAt(5.0, 0.0), 0.5f, 1e-6f);
	SWIM_CHECK_NEAR(clip.GainAt(11.0, 0.0), 0.25f, 1e-6f);
	SWIM_CHECK(clip.GainAt(12.0, 0.0) == 0.0f);
	SWIM_CHECK_NEAR(clip.FileTime(3.0), 45.234, 1e-9);
	clip.Length = -1.0;
	SWIM_CHECK_NEAR(clip.End(100.0), 2.0 + 100.0 - 44.234, 1e-9);
	SWIM_CHECK(clip.End(0.0) > 1.0e29); // Unknown file length: open ended.

	// Effect tracks evaluate with clamps and defaults.
	sequence.Effects.Floats["blur"].Set(0.0, 0.0f);
	sequence.Effects.Floats["blur"].Set(1.0, 2.0f);
	sequence.Effects.Colors["fade_color"].Set(0.0, { 1.0f, 0.0f, 0.0f });
	e = sequence.Effects.Evaluate(0.25);
	SWIM_CHECK_NEAR(e.Blur, 0.5f, 1e-6f);
	SWIM_CHECK_NEAR(sequence.Effects.Evaluate(0.9).Blur, 1.0f, 1e-6f);
	SWIM_CHECK(Near(e.FadeColor, { 1.0f, 0.0f, 0.0f }) && e.LetterboxAspect == 2.39f);
	const EffectState sum = CombineEffects(e, TransitionEffects(sequence.Items, spans, 10.0));
	SWIM_CHECK(sum.MotionBlur == 160.0f && sum.Blur == e.Blur);

	// JSON keeps all of it; undo restores it.
	sequence.Audio = { clip };
	const ReplaySequence copy = ReplaySequence::FromJson(Json::Parse(sequence.ToJson().Dump()));
	SWIM_REQUIRE(copy.Audio.size() == 1);
	SWIM_CHECK(copy.Audio[0].Path == "song.wav" && copy.Audio[0].Length == -1.0);
	SWIM_CHECK_NEAR(copy.Audio[0].FileOffset, 44.234, 1e-9);
	SWIM_CHECK_NEAR(copy.Audio[0].FadeOut, 2.0, 1e-9);
	SWIM_CHECK(copy.Items[1].Enter.Kind == TransitionKind::WhipPan && copy.Items[1].Enter.Angle == 30.0f);
	SWIM_CHECK(copy.Effects.Evaluate(0.25) == e);
	SWIM_CHECK_THROWS(ReplaySequence::FromJson(Json::Parse(R"({"items":[],"effects":{"nope":[]}})")), std::runtime_error);

	sequence.Checkpoint();
	sequence.Audio.clear();
	sequence.Effects = {};
	SWIM_CHECK(sequence.Undo() && sequence.Audio.size() == 1 && sequence.Effects.Floats.count("blur") == 1);
	SWIM_CHECK(sequence.Redo() && sequence.Audio.empty());
	SWIM_CHECK(!sequence.Redo() && sequence.CanUndo());
}

SWIM_TEST("Replay.Sequence", "AudioEffectUndoAndFocusTools")
{
	TempFile dir("swim-replay-sequence-edit");
	std::filesystem::create_directories(dir.Path);
	RecordMover(dir.Path / "one.swrp", 4.0, 1.0f);
	RecordMover(dir.Path / "two.swrp", 4.0, -1.0f);

	ReplayPlayer main;
	SequencePlayer sequence;
	sequence.SetRoot(dir.Path);
	Swim::Tooling::ToolServer server;
	ReplayToolsDesc desc;
	desc.Root = dir.Path;
	desc.Sequence = &sequence;
	RegisterReplayTools(server, main, desc);

	Json args = Json::MakeObject();
	args["recording"] = "one.swrp";
	server.Call("sequence.add", args);
	args["recording"] = "two.swrp";
	args["transition"] = "whip_pan";
	args["duration"] = 0.5;
	args["angle"] = 90.0;
	server.Call("sequence.add", args);
	SWIM_CHECK_NEAR(sequence.GetLength(), 8.0, 1e-6);

	// Audio clips: placement, gain in decibels, the name from the file.
	args = Json::MakeObject();
	args["path"] = "song.wav";
	args["fileOffset"] = 44.234;
	args["gainDb"] = -6.0;
	Json r = server.Call("audio.add", args);
	SWIM_CHECK(r["name"].AsString() == "song");
	SWIM_REQUIRE(sequence.GetSequence().Audio.size() == 1);
	SWIM_CHECK_NEAR(sequence.GetSequence().Audio[0].Gain, 0.501f, 1e-3f);
	args = Json::MakeObject();
	args["name"] = "song";
	args["fadeIn"] = 0.5;
	server.Call("audio.set", args);
	SWIM_CHECK_NEAR(sequence.GetSequence().Audio[0].FadeIn, 0.5, 1e-9);
	SWIM_CHECK(server.Call("audio.list")["clips"].Size() == 1);

	// Effect keys and presets; samples include the transitions.
	args = Json::MakeObject();
	args["channel"] = "vignette";
	args["time"] = 1.0;
	args["value"] = 0.5;
	server.Call("effect.key", args);
	args = Json::MakeObject();
	args["preset"] = "flash";
	args["time"] = 2.0;
	server.Call("effect.preset", args);
	args = Json::MakeObject();
	args["time"] = 4.0;
	r = server.Call("effect.sample", args)["samples"][std::size_t{ 0 }];
	SWIM_CHECK_NEAR(r["motion_blur"].AsNumber(), 160.0, 1e-3);
	SWIM_CHECK_NEAR(r["motion_angle"].AsNumber(), 90.0, 1e-6);
	SWIM_CHECK_NEAR(r["vignette"].AsNumber(), 0.5, 1e-6);
	args["time"] = 2.0;
	SWIM_CHECK_NEAR(server.Call("effect.sample", args)["samples"][std::size_t{ 0 }]["flash"].AsNumber(), 1.0, 1e-6);

	// A failed change leaves no history; every change is one undo step.
	args = Json::MakeObject();
	args["channel"] = "fade_color";
	args["value"] = 1.0;
	SWIM_CHECK_THROWS(server.Call("effect.key", args), std::exception);
	SWIM_CHECK(server.Call("effect.list")["channels"].Contains("flash"));
	SWIM_CHECK(server.Call("sequence.undo")["undone"].AsBool());
	SWIM_CHECK(!server.Call("effect.list")["channels"].Contains("flash"));
	SWIM_CHECK(server.Call("effect.list")["channels"].Contains("vignette"));
	server.Call("sequence.redo");
	SWIM_CHECK(server.Call("effect.list")["channels"].Contains("flash"));
	args = Json::MakeObject();
	args["from"] = 1.5;
	args["to"] = 3.0;
	SWIM_CHECK(server.Call("effect.clear", args)["removed"].AsInt() >= 3);
	SWIM_CHECK(!server.Call("effect.list")["channels"].Contains("flash"));

	// Near a cut the next item is opened and parked at its in point.
	args = Json::MakeObject();
	args["time"] = 3.0;
	server.Call("sequence.seek", args);
	SWIM_CHECK(sequence.GetView().NextIndex == 1 && sequence.GetView().Next != nullptr);
	const auto jumps = sequence.GetClock().Discontinuities;
	server.Call("sequence.seek", args);
	SWIM_CHECK(sequence.GetClock().Discontinuities == jumps + 1);

	// Focus: the replay tools edit an item's own project (a slow-motion speed ramp here).
	args = Json::MakeObject();
	args["index"] = 1;
	server.Call("sequence.focus", args);
	args = Json::MakeObject();
	args["keys"] = Json::Parse("[[0, 0.5]]");
	server.Call("time.scale", args);
	SWIM_CHECK_NEAR(sequence.GetLength(), 4.0 + 8.0, 1e-3);
	SWIM_CHECK(main.GetProject().TimeScale.Empty());
	args = Json::MakeObject();
	args["main"] = true;
	server.Call("sequence.focus", args);
	server.Call("time.scale", Json::Parse(R"({"keys":[[0, 0.5]]})"));
	SWIM_CHECK(!main.GetProject().TimeScale.Empty());
}

SWIM_TEST("Replay.Camera", "OrbitFollowSplineAndDeterministicDamping")
{
	TempFile dir("swim-replay-rigs");
	std::filesystem::create_directories(dir.Path);
	RecordMover(dir.Path / "mover.swrp", 4.0, 1.0f);
	ReplayPlayer player;
	SWIM_REQUIRE(player.Open(dir.Path / "mover.swrp"));
	Swim::Tooling::ToolServer server;
	RegisterReplayTools(server, player, {});
	const std::string mover = FormatNodeId(10);
	const auto cutTo = [&](const char* camera)
	{
		player.GetProject().Cuts = { { 0.0, camera } };
		player.Refresh();
	};

	// Orbit: around the moving node at 90 degrees per second, looking at it.
	Json args = Json::Parse(R"({"camera":"o","radius":2,"height":1,"angle":0,"speed":90,"time":0})");
	args["node"] = mover;
	server.Call("camera.orbit", args);
	cutTo("o");
	player.Seek(1.0);
	CameraPose pose = player.GetView().Camera;
	SWIM_CHECK(Near(pose.Position, { 3.0f, 1.0f, 0.0f }));
	const Vec3 forward = Swim::Animation::Rotate(pose.Rotation, { 0.0f, 0.0f, -1.0f });
	SWIM_CHECK(Near(forward, { -2.0f / std::sqrt(5.0f), -1.0f / std::sqrt(5.0f), 0.0f }));
	SWIM_CHECK_THROWS(server.Call("camera.orbit", Json::Parse(R"({"camera":"other","radius":2})")), std::exception);

	// Follow: a world-axes offset, the position lagging by the spring's steady 2v/y.
	args = Json::Parse(R"({"camera":"f","offset":[0,0,3],"followRotation":false,"positionHalfLife":0.2,"rotationHalfLife":0,"time":0})");
	args["node"] = mover;
	server.Call("camera.follow", args);
	cutTo("f");
	player.Seek(3.0);
	const Vec3 seeked = player.GetView().Camera.Position;
	const float lag = 2.0f / (2.0f * 0.693147f / 0.2f);
	SWIM_CHECK(Near(seeked, { 3.0f - lag, 0.0f, 3.0f }, 0.01f));

	// The same picture whether seeked or played to.
	player.Seek(2.0);
	player.Play();

	for (int i = 0; i < 60; ++i)
	{
		player.Update(1.0 / 60.0);
	}

	SWIM_CHECK_NEAR(player.GetTime(), 3.0, 1e-6);
	SWIM_CHECK(Near(player.GetView().Camera.Position, seeked, 1.0e-3f));
	player.Pause();

	// Spline: through the positions at their times, easing between keys.
	server.Call("camera.spline",
		Json::Parse(
			R"({"camera":"s","keys":[{"t":0,"position":[0,2,5]},{"t":2,"position":[4,2,5],"ease":"linear"},{"t":4,"position":[8,3,5]}]})"));
	cutTo("s");
	player.Seek(2.0);
	SWIM_CHECK(Near(player.GetView().Camera.Position, { 4.0f, 2.0f, 5.0f }, 0.02f));
	player.Seek(4.0);
	SWIM_CHECK(Near(player.GetView().Camera.Position, { 8.0f, 3.0f, 5.0f }, 0.02f));
	SWIM_CHECK(player.GetProject().Paths.contains("s.spline"));

	// Damping and the orbit round-trip through the project file.
	server.Call("camera.damping", Json::Parse(R"({"camera":"o","positionHalfLife":0.5,"rotationHalfLife":0.3})"));
	const ReplayProject copy = ReplayProject::FromJson(Json::Parse(player.GetProject().ToJson().Dump()));
	const CameraRig& orbit = copy.Cameras.at("o");
	SWIM_CHECK(orbit.IsOrbit() && orbit.OrbitNode == 10 && orbit.OrbitSpeed.Keys.size() == 1);
	SWIM_CHECK(orbit.PositionHalfLife == 0.5f && orbit.RotationHalfLife == 0.3f);
	SWIM_CHECK(copy.ToJson() == player.GetProject().ToJson());

	// Damped orbit: finite, behind the undamped circle, and undo removes the damping.
	cutTo("o");
	player.Seek(2.0);
	pose = player.GetView().Camera;
	SWIM_CHECK(std::isfinite(pose.Position[0]) && !Near(pose.Position, { 2.0f, 1.0f, -2.0f }, 0.05f));
	server.Call("undo");
	cutTo("o"); // Undo also put back the cut list from before the damping.
	player.Seek(2.0);
	SWIM_CHECK(Near(player.GetView().Camera.Position, { 2.0f, 1.0f, -2.0f }));
}

SWIM_TEST("Replay.Camera", "SwayIsDeterministicAndExactlyOffAtZero")
{
	TempFile dir("swim-replay-sway");
	std::filesystem::create_directories(dir.Path);
	RecordMover(dir.Path / "mover.swrp", 4.0, 1.0f);
	ReplayPlayer player;
	SWIM_REQUIRE(player.Open(dir.Path / "mover.swrp"));
	Swim::Tooling::ToolServer server;
	RegisterReplayTools(server, player, {});
	Json args = Json::Parse(R"({"camera":"f","offset":[0,1,3],"positionHalfLife":0.2,"rotationHalfLife":0.1,"time":0})");
	args["node"] = FormatNodeId(10);
	server.Call("camera.follow", args);
	player.GetProject().Cuts = { { 0.0, "f" } };
	const std::vector<double> times{ 0.5, 1.25, 2.0, 2.6, 3.3 };
	const auto poses = [&](const std::vector<double>& at)
	{
		std::vector<CameraPose> out;

		for (const double t : at)
		{
			player.Seek(t);
			out.push_back(player.GetView().Camera);
		}

		return out;
	};
	const auto same = [](const CameraPose& a, const CameraPose& b)
	{
		return a.Position == b.Position && a.Rotation == b.Rotation && a.Fov == b.Fov;
	};
	const std::vector<CameraPose> plain = poses(times);

	// Zero amplitude (tracks present) is an exact no-op: bit-identical poses.
	server.Call("camera.sway", Json::Parse(R"({"camera":"f","rotation":[0,0,0],"position":0,"react":0,"frequency":0.7})"));
	SWIM_CHECK(player.GetProject().Cameras.at("f").HasSway());
	const std::vector<CameraPose> zero = poses(times);
	bool exact = true;

	for (std::size_t i = 0; i < times.size(); ++i)
	{
		exact = exact && same(zero[i], plain[i]);
	}

	SWIM_CHECK(exact);

	// With sway: the pose moves, but within the amplitude, and every frame is the same
	// however it is reached (seeks in any order, or playing).
	server.Call("camera.sway", Json::Parse(R"({"camera":"f","rotation":[2,3,1],"position":0.05,"react":1,"seed":9})"));
	const std::vector<CameraPose> swayed = poses(times);
	bool moved = false;
	bool bounded = true;

	for (std::size_t i = 0; i < times.size(); ++i)
	{
		moved = moved || !same(swayed[i], plain[i]);
		bounded = bounded && Swim::Animation::Length(Swim::Animation::Sub(swayed[i].Position, plain[i].Position)) <= 0.11f;
		bounded = bounded && std::abs(Swim::Animation::Dot(swayed[i].Rotation, plain[i].Rotation)) > std::cos(6.0f * 3.14159265f / 360.0f);
	}

	SWIM_CHECK(moved && bounded);
	std::vector<double> reversed(times.rbegin(), times.rend());
	const std::vector<CameraPose> back = poses(reversed);
	bool deterministic = true;

	for (std::size_t i = 0; i < times.size(); ++i)
	{
		deterministic = deterministic && same(back[times.size() - 1 - i], swayed[i]);
	}

	SWIM_CHECK(deterministic);
	player.Seek(2.0 - 1.0 / 60.0 * 36.0);
	player.Play();

	for (int i = 0; i < 36; ++i)
	{
		player.Update(1.0 / 60.0);
	}

	player.Pause();
	SWIM_CHECK_NEAR(player.GetTime(), 2.0, 1e-6);
	SWIM_CHECK(Near(player.GetView().Camera.Position, swayed[2].Position, 1.0e-3f));

	// A different seed gives different sway; the settings round-trip through the project.
	const ReplayProject copy = ReplayProject::FromJson(Json::Parse(player.GetProject().ToJson().Dump()));
	const CameraRig& rig = copy.Cameras.at("f");
	SWIM_CHECK(rig.SwaySeed == 9u && rig.SwayRotation.Keys.size() == 1 && rig.SwayFrequency.Keys.size() == 1);
	SWIM_CHECK(copy.ToJson() == player.GetProject().ToJson());
	server.Call("camera.sway", Json::Parse(R"({"camera":"f","seed":10})"));
	player.Seek(times[1]);
	SWIM_CHECK(!same(player.GetView().Camera, swayed[1]));
	SWIM_CHECK_THROWS(server.Call("camera.sway", Json::Parse(R"({"camera":"f","rotation":[90,0,0]})")), std::exception);

	// clear removes it again: back to the plain poses.
	server.Call("camera.sway", Json::Parse(R"({"camera":"f","clear":true})"));
	SWIM_CHECK(!player.GetProject().Cameras.at("f").HasSway());
	const std::vector<CameraPose> cleared = poses(times);
	SWIM_CHECK(same(cleared[3], plain[3]));
}

SWIM_TEST("Replay.Sequence", "GradeTracksPresetsAndLut")
{
	TempFile dir("swim-replay-grade");
	std::filesystem::create_directories(dir.Path);
	ReplayPlayer main;
	SequencePlayer sequence;
	Swim::Tooling::ToolServer server;
	ReplayToolsDesc desc;
	desc.Root = dir.Path;
	desc.Sequence = &sequence;
	RegisterReplayTools(server, main, desc);

	// No grade keys: neutral at every time (the renderer then skips the grade).
	SWIM_CHECK(sequence.GetSequence().Effects.Evaluate(3.0).Grade.IsNeutral());

	// Keys blend with their eases; a preset keys every grade channel so looks blend.
	server.Call("grade.keyframe", Json::Parse(R"({"time":0,"saturation":1,"ease":"linear"})"));
	server.Call("grade.keyframe", Json::Parse(R"({"time":2,"saturation":0.5,"lift":[0.1,0,0]})"));
	GradeState g = sequence.GetSequence().Effects.Evaluate(1.0).Grade;
	SWIM_CHECK_NEAR(g.Saturation, 0.75f, 1e-5f);
	SWIM_CHECK(!g.IsNeutral());
	server.Call("grade.preset", Json::Parse(R"({"preset":"noir","time":4,"amount":0.5})"));
	g = sequence.GetSequence().Effects.Evaluate(5.0).Grade;
	SWIM_CHECK_NEAR(g.Saturation, 0.5f, 1e-5f);
	SWIM_CHECK_NEAR(g.Contrast, 1.175f, 1e-5f);
	SWIM_CHECK(g.Lift == Vec3{});
	SWIM_CHECK(sequence.GetSequence().Effects.Evaluate(5.0).Grade.GrainSeed == 120u);
	SWIM_CHECK_THROWS(server.Call("grade.keyframe", Json::Parse(R"({"time":1})")), std::exception);

	// The LUT must exist; it saves with the sequence.
	SWIM_CHECK_THROWS(server.Call("grade.load_lut", Json::Parse(R"({"path":"missing.cube"})")), std::exception);
	{
		std::ofstream cube(dir.Path / "look.cube");
		cube << "LUT_3D_SIZE 2\n0 0 0\n1 0 0\n0 1 0\n1 1 0\n0 0 1\n1 0 1\n0 1 1\n1 1 1\n";
	}

	server.Call("grade.load_lut", Json::Parse(R"({"path":"look.cube","blend":0.6,"time":0})"));
	const ReplaySequence copy = ReplaySequence::FromJson(Json::Parse(sequence.GetSequence().ToJson().Dump()));
	SWIM_CHECK(copy.Lut == "look.cube");
	SWIM_CHECK(copy.Effects.Evaluate(5.0) == sequence.GetSequence().Effects.Evaluate(5.0));
	SWIM_CHECK_NEAR(copy.Effects.Evaluate(5.0).Grade.LutBlend, 0.6f, 1e-6f);

	// Clearing the grade channels leaves it neutral again; undo brings them back.
	SWIM_CHECK(server.Call("grade.clear")["removed"].AsInt() > 0);
	SWIM_CHECK(sequence.GetSequence().Effects.Evaluate(5.0).Grade.IsNeutral());
	server.Call("sequence.undo");
	SWIM_CHECK(!sequence.GetSequence().Effects.Evaluate(5.0).Grade.IsNeutral());
}

SWIM_TEST("Replay.Fx", "ScheduleAndSeekAreDeterministic")
{
	TempFile dir("swim-replay-fx");
	std::filesystem::create_directories(dir.Path);
	ReplayPlayer main;
	SequencePlayer sequence;
	Swim::Tooling::ToolServer server;
	ReplayToolsDesc desc;
	desc.Root = dir.Path;
	desc.Sequence = &sequence;
	RegisterReplayTools(server, main, desc);

	// A preset is one undo step of several effects; ids are unique.
	const Json ids = server.Call("fx.preset", Json::Parse(R"({"preset":"kill","time":1,"screen":[0.3,0.4]})"))["ids"];
	SWIM_CHECK(ids.GetArray().size() == 3);
	server.Call("fx.spawn", Json::Parse(R"({"kind":"shockwave","time":2,"world":[1,2,3],"clock":"edit","radius":0.5})"));
	server.Call("fx.spawn", Json::Parse(R"({"kind":"sparks","time":0.5,"count":30,"seed":7})"));
	SWIM_CHECK(sequence.GetSequence().Fx.size() == 5);
	SWIM_CHECK_THROWS(server.Call("fx.spawn", Json::Parse(R"({"kind":"glitter"})")), std::exception);
	SWIM_CHECK_THROWS(server.Call("fx.preset", Json::Parse(R"({"preset":"kill","world":[1,2]})")), std::exception);
	SWIM_CHECK(sequence.GetSequence().Fx.size() == 5);

	// The hit punches the field of view at once and everything is gone after its duration.
	const FxState hit = sequence.SampleFx(1.0);
	SWIM_CHECK(hit.FovDelta < -5.0f && hit.Flash > 0.5f && hit.Chromatic > 0.0f);
	const FxState after = sequence.SampleFx(1.05);
	SWIM_CHECK(after.Shockwaves.size() == 1 && after.Sparks.size() == 2);
	SWIM_CHECK(sequence.SampleFx(1.05).ShakeRotation != Vec3{});
	SWIM_CHECK(!sequence.SampleFx(3.5).Active());
	SWIM_CHECK(!sequence.SampleFx(0.25).Active());
	const FxState wave = sequence.SampleFx(2.25);
	SWIM_REQUIRE(wave.Shockwaves.size() == 1);
	SWIM_CHECK(wave.Shockwaves[0].World.has_value() && wave.Shockwaves[0].Radius > 0.0f && wave.Shockwaves[0].Radius < 0.5f);

	// Every frame is the same however it is reached: forward, backward or scattered.
	std::vector<FxState> forward;

	for (int i = 0; i <= 120; ++i)
	{
		forward.push_back(sequence.SampleFx(i / 40.0));
	}

	bool same = true;

	for (int i = 120; i >= 0; --i)
	{
		same = same && sequence.SampleFx(i / 40.0) == forward[static_cast<std::size_t>(i)];
	}

	for (int k = 0; k <= 120; ++k)
	{
		const int i = (k * 37) % 121;
		same = same && sequence.SampleFx(i / 40.0) == forward[static_cast<std::size_t>(i)];
	}

	SWIM_CHECK(same);
	const ReplaySequence copy = ReplaySequence::FromJson(Json::Parse(sequence.GetSequence().ToJson().Dump()));
	SWIM_CHECK(copy.Fx == sequence.GetSequence().Fx);
	SWIM_CHECK(EvaluateFx(copy.Fx, 1.3) == sequence.SampleFx(1.3));

	// Remove and undo, one step each.
	SWIM_CHECK(server.Call("fx.list", Json::Parse(R"({"from":0.9,"to":1.1})"))["fx"].GetArray().size() == 3);
	server.Call("fx.remove", Json::Parse(R"({"from":0.9,"to":1.1})"));
	SWIM_CHECK(sequence.GetSequence().Fx.size() == 2);
	server.Call("sequence.undo");
	SWIM_CHECK(sequence.GetSequence().Fx.size() == 5);
	server.Call("sequence.undo");
	server.Call("sequence.undo");
	server.Call("sequence.undo");
	SWIM_CHECK(sequence.GetSequence().Fx.empty());
	SWIM_CHECK(!sequence.SampleFx(1.0).Active());
	SWIM_CHECK(server.Call("fx.sample", Json::Parse(R"({"time":1})"))["active"].AsBool() == false);
}

SWIM_TEST("Replay.Fx", "SceneClockFollowsTheTimeRemap")
{
	// Half speed: 8 timeline seconds play 4 recording seconds.
	ReplayProject project;
	project.TimeRemap = { { 0.0, 0.0 }, { 8.0, 4.0 } };
	FxEvent scene = FxDefaults(FxKind::Impact);
	scene.Time = 1.0;
	scene.Duration = 1.0;
	FxEvent edit = scene;
	edit.Clock = FxClock::Edit;
	const FxSceneAge age = [&](double spawn, double now)
	{
		return std::optional<double>(SceneAge(project, 0.0, 0.0, spawn, now));
	};

	// 1.5 s after the spawn the edit-clock effect is over, the scene-clock one is half way.
	SWIM_CHECK(!EvaluateFx({ edit }, 2.5, age).Active());
	const FxState slowed = EvaluateFx({ scene }, 2.5, age);
	SWIM_CHECK(slowed.Active());
	const FxState halfWay = EvaluateFx({ edit }, 1.75, age);
	SWIM_CHECK_NEAR(slowed.FovDelta, halfWay.FovDelta, 1e-5f);
	SWIM_CHECK_NEAR(slowed.Flash, halfWay.Flash, 1e-6f);
	SWIM_CHECK(Near(slowed.ShakeRotation, halfWay.ShakeRotation, 1e-5f));
	SWIM_CHECK(!EvaluateFx({ scene }, 3.01, age).Active());

	// Through a sequence: the item's own project remap drives scene-clock effects.
	TempFile dir("swim-replay-fx-remap");
	std::filesystem::create_directories(dir.Path);
	RecordMover(dir.Path / "one.swrp", 4.0, 1.0f);
	SequencePlayer sequence;
	sequence.SetRoot(dir.Path);
	sequence.GetSequence().Items.push_back({ "one", "one.swrp" });
	sequence.Changed();
	SWIM_REQUIRE(sequence.GetPlayer(0));
	sequence.GetPlayer(0)->GetProject().TimeRemap = project.TimeRemap;
	sequence.Invalidate();
	sequence.GetSequence().Fx = { scene, edit };
	sequence.GetSequence().Fx[1].Id = 1;
	const FxState both = sequence.SampleFx(1.75);
	const FxState onlyScene = sequence.SampleFx(2.5);
	SWIM_CHECK(both.FovDelta != 0.0f);
	SWIM_CHECK_NEAR(onlyScene.FovDelta, halfWay.FovDelta, 1e-5f);
	sequence.Seek(2.5);
	SWIM_CHECK(sequence.GetView().Fx == onlyScene);
}

SWIM_TEST("Replay.Music", "BakedTimeScaleIsExactForStepAndLinearKeys")
{
	ReplayProject project;
	project.TimeScale.Set(0.0, 0.5f, Ease::Step);
	project.TimeScale.Set(2.0, 2.0f, Ease::Linear);
	project.TimeScale.Set(3.0, 1.0f, Ease::Linear);
	project.BakeTimeScale(10.0);
	SWIM_CHECK_NEAR(project.ToRecordingTime(2.0), 1.0, 1e-9);
	SWIM_CHECK_NEAR(project.ToRecordingTime(3.0), 2.5, 1e-9);
	SWIM_CHECK_NEAR(project.ToRecordingTime(4.0), 3.5, 1e-9);
}

SWIM_TEST("Replay.Music", "AnchoredKeysLandOnTheirBeatsAndRhythmSnapFindsTheGrid")
{
	ReplayProject project;
	NodeEdit& node = project.EditNode(7);
	node.Position.Set(4.0, Vec3{ 0.0f, 0.0f, 0.0f });
	node.Position.Set(4.5, Vec3{ 1.0f, 0.0f, 0.0f });
	node.Position.Set(9.0, Vec3{ 2.0f, 0.0f, 0.0f });
	SWIM_REQUIRE(SetKeyAnchor(project, "node:7/position", 4.0, 3.0));
	SWIM_REQUIRE(SetKeyAnchor(project, "node:7/position", 4.52, 5.0));
	SWIM_CHECK(!SetKeyAnchor(project, "node:7/scale", 4.0, 3.0));
	SWIM_CHECK(CollectKeyAnchors(project).size() == 2);
	const Track<Vec3> copy = Vec3TrackFromJson(ToJson(node.Position));
	SWIM_CHECK(copy.Keys[0].Anchor == 3.0 && copy.Keys[1].Anchor == 5.0 && !copy.Keys[2].Anchor);

	AnchorRetimeDesc d;
	d.From = 2.0;
	d.To = 6.0;
	const AnchorRetimeResult result = RetimeToAnchors(project, d, 20.0);
	SWIM_CHECK(result.Anchored == 2 && result.Sync.Dropped == 0);
	SWIM_CHECK(node.Position.Keys[0].Time == 3.0 && node.Position.Keys[1].Time == 5.0);
	SWIM_CHECK_NEAR(node.Position.Keys[2].Time, 9.0, 1e-9); // Outside the range.
	SWIM_CHECK_NEAR(project.ToRecordingTime(3.0), 4.0, 1e-6);
	SWIM_CHECK_NEAR(project.ToRecordingTime(5.0), 4.5, 1e-6);

	EditProject edit;
	EditSequence sequence;
	sequence.Grid.Bpm = 120.0; // Beats every 0.5 s, bars every 2 s.
	sequence.Markers.push_back({ "drop", 7.3, "section", "" });
	SWIM_CHECK(SnapToRhythm(edit, sequence, 1.2, RhythmSnap::Beat) == 1.0);
	SWIM_CHECK(SnapToRhythm(edit, sequence, 1.2, RhythmSnap::Bar) == 2.0);
	SWIM_CHECK(SnapToRhythm(edit, sequence, 6.0, RhythmSnap::Section) == 7.3);
	SWIM_CHECK(!SnapToRhythm(edit, sequence, 6.0, RhythmSnap::Section, 0.5));
}

SWIM_TEST("Replay.Music", "RegionSyncLandsEventsOnBeats")
{
	for (const bool smooth : { true, false })
	{
		ReplayProject project;
		project.AddMarker(4.0, "hit", "user");
		project.AddMarker(4.5, "hit2", "user");
		project.AddMarker(9.0, "later", "user");
		RegionSyncDesc d;
		d.From = 2.0;
		d.To = 6.0;
		d.Pairs = { { 3.0, 4.0 }, { 5.0, 4.5 } };
		d.Smooth = smooth;
		d.RetimeMarkerKind = "user";
		const RegionSyncResult result = SyncRegion(project, d, 20.0);
		SWIM_CHECK(result.Anchors.size() == 4 && result.Dropped == 0);
		SWIM_CHECK(result.MaxError < 1e-6);
		SWIM_CHECK_NEAR(project.ToRecordingTime(1.0), 1.0, 1e-6); // Before the region nothing moves.
		SWIM_CHECK_NEAR(project.ToRecordingTime(2.0), 2.0, 1e-4); // A 10 us ramp into the region's first speed.
		SWIM_CHECK_NEAR(project.ToRecordingTime(3.0), 4.0, 1e-6);
		SWIM_CHECK_NEAR(project.ToRecordingTime(5.0), 4.5, 1e-6);
		SWIM_CHECK_NEAR(project.ToRecordingTime(6.0), 6.0, 1e-6);
		SWIM_CHECK_NEAR(project.Markers[0].Time, 3.0, 1e-4); // The event markers moved onto their beats.
		SWIM_CHECK_NEAR(project.Markers[1].Time, 5.0, 1e-4);
		SWIM_CHECK_NEAR(project.Markers[2].Time, 9.0, 1e-9); // Outside the content.

		for (double t = 2.0; t <= 6.0; t += 0.01)
		{
			SWIM_CHECK(*project.TimeScale.Evaluate(t) >= d.MinScale - 1e-4f);
		}

		SWIM_CHECK_NEAR(*project.TimeScale.Evaluate(7.0), 1.0f, 1e-6f); // The old speed resumes.
	}

	// Auto-matching onto the nearest beats, with an existing slow-motion track.
	ReplayProject project;
	project.TimeScale.Set(0.0, 0.5f, Ease::Linear);
	project.BakeTimeScale(20.0);
	RegionSyncDesc d;
	d.From = 2.0;
	d.To = 6.0;
	d.ContentTo = 8.0;
	for (double b = 2.0; b <= 6.0; b += 0.5)
	{
		d.Beats.push_back(b);
	}
	d.Events = { 4.1, 6.9 }; // Recording 2.05 and 3.45 of the content 1..4.
	const RegionSyncResult result = SyncRegion(project, d, 20.0);
	SWIM_CHECK(result.Anchors.size() == 4);
	SWIM_CHECK_NEAR(result.Anchors[1].first, 3.5, 1e-9);
	SWIM_CHECK_NEAR(result.Anchors[2].first, 5.5, 1e-9);
	SWIM_CHECK(result.MaxError < 1e-6);
	SWIM_CHECK_NEAR(project.ToRecordingTime(2.0), 1.0, 1e-6);
	SWIM_CHECK_NEAR(project.ToRecordingTime(3.5), 2.05, 1e-6);
	SWIM_CHECK_NEAR(project.ToRecordingTime(6.0), 4.0, 1e-6);

	// Regions that cannot fit are refused.
	ReplayProject strict;
	RegionSyncDesc tooFast;
	tooFast.From = 0.0;
	tooFast.To = 1.0;
	tooFast.ContentTo = 50.0;
	SWIM_CHECK_THROWS(SyncRegion(strict, tooFast, 100.0), std::invalid_argument);
	tooFast.To = tooFast.From;
	SWIM_CHECK_THROWS(SyncRegion(strict, tooFast, 100.0), std::invalid_argument);
}

SWIM_TEST("Replay.Music", "TimeScaleSuggestionsFollowTheMusic")
{
	OnsetAnalysis onsets;
	onsets.FrameRate = 10.0;
	onsets.Duration = 20.0;
	onsets.Envelope.assign(200, 0.1f);

	for (std::size_t i = 100; i < 200; ++i)
	{
		onsets.Envelope[i] = 1.0f; // Loud second half.
	}

	onsets.Onsets = { 4.0, 11.5, 15.0 };
	onsets.Strength = { 0.2f, 1.0f, 0.3f };
	TimeScaleSuggestDesc d;
	d.From = 0.0;
	d.To = 20.0;
	d.Onsets = &onsets;

	for (double b = 0.0; b <= 20.0; b += 0.5)
	{
		d.Beats.push_back(b);
	}

	d.Sections = { 10.0 };
	const auto calm = SuggestTimeScale(d);
	SWIM_REQUIRE(calm.size() > 4);
	float quiet = 0.0f;
	float loud = 0.0f;

	for (const auto& k : calm)
	{
		SWIM_CHECK(k.Data >= 0.6f - 1e-5f && k.Data <= 1.0f + 1e-5f && k.Time >= 0.0 && k.Time <= 20.0);
		(k.Time < 8.0 ? quiet : loud) = k.Data;
	}

	SWIM_CHECK(quiet < loud);

	d.Style = TimeScaleStyle::Punchy;
	const auto punchy = SuggestTimeScale(d);
	const auto at = [&](double t) -> const TrackKey<float>*
	{
		for (const auto& k : punchy)
		{
			if (std::abs(k.Time - t) < 1e-6)
			{
				return &k;
			}
		}

		return nullptr;
	};
	SWIM_REQUIRE(at(10.0) && at(11.5) == nullptr); // The section hit; the strong onset right after it is too close.
	SWIM_CHECK_NEAR(at(10.0)->Data, 0.3f, 1e-6f);
	SWIM_CHECK(at(10.5) && at(10.5)->Data > 1.0f);
	SWIM_CHECK(SuggestTimeScale({ 5.0, 5.0 }).empty());
}

SWIM_TEST("Replay.Sequence", "BackgroundOpenNeverStallsSeekOrUpdate")
{
	// A heavy recording: 400 moving nodes for 10 s, so opening and seeking an item costs real time.
	struct Crowd : IReplayCaptureSource
	{
		void Capture(ReplayCapture& capture) override
		{
			for (NodeId id = 1; id <= 400; ++id)
			{
				NodeState& node = capture.Node(id);
				node.Kind = capture.Name("mesh");
				node.Pose.Position = { static_cast<float>(capture.GetTime()) + static_cast<float>(id), 0.0f, 0.0f };
			}
		}
	};

	TempFile dir("swim-replay-sequence-background");
	std::filesystem::create_directories(dir.Path);
	{
		Crowd crowd;
		ReplayRecorder recorder;
		SWIM_REQUIRE(recorder.Start(dir.Path / "crowd.swrp", {}));
		recorder.AddSource(crowd);

		for (int frame = 0; frame <= 300; ++frame)
		{
			recorder.Capture(frame * (1.0 / 30.0));
		}

		SWIM_REQUIRE(recorder.Stop());
	}

	const auto fill = [&](SequencePlayer& player)
	{
		player.SetRoot(dir.Path);

		for (int i = 0; i < 20; ++i)
		{
			SequenceItem item;
			item.Recording = "crowd.swrp";
			item.In = 4.9 - 0.01 * i; // Far from a keyframe: each seek decodes many deltas.
			item.Out = item.In + 0.5;
			player.GetSequence().Items.push_back(item);
		}

		player.Changed();
	};

	using Clock = std::chrono::steady_clock;
	const auto ms = [](Clock::time_point since)
	{
		return std::chrono::duration<double, std::milli>(Clock::now() - since).count();
	};

	// Synchronous (the default): the first seek opens every item.
	SequencePlayer blocking;
	fill(blocking);
	auto start = Clock::now();
	blocking.Seek(7.25);
	const double blockingMs = ms(start);

	SequencePlayer sequence;
	sequence.SetBackgroundOpen(true);
	fill(sequence);
	start = Clock::now();
	sequence.Seek(7.25);
	double worst = ms(start);
	int updates = 0;

	while ((sequence.GetOpening() > 0 || !sequence.GetView().Primary) && updates < 2000)
	{
		start = Clock::now();
		sequence.Update(0.0);
		worst = std::max(worst, ms(start));
		++updates;

		if (sequence.GetOpening() > 0)
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
	}

	std::printf("[sequence] blocking seek %.1f ms, background worst call %.2f ms over %d updates\n", blockingMs, worst, updates);
	SWIM_CHECK(worst < 16.0);
	SWIM_REQUIRE(sequence.GetOpening() == 0);

	// Once open, the layout and the item shown match the synchronous player's.
	SWIM_REQUIRE(sequence.GetView().Primary != nullptr);
	SWIM_CHECK_EQUAL(sequence.GetView().PrimaryIndex, blocking.GetView().PrimaryIndex);
	SWIM_CHECK_NEAR(sequence.GetLength(), blocking.GetLength(), 1e-9);
	SWIM_CHECK_NEAR(sequence.GetView().Primary->GetTime(), blocking.GetView().Primary->GetTime(), 1e-9);
	SWIM_CHECK_NEAR(sequence.GetView().Primary->GetTime(), 4.9 - 0.01 * 14 + 0.25, 1e-6);

	// Editing the items while some still open never waits for them.
	SequencePlayer edited;
	edited.SetBackgroundOpen(true);
	fill(edited);
	edited.Seek(1.0);
	edited.GetSequence().Items.resize(3);
	start = Clock::now();
	edited.Changed();
	edited.Update(0.0);
	SWIM_CHECK(ms(start) < 16.0);
}

SWIM_TEST("Replay.Sequence", "ItemsShowOnlyFromTheirCutsWithPrerollAndTheLengthIsTheSumOfTheItems")
{
	TempFile dir("swim-replay-sequence-cut-timing");
	std::filesystem::create_directories(dir.Path);
	RecordMover(dir.Path / "mover.swrp", 6.0);

	for (const bool background : { false, true })
	{
		for (const bool crossfade : { false, true })
		{
			SequencePlayer sequence;
			sequence.SetRoot(dir.Path);
			sequence.SetBackgroundOpen(background);
			// 0..2, 2..4.5, 4.5..6 (a crossfade into the third overlaps by 0.5: 4..5.5).
			sequence.GetSequence().Items = { { "a", "mover.swrp", {}, 1.0, 3.0, {} }, { "b", "mover.swrp", {}, 0.5, 3.0, {} },
				{ "c", "mover.swrp", {}, 2.0, 3.5, {} } };

			if (crossfade)
			{
				sequence.GetSequence().Items[2].Enter = { TransitionKind::Crossfade, 0.5 };
			}

			sequence.Changed();
			int prerolls = 0;
			sequence.SetPreroll(1.0,
				[&](ReplayPlayer& next, const SequenceItem&)
				{
					++prerolls;
					(void)next.Peek(next.GetTime() + 1.0); // Warming ahead.
				});

			for (int i = 0; i < 4000 && (i < 2 || sequence.GetOpening() > 0); ++i)
			{
				sequence.Update(0.0); // The layout asks for every item.
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}

			const double cut3 = crossfade ? 4.0 : 4.5;
			const double length = crossfade ? 5.5 : 6.0;
			SWIM_CHECK_NEAR(sequence.GetLength(), length, 1e-9);
			const double starts[] = { 0.0, 2.0, cut3 };
			const double ins[] = { 1.0, 0.5, 2.0 };

			// Playing through: the primary is the item under the playhead at its own time; the next
			// item never shows before its cut; the playhead reaches the end.
			sequence.Seek(0.0);
			sequence.Play();
			int wrong = 0;
			double last = 0.0;

			for (int frame = 0; frame < 1000 && sequence.IsPlaying(); ++frame)
			{
				const SequenceView& v = sequence.Update(1.0 / 60.0);
				const double t = v.Time;
				last = t;
				const int item = t < 2.0 ? 0 : (t < (crossfade ? 4.5 : 4.5) ? 1 : 2);
				const bool fading = crossfade && t >= 4.0 && t < 4.5;

				for (const int shown : { v.PrimaryIndex, v.SecondaryIndex })
				{
					if (shown >= 0 && t < starts[shown] - 1e-6)
					{
						++wrong; // Early.
					}
				}

				if (fading)
				{
					SWIM_CHECK(v.PrimaryIndex == 1 && v.SecondaryIndex == 2);
					continue;
				}

				const int expect = crossfade && t >= 4.5 ? 2 : item;

				if (v.PrimaryIndex != expect || !v.Primary || std::abs(v.Primary->GetTime() - (ins[expect] + t - starts[expect])) > 1e-6)
				{
					++wrong;
				}
			}

			SWIM_CHECK_EQUAL(wrong, 0);
			SWIM_CHECK_NEAR(last, length, 1e-9);
			SWIM_CHECK(prerolls >= 2);

			// Either side of each cut by seeking.
			for (const double cut : { 2.0, cut3 })
			{
				const int after = cut == 2.0 ? 1 : 2;
				sequence.Seek(cut - 0.01);
				SWIM_CHECK(sequence.GetView().PrimaryIndex == after - 1 && sequence.GetView().SecondaryIndex != after);
				sequence.Seek(cut + 0.01);
				SWIM_CHECK(sequence.GetView().PrimaryIndex == after || sequence.GetView().SecondaryIndex == after);
			}
		}
	}
}

SWIM_TEST("Replay.Sequence", "ItemSpeedAndLengthPlaceEveryItemWhereTheHostsTimelineSays")
{
	TempFile dir("swim-replay-sequence-speed-length");
	std::filesystem::create_directories(dir.Path);
	RecordMover(dir.Path / "mover.swrp", 6.0);

	// Slowed, frozen, reversed, held past its Out, and held past the recording's end.
	const auto items = [](SequencePlayer& sequence)
	{
		auto& list = sequence.GetSequence().Items;
		list = { { "slow", "mover.swrp", {}, 0.0, 2.0, {} }, { "freeze", "mover.swrp", {}, 1.0, 1.001, {} },
			{ "reverse", "mover.swrp", {}, 1.0, 3.0, {} }, { "hold", "mover.swrp", {}, 4.0, 5.0, {} }, { "past", "mover.swrp", {}, 5.0, 7.0, {} } };
		list[0].Speed = 0.8; // 2.5 s.
		list[1].Speed = 0.0;
		list[1].Length = 1.0;
		list[2].Speed = -1.0; // 3 down to 1 over 2 s.
		list[3].Length = 3.0; // 1 s of motion, then its last frame.
		list[4].Length = 2.0; // The recording ends at 6: held for the last second.
		sequence.Changed();
	};
	const double starts[] = { 0.0, 2.5, 3.5, 5.5, 8.5 };
	const auto expected = [&](double t, int& item)
	{
		item = 4;

		while (item > 0 && t < starts[item] - 1e-9)
		{
			--item;
		}

		const double local = t - starts[item];

		switch (item)
		{
		case 0:
			return 0.8 * local;
		case 1:
			return 1.0;
		case 2:
			return 3.0 - local;
		case 3:
			return std::min(4.0 + local, 5.0);
		default:
			return std::min(5.0 + local, 6.0);
		}
	};

	for (const bool background : { false, true })
	{
		SequencePlayer sequence;
		sequence.SetRoot(dir.Path);
		sequence.SetBackgroundOpen(background);
		items(sequence);
		int prerolls = 0;
		sequence.SetPreroll(1.0,
			[&](ReplayPlayer& next, const SequenceItem&)
			{
				++prerolls;
				(void)next.Peek(next.GetTime() + 1.0);
			});

		// Set lengths lay out the same before and after the recordings open.
		SWIM_CHECK_NEAR(sequence.GetLength(), 10.5, 1e-9);

		for (int i = 0; i < 4000 && (i < 2 || sequence.GetOpening() > 0); ++i)
		{
			sequence.Update(0.0);
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}

		SWIM_CHECK_NEAR(sequence.GetLength(), 10.5, 1e-9);
		const auto& spans = sequence.GetSpans();
		SWIM_REQUIRE(spans.size() == 5);

		for (std::size_t i = 0; i < 5; ++i)
		{
			SWIM_CHECK_NEAR(spans[i].Start, starts[i], 1e-9);
		}

		sequence.Seek(0.0);
		sequence.Play();
		int wrong = 0;
		double last = 0.0;

		for (int frame = 0; frame < 2000 && sequence.IsPlaying(); ++frame)
		{
			const SequenceView& v = sequence.Update(1.0 / 60.0);
			last = v.Time;
			int item = 0;
			const double want = expected(v.Time, item);
			const bool onCut = std::any_of(std::begin(starts), std::end(starts),
				[&](double s)
				{
					return s > 0.0 && std::abs(v.Time - s) < 1e-6;
				});

			if (!onCut && (v.PrimaryIndex != item || !v.Primary || std::abs(v.Primary->GetTime() - want) > 1e-6))
			{
				++wrong;
			}
		}

		SWIM_CHECK_EQUAL(wrong, 0);
		SWIM_CHECK_NEAR(last, 10.5, 1e-9);
		SWIM_CHECK(prerolls >= 4);

		// Either side of each cut.
		for (std::size_t k = 1; k < 5; ++k)
		{
			sequence.Seek(starts[k] - 0.01);
			SWIM_CHECK(sequence.GetView().PrimaryIndex == static_cast<int>(k) - 1);
			sequence.Seek(starts[k] + 0.01);
			SWIM_CHECK(sequence.GetView().PrimaryIndex == static_cast<int>(k));
		}
	}

	// Saved only when not the defaults, and read back.
	SequencePlayer sequence;
	items(sequence);
	const Json json = sequence.GetSequence().ToJson();
	SWIM_CHECK(!json["items"][std::size_t{ 3 }].Contains("speed") && json["items"][std::size_t{ 3 }]["length"].AsNumber() == 3.0);
	SWIM_CHECK(json["items"][std::size_t{ 2 }]["speed"].AsNumber() == -1.0 && !json["items"][std::size_t{ 2 }].Contains("length"));
	const ReplaySequence back = ReplaySequence::FromJson(json);
	SWIM_REQUIRE(back.Items.size() == 5);
	SWIM_CHECK(back.Items[0].Speed == 0.8 && back.Items[0].Length < 0.0 && back.Items[1].Speed == 0.0 && back.Items[1].Length == 1.0);
}

SWIM_TEST("Replay.Sequence", "BackgroundOpenStartsAheadSoTheNextItemIsReadyWhenPreloadComes")
{
	TempFile dir("swim-replay-sequence-open-ahead");
	std::filesystem::create_directories(dir.Path);
	RecordMover(dir.Path / "mover.swrp", 6.0);

	SequencePlayer sequence;
	sequence.SetRoot(dir.Path);
	sequence.SetBackgroundOpen(true);
	sequence.GetSequence().Items = { { "a", "mover.swrp", {}, 0.0, 5.0, {} }, { "b", "mover.swrp", {}, 1.0, 6.0, {} } };
	sequence.Changed();
	int prerolls = 0;
	sequence.SetPreroll(2.0, [&](ReplayPlayer&, const SequenceItem&) { ++prerolls; });

	// At 0 the second item's cut (5 s) is within OpenAheadSeconds: it opens now, in the background.
	sequence.Seek(0.0);

	for (int i = 0; i < 2000 && (sequence.GetOpening() > 0 || !sequence.GetView().Primary); ++i)
	{
		sequence.Update(0.0);
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}

	SWIM_REQUIRE(sequence.GetOpening() == 0);
	SWIM_CHECK(sequence.GetView().Next == nullptr); // Not within PreloadSeconds yet.
	SWIM_CHECK_EQUAL(prerolls, 0);

	// Within PreloadSeconds: already open, so it is positioned and pre-rolled on the first update.
	sequence.Seek(3.5);
	const SequenceView& view = sequence.Update(0.0);
	SWIM_REQUIRE(view.Next != nullptr);
	SWIM_CHECK_EQUAL(view.NextIndex, 1);
	SWIM_CHECK_NEAR(view.Next->GetTime(), 1.0, 1e-6);
	SWIM_CHECK_EQUAL(prerolls, 1);
}
