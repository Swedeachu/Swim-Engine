#include "Engine/Systems/Replay/EditHistory.h"

#include <algorithm>
#include <functional>

namespace Swim::Replay
{

	namespace
	{

		// Beyond this many differing lines in the middle the diff gives up searching and
		// stores the middle as one hunk (its memory grows with the square of the distance).
		constexpr int MaxDistance = 2048;

		std::size_t LinesBytes(const HistoryLines& lines)
		{
			std::size_t bytes = 0;

			for (const std::string& line : lines)
			{
				bytes += sizeof(std::string) + (line.size() > 15 ? line.capacity() : 0);
			}

			return bytes;
		}

	} // namespace

	HistoryLines SplitHistoryLines(std::string_view text)
	{
		HistoryLines lines;
		std::size_t start = 0;

		while (start <= text.size())
		{
			const std::size_t end = text.find('\n', start);

			if (end == std::string_view::npos)
			{
				if (start < text.size())
				{
					lines.emplace_back(text.substr(start));
				}

				break;
			}

			lines.emplace_back(text.substr(start, end - start));
			start = end + 1;
		}

		return lines;
	}

	std::string JoinHistoryLines(const HistoryLines& lines)
	{
		std::size_t size = 0;

		for (const std::string& line : lines)
		{
			size += line.size() + 1;
		}

		std::string text;
		text.reserve(size);

		for (const std::string& line : lines)
		{
			text += line;
			text += '\n';
		}

		return text;
	}

	std::size_t HistoryDelta::Bytes() const
	{
		std::size_t bytes = sizeof(HistoryDelta);

		for (const Hunk& hunk : Hunks)
		{
			bytes += sizeof(Hunk) + LinesBytes(hunk.Removed) + LinesBytes(hunk.Added);
		}

		return bytes;
	}

	HistoryDelta DiffHistoryLines(const HistoryLines& older, const HistoryLines& newer)
	{
		HistoryDelta delta;
		const std::size_t total = older.size();
		std::size_t prefix = 0;

		while (prefix < older.size() && prefix < newer.size() && older[prefix] == newer[prefix])
		{
			++prefix;
		}

		std::size_t suffix = 0;

		while (suffix < older.size() - prefix && suffix < newer.size() - prefix &&
			older[older.size() - 1 - suffix] == newer[newer.size() - 1 - suffix])
		{
			++suffix;
		}

		const int n = static_cast<int>(older.size() - prefix - suffix);
		const int m = static_cast<int>(newer.size() - prefix - suffix);

		if (n == 0 && m == 0)
		{
			return delta;
		}

		const auto oneHunk = [&]
		{
			HistoryDelta::Hunk hunk;
			hunk.At = static_cast<std::uint32_t>(prefix);
			hunk.Removed.assign(older.begin() + static_cast<std::ptrdiff_t>(prefix),
				older.begin() + static_cast<std::ptrdiff_t>(prefix + static_cast<std::size_t>(n)));
			hunk.Added.assign(newer.begin() + static_cast<std::ptrdiff_t>(prefix),
				newer.begin() + static_cast<std::ptrdiff_t>(prefix + static_cast<std::size_t>(m)));
			delta.Hunks.push_back(std::move(hunk));
			return delta;
		};

		if (n == 0 || m == 0)
		{
			return oneHunk();
		}

		// Lines compared by hash first.
		std::vector<std::size_t> a(static_cast<std::size_t>(n));
		std::vector<std::size_t> b(static_cast<std::size_t>(m));
		const std::hash<std::string> hash;

		for (int i = 0; i < n; ++i)
		{
			a[static_cast<std::size_t>(i)] = hash(older[prefix + static_cast<std::size_t>(i)]);
		}

		for (int j = 0; j < m; ++j)
		{
			b[static_cast<std::size_t>(j)] = hash(newer[prefix + static_cast<std::size_t>(j)]);
		}

		const auto same = [&](int x, int y)
		{
			return a[static_cast<std::size_t>(x)] == b[static_cast<std::size_t>(y)] &&
				older[prefix + static_cast<std::size_t>(x)] == newer[prefix + static_cast<std::size_t>(y)];
		};

		// Myers: trace[d][k + d] is the furthest x on diagonal k after d edits.
		std::vector<std::vector<int>> trace;
		int found = -1;

		for (int d = 0; d <= std::min(n + m, MaxDistance); ++d)
		{
			std::vector<int> v(static_cast<std::size_t>(2 * d + 1));
			const std::vector<int>* previous = d > 0 ? &trace.back() : nullptr;

			for (int k = -d; k <= d; k += 2)
			{
				int x = 0;

				if (d > 0)
				{
					const auto at = [&](int kk)
					{
						return (*previous)[static_cast<std::size_t>(kk + d - 1)];
					};
					x = (k == -d || (k != d && at(k - 1) < at(k + 1))) ? at(k + 1) : at(k - 1) + 1;
				}

				int y = x - k;

				while (x < n && y < m && same(x, y))
				{
					++x;
					++y;
				}

				v[static_cast<std::size_t>(k + d)] = x;

				if (x >= n && y >= m)
				{
					found = d;
					break;
				}
			}

			trace.push_back(std::move(v));

			if (found >= 0)
			{
				break;
			}
		}

		if (found < 0)
		{
			return oneHunk();
		}

		// Back from (n, m): the edit script, reversed.
		std::vector<char> ops; // 'E'qual, 'D'elete (older), 'I'nsert (newer).
		int x = n;
		int y = m;

		for (int d = found; d > 0; --d)
		{
			const std::vector<int>& previous = trace[static_cast<std::size_t>(d - 1)];
			const auto at = [&](int kk)
			{
				return previous[static_cast<std::size_t>(kk + d - 1)];
			};
			const int k = x - y;
			const bool down = k == -d || (k != d && at(k - 1) < at(k + 1));
			const int previousK = down ? k + 1 : k - 1;
			const int previousX = at(previousK);
			const int previousY = previousX - previousK;
			const int startX = down ? previousX : previousX + 1;
			const int startY = down ? previousY + 1 : previousY;

			while (x > startX && y > startY)
			{
				ops.push_back('E');
				--x;
				--y;
			}

			ops.push_back(down ? 'I' : 'D');
			x = previousX;
			y = previousY;
		}

		while (x > 0 && y > 0)
		{
			ops.push_back('E');
			--x;
			--y;
		}

		std::reverse(ops.begin(), ops.end());
		std::size_t i = prefix;
		std::size_t j = prefix;
		bool open = false;

		for (const char op : ops)
		{
			if (op == 'E')
			{
				open = false;
				++i;
				++j;
				continue;
			}

			if (!open)
			{
				delta.Hunks.push_back({ static_cast<std::uint32_t>(i), {}, {} });
				open = true;
			}

			if (op == 'D')
			{
				delta.Hunks.back().Removed.push_back(older[i++]);
			}
			else
			{
				delta.Hunks.back().Added.push_back(newer[j++]);
			}
		}

		(void)total;
		return delta;
	}

	HistoryLines ApplyHistoryDelta(const HistoryLines& older, const HistoryDelta& delta)
	{
		HistoryLines out;
		out.reserve(older.size());
		std::size_t cursor = 0;

		for (const HistoryDelta::Hunk& hunk : delta.Hunks)
		{
			const std::size_t at = std::min<std::size_t>(hunk.At, older.size());
			out.insert(out.end(), older.begin() + static_cast<std::ptrdiff_t>(cursor), older.begin() + static_cast<std::ptrdiff_t>(at));
			out.insert(out.end(), hunk.Added.begin(), hunk.Added.end());
			cursor = std::min(older.size(), at + hunk.Removed.size());
		}

		out.insert(out.end(), older.begin() + static_cast<std::ptrdiff_t>(cursor), older.end());
		return out;
	}

	HistoryLines RevertHistoryDelta(const HistoryLines& newer, const HistoryDelta& delta)
	{
		HistoryLines out;
		out.reserve(newer.size());
		std::size_t cursor = 0;
		std::ptrdiff_t offset = 0; // Newer index minus older index before the hunk.

		for (const HistoryDelta::Hunk& hunk : delta.Hunks)
		{
			const auto at = static_cast<std::size_t>(
				std::clamp<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(hunk.At) + offset, 0, static_cast<std::ptrdiff_t>(newer.size())));
			out.insert(out.end(), newer.begin() + static_cast<std::ptrdiff_t>(cursor), newer.begin() + static_cast<std::ptrdiff_t>(at));
			out.insert(out.end(), hunk.Removed.begin(), hunk.Removed.end());
			cursor = std::min(newer.size(), at + hunk.Added.size());
			offset += static_cast<std::ptrdiff_t>(hunk.Added.size()) - static_cast<std::ptrdiff_t>(hunk.Removed.size());
		}

		out.insert(out.end(), newer.begin() + static_cast<std::ptrdiff_t>(cursor), newer.end());
		return out;
	}

} // namespace Swim::Replay
