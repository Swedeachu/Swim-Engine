#include "Engine/Systems/Animation/ChannelClip.h"

#include "Engine/Systems/Tooling/Json.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace Swim::Animation
{

	namespace
	{

		using Tooling::Json;

		constexpr std::array<char, 8> Magic{ 'S', 'W', 'A', 'N', 'I', 'M', '1', '\0' };
		constexpr std::uint32_t MostChannels = 4096;
		constexpr std::uint32_t MostKeys = 1u << 20u;

		void WriteNumber(std::string& out, float value)
		{
			std::array<char, 32> text{};
			const auto end = std::to_chars(text.data(), text.data() + text.size(), value == 0.0f ? 0.0f : value);
			out.append(text.data(), end.ptr);
		}

		void WriteString(std::string& out, std::string_view text) { out += Json(std::string(text)).Dump(); }

		float ReadNumber(const Json& json, const char* what)
		{
			const float value = json.AsFloat();

			if (!json.IsNumber() || !std::isfinite(value))
			{
				throw std::runtime_error(std::string(what) + " is no number");
			}

			return value;
		}

		KeyEase ReadEase(const Json& json)
		{
			for (const KeyEase ease : { KeyEase::Smooth, KeyEase::Linear, KeyEase::Hold })
			{
				if (json.AsString() == ToString(ease))
				{
					return ease;
				}
			}

			throw std::runtime_error("a key goes on Smooth, Linear or Hold, not \"" + json.AsString() + "\"");
		}

		class ByteWriter
		{

		  public:

			template <typename T> void Put(const T& value)
			{
				const auto* from = reinterpret_cast<const std::byte*>(&value);
				Bytes.insert(Bytes.end(), from, from + sizeof(T));
			}

			void Put(std::string_view text)
			{
				Put(static_cast<std::uint32_t>(text.size()));
				const auto* from = reinterpret_cast<const std::byte*>(text.data());
				Bytes.insert(Bytes.end(), from, from + text.size());
			}

			std::vector<std::byte> Bytes;

		};

		class ByteReader
		{

		  public:

			explicit ByteReader(std::span<const std::byte> bytes) : left(bytes) {}

			template <typename T> T Get()
			{
				T value;
				std::memcpy(&value, Take(sizeof(T)).data(), sizeof(T));
				return value;
			}

			float GetFloat()
			{
				const float value = Get<float>();

				if (!std::isfinite(value))
				{
					throw std::runtime_error("a number in it is none");
				}

				return value;
			}

			std::string GetText()
			{
				const auto bytes = Take(Get<std::uint32_t>());
				return { reinterpret_cast<const char*>(bytes.data()), bytes.size() };
			}

			// How many of something that takes `each` bytes at least.
			std::uint32_t GetCount(std::uint32_t most, std::size_t each)
			{
				const auto count = Get<std::uint32_t>();

				if (count > most || count * each > left.size())
				{
					throw std::runtime_error("it is damaged");
				}

				return count;
			}

			bool AtEnd() const { return left.empty(); }

		  private:

			std::span<const std::byte> Take(std::size_t count)
			{
				if (count > left.size())
				{
					throw std::runtime_error("it ends too early");
				}

				const auto taken = left.first(count);
				left = left.subspan(count);
				return taken;
			}

			std::span<const std::byte> left;

		};

		ChannelClip ReadCooked(std::span<const std::byte> bytes)
		{
			ByteReader in(bytes.subspan(Magic.size()));
			ChannelClip clip;
			clip.Loop = in.GetFloat();
			clip.Blend = in.GetFloat();

			for (std::uint32_t i = in.GetCount(MostChannels, 6); i > 0; --i)
			{
				std::string name = in.GetText();

				switch (in.Get<std::uint8_t>())
				{
				case 0: clip.Settings[std::move(name)] = in.Get<std::uint8_t>() != 0; break;
				case 1: clip.Settings[std::move(name)] = in.GetFloat(); break;
				case 2: clip.Settings[std::move(name)] = in.GetText(); break;
				default: throw std::runtime_error("it is damaged");
				}
			}

			for (std::uint32_t i = in.GetCount(MostKeys, 12); i > 0; --i)
			{
				ClipEvent event;
				event.At = in.GetFloat();
				event.Value = in.GetFloat();
				event.Name = in.GetText();
				clip.Events.push_back(std::move(event));
			}

			for (std::uint32_t i = in.GetCount(MostChannels, 4); i > 0; --i)
			{
				clip.Turning.push_back(in.GetText());
			}

			for (std::uint32_t i = in.GetCount(MostChannels, 8); i > 0; --i)
			{
				ClipChannel channel;
				channel.Name = in.GetText();
				channel.Keys.resize(in.GetCount(MostKeys, 9));

				for (ChannelKey& key : channel.Keys)
				{
					key.At = in.GetFloat();
					key.Value = in.GetFloat();
					key.Ease = static_cast<KeyEase>(std::min<std::uint8_t>(in.Get<std::uint8_t>(), 2));
				}

				clip.Channels.push_back(std::move(channel));
			}

			if (!in.AtEnd())
			{
				throw std::runtime_error("there is more in it than it says");
			}

			return clip;
		}

		ChannelClip ReadText(std::string_view text)
		{
			const Json json = Json::Parse(text);
			const Json* format = json.Find("Format");

			if (!format || format->AsString() != "swim.animation")
			{
				throw std::runtime_error("it is no animation");
			}

			if (const Json* version = json.Find("Version"); version && version->AsInt() > 1)
			{
				throw std::runtime_error("it was made by a newer version");
			}

			ChannelClip clip;

			if (const Json* loop = json.Find("Loop"))
			{
				clip.Loop = std::max(ReadNumber(*loop, "Loop"), 0.0f);
			}

			if (const Json* blend = json.Find("Blend"))
			{
				clip.Blend = std::max(ReadNumber(*blend, "Blend"), 0.0f);
			}

			if (const Json* settings = json.Find("Settings"))
			{
				for (const auto& [name, value] : settings->GetObject())
				{
					if (value.IsBool())
					{
						clip.Settings[name] = value.AsBool();
					}
					else if (value.IsString())
					{
						clip.Settings[name] = value.AsString();
					}
					else
					{
						clip.Settings[name] = ReadNumber(value, name.c_str());
					}
				}
			}

			if (const Json* events = json.Find("Events"))
			{
				for (const Json& event : events->GetArray())
				{
					const auto& parts = event.GetArray();

					if (parts.size() < 2 || !parts[1].IsString())
					{
						throw std::runtime_error("an event is [time, \"name\"] or [time, \"name\", number]");
					}

					clip.Events.push_back({ ReadNumber(parts[0], "An event's time"), parts[1].AsString(), parts.size() > 2 ? ReadNumber(parts[2], "An event's value") : 0.0f });
				}
			}

			if (const Json* turning = json.Find("Turning"))
			{
				for (const Json& name : turning->GetArray())
				{
					clip.Turning.push_back(name.AsString());
				}
			}

			if (const Json* channels = json.Find("Channels"))
			{
				for (const auto& [name, keys] : channels->GetObject())
				{
					ClipChannel channel{ name, {} };

					// One number: it is that all the time.
					if (keys.IsNumber())
					{
						channel.Keys.push_back({ 0.0f, ReadNumber(keys, name.c_str()) });
					}

					for (const Json& key : keys.GetArray())
					{
						const auto& parts = key.GetArray();

						if (parts.size() < 2)
						{
							throw std::runtime_error("a key of " + name + " is not [time, value]");
						}

						channel.Keys.push_back({ ReadNumber(parts[0], name.c_str()), ReadNumber(parts[1], name.c_str()), parts.size() > 2 ? ReadEase(parts[2]) : KeyEase::Smooth });
					}

					clip.Channels.push_back(std::move(channel));
				}
			}

			TidyChannelClip(clip);
			return clip;
		}

	} // namespace

	std::string_view ToString(KeyEase ease)
	{
		constexpr std::array<std::string_view, 3> names{ "Smooth", "Linear", "Hold" };
		return names[static_cast<std::size_t>(ease)];
	}

	const ClipChannel* ChannelClip::Find(std::string_view channel) const
	{
		const auto found = std::find_if(Channels.begin(), Channels.end(), [channel](const ClipChannel& one) { return one.Name == channel; });
		return found == Channels.end() ? nullptr : &*found;
	}

	ClipChannel* ChannelClip::Find(std::string_view channel) { return const_cast<ClipChannel*>(std::as_const(*this).Find(channel)); }

	float ChannelClip::GetNumber(std::string_view setting, float otherwise) const
	{
		const auto found = Settings.find(setting);
		const auto* value = found == Settings.end() ? nullptr : std::get_if<float>(&found->second);
		return value ? *value : otherwise;
	}

	bool ChannelClip::GetFlag(std::string_view setting, bool otherwise) const
	{
		const auto found = Settings.find(setting);
		const auto* value = found == Settings.end() ? nullptr : std::get_if<bool>(&found->second);
		return value ? *value : otherwise;
	}

	std::string ChannelClip::GetText(std::string_view setting, std::string_view otherwise) const
	{
		const auto found = Settings.find(setting);
		const auto* value = found == Settings.end() ? nullptr : std::get_if<std::string>(&found->second);
		return value ? *value : std::string(otherwise);
	}

	float ChannelClip::GetEnd() const
	{
		float end = 0.0f;

		for (const ClipChannel& channel : Channels)
		{
			end = channel.Keys.empty() ? end : std::max(end, channel.Keys.back().At);
		}

		return end;
	}

	std::vector<float> ChannelClip::GetTimes() const
	{
		std::vector<float> times;

		for (const ClipChannel& channel : Channels)
		{
			for (const ChannelKey& key : channel.Keys)
			{
				times.push_back(key.At);
			}
		}

		std::sort(times.begin(), times.end());
		times.erase(std::unique(times.begin(), times.end()), times.end());
		return times;
	}

	float SampleChannel(const ClipChannel& channel, float at, bool loop, bool turning)
	{
		const std::vector<ChannelKey>& keys = channel.Keys;

		if (keys.empty())
		{
			return 0.0f;
		}

		const int count = static_cast<int>(keys.size());
		at = loop ? at - std::floor(at) : at;

		if (count == 1 || (!loop && at <= keys.front().At))
		{
			return keys.front().Value;
		}

		if (!loop && at >= keys.back().At)
		{
			return keys.back().Value;
		}

		// The key before: -1, the last one of the round before, where the first comes later than 0.
		const int i = static_cast<int>(std::upper_bound(keys.begin(), keys.end(), at, [](float time, const ChannelKey& key) { return time < key.At; }) - keys.begin()) - 1;
		// A loop that ends some whole turns on goes on from there instead of winding back.
		const float turns = loop && turning ? 360.0f * std::round((keys.back().Value - keys.front().Value) / 360.0f) : 0.0f;

		// Key k of an endless row (loops), or of one held at its ends.
		const auto get = [&](int k) -> ChannelKey
		{
			if (!loop)
			{
				ChannelKey key = keys[static_cast<std::size_t>(std::clamp(k, 0, count - 1))];
				key.At += k < 0 ? -1.0f : k >= count ? 1.0f : 0.0f;
				return key;
			}

			const int round = k < 0 ? -1 : k / count;
			ChannelKey key = keys[static_cast<std::size_t>((k % count + count) % count)];
			key.At += static_cast<float>(round);
			key.Value += turns * static_cast<float>(round);
			return key;
		};
		const ChannelKey k1 = get(i);

		if (k1.Ease == KeyEase::Hold)
		{
			return k1.Value;
		}

		const ChannelKey k2 = get(i + 1);
		const float h = std::max(k2.At - k1.At, 1.0e-4f);
		const float u = std::clamp((at - k1.At) / h, 0.0f, 1.0f);

		if (k1.Ease == KeyEase::Linear)
		{
			return k1.Value + (k2.Value - k1.Value) * u;
		}

		const ChannelKey k0 = get(i - 1);
		const ChannelKey k3 = get(i + 2);
		// The slope at a key: none where it turns round, else no steeper than keeps it from overshooting.
		const auto slope = [](float left, float right) { return left * right <= 0.0f ? 0.0f : 2.0f * left * right / (left + right); };
		const float middle = (k2.Value - k1.Value) / h;
		const float m1 = slope((k1.Value - k0.Value) / std::max(k1.At - k0.At, 1.0e-4f), middle) * h;
		const float m2 = slope(middle, (k3.Value - k2.Value) / std::max(k3.At - k2.At, 1.0e-4f)) * h;
		const float u2 = u * u;
		const float u3 = u2 * u;
		return k1.Value * (2.0f * u3 - 3.0f * u2 + 1.0f) + m1 * (u3 - 2.0f * u2 + u) + k2.Value * (3.0f * u2 - 2.0f * u3) + m2 * (u3 - u2);
	}

	ChannelBinding::ChannelBinding(const ChannelClip& clip, std::span<const std::string_view> names, std::vector<std::string>* unknown)
	{
		for (std::size_t i = 0; i < clip.Channels.size(); ++i)
		{
			const std::string& name = clip.Channels[i].Name;

			if (const auto found = std::find(names.begin(), names.end(), name); found != names.end())
			{
				targets.push_back({ static_cast<std::uint32_t>(i), static_cast<std::uint32_t>(found - names.begin()), std::find(clip.Turning.begin(), clip.Turning.end(), name) != clip.Turning.end() });
			}
			else if (unknown)
			{
				unknown->push_back(name);
			}
		}
	}

	void ChannelBinding::Sample(const ChannelClip& clip, float at, std::span<float> values) const
	{
		for (const Target& target : targets)
		{
			if (target.Value < values.size())
			{
				values[target.Value] = SampleChannel(clip.Channels[target.Channel], at, clip.Loop > 0.0f, target.Turning);
			}
		}
	}

	void TidyChannelClip(ChannelClip& clip)
	{
		for (ClipChannel& channel : clip.Channels)
		{
			std::vector<ChannelKey>& keys = channel.Keys;
			std::stable_sort(keys.begin(), keys.end(), [](const ChannelKey& a, const ChannelKey& b) { return a.At < b.At; });

			for (std::size_t i = 0; i + 1 < keys.size();)
			{
				if (keys[i].At == keys[i + 1].At)
				{
					keys.erase(keys.begin() + static_cast<std::ptrdiff_t>(i));
				}
				else
				{
					++i;
				}
			}
		}

		std::erase_if(clip.Channels, [](const ClipChannel& channel) { return channel.Keys.empty(); });
		std::stable_sort(clip.Channels.begin(), clip.Channels.end(), [](const ClipChannel& a, const ClipChannel& b) { return a.Name < b.Name; });
		std::stable_sort(clip.Events.begin(), clip.Events.end(), [](const ClipEvent& a, const ClipEvent& b) { return a.At < b.At; });
	}

	std::optional<ChannelClip> ParseChannelClip(std::string_view text, std::string* error)
	{
		try
		{
			return ReadText(text);
		}
		catch (const std::exception& failure)
		{
			if (error)
			{
				*error = failure.what();
			}

			return std::nullopt;
		}
	}

	std::optional<ChannelClip> ReadChannelClip(std::span<const std::byte> bytes, std::string* error)
	{
		if (bytes.size() < Magic.size() || std::memcmp(bytes.data(), Magic.data(), Magic.size()) != 0)
		{
			return ParseChannelClip({ reinterpret_cast<const char*>(bytes.data()), bytes.size() }, error);
		}

		try
		{
			return ReadCooked(bytes);
		}
		catch (const std::exception& failure)
		{
			if (error)
			{
				*error = failure.what();
			}

			return std::nullopt;
		}
	}

	std::string WriteChannelClip(const ChannelClip& clip)
	{
		std::string out = "{\n  \"Format\": \"swim.animation\",\n  \"Version\": 1,\n  \"Loop\": ";
		WriteNumber(out, clip.Loop);
		out += ",\n  \"Blend\": ";
		WriteNumber(out, clip.Blend);

		if (!clip.Settings.empty())
		{
			out += ",\n  \"Settings\": {";
			const char* comma = "\n";

			for (const auto& [name, value] : clip.Settings)
			{
				out += comma;
				out += "    ";
				WriteString(out, name);
				out += ": ";

				if (const auto* flag = std::get_if<bool>(&value))
				{
					out += *flag ? "true" : "false";
				}
				else if (const auto* number = std::get_if<float>(&value))
				{
					WriteNumber(out, *number);
				}
				else
				{
					WriteString(out, std::get<std::string>(value));
				}

				comma = ",\n";
			}

			out += "\n  }";
		}

		if (!clip.Events.empty())
		{
			out += ",\n  \"Events\": [";
			const char* comma = " ";

			for (const ClipEvent& event : clip.Events)
			{
				out += comma;
				out += '[';
				WriteNumber(out, event.At);
				out += ", ";
				WriteString(out, event.Name);

				if (event.Value != 0.0f)
				{
					out += ", ";
					WriteNumber(out, event.Value);
				}

				out += ']';
				comma = ", ";
			}

			out += " ]";
		}

		if (!clip.Turning.empty())
		{
			out += ",\n  \"Turning\": [";
			const char* comma = " ";

			for (const std::string& name : clip.Turning)
			{
				out += comma;
				WriteString(out, name);
				comma = ", ";
			}

			out += " ]";
		}

		out += ",\n  \"Channels\": {";
		const char* line = "\n";

		for (const ClipChannel& channel : clip.Channels)
		{
			out += line;
			out += "    ";
			WriteString(out, channel.Name);
			out += ": ";
			line = ",\n";

			if (channel.Keys.size() == 1 && channel.Keys[0].At == 0.0f && channel.Keys[0].Ease == KeyEase::Smooth)
			{
				WriteNumber(out, channel.Keys[0].Value);
				continue;
			}

			const char* comma = "[ ";

			for (const ChannelKey& key : channel.Keys)
			{
				out += comma;
				out += '[';
				WriteNumber(out, key.At);
				out += ", ";
				WriteNumber(out, key.Value);

				if (key.Ease != KeyEase::Smooth)
				{
					out += ", \"";
					out += ToString(key.Ease);
					out += '"';
				}

				out += ']';
				comma = ", ";
			}

			out += channel.Keys.empty() ? "[]" : " ]";
		}

		out += clip.Channels.empty() ? "}\n}\n" : "\n  }\n}\n";
		return out;
	}

	std::vector<std::byte> CookChannelClip(const ChannelClip& clip)
	{
		ByteWriter out;
		out.Put(Magic);
		out.Put(clip.Loop);
		out.Put(clip.Blend);
		out.Put(static_cast<std::uint32_t>(clip.Settings.size()));

		for (const auto& [name, value] : clip.Settings)
		{
			out.Put(std::string_view(name));
			out.Put(static_cast<std::uint8_t>(value.index()));

			if (const auto* flag = std::get_if<bool>(&value))
			{
				out.Put(static_cast<std::uint8_t>(*flag));
			}
			else if (const auto* number = std::get_if<float>(&value))
			{
				out.Put(*number);
			}
			else
			{
				out.Put(std::string_view(std::get<std::string>(value)));
			}
		}

		out.Put(static_cast<std::uint32_t>(clip.Events.size()));

		for (const ClipEvent& event : clip.Events)
		{
			out.Put(event.At);
			out.Put(event.Value);
			out.Put(std::string_view(event.Name));
		}

		out.Put(static_cast<std::uint32_t>(clip.Turning.size()));

		for (const std::string& name : clip.Turning)
		{
			out.Put(std::string_view(name));
		}

		out.Put(static_cast<std::uint32_t>(clip.Channels.size()));

		for (const ClipChannel& channel : clip.Channels)
		{
			out.Put(std::string_view(channel.Name));
			out.Put(static_cast<std::uint32_t>(channel.Keys.size()));

			for (const ChannelKey& key : channel.Keys)
			{
				out.Put(key.At);
				out.Put(key.Value);
				out.Put(static_cast<std::uint8_t>(key.Ease));
			}
		}

		return std::move(out.Bytes);
	}

} // namespace Swim::Animation
