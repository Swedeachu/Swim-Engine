#include "GroundScene.h"

#include "GameFiles.h"
#include "StrikersSession.h"
#include "Ui/MenuStage.h"

#include "Engine/Platform/FileSystem.h"
#include "Engine/Runtime/LoadingScreen.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Art/StadiumShape.h"
#include "Engine/Components/Transform.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/SceneFile/EngineTypes.h"
#include "Engine/Systems/SceneFile/SceneDocument.h"

#include <algorithm>
#include <iostream>
#include <map>
#include <memory>
#include <unordered_map>

namespace SuperStrikers
{

	using Engine::FieldFlags;

	namespace
	{

		constexpr const char* GroundName = "Street Ground";
		constexpr const char* WeatherName = "Match Weather";
		constexpr std::chrono::milliseconds Quiet{ 350 }; // Without a change before it is built again.

		std::optional<StreetGround> ReadGround(const Engine::SceneDocument& document)
		{
			for (const Engine::EntityRecord& record : document.GetEntities())
			{
				if (const auto* found = document.IsEnabled(record.Id) ? record.Find(GroundName) : nullptr)
				{
					StreetGround ground;
					GetGroundTypes().Find(GroundName)->Write(&ground, found->Fields);
					return ground;
				}
			}

			return std::nullopt;
		}

		Weather ReadWeather(const Engine::SceneDocument& document)
		{
			Weather weather;

			if (const auto* found = document.Settings.Find(WeatherName))
			{
				GetGroundTypes().Find(WeatherName)->Write(&weather, found->Fields);
			}

			return weather;
		}

		MatchRules RulesOf(const StreetGround& ground, MatchRules rules = {})
		{
			rules.TeamSize = ground.Players;
			rules.PitchSize = ground.PitchSize;
			rules.Walls = ground.Walls;
			rules.Minutes = ground.Minutes;
			return Sanitize(rules);
		}

		void ReadFiles(Engine::SceneContent* content)
		{
			if (!content || !content->GetFiles())
			{
				return; // While a project opens.
			}

			SetGameFiles(content->GetFiles());
			const std::string wrong = ReloadClubs([content](const std::string& path) { return content->GetFields(path); }); // Also what is not saved yet.

			if (!wrong.empty())
			{
				std::cerr << "[Strikers] " << wrong << '\n';
			}
		}

		template <typename T> bool ReadPart(const Engine::EntityRecord& record, const char* type, T& value)
		{
			const Engine::ComponentRecord* found = record.Find(type);

			if (found)
			{
				GetGroundTypes().Find(type)->Write(&value, found->Fields);
			}

			return found != nullptr;
		}

		const Engine::EntityRecord* FindFrame(const Engine::SceneDocument& document)
		{
			for (const Engine::EntityRecord& record : document.GetEntities())
			{
				if (record.Find("Ground Frame") && document.IsEnabled(record.Id))
				{
					return &record;
				}
			}

			return nullptr;
		}

		float GetOffset(const GroundFrame& built, const Pitch& pitch) { return std::abs(built.HalfLength - pitch.HalfLength) + std::abs(built.HalfWidth - pitch.HalfWidth); }

	} // namespace

	const Engine::TypeRegistry& GetGroundTypes()
	{
		static const auto types = []
		{
			auto made = std::make_unique<Engine::TypeRegistry>();
			Engine::RegisterEngineTypes(*made);
			RegisterFileTypes(*made);
			RegisterGroundTypes(*made);
			return made;
		}();
		return *types;
	}

	void RegisterGroundTypes(Engine::TypeRegistry& types)
	{
		RegisterGroundParts(types);
		RegisterMenuTypes(types);
		types.Component<StreetGround>(GroundName, { .Category = "Strikers", .Tooltip = "The ground this scene is, built by the game as it is shown. Things put beside it are there in every match on it.",
			.Replaces = { "Game Scene", "Sky", "Look" } })
			.Field("Ground", &StreetGround::Ground, { .Choices = { "Scrapyard", "Docks", "Rooftop", "Foundry", "Colosseum" } })
			.Field("Players", &StreetGround::Players, { .Tooltip = "On each side, the keeper too. The pitch grows with them.", .Min = 3, .Max = 11, .Flags = FieldFlags::Slider })
			.Field("PitchSize", &StreetGround::PitchSize, { .Tooltip = "Percent of the usual for that many players.", .Min = 70, .Max = 150, .Flags = FieldFlags::Slider })
			.Field("Walls", &StreetGround::Walls, { .Tooltip = "Boards and netting all round: the ball stays in." })
			.Field("Home", &StreetGround::Home, { .Tooltip = "The club whose colours are at home: the number of its file in Assets/Clubs.", .Min = 0, .Max = TeamCount - 1 })
			.Field("Away", &StreetGround::Away, { .Tooltip = "The same as Home: its evil twin.", .Min = 0, .Max = TeamCount - 1 })
			.Field("Minutes", &StreetGround::Minutes, { .Tooltip = "Of the match that Play starts, both halves together.", .Min = 1, .Max = 20 });
		types.Setting<Weather>(WeatherName, { .Category = "Strikers", .Tooltip = "The hour and the weather the ground is shown and played in from here. In the game the menu chooses them." })
			.Field("Hour", &Weather::Hour, { .Min = 0.0, .Max = 24.0, .Flags = FieldFlags::Slider })
			.Field("Clouds", &Weather::Clouds, { .Min = 0.0, .Max = 1.0, .Flags = FieldFlags::Slider })
			.Field("Rain", &Weather::Rain, { .Min = 0.0, .Max = 1.0, .Flags = FieldFlags::Slider })
			.Field("Snow", &Weather::Snow, { .Min = 0.0, .Max = 1.0, .Flags = FieldFlags::Slider })
			.Field("Fog", &Weather::Fog, { .Min = 0.0, .Max = 1.0, .Flags = FieldFlags::Slider })
			.Field("Storm", &Weather::Storm, { .Tooltip = "Lightning.", .Min = 0.0, .Max = 1.0, .Flags = FieldFlags::Slider })
			.Field("Wind", &Weather::Wind, { .Tooltip = "Metres a second.", .Min = 0.0, .Max = 20.0, .Flags = FieldFlags::Slider })
			.Field("WindFrom", &Weather::WindFrom, { .Tooltip = "The way it blows.", .Flags = FieldFlags::Radians });
	}

	// --- Edited -----------------------------------------------------------------------

	GroundPreview::GroundPreview(const Engine::TypeContext& context) : scene(context.Target), content(context.Content) { ReadFiles(content); }

	void GroundPreview::TakeAway()
	{
		if (!shown)
		{
			return;
		}

		nets.Destroy(scene);
		light.Remove(scene);
		stadium.Destroy(scene);
		shown.reset();
		standing = false;
	}

	void GroundPreview::Update(const Engine::SceneDocument& document, std::uint64_t revision, double dt)
	{
		// A club's colours may be changed while its ground is looked at.
		const auto now = std::chrono::steady_clock::now();

		if (now - filesRead >= std::chrono::seconds(1))
		{
			filesRead = now;
			ReadFiles(content);
		}

		if (revision != readRevision || clubs != GetClubsVersion())
		{
			readRevision = revision;
			const auto ground = ReadGround(document);
			weather = ReadWeather(document);
			const Engine::EntityRecord* frame = ground ? FindFrame(document) : nullptr;
			misfits = false;

			if (frame)
			{
				GroundFrame built;
				ReadPart(*frame, "Ground Frame", built);
				misfits = GetOffset(built, MakePitch(RulesOf(*ground))) > 0.01f;
			}

			if (ground != wanted || clubs != GetClubsVersion())
			{
				wanted = ground;
				clubs = GetClubsVersion();
				changed = std::chrono::steady_clock::now() - (shown ? std::chrono::milliseconds(0) : Quiet);
			}
		}

		auto* render = scene.GetRenderServices();

		if (!wanted)
		{
			TakeAway();

			if (entered)
			{
				look.Leave(scene);
				entered = false;
			}

			return;
		}

		if (!render || !render->HasRenderer())
		{
			return;
		}

		if (!entered)
		{
			entered = true;
			look.Enter(scene);
		}

		const Engine::GameGraphics::FrameScope graphics(scene);

		if ((!shown || *shown != *wanted || builtFor != clubs) && std::chrono::steady_clock::now() - changed >= Quiet)
		{
			TakeAway();
			shown = wanted;
			builtFor = clubs;
			const MatchRules rules = RulesOf(*shown);
			pitch = MakePitch(rules);
			stadium.Start(scene, static_cast<int>(shown->Ground), pitch, shown->Home, SidesOf(shown->Home, shown->Away)[1], true);
			GoalNets::Prepare(pitch);
			light.Apply(scene, static_cast<int>(shown->Ground), pitch, weather);
			nets.Spawn(scene, pitch);
		}

		if (!shown)
		{
			return;
		}

		const glm::vec3 middle(0.0f);
		const auto motion = static_cast<float>(GetMotion(dt)); // While it is only edited nothing stirs.
		light.Set(scene, weather);
		light.Update(scene, motion, middle + glm::vec3(0.0f, 14.0f, pitch.HalfWidth + 21.0f), middle);
		standing = standing || stadium.Load(scene, 0.006);

		if (standing)
		{
			snapshot.Ball.Position = { 0.0f, 0.11f, 0.0f };
			stadium.Update(scene, snapshot, motion, 0.35f, -1);
			nets.Update(scene, snapshot, motion, false);
		}
	}

	void GroundPreview::Leave()
	{
		TakeAway();

		if (entered)
		{
			look.Leave(scene);
			entered = false;
		}
	}

	std::string GroundPreview::GetStatus() const { return wanted && !standing ? "Building the ground" : ""; }

	std::vector<std::string> GroundPreview::GetProblems() const
	{
		std::vector<std::string> problems;

		if (wanted && wanted->Home == wanted->Away)
		{
			problems.push_back("Home and Away are the same club.");
		}

		if (misfits)
		{
			problems.push_back("The stands are built round a pitch of another size. Build > Make Assets makes them fit.");
		}

		return problems;
	}

	std::optional<float> GroundPreview::GetGround(float, float) const { return shown ? std::optional(0.0f) : std::nullopt; }

	// --- Played -----------------------------------------------------------------------

	GroundMatch::GroundMatch(const Engine::TypeContext& context) : scene(context.Target) { ReadFiles(context.Content); }

	void GroundMatch::Update(const Engine::SceneDocument& document, std::uint64_t, double)
	{
		const auto ground = started ? std::nullopt : ReadGround(document);

		if (!ground)
		{
			return;
		}

		started = true;
		SetGroundScene(static_cast<int>(ground->Ground), std::make_shared<const Engine::SceneDocument>(document));
		Session& session = CurrentSession();
		session.Mode = PlayMode::Exhibition;
		session.Home = ground->Home;
		session.Away = ground->Away;
		session.PlayerAway = session.Manager = session.Autopilot = false;
		session.Stadium = static_cast<int>(ground->Ground);
		session.CupFixture = -1;
		session.Rules = RulesOf(*ground, session.Rules);
		session.Sky = ReadWeather(document);
		Engine::LoadingScreen::CoverAtOnce();
		scene.DispatchCommand("load StrikersMatch Super Strikers");
	}

	// --- In a match -------------------------------------------------------------------

	namespace
	{

		// The scenes as they were when last played from the editor, saved or not.
		std::map<int, std::shared_ptr<const Engine::SceneDocument>>& PlayedScenes()
		{
			static std::map<int, std::shared_ptr<const Engine::SceneDocument>> scenes;
			return scenes;
		}

	} // namespace

	void SetGroundScene(int stadium, std::shared_ptr<const Engine::SceneDocument> document) { PlayedScenes()[stadium] = std::move(document); }

	void ForgetGroundScenes() { PlayedScenes().clear(); }

	std::shared_ptr<const Engine::SceneDocument> ReadGroundScene(int stadium)
	{
		if (const auto played = PlayedScenes().find(stadium); played != PlayedScenes().end())
		{
			return played->second;
		}

		const auto files = GetGameFiles();

		for (const std::string& path : files ? files->List("Scenes", ".swimscene") : std::vector<std::string>{})
		{
			if (Engine::GetFileNumber(path) != stadium)
			{
				continue;
			}

			std::string error;

			if (auto read = files->ReadScene(path, &error))
			{
				return std::make_shared<const Engine::SceneDocument>(std::move(*read));
			}

			std::cerr << "[Strikers] " << path << ": " << error << '\n';
		}

		return nullptr;
	}

	Pitch GetScenePitch(const Engine::SceneDocument& document) { return MakePitch(RulesOf(ReadGround(document).value_or(StreetGround{}))); }

	// The two larger ones are the menu's for seven and eleven a side.
	Pitch GetBakedPitch(int stadium, GroundSize size)
	{
		if (size == GroundSize::Small)
		{
			const auto scene = ReadGroundScene(stadium);
			return scene ? GetScenePitch(*scene) : MakePitch({});
		}

		MatchRules rules;
		rules.TeamSize = size == GroundSize::Medium ? 7 : 11;
		rules.PitchSize = size == GroundSize::Medium ? 115 : 120;
		rules.Goals = size == GroundSize::Medium ? GoalSize::Large : GoalSize::Full;
		rules.Walls = false;
		return MakePitch(rules);
	}

	GroundSize GetNearestSize(int stadium, const Pitch& pitch)
	{
		GroundSize nearest = GroundSize::Small;
		float least = 1e9f;

		for (const GroundSize size : { GroundSize::Small, GroundSize::Medium, GroundSize::Large })
		{
			const Pitch baked = GetBakedPitch(stadium, size);

			if (const float off = GetOffset({ baked.HalfLength, baked.HalfWidth }, pitch); off < least)
			{
				least = off;
				nearest = size;
			}
		}

		return nearest;
	}

	bool IsGroundRecord(const Engine::EntityRecord& record)
	{
		return Engine::IsSceneryRecord(record) ||
			std::any_of(record.Components.begin(), record.Components.end(), [](const Engine::ComponentRecord& component) { return component.Type.starts_with("Ground ") || component.Type.starts_with("Fan "); });
	}

	glm::vec3 MakeRoom(const GroundFrame& built, const Pitch& pitch, const glm::vec3& at)
	{
		// Beside the pitch everything is stretched along it, past its edges it only moves.
		const auto along = [](float was, float is, float value)
		{
			const float edge = was + Grounds::Margin;
			return std::abs(value) > edge ? value + std::copysign(1.0f, value) * (is - was) : value * (is + Grounds::Margin) / edge;
		};
		return { along(built.HalfLength, pitch.HalfLength, at.x), at.y, along(built.HalfWidth, pitch.HalfWidth, at.z) };
	}

	namespace
	{

		template <typename T> void WritePart(Engine::EntityRecord& record, const char* type, const T& value)
		{
			if (Engine::ComponentRecord* found = record.Find(type))
			{
				found->Fields = GetGroundTypes().Find(type)->Read(&value);
			}
		}

		void MakeRoom(Engine::EntityRecord& record, const GroundFrame& built, const Pitch& pitch)
		{
			Engine::Transform where;
			ReadPart(record, "Transform", where);
			const glm::vec3 at = where.GetPosition();
			glm::vec3 to = MakeRoom(built, pitch, at);
			glm::vec3 scale = where.GetScale();
			GroundPiece piece;
			GroundRow row;
			GroundMover mover;

			if (ReadPart(record, "Ground Piece", piece))
			{
				// Made round the middle of the pitch, whichever side it is on.
				const float margin = piece.Caged ? 0.0f : Grounds::Margin; // The fences are on the line itself.
				const glm::vec2 stretch((pitch.HalfLength + margin) / (built.HalfLength + margin), (pitch.HalfWidth + margin) / (built.HalfWidth + margin));
				to.x = piece.X == 0 ? at.x * stretch.x : at.x + static_cast<float>(piece.X) * (pitch.HalfLength - built.HalfLength);
				to.z = piece.Z == 0 ? at.z * stretch.y : at.z + static_cast<float>(piece.Z) * (pitch.HalfWidth - built.HalfWidth);
				scale *= glm::vec3(piece.X == 0 ? stretch.x : 1.0f, 1.0f, piece.Z == 0 ? stretch.y : 1.0f);
			}
			else if (ReadPart(record, "Fan Row", row))
			{
				const glm::vec3 half = where.GetRotation() * glm::vec3(row.Length * 0.5f, 0.0f, 0.0f);
				const glm::vec3 from = MakeRoom(built, pitch, at - half);
				const glm::vec3 till = MakeRoom(built, pitch, at + half);
				to = (from + till) * 0.5f;
				row.Length = glm::length(till - from);
				WritePart(record, "Fan Row", row);
			}
			else if (ReadPart(record, "Ground Mover", mover) && mover.Motion == GroundMotion::MoltenSteel)
			{
				scale.x *= (mover.Reach + pitch.HalfLength - built.HalfLength) / mover.Reach; // Its runner is as long as the pitch.
			}

			where.SetPosition(to);
			where.SetScale(scale);
			WritePart(record, "Transform", where);
		}

		void MakeRoomUnder(Engine::SceneDocument& document, std::uint64_t parent, const GroundFrame& built, const Pitch& pitch)
		{
			for (const std::uint64_t id : document.GetChildren(parent))
			{
				Engine::EntityRecord& record = *document.Find(id);
				const bool folder = std::all_of(record.Components.begin(), record.Components.end(), [](const Engine::ComponentRecord& component) { return component.Type == "Transform" || component.Type == Engine::PrefabLinkType; });
				folder ? MakeRoomUnder(document, id, built, pitch) : MakeRoom(record, built, pitch);
			}
		}

		// What hangs on the fences goes with them.
		void RemoveCage(Engine::SceneDocument& document, std::uint64_t root)
		{
			for (const std::uint64_t id : document.GetSubtree(root))
			{
				const Engine::EntityRecord& record = *document.Find(id);
				GroundPiece piece;
				GroundLamp lamp;
				ReadPart(record, "Ground Piece", piece);
				ReadPart(record, "Ground Lamp", lamp);

				if (piece.Caged || lamp.Caged)
				{
					document.Remove(id);
				}
			}
		}

	} // namespace

	Engine::SceneDocument LayGround(int stadium, const Pitch& pitch)
	{
		const auto scene = ReadGroundScene(stadium);
		Engine::SceneDocument document = scene ? *scene : Engine::SceneDocument{};
		const Engine::EntityRecord* frame = FindFrame(document);
		const GroundSize size = GetNearestSize(stadium, pitch);

		// The smallest is what the scene has itself.
		if (size != GroundSize::Small || !frame)
		{
			std::string error;
			const auto files = GetGameFiles();
			const auto prefab = files ? files->ReadScene(GetGroundPrefab(stadium, size), &error) : std::nullopt;

			if (prefab)
			{
				if (frame)
				{
					for (const std::uint64_t id : document.GetSubtree(frame->Id))
					{
						document.Remove(id);
					}
				}

				std::unordered_map<std::uint64_t, std::uint64_t> ids;

				for (const Engine::EntityRecord& record : prefab->GetEntities())
				{
					ids.emplace(record.Id, document.NewId());
				}

				for (Engine::EntityRecord record : prefab->GetEntities())
				{
					Engine::RemapIds(record, ids);
					document.Insert(std::move(record));
				}
			}
			else
			{
				std::cerr << "[Strikers] " << GetGroundPrefab(stadium, size) << ": " << error << '\n';
			}

			frame = FindFrame(document);
		}

		if (frame)
		{
			if (!pitch.Walls)
			{
				RemoveCage(document, frame->Id);
			}

			GroundFrame built;
			ReadPart(*frame, "Ground Frame", built);

			if (GetOffset(built, pitch) > 0.001f)
			{
				MakeRoomUnder(document, frame->Id, built, pitch);
			}
		}

		return document;
	}

} // namespace SuperStrikers
