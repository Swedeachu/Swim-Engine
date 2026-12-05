#include "Engine/Systems/Replay/EditCameraPaths.h"

#include "Engine/Systems/Replay/EditOps.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <stdexcept>

namespace Swim::Replay
{

	namespace
	{

		template <typename F> void ForEachTrack(CameraRig& rig, F&& f)
		{
			f(rig.Position);
			f(rig.Rotation);
			f(rig.Fov);
			f(rig.Roll);
			f(rig.LookAt);
		}

		template <typename F> void ForEachTrack(const CameraRig& rig, F&& f)
		{
			f(rig.Position);
			f(rig.Rotation);
			f(rig.Fov);
			f(rig.Roll);
			f(rig.LookAt);
		}

		std::vector<double> KeyTimes(const CameraRig& rig)
		{
			std::vector<double> times;
			ForEachTrack(rig,
				[&](const auto& track)
				{
					for (const auto& k : track.Keys)
					{
						times.push_back(k.Time);
					}
				});
			std::sort(times.begin(), times.end());
			times.erase(std::unique(times.begin(), times.end(),
							[](double a, double b)
							{
								return std::abs(a - b) <= 1.0e-6;
							}),
				times.end());
			return times;
		}

		CameraRig& RequirePath(ReplayProject& project, const std::string& path)
		{
			const auto it = project.Cameras.find(path);

			if (!IsCameraPath(path) || it == project.Cameras.end())
			{
				throw std::invalid_argument("no camera path " + path);
			}

			return it->second;
		}

		// Every keyed track of a rig (ForEachTrack is the path channels only).
		template <typename Rig, typename F> void ForEveryTrack(Rig& rig, F&& f)
		{
			f(rig.Position);
			f(rig.Rotation);
			f(rig.Progress);
			f(rig.LookAt);
			f(rig.LookDirection);
			f(rig.LookProgress);
			f(rig.Fov);
			f(rig.Roll);
			f(rig.FocusDistance);
			f(rig.Aperture);
			f(rig.OrbitCenter);
			f(rig.OrbitRadius);
			f(rig.OrbitHeight);
			f(rig.OrbitAngle);
			f(rig.OrbitSpeed);
			f(rig.SwayRotation);
			f(rig.SwayPosition);
			f(rig.SwayFrequency);
			f(rig.SwayReact);
		}

		// A camera that moves: keys to fly between, a path or an orbit.
		bool Moves(const CameraRig& rig)
		{
			bool keyed = false;
			ForEveryTrack(rig,
				[&](const auto& track)
				{
					keyed = keyed || track.Keys.size() >= 2;
				});
			return keyed || !rig.Path.empty() || rig.IsOrbit();
		}

		CameraLayer& RequireLayer(EditClip& clip)
		{
			if (!clip.Camera)
			{
				throw std::invalid_argument("not a camera layer");
			}

			return *clip.Camera;
		}

		// A layer's source seconds at a sequence time, and back.
		double LayerSource(const EditClip& clip, double time)
		{
			if (!std::isfinite(time))
			{
				throw std::invalid_argument("the key time must be finite");
			}

			return clip.SourceAt(time);
		}

		double LayerTime(const EditClip& clip, double source)
		{
			return clip.Freeze || clip.Speed == 0.0 ? clip.Start : clip.Start + (source - clip.SourceIn) / clip.Speed;
		}

		double LayerTolerance(const EditClip& clip, double tolerance)
		{
			return tolerance * (clip.Freeze ? 1.0 : std::max(std::abs(clip.Speed), 1.0e-3));
		}

		std::string NewPathName(const ReplayProject& project)
		{
			int n = 1;

			for (const auto& [name, rig] : project.Cameras)
			{
				if (IsCameraPath(name))
				{
					n = std::max(n, std::atoi(name.c_str() + CameraPathPrefix.size()) + 1);
				}
			}

			return std::string(CameraPathPrefix) + std::to_string(n);
		}

	} // namespace

	bool IsCameraPath(std::string_view rig)
	{
		return rig.starts_with(CameraPathPrefix);
	}

	std::vector<CameraPathView> ListCameraPaths(const ReplayProject& project)
	{
		std::vector<CameraPathView> paths;

		for (const auto& [name, rig] : project.Cameras)
		{
			if (!IsCameraPath(name))
			{
				continue;
			}

			CameraPathView v;
			v.Name = name;
			v.Keys = KeyTimes(rig);

			if (!v.Keys.empty())
			{
				v.First = v.Keys.front();
				v.Last = v.Keys.back();
			}

			paths.push_back(std::move(v));
		}

		std::stable_sort(paths.begin(), paths.end(),
			[](const CameraPathView& a, const CameraPathView& b)
			{
				return a.First < b.First;
			});

		// A later path cuts to itself.
		for (std::size_t i = 0; i < paths.size(); ++i)
		{
			CameraPathView& p = paths[i];
			p.Start = p.First;
			p.End = p.Last;

			for (std::size_t j = i + 1; j < paths.size(); ++j)
			{
				if (paths[j].Keys.size() >= 2 && paths[j].First > p.Start)
				{
					p.End = std::min(p.End, paths[j].First);
					break;
				}
			}

			p.End = std::max(p.End, p.Start);
		}

		return paths;
	}

	void SyncCameraPaths(ReplayProject& project)
	{
		std::erase_if(project.Shots,
			[](const Shot& shot)
			{
				return IsCameraPath(shot.Name);
			});

		for (const CameraPathView& p : ListCameraPaths(project))
		{
			if (p.End > p.Start)
			{
				Shot shot;
				shot.Name = p.Name;
				shot.Camera = p.Name;
				shot.Start = p.Start;
				shot.End = p.End;
				project.SetShot(std::move(shot));
			}
		}
	}

	std::string AddCameraPath(ReplayProject& project)
	{
		const std::string name = NewPathName(project);
		project.Cameras[name].Name = name;
		return name;
	}

	void KeyCameraPath(ReplayProject& project, const std::string& path, double source, const CameraPathKey& key, EaseSpec ease)
	{
		if (!IsCameraPath(path))
		{
			throw std::invalid_argument("camera path names start with " + std::string(CameraPathPrefix));
		}

		if (!std::isfinite(source))
		{
			throw std::invalid_argument("the key time must be finite");
		}

		CameraRig& rig = project.Cameras[path];
		rig.Name = path;

		if (key.Position)
		{
			rig.Position.Set(source, *key.Position, ease);
		}

		if (key.Rotation)
		{
			rig.Aim = CameraAim::Rotation;
			rig.Rotation.Set(source, *key.Rotation, ease);
		}

		if (key.Fov)
		{
			rig.Fov.Set(source, std::clamp(*key.Fov, 1.0f, 170.0f), ease);
		}

		if (key.Roll)
		{
			rig.Roll.Set(source, *key.Roll, ease);
		}

		SyncCameraPaths(project);
	}

	bool RemoveCameraPathKey(ReplayProject& project, const std::string& path, double source, double tolerance)
	{
		bool removed = false;
		ForEachTrack(RequirePath(project, path),
			[&](auto& track)
			{
				removed = track.Remove(source, tolerance) || removed;
			});
		SyncCameraPaths(project);
		return removed;
	}

	bool MoveCameraPathKey(ReplayProject& project, const std::string& path, double from, double to, double tolerance)
	{
		if (!std::isfinite(to))
		{
			throw std::invalid_argument("the key time must be finite");
		}

		bool moved = false;
		ForEachTrack(RequirePath(project, path),
			[&](auto& track)
			{
				for (std::size_t i = 0; i < track.Keys.size(); ++i)
				{
					if (std::abs(track.Keys[i].Time - from) <= tolerance)
					{
						auto key = track.Keys[i];
						track.Keys.erase(track.Keys.begin() + static_cast<std::ptrdiff_t>(i));
						const std::size_t at = track.Set(to, key.Data, key.Interp);

						if (at < track.Keys.size())
						{
							key.Time = track.Keys[at].Time;
							track.Keys[at] = key;
						}

						moved = true;
						break;
					}
				}
			});
		SyncCameraPaths(project);
		return moved;
	}

	bool RemoveCameraPath(ReplayProject& project, const std::string& path)
	{
		const bool removed = IsCameraPath(path) && project.Cameras.erase(path) > 0;
		SyncCameraPaths(project);
		return removed;
	}

	void StitchCameraPaths(ReplayProject& project, const std::string& first, const std::string& second)
	{
		if (first == second)
		{
			throw std::invalid_argument("stitch two different paths");
		}

		CameraRig& a = RequirePath(project, first);
		CameraRig& b = RequirePath(project, second);
		const auto copy = [](auto& to, const auto& from)
		{
			for (const auto& k : from.Keys)
			{
				const std::size_t at = to.Set(k.Time, k.Data, k.Interp);

				if (at < to.Keys.size())
				{
					auto key = k;
					key.Time = to.Keys[at].Time;
					to.Keys[at] = key;
				}
			}
		};
		copy(a.Position, b.Position);
		copy(a.Rotation, b.Rotation);
		copy(a.Fov, b.Fov);
		copy(a.Roll, b.Roll);
		copy(a.LookAt, b.LookAt);

		if (!b.Rotation.Empty())
		{
			a.Aim = CameraAim::Rotation;
		}

		project.Cameras.erase(second);
		SyncCameraPaths(project);
	}

	std::size_t MigrateDirectorRigs(ReplayProject& project)
	{
		std::size_t made = 0;
		std::vector<std::string> rigs;

		for (const CameraCut& cut : project.Cuts)
		{
			const auto it = project.Cameras.find(cut.Camera);

			if (it != project.Cameras.end() && !IsCameraPath(cut.Camera) && KeyTimes(it->second).size() >= 2 &&
				std::find(rigs.begin(), rigs.end(), cut.Camera) == rigs.end())
			{
				rigs.push_back(cut.Camera);
			}
		}

		for (const std::string& old : rigs)
		{
			const std::string name = NewPathName(project);
			CameraRig rig = project.Cameras[old];
			rig.Name = name;
			project.Cameras[name] = std::move(rig);
			project.Cameras.erase(old);

			// Its cuts, and the cut back to the recorded view right after each.
			std::vector<CameraCut> kept;

			for (std::size_t i = 0; i < project.Cuts.size(); ++i)
			{
				if (project.Cuts[i].Camera == old)
				{
					if (i + 1 < project.Cuts.size() && project.Cuts[i + 1].Camera.empty())
					{
						++i;
					}

					continue;
				}

				kept.push_back(project.Cuts[i]);
			}

			project.Cuts = std::move(kept);

			for (Shot& shot : project.Shots)
			{
				if (shot.Camera == old)
				{
					shot.Camera = name;
				}
			}

			++made;
		}

		SyncCameraPaths(project);
		return made;
	}

	std::vector<CameraLayerKey> ListCameraLayerKeys(const EditClip& layer)
	{
		std::vector<CameraLayerKey> keys;

		if (!layer.Camera)
		{
			return keys;
		}

		const CameraRig& rig = layer.Camera->Rig;
		std::vector<double> times;
		ForEveryTrack(rig,
			[&](const auto& track)
			{
				for (const auto& k : track.Keys)
				{
					times.push_back(k.Time);
				}
			});
		std::sort(times.begin(), times.end());
		times.erase(std::unique(times.begin(), times.end(),
						[](double a, double b)
						{
							return std::abs(a - b) <= 1.0e-6;
						}),
			times.end());

		for (const double source : times)
		{
			CameraLayerKey k;
			k.Source = source;
			k.Time = LayerTime(layer, source);
			k.Position = rig.Position.Evaluate(source);
			k.Rotation = rig.Rotation.Evaluate(source);
			keys.push_back(k);
		}

		return keys;
	}

	void KeyCameraLayer(EditClip& layer, double time, const CameraPathKey& key, EaseSpec ease)
	{
		CameraRig& rig = RequireLayer(layer).Rig;
		const double source = LayerSource(layer, time);

		if (key.Position)
		{
			rig.Position.Set(source, *key.Position, ease);
		}

		if (key.Rotation)
		{
			rig.Aim = CameraAim::Rotation;
			rig.Rotation.Set(source, *key.Rotation, ease);
		}

		if (key.Fov)
		{
			rig.Fov.Set(source, std::clamp(*key.Fov, 1.0f, 170.0f), ease);
		}

		if (key.Roll)
		{
			rig.Roll.Set(source, *key.Roll, ease);
		}
	}

	bool RemoveCameraLayerKey(EditClip& layer, double time, double tolerance)
	{
		const double source = LayerSource(layer, time);
		const double within = LayerTolerance(layer, tolerance);
		bool removed = false;
		ForEveryTrack(RequireLayer(layer).Rig,
			[&](auto& track)
			{
				removed = track.Remove(source, within) || removed;
			});
		return removed;
	}

	bool MoveCameraLayerKey(EditClip& layer, double from, double to, double tolerance)
	{
		const double source = LayerSource(layer, from);
		const double target = LayerSource(layer, to);
		const double within = LayerTolerance(layer, tolerance);
		bool moved = false;
		ForEveryTrack(RequireLayer(layer).Rig,
			[&](auto& track)
			{
				for (std::size_t i = 0; i < track.Keys.size(); ++i)
				{
					if (std::abs(track.Keys[i].Time - source) <= within)
					{
						auto key = track.Keys[i];
						track.Keys.erase(track.Keys.begin() + static_cast<std::ptrdiff_t>(i));
						const std::size_t at = track.Set(target, key.Data, key.Interp);

						if (at < track.Keys.size())
						{
							key.Time = track.Keys[at].Time;
							key.Anchor.reset();
							track.Keys[at] = key;
						}

						moved = true;
						break;
					}
				}
			});
		return moved;
	}

	Tooling::Json ToJson(const CameraLayer& layer)
	{
		ReplayProject project;
		CameraRig rig = layer.Rig;
		rig.Name = rig.Name.empty() ? "layer" : rig.Name;
		project.Cameras[rig.Name] = std::move(rig);
		project.Paths = layer.Paths;
		const Tooling::Json saved = project.ToJson();
		Tooling::Json j = Tooling::Json::MakeObject();
		j["rig"] = saved["cameras"][std::size_t{ 0 }];
		j["paths"] = saved["paths"];
		return j;
	}

	CameraLayer CameraLayerFromJson(const Tooling::Json& json)
	{
		Tooling::Json saved = Tooling::Json::MakeObject();
		Tooling::Json cameras = Tooling::Json::MakeArray();
		Tooling::Json rig = json["rig"].IsObject() ? json["rig"] : Tooling::Json::MakeObject();

		if (rig["name"].AsString().empty())
		{
			rig["name"] = "layer";
		}

		cameras.Push(std::move(rig));
		saved["cameras"] = std::move(cameras);

		if (json["paths"].IsObject())
		{
			saved["paths"] = json["paths"];
		}

		ReplayProject project = ReplayProject::FromJson(saved);
		CameraLayer layer;
		layer.Rig = std::move(project.Cameras.begin()->second);
		layer.Paths = std::move(project.Paths);
		return layer;
	}

	namespace
	{

		// A camera of a clip's project over source seconds [From, To).
		struct ShownCamera
		{
			CameraLayer Layer;
			double From = 0.0;
			double To = 0.0;
			bool Path = false; // A path (shown by a shot): over the cut cameras.
		};

		CameraLayer LayerOf(const ReplayProject& project, const CameraRig& rig)
		{
			CameraLayer layer;
			layer.Rig = rig;

			for (const std::string* name : { &rig.Path, &rig.LookPath })
			{
				if (const auto found = project.Paths.find(*name); !name->empty() && found != project.Paths.end())
				{
					layer.Paths[*name] = found->second;
				}
			}

			return layer;
		}

		// Takes the moving cameras out of a recording clip's project, with where they showed.
		std::vector<ShownCamera> TakeCameras(ReplayProject& project)
		{
			std::vector<ShownCamera> shown;
			constexpr double Forever = 1.0e9;
			bool cutsChanged = false;

			for (std::size_t i = 0; i < project.Cuts.size(); ++i)
			{
				CameraCut& cut = project.Cuts[i];
				const auto rig = project.Cameras.find(cut.Camera);

				if (cut.Camera.empty() || IsCameraPath(cut.Camera) || rig == project.Cameras.end() || !Moves(rig->second))
				{
					continue;
				}

				ShownCamera s;
				s.Layer = LayerOf(project, rig->second);
				s.From = cut.Time;
				s.To = i + 1 < project.Cuts.size() ? project.Cuts[i + 1].Time : Forever;
				shown.push_back(std::move(s));
				cut.Camera.clear(); // The recorded view under the layer.
				cutsChanged = true;
			}

			if (cutsChanged)
			{
				// Drop the cuts that no longer change the camera.
				std::vector<CameraCut> kept;

				for (const CameraCut& cut : project.Cuts)
				{
					const bool same = kept.empty() ? cut.Camera.empty() : kept.back().Camera == cut.Camera;

					if (!same)
					{
						kept.push_back(cut);
					}
				}

				project.Cuts = std::move(kept);
			}

			// Cameras nothing shows any more (unless a shot or cut still names them).
			for (const ShownCamera& s : shown)
			{
				const std::string& name = s.Layer.Rig.Name;
				const bool used = std::any_of(project.Cuts.begin(), project.Cuts.end(),
									  [&](const CameraCut& c)
									  {
										  return c.Camera == name;
									  }) ||
					std::any_of(project.Shots.begin(), project.Shots.end(),
						[&](const Shot& shot)
						{
							return shot.Camera == name;
						});

				if (!used)
				{
					project.Cameras.erase(name);
				}
			}

			for (const CameraPathView& p : ListCameraPaths(project))
			{
				ShownCamera s;
				s.Layer = LayerOf(project, project.Cameras.at(p.Name));
				s.From = p.Start;
				s.To = p.End;
				s.Path = true;
				shown.push_back(std::move(s));
			}

			for (const ShownCamera& s : shown)
			{
				if (s.Path)
				{
					RemoveCameraPath(project, s.Layer.Rig.Name);
				}
			}

			return shown;
		}

		bool Free(const EditTrack& track, double from, double to)
		{
			return std::none_of(track.Clips.begin(), track.Clips.end(),
				[&](const EditClip& c)
				{
					return c.Start < to - 1.0e-9 && c.End() > from + 1.0e-9;
				});
		}

		int TrackIndex(const EditSequence& sequence, std::string_view id)
		{
			for (std::size_t i = 0; i < sequence.Tracks.size(); ++i)
			{
				if (sequence.Tracks[i].Id == id)
				{
					return static_cast<int>(i);
				}
			}

			return -1;
		}

		// A camera track in the band right above a video track (up to the next video track)
		// free over [from, to), at index above floor; made at the top of the band when none is.
		int CameraTrackOver(EditSequence& sequence, int video, int floor, double from, double to)
		{
			int limit = static_cast<int>(sequence.Tracks.size());

			for (int k = video + 1; k < limit; ++k)
			{
				if (sequence.Tracks[static_cast<std::size_t>(k)].Kind == TrackKind::Video)
				{
					limit = k;
					break;
				}
			}

			for (int k = std::max(video, floor) + 1; k < limit; ++k)
			{
				const EditTrack& t = sequence.Tracks[static_cast<std::size_t>(k)];

				if (t.Kind == TrackKind::Camera && Free(t, from, to))
				{
					return k;
				}
			}

			AddTrack(sequence, TrackKind::Camera);
			EditTrack track = std::move(sequence.Tracks.back());
			sequence.Tracks.pop_back();
			sequence.Tracks.insert(sequence.Tracks.begin() + limit, std::move(track));
			return limit;
		}

	} // namespace

	std::size_t MigrateCameraLayers(EditProject& project)
	{
		std::size_t made = 0;

		for (EditSequence& sequence : project.Sequences)
		{
			std::vector<std::pair<std::string, ClipId>> clips;

			for (const EditTrack& track : sequence.Tracks)
			{
				if (track.Kind != TrackKind::Video)
				{
					continue;
				}

				for (const EditClip& clip : track.Clips)
				{
					if (!clip.Source.empty() && !clip.Source.starts_with("seq:"))
					{
						clips.emplace_back(track.Id, clip.Id);
					}
				}
			}

			for (const auto& [trackId, clipId] : clips)
			{
				EditClip* found = sequence.FindClip(clipId);

				if (!found)
				{
					continue;
				}

				std::vector<ShownCamera> shown = TakeCameras(found->Project);

				if (shown.empty())
				{
					continue;
				}

				const EditClip clip = *found; // Tracks move as camera tracks are added.
				int floor = -1;

				for (ShownCamera& s : shown)
				{
					EditClip layer;
					layer.Id = project.NewClipId();
					layer.Name = s.Path ? "Camera path" : s.Layer.Rig.Name;
					layer.Camera = std::move(s.Layer);
					layer.Speed = clip.Freeze ? 1.0 : clip.Speed;
					const double from = std::max(s.From, clip.SourceLow());
					const double to = std::min(s.To, clip.SourceHigh());

					if (!clip.Freeze && clip.Speed != 0.0 && to > from + 1.0e-6)
					{
						const double a = clip.Start + (from - clip.SourceIn) / clip.Speed;
						const double b = clip.Start + (to - clip.SourceIn) / clip.Speed;
						layer.Start = std::min(a, b);
						layer.Duration = std::abs(b - a);
						layer.SourceIn = clip.SourceAt(layer.Start);
					}
					else
					{
						// Never showed in the clip: kept, switched off, over the clip.
						layer.Start = clip.Start;
						layer.Duration = clip.Duration;
						layer.SourceIn = clip.SourceIn;
						layer.Enabled = false;
					}

					const int video = TrackIndex(sequence, trackId);
					const int at = CameraTrackOver(sequence, video, s.Path ? floor : -1, layer.Start, layer.End());

					if (!s.Path)
					{
						floor = std::max(floor, at);
					}

					EditTrack& track = sequence.Tracks[static_cast<std::size_t>(at)];
					track.Clips.push_back(std::move(layer));
					track.Sort();
					++made;
				}
			}
		}

		return made;
	}

} // namespace Swim::Replay
