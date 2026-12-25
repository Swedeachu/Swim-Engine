#pragma once

#include "Engine/Systems/SceneFile/SceneDocument.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// The scene file (.swimscene): binary, in chunks, describing itself. The layout is written down
// in docs/Editor.md. Every number is little endian. Reading trusts nothing: sizes, counts and
// nesting are checked against the bytes that are there and every chunk has a checksum, so a cut
// off or damaged file is refused with a reason instead of loading in part.
namespace Engine
{

	// Raised only when older builds could not read the result at all. New chunks, field kinds
	// and component versions do not need it: older builds keep what they do not know.
	inline constexpr std::uint32_t SceneFileVersion = 1;

	std::vector<std::byte> WriteSceneFile(const SceneDocument& document);

	std::optional<SceneDocument> ReadSceneFile(std::span<const std::byte> bytes, std::string* error = nullptr);

	// Through a temporary file (WriteFileAtomic): the old file stays whole until the new one is.
	bool SaveSceneFile(const std::filesystem::path& path, const SceneDocument& document, std::string* error = nullptr);

	std::optional<SceneDocument> LoadSceneFile(const std::filesystem::path& path, std::string* error = nullptr);

	// The same content as text (JSON), for reading, comparing and merging, and back. Nothing is
	// lost either way.
	std::string DumpSceneText(const SceneDocument& document);

	std::optional<SceneDocument> ParseSceneText(std::string_view text, std::string* error = nullptr);

	// One value or a field object as text (clipboard, material files, tools).
	std::string DumpFields(const ValueObject& fields);

	std::optional<ValueObject> ParseFields(std::string_view text, std::string* error = nullptr);

	// The same as bytes, as scenes have them: what an exported game reads.
	std::vector<std::byte> WriteFields(const ValueObject& fields);

	// Either of the two forms.
	std::optional<ValueObject> ReadFields(std::span<const std::byte> bytes, std::string* error = nullptr);

	struct SceneCell
	{
		std::int32_t X = 0;
		std::int32_t Z = 0;
		bool Always = false; // Not bound to a place: loaded with the scene.
		std::uint32_t Entities = 0;
	};

	// Which cell a root entity at a position belongs to.
	SceneCell CellAt(float x, float z, float cellSize);

	// A scene file read cell by cell (level streaming): opening it reads the index and checks
	// the checksums; the entities stay packed until their cell is asked for. ReadCell only
	// reads this object, so helper threads may call it at the same time.
	class SceneFileCells
	{

	  public:

		static std::shared_ptr<const SceneFileCells> Open(std::vector<std::byte> bytes, std::string* error = nullptr);

		const std::string& GetName() const { return name; }

		float GetCellSize() const { return cellSize; }

		std::uint64_t GetNextId() const { return nextId; }

		const EntityRecord& GetSettings() const { return settings; }

		const std::vector<SceneCell>& GetCells() const { return cells; }

		// Parents come before their children.
		std::optional<std::vector<EntityRecord>> ReadCell(std::size_t cell, std::string* error = nullptr) const;

	  private:

		std::vector<std::byte> bytes;
		std::string name;
		float cellSize = 0.0f;
		std::uint64_t nextId = 1;
		EntityRecord settings;
		std::vector<SceneCell> cells;
		std::vector<std::span<const std::byte>> chunks; // Of each cell, into bytes.

	};

} // namespace Engine
