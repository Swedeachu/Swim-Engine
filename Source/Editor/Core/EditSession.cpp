#include "Editor/Core/EditSession.h"

#include <algorithm>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace SwimEditor
{

	using Engine::EntityRecord;
	using Engine::ValueObject;

	namespace
	{

		// Never the same for two sessions: what is shown of one is not taken for the other.
		std::uint64_t NextRevision()
		{
			static std::uint64_t last = 0;
			return ++last;
		}

	} // namespace

	void EditSession::Open(Engine::SceneDocument value)
	{
		document = std::move(value);
		assets.clear();
		history.clear();
		position = 0;
		savedPosition = 0;
		open = {};
		depth = 0;
		sealed = false;
		revision = NextRevision();

		if (listener)
		{
			ChangeSet all;
			all.Everything = true;
			listener(all);
		}
	}

	void EditSession::Begin(std::string label, std::string mergeKey)
	{
		if (depth++ == 0)
		{
			open = {};
			open.Label = std::move(label);
			open.MergeKey = std::move(mergeKey);
		}
	}

	bool EditSession::IsNothing(const Transaction& transaction) const
	{
		return std::all_of(transaction.Entities.begin(), transaction.Entities.end(),
				   [](const EntityChange& change)
				   {
					   return change.Before == change.After && change.BeforeIndex == change.AfterIndex;
				   }) &&
			std::all_of(transaction.Assets.begin(), transaction.Assets.end(),
				[](const AssetChange& change)
				{
					return change.Before == change.After;
				}) &&
			(!transaction.Info || transaction.Info->first == transaction.Info->second);
	}

	void EditSession::Commit()
	{
		if (depth == 0)
		{
			throw std::logic_error("EditSession::Commit without Begin.");
		}

		if (--depth > 0)
		{
			return;
		}

		Transaction done = std::move(open);
		open = {};

		if (IsNothing(done))
		{
			return;
		}

		revision = NextRevision();

		if (savedPosition != Never && savedPosition > position)
		{
			savedPosition = Never; // The saved state was among what is now dropped.
		}

		history.resize(position);
		Transaction* last = history.empty() ? nullptr : &history.back();

		// The saved state must stay reachable: a step after it does not melt into it.
		if (last && !sealed && !done.MergeKey.empty() && last->MergeKey == done.MergeKey && savedPosition != position)
		{
			std::unordered_map<std::uint64_t, std::size_t> latest;

			for (std::size_t i = 0; i < last->Entities.size(); ++i)
			{
				latest[last->Entities[i].Id] = i;
			}

			for (EntityChange& change : done.Entities)
			{
				// Only a plain change of what the last change of that entity left behind can
				// melt into it; everything else is added behind.
				const auto found = latest.find(change.Id);
				EntityChange* same = found == latest.end() ? nullptr : &last->Entities[found->second];

				if (same && same->After && change.Before && change.After && change.BeforeIndex == change.AfterIndex &&
					same->AfterIndex == change.BeforeIndex)
				{
					same->After = change.After;
				}
				else
				{
					latest[change.Id] = last->Entities.size();
					last->Entities.push_back(change);
				}
			}

			for (AssetChange& change : done.Assets)
			{
				const auto same = std::find_if(last->Assets.begin(), last->Assets.end(),
					[&](const AssetChange& old)
					{
						return old.Path == change.Path;
					});

				if (same != last->Assets.end())
				{
					same->After = change.After;
				}
				else
				{
					last->Assets.push_back(change);
				}
			}

			if (done.Info)
			{
				last->Info = last->Info ? std::pair{ last->Info->first, done.Info->second } : *done.Info;
			}
		}
		else
		{
			history.push_back(done);

			if (history.size() > MaxHistory)
			{
				history.erase(history.begin());
				savedPosition = savedPosition == Never || savedPosition == 0 ? Never : savedPosition - 1;
			}

			position = history.size();
		}

		sealed = false;
		Notify(done);
	}

	void EditSession::Cancel()
	{
		if (depth == 0)
		{
			return;
		}

		depth = 0;
		const Transaction undone = std::move(open);
		open = {};
		Apply(undone, false);
	}

	void EditSession::Abandon(std::string_view mergeKey)
	{
		if (depth == 0 && position > 0 && position == history.size() && !mergeKey.empty() && history.back().MergeKey == mergeKey)
		{
			Undo();
			history.pop_back();
			sealed = true;
		}
	}

	void EditSession::Put(EntityRecord record, std::size_t index)
	{
		if (depth == 0)
		{
			throw std::logic_error("EditSession: changes need a transaction.");
		}

		EntityChange change;
		change.Id = record.Id;

		if (EntityRecord* existing = document.Find(record.Id))
		{
			change.Before = *existing;
			change.BeforeIndex = change.AfterIndex = document.IndexOf(record.Id);
			*existing = record;
		}
		else
		{
			change.AfterIndex = std::min(index, document.GetCount());
			document.Insert(record, change.AfterIndex);
		}

		change.After = std::move(record);
		open.Entities.push_back(std::move(change));
	}

	void EditSession::Move(std::uint64_t id, std::size_t index)
	{
		if (depth == 0 || id == 0 || !document.Find(id))
		{
			return;
		}

		EntityChange change;
		change.Id = id;
		change.BeforeIndex = document.IndexOf(id);
		change.Before = document.Remove(id);
		change.After = change.Before;
		change.AfterIndex = std::min(index, document.GetCount());
		document.Insert(*change.After, change.AfterIndex);
		open.Entities.push_back(std::move(change));
	}

	void EditSession::Remove(std::uint64_t id)
	{
		if (depth == 0 || id == 0 || !document.Find(id))
		{
			return;
		}

		EntityChange change;
		change.Id = id;
		change.BeforeIndex = document.IndexOf(id);
		change.Before = document.Remove(id);
		open.Entities.push_back(std::move(change));
	}

	void EditSession::SetInfo(SceneInfo info)
	{
		if (depth == 0)
		{
			throw std::logic_error("EditSession: changes need a transaction.");
		}

		const SceneInfo before{ document.Name, document.CellSize };
		document.Name = info.Name;
		document.CellSize = info.CellSize;
		open.Info = std::pair{ open.Info ? open.Info->first : before, std::move(info) };
	}

	void EditSession::PutAsset(const std::string& path, const ValueObject& current, ValueObject fields)
	{
		if (depth == 0)
		{
			throw std::logic_error("EditSession: changes need a transaction.");
		}

		const auto found = assets.find(path);
		AssetChange change{ path, found == assets.end() ? current : found->second, fields };
		assets.insert_or_assign(path, std::move(fields));
		open.Assets.push_back(std::move(change));
	}

	const ValueObject* EditSession::FindAsset(std::string_view path) const
	{
		const auto found = assets.find(path);
		return found == assets.end() ? nullptr : &found->second;
	}

	void EditSession::Apply(const EntityChange& change, bool forward)
	{
		const auto& target = forward ? change.After : change.Before;
		const std::size_t index = forward ? change.AfterIndex : change.BeforeIndex;

		if (change.Id == 0)
		{
			document.Settings = *target;
			return;
		}

		if (target && document.Find(change.Id) && document.IndexOf(change.Id) == index)
		{
			*document.Find(change.Id) = *target;
			return;
		}

		document.Remove(change.Id);

		if (target)
		{
			document.Insert(*target, index);
		}
	}

	void EditSession::Apply(const Transaction& transaction, bool forward)
	{
		if (forward)
		{
			for (const EntityChange& change : transaction.Entities)
			{
				Apply(change, true);
			}
		}
		else
		{
			for (auto change = transaction.Entities.rbegin(); change != transaction.Entities.rend(); ++change)
			{
				Apply(*change, false);
			}
		}

		const auto applyAsset = [&](const AssetChange& change)
		{
			assets.insert_or_assign(change.Path, forward ? change.After : change.Before);
		};

		if (forward)
		{
			std::for_each(transaction.Assets.begin(), transaction.Assets.end(), applyAsset);
		}
		else
		{
			std::for_each(transaction.Assets.rbegin(), transaction.Assets.rend(), applyAsset);
		}

		if (transaction.Info)
		{
			const SceneInfo& info = forward ? transaction.Info->second : transaction.Info->first;
			document.Name = info.Name;
			document.CellSize = info.CellSize;
		}

		revision = NextRevision();
	}

	void EditSession::Notify(const Transaction& transaction)
	{
		if (!listener)
		{
			return;
		}

		ChangeSet changes;
		std::unordered_set<std::uint64_t> seen;

		for (const EntityChange& change : transaction.Entities)
		{
			if (seen.insert(change.Id).second)
			{
				changes.Entities.push_back(change.Id);
			}
		}

		for (const AssetChange& change : transaction.Assets)
		{
			if (std::find(changes.Assets.begin(), changes.Assets.end(), change.Path) == changes.Assets.end())
			{
				changes.Assets.push_back(change.Path);
			}
		}

		changes.Info = transaction.Info.has_value();
		listener(changes);
	}

	const Transaction* EditSession::Undo()
	{
		if (!CanUndo())
		{
			return nullptr;
		}

		const Transaction& transaction = history[--position];
		Apply(transaction, false);
		sealed = true;
		Notify(transaction);
		return &transaction;
	}

	const Transaction* EditSession::Redo()
	{
		if (!CanRedo())
		{
			return nullptr;
		}

		const Transaction& transaction = history[position++];
		Apply(transaction, true);
		sealed = true;
		Notify(transaction);
		return &transaction;
	}

	void EditSession::GoTo(std::size_t target)
	{
		target = std::min(target, history.size());

		while (position > target && Undo())
		{
		}

		while (position < target && Redo())
		{
		}
	}

	void EditSession::MarkSaved()
	{
		savedPosition = position;
		sealed = true;
	}

	void EditSession::Migrate(const std::function<bool(Engine::ComponentRecord&)>& upgrade)
	{
		bool changed = false;
		const auto migrate = [&](Engine::EntityRecord& record)
		{
			for (Engine::ComponentRecord& component : record.Components)
			{
				changed |= upgrade(component);
			}
		};
		migrate(document.Settings);
		std::vector<std::uint64_t> ids;

		for (const Engine::EntityRecord& record : document.GetEntities())
		{
			ids.push_back(record.Id);
		}

		for (const std::uint64_t id : ids)
		{
			migrate(*document.Find(id));
		}

		for (Transaction& transaction : history)
		{
			for (EntityChange& change : transaction.Entities)
			{
				for (auto* record : { &change.Before, &change.After })
				{
					if (*record)
					{
						migrate(**record);
					}
				}
			}
		}

		if (changed)
		{
			revision = NextRevision();

			if (listener)
			{
				listener({ .Everything = true });
			}
		}
	}

	void EditSession::MoveAssets(const std::function<void(ValueObject&)>& rewrite, const std::function<std::string(const std::string&)>& newPath)
	{
		const auto record = [&](EntityRecord& target)
		{
			for (Engine::ComponentRecord& component : target.Components)
			{
				rewrite(component.Fields);
			}
		};
		record(document.Settings);

		for (const EntityRecord& entity : document.GetEntities())
		{
			record(*document.Find(entity.Id));
		}

		std::map<std::string, ValueObject, std::less<>> moved;

		for (auto& [path, fields] : assets)
		{
			rewrite(fields);
			moved.emplace(newPath(path), std::move(fields));
		}

		assets = std::move(moved);

		for (Transaction& transaction : history)
		{
			for (EntityChange& change : transaction.Entities)
			{
				for (auto* side : { &change.Before, &change.After })
				{
					if (*side)
					{
						record(**side);
					}
				}
			}

			for (AssetChange& change : transaction.Assets)
			{
				change.Path = newPath(change.Path);
				rewrite(change.Before);
				rewrite(change.After);
			}
		}

		revision = NextRevision();

		if (listener)
		{
			listener({ .Everything = true });
		}
	}

} // namespace SwimEditor
