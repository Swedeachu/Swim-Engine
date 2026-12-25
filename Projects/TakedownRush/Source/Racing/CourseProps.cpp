#include "Racing/CourseProps.h"

#include "Racing/CourseFile.h"
#include "Racing/CourseScene.h"
#include "Racing/PreparedTrack.h"
#include "Racing/RaceCommands.h"
#include "Racing/RaceFiles.h"
#include "Racing/TrackScenery.h"

#include "Engine/Components/Light.h"
#include "Engine/Components/SceneShapes.h"
#include "Engine/Systems/Physics/RigidBody.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"

#include <algorithm>
#include <iostream>
#include <limits>
#include <unordered_map>
#include <utility>

namespace TakedownRush
{

	namespace
	{

		constexpr std::size_t PartSize = 120; // About two milliseconds' worth.

		const Engine::TypeRegistry& Types()
		{
			struct Known : Engine::TypeRegistry
			{
				Known()
				{
					Engine::RegisterEngineTypes(*this);
					RegisterCourseTypes(*this);
				}
			};

			static const Known types;
			return types;
		}

		// What it hangs on that is more than a folder: that and all under it come at once.
		std::uint64_t TopOf(const Engine::SceneDocument& document, const Engine::EntityRecord& record)
		{
			std::uint64_t top = record.Id;

			for (const Engine::EntityRecord* at = &record; at; at = at->Parent != 0 ? document.Find(at->Parent) : nullptr)
			{
				const bool folder = std::all_of(at->Components.begin(), at->Components.end(), [](const Engine::ComponentRecord& component) { return component.Type == "Transform"; });
				top = folder ? top : at->Id;
			}

			return top;
		}

	} // namespace

	void CourseProps::Start(Engine::Scene& target, const Course& course)
	{
		auto from = GetCourseScene(course.Index % TrackCount);
		const auto most = static_cast<std::size_t>(MostLamps(course.Road->GetTheme().Night));
		const std::size_t own = course.Scenery.Data().Lamps.size();
		dark = from ? GetDarkLamps(*from, *course.Road, most - std::min(most, own)) : std::unordered_set<std::uint64_t>();
		Start(target, std::move(from));
	}

	void CourseProps::Start(Engine::Scene& target, std::shared_ptr<const Engine::SceneDocument> from)
	{
		Stop();
		scene = &target;
		document = std::move(from);

		if (!document)
		{
			return;
		}

		std::unordered_map<std::uint64_t, std::size_t> places; // Of a top, in `parts`.

		for (const Engine::EntityRecord& record : document->GetEntities())
		{
			if (!Engine::IsSceneryRecord(record) || dark.contains(record.Id))
			{
				continue;
			}

			const auto [place, added] = places.try_emplace(TopOf(*document, record), parts.size() - 1);

			if (added && (parts.empty() || parts.back().size() >= PartSize))
			{
				parts.emplace_back();
				place->second = parts.size() - 1;
			}

			parts[place->second].insert(record.Id);
		}

		Update();
	}

	void CourseProps::StartAll(Engine::Scene& target, const Course& course)
	{
		Start(target, course);

		while (inserts.size() < parts.size())
		{
			Update();
		}
	}

	void CourseProps::Update()
	{
		for (const auto& insert : inserts)
		{
			insert->Update();
		}

		if (inserts.size() == parts.size())
		{
			if (scene && !counted && RaceLogLevel() >= 1 && IsReady())
			{
				counted = true;
				LogModels();
			}

			return;
		}

		const std::unordered_set<std::uint64_t>& part = parts[inserts.size()];
		inserts.push_back(std::make_unique<Engine::SceneInsert>());
		inserts.back()->Start(*scene, Types(), GetRaceFiles(), *document, [&part](const Engine::EntityRecord& record) { return part.contains(record.Id); });

		for (auto [entity, body] : scene->GetRegistry().view<Engine::Rigidbody>().each())
		{
			if (body.type == Engine::RigidbodyType::Static && body.collision.Layer != RaceLayers::Wall)
			{
				body.collision.Layer = RaceLayers::Wall;
				body.dirty = true;
			}
		}
	}

	bool CourseProps::IsReady() const
	{
		return inserts.size() == parts.size() && std::all_of(inserts.begin(), inserts.end(), [](const auto& insert) { return insert->IsReady(); });
	}

	void CourseProps::Stop()
	{
		inserts.clear();
		parts.clear();
		counted = false;
		document.reset();
		scene = nullptr;
	}

	void CourseProps::LogModels() const
	{
		int shown = 0;
		int missing = 0;

		for (const auto [entity, model] : scene->GetRegistry().view<Engine::ModelShape>().each())
		{
			++(scene->GetRegistry().all_of<Engine::ModelShapeParts>(entity) ? shown : missing);
		}

		std::cout << "[Racing] models: " << shown << " shown, " << missing << " missing" << std::endl;
	}

	std::vector<std::string> CourseProps::GetModels(const Engine::SceneDocument& document)
	{
		std::vector<std::string> out;

		for (const Engine::EntityRecord& record : document.GetEntities())
		{
			const Engine::ComponentRecord* model = record.Find("Model");
			const Engine::Value* file = model ? Engine::FindField(model->Fields, "File") : nullptr;

			if (file && !file->AsString().empty())
			{
				out.push_back(file->AsString());
			}
		}

		std::sort(out.begin(), out.end());
		out.erase(std::unique(out.begin(), out.end()), out.end());
		return out;
	}

	std::unordered_set<std::uint64_t> CourseProps::GetDarkLamps(const Engine::SceneDocument& document, const Track& track, std::size_t most)
	{
		struct Lamp
		{
			std::uint64_t Id = 0;
			float Off = 0.0f; // How far short of the road its light falls.
		};
		constexpr std::size_t Step = 4; // Samples.
		std::vector<Lamp> lamps;

		for (const Engine::EntityRecord& record : document.GetEntities())
		{
			Engine::Light light;

			if (!Engine::ReadComponent(Types(), record, "Light", &light) || light.Kind == Engine::LightKind::Directional)
			{
				continue;
			}

			const glm::vec3 at(Engine::GetWorldMatrix(document, record)[3]);
			float nearest = std::numeric_limits<float>::max();

			for (int p = 0; p < track.GetPathCount(); ++p)
			{
				const std::vector<TrackSample>& samples = track.GetPath(p).Samples;

				for (std::size_t i = 0; i < samples.size(); i += Step)
				{
					nearest = std::min(nearest, glm::distance(at, samples[i].Position));
				}
			}

			lamps.push_back({ record.Id, nearest - light.Range });
		}

		std::stable_sort(lamps.begin(), lamps.end(), [](const Lamp& a, const Lamp& b) { return a.Off < b.Off; });
		std::unordered_set<std::uint64_t> out;

		for (std::size_t i = most; i < lamps.size(); ++i)
		{
			out.insert(lamps[i].Id);
		}

		return out;
	}

} // namespace TakedownRush
