#include "Engine/Systems/Replay/ReplayTools.h"
#include "Engine/Systems/Replay/ReplayToolsInternal.h"

#include <algorithm>
#include <cmath>

// Sequence editing tools: items, undo/redo, audio clips and effect tracks. Each change is one
// undo step of the sequence.
namespace Swim::Replay::Internal
{

	std::size_t RequireSequenceItem(SequencePlayer& s, const Json& args)
	{
		const auto& items = s.GetSequence().Items;

		if (args.Contains("name"))
		{
			const auto found = std::find_if(items.begin(), items.end(),
				[&](const SequenceItem& item)
				{
					return item.Name == args["name"].AsString();
				});

			if (found == items.end())
			{
				throw ToolError("no sequence item named '" + args["name"].AsString() + "'");
			}

			return static_cast<std::size_t>(found - items.begin());
		}

		const std::int64_t index = args["index"].AsInt(-1);

		if (index < 0 || static_cast<std::size_t>(index) >= items.size())
		{
			throw ToolError("give name or a valid index (0.." + std::to_string(items.size()) + ")");
		}

		return static_cast<std::size_t>(index);
	}

	namespace
	{

		struct SequenceToolContext
		{
			SequencePlayer* Sequence = nullptr;
			ReplayToolsDesc Desc;
		};

		std::filesystem::path ResolveIn(const ReplayToolsDesc& desc, const std::string& path)
		{
			const std::filesystem::path f(path);
			return f.is_relative() && !desc.Root.empty() ? desc.Root / f : f;
		}

		std::size_t FindClip(SequencePlayer& s, const Json& args)
		{
			const auto& clips = s.GetSequence().Audio;

			if (args.Contains("name"))
			{
				for (std::size_t i = 0; i < clips.size(); ++i)
				{
					if (clips[i].Name == args["name"].AsString())
					{
						return i;
					}
				}

				throw ToolError("no audio clip named '" + args["name"].AsString() + "'");
			}

			const std::int64_t index = args["index"].AsInt(-1);

			if (index < 0 || static_cast<std::size_t>(index) >= clips.size())
			{
				throw ToolError("give name or a valid index (0.." + std::to_string(clips.size()) + ")");
			}

			return static_cast<std::size_t>(index);
		}

		double FiniteArg(const Json& args, const char* field, double fallback)
		{
			const double value = args[field].AsNumber(fallback);

			if (!std::isfinite(value))
			{
				throw ToolError(std::string(field) + " must be finite");
			}

			return value;
		}

		// Gain from "gain" (linear) or "gainDb" (decibels).
		float ReadGain(const Json& args, float fallback)
		{
			if (args.Contains("gainDb"))
			{
				return static_cast<float>(std::pow(10.0, FiniteArg(args, "gainDb", 0.0) / 20.0));
			}

			const double gain = FiniteArg(args, "gain", fallback);

			if (gain < 0.0)
			{
				throw ToolError("gain must be zero or more");
			}

			return static_cast<float>(gain);
		}

		void ReadClip(const Json& args, AudioClip& clip)
		{
			clip.Name = args["newName"].AsString(
				args.Contains("path") && clip.Name.empty() ? std::filesystem::path(args["path"].AsString()).stem().string() : clip.Name);
			clip.Path = args["path"].AsString(clip.Path);
			clip.Start = FiniteArg(args, "start", clip.Start);
			clip.FileOffset = std::max(FiniteArg(args, "fileOffset", clip.FileOffset), 0.0);
			clip.Length = FiniteArg(args, "length", clip.Length);
			clip.Gain = ReadGain(args, clip.Gain);
			clip.FadeIn = std::max(FiniteArg(args, "fadeIn", clip.FadeIn), 0.0);
			clip.FadeOut = std::max(FiniteArg(args, "fadeOut", clip.FadeOut), 0.0);
			clip.Muted = args["muted"].AsBool(clip.Muted);

			if (clip.Path.empty())
			{
				throw ToolError("path is empty");
			}
		}

		Json ClipJson(const SequenceToolContext& c, const AudioClip& clip, std::size_t index)
		{
			ReplaySequence one;
			one.Audio.push_back(clip);
			Json j = one.ToJson()["audio"][std::size_t{ 0 }];
			j["index"] = static_cast<std::uint64_t>(index);
			const double duration = c.Desc.ProbeAudio ? c.Desc.ProbeAudio(ResolveIn(c.Desc, clip.Path)) : 0.0;

			if (duration > 0.0)
			{
				j["fileDuration"] = duration;
			}

			const double end = clip.End(duration);

			if (end < 1.0e29)
			{
				j["end"] = end;
			}

			return j;
		}

		Json GradeJson(const GradeState& g)
		{
			Json j = Json::MakeObject();
			j["lift"] = ToJson(g.Lift);
			j["lift_master"] = g.LiftMaster;
			j["gamma"] = ToJson(g.Gamma);
			j["gamma_master"] = g.GammaMaster;
			j["gain"] = ToJson(g.Gain);
			j["gain_master"] = g.GainMaster;
			j["temperature"] = g.Temperature;
			j["tint"] = g.Tint;
			j["saturation"] = g.Saturation;
			j["vibrance"] = g.Vibrance;
			j["contrast"] = g.Contrast;
			j["pivot"] = g.Pivot;
			j["shadow_tint"] = ToJson(g.ShadowTint);
			j["mid_tint"] = ToJson(g.MidTint);
			j["highlight_tint"] = ToJson(g.HighlightTint);
			j["shoulder"] = g.Shoulder;
			j["lut_blend"] = g.LutBlend;
			j["grain"] = g.Grain;
			j["sharpen"] = g.Sharpen;
			return j;
		}

		Json EffectJson(const EffectState& e)
		{
			Json j = Json::MakeObject();
			j["blur"] = e.Blur;
			j["motion_blur"] = e.MotionBlur;
			j["motion_angle"] = e.MotionBlurAngle;
			j["zoom_blur"] = e.ZoomBlur;
			j["zoom_x"] = e.ZoomCenter[0];
			j["zoom_y"] = e.ZoomCenter[1];
			j["exposure"] = e.Exposure;
			j["flash"] = e.Flash;
			j["flash_color"] = ToJson(e.FlashColor);
			j["fade"] = e.Fade;
			j["fade_color"] = ToJson(e.FadeColor);
			j["vignette"] = e.Vignette;
			j["letterbox"] = e.Letterbox;
			j["letterbox_aspect"] = e.LetterboxAspect;
			j["chromatic"] = e.ChromaticAberration;

			if (e.Glow > 0.0f)
			{
				j["glow"] = e.Glow;
			}

			if (e.Flare > 0.0f)
			{
				j["flare"] = e.Flare;
			}

			if (!e.Grade.IsNeutral())
			{
				j["grade"] = GradeJson(e.Grade);
			}

			return j;
		}

		// A grade preset: its channel values (every other grade channel is neutral).
		struct GradeValue
		{
			const char* Channel;
			Vec3 Value; // Float channels use [0].
		};

		const std::vector<std::string>& GradePresetNames()
		{
			static const std::vector<std::string> names{ "neutral", "teal_orange", "warm", "cool", "punchy", "bleach", "noir", "filmic",
				"dream" };
			return names;
		}

		std::vector<GradeValue> GradePreset(const std::string& name)
		{
			const auto f = [](const char* channel, float v)
			{
				return GradeValue{ channel, Vec3{ v, v, v } };
			};
			const auto c = [](const char* channel, float r, float g, float b)
			{
				return GradeValue{ channel, Vec3{ r, g, b } };
			};

			if (name == "neutral")
			{
				return {};
			}

			if (name == "teal_orange")
			{
				return { c("shadow_tint", 0.0f, 0.015f, 0.03f), c("highlight_tint", 0.04f, 0.015f, -0.01f), f("saturation", 1.1f),
					f("contrast", 1.1f), f("shoulder", 0.2f) };
			}

			if (name == "warm")
			{
				return { f("temperature", 25.0f), f("tint", 5.0f), c("gain", 1.03f, 1.0f, 0.96f) };
			}

			if (name == "cool")
			{
				return { f("temperature", -25.0f), c("shadow_tint", 0.0f, 0.005f, 0.02f) };
			}

			if (name == "punchy")
			{
				return { f("contrast", 1.25f), f("vibrance", 0.35f), f("saturation", 1.05f), f("shoulder", 0.25f), f("sharpen", 0.25f) };
			}

			if (name == "bleach")
			{
				return { f("saturation", 0.55f), f("contrast", 1.3f), f("lift_master", 0.02f), f("shoulder", 0.3f) };
			}

			if (name == "noir")
			{
				return { f("saturation", 0.0f), f("contrast", 1.35f), f("grain", 0.3f), f("shoulder", 0.3f) };
			}

			if (name == "filmic")
			{
				return { f("lift_master", 0.015f), f("shoulder", 0.35f), f("grain", 0.15f), f("saturation", 0.95f), f("contrast", 1.05f) };
			}

			if (name == "dream")
			{
				return { c("lift", 0.03f, 0.03f, 0.03f), f("gamma_master", 1.1f), f("saturation", 0.9f),
					c("highlight_tint", 0.02f, 0.01f, 0.03f), f("shoulder", 0.4f) };
			}

			throw ToolError("unknown grade preset '" + name + "'");
		}

		// A grade channel's neutral value.
		Vec3 GradeNeutral(const std::string& channel)
		{
			const GradeState neutral;
			const std::map<std::string, Vec3> values{ { "lift", neutral.Lift }, { "gamma", neutral.Gamma }, { "gain", neutral.Gain },
				{ "shadow_tint", neutral.ShadowTint }, { "mid_tint", neutral.MidTint }, { "highlight_tint", neutral.HighlightTint },
				{ "gamma_master", Vec3{ 1.0f, 1.0f, 1.0f } }, { "gain_master", Vec3{ 1.0f, 1.0f, 1.0f } },
				{ "saturation", Vec3{ 1.0f, 1.0f, 1.0f } }, { "contrast", Vec3{ 1.0f, 1.0f, 1.0f } },
				{ "pivot", Vec3{ 0.18f, 0.18f, 0.18f } } };
			const auto found = values.find(channel);
			return found == values.end() ? Vec3{ 0.0f, 0.0f, 0.0f } : found->second;
		}

		// One key (or a list of keys) on an effect channel.
		void KeyChannel(EffectTracks& effects, const std::string& channel, double time, const Json& value, EaseSpec ease)
		{
			if (!std::isfinite(time))
			{
				throw ToolError("time must be finite");
			}

			if (EffectTracks::IsFloatChannel(channel))
			{
				const double v = value.AsNumber(std::nan(""));

				if (!std::isfinite(v))
				{
					throw ToolError("'" + channel + "' takes a number");
				}

				effects.Floats[channel].Set(time, static_cast<float>(v), ease);
			}
			else if (EffectTracks::IsColorChannel(channel))
			{
				if (!value.IsArray() || value.Size() != 3)
				{
					throw ToolError("'" + channel + "' takes [r, g, b]");
				}

				effects.Colors[channel].Set(time, Vec3FromJson(value), ease);
			}
			else
			{
				throw ToolError("unknown effect channel '" + channel + "'");
			}
		}

		// A number, or [r, g, b] for colour channels (no type, so both validate).
		Json ValueSchema(std::string_view description)
		{
			Json schema = Json::MakeObject();
			schema["description"] = description;
			return schema;
		}

		Json ChannelSchema()
		{
			std::vector<std::string> names = EffectTracks::FloatChannels();
			const auto& colors = EffectTracks::ColorChannels();
			names.insert(names.end(), colors.begin(), colors.end());
			return Schema::Enum(std::move(names), "Effect channel.");
		}

		std::size_t ClearRange(EffectTracks& effects, const std::string& channel, double from, double to)
		{
			std::size_t removed = 0;
			const auto clear = [&](auto& tracks)
			{
				for (auto it = tracks.begin(); it != tracks.end();)
				{
					if (!channel.empty() && it->first != channel)
					{
						++it;
						continue;
					}

					auto& keys = it->second.Keys;
					const auto before = keys.size();
					std::erase_if(keys,
						[&](const auto& key)
						{
							return key.Time >= from && key.Time <= to;
						});
					removed += before - keys.size();
					it = keys.empty() ? tracks.erase(it) : std::next(it);
				}
			};
			clear(effects.Floats);
			clear(effects.Colors);
			return removed;
		}

		// Keys a preset on the effect tracks around time (seconds; amounts at their peak).
		void KeyPreset(EffectTracks& e, const std::string& preset, double time, double duration, float strength, float angle,
			const std::optional<Vec3>& color)
		{
			const double half = std::max(duration, 1.0e-3) * 0.5;
			const auto pulse = [&](const char* channel, float peak)
			{
				e.Floats[channel].Set(time - half, 0.0f, Ease::In);
				e.Floats[channel].Set(time, peak, Ease::Out);
				e.Floats[channel].Set(time + half, 0.0f, Ease::Linear);
			};

			if (preset == "whip_pan")
			{
				e.Floats["motion_angle"].Set(time, angle, Ease::Step);
				pulse("motion_blur", strength > 0.0f ? strength : 160.0f);
			}
			else if (preset == "zoom_blur")
			{
				pulse("zoom_blur", strength > 0.0f ? strength : 0.4f);
			}
			else if (preset == "flash")
			{
				e.Colors["flash_color"].Set(time, color.value_or(Vec3{ 1.0f, 1.0f, 1.0f }), Ease::Step);
				e.Floats["flash"].Set(time - std::min(half, 0.05), 0.0f, Ease::In);
				e.Floats["flash"].Set(time, strength > 0.0f ? strength : 1.0f, Ease::Out);
				e.Floats["flash"].Set(time + 2.0 * half, 0.0f, Ease::Linear);
			}
			else if (preset == "dip")
			{
				e.Colors["fade_color"].Set(time, color.value_or(Vec3{ 0.0f, 0.0f, 0.0f }), Ease::Step);
				pulse("fade", strength > 0.0f ? strength : 1.0f);
			}
			else if (preset == "swell")
			{
				// Builds into time, then snaps off on it (a drop): blur and exposure rise over duration.
				const double from = time - std::max(duration, 1.0e-3);
				e.Floats["blur"].Set(from, 0.0f, Ease::In);
				e.Floats["blur"].Set(time - 1.0e-3, strength > 0.0f ? std::min(strength, 1.0f) : 0.35f, Ease::Step);
				e.Floats["blur"].Set(time, 0.0f, Ease::Step);
				e.Floats["exposure"].Set(from, 0.0f, Ease::In);
				e.Floats["exposure"].Set(time - 1.0e-3, 1.0f, Ease::Step);
				e.Floats["exposure"].Set(time, 0.0f, Ease::Step);
			}
			else if (preset == "fade_in" || preset == "fade_out")
			{
				const bool in = preset == "fade_in";
				e.Colors["fade_color"].Set(time, color.value_or(Vec3{ 0.0f, 0.0f, 0.0f }), Ease::Step);
				e.Floats["fade"].Set(time, in ? 1.0f : 0.0f, Ease::Smooth);
				e.Floats["fade"].Set(time + std::max(duration, 1.0e-3), in ? 0.0f : 1.0f, Ease::Linear);
			}
			else if (preset == "letterbox_in" || preset == "letterbox_out")
			{
				const bool in = preset == "letterbox_in";
				e.Floats["letterbox"].Set(time, in ? 0.0f : 1.0f, Ease::Smooth);
				e.Floats["letterbox"].Set(time + std::max(duration, 1.0e-3), in ? 1.0f : 0.0f, Ease::Linear);
			}
			else
			{
				throw ToolError("preset must be whip_pan, zoom_blur, flash, dip, swell, fade_in, fade_out, letterbox_in or letterbox_out");
			}
		}

	} // namespace

	void RegisterSequenceEditTools(Tooling::ToolServer& server, SequencePlayer& sequence, const ReplayToolsDesc& desc)
	{
		auto c = std::make_shared<SequenceToolContext>();
		c->Sequence = &sequence;
		c->Desc = desc;
		const std::string p = desc.Prefix;
		const auto add = [&](std::string name, std::string description, Json schema, std::function<Json(const Json&)> handler)
		{
			server.Register({ p + name, std::move(description), std::move(schema), std::move(handler) });
		};
		// One undo step, then the players and the view follow.
		const auto edit = [c](const std::function<void(ReplaySequence&)>& change, bool items)
		{
			ReplaySequence& s = c->Sequence->GetSequence();
			s.Checkpoint();

			try
			{
				change(s);
			}
			catch (...)
			{
				s.Revert(); // Leave nothing half-done, and no extra history.
				throw;
			}

			if (items)
			{
				c->Sequence->Changed();
			}

			c->Sequence->Seek(c->Sequence->GetTime());
		};
		const auto status = [c]()
		{
			SequencePlayer& s = *c->Sequence;
			Json r = Json::MakeObject();
			r["time"] = s.GetTime();
			r["length"] = s.GetLength();
			r["playing"] = s.IsPlaying();
			r["canUndo"] = s.GetSequence().CanUndo();
			r["canRedo"] = s.GetSequence().CanRedo();
			return r;
		};

		// ---- Items and history ----------------------------------------------------------------

		add("sequence.set_item", "Changes a sequence item: its recording, project, name, and in/out on its own timeline.",
			Schema::Object({ { "index", Schema::Integer("Item index.") }, { "name", Schema::String("Item name.") },
				{ "newName", Schema::String("New name.") }, { "recording", Schema::String("Recording file.") },
				{ "project", Schema::String("Project file (empty: none).") }, { "in", Schema::Number("Item timeline start.") },
				{ "out", Schema::Number("Item timeline end (below in: its end).") } }),
			[c, edit, status](const Json& args)
			{
				const std::size_t index = RequireSequenceItem(*c->Sequence, args);
				edit(
					[&](ReplaySequence& s)
					{
						SequenceItem& item = s.Items[index];
						item.Name = args["newName"].AsString(item.Name);
						item.Recording = args["recording"].AsString(item.Recording);
						item.Project = args["project"].AsString(item.Project);
						item.In = std::max(FiniteArg(args, "in", item.In), 0.0);
						item.Out = FiniteArg(args, "out", item.Out);

						if (item.Recording.empty())
						{
							throw ToolError("recording is empty");
						}
					},
					true);
				Json r = status();
				r["index"] = static_cast<std::uint64_t>(index);
				return r;
			});

		add("sequence.undo", "Undoes the last sequence change (items, transitions, audio clips, effect keys).", Schema::Object(),
			[c, status](const Json&)
			{
				const bool done = c->Sequence->GetSequence().Undo();
				c->Sequence->Changed();
				c->Sequence->Seek(c->Sequence->GetTime());
				Json r = status();
				r["undone"] = done;
				return r;
			});

		add("sequence.redo", "Redoes the last undone sequence change.", Schema::Object(),
			[c, status](const Json&)
			{
				const bool done = c->Sequence->GetSequence().Redo();
				c->Sequence->Changed();
				c->Sequence->Seek(c->Sequence->GetTime());
				Json r = status();
				r["redone"] = done;
				return r;
			});

		// ---- Audio clips ------------------------------------------------------------------------

		const Json clipFields = Schema::Object(
			{ { "index", Schema::Integer("Clip index (audio.set, audio.remove).") }, { "name", Schema::String("Clip name.") },
				{ "newName", Schema::String("New clip name.") }, { "path", Schema::String("Audio file (mp3, wav, flac, ogg).") },
				{ "start", Schema::Number("Sequence seconds where the clip starts.") },
				{ "fileOffset", Schema::Number("File seconds heard at start (skip into the song).") },
				{ "length", Schema::Number("Clip seconds (below 0: to the end of the file).") },
				{ "gain", Schema::Number("Linear gain (1 = as recorded).") },
				{ "gainDb", Schema::Number("Gain in decibels (instead of gain).") }, { "fadeIn", Schema::Number("Fade-in seconds.") },
				{ "fadeOut", Schema::Number("Fade-out seconds (before the clip end).") }, { "muted", Schema::Boolean("Muted.") } });

		add("audio.add",
			"Adds an audio clip to the sequence timeline: file second fileOffset plays at sequence second start, for length "
			"seconds, with gain and fades. Playback follows the sequence (play, pause, seek, scrub) sample-accurately.",
			clipFields,
			[c, edit](const Json& args)
			{
				AudioClip clip;
				ReadClip(args, clip);
				std::size_t index = 0;
				edit(
					[&](ReplaySequence& s)
					{
						index = s.Audio.size();
						s.Audio.push_back(clip);
					},
					false);
				return ClipJson(*c, c->Sequence->GetSequence().Audio[index], index);
			});

		add("audio.set", "Changes an audio clip (any of path, start, fileOffset, length, gain/gainDb, fades, muted, newName).", clipFields,
			[c, edit](const Json& args)
			{
				const std::size_t index = FindClip(*c->Sequence, args);
				edit(
					[&](ReplaySequence& s)
					{
						ReadClip(args, s.Audio[index]);
					},
					false);
				return ClipJson(*c, c->Sequence->GetSequence().Audio[index], index);
			});

		add("audio.remove", "Removes an audio clip by index or name.",
			Schema::Object({ { "index", Schema::Integer("Clip index.") }, { "name", Schema::String("Clip name.") } }),
			[c, edit, status](const Json& args)
			{
				const std::size_t index = FindClip(*c->Sequence, args);
				edit(
					[&](ReplaySequence& s)
					{
						s.Audio.erase(s.Audio.begin() + static_cast<std::ptrdiff_t>(index));
					},
					false);
				return status();
			});

		add("audio.list", "The sequence's audio clips with their placement (end, file length when known).", Schema::Object(),
			[c, status](const Json&)
			{
				Json list = Json::MakeArray();
				const auto& clips = c->Sequence->GetSequence().Audio;

				for (std::size_t i = 0; i < clips.size(); ++i)
				{
					list.Push(ClipJson(*c, clips[i], i));
				}

				Json r = status();
				r["clips"] = std::move(list);
				return r;
			});

		add("audio.status", "What the audio is doing now: per clip whether it plays, its file position and its drift from the timeline.",
			Schema::Object(),
			[c, status](const Json&)
			{
				Json r = status();
				r["audio"] = c->Desc.AudioStatus ? c->Desc.AudioStatus() : Json();
				return r;
			});

		// ---- Effect tracks ----------------------------------------------------------------------

		add("effect.key",
			"Keys screen effects on the sequence timeline with easing: blur (0..1), motion_blur (pixels at 1080p) with "
			"motion_angle (degrees), zoom_blur (0..1) at zoom_x/zoom_y, exposure (stops), flash (0..1) with flash_color, fade "
			"(0..1) with fade_color, vignette (0..1), letterbox (0..1) at letterbox_aspect, chromatic (fraction of the width, "
			"subtle: 0.002..0.006). Give channel, time and value, or keys [{channel, t, v, ease}] for several in one step.",
			Schema::Object({ { "channel", ChannelSchema() }, { "time", Schema::Number("Sequence seconds (default: now).") },
				{ "value", ValueSchema("Number, or [r, g, b] for colour channels.") }, { "ease", EaseSchema() },
				{ "keys",
					Schema::ArrayOf(Schema::Object({ { "channel", ChannelSchema() }, { "t", Schema::Number("Sequence seconds.") },
										{ "v", ValueSchema("Value (or [r, g, b]).") }, { "ease", EaseSchema() } }),
						"Several keys.") } }),
			[c, edit](const Json& args)
			{
				std::size_t count = 0;
				edit(
					[&](ReplaySequence& s)
					{
						if (args["keys"].IsArray())
						{
							for (const Json& k : args["keys"].GetArray())
							{
								KeyChannel(
									s.Effects, k["channel"].AsString(), k["t"].AsNumber(c->Sequence->GetTime()), k["v"], ReadEase(k));
								++count;
							}
						}

						if (args.Contains("channel"))
						{
							KeyChannel(s.Effects, args["channel"].AsString(), args["time"].AsNumber(c->Sequence->GetTime()), args["value"],
								ReadEase(args));
							++count;
						}

						if (count == 0)
						{
							throw ToolError("give channel, time and value, or keys");
						}
					},
					false);
				Json r = Json::MakeObject();
				r["keyed"] = static_cast<std::uint64_t>(count);
				r["effects"] = EffectJson(c->Sequence->GetView().Effects);
				return r;
			});

		add("effect.delete_key", "Removes the effect key nearest to time on a channel (within tolerance seconds).",
			Schema::Object({ { "channel", ChannelSchema() }, { "time", Schema::Number("Sequence seconds.") },
							   { "tolerance", Schema::Number("Seconds (default 0.01).") } },
				{ "channel", "time" }),
			[c, edit](const Json& args)
			{
				const std::string channel = args["channel"].AsString();
				const double time = FiniteArg(args, "time", 0.0);
				const double tolerance = std::max(FiniteArg(args, "tolerance", 0.01), 0.0);
				bool removed = false;
				edit(
					[&](ReplaySequence& s)
					{
						if (auto f = s.Effects.Floats.find(channel); f != s.Effects.Floats.end())
						{
							removed = f->second.Remove(time, tolerance);

							if (f->second.Empty())
							{
								s.Effects.Floats.erase(f);
							}
						}
						else if (auto v = s.Effects.Colors.find(channel); v != s.Effects.Colors.end())
						{
							removed = v->second.Remove(time, tolerance);

							if (v->second.Empty())
							{
								s.Effects.Colors.erase(v);
							}
						}

						if (!removed)
						{
							throw ToolError("no key on '" + channel + "' near that time");
						}
					},
					false);
				Json r = Json::MakeObject();
				r["removed"] = removed;
				return r;
			});

		add("effect.clear", "Removes effect keys of a channel (every channel when none is given) within [from, to].",
			Schema::Object({ { "channel", ChannelSchema() }, { "from", Schema::Number("Sequence seconds (default: the start).") },
				{ "to", Schema::Number("Sequence seconds (default: the end).") } }),
			[c, edit](const Json& args)
			{
				const double from = FiniteArg(args, "from", -1.0e30);
				const double to = FiniteArg(args, "to", 1.0e30);
				std::size_t removed = 0;
				edit(
					[&](ReplaySequence& s)
					{
						removed = ClearRange(s.Effects, args["channel"].AsString(), from, to);
					},
					false);
				Json r = Json::MakeObject();
				r["removed"] = static_cast<std::uint64_t>(removed);
				return r;
			});

		add("effect.preset",
			"Keys an effect preset around a time: whip_pan (motion blur pulse at angle), zoom_blur, flash (colour, quick rise then "
			"decay), dip (through colour), swell (blur and exposure build over duration, snapping off at time, e.g. into a drop), "
			"fade_in / fade_out (from / to colour over duration from time), letterbox_in / letterbox_out. For a transition on an "
			"item's cut use sequence.set_transition instead.",
			Schema::Object({ { "preset",
								 Schema::Enum({ "whip_pan", "zoom_blur", "flash", "dip", "swell", "fade_in", "fade_out", "letterbox_in",
												  "letterbox_out" },
									 "Preset.") },
							   { "time", Schema::Number("Sequence seconds (the peak, or the start for fades and letterbox).") },
							   { "duration", Schema::Number("Seconds (default 0.4).") },
							   { "strength", Schema::Number("Peak amount (0: the preset's default).") },
							   { "angle", Schema::Number("whip_pan direction in degrees.") },
							   { "color", Schema::Vector(3, "flash, dip and fade colour (linear RGB).") } },
				{ "preset" }),
			[c, edit](const Json& args)
			{
				const double time = FiniteArg(args, "time", c->Sequence->GetTime());
				const double duration = std::max(FiniteArg(args, "duration", 0.4), 0.0);
				const float strength = static_cast<float>(std::max(FiniteArg(args, "strength", 0.0), 0.0));
				const float angle = static_cast<float>(FiniteArg(args, "angle", 0.0));
				const auto color = ReadVec3(args, "color");
				edit(
					[&](ReplaySequence& s)
					{
						KeyPreset(s.Effects, args["preset"].AsString(), time, duration, strength, angle, color);
					},
					false);
				Json r = Json::MakeObject();
				r["effects"] = EffectJson(c->Sequence->GetView().Effects);
				return r;
			});

		add("effect.list", "The keyed effect channels with their keys.", Schema::Object(),
			[c](const Json&)
			{
				const ReplaySequence& s = c->Sequence->GetSequence();
				Json r = Json::MakeObject();
				Json channels = Json::MakeObject();

				for (const auto& [name, track] : s.Effects.Floats)
				{
					channels[name] = ToJson(track);
				}

				for (const auto& [name, track] : s.Effects.Colors)
				{
					channels[name] = ToJson(track);
				}

				r["channels"] = std::move(channels);
				return r;
			});

		add("effect.sample", "The evaluated screen effects (tracks plus transitions) at sequence times.",
			Schema::Object({ { "time", Schema::Number("Sequence seconds (default: now).") },
				{ "times", Schema::ArrayOf(Schema::Number("Sequence seconds."), "Several times.") } }),
			[c](const Json& args)
			{
				SequencePlayer& s = *c->Sequence;
				std::vector<double> times;

				if (args["times"].IsArray())
				{
					for (const Json& t : args["times"].GetArray())
					{
						times.push_back(t.AsNumber());
					}
				}
				else
				{
					times.push_back(FiniteArg(args, "time", s.GetTime()));
				}

				Json samples = Json::MakeArray();
				const auto& spans = s.GetSpans();

				for (const double t : times)
				{
					const SequenceSample sample = ReplaySequence::Sample(s.GetSequence().Items, spans, t);
					EffectState transitions = TransitionEffects(s.GetSequence().Items, spans, t);
					transitions.Fade = sample.FadeAmount;
					transitions.FadeColor = sample.FadeColor;
					Json j = EffectJson(CombineEffects(s.GetSequence().Effects.Evaluate(t), transitions));
					j["time"] = t;
					j["item"] = sample.Primary;
					samples.Push(std::move(j));
				}

				Json r = Json::MakeObject();
				r["samples"] = std::move(samples);
				return r;
			});

		// ---- Colour grade -----------------------------------------------------------------------

		Json gradeFields = Json::MakeObject();

		for (const std::string& name : EffectTracks::GradeChannels())
		{
			gradeFields[name] = EffectTracks::IsColorChannel(name) ? Schema::Vector(3, "Linear RGB.") : Schema::Number("Value.");
		}

		gradeFields["time"] = Schema::Number("Sequence seconds (default: now).");
		gradeFields["ease"] = EaseSchema();

		add("grade.keyframe",
			"Keys the sequence's colour grade at a time with an ease: any of lift / gamma / gain ([r, g, b]) with lift_master / "
			"gamma_master / gain_master, temperature and tint (-100..100), saturation, vibrance (-1..1), contrast with pivot, "
			"shadow_tint / mid_tint / highlight_tint (linear RGB added, e.g. [0, 0.01, 0.03]), shoulder (highlight roll-off 0..1), "
			"lut_blend (the LUT from grade.load_lut), grain (0..1, subtle 0.1..0.3) and sharpen (0..1). Applied after tone mapping.",
			Schema::Object(gradeFields.GetObject()),
			[c, edit](const Json& args)
			{
				const double time = FiniteArg(args, "time", c->Sequence->GetTime());
				const EaseSpec ease = ReadEase(args);
				std::size_t count = 0;
				edit(
					[&](ReplaySequence& s)
					{
						for (const std::string& name : EffectTracks::GradeChannels())
						{
							if (args.Contains(name))
							{
								KeyChannel(s.Effects, name, time, args[name], ease);
								++count;
							}
						}

						if (count == 0)
						{
							throw ToolError("give at least one grade control");
						}
					},
					false);
				Json r = Json::MakeObject();
				r["keyed"] = static_cast<std::uint64_t>(count);
				r["grade"] = GradeJson(c->Sequence->GetSequence().Effects.Evaluate(time).Grade);
				return r;
			});

		add("grade.preset",
			"Keys a whole grade look at a time (every grade channel, so presets blend into each other over time): neutral, "
			"teal_orange, warm, cool, punchy, bleach, noir, filmic, dream. amount mixes it with neutral.",
			Schema::Object(
				{ { "preset", Schema::Enum(GradePresetNames(), "Look.") }, { "time", Schema::Number("Sequence seconds (default: now).") },
					{ "amount", Schema::Number("0..1 (default 1).") }, { "ease", EaseSchema() } },
				{ "preset" }),
			[c, edit](const Json& args)
			{
				const double time = FiniteArg(args, "time", c->Sequence->GetTime());
				const float amount = static_cast<float>(std::clamp(FiniteArg(args, "amount", 1.0), 0.0, 1.0));
				const EaseSpec ease = ReadEase(args);
				const auto values = GradePreset(args["preset"].AsString());
				edit(
					[&](ReplaySequence& s)
					{
						for (const std::string& name : EffectTracks::GradeChannels())
						{
							if (name == "lut_blend")
							{
								continue; // The LUT is its own choice.
							}

							const Vec3 neutral = GradeNeutral(name);
							Vec3 value = neutral;

							for (const GradeValue& v : values)
							{
								if (name == v.Channel)
								{
									value = v.Value;
								}
							}

							for (int i = 0; i < 3; ++i)
							{
								value[i] = neutral[i] + (value[i] - neutral[i]) * amount;
							}

							if (EffectTracks::IsColorChannel(name))
							{
								s.Effects.Colors[name].Set(time, value, ease);
							}
							else
							{
								s.Effects.Floats[name].Set(time, value[0], ease);
							}
						}
					},
					false);
				Json r = Json::MakeObject();
				r["grade"] = GradeJson(c->Sequence->GetSequence().Effects.Evaluate(time).Grade);
				return r;
			});

		add("grade.list", "The grade channels' keys, the LUT, and the grade now.", Schema::Object(),
			[c](const Json&)
			{
				const ReplaySequence& s = c->Sequence->GetSequence();
				Json channels = Json::MakeObject();

				for (const std::string& name : EffectTracks::GradeChannels())
				{
					if (const auto f = s.Effects.Floats.find(name); f != s.Effects.Floats.end())
					{
						channels[name] = ToJson(f->second);
					}
					else if (const auto v = s.Effects.Colors.find(name); v != s.Effects.Colors.end())
					{
						channels[name] = ToJson(v->second);
					}
				}

				Json r = Json::MakeObject();
				r["channels"] = std::move(channels);
				r["lut"] = s.Lut;
				r["grade"] = GradeJson(s.Effects.Evaluate(c->Sequence->GetTime()).Grade);
				return r;
			});

		add("grade.clear", "Removes grade keys (one channel, or every grade channel) within [from, to].",
			Schema::Object({ { "channel", Schema::Enum(EffectTracks::GradeChannels(), "Grade channel.") },
				{ "from", Schema::Number("Sequence seconds (default: the start).") },
				{ "to", Schema::Number("Sequence seconds (default: the end).") } }),
			[c, edit](const Json& args)
			{
				const double from = FiniteArg(args, "from", -1.0e30);
				const double to = FiniteArg(args, "to", 1.0e30);
				const std::string only = args["channel"].AsString();
				std::size_t removed = 0;
				edit(
					[&](ReplaySequence& s)
					{
						for (const std::string& name : EffectTracks::GradeChannels())
						{
							if (only.empty() || only == name)
							{
								removed += ClearRange(s.Effects, name, from, to);
							}
						}
					},
					false);
				Json r = Json::MakeObject();
				r["removed"] = static_cast<std::uint64_t>(removed);
				return r;
			});

		add("grade.load_lut",
			"Sets the sequence's 3D LUT (.cube, display-encoded in and out; an empty path removes it). blend keys lut_blend at time.",
			Schema::Object({ { "path", Schema::String(".cube file (relative to the root).") }, { "blend", Schema::Number("0..1 at time.") },
							   { "time", Schema::Number("Sequence seconds (default: now).") }, { "ease", EaseSchema() } },
				{ "path" }),
			[c, edit](const Json& args)
			{
				const std::string path = args["path"].AsString();

				if (!path.empty())
				{
					const std::filesystem::path file = ResolveIn(c->Desc, path);
					std::string error;

					if (c->Desc.CheckLut ? !c->Desc.CheckLut(file, error) : !std::filesystem::is_regular_file(file))
					{
						throw ToolError("cannot use LUT " + file.string() + (error.empty() ? "" : ": " + error));
					}
				}

				const double time = FiniteArg(args, "time", c->Sequence->GetTime());
				const EaseSpec ease = ReadEase(args);
				edit(
					[&](ReplaySequence& s)
					{
						s.Lut = path;

						if (args.Contains("blend"))
						{
							s.Effects.Floats["lut_blend"].Set(
								time, static_cast<float>(std::clamp(FiniteArg(args, "blend", 1.0), 0.0, 1.0)), ease);
						}
					},
					false);
				Json r = Json::MakeObject();
				r["lut"] = path;
				return r;
			});

		// ---- Screen-space effects -------------------------------------------------------

		const Json::Object fxPosition{ { "world", Schema::Vector(3, "World position, projected through the frame's camera each frame.") },
			{ "screen", Schema::Vector(2, "Normalized frame point, (0, 0) top left (when no world position).") },
			{ "clock",
				Schema::Enum(
					{ "scene", "edit" }, "Age on the clip's recording time (follows its time remap; default) or on sequence seconds.") },
			{ "time", Schema::Number("Sequence seconds of the spawn (default: now).") },
			{ "strength", Schema::Number("Scales everything the effect does (default 1).") },
			{ "seed", Schema::Integer("Seed (default: from the id).") } };
		// The event the args describe (kind defaults first, then every field given).
		const auto readFx = [c](const Json& args, FxKind kind, std::uint32_t id)
		{
			Json j = Json::Parse(args.Dump());
			j["kind"] = ToString(kind);
			j["id"] = static_cast<std::uint64_t>(id);
			j["time"] = FiniteArg(args, "time", c->Sequence->GetTime());

			if (!args.Contains("seed"))
			{
				j["seed"] = static_cast<std::uint64_t>((id * 0x9E3779B9u) ^ 0x5BD1E995u);
			}

			if (args.Contains("world") && (!args["world"].IsArray() || args["world"].GetArray().size() != 3))
			{
				throw ToolError("world is [x, y, z]");
			}

			if (args.Contains("screen") && (!args["screen"].IsArray() || args["screen"].GetArray().size() != 2))
			{
				throw ToolError("screen is [x, y]");
			}

			try
			{
				return FxEventFromJson(j);
			}
			catch (const std::exception& e)
			{
				throw ToolError(e.what());
			}
		};

		Json::Object spawnSchema = fxPosition;
		spawnSchema["kind"] = Schema::Enum({ "shockwave", "sparks", "impact" }, "What to spawn.");
		spawnSchema["duration"] = Schema::Number("Seconds on its clock.");
		spawnSchema["radius"] = Schema::Number("shockwave: final ring radius, frame heights.");
		spawnSchema["thickness"] = Schema::Number("shockwave: ring width, frame heights.");
		spawnSchema["falloff"] = Schema::Number("shockwave: strength falls by (1 - age)^falloff.");
		spawnSchema["count"] = Schema::Integer("sparks: how many (at most 128).");
		spawnSchema["speed"] = Schema::Number("sparks: frame heights per second.");
		spawnSchema["gravity"] = Schema::Number("sparks: frame heights per second squared, downward.");
		spawnSchema["direction"] = Schema::Number("sparks: degrees, 90 = up the screen.");
		spawnSchema["spread"] = Schema::Number("sparks: degrees around direction.");
		spawnSchema["width"] = Schema::Number("sparks: pixels at 1080p.");
		spawnSchema["colorStart"] = Schema::Vector(3, "sparks: linear RGB at birth.");
		spawnSchema["colorEnd"] = Schema::Vector(3, "sparks: linear RGB at death.");
		spawnSchema["flash"] = Schema::Number("impact: flash 0..1.");
		spawnSchema["flashColor"] = Schema::Vector(3, "impact: linear RGB.");
		spawnSchema["chromatic"] = Schema::Number("impact: peak chromatic aberration (0..0.1).");
		spawnSchema["fovPunch"] = Schema::Number("impact: degrees at the hit (below 0 narrows), springing back.");
		spawnSchema["fovFrequency"] = Schema::Number("impact: spring Hz.");
		spawnSchema["shake"] = Schema::Number("impact: shake rotation amplitude, degrees.");
		spawnSchema["shakePosition"] = Schema::Number("impact: shake position amplitude, metres.");
		spawnSchema["shakeFrequency"] = Schema::Number("impact: shake noise Hz.");
		add("fx.spawn", "Places one screen-space effect (shockwave, sparks or impact) at a world or screen position at an edit time.",
			Schema::Object(spawnSchema, { "kind" }),
			[c, edit, readFx](const Json& args)
			{
				FxKind kind = FxKind::Impact;

				if (!ParseFxKind(args["kind"].AsString(), kind))
				{
					throw ToolError("kind must be shockwave, sparks or impact");
				}

				const FxEvent fx = readFx(args, kind, c->Sequence->GetSequence().NextFxId());
				edit(
					[&](ReplaySequence& s)
					{
						s.Fx.push_back(fx);
					},
					false);
				Json r = Json::MakeObject();
				r["id"] = static_cast<std::uint64_t>(fx.Id);
				r["fx"] = ToJson(fx);
				return r;
			});

		Json::Object presetSchema = fxPosition;
		presetSchema["preset"] = Schema::Enum(
			FxPresetNames(), "impact_small: light hit and a few sparks; impact_big: hit, shockwave and sparks; kill: the strongest.");
		add("fx.preset", "Places a preset group of effects (one undo step) at a world or screen position at an edit time.",
			Schema::Object(presetSchema, { "preset" }),
			[c, edit, readFx](const Json& args)
			{
				const std::vector<FxEvent> group = FxPreset(args["preset"].AsString());

				if (group.empty())
				{
					throw ToolError("preset must be impact_small, impact_big or kill");
				}

				const float scale = static_cast<float>(std::clamp(FiniteArg(args, "strength", 1.0), 0.0, 10.0));
				const double time = FiniteArg(args, "time", c->Sequence->GetTime());
				std::vector<FxEvent> placed;
				std::uint32_t id = c->Sequence->GetSequence().NextFxId();

				for (const FxEvent& preset : group)
				{
					// Position, clock, time and seed from the args; the rest from the preset.
					Json j = ToJson(preset);

					for (const char* field : { "world", "screen", "clock" })
					{
						if (args.Contains(field))
						{
							j[field] = Json::Parse(args[field].Dump());
						}
					}

					if (args.Contains("seed"))
					{
						j["seed"] = static_cast<std::uint64_t>((args["seed"].AsInt(1) + id) & 0xFFFFFFFF);
					}

					j["time"] = time;
					FxEvent fx = readFx(j, preset.Kind, id++);
					fx.Strength = std::min(10.0f, preset.Strength * scale);
					placed.push_back(fx);
				}

				edit(
					[&](ReplaySequence& s)
					{
						s.Fx.insert(s.Fx.end(), placed.begin(), placed.end());
					},
					false);
				Json ids = Json::MakeArray();

				for (const FxEvent& fx : placed)
				{
					ids.Push(static_cast<std::uint64_t>(fx.Id));
				}

				Json r = Json::MakeObject();
				r["ids"] = std::move(ids);
				return r;
			});

		add("fx.list", "The placed effects (all, or those spawned within [from, to]), sorted by time.",
			Schema::Object({ { "from", Schema::Number("Sequence seconds.") }, { "to", Schema::Number("Sequence seconds.") } }),
			[c](const Json& args)
			{
				const double from = FiniteArg(args, "from", -1.0e30);
				const double to = FiniteArg(args, "to", 1.0e30);
				std::vector<FxEvent> events;

				for (const FxEvent& e : c->Sequence->GetSequence().Fx)
				{
					if (e.Time >= from && e.Time <= to)
					{
						events.push_back(e);
					}
				}

				std::stable_sort(events.begin(), events.end(),
					[](const FxEvent& a, const FxEvent& b)
					{
						return a.Time < b.Time;
					});
				Json list = Json::MakeArray();

				for (const FxEvent& e : events)
				{
					list.Push(ToJson(e));
				}

				Json r = Json::MakeObject();
				r["fx"] = std::move(list);
				return r;
			});

		add("fx.remove", "Removes effects by id, by ids, or every one spawned within [from, to].",
			Schema::Object(
				{ { "id", Schema::Integer("Effect id.") }, { "ids", Schema::ArrayOf(Schema::Integer("Effect id."), "Effect ids.") },
					{ "from", Schema::Number("Sequence seconds.") }, { "to", Schema::Number("Sequence seconds.") } }),
			[c, edit](const Json& args)
			{
				std::vector<std::uint32_t> ids;

				if (args.Contains("id"))
				{
					ids.push_back(static_cast<std::uint32_t>(args["id"].AsInt(0)));
				}

				for (const Json& id : args["ids"].GetArray())
				{
					ids.push_back(static_cast<std::uint32_t>(id.AsInt(0)));
				}

				const bool range = args.Contains("from") || args.Contains("to");

				if (ids.empty() && !range)
				{
					throw ToolError("give id, ids, or from / to");
				}

				const double from = FiniteArg(args, "from", -1.0e30);
				const double to = FiniteArg(args, "to", 1.0e30);
				const auto doomed = [&](const FxEvent& e)
				{
					return std::find(ids.begin(), ids.end(), e.Id) != ids.end() || (range && e.Time >= from && e.Time <= to);
				};
				const auto& current = c->Sequence->GetSequence().Fx;
				const auto removed = std::count_if(current.begin(), current.end(), doomed);

				if (removed == 0)
				{
					throw ToolError("no effect matches");
				}

				edit(
					[&](ReplaySequence& s)
					{
						std::erase_if(s.Fx, doomed);
					},
					false);
				Json r = Json::MakeObject();
				r["removed"] = static_cast<std::uint64_t>(removed);
				return r;
			});

		add("fx.sample",
			"The effects live at a sequence time: shockwaves, spark bursts, flash, chromatic pop, field-of-view delta and shake.",
			Schema::Object({ { "time", Schema::Number("Sequence seconds (default: now).") } }),
			[c](const Json& args)
			{
				const double time = FiniteArg(args, "time", c->Sequence->GetTime());
				Json r = ToJson(c->Sequence->SampleFx(time));
				r["time"] = time;
				return r;
			});
	}

} // namespace Swim::Replay::Internal
