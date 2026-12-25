#pragma once

#include "Editor/App/ClipEdit.h"
#include "Editor/Core/Gizmo.h"
#include "Editor/Plugin/EditorPlugin.h"
#include "Engine/Systems/Animation/ChannelClip.h"
#include "Engine/Systems/Animation/ChannelRig.h"

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace SwimEditor
{

	class Editor;

	// The Animation panel: a clip (.swimanim) that is shown by itself, its channels as rows with a value
	// each and their keys on a line of time, and the figure in the scene view that a plugin of the project
	// puts there (PluginAnimationStage). Every change is a step of the EditSession: the text of the file.
	class AnimationDesk
	{

	  public:

		using Clip = Swim::Animation::ChannelClip;
		using Rig = Swim::Animation::ChannelRig;

		static constexpr const char* PanelName = "Animation";

		explicit AnimationDesk(Editor& editor) : editor(editor) {}

		static bool IsClip(std::string_view path) { return path.ends_with(Swim::Animation::ChannelClipExtension); }

		static std::string GetText(const Engine::ValueObject& fields); // Of a clip in the session.
		static std::string MakeNew(); // What a new file holds.

		bool IsOpen() const;

		void Opened(); // The editor shows a clip now.

		void Closed();

		void SceneLeft(); // And the figure with it.

		void FigureLost() { shownIn = nullptr; } // Its plugin goes.

		void Update(double seconds); // Once a frame: time, and the figure.

		void Panel(Rect area);

		// The pointer is in the scene view: joints, and the handles of the chosen one. False: not used.
		bool UseView(const Interaction& it);

		void DrawOverlay(Engine::SceneOverlay& overlay);

		using AddTool = std::function<void(const char* name, const char* description, Swim::Tooling::Json schema, std::function<Swim::Tooling::Json(const Swim::Tooling::Json&)>)>;

		void RegisterTools(const AddTool& add);

		std::optional<Gizmo::Frame> GetJointFrame() const; // Of the chosen joint.

		// For scripts (Automation.cpp): where a joint is, and "time", "playing", "chosen", "joint", "events", "text" or "keys <channel>".
		std::optional<glm::vec3> FindJoint(std::string_view name) const;

		std::string GetValue(const std::vector<std::string>& what) const;

	  private:

		using Keys = KeySet;

		// Keys, or a box around some, being dragged.
		struct Drag
		{
			enum class Kind : std::uint8_t
			{
				None,
				Keys,
				Box,
			};

			Kind What = Kind::None;
			Point From;
			float At = 0.0f; // Of the key that was taken.
			Clip Before;
			Keys Chosen;
			bool Moved = false;
		};

		struct Lane
		{
			Rect Area;	 // Of the whole line of time, for clipping.
			float X(float at) const { return Area.X + 8.0f + (at - From) * Scale; }
			float At(float x) const { return From + (x - Area.X - 8.0f) / Scale; }
			float From = 0.0f;
			float Scale = 100.0f; // Units a time of 1.
		};

		bool Read(); // The clip as it is in the session or the file. False: `problem`.

		const Rig& GetRig();

		float GetEnd(); // Where the line of time ends that a clip is played along.

		void Put(Clip next, const std::string& label, const std::string& mergeKey = {});

		void Seal();

		void SetTime(float at);

		void Play(bool on);

		float GetKeyTime() const; // Where a change is written: on a key close by, or here.

		void JumpToKey(int direction);

		void SetValue(const std::string& channel, float value);

		void DeleteKeys(const Keys& keys, const std::string& label);

		void MoveKeys(float by);

		void KeyAll();

		void CopyKeys();

		void PasteKeys(const std::string& into);

		void CopyPose();

		void PastePose(bool mirrored);

		void Tools(Rect bar);

		void Ruler(const Rect& area);

		void SettingRows(const std::function<std::optional<std::pair<Rect, Rect>>()>& row);

		void KeyMarks(const Rect& row, const std::string& name, const std::vector<std::string>& channels, bool summary);

		void Shortcuts();

		std::vector<PluginJoint> GetJoints(const Clip& of) const;

		// Moves the channels so that the joint is turned, or has gone, that far from where it was.
		void DragJoint(const Gizmo::Change& change);

		Tool GetJointTool() const;

		void NeedClip(const std::string& path); // For the tools: opens it, or throws.

		Swim::Tooling::Json Describe(const std::string& path, const Clip& of, bool withKeys, std::optional<float> at);

		Editor& editor;
		std::string path; // "Animations/Kicks/Shot.swimanim": the one `clip` is of.
		std::string text; // What `clip` was read from.
		std::string problem;
		Clip clip;
		std::uint64_t revision = static_cast<std::uint64_t>(-1);
		std::filesystem::file_time_type stamp{};
		double looked = -1.0;
		std::optional<Rig> guessed; // Without a plugin's.
		std::uint64_t guessedFor = 0;
		std::uint64_t version = 0; // Of `clip`.

		float time = 0.0f;
		bool playing = false;
		bool repeats = true;
		float speed = 1.0f;
		int character = 0;
		float zoom = 1.0f;
		float from = 0.0f;
		Lane lane;
		Drag drag;
		std::vector<std::pair<KeyRef, Point>> marks; // Where keys were drawn, for a box over them.
		Keys chosen;
		std::set<std::string> unfolded;
		std::string filter;
		std::string newChannel; // Being named.
		CopiedKeys copiedKeys;
		CopiedPose pose;
		std::string lineUnder;			  // The channel whose line the pointer is on.
		std::pair<std::string, float> menuAt; // The line and time a menu was opened at.
		std::vector<std::size_t> eventRows; // See ChangeEvent.

		const void* shownIn = nullptr; // The scene the figure stands in.
		bool ready = false;			   // It can be seen.
		std::vector<PluginJoint> joints;
		int joint = -1;
		int hoveredJoint = -1;
		Gizmo gizmo;
		Clip jointClip; // When the drag began.
		std::vector<PluginJoint> jointsBefore;

	};

} // namespace SwimEditor
