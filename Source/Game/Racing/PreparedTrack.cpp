#include "Game/Racing/PreparedTrack.h"

#include <utility>

namespace Game::Racing
{

	namespace
	{

		struct Prepared
		{
			int Index = -1;
			std::unique_ptr<Track> Value;
		};

		Prepared& Slot()
		{
			static Prepared slot;
			return slot;
		}

	} // namespace

	void StorePreparedTrack(int index, std::unique_ptr<Track> track)
	{
		Slot().Index = index;
		Slot().Value = std::move(track);
	}

	std::unique_ptr<Track> TakePreparedTrack(int index)
	{
		Prepared& slot = Slot();

		if (slot.Index != index || !slot.Value)
		{
			slot.Value.reset();
			slot.Index = -1;
			return nullptr;
		}

		slot.Index = -1;
		return std::move(slot.Value);
	}

} // namespace Game::Racing
