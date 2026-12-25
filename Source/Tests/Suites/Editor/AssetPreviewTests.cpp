#include "Tests/Framework/Test.h"

#include "Editor/Core/AssetPreview.h"

#include <chrono>
#include <cmath>
#include <fstream>

using namespace SwimEditor;

namespace
{

	struct AssetsFolder
	{
		AssetsFolder()
		{
			Path = std::filesystem::temp_directory_path() / ("SwimPreview" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
			std::filesystem::create_directories(Path);
		}

		~AssetsFolder()
		{
			std::error_code ignored;
			std::filesystem::remove_all(Path, ignored);
		}

		void Write(const std::string& name, const std::string& text) const
		{
			std::ofstream(Path / name, std::ios::binary) << text;
		}

		std::filesystem::path Path;
	};

	// Where a point is in the picture, -1..1 each way, and its depth.
	glm::vec3 Project(const PreviewCamera& camera, const glm::vec3& point)
	{
		const auto times = [](const std::array<float, 16>& m, const glm::vec4& v)
		{
			glm::vec4 r;

			for (int row = 0; row < 4; ++row)
			{
				r[row] = m[row * 4] * v.x + m[row * 4 + 1] * v.y + m[row * 4 + 2] * v.z + m[row * 4 + 3] * v.w;
			}

			return r;
		};
		const glm::vec4 clip = times(camera.Projection, times(camera.View, glm::vec4(point, 1.0f)));
		return glm::vec3(clip) / clip.w;
	}

} // namespace

SWIM_TEST("Editor", "PreviewStampFollowsWhatAnAssetIsMadeOf")
{
	const AssetsFolder folder;
	folder.Write("a.png", "one");
	folder.Write("a.swimmat", R"({ "BaseColorTexture": { "Asset": "a.png" } })");
	folder.Write("a.gltf", R"({ "materials": [ { "name": "a.swimmat" } ] })");
	folder.Write("b.swimmat", R"({ "BaseColorTexture": { "Asset": "" } })");
	const auto material = GetPreviewStamp(folder.Path, "a.swimmat");
	const auto model = GetPreviewStamp(folder.Path, "a.gltf");
	const auto other = GetPreviewStamp(folder.Path, "b.swimmat");
	SWIM_CHECK(material != 0 && model != 0 && other != 0 && material != other);
	SWIM_CHECK_EQUAL(GetPreviewStamp(folder.Path, "a.gltf"), model);

	// The picture alone: what uses it, over any number of steps, looks different too.
	folder.Write("a.png", "three");
	SWIM_CHECK(GetPreviewStamp(folder.Path, "a.swimmat") != material);
	SWIM_CHECK(GetPreviewStamp(folder.Path, "a.gltf") != model);
	SWIM_CHECK_EQUAL(GetPreviewStamp(folder.Path, "b.swimmat"), other);
	SWIM_CHECK_EQUAL(GetPreviewStamp(folder.Path, "missing.png"), std::uint64_t{ 0 });
}

SWIM_TEST("Editor", "SoundPeaksKeepTheLoudestSample")
{
	std::vector<float> samples(10000);
	samples[1234] = 0.9f;
	samples[8000] = -0.7f;
	const auto peaks = MakePeaks(samples, 100);
	SWIM_REQUIRE(peaks.size() == 100);
	SWIM_CHECK_EQUAL(peaks[12].Max, 0.9f);
	SWIM_CHECK_EQUAL(peaks[80].Min, -0.7f);
	SWIM_CHECK_EQUAL(peaks[50].Max, 0.0f);
	SWIM_CHECK(std::abs(peaks[12].Rms - 0.09f) < 1.0e-5f);

	// Fewer columns lose nothing, more repeat what there is.
	const auto few = ResamplePeaks(peaks, 0.0, 1.0, 10);
	SWIM_CHECK_EQUAL(few[1].Max, 0.9f);
	SWIM_CHECK_EQUAL(few[8].Min, -0.7f);
	const auto closer = ResamplePeaks(peaks, 0.12, 0.13, 50);
	SWIM_CHECK(closer.size() == 50 && closer.front().Max == 0.9f && closer[25].Max == 0.9f);
	SWIM_CHECK_EQUAL(MakePeaks(std::vector<float>(3, 0.5f), 100).size(), std::size_t{ 3 });
	SWIM_CHECK(MakePeaks({}, 100).empty() && ResamplePeaks({}, 0.0, 1.0, 10).empty());

	const auto picture = DrawWave(samples, 64, 32, { 1, 2, 3 });
	SWIM_CHECK(picture.IsValid());
	SWIM_CHECK(picture.Rgba[(2 * 64 + 7) * 4 + 3] > 0 && picture.Rgba[(2 * 64 + 30) * 4 + 3] == 0);
}

SWIM_TEST("Editor", "PreviewsDropWhatWasNotSeenForLongest")
{
	RecentNames names(3);

	for (const char* name : { "a", "b", "c" })
	{
		names.Touch(name);
	}

	SWIM_CHECK(!names.TakeExcess());
	names.Touch("a");
	names.Touch("d");
	names.Touch("e");
	SWIM_CHECK(names.TakeExcess() == std::optional<std::string>("b"));
	SWIM_CHECK(names.TakeExcess() == std::optional<std::string>("c"));
	SWIM_CHECK(!names.TakeExcess());
	names.Remove("a");
	SWIM_CHECK_EQUAL(names.GetCount(), std::size_t{ 2 });
}

SWIM_TEST("Editor", "PreviewFilesComeBackAsTheyWere")
{
	const PreviewFile file{ 0x123456789abcdef0ull, "2.5 s", { 1, 2, 3, 4 } };
	auto bytes = PackPreview(file);
	const auto back = UnpackPreview(bytes);
	SWIM_REQUIRE(back.has_value());
	SWIM_CHECK(back->Stamp == file.Stamp && back->Info == file.Info && back->Png == file.Png);
	bytes.pop_back();
	SWIM_CHECK(!UnpackPreview(bytes));
	SWIM_CHECK(!UnpackPreview({}));
	SWIM_CHECK(GetPreviewFileName("Assets/a.png") != GetPreviewFileName("Assets/b.png"));
}

SWIM_TEST("Editor", "PreviewCameraFillsThePicture")
{
	std::vector<glm::vec3> points;

	for (int corner = 0; corner < 8; ++corner)
	{
		points.emplace_back((corner & 1) ? 9.0f : 5.0f, (corner & 2) ? 1.5f : 0.0f, (corner & 4) ? 2.0f : -100.0f);
	}

	for (const float aspect : { 1.0f, 1.6f, 0.6f })
	{
		const auto camera = FrameMesh(points, {}, aspect, 0.1f);
		float most = 0.0f;

		for (const glm::vec3& point : points)
		{
			const glm::vec3 at = Project(camera, point);
			SWIM_CHECK(at.z >= 0.0f && at.z <= 1.0f);
			most = std::max({ most, std::abs(at.x), std::abs(at.y) });
		}

		SWIM_CHECK(most > 0.88f && most < 0.91f);
	}
}

SWIM_TEST("Editor", "PreviewPicturesFit")
{
	Swim::Tooling::Image tiny{ 4, 2, std::vector<std::uint8_t>(4 * 2 * 4, 255) };
	tiny.Rgba[3] = 0;
	const auto grown = FitPicture(tiny, 64);
	SWIM_CHECK(grown.Width == 64 && grown.Height == 32 && grown.Rgba[3] == 0 && grown.Rgba[16 * 4 + 3] == 255);
	SWIM_CHECK(HasAlpha(grown));
	auto behind = grown;
	PutOnChecker(behind, 8);
	SWIM_CHECK(!HasAlpha(behind) && behind.Rgba[0] < 128);
	const Swim::Tooling::Image large{ 300, 100, std::vector<std::uint8_t>(300 * 100 * 4, 200) };
	const auto fitted = FitPicture(large, 192);
	SWIM_CHECK(fitted.Width == 192 && fitted.Height == 64 && fitted.IsValid());
	SWIM_CHECK_EQUAL(static_cast<int>(fitted.Rgba[100]), 200);
}

SWIM_TEST("Editor", "PreviewFindsSmallThingsFarApart")
{
	Swim::Tooling::Image image{ 320, 320, std::vector<std::uint8_t>(320 * 320 * 4, 60) };
	SWIM_CHECK(!FindDetail(image));
	const auto put = [&image](std::uint32_t left, std::uint32_t top, std::uint32_t side)
	{
		for (std::uint32_t y = top; y < top + side; ++y)
		{
			std::fill_n(image.Rgba.begin() + (std::size_t(y) * 320 + left) * 4, side * 4, std::uint8_t{ 200 });
		}
	};
	put(20, 20, 3);
	put(236, 76, 8);
	const auto middle = FindDetail(image);
	SWIM_REQUIRE(middle.has_value());
	SWIM_CHECK(std::abs(middle->x - 0.5f) < 0.07f && std::abs(middle->y - 0.5f) < 0.07f);

	// What was there is in the middle then, and larger.
	const std::vector<glm::vec3> points{ { -1, -1, -1 }, { 1, 1, 1 }, { 0.3f, 0.4f, 0.1f } };
	PreviewCamera camera = FrameMesh(points, {}, 1.0f);
	const glm::vec3 before = Project(camera, points[2]);
	ZoomTo(camera, glm::vec2(before), 4.0f);
	const glm::vec3 after = Project(camera, points[2]);
	SWIM_CHECK(std::abs(after.x) < 1.0e-4f && std::abs(after.y) < 1.0e-4f && std::abs(after.z - before.z) < 1.0e-5f);
	put(40, 40, 240);
	SWIM_CHECK(!FindDetail(image));
}
