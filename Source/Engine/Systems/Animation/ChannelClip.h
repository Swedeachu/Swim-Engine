#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

// Movement as numbers over time: a set of named channels ("Right Leg Knee", "Barrel Recoil"), each with
// keys of its own. What a channel turns or moves is the business of whoever plays the clip.
//
// The file (.swimanim) is text while somebody works on it:
//
//   {
//     "Format": "swim.animation", "Version": 1,
//     "Loop": 0.9, "Blend": 0.3,
//     "Settings": { "Gaze": 0.4, "Lies": true },
//     "Events": [ [0.5, "Step"], [1, "Contact", 2.5] ],
//     "Channels": {
//       "Spine Bend": [ [0, 7], [0.55, -6], [1, 10, "Linear"] ]
//     }
//   }
//
// and compact bytes in an exported game, under the same name: ReadChannelClip takes either.
namespace Swim::Animation
{

	inline constexpr std::string_view ChannelClipExtension = ".swimanim";

	// How a channel goes on from a key to the next one.
	enum class KeyEase : std::uint8_t
	{
		Smooth, // Without a jerk, and never past a key by itself.
		Linear,
		Hold,	// Stays, and is at the next one at once.
	};

	struct ChannelKey
	{
		float At = 0.0f;
		float Value = 0.0f;
		KeyEase Ease = KeyEase::Smooth;

		bool operator==(const ChannelKey&) const = default;
	};

	struct ClipChannel
	{
		std::string Name;
		std::vector<ChannelKey> Keys; // By time.

		bool operator==(const ClipChannel&) const = default;
	};

	struct ClipEvent
	{
		float At = 0.0f;
		std::string Name;
		float Value = 0.0f;

		bool operator==(const ClipEvent&) const = default;
	};

	using ClipSetting = std::variant<bool, float, std::string>;

	struct ChannelClip
	{
		// Seconds for once round, its keys lying on 0..1. 0: it is played once, and the times of its keys
		// are what its player takes them for (seconds, or the beats of an action).
		float Loop = 0.0f;
		float Blend = 0.15f; // Seconds from whatever was before into it.
		std::map<std::string, ClipSetting, std::less<>> Settings; // What else its player wants to know.
		std::vector<ClipEvent> Events;							  // By time.
		std::vector<std::string> Turning; // Channels in degrees that go on turning where a loop begins again.
		std::vector<ClipChannel> Channels;

		bool operator==(const ChannelClip&) const = default;

		const ClipChannel* Find(std::string_view channel) const;
		ClipChannel* Find(std::string_view channel);

		float GetNumber(std::string_view setting, float otherwise) const;
		bool GetFlag(std::string_view setting, bool otherwise) const;
		std::string GetText(std::string_view setting, std::string_view otherwise) const;

		float GetEnd() const; // The time of its last key.
		std::vector<float> GetTimes() const; // Of all keys, each once.
	};

	// `loop`: ChannelClip::Loop is above 0. `turning`: the channel is one of ChannelClip::Turning.
	float SampleChannel(const ClipChannel& channel, float at, bool loop, bool turning = false);

	// Which number of a player's own row each channel is, found once.
	class ChannelBinding
	{

	  public:

		ChannelBinding() = default;

		// Channels that `names` has not are left out, and named by `unknown`.
		ChannelBinding(const ChannelClip& clip, std::span<const std::string_view> names, std::vector<std::string>* unknown = nullptr);

		// Writes what the clip has channels for; the rest of `values` stays.
		void Sample(const ChannelClip& clip, float at, std::span<float> values) const;

	  private:

		struct Target
		{
			std::uint32_t Channel = 0;
			std::uint32_t Value = 0;
			bool Turning = false;
		};

		std::vector<Target> targets;

	};

	// Text or cooked bytes. Nothing, with `error`, when it is neither or damaged.
	std::optional<ChannelClip> ReadChannelClip(std::span<const std::byte> bytes, std::string* error = nullptr);
	std::optional<ChannelClip> ParseChannelClip(std::string_view text, std::string* error = nullptr);

	// The same clip gives the same text, and the text every number exactly.
	std::string WriteChannelClip(const ChannelClip& clip);

	std::vector<std::byte> CookChannelClip(const ChannelClip& clip);

	std::string_view ToString(KeyEase ease);

	// Channels by name, keys and events by time; no two keys of a channel at one time (the later one stays), no
	// empty channels. What was read is so already.
	void TidyChannelClip(ChannelClip& clip);

} // namespace Swim::Animation
