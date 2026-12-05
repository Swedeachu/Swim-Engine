#include "Engine/Systems/Replay/EditAudioEffects.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace Swim::Replay
{

	using Tooling::Json;

	Json ToJson(const Engine::AudioEffectSpec& spec)
	{
		Json j = Json::MakeObject();
		j["id"] = spec.Id;
		j["name"] = spec.Name;
		j["folder"] = "Audio Effects/" + spec.Category;
		j["category"] = spec.Category;
		j["description"] = spec.Description;
		Json params = Json::MakeArray();

		for (const auto& p : spec.Params)
		{
			Json pj = Json::MakeObject();
			pj["id"] = p.Id;
			pj["name"] = p.Name;
			pj["kind"] = p.Integer ? "integer" : "number";
			pj["default"] = p.Default;
			pj["min"] = p.Min;
			pj["max"] = p.Max;

			if (!p.Unit.empty())
			{
				pj["unit"] = p.Unit;
			}

			params.Push(std::move(pj));
		}

		j["params"] = std::move(params);
		return j;
	}

	ClipEffect& AddAudioEffect(std::vector<ClipEffect>& stack, std::string_view effect, std::optional<std::size_t> index)
	{
		if (!Engine::FindAudioEffect(effect))
		{
			throw std::invalid_argument("unknown audio effect " + std::string(effect));
		}

		std::string id;

		for (int n = 1;; ++n)
		{
			id = "afx" + std::to_string(n);

			if (std::none_of(stack.begin(), stack.end(),
					[&](const ClipEffect& e)
					{
						return e.Id == id;
					}))
			{
				break;
			}
		}

		ClipEffect added;
		added.Id = id;
		added.Effect = std::string(effect);
		const std::size_t at = std::min(index.value_or(stack.size()), stack.size());
		return *stack.insert(stack.begin() + static_cast<std::ptrdiff_t>(at), std::move(added));
	}

	ClipEffect& FindAudioEffectInstance(std::vector<ClipEffect>& stack, std::string_view instance)
	{
		for (ClipEffect& e : stack)
		{
			if (e.Id == instance)
			{
				return e;
			}
		}

		throw std::invalid_argument("no effect instance " + std::string(instance));
	}

	void RemoveAudioEffect(std::vector<ClipEffect>& stack, std::string_view instance)
	{
		FindAudioEffectInstance(stack, instance);
		std::erase_if(stack,
			[&](const ClipEffect& e)
			{
				return e.Id == instance;
			});
	}

	void KeyAudioEffect(std::vector<ClipEffect>& stack, std::string_view instance, std::string_view param, double time, float value,
		EaseSpec ease, bool constant)
	{
		ClipEffect& effect = FindAudioEffectInstance(stack, instance);
		const auto* spec = Engine::FindAudioEffect(effect.Effect);
		const int index = spec ? spec->FindParam(param) : -1;

		if (index < 0)
		{
			throw std::invalid_argument(effect.Effect + " has no parameter " + std::string(param));
		}

		if (!std::isfinite(value))
		{
			throw std::invalid_argument(std::string(param) + " is a number");
		}

		const auto& p = spec->Params[static_cast<std::size_t>(index)];
		Track<float>& track = effect.Numbers[p.Id];

		if (constant)
		{
			track = {};
		}

		track.Set(constant ? 0.0 : time, std::clamp(value, p.Min, p.Max), ease);
	}

	std::vector<AudioEffectKeys> AudioEffectKeysOf(const std::vector<ClipEffect>& stack)
	{
		std::vector<AudioEffectKeys> keys;

		for (const ClipEffect& e : stack)
		{
			if (Engine::FindAudioEffect(e.Effect))
			{
				keys.push_back({ e.Effect, e.Enabled, e.Numbers });
			}
		}

		return keys;
	}

	std::map<std::string, std::vector<AudioEffectKeys>> SequenceAudioBuses(const EditSequence& sequence)
	{
		std::map<std::string, std::vector<AudioEffectKeys>> buses;

		for (const EditTrack& track : sequence.Tracks)
		{
			if (track.Kind == TrackKind::Audio && !track.Effects.empty())
			{
				buses[track.Id] = AudioEffectKeysOf(track.Effects);
			}
		}

		return buses;
	}

} // namespace Swim::Replay
