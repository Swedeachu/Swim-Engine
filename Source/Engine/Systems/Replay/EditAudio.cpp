#include "Engine/Systems/Replay/EditAudio.h"

#include "Engine/Systems/Replay/EditOps.h"
#include "Engine/Systems/Replay/EditProject.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace Swim::Replay
{

	using Tooling::Json;

	namespace
	{

		constexpr double Epsilon = 1.0e-6;
		constexpr std::size_t MinLevelBuckets = 256;
		constexpr double LevelFactor = 4.0;

		double Finite(double value, double fallback)
		{
			return std::isfinite(value) ? value : fallback;
		}

		Json TimesToJson(const std::vector<double>& times, double origin = 0.0)
		{
			Json array = Json::MakeArray();

			for (const double t : times)
			{
				array.Push(std::round((t - origin) * 1.0e4) / 1.0e4);
			}

			return array;
		}

		std::vector<double> TimesFromJson(const Json& json)
		{
			std::vector<double> times;

			for (const Json& t : json.GetArray())
			{
				if (t.IsNumber() && std::isfinite(t.AsNumber()))
				{
					times.push_back(t.AsNumber());
				}
			}

			std::sort(times.begin(), times.end());
			return times;
		}

		// Peaks in files: thousandths, so a song's finest level stays a few hundred KB.
		Json LevelToJson(const std::vector<float>& values)
		{
			Json array = Json::MakeArray();

			for (const float v : values)
			{
				array.Push(static_cast<double>(std::lround(std::clamp(v, -1.0f, 1.0f) * 1000.0f)));
			}

			return array;
		}

		std::vector<float> LevelFromJson(const Json& json)
		{
			std::vector<float> values;
			values.reserve(json.Size());

			for (const Json& v : json.GetArray())
			{
				values.push_back(std::clamp(static_cast<float>(v.AsNumber() / 1000.0), -1.0f, 1.0f));
			}

			return values;
		}

		// Coarser levels by merging LevelFactor buckets until the level is small.
		void BuildLevels(std::vector<AudioPeaks>& levels)
		{
			while (!levels.empty() && levels.back().Min.size() > MinLevelBuckets)
			{
				const AudioPeaks& fine = levels.back();
				AudioPeaks coarse;
				coarse.BucketsPerSecond = fine.BucketsPerSecond / LevelFactor;
				const auto factor = static_cast<std::size_t>(LevelFactor);
				const std::size_t count = (fine.Min.size() + factor - 1) / factor;
				coarse.Min.assign(count, 0.0f);
				coarse.Max.assign(count, 0.0f);

				for (std::size_t i = 0; i < fine.Min.size(); ++i)
				{
					coarse.Min[i / factor] = std::min(coarse.Min[i / factor], fine.Min[i]);
					coarse.Max[i / factor] = std::max(coarse.Max[i / factor], fine.Max[i]);
				}

				levels.push_back(std::move(coarse));
			}
		}

		// A second-order section (RBJ cookbook), run twice for a 24 dB/octave slope.
		struct Biquad
		{
			double B0 = 1.0, B1 = 0.0, B2 = 0.0, A1 = 0.0, A2 = 0.0;

			static Biquad Make(double frequency, double sampleRate, bool highPass)
			{
				const double w = 2.0 * std::numbers::pi * std::clamp(frequency, 10.0, sampleRate * 0.45) / sampleRate;
				const double c = std::cos(w);
				const double alpha = std::sin(w) / (2.0 * std::numbers::sqrt2 / 2.0 * 2.0);
				const double a0 = 1.0 + alpha;
				Biquad q;
				q.B0 = (highPass ? (1.0 + c) : (1.0 - c)) / 2.0 / a0;
				q.B1 = (highPass ? -(1.0 + c) : (1.0 - c)) / a0;
				q.B2 = q.B0;
				q.A1 = -2.0 * c / a0;
				q.A2 = (1.0 - alpha) / a0;
				return q;
			}

			void Apply(std::vector<float>& samples) const
			{
				double x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0;

				for (float& s : samples)
				{
					const double x = s;
					const double y = B0 * x + B1 * x1 + B2 * x2 - A1 * y1 - A2 * y2;
					x2 = x1;
					x1 = x;
					y2 = y1;
					y1 = y;
					s = static_cast<float>(y);
				}
			}
		};

		std::vector<float> Band(std::span<const float> mono, double sampleRate, double highPass, double lowPass)
		{
			std::vector<float> out(mono.begin(), mono.end());

			for (int pass = 0; pass < 2; ++pass)
			{
				if (highPass > 0.0)
				{
					Biquad::Make(highPass, sampleRate, true).Apply(out);
				}

				if (lowPass > 0.0)
				{
					Biquad::Make(lowPass, sampleRate, false).Apply(out);
				}
			}

			return out;
		}

		float MeanEnergy(const AudioAnalysis& a, double from, double to)
		{
			if (a.Energy.empty() || a.EnergyRate <= 0.0)
			{
				return 0.0f;
			}

			const auto first = std::min(a.Energy.size() - 1, static_cast<std::size_t>(std::max(from, 0.0) * a.EnergyRate));
			const auto last = std::clamp(static_cast<std::size_t>(std::max(to, 0.0) * a.EnergyRate), first + 1, a.Energy.size());
			double sum = 0.0;

			for (std::size_t i = first; i < last; ++i)
			{
				sum += a.Energy[i];
			}

			return static_cast<float>(sum / static_cast<double>(last - first));
		}

		// Names from each section's energy against the song's mean: loud ones are drops,
		// quiet ones breakdowns (intro and outro at the ends), a rising one before a drop builds.
		void NameSections(AudioAnalysis& a)
		{
			const std::size_t n = a.Sections.size();

			if (n == 0)
			{
				return;
			}

			std::vector<float> level(n);
			std::vector<float> rise(n);

			for (std::size_t i = 0; i < n; ++i)
			{
				const double from = a.Sections[i].Time;
				const double to = i + 1 < n ? a.Sections[i + 1].Time : a.Duration;
				const double mid = (from + to) * 0.5;
				level[i] = MeanEnergy(a, from, to);
				rise[i] = MeanEnergy(a, mid, to) - MeanEnergy(a, from, mid);
			}

			// Against the song's mean energy (by time, so a long quiet intro counts as such).
			const float median = std::max(MeanEnergy(a, 0.0, a.Duration), 1.0e-6f);

			for (std::size_t i = 0; i < n; ++i)
			{
				const float r = level[i] / median;
				std::string& name = a.Sections[i].Name;

				if (r >= 1.15f || (i > 0 && level[i] >= 1.6f * level[i - 1] && r >= 1.0f))
				{
					name = "drop";
				}
				else if (r < 0.8f && i == 0)
				{
					name = "intro";
				}
				else if (r < 0.8f && i + 1 == n)
				{
					name = "outro";
				}
				else if (r < 0.7f)
				{
					name = "breakdown";
				}
				else
				{
					name = "verse";
				}
			}

			for (std::size_t i = 0; i + 1 < n; ++i)
			{
				if (a.Sections[i + 1].Name == "drop" && a.Sections[i].Name != "drop" && rise[i] > 0.05f * median)
				{
					a.Sections[i].Name = "build";
				}
			}
		}

		// Fits the grid's tempo and phase to the kicks near its beats (least squares on beat
		// index), so a small tempo error doesn't drift the bars off over a song. The bar phase
		// (which beat index is a downbeat) is kept.
		void RefineGrid(BeatGrid& grid, const std::vector<double>& kicks, double duration, std::uint32_t beatsPerBar)
		{
			if (grid.Beats.size() < 8 || kicks.size() < 8 || !(grid.Bpm > 0.0))
			{
				return;
			}

			const double period = 60.0 / grid.Bpm;
			std::vector<std::pair<double, double>> pairs; // (beat index, kick time)

			for (int round = 0; round < 2; ++round)
			{
				pairs.clear();
				const double step = round == 0 ? period : 60.0 / grid.Bpm;

				for (const double k : kicks)
				{
					const double index = std::round((k - grid.Phase) / step);

					if (index >= 0.0 && std::abs(k - (grid.Phase + index * step)) <= step * (round == 0 ? 0.3 : 0.15))
					{
						pairs.emplace_back(index, k);
					}
				}

				if (pairs.size() < 8)
				{
					return;
				}

				double meanI = 0.0;
				double meanT = 0.0;

				for (const auto& [i, t] : pairs)
				{
					meanI += i;
					meanT += t;
				}

				meanI /= static_cast<double>(pairs.size());
				meanT /= static_cast<double>(pairs.size());
				double cov = 0.0;
				double var = 0.0;

				for (const auto& [i, t] : pairs)
				{
					cov += (i - meanI) * (t - meanT);
					var += (i - meanI) * (i - meanI);
				}

				const double fitted = var > 0.0 ? cov / var : 0.0;

				if (!(fitted > period * 0.9 && fitted < period * 1.1))
				{
					return;
				}

				grid.Bpm = 60.0 / fitted;
				grid.Phase = meanT - fitted * meanI;
			}

			// Rebuild, keeping which beat index is a downbeat.
			const double step = 60.0 / grid.Bpm;
			const double firstDown = grid.Downbeats.empty() ? grid.Phase : grid.Downbeats.front();
			const auto downIndex = static_cast<std::int64_t>(std::llround((firstDown - grid.Beats.front()) / period));
			const auto perBar = static_cast<std::int64_t>(std::max<std::uint32_t>(beatsPerBar, 1));

			while (grid.Phase - step >= 0.0)
			{
				grid.Phase -= step;
			}

			while (grid.Phase < 0.0)
			{
				grid.Phase += step;
			}

			// The index shift between the old first beat and the new one keeps the bar phase.
			const auto shift = static_cast<std::int64_t>(std::llround((grid.Beats.front() - grid.Phase) / step));
			grid.Beats.clear();
			grid.Downbeats.clear();

			for (std::int64_t k = 0; grid.Phase + static_cast<double>(k) * step <= duration + Epsilon; ++k)
			{
				const double t = grid.Phase + static_cast<double>(k) * step;
				grid.Beats.push_back(t);

				if ((((k - shift - downIndex) % perBar) + perBar) % perBar == 0)
				{
					grid.Downbeats.push_back(t);
				}
			}
		}

		// Section changes at beat resolution: the energy of the bar after each beat against the
		// bar before it, so a riser's gradual climb doesn't smear a drop across bars (wide
		// windows place it late). A change counts more when mid and vocal onsets return there,
		// lands on the nearest downbeat within a beat, and keeps its strength as confidence.
		// Without a beat grid, spectral novelty boundaries are used.
		std::vector<AudioSection> FindSections(AudioAnalysis& a, std::span<const float> mono, const BeatGrid& grid)
		{
			std::vector<AudioSection> sections{ { 0.0, {}, 1.0f } };
			const double rate = a.SampleRate;
			const std::vector<double>& beats = a.Beats;
			const std::size_t perBar = std::max<std::uint32_t>(a.BeatsPerBar, 1);

			if (beats.size() < perBar * 3 || !(a.Bpm > 0.0))
			{
				for (const double t : DetectSections(mono, rate, grid, a.Settings.MinSectionSeconds))
				{
					if (t > sections.back().Time + 1.0)
					{
						sections.push_back({ t, {}, 0.5f });
					}
				}

				return sections;
			}

			// RMS per beat.
			std::vector<double> energy(beats.size(), 0.0);

			for (std::size_t j = 0; j < beats.size(); ++j)
			{
				const double end = j + 1 < beats.size() ? beats[j + 1] : beats[j] + 60.0 / a.Bpm;
				const auto from = std::min(mono.size(), static_cast<std::size_t>(std::max(beats[j], 0.0) * rate));
				const auto to = std::min(mono.size(), static_cast<std::size_t>(std::max(end, 0.0) * rate));
				double sum = 0.0;

				for (std::size_t i = from; i < to; ++i)
				{
					sum += static_cast<double>(mono[i]) * mono[i];
				}

				energy[j] = to > from ? std::sqrt(sum / static_cast<double>(to - from)) : 0.0;
			}

			std::vector<double> returning;
			const auto& mid = a.Onsets[static_cast<std::size_t>(OnsetBand::Mid)];
			const auto& vocal = a.Onsets[static_cast<std::size_t>(OnsetBand::Vocal)];
			returning.insert(returning.end(), mid.begin(), mid.end());
			returning.insert(returning.end(), vocal.begin(), vocal.end());
			std::sort(returning.begin(), returning.end());
			const auto countIn = [&](double from, double to)
			{
				return static_cast<double>(
					std::lower_bound(returning.begin(), returning.end(), to) - std::lower_bound(returning.begin(), returning.end(), from));
			};

			struct Candidate
			{
				double Time;
				double Score;
				float Confidence;
			};

			std::vector<Candidate> candidates;
			const double barLength = 60.0 / a.Bpm * static_cast<double>(perBar);
			const double floor = 1.0e-4;

			for (std::size_t j = perBar; j + perBar <= beats.size(); ++j)
			{
				double before = 0.0;
				double after = 0.0;

				for (std::size_t k = 0; k < perBar; ++k)
				{
					before += energy[j - perBar + k];
					after += energy[j + k];
				}

				const double change = std::log((after + floor) / (before + floor));
				const double onsetsBefore = countIn(beats[j] - barLength, beats[j]);
				const double onsetsAfter = countIn(beats[j], beats[j] + barLength);
				const double back = change > 0.0 ? std::clamp((onsetsAfter - onsetsBefore) / std::max(onsetsAfter, 2.0), 0.0, 1.0) : 0.0;
				const double strength = std::abs(change);

				if (strength < std::log(1.2) || (strength < std::log(1.35) && back < 0.5))
				{
					continue;
				}

				const float confidence =
					static_cast<float>(std::clamp(0.75 * std::min(strength / std::log(2.5), 1.0) + 0.25 * back, 0.0, 1.0));
				candidates.push_back({ beats[j], strength + 0.3 * back, confidence });
			}

			// The strongest changes first, at least MinSectionSeconds apart (and from the start).
			std::sort(candidates.begin(), candidates.end(),
				[](const Candidate& x, const Candidate& y)
				{
					return x.Score > y.Score;
				});
			const double gap = std::max(a.Settings.MinSectionSeconds, barLength) - 60.0 / a.Bpm;
			std::vector<Candidate> chosen;

			for (const Candidate& c : candidates)
			{
				const bool clear = c.Time > gap * 0.5 &&
					std::none_of(chosen.begin(), chosen.end(),
						[&](const Candidate& o)
						{
							return std::abs(o.Time - c.Time) < gap;
						});

				if (clear)
				{
					chosen.push_back(c);
				}
			}

			// Sections change on downbeats: when the changes clearly agree on another bar phase
			// than the grid's (a kick pattern can't tell beat 1 from beat 3), the bars follow them.
			if (!chosen.empty() && !a.Bars.empty())
			{
				std::vector<double> votes(perBar, 0.0);
				const auto indexOf = [&](double t)
				{
					return static_cast<std::size_t>(std::lower_bound(beats.begin(), beats.end(), t - 1.0e-6) - beats.begin());
				};

				for (const Candidate& c : chosen)
				{
					votes[indexOf(c.Time) % perBar] += c.Score;
				}

				const std::size_t current = indexOf(a.Bars.front()) % perBar;
				const auto best = static_cast<std::size_t>(std::max_element(votes.begin(), votes.end()) - votes.begin());

				if (best != current && votes[best] > 1.5 * votes[current] + 0.2)
				{
					a.Bars.clear();

					for (std::size_t j = best; j < beats.size(); j += perBar)
					{
						a.Bars.push_back(beats[j]);
					}
				}
			}

			// Each lands on the nearest downbeat within a beat.
			for (const Candidate& c : chosen)
			{
				const double t = Snap(c.Time, a.Bars, 60.0 / a.Bpm * 1.01);
				const bool clear = std::none_of(sections.begin(), sections.end(),
					[&](const AudioSection& s)
					{
						return std::abs(s.Time - t) < 1.0e-3;
					});

				if (clear && t > 0.0)
				{
					sections.push_back({ t, {}, c.Confidence });
				}
			}

			std::sort(sections.begin(), sections.end(),
				[](const AudioSection& x, const AudioSection& y)
				{
					return x.Time < y.Time;
				});
			return sections;
		}

		void RequireAudioClip(const EditSequence& sequence, ClipId id, const EditClip*& clip)
		{
			const EditTrack* track = nullptr;
			clip = sequence.FindClip(id, &track);

			if (!clip)
			{
				throw EditError("no clip " + std::to_string(id));
			}

			if (track->Kind != TrackKind::Audio)
			{
				throw EditError("not an audio clip");
			}
		}

		// Source seconds to timeline seconds for a clip (not frozen).
		double ToTimeline(const EditClip& clip, double source)
		{
			return clip.Start + (source - clip.SourceIn) / (clip.Speed != 0.0 ? clip.Speed : 1.0);
		}

	} // namespace

	Json AudioAnalysisSettings::ToJson() const
	{
		Json j = Json::MakeObject();
		j["sensitivity"] = Sensitivity;
		j["minBpm"] = MinBpm;
		j["maxBpm"] = MaxBpm;
		j["beatsPerBar"] = static_cast<double>(BeatsPerBar);
		j["minSectionSeconds"] = MinSectionSeconds;
		j["peakRate"] = PeakRate;
		j["energyRate"] = EnergyRate;
		return j;
	}

	AudioAnalysisSettings AudioAnalysisSettings::FromJson(const Json& j)
	{
		AudioAnalysisSettings s;
		s.Sensitivity = std::clamp(static_cast<float>(Finite(j["sensitivity"].AsNumber(1.0), 1.0)), 0.05f, 10.0f);
		s.MinBpm = std::clamp(Finite(j["minBpm"].AsNumber(70.0), 70.0), 20.0, 400.0);
		s.MaxBpm = std::clamp(Finite(j["maxBpm"].AsNumber(180.0), 180.0), s.MinBpm + 1.0, 500.0);
		s.BeatsPerBar = static_cast<std::uint32_t>(std::clamp<std::int64_t>(j["beatsPerBar"].AsInt(4), 1, 16));
		s.MinSectionSeconds = std::clamp(Finite(j["minSectionSeconds"].AsNumber(8.0), 8.0), 1.0, 600.0);
		s.PeakRate = std::clamp(Finite(j["peakRate"].AsNumber(200.0), 200.0), 10.0, 2000.0);
		s.EnergyRate = std::clamp(Finite(j["energyRate"].AsNumber(4.0), 4.0), 0.5, 100.0);
		return s;
	}

	const char* ToString(OnsetBand band)
	{
		switch (band)
		{
		case OnsetBand::Mid:
			return "mid";
		case OnsetBand::High:
			return "high";
		case OnsetBand::Vocal:
			return "vocal";
		default:
			return "low";
		}
	}

	bool ParseOnsetBand(std::string_view text, OnsetBand& band)
	{
		if (text == "low" || text == "kick" || text == "kicks")
		{
			band = OnsetBand::Low;
		}
		else if (text == "mid" || text == "snare" || text == "snares" || text == "clap")
		{
			band = OnsetBand::Mid;
		}
		else if (text == "high" || text == "hat" || text == "hats")
		{
			band = OnsetBand::High;
		}
		else if (text == "vocal" || text == "vocals")
		{
			band = OnsetBand::Vocal;
		}
		else
		{
			return false;
		}

		return true;
	}

	const AudioPeaks* AudioAnalysis::PeakLevel(double bucketsPerSecond) const
	{
		const AudioPeaks* best = Peaks.empty() ? nullptr : &Peaks.front();

		for (const AudioPeaks& level : Peaks)
		{
			if (level.BucketsPerSecond + Epsilon >= bucketsPerSecond)
			{
				best = &level;
			}
		}

		return best;
	}

	AudioPeaks AudioAnalysis::PeakRange(double from, double to, double bucketsPerSecond) const
	{
		AudioPeaks out;
		out.BucketsPerSecond = bucketsPerSecond;
		const AudioPeaks* level = PeakLevel(bucketsPerSecond);

		if (!level || level->Min.empty() || !(bucketsPerSecond > 0.0) || !(to > from) || (to - from) * bucketsPerSecond > 1.0e6)
		{
			return out;
		}

		const auto count = static_cast<std::size_t>(std::ceil((to - from) * bucketsPerSecond - Epsilon));
		out.Min.assign(count, 0.0f);
		out.Max.assign(count, 0.0f);
		const double rate = level->BucketsPerSecond;
		const auto size = static_cast<std::int64_t>(level->Min.size());

		for (std::size_t b = 0; b < count; ++b)
		{
			const double t0 = from + static_cast<double>(b) / bucketsPerSecond;
			const double t1 = from + static_cast<double>(b + 1) / bucketsPerSecond;
			const auto i0 = std::clamp(static_cast<std::int64_t>(std::floor(t0 * rate)), std::int64_t{ 0 }, size);
			const auto i1 = std::clamp(static_cast<std::int64_t>(std::ceil(t1 * rate)), i0, size);

			for (std::int64_t i = i0; i < i1; ++i)
			{
				out.Min[b] = std::min(out.Min[b], level->Min[static_cast<std::size_t>(i)]);
				out.Max[b] = std::max(out.Max[b], level->Max[static_cast<std::size_t>(i)]);
			}
		}

		return out;
	}

	std::vector<double> AudioAnalysis::TimesOf(std::string_view kind, double from, double to) const
	{
		std::vector<double> all;
		OnsetBand band{};

		if (kind == "beat" || kind == "beats")
		{
			all = Beats;
		}
		else if (kind == "bar" || kind == "bars" || kind == "downbeat")
		{
			all = Bars;
		}
		else if (kind == "section" || kind == "sections")
		{
			for (const AudioSection& s : Sections)
			{
				all.push_back(s.Time);
			}
		}
		else if (kind == "onset" || kind == "onsets")
		{
			for (const auto& times : Onsets)
			{
				all.insert(all.end(), times.begin(), times.end());
			}

			std::sort(all.begin(), all.end());
		}
		else if (ParseOnsetBand(kind, band))
		{
			all = OnsetsOf(band);
		}

		std::erase_if(all,
			[&](double t)
			{
				return t < from - Epsilon || t > to + Epsilon;
			});
		return all;
	}

	void AudioAnalysis::SetRhythm(double bpm, double downbeat, std::uint32_t beatsPerBar)
	{
		if (!(bpm > 0.0) || !std::isfinite(bpm) || !std::isfinite(downbeat))
		{
			throw std::invalid_argument("bpm must be positive");
		}

		const double period = 60.0 / bpm;
		BeatsPerBar = std::clamp<std::uint32_t>(beatsPerBar, 1, 16);
		Bpm = bpm;
		Phase = downbeat - std::floor(downbeat / period) * period;
		Beats.clear();
		Bars.clear();

		for (double t = Phase; t <= Duration + Epsilon && Beats.size() < 200000; t += period)
		{
			Beats.push_back(t);
			const auto index = std::llround((t - downbeat) / period);

			if (index % static_cast<std::int64_t>(BeatsPerBar) == 0)
			{
				Bars.push_back(t);
			}
		}

		HasRhythm = true;
		Edited = true;
	}

	void AudioAnalysis::SetDownbeat(double time)
	{
		if (Beats.empty())
		{
			return;
		}

		const auto nearest = std::min_element(Beats.begin(), Beats.end(),
			[&](double a, double b)
			{
				return std::abs(a - time) < std::abs(b - time);
			});
		const auto anchor = static_cast<std::int64_t>(nearest - Beats.begin());
		const auto perBar = static_cast<std::int64_t>(std::max<std::uint32_t>(BeatsPerBar, 1));
		Bars.clear();

		for (std::size_t i = 0; i < Beats.size(); ++i)
		{
			if (((static_cast<std::int64_t>(i) - anchor) % perBar + perBar) % perBar == 0)
			{
				Bars.push_back(Beats[i]);
			}
		}

		Edited = true;
	}

	Json AudioAnalysis::ToJson() const
	{
		Json j = Json::MakeObject();
		j["format"] = "swim-audio-analysis";
		j["version"] = 1.0;
		j["source"] = Source;
		j["duration"] = Duration;
		j["sampleRate"] = SampleRate;
		j["settings"] = Settings.ToJson();

		if (!Peaks.empty())
		{
			Json peaks = Json::MakeObject();
			peaks["bucketsPerSecond"] = Peaks.front().BucketsPerSecond;
			peaks["min"] = LevelToJson(Peaks.front().Min);
			peaks["max"] = LevelToJson(Peaks.front().Max);
			j["peaks"] = std::move(peaks);
		}

		if (!HasRhythm)
		{
			return j;
		}

		j["edited"] = Edited;
		j["bpm"] = Bpm;
		j["phase"] = Phase;
		j["beatsPerBar"] = static_cast<double>(BeatsPerBar);
		j["confidence"] = Confidence;
		j["beats"] = TimesToJson(Beats);
		j["bars"] = TimesToJson(Bars);
		Json onsets = Json::MakeObject();

		for (std::size_t b = 0; b < OnsetBandCount; ++b)
		{
			onsets[ToString(static_cast<OnsetBand>(b))] = TimesToJson(Onsets[b]);
		}

		j["onsets"] = std::move(onsets);
		j["energyRate"] = EnergyRate;
		Json energy = Json::MakeArray();

		for (const float e : Energy)
		{
			energy.Push(std::round(e * 1.0e4) / 1.0e4);
		}

		j["energy"] = std::move(energy);
		Json sections = Json::MakeArray();

		for (const AudioSection& s : Sections)
		{
			Json sj = Json::MakeObject();
			sj["t"] = s.Time;
			sj["name"] = s.Name;
			sj["confidence"] = std::round(s.Confidence * 1000.0f) / 1000.0f;
			sections.Push(std::move(sj));
		}

		j["sections"] = std::move(sections);
		return j;
	}

	AudioAnalysis AudioAnalysis::FromJson(const Json& j)
	{
		if (!j.IsObject() || j["source"].AsString().empty())
		{
			throw std::runtime_error("not an audio analysis");
		}

		AudioAnalysis a;
		a.Source = j["source"].AsString();
		a.Duration = std::max(Finite(j["duration"].AsNumber(0.0), 0.0), 0.0);
		a.SampleRate = std::max(Finite(j["sampleRate"].AsNumber(0.0), 0.0), 0.0);
		a.Settings = AudioAnalysisSettings::FromJson(j["settings"]);

		if (const Json* peaks = j.Find("peaks"))
		{
			AudioPeaks level;
			level.BucketsPerSecond = std::max(Finite((*peaks)["bucketsPerSecond"].AsNumber(0.0), 0.0), 0.0);
			level.Min = LevelFromJson((*peaks)["min"]);
			level.Max = LevelFromJson((*peaks)["max"]);

			if (level.BucketsPerSecond > 0.0 && level.Min.size() == level.Max.size() && !level.Min.empty())
			{
				a.Peaks.push_back(std::move(level));
				BuildLevels(a.Peaks);
			}
		}

		if (!j.Contains("bpm"))
		{
			return a;
		}

		a.HasRhythm = true;
		a.Edited = j["edited"].AsBool(false);
		a.Bpm = std::max(Finite(j["bpm"].AsNumber(0.0), 0.0), 0.0);
		a.Phase = Finite(j["phase"].AsNumber(0.0), 0.0);
		a.BeatsPerBar = static_cast<std::uint32_t>(std::clamp<std::int64_t>(j["beatsPerBar"].AsInt(4), 1, 16));
		a.Confidence = std::clamp(j["confidence"].AsFloat(0.0f), 0.0f, 1.0f);
		a.Beats = TimesFromJson(j["beats"]);
		a.Bars = TimesFromJson(j["bars"]);

		for (std::size_t b = 0; b < OnsetBandCount; ++b)
		{
			a.Onsets[b] = TimesFromJson(j["onsets"][ToString(static_cast<OnsetBand>(b))]);
		}

		a.EnergyRate = std::max(Finite(j["energyRate"].AsNumber(0.0), 0.0), 0.0);

		for (const Json& e : j["energy"].GetArray())
		{
			a.Energy.push_back(std::clamp(e.AsFloat(0.0f), 0.0f, 1.0f));
		}

		for (const Json& s : j["sections"].GetArray())
		{
			a.Sections.push_back(
				{ Finite(s["t"].AsNumber(0.0), 0.0), s["name"].AsString(), std::clamp(s["confidence"].AsFloat(1.0f), 0.0f, 1.0f) });
		}

		return a;
	}

	Json AudioAnalysis::Summary(double from, double to, double peaksPerSecond) const
	{
		from = std::clamp(Finite(from, 0.0), 0.0, Duration);
		to = to < 0.0 ? Duration : std::clamp(Finite(to, Duration), from, Duration);
		peaksPerSecond = std::clamp(Finite(peaksPerSecond, 25.0), 1.0, 1000.0);
		Json j = Json::MakeObject();
		j["source"] = Source;
		j["length"] = to - from;
		j["offset"] = from;
		j["bpm"] = Bpm;
		j["phase"] = Phase;
		j["beatsPerBar"] = static_cast<double>(BeatsPerBar);
		j["analyzed"] = HasRhythm;

		const AudioPeaks peaks = PeakRange(from, to, peaksPerSecond);
		float loudest = 1.0e-6f;

		for (std::size_t i = 0; i < peaks.Min.size(); ++i)
		{
			loudest = std::max({ loudest, -peaks.Min[i], peaks.Max[i] });
		}

		Json peakArray = Json::MakeArray();

		for (std::size_t i = 0; i < peaks.Min.size(); ++i)
		{
			peakArray.Push(std::round(std::max(-peaks.Min[i], peaks.Max[i]) / loudest * 1000.0) / 1000.0);
		}

		j["peaksPerSecond"] = peaksPerSecond;
		j["peaks"] = std::move(peakArray);
		Json energy = Json::MakeArray();

		if (EnergyRate > 0.0)
		{
			const auto first = static_cast<std::size_t>(from * EnergyRate);
			const auto last = std::min(Energy.size(), static_cast<std::size_t>(std::ceil(to * EnergyRate)));

			for (std::size_t i = first; i < last; ++i)
			{
				energy.Push(std::round(Energy[i] * 1000.0) / 1000.0);
			}
		}

		j["energyRate"] = EnergyRate;
		j["energy"] = std::move(energy);
		j["beats"] = TimesToJson(TimesOf("beat", from, to), from);
		j["bars"] = TimesToJson(TimesOf("bar", from, to), from);
		j["kicks"] = TimesToJson(TimesOf("low", from, to), from);
		j["snares"] = TimesToJson(TimesOf("mid", from, to), from);
		j["hats"] = TimesToJson(TimesOf("high", from, to), from);
		j["vocals"] = TimesToJson(TimesOf("vocal", from, to), from);
		Json sections = Json::MakeArray();

		for (std::size_t i = 0; i < Sections.size(); ++i)
		{
			const double end = i + 1 < Sections.size() ? Sections[i + 1].Time : Duration;

			if (end <= from || Sections[i].Time >= to)
			{
				continue;
			}

			Json sj = Json::MakeObject();
			sj["t"] = std::round((std::max(Sections[i].Time, from) - from) * 1.0e4) / 1.0e4;
			sj["name"] = Sections[i].Name;
			sj["confidence"] = std::round(Sections[i].Confidence * 1000.0f) / 1000.0f;
			sections.Push(std::move(sj));
		}

		j["sections"] = std::move(sections);
		return j;
	}

	AudioAnalysis AnalyzeWaveform(std::span<const float> mono, double sampleRate, const AudioAnalysisSettings& settings)
	{
		AudioAnalysis a;
		a.Settings = settings;
		a.SampleRate = sampleRate;
		a.Duration = sampleRate > 0.0 ? static_cast<double>(mono.size()) / sampleRate : 0.0;
		a.BeatsPerBar = settings.BeatsPerBar;

		if (!mono.empty() && sampleRate > 0.0)
		{
			a.Peaks.push_back(ComputePeaks(mono, sampleRate, settings.PeakRate));
			BuildLevels(a.Peaks);
		}

		return a;
	}

	void AnalyzeRhythm(AudioAnalysis& a, std::span<const float> mono)
	{
		const double rate = a.SampleRate;
		const AudioAnalysisSettings& s = a.Settings;
		a.HasRhythm = true;
		a.Edited = false;

		if (mono.empty() || rate <= 0.0)
		{
			return;
		}

		// Bands: kick under 150 Hz, snare and clap 1.5-6 kHz, hats over 7 kHz, voice 300-3400 Hz.
		struct BandSpec
		{
			double HighPass;
			double LowPass;
		};

		constexpr std::array<BandSpec, OnsetBandCount> bands{ { { 0.0, 150.0 }, { 1500.0, 6000.0 }, { 7000.0, 0.0 }, { 300.0, 3400.0 } } };
		std::array<OnsetAnalysis, OnsetBandCount> banded;

		for (std::size_t b = 0; b < OnsetBandCount; ++b)
		{
			banded[b] = DetectOnsets(Band(mono, rate, bands[b].HighPass, bands[b].LowPass), rate, s.Sensitivity);
			a.Onsets[b] = banded[b].Onsets;
		}

		// The tempo from the whole mix or from the kick band, whichever is more periodic (busy
		// hats can pull the whole mix off the beat).
		const OnsetAnalysis full = DetectOnsets(mono, rate, s.Sensitivity);
		BeatGrid grid = EstimateBeats(full, s.MinBpm, s.MaxBpm, s.BeatsPerBar);
		const BeatGrid low = EstimateBeats(banded[0], s.MinBpm, s.MaxBpm, s.BeatsPerBar);

		if (low.Confidence > grid.Confidence)
		{
			grid = low;
		}

		RefineGrid(grid, a.Onsets[static_cast<std::size_t>(OnsetBand::Low)], a.Duration, s.BeatsPerBar);
		a.Bpm = grid.Bpm;
		a.Phase = grid.Phase;
		a.BeatsPerBar = s.BeatsPerBar;
		a.Confidence = grid.Confidence;
		a.Beats = grid.Beats;
		a.Bars = grid.Downbeats;

		// The voice band also hears snares: drop its onsets that land on mid hits.
		const std::vector<double>& mid = a.Onsets[static_cast<std::size_t>(OnsetBand::Mid)];
		std::erase_if(a.Onsets[static_cast<std::size_t>(OnsetBand::Vocal)],
			[&](double t)
			{
				const auto at = std::lower_bound(mid.begin(), mid.end(), t - 0.04);
				return at != mid.end() && *at <= t + 0.04;
			});

		a.EnergyRate = s.EnergyRate;
		const auto windows = static_cast<std::size_t>(std::ceil(a.Duration * s.EnergyRate - 1.0e-9));
		a.Energy.clear();

		for (std::size_t w = 0; w < windows; ++w)
		{
			const std::size_t i = std::min(mono.size() - 1, static_cast<std::size_t>(static_cast<double>(w) * rate / s.EnergyRate));
			const std::size_t end =
				std::clamp(static_cast<std::size_t>(static_cast<double>(w + 1) * rate / s.EnergyRate), i + 1, mono.size());
			double sum = 0.0;

			for (std::size_t k = i; k < end; ++k)
			{
				sum += static_cast<double>(mono[k]) * mono[k];
			}

			a.Energy.push_back(std::clamp(static_cast<float>(std::sqrt(sum / static_cast<double>(end - i))), 0.0f, 1.0f));
		}

		a.Sections = FindSections(a, mono, grid);
		NameSections(a);
	}

	bool TempoFromTaps(std::span<const double> taps, double& bpm, double& phase)
	{
		const std::size_t n = taps.size();

		if (n < 2)
		{
			return false;
		}

		double meanI = 0.0;
		double meanT = 0.0;

		for (std::size_t i = 0; i < n; ++i)
		{
			meanI += static_cast<double>(i);
			meanT += taps[i];
		}

		meanI /= static_cast<double>(n);
		meanT /= static_cast<double>(n);
		double cov = 0.0;
		double var = 0.0;

		for (std::size_t i = 0; i < n; ++i)
		{
			cov += (static_cast<double>(i) - meanI) * (taps[i] - meanT);
			var += (static_cast<double>(i) - meanI) * (static_cast<double>(i) - meanI);
		}

		const double period = cov / var;

		if (!(period > 0.05) || !std::isfinite(period))
		{
			return false;
		}

		bpm = 60.0 / period;
		phase = meanT - period * meanI;
		return true;
	}

	AudioAnalyzer::AudioAnalyzer(Decoder decoder) : decoder(std::move(decoder))
	{
		worker = std::thread(
			[this]
			{
				Run();
			});
	}

	AudioAnalyzer::~AudioAnalyzer()
	{
		{
			std::lock_guard lock(mutex);
			stopping = true;
		}

		changed.notify_all();
		worker.join();
	}

	void AudioAnalyzer::Request(std::string source, std::filesystem::path file, AudioAnalysisSettings settings)
	{
		{
			std::lock_guard lock(mutex);
			std::erase_if(queue,
				[&](const Job& job)
				{
					return job.Source == source;
				});
			errors.erase(source);
			queue.push_back({ std::move(source), std::move(file), settings });
		}

		changed.notify_all();
	}

	bool AudioAnalyzer::IsBusy(std::string_view source) const
	{
		std::lock_guard lock(mutex);

		if (source.empty())
		{
			return !queue.empty() || !running.empty();
		}

		return running == source ||
			std::any_of(queue.begin(), queue.end(),
				[&](const Job& job)
				{
					return job.Source == source;
				});
	}

	std::size_t AudioAnalyzer::Collect(EditProject& project)
	{
		std::map<std::string, AudioAnalysis> finished;

		{
			std::lock_guard lock(mutex);
			finished.swap(done);
		}

		for (auto& [source, analysis] : finished)
		{
			project.Analyses[source] = std::move(analysis);
		}

		return finished.size();
	}

	std::string AudioAnalyzer::GetError(std::string_view source) const
	{
		std::lock_guard lock(mutex);
		const auto it = errors.find(std::string(source));
		return it != errors.end() ? it->second : std::string();
	}

	bool AudioAnalyzer::Wait(double seconds) const
	{
		std::unique_lock lock(mutex);
		return changed.wait_for(lock, std::chrono::duration<double>(seconds),
			[&]
			{
				return queue.empty() && running.empty();
			});
	}

	void AudioAnalyzer::Run()
	{
		for (;;)
		{
			Job job;

			{
				std::unique_lock lock(mutex);
				changed.wait(lock,
					[&]
					{
						return stopping || !queue.empty();
					});

				if (stopping)
				{
					return;
				}

				job = std::move(queue.front());
				queue.pop_front();
				running = job.Source;
			}

			std::vector<float> mono;
			double rate = 0.0;
			std::string error;
			bool ok = false;

			try
			{
				ok = decoder && decoder(job.File, mono, rate, error) && rate > 0.0;

				if (ok)
				{
					AudioAnalysis analysis = AnalyzeWaveform(mono, rate, job.Settings);
					analysis.Source = job.Source;

					{
						std::lock_guard lock(mutex);
						done[job.Source] = analysis;
					}

					AnalyzeRhythm(analysis, mono);
					std::lock_guard lock(mutex);
					done[job.Source] = std::move(analysis);
				}
				else if (error.empty())
				{
					error = decoder ? "cannot decode " + job.File.string() : "no audio decoder";
				}
			}
			catch (const std::exception& e)
			{
				ok = false;
				error = e.what();
			}

			{
				std::lock_guard lock(mutex);

				if (!ok)
				{
					errors[job.Source] = error;
				}

				running.clear();
			}

			changed.notify_all();
		}
	}

	const AudioAnalysis* FindAnalysis(const EditProject& project, const EditClip& clip)
	{
		const auto it = project.Analyses.find(clip.Source);
		return it != project.Analyses.end() ? &it->second : nullptr;
	}

	ClipWaveform ClipPeaks(const EditProject& project, const EditClip& clip, double from, double to, double bucketsPerSecond, bool envelope)
	{
		ClipWaveform out;
		out.Peaks.BucketsPerSecond = bucketsPerSecond;
		const AudioAnalysis* analysis = FindAnalysis(project, clip);
		const double speed = std::abs(clip.Speed);

		if (!analysis || clip.Freeze || !(speed > 0.0) || !(bucketsPerSecond > 0.0) || clip.Duration <= 0.0)
		{
			return out;
		}

		from = std::max(from, clip.Start);
		to = std::min(to, clip.End());

		if (!(to > from) || (to - from) * bucketsPerSecond > 1.0e6)
		{
			return out;
		}

		const double width = 1.0 / bucketsPerSecond;
		out.From = clip.Start + std::floor((from - clip.Start) * bucketsPerSecond + Epsilon) * width;
		const auto count = static_cast<std::size_t>(std::ceil((to - out.From) * bucketsPerSecond - Epsilon));
		const AudioPeaks* level = analysis->PeakLevel(bucketsPerSecond / speed);

		if (!level || level->Min.empty() || count == 0)
		{
			return out;
		}

		const double rate = level->BucketsPerSecond;
		const auto size = static_cast<std::int64_t>(level->Min.size());
		const auto smooth = [](double x)
		{
			x = std::clamp(x, 0.0, 1.0);
			return x * x * (3.0 - 2.0 * x);
		};
		out.Peaks.Min.assign(count, 0.0f);
		out.Peaks.Max.assign(count, 0.0f);

		for (std::size_t b = 0; b < count; ++b)
		{
			const double t0 = std::max(out.From + static_cast<double>(b) * width, clip.Start);
			const double t1 = std::min(out.From + static_cast<double>(b + 1) * width, clip.End());
			const double s0 = clip.SourceAt(t0);
			const double s1 = clip.SourceAt(t1);
			const auto i0 = std::clamp(static_cast<std::int64_t>(std::floor(std::min(s0, s1) * rate)), std::int64_t{ 0 }, size);
			const auto i1 = std::clamp(static_cast<std::int64_t>(std::ceil(std::max(s0, s1) * rate)), i0, size);
			float low = 0.0f;
			float high = 0.0f;

			for (std::int64_t i = i0; i < std::max(i1, std::min(i0 + 1, size)); ++i)
			{
				low = std::min(low, level->Min[static_cast<std::size_t>(i)]);
				high = std::max(high, level->Max[static_cast<std::size_t>(i)]);
			}

			double gain = 1.0;

			if (envelope)
			{
				const double t = 0.5 * (t0 + t1);
				gain = std::max(static_cast<double>(clip.Gain), 0.0);
				gain *= clip.FadeIn > 0.0 ? smooth((t - clip.Start) / clip.FadeIn) : 1.0;
				gain *= clip.FadeOut > 0.0 ? smooth((clip.End() - t) / clip.FadeOut) : 1.0;
			}

			out.Peaks.Min[b] = static_cast<float>(low * gain);
			out.Peaks.Max[b] = static_cast<float>(high * gain);
		}

		return out;
	}

	std::vector<TrackLevel> MeterLevels(const EditProject& project, const EditSequence& sequence, double time, double window)
	{
		std::vector<TrackLevel> levels;
		const bool anySolo = std::any_of(sequence.Tracks.begin(), sequence.Tracks.end(),
			[](const EditTrack& track)
			{
				return track.Kind == TrackKind::Audio && track.Solo;
			});
		TrackLevel master;
		master.Track = "Master";
		double left = 0.0;
		double right = 0.0;
		window = std::max(window, 1.0e-3);

		for (const EditTrack& track : sequence.Tracks)
		{
			if (track.Kind != TrackKind::Audio)
			{
				continue;
			}

			TrackLevel level;
			level.Track = track.Id;
			level.Audible = !track.Muted && (!anySolo || track.Solo);
			float peak = 0.0f;

			for (const EditClip& clip : track.Clips)
			{
				if (clip.Muted || !clip.Enabled || clip.End() <= time - window || clip.Start > time)
				{
					continue;
				}

				const ClipWaveform w = ClipPeaks(project, clip, time - window, time + 1.0e-9, 1.0 / window);

				for (std::size_t b = 0; b < w.Peaks.Max.size(); ++b)
				{
					peak = std::max({ peak, w.Peaks.Max[b], -w.Peaks.Min[b] });
				}
			}

			const float pan = std::clamp(track.Pan, -1.0f, 1.0f);
			const float volume = std::max(track.Volume, 0.0f);
			level.Left = level.Audible ? std::clamp(peak * volume * std::min(1.0f, 1.0f - pan), 0.0f, 1.0f) : 0.0f;
			level.Right = level.Audible ? std::clamp(peak * volume * std::min(1.0f, 1.0f + pan), 0.0f, 1.0f) : 0.0f;
			level.Clipped = peak * volume > 1.0f;
			left += level.Left;
			right += level.Right;
			levels.push_back(std::move(level));
		}

		master.Clipped = left > 1.0 || right > 1.0;
		master.Left = static_cast<float>(std::min(left, 1.0));
		master.Right = static_cast<float>(std::min(right, 1.0));
		levels.push_back(master);
		return levels;
	}

	std::vector<double> ClipAnalysisTimes(const EditProject& project, const EditClip& clip, std::string_view kind)
	{
		std::vector<double> times;
		const AudioAnalysis* analysis = FindAnalysis(project, clip);

		if (!analysis || clip.Freeze)
		{
			return times;
		}

		for (const double t : analysis->TimesOf(kind, clip.SourceLow(), clip.SourceHigh()))
		{
			const double at = ToTimeline(clip, t);

			if (at >= clip.Start - Epsilon && at <= clip.End() + Epsilon)
			{
				times.push_back(at);
			}
		}

		std::sort(times.begin(), times.end());
		return times;
	}

	TimelineGrid ClipGrid(const EditProject& project, const EditClip& clip)
	{
		TimelineGrid grid;
		const AudioAnalysis* analysis = FindAnalysis(project, clip);

		if (!analysis || !(analysis->Bpm > 0.0) || clip.Freeze || clip.Speed <= 0.0)
		{
			return grid;
		}

		grid.Bpm = analysis->Bpm * clip.Speed;
		grid.BeatsPerBar = analysis->BeatsPerBar;
		grid.Offset = ToTimeline(clip, analysis->Bars.empty() ? analysis->Phase : analysis->Bars.front());
		return grid;
	}

	TimelineGrid ActiveGrid(const EditProject& project, const EditSequence& sequence, double time)
	{
		for (auto track = sequence.Tracks.rbegin(); track != sequence.Tracks.rend(); ++track)
		{
			if (track->Kind != TrackKind::Audio || track->Muted)
			{
				continue;
			}

			if (const EditClip* clip = track->At(time); clip && !clip->Muted)
			{
				const TimelineGrid grid = ClipGrid(project, *clip);

				if (grid.Bpm > 0.0)
				{
					return grid;
				}
			}
		}

		return sequence.Grid;
	}

	const char* ToString(RhythmSnap kind)
	{
		return kind == RhythmSnap::Bar ? "bar" : kind == RhythmSnap::Section ? "section" : "beat";
	}

	bool ParseRhythmSnap(std::string_view text, RhythmSnap& kind)
	{
		for (const RhythmSnap candidate : { RhythmSnap::Beat, RhythmSnap::Bar, RhythmSnap::Section })
		{
			if (text == ToString(candidate))
			{
				kind = candidate;
				return true;
			}
		}

		return false;
	}

	std::optional<double> SnapToRhythm(
		const EditProject& project, const EditSequence& sequence, double time, RhythmSnap kind, double maxDistance)
	{
		if (!std::isfinite(time))
		{
			return std::nullopt;
		}

		std::vector<double> targets;

		if (kind == RhythmSnap::Section)
		{
			for (const EditTrack& track : sequence.Tracks)
			{
				if (track.Kind != TrackKind::Audio || track.Muted)
				{
					continue;
				}

				for (const EditClip& clip : track.Clips)
				{
					if (!clip.Muted)
					{
						const auto times = ClipAnalysisTimes(project, clip, "section");
						targets.insert(targets.end(), times.begin(), times.end());
					}
				}
			}

			for (const EditMarker& marker : sequence.Markers)
			{
				if (marker.Kind == "section")
				{
					targets.push_back(marker.Time);
				}
			}
		}
		else
		{
			const TimelineGrid grid = ActiveGrid(project, sequence, time);
			const bool bars = kind == RhythmSnap::Bar;
			const double step = grid.BeatLength() * (bars ? std::max<std::uint32_t>(grid.BeatsPerBar, 1) : 1);
			targets = grid.Beats(time - step, time + step, bars);
		}

		std::optional<double> best;

		for (const double t : targets)
		{
			if (std::abs(t - time) <= maxDistance && (!best || std::abs(t - time) < std::abs(*best - time)))
			{
				best = t;
			}
		}

		return best;
	}

	void PromoteGrid(EditProject& project, EditSequence& sequence, ClipId id)
	{
		const EditClip* clip = nullptr;
		RequireAudioClip(sequence, id, clip);
		const TimelineGrid grid = ClipGrid(project, *clip);

		if (!(grid.Bpm > 0.0))
		{
			throw EditError("the clip's audio has no tempo yet (analyse it first)");
		}

		sequence.Grid = grid;
	}

	std::size_t MarkersFromAnalysis(EditProject& project, EditSequence& sequence, ClipId id, const std::vector<std::string>& kinds)
	{
		const EditClip* found = nullptr;
		RequireAudioClip(sequence, id, found);
		const EditClip clip = *found;
		const AudioAnalysis* analysis = FindAnalysis(project, clip);

		if (!analysis || !analysis->HasRhythm)
		{
			throw EditError("the clip's audio is not analysed yet");
		}

		std::size_t added = 0;

		for (const std::string& requested : kinds)
		{
			OnsetBand band{};
			std::string kind = requested;

			if (kind == "beats")
			{
				kind = "beat";
			}
			else if (kind == "bars" || kind == "downbeat")
			{
				kind = "bar";
			}
			else if (kind == "sections")
			{
				kind = "section";
			}
			else if (ParseOnsetBand(kind, band))
			{
				kind = ToString(band);
			}
			else if (kind != "beat" && kind != "bar" && kind != "section")
			{
				throw EditError("unknown analysis kind " + requested);
			}

			std::erase_if(sequence.Markers,
				[&](const EditMarker& m)
				{
					return m.Kind == kind && m.Time >= clip.Start - Epsilon && m.Time <= clip.End() + Epsilon;
				});

			if (kind == "section")
			{
				for (const AudioSection& s : analysis->Sections)
				{
					const double at = ToTimeline(clip, s.Time);

					if (s.Time >= clip.SourceLow() - Epsilon && s.Time <= clip.SourceHigh() + Epsilon)
					{
						AddMarker(sequence, { s.Name, at, kind, {} });
						++added;
					}
				}

				continue;
			}

			for (const double t : ClipAnalysisTimes(project, clip, kind))
			{
				AddMarker(sequence, { {}, t, kind, {} });
				++added;
			}
		}

		return added;
	}

	std::vector<ClipId> CutOnBeats(EditProject& project, EditSequence& sequence, ClipId id, std::uint32_t everyBeats)
	{
		EditTrack* track = nullptr;
		const EditClip* clip = sequence.FindClip(id, &track);

		if (!clip)
		{
			throw EditError("no clip " + std::to_string(id));
		}

		const TimelineGrid grid = ActiveGrid(project, sequence, clip->Start);
		const double step = grid.BeatLength();

		if (!(step > 0.0))
		{
			throw EditError("no beat grid (analyse an audio clip or promote a grid)");
		}

		const auto every = static_cast<std::int64_t>(std::max<std::uint32_t>(everyBeats, 1));
		std::vector<double> cuts;

		for (const double t : grid.Beats(clip->Start + 1.0e-3, clip->End() - 1.0e-3))
		{
			const auto index = std::llround((t - grid.Offset) / step);

			if ((index % every + every) % every == 0)
			{
				cuts.push_back(t);
			}
		}

		std::vector<ClipId> parts;
		ClipId current = id;

		for (const double t : cuts)
		{
			current = SplitClip(project, sequence, current, t);
			parts.push_back(current);
		}

		return parts;
	}

	std::size_t SnapCutsToBeats(EditProject& project, EditSequence& sequence, const std::vector<ClipId>& clips, double tolerance)
	{
		std::size_t moved = 0;

		for (const ClipId id : clips)
		{
			EditTrack* track = nullptr;
			const EditClip* clip = sequence.FindClip(id, &track);

			if (!clip)
			{
				throw EditError("no clip " + std::to_string(id));
			}

			const double start = clip->Start;
			const TimelineGrid grid = ActiveGrid(project, sequence, start);
			const std::vector<double> beats = grid.Beats(start - tolerance, start + tolerance);
			const double beat = Snap(start, beats, tolerance);

			if (std::abs(beat - start) < Epsilon)
			{
				continue;
			}

			const EditClip* previous = nullptr;

			for (const EditClip& other : track->Clips)
			{
				if (other.Id != id && std::abs(other.End() - start) < 1.0e-6)
				{
					previous = &other;
				}
			}

			if (previous)
			{
				const ClipId before = previous->Id;

				if (beat > start)
				{
					TrimClip(project, sequence, id, ClipEdge::In, beat, false);
					TrimClip(project, sequence, before, ClipEdge::Out, beat, false);
				}
				else
				{
					TrimClip(project, sequence, before, ClipEdge::Out, beat, false);
					TrimClip(project, sequence, id, ClipEdge::In, beat, false);
				}
			}
			else
			{
				MoveClip(project, sequence, id, beat);
			}

			++moved;
		}

		return moved;
	}

	const char* ToString(BeatHitAnchor anchor)
	{
		switch (anchor)
		{
		case BeatHitAnchor::Bar:
			return "bar";
		case BeatHitAnchor::Marker:
			return "marker";
		default:
			return "beat";
		}
	}

	bool ParseBeatHitAnchor(std::string_view text, BeatHitAnchor& anchor)
	{
		for (const BeatHitAnchor a : { BeatHitAnchor::Beat, BeatHitAnchor::Bar, BeatHitAnchor::Marker })
		{
			if (text == ToString(a))
			{
				anchor = a;
				return true;
			}
		}

		return false;
	}

	BeatHitResult ApplyBeatHits(EditProject& project, EditSequence& sequence, ClipId id, const BeatHitDesc& desc)
	{
		EditClip* clip = sequence.FindClip(id);

		if (!clip)
		{
			throw EditError("no clip " + std::to_string(id));
		}

		const BeatHitPreset* preset = FindBeatHit(desc.Effect);

		if (!preset)
		{
			throw EditError("not a beat hit: " + desc.Effect);
		}

		const double from = desc.To > desc.From ? std::max(desc.From, clip->Start) : clip->Start;
		const double to = desc.To > desc.From ? std::min(desc.To, clip->End()) : clip->End();
		std::vector<double> anchors;

		if (desc.Anchor == BeatHitAnchor::Marker)
		{
			for (const EditMarker& m : sequence.Markers)
			{
				if (m.Time >= from && m.Time < to && (desc.MarkerKind.empty() || m.Kind == desc.MarkerKind))
				{
					anchors.push_back(m.Time);
				}
			}

			std::sort(anchors.begin(), anchors.end());
		}
		else
		{
			for (const double t : ActiveGrid(project, sequence, from).Beats(from, to, desc.Anchor == BeatHitAnchor::Bar))
			{
				if (t >= from && t < to)
				{
					anchors.push_back(t);
				}
			}
		}

		std::vector<double> times;
		const std::uint32_t every = std::max<std::uint32_t>(desc.Every, 1);

		for (std::size_t i = 0; i < anchors.size(); i += every)
		{
			times.push_back(anchors[i]);
		}

		if (times.empty())
		{
			throw EditError("no anchors in that range");
		}

		const double attack = std::max(desc.Attack >= 0.0 ? desc.Attack : preset->Attack, 0.0);
		const double decay = std::max(desc.Decay >= 0.0 ? desc.Decay : preset->Decay, 1.0e-3);
		ClipEffect& effect = AddClipEffect(*clip, desc.Effect);
		KeyClipEffect(*clip, effect.Id, "intensity", 0.0, Tooling::Json(std::clamp(desc.Intensity, 0.0f, 2.0f)), Ease::Linear, true);
		Track<float>& hit = effect.Numbers["hit"];
		double free = -1.0e300; // Where the last burst ended.

		for (std::size_t i = 0; i < times.size(); ++i)
		{
			const double t = times[i];
			const double next = i + 1 < times.size() ? times[i + 1] : 1.0e300;
			// Bursts share the gap between anchors: decay at most up to the next one's attack.
			const double up = std::min(attack, std::max(t - free, 0.0));
			const double down = std::min(decay, std::max((next - t) * (attack > 0.0 ? 0.75 : 1.0), 1.0e-3));

			if (up > 1.0e-6)
			{
				hit.Set(clip->SourceAt(t - up), 0.0f, Ease::QuadIn);
			}

			hit.Set(clip->SourceAt(t), 1.0f, Ease::QuadOut);
			hit.Set(clip->SourceAt(t + down), 0.0f, Ease::Linear);
			free = t + down;
		}

		return { effect.Id, times.size() };
	}

	std::size_t RampsOnHits(
		EditProject& project, EditSequence& sequence, ClipId id, std::span<const double> times, float slow, double length, EaseSpec ease)
	{
		EditTrack* track = nullptr;
		EditClip* clip = sequence.FindClip(id, &track);

		if (!clip)
		{
			throw EditError("no clip " + std::to_string(id));
		}

		if (clip->Freeze)
		{
			throw EditError("a frozen clip has no speed to ramp");
		}

		if (!(slow > 0.0f) || !(length > 0.0))
		{
			throw EditError("slow and length must be positive");
		}

		Track<float> scale = clip->Project.TimeScale;
		std::vector<double> hits(times.begin(), times.end());
		std::sort(hits.begin(), hits.end());
		double last = -1.0e300;
		std::size_t count = 0;

		for (const double t : hits)
		{
			if (t < clip->Start || t > clip->End() || t - last < 2.0 * length * std::abs(clip->Speed))
			{
				continue;
			}

			// Speed keys are in the clip's source seconds (its own timeline).
			const double s = clip->SourceAt(t);
			const double reach = length * std::abs(clip->Speed);
			scale.Set(s - reach, 1.0f, ease);
			scale.Set(s, slow, ease);
			scale.Set(s + reach, 1.0f, ease);
			last = t;
			++count;
		}

		if (count > 0)
		{
			SetClipTimeScale(project, sequence, id, scale);
		}

		return count;
	}

	std::size_t FxOnHits(
		EditSequence& sequence, std::string_view trackId, std::span<const double> times, const std::vector<FxEvent>& events)
	{
		EditTrack* track = sequence.FindTrack(trackId);

		if (!track || track->Kind != TrackKind::Fx)
		{
			throw EditError("no FX track " + std::string(trackId));
		}

		if (events.empty())
		{
			throw EditError("no FX events to place");
		}

		std::uint32_t next = 1;

		for (const EditTrack& t : sequence.Tracks)
		{
			for (const FxEvent& fx : t.Fx)
			{
				next = std::max(next, fx.Id + 1);
			}
		}

		std::size_t count = 0;

		for (const double t : times)
		{
			for (const FxEvent& preset : events)
			{
				FxEvent fx = preset;
				fx.Time = t + preset.Time;
				fx.Id = next++;
				track->Fx.push_back(fx);
				++count;
			}
		}

		std::stable_sort(track->Fx.begin(), track->Fx.end(),
			[](const FxEvent& a, const FxEvent& b)
			{
				return a.Time < b.Time;
			});
		return count;
	}

} // namespace Swim::Replay
