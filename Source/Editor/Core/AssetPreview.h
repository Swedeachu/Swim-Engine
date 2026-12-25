#pragma once

#include "Engine/Systems/Tooling/ImageEncoding.h"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// What thumbnails of asset files are worked out with (App/Thumbnails.h draws them). Nothing here
// needs a renderer, and all of it may run on any thread.
namespace SwimEditor
{

	enum class PreviewKind : std::uint8_t
	{
		None,
		Picture,
		Sound,
		Material,
		Model,
		Prefab,
		Scene,
	};

	PreviewKind GetPreviewKind(std::string_view extension); // Lower case, with the dot.

	// Paths of assets in a text (a material, the names in a model file): whatever stands in
	// quotes and ends like a material, a model or a picture.
	std::vector<std::string> FindReferences(std::string_view text);

	// A number for what a file looks like now: its path, size and time, and those of all it is made
	// of (a model's materials, a material's pictures, a prefab's models). 0: it is not there.
	// `path` is under `assets`.
	std::uint64_t GetPreviewStamp(const std::filesystem::path& assets, const std::string& path);

	// --- Sounds

	struct SoundPeak
	{
		float Min = 0.0f;
		float Max = 0.0f;
		float Rms = 0.0f; // How loud it is, where Min and Max say how far it goes.
	};

	// `count` parts of equal length; fewer when there are fewer samples.
	std::vector<SoundPeak> MakePeaks(std::span<const float> samples, std::size_t count);

	// The peaks from one place to another (both 0..1 of all), for as many columns as are drawn.
	std::vector<SoundPeak> ResamplePeaks(std::span<const SoundPeak> peaks, double from, double to, std::size_t count);

	// The wave as a picture in one colour (sRGB) on nothing: loudness strong, peaks faint. Scaled up
	// when the whole sound is quiet.
	Swim::Tooling::Image DrawWave(std::span<const float> samples, std::uint32_t width, std::uint32_t height, std::array<std::uint8_t, 3> color);

	std::string FormatSeconds(double seconds); // "0.42 s", "12.3 s", "3:07".

	// --- Pictures

	// Each `factor` x `factor` pixels become one, averaged as light.
	Swim::Tooling::Image Shrink(const Swim::Tooling::Image& image, std::uint32_t factor);

	bool HasAlpha(const Swim::Tooling::Image& image);

	void PutOnChecker(Swim::Tooling::Image& image, std::uint32_t square); // Behind what can be seen through.

	// Fits it into a square of `side`. Tiny ones grow by whole numbers and keep their hard edges.
	Swim::Tooling::Image FitPicture(const Swim::Tooling::Image& image, std::uint32_t side);

	// --- What is kept on disk: a PNG with the stamp and a line of text after its end.

	struct PreviewFile
	{
		std::uint64_t Stamp = 0;
		std::string Info;
		std::vector<std::uint8_t> Png;
	};

	std::string GetPreviewFileName(std::string_view path); // One for each asset, so that nothing old piles up.

	std::vector<std::uint8_t> PackPreview(const PreviewFile& preview);

	std::optional<PreviewFile> UnpackPreview(std::span<const std::uint8_t> bytes);

	// --- The camera

	// Looks at the points from a side so that all of them are in the picture and as large as it
	// allows. Row-major, reverse-Z, as SceneViewportScene has them.
	struct PreviewCamera
	{
		std::array<float, 16> View{};
		std::array<float, 16> Projection{};
	};

	struct PreviewLook
	{
		float Yaw = 35.0f;	 // Degrees round it; 0: from +Z, the front of a glTF model.
		float Pitch = 22.0f; // From above.
		float Zoom = 1.0f;
	};

	PreviewCamera FrameMesh(std::span<const glm::vec3> points, const PreviewLook& look, float aspect, float margin = 0.08f);

	// The middle of the part worth looking at (-1..1, up is positive) when a picture shows a few
	// small things far apart, such as a cable car's masts along a mountain. None: it is well filled,
	// or empty.
	std::optional<glm::vec2> FindDetail(const Swim::Tooling::Image& image);

	void ZoomTo(PreviewCamera& camera, const glm::vec2& middle, float times);

	// --- What is in memory

	// Names by when they were used last.
	class RecentNames
	{

	  public:

		explicit RecentNames(std::size_t limit) : limit(limit) {}

		void Touch(const std::string& name);

		void Remove(const std::string& name);

		void Clear();

		// The one that was not used for longest, when there are more than the limit. Taken off.
		std::optional<std::string> TakeExcess();

		std::size_t GetCount() const { return places.size(); }

	  private:

		std::size_t limit;
		std::list<std::string> names; // Used last first.
		std::unordered_map<std::string, std::list<std::string>::iterator> places;

	};

} // namespace SwimEditor
