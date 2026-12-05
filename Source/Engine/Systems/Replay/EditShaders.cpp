#include "Engine/Systems/Replay/EditShaders.h"

#include "Engine/Systems/Replay/ReplayProject.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <stdexcept>

namespace Swim::Replay
{

	using Tooling::Json;

	namespace
	{

		std::string Channel(std::string_view id, std::uint32_t component, std::uint32_t components)
		{
			return components <= 1 ? std::string(id) : std::string(id) + "." + std::to_string(component);
		}

		std::string_view Trim(std::string_view text)
		{
			while (!text.empty() && (text.front() == ' ' || text.front() == '\t'))
			{
				text.remove_prefix(1);
			}

			while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r'))
			{
				text.remove_suffix(1);
			}

			return text;
		}

	} // namespace

	const char* ToString(ShaderKind kind)
	{
		switch (kind)
		{
		case ShaderKind::Volume:
			return "volume";
		case ShaderKind::Object:
			return "object";
		default:
			return "screen";
		}
	}

	bool ParseShaderKind(std::string_view text, ShaderKind& kind)
	{
		for (const ShaderKind k : { ShaderKind::Screen, ShaderKind::Volume, ShaderKind::Object })
		{
			if (text == ToString(k))
			{
				kind = k;
				return true;
			}
		}

		return false;
	}

	const char* ToString(ShaderShape shape)
	{
		return shape == ShaderShape::Sphere ? "sphere" : "box";
	}

	bool ParseShaderShape(std::string_view text, ShaderShape& shape)
	{
		if (text == "box" || text == "sphere")
		{
			shape = text == "box" ? ShaderShape::Box : ShaderShape::Sphere;
			return true;
		}

		return false;
	}

	Json ToJson(const ShaderParamInfo& param)
	{
		Json j = Json::MakeObject();
		j["id"] = param.Id;
		j["label"] = param.Label;
		j["kind"] = param.Kind;
		j["components"] = param.Components;
		j["min"] = param.Min;
		j["max"] = param.Max;
		Json value = Json::MakeArray();

		for (const float v : param.Default)
		{
			value.Push(v);
		}

		j["default"] = std::move(value);

		if (!param.Options.empty())
		{
			Json options = Json::MakeArray();

			for (const std::string& option : param.Options)
			{
				options.Push(option);
			}

			j["options"] = std::move(options);
		}

		if (!param.Aliases.empty())
		{
			Json aliases = Json::MakeArray();

			for (const std::string& alias : param.Aliases)
			{
				aliases.Push(alias);
			}

			j["aliases"] = std::move(aliases);
		}

		return j;
	}

	Json ToJson(const ShaderDiagnostic& diagnostic)
	{
		Json j = Json::MakeObject();
		j["severity"] = diagnostic.Severity;
		j["line"] = diagnostic.Line;
		j["column"] = diagnostic.Column;
		j["message"] = diagnostic.Message;

		if (!diagnostic.File.empty())
		{
			j["file"] = diagnostic.File;
		}

		return j;
	}

	std::vector<ShaderDiagnostic> ParseSlangDiagnostics(std::string_view log)
	{
		std::vector<ShaderDiagnostic> out;
		ShaderDiagnostic* current = nullptr;
		std::size_t start = 0;

		while (start < log.size())
		{
			const std::size_t end = std::min(log.find('\n', start), log.size());
			const std::string_view line = Trim(log.substr(start, end - start));
			start = end + 1;

			// "error[E30015]: undefined identifier" or "error: text".
			for (const std::string_view severity : { std::string_view("error"), std::string_view("warning") })
			{
				if (line.substr(0, severity.size()) == severity && line.size() > severity.size() &&
					(line[severity.size()] == '[' || line[severity.size()] == ':'))
				{
					const std::size_t colon = line.find(": ");
					ShaderDiagnostic d;
					d.Severity = std::string(severity);
					d.Message = colon == std::string_view::npos ? std::string(line) : std::string(line.substr(colon + 2));
					out.push_back(std::move(d));
					current = &out.back();
				}
			}

			if (!current)
			{
				continue;
			}

			// " --> path:line:column" (the path may hold a drive colon).
			if (line.substr(0, 4) == "--> ")
			{
				const std::string_view where = line.substr(4);
				const std::size_t second = where.rfind(':');
				const std::size_t first = second == std::string_view::npos || second == 0 ? std::string_view::npos : where.rfind(':', second - 1);

				if (first != std::string_view::npos)
				{
					current->File = std::string(where.substr(0, first));
					current->Line = static_cast<std::uint32_t>(std::strtoul(std::string(where.substr(first + 1, second - first - 1)).c_str(), nullptr, 10));
					current->Column = static_cast<std::uint32_t>(std::strtoul(std::string(where.substr(second + 1)).c_str(), nullptr, 10));
				}
			}
			// "|     ^^^ undefined identifier 'foo'.": the detail under the source line.
			else if (line.size() > 1 && line[0] == '|')
			{
				const std::string_view rest = Trim(line.substr(1));
				const std::size_t text = rest.find_first_not_of("^~-");

				if (!rest.empty() && (rest[0] == '^' || rest[0] == '~') && text != std::string_view::npos)
				{
					const std::string_view detail = Trim(rest.substr(text));

					if (!detail.empty() && current->Message.find(detail) == std::string::npos)
					{
						current->Message = std::string(detail);
					}
				}
			}
		}

		return out;
	}

	Json ToJson(const ShaderStatus& status)
	{
		Json j = Json::MakeObject();
		j["id"] = status.Id;
		j["name"] = status.Name;
		j["kind"] = ToString(status.Kind);
		j["version"] = status.Version;
		j["compiling"] = status.Compiling;

		if (status.Disabled)
		{
			j["disabled"] = status.DisabledReason.empty() ? std::string("yes") : status.DisabledReason;
		}

		Json params = Json::MakeArray();

		for (const ShaderParamInfo& p : status.Params)
		{
			params.Push(ToJson(p));
		}

		j["params"] = std::move(params);
		Json errors = Json::MakeArray();

		for (const ShaderDiagnostic& d : status.Errors)
		{
			errors.Push(ToJson(d));
		}

		j["errors"] = std::move(errors);
		return j;
	}

	Json ToJson(const ShaderClip& clip)
	{
		Json j = Json::MakeObject();
		j["shader"] = clip.Shader;
		Json values = Json::MakeObject();

		for (const auto& [id, track] : clip.Values)
		{
			values[id] = Replay::ToJson(track);
		}

		j["values"] = std::move(values);

		if (!clip.Images.empty())
		{
			Json images = Json::MakeObject();

			for (const auto& [id, path] : clip.Images)
			{
				images[id] = path;
			}

			j["images"] = std::move(images);
		}

		j["shape"] = ToString(clip.Shape);
		j["position"] = Replay::ToJson(clip.Position);
		j["rotation"] = Replay::ToJson(clip.Rotation);
		j["scale"] = Replay::ToJson(clip.Scale);
		j["steps"] = clip.Steps;

		if (clip.Mask != 0)
		{
			j["mask"] = clip.Mask;
		}

		return j;
	}

	ShaderClip ShaderClipFromJson(const Json& j, ShaderClip c)
	{
		if (j.Contains("shader"))
		{
			c.Shader = j["shader"].AsString();
		}

		if (j["values"].IsObject())
		{
			for (const auto& [id, track] : j["values"].GetObject())
			{
				c.Values[id] = FloatTrackFromJson(track);
			}
		}

		if (j["images"].IsObject())
		{
			for (const auto& [id, path] : j["images"].GetObject())
			{
				c.Images[id] = path.AsString();
			}
		}

		if (j.Contains("shape") && !ParseShaderShape(j["shape"].AsString(), c.Shape))
		{
			throw std::invalid_argument("shape is box or sphere");
		}

		if (j.Contains("position"))
		{
			c.Position = Vec3TrackFromJson(j["position"]);
		}

		if (j.Contains("rotation"))
		{
			c.Rotation = Vec3TrackFromJson(j["rotation"]);
		}

		if (j.Contains("scale"))
		{
			c.Scale = Vec3TrackFromJson(j["scale"]);
		}

		if (j.Contains("steps"))
		{
			c.Steps = static_cast<std::uint32_t>(std::clamp(j["steps"].AsNumber(64.0), 1.0, 256.0));
		}

		if (j.Contains("mask"))
		{
			c.Mask = static_cast<std::uint32_t>(std::clamp(j["mask"].AsNumber(0.0), 0.0, 4294967295.0));
		}

		return c;
	}

	void KeyShaderValue(ShaderClip& clip, std::string_view id, const std::vector<float>& values, double time, bool constant)
	{
		if (id.empty() || values.empty() || values.size() > 4 || !std::isfinite(time) ||
			!std::all_of(values.begin(), values.end(),
				[](float v)
				{
					return std::isfinite(v);
				}))
		{
			throw std::invalid_argument("a parameter value is 1 to 4 finite numbers at a finite time");
		}

		const auto components = static_cast<std::uint32_t>(values.size());

		// A value of another size replaces the old channels.
		if (components > 1)
		{
			clip.Values.erase(std::string(id));
		}

		for (std::uint32_t c = components > 1 ? components : 0; c < 4; ++c)
		{
			clip.Values.erase(std::string(id) + "." + std::to_string(c));
		}

		for (std::uint32_t c = 0; c < components; ++c)
		{
			Track<float>& track = clip.Values[Channel(id, c, components)];

			if (constant)
			{
				track.Keys.clear();
				track.Set(0.0, values[c]);
			}
			else
			{
				track.Set(time, values[c]);
			}
		}
	}

	std::vector<float> ShaderValueAt(const ShaderClip& clip, std::string_view id, std::uint32_t components, double time)
	{
		std::vector<float> out;

		for (std::uint32_t c = 0; c < std::max(components, 1u); ++c)
		{
			auto found = clip.Values.find(Channel(id, c, components));

			if (found == clip.Values.end())
			{
				found = clip.Values.find(std::string(id)); // A scalar keyed for every component.
			}

			const auto value = found == clip.Values.end() ? std::nullopt : found->second.Evaluate(time);

			if (!value)
			{
				return {};
			}

			out.push_back(*value);
		}

		return out;
	}

} // namespace Swim::Replay
