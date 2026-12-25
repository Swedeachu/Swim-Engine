#include "Engine/Components/Spline.h"

#include <algorithm>
#include <cmath>

namespace Engine
{

	namespace
	{

		glm::vec3 Unit(const glm::vec3& v, const glm::vec3& otherwise = glm::vec3(0.0f, 0.0f, -1.0f))
		{
			const float length = glm::length(v);
			return length > 1.0e-6f ? v / length : otherwise;
		}

		glm::vec3 Bezier(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d, float t)
		{
			const float s = 1.0f - t;
			return a * (s * s * s) + b * (3.0f * s * s * t) + c * (3.0f * s * t * t) + d * (t * t * t);
		}

		// The two inner Bezier points of a segment of a smooth line (Catmull-Rom, by the chord
		// lengths, so that points close together make no loops).
		void SmoothControls(const Spline& spline, std::size_t segment, glm::vec3& b, glm::vec3& c)
		{
			const auto& points = spline.Points;
			const std::size_t n = points.size();
			const std::size_t next = (segment + 1) % n;
			const glm::vec3 p1 = points[segment];
			const glm::vec3 p2 = points[next];
			const glm::vec3 p0 = spline.Closed || segment > 0 ? points[(segment + n - 1) % n] : p1 * 2.0f - p2;
			const glm::vec3 p3 = spline.Closed || next + 1 < n ? points[(next + 1) % n] : p2 * 2.0f - p1;
			const float d1 = std::sqrt(std::max(glm::length(p1 - p0), 1.0e-4f));
			const float d2 = std::sqrt(std::max(glm::length(p2 - p1), 1.0e-4f));
			const float d3 = std::sqrt(std::max(glm::length(p3 - p2), 1.0e-4f));
			b = (p2 * (d1 * d1) - p0 * (d2 * d2) + p1 * (2.0f * d1 * d1 + 3.0f * d1 * d2 + d2 * d2)) / (3.0f * d1 * (d1 + d2));
			c = (p1 * (d3 * d3) - p3 * (d2 * d2) + p2 * (2.0f * d3 * d3 + 3.0f * d3 * d2 + d2 * d2)) / (3.0f * d3 * (d3 + d2));
		}

		// Where the rounding of a corner begins and ends, and the control points between.
		struct Rounding
		{
			glm::vec3 From{ 0.0f };
			glm::vec3 To{ 0.0f };
			glm::vec3 B{ 0.0f };
			glm::vec3 C{ 0.0f };
			float Length = 0.0f;
			bool Round = false;
		};

		Rounding RoundCorner(const Spline& spline, std::size_t point)
		{
			const auto& points = spline.Points;
			const std::size_t n = points.size();
			Rounding result;
			result.From = result.To = points[point];

			if (n < 3 || (!spline.Closed && (point == 0 || point + 1 == n)))
			{
				return result;
			}

			const glm::vec3 before = points[(point + n - 1) % n];
			const glm::vec3 after = points[(point + 1) % n];
			const glm::vec3 in = Unit(points[point] - before);
			const glm::vec3 out = Unit(after - points[point]);
			const float turn = std::acos(std::clamp(glm::dot(in, out), -1.0f, 1.0f));

			if (turn < 0.01f)
			{
				return result;
			}

			// Never past the middle of a straight: the next corner needs the other half.
			const float room = std::min(glm::length(points[point] - before), glm::length(after - points[point])) * 0.49f;
			const float reach = std::min(spline.GetRadius(point) * std::tan(std::min(turn, 3.0f) * 0.5f), room);

			if (reach < 0.01f)
			{
				return result;
			}

			const float radius = reach / std::tan(std::min(turn, 3.0f) * 0.5f);
			const float handle = radius * 4.0f / 3.0f * std::tan(turn * 0.25f);
			result.Round = true;
			result.From = points[point] - in * reach;
			result.To = points[point] + out * reach;
			result.B = result.From + in * handle;
			result.C = result.To - out * handle;
			result.Length = radius * turn;
			return result;
		}

		template <typename T> void TrimList(std::vector<T>& list, std::size_t size)
		{
			if (std::all_of(list.begin(), list.begin() + static_cast<std::ptrdiff_t>(std::min(list.size(), size)), [](const T& value) { return value == T(0.0f); }))
			{
				list.clear();
				return;
			}

			list.resize(size, T(0.0f));
		}

		template <typename T> void InsertInto(std::vector<T>& list, std::size_t at, const T& value)
		{
			if (!list.empty())
			{
				list.insert(list.begin() + static_cast<std::ptrdiff_t>(std::min(at, list.size())), value);
			}
		}

	} // namespace

	void Spline::Trim()
	{
		const std::size_t size = Points.size();
		TrimList(Radii, size);
		TrimList(Widths, size);
		TrimList(Banks, size);
		TrimList(In, size);
		TrimList(Out, size);
	}

	std::size_t Spline::Insert(std::size_t segment, float part)
	{
		const std::size_t n = Points.size();

		if (segment >= GetSegmentCount())
		{
			// On past its end, in the direction it had.
			Points.push_back(n > 1 ? Points[n - 1] * 2.0f - Points[n - 2] : n == 1 ? Points[0] + glm::vec3(10.0f, 0.0f, 0.0f) : glm::vec3(0.0f));
			Trim();
			return Points.size() - 1;
		}

		part = std::clamp(part, 0.0f, 1.0f);
		const std::size_t next = (segment + 1) % n;
		const std::size_t at = segment + 1;
		const auto full = [n](auto& list)
		{
			if (!list.empty())
			{
				list.resize(n, typename std::remove_reference_t<decltype(list)>::value_type(0.0f));
			}
		};
		full(Radii);
		full(Widths);
		full(Banks);
		glm::vec3 position = glm::mix(Points[segment], Points[next], part);
		// Two widths of their own make a third; with one that is as usual the new one is, too.
		const float width = !Widths.empty() && Widths[segment] > 0.0f && Widths[next] > 0.0f ? glm::mix(Widths[segment], Widths[next], part) : 0.0f;
		const float bank = glm::mix(GetBank(segment), GetBank(next), part);
		const float radius = Shape == SplineShape::Corners ? glm::mix(GetRadius(segment), GetRadius(next), part) : 0.0f;

		if (Shape == SplineShape::Handles)
		{
			In.resize(n, glm::vec3(0.0f));
			Out.resize(n, glm::vec3(0.0f));
			const glm::vec3 a = Points[segment];
			const glm::vec3 b = a + Out[segment];
			const glm::vec3 d = Points[next];
			const glm::vec3 c = d + In[next];
			const glm::vec3 ab = glm::mix(a, b, part);
			const glm::vec3 bc = glm::mix(b, c, part);
			const glm::vec3 cd = glm::mix(c, d, part);
			const glm::vec3 abc = glm::mix(ab, bc, part);
			const glm::vec3 bcd = glm::mix(bc, cd, part);
			position = glm::mix(abc, bcd, part);
			Out[segment] = ab - a;
			In[next] = cd - d;
			In.insert(In.begin() + static_cast<std::ptrdiff_t>(at), abc - position);
			Out.insert(Out.begin() + static_cast<std::ptrdiff_t>(at), bcd - position);
		}
		else
		{
			In.clear();
			Out.clear();

			if (Shape == SplineShape::Smooth)
			{
				glm::vec3 b;
				glm::vec3 c;
				SmoothControls(*this, segment, b, c);
				position = Bezier(Points[segment], b, c, Points[next], part);
			}
		}

		Points.insert(Points.begin() + static_cast<std::ptrdiff_t>(at), position);
		InsertInto(Radii, at, radius);
		InsertInto(Widths, at, width);
		InsertInto(Banks, at, bank);
		Trim();
		return at;
	}

	void Spline::Remove(std::size_t point)
	{
		const auto drop = [point](auto& list)
		{
			if (point < list.size())
			{
				list.erase(list.begin() + static_cast<std::ptrdiff_t>(point));
			}
		};
		drop(Points);
		drop(Radii);
		drop(Widths);
		drop(Banks);
		drop(In);
		drop(Out);
		Trim();
	}

	void Spline::Reverse()
	{
		const std::size_t size = Points.size();
		const auto turn = [size](auto& list)
		{
			if (!list.empty())
			{
				list.resize(size, typename std::remove_reference_t<decltype(list)>::value_type(0.0f));
				std::reverse(list.begin(), list.end());
			}
		};
		turn(Points);
		turn(Radii);
		turn(Widths);
		turn(Banks);
		turn(In);
		turn(Out);
		std::swap(In, Out);

		for (float& bank : Banks)
		{
			bank = -bank; // The same side stays down.
		}
	}

	void Spline::MakeHandles()
	{
		const std::size_t n = Points.size();
		In.assign(n, glm::vec3(0.0f));
		Out.assign(n, glm::vec3(0.0f));

		for (std::size_t s = 0; s < GetSegmentCount(); ++s)
		{
			glm::vec3 b;
			glm::vec3 c;
			SmoothControls(*this, s, b, c);
			Out[s] = b - Points[s];
			In[(s + 1) % n] = c - Points[(s + 1) % n];
		}

		// At the ends of an open line the free handle mirrors the other.
		if (!Closed && n > 1)
		{
			In.front() = -Out.front();
			Out.back() = -In.back();
		}
	}

	glm::vec3 SplineCurve::Sample::GetRight() const
	{
		const glm::vec3 level = Unit(glm::cross(Forward, glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(1.0f, 0.0f, 0.0f));
		const glm::vec3 up = glm::cross(level, Forward);
		const float angle = glm::radians(Bank);
		return level * std::cos(angle) - up * std::sin(angle);
	}

	SplineCurve::SplineCurve(const Spline& spline, float spacing)
	{
		const std::size_t n = spline.Points.size();
		closed = spline.Closed && n > 1;

		if (n == 0)
		{
			return;
		}

		spacing = std::max(spacing, 0.01f);
		std::vector<glm::vec3> line;
		std::vector<std::size_t> pointAt(n, 0); // Which vertex of the line is nearest to each point.
		const auto bend = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d, bool last)
		{
			const float about = glm::length(b - a) + glm::length(c - b) + glm::length(d - c);
			const int steps = std::clamp(static_cast<int>(std::ceil(about / spacing)), 2, 4096);

			for (int i = 0; i < steps + (last ? 1 : 0); ++i)
			{
				line.push_back(Bezier(a, b, c, d, static_cast<float>(i) / static_cast<float>(steps)));
			}
		};
		const auto straight = [&](const glm::vec3& a, const glm::vec3& b)
		{
			const int steps = std::clamp(static_cast<int>(std::ceil(glm::length(b - a) / spacing)), 1, 4096);

			for (int i = 0; i < steps; ++i)
			{
				line.push_back(glm::mix(a, b, static_cast<float>(i) / static_cast<float>(steps)));
			}
		};

		if (n == 1)
		{
			line.push_back(spline.Points[0]);
		}
		else if (spline.Shape == SplineShape::Corners)
		{
			for (std::size_t p = 0; p < n; ++p)
			{
				const Rounding corner = RoundCorner(spline, p);
				pointAt[p] = line.size();

				if (corner.Round)
				{
					const std::size_t before = line.size();
					bend(corner.From, corner.B, corner.C, corner.To, false);
					pointAt[p] = (before + line.size()) / 2; // The middle of the bend.
				}

				if (closed || p + 1 < n)
				{
					straight(corner.To, RoundCorner(spline, (p + 1) % n).From);
				}
				else
				{
					line.push_back(corner.To);
				}
			}
		}
		else
		{
			for (std::size_t s = 0; s < spline.GetSegmentCount(); ++s)
			{
				const std::size_t next = (s + 1) % n;
				glm::vec3 b = spline.Points[s] + spline.GetOut(s);
				glm::vec3 c = spline.Points[next] + spline.GetIn(next);

				if (spline.Shape == SplineShape::Smooth)
				{
					SmoothControls(spline, s, b, c);
				}

				pointAt[s] = line.size();
				bend(spline.Points[s], b, c, spline.Points[next], !closed && s + 1 == spline.GetSegmentCount());
			}

			if (!closed)
			{
				pointAt[n - 1] = line.size() - 1;
			}
		}

		samples.resize(line.size());

		for (std::size_t i = 0; i < line.size(); ++i)
		{
			const std::size_t before = i > 0 ? i - 1 : closed ? line.size() - 1 : 0;
			const std::size_t after = i + 1 < line.size() ? i + 1 : closed ? 0 : i;
			samples[i].Position = line[i];
			samples[i].Forward = Unit(line[after] - line[before]);
			samples[i].Distance = i > 0 ? samples[i - 1].Distance + glm::length(line[i] - line[i - 1]) : 0.0f;
		}

		length = samples.back().Distance + (closed ? glm::length(line.front() - line.back()) : 0.0f);
		pointDistances.resize(n);

		for (std::size_t p = 0; p < n; ++p)
		{
			pointDistances[p] = samples[pointAt[p]].Distance;
		}

		// Width and bank ease from point to point.
		for (Sample& sample : samples)
		{
			const float place = ToPlace(sample.Distance);
			const std::size_t a = std::min(static_cast<std::size_t>(std::max(place, 0.0f)), n - 1);
			const std::size_t b = closed ? (a + 1) % n : std::min(a + 1, n - 1);
			const float t = glm::smoothstep(0.0f, 1.0f, place - static_cast<float>(a));
			sample.Width = glm::mix(spline.GetWidth(a), spline.GetWidth(b), t);
			sample.Bank = glm::mix(spline.GetBank(a), spline.GetBank(b), t);
		}
	}

	SplineCurve::Sample SplineCurve::At(float distance) const
	{
		if (samples.empty())
		{
			return {};
		}

		if (samples.size() == 1 || length <= 0.0f)
		{
			return samples.front();
		}

		distance = closed ? distance - length * std::floor(distance / length) : std::clamp(distance, 0.0f, length);
		const auto after = std::upper_bound(samples.begin(), samples.end(), distance, [](float d, const Sample& sample) { return d < sample.Distance; });
		const Sample& a = after == samples.begin() ? samples.front() : *(after - 1);
		const bool wraps = after == samples.end();
		const Sample& b = wraps ? (closed ? samples.front() : samples.back()) : *after;
		const float end = wraps ? length : b.Distance;
		const float t = end > a.Distance ? std::clamp((distance - a.Distance) / (end - a.Distance), 0.0f, 1.0f) : 0.0f;
		Sample result;
		result.Position = glm::mix(a.Position, b.Position, t);
		result.Forward = Unit(glm::mix(a.Forward, b.Forward, t), a.Forward);
		result.Distance = distance;
		result.Width = glm::mix(a.Width, b.Width, t);
		result.Bank = glm::mix(a.Bank, b.Bank, t);
		return result;
	}

	float SplineCurve::ToDistance(float place) const
	{
		const std::size_t n = pointDistances.size();

		if (n == 0)
		{
			return 0.0f;
		}

		if (!closed)
		{
			place = std::clamp(place, 0.0f, static_cast<float>(n - 1));
		}

		const float whole = std::floor(place);
		const auto a = static_cast<std::size_t>((static_cast<long long>(whole) % static_cast<long long>(n) + static_cast<long long>(n)) % static_cast<long long>(n));
		const std::size_t b = closed ? (a + 1) % n : std::min(a + 1, n - 1);
		float span = pointDistances[b] - pointDistances[a];
		span = closed && span <= 0.0f ? span + length : span;
		const float distance = pointDistances[a] + span * (place - whole);
		return closed && distance >= length ? distance - length : distance;
	}

	float SplineCurve::ToPlace(float distance) const
	{
		const std::size_t n = pointDistances.size();

		if (n < 2 || length <= 0.0f)
		{
			return 0.0f;
		}

		distance = closed ? distance - length * std::floor(distance / length) : std::clamp(distance, 0.0f, length);

		// The first point of a line with a rounded start lies a little way along it.
		if (closed && distance < pointDistances[0])
		{
			distance += length;
		}

		const std::size_t last = closed ? n : n - 1;

		for (std::size_t p = 0; p < last; ++p)
		{
			const float from = pointDistances[p];
			const float to = p + 1 < n ? pointDistances[p + 1] : pointDistances[0] + length;

			if (distance <= to || p + 1 == last)
			{
				return static_cast<float>(p) + (to > from ? std::clamp((distance - from) / (to - from), 0.0f, 1.0f) : 0.0f);
			}
		}

		return 0.0f;
	}

	float SplineCurve::FindNearest(const glm::vec3& point) const
	{
		float best = 1.0e30f;
		float result = 0.0f;

		for (std::size_t i = 0; i + (closed ? 0 : 1) < samples.size(); ++i)
		{
			const Sample& a = samples[i];
			const Sample& b = samples[(i + 1) % samples.size()];
			const glm::vec3 along = b.Position - a.Position;
			const float t = std::clamp(glm::dot(point - a.Position, along) / std::max(glm::dot(along, along), 1.0e-12f), 0.0f, 1.0f);
			const float away = glm::length(point - a.Position - along * t);

			if (away < best)
			{
				best = away;
				const float end = i + 1 < samples.size() ? b.Distance : length;
				result = glm::mix(a.Distance, end, t);
			}
		}

		return result;
	}

} // namespace Engine
