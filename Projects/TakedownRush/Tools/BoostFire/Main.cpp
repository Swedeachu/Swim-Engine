#include "Tools/BoostFire/BoostFire.h"

#include <cstdio>
#include <exception>

// Bakes the pictures of the boost meter: TakedownRushBoostFire [folder]
int main(int argc, char** argv)
{
	try
	{
		Racing::BakeBoostFire(argc > 1 ? argv[1] : SWIM_PROJECT_FOLDER "/Tools/BoostFire/Baked");
		return 0;
	}
	catch (const std::exception& error)
	{
		std::fprintf(stderr, "%s\n", error.what());
		return 1;
	}
}
