#pragma once

#include "Engine/Runtime/UiParts.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Engine
{

	class UiLibrary;

	// An interface on a document, made of parts: usually a prefab from the project, which a person
	// arranged in the editor. The game says what is in it, by the names of the elements:
	//
	//   UiView card(document, document->GetRoot(), library);
	//   card.Load("Assets/Ui/LoadingCard.swimprefab");
	//   card.SetText("Tip/Title", "BOOST");
	//   card.SetValue("Bar", 0.4f);
	//   card.OnClick("Resume", [this] { Resume(); });
	//   card.Show();                // The movements it enters with.
	//   card.Update(dt);            // Every frame.
	//
	// A name that is not there does nothing: the person may have taken the element out. What the game
	// said is kept and put on again when the prefab changes while it is shown.
	class UiView
	{

	  public:

		UiView(std::shared_ptr<Swim::UI::UiDocument> document, Swim::UI::UiNodeId parent, UiLibrary& library);

		~UiView();

		UiView(const UiView&) = delete;

		UiView& operator=(const UiView&) = delete;

		// A prefab, now and whenever it is another one. False when it cannot be read.
		bool Load(std::string path);

		// Makes the document match: nodes of parts that stay are kept.
		void SetParts(UiParts value);

		const UiParts& GetParts() const { return parts; }

		const Swim::UI::UiDocument& GetDocument() const { return *document; }

		// By name, "Row", or with some of what it lies in: "Results/Row". The first one in order.
		Swim::UI::UiNodeId Find(std::string_view name) const;

		Swim::UI::UiNodeId FindPart(std::uint64_t id) const;

		std::uint64_t GetPart(Swim::UI::UiNodeId node) const; // 0: none of them.

		bool Has(std::string_view name) const { return static_cast<bool>(Find(name)); }

		// --- What the game shows

		void SetText(std::string_view name, std::string text);

		void SetTextColor(std::string_view name, const glm::vec4& color);

		void SetBackground(std::string_view name, const glm::vec4& color);

		void SetBorderColor(std::string_view name, const glm::vec4& color);

		void SetVisible(std::string_view name, bool visible);

		void SetEnabled(std::string_view name, bool enabled); // Buttons.

		void SetOpacity(std::string_view name, float opacity);

		void SetOffset(std::string_view name, const glm::vec2& offset); // Beside where the prefab has it.

		void SetWidth(std::string_view name, float pixels);

		void SetValue(std::string_view name, float value); // Bars, sliders, checkboxes (0 or 1).

		void SetImage(std::string_view name, const Swim::UI::UiImage& image);

		void OnClick(std::string_view name, std::function<void()> handler);

		void OnValue(std::string_view name, std::function<void(float)> handler);

		// An element as a pattern for a list: it goes, and `count` of it stand in its place. Each is a
		// view of its own, in which "" is the element itself.
		void Repeat(std::string_view name, std::size_t count);

		UiView& GetRow(std::string_view name, std::size_t index); // Throws std::out_of_range.

		// --- Movement

		void Show();

		void Hide(std::function<void()> done = {}); // The movements out, then `done`.

		void Play(std::string_view cue);

		void SetLooping(bool value); // On unless it is said otherwise.

		bool IsMoving() const { return leaving >= 0.0f; }

		void Update(float seconds);

	  private:

		// What the game said of a part, over what the prefab has.
		struct Said
		{
			std::optional<std::string> Text;
			std::optional<glm::vec4> TextColor;
			std::optional<glm::vec4> Background;
			std::optional<glm::vec4> BorderColor;
			std::optional<bool> Visible;
			std::optional<bool> Enabled;
			std::optional<float> Opacity;
			std::optional<glm::vec2> Offset;
			std::optional<float> Width;
			std::optional<float> Value;
			std::optional<Swim::UI::UiImage> Image;
			std::function<void()> Clicked;
			std::function<void(float)> Changed;
			std::vector<std::unique_ptr<UiView>> Rows;
			bool IsPattern = false;
		};

		struct Live
		{
			Swim::UI::UiNodeId Node;
			std::size_t Index = 0; // In parts.Items.
			bool HasControl = false;
			bool WantsImage = false; // It was not there yet.
			glm::vec2 Scrolled{ 0.0f };
			glm::vec2 Tiled{ -1.0f }; // The size its tiles were laid for.
		};

		const UiPart* PartOf(std::string_view name) const;

		Said* SaidOf(std::string_view name);

		Swim::UI::UiStyle MakeStyle(const UiPart& part, const Said* said, float loop) const;

		void Restyle(const UiPart& part);

		void Retext(const UiPart& part);

		void Repaint(const UiPart& part, Live& live); // Its picture.

		void Relook(const UiPart& part);

		void Control(const UiPart& part, Live& live);

		void Listen(const UiPart& part);

		void Order();

		void MakeRow(UiView& row, std::uint64_t pattern); // Its nodes, under the pattern's parent.

		bool IsInPattern(const UiPart& part) const;

		std::size_t PlaceOf(const UiPart& part) const; // Among those beside it.

		float Move(const UiPart& part, const UiMotion& motion, bool out); // Seconds until it is over.

		std::shared_ptr<Swim::UI::UiDocument> document;
		Swim::UI::UiNodeId parent;
		UiLibrary& library;
		std::string path;
		UiParts parts;
		std::unordered_map<std::uint64_t, Live> live;
		std::unordered_map<std::uint64_t, Said> said;
		std::uint64_t revision = 0; // Of the library's prefabs.
		std::uint64_t looks = 0;	// Of its fonts and pictures.
		bool looping = true;
		bool shown = true;
		double time = 0.0;
		float leaving = -1.0f;
		std::size_t place = 0; // Of a row: how many are before it.
		std::function<void()> left;

	};

} // namespace Engine
