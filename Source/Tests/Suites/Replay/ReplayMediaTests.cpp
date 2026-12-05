#include "Engine/Systems/Replay/EditOps.h"
#include "Engine/Systems/Replay/EditPlayer.h"
#include "Engine/Systems/Tooling/Json.h"
#include "Tests/Framework/Test.h"

#include <filesystem>
#include <fstream>
#include <sstream>

using namespace Swim::Replay;

SWIM_TEST("Replay.Media", "ObjImportsAsGltfPicturesPlaceAndMissingMediaRelinks")
{
	namespace fs = std::filesystem;
	const auto dir = fs::temp_directory_path() / "replay-media-test";
	fs::remove_all(dir);
	fs::create_directories(dir / "source");
	std::ofstream(dir / "source" / "box.mtl") << "newmtl red\nKd 1 0 0\n";
	std::ofstream(dir / "source" / "box.obj") << "mtllib box.mtl\nv 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nusemtl red\nf 1 2 3 4\n";
	std::ofstream(dir / "source" / "logo.png") << "not really a png";

	EditProject project;
	project.SetFolder(dir / "edit");

	// OBJ: converted to glTF in a model folder of its own, with the original path and a hash.
	const auto model = ImportMedia(project, dir / "source" / "box.obj", BinKind::Model).Id;
	const BinItem* item = project.FindBin(model);
	SWIM_REQUIRE(item != nullptr);
	SWIM_CHECK(item->Path.ends_with(".gltf"));
	SWIM_CHECK(item->Hash.starts_with("fnv1a64:"));
	SWIM_CHECK(item->Original.ends_with("box.obj"));
	std::ifstream gltfFile(project.Resolve(item->Path));
	std::stringstream text;
	text << gltfFile.rdbuf();
	const auto gltf = Swim::Tooling::Json::Parse(text.str());
	SWIM_CHECK_EQUAL(gltf["accessors"].Size(), std::size_t(4));
	SWIM_CHECK_EQUAL(gltf["accessors"][std::size_t(3)]["count"].AsInt(), std::int64_t(6)); // A quad as two triangles.
	SWIM_CHECK_NEAR(gltf["materials"][std::size_t(0)]["pbrMetallicRoughness"]["baseColorFactor"][std::size_t(1)].AsNumber(), 0.0, 1e-9);

	// A picture clip shows over the frame (never as the picture itself) with its transform.
	const auto image = ImportMedia(project, dir / "source" / "logo.png", BinKind::Image).Id;
	EditSequence& main = project.GetMain();
	const std::string track = AddTrack(main, TrackKind::Video);
	const ClipId clip = AddPictureClip(project, main, track, image, 1.0, 2.0);
	SWIM_CHECK(ResolvePictures(project, main, 0.5).empty());
	const auto pictures = ResolvePictures(project, main, 2.0);
	SWIM_REQUIRE_EQUAL(pictures.size(), std::size_t(1));
	SWIM_CHECK_EQUAL(pictures[0].Clip, clip);
	SWIM_CHECK(ResolveVideo(project, main, 2.0).Clip == nullptr);

	// Missing media is reported, and relinking to the original brings it back.
	fs::remove(project.Resolve(project.FindBin(image)->Path));
	const auto missing = FindMissingMedia(project);
	SWIM_REQUIRE_EQUAL(missing.size(), std::size_t(1));
	SWIM_CHECK(missing[0].Id == image && missing[0].OriginalExists);
	const auto relinked = RelinkMedia(project, image, dir / "source" / "logo.png");
	SWIM_CHECK(relinked.HashMatches);
	SWIM_CHECK(FindMissingMedia(project).empty());
	SWIM_CHECK_EQUAL(project.Bin.size(), std::size_t(2));
}
