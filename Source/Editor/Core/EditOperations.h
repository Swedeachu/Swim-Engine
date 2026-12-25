#pragma once

#include "Editor/Core/EditSession.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// The edits people and tools make, each one transaction. All of them work on the document
// alone, so they do the same in the editor, in a test and for a tool call.
namespace SwimEditor
{

	using EntityIds = std::vector<std::uint64_t>;

	// Position, rotation and scale of a record against its parent, and in the world.
	struct Placement
	{
		glm::vec3 Position{ 0.0f };
		glm::vec3 Euler{ 0.0f }; // Degrees, as stored.
		glm::vec3 Scale{ 1.0f };

		glm::mat4 ToMatrix() const;
	};

	Placement GetPlacement(const Engine::EntityRecord& record);

	void SetPlacement(Engine::EntityRecord& record, const Placement& placement);

	glm::mat4 GetWorldMatrix(const Engine::SceneDocument& document, std::uint64_t id);

	// Splits a matrix; shear is lost. The turn nearest to `near` is chosen, so that dragging a
	// ring does not make the shown degrees jump.
	Placement ToPlacement(const glm::mat4& matrix, const glm::vec3& near = glm::vec3(0.0f));

	// A record with a Transform, not yet in any document (Id 0).
	// The kinds of scene settings that do something in this scene (TypeOptions::OnlyWith, Replaces).
	std::vector<const Engine::TypeDesc*> GetUsefulSettings(const Engine::TypeRegistry& types, const Engine::SceneDocument& document);

	Engine::EntityRecord MakeEntity(std::string name, const Placement& placement = {});

	// Gives a component every field at its default, so that files say what they mean.
	Engine::ComponentRecord MakeComponent(const Engine::TypeDesc& type);

	std::uint64_t AddEntity(EditSession& session, Engine::EntityRecord record, std::uint64_t parent = 0);

	// With everything under them.
	void DeleteEntities(EditSession& session, std::span<const std::uint64_t> ids);

	// Copies with everything under them, next to the originals. Links between copied entities
	// lead to the copies. The new top entities.
	EntityIds DuplicateEntities(EditSession& session, std::span<const std::uint64_t> ids);

	// Entities as text for the clipboard, and back.
	std::string CopyEntities(const Engine::SceneDocument& document, std::span<const std::uint64_t> ids);

	EntityIds PasteEntities(EditSession& session, std::string_view text, std::uint64_t parent);

	// Keeps where they are in the world. Before `before` (0: behind the last child). False
	// when an entity would end up under itself.
	bool ReparentEntities(EditSession& session, std::span<const std::uint64_t> ids, std::uint64_t parent, std::uint64_t before = 0);

	void RenameEntity(EditSession& session, std::uint64_t id, std::string name);

	void SetEntityEnabled(EditSession& session, std::span<const std::uint64_t> ids, bool enabled);

	void SetEntityTags(EditSession& session, std::uint64_t id, std::vector<std::string> tags);

	// Of every entity that has the component.
	void SetComponentField(EditSession& session, const Engine::TypeRegistry& types, std::span<const std::uint64_t> ids, std::string_view type,
		std::string_view field, const Engine::Value& value, bool merge);

	bool AddComponent(EditSession& session, const Engine::TypeRegistry& types, std::span<const std::uint64_t> ids, std::string_view type);

	void RemoveComponent(EditSession& session, std::span<const std::uint64_t> ids, std::string_view type);

	// Back to the defaults.
	void ResetComponent(EditSession& session, const Engine::TypeRegistry& types, std::span<const std::uint64_t> ids, std::string_view type);

	// Without those that lie under another one of them.
	EntityIds TopmostOf(const Engine::SceneDocument& document, std::span<const std::uint64_t> ids);

	// Names for several new entities, each used once.
	class UniqueNames
	{

	  public:

		explicit UniqueNames(const Engine::SceneDocument& document);

		std::string Take(std::string_view name);

	  private:

		std::unordered_set<std::string> taken;
		std::unordered_map<std::string, int> next;

	};

	// "Cube", "Cube 2", "Cube 3": the first that no entity has.
	std::string UniqueName(const Engine::SceneDocument& document, std::string_view name);

	// Whether a text has the wanted one in it, large and small letters alike.
	bool Matches(std::string_view text, std::string_view wanted);

} // namespace SwimEditor
