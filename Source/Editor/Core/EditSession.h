#pragma once

#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace SwimEditor
{

	// The scene's own fields that are not in any record.
	struct SceneInfo
	{
		std::string Name;
		float CellSize = 0.0f;

		bool operator==(const SceneInfo&) const = default;
	};

	// One step of a transaction: what a thing was, and what it became. Applying Before in
	// reverse order gives exactly the document there was.
	struct EntityChange
	{
		std::uint64_t Id = 0; // 0: the scene settings.
		std::optional<Engine::EntityRecord> Before; // None: it was not there.
		std::optional<Engine::EntityRecord> After;
		std::size_t BeforeIndex = 0;
		std::size_t AfterIndex = 0;
	};

	struct AssetChange
	{
		std::string Path;
		Engine::ValueObject Before;
		Engine::ValueObject After;
	};

	struct Transaction
	{
		std::string Label;	  // "Move Player": what the Edit menu and the history show.
		std::string MergeKey; // Steps with one key, one after another, are one (a drag).
		std::vector<EntityChange> Entities;
		std::vector<AssetChange> Assets;
		std::optional<std::pair<SceneInfo, SceneInfo>> Info;
	};

	// What changed, for whatever shows it (the live scene, the panels).
	struct ChangeSet
	{
		std::vector<std::uint64_t> Entities; // In order of change, each once; 0: the settings.
		std::vector<std::string> Assets;
		bool Info = false;
		bool Everything = false; // Another scene was opened.
	};

	// The open scene and the only way to change it. Every change (a gizmo, the inspector, a
	// menu, later a tool call) goes through a transaction, so all of them can be undone, all of
	// them mark the scene unsaved and the live scene follows all of them alike.
	class EditSession
	{

	  public:

		using Listener = std::function<void(const ChangeSet&)>;

		// Drops the history. Asset edits that are not saved are dropped as well.
		void Open(Engine::SceneDocument document);

		const Engine::SceneDocument& GetDocument() const { return document; }

		void SetListener(Listener value) { listener = std::move(value); }

		// --- Changing. Between Begin and Commit; the calls may be nested, the outermost pair
		// makes the transaction. Nothing is recorded when nothing changed in the end.

		void Begin(std::string label, std::string mergeKey = {});

		void Commit();

		// Undoes what was done since Begin.
		void Cancel();

		bool IsEditing() const { return depth > 0; }

		// Ends a run of merged steps: the next one stands by itself (the mouse was let go).
		void Seal() { sealed = true; }

		// Undoes the step a drag has made so far and leaves no redo (Escape while dragging).
		void Abandon(std::string_view mergeKey);

		// Adds or replaces a record. An index only counts for new ones.
		void Put(Engine::EntityRecord record, std::size_t index = static_cast<std::size_t>(-1));

		// Moves a record to another place in the order.
		void Move(std::uint64_t id, std::size_t index);

		void Remove(std::uint64_t id); // The record alone.

		std::uint64_t NewId() { return document.NewId(); }

		void SetInfo(SceneInfo info);

		// Fields of a small asset file. `current` is what the file holds, for the first edit.
		void PutAsset(const std::string& path, const Engine::ValueObject& current, Engine::ValueObject fields);

		// Edited and not saved yet, or null.
		const Engine::ValueObject* FindAsset(std::string_view path) const;

		// --- History

		bool CanUndo() const { return position > 0 && depth == 0; }

		bool CanRedo() const { return position < history.size() && depth == 0; }

		// What was undone or redone, or null.
		const Transaction* Undo();

		const Transaction* Redo();

		const std::vector<Transaction>& GetHistory() const { return history; }

		// How many transactions are in effect.
		std::size_t GetPosition() const { return position; }

		void GoTo(std::size_t target); // Undoes or redoes up to there.

		bool IsDirty() const { return savedPosition != position; }

		// The scene file and the assets were written.
		void MarkSaved();

		// Not equal to any state on disk (recovered after a crash).
		void MarkUnsaved() { savedPosition = Never; }

		const std::map<std::string, Engine::ValueObject, std::less<>>& GetAssets() const { return assets; }

		void ReplaceAssets(std::map<std::string, Engine::ValueObject, std::less<>> value) { assets = std::move(value); }

		// Brings every record up to newer types, those in the history too, without a step of its
		// own: the user changed nothing. `upgrade` says whether it changed a component.
		void Migrate(const std::function<bool(Engine::ComponentRecord&)>& upgrade);

		// A file was renamed on disk: the same everywhere here, in the history as well, without a
		// step of its own.
		void MoveAssets(const std::function<void(Engine::ValueObject&)>& rewrite, const std::function<std::string(const std::string&)>& newPath);

		// Changes with every change of the document.
		std::uint64_t GetRevision() const { return revision; }

	  private:

		static constexpr std::size_t Never = static_cast<std::size_t>(-1);
		static constexpr std::size_t MaxHistory = 1000;

		void Apply(const EntityChange& change, bool forward);

		void Apply(const Transaction& transaction, bool forward);

		void Notify(const Transaction& transaction);

		bool IsNothing(const Transaction& transaction) const;

		Engine::SceneDocument document;
		std::map<std::string, Engine::ValueObject, std::less<>> assets;
		std::vector<Transaction> history;
		std::size_t position = 0;
		std::size_t savedPosition = 0;
		Transaction open;
		int depth = 0;
		bool sealed = false;
		std::uint64_t revision = 0;
		Listener listener;

	};

	// Begin at the top of a scope, Commit at its end.
	class EditScope
	{

	  public:

		EditScope(EditSession& session, std::string label, std::string mergeKey = {}) : session(session)
		{
			session.Begin(std::move(label), std::move(mergeKey));
		}

		~EditScope() { session.Commit(); }

		EditScope(const EditScope&) = delete;

		EditScope& operator=(const EditScope&) = delete;

	  private:

		EditSession& session;

	};

} // namespace SwimEditor
