#include "Dress.h"

#include "Engine/Components/Light.h"
#include "Engine/Components/SceneShapes.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"
#include "Engine/Systems/SceneFile/SceneFile.h"
#include "Racing/CourseFile.h"
#include "Tools/Bake/Generators/CourseMaker.h"

#include <array>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace TakedownRush
{

	namespace
	{

		using Engine::EntityRecord;
		using Engine::SceneDocument;
		using Engine::Value;

		constexpr const char* RootName = "Scenery";
		constexpr const char* ModelName = "Model";

		const Engine::TypeRegistry& Types()
		{
			static const auto types = []
			{
				auto made = std::make_unique<Engine::TypeRegistry>();
				Engine::RegisterEngineTypes(*made);
				return made;
			}();
			return *types;
		}

		template <typename T> Engine::ValueObject& Put(EntityRecord& entity, const char* name, const T& value)
		{
			const Engine::TypeDesc* type = Types().Find(name);
			entity.Components.push_back({ name, type->Options.Version, type->Read(&value) });
			return entity.Components.back().Fields;
		}

		EntityRecord MakeEntity(SceneDocument& document, std::string name, std::uint64_t parent, const glm::vec3& at = glm::vec3(0.0f), float yaw = 0.0f)
		{
			EntityRecord record;
			record.Id = document.NewId();
			record.Parent = parent;
			record.Name = std::move(name);
			Engine::ValueObject& fields = Put(record, "Transform", Engine::Transform(at, glm::vec3(1.0f)));
			Engine::SetField(fields, "Rotation", Value::MakeVec3(0.0f, glm::degrees(yaw), 0.0f)); // As a person would write it, not through a quaternion.
			return record;
		}

		void PutModel(EntityRecord& entity, const std::string& file, float scale)
		{
			Engine::ModelShape model;
			model.File.Path = file;
			model.Scale = scale;
			model.Fixed = true;
			Put(entity, "Model", model);
		}

		// The middle of a model's underside, from its own origin: that is what the engine stands where
		// the entity is.
		glm::vec3 GetFoot(const std::vector<CourseMaker::Shape>& shapes, const std::string& model)
		{
			glm::vec3 low(1e9f);
			glm::vec3 high(-1e9f);
			const auto add = [&](const auto& mesh)
			{
				for (const auto& vertex : mesh.Vertices())
				{
					low = glm::min(low, glm::vec3(vertex.Position));
					high = glm::max(high, glm::vec3(vertex.Position));
				}
			};

			for (const CourseMaker::Shape& shape : shapes)
			{
				if (shape.Model == model)
				{
					add(shape.Uv);
					add(shape.Flat);
				}
			}

			return low.x > high.x ? glm::vec3(0.0f) : glm::vec3((low.x + high.x) * 0.5f, low.y, (low.z + high.z) * 0.5f);
		}

		glm::vec3 Turned(const glm::vec3& p, float yaw) { return glm::angleAxis(yaw, glm::vec3(0, 1, 0)) * p; }

		// `foot`: of the model they belong to, times its scale.
		void AddLamps(SceneDocument& document, std::uint64_t parent, const std::vector<CourseData::Lamp>& lamps, const glm::vec3& foot)
		{
			for (const CourseData::Lamp& lamp : lamps)
			{
				EntityRecord record = MakeEntity(document, "Light", parent, lamp.Position - foot);
				Engine::Light light;
				light.Kind = Engine::LightKind::Point;
				light.Color = lamp.Color;
				light.Intensity = lamp.Intensity;
				light.Range = lamp.Range;
				Put(record, "Light", light);
				document.Insert(std::move(record));
			}
		}

		void Remove(SceneDocument& document, std::uint64_t id)
		{
			const std::vector<std::uint64_t> all = document.GetSubtree(id);

			for (auto each = all.rbegin(); each != all.rend(); ++each)
			{
				document.Remove(*each);
			}
		}

		// "Tall Pine" of "Props/Tall Pine 3", and one folder for all the houses.
		std::string FolderOf(const std::string& name)
		{
			if (name.find(" Shops ") != std::string::npos || name.find(" Block ") != std::string::npos)
			{
				return "Buildings";
			}

			const std::size_t space = name.find_last_of(' ');
			return space != std::string::npos && name.find_first_not_of("0123456789", space + 1) == std::string::npos ? name.substr(0, space) : name;
		}

	} // namespace

	std::string DressScene(const std::filesystem::path& path, int course, std::string& done)
	{
		std::string error;
		auto document = Engine::LoadSceneFile(path, &error);

		if (!document)
		{
			return error;
		}

		const CoursePlace place(course);
		const CourseMaker& maker = place.Shared;
		const std::string folder = "Models/" + GetPlaceName(GetCourse(course)) + "/";

		// What was placed before.
		std::vector<std::uint64_t> old;
		std::vector<std::uint64_t> marks;

		for (const EntityRecord& record : document->GetEntities())
		{
			if (record.Parent == 0 && record.Name == RootName)
			{
				old.push_back(record.Id);
			}
			else if (record.Find("Landmark") && document->IsEnabled(record.Id))
			{
				marks.push_back(record.Id); // In the order of the course's landmarks.
			}
		}

		for (const std::uint64_t id : old)
		{
			Remove(*document, id);
		}

		// A landmark's model hangs on it, and goes along when it is moved.
		for (const std::uint64_t id : marks)
		{
			for (const std::uint64_t child : document->GetChildren(id))
			{
				if (document->Find(child)->Name == ModelName)
				{
					Remove(*document, child);
				}
			}
		}

		EntityRecord root = MakeEntity(*document, RootName, 0);
		const std::uint64_t rootId = root.Id;
		document->Insert(std::move(root));
		std::map<std::string, std::uint64_t> folders;
		std::map<std::string, glm::vec3> feet;

		for (const PropModel& prop : GetPropModels(place.Tracks.front()->GetTheme()))
		{
			feet[prop.Name] = GetFoot(MakeProp(prop), prop.Name);
		}

		int placed = 0;

		for (const CourseMaker::Stood& stood : maker.GetStood())
		{
			if (stood.Landmark >= 0)
			{
				if (static_cast<std::size_t>(stood.Landmark) >= marks.size())
				{
					return "the landmarks of the scene are not those of the course";
				}

				const std::uint64_t mark = marks[static_cast<std::size_t>(stood.Landmark)];
				const Engine::ValueObject& fields = document->Find(mark)->Find("Transform")->Fields;
				const auto get = [&fields](const char* name)
				{
					const Value* value = Engine::FindField(fields, name);
					const std::array<float, 4> read = value ? value->AsVector() : std::array<float, 4>{};
					return glm::vec3(read[0], read[1], read[2]);
				};
				const glm::vec3 foot = GetFoot(maker.GetShapes(), stood.Model);
				const float yaw = glm::radians(get("Rotation").y);
				EntityRecord record = MakeEntity(*document, ModelName, mark, Turned(stood.At + Turned(foot, stood.Yaw) - get("Position"), -yaw), stood.Yaw - yaw);
				const std::uint64_t id = record.Id;
				PutModel(record, folder + stood.Model + ".glb", 1.0f);
				document->Insert(std::move(record));
				AddLamps(*document, id, stood.Lamps, foot);
				continue;
			}

			const std::string name = stood.Model.substr(stood.Model.find('/') + 1);
			const auto [group, added] = folders.try_emplace(FolderOf(name));

			if (added)
			{
				EntityRecord made = MakeEntity(*document, group->first, rootId);
				group->second = made.Id;
				document->Insert(std::move(made));
			}

			const glm::vec3 foot = feet.at(name) * stood.Scale;
			EntityRecord record = MakeEntity(*document, name, group->second, stood.At + Turned(foot, stood.Yaw), stood.Yaw);
			const std::uint64_t id = record.Id;
			PutModel(record, folder + stood.Model + ".glb", stood.Scale);
			document->Insert(std::move(record));
			AddLamps(*document, id, stood.Lamps, foot);
			++placed;
		}

		if (const std::vector<CourseData::Lamp>& lamps = maker.GetData().Lamps; !lamps.empty())
		{
			EntityRecord lights = MakeEntity(*document, "Lights", rootId); // Of what is in Dressing.glb.
			const std::uint64_t id = lights.Id;
			document->Insert(std::move(lights));
			AddLamps(*document, id, lamps, glm::vec3(0.0f));
		}

		done = std::to_string(placed) + " things in " + std::to_string(folders.size()) + " folders and " + std::to_string(marks.size()) + " landmarks";
		return Engine::SaveSceneFile(path, *document, &error) ? "" : error;
	}

} // namespace TakedownRush
