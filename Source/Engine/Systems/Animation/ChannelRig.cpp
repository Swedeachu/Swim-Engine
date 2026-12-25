#include "Engine/Systems/Animation/ChannelRig.h"

#include <algorithm>

namespace Swim::Animation
{

	const RigChannel* ChannelRig::Find(std::string_view channel) const
	{
		const auto found = std::find_if(Channels.begin(), Channels.end(), [channel](const RigChannel& one) { return one.Name == channel; });
		return found == Channels.end() ? nullptr : &*found;
	}

	std::vector<std::string> ChannelRig::GetGroups() const
	{
		std::vector<std::string> groups;

		for (const RigChannel& channel : Channels)
		{
			if (std::find(groups.begin(), groups.end(), channel.Group) == groups.end())
			{
				groups.push_back(channel.Group);
			}
		}

		return groups;
	}

	ChannelRig GuessRig(const ChannelClip& clip)
	{
		ChannelRig rig;

		for (const ClipChannel& channel : clip.Channels)
		{
			RigChannel one;
			one.Name = channel.Name;
			const auto space = channel.Name.rfind(' ');
			one.Group = space == std::string::npos ? "Channels" : channel.Name.substr(0, space);
			one.Label = space == std::string::npos ? channel.Name : channel.Name.substr(space + 1);
			float least = channel.Keys.front().Value;
			float most = least;

			for (const ChannelKey& key : channel.Keys)
			{
				least = std::min(least, key.Value);
				most = std::max(most, key.Value);
			}

			const float room = std::max(most - least, 1.0f);
			one.Least = least - room;
			one.Most = most + room;
			one.Step = room / 100.0f;

			for (const auto& [side, other] : { std::pair{ "Left", "Right" }, std::pair{ "Right", "Left" } })
			{
				if (const auto at = channel.Name.find(side); at != std::string::npos)
				{
					std::string name = channel.Name;
					name.replace(at, std::string_view(side).size(), other);
					one.Mirror = clip.Find(name) ? name : std::string();
					break;
				}
			}

			rig.Channels.push_back(std::move(one));
		}

		std::stable_sort(rig.Channels.begin(), rig.Channels.end(), [](const RigChannel& a, const RigChannel& b) { return a.Group < b.Group; });

		for (const auto& [name, value] : clip.Settings)
		{
			rig.Settings.push_back({ name, value, {}, {} });
		}

		return rig;
	}

	float SampleRig(const ChannelClip& clip, const RigChannel& channel, float at)
	{
		const ClipChannel* found = clip.Find(channel.Name);
		return found ? SampleChannel(*found, at, clip.Loop > 0.0f, std::find(clip.Turning.begin(), clip.Turning.end(), channel.Name) != clip.Turning.end()) : channel.Rest;
	}

	void SetChannelKey(ChannelClip& clip, const ChannelRig& rig, std::string_view channel, float at, float value)
	{
		ClipChannel* found = clip.Find(channel);

		if (!found)
		{
			ClipChannel made{ std::string(channel), {} };
			const RigChannel* known = rig.Find(channel);
			const float rest = known ? known->Rest : 0.0f;

			// It is at rest at every other key there is, not `value` all along.
			for (const float time : clip.GetTimes())
			{
				made.Keys.push_back({ time, rest });
			}

			clip.Channels.push_back(std::move(made));
			found = &clip.Channels.back();
		}

		// One number for all the time becomes keys once two times differ.
		if (found->Keys.size() == 1 && found->Keys.front().At != at)
		{
			const float was = found->Keys.front().Value;
			found->Keys.clear();

			for (const float time : clip.GetTimes())
			{
				found->Keys.push_back({ time, was });
			}

			if (found->Keys.empty())
			{
				found->Keys.push_back({ 0.0f, was });
			}
		}

		const auto key = std::find_if(found->Keys.begin(), found->Keys.end(), [at](const ChannelKey& one) { return one.At == at; });

		if (key != found->Keys.end())
		{
			key->Value = value;
		}
		else
		{
			found->Keys.push_back({ at, value });
		}

		TidyChannelClip(clip);
	}

	ChannelClip MirrorClip(const ChannelClip& clip, const ChannelRig& rig)
	{
		ChannelClip out = clip;

		const auto other = [&rig](const std::string& name) -> std::string
		{
			const RigChannel* known = rig.Find(name);
			return known && !known->Mirror.empty() ? known->Mirror : name;
		};

		for (ClipChannel& channel : out.Channels)
		{
			const RigChannel* known = rig.Find(channel.Name);

			if (known && known->Flips)
			{
				for (ChannelKey& key : channel.Keys)
				{
					key.Value = key.Value == 0.0f ? 0.0f : -key.Value;
				}
			}

			channel.Name = other(channel.Name);
		}

		for (std::string& name : out.Turning)
		{
			name = other(name);
		}

		TidyChannelClip(out);
		return out;
	}

} // namespace Swim::Animation
