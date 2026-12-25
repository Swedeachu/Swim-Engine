#include "Tools/AssetBaker/AssetBaker.h"

#include <filesystem>

// The program of swim_add_game_baker: the project brings this function.
void Bake(Swim::AssetBaker::Baker& baker);

int main(int argc, char** argv)
{
	return Swim::AssetBaker::RunBaker(argc, argv, std::filesystem::path(SWIM_PROJECT_FOLDER), &Bake);
}
