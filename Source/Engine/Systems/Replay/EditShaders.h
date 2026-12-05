#pragma once

#include "Engine/Systems/Replay/EditEffects.h"
#include "Engine/Systems/Replay/ReplayTrack.h"
#include "Engine/Systems/Tooling/Json.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Swim::Replay
{

	// The live shader lab: user Slang shaders in the project's shaders/ folder, one folder per
	// shader (shaders/<id>/shader.slang plus effect.json, a package that can be copied to an
	// effect library as is), compiled and swapped in while the edit plays. The host
	// (Engine::ShaderLab) compiles and draws them; the project places them on the timeline as
	// shader clips.

	enum class ShaderKind : std::uint8_t
	{
		Screen, // A full-frame look over the finished picture: reads colour, depth, motion, normals, masks.
		Volume, // A raymarched volume in a placed box or sphere, depth-aware and lit (smoke, fog, energy).
		Object, // A surface look on the scene surfaces inside a placed box or sphere (an object's bounds).
	};

	const char* ToString(ShaderKind kind);

	bool ParseShaderKind(std::string_view text, ShaderKind& kind);

	enum class ShaderShape : std::uint8_t
	{
		Box,	// The unit cube -1..1, scaled by the placement.
		Sphere, // The unit sphere.
	};

	const char* ToString(ShaderShape shape);

	bool ParseShaderShape(std::string_view text, ShaderShape& shape);

	// A parameter as the shader declares it (its annotations).
	struct ShaderParamInfo
	{
		std::string Id; // Stable: keys and saved values use it.
		std::string Label;
		std::string Kind; // "float", "vector", "color", "bool", "enum", "texture".
		std::uint32_t Components = 1;
		float Min = 0.0f;
		float Max = 1.0f;
		std::vector<float> Default;
		std::vector<std::string> Options; // Enums.
		std::vector<std::string> Aliases; // Earlier ids.
	};

	Tooling::Json ToJson(const ShaderParamInfo& param);

	struct ShaderDiagnostic
	{
		std::string Severity; // "error" or "warning".
		std::string File;	  // Empty or the shader's own file.
		std::uint32_t Line = 0;
		std::uint32_t Column = 0;
		std::string Message;
	};

	Tooling::Json ToJson(const ShaderDiagnostic& diagnostic);

	// Reads slangc's diagnostics ("error[E30015]: text" then " --> file:line:column").
	std::vector<ShaderDiagnostic> ParseSlangDiagnostics(std::string_view log);

	struct ShaderStatus
	{
		std::string Id;
		std::string Name;
		ShaderKind Kind = ShaderKind::Screen;
		std::uint64_t Version = 0; // Good compiles so far; 0: none yet (nothing draws).
		bool Compiling = false;
		bool Disabled = false; // Turned off after a GPU fault or a frame over budget, until it compiles again.
		std::string DisabledReason;
		std::vector<ShaderParamInfo> Params; // Of the last good version.
		std::vector<ShaderDiagnostic> Errors; // Of the last compile (empty when it compiled).
	};

	Tooling::Json ToJson(const ShaderStatus& status);

	struct ShaderTemplate
	{
		std::string Id; // "smoke", "halftone", "glow"...
		std::string Name;
		ShaderKind Kind = ShaderKind::Screen;
		std::string Description;
	};

	struct ShaderCreateDesc
	{
		std::string Id; // Folder name: letters, digits, '-' and '_'.
		std::string Name;
		ShaderKind Kind = ShaderKind::Screen;
		std::string Template; // Empty: the kind's basic template.
		std::string Source;	  // Instead of a template.
	};

	// What the tools need from the host's shader lab. Owner (main) thread.
	class ShaderLabHost
	{

	  public:

		virtual ~ShaderLabHost() = default;

		virtual std::vector<std::string> List() const = 0;

		virtual std::optional<ShaderStatus> Status(std::string_view id) const = 0;

		virtual std::vector<ShaderTemplate> Templates() const = 0;

		// Writes the shader's folder and queues its first compile. Throws std::invalid_argument
		// for a bad or taken id or an unknown template.
		virtual ShaderStatus Create(const ShaderCreateDesc& desc) = 0;

		// The shader's source (empty for an unknown shader).
		virtual std::string Read(std::string_view id) const = 0;

		// Saves new source and queues a compile. Throws std::invalid_argument for an unknown id.
		virtual void Write(std::string_view id, std::string_view source) = 0;

		// done runs on the owner thread once the source as it is now has compiled or failed.
		virtual void WhenCompiled(std::string_view id, std::function<void(const ShaderStatus&)> done) = 0;
	};

	// A shader placed on the timeline: a clip on a video or adjustment track with no source.
	// Values, the placement and the step budget are keyed in the clip's own seconds (from its
	// start). Values not keyed use the shader's defaults.
	struct ShaderClip
	{
		std::string Shader; // The shader's id (shaders/<id>/).
		// By parameter id; vectors and colours keep one track per component ("id.0", "id.1"...).
		std::map<std::string, Track<float>> Values;
		std::map<std::string, std::string> Images; // Texture parameters: a bin item id or a file path.
		// Volumes and objects: where the unit shape sits in the scene.
		ShaderShape Shape = ShaderShape::Box;
		Track<Vec3> Position;
		Track<Vec3> Rotation; // Degrees: pitch, yaw, roll.
		Track<Vec3> Scale;	  // Half extents (default 1).
		std::uint32_t Steps = 64; // Raymarch steps per pixel (capped at 256).
		std::uint32_t Mask = 0;	  // Render mask layers it applies to (bits); 0: everything.
	};

	Tooling::Json ToJson(const ShaderClip& clip);

	ShaderClip ShaderClipFromJson(const Tooling::Json& json, ShaderClip base = {});

	// Keys a parameter at a clip time (values: its components). constant: one value for the
	// whole clip (the keys go). Throws std::invalid_argument for no values or non-finite ones.
	void KeyShaderValue(ShaderClip& clip, std::string_view id, const std::vector<float>& values, double time, bool constant = false);

	// A parameter's components at a clip time (empty when it is not keyed).
	std::vector<float> ShaderValueAt(const ShaderClip& clip, std::string_view id, std::uint32_t components, double time);

	// A shader clip showing at one time, as the host draws it.
	struct EditShaderView
	{
		std::uint64_t Clip = 0;
		std::string Track;
		std::string Shader;
		double Local = 0.0;	   // Seconds since the clip's start (its keys' time).
		double Progress = 0.0; // 0..1 over the clip.
		float Opacity = 1.0f;  // The clip transform's opacity.
		std::map<std::string, float> Values; // Keyed channels only: "id", or "id.N" per component.
		std::map<std::string, std::string> Images;
		ShaderShape Shape = ShaderShape::Box;
		Vec3 Position{ 0.0f, 0.0f, 0.0f };
		Vec3 Rotation{ 0.0f, 0.0f, 0.0f };
		Vec3 Scale{ 1.0f, 1.0f, 1.0f };
		std::uint32_t Steps = 64;
		std::uint32_t Mask = 0;
	};

} // namespace Swim::Replay
