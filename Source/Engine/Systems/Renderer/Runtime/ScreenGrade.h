#pragma once

#include "Engine/Systems/Renderer/Runtime/RenderSettings.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace Engine
{

	// A 3D colour lookup table: Size^3 RGB entries, red fastest, then green, then blue. Input
	// and output are display-encoded (sRGB), as creative LUTs are authored; DomainMin/Max map
	// the input range.
	struct ColorLut
	{
		std::uint32_t Size = 0;
		std::array<float, 3> DomainMin{ 0.0f, 0.0f, 0.0f };
		std::array<float, 3> DomainMax{ 1.0f, 1.0f, 1.0f };
		std::vector<std::array<float, 3>> Data;

		// The table at an encoded colour (trilinear, clamped to the domain).
		std::array<float, 3> Sample(const std::array<float, 3>& encoded) const;
	};

	// Parses a .cube file's text (LUT_3D_SIZE 2..65, DOMAIN_MIN/MAX, TITLE and comments).
	// Empty with the reason in error on anything else (1D tables included).
	std::shared_ptr<const ColorLut> ParseCubeLut(std::string_view text, std::string* error = nullptr);

	std::shared_ptr<const ColorLut> LoadCubeLut(const std::filesystem::path& path, std::string* error = nullptr);

	// An identity table of the size (tests, and a starting point for tools).
	std::shared_ptr<const ColorLut> IdentityLut(std::uint32_t size);

	// ScreenEffects.slang's grade and hit-effect parameters (a structured buffer).
	struct GpuScreenGrade
	{
		float Lift[4];
		float InvGamma[4];
		float Gain[4];
		float WhiteBalance[12]; // Three rows (w unused), linear Rec.709.
		float Tone[4];			// Saturation, vibrance, contrast, pivot.
		float Shadow[4];
		float Mid[4];
		float High[4];
		float Misc[4];	 // Shoulder, LUT blend, LUT size, grain.
		float LutMin[4]; // Domain.
		float LutMax[4];
		float Misc2[4];			 // Sharpen, grain seed, retro pixel size, scanlines.
		std::uint32_t Counts[4]; // Flags, shockwaves, sparks, 0.
		float Shockwaves[16][4]; // Per wave: (centre px x, y, radius px, thickness px), (strength, 0, 0, 0).
		float Flare[2][4];		 // (centre px x, y, core radius px, brightness), (linear rgb, streak); off at 0 brightness.
		float Misc3[4];			 // Downscale (1 = off), composite bleed, crisp, phosphor mask.
		float Misc4[4];			 // Curve, dot crawl, 0, 0.
	};

	static_assert(sizeof(GpuScreenGrade) == 560);

	constexpr std::uint32_t ScreenGradeColorFlag = 1u; // The colour operations run.
	constexpr std::uint32_t ScreenGradeLutFlag = 2u;
	constexpr std::uint32_t MaxScreenShockwaves = 8;
	constexpr std::uint32_t MaxScreenSparks = 512;

	// The colour part of the parameters (no hit effects).
	GpuScreenGrade BuildScreenGrade(const RenderSettings::ColorGradeSettings& grade);

	// What the pass does to one linear colour (no sharpening or grain, which need
	// neighbours and position): the CPU definition the shader follows.
	std::array<float, 3> ApplyColorGrade(const GpuScreenGrade& params, const ColorLut* lut, const std::array<float, 3>& linear);

	// One spark as a pixel segment and its colour (rgb times brightness, w = width px).
	struct GpuSparkSegment
	{
		float Points[4]; // x0, y0, x1, y1 in pixels.
		float Color[4];
	};

	static_assert(sizeof(GpuSparkSegment) == 32);

	// The live sparks of a burst at its Age from origin (pixels), appended to out.
	void BuildSparkSegments(const RenderSettings::ScreenSparkBurst& burst, std::array<float, 2> origin, std::uint32_t width,
		std::uint32_t height, std::vector<GpuSparkSegment>& out);

} // namespace Engine
