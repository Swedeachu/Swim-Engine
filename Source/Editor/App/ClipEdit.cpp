#include "Editor/App/ClipEdit.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace SwimEditor
{

	using namespace Swim::Animation;

	float TidyTime(float at) { return static_cast<float>(std::round(static_cast<double>(at) * 1.0e4) / 1.0e4); }

	float TidyValue(const RigChannel& channel, float value)
	{
		const double fine = static_cast<double>(channel.Step) * 0.1;
		return fine > 0.0 ? static_cast<float>(std::round(std::round(value / fine) * fine * 1.0e4) / 1.0e4) : value;
	}

	float GetLastTime(const ChannelClip& clip, const ChannelRig& rig)
	{
		return clip.Loop > 0.0f ? 1.0f : rig.Length > 0.0f ? std::max(rig.Length, clip.GetEnd()) : 1.0e6f;
	}

	KeySet FindKeys(const ChannelClip& clip, const KeySet& keys)
	{
		KeySet found;

		for (const KeyRef& key : keys)
		{
			const ClipChannel* channel = clip.Find(key.Channel);

			if (channel && std::any_of(channel->Keys.begin(), channel->Keys.end(), [&](const ChannelKey& one) { return one.At == key.At; }))
			{
				found.insert(key);
			}
		}

		return found;
	}

	ClipChange DeleteKeys(const ChannelClip& clip, const KeySet& keys)
	{
		ClipChange change{ clip, {} };

		for (ClipChannel& channel : change.Clip.Channels)
		{
			std::erase_if(channel.Keys, [&](const ChannelKey& key) { return keys.contains({ channel.Name, key.At }); });
		}

		TidyChannelClip(change.Clip);
		return change;
	}

	ClipChange MoveKeys(const ChannelClip& clip, const ChannelRig& rig, const KeySet& keys, float by)
	{
		ClipChange change{ clip, {} };
		const float last = GetLastTime(clip, rig);

		for (const KeyRef& key : keys)
		{
			by = std::clamp(by, -key.At, std::max(last - key.At, 0.0f));
		}

		for (ClipChannel& channel : change.Clip.Channels)
		{
			std::vector<ChannelKey> taken;
			std::erase_if(channel.Keys,
				[&](const ChannelKey& key)
				{
					if (!keys.contains({ channel.Name, key.At }))
					{
						return false;
					}

					taken.push_back(key);
					return true;
				});

			for (ChannelKey key : taken)
			{
				key.At = TidyTime(key.At + by);
				std::erase_if(channel.Keys, [&](const ChannelKey& other) { return other.At == key.At; });
				channel.Keys.push_back(key);
				change.Chosen.insert({ channel.Name, key.At });
			}
		}

		TidyChannelClip(change.Clip);
		return change;
	}

	CopiedKeys CopyKeys(const ChannelClip& clip, const KeySet& keys)
	{
		CopiedKeys copied;
		float first = 1.0e9f;

		for (const KeyRef& key : FindKeys(clip, keys))
		{
			first = std::min(first, key.At);
		}

		for (const ClipChannel& channel : clip.Channels)
		{
			for (ChannelKey key : channel.Keys)
			{
				if (keys.contains({ channel.Name, key.At }))
				{
					key.At -= first;
					copied.emplace_back(channel.Name, key);
				}
			}
		}

		return copied;
	}

	ClipChange PasteKeys(const ChannelClip& clip, const ChannelRig& rig, const CopiedKeys& keys, float at, const std::string& into)
	{
		ClipChange change{ clip, {} };
		const float last = GetLastTime(clip, rig);
		const std::vector<float> times = clip.GetTimes();
		std::map<std::string, std::vector<ChannelKey>> pasted;

		for (const auto& [name, key] : keys)
		{
			ChannelKey placed = key;
			placed.At = TidyTime(at + key.At);

			// On the clip's own times where it is as good as there, not a jump beside them.
			for (const float time : times)
			{
				placed.At = std::abs(time - placed.At) < 0.002f ? time : placed.At;
			}

			placed.At <= last + 1.0e-4f ? pasted[name].push_back(placed) : void(++change.LeftOut);
		}

		const std::set<std::string> from = [&]
		{
			std::set<std::string> names;

			for (const auto& [name, key] : keys)
			{
				names.insert(name);
			}

			return names;
		}();

		for (const auto& [name, placed] : pasted)
		{
			const std::string& channel = into.empty() || from.size() != 1 ? name : into;
			const ClipChannel* was = clip.Find(channel);
			const bool still = !was || was->Keys.size() < 2;

			for (const ChannelKey& key : placed)
			{
				SetChannelKey(change.Clip, rig, channel, key.At, key.Value);
				ClipChannel& target = *change.Clip.Find(channel);
				std::find_if(target.Keys.begin(), target.Keys.end(), [&](const ChannelKey& one) { return one.At == key.At; })->Ease = key.Ease;
				change.Chosen.insert({ channel, key.At });
			}

			// A channel that stood still got keys at the clip's other times. Those within what was pasted would bend it.
			if (still)
			{
				const auto [first, end] = std::minmax_element(placed.begin(), placed.end(), [](const ChannelKey& a, const ChannelKey& b) { return a.At < b.At; });
				std::erase_if(change.Clip.Find(channel)->Keys,
					[&](const ChannelKey& key) { return key.At > first->At && key.At < end->At && !change.Chosen.contains({ channel, key.At }); });
			}
		}

		return change;
	}

	CopiedPose CopyPose(const ChannelClip& clip, const ChannelRig& rig, float at)
	{
		CopiedPose pose;

		for (const RigChannel& channel : rig.Channels)
		{
			pose[channel.Name] = SampleRig(clip, channel, at);
		}

		return pose;
	}

	ChannelClip PastePose(const ChannelClip& clip, const ChannelRig& rig, const CopiedPose& pose, float at, bool mirrored)
	{
		ChannelClip held;

		for (const auto& [name, value] : pose)
		{
			held.Channels.push_back({ name, { { 0.0f, value } } });
		}

		held = mirrored ? MirrorClip(held, rig) : held;
		ChannelClip next = clip;

		for (const RigChannel& channel : rig.Channels)
		{
			const ClipChannel* value = held.Find(channel.Name);

			if (value && std::abs(value->Keys.front().Value - SampleRig(clip, channel, at)) > 1.0e-4f)
			{
				SetChannelKey(next, rig, channel.Name, at, TidyValue(channel, value->Keys.front().Value));
			}
		}

		return next;
	}

	void ChangeEvent(ChannelClip& clip, std::vector<std::size_t>& rows, std::size_t row, ClipEvent event)
	{
		if (rows.size() != clip.Events.size())
		{
			rows.resize(clip.Events.size());
			std::iota(rows.begin(), rows.end(), std::size_t{ 0 });
		}

		event.At = TidyTime(event.At);
		clip.Events.at(rows.at(row)) = std::move(event);
		std::vector<std::size_t> order(clip.Events.size());
		std::iota(order.begin(), order.end(), std::size_t{ 0 });
		std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return clip.Events[a].At < clip.Events[b].At; });

		for (std::size_t& place : rows)
		{
			place = static_cast<std::size_t>(std::find(order.begin(), order.end(), place) - order.begin());
		}

		TidyChannelClip(clip);
	}

} // namespace SwimEditor
