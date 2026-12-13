#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace Engine
{
	// Picks the fastest option of each registered render choice on the running GPU by timing the
	// options against each other while the app runs, then remembers the winner per device and
	// context. Which way is faster depends on the GPU (a depth prepass pays off on one and costs
	// on another), so choices that do not change the image are measured, not guessed.
	//
	// One choice is tried at a time. Its options alternate in blocks (A, B, A, B, ...) so a scene
	// that changes during the trial weighs on every option alike; each block's median counts.
	// Feed it a GPU frame time each time a fresh one is measured (RenderStats::GpuSamples).
	class RenderTuner
	{
	  public:
		struct Desc
		{
			std::uint32_t WarmupSamples = 2;  // Dropped after each switch (pipelines, caches).
			std::uint32_t SamplesPerBlock = 6;
			std::uint32_t Rounds = 6;		  // Blocks per option.
			float MinimumGain = 0.03f;		  // A non-default option must win by this fraction.
		};

		RenderTuner() = default;
		explicit RenderTuner(const Desc& desc) : desc(desc) {}

		// Registers a choice of `options` alternatives; `fallback` is used until it is measured
		// and kept unless another option is clearly faster. Registering again changes nothing.
		void Add(std::string name, std::uint32_t options, std::uint32_t fallback);

		// The option in use now (being tried, or chosen).
		std::uint32_t Get(std::string_view name) const;

		bool Settled(std::string_view name) const;
		bool AllSettled() const;

		// Results apply to one device and context (a quality preset, a resolution band): changing
		// either brings back what was chosen for it, or starts measuring again.
		void SetContext(std::string_view device, std::string_view context);

		// One fresh GPU frame time. Returns true when an option changed.
		bool Sample(double gpuMilliseconds);

		// Drops the samples of the block in progress (a loading hitch, a resize, a camera cut).
		void Interrupt();

		// Forgets what was measured for the current context and measures again.
		void Retune();

		// "device<TAB>context<TAB>choice<TAB>option" lines; other devices' lines are kept.
		void Load(const std::filesystem::path& path);
		bool Save(const std::filesystem::path& path) const;

		// One line per choice: its option, and the trial's per-option totals once settled.
		std::string Describe() const;

	  private:
		struct Choice
		{
			std::string Name;
			std::uint32_t Options = 2;
			std::uint32_t Fallback = 0;
			std::uint32_t Current = 0;
			bool Settled = false;
			std::vector<double> Totals; // Sum of block medians per option (the last trial).
		};

		using Key = std::string; // device + '\t' + context

		Choice* Trial();
		void StartBlock();
		void Finish(Choice& choice);
		void Restore();

		Desc desc;
		std::vector<Choice> choices;
		std::map<Key, std::map<std::string, std::uint32_t, std::less<>>> stored;
		Key key;
		std::uint32_t round = 0;
		std::uint32_t warmup = 0;
		std::vector<double> block;
	};
} // namespace Engine
