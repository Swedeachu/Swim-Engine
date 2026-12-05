#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Swim::ShaderCompiler
{

	enum class ShaderLabParamKind : std::uint8_t
	{
		Float,	// [Param] on a float, int or uint.
		Vector, // [Param] on a float2..float4.
		Color,	// [Color] on a float3 or float4 (linear RGB, alpha 1 by default).
		Bool,	// [Toggle] on a bool, int or uint (0 or 1).
		Enum,	// [Choice] on an int or uint: the option index.
		Texture // [Image] on a uint: the texture slot the host binds (LabImage0..3).
	};

	// A field of a user shader's parameter struct annotated with a lab attribute
	// (ShaderLab.slang): [Param(id, label, min, max, default)], [Color(id, label, r, g, b)],
	// [Toggle(id, label, default)], [Choice(id, label, "A|B|C", default)], [Image(id, label)],
	// optionally [Alias("old id")] for a renamed parameter. Ids are stable across edits.
	struct ShaderLabParamReflection
	{
		std::string Id;
		std::string Label;
		std::string Field; // The struct field's name.
		ShaderLabParamKind Kind = ShaderLabParamKind::Float;
		std::string ScalarType;		  // "float32", "int32", "uint32" or "bool".
		std::uint32_t Offset = 0;	  // Bytes from the start of the struct.
		std::uint32_t Components = 1; // 1..4.
		double Min = 0.0;
		double Max = 1.0;
		std::vector<double> Default; // Components values.
		std::vector<std::string> Options;
		std::vector<std::string> Aliases;
		std::uint32_t Slot = 0; // Texture: its slot, in declaration order.
	};

	struct ShaderLabParamLayout
	{
		std::vector<ShaderLabParamReflection> Params;
		std::uint32_t Size = 0; // The struct's size in bytes (0: no parameter buffer).
		std::vector<std::string> Errors; // Annotations that do not fit their field.
	};

	// The parameters of the structured buffer named `buffer` (its element struct) in a Slang
	// reflection JSON. Empty when the JSON does not parse or has no such buffer.
	ShaderLabParamLayout FindShaderLabParams(std::string_view jsonText, std::string_view buffer = "LabParams");

} // namespace Swim::ShaderCompiler
