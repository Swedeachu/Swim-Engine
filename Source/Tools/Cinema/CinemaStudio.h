#pragma once

#include "Tools/Cinema/CinemaGpu.h"
#include "Tools/Cinema/CinemaScene.h"

#include <filesystem>
#include <string>
#include <vector>

namespace Cinema
{

	struct StudioSettings
	{
		std::uint32_t Width = 1920;
		std::uint32_t Height = 1080;
		double Fps = 60.0;
		float Cell = 0.025f; // The liquid solver's, metres.
		float SoundSpeed = 18.0f; // Its stiffness, metres a second.
		std::uint32_t Samples = 64;	  // A pixel.
		std::uint32_t Shutters = 4;	  // Moments a frame, each with its own water surface.
		float Shutter = 0.5f;		  // Of the frame interval.
		std::uint32_t Bounces = 10;
		bool Denoise = true;
		bool Water = true;
		std::filesystem::path Cache;
	};

	// Shoots a scene: bakes its water to disk once, then traces and develops any frame of it.
	class Studio
	{

	  public:
		Studio(Gpu& gpu, const Scene& scene, const StudioSettings& settings);

		// Runs the liquid from its start to `until` (seconds of the shot), keeping 30 states a second.
		// Resumes nothing: a finished bake is reused, an unfinished one starts over.
		void Bake(double until, bool force);

		// RGBA8, top row first.
		std::vector<std::uint32_t> Shoot(double time, std::uint32_t frame);

	  private:
		struct WaterParams;

		WaterParams Params() const;

		void SetWater(std::uint32_t particles);

		std::filesystem::path StateFile(int index) const;

		bool LoadWater(double time);

		void Surface(float substeps);

		void Finish(const Moment& moment, std::uint32_t frame);

		Gpu& gpu;
		const Scene& scene;
		StudioSettings settings;
		glm::uvec3 grid{ 0 };
		glm::uvec3 field{ 0 };
		std::uint32_t particles = 0;
		float substep = 0.0f;
		int loaded = -1;
		bool wetValid = false;
	};

} // namespace Cinema
