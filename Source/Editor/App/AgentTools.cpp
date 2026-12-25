#include "Editor/App/Editor.h"

#include "Editor/Core/Picture.h"
#include "Editor/Core/ToolValues.h"

#include "Engine/Platform/AtomicFile.h"
#include "Engine/Platform/PlatformSystem.h"
#include "Engine/Runtime/EngineStateMachine.h"
#include "Engine/Runtime/RuntimeConsole.h"
#include "Engine/SwimEngine.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/SceneFile/SceneFile.h"
#include "Engine/Systems/Tooling/ImageEncoding.h"
#include "Tools/AssetBaker/AssetRecipe.h"
#include "Tools/AssetCompiler/GlbWriter.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <future>
#include <iostream>

// The editor for agents: an MCP server with what the menus and panels do (docs/Editor.md,
// "Agents"). Every tool runs here on the main thread, between two frames, and changes the
// scene only through the EditSession, so a person sees each step in the history and can undo it.
namespace SwimEditor
{

	using Engine::EntityRecord;
	using Engine::TypeCategory;
	using Swim::Platform::PathFromUtf8;
	using Swim::Platform::PathToUtf8;
	using Swim::Tooling::Json;
	using Swim::Tooling::ToolError;
	namespace Schema = Swim::Tooling::Schema;

	namespace
	{

		constexpr const char* Instructions =
			"The Swim Editor, open in front of a person. A project has scenes; a scene has entities with components and behaviours; "
			"asset files are named by their path under Assets. Units are metres, degrees, seconds; Y is up; colours are linear 0..1.\n"
			"Start with editor_state, types_list (what components there are; give a name for its fields) and scene_get. Change things with "
			"entity_create and entity_update, many at a time: each call is one step in the person's undo history. Look at the result with "
			"screenshot, and at one asset file with asset_preview. model_make and texture_make write model and picture files; data_types, data_create and data_set are for the project's data assets; assets_bake runs the project's own makers of assets. C++ lies in the project's Source folder: write files there yourself, then call build; its answer has the compiler's errors.\n"
			"Edits are refused while the game plays (live_set changes the running game). Nothing is saved until scene_save.";

		Json MakeList(const std::vector<std::string>& items)
		{
			Json list = Json::MakeArray();

			for (const std::string& item : items)
			{
				list.Push(Json(item));
			}

			return list;
		}

		// What model_make and texture_make worked out on a helper thread.
		struct MadeAsset
		{
			std::vector<std::byte> Bytes;
			Json Answer = Json::MakeObject();
			std::string Error;
		};

		MadeAsset MakeModelFile(const Json& recipe)
		{
			MadeAsset made;

			try
			{
				Swim::AssetBaker::ModelBuilder builder;
				const auto summary = Swim::AssetBaker::BuildModel(builder, recipe);
				auto written = Swim::AssetCompiler::WriteGlb(builder.GetModel());
				made.Bytes = std::move(written.Bytes);
				made.Error = written.Error;
				made.Answer["pieces"] = Json(summary.Pieces);
				made.Answer["triangles"] = Json(summary.Triangles);

				for (const auto& [name, at] : { std::pair("low", summary.Low), std::pair("high", summary.High) })
				{
					made.Answer[name] = Json(Json::Array{ Json(at.x), Json(at.y), Json(at.z) });
				}
			}
			catch (const std::exception& error)
			{
				made.Error = error.what();
			}

			return made;
		}

		MadeAsset MakePictureFile(const Json& recipe)
		{
			MadeAsset made;

			try
			{
				const auto image = Swim::AssetBaker::BuildPicture(recipe);
				const auto png = Swim::Tooling::EncodePng(image);
				const auto bytes = std::as_bytes(std::span(png));
				made.Bytes.assign(bytes.begin(), bytes.end());
				made.Answer["width"] = Json(image.Width);
				made.Answer["height"] = Json(image.Height);
				// What it looks like, small enough to send.
				const std::uint32_t side = std::min<std::uint32_t>(512, std::max(image.Width, image.Height));
				const auto small = Swim::Tooling::EncodePng(Swim::Tooling::TileImages(std::span(&image, 1), side, side, 1, 0));
				made.Answer["$content"] = Json::MakeArray();
				made.Answer["$content"].Push(Swim::Tooling::ImageContent(small));
			}
			catch (const std::exception& error)
			{
				made.Error = error.what();
			}

			return made;
		}

		const char* LevelName(LogLevel level)
		{
			return level == LogLevel::Error ? "error" : level == LogLevel::Warning ? "warning" : "info";
		}

		Json Any(std::string_view description) // Any JSON value.
		{
			Json schema = Json::MakeObject();
			schema["description"] = std::string(description);
			return schema;
		}

		Json EntitySchema(bool create)
		{
			Json::Object fields{
				{ "name", Schema::String("Shown in the entity list.") },
				{ "parent", Any("Id or name of the entity it lies under; null for none.") },
				{ "position", Schema::Vector(3, "Metres, against the parent.") },
				{ "rotation", Schema::Vector(3, "Degrees about x, y, z, against the parent.") },
				{ "scale", Schema::Vector(3, "Against the parent.") },
				{ "enabled", Schema::Boolean("Off: neither it nor what is under it exists in the running scene.") },
				{ "tags", Schema::ArrayOf(Schema::String("A word."), "Replaces all tags.") },
				{ "components", Any("{ \"Mesh\": { \"Shape\": \"Cube\", \"Material\": \"Materials/Blue.swimmat\" }, \"Rotator\": {} }: fields that are not "
									"given keep their values. A component the entity lacks is added.") },
			};

			if (!create)
			{
				fields["id"] = Any("Which entity: its id, or a name that only one has.");
				fields["removeComponents"] = Schema::ArrayOf(Schema::String("A component."), "Taken off.");
			}

			return Schema::Object(std::move(fields), create ? std::vector<std::string>{} : std::vector<std::string>{ "id" });
		}

	} // namespace

	// --- On and off -------------------------------------------------------------------

	bool Editor::StartAgentAccess()
	{
		if (agentTransport.IsRunning())
		{
			return true;
		}

		if (!agentServer)
		{
			agentServer = std::make_unique<Swim::Tooling::ToolServer>(Swim::Tooling::ToolServerInfo{ "swim-editor", "1.0.0", Instructions });
			RegisterTools();
			RegisterDataTools();
			plugins.RegisterTools(*agentServer);
			agentServer->SetCallObserver(
				[this](std::string_view tool, const Json&)
				{
					agentLast = std::string(tool);
					agentLastTime = seconds;
				});
		}

		std::string error;
		Swim::Tooling::HttpToolTransportDesc desc;
		desc.RequestTimeout = 900.0; // A build or an export may take that long.
		desc.Port = 47310;			 // The same every time when it can be; the token is new each time.

		if (!agentTransport.Start(*agentServer, desc, &error))
		{
			desc.Port = 0;

			if (!agentTransport.Start(*agentServer, desc, &error))
			{
				Say("Agent access could not be switched on: " + error, LogLevel::Error);
				return false;
			}
		}

		Say("Agent access is on at " + agentTransport.GetUrl() + ".");

		if (!options.AgentConnection.empty() && !agentTransport.WriteConnectionFile(options.AgentConnection))
		{
			Say("The connection file could not be written to " + PathToUtf8(options.AgentConnection) + ".", LogLevel::Error);
		}

		return true;
	}

	void Editor::StopAgentAccess()
	{
		if (!agentTransport.IsRunning())
		{
			return;
		}

		agentTransport.Stop();
		agentWaits.clear();
		agentLast.clear();
		Say("Agent access is off.");
	}

	void Editor::PumpAgents()
	{
		if (!agentServer || !agentTransport.IsRunning())
		{
			return;
		}

		std::erase_if(agentWaits,
			[](const std::function<bool()>& wait)
			{
				return wait();
			});

		// Not in the middle of what somebody does with the mouse: that is one step of theirs.
		if (!opening && !gizmo.IsDragging() && !gui.IsMouseDown() && !session.IsEditing())
		{
			agentServer->Pump();
		}
	}

	std::string Editor::GetAgentCommand() const
	{
		return "claude mcp add --transport http swim-editor " + agentTransport.GetUrl() + " --header \"Authorization: Bearer " + agentTransport.GetToken() + "\"";
	}

	void Editor::AgentDialog()
	{
		const bool on = agentTransport.IsRunning();

		if (auto area = gui.BeginDialog("Dialog", 560, 316, "Agent Access (MCP)"))
		{
			Rect buttons = area->CutBottom(28);
			area->CutTop(gui.TextBlock("Lets an agent on this computer work in this editor: scenes, materials, building, playing, looking at the picture. "
									   "What it changes in a scene is in the history and can be undone. Files it saves and code it builds are as real as yours.",
							 *area, Style::Text) +
				10);
			bool wanted = on;

			if (gui.Checkbox("On", FormRow(*area, "Access"), wanted))
			{
				Defer([this, wanted] { wanted ? static_cast<void>(StartAgentAccess()) : StopAgentAccess(); });
			}

			gui.Checkbox("Always", FormRow(*area, "On at every start"), settings.AgentAccess);
			gui.Text(on ? agentTransport.GetUrl() : std::string("Off"), FormRow(*area, "Address"), on ? Style::Text : Style::TextDim);
			gui.Text(on ? "A new one at every start. It is in what the buttons copy." : "", FormRow(*area, "Token"), Style::TextDim);
			area->CutTop(4);
			gui.TextBlock("Only programs on this computer can connect, and only with the token.", *area, Style::TextDim, Style::SmallSize);

			if (gui.Button("Close", buttons.CutRight(84), true, true))
			{
				Defer(
					[this]
					{
						CloseDialog();
						SaveSettings();
					});
			}

			if (gui.Button("Copy Claude Command", buttons.CutLeft(170), on))
			{
				Swim::Platform::WindowSystem::SetClipboardText(GetAgentCommand());
				Say("Copied. Run it in a terminal: it registers this editor with Claude Code.");
			}

			buttons.CutLeft(8);

			if (gui.Button("Copy JSON", buttons.CutLeft(100), on))
			{
				Json json = Json::MakeObject();
				json["mcpServers"]["swim-editor"]["type"] = "http";
				json["mcpServers"]["swim-editor"]["url"] = agentTransport.GetUrl();
				json["mcpServers"]["swim-editor"]["headers"]["Authorization"] = "Bearer " + agentTransport.GetToken();
				Swim::Platform::WindowSystem::SetClipboardText(json.Dump(2));
				Say("Copied the configuration for other programs.");
			}

			gui.EndDialog();
		}
	}

	// --- What tools share -------------------------------------------------------------

	void Editor::ToolNeeds(bool editing) const
	{
		if (!project)
		{
			throw ToolError("No project is open. project_list shows the known ones, project_open opens one.");
		}

		if (editing && playing)
		{
			throw ToolError("The game is playing: call play with action \"stop\" first, or change the running game with live_set.");
		}

		if (editing && !shownAsset.empty())
		{
			throw ToolError("An asset is shown by itself. Call asset_close first.");
		}
	}

	std::uint64_t Editor::ToolEntity(const Json& which) const
	{
		const auto& document = session.GetDocument();

		if (which.IsNumber())
		{
			const auto id = static_cast<std::uint64_t>(std::max<std::int64_t>(which.AsInt(), 0));

			if (id == 0 || !document.Find(id))
			{
				throw ToolError("There is no entity " + which.Dump() + ".");
			}

			return id;
		}

		std::uint64_t found = 0;

		for (const EntityRecord& record : document.GetEntities())
		{
			if (record.Name == which.AsString())
			{
				if (found)
				{
					throw ToolError("More than one entity is called \"" + record.Name + "\" (" + std::to_string(found) + ", " + std::to_string(record.Id) +
						"): give the id.");
				}

				found = record.Id;
			}
		}

		if (!found)
		{
			throw ToolError("There is no entity " + which.Dump() + ".");
		}

		return found;
	}

	EntityIds Editor::ToolEntities(const Json& which) const
	{
		EntityIds ids;

		for (const Json& each : which.GetArray())
		{
			ids.push_back(ToolEntity(each));
		}

		if (ids.empty())
		{
			throw ToolError("ids is empty.");
		}

		return ids;
	}

	Json Editor::ToolEntityJson(const EntityRecord& record, bool fields) const
	{
		Json json = Json::MakeObject();
		json["id"] = Json(record.Id);
		json["name"] = record.Name;

		if (record.Parent)
		{
			json["parent"] = Json(record.Parent);
		}

		if (!record.Enabled)
		{
			json["enabled"] = false;
		}

		if (!record.Tags.empty())
		{
			json["tags"] = MakeList(record.Tags);
		}

		if (fields)
		{
			Json components = Json::MakeObject();

			for (const Engine::ComponentRecord& component : record.Components)
			{
				components[component.Type] = ToPlainJson(component.Fields);
			}

			json["components"] = std::move(components);
			return json;
		}

		Json components = Json::MakeArray();

		for (const Engine::ComponentRecord& component : record.Components)
		{
			if (component.Type != "Transform")
			{
				components.Push(Json(component.Type));
			}
		}

		const auto position = GetPlacement(record).Position;
		json["position"] = ToPlainJson(Engine::Value::MakeVec3(position.x, position.y, position.z));
		json["components"] = std::move(components);
		return json;
	}

	void Editor::ToolApply(EntityRecord& record, const Json& json) const
	{
		const ToolNames names{ [this](const std::string& name)
			{
				return ToolEntity(Json(name));
			},
			[this](const std::string& path)
			{
				std::error_code code;
				const auto file = project->Resolve("Assets/" + path);
				return !file.empty() && std::filesystem::exists(file, code);
			},
			[this](const Engine::FieldDesc& field, const std::string& path)
			{
				const Engine::TypeDesc* target = types.GetTarget(field);
				return target && GetAssetType("Assets/" + path) != target ? target->Name : std::string();
			} };

		if (const Json* name = json.Find("name"))
		{
			record.Name = name->AsString();
		}

		if (const Json* enabled = json.Find("enabled"))
		{
			record.Enabled = enabled->AsBool(true);
		}

		if (const Json* tags = json.Find("tags"))
		{
			record.Tags.clear();

			for (const Json& tag : tags->GetArray())
			{
				record.Tags.push_back(tag.AsString());
			}
		}

		for (const Json& type : json["removeComponents"].GetArray())
		{
			const Engine::TypeDesc* known = types.Find(type.AsString());

			if ((known && known->Options.Required) || !record.Remove(type.AsString()))
			{
				throw ToolError(record.Name + " has no " + type.AsString() + " that could be removed.");
			}
		}

		for (const auto& [typeName, fields] : json["components"].GetObject())
		{
			const Engine::TypeDesc* type = types.Find(typeName);

			if (!type || (type->Kind != TypeCategory::Component && type->Kind != TypeCategory::Behavior))
			{
				throw ToolError("There is no component " + typeName + ". types_list shows them" +
					(module.empty() && !project->Module.empty() ? "; the game's own come with a build." : "."));
			}

			Engine::ComponentRecord* component = record.Find(typeName);

			if (!component)
			{
				record.Components.push_back(MakeComponent(*type));
				component = &record.Components.back();
			}

			ApplyPlainJson(*type, component->Fields, fields, names);
		}

		// By themselves they are easier to write than as a Transform.
		Placement placement = GetPlacement(record);
		bool placed = false;

		for (const auto& [key, target] : { std::pair<const char*, glm::vec3*>("position", &placement.Position), { "rotation", &placement.Euler }, { "scale", &placement.Scale } })
		{
			if (const Json* value = json.Find(key))
			{
				const auto numbers = ReadNumbers(*value, 3, 3, key);
				*target = { numbers[0], numbers[1], numbers[2] };
				placed = true;
			}
		}

		if (placed)
		{
			SetPlacement(record, placement);
		}
	}

	template <typename Action> auto Editor::ToolEdit(const std::string& label, Action action)
	{
		session.Seal();
		session.Begin("Agent: " + label);

		try
		{
			auto result = action();
			session.Commit();
			session.Seal();
			return result;
		}
		catch (...)
		{
			session.Cancel(); // All of a call or nothing of it.
			throw;
		}
	}

	std::vector<std::string> Editor::RunCommand(const std::string& line, bool& ok)
	{
		std::cout << "> " << line << '\n';
		Engine::RuntimeConsole* console = engine.GetConsole();

		if (!console)
		{
			ok = false;
			return { "There is no console yet." };
		}

		// It catches what the command prints; only its answer is of interest here.
		console->Clear();
		ok = console->Execute(line);
		std::vector<std::string> answer(console->GetLines().begin(), console->GetLines().end());

		if (!answer.empty() && answer.front().starts_with("> "))
		{
			answer.erase(answer.begin());
		}

		for (const std::string& text : answer)
		{
			(ok ? std::cout : std::cerr) << text << '\n';
		}

		return answer;
	}

	Json Editor::BuildAnswer() const
	{
		Json json = Json::MakeObject();
		json["ok"] = buildResult && buildResult->Ok;
		json["cancelled"] = buildResult && buildResult->Cancelled;
		json["seconds"] = buildResult ? buildResult->Seconds : 0.0;
		json["moduleInUse"] = module;

		if (buildResult && !buildResult->Problem.empty())
		{
			json["problem"] = buildResult->Problem;
		}

		Json messages = Json::MakeArray();

		for (const GameBuild::Line& line : buildLines)
		{
			if (line.Kind != OutputKind::Info && messages.Size() < 60)
			{
				messages.Push(Json(line.Text));
			}
		}

		json["messages"] = std::move(messages);

		if (buildsAssets)
		{
			// What the baker says of each file, without the compiler's steps before it.
			Json files = Json::MakeArray();

			for (const GameBuild::Line& line : buildLines)
			{
				if (line.Kind == OutputKind::Info && !line.Text.starts_with("[") && !line.Text.starts_with("-- ") && files.Size() < 500)
				{
					files.Push(Json(line.Text));
				}
			}

			json["output"] = std::move(files);
		}

		return json;
	}

	void Editor::Screenshot(const Json& arguments, std::function<void(Json)> reply, std::function<void(std::string)> fail)
	{
		ToolNeeds(false);
		const bool window = arguments["what"].AsString("scene") == "window";

		if (!window && !sceneVisible)
		{
			throw ToolError("The Scene panel is not to be seen. Ask for \"what\": \"window\", or show it with editor_view.");
		}

		if (shooting)
		{
			throw ToolError("Another screenshot is being taken.");
		}

		const auto before = view;
		const bool moved = arguments.Contains("from") || arguments.Contains("at");

		if (moved)
		{
			if (playing && !freeCamera)
			{
				throw ToolError("While the game plays its own camera shows the picture: leave out from and at.");
			}

			const auto from = arguments.Contains("from") ? ReadNumbers(arguments["from"], 3, 3, "from")
														 : std::array<float, 4>{ view.Position.x, view.Position.y, view.Position.z, 0 };
			const auto at = ReadNumbers(arguments["at"], 3, 3, "at");
			view = LookFrom({ from[0], from[1], from[2] }, { at[0], at[1], at[2] });
			viewTarget.reset();
		}

		struct Shot
		{
			std::filesystem::path File;
			int Frames = 6; // What was changed just now is drawn, and new meshes have arrived.
			bool Asked = false;
			bool Converting = false;
			std::chrono::steady_clock::time_point Until = std::chrono::steady_clock::now() + std::chrono::seconds(20);
			std::atomic<bool> Done = false;
			std::uint32_t Width = 0;
			std::uint32_t Height = 0;
			std::vector<std::uint8_t> Png;
		};

		shooting = true;
		auto shot = std::make_shared<Shot>();
		static int number = 0;
		shot->File = settingsFile.parent_path() / ("AgentShot" + std::to_string(++number) + ".ppm");
		std::error_code code;
		std::filesystem::remove(shot->File, code);
		const auto most = static_cast<std::uint32_t>(std::clamp<std::int64_t>(arguments["maxWidth"].AsInt(1280), 64, 3840));
		agentWaits.push_back(
			[this, shot, window, before, moved, reply, fail, most]
			{
				if (shot->Frames-- > 0)
				{
					return false;
				}

				const auto finish = [&]
				{
					shooting = false;
					std::error_code ignored;
					std::filesystem::remove(shot->File, ignored);
					return true;
				};

				if (!shot->Asked)
				{
					shot->Asked = engine.RequestCapture(shot->File, !window);

					if (!shot->Asked)
					{
						fail("There is no renderer to take a picture of.");
						return finish();
					}

					return false;
				}

				if (shot->Done.load(std::memory_order_acquire))
				{
					if (shot->Png.empty())
					{
						fail("The picture could not be converted.");
						return finish();
					}

					Json json = Json::MakeObject();
					json["width"] = Json(shot->Width);
					json["height"] = Json(shot->Height);
					json["$content"] = Json::MakeArray();
					json["$content"].Push(Swim::Tooling::ImageContent(shot->Png));
					reply(std::move(json));
					return finish();
				}

				Swim::Tooling::Image image;

				if (!shot->Converting && ReadPpm(shot->File, image))
				{
					if (moved)
					{
						view = before;
					}

					shot->Converting = true;
					engine.GetJobSystem()->ScheduleBlocking(
						[shot, image = std::move(image), most]() mutable
						{
							if (image.Width > most)
							{
								const std::uint32_t height = std::max(1u, image.Height * most / image.Width);
								image = Swim::Tooling::TileImages(std::span(&image, 1), most, height, 1, 0);
							}

							shot->Width = image.Width;
							shot->Height = image.Height;
							shot->Png = Swim::Tooling::EncodePng(image);
							shot->Done.store(true, std::memory_order_release);
						});
				}

				if (std::chrono::steady_clock::now() > shot->Until && !shot->Converting)
				{
					if (moved)
					{
						view = before;
					}

					fail("No picture came. Is the window minimised?");
					return finish();
				}

				return false;
			});
	}

	// --- The tools --------------------------------------------------------------------

	void Editor::RegisterTools()
	{
		auto& server = *agentServer;
		const auto add = [&server](const char* name, const char* description, Json schema, std::function<Json(const Json&)> handler)
		{
			server.Register({ name, description, std::move(schema), std::move(handler), {} });
		};
		const auto ids = []
		{
			return Schema::ArrayOf(Any("An id, or a name that only one entity has."), "Which entities.");
		};
		const auto done = []
		{
			Json json = Json::MakeObject();
			json["ok"] = true;
			return json;
		};
		const auto saved = [this](const Json& arguments)
		{
			if (project && HasUnsaved() && !arguments["discardChanges"].AsBool())
			{
				throw ToolError("The open scene has changes that are not saved. Call scene_save first, or pass discardChanges: true if they may be lost.");
			}
		};
		const auto idList = [](const EntityIds& list)
		{
			Json json = Json::MakeObject();
			json["ids"] = Json::MakeArray();

			for (const std::uint64_t id : list)
			{
				json["ids"].Push(Json(id));
			}

			return json;
		};

		// --- The editor and its project

		add("editor_state", "What is open: project, scene, unsaved changes, selection, play state, undo steps, the last build.", {},
			[this](const Json&)
			{
				Json json = Json::MakeObject();
				json["project"] = project ? Json(project->Name) : Json();

				if (!project)
				{
					return json;
				}

				json["folder"] = PathToUtf8(project->GetFolder());
				json["scene"] = scenePath;
				json["startScene"] = project->StartupScene;
				json["unsavedChanges"] = HasUnsaved();
				json["shownAsset"] = shownAsset;
				json["entities"] = Json(static_cast<std::uint64_t>(session.GetDocument().GetCount()));
				json["playing"] = playing;
				json["paused"] = IsHeld();
				json["viewMode"] = std::string(ToString(modes.Get()));
				json["selection"] = Json::MakeArray();

				json["selected"] = Json(static_cast<std::uint64_t>(selection.size()));

				for (std::size_t i = 0; i < selection.size() && i < 50; ++i)
				{
					const std::uint64_t id = selection[i];
					json["selection"].Push(ToolEntityJson(*session.GetDocument().Find(id), false));
				}

				json["selectedAsset"] = selectedAsset;
				json["gameCode"]["name"] = project->Module;
				json["gameCode"]["loaded"] = !module.empty();
				json["gameCode"]["building"] = build.IsRunning();
				json["gameCode"]["off"] = codeOff; // Until the person at the editor trusts the folder.
				json["errorsInConsole"] = Json(log.GetCount(LogLevel::Error));
				json["renderer"] = std::string(Engine::ToString(engine.GetGraphicsBackend()));
				json["framesPerSecond"] = engine.GetFPS();
				json["frameMs"] = engineDelta * 1000.0;
				json["worstFrameMs"] = std::exchange(worstDelta, 0.0) * 1000.0; // Since the last call.
				json["reading"] = Json(static_cast<std::uint64_t>(content.GetPendingCount()));
				json["exporting"] = exporter.IsRunning() || exportWaits;
				json["playingScene"] = playing ? Json(playedPath.empty() ? scenePath : playedPath) : Json();
				json["camera"]["position"] = ToPlainJson(Engine::Value::MakeVec3(view.Position.x, view.Position.y, view.Position.z));
				json["camera"]["yaw"] = view.Yaw;
				json["camera"]["pitch"] = view.Pitch;
				return json;
			});
		add("project_list", "Projects opened before and those that come with the engine.", {},
			[this](const Json&)
			{
				FindSampleProjects();
				Json json = Json::MakeObject();
				json["projects"] = Json::MakeArray();

				for (const auto* list : { &settings.Recent, &launcherExtra })
				{
					for (const RecentProject& entry : *list)
					{
						Json item = Json::MakeObject();
						item["name"] = entry.Name;
						item["file"] = entry.File;
						json["projects"].Push(std::move(item));
					}
				}

				return json;
			});
		add("project_open", "Opens a project (its folder or .swimproject file) in place of the open one, and builds its C++ if that was never done.",
			Schema::Object({ { "path", Schema::String("Folder or file.") }, { "discardChanges", Schema::Boolean("Lose unsaved changes.") } }, { "path" }),
			[this, saved, done](const Json& a)
			{
				saved(a);

				if (!OpenProject(PathFromUtf8(a["path"].AsString())))
				{
					const std::string why = dialogText;
					CloseDialog();
					throw ToolError(why);
				}

				FinishOpening(true);

				if (!openProblem.empty())
				{
					CloseDialog();
					throw ToolError("The project is open with a new scene, for " + openProblem);
				}

				return done();
			});
		add("project_create", "Makes a project with a first scene and C++ to start from, and opens it.",
			Schema::Object({ { "folder", Schema::String("The folder the project's own folder is made in.") }, { "name", Schema::String("Letters, digits, spaces, - and _.") },
							   { "discardChanges", Schema::Boolean("Lose unsaved changes.") } },
				{ "folder", "name" }),
			[this, saved](const Json& a)
			{
				saved(a);
				const std::string name = a["name"].AsString();

				if (!Engine::IsUsableName(name) || a["folder"].AsString().empty())
				{
					throw ToolError("The name may have letters, digits, spaces, - and _, and folder must be given.");
				}

				const auto target = PathFromUtf8(a["folder"].AsString()) / PathFromUtf8(name);
				std::string error;

				if (!CreateProject(target, name, error) || !OpenProject(target))
				{
					throw ToolError(error.empty() ? "The project could not be opened." : error);
				}

				FinishOpening(true);

				Json json = Json::MakeObject();
				json["folder"] = PathToUtf8(target);
				json["note"] = "Its C++ is being built in the background.";
				return json;
			});
		add("project_close", "Closes the project and shows the launcher.", Schema::Object({ { "discardChanges", Schema::Boolean("Lose unsaved changes.") } }),
			[this, saved, done](const Json& a)
			{
				ToolNeeds(false);
				saved(a);
				CloseProject();
				return done();
			});
		add("project_settings", "Changes the project's name, the scene a packaged game starts with and what an export takes along. Answers with what they are.",
			Schema::Object({ { "name", Schema::String("New name.") }, { "startScene", Schema::String("Such as Scenes/Main.swimscene.") },
				{ "company", Schema::String("An exported game keeps its settings in a folder of this name.") },
				{ "alwaysExport", Schema::ArrayOf(Schema::String("A path under Assets, such as Sounds."), "Files and folders an export takes along although no scene uses them.") },
				{ "engineAssets", Schema::ArrayOf(Schema::String("Such as Textures/Surfaces."), "Folders of the engine's own Assets the game code reads; an export takes them along.") },
				{ "startupFilm", Schema::String("A film while an exported game loads: a file under Assets, or the engine's Intro/SwimEngine.mp4; empty for none.") },
				{ "exportUpscaling", Schema::Boolean("An export takes the files of DLSS and frame generation along (116 MB).") },
				{ "olderSettingsFolder", Schema::String("Company/Program: where the game's settings were kept before it was a project. A player's first start takes over the variables below.") },
				{ "olderSettingsVariables", Schema::ArrayOf(Schema::String("How a variable's name begins."), "Which settings are taken over from there.") } }),
			[this](const Json& a)
			{
				ToolNeeds(false);
				std::error_code code;

				if (const Json* scenePathValue = a.Find("startScene"))
				{
					const auto file = project->Resolve(scenePathValue->AsString());

					if (file.empty() || !std::filesystem::is_regular_file(file, code))
					{
						throw ToolError("There is no scene " + scenePathValue->AsString() + ".");
					}

					project->StartupScene = scenePathValue->AsString();
				}

				if (const Json* name = a.Find("name"))
				{
					if (!Engine::IsUsableName(name->AsString()))
					{
						throw ToolError("The name may have letters, digits, spaces, - and _.");
					}

					project->Name = name->AsString();
					settings.Remember(PathToUtf8(project->GetFile()), project->Name);
				}

				std::string error;

				if (a.Contains("company"))
				{
					project->Company = a["company"].AsString();
				}

				if (const Json* folders = a.Find("engineAssets"))
				{
					project->EngineAssets.clear();

					for (const Json& path : folders->GetArray())
					{
						project->EngineAssets.push_back(path.AsString());
					}
				}

				if (a.Contains("startupFilm"))
				{
					project->StartupFilm = a["startupFilm"].AsString();
				}

				if (a.Contains("exportUpscaling"))
				{
					project->ExportUpscaling = a["exportUpscaling"].AsBool();
				}

				if (const Json* always = a.Find("alwaysExport"))
				{
					project->AlwaysExport.clear();

					for (const Json& path : always->GetArray())
					{
						const std::string text = path.AsString();
						project->AlwaysExport.push_back(text.starts_with("Assets/") ? text.substr(7) : text);
					}
				}

				if (a.Contains("olderSettingsFolder"))
				{
					project->OlderSettingsFolder = a["olderSettingsFolder"].AsString();
				}

				if (const Json* prefixes = a.Find("olderSettingsVariables"))
				{
					project->OlderSettingsVariables.clear();

					for (const Json& prefix : prefixes->GetArray())
					{
						project->OlderSettingsVariables.push_back(prefix.AsString());
					}
				}

				if (a.Size() > 0 && !project->Save(&error))
				{
					throw ToolError("The project file could not be written: " + error);
				}

				Json json = Json::MakeObject();
				json["name"] = project->Name;
				json["startScene"] = project->StartupScene;
				json["gameCode"] = project->Module;
				json["company"] = project->Company;
				json["alwaysExport"] = MakeList(project->AlwaysExport);
				json["engineAssets"] = MakeList(project->EngineAssets);
				json["startupFilm"] = project->StartupFilm;
				json["exportUpscaling"] = project->ExportUpscaling;
				json["olderSettingsFolder"] = project->OlderSettingsFolder;
				json["olderSettingsVariables"] = MakeList(project->OlderSettingsVariables);
				return json;
			});

		// --- Plugins

		const auto describePlugins = [this]
		{
			Json json = Json::MakeObject();
			json["plugins"] = Json::MakeArray();
			constexpr const char* states[] = { "off", "waiting", "building", "on", "failed" };

			for (const auto& entry : plugins.GetEntries())
			{
				Json item = Json::MakeObject();
				item["name"] = entry->Manifest.Name;
				item["description"] = entry->Manifest.Description;
				item["version"] = entry->Manifest.Version;
				item["folder"] = PathToUtf8(entry->Manifest.Folder);
				item["ofProject"] = entry->OfProject;
				item["state"] = states[static_cast<int>(entry->Now)];

				if (!entry->Problem.empty())
				{
					item["problem"] = entry->Problem;
				}

				json["plugins"].Push(std::move(item));
			}

			json["tools"] = Json::MakeArray();

			for (const auto* tool : plugins.GetAgentTools())
			{
				Json item = Json::MakeObject();
				item["name"] = tool->Name;
				item["description"] = tool->Description;
				item["inputSchema"] = tool->InputSchema;
				json["tools"].Push(std::move(item));
			}

			return json;
		};
		const auto needPlugin = [this](const Json& a) -> Plugins::Entry&
		{
			ToolNeeds(false);
			plugins.ProjectOpened(); // Also one whose files were just written.
			Plugins::Entry* entry = plugins.Find(a["name"].AsString());

			if (!entry)
			{
				throw ToolError("There is no plugin of that name. plugin_list shows them.");
			}

			if (entry->OfProject && codeOff)
			{
				throw ToolError("The code of this project is off until the person at the editor says that its folder is trusted. An agent cannot do that.");
			}

			return *entry;
		};
		const auto waitForPlugin = [this, describePlugins](const std::string& name, std::function<void(Json)> reply, std::function<void(std::string)> fail)
		{
			agentWaits.push_back(
				[this, describePlugins, name, reply, fail]
				{
					const Plugins::Entry* entry = project ? plugins.Find(name) : nullptr;

					if (entry && plugins.IsBusy())
					{
						return false;
					}

					if (!entry || !entry->Problem.empty())
					{
						fail(entry ? name + ": " + entry->Problem + " console_read has the details." : "The project was closed meanwhile.");
						return true;
					}

					reply(describePlugins());
					return true;
				});
		};
		add("plugin_list", "The editor plugins of this project and those for every project: state, problems, and the tools they add. A tool that is not in your own list "
						   "yet is called with plugin_call.",
			{},
			[this, describePlugins](const Json&)
			{
				ToolNeeds(false);
				plugins.ProjectOpened();
				return describePlugins();
			});
		add("plugin_call", "Calls a tool of a plugin (plugin_list) that was loaded after you connected.",
			Schema::Object({ { "tool", Schema::String("Its name.") }, { "arguments", Any("An object, as its inputSchema says.") } }, { "tool" }),
			[this](const Json& a)
			{
				for (const auto* tool : plugins.GetAgentTools())
				{
					if (tool->Name == a["tool"].AsString())
					{
						if (!tool->Handler)
						{
							throw ToolError("It answers later, which plugin_call cannot wait for: connect again and call it directly.");
						}

						const auto handler = tool->Handler;
						return handler(a["arguments"].IsObject() ? a["arguments"] : Json::MakeObject());
					}
				}

				throw ToolError("No plugin that is on has that tool.");
			});
		server.Register({ "plugin_switch", "Switches a plugin on (building it when needed) or off. Answers when it is done.",
			Schema::Object({ { "name", Schema::String("Of the plugin.") }, { "on", Schema::Boolean("On or off.") } }, { "name", "on" }), {},
			[this, needPlugin, waitForPlugin](const Json& a, std::function<void(Json)> reply, std::function<void(std::string)> fail)
			{
				const std::string name = needPlugin(a).Manifest.Name;
				plugins.Switch(name, a["on"].AsBool(true));
				waitForPlugin(name, reply, fail);
			} });
		server.Register({ "plugin_reload", "Builds a plugin anew and takes it over, after its source was changed. Answers when it is done, with an error when it does not build.",
			Schema::Object({ { "name", Schema::String("Of the plugin.") } }, { "name" }), {},
			[this, needPlugin, waitForPlugin](const Json& a, std::function<void(Json)> reply, std::function<void(std::string)> fail)
			{
				const std::string name = needPlugin(a).Manifest.Name;
				plugins.Switch(name, true);
				plugins.Reload(name);
				waitForPlugin(name, reply, fail);
			} });
		server.Register({ "plugin_create", "Makes a plugin that builds: a panel, a menu entry and an agent tool to start from, in Plugins/<name> of the project (or of the "
										   "engine: for every project). Then change its Source and call plugin_reload.",
			Schema::Object({ { "name", Schema::String("A C++ name.") }, { "forAllProjects", Schema::Boolean("false by default.") } }, { "name" }), {},
			[this, waitForPlugin](const Json& a, std::function<void(Json)> reply, std::function<void(std::string)> fail)
			{
				ToolNeeds(false);
				std::string error;

				if (!plugins.Create(a["name"].AsString(), !a["forAllProjects"].AsBool(false), error))
				{
					throw ToolError(error);
				}

				waitForPlugin(a["name"].AsString(), reply, fail);
			} });

		add("project_add_code", "Gives a project without C++ a CMakeLists.txt and a first behaviour, and builds it.", {},
			[this, done](const Json&)
			{
				ToolNeeds(false);

				if (!project->Module.empty())
				{
					throw ToolError("It has C++ already: " + project->Module + ".");
				}

				if (!AddGameCode())
				{
					throw ToolError(status);
				}

				return done();
			});

		// --- Scenes

		add("scene_list", "The project's scene files.", {},
			[this](const Json&)
			{
				ToolNeeds(false);
				ScanAssets();
				std::vector<std::string> scenes;
				CollectAssets(Engine::SceneExtension, scenes);
				Json json = Json::MakeObject();
				json["scenes"] = MakeList(scenes);
				return json;
			});
		add("scene_open", "Opens a scene file of the project, or a new empty scene.",
			Schema::Object({ { "path", Schema::String("Such as Scenes/Main.swimscene; leave out for a new scene.") },
				{ "discardChanges", Schema::Boolean("Lose unsaved changes.") } }),
			[this, saved, done](const Json& a)
			{
				ToolNeeds(false);
				const std::string path = a["path"].AsString();

				if (!path.ends_with(Engine::PrefabExtension))
				{
					saved(a); // A prefab opens over the scene, which waits as it is.
				}

				if (!path.empty() && project->Resolve(path).empty())
				{
					throw ToolError(path + " is not in the project.");
				}

				OpenScene(path);
				FinishOpening(true); // The agent waits anyway.

				if (!openProblem.empty())
				{
					CloseDialog();
					throw ToolError(openProblem);
				}

				return done();
			});
		add("asset_open", "Shows one file by itself over the open scene, which waits below with its unsaved changes: a prefab (to edit it), or a material, model, picture or sound.",
			Schema::Object({ { "path", Schema::String("Such as Assets/Ui/Pause.swimprefab.") } }, { "path" }),
			[this, done](const Json& a)
			{
				ToolNeeds(false);
				const std::string path = a["path"].AsString();
				std::error_code code;

				if (!path.starts_with("Assets/") || !HasStage(PathToUtf8(PathFromUtf8(path).extension())) || project->Resolve(path).empty() ||
					!std::filesystem::exists(project->Resolve(path), code))
				{
					throw ToolError("There is no prefab, material, model, picture, sound or animation " + path + ".");
				}

				if (session.IsDirty() && (!shownAsset.empty() || !session.GetAssets().empty()))
				{
					throw ToolError("There are changed materials that are not saved. Call scene_save first.");
				}

				OpenStage(path);
				FinishOpening(true);

				if (!openProblem.empty())
				{
					CloseDialog();
					throw ToolError(openProblem);
				}

				return done();
			});
		add("asset_close", "Back from a prefab or asset to what was open before.",
			Schema::Object({ { "discardChanges", Schema::Boolean("Lose unsaved changes of the prefab or asset.") } }),
			[this, done](const Json& a)
			{
				ToolNeeds(false);

				if (stages.empty())
				{
					throw ToolError("No prefab or asset is open.");
				}

				if (session.IsDirty() && !a["discardChanges"].AsBool())
				{
					throw ToolError("It has changes that are not saved. Call scene_save first, or pass discardChanges: true.");
				}

				LeaveStage();
				return done();
			});
		add("scene_save", "Writes the scene and every changed material to disk.",
			Schema::Object({ { "path", Schema::String("Save under this name, such as Scenes/Level 2.swimscene. Needed for a scene that was never saved.") },
				{ "overwrite", Schema::Boolean("Replace another scene that has this name.") } }),
			[this, done](const Json& a)
			{
				ToolNeeds(false);
				const std::string path = a["path"].AsString(scenePath);

				if (!shownAsset.empty())
				{
					if (!SaveShownAsset())
					{
						throw ToolError(status);
					}

					return done();
				}

				if (path.empty())
				{
					throw ToolError("This scene was never saved: give a path such as Scenes/Main.swimscene.");
				}

				const std::string stem = PathToUtf8(PathFromUtf8(path).stem());
				std::error_code code;

				if (project->Resolve(path).empty() || (path != scenePath && (!path.ends_with(Engine::SceneExtension) || !Engine::IsUsableName(stem))))
				{
					throw ToolError("A scene's path looks like Scenes/Main.swimscene.");
				}

				if (path != scenePath && std::filesystem::exists(project->Resolve(path), code) && !a["overwrite"].AsBool())
				{
					throw ToolError(path + " exists. Pass overwrite: true to replace it.");
				}

				if (!SaveTo(path))
				{
					const std::string why = dialogText;
					CloseDialog();
					throw ToolError(why);
				}

				return done();
			});
		add("scene_get", "Entities of the open scene, parents before what is under them.",
			Schema::Object({ { "root", Any("Only this entity (id or name) and what is under it.") },
				{ "name", Schema::String("Only those with this in their name.") }, { "component", Schema::String("Only those with this component.") },
				{ "tag", Schema::String("Only those with this tag.") },
				{ "fields", Schema::Boolean("With every field of every component. Default: names of components and the position.") },
				{ "offset", Schema::Integer("Skip that many.") }, { "limit", Schema::Integer("At most that many, 200 by default.") } }),
			[this](const Json& a)
			{
				ToolNeeds(false);
				const auto& document = session.GetDocument();
				EntityIds all;

				if (a.Contains("root"))
				{
					all = document.GetSubtree(ToolEntity(a["root"]));
				}
				else
				{
					for (const std::uint64_t root : document.GetChildren(0))
					{
						const auto under = document.GetSubtree(root);
						all.insert(all.end(), under.begin(), under.end());
					}
				}

				std::erase_if(all,
					[&](std::uint64_t id)
					{
						const EntityRecord& record = *document.Find(id);
						return (a.Contains("name") && !Matches(record.Name, a["name"].AsString())) ||
							(a.Contains("component") && !record.Find(a["component"].AsString())) ||
							(a.Contains("tag") && std::find(record.Tags.begin(), record.Tags.end(), a["tag"].AsString()) == record.Tags.end());
					});
				const auto offset = static_cast<std::size_t>(std::max<std::int64_t>(a["offset"].AsInt(), 0));
				const auto limit = static_cast<std::size_t>(std::clamp<std::int64_t>(a["limit"].AsInt(200), 1, 20000));
				Json json = Json::MakeObject();
				json["scene"] = scenePath;
				json["found"] = Json(static_cast<std::uint64_t>(all.size()));
				json["entities"] = Json::MakeArray();

				for (std::size_t i = offset; i < all.size() && i < offset + limit; ++i)
				{
					json["entities"].Push(ToolEntityJson(*document.Find(all[i]), a["fields"].AsBool()));
				}

				if (!a.Contains("root"))
				{
					Json world = Json::MakeObject();

					for (const Engine::ComponentRecord& component : document.Settings.Components)
					{
						world[component.Type] = ToPlainJson(component.Fields);
					}

					json["settings"] = std::move(world);
				}

				return json;
			});
		add("scene_settings", "Changes the scene's own settings (sky, exposure, streaming). One undo step.",
			Schema::Object({ { "settings", Any("{ \"Sky\": { ... }, \"Look\": { ... } }: only the fields to change. types_list shows them as scene settings.") },
				{ "cellSize", Schema::Number("Edge of a streaming cell in metres; 0 loads the scene whole.") } }),
			[this, done](const Json& a)
			{
				ToolNeeds(true);
				return ToolEdit("Change the scene's settings",
					[&]
					{
						EntityRecord record = session.GetDocument().Settings;

						for (const auto& [name, fields] : a["settings"].GetObject())
						{
							const Engine::TypeDesc* type = types.Find(name);

							if (!type || type->Kind != TypeCategory::SceneSetting)
							{
								throw ToolError("There is no scene setting " + name + ".");
							}

							if (!record.Find(name))
							{
								record.Components.push_back(MakeComponent(*type));
							}

							ApplyPlainJson(*type, record.Find(name)->Fields, fields, {});
						}

						session.Put(std::move(record));

						if (const Json* size = a.Find("cellSize"))
						{
							session.SetInfo({ session.GetDocument().Name, std::max(0.0f, size->AsFloat()) });
						}

						return done();
					});
			});

		// --- Types and entities

		add("types_list", "Components, behaviours, scene settings, asset kinds and data assets there are, the game's own C++ among them. With a name: that type's fields.",
			Schema::Object({ { "name", Schema::String("One type, with its fields, defaults and limits.") } }),
			[this](const Json& a)
			{
				Json json = Json::MakeObject();

				if (a.Contains("name"))
				{
					const Engine::TypeDesc* type = types.Find(a["name"].AsString());

					if (!type)
					{
						throw ToolError("There is no type " + a["name"].AsString() + ".");
					}

					return DescribeType(*type, true);
				}

				json["types"] = Json::MakeArray();

				for (const auto& type : types.GetTypes())
				{
					json["types"].Push(DescribeType(*type, false));
				}

				return json;
			});
		add("entity_create", "Makes entities, all in one undo step. Answers with their ids in the same order.",
			Schema::Object({ { "entities", Schema::ArrayOf(EntitySchema(true), "What to make. A parent may be one from earlier in the list, by name.") },
							   { "select", Schema::Boolean("Select them in the editor.") } },
				{ "entities" }),
			[this, idList](const Json& a)
			{
				ToolNeeds(true);
				const auto& items = a["entities"].GetArray();

				if (items.empty())
				{
					throw ToolError("entities is empty.");
				}

				const EntityIds made = ToolEdit("Create " + (items.size() == 1 ? items[0]["name"].AsString("an entity") : std::to_string(items.size()) + " entities"),
					[&]
					{
						EntityIds list;

						for (const Json& item : items)
						{
							EntityRecord record = MakeEntity("Entity");
							ToolApply(record, item);
							const bool under = item.Contains("parent") && !item["parent"].IsNull();
							list.push_back(AddEntity(session, std::move(record), under ? ToolEntity(item["parent"]) : 0));
						}

						return list;
					});

				if (a["select"].AsBool())
				{
					Select(made);
				}

				return idList(made);
			});
		add("entity_update", "Changes entities, all in one undo step: only what is given.",
			Schema::Object({ { "entities", Schema::ArrayOf(EntitySchema(false), "What to change.") } }, { "entities" }),
			[this, idList](const Json& a)
			{
				ToolNeeds(true);
				const auto& items = a["entities"].GetArray();

				if (items.empty())
				{
					throw ToolError("entities is empty.");
				}

				return idList(ToolEdit("Change " +
						(items.size() == 1 ? session.GetDocument().Find(ToolEntity(items[0]["id"]))->Name : std::to_string(items.size()) + " entities"),
					[&]
					{
						EntityIds list;

						for (const Json& item : items)
						{
							const std::uint64_t id = ToolEntity(item["id"]);

							if (item.Contains("parent"))
							{
								const std::uint64_t parent = item["parent"].IsNull() ? 0 : ToolEntity(item["parent"]);

								if (parent != session.GetDocument().Find(id)->Parent && !ReparentEntities(session, std::span(&id, 1), parent))
								{
									throw ToolError("An entity cannot lie under itself.");
								}
							}

							EntityRecord record = *session.GetDocument().Find(id);
							ToolApply(record, item);
							session.Put(std::move(record));
							list.push_back(id);
						}

						return list;
					}));
			});
		add("entity_delete", "Deletes entities with everything under them. One undo step.", Schema::Object({ { "ids", ids() } }, { "ids" }),
			[this, done](const Json& a)
			{
				ToolNeeds(true);
				const EntityIds list = ToolEntities(a["ids"]);
				return ToolEdit("Delete " + (list.size() == 1 ? session.GetDocument().Find(list[0])->Name : std::to_string(list.size()) + " entities"),
					[&]
					{
						DeleteEntities(session, list);
						return done();
					});
			});
		add("entity_duplicate", "Copies entities with everything under them. One undo step; answers with the copies' ids.",
			Schema::Object({ { "ids", ids() } }, { "ids" }),
			[this, idList](const Json& a)
			{
				ToolNeeds(true);
				const EntityIds list = ToolEntities(a["ids"]);
				return idList(ToolEdit("Duplicate " + std::to_string(list.size()),
					[&]
					{
						return DuplicateEntities(session, list);
					}));
			});

		// --- Splines

		add("spline_get", "The points of an entity's Spline: roads, rivers, race courses. Points are counted from 0, in the entity's own space.",
			Schema::Object({ { "id", Any("The entity: its id or name.") },
							   { "spacing", Schema::Number("Also the finished line, a sample every so many metres (world space).") } },
				{ "id" }),
			[this](const Json& a)
			{
				ToolNeeds(false);
				const std::uint64_t id = ToolEntity(a["id"]);
				const Curve* curve = GetCurve(id);

				if (!curve)
				{
					throw ToolError("The entity has no Spline.");
				}

				const Engine::Spline& spline = curve->Source;
				Json json = Json::MakeObject();
				constexpr const char* shapes[] = { "Corners", "Smooth", "Handles" };
				json["shape"] = Json(shapes[static_cast<std::size_t>(spline.Shape)]);
				json["closed"] = Json(spline.Closed);
				json["length"] = Json(curve->Line.GetLength());
				json["points"] = Json::MakeArray();
				const auto vector = [](const glm::vec3& v)
				{
					return ToPlainJson(Engine::Value::MakeVec3(v.x, v.y, v.z));
				};

				for (std::size_t i = 0; i < spline.Points.size(); ++i)
				{
					Json point = Json::MakeObject();
					point["position"] = vector(spline.Points[i]);
					point["width"] = Json(GetSplineWidth(id, i));
					point["bank"] = Json(spline.GetBank(i));
					point["metres"] = Json(curve->Line.ToDistance(static_cast<float>(i)));

					if (spline.Shape == Engine::SplineShape::Corners)
					{
						point["radius"] = Json(spline.GetRadius(i));
					}
					else if (spline.Shape == Engine::SplineShape::Handles)
					{
						point["in"] = vector(spline.GetIn(i));
						point["out"] = vector(spline.GetOut(i));
					}

					json["points"].Push(std::move(point));
				}

				if (a.Contains("spacing"))
				{
					const float spacing = std::max(a["spacing"].AsFloat(10.0f), curve->Line.GetLength() / 2000.0f + 0.01f);
					json["samples"] = Json::MakeArray();

					for (float distance = 0.0f; distance < curve->Line.GetLength(); distance += spacing)
					{
						json["samples"].Push(vector(curve->Line.At(distance).Position));
					}
				}

				return json;
			});
		add("spline_edit",
			"Changes the points of a Spline, all in one undo step. The edits happen in order, so numbers count after the ones before. "
			"insert puts a point on the line behind point `after` (`part` of the way to the next, 0.5 by default), or at `position`; "
			"set changes points; move adds to positions; remove deletes; ground puts points on what is under them; reverse turns the line round.",
			Schema::Object({ { "id", Any("The entity: its id or name.") },
							   { "edits",
								   Schema::ArrayOf(Schema::Object({ { "do", Schema::Enum({ "insert", "set", "move", "remove", "ground", "reverse" }, "What to do.") },
														   { "points", Schema::ArrayOf(Schema::Integer("Counted from 0."), "Which ones: set, move, remove, ground (none: all).") },
														   { "after", Schema::Integer("insert: the point before the new one.") }, { "part", Schema::Number("insert: 0 to 1.") },
														   { "position", Schema::Vector(3, "insert and set: in the entity's space.") },
														   { "by", Schema::Vector(3, "move: metres.") },
														   { "radius", Schema::Number("Of the rounding (shape Corners).") },
														   { "width", Schema::Number("Edge to edge; 0: as the whole line.") },
														   { "bank", Schema::Number("Degrees, the right side down.") }, { "in", Schema::Vector(3, "Handle back (shape Handles).") },
														   { "out", Schema::Vector(3, "Handle on.") } },
													   { "do" }),
									   "In order.") } },
				{ "id", "edits" }),
			[this](const Json& a)
			{
				ToolNeeds(true);
				const std::uint64_t id = ToolEntity(a["id"]);
				const Curve* curve = GetCurve(id);

				if (!curve)
				{
					throw ToolError("The entity has no Spline.");
				}

				Engine::Spline spline = curve->Source;
				const glm::mat4 world = curve->World;
				PointIds touched;

				for (const Json& edit : a["edits"].GetArray())
				{
					const std::string what = edit["do"].AsString();
					PointIds points;

					for (const Json& point : edit["points"].GetArray())
					{
						const std::int64_t number = point.AsInt(-1);

						if (number < 0 || static_cast<std::size_t>(number) >= spline.Points.size())
						{
							throw ToolError("There is no point " + std::to_string(number) + ": the line has " + std::to_string(spline.Points.size()) + ".");
						}

						points.push_back(static_cast<std::size_t>(number));
					}

					const auto vector = [&](const char* key)
					{
						const auto numbers = ReadNumbers(edit[key], 3, 3, key);
						return glm::vec3(numbers[0], numbers[1], numbers[2]);
					};

					if (what == "insert")
					{
						const std::int64_t after = edit["after"].AsInt(static_cast<std::int64_t>(spline.Points.size()) - 1);

						if (after < -1 || after >= static_cast<std::int64_t>(spline.Points.size()))
						{
							throw ToolError("There is no point " + std::to_string(after) + ".");
						}

						points = { spline.Insert(after < 0 ? spline.GetSegmentCount() : static_cast<std::size_t>(after), edit["part"].AsFloat(0.5f)) };
					}
					else if (what == "remove")
					{
						if (points.empty())
						{
							throw ToolError("remove needs points.");
						}

						RemovePoints(spline, points);
						touched.clear();
						continue;
					}
					else if (what == "reverse")
					{
						spline.Reverse();
						touched.clear();
						continue;
					}

					for (std::size_t i = 0; points.empty() && i < spline.Points.size(); ++i)
					{
						points.push_back(i);
					}

					if (what == "move")
					{
						MovePoints(spline, points, vector("by"));
					}
					else if (what == "ground")
					{
						GroundPoints(spline, points, world, id);
					}
					else if (what == "insert" || what == "set")
					{
						for (const std::size_t point : points)
						{
							spline.Points[point] = edit.Contains("position") ? vector("position") : spline.Points[point];

							if (edit.Contains("in"))
							{
								SetHandle(spline, point, false, vector("in"), false);
							}

							if (edit.Contains("out"))
							{
								SetHandle(spline, point, true, vector("out"), false);
							}
						}

						if (edit.Contains("radius"))
						{
							SetRadii(spline, points, edit["radius"].AsFloat(0.0f));
						}

						if (edit.Contains("width"))
						{
							SetWidths(spline, points, edit["width"].AsFloat(0.0f));
						}

						if (edit.Contains("bank"))
						{
							SetBanks(spline, points, edit["bank"].AsFloat(0.0f));
						}
					}
					else
					{
						throw ToolError("There is no edit called " + what + ".");
					}

					touched = points;
				}

				ToolEdit("Change points of " + session.GetDocument().Find(id)->Name,
					[&]
					{
						PutSpline(session, types, id, spline, "Change Points");
						return true;
					});

				if (selection == EntityIds{ id })
				{
					GetEditedSpline();
					SelectPoints(touched); // Whoever watches sees which.
				}

				Json json = Json::MakeObject();
				json["points"] = Json(static_cast<std::uint64_t>(spline.Points.size()));
				json["length"] = Json(GetCurve(id)->Line.GetLength());
				return json;
			});
		add("scene_problems", "What the game's own code finds wrong with the open scene (a race course that cannot be built, for example), and what it is still working on.",
			{},
			[this](const Json&)
			{
				ToolNeeds(false);
				Json json = Json::MakeObject();
				json["problems"] = Json::MakeArray();
				std::string busy;

				for (const auto& builder : builders)
				{
					for (const std::string& problem : builder->GetProblems())
					{
						json["problems"].Push(Json(problem));
					}

					busy = busy.empty() ? builder->GetStatus() : busy;
				}

				json["working"] = Json(busy);
				return json;
			});

		// --- Selection, history, view

		add("select", "Selects entities or one asset file for the person to see, or nothing.",
			Schema::Object({ { "ids", ids() }, { "asset", Schema::String("A file, such as Assets/Materials/Blue.swimmat.") },
				{ "look", Schema::Boolean("Move the view so that they are in it.") } }),
			[this, done](const Json& a)
			{
				ToolNeeds(false);

				if (a.Contains("asset"))
				{
					if (!FindAsset(a["asset"].AsString()))
					{
						throw ToolError("There is no file " + a["asset"].AsString() + ".");
					}

					SelectAsset(a["asset"].AsString());
					return done();
				}

				selection = a["ids"].GetArray().empty() ? EntityIds() : ToolEntities(a["ids"]);
				selectedAsset.clear();

				if (a["look"].AsBool())
				{
					FrameSelection();
				}

				return done();
			});
		add("history", "The undo history, or steps through it. Steps made by tools begin with \"Agent:\".",
			Schema::Object({ { "action", Schema::Enum({ "list", "undo", "redo" }, "list by default.") }, { "steps", Schema::Integer("How many, 1 by default.") } }),
			[this](const Json& a)
			{
				const std::string action = a["action"].AsString("list");
				ToolNeeds(action != "list" && !animation.IsOpen());

				for (std::int64_t i = std::clamp<std::int64_t>(a["steps"].AsInt(1), 0, 1000); action != "list" && i > 0; --i)
				{
					if (!(action == "undo" ? session.Undo() : session.Redo()))
					{
						break;
					}
				}

				Json json = Json::MakeObject();
				json["inEffect"] = Json(static_cast<std::uint64_t>(session.GetPosition()));
				json["steps"] = Json::MakeArray();
				const auto& steps = session.GetHistory();

				for (std::size_t i = steps.size() > 100 ? steps.size() - 100 : 0; i < steps.size(); ++i)
				{
					json["steps"].Push(Json((i < session.GetPosition() ? "" : "(undone) ") + steps[i].Label));
				}

				return json;
			});
		add("editor_view", "What the person sees: the camera of the scene view, grid, icons, snapping, panels.",
			Schema::Object({ { "from", Schema::Vector(3, "Put the view's camera here.") }, { "at", Schema::Vector(3, "Look at this place.") },
				{ "grid", Schema::Boolean("Show the grid.") }, { "icons", Schema::Boolean("Show icons for entities without a shape.") },
				{ "snap", Schema::Boolean("Snap to steps.") }, { "ground", Schema::Boolean("Points of splines follow the ground while they are dragged.") },
				{ "showPanel", Schema::Enum({ "Scene", "Entities", "Inspector", "Assets", "Console", "History", "Animation" }, "Bring it to the front.") },
				{ "closePanel", Schema::Enum({ "Entities", "Inspector", "Assets", "Console", "History", "Animation" }, "Close it.") },
				{ "resetLayout", Schema::Boolean("All panels where they were at first.") },
				{ "mode", Schema::Enum({ "Normal", "Maximized", "Full Screen" }, "How much room the picture has: a panel, the whole window under the toolbar, or the whole screen.") },
				{ "playMode", Schema::Enum({ "Normal", "Maximized", "Full Screen" }, "The mode Play starts in, kept in the person's settings. Normal: as it is.") } }),
			[this, done](const Json& a)
			{
				ToolNeeds(false);

				if (a.Contains("at"))
				{
					const auto at = ReadNumbers(a["at"], 3, 3, "at");
					const auto from = a.Contains("from") ? ReadNumbers(a["from"], 3, 3, "from")
														 : std::array<float, 4>{ view.Position.x, view.Position.y, view.Position.z, 0 };
					viewTarget = LookFrom({ from[0], from[1], from[2] }, { at[0], at[1], at[2] });
				}

				settings.ShowGrid = a["grid"].AsBool(settings.ShowGrid);
				settings.ShowIcons = a["icons"].AsBool(settings.ShowIcons);
				settings.SnapOn = a["snap"].AsBool(settings.SnapOn);
				settings.SnapGround = a["ground"].AsBool(settings.SnapGround);

				if (a["resetLayout"].AsBool())
				{
					settings.Layout = DockLayout::MakeDefault();
				}

				if (const std::string panel = a["showPanel"].AsString(); !panel.empty())
				{
					ShowPanel(panel);
				}

				if (const std::string panel = a["closePanel"].AsString(); !panel.empty() && panel != "Scene")
				{
					settings.Layout.Close(panel);
				}

				if (const auto wanted = ReadViewMode(a["playMode"].AsString()))
				{
					SetPlayView(*wanted);
				}

				if (const auto wanted = ReadViewMode(a["mode"].AsString()))
				{
					SetViewMode(*wanted);
				}

				Json json = done();
				json["mode"] = std::string(ToString(modes.Get()));
				json["playMode"] = std::string(ToString(settings.PlayView));
				return json;
			});
		animation.RegisterTools(add);
		server.Register({ "screenshot", "A picture of the scene view (or the game while it plays), or of the whole editor window.",
			Schema::Object({ { "what", Schema::Enum({ "scene", "window" }, "scene by default.") },
				{ "from", Schema::Vector(3, "Look from here, for this picture only.") }, { "at", Schema::Vector(3, "At this place.") },
				{ "maxWidth", Schema::Integer("Pixels, 1280 by default.") } }),
			{},
			[this](const Json& a, std::function<void(Json)> reply, std::function<void(std::string)> fail)
			{
				Screenshot(a, std::move(reply), std::move(fail));
			} });

		// --- Assets

		add("asset_list", "Files of the project: Assets, Scenes and Source.",
			Schema::Object({ { "folder", Schema::String("Only in here, such as Assets/Materials.") }, { "extension", Schema::String("Such as .glb or .swimmat.") } }),
			[this](const Json& a)
			{
				ToolNeeds(false);
				ScanAssets();
				Json json = Json::MakeObject();
				json["files"] = Json::MakeArray();
				const std::string folder = a["folder"].AsString();
				const auto visit = [&](const auto& self, const Asset& parent) -> void
				{
					for (const Asset& asset : parent.Children)
					{
						const bool inside = folder.empty() || asset.Path == folder || asset.Path.starts_with(folder + "/");

						if (!asset.IsFolder && inside && (!a.Contains("extension") || asset.Extension == a["extension"].AsString()) && json["files"].Size() < 5000)
						{
							json["files"].Push(Json(asset.Path));
						}

						self(self, asset);
					}
				};
				visit(visit, assets);
				return json;
			});
		server.Register({ "asset_preview", "A picture of an asset file by itself: a texture, a sound's wave, a material on a ball, a model or prefab (or a scene as it was seen last). "
											"Its answer also says the size in pixels or metres, or how long a sound is.",
			Schema::Object({ { "path", Schema::String("Such as Assets/Models/Car.glb.") }, { "size", Schema::Integer("Pixels, 512 by default, 1024 at most.") },
							   { "yaw", Schema::Number("Models and materials: degrees round it; 0 looks at its +Z side, the front of a glTF model. 35 by default.") },
							   { "pitch", Schema::Number("Degrees from above. 22 by default.") }, { "zoom", Schema::Number("1 by default.") } },
				{ "path" }),
			{},
			[this](const Json& a, std::function<void(Json)> reply, std::function<void(std::string)> fail)
			{
				ToolNeeds(false);
				ScanAssets();
				thumbnails.Ask(a, std::move(reply), std::move(fail));
			} });
		add("asset_import", "Copies a file from this computer into the project (models: .glb, .gltf; pictures: .png, .jpg).",
			Schema::Object({ { "file", Schema::String("Where it is now, a whole path.") }, { "folder", Schema::String("Assets by default.") } }, { "file" }),
			[this](const Json& a)
			{
				ToolNeeds(false);
				const std::string path = ImportFile(PathFromUtf8(a["file"].AsString()), a["folder"].AsString("Assets"));

				if (path.empty())
				{
					throw ToolError(status);
				}

				Json json = Json::MakeObject();
				json["path"] = path;
				return json;
			});
		add("asset_folder_create", "Makes a folder under Assets.", Schema::Object({ { "path", Schema::String("Such as Assets/Models.") } }, { "path" }),
			[this, done](const Json& a)
			{
				ToolNeeds(false);
				const auto folder = project->Resolve(a["path"].AsString());
				std::error_code code;

				if (folder.empty() || !a["path"].AsString().starts_with("Assets/") || (std::filesystem::create_directories(folder, code), code))
				{
					throw ToolError("The folder could not be made. Its path looks like Assets/Models.");
				}

				ScanAssets();
				return done();
			});
		add("asset_delete", "Moves a file to .swim/Trash in the project folder. Undo does not bring it back.",
			Schema::Object({ { "path", Schema::String("Such as Assets/Materials/Old.swimmat.") } }, { "path" }),
			[this, done](const Json& a)
			{
				ToolNeeds(true);

				if (!FindAsset(a["path"].AsString()))
				{
					throw ToolError("There is no file " + a["path"].AsString() + ".");
				}

				if (!TrashAsset(a["path"].AsString()))
				{
					throw ToolError(status);
				}

				return done();
			});
		add("asset_rename", "Renames or moves a file or folder under Assets (or a scene under Scenes). Scenes, prefabs and materials that use it are changed along. "
							"Undo does not take it back.",
			Schema::Object({ { "from", Schema::String("Such as Assets/Materials/Old.swimmat.") }, { "to", Schema::String("Such as Assets/Materials/New.swimmat.") } }, { "from", "to" }),
			[this, done](const Json& a)
			{
				ToolNeeds(true);
				ScanAssets();
				std::string error;

				if (!MoveProjectAsset(a["from"].AsString(), a["to"].AsString(), error))
				{
					throw ToolError(error);
				}

				return done();
			});

		// --- Prefabs

		add("prefab_create", "Makes a prefab file of an entity and everything under it; the entity becomes its first instance.",
			Schema::Object({ { "id", Any("Id or name.") }, { "path", Schema::String("Such as Assets/Prefabs/Lamp.swimprefab.") } }, { "id", "path" }),
			[this, done](const Json& a)
			{
				ToolNeeds(true);
				const std::uint64_t id = ToolEntity(a["id"]);
				const std::string path = a["path"].AsString();
				std::error_code code;

				if (!path.starts_with("Assets/") || !path.ends_with(Engine::PrefabExtension) || project->Resolve(path).empty())
				{
					throw ToolError("A prefab's path looks like Assets/Prefabs/Lamp.swimprefab.");
				}

				if (std::filesystem::exists(project->Resolve(path), code))
				{
					throw ToolError(path + " exists. prefab_edit with action \"apply\" changes a prefab from an instance.");
				}

				return ToolEdit("Create Prefab",
					[&]
					{
						std::string error;

						if (!CreatePrefab(session, prefabs, id, path.substr(7), &error))
						{
							throw ToolError(error);
						}

						ScanAssets();
						return done();
					});
			});
		add("prefab_place", "Puts instances of a prefab into the scene, all in one undo step. Answers with their ids.",
			Schema::Object({ { "path", Schema::String("Such as Assets/Prefabs/Lamp.swimprefab.") },
							   { "places", Schema::ArrayOf(Any("{ \"position\": [x,y,z], \"rotation\": [x,y,z], \"parent\": id, \"name\": \"...\" }, all of it optional."), "One instance for each.") } },
				{ "path", "places" }),
			[this, idList](const Json& a)
			{
				ToolNeeds(true);
				std::string path = a["path"].AsString();
				path = path.starts_with("Assets/") ? path.substr(7) : path;

				if (!prefabs.Get(path))
				{
					throw ToolError("There is no prefab Assets/" + path + ", or it cannot be read.");
				}

				if ("Assets/" + path == scenePath)
				{
					throw ToolError("A prefab cannot be put into itself.");
				}

				return idList(ToolEdit("Place " + path,
					[&]
					{
						EntityIds made;

						for (const Json& place : a["places"].GetArray())
						{
							Placement at;

							if (place.Contains("position"))
							{
								const auto numbers = ReadNumbers(place["position"], 3, 3, "position");
								at.Position = { numbers[0], numbers[1], numbers[2] };
							}

							if (place.Contains("rotation"))
							{
								const auto numbers = ReadNumbers(place["rotation"], 3, 3, "rotation");
								at.Euler = { numbers[0], numbers[1], numbers[2] };
							}

							const bool under = place.Contains("parent") && !place["parent"].IsNull();
							const std::uint64_t id = PlacePrefab(session, prefabs, path, at, under ? ToolEntity(place["parent"]) : 0);

							if (place.Contains("name"))
							{
								RenameEntity(session, id, place["name"].AsString());
							}

							made.push_back(id);
						}

						return made;
					}));
			});
		add("prefab_edit", "What an instance changed against its prefab; writes that into the prefab file for all instances (apply; undo does not bring the file back), "
						   "takes it back (revert, with field only that one), or makes it ordinary entities (unlink).",
			Schema::Object({ { "id", Any("Id or name of any entity of the instance.") }, { "action", Schema::Enum({ "list", "apply", "revert", "unlink" }, "list by default.") },
							   { "field", Schema::String("As list names it, such as Mesh.Material.") } },
				{ "id" }),
			[this](const Json& a)
			{
				const std::string action = a["action"].AsString("list");
				ToolNeeds(action != "list" && !animation.IsOpen());
				const std::uint64_t id = ToolEntity(a["id"]);
				const std::uint64_t root = GetInstanceRoot(session.GetDocument(), id);

				if (root == 0)
				{
					throw ToolError("That entity is not part of a prefab's instance.");
				}

				if (action != "list")
				{
					ToolEdit(action == "apply" ? "Apply to Prefab" : action == "revert" ? "Revert to Prefab" : "Unlink from Prefab",
						[&]
						{
							std::string error;

							if (action == "apply" && !ApplyToPrefab(session, prefabs, root, &error))
							{
								throw ToolError(error);
							}

							if (action == "revert")
							{
								a.Contains("field") ? RevertOverride(session, prefabs, id, a["field"].AsString()) : RevertToPrefab(session, prefabs, root);
							}
							else if (action == "unlink")
							{
								UnlinkPrefab(session, root);
							}

							return 0;
						});
				}

				Json json = Json::MakeObject();
				const auto link = GetPrefabLink(*session.GetDocument().Find(root));
				json["root"] = Json(root);
				json["prefab"] = link ? Json("Assets/" + link->File) : Json();
				json["changes"] = Json::MakeArray();

				for (const std::uint64_t part : link ? session.GetDocument().GetSubtree(root) : EntityIds())
				{
					for (const std::string& name : GetOverrides(prefabs, session.GetDocument(), part))
					{
						Json change = Json::MakeObject();
						change["id"] = Json(part);
						change["field"] = name;
						json["changes"].Push(std::move(change));
					}
				}

				return json;
			});
		add("material_get", "The fields of a material file, or of any other small asset the project's code knows (types_list, kind asset).",
			Schema::Object({ { "path", Schema::String("Such as Materials/Blue.swimmat.") } }, { "path" }),
			[this](const Json& a)
			{
				ToolNeeds(false);
				return ToPlainJson(ToolMaterial(a["path"].AsString(), nullptr));
			});
		add("material_set", "Changes a material or another small asset, or makes a new one. What uses it follows at once. One undo step; scene_save writes the file.",
			Schema::Object({ { "path", Schema::String("Such as Materials/Blue.swimmat, under Assets.") },
							   { "fields", Any("Only what is to change; types_list with name Material shows the fields.") } },
				{ "path", "fields" }),
			[this, done](const Json& a)
			{
				ToolNeeds(true);
				std::string path = a["path"].AsString();
				path = path.starts_with("Assets/") ? path.substr(7) : path;
				std::error_code code;
				const auto file = project->Resolve("Assets/" + path);
				const Engine::TypeDesc* known = types.FindAsset(path);

				if (file.empty() || !known || !Engine::IsUsableName(PathToUtf8(PathFromUtf8(path).stem())))
				{
					throw ToolError("The path has to be under Assets and end like a kind of asset the project has, such as Materials/Blue.swimmat.");
				}

				Engine::ValueObject onDisk;
				Engine::ValueObject next;
				const Engine::TypeDesc& type = *known;
				const bool fresh = !std::filesystem::exists(file, code);
				next = fresh ? type.GetDefaults() : ToolMaterial(path, &onDisk);
				ApplyPlainJson(type, next, a["fields"],
					{ {},
						[this](const std::string& asset)
						{
							std::error_code ignored;
							const auto found = project->Resolve("Assets/" + asset);
							return !found.empty() && std::filesystem::exists(found, ignored);
						} });

				if (fresh)
				{
					// The file has to be there for others to name it; its making is no undo step.
					std::string error;

					if (!Swim::Platform::WriteFileAtomic(file, Engine::DumpFields(next), &error))
					{
						throw ToolError("The file could not be written: " + error);
					}

					ScanAssets();
					return done();
				}

				return ToolEdit("Change " + PathToUtf8(PathFromUtf8(path).stem()),
					[&]
					{
						session.PutAsset(path, onDisk, std::move(next));
						return done();
					});
			});

		// --- Making models and pictures

		// Works on a helper thread, then writes the file and beside it, in Tools/Recipes, what it was made from.
		const auto make = [this](const std::string& given, const char* extension, const Json& a, MadeAsset (*work)(const Json&), std::function<void(Json)> reply,
							  std::function<void(std::string)> fail)
		{
			ToolNeeds(false);
			const std::string path = given.starts_with("Assets/") ? given.substr(7) : given;
			const auto file = project->Resolve("Assets/" + path);
			std::error_code code;

			if (file.empty() || !path.ends_with(extension) || !Engine::IsUsableName(PathToUtf8(PathFromUtf8(path).stem())))
			{
				throw ToolError("The path has to be under Assets and end with " + std::string(extension) + ".");
			}

			if (std::filesystem::exists(file, code) && !a["replace"].AsBool(false))
			{
				throw ToolError("Assets/" + path + " exists. Give replace true to make it anew; the old file goes to .swim/Trash.");
			}

			agentWaits.push_back(
				[this, path, recipe = a["recipe"], reply, fail, home = project->GetFolder(),
					made = std::make_shared<std::future<MadeAsset>>(std::async(std::launch::async, work, a["recipe"]))]
				{
					if (made->wait_for(std::chrono::seconds(0)) != std::future_status::ready)
					{
						return false;
					}

					MadeAsset result = made->get();

					if (!project || project->GetFolder() != home)
					{
						fail("The project was closed meanwhile.");
						return true;
					}

					std::string error = result.Error;
					std::error_code ignored;
					const auto file = project->Resolve("Assets/" + path);

					if (error.empty() && std::filesystem::exists(file, ignored) && !TrashAsset("Assets/" + path))
					{
						error = status;
					}

					if (error.empty() && Swim::Platform::WriteFileAtomic(file, result.Bytes, &error))
					{
						const std::string kept = "Tools/Recipes/" + path + ".json";
						std::string why;

						if (Swim::Platform::WriteFileAtomic(project->GetFolder() / PathFromUtf8(kept), recipe.Dump(1) + "\n", &why))
						{
							result.Answer["recipe"] = kept;
						}
						else
						{
							Say(kept + " could not be written: " + why, LogLevel::Warning);
						}
					}

					if (!error.empty())
					{
						fail(error);
						return true;
					}

					ScanAssets();
					Say("Made Assets/" + path + ".");
					result.Answer["path"] = "Assets/" + path;
					result.Answer["bytes"] = Json(static_cast<std::uint64_t>(result.Bytes.size()));
					reply(std::move(result.Answer));
					return true;
				});
		};
		server.Register({ "model_make",
			"Models a .glb file from shapes: buildings, props, vehicles, anything hard. Metres, Y up, colours linear 0..1, angles in degrees. recipe: "
			"{ materials: [{ name, color, metallic, roughness, emissive }], pieces: [{ name, parent, position, rotation, shapes: [...] }] }. A material whose name is a "
			"file of the project (Materials/Wood.swimmat) is that file. A piece is a node of its own (a door, a wheel) that code or an animation can move; its shapes are "
			"placed against it. Every shape: { shape, material, position, rotation, scale, mirror: \"x\"|\"y\"|\"z\" (a second one across the piece's middle), "
			"copies: { count, step, turn } (each moved and turned further about the piece's origin), smooth (degrees up to which edges are rounded in the shading), "
			"tile (metres for one repeat of a texture) }. Shapes: box { size, bevel }; cylinder { radius, topRadius, height, bevel, segments }; sphere { radius, segments }; "
			"capsule { radius, height }; torus { radius, thickness, sides }; lathe { profile: [[radius, height], ...] from the bottom up the outside, segments }; "
			"extrude { outline: [[x, y], ...], depth (along z), bevel }; tube { path: [[x, y, z], ...], radius, closed }; mesh { points, faces: [[0, 1, 2, 3], ...] "
			"counter-clockwise from outside }. Bevel hard edges a little: they catch the light. Look at it with asset_open and screenshot, then correct the recipe, "
			"which is kept in Tools/Recipes. Undo does not take it back.",
			Schema::Object({ { "path", Schema::String("Such as Models/Lamp.glb.") }, { "recipe", Any("Materials and pieces, as described.") },
							   { "replace", Schema::Boolean("Needed when the file exists; the old one goes to .swim/Trash.") } }, { "path", "recipe" }), {},
			[make](const Json& a, std::function<void(Json)> reply, std::function<void(std::string)> fail)
			{
				make(a["path"].AsString(), ".glb", a, MakeModelFile, std::move(reply), std::move(fail));
			} });
		server.Register({ "texture_make",
			"Paints a .png file from layers and shows it. recipe: { size: [w, h], background: [r, g, b, a] (clear by default), layers: [...], output: \"color\" | "
			"\"normal\" (bright stands out; strength) | \"surface\" (roughness and metal; roughness, variation) }. Colours are linear 0..1; patterns repeat without a "
			"seam. Every layer: { kind, color, color2, opacity, blend: \"over\"|\"multiply\"|\"add\"|\"erase\", wear (0..1, how much has flaked off) }. Kinds: fill; "
			"gradient { angle }; noise { scale, detail, stretch, contrast, seed }; checker { cells: [x, y] }; stripes { count, angle, share }; bricks { cells, gap, round, "
			"shift (0 for tiles), vary, seed }; spots { cells, radius, vary, seed }; and in pixels from the top left: rect { at, size, round, outline }, circle { at, "
			"radius, outline }, line { points, width }, polygon { points, outline }. Use it in a material with material_set. The recipe is kept in Tools/Recipes. "
			"Undo does not take it back.",
			Schema::Object({ { "path", Schema::String("Such as Textures/Bricks.png.") }, { "recipe", Any("Size and layers, as described.") },
							   { "replace", Schema::Boolean("Needed when the file exists; the old one goes to .swim/Trash.") } }, { "path", "recipe" }), {},
			[make](const Json& a, std::function<void(Json)> reply, std::function<void(std::string)> fail)
			{
				make(a["path"].AsString(), ".png", a, MakePictureFile, std::move(reply), std::move(fail));
			} });

		// --- Playing

		server.Register({ "play", "Plays the scene in the editor, on a copy: stopping puts everything back.",
			Schema::Object({ { "action", Schema::Enum({ "start", "pause", "resume", "step", "stop" }, "What to do.") } }, { "action" }), {},
			[this, done](const Json& a, std::function<void(Json)> reply, std::function<void(std::string)>)
			{
				ToolNeeds(false);
				const std::string action = a["action"].AsString();
				const bool paused = engine.IsFrozen();

				if (action == "start")
				{
					Play();
				}
				else if (!playing)
				{
					throw ToolError("The game is not playing.");
				}
				else if (action == "stop")
				{
					Stop();
				}
				else if (action == "step")
				{
					Step();
				}
				else if (action == "pause" ? !paused : paused)
				{
					Pause();
				}

				// Once the scene it makes is there.
				agentWaits.push_back(
					[this, reply, done, frames = 2]() mutable
					{
						if (startPlaying || frames-- > 0)
						{
							return false;
						}

						Json json = done();
						json["playing"] = playing;
						json["paused"] = IsHeld();
						reply(std::move(json));
						return true;
					});
			} });
		add("live_get", "What an entity's components hold right now in the running game (null: the game has taken it away).",
			Schema::Object({ { "id", Any("Id or name.") }, { "component", Schema::String("Only this one.") } }, { "id" }),
			[this](const Json& a)
			{
				ToolNeeds(false);

				if (!playing)
				{
					throw ToolError("The game is not playing: scene_get shows the scene.");
				}

				if (PlaysAnother())
				{
					throw ToolError("The game went to " + playedPath + ", and the ids and names here are those of the scene that is edited.");
				}

				const std::uint64_t id = ToolEntity(a["id"]);
				Json json = Json::MakeObject();

				for (const Engine::ComponentRecord& component : session.GetDocument().Find(id)->Components)
				{
					if (!a.Contains("component") || a["component"].AsString() == component.Type)
					{
						const auto fields = spawner ? spawner->ReadLive(id, component.Type) : std::nullopt;
						json[component.Type] = fields ? ToPlainJson(*fields) : Json();
					}
				}

				return json;
			});
		add("live_set", "Changes a component of the running game. It is gone when the game stops.",
			Schema::Object({ { "id", Any("Id or name.") }, { "component", Schema::String("Which.") }, { "fields", Any("What to change.") } }, { "id", "component", "fields" }),
			[this, done](const Json& a)
			{
				ToolNeeds(false);

				if (!playing || !spawner)
				{
					throw ToolError("The game is not playing: use entity_update.");
				}

				if (PlaysAnother())
				{
					throw ToolError("The game went to " + playedPath + ", and the ids and names here are those of the scene that is edited.");
				}

				const std::uint64_t id = ToolEntity(a["id"]);
				const Engine::TypeDesc* type = types.Find(a["component"].AsString());

				if (!type)
				{
					throw ToolError("There is no component " + a["component"].AsString() + ".");
				}

				Engine::ValueObject fields;
				ApplyPlainJson(*type, fields, a["fields"], {});

				if (!spawner->WriteLive(id, type->Name, fields))
				{
					throw ToolError("The entity has no live " + type->Name + ".");
				}

				return done();
			});

		// --- Console and code

		add("console_read", "Lines of the console. Pass the \"next\" of the last answer as \"since\" to get only new ones.",
			Schema::Object({ { "since", Schema::Integer("From this line on.") }, { "level", Schema::Enum({ "info", "warning", "error" }, "At least this level.") },
				{ "contains", Schema::String("Only lines with this in them.") }, { "limit", Schema::Integer("The last so many, 100 by default.") } }),
			[this](const Json& a)
			{
				log.Update();
				const std::string level = a["level"].AsString("info");
				const int least = level == "error" ? 2 : level == "warning" ? 1 : 0;
				const auto since = static_cast<std::uint64_t>(std::max<std::int64_t>(a["since"].AsInt(), 0));
				const auto limit = static_cast<std::size_t>(std::clamp<std::int64_t>(a["limit"].AsInt(100), 1, 2000));
				std::vector<Json> found;

				for (std::size_t i = 0; i < log.GetLines().size(); ++i)
				{
					const LogLine& line = log.GetLines()[i];

					if (log.GetFirst() + i >= since && static_cast<int>(line.Level) >= least && (!a.Contains("contains") || Matches(line.Text, a["contains"].AsString())))
					{
						Json entry = Json::MakeObject();
						entry["time"] = line.Time;
						entry["level"] = LevelName(line.Level);
						entry["text"] = line.Text.substr(0, 4000);

						if (line.Count > 1)
						{
							entry["times"] = Json(line.Count);
						}

						found.push_back(std::move(entry));
					}
				}

				Json json = Json::MakeObject();
				json["next"] = Json(log.GetNext());
				json["left"] = Json(static_cast<std::uint64_t>(found.size() > limit ? found.size() - limit : 0));
				json["lines"] = Json::MakeArray();

				for (std::size_t i = found.size() > limit ? found.size() - limit : 0; i < found.size(); ++i)
				{
					json["lines"].Push(std::move(found[i]));
				}

				return json;
			});
		add("console_run", "Runs an engine console command, as in the Console panel. \"help\" lists them.",
			Schema::Object({ { "command", Schema::String("The line.") } }, { "command" }),
			[this](const Json& a)
			{
				bool ok = false;
				const auto answer = RunCommand(a["command"].AsString(), ok);
				std::string text;

				for (const std::string& line : answer)
				{
					text += line + "\n";
				}

				if (!ok)
				{
					throw ToolError(text.empty() ? "The command failed." : text);
				}

				Json json = Json::MakeObject();
				json["output"] = text;
				return json;
			});
		server.Register({ "build", "Builds the project's C++ and takes it over, also while the game plays: fields keep their values. Answers when it is done, "
								   "with the compiler's errors. After a failure the code from before stays in use.",
			Schema::Object({ { "wait", Schema::Boolean("false: answer at once; editor_state shows when it is done.") } }), {},
			[this, done](const Json& a, std::function<void(Json)> reply, std::function<void(std::string)> fail)
			{
				ToolNeeds(false);

				if (project->Module.empty())
				{
					throw ToolError("This project has no C++: project_add_code adds some.");
				}

				if (codeOff)
				{
					throw ToolError("The code of this project is off until the person at the editor says that its folder is trusted. An agent cannot do that.");
				}

				if (!build.IsRunning())
				{
					Build();
				}

				if (!a["wait"].AsBool(true))
				{
					reply(done());
					return;
				}

				agentWaits.push_back(
					[this, reply, fail]
					{
						if (build.IsRunning())
						{
							return false;
						}

						buildResult ? reply(BuildAnswer()) : fail("The project was closed meanwhile.");
						return true;
					});
			} });
		server.Register({ "assets_bake", "Makes the project's baked assets: builds the code in Tools/Bake and runs it (docs/Baking.md). That code makes models, pictures, materials "
										 "and sounds that are too much to make by hand; write it there, then call this. Files somebody changed by hand are kept. What is open follows.",
			Schema::Object({ { "paths", Schema::ArrayOf(Schema::String("Such as Models/City/*."), "Only these. Everything by default.") },
				{ "check", Schema::Boolean("Write nothing, say what would change.") }, { "list", Schema::Boolean("Only name them all.") },
				{ "overwrite", Schema::Boolean("Files that were changed by hand too.") } }), {},
			[this](const Json& a, std::function<void(Json)> reply, std::function<void(std::string)> fail)
			{
				ToolNeeds(false);

				if (!HasBaker())
				{
					throw ToolError("This project bakes nothing yet: write Tools/Bake/Main.cpp with void Bake(Swim::AssetBaker::Baker&), and swim_add_game_baker in its CMakeLists.txt.");
				}

				if (codeOff)
				{
					throw ToolError("The code of this project is off until the person at the editor says that its folder is trusted. An agent cannot do that.");
				}

				if (build.IsRunning())
				{
					throw ToolError("A build is running. Wait for it, or call build_cancel.");
				}

				std::vector<std::string> words;

				for (const char* flag : { "check", "list", "overwrite" })
				{
					if (a[flag].AsBool(false))
					{
						words.push_back("--" + std::string(flag));
					}
				}

				for (std::size_t i = 0; i < a["paths"].Size(); ++i)
				{
					if (const std::string path = a["paths"][i].AsString(); !path.starts_with("-"))
					{
						words.push_back(path);
					}
				}

				MakeAssets(std::move(words));
				agentWaits.push_back(
					[this, reply, fail]
					{
						if (build.IsRunning())
						{
							return false;
						}

						buildResult ? reply(BuildAnswer()) : fail("The project was closed meanwhile.");
						return true;
					});
			} });
		server.Register({ "export", "Makes a folder with the finished game: program, code, scenes and the assets they use. Builds the C++ first. Only files an export wrote are "
									"ever replaced. Answers when it is done.",
			Schema::Object({ { "folder", Schema::String("Where the game goes, a whole path. The last one by default.") },
				{ "wait", Schema::Boolean("false: answer at once; editor_state shows when it is done.") } }), {},
			[this, done](const Json& a, std::function<void(Json)> reply, std::function<void(std::string)> fail)
			{
				ToolNeeds(false);

				if (HasUnsaved())
				{
					throw ToolError("The open scene has changes that are not saved, and an export takes the files: call scene_save first.");
				}

				if (exporter.IsRunning() || exportWaits)
				{
					throw ToolError("An export is running already. export_cancel stops it.");
				}

				if (!StartExport(a["folder"].AsString(GetExportFolder())))
				{
					throw ToolError(exportResult ? exportResult->Problem : "The export could not be started.");
				}

				if (!a["wait"].AsBool(true))
				{
					reply(done());
					return;
				}

				agentWaits.push_back(
					[this, reply, fail]
					{
						if (exporter.IsRunning() || exportWaits)
						{
							return false;
						}

						if (!exportResult || !exportResult->Ok)
						{
							fail(!exportResult ? "The project was closed meanwhile." : exportResult->Cancelled ? "The export was cancelled." : exportResult->Problem);
							return true;
						}

						Json json = Json::MakeObject();
						json["program"] = PathToUtf8(exportResult->Program);
						json["scenes"] = Json(static_cast<std::uint64_t>(exportResult->Scenes));
						json["assets"] = Json(static_cast<std::uint64_t>(exportResult->Assets));
						json["bytes"] = Json(exportResult->Bytes);
						json["seconds"] = exportResult->Seconds;
						json["warnings"] = MakeList(exportResult->Warnings);
						json["leftOut"] = MakeList(exportResult->Unused);
						reply(std::move(json));
						return true;
					});
			} });
		add("export_cancel", "Stops an export that is running.", {},
			[this, done](const Json&)
			{
				CancelExport();
				return done();
			});
		add("build_cancel", "Stops a build that is running.", {},
			[this, done](const Json&)
			{
				build.Cancel();
				return done();
			});
	}

	Engine::ValueObject Editor::ToolMaterial(const std::string& given, Engine::ValueObject* onDisk) const
	{
		const std::string path = given.starts_with("Assets/") ? given.substr(7) : given;
		std::string error;
		const auto* edited = session.FindAsset(path);
		auto loaded = edited ? std::optional(*edited) : content.LoadFields(path, &error);

		if (!loaded)
		{
			throw ToolError(path + " cannot be read: " + error);
		}

		if (onDisk)
		{
			*onDisk = *loaded;
		}

		const Engine::TypeDesc* type = types.FindAsset(path);

		if (!type)
		{
			throw ToolError(path + " is not an asset with fields.");
		}

		Engine::ValueObject fields = type->GetDefaults();

		for (const Engine::ValueField& field : *loaded)
		{
			SetField(fields, field.Name, field.Item);
		}

		return fields;
	}

} // namespace SwimEditor
