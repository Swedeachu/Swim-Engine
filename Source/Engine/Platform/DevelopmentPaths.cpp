#include "Engine/Platform/DevelopmentPaths.h"

namespace Swim::Platform
{

	std::string_view GetDevelopmentAssetRoot()
	{
#ifdef SWIM_DEVELOPMENT_ASSET_ROOT
		return SWIM_DEVELOPMENT_ASSET_ROOT;
#else
		return {};
#endif
	}

} // namespace Swim::Platform
