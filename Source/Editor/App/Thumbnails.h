#pragma once

#include "Editor/Core/AssetPreview.h"
#include "Editor/Ui/Gui.h"
#include "Engine/Assets/TextureAsset.h"
#include "Engine/Systems/Audio/AudioSystem.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Renderer/Runtime/SceneViewports.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Engine/Systems/Tooling/Json.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace SwimEditor
{

	class Editor;

	// Pictures of asset files (docs/Editor.md, "Thumbnails"): textures as they are, sounds as their
	// wave, materials, models and prefabs drawn by the engine's renderer in a studio of their own,
	// away from the open scene. Made in the background for what can be seen, kept in the project's
	// .swim/Thumbnails, and made again when a file, or one it uses, changes. Also what the inspector
	// shows of an asset: models and materials to turn, sounds to play.
	class Thumbnails
	{

	  public:

		explicit Thumbnails(Editor& owner);

		~Thumbnails();

		// Draws one into the rectangle. False: files of this kind have none, or it is not there yet;
		// the icon of the kind goes there.
		bool Tile(const Rect& area, const std::string& path);

		// What is in a folder, small: up to four of `paths`.
		bool FolderTile(const Rect& area, const std::vector<std::string>& paths);

		// The part of the inspector that shows the asset. `fields`: a material's, as edited. False:
		// there is nothing to show of this kind.
		bool Inspect(Rect& area, const std::string& path, const Engine::ValueObject* fields = nullptr);

		// A sound with its wave, as large as the area.
		void Sound(const Rect& area, const std::string& path);

		void Update(); // Once a frame, after everything was drawn.

		std::size_t GetWaitingCount() const; // Of what was seen last.

		void Clear(); // Another project, or none.

		// The picture of an asset for an agent. `reply` gets it as a PNG with some words about it.
		void Ask(const Swim::Tooling::Json& arguments, std::function<void(Swim::Tooling::Json)> reply, std::function<void(std::string)> fail);

		// Where the last view of a scene or prefab is kept.
		static std::filesystem::path GetViewFile(const std::filesystem::path& privateFolder, const std::string& path);

	  private:

		// One thing of a prefab.
		struct Part
		{
			std::string Model; // Else a shape.
			Engine::BuiltinMesh Shape = Engine::BuiltinMesh::Cube;
			std::string Material;
			float Repeat = 1.0f;
			glm::mat4 Place{ 1.0f };
		};

		// What a helper thread works out.
		struct Work
		{
			std::uint64_t Stamp = 0;
			bool Unchanged = false;
			bool NeedsRender = false;
			std::vector<Part> Parts;
			std::optional<Swim::Assets::TextureAsset> Asset;
			Swim::Tooling::Image Picture; // For an agent.
			std::vector<std::uint8_t> Png;
			std::string Info;
			std::string Problem;
			std::atomic<bool> Done = false;
		};

		enum class State : std::uint8_t
		{
			Wanted,
			Working, // On a helper thread.
			Waiting, // For its turn to be drawn.
			Drawing,
			Ready,
			Broken,
		};

		struct Entry
		{
			std::string Path; // Under Assets, or a scene's in the project.
			PreviewKind Kind = PreviewKind::None;
			State Now = State::Wanted;
			std::shared_ptr<Work> Job;
			Engine::MeshLibrary::TextureHandle Texture; // Stays while a new one is made.
			float Aspect = 1.0f;
			std::string Info;
			std::string Problem;
			std::vector<Part> Parts; // Until it is drawn.
			std::uint64_t Stamp = 0; // Of the files, as it was made.
			std::size_t Edited = 0; // Of fields that are not saved.
			std::uint64_t Seen = 0;
			double Checked = 0.0;
		};

		// What is drawn: a mesh, a ball with a material, or the parts of a prefab.
		struct Subject
		{
			PreviewKind Kind = PreviewKind::None;
			std::string Path;
			std::vector<Part> Parts;
			// Of a material: Plane stands upright. Count: a ball, or upright when it is a cut-out picture.
			Engine::BuiltinMesh Shape = Engine::BuiltinMesh::Count;
		};

		struct Stage
		{
			std::vector<Engine::SceneViewportItem> Items;
			std::vector<Engine::MaterialDesc> Materials;
			Engine::BuiltinMesh Shape = Engine::BuiltinMesh::Count; // Of a material, as it was chosen.
			std::vector<glm::vec3> Points; // The corners of all of it.
			std::string Info;
			std::string Problem;
		};

		// A picture on its way through the renderer.
		struct Shot
		{
			std::string Entry; // Or for an agent:
			std::shared_ptr<Work> Answer;
			Subject What;
			std::optional<Engine::ValueObject> Fields; // Not saved yet.
			PreviewLook Look;
			std::uint32_t Side = 0;
			std::uint64_t Stamp = 0;
			Engine::SceneViewportHandle View;
			std::string Info;
			std::optional<glm::vec2> Middle; // Drawn again, closer to this place.
			bool Drawn = false;
			int Frames = 0;
			double Since = 0.0;
		};

		struct SoundFile
		{
			std::vector<SoundPeak> Peaks;
			double Duration = 0.0;
			double SampleRate = 0.0;
			std::uint32_t Channels = 0;
			std::string Problem;
			std::atomic<bool> Done = false;
		};

		// The sound in the inspector or on the stage: one at a time.
		struct Player
		{
			std::string Path;
			std::shared_ptr<SoundFile> File;
			Engine::VoiceHandle Voice;
			double At = 0.0;
			bool Playing = false;
			bool Loop = false;
			float Volume = 1.0f;
			double From = 0.0; // The part that is seen, 0..1.
			double To = 1.0;
			double Restarted = 0.0;
			std::uint64_t Seen = 0;
		};

		// The model or material in the inspector.
		struct Turntable
		{
			std::string Path;
			Subject What;
			PreviewLook Look;
			Engine::SceneViewportHandle View;
			std::uint32_t Width = 0;
			std::uint32_t Height = 0;
			std::size_t Fields = 0;
			bool Gathered = false; // Made is what there is.
			bool Dirty = true;	   // Seen from elsewhere, or something else.
			bool Drawn = false;
			bool Shown = false; // Its first picture is there.
			Stage Made;
			std::uint64_t Seen = 0;
			std::uint64_t Stamp = 0;
		};

		Entry& Request(const std::string& path);

		bool DrawEntry(const Rect& area, const Entry& entry);

		void StartWork(Entry& entry);

		void FinishWork(const std::string& name, Entry& entry);

		void StartShots();

		bool AdvanceShot(Shot& shot); // True: it is over.

		void EndShot(Shot& shot, const std::string& problem);

		// False: something is still being read.
		bool Gather(Engine::SceneContent& from, const Subject& subject, Stage& stage);

		bool AddModel(Engine::SceneContent& from, const std::string& path, const glm::mat4& place, Stage& stage);

		bool AddMaterial(Engine::SceneContent& from, const std::string& path, Engine::MaterialDesc& desc);

		static Engine::SceneViewportScene MakeScene(const Stage& stage, const PreviewLook& look, float aspect, const std::optional<glm::vec2>& middle = std::nullopt);

		void Release(Engine::SceneContent& from, const Subject& subject);

		void ReleaseModel(Engine::SceneContent& from, const std::string& path);

		bool Prepare(); // The renderer is there; forgets what an earlier one had.

		void DropTexture(const std::string& name, Entry& entry);

		void PictureView(Rect& area, const std::string& path);

		void TurntableView(Rect& area, const std::string& path, const Engine::ValueObject* fields);

		void CloseTable();

		void OpenSound(const std::string& path);

		void StartVoice();

		void StopVoice();

		static std::string GetTextureName(const std::string& path);

		// --- On helper threads

		struct Place // Of the files.
		{
			std::filesystem::path Assets;
			std::filesystem::path Private;
			std::filesystem::path Project;
		};

		static void MakePreview(const Place& place, const std::string& path, PreviewKind kind, std::uint64_t known, Work& work);

		static bool MakeFlat(const Place& place, const std::string& path, PreviewKind kind, std::uint32_t side, Work& work); // No renderer needed.

		static std::vector<Part> ReadParts(const Place& place, const std::string& path);

		static void Keep(const Place& place, const std::string& path, const Swim::Tooling::Image& image, Work& work);

		Editor& editor;
		Engine::RenderServices services; // Without what the scene's skinned models need: here all stand still.
		std::unique_ptr<Engine::SceneContent> tiles;
		std::unique_ptr<Engine::SceneContent> shown; // What the inspector turns.
		std::uint64_t serial = 0;
		std::map<std::string, Entry, std::less<>> entries;
		RecentNames recent{ 400 };
		std::vector<std::string> wanted; // Drawn this frame, in order.
		std::vector<Shot> shots;
		std::vector<Engine::SceneViewportHandle> idleViews;
		int workers = 0;
		bool stale = false; // Files were changed that have been read: read them again.
		int made = 0; // Since the tiles' materials and pictures were let go.
		std::uint64_t frame = 1;
		Player player;
		Turntable table;
		std::string pictureShown;

	};

} // namespace SwimEditor
