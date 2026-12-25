#pragma once

#include "Engine/Jobs/BackgroundTask.h"
#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/SceneFile/SceneBuilder.h"
#include "Engine/Runtime/GameGraphics.h"
#include "Racing/RaceCommands.h"
#include "Racing/CourseFile.h"
#include "Racing/PreparedTrack.h"
#include "Racing/RaceLook.h"

#include <chrono>
#include <memory>
#include <string>
#include <vector>

// What a course's scene stands for: in the editor the road, the land and all else that Build > Make
// Assets made of it, and over that, once the course is another than it was made of, the new road as a
// plain strip.
namespace TakedownRush
{

	class CoursePreview : public Engine::SceneBuilder
	{

	  public:

		explicit CoursePreview(const Engine::TypeContext& context);

		~CoursePreview() override;

		void Update(const Engine::SceneDocument& document, std::uint64_t revision, double dt) override;

		void Leave() override;

		std::string GetStatus() const override;

		std::vector<std::string> GetProblems() const override;

		std::optional<float> GetGround(float x, float z) const override;

		float GetSplineWidth(std::uint64_t entity) const override;

	  private:

		using Design = std::shared_ptr<TakedownRush::CourseDesign>;

		// The road alone, a moment after a point was moved.
		struct Road
		{
			Design From;
			TakedownRush::Track Track;
			Swim::Assets::MeshAsset Mesh;
			std::vector<std::string> Problems;
		};

		// What was made of it.
		struct Made
		{
			Design From;
			TakedownRush::Track Track;
			TakedownRush::TrackScenery Scenery;
			std::string Problem; // Why there is nothing.
		};

		void Read(const Engine::SceneDocument& document);

		void ShowRoad();

		void HideRoad();

		void UpdateMade(double dt);

		void Free(std::unique_ptr<Made>& course);

		void ApplyLook(const TakedownRush::CourseDesign& design);

		Engine::Scene& scene;
		std::string path; // Of the scene's file.
		Engine::GameGraphics::Look look{ TakedownRush::GraphicsSettings() };
		TakedownRush::RaceLook raceLook;
		std::uint64_t readRevision = ~0ull;
		std::string error;
		Design wanted; // As the document has it now.
		Swim::Jobs::BackgroundTask<std::unique_ptr<Road>> roadTask;
		Design roadMaking;
		std::unique_ptr<Road> road;
		entt::entity roadEntity = entt::null;
		std::string roadMesh;
		std::uint32_t roadMaterial = 0;
		int roads = 0;
		Swim::Jobs::BackgroundTask<std::unique_ptr<Made>> madeTask;
		Design madeMaking;
		std::unique_ptr<Made> next; // Its models are on their way.
		std::unique_ptr<Made> shown;
		Design looked; // Whose sky and light it is.
		bool relook = false;
		double quiet = 0.0;	   // Seconds since the last change,
		double sinceLook = 0.0; // and since the file was looked at.
		std::uint64_t courseEntity = 0;
		float courseWidth = 0.0f;

	};

	// When a course's scene is played: the game races on it as it is, saved or not.
	class CourseRace : public Engine::SceneBuilder
	{

	  public:

		explicit CourseRace(const Engine::TypeContext& context);

		void Update(const Engine::SceneDocument& document, std::uint64_t revision, double dt) override;

	  private:

		Engine::Scene& scene;
		Engine::SceneContent* content;
		int number = -1; // Of the course, from the file's name.
		bool started = false;

	};

} // namespace TakedownRush
