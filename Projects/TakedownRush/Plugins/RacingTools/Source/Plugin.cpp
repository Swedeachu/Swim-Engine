#include "RacingTools.h"

#include "Editor/Plugin/EditorPlugin.h"
#include "Engine/Jobs/BackgroundTask.h"
#include "Engine/Systems/Project/ProjectFiles.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/SwimEngine.h"
#include "Racing/CarFiles.h"
#include "Racing/CourseFile.h"
#include "Racing/CourseScene.h"
#include "Racing/RaceFiles.h"
#include "Racing/RaceTypes.h"
#include "Racing/Making.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// The racing tools in the editor: a panel that runs them beside the editor and shows what they
// answer, and the same tools for agents. Both see the open course as it is being edited, saved or not.
namespace
{

	using namespace SwimEditor;
	using Swim::Tooling::Json;

	constexpr const char* PictureName = "RacingTools/Picture";

	struct View
	{
		const char* Label;
		const char* Tool;
		bool Course; // It is about a course, else about a car or mesh.
	};

	constexpr std::array<View, 7> Views{ {
		{ "Map", "racing_track", true },
		{ "Rules", "racing_validate", true },
		{ "Land", "racing_terrain", true },
		{ "Car", "racing_car", false },
		{ "Mesh", "racing_mesh", false },
		{ "Palette", "racing_palette", false },
		{ "Game", "racing_capture", true },
	} };

	const std::vector<std::string>& MeshKinds()
	{
		static const std::vector<std::string> kinds{ "wheel", "wheel_rear", "debris", "trophy", "shark", "airliner", "biplane", "tentacle", "commuter", "lorry", "tanker", "railcar" };
		return kinds;
	}

	std::string Short(const Json& value)
	{
		if (value.IsString())
		{
			return value.AsString();
		}

		if (value.IsNumber())
		{
			char text[32];
			const double number = value.AsNumber();
			std::snprintf(text, sizeof(text), number == std::floor(number) ? "%.0f" : "%.2f", number);
			return text;
		}

		return value.Dump();
	}

	class Workbench
	{

	  public:

		explicit Workbench(PluginHost& editor)
			: editor(editor), tools(RacingTools::MakeTools(editor.GetProject().GetFolder()))
		{
		}

		const std::vector<Swim::Tooling::ToolDesc>& GetTools() const { return tools; }

		// Runs a tool beside the editor, after those that were asked for before. `done` is called on
		// the main thread, with the answer or what was wrong.
		using Done = std::function<void(RacingTools::Answer answer, const std::string& error)>;

		void Ask(const Swim::Tooling::ToolDesc& tool, Json arguments, Done done)
		{
			waiting.push_back({ tool, std::move(arguments), std::move(done) });
		}

		void Update()
		{
			if (task.IsReady())
			{
				const Done done = std::exchange(asked.Finished, nullptr);
				RacingTools::Answer answer;
				std::string wrong;

				try
				{
					answer = task.Take();
				}
				catch (const std::exception& problem)
				{
					wrong = problem.what();
				}

				done(std::move(answer), wrong);
			}

			if (waiting.empty() || task.IsActive())
			{
				return;
			}

			asked = std::move(waiting.front());
			waiting.pop_front();
			Refresh();
			task.Start("Racing tools",
				[tool = asked.Tool, arguments = asked.Arguments](const std::atomic<bool>&)
				{
					return RacingTools::Run(tool, arguments);
				});
		}

		// The files as they are now, and the open course as it is in the editor. While no tool runs.
		void Refresh()
		{
			const auto& session = editor.GetSession();
			const std::string& path = editor.GetScenePath();
			const int open = path.starts_with("Scenes/") ? Engine::GetFileNumber(path) : -1;

			if (placed && open != placedCourse)
			{
				TakedownRush::SetRaceFiles(Engine::ProjectFiles::FromFolder(editor.GetProject().GetFolder())); // Without what was edited in the other one.
				placed = false;
			}

			const bool reread = RacingTools::RefreshFiles(editor.GetProject().GetFolder());

			if (names.empty() || reread)
			{
				names.clear();
				cars.clear();
				paints.clear();

				for (int i = 0; i < TakedownRush::CourseCount; ++i)
				{
					const auto& course = TakedownRush::GetCourse(i);
					names.push_back(std::to_string(i) + "  " + course.Name + (i < TakedownRush::TrackCount ? "" : ", other route"));
				}

				for (int i = 0; i < TakedownRush::CarTypeCount; ++i)
				{
					cars.push_back(std::to_string(i) + "  " + TakedownRush::GetCarType(i).Name);
				}

				for (int i = 0; i < TakedownRush::PaintCount; ++i)
				{
					paints.push_back(std::to_string(i) + "  " + TakedownRush::PaintName(i));
				}
			}

			if (open < 0 || open >= TakedownRush::TrackCount || (placed && !reread && session.GetRevision() == placedRevision))
			{
				return;
			}

			std::string error;

			if (auto course = TakedownRush::ReadCourse(session.GetDocument(), error))
			{
				problem = TakedownRush::SetCourse(open, std::move(course), std::make_shared<Engine::SceneDocument>(session.GetDocument()));
			}
			else
			{
				problem = error;
			}

			placed = true;
			placedCourse = open;
			placedRevision = session.GetRevision();
		}

		void Draw(Gui& gui, Rect area)
		{
			if (names.empty())
			{
				if (task.IsActive())
				{
					return;
				}

				Refresh();
			}

			area = area.Inset(8, 6);
			Rect tabs = area.CutTop(24);
			const float width = std::floor((tabs.W - 4.0f * static_cast<float>(Views.size() - 1)) / static_cast<float>(Views.size()));

			for (std::size_t i = 0; i < Views.size(); ++i)
			{
				if (gui.Button(Views[i].Label, tabs.CutLeft(width), true, i == view) && i != view)
				{
					view = i;
					Forget();
					wanted = view != 6; // The game takes its time: only when asked for.
				}

				tabs.CutLeft(4);
			}

			area.CutTop(8);
			DrawChoices(gui, area);
			Rect row = area.CutTop(24);

			if (gui.Button(view == 6 ? "Take Pictures" : "Make Again", row.CutLeft(110), !busy, true))
			{
				wanted = true;
			}

			row.CutLeft(8);
			gui.Text(busy ? "Working..." : error.empty() ? problem : error, row, error.empty() && problem.empty() ? Style::TextDim : Style::Danger);
			area.CutTop(8);

			if (wanted && !busy)
			{
				wanted = false;
				Start();
			}

			DrawAnswer(gui, area);
		}

		void End()
		{
			task.Stop();

			if (asked.Finished)
			{
				waiting.push_front(std::move(asked));
			}

			for (const Question& question : waiting)
			{
				question.Finished({}, "The racing tools were closed.");
			}

			waiting.clear();

			if (auto* meshes = editor.GetEngine().GetRenderServices().Meshes; meshes && serial != 0)
			{
				meshes->UnregisterTexture(PictureName);
			}
		}

	  private:

		struct Question
		{
			Swim::Tooling::ToolDesc Tool;
			Json Arguments;
			Done Finished;
		};

		static bool Choose(Gui& gui, Rect& area, const char* label, const std::vector<std::string>& choices, int& value)
		{
			Rect row = area.CutTop(24);
			gui.Text(label, row.CutLeft(70), Style::TextDim);
			value = std::clamp(value, 0, static_cast<int>(choices.size()) - 1);
			std::string text = choices[static_cast<std::size_t>(value)];
			area.CutTop(4);

			if (!gui.Combo(label, row, text, choices))
			{
				return false;
			}

			value = static_cast<int>(std::find(choices.begin(), choices.end(), text) - choices.begin());
			return true;
		}

		static bool Check(Gui& gui, Rect& area, const char* label, bool& value)
		{
			Rect row = area.CutTop(22);
			const bool changed = gui.Checkbox(label, row.CutLeft(22), value);
			gui.Text(label, row, Style::Text);
			area.CutTop(4);
			return changed;
		}

		void DrawChoices(Gui& gui, Rect& area)
		{
			bool changed = false;

			if (Views[view].Course)
			{
				changed |= Choose(gui, area, "Course", names, course);
			}

			if (view == 0)
			{
				changed |= Check(gui, area, "Racing line, by speed", line);
			}
			else if (view == 3)
			{
				changed |= Choose(gui, area, "Car", cars, car);
				changed |= Choose(gui, area, "Paint", paints, paint);
				changed |= Check(gui, area, "Wrecked", wreck);
			}
			else if (view == 4)
			{
				changed |= Choose(gui, area, "Mesh", MeshKinds(), kind);
			}
			else if (view == 5)
			{
				changed |= Choose(gui, area, "Paint", paints, paint);
			}

			wanted |= changed && view != 6;
		}

		void Start()
		{
			Json arguments = Json::MakeObject();

			if (Views[view].Course)
			{
				arguments["track"] = course;
			}

			arguments["racing_line"] = line;
			arguments["car"] = car;
			arguments["paint"] = paint;
			arguments["wreck"] = wreck;
			arguments["kind"] = MeshKinds()[static_cast<std::size_t>(kind)];
			const auto tool = std::find_if(tools.begin(), tools.end(), [&](const auto& candidate) { return candidate.Name == Views[view].Tool; });
			busy = true;
			Ask(*tool, std::move(arguments),
				[this, asked = view](RacingTools::Answer made, const std::string& wrong)
				{
					busy = false;

					if (asked != view)
					{
						return; // Another one was chosen meanwhile.
					}

					Forget();
					answer = std::move(made);
					error = wrong;
				});
		}

		void Forget()
		{
			answer = {};
			error.clear();
			serial = 0;
		}

		// Values one under the other; lists of texts as they are.
		static void Lines(Gui& gui, Rect& area, const std::string& name, const Json& value)
		{
			if (value.IsObject())
			{
				for (const auto& [key, inner] : value.GetObject())
				{
					if (!key.starts_with("$"))
					{
						Lines(gui, area, key, inner);
					}
				}

				return;
			}

			const bool texts = value.IsArray() && value.Size() > 0 && !value[std::size_t{ 0 }].IsNumber();

			if (texts)
			{
				for (const Json& item : value.GetArray())
				{
					if (item.IsObject())
					{
						Lines(gui, area, name, item);
						continue;
					}

					const std::string text = Short(item);
					const float height = gui.TextBlock(text, { area.X, area.Y, area.W, 0 }, Style::Text, Style::FontSize, Font::Regular, false);
					gui.TextBlock(text, area.CutTop(height + 4), name == "warnings" ? Style::Warning : Style::Text);
				}

				return;
			}

			Rect row = area.CutTop(18);
			gui.Text(name, row.CutLeft(row.W * 0.45f), Style::TextDim, Align::Left, Style::SmallSize);
			gui.Text(Short(value), row, Style::Text, Align::Left, Style::SmallSize);
		}

		void DrawAnswer(Gui& gui, Rect area)
		{
			if (answer.Result.IsNull())
			{
				return;
			}

			Rect inside = gui.BeginScroll("Answer", area);
			const float top = inside.Y;
			inside.H = 1.0e6f;

			if (answer.Picture.IsValid())
			{
				const float aspect = static_cast<float>(answer.Picture.Width) / static_cast<float>(answer.Picture.Height);
				const Rect frame = inside.CutTop(inside.W / aspect);
				ShowPicture(gui, frame, aspect);
				inside.CutTop(8);
			}

			Lines(gui, inside, "", answer.Result);
			gui.EndScroll(inside.Y - top);
		}

		void ShowPicture(Gui& gui, const Rect& frame, float aspect)
		{
			auto& render = editor.GetEngine().GetRenderServices();

			if (!render.Meshes || !render.Ui)
			{
				return;
			}

			if (serial != render.Ui->GetSerial())
			{
				serial = render.Ui->GetSerial();
				texture = render.Meshes->RegisterTexture(PictureName, answer.Picture.Width, answer.Picture.Height, answer.Picture.Rgba, true, true);
			}

			if (render.Meshes->IsResident(texture))
			{
				gui.Image(frame, render.Meshes->GetBindlessIndex(texture), aspect);
			}
			else
			{
				gui.Fill(frame, Style::Field);
			}
		}

		PluginHost& editor;
		std::vector<Swim::Tooling::ToolDesc> tools;
		std::vector<std::string> names;
		std::vector<std::string> cars;
		std::vector<std::string> paints;
		bool placed = false; // The open scene is in the place of a course's file.
		int placedCourse = -1;
		std::uint64_t placedRevision = 0;
		std::string problem; // Of the open course.
		std::string error;	 // Of the last run.
		std::deque<Question> waiting;
		Question asked;
		Swim::Jobs::BackgroundTask<RacingTools::Answer> task;
		bool busy = false; // With what the panel asked for.
		RacingTools::Answer answer;
		Engine::MeshLibrary::TextureHandle texture;
		std::uint64_t serial = 0; // Of the renderer that has the picture; 0: none.
		std::size_t view = 0;
		bool wanted = true;
		int course = 0;
		int car = 0;
		int paint = 0;
		int kind = 0;
		bool line = true;
		bool wreck = false;

	};

} // namespace

SWIM_PLUGIN(RacingTools)
{
	Swim::Jobs::ResumeWork();
	auto bench = std::make_shared<Workbench>(editor);
	editor.AddPanel({ .Name = "Racing Tools",
		.Symbol = Icon::Spline,
		.Draw =
			[bench](Gui& gui, Rect area)
		{
			bench->Draw(gui, area);
		} });
	editor.AddMenuItem({ .Menu = "Tools",
		.Label = "Racing Tools",
		.Symbol = Icon::Spline,
		.Action =
			[&editor]
		{
			editor.ShowPanel("Racing Tools");
		} });

	for (Swim::Tooling::ToolDesc tool : bench->GetTools())
	{
		tool.AsyncHandler = [bench, tool](const Json& arguments, std::function<void(Json)> reply, std::function<void(std::string)> fail)
		{
			bench->Ask(tool, arguments,
				[reply = std::move(reply), fail = std::move(fail)](RacingTools::Answer answer, const std::string& error)
				{
					error.empty() ? reply(std::move(answer.Result)) : fail(error);
				});
		};
		tool.Handler = nullptr;
		editor.AddAgentTool(std::move(tool));
	}

	editor.AddFrame(
		[bench](double)
		{
			bench->Update();
		});
	editor.AddExit(
		[bench]
		{
			RacingTools::Cancel();
			Swim::Jobs::StopWork();
			bench->End();
		});
}
