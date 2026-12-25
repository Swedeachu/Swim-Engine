#include "Editor/Core/EditOperations.h"
#include "Editor/Plugin/EditorPlugin.h"

#include <cstdio>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

// A line through clicked points and how long it is. Also the example to read before writing a
// plugin: it has a scene tool, a panel, a menu entry with a shortcut, something drawn in the scene,
// a console command and an agent tool, all of them over one piece of state.
namespace
{

	using namespace SwimEditor;
	using Swim::Tooling::Json;

	struct Measuring
	{
		std::vector<glm::vec3> Points;

		float GetLength() const
		{
			float length = 0.0f;

			for (std::size_t i = 1; i < Points.size(); ++i)
			{
				length += glm::distance(Points[i - 1], Points[i]);
			}

			return length;
		}
	};

	std::string Metres(float value)
	{
		char text[32];
		std::snprintf(text, sizeof(text), "%.2f m", static_cast<double>(value));
		return text;
	}

	Engine::OverlayVec3 ToOverlay(const glm::vec3& at)
	{
		return { at.x, at.y, at.z };
	}

	Json ToJson(const glm::vec3& at)
	{
		Json json = Json::MakeArray();
		json.Push(at.x);
		json.Push(at.y);
		json.Push(at.z);
		return json;
	}

	glm::vec3 ReadPoint(const Json& json)
	{
		if (!json.IsArray() || json.GetArray().size() != 3)
		{
			throw Swim::Tooling::ToolError("A point is [x, y, z] in metres.");
		}

		return { json[0].AsFloat(), json[1].AsFloat(), json[2].AsFloat() };
	}

} // namespace

SWIM_PLUGIN(Measure)
{
	auto state = std::make_shared<Measuring>(); // Goes when the last function below does.

	editor.AddTool({ .Name = "Measure",
		.Tooltip = "Measure: click points, right click takes the last one back (M)",
		.Symbol = Icon::Spline,
		.Use =
			[state](Gui& gui, const ScenePointer& pointer)
		{
			if (pointer.Free)
			{
				gui.SetCursor(Swim::Platform::CursorShape::Crosshair);
			}

			if (pointer.Pointer.Clicked)
			{
				state->Points.push_back(pointer.Place);
			}
			else if (pointer.Pointer.RightClicked && !state->Points.empty())
			{
				state->Points.pop_back();
			}

			if (!state->Points.empty() && pointer.Free)
			{
				const std::string text = Metres(glm::distance(state->Points.back(), pointer.Place));
				const Rect tag{ pointer.At.X + 16, pointer.At.Y + 14, gui.MeasureText(text) + 14, 20 };
				gui.Fill(tag, Hex(0x000000, 0.75f), Style::Radius);
				gui.Text(text, tag, Style::TextStrong, Align::Center);
			}

			return true; // Nothing is selected with it.
		} });

	editor.AddOverlay(
		[state](Engine::SceneOverlay& overlay)
		{
			const Engine::OverlayColor color{ 0.25f, 0.75f, 1.0f, 1.0f };

			for (std::size_t i = 0; i < state->Points.size(); ++i)
			{
				overlay.Point(ToOverlay(state->Points[i]), color, 9.0f);

				if (i > 0)
				{
					overlay.Line(ToOverlay(state->Points[i - 1]), ToOverlay(state->Points[i]), color, 2.5f);
				}
			}
		});

	editor.AddPanel({ .Name = "Measure",
		.Symbol = Icon::Spline,
		.Draw =
			[state, &editor](Gui& gui, Rect area)
		{
			area = area.Inset(10, 8);
			Rect buttons = area.CutTop(26);

			if (gui.Button("Choose Points", buttons.CutLeft(110)))
			{
				editor.ChooseTool("Measure");
			}

			buttons.CutLeft(6);

			if (gui.Button("Clear", buttons.CutLeft(70), !state->Points.empty()))
			{
				state->Points.clear();
			}

			area.CutTop(8);
			gui.Text(state->Points.size() < 2 ? std::string("Two points or more make a length.") : Metres(state->GetLength()) + " in all", area.CutTop(22), Style::TextStrong);

			for (std::size_t i = 1; i < state->Points.size() && area.H > 20; ++i)
			{
				gui.Text(std::to_string(i) + ":  " + Metres(glm::distance(state->Points[i - 1], state->Points[i])), area.CutTop(20), Style::TextDim);
			}
		} });

	editor.AddMenuItem({ .Menu = "Tools",
		.Label = "Measure",
		.Symbol = Icon::Spline,
		.Key = Swim::Platform::KeyCode::M,
		.Action =
			[&editor]
		{
			editor.ShowPanel("Measure");
			editor.ChooseTool("Measure");
		} });

	editor.AddCommand({ "measure", "Prints how long the measured line is.", "",
		[state](const std::vector<std::string>&)
		{
			std::cout << state->Points.size() << " points, " << Metres(state->GetLength()) << '\n';
		} });

	namespace Schema = Swim::Tooling::Schema;
	editor.AddAgentTool({ "measure_line", "Shows a line through points in the scene view and answers how long it is, in metres.",
		Schema::Object({ { "points", Schema::ArrayOf(Schema::ArrayOf(Schema::Number(""), ""), "[[x, y, z], ...]") } }, { "points" }),
		[state](const Json& arguments)
		{
			std::vector<glm::vec3> points;

			for (const Json& point : arguments["points"].GetArray())
			{
				points.push_back(ReadPoint(point));
			}

			state->Points = std::move(points);
			Json json = Json::MakeObject();
			json["length"] = state->GetLength();
			return json;
		},
		{} });
	editor.AddAgentTool({ "measure_between", "The distance between two entities, by id, in metres.",
		Schema::Object({ { "from", Schema::Integer("An id.") }, { "to", Schema::Integer("An id.") } }, { "from", "to" }),
		[&editor](const Json& arguments)
		{
			const auto& document = editor.GetSession().GetDocument();
			const auto place = [&](const char* name)
			{
				const auto id = static_cast<std::uint64_t>(arguments[name].AsInt());

				if (!document.Find(id))
				{
					throw Swim::Tooling::ToolError("There is no entity " + std::to_string(id) + ".");
				}

				return glm::vec3(GetWorldMatrix(document, id)[3]);
			};
			const glm::vec3 from = place("from");
			const glm::vec3 to = place("to");
			Json json = Json::MakeObject();
			json["distance"] = glm::distance(from, to);
			json["difference"] = ToJson(to - from);
			return json;
		},
		{} });
}
