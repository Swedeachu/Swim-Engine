#include "Engine/Systems/Replay/EditObjects.h"

#include "Engine/Systems/Replay/ReplayProject.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace Swim::Replay
{

	using Tooling::Json;

	namespace
	{

		Json MaterialJson(const ObjectMaterial& m)
		{
			Json j = Json::MakeObject();

			if (!m.Tint.Empty())
			{
				j["tint"] = ToJson(m.Tint);
			}

			if (!m.Roughness.Empty())
			{
				j["roughness"] = ToJson(m.Roughness);
			}

			if (!m.Metallic.Empty())
			{
				j["metallic"] = ToJson(m.Metallic);
			}

			if (!m.Emissive.Empty())
			{
				j["emissive"] = ToJson(m.Emissive);
			}

			if (!m.Opacity.Empty())
			{
				j["opacity"] = ToJson(m.Opacity);
			}

			return j;
		}

		ObjectMaterial MaterialFromJson(const Json& j, ObjectMaterial m)
		{
			if (j.Contains("tint"))
			{
				m.Tint = Vec3TrackFromJson(j["tint"]);
			}

			if (j.Contains("roughness"))
			{
				m.Roughness = FloatTrackFromJson(j["roughness"]);
			}

			if (j.Contains("metallic"))
			{
				m.Metallic = FloatTrackFromJson(j["metallic"]);
			}

			if (j.Contains("emissive"))
			{
				m.Emissive = Vec3TrackFromJson(j["emissive"]);
			}

			if (j.Contains("opacity"))
			{
				m.Opacity = FloatTrackFromJson(j["opacity"]);
			}

			return m;
		}

		double Finite(const Json& j, const char* field, double fallback)
		{
			return j[field].IsNumber() && std::isfinite(j[field].AsNumber()) ? j[field].AsNumber() : fallback;
		}

		Vec3 ReadVector(const Json& value, bool uniform)
		{
			if (uniform && value.IsNumber() && std::isfinite(value.AsNumber()))
			{
				const float v = value.AsFloat();
				return { v, v, v };
			}

			if (!value.IsArray() || value.Size() != 3)
			{
				throw std::invalid_argument(uniform ? "give value as [x, y, z] or a number" : "give value as [x, y, z]");
			}

			const Vec3 v = Vec3FromJson(value, Vec3{ 0.0f, 0.0f, 0.0f });

			for (const float c : v)
			{
				if (!std::isfinite(c))
				{
					throw std::invalid_argument("value must be finite");
				}
			}

			return v;
		}

		float ReadNumber(const Json& value, float low, float high)
		{
			if (!value.IsNumber() || !std::isfinite(value.AsNumber()))
			{
				throw std::invalid_argument("give value as a number");
			}

			return std::clamp(value.AsFloat(), low, high);
		}

		template <typename T> void KeyTrack(Track<T>& track, double source, const T& value, EaseSpec ease, bool remove)
		{
			if (remove)
			{
				track.Remove(source);
			}
			else
			{
				track.Set(source, value, ease);
			}
		}

	} // namespace

	Json ToJson(const SceneObject& o)
	{
		Json j = Json::MakeObject();
		j["id"] = o.Id;
		j["name"] = o.Name;
		j["model"] = o.Model;

		if (!o.Visible)
		{
			j["visible"] = false;
		}

		if (!o.Position.Empty())
		{
			j["position"] = ToJson(o.Position);
		}

		if (!o.Rotation.Empty())
		{
			j["rotation"] = ToJson(o.Rotation);
		}

		if (!o.Scale.Empty())
		{
			j["scale"] = ToJson(o.Scale);
		}

		if (o.Material)
		{
			j["material"] = MaterialJson(*o.Material);
		}

		if (o.Animation)
		{
			Json a = Json::MakeObject();
			a["clip"] = o.Animation->Clip;
			a["start"] = o.Animation->Start;
			a["speed"] = o.Animation->Speed;
			a["offset"] = o.Animation->Offset;
			a["loop"] = o.Animation->Loop;
			j["animation"] = std::move(a);
		}

		return j;
	}

	SceneObject SceneObjectFromJson(const Json& j, SceneObject o)
	{
		if (!j.IsObject())
		{
			return o;
		}

		if (j["id"].IsString())
		{
			o.Id = j["id"].AsString();
		}

		if (j["name"].IsString())
		{
			o.Name = j["name"].AsString();
		}

		if (j["model"].IsString())
		{
			o.Model = j["model"].AsString();
		}

		o.Visible = j["visible"].AsBool(o.Visible);

		if (j.Contains("position"))
		{
			o.Position = Vec3TrackFromJson(j["position"]);
		}

		if (j.Contains("rotation"))
		{
			o.Rotation = Vec3TrackFromJson(j["rotation"]);
		}

		if (j.Contains("scale"))
		{
			o.Scale = Vec3TrackFromJson(j["scale"]);
		}

		if (j.Contains("material"))
		{
			if (j["material"].IsObject())
			{
				o.Material = MaterialFromJson(j["material"], o.Material.value_or(ObjectMaterial{}));
			}
			else
			{
				o.Material.reset();
			}
		}

		if (j.Contains("animation"))
		{
			if (const Json& a = j["animation"]; a.IsObject())
			{
				ObjectAnimation anim = o.Animation.value_or(ObjectAnimation{});

				if (a["clip"].IsString())
				{
					anim.Clip = a["clip"].AsString();
				}

				anim.Start = Finite(a, "start", anim.Start);
				anim.Speed = static_cast<float>(std::clamp(Finite(a, "speed", anim.Speed), -16.0, 16.0));
				anim.Offset = Finite(a, "offset", anim.Offset);
				anim.Loop = a["loop"].AsBool(anim.Loop);
				o.Animation = std::move(anim);
			}
			else
			{
				o.Animation.reset();
			}
		}

		return o;
	}

	void KeyObject(SceneObject& o, std::string_view channel, double source, const Json& value, EaseSpec ease, bool remove)
	{
		if (!std::isfinite(source))
		{
			throw std::invalid_argument("the key time must be finite");
		}

		if (channel == "position" || channel == "rotation" || channel == "scale")
		{
			Track<Vec3>& track = channel == "position" ? o.Position : channel == "rotation" ? o.Rotation : o.Scale;
			KeyTrack(track, source, remove ? Vec3{} : ReadVector(value, channel == "scale"), ease, remove);
			return;
		}

		if (channel != "tint" && channel != "emissive" && channel != "roughness" && channel != "metallic" && channel != "opacity")
		{
			throw std::invalid_argument("unknown channel " + std::string(channel));
		}

		ObjectMaterial& m = o.Material ? *o.Material : o.Material.emplace();

		if (channel == "tint" || channel == "emissive")
		{
			KeyTrack(channel == "tint" ? m.Tint : m.Emissive, source, remove ? Vec3{} : ReadVector(value, false), ease, remove);
			return;
		}

		Track<float>& track = channel == "roughness" ? m.Roughness : channel == "metallic" ? m.Metallic : m.Opacity;
		KeyTrack(track, source, remove ? 0.0f : ReadNumber(value, 0.0f, 1.0f), ease, remove);
	}

	EditObjectView EvaluateObject(const SceneObject& o, double source)
	{
		EditObjectView v;
		v.Object = o.Id;
		v.Name = o.Name;
		v.Model = o.Model;
		v.Position = o.Position.Evaluate(source).value_or(v.Position);
		v.Rotation = o.Rotation.Evaluate(source).value_or(v.Rotation);
		v.Scale = o.Scale.Evaluate(source).value_or(v.Scale);

		if (o.Material)
		{
			v.Tint = o.Material->Tint.Evaluate(source);
			v.Roughness = o.Material->Roughness.Evaluate(source);
			v.Metallic = o.Material->Metallic.Evaluate(source);
			v.Emissive = o.Material->Emissive.Evaluate(source);
			v.Opacity = o.Material->Opacity.Evaluate(source);
		}

		if (o.Animation)
		{
			v.Animate = true;
			v.AnimationClip = o.Animation->Clip;
			v.AnimationTime = (source - o.Animation->Start) * o.Animation->Speed + o.Animation->Offset;
			v.Loop = o.Animation->Loop;
		}

		return v;
	}

} // namespace Swim::Replay
