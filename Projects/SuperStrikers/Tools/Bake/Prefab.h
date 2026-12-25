#pragma once

#include "GroundScene.h"

#include "Engine/Components/Transform.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneFile.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace SuperStrikers::Bake
{

	// The engine stands a model on the middle of its underside, wherever it was made: that is where
	// its entity has to go.
	struct Foot
	{
		glm::vec3 Low{ 1.0e9f };
		glm::vec3 High{ -1.0e9f };

		template <typename V> void Add(const V& vertices)
		{
			for (const auto& v : vertices)
			{
				const glm::vec3 p(v.Position[0], v.Position[1], v.Position[2]);
				Low = glm::min(Low, p);
				High = glm::max(High, p);
			}
		}

		glm::vec3 Get() const { return { (Low.x + High.x) * 0.5f, Low.y, (Low.z + High.z) * 0.5f }; }
	};

	// Entities as a scene file has them. An entity's number comes from its name, so that a scene's
	// copies find theirs again when it is baked anew.
	class PrefabWriter
	{

	  public:

		std::uint64_t Add(std::uint64_t parent, const std::string& name, const Engine::Transform& where = {})
		{
			Engine::EntityRecord record;
			const int number = ++names[name];
			record.Name = name;
			record.Id = 1u;

			for (const char c : name + "/" + std::to_string(number))
			{
				record.Id = (record.Id * 16777619u ^ static_cast<unsigned char>(c)) & 0x7fffffffu;
			}

			while (record.Id == 0 || document.Find(record.Id))
			{
				++record.Id;
			}

			record.Parent = parent;
			document.Insert(record);
			Put(record.Id, "Transform", where);
			return record.Id;
		}

		template <typename T> void Put(std::uint64_t id, const char* type, const T& value)
		{
			const Engine::TypeDesc* desc = Types().Find(type);
			document.Find(id)->Components.push_back({ type, desc->Options.Version, desc->Read(&value) });
		}

		std::vector<std::byte> Write(const std::string& name)
		{
			document.Name = name;
			return Engine::WriteSceneFile(document);
		}

	  private:

		static const Engine::TypeRegistry& Types()
		{
			static const auto types = []
			{
				auto made = std::make_unique<Engine::TypeRegistry>();
				Engine::RegisterEngineTypes(*made);
				RegisterGroundParts(*made);
				return made;
			}();
			return *types;
		}

		Engine::SceneDocument document;
		std::map<std::string, int> names;

	};

} // namespace SuperStrikers::Bake
