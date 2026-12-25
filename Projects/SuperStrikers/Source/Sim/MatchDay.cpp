#include "Sim/MatchDay.h"

#include <chrono>

namespace SuperStrikers
{

	MatchDay::~MatchDay() { End(); }

	void MatchDay::Add(int fixture, const MatchSetup& setup)
	{
		auto row = std::make_unique<Row>();
		row->Fixture = fixture;
		row->Game = std::make_unique<Match>(setup);
		Fill(*row);
		rows.push_back(std::move(row));
	}

	void MatchDay::Begin(int first)
	{
		End();
		live = first >= 0 && first < Count() ? first : -1;
		liveNow = live;
		hurry = false;
		owed = 0.0f;

		if (Count() > (live >= 0 ? 1 : 0))
		{
			worker = std::jthread([this](const std::stop_token& stop) { Work(stop); });
		}
	}

	void MatchDay::End()
	{
		if (worker.joinable())
		{
			worker.request_stop();
			worker.join();
		}
	}

	void MatchDay::Fill(Row& row)
	{
		const Match& game = *row.Game;
		row.Info.Fixture = row.Fixture;
		row.Info.Teams = game.Setup().Teams;
		row.Info.Score = game.Score();
		row.Info.Minute = game.Minute();
		row.Info.Half = game.View().Half;
		row.Info.Over = game.Over();
		row.Info.Heat = static_cast<int>(row.Hot);
		row.Seen = game.View();
	}

	void MatchDay::StepRow(Row& row, int index, int ticks)
	{
		const std::scoped_lock hold(row.Lock);

		if (index == liveNow.load() || row.Game->Over())
		{
			return;
		}

		std::vector<Flash> news;

		for (int i = 0; i < ticks && !row.Game->Over(); ++i)
		{
			row.Game->Step();
			// Nobody plays a replay in the background: five seconds of dancing are enough.
			const MatchSnapshot& view = row.Game->View();

			if ((view.Now == Phase::Goal || view.Now == Phase::HalfTime || view.Now == Phase::Stoppage) && view.PhaseTime > 5.0f)
			{
				row.Game->ContinueFromGoal();
			}
		}

		for (const MatchEvent& event : row.Game->TakeEvents())
		{
			row.Hot += event.Kind == MatchEventKind::Shot ? 1.0f : (event.Kind == MatchEventKind::Save ? 1.5f : 0.0f);

			if (event.Kind == MatchEventKind::Goal || event.Kind == MatchEventKind::OwnGoal)
			{
				row.Hot += 5.0f;
				news.push_back({ index, event.Team, event.Player >= 0 ? SlotOf(event.Player) : -1, false, row.Game->Score() });
			}
			else if (event.Kind == MatchEventKind::FullTime)
			{
				news.push_back({ index, row.Game->Winner(), -1, true, row.Game->Score() });
			}
		}

		row.Hot *= std::pow(0.94f, static_cast<float>(ticks) * TickSeconds);
		Fill(row);

		if (!news.empty())
		{
			const std::scoped_lock flash(flashLock);
			flashes.insert(flashes.end(), news.begin(), news.end());
		}
	}

	void MatchDay::Work(const std::stop_token& stop)
	{
		while (!stop.stop_requested())
		{
			const bool fast = hurry;
			int ticks = fast ? 240 : static_cast<int>(owed.load() / TickSeconds);

			if (ticks <= 0 || OthersOver())
			{
				std::this_thread::sleep_for(std::chrono::milliseconds(OthersOver() ? 20 : 2));
				continue;
			}

			ticks = std::min(ticks, fast ? 240 : 30);

			if (!fast)
			{
				owed.fetch_sub(static_cast<float>(ticks) * TickSeconds);
			}

			for (int i = 0; i < Count() && !stop.stop_requested(); ++i)
			{
				StepRow(*rows[static_cast<std::size_t>(i)], i, ticks);
			}
		}
	}

	void MatchDay::Watch(int channel)
	{
		if (channel < 0 || channel >= Count() || channel == live)
		{
			return;
		}

		if (live >= 0)
		{
			Row& old = *rows[static_cast<std::size_t>(live)];
			const std::scoped_lock hold(old.Lock);
			Fill(old);
		}

		Row& next = *rows[static_cast<std::size_t>(channel)];
		const std::scoped_lock hold(next.Lock); // Once it is ours no step is under way.
		live = channel;
		liveNow = channel;
		next.Game->TakeEvents();

		if (!worker.joinable() && Count() > 1)
		{
			worker = std::jthread([this](const std::stop_token& stop) { Work(stop); });
		}
	}

	void MatchDay::Advance(float seconds)
	{
		// Never more than half a second behind: a long frame is not made up for.
		const float now = owed.load();
		owed.fetch_add(std::clamp(seconds, 0.0f, std::max(0.0f, 0.5f - now)));
	}

	bool MatchDay::OthersOver() const
	{
		for (int i = 0; i < Count(); ++i)
		{
			if (i != liveNow.load() && !Info(i).Over)
			{
				return false;
			}
		}

		return true;
	}

	MatchDay::Channel MatchDay::Info(int channel) const
	{
		const Row& row = *rows[static_cast<std::size_t>(channel)];
		const std::scoped_lock hold(row.Lock);

		if (channel == live)
		{
			// Ours: straight from the match, but only the caller's thread may ask for that.
			Channel info = row.Info;

			if (std::this_thread::get_id() != worker.get_id())
			{
				info.Score = row.Game->Score();
				info.Minute = row.Game->Minute();
				info.Half = row.Game->View().Half;
				info.Over = row.Game->Over();
			}

			return info;
		}

		return row.Info;
	}

	MatchSnapshot MatchDay::Picture(int channel) const
	{
		const Row& row = *rows[static_cast<std::size_t>(channel)];
		const std::scoped_lock hold(row.Lock);
		return channel == live ? row.Game->View() : row.Seen;
	}

	std::vector<MatchDay::Flash> MatchDay::TakeFlashes()
	{
		const std::scoped_lock hold(flashLock);
		return std::exchange(flashes, {});
	}

} // namespace SuperStrikers
