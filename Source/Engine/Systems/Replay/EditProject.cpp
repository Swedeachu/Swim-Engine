#include "Engine/Systems/Replay/EditProject.h"

#include "Engine/Systems/Replay/EditCameraPaths.h"

#include "Engine/Systems/Replay/EditTransitions.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace Swim::Replay
{

	using Tooling::Json;

	namespace
	{

		double Finite(double value, double fallback)
		{
			return std::isfinite(value) ? value : fallback;
		}

		float FiniteF(float value, float fallback)
		{
			return std::isfinite(value) ? value : fallback;
		}

		Json TransitionJson(const Transition& t)
		{
			Json j = Json::MakeObject();
			j["kind"] = ToString(t.Kind);
			j["duration"] = t.Duration;

			if (t.Color != Vec3{ 0.0f, 0.0f, 0.0f })
			{
				j["color"] = ToJson(t.Color);
			}

			if (t.Strength > 0.0f)
			{
				j["strength"] = t.Strength;
			}

			if (t.Angle != 0.0f)
			{
				j["angle"] = t.Angle;
			}

			TransitionRegistryToJson(t, j);
			return j;
		}

		Transition TransitionFromJson(const Json& j)
		{
			Transition t;

			if (!j.IsObject())
			{
				return t;
			}

			if (!ParseTransitionKind(j["kind"].AsString("cut"), t.Kind))
			{
				throw std::runtime_error("transition kind must be cut, crossfade, fade, whip_pan, zoom_blur or flash");
			}

			t.Duration = std::clamp(Finite(j["duration"].AsNumber(0.0), 0.0), 0.0, 60.0);
			t.Color = Vec3FromJson(j["color"]);
			t.Strength = std::max(FiniteF(j["strength"].AsFloat(0.0f), 0.0f), 0.0f);
			t.Angle = FiniteF(j["angle"].AsFloat(0.0f), 0.0f);
			TransitionRegistryFromJson(j, t);
			return t;
		}

		Json EffectsJson(const EffectTracks& effects)
		{
			Json j = Json::MakeObject();

			for (const auto& [name, track] : effects.Floats)
			{
				j[name] = ToJson(track);
			}

			for (const auto& [name, track] : effects.Colors)
			{
				j[name] = ToJson(track);
			}

			return j;
		}

		EffectTracks EffectsFromJson(const Json& j)
		{
			EffectTracks effects;

			if (!j.IsObject())
			{
				return effects;
			}

			for (const auto& [name, track] : j.GetObject())
			{
				if (EffectTracks::IsFloatChannel(name))
				{
					effects.Floats[name] = FloatTrackFromJson(track);
				}
				else if (EffectTracks::IsColorChannel(name))
				{
					effects.Colors[name] = Vec3TrackFromJson(track);
				}
				else
				{
					throw std::runtime_error("unknown effect channel '" + name + "'");
				}
			}

			return effects;
		}

		bool ProjectIsEmpty(const ReplayProject& project)
		{
			return project.ToJson() == ReplayProject().ToJson();
		}

		Json ClipJson(const EditClip& c, TrackKind kind)
		{
			Json j = Json::MakeObject();
			j["id"] = static_cast<std::uint64_t>(c.Id);

			if (!c.Name.empty())
			{
				j["name"] = c.Name;
			}

			if (!c.Source.empty())
			{
				j["source"] = c.Source;
			}

			j["start"] = c.Start;
			j["duration"] = c.Duration;
			j["sourceIn"] = c.SourceIn;

			if (c.Speed != 1.0)
			{
				j["speed"] = c.Speed;
			}

			if (c.Freeze)
			{
				j["freeze"] = true;
			}

			if (!c.Enabled)
			{
				j["enabled"] = false;
			}

			if (!c.Group.empty())
			{
				j["group"] = c.Group;
			}

			if (kind == TrackKind::Video && !ProjectIsEmpty(c.Project))
			{
				j["project"] = c.Project.ToJson();
			}

			if (!c.Effects.Empty())
			{
				j["effects"] = EffectsJson(c.Effects);
			}

			if (!c.Lut.empty())
			{
				j["lut"] = c.Lut;
			}

			if (c.Enter.Kind != TransitionKind::Cut || c.Enter.Duration > 0.0)
			{
				j["transition"] = TransitionJson(c.Enter);
			}

			if (!c.Stack.empty())
			{
				Json stack = Json::MakeArray();

				for (const ClipEffect& effect : c.Stack)
				{
					stack.Push(ToJson(effect));
				}

				j["stack"] = std::move(stack);
			}

			if (!c.Transform.Empty())
			{
				j["transform"] = ToJson(c.Transform);
			}

			if (!c.Color.empty())
			{
				j["color"] = c.Color;
			}

			if (c.Shader)
			{
				j["shader"] = ToJson(*c.Shader);
			}

			if (!c.Picture.empty())
			{
				j["picture"] = c.Picture;
			}

			if (c.Blend != PictureBlend::Normal)
			{
				j["blend"] = ToString(c.Blend);
			}

			if (c.Text)
			{
				j["text"] = ToJson(*c.Text);
			}

			if (c.Camera)
			{
				j["camera"] = ToJson(*c.Camera);
			}

			if (!c.Objects.empty())
			{
				Json objects = Json::MakeArray();

				for (const SceneObject& object : c.Objects)
				{
					objects.Push(ToJson(object));
				}

				j["objects"] = std::move(objects);
			}

			if (kind == TrackKind::Audio)
			{
				j["gain"] = c.Gain;

				if (c.FadeIn > 0.0)
				{
					j["fadeIn"] = c.FadeIn;
				}

				if (c.FadeOut > 0.0)
				{
					j["fadeOut"] = c.FadeOut;
				}

				if (c.Muted)
				{
					j["muted"] = true;
				}
			}

			return j;
		}

		EditClip ClipFromJson(const Json& j)
		{
			EditClip c;
			c.Id = static_cast<ClipId>(std::max<std::int64_t>(j["id"].AsInt(0), 0));
			c.Name = j["name"].AsString();
			c.Source = j["source"].AsString();
			c.Start = Finite(j["start"].AsNumber(0.0), 0.0);
			c.Duration = std::max(Finite(j["duration"].AsNumber(0.0), 0.0), 0.0);
			c.SourceIn = Finite(j["sourceIn"].AsNumber(0.0), 0.0);
			c.Speed = Finite(j["speed"].AsNumber(1.0), 1.0);
			c.Speed = std::abs(c.Speed) < 1.0e-3 ? 1.0 : std::clamp(c.Speed, -100.0, 100.0);
			c.Freeze = j["freeze"].AsBool(false);
			c.Enabled = j["enabled"].AsBool(true);
			c.Group = j["group"].AsString();

			if (j["project"].IsObject())
			{
				c.Project = ReplayProject::FromJson(j["project"]);
			}

			c.Effects = EffectsFromJson(j["effects"]);
			c.Lut = j["lut"].AsString();
			c.Enter = TransitionFromJson(j["transition"]);

			if (j["stack"].IsArray())
			{
				for (const Json& effect : j["stack"].GetArray())
				{
					c.Stack.push_back(ClipEffectFromJson(effect));
				}
			}

			c.Transform = ClipTransformFromJson(j["transform"]);
			c.Color = j["color"].AsString();

			if (j["shader"].IsObject())
			{
				c.Shader = ShaderClipFromJson(j["shader"]);
			}

			c.Picture = j["picture"].AsString();
			ParsePictureBlend(j["blend"].AsString("normal"), c.Blend);

			if (j["text"].IsObject())
			{
				c.Text = TextLayerFromJson(j["text"]);
			}

			if (j["camera"].IsObject())
			{
				c.Camera = CameraLayerFromJson(j["camera"]);
			}

			for (const Json& object : j["objects"].GetArray())
			{
				c.Objects.push_back(SceneObjectFromJson(object));
			}
			c.Gain = std::clamp(FiniteF(j["gain"].AsFloat(1.0f), 1.0f), 0.0f, 16.0f);
			c.FadeIn = std::max(Finite(j["fadeIn"].AsNumber(0.0), 0.0), 0.0);
			c.FadeOut = std::max(Finite(j["fadeOut"].AsNumber(0.0), 0.0), 0.0);
			c.Muted = j["muted"].AsBool(false);
			return c;
		}

		bool WriteText(const std::filesystem::path& path, const std::string& text)
		{
			const std::filesystem::path temp = path.string() + ".tmp";

			{
				std::ofstream out(temp, std::ios::binary | std::ios::trunc);
				out << text;

				if (!out)
				{
					return false;
				}
			}

			std::error_code ec;
			std::filesystem::rename(temp, path, ec);
			return !ec;
		}

	} // namespace

	Json ClipToJson(const EditClip& clip, TrackKind kind)
	{
		return ClipJson(clip, kind);
	}

	const char* ToString(BinKind kind)
	{
		switch (kind)
		{
		case BinKind::Audio:
			return "audio";
		case BinKind::Lut:
			return "lut";
		case BinKind::Image:
			return "image";
		case BinKind::Model:
			return "model";
		default:
			return "recording";
		}
	}

	bool ParseBinKind(std::string_view text, BinKind& kind)
	{
		for (const BinKind k : { BinKind::Recording, BinKind::Audio, BinKind::Lut, BinKind::Image, BinKind::Model })
		{
			if (text == ToString(k))
			{
				kind = k;
				return true;
			}
		}

		return false;
	}

	const char* ToString(TrackKind kind)
	{
		switch (kind)
		{
		case TrackKind::Audio:
			return "audio";
		case TrackKind::Adjustment:
			return "adjustment";
		case TrackKind::Fx:
			return "fx";
		case TrackKind::Camera:
			return "camera";
		default:
			return "video";
		}
	}

	const char* ToString(PictureBlend blend)
	{
		switch (blend)
		{
		case PictureBlend::Add:
			return "add";
		case PictureBlend::Multiply:
			return "multiply";
		case PictureBlend::Screen:
			return "screen";
		default:
			return "normal";
		}
	}

	bool ParsePictureBlend(std::string_view text, PictureBlend& blend)
	{
		for (const PictureBlend b : { PictureBlend::Normal, PictureBlend::Add, PictureBlend::Multiply, PictureBlend::Screen })
		{
			if (text == ToString(b))
			{
				blend = b;
				return true;
			}
		}

		return false;
	}

	bool ParseTrackKind(std::string_view text, TrackKind& kind)
	{
		for (const TrackKind k : { TrackKind::Video, TrackKind::Audio, TrackKind::Adjustment, TrackKind::Fx, TrackKind::Camera })
		{
			if (text == ToString(k))
			{
				kind = k;
				return true;
			}
		}

		return false;
	}

	double EditClip::SourceAt(double time) const
	{
		return Freeze ? SourceIn : SourceIn + (time - Start) * Speed;
	}

	double EditClip::SourceLow() const
	{
		return Freeze ? SourceIn : std::min(SourceIn, SourceIn + Duration * Speed);
	}

	double EditClip::SourceHigh() const
	{
		return Freeze ? SourceIn : std::max(SourceIn, SourceIn + Duration * Speed);
	}

	const EditClip* EditTrack::Find(ClipId id) const
	{
		for (const EditClip& clip : Clips)
		{
			if (clip.Id == id)
			{
				return &clip;
			}
		}

		return nullptr;
	}

	EditClip* EditTrack::Find(ClipId id)
	{
		return const_cast<EditClip*>(static_cast<const EditTrack*>(this)->Find(id));
	}

	const EditClip* EditTrack::At(double time) const
	{
		for (const EditClip& clip : Clips)
		{
			if (time >= clip.Start && time < clip.End())
			{
				return &clip;
			}
		}

		return nullptr;
	}

	void EditTrack::Sort()
	{
		std::stable_sort(Clips.begin(), Clips.end(),
			[](const EditClip& a, const EditClip& b)
			{
				return a.Start < b.Start;
			});
		std::stable_sort(Fx.begin(), Fx.end(),
			[](const FxEvent& a, const FxEvent& b)
			{
				return a.Time < b.Time;
			});
	}

	std::vector<double> TimelineGrid::Beats(double from, double to, bool barsOnly) const
	{
		std::vector<double> beats;
		const double step = BeatLength() * (barsOnly ? std::max<std::uint32_t>(BeatsPerBar, 1) : 1);

		if (!(step > 0.0) || !(to >= from) || (to - from) / step > 100000.0)
		{
			return beats;
		}

		for (double k = std::ceil((from - Offset) / step - 1.0e-9); Offset + k * step <= to + 1.0e-9; k += 1.0)
		{
			beats.push_back(Offset + k * step);
		}

		return beats;
	}

	double EditSequence::Length() const
	{
		double length = 0.0;

		for (const EditTrack& track : Tracks)
		{
			for (const EditClip& clip : track.Clips)
			{
				length = std::max(length, clip.End());
			}

			for (const FxEvent& fx : track.Fx)
			{
				length = std::max(length, fx.Time);
			}
		}

		return length;
	}

	EditTrack* EditSequence::FindTrack(std::string_view id)
	{
		for (EditTrack& track : Tracks)
		{
			if (track.Id == id)
			{
				return &track;
			}
		}

		return nullptr;
	}

	const EditTrack* EditSequence::FindTrack(std::string_view id) const
	{
		return const_cast<EditSequence*>(this)->FindTrack(id);
	}

	EditClip* EditSequence::FindClip(ClipId id, EditTrack** track)
	{
		for (EditTrack& t : Tracks)
		{
			if (EditClip* clip = t.Find(id))
			{
				if (track)
				{
					*track = &t;
				}

				return clip;
			}
		}

		return nullptr;
	}

	const EditClip* EditSequence::FindClip(ClipId id, const EditTrack** track) const
	{
		EditTrack* found = nullptr;
		const EditClip* clip = const_cast<EditSequence*>(this)->FindClip(id, &found);

		if (track)
		{
			*track = found;
		}

		return clip;
	}

	EditProject::EditProject()
	{
		EditSequence main;
		main.Id = "main";
		main.Name = "Main";

		for (const auto& [id, kind] : { std::pair{ "V1", TrackKind::Video }, std::pair{ "A1", TrackKind::Audio },
				 std::pair{ "X1", TrackKind::Adjustment }, std::pair{ "F1", TrackKind::Fx } })
		{
			EditTrack track;
			track.Id = id;
			track.Kind = kind;
			track.Name = id;
			main.Tracks.push_back(std::move(track));
		}

		Sequences.push_back(std::move(main));
	}

	EditSequence& EditProject::GetMain()
	{
		if (EditSequence* found = FindSequence(Main))
		{
			return *found;
		}

		if (Sequences.empty())
		{
			Sequences.push_back(EditProject().Sequences.front());
		}

		return Sequences.front();
	}

	const EditSequence& EditProject::GetMain() const
	{
		return const_cast<EditProject*>(this)->GetMain();
	}

	EditSequence* EditProject::FindSequence(std::string_view id)
	{
		for (EditSequence& s : Sequences)
		{
			if (s.Id == id)
			{
				return &s;
			}
		}

		return nullptr;
	}

	const EditSequence* EditProject::FindSequence(std::string_view id) const
	{
		return const_cast<EditProject*>(this)->FindSequence(id);
	}

	const BinItem* EditProject::FindBin(std::string_view id) const
	{
		for (const BinItem& item : Bin)
		{
			if (item.Id == id)
			{
				return &item;
			}
		}

		return nullptr;
	}

	ClipId EditProject::NewClipId()
	{
		return nextId++;
	}

	std::string EditProject::NewId(std::string_view prefix)
	{
		return std::string(prefix) + "-" + std::to_string(nextId++);
	}

	std::filesystem::path EditProject::Resolve(const std::string& path) const
	{
		const std::filesystem::path p(path);
		return p.is_relative() && !folder.empty() ? folder / p : p;
	}

	Json EditProject::ToJson() const
	{
		Json root = Json::MakeObject();
		root["format"] = "swim-edit-project";
		root["version"] = 1;
		root["name"] = Name;
		root["main"] = Main;
		root["nextId"] = nextId;
		Json bin = Json::MakeArray();

		for (const BinItem& item : Bin)
		{
			Json j = Json::MakeObject();
			j["id"] = item.Id;
			j["kind"] = ToString(item.Kind);
			j["name"] = item.Name;
			j["path"] = item.Path;
			j["duration"] = item.Duration;

			if (!item.Folder.empty())
			{
				j["folder"] = item.Folder;
			}

			if (!item.Original.empty())
			{
				j["original"] = item.Original;
			}

			if (!item.Hash.empty())
			{
				j["hash"] = item.Hash;
			}

			bin.Push(std::move(j));
		}

		root["bin"] = std::move(bin);
		Json sequences = Json::MakeArray();

		for (const EditSequence& s : Sequences)
		{
			Json j = Json::MakeObject();
			j["id"] = s.Id;
			j["name"] = s.Name;
			j["fps"] = s.Fps;
			Json grid = Json::MakeObject();
			grid["bpm"] = s.Grid.Bpm;
			grid["offset"] = s.Grid.Offset;
			grid["beatsPerBar"] = static_cast<std::uint64_t>(s.Grid.BeatsPerBar);
			j["grid"] = std::move(grid);
			Json markers = Json::MakeArray();

			for (const EditMarker& m : s.Markers)
			{
				Json mj = Json::MakeObject();
				mj["name"] = m.Name;
				mj["time"] = m.Time;
				mj["kind"] = m.Kind;

				if (!m.Color.empty())
				{
					mj["color"] = m.Color;
				}

				markers.Push(std::move(mj));
			}

			j["markers"] = std::move(markers);
			Json tracks = Json::MakeArray();

			for (const EditTrack& t : s.Tracks)
			{
				Json tj = Json::MakeObject();
				tj["id"] = t.Id;
				tj["kind"] = ToString(t.Kind);
				tj["name"] = t.Name;

				if (t.Muted)
				{
					tj["muted"] = true;
				}

				if (t.Solo)
				{
					tj["solo"] = true;
				}

				if (t.Locked)
				{
					tj["locked"] = true;
				}

				if (t.Kind == TrackKind::Audio)
				{
					tj["volume"] = t.Volume;
					tj["pan"] = t.Pan;

					if (!t.Effects.empty())
					{
						Json effects = Json::MakeArray();

						for (const ClipEffect& effect : t.Effects)
						{
							effects.Push(Swim::Replay::ToJson(effect));
						}

						tj["effects"] = std::move(effects);
					}
				}

				Json clips = Json::MakeArray();

				for (const EditClip& c : t.Clips)
				{
					clips.Push(ClipJson(c, t.Kind));
				}

				tj["clips"] = std::move(clips);

				if (t.Kind == TrackKind::Fx)
				{
					Json fx = Json::MakeArray();

					for (const FxEvent& e : t.Fx)
					{
						fx.Push(Replay::ToJson(e));
					}

					tj["fx"] = std::move(fx);
				}

				tracks.Push(std::move(tj));
			}

			j["tracks"] = std::move(tracks);
			sequences.Push(std::move(j));
		}

		root["sequences"] = std::move(sequences);
		return root;
	}

	EditProject EditProject::FromJson(const Json& root)
	{
		if (!root.IsObject() || !root["sequences"].IsArray())
		{
			throw std::runtime_error("an edit project is an object with a 'sequences' array");
		}

		EditProject p;
		p.Sequences.clear();
		p.Name = root["name"].AsString();
		p.Main = root["main"].AsString("main");
		std::uint64_t highest = 0;

		for (const Json& j : root["bin"].GetArray())
		{
			BinItem item;
			item.Id = j["id"].AsString();

			if (item.Id.empty() || !ParseBinKind(j["kind"].AsString("recording"), item.Kind))
			{
				throw std::runtime_error("a bin item needs an id and a kind (recording, audio, lut, image)");
			}

			item.Name = j["name"].AsString();
			item.Path = j["path"].AsString();
			item.Duration = std::max(Finite(j["duration"].AsNumber(0.0), 0.0), 0.0);
			item.Folder = j["folder"].AsString();
			item.Original = j["original"].AsString();
			item.Hash = j["hash"].AsString();
			p.Bin.push_back(std::move(item));
		}

		for (const Json& j : root["sequences"].GetArray())
		{
			EditSequence s;
			s.Id = j["id"].AsString();

			if (s.Id.empty())
			{
				throw std::runtime_error("a sequence needs an id");
			}

			s.Name = j["name"].AsString();
			s.Fps = std::clamp(Finite(j["fps"].AsNumber(30.0), 30.0), 1.0, 1000.0);
			s.Grid.Bpm = std::clamp(Finite(j["grid"]["bpm"].AsNumber(0.0), 0.0), 0.0, 1000.0);
			s.Grid.Offset = Finite(j["grid"]["offset"].AsNumber(0.0), 0.0);
			s.Grid.BeatsPerBar = static_cast<std::uint32_t>(std::clamp<std::int64_t>(j["grid"]["beatsPerBar"].AsInt(4), 1, 32));

			for (const Json& mj : j["markers"].GetArray())
			{
				EditMarker m;
				m.Name = mj["name"].AsString();
				m.Time = Finite(mj["time"].AsNumber(0.0), 0.0);
				m.Kind = mj["kind"].AsString("marker");
				m.Color = mj["color"].AsString();
				s.Markers.push_back(std::move(m));
			}

			std::stable_sort(s.Markers.begin(), s.Markers.end(),
				[](const EditMarker& a, const EditMarker& b)
				{
					return a.Time < b.Time;
				});

			for (const Json& tj : j["tracks"].GetArray())
			{
				EditTrack t;
				t.Id = tj["id"].AsString();

				if (t.Id.empty() || !ParseTrackKind(tj["kind"].AsString("video"), t.Kind))
				{
					throw std::runtime_error("a track needs an id and a kind (video, audio, adjustment, fx, camera)");
				}

				t.Name = tj["name"].AsString(t.Id);
				t.Muted = tj["muted"].AsBool(false);
				t.Solo = tj["solo"].AsBool(false);
				t.Locked = tj["locked"].AsBool(false);
				t.Volume = std::clamp(FiniteF(tj["volume"].AsFloat(1.0f), 1.0f), 0.0f, 4.0f);
				t.Pan = std::clamp(FiniteF(tj["pan"].AsFloat(0.0f), 0.0f), -1.0f, 1.0f);

				for (const Json& effect : tj["effects"].GetArray())
				{
					t.Effects.push_back(ClipEffectFromJson(effect));
				}

				for (const Json& cj : tj["clips"].GetArray())
				{
					t.Clips.push_back(ClipFromJson(cj));
					highest = std::max<std::uint64_t>(highest, t.Clips.back().Id);
				}

				for (const Json& fj : tj["fx"].GetArray())
				{
					t.Fx.push_back(FxEventFromJson(fj));
					highest = std::max<std::uint64_t>(highest, t.Fx.back().Id);
				}

				t.Sort();
				s.Tracks.push_back(std::move(t));
			}

			p.Sequences.push_back(std::move(s));
		}

		if (p.Sequences.empty())
		{
			throw std::runtime_error("an edit project needs at least one sequence");
		}

		p.nextId = std::max<std::uint64_t>(static_cast<std::uint64_t>(std::max<std::int64_t>(root["nextId"].AsInt(1), 1)), highest + 1);
		return p;
	}

	void EditProject::CopyContent(const EditProject& other)
	{
		Name = other.Name;
		Bin = other.Bin;
		Sequences = other.Sequences;
		Main = other.Main;
		nextId = std::max(nextId, other.nextId);
		++revision;
	}

	bool EditProject::Save(const std::filesystem::path& path, std::string* error)
	{
		std::error_code ec;
		std::filesystem::create_directories(path, ec);
		folder = path;

		if (!WriteText(folder / ProjectFile, ToJson().Dump(1) + "\n"))
		{
			if (error)
			{
				*error = "cannot write " + (folder / ProjectFile).string();
			}

			return false;
		}

		// Analyses: one file per bin item; files of items no longer analysed are removed.
		const std::filesystem::path analysisFolder = folder / AnalysisFolder;
		std::filesystem::create_directories(analysisFolder, ec);

		// Only complete analyses: one still waiting for its rhythm (waveform only) is analysed
		// again after a reload instead of being kept without it.
		const auto complete = [&](const std::string& source)
		{
			const auto it = Analyses.find(source);
			return it != Analyses.end() && it->second.HasRhythm;
		};

		for (const auto& [source, analysis] : Analyses)
		{
			if (analysis.HasRhythm)
			{
				WriteText(analysisFolder / (source + ".json"), analysis.ToJson().Dump() + "\n");
			}
		}

		for (const auto& entry : std::filesystem::directory_iterator(analysisFolder, ec))
		{
			if (entry.path().extension() == ".json" && !complete(entry.path().stem().string()))
			{
				std::filesystem::remove(entry.path(), ec);
			}
		}

		savedRevision = revision;
		std::filesystem::remove(folder / AutosaveFile, ec);
		return true;
	}

	bool EditProject::Load(const std::filesystem::path& path, std::string* error)
	{
		std::ifstream in(path / ProjectFile, std::ios::binary);

		if (!in)
		{
			if (error)
			{
				*error = "cannot open " + (path / ProjectFile).string();
			}

			return false;
		}

		std::stringstream text;
		text << in.rdbuf();

		try
		{
			EditProject loaded = FromJson(Json::Parse(text.str()));
			// Camera paths kept inside recording clips (older projects) move onto camera tracks.
			MigrateCameraLayers(loaded);
			nextId = 1;
			CopyContent(loaded);
			nextId = loaded.nextId;
			folder = path;
			Analyses.clear();
			std::error_code ec;

			for (const auto& entry : std::filesystem::directory_iterator(path / AnalysisFolder, ec))
			{
				std::ifstream file(entry.path(), std::ios::binary);
				std::stringstream content;
				content << file.rdbuf();

				try
				{
					AudioAnalysis analysis = AudioAnalysis::FromJson(Json::Parse(content.str()));

					// A waveform-only file (written before its rhythm finished) is analysed again.
					if (analysis.HasRhythm)
					{
						Analyses[analysis.Source] = std::move(analysis);
					}
				}
				catch (const std::exception&)
				{
					// A damaged cache is re-analysed on demand.
				}
			}

			steps.clear();
			position = 0;
			historyBytes = 0;
			open = false;
			base.clear();
			headValid = false;
			savedRevision = revision;
			return true;
		}
		catch (const std::exception& e)
		{
			if (error)
			{
				*error = e.what();
			}

			return false;
		}
	}

	HistoryLines EditProject::Snapshot() const
	{
		return SplitHistoryLines(ToJson().Dump(1));
	}

	void EditProject::PushStep(std::string label, HistoryDelta delta)
	{
		// A new step drops what was undone after the current one.
		while (steps.size() > position)
		{
			historyBytes -= steps.back().Bytes;
			steps.pop_back();
		}

		HistoryStep step;
		step.Label = std::move(label);
		step.Bytes = delta.Bytes() + step.Label.size();
		step.Delta = std::move(delta);
		historyBytes += step.Bytes;
		steps.push_back(std::move(step));
		position = steps.size();
		TrimHistory();
	}

	void EditProject::TrimHistory()
	{
		// The oldest done steps go first; with none, the furthest undone ones.
		while (historyBytes > historyBudget && steps.size() > 1)
		{
			if (position > 0)
			{
				historyBytes -= steps.front().Bytes;
				steps.pop_front();
				--position;
			}
			else
			{
				historyBytes -= steps.back().Bytes;
				steps.pop_back();
			}
		}
	}

	void EditProject::Sync()
	{
		if (open)
		{
			open = false;
			HistoryLines now = Snapshot();
			HistoryDelta delta = DiffHistoryLines(base, now);
			base.clear();
			head = std::move(now);
			headValid = true;

			if (!delta.Empty())
			{
				PushStep(std::move(openLabel), std::move(delta));
			}

			return;
		}

		// Changed without a checkpoint (or no snapshot yet): kept as a step of its own. Fields
		// can change without a revision, so the live state is always compared.
		HistoryLines now = Snapshot();

		if (headValid)
		{
			HistoryDelta delta = DiffHistoryLines(head, now);

			if (!delta.Empty())
			{
				PushStep("Changes", std::move(delta));
			}
		}

		head = std::move(now);
		headValid = true;
	}

	void EditProject::Restore(HistoryLines lines)
	{
		CopyContent(FromJson(Json::Parse(JoinHistoryLines(lines))));
		// Taken again: ids are never handed out twice, so the live state keeps a higher nextId.
		(void)lines;
		head = Snapshot();
		headValid = true;
	}

	void EditProject::Checkpoint(std::string_view label)
	{
		Sync();
		base = head;
		open = true;
		openLabel = !label.empty() ? std::string(label) : !nextLabel.empty() ? nextLabel : std::string("Edit");
		++revision;
	}

	bool EditProject::Undo()
	{
		Sync();

		if (position == 0)
		{
			return false;
		}

		Restore(RevertHistoryDelta(head, steps[position - 1].Delta));
		--position;
		return true;
	}

	bool EditProject::Redo()
	{
		Sync();

		if (position >= steps.size())
		{
			return false;
		}

		Restore(ApplyHistoryDelta(head, steps[position].Delta));
		++position;
		return true;
	}

	bool EditProject::Revert()
	{
		if (open)
		{
			open = false;
			HistoryLines before = std::move(base);
			base.clear();
			Restore(std::move(before));
			return true;
		}

		if (!Undo())
		{
			return false;
		}

		historyBytes -= steps[position].Bytes;
		steps.erase(steps.begin() + static_cast<std::ptrdiff_t>(position));
		return true;
	}

	std::vector<EditHistoryEntry> EditProject::GetHistory() const
	{
		std::vector<EditHistoryEntry> entries;
		entries.reserve(steps.size() + 1);

		for (std::size_t i = 0; i < steps.size(); ++i)
		{
			if (open && i == position)
			{
				entries.push_back({ openLabel, 0 }); // Being made: the undone steps after it go with it.
				return entries;
			}

			entries.push_back({ steps[i].Label, steps[i].Bytes });
		}

		if (open)
		{
			entries.push_back({ openLabel, 0 });
		}

		return entries;
	}

	bool EditProject::JumpToHistory(std::size_t target)
	{
		Sync();

		if (target > steps.size())
		{
			return false;
		}

		if (target == position)
		{
			return true;
		}

		// Walk the snapshot through the deltas, then rebuild the project once.
		HistoryLines lines = head;

		while (position > target)
		{
			lines = RevertHistoryDelta(lines, steps[--position].Delta);
		}

		while (position < target)
		{
			lines = ApplyHistoryDelta(lines, steps[position++].Delta);
		}

		Restore(std::move(lines));
		return true;
	}

	std::size_t EditProject::GetHistoryBytes() const
	{
		std::size_t bytes = historyBytes;

		for (const std::string& line : head)
		{
			bytes += sizeof(std::string) + line.capacity();
		}

		return bytes;
	}

	void EditProject::SetHistoryBudget(std::size_t bytes)
	{
		historyBudget = bytes;
		TrimHistory();
	}

	bool EditProject::Autosave(double now, double interval)
	{
		if (folder.empty() || revision == savedRevision || revision == autosavedRevision || now - lastAutosave < interval)
		{
			return false;
		}

		lastAutosave = now;
		autosavedRevision = revision;
		std::error_code ec;
		std::filesystem::create_directories(folder, ec);
		return WriteText(folder / AutosaveFile, ToJson().Dump(1) + "\n");
	}

} // namespace Swim::Replay
