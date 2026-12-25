#include "Editor/Core/AssetPreview.h"

#include "Editor/Core/AssetRefs.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/Systems/SceneFile/SceneFile.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <set>

namespace SwimEditor
{

	namespace
	{

		bool EndsLikeAsset(std::string_view text)
		{
			for (const std::string_view ending : { ".swimmat", ".swimprefab", ".glb", ".gltf", ".png", ".jpg", ".jpeg", ".webp" })
			{
				if (text.size() > ending.size() && text.ends_with(ending))
				{
					return true;
				}
			}

			return false;
		}

		void Mix(std::uint64_t& hash, std::uint64_t value)
		{
			for (int i = 0; i < 8; ++i)
			{
				hash = (hash ^ ((value >> (i * 8)) & 0xffu)) * 1099511628211ull;
			}
		}

		void Mix(std::uint64_t& hash, std::string_view text)
		{
			for (const char c : text)
			{
				hash = (hash ^ static_cast<std::uint8_t>(c)) * 1099511628211ull;
			}

			Mix(hash, text.size());
		}

		constexpr std::uint64_t HashStart = 14695981039346656037ull;

		std::string ReadText(const std::filesystem::path& file, std::uintmax_t most)
		{
			std::ifstream stream(file, std::ios::binary);
			std::string text;

			if (stream)
			{
				std::error_code code;
				const auto size = std::filesystem::file_size(file, code);
				text.resize(code ? 0 : static_cast<std::size_t>(std::min(size, most)));
				stream.read(text.data(), static_cast<std::streamsize>(text.size()));
				text.resize(static_cast<std::size_t>(stream.gcount()));
			}

			return text;
		}

		// The names in a .glb: its first chunk is text.
		std::string ReadModelNames(const std::filesystem::path& file)
		{
			std::ifstream stream(file, std::ios::binary);
			std::array<std::uint32_t, 5> head{};

			if (!stream.read(reinterpret_cast<char*>(head.data()), sizeof(head)) || head[0] != 0x46546C67u || head[4] != 0x4E4F534Au ||
				head[3] > 256u * 1024u * 1024u)
			{
				return {};
			}

			std::string text(head[3], '\0');
			stream.read(text.data(), static_cast<std::streamsize>(text.size()));
			return stream ? text : std::string();
		}

		const std::array<float, 256>& LightOf()
		{
			static const std::array<float, 256> table = []
			{
				std::array<float, 256> made{};

				for (std::size_t i = 0; i < made.size(); ++i)
				{
					const float value = static_cast<float>(i) / 255.0f;
					made[i] = value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
				}

				return made;
			}();
			return table;
		}

		std::uint8_t ByteOf(float light)
		{
			const float value = std::clamp(light, 0.0f, 1.0f);
			return static_cast<std::uint8_t>(std::lround((value <= 0.0031308f ? value * 12.92f : 1.055f * std::pow(value, 1.0f / 2.4f) - 0.055f) * 255.0f));
		}

		SoundPeak Merge(std::span<const SoundPeak> peaks)
		{
			SoundPeak all = peaks.front();
			double power = 0.0;

			for (const SoundPeak& peak : peaks)
			{
				all.Min = std::min(all.Min, peak.Min);
				all.Max = std::max(all.Max, peak.Max);
				power += static_cast<double>(peak.Rms) * peak.Rms;
			}

			all.Rms = static_cast<float>(std::sqrt(power / static_cast<double>(peaks.size())));
			return all;
		}

		constexpr char FileMark[8] = { 'S', 'w', 'i', 'm', 'T', 'h', '0', '2' };

	} // namespace

	PreviewKind GetPreviewKind(std::string_view extension)
	{
		const auto is = [extension](std::initializer_list<std::string_view> list)
		{
			return std::find(list.begin(), list.end(), extension) != list.end();
		};
		return is({ ".png", ".jpg", ".jpeg", ".webp" }) ? PreviewKind::Picture
			: is({ ".wav", ".ogg", ".mp3", ".flac" })	? PreviewKind::Sound
			: is({ ".glb", ".gltf" })					? PreviewKind::Model
			: extension == Engine::MaterialExtension	? PreviewKind::Material
			: extension == Engine::PrefabExtension		? PreviewKind::Prefab
			: extension == Engine::SceneExtension		? PreviewKind::Scene
														: PreviewKind::None;
	}

	std::vector<std::string> FindReferences(std::string_view text)
	{
		std::set<std::string> found;

		for (std::size_t from = text.find('"'); from != std::string_view::npos;)
		{
			std::size_t to = from + 1;

			while (to < text.size() && text[to] != '"')
			{
				to += text[to] == '\\' ? 2 : 1;
			}

			if (to >= text.size())
			{
				break;
			}

			if (const std::string_view inside = text.substr(from + 1, to - from - 1); EndsLikeAsset(inside))
			{
				found.emplace(inside);
			}

			from = text.find('"', to + 1);
		}

		return { found.begin(), found.end() };
	}

	std::uint64_t GetPreviewStamp(const std::filesystem::path& assets, const std::string& path)
	{
		std::uint64_t stamp = HashStart;
		std::set<std::string> seen;
		std::vector<std::string> open{ path };

		while (!open.empty() && seen.size() < 4096)
		{
			const std::string name = std::move(open.back());
			open.pop_back();

			if (!seen.insert(name).second)
			{
				continue;
			}

			const auto file = assets / Swim::Platform::PathFromUtf8(name);
			std::error_code code;
			const auto size = std::filesystem::file_size(file, code);

			if (code)
			{
				if (name == path)
				{
					return 0;
				}

				Mix(stamp, name); // Missing now; the stamp is another one when it comes.
				continue;
			}

			Mix(stamp, name);
			Mix(stamp, size);
			Mix(stamp, static_cast<std::uint64_t>(std::filesystem::last_write_time(file, code).time_since_epoch().count()));
			std::string extension = Swim::Platform::PathToUtf8(file.extension());
			std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

			if (extension == Engine::MaterialExtension || extension == ".gltf")
			{
				for (std::string& used : FindReferences(ReadText(file, 64u * 1024u * 1024u)))
				{
					open.push_back(std::move(used));
				}
			}
			else if (extension == ".glb")
			{
				for (std::string& used : FindReferences(ReadModelNames(file)))
				{
					open.push_back(std::move(used));
				}
			}
			else if (extension == Engine::PrefabExtension)
			{
				if (const auto document = Engine::LoadSceneFile(file))
				{
					std::set<std::string> used;
					CollectAssetPaths(*document, used);
					open.insert(open.end(), used.begin(), used.end());
				}
			}

			std::sort(open.begin(), open.end());
		}

		return stamp == 0 ? 1 : stamp;
	}

	// --- Sounds -----------------------------------------------------------------------

	std::vector<SoundPeak> MakePeaks(std::span<const float> samples, std::size_t count)
	{
		count = std::min(count, samples.size());
		std::vector<SoundPeak> peaks(count);

		for (std::size_t i = 0; i < count; ++i)
		{
			const std::size_t from = i * samples.size() / count;
			const std::size_t to = std::max(from + 1, (i + 1) * samples.size() / count);
			SoundPeak& peak = peaks[i];
			peak.Min = peak.Max = samples[from];
			double power = 0.0;

			for (std::size_t at = from; at < to; ++at)
			{
				peak.Min = std::min(peak.Min, samples[at]);
				peak.Max = std::max(peak.Max, samples[at]);
				power += static_cast<double>(samples[at]) * samples[at];
			}

			peak.Rms = static_cast<float>(std::sqrt(power / static_cast<double>(to - from)));
		}

		return peaks;
	}

	std::vector<SoundPeak> ResamplePeaks(std::span<const SoundPeak> peaks, double from, double to, std::size_t count)
	{
		std::vector<SoundPeak> made(peaks.empty() ? 0 : count);
		const double all = static_cast<double>(peaks.size());

		for (std::size_t i = 0; i < made.size(); ++i)
		{
			const double a = from + (to - from) * static_cast<double>(i) / static_cast<double>(count);
			const double b = from + (to - from) * static_cast<double>(i + 1) / static_cast<double>(count);
			const auto first = static_cast<std::size_t>(std::clamp(a * all, 0.0, all - 1.0));
			const auto last = static_cast<std::size_t>(std::clamp(std::ceil(b * all), static_cast<double>(first) + 1.0, all));
			made[i] = Merge(peaks.subspan(first, last - first));
		}

		return made;
	}

	Swim::Tooling::Image DrawWave(std::span<const float> samples, std::uint32_t width, std::uint32_t height, std::array<std::uint8_t, 3> color)
	{
		Swim::Tooling::Image image{ width, height, std::vector<std::uint8_t>(std::size_t(width) * height * 4) };
		const auto made = MakePeaks(samples, width);
		const auto columns = made.empty() ? std::vector<SoundPeak>(width) : ResamplePeaks(made, 0.0, 1.0, width);
		float loudest = 0.0f;

		for (const SoundPeak& column : columns)
		{
			loudest = std::max({ loudest, column.Max, -column.Min });
		}

		const float grow = loudest > 1.0e-4f ? std::min(0.96f / loudest, 12.0f) : 1.0f;
		const float middle = static_cast<float>(height) * 0.5f;

		for (std::uint32_t x = 0; x < width; ++x)
		{
			// Never less than a line: silence shows as one.
			const float top = std::max(0.75f, columns[x].Max * grow * middle);
			const float bottom = std::max(0.75f, -columns[x].Min * grow * middle);
			const float loud = std::max(0.75f, columns[x].Rms * grow * middle);

			for (std::uint32_t y = 0; y < height; ++y)
			{
				const float up = middle - (static_cast<float>(y) + 0.5f);
				const float peak = std::clamp((up >= 0.0f ? top - up : bottom + up) + 0.5f, 0.0f, 1.0f);
				const float body = std::clamp(loud - std::abs(up) + 0.5f, 0.0f, 1.0f);
				std::uint8_t* pixel = image.Rgba.data() + (std::size_t(y) * width + x) * 4;
				std::copy(color.begin(), color.end(), pixel);
				pixel[3] = static_cast<std::uint8_t>(std::lround(255.0f * std::max(peak * 0.42f, body)));
			}
		}

		return image;
	}

	std::string FormatSeconds(double seconds)
	{
		char text[32];

		if (seconds >= 59.95)
		{
			const int whole = static_cast<int>(std::lround(seconds));
			std::snprintf(text, sizeof(text), "%d:%02d", whole / 60, whole % 60);
		}
		else
		{
			std::snprintf(text, sizeof(text), seconds < 10.0 ? "%.2f s" : "%.1f s", std::max(0.0, seconds));
		}

		return text;
	}

	// --- Pictures ---------------------------------------------------------------------

	Swim::Tooling::Image Shrink(const Swim::Tooling::Image& image, std::uint32_t factor)
	{
		if (!image.IsValid() || factor <= 1)
		{
			return image;
		}

		Swim::Tooling::Image made{ std::max(1u, image.Width / factor), std::max(1u, image.Height / factor), {} };
		made.Rgba.resize(std::size_t(made.Width) * made.Height * 4);
		const auto& light = LightOf();

		for (std::uint32_t y = 0; y < made.Height; ++y)
		{
			for (std::uint32_t x = 0; x < made.Width; ++x)
			{
				std::array<float, 4> sum{};
				float parts = 0.0f;

				for (std::uint32_t v = y * factor; v < std::min(image.Height, (y + 1) * factor); ++v)
				{
					for (std::uint32_t u = x * factor; u < std::min(image.Width, (x + 1) * factor); ++u)
					{
						const std::uint8_t* pixel = image.Rgba.data() + (std::size_t(v) * image.Width + u) * 4;
						const float alpha = static_cast<float>(pixel[3]) / 255.0f;
						sum[0] += light[pixel[0]] * alpha;
						sum[1] += light[pixel[1]] * alpha;
						sum[2] += light[pixel[2]] * alpha;
						sum[3] += alpha;
						parts += 1.0f;
					}
				}

				std::uint8_t* pixel = made.Rgba.data() + (std::size_t(y) * made.Width + x) * 4;
				const float alpha = std::max(sum[3], 1.0e-6f);
				pixel[0] = ByteOf(sum[0] / alpha);
				pixel[1] = ByteOf(sum[1] / alpha);
				pixel[2] = ByteOf(sum[2] / alpha);
				pixel[3] = static_cast<std::uint8_t>(std::lround(255.0f * sum[3] / parts));
			}
		}

		return made;
	}

	bool HasAlpha(const Swim::Tooling::Image& image)
	{
		for (std::size_t i = 3; i < image.Rgba.size(); i += 4)
		{
			if (image.Rgba[i] < 250)
			{
				return true;
			}
		}

		return false;
	}

	void PutOnChecker(Swim::Tooling::Image& image, std::uint32_t square)
	{
		const auto& light = LightOf();

		for (std::uint32_t y = 0; y < image.Height; ++y)
		{
			for (std::uint32_t x = 0; x < image.Width; ++x)
			{
				std::uint8_t* pixel = image.Rgba.data() + (std::size_t(y) * image.Width + x) * 4;

				if (pixel[3] == 255)
				{
					continue;
				}

				const float behind = light[(x / square + y / square) % 2 == 0 ? 0x3a : 0x58];
				const float alpha = static_cast<float>(pixel[3]) / 255.0f;

				for (int i = 0; i < 3; ++i)
				{
					pixel[i] = ByteOf(light[pixel[i]] * alpha + behind * (1.0f - alpha));
				}

				pixel[3] = 255;
			}
		}
	}

	Swim::Tooling::Image FitPicture(const Swim::Tooling::Image& image, std::uint32_t side)
	{
		const std::uint32_t longest = std::max(image.Width, image.Height);

		if (!image.IsValid() || longest == 0 || side == 0)
		{
			return {};
		}

		if (longest * 2 <= side)
		{
			const std::uint32_t grow = side / longest;
			Swim::Tooling::Image made{ image.Width * grow, image.Height * grow, {} };
			made.Rgba.resize(std::size_t(made.Width) * made.Height * 4);

			for (std::uint32_t y = 0; y < made.Height; ++y)
			{
				for (std::uint32_t x = 0; x < made.Width; ++x)
				{
					std::memcpy(made.Rgba.data() + (std::size_t(y) * made.Width + x) * 4, image.Rgba.data() + (std::size_t(y / grow) * image.Width + x / grow) * 4, 4);
				}
			}

			return made;
		}

		if (longest <= side)
		{
			return image;
		}

		const Swim::Tooling::Image closer = Shrink(image, longest / side);
		const double scale = static_cast<double>(side) / std::max(closer.Width, closer.Height);

		if (scale >= 1.0)
		{
			return closer;
		}

		return Swim::Tooling::TileImages(std::span(&closer, 1), std::max(1u, static_cast<std::uint32_t>(std::lround(closer.Width * scale))),
			std::max(1u, static_cast<std::uint32_t>(std::lround(closer.Height * scale))), 1, 0);
	}

	// --- On disk ----------------------------------------------------------------------

	std::string GetPreviewFileName(std::string_view path)
	{
		std::uint64_t hash = HashStart;
		Mix(hash, path);
		char text[24];
		std::snprintf(text, sizeof(text), "%016llx.png", static_cast<unsigned long long>(hash));
		return text;
	}

	std::vector<std::uint8_t> PackPreview(const PreviewFile& preview)
	{
		std::vector<std::uint8_t> bytes = preview.Png;
		const auto add = [&bytes](const void* data, std::size_t size)
		{
			const auto* from = static_cast<const std::uint8_t*>(data);
			bytes.insert(bytes.end(), from, from + size);
		};
		const auto length = static_cast<std::uint32_t>(preview.Info.size());
		add(preview.Info.data(), preview.Info.size());
		add(&length, sizeof(length));
		add(&preview.Stamp, sizeof(preview.Stamp));
		add(FileMark, sizeof(FileMark));
		return bytes;
	}

	std::optional<PreviewFile> UnpackPreview(std::span<const std::uint8_t> bytes)
	{
		constexpr std::size_t tail = sizeof(std::uint32_t) + sizeof(std::uint64_t) + sizeof(FileMark);

		if (bytes.size() < tail || std::memcmp(bytes.data() + bytes.size() - sizeof(FileMark), FileMark, sizeof(FileMark)) != 0)
		{
			return std::nullopt;
		}

		PreviewFile preview;
		std::uint32_t length = 0;
		const std::uint8_t* end = bytes.data() + bytes.size() - tail;
		std::memcpy(&length, end, sizeof(length));
		std::memcpy(&preview.Stamp, end + sizeof(length), sizeof(preview.Stamp));

		if (length > bytes.size() - tail)
		{
			return std::nullopt;
		}

		preview.Info.assign(reinterpret_cast<const char*>(end - length), length);
		preview.Png.assign(bytes.data(), end - length);
		return preview;
	}

	// --- The camera -------------------------------------------------------------------

	PreviewCamera FrameMesh(std::span<const glm::vec3> points, const PreviewLook& look, float aspect, float margin)
	{
		const float yaw = glm::radians(look.Yaw);
		const float pitch = glm::radians(std::clamp(look.Pitch, -89.0f, 89.0f));
		const glm::vec3 back(std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)); // Towards the camera.
		const glm::vec3 right(std::cos(yaw), 0.0f, -std::sin(yaw));
		const glm::vec3 up = glm::cross(back, right);
		const float tangentY = std::tan(glm::radians(14.0f));
		const float tangentX = tangentY * aspect;
		const float inX = tangentX * (1.0f - margin);
		const float inY = tangentY * (1.0f - margin);

		// In the camera's axes, about the origin: the four sides of the picture each ask that the
		// camera is far enough back, and two opposite ones together say where its middle is.
		constexpr float none = 1.0e30f;
		float rightmost = -none, leftmost = -none, topmost = -none, lowest = -none, nearest = -none, farthest = none;

		for (const glm::vec3& point : points)
		{
			const glm::vec3 at(glm::dot(point, right), glm::dot(point, up), glm::dot(point, back));
			rightmost = std::max(rightmost, at.x + inX * at.z);
			leftmost = std::max(leftmost, -at.x + inX * at.z);
			topmost = std::max(topmost, at.y + inY * at.z);
			lowest = std::max(lowest, -at.y + inY * at.z);
			nearest = std::max(nearest, at.z);
			farthest = std::min(farthest, at.z);
		}

		if (points.empty())
		{
			rightmost = leftmost = topmost = lowest = nearest = 0.0f;
			farthest = 0.0f;
		}

		const float size = std::max(nearest - farthest, 1.0e-3f);
		float distance = std::max({ (rightmost + leftmost) / (2.0f * inX), (topmost + lowest) / (2.0f * inY), nearest + size * 1.0e-2f });
		// Zooming moves the camera towards the middle, never into it.
		const float middle = (nearest + farthest) * 0.5f;
		distance = middle + (distance - middle) / std::clamp(look.Zoom, 0.05f, 50.0f);
		const float x = (rightmost - leftmost) * 0.5f;
		const float y = (topmost - lowest) * 0.5f;
		PreviewCamera camera;
		camera.View = { right.x, right.y, right.z, -x, up.x, up.y, up.z, -y, back.x, back.y, back.z, -distance, 0, 0, 0, 1 };
		const float ahead = std::max(distance - nearest - size * 0.01f, size * 1.0e-3f);
		const float behind = std::max(distance - farthest + size * 0.01f, ahead * 1.01f);
		const float depth = ahead / (behind - ahead);
		camera.Projection = { 1.0f / tangentX, 0, 0, 0, 0, 1.0f / tangentY, 0, 0, 0, 0, depth, depth * behind, 0, 0, -1, 0 };
		return camera;
	}

	std::optional<glm::vec2> FindDetail(const Swim::Tooling::Image& image)
	{
		constexpr std::uint32_t cells = 16;
		constexpr std::uint32_t window = 4;
		constexpr std::uint32_t apart = 3;
		const std::uint32_t width = image.Width / cells;
		const std::uint32_t height = image.Height / cells;

		if (!image.IsValid() || width <= apart || height <= apart)
		{
			return std::nullopt;
		}

		// The backdrop changes slowly: an edge is where something is.
		std::array<std::uint32_t, cells * cells> found{};
		const auto shade = [&image](std::uint32_t x, std::uint32_t y)
		{
			const std::uint8_t* pixel = image.Rgba.data() + (std::size_t(y) * image.Width + x) * 4;
			return static_cast<int>(pixel[0]) + pixel[1] + pixel[2];
		};

		for (std::uint32_t y = 0; y < height * cells - apart; ++y)
		{
			for (std::uint32_t x = 0; x < width * cells - apart; ++x)
			{
				const int here = shade(x, y);

				if (std::abs(here - shade(x + apart, y)) > 24 || std::abs(here - shade(x, y + apart)) > 24)
				{
					++found[(y / height) * cells + x / width];
				}
			}
		}

		const auto filled = std::count_if(found.begin(), found.end(), [](std::uint32_t count) { return count > 2; });

		if (filled == 0 || filled > 10)
		{
			return std::nullopt;
		}

		std::uint32_t most = 0;
		glm::vec2 middle(0.0f);

		for (std::uint32_t top = 0; top + window <= cells; ++top)
		{
			for (std::uint32_t left = 0; left + window <= cells; ++left)
			{
				std::uint32_t sum = 0;
				glm::vec2 weight(0.0f);

				for (std::uint32_t i = 0; i < window * window; ++i)
				{
					const std::uint32_t x = left + i % window;
					const std::uint32_t y = top + i / window;
					const std::uint32_t count = found[y * cells + x];
					sum += count;
					weight += glm::vec2(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f) * static_cast<float>(count);
				}

				if (sum > most)
				{
					most = sum;
					middle = weight / static_cast<float>(sum);
				}
			}
		}

		return glm::vec2(middle.x / cells * 2.0f - 1.0f, 1.0f - middle.y / cells * 2.0f);
	}

	void ZoomTo(PreviewCamera& camera, const glm::vec2& middle, float times)
	{
		// The last row of a perspective is (0, 0, -1, 0).
		camera.Projection[0] *= times;
		camera.Projection[2] = camera.Projection[2] * times + times * middle.x;
		camera.Projection[5] *= times;
		camera.Projection[6] = camera.Projection[6] * times + times * middle.y;
	}

	// --- In memory --------------------------------------------------------------------

	void RecentNames::Touch(const std::string& name)
	{
		if (const auto found = places.find(name); found != places.end())
		{
			names.splice(names.begin(), names, found->second);
			return;
		}

		names.push_front(name);
		places[name] = names.begin();
	}

	void RecentNames::Remove(const std::string& name)
	{
		if (const auto found = places.find(name); found != places.end())
		{
			names.erase(found->second);
			places.erase(found);
		}
	}

	void RecentNames::Clear()
	{
		names.clear();
		places.clear();
	}

	std::optional<std::string> RecentNames::TakeExcess()
	{
		if (places.size() <= limit)
		{
			return std::nullopt;
		}

		std::string name = names.back();
		Remove(name);
		return name;
	}

} // namespace SwimEditor
