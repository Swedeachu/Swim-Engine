#include "Racing/RaceFiles.h"

// The tests read the courses, cars and paints of the project they belong to.
namespace
{

	const bool given = []
	{
		TakedownRush::SetRaceFiles(Engine::ProjectFiles::FromFolder(SWIM_PROJECT_FOLDER));
		return true;
	}();

} // namespace
