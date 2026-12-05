#pragma once

#include "Engine/Systems/Replay/EditEffects.h"
#include "Engine/Systems/Replay/ReplayTrack.h"
#include "Engine/Systems/Tooling/Json.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace Swim::Replay
{

	enum class TextAlign : std::uint8_t
	{
		Left,
		Center,
		Right,
	};

	const char* ToString(TextAlign align);

	bool ParseTextAlign(std::string_view text, TextAlign& align);

	struct TextShadowStyle
	{
		float Opacity = 0.0f;	// 0: none.
		float Distance = 0.06f; // Em.
		float Angle = 135.0f;	// Where it falls: degrees clockwise from up.
		float Softness = 0.04f; // Em.
		Vec3 Color{ 0.0f, 0.0f, 0.0f };

		bool operator==(const TextShadowStyle&) const = default;
	};

	// A text clip's content and look. A title (2D, over the picture) unless Extrude > 0: then
	// 3D extruded text placed in the world (World*), drawn by the host as a mesh
	// (Swim::Text::ExtrudeText). Both are placed and faded by the clip's Transform (2D) and
	// keyed in the clip's source seconds.
	struct TextLayer
	{
		std::string Text;				// UTF-8; '\n' breaks lines.
		std::string Font;				// A bin item id or a font file path; empty: the host's default.
		float Size = 0.08f;				// Em size, fraction of the frame height (3D: world units per em, x 10).
		Vec3 Color{ 1.0f, 1.0f, 1.0f }; // Linear.
		float Tracking = 0.0f;			// Em.
		float LineSpacing = 1.2f;		// Em.
		TextAlign Align = TextAlign::Center;
		float Stroke = 0.0f; // Outer stroke in em (up to about 0.1).
		Vec3 StrokeColor{ 0.0f, 0.0f, 0.0f };
		TextShadowStyle Shadow;

		float Extrude = 0.0f; // Depth in em; > 0 makes 3D text.
		Track<Vec3> WorldPosition;
		Track<Vec3> WorldRotation; // Degrees: pitch, yaw, roll.
		Track<float> WorldScale;   // World units per em (default 1).
	};

	Tooling::Json ToJson(const TextLayer& text);

	// Reads the fields present in json over base (a partial update).
	TextLayer TextLayerFromJson(const Tooling::Json& json, TextLayer base = {});

	// A text clip showing at one time, as a host draws it.
	struct EditTextView
	{
		std::uint64_t Clip = 0;
		TextLayer Layer;
		double Source = 0.0;	  // The clip's source seconds now.
		TransformState Transform; // 2D placement and opacity (titles; 3D text fades by its opacity).
		// 3D text: evaluated world placement.
		Vec3 Position{ 0.0f, 0.0f, 0.0f };
		Vec3 Rotation{ 0.0f, 0.0f, 0.0f };
		float Scale = 1.0f;
	};

} // namespace Swim::Replay
