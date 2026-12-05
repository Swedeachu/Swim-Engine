#include "Engine/Systems/Replay/EditText.h"

#include "Engine/Systems/Replay/ReplayProject.h"

#include <algorithm>
#include <cmath>

namespace Swim::Replay
{

	using Tooling::Json;

	namespace
	{

		float Number(const Json& json, const char* field, float fallback, float low, float high)
		{
			if (!json.Contains(field) || !json[field].IsNumber() || !std::isfinite(json[field].AsNumber()))
			{
				return fallback;
			}

			return std::clamp(json[field].AsFloat(), low, high);
		}

		Vec3 Color(const Json& json, const char* field, Vec3 fallback)
		{
			if (!json[field].IsArray() || json[field].Size() != 3)
			{
				return fallback;
			}

			Vec3 c = Vec3FromJson(json[field], fallback);

			for (float& channel : c)
			{
				channel = std::clamp(std::isfinite(channel) ? channel : 0.0f, 0.0f, 64.0f);
			}

			return c;
		}

	} // namespace

	const char* ToString(TextAlign align)
	{
		switch (align)
		{
		case TextAlign::Left:
			return "left";
		case TextAlign::Right:
			return "right";
		default:
			return "center";
		}
	}

	bool ParseTextAlign(std::string_view text, TextAlign& align)
	{
		for (const TextAlign a : { TextAlign::Left, TextAlign::Center, TextAlign::Right })
		{
			if (text == ToString(a))
			{
				align = a;
				return true;
			}
		}

		return false;
	}

	Json ToJson(const TextLayer& t)
	{
		const TextLayer d;
		Json j = Json::MakeObject();
		j["text"] = t.Text;

		if (!t.Font.empty())
		{
			j["font"] = t.Font;
		}

		j["size"] = t.Size;
		j["color"] = ToJson(t.Color);

		if (t.Tracking != d.Tracking)
		{
			j["tracking"] = t.Tracking;
		}

		if (t.LineSpacing != d.LineSpacing)
		{
			j["lineSpacing"] = t.LineSpacing;
		}

		if (t.Align != d.Align)
		{
			j["align"] = ToString(t.Align);
		}

		if (t.Stroke > 0.0f)
		{
			j["stroke"] = t.Stroke;
			j["strokeColor"] = ToJson(t.StrokeColor);
		}

		if (t.Shadow.Opacity > 0.0f)
		{
			Json s = Json::MakeObject();
			s["opacity"] = t.Shadow.Opacity;
			s["distance"] = t.Shadow.Distance;
			s["angle"] = t.Shadow.Angle;
			s["softness"] = t.Shadow.Softness;
			s["color"] = ToJson(t.Shadow.Color);
			j["shadow"] = std::move(s);
		}

		if (t.Extrude > 0.0f)
		{
			j["extrude"] = t.Extrude;
		}

		if (!t.WorldPosition.Empty())
		{
			j["worldPosition"] = ToJson(t.WorldPosition);
		}

		if (!t.WorldRotation.Empty())
		{
			j["worldRotation"] = ToJson(t.WorldRotation);
		}

		if (!t.WorldScale.Empty())
		{
			j["worldScale"] = ToJson(t.WorldScale);
		}

		return j;
	}

	TextLayer TextLayerFromJson(const Json& j, TextLayer t)
	{
		if (!j.IsObject())
		{
			return t;
		}

		if (j["text"].IsString())
		{
			t.Text = j["text"].AsString();
		}

		if (j["font"].IsString())
		{
			t.Font = j["font"].AsString();
		}

		t.Size = Number(j, "size", t.Size, 0.001f, 4.0f);
		t.Color = Color(j, "color", t.Color);
		t.Tracking = Number(j, "tracking", t.Tracking, -1.0f, 4.0f);
		t.LineSpacing = Number(j, "lineSpacing", t.LineSpacing, 0.1f, 8.0f);

		if (j["align"].IsString())
		{
			ParseTextAlign(j["align"].AsString(), t.Align);
		}

		t.Stroke = Number(j, "stroke", t.Stroke, 0.0f, 0.2f);
		t.StrokeColor = Color(j, "strokeColor", t.StrokeColor);

		if (const Json& s = j["shadow"]; s.IsObject())
		{
			t.Shadow.Opacity = Number(s, "opacity", t.Shadow.Opacity, 0.0f, 1.0f);
			t.Shadow.Distance = Number(s, "distance", t.Shadow.Distance, 0.0f, 2.0f);
			t.Shadow.Angle = Number(s, "angle", t.Shadow.Angle, -360.0f, 360.0f);
			t.Shadow.Softness = Number(s, "softness", t.Shadow.Softness, 0.0f, 0.2f);
			t.Shadow.Color = Color(s, "color", t.Shadow.Color);
		}

		t.Extrude = Number(j, "extrude", t.Extrude, 0.0f, 4.0f);

		if (j.Contains("worldPosition"))
		{
			t.WorldPosition = Vec3TrackFromJson(j["worldPosition"]);
		}

		if (j.Contains("worldRotation"))
		{
			t.WorldRotation = Vec3TrackFromJson(j["worldRotation"]);
		}

		if (j.Contains("worldScale"))
		{
			t.WorldScale = FloatTrackFromJson(j["worldScale"]);
		}

		return t;
	}

} // namespace Swim::Replay
