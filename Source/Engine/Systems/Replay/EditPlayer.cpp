#include "Engine/Systems/Replay/EditPlayer.h"

#include "Engine/Systems/Replay/EditAudioEffects.h"
#include "Engine/Systems/Replay/ReplayMotion.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace Swim::Replay
{

	namespace
	{

		constexpr int MaxNesting = 8;
		constexpr double Epsilon = 1.0e-6;

		double Finite(double value, double fallback)
		{
			return std::isfinite(value) ? value : fallback;
		}

		float Saturate(float value)
		{
			return std::clamp(value, 0.0f, 1.0f);
		}

		float Smoothstep(double x)
		{
			const double t = std::clamp(x, 0.0, 1.0);
			return static_cast<float>(t * t * (3.0 - 2.0 * t));
		}

		bool IsEffectTransition(TransitionKind kind)
		{
			return kind == TransitionKind::WhipPan || kind == TransitionKind::ZoomBlur || kind == TransitionKind::Flash;
		}

		// A layer above: its amounts add, and its grade (when it has one) replaces the one below.
		EffectState Layer(const EffectState& below, const EffectState& above)
		{
			EffectState e = CombineEffects(below, above);

			if (!above.Grade.IsNeutral())
			{
				e.Grade = above.Grade;
			}

			return e;
		}

		bool IsNested(const EditClip& clip)
		{
			return clip.Source.starts_with("seq:");
		}

		// Adjustment clips on tracks (from, to) over a hit.
		void ApplyAdjustments(const EditSequence& sequence, int from, int to, double time, EditHit& hit)
		{
			for (int k = std::max(from + 1, 0); k < to; ++k)
			{
				const EditTrack& track = sequence.Tracks[static_cast<std::size_t>(k)];

				if (track.Kind != TrackKind::Adjustment || track.Muted)
				{
					continue;
				}

				if (const EditClip* clip = track.At(time); clip && clip->Enabled)
				{
					const double source = clip->SourceAt(time);
					hit.Effects = Layer(hit.Effects, EvaluateEffectStack(clip->Stack, source, clip->Effects.Evaluate(source)));

					if (!clip->Lut.empty())
					{
						hit.Lut = clip->Lut;
					}
				}
			}
		}

		EditHit ResolveIn(const EditProject& project, const EditSequence& sequence, double time, int below, int depth);

		// A clip on track k as a hit (a nested sequence resolves inside it); nullopt when a
		// nested sequence shows nothing there.
		std::optional<EditHit> MakeHit(
			const EditProject& project, const EditSequence& sequence, int k, const EditClip& clip, double time, int depth)
		{
			EditHit hit;
			const double source = clip.SourceAt(time);

			if (IsNested(clip))
			{
				const EditSequence* nested = project.FindSequence(std::string_view(clip.Source).substr(4));

				if (!nested || depth >= MaxNesting)
				{
					return std::nullopt;
				}

				hit = ResolveIn(project, *nested, source, -1, depth + 1);

				if (!hit.Clip)
				{
					return std::nullopt;
				}

				hit.Effects = Layer(hit.Effects, EvaluateEffectStack(clip.Stack, source, clip.Effects.Evaluate(source)));

				if (const TransformState own = EvaluateClipTransform(clip.Transform, clip.Stack, source);
					!clip.Transform.Empty() || !own.IsIdentity())
				{
					hit.Transform = own;
				}

				if (!clip.Lut.empty())
				{
					hit.Lut = clip.Lut;
				}
			}
			else
			{
				hit.Clip = &clip;
				hit.Sequence = &sequence;
				hit.Track = k;
				hit.Time = time;
				hit.Source = source;
				hit.Effects = EvaluateEffectStack(clip.Stack, source, clip.Effects.Evaluate(source));
				hit.Transform = EvaluateClipTransform(clip.Transform, clip.Stack, source);
				hit.Lut = clip.Lut;
			}

			ApplyAdjustments(sequence, k, static_cast<int>(sequence.Tracks.size()), time, hit);
			return hit;
		}

		EditHit ResolveIn(const EditProject& project, const EditSequence& sequence, double time, int below, int depth)
		{
			const int top =
				below < 0 ? static_cast<int>(sequence.Tracks.size()) : std::min(below, static_cast<int>(sequence.Tracks.size()));

			for (int k = top - 1; k >= 0; --k)
			{
				const EditTrack& track = sequence.Tracks[static_cast<std::size_t>(k)];

				if (track.Kind != TrackKind::Video || track.Muted)
				{
					continue;
				}

				const EditClip* clip = track.At(time);

				if (!clip || !clip->Enabled || clip->Text || clip->Shader || !clip->Picture.empty())
				{
					continue;
				}

				if (auto hit = MakeHit(project, sequence, k, *clip, time, depth))
				{
					return *hit;
				}
			}

			// Nothing: adjustments still grade the empty frame.
			EditHit none;
			none.Sequence = &sequence;
			none.Time = time;
			ApplyAdjustments(sequence, -1, top, time, none);
			return none;
		}

		// The top-level video clip on top just after a time (its track index, or -1).
		int TopTrackAt(const EditSequence& sequence, double time, const EditClip*& clip)
		{
			for (int k = static_cast<int>(sequence.Tracks.size()) - 1; k >= 0; --k)
			{
				const EditTrack& track = sequence.Tracks[static_cast<std::size_t>(k)];

				if (track.Kind != TrackKind::Video || track.Muted)
				{
					continue;
				}

				if (const EditClip* c = track.At(time); c && c->Enabled && !c->Text && !c->Shader && c->Picture.empty())
				{
					clip = c;
					return k;
				}
			}

			clip = nullptr;
			return -1;
		}

		// Effect transitions (whip pan, zoom blur, flash) centred on the starts of clips that
		// come on top there.
		EffectState TransitionEffectsAt(const EditSequence& sequence, double time)
		{
			EffectState e;

			for (const EditTrack& track : sequence.Tracks)
			{
				if (track.Kind != TrackKind::Video || track.Muted)
				{
					continue;
				}

				for (const EditClip& clip : track.Clips)
				{
					const Transition& t = clip.Enter;

					if (!clip.Enabled || !IsEffectTransition(t.Kind) || !(t.Duration > 0.0))
					{
						continue;
					}

					const double half = std::min(t.Duration * 0.5, clip.Duration * 0.5);

					if (!(half > 0.0) || std::abs(time - clip.Start) >= half)
					{
						continue;
					}

					const EditClip* top = nullptr;
					TopTrackAt(sequence, clip.Start + Epsilon, top);

					if (top != &clip)
					{
						continue;
					}

					const double u = (time - clip.Start) / half; // -1 .. 1, 0 on the cut.
					const float peak = Smoothstep(1.0 - std::abs(u));

					if (t.Kind == TransitionKind::WhipPan)
					{
						const float amount = (t.Strength > 0.0f ? t.Strength : 160.0f) * peak;

						if (amount > e.MotionBlur)
						{
							e.MotionBlur = amount;
							e.MotionBlurAngle = t.Angle;
						}
					}
					else if (t.Kind == TransitionKind::ZoomBlur)
					{
						e.ZoomBlur = std::max(e.ZoomBlur, Saturate((t.Strength > 0.0f ? t.Strength : 0.4f) * peak));
					}
					else
					{
						// A quick rise into the cut, then a longer decay.
						const double x = u < 0.0 ? 1.0 + u : 1.0 - u;
						const float shape = static_cast<float>(u < 0.0 ? x * x * x * x : x * x);
						const float amount = Saturate((t.Strength > 0.0f ? t.Strength : 1.0f) * shape);

						if (amount > e.Flash)
						{
							e.Flash = amount;
							const bool black = t.Color[0] <= 0.0f && t.Color[1] <= 0.0f && t.Color[2] <= 0.0f;
							e.FlashColor = black ? Vec3{ 1.0f, 1.0f, 1.0f } : t.Color;
						}
					}
				}
			}

			return e;
		}

		const EditClip* FindAnyClip(const EditProject& project, ClipId id)
		{
			for (const EditSequence& sequence : project.Sequences)
			{
				if (const EditClip* clip = sequence.FindClip(id))
				{
					return clip;
				}
			}

			return nullptr;
		}

		struct ShaderTransition
		{
			EditTransitionView View;
			EditHit From;
			EditHit To;
		};

		// A registered transition whose window covers a time, on the clip on top at its cut.
		std::optional<ShaderTransition> FindShaderTransition(const EditProject& project, const EditSequence& sequence, double time)
		{
			for (int k = static_cast<int>(sequence.Tracks.size()) - 1; k >= 0; --k)
			{
				const EditTrack& track = sequence.Tracks[static_cast<std::size_t>(k)];

				if (track.Kind != TrackKind::Video || track.Muted)
				{
					continue;
				}

				for (const EditClip& clip : track.Clips)
				{
					const Transition& t = clip.Enter;
					const TransitionSpec* spec = clip.Enabled && !t.Name.empty() && t.Duration > 0.0 ? FindTransition(t.Name) : nullptr;

					if (!spec)
					{
						continue;
					}

					const TransitionWindow window = TransitionWindowAt(t, clip.Start);

					if (time < window.Start || time >= window.End)
					{
						continue;
					}

					const EditClip* top = nullptr;
					TopTrackAt(sequence, clip.Start + Epsilon, top);
					std::optional<EditHit> to = top == &clip ? MakeHit(project, sequence, k, clip, time, 0) : std::nullopt;

					if (!to)
					{
						continue;
					}

					// From: the clip before on the track played on past its end, else what is below.
					std::optional<EditHit> from;

					for (const EditClip& other : track.Clips)
					{
						if (other.Enabled && &other != &clip && std::abs(other.End() - clip.Start) < Epsilon)
						{
							from = MakeHit(project, sequence, k, other, time, 0);
						}
					}

					if (!from)
					{
						from = ResolveIn(project, sequence, time, k, 0);
					}

					ShaderTransition s;
					s.From = *from;
					s.To = *to;
					EditTransitionView& v = s.View;
					const double length = std::max(window.End - window.Start, 1.0e-6);
					v.Active = true;
					v.Name = spec->Id;
					v.Program = spec->Program;
					v.LinearProgress = static_cast<float>(std::clamp((time - window.Start) / length, 0.0, 1.0));
					v.Progress = std::clamp(ApplyEase(t.Easing.Kind, v.LinearProgress, t.Easing.Overshoot), 0.0f, 1.0f);
					v.Seconds = static_cast<float>(time - window.Start);
					v.Params = PackTransitionParams(*spec, t);
					v.Align = t.Align;
					v.Cut = clip.Start;
					v.Start = window.Start;
					v.End = window.End;
					v.FromClip = s.From.Clip ? s.From.Clip->Id : NoClip;
					v.ToClip = s.To.Clip ? s.To.Clip->Id : NoClip;
					v.FromSource = s.From.Source;
					v.ToSource = s.To.Source;
					v.FromLive = time < clip.Start;
					return s;
				}
			}

			return std::nullopt;
		}

	} // namespace

	std::vector<EditObjectView> ResolveObjects(const EditProject& project, const EditHit& hit)
	{
		std::vector<EditObjectView> objects;

		if (!hit.Clip)
		{
			return objects;
		}

		for (const SceneObject& object : hit.Clip->Objects)
		{
			if (!object.Visible)
			{
				continue;
			}

			EditObjectView v = EvaluateObject(object, hit.Source);
			v.Clip = hit.Clip->Id;
			const BinItem* item = project.FindBin(object.Model);
			v.ModelPath = item ? project.Resolve(item->Path).string() : std::string();
			objects.push_back(std::move(v));
		}

		return objects;
	}

	std::vector<EditTextView> ResolveTexts(const EditProject& project, const EditSequence& sequence, double time)
	{
		(void)project;
		std::vector<EditTextView> texts;
		time = Finite(time, 0.0);

		for (const EditTrack& track : sequence.Tracks)
		{
			if (track.Kind != TrackKind::Video || track.Muted)
			{
				continue;
			}

			const EditClip* clip = track.At(time);

			if (!clip || !clip->Enabled || !clip->Text)
			{
				continue;
			}

			EditTextView v;
			v.Clip = clip->Id;
			v.Layer = *clip->Text;
			v.Source = clip->SourceAt(time);
			v.Transform = EvaluateClipTransform(clip->Transform, clip->Stack, v.Source);
			v.Position = clip->Text->WorldPosition.Evaluate(v.Source).value_or(Vec3{ 0.0f, 0.0f, 0.0f });
			v.Rotation = clip->Text->WorldRotation.Evaluate(v.Source).value_or(Vec3{ 0.0f, 0.0f, 0.0f });
			v.Scale = clip->Text->WorldScale.Evaluate(v.Source).value_or(1.0f);
			texts.push_back(std::move(v));
		}

		return texts;
	}

	std::vector<EditPictureView> ResolvePictures(const EditProject& project, const EditSequence& sequence, double time)
	{
		std::vector<EditPictureView> pictures;
		time = Finite(time, 0.0);
		const EditClip* video = nullptr;
		const int top = TopTrackAt(sequence, time, video);

		for (std::size_t k = 0; k < sequence.Tracks.size(); ++k)
		{
			const EditTrack& track = sequence.Tracks[k];

			if (track.Kind != TrackKind::Video || track.Muted)
			{
				continue;
			}

			const EditClip* clip = track.At(time);
			const BinItem* item = clip && clip->Enabled ? project.FindBin(clip->Picture) : nullptr;

			if (!item)
			{
				continue;
			}

			EditPictureView v;
			v.Clip = clip->Id;
			v.Track = track.Id;
			v.Image = item->Id;
			v.Path = project.Resolve(item->Path);
			v.Source = clip->SourceAt(time);
			v.Transform = EvaluateClipTransform(clip->Transform, clip->Stack, v.Source);
			v.Blend = clip->Blend;
			v.Below = static_cast<int>(k) < top;
			pictures.push_back(std::move(v));
		}

		return pictures;
	}

	std::vector<EditShaderView> ResolveShaders(const EditProject& project, const EditSequence& sequence, double time)
	{
		(void)project;
		std::vector<EditShaderView> shaders;
		time = Finite(time, 0.0);

		for (const EditTrack& track : sequence.Tracks)
		{
			if ((track.Kind != TrackKind::Video && track.Kind != TrackKind::Adjustment) || track.Muted)
			{
				continue;
			}

			const EditClip* clip = track.At(time);

			if (!clip || !clip->Enabled || !clip->Shader)
			{
				continue;
			}

			const ShaderClip& s = *clip->Shader;
			EditShaderView v;
			v.Clip = clip->Id;
			v.Track = track.Id;
			v.Shader = s.Shader;
			v.Local = time - clip->Start;
			v.Progress = clip->Duration > 0.0 ? std::clamp(v.Local / clip->Duration, 0.0, 1.0) : 0.0;
			v.Opacity = EvaluateClipTransform(clip->Transform, clip->Stack, v.Local).Opacity;
			v.Images = s.Images;
			v.Shape = s.Shape;
			v.Position = s.Position.Evaluate(v.Local).value_or(Vec3{ 0.0f, 0.0f, 0.0f });
			v.Rotation = s.Rotation.Evaluate(v.Local).value_or(Vec3{ 0.0f, 0.0f, 0.0f });
			v.Scale = s.Scale.Evaluate(v.Local).value_or(Vec3{ 1.0f, 1.0f, 1.0f });
			v.Steps = std::clamp(s.Steps, 1u, 256u);
			v.Mask = s.Mask;

			for (const auto& [channel, track] : s.Values)
			{
				if (const auto value = track.Evaluate(v.Local))
				{
					v.Values[channel] = *value;
				}
			}

			shaders.push_back(std::move(v));
		}

		return shaders;
	}

	EditTransitionView ResolveTransition(const EditProject& project, const EditSequence& sequence, double time)
	{
		const auto found = FindShaderTransition(project, sequence, Finite(time, 0.0));
		return found ? found->View : EditTransitionView{};
	}

	EditHit ResolveVideo(const EditProject& project, const EditSequence& sequence, double time, int belowTrack)
	{
		return ResolveIn(project, sequence, Finite(time, 0.0), belowTrack, 0);
	}

	std::vector<AudioClip> FlattenAudio(const EditProject& project, const EditSequence& sequence)
	{
		std::vector<AudioClip> clips;
		const bool solo = std::any_of(sequence.Tracks.begin(), sequence.Tracks.end(),
			[](const EditTrack& t)
			{
				return t.Kind == TrackKind::Audio && t.Solo;
			});

		for (const EditTrack& track : sequence.Tracks)
		{
			if (track.Kind != TrackKind::Audio || track.Muted || (solo && !track.Solo))
			{
				continue;
			}

			std::size_t previous = clips.size(); // The clip before on this track (none yet).
			double previousEnd = -1.0;

			for (const EditClip& clip : track.Clips)
			{
				const BinItem* item = project.FindBin(clip.Source);

				if (!item || item->Kind != BinKind::Audio)
				{
					continue;
				}

				AudioClip a;
				a.Name = clip.Name;
				a.Path = project.Resolve(item->Path).string();
				a.Start = clip.Start;
				a.FileOffset = clip.SourceIn;
				a.Length = clip.Duration;
				a.Gain = clip.Gain * track.Volume;
				a.FadeIn = clip.FadeIn;
				a.FadeOut = clip.FadeOut;
				a.Muted = clip.Muted || !clip.Enabled;
				a.Pan = std::clamp(track.Pan, -1.0f, 1.0f);
				a.Effects = AudioEffectKeysOf(clip.Stack);
				a.Bus = track.Id;
				const double overlap = clip.Enter.Duration;

				// A crossfade into this clip plays the one before on past its end, fading out.
				if (clip.Enter.Kind == TransitionKind::Crossfade && overlap > 0.0 && previous < clips.size() &&
					std::abs(previousEnd - clip.Start) < Epsilon)
				{
					const double d = std::min(overlap, clip.Duration);
					clips[previous].Length += d;
					clips[previous].FadeOut = std::max(clips[previous].FadeOut, d);
					a.FadeIn = std::max(a.FadeIn, d);
				}

				previous = clips.size();
				previousEnd = clip.End();
				clips.push_back(std::move(a));
			}
		}

		return clips;
	}

	EditPlayer::~EditPlayer()
	{
		for (auto& [id, slot] : slots)
		{
			Abandon(slot);
		}

		for (auto& opening : abandoned)
		{
			opening.wait();
		}
	}

	std::size_t EditPlayer::GetOpening() const
	{
		return static_cast<std::size_t>(std::count_if(slots.begin(), slots.end(),
			[](const auto& entry)
			{
				return entry.second.Opening.valid();
			}));
	}

	bool EditPlayer::Holds(const ReplayPlayer* player) const
	{
		return player &&
			std::any_of(slots.begin(), slots.end(),
				[&](const auto& entry)
				{
					return entry.second.Player.get() == player;
				});
	}

	void EditPlayer::Abandon(Slot& slot)
	{
		if (slot.Opening.valid())
		{
			abandoned.push_back(std::move(slot.Opening));
		}
	}

	EditPlayer::EditPlayer(EditPlayerDesc desc) : desc(std::move(desc))
	{
	}

	void EditPlayer::Open(EditProject& target, std::string_view sequence)
	{
		Close();
		project = &target;
		sequenceId = sequence.empty() ? target.GetMain().Id : std::string(sequence);
		revision = target.GetRevision();
		time = 0.0;
		++discontinuities;
		Update(0.0);
	}

	void EditPlayer::Close()
	{
		project = nullptr;

		for (auto& [id, slot] : slots)
		{
			Abandon(slot);
		}

		slots.clear();
		audio.clear();
		audioDirty = true;
		playing = false;
		const std::uint64_t switches = view.Switches + 1;
		view = {};
		view.Switches = switches;
	}

	void EditPlayer::SetSpeed(double value)
	{
		speed = std::clamp(Finite(value, 1.0), -16.0, 16.0);
		++discontinuities;
	}

	const EditSequence* EditPlayer::GetSequence() const
	{
		if (!project)
		{
			return nullptr;
		}

		const EditSequence* sequence = project->FindSequence(sequenceId);
		return sequence ? sequence : &std::as_const(*project).GetMain();
	}

	double EditPlayer::GetLength() const
	{
		const EditSequence* sequence = GetSequence();
		return sequence ? sequence->Length() : 0.0;
	}

	void EditPlayer::Seek(double newTime)
	{
		time = std::clamp(Finite(newTime, 0.0), 0.0, GetLength());
		++discontinuities;
		Update(0.0);
	}

	void EditPlayer::Rebuild()
	{
		// Players follow their clips: removed clips and changed sources close, the rest take
		// the clip's current project (cameras, edits, remap).
		for (auto it = slots.begin(); it != slots.end();)
		{
			const EditClip* clip = FindAnyClip(*project, it->first);

			if (it->second.Opening.valid() && clip && clip->Source == it->second.Source)
			{
				++it; // Takes the clip's project when it is adopted.
				continue;
			}

			if (!clip || clip->Source != it->second.Source || !it->second.Player)
			{
				Abandon(it->second);
				it = slots.erase(it);
				continue;
			}

			it->second.Player->GetProject() = clip->Project;
			it->second.Player->Refresh();
			++it;
		}

		revision = project->GetRevision();
		audioDirty = true;
		++discontinuities;
		++view.Switches;
	}

	bool EditPlayer::Request(ClipId id, bool wait)
	{
		const EditClip* clip = FindAnyClip(*project, id);
		const BinItem* item = clip ? project->FindBin(clip->Source) : nullptr;

		if (!item || item->Kind != BinKind::Recording)
		{
			return false;
		}

		Slot& slot = slots[id];
		slot.Source = clip->Source;
		slot.LastUsed = frame;
		slot.Revision = project->GetRevision();
		auto open = [store = desc.Store, opener = desc.Opener, edit = project, copy = *clip, path = project->Resolve(item->Path),
						itemPath = item->Path]() -> Opened
		{
			Opened opened;
			auto player = std::make_unique<ReplayPlayer>();
			player->SetAssetStore(store);
			bool ok = false;

			if (opener)
			{
				ok = opener(*player, *edit, copy, opened.Error);
			}
			else if (player->Open(path, &opened.Error))
			{
				player->GetProject() = copy.Project;
				ok = true;
			}

			if (ok)
			{
				player->Seek(std::max(copy.SourceIn, 0.0));
				opened.Player = std::move(player);
			}
			else if (opened.Error.empty())
			{
				opened.Error = "cannot open " + itemPath;
			}

			return opened;
		};

		if (wait)
		{
			Opened opened = open();
			slot.Player = std::move(opened.Player);
			slot.Error = std::move(opened.Error);
			slot.Layer = NoClip; // A new player has no camera override.
		}
		else
		{
			slot.Opening = std::async(std::launch::async, std::move(open));
		}

		return true;
	}

	void EditPlayer::Adopt(ClipId id, Slot& slot, bool wait)
	{
		if (!slot.Opening.valid() || (!wait && slot.Opening.wait_for(std::chrono::seconds(0)) != std::future_status::ready))
		{
			return;
		}

		Opened opened = slot.Opening.get();
		slot.Player = std::move(opened.Player);
		slot.Error = std::move(opened.Error);
		slot.Layer = NoClip; // A new player has no camera override.

		// Edited while it opened: the clip's current project (cameras, edits, remap).
		if (slot.Player && slot.Revision != project->GetRevision())
		{
			if (const EditClip* clip = FindAnyClip(*project, id))
			{
				slot.Player->GetProject() = clip->Project;
				slot.Player->Refresh();
			}
		}
	}

	ReplayPlayer* EditPlayer::GetPlayer(ClipId id)
	{
		if (!project)
		{
			return nullptr;
		}

		if (const auto found = slots.find(id); found != slots.end())
		{
			found->second.LastUsed = frame;
			Adopt(id, found->second, true); // Asked for by name: worth the wait.
			return found->second.Player.get();
		}

		if (!Request(id, true))
		{
			return nullptr;
		}

		return slots[id].Player.get();
	}

	ReplayPlayer* EditPlayer::TryPlayer(ClipId id)
	{
		if (!desc.BackgroundOpen)
		{
			return GetPlayer(id);
		}

		if (!project)
		{
			return nullptr;
		}

		auto found = slots.find(id);

		if (found == slots.end())
		{
			if (!Request(id, false))
			{
				return nullptr;
			}

			found = slots.find(id);
		}

		found->second.LastUsed = frame;
		Adopt(id, found->second, false);
		return found->second.Player.get();
	}

	std::string EditPlayer::GetError(ClipId id) const
	{
		const auto found = slots.find(id);
		return found != slots.end() ? found->second.Error : std::string();
	}

	const EditClip* ResolveCameraLayer(const EditSequence& sequence, double time, int aboveTrack)
	{
		for (int k = static_cast<int>(sequence.Tracks.size()) - 1; k > aboveTrack && k >= 0; --k)
		{
			const EditTrack& track = sequence.Tracks[static_cast<std::size_t>(k)];

			if (track.Kind != TrackKind::Camera || track.Muted)
			{
				continue;
			}

			if (const EditClip* clip = track.At(time); clip && clip->Enabled && clip->Camera && clip->Camera->PlacesCamera())
			{
				return clip;
			}
		}

		return nullptr;
	}

	const EditClip* EditPlayer::DriveCamera(const EditHit& hit)
	{
		if (!hit.Clip || !hit.Sequence || !PlayerFor(hit)) // Opens it (or adopts a background open) first.
		{
			return nullptr;
		}

		return DriveCamera(*hit.Sequence, hit.Track, *hit.Clip, hit.Time, hit.Source);
	}

	const EditClip* EditPlayer::DriveCamera(const EditSequence& sequence, int track, const EditClip& clip, double time, double source)
	{
		const auto slot = slots.find(clip.Id);
		ReplayPlayer* player = slot != slots.end() ? slot->second.Player.get() : nullptr;

		if (!player)
		{
			return nullptr;
		}

		Slot& s = slot->second;
		const EditClip* layer = ResolveCameraLayer(sequence, time, track);

		if (!layer)
		{
			if (s.Layer != NoClip)
			{
				player->SetCameraOverride(nullptr);
				s.Layer = NoClip;
			}

			return nullptr;
		}

		// The clip's source (its player's time) from the layer's key time k: both are linear in
		// sequence time, so player time = a * k + b. A frozen or reversed side has no such map:
		// the layer's time now is pinned to the player's (re-installed as it moves).
		double a = clip.Freeze || layer->Freeze ? 0.0 : clip.Speed / layer->Speed;
		double b = 0.0;

		if (std::isfinite(a) && a > 0.0)
		{
			b = clip.SourceIn + (layer->Start - clip.Start) * clip.Speed - a * layer->SourceIn;
		}
		else
		{
			a = 1.0;
			b = source - layer->SourceAt(time);
		}

		if (s.Layer != layer->Id || s.LayerRevision != project->GetRevision() || std::abs(a - s.LayerScale) > 1.0e-9 ||
			std::abs(b - s.LayerOffset) > 1.0e-6)
		{
			player->SetCameraOverride(&*layer->Camera, a, b);
			s.Layer = layer->Id;
			s.LayerRevision = project->GetRevision();
			s.LayerScale = a;
			s.LayerOffset = b;
		}

		return layer;
	}

	ReplayPlayer* EditPlayer::PlayerFor(const EditHit& hit)
	{
		return hit.Clip ? TryPlayer(hit.Clip->Id) : nullptr;
	}

	void EditPlayer::Place(const EditHit& hit, double dt)
	{
		ReplayPlayer* player = PlayerFor(hit);

		if (!player)
		{
			return;
		}

		const double target = std::clamp(hit.Source, 0.0, std::max(player->GetLength(), 0.0));
		const double gap = target - player->GetTime();
		const double rate = std::abs(speed * (hit.Clip->Freeze ? 0.0 : hit.Clip->Speed));

		// Small forward steps play through (events fire); anything else seeks.
		if (playing && dt > 0.0 && gap > 0.0 && gap <= 2.0 * dt * rate + 0.05)
		{
			player->SetSpeed(1.0);
			player->Play();
			player->Update(gap);
			player->Pause();
		}

		if (std::abs(target - player->GetTime()) > Epsilon)
		{
			player->Seek(target);
		}
	}

	void EditPlayer::Preload(const EditSequence& sequence)
	{
		view.Next = nullptr;
		view.NextClip = NoClip;
		const EditClip* best = nullptr;
		int bestTrack = -1;
		// Background opens start further ahead, so a big recording is open by the preload window.
		const double ahead = desc.BackgroundOpen ? std::max(desc.OpenAheadSeconds, desc.PreloadSeconds) : desc.PreloadSeconds;

		for (std::size_t t = 0; t < sequence.Tracks.size(); ++t)
		{
			const EditTrack& track = sequence.Tracks[t];

			if (track.Kind != TrackKind::Video || track.Muted)
			{
				continue;
			}

			for (const EditClip& clip : track.Clips)
			{
				if (clip.Start > time + Epsilon && clip.Start - time <= ahead && (!best || clip.Start < best->Start))
				{
					const EditClip* top = nullptr;
					TopTrackAt(sequence, clip.Start + Epsilon, top);

					if (top == &clip && !IsNested(clip))
					{
						best = &clip;
						bestTrack = static_cast<int>(t);
					}
				}
			}
		}

		if (best && best->Start - time > desc.PreloadSeconds)
		{
			TryPlayer(best->Id); // Opening early; positioned once the preload window comes.
			return;
		}

		ReplayPlayer* player = best ? TryPlayer(best->Id) : nullptr; // Background: once it is open.

		if (!player)
		{
			return;
		}

		// Its camera at the cut is the layer's over it, if any (preloads around it look there).
		DriveCamera(sequence, bestTrack, *best, best->Start + Epsilon, best->SourceIn);

		// Positioned at its start once (frames decoded), so the cut needs no seek.
		const double start = std::clamp(best->SourceIn, 0.0, std::max(player->GetLength(), 0.0));

		if (std::abs(player->GetTime() - start) > Epsilon)
		{
			player->Pause();
			player->Seek(start);
		}

		view.Next = player;
		view.NextClip = best->Id;
		const std::uint64_t at = discontinuities + revision;

		if (preroll && best->Start - time <= prerollSeconds && (prerolled != best->Id || prerolledAt != at))
		{
			prerolled = best->Id;
			prerolledAt = at;
			preroll(*player, *best);
		}
	}

	void EditPlayer::Trim()
	{
		std::vector<std::pair<std::uint64_t, ClipId>> idle;

		for (const auto& [id, slot] : slots)
		{
			if (slot.LastUsed != frame && slot.Player && !slot.Opening.valid())
			{
				idle.emplace_back(slot.LastUsed, id);
			}
		}

		if (idle.size() <= desc.SparePlayers)
		{
			return;
		}

		std::sort(idle.begin(), idle.end());

		for (std::size_t i = 0; i + desc.SparePlayers < idle.size(); ++i)
		{
			slots.erase(idle[i].second);
		}
	}

	std::span<const AudioClip> EditPlayer::GetAudioClips()
	{
		const EditSequence* sequence = GetSequence();

		if (!sequence)
		{
			audio.clear();
			return audio;
		}

		if (audioDirty || revision != project->GetRevision())
		{
			audio = FlattenAudio(*project, *sequence);
			audioDirty = false;
		}

		return audio;
	}

	FxState EditPlayer::SampleFx(double at) const
	{
		const EditSequence* sequence = GetSequence();

		if (!sequence)
		{
			return {};
		}

		std::vector<FxEvent> events;

		for (const EditTrack& track : sequence->Tracks)
		{
			if (track.Kind == TrackKind::Fx && !track.Muted)
			{
				events.insert(events.end(), track.Fx.begin(), track.Fx.end());
			}
		}

		if (events.empty())
		{
			return {};
		}

		const EditProject& edit = *project;
		const auto sceneAge = [&](double spawn, double now) -> std::optional<double>
		{
			const EditHit hit = ResolveVideo(edit, *sequence, spawn);

			if (!hit.Clip)
			{
				return std::nullopt;
			}

			// The recording time the clip under the spawn shows, continued past its ends.
			const EditClip& clip = *hit.Clip;
			const double sourceNow = clip.SourceAt(hit.Time + (now - spawn));
			return std::abs(clip.Project.ToRecordingTime(sourceNow) - clip.Project.ToRecordingTime(hit.Source));
		};
		return EvaluateFx(events, at, sceneAge);
	}

	const EditView& EditPlayer::Update(double dt)
	{
		const EditSequence* sequence = GetSequence();

		if (!sequence)
		{
			return view;
		}

		if (revision != project->GetRevision())
		{
			Rebuild();
		}

		const double length = sequence->Length();
		dt = Finite(dt, 0.0);
		++frame;
		std::erase_if(abandoned,
			[](std::future<Opened>& opening)
			{
				return opening.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
			});

		if (playing && dt > 0.0)
		{
			time += dt * speed;

			// Pulled toward the master clock (the music as heard) so picture follows sound.
			if (clock && speed == 1.0)
			{
				if (const auto heard = clock(); heard && std::isfinite(*heard) && std::abs(*heard - time) <= MaxClockOffset)
				{
					time += (*heard - time) * std::min(1.0, dt * 10.0);
				}
			}

			if (time >= length || time <= 0.0)
			{
				time = std::clamp(time, 0.0, length);
				playing = false;
			}
		}

		time = std::clamp(time, 0.0, length);
		EditHit primary = ResolveVideo(*project, *sequence, time);
		EditHit secondary;
		float weight = 0.0f;
		float fade = 0.0f;
		Vec3 fadeColor{ 0.0f, 0.0f, 0.0f };

		// A transition into a top-level clip: from what showed before it (the clip before on
		// its track, played on past its end, or what is below) over Enter.Duration.
		if (primary.Clip && primary.Sequence == sequence && primary.Track >= 0)
		{
			const EditClip& clip = *primary.Clip;
			const Transition& t = clip.Enter;
			const double into = time - clip.Start;
			const bool blends = t.Kind == TransitionKind::Crossfade || t.Kind == TransitionKind::Fade;

			if (blends && t.Duration > 0.0 && into < t.Duration)
			{
				const EditTrack& track = sequence->Tracks[static_cast<std::size_t>(primary.Track)];
				std::optional<EditHit> outgoing;

				for (const EditClip& other : track.Clips)
				{
					if (other.Enabled && &other != &clip && std::abs(other.End() - clip.Start) < Epsilon)
					{
						outgoing = MakeHit(*project, *sequence, primary.Track, other, time, 0);
					}
				}

				if (!outgoing)
				{
					outgoing = ResolveVideo(*project, *sequence, time, primary.Track);
				}

				if (t.Kind == TransitionKind::Crossfade)
				{
					secondary = primary;
					primary = *outgoing;
					weight = static_cast<float>(std::clamp(into / t.Duration, 0.0, 1.0));
				}
				else
				{
					const double half = t.Duration * 0.5;
					fadeColor = t.Color;

					if (into < half)
					{
						primary = *outgoing;
						fade = static_cast<float>(std::clamp(into / half, 0.0, 1.0));
					}
					else
					{
						fade = static_cast<float>(std::clamp(1.0 - (into - half) / half, 0.0, 1.0));
					}
				}
			}
		}

		view.Transition = {};

		if (auto shader = FindShaderTransition(*project, *sequence, time))
		{
			view.Transition = shader->View;
			primary = shader->View.FromLive ? shader->From : shader->To;
			secondary = shader->View.FromLive ? shader->To : shader->From;
			weight = 0.0f;
			fade = 0.0f;
		}

		const EditClip* layer = DriveCamera(primary);
		const EditClip* secondaryLayer = DriveCamera(secondary);
		Place(primary, dt);
		Place(secondary, dt);
		view.CameraLayer = layer ? layer->Id : NoClip;
		view.CameraLayerSource = layer ? layer->SourceAt(primary.Time) : 0.0;
		view.SecondaryCameraLayer = secondaryLayer ? secondaryLayer->Id : NoClip;
		const ClipId primaryClip = primary.Clip ? primary.Clip->Id : NoClip;

		if (primaryClip != view.PrimaryClip)
		{
			++view.Switches;
		}

		view.Time = time;
		view.PrimaryClip = primaryClip;
		view.Primary = PlayerFor(primary);
		view.SecondaryClip = secondary.Clip ? secondary.Clip->Id : NoClip;
		view.Secondary = PlayerFor(secondary);
		view.Weight = weight;
		view.Transform = primary.Transform;
		view.SecondaryTransform = secondary.Transform;
		view.FadeColor = fadeColor;
		view.FadeAmount = fade;
		const EditHit& look = secondary.Clip && weight >= 0.5f ? secondary : primary;
		EffectState transitions = TransitionEffectsAt(*sequence, time);
		transitions.Fade = fade;
		transitions.FadeColor = fadeColor;
		view.Effects = CombineEffects(look.Effects, transitions);
		view.Speed = RecordingRate(primary);
		view.Lut.clear();

		if (!look.Lut.empty())
		{
			const BinItem* lut = project->FindBin(look.Lut);
			view.Lut = project->Resolve(lut ? lut->Path : look.Lut);
		}

		view.Texts = ResolveTexts(*project, *sequence, time);
		view.Shaders = ResolveShaders(*project, *sequence, time);
		view.Pictures = ResolvePictures(*project, *sequence, time);
		view.Objects = ResolveObjects(*project, primary);
		view.SecondaryObjects = ResolveObjects(*project, secondary);
		view.Fx = SampleFx(time);
		Preload(*sequence);
		Trim();
		return view;
	}

} // namespace Swim::Replay
