#include "Editor/App/Editor.h"
#include "Engine/Components/CameraComponent.h"
#include "Engine/Components/Light.h"
#include "Engine/Components/MeshRenderer.h"
#include "Engine/Components/SceneShapes.h"
#include "Engine/Components/Transform.h"
#include "Engine/Platform/AtomicFile.h"
#include "Engine/Platform/Window.h"
#include "Engine/Runtime/EngineStateMachine.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Physics/RigidBody.h"
#include "Engine/Systems/Renderer/Runtime/FrameRenderer.h"
#include "Engine/Systems/Renderer/Runtime/MaterialLibrary.h"
#include "Engine/Systems/Renderer/Runtime/ProceduralMeshes.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/SwimEngine.h"

#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

// The scene view: the picture is the engine's own, drawn into the part of the window the
// panel covers. Here are the camera, picking, handles and what is drawn over it.
namespace SwimEditor
{

	using Engine::EntityRecord;
	using Engine::OverlayColor;
	using Engine::SceneOverlay;
	using Swim::Platform::KeyCode;
	using Swim::Platform::PathFromUtf8;
	using Swim::Platform::PathToUtf8;

	namespace
	{

		constexpr float Pi = 3.14159265f;
		constexpr std::size_t MaxOutlines = 500; // Of the selected entities.
		constexpr float GridSize = 120.0f; // Metres, of the finer one.
		const OverlayColor SelectColor{ 0.02f, 0.35f, 1.0f, 1.0f };
		const OverlayColor HintColor{ 0.9f, 0.72f, 0.25f, 0.75f };
		const OverlayColor ColliderColor{ 0.12f, 0.85f, 0.35f, 0.8f };

		glm::vec3 At(const glm::mat4& matrix, const glm::vec3& p)
		{
			return glm::vec3(matrix * glm::vec4(p, 1.0f));
		}

		void DrawBox(SceneOverlay& overlay, const glm::mat4& matrix, const glm::vec3& low, const glm::vec3& high, const OverlayColor& color, float width)
		{
			glm::vec3 corners[8];

			for (int i = 0; i < 8; ++i)
			{
				corners[i] = At(matrix, { i & 1 ? high.x : low.x, i & 2 ? high.y : low.y, i & 4 ? high.z : low.z });
			}

			for (int i = 0; i < 8; ++i)
			{
				for (const int bit : { 1, 2, 4 })
				{
					if (!(i & bit))
					{
						overlay.Line(ToOverlay(corners[i]), ToOverlay(corners[i | bit]), color, width);
					}
				}
			}
		}

		void DrawCircle(SceneOverlay& overlay, const glm::vec3& center, const glm::vec3& u, const glm::vec3& v, const OverlayColor& color, float from = 0.0f,
			float to = 2.0f * Pi)
		{
			constexpr int steps = 48;
			glm::vec3 last = center + u * std::cos(from) + v * std::sin(from);

			for (int i = 1; i <= steps; ++i)
			{
				const float a = from + (to - from) * static_cast<float>(i) / steps;
				const glm::vec3 next = center + u * std::cos(a) + v * std::sin(a);
				overlay.Line(ToOverlay(last), ToOverlay(next), color, 1.5f);
				last = next;
			}
		}

		// The built-in shapes once more on the CPU, for picking exactly what is seen.
		const Engine::ProceduralMeshes::MeshData& ShapeMesh(std::uint8_t shape)
		{
			namespace Make = Engine::ProceduralMeshes;
			static const std::array<Make::MeshData, 7> meshes{ Make::MakeBox(), Make::MakeSphere(0.5f, 24, 12), Make::MakePlane(), Make::MakeCylinder(0.5f, 1.0f, 24),
				Make::MakeCone(0.5f, 1.0f, 24), Make::MakeTorus(0.4f, 0.15f, 32, 16), Make::MakeCapsule(0.25f, 0.5f, 24, 8) };
			return meshes[std::min<std::size_t>(shape, meshes.size() - 1)];
		}

		glm::vec3 Direction(float yaw, float pitch)
		{
			Engine::Camera camera;
			camera.SetYawPitch(yaw, pitch);
			return camera.GetForward();
		}

	} // namespace

	// --- The camera -------------------------------------------------------------------

	Engine::OverlayView Editor::GetOverlayView() const
	{
		const auto& camera = engine.GetCameraSystem()->GetCamera();
		Engine::OverlayView result;
		result.View = camera.GetViewRowMajor();
		result.Projection = camera.GetProjectionRowMajor();
		result.Width = std::max(1.0f, sceneArea.W * interfaceScale);
		result.Height = std::max(1.0f, sceneArea.H * interfaceScale);
		return result;
	}

	Point Editor::ToView(Point at) const
	{
		return { (at.X - sceneArea.X) * interfaceScale, (at.Y - sceneArea.Y) * interfaceScale };
	}

	Point Editor::Project(const glm::vec3& world, bool& visible) const
	{
		const auto pixels = Engine::ProjectToPixels(GetOverlayView(), ToOverlay(world));
		visible = pixels.has_value();
		return pixels ? Point{ sceneArea.X + (*pixels)[0] / interfaceScale, sceneArea.Y + (*pixels)[1] / interfaceScale } : Point{};
	}

	void Editor::UpdateCamera(double realDelta)
	{
		auto& cameras = *engine.GetCameraSystem();
		const bool game = playing && !startPlaying && !freeCamera;
		engine.SetCameraComponentsEnabled(playing && !startPlaying);

		if (sceneVisible)
		{
			const float width = std::max(1.0f, gui.GetSize().X);
			const float height = std::max(1.0f, gui.GetSize().Y);
			cameras.SetMainViewport({ sceneArea.X / width, sceneArea.Y / height, sceneArea.W / width, sceneArea.H / height });
			const Rect interfaces = GetUiArea();
			engine.GetUiRuntime()->SetSceneArea({ interfaces.X * interfaceScale, interfaces.Y * interfaceScale },
				{ interfaces.W * interfaceScale, interfaces.H * interfaceScale });
			cameras.GetCamera().SetAspect(sceneArea.W / std::max(1.0f, sceneArea.H));
		}

		if (game)
		{
			return;
		}

		// A model that is looked at by itself has no size before it is read.
		const bool sized = shownAsset.empty() || (scene && spawner && std::any_of(shownEntities.begin(), shownEntities.end(),
			[&](std::uint64_t id) { return Engine::GetShapeBounds(*scene, spawner->Find(id), &content).has_value(); }));

		if (framePrefab && sized && !opening && !contentStale && spawner && content.GetPendingCount() == 0)
		{
			FrameSelection();
			framePrefab = false;
			view = viewTarget.value_or(view);
			viewTarget.reset();
		}

		if (viewTarget)
		{
			// Most of the way in a quarter of a second, wherever it was.
			const float part = 1.0f - std::exp(-14.0f * static_cast<float>(realDelta));
			view.Position += (viewTarget->Position - view.Position) * part;
			float turn = viewTarget->Yaw - view.Yaw;
			turn -= 360.0f * std::round(turn / 360.0f);
			view.Yaw += turn * part;
			view.Pitch += (viewTarget->Pitch - view.Pitch) * part;
			view.Distance += (viewTarget->Distance - view.Distance) * part;

			if (glm::length(viewTarget->Position - view.Position) < 0.002f * std::max(1.0f, view.Distance) && std::abs(turn) < 0.05f)
			{
				view = *viewTarget;
				viewTarget.reset();
			}
		}

		ApplyView(cameras.GetCamera());
	}

	void Editor::ApplyView(Engine::Camera& camera) const
	{
		camera.SetFieldOfView(60.0f);
		camera.SetClipPlanes(0.05f, builders.empty() ? 2000.0f : 9000.0f); // What they make may be a landscape.
		camera.SetPosition(view.Position);
		camera.SetYawPitch(view.Yaw, view.Pitch);
	}

	void Editor::Navigate(const Rect& area, double realDelta)
	{
		auto& input = *engine.GetInputSystem();
		const bool over = gui.IsHovered(area);
		const auto begin = [&](int kind)
		{
			navigation = kind;
			viewTarget.reset();
			activePanel = "Scene";

			// The pointer does not run against the edge of the screen while it turns the view.
			if (engine.GetWindow() && kind == 1)
			{
				engine.GetWindow()->SetRelativeMouseMode(true);
			}
		};

		if (navigation == 0 && over && !gizmo.IsDragging() && !gui.WantsText())
		{
			if (gui.WasRightPressed())
			{
				begin(1);
			}
			else if (gui.WasMiddlePressed())
			{
				begin(2);
			}
		}

		const bool held = navigation == 1 ? gui.IsRightDown() : navigation == 2 ? gui.IsMiddleDown() : gui.IsMouseDown();

		if (navigation != 0 && !held)
		{
			if (engine.GetWindow() && navigation == 1)
			{
				engine.GetWindow()->SetRelativeMouseMode(false);
			}

			navigation = 0;
			SaveViewCamera();
		}

		const auto delta = input.GetMousePositionDelta();
		const float turn = static_cast<float>(settings.MouseSensitivity);
		const glm::vec3 forward = Direction(view.Yaw, view.Pitch);
		const glm::vec3 right = glm::normalize(glm::cross(forward, glm::vec3(0, 1, 0)));
		const glm::vec3 up = glm::cross(right, forward);

		if (navigation == 1)
		{
			view.Yaw -= delta.X * turn;
			view.Pitch = std::clamp(view.Pitch - delta.Y * turn, -89.0f, 89.0f);
			const auto axis = [&](KeyCode plus, KeyCode minus)
			{
				return (input.IsKeyDown(plus) ? 1.0f : 0.0f) - (input.IsKeyDown(minus) ? 1.0f : 0.0f);
			};
			const glm::vec3 wish = Direction(view.Yaw, view.Pitch) * axis(KeyCode::W, KeyCode::S) + right * axis(KeyCode::D, KeyCode::A) +
				glm::vec3(0, 1, 0) * axis(KeyCode::E, KeyCode::Q);

			if (gui.GetWheel() != 0.0f)
			{
				settings.CameraSpeed = std::clamp(settings.CameraSpeed * std::pow(1.2, static_cast<double>(gui.GetWheel())), MinCameraSpeed, MaxCameraSpeed);
				gui.EatWheel();
			}

			if (glm::length(wish) > 0.01f)
			{
				// Asked of the input itself: the interface hears no keys while the camera flies.
				const float speed = static_cast<float>(settings.CameraSpeed) * (input.IsControlDown() ? 8.0f : input.IsShiftDown() ? 3.0f : 1.0f);
				view.Position += glm::normalize(wish) * speed * static_cast<float>(std::min(realDelta, 0.1));
			}

			gui.SetCursor(Swim::Platform::CursorShape::Crosshair);
		}
		else if (navigation == 2)
		{
			const float perPixel = 2.0f * std::tan(glm::radians(30.0f)) * std::max(0.5f, view.Distance) / std::max(1.0f, area.H * interfaceScale);
			view.Position += (up * delta.Y - right * delta.X) * perPixel;
			gui.SetCursor(Swim::Platform::CursorShape::Move);
		}
		else if (navigation == 3)
		{
			const glm::vec3 pivot = view.Position + forward * view.Distance;
			view.Yaw -= delta.X * turn * 1.6f;
			view.Pitch = std::clamp(view.Pitch - delta.Y * turn * 1.6f, -89.0f, 89.0f);
			view.Position = pivot - Direction(view.Yaw, view.Pitch) * view.Distance;
		}
		else if (over && gui.GetWheel() != 0.0f)
		{
			viewTarget.reset();
			const float next = std::clamp(view.Distance * std::pow(0.86f, gui.GetWheel()), 0.3f, 2000.0f);
			view.Position += forward * (view.Distance - next);
			view.Distance = next;
			gui.EatWheel();
		}
	}

	void Editor::FrameSelection()
	{
		glm::vec3 low(1.0e30f);
		glm::vec3 high(-1.0e30f);
		const auto& document = session.GetDocument();
		const auto include = [&](std::uint64_t id)
		{
			if (const Curve* curve = GetCurve(id))
			{
				for (std::size_t i = 0; i < curve->Source.Points.size(); ++i)
				{
					const glm::vec3 p = At(curve->World, curve->Source.Points[i]);
					low = glm::min(low, p - 1.0f);
					high = glm::max(high, p + 1.0f);
				}

				return;
			}

			if (const auto marks = GetPlaceMarks(id); !marks.empty())
			{
				for (const PlaceMark& mark : marks)
				{
					low = glm::min(low, mark.At.Position - 12.0f);
					high = glm::max(high, mark.At.Position + 12.0f);
				}

				return;
			}

			const glm::mat4 matrix = LiveMatrix(id);
			const entt::entity entity = spawner ? spawner->Find(id) : entt::entity(entt::null);
			const auto bounds = scene && scene->IsValid(entity) ? Engine::GetShapeBounds(*scene, entity, &content) : std::nullopt;
			const glm::vec3 a = bounds ? bounds->first : glm::vec3(-0.5f);
			const glm::vec3 b = bounds ? bounds->second : glm::vec3(0.5f);

			for (int i = 0; i < 8; ++i)
			{
				const glm::vec3 p = At(matrix, { i & 1 ? b.x : a.x, i & 2 ? b.y : a.y, i & 4 ? b.z : a.z });
				low = glm::min(low, p);
				high = glm::max(high, p);
			}
		};

		if (GetEditedSpline() != 0 && !splinePoints.empty())
		{
			const Curve& curve = curves.at(splineEntity);

			for (const std::size_t point : splinePoints)
			{
				const glm::vec3 p = At(curve.World, curve.Source.Points[point]);
				const glm::vec3 room(std::max(6.0f, GetSplineWidth(splineEntity, point)));
				low = glm::min(low, p - room);
				high = glm::max(high, p + room);
			}
		}
		else if (selection.empty())
		{
			// The line that the game's code makes something of says the most about how big a scene
			// is that has no shapes of its own: a course, and not the sea it lies in.
			const auto made = framePrefab ? std::find_if(document.GetEntities().begin(), document.GetEntities().end(),
												[&](const EntityRecord& record)
												{
													return std::any_of(builders.begin(), builders.end(),
														[&](const auto& builder) { return builder->GetSplineWidth(record.Id) > 0.0f; });
												})
										  : document.GetEntities().end();

			for (const std::uint64_t id : shownAsset.empty() ? EntityIds() : shownEntities)
			{
				if (scene && spawner && Engine::GetShapeBounds(*scene, spawner->Find(id), &content))
				{
					include(id);
				}
			}

			for (const EntityRecord& record : document.GetEntities())
			{
				if (made != document.GetEntities().end() ? record.Id == made->Id : record.Find("Mesh") || record.Find("Model") || record.Find("Spline"))
				{
					include(record.Id);
				}
			}
		}

		for (const std::uint64_t id : splinePoints.empty() ? selection : EntityIds())
		{
			for (const std::uint64_t each : document.GetSubtree(id))
			{
				include(each);
			}
		}

		if (low.x > high.x)
		{
			return;
		}

		ViewCamera target = view;
		target.Distance = std::clamp(glm::length(high - low) * 0.5f / std::sin(glm::radians(30.0f)) * 1.15f, 1.0f, 3000.0f);
		target.Position = (low + high) * 0.5f - Direction(target.Yaw, target.Pitch) * target.Distance;
		viewTarget = target;
	}

	Editor::ViewCamera Editor::LookFrom(const glm::vec3& position, const glm::vec3& at)
	{
		const float distance = glm::length(at - position);
		ViewCamera result;
		result.Position = position;
		result.Distance = std::clamp(distance, 0.3f, 3000.0f);

		if (distance > 0.0001f)
		{
			Engine::Camera camera;
			camera.LookAt(position, at);
			result.Yaw = camera.GetYaw();
			result.Pitch = std::clamp(camera.GetPitch(), -89.0f, 89.0f);
		}

		return result;
	}

	void Editor::LoadViewCamera()
	{
		view = {};
		viewTarget.reset();

		if (scenePath.ends_with(Engine::PrefabExtension))
		{
			framePrefab = true; // Close to it, once its shapes are there; unless it was looked at before.
		}
		else
		{
			// As well for one that is lines and what code makes of them (a course).
			const auto& records = session.GetDocument().GetEntities();
			const auto has = [&](std::string_view type)
			{
				return std::any_of(records.begin(), records.end(), [&](const EntityRecord& record) { return record.Find(type) != nullptr; });
			};
			framePrefab = has("Spline") && !has("Camera");

			// Otherwise what its own camera sees, at first.
			for (const EntityRecord& record : records)
			{
				if (!framePrefab && record.Find("Camera"))
				{
					const glm::mat4 matrix = GetWorldMatrix(session.GetDocument(), record.Id);
					const glm::vec3 position(matrix[3]);
					view = LookFrom(position, position - glm::normalize(glm::vec3(matrix[2])) * 10.0f);
					break;
				}
			}
		}

		const auto text = Swim::Platform::ReadWholeTextFile(project->GetPrivateFolder() / "Views.json");
		const auto json = text ? Swim::Tooling::Json::TryParse(*text) : std::nullopt;

		if (json && (*json)[scenePath].GetArray().size() == 6)
		{
			float numbers[6];

			for (std::size_t i = 0; i < 6; ++i)
			{
				numbers[i] = (*json)[scenePath][i].AsFloat(0.0f);

				if (!std::isfinite(numbers[i]))
				{
					return;
				}
			}

			framePrefab = false;
			view = { { numbers[0], numbers[1], numbers[2] }, numbers[3], std::clamp(numbers[4], -89.0f, 89.0f), std::clamp(numbers[5], 0.3f, 3000.0f) };
		}
	}

	void Editor::SaveViewCamera()
	{
		if (!project || scenePath.empty())
		{
			return;
		}

		using Swim::Tooling::Json;
		const auto file = project->GetPrivateFolder() / "Views.json";
		const auto text = Swim::Platform::ReadWholeTextFile(file);
		Json json = text ? Json::TryParse(*text).value_or(Json::MakeObject()) : Json::MakeObject();

		if (!json.IsObject())
		{
			json = Json::MakeObject();
		}

		Json numbers = Json::MakeArray();

		for (const float number : { view.Position.x, view.Position.y, view.Position.z, view.Yaw, view.Pitch, view.Distance })
		{
			numbers.Push(Json(number));
		}

		json[scenePath] = std::move(numbers);
		Swim::Platform::WriteFileAtomic(file, json.Dump(2) + "\n");
	}

	// --- Picking ----------------------------------------------------------------------

	glm::mat4 Editor::LiveMatrix(std::uint64_t id) const
	{
		if (playing && spawner && scene && !PlaysAnother())
		{
			const entt::entity entity = spawner->Find(id);

			if (scene->IsValid(entity))
			{
				if (const auto* transform = scene->GetRegistry().try_get<Engine::Transform>(entity))
				{
					return transform->GetWorldMatrix(scene->GetRegistry());
				}
			}
		}

		return GetWorldMatrix(session.GetDocument(), id);
	}

	Engine::Ray Editor::PointerRay(Point at) const
	{
		const Point pixel = ToView(at);
		const auto ray = Engine::PointerRay(GetOverlayView(), pixel.X, pixel.Y);
		return { ToVec(ray.Origin), ToVec(ray.Direction) };
	}

	bool Editor::HasBody(const EntityRecord& record)
	{
		return record.Find("Mesh") || record.Find("Model");
	}

	bool Editor::HasIcon(const EntityRecord& record)
	{
		const auto& document = session.GetDocument();

		if (parentsRevision != session.GetRevision() || parents.empty())
		{
			parentsRevision = session.GetRevision();
			parents = { 0 };

			for (const EntityRecord& entity : document.GetEntities())
			{
				parents.insert(entity.Parent);
			}

			// A scene with a whole city in it marks what is near; a small one marks everything.
			iconReach = document.GetEntities().size() > 400 ? 60.0f : 1.0e30f;
		}

		// Folders for other entities mark no place of their own.
		const bool folder = record.Components.size() <= 1 && parents.contains(record.Id);
		return !HasBody(record) && (!folder || IsSelected(record.Id)) && document.IsEnabled(record.Id);
	}

	bool Editor::IsIconNear(const EntityRecord& record, float away)
	{
		// Bare collision boxes stand everywhere in such a scene: only those right here.
		const bool bare = std::ranges::all_of(record.Components, [](const auto& component) { return component.Type == "Transform" || component.Type == "Rigidbody"; });
		return IsSelected(record.Id) || away < iconReach * (bare ? 0.15f : 1.0f);
	}

	std::uint64_t Editor::PickEntity(Point at, float* distance)
	{
		if (!scene || !spawner)
		{
			return 0;
		}

		// Lines next, and what is solid last.
		const auto solid = [&]
		{
			float best = 0.0f;
			const std::uint64_t picked = PickBody(PointerRay(at), best);
			(distance ? *distance : best) = best;
			return picked;
		};

		const auto& document = session.GetDocument();

		// The little pictures lie over everything, the nearest on top.
		if (!distance && settings.ShowIcons)
		{
			std::uint64_t nearest = 0;
			float best = 1.0e30f;

			for (const EntityRecord& record : document.GetEntities())
			{
				if (HasIcon(record))
				{
					const glm::vec3 position = GetMarkPosition(record);
					bool visible = false;
					const Point point = Project(position, visible);
					const float away = glm::length(position - engine.GetCameraSystem()->GetCamera().GetPosition());

					if (visible && std::abs(point.X - at.X) <= 13.0f && std::abs(point.Y - at.Y) <= 13.0f && away < best && IsIconNear(record, away))
					{
						best = away;
						nearest = record.Id;
					}
				}
			}

			if (nearest != 0)
			{
				return nearest;
			}

			UpdateCurves();

			for (const auto& [id, curve] : curves)
			{
				if (const auto hit = !playing && document.IsEnabled(id) ? PickCurve(curve, at) : std::nullopt; hit && hit->second < best)
				{
					best = hit->second;
					nearest = id;
				}
			}

			if (nearest != 0)
			{
				return nearest;
			}
		}

		return solid();
	}

	std::uint64_t Editor::PickBody(const Engine::Ray& ray, float& distance, std::uint64_t except)
	{
		float best = 1.0e30f;
		std::uint64_t picked = 0;

		if (!scene || !spawner)
		{
			distance = best;
			return 0;
		}

		const auto& document = session.GetDocument();

		for (const EntityRecord& record : document.GetEntities())
		{
			const entt::entity entity = spawner->Find(record.Id);

			if (!scene->IsValid(entity) || !HasBody(record) || record.Id == except)
			{
				continue;
			}

			const auto bounds = Engine::GetShapeBounds(*scene, entity, &content);

			if (!bounds)
			{
				continue;
			}

			// In its own space, with the direction left as long as it comes out: distances along
			// the ray stay the world's.
			const glm::mat4 inverse = glm::inverse(LiveMatrix(record.Id));
			const Engine::Ray local{ At(inverse, ray.Origin), glm::vec3(inverse * glm::vec4(ray.Direction, 0.0f)) };

			if (!std::isfinite(local.Direction.x) || glm::length(local.Direction) < 1.0e-12f)
			{
				continue;
			}

			const glm::vec3 slack = (bounds->second - bounds->first) * 0.001f + 1.0e-4f;
			const auto box = Engine::RayQueries::Aabb(local, bounds->first - slack, bounds->second + slack);

			if (!box)
			{
				continue;
			}

			const auto* shape = scene->GetRegistry().try_get<Engine::MeshShape>(entity);

			if (!shape)
			{
				if (box->T < best)
				{
					best = box->T; // Models by their box.
					picked = record.Id;
				}

				continue;
			}

			const auto& mesh = ShapeMesh(shape->Shape);
			const auto corner = [&](std::size_t index)
			{
				const auto& p = mesh.Vertices[mesh.Indices[index]].Position;
				return glm::vec3(p[0], p[1], p[2]);
			};

			for (std::size_t i = 0; i + 2 < mesh.Indices.size(); i += 3)
			{
				const auto hit = Engine::RayQueries::Triangle(local, corner(i), corner(i + 1), corner(i + 2));

				if (hit && hit->T < best)
				{
					best = hit->T;
					picked = record.Id;
				}
			}
		}

		distance = best;
		return picked;
	}

	std::optional<float> Editor::MeetGround(const Engine::Ray& ray) const
	{
		for (const auto& builder : builders)
		{
			// In steps that grow with the way, and then in halves of the last one.
			float last = 0.0f;

			for (float t = 1.0f; t < 6000.0f; t += std::max(1.0f, t * 0.02f))
			{
				const glm::vec3 p = ray.At(t);
				const auto height = builder->GetGround(p.x, p.z);

				if (!height || p.y > *height)
				{
					last = t;
					continue;
				}

				for (int i = 0; i < 12; ++i)
				{
					const float middle = (last + t) * 0.5f;
					const glm::vec3 q = ray.At(middle);
					const auto there = builder->GetGround(q.x, q.z);
					(there && q.y <= *there ? t : last) = middle;
				}

				return t;
			}
		}

		return std::nullopt;
	}

	glm::vec3 Editor::PlaceAt(Point at)
	{
		float distance = 0.0f;
		const Engine::Ray ray = PointerRay(at);

		const bool solid = PickEntity(at, &distance) != 0;

		if (const auto made = MeetGround(ray); made && (!solid || *made < distance))
		{
			return ray.At(*made);
		}

		if (solid && distance < 200.0f)
		{
			return ray.At(distance);
		}

		const auto ground = Engine::RayQueries::Plane(ray, glm::vec3(0.0f), glm::vec3(0, 1, 0));
		return ground && ground->T < 200.0f ? ground->Point : ray.At(10.0f);
	}

	glm::vec3 Editor::GetViewFocus()
	{
		if (sceneArea.W < 1.0f)
		{
			return glm::vec3(0.0f, 0.5f, 0.0f);
		}

		// Half a metre up: the shapes are a metre high and stand on what is there.
		const glm::vec3 place = PlaceAt({ sceneArea.X + sceneArea.W * 0.5f, sceneArea.Y + sceneArea.H * 0.5f });
		return glm::round((place + glm::vec3(0.0f, 0.5f, 0.0f)) * 100.0f) / 100.0f;
	}

	void Editor::DropAsset(const std::string& path, Point at)
	{
		if (!path.starts_with("Assets/"))
		{
			const Asset* asset = FindAsset(path);

			if (asset && asset->Extension == Engine::SceneExtension)
			{
				OpenAsset(Asset(*asset));
			}

			return;
		}

		if (!CanEdit())
		{
			return;
		}

		const std::size_t dot = path.rfind('.');
		const std::string extension = dot == std::string::npos ? std::string() : path.substr(dot);

		if (extension == Engine::MaterialExtension)
		{
			float distance = 0.0f;
			const std::uint64_t id = PickEntity(at, &distance);

			if (id != 0 && session.GetDocument().Find(id)->Find("Mesh"))
			{
				GiveMaterial(id, path);
				Select({ id });
			}
			else
			{
				Say("Drop a material on a shape.");
			}
		}
		else if (HasStage(extension) && (extension == ".png" || extension == ".jpg" || extension == ".jpeg" || extension == ".tga" || extension == ".bmp") &&
			(IsUiStage() || PickUi(at) != 0))
		{
			const EditScope scope(session, "Place Picture");

			if (const std::uint64_t id = CreateUi("Picture", 0); id != 0)
			{
				EntityRecord record = *session.GetDocument().Find(id);
				record.Name = UniqueName(session.GetDocument(), PathToUtf8(PathFromUtf8(path).stem()));
				SetField(record.Find("UI Picture")->Fields, "Image", Engine::Value::MakeAsset(path.substr(7)));
				session.Put(std::move(record));
			}
		}
		else
		{
			PlaceAsset(path, { PlaceAt(at), glm::vec3(0.0f), glm::vec3(1.0f) }, 0);
		}
	}

	// --- Handles ----------------------------------------------------------------------

	std::optional<Gizmo::Frame> Editor::GetGizmoFrame()
	{
		if (selection.empty() || playing || tool == Tool::Select || !plugins.GetTool().empty() ||
			std::any_of(selection.begin(), selection.end(), [this](std::uint64_t id) { return GetUiRect(id).has_value(); }))
		{
			return std::nullopt;
		}

		if (GetEditedSpline() != 0 && !splinePoints.empty())
		{
			return GetPointsFrame();
		}

		if (shownFrame && shownFrameRevision == session.GetRevision() && shownFrameTool == std::pair(tool, worldAxes) && shownFrameIds == selection)
		{
			return shownFrame;
		}

		shownFrame.reset();
		const auto& document = session.GetDocument();
		Gizmo::Frame frame;
		int count = 0;

		for (const std::uint64_t id : selection)
		{
			// What lies along a spline is moved along it, not about.
			if (document.IsEnabled(id) && GetPlaceMarks(id).empty())
			{
				frame.Origin += glm::vec3(GetWorldMatrix(document, id)[3]);
				++count;
			}
		}

		if (count == 0)
		{
			return std::nullopt;
		}

		frame.Origin /= static_cast<float>(count);

		// Sizes are along an entity's own axes, whatever is chosen.
		if (!worldAxes || tool == Tool::Scale)
		{
			const glm::mat4 matrix = GetWorldMatrix(document, selection.back());

			for (int i = 0; i < 3; ++i)
			{
				const glm::vec3 axis(matrix[i]);
				frame.Axes[i] = glm::length(axis) > 1.0e-8f ? glm::normalize(axis) : frame.Axes[i];
			}
		}

		shownFrameRevision = session.GetRevision();
		shownFrameIds = selection;
		shownFrameTool = { tool, worldAxes };
		shownFrame = frame;
		return frame;
	}

	void Editor::BeginGizmo(Point at)
	{
		const auto frame = GetGizmoFrame();

		if (!frame)
		{
			return;
		}

		gizmoTargets.clear();
		const auto& document = session.GetDocument();

		if (GetEditedSpline() != 0 && !splinePoints.empty())
		{
			splineStart = curves.at(splineEntity).Source;
			splineWidths.clear();

			for (std::size_t i = 0; i < splineStart.Points.size(); ++i)
			{
				splineWidths.push_back(GetSplineWidth(splineEntity, i));
			}
		}

		for (const std::uint64_t id : TopmostOf(document, selection))
		{
			const EntityRecord& record = *document.Find(id);
			gizmoTargets.push_back({ id, GetWorldMatrix(document, id), record.Parent ? GetWorldMatrix(document, record.Parent) : glm::mat4(1.0f),
				GetPlacement(record) });
		}

		session.Seal();
		gizmoFrame = *frame;
		const Point pixel = ToView(at);
		gizmo.Begin(GetOverlayView(), *frame, tool, pixel.X, pixel.Y);
	}

	void Editor::UseGizmo()
	{
		const Point pixel = ToView(gui.GetMouse());
		const bool snap = settings.SnapOn != gui.IsControl();
		Gizmo::Snapping steps;

		if (snap)
		{
			steps = { static_cast<float>(settings.SnapMove), static_cast<float>(settings.SnapAngle), static_cast<float>(settings.SnapScale) };
		}

		const Gizmo::Change change = gizmo.Drag(GetOverlayView(), pixel.X, pixel.Y, steps);

		if (GetEditedSpline() != 0 && !splinePoints.empty())
		{
			TurnSpline(change);
			return;
		}

		const auto& axes = gizmoFrame.Axes;
		const glm::vec3 origin = gizmoFrame.Origin;
		const char* what = tool == Tool::Rotate ? "Rotate " : tool == Tool::Scale ? "Scale " : "Move ";
		std::vector<EntityRecord> records;

		for (const GizmoTarget& target : gizmoTargets)
		{
			const EntityRecord* record = session.GetDocument().Find(target.Id);

			if (!record)
			{
				continue;
			}

			Placement next = target.Local;
			const glm::mat4 toParent = glm::inverse(target.Parent);
			const glm::vec3 position(target.World[3]);

			if (tool == Tool::Move)
			{
				next.Position = At(toParent, position + change.Move);
			}
			else if (tool == Tool::Rotate)
			{
				const glm::mat4 turn = glm::rotate(glm::mat4(1.0f), glm::radians(change.Degrees), change.Axis);
				const glm::mat4 world = glm::translate(glm::mat4(1.0f), origin) * turn * glm::translate(glm::mat4(1.0f), -origin) * target.World;
				const Placement placed = ToPlacement(toParent * world, target.Local.Euler);
				next.Position = gizmoTargets.size() > 1 ? placed.Position : target.Local.Position;
				next.Euler = change.Degrees == 0.0f ? target.Local.Euler : placed.Euler;
			}
			else
			{
				next.Scale = target.Local.Scale * change.Scale;
				const glm::vec3 offset = glm::transpose(axes) * (position - origin);
				next.Position = gizmoTargets.size() > 1 ? At(toParent, origin + axes * (offset * change.Scale)) : target.Local.Position;
			}

			EntityRecord copy = *record;
			SetPlacement(copy, next);
			records.push_back(std::move(copy));
		}

		char text[96];

		if (tool == Tool::Move)
		{
			std::snprintf(text, sizeof(text), "%.2f   %.2f   %.2f m", change.Move.x, change.Move.y, change.Move.z);
		}
		else if (tool == Tool::Rotate)
		{
			std::snprintf(text, sizeof(text), "%.1f\xC2\xB0", change.Degrees);
		}
		else
		{
			std::snprintf(text, sizeof(text), "x %.2f   %.2f   %.2f", change.Scale.x, change.Scale.y, change.Scale.z);
		}

		gizmoReadout = text;
		const std::string label = what + (records.size() == 1 ? records.front().Name : std::to_string(records.size()) + " entities");
		Defer(
			[this, records = std::move(records), label]
			{
				if (gizmo.IsDragging() || gizmoEnding)
				{
					const EditScope scope(session, label, "gizmo");

					for (const EntityRecord& record : records)
					{
						session.Put(record);
					}
				}
			});
	}

	// --- The panel --------------------------------------------------------------------

	void Editor::SceneStrip(Rect bar)
	{
		gui.Fill(bar, Style::Panel);
		// Lit while the keyboard and mouse are the game's.
		gui.Fill({ bar.X, bar.Bottom() - 1, bar.W, 1 }, gameHasInput ? Style::Accent : Style::Border);
		bar = bar.Inset(6, 3);
		StageBar(bar);
		const auto button = [&](const char* label, bool right, const char* tip, bool on, auto action)
		{
			const float width = gui.MeasureText(label) + 20.0f;

			if (bar.W < width + 4.0f)
			{
				return;
			}

			const Rect place = right ? bar.CutRight(width) : bar.CutLeft(width);
			right ? bar.CutRight(4) : bar.CutLeft(4);

			if (gui.Button(label, place, true, on))
			{
				Defer(action);
			}

			gui.Tooltip(place, tip);
		};
		const auto keyed = [this](std::string text, ViewMode mode)
		{
			const std::string key = GetViewKeyName(mode);
			return key.empty() ? text : text + " (" + key + ")";
		};
		const bool large = modes.Get() == ViewMode::Maximized;
		button("Full Screen", true, keyed("Only the picture, over the whole screen. The same key or Shift+Esc leaves it", ViewMode::FullScreen).c_str(), false,
			[this] { SetViewMode(ViewMode::FullScreen); });
		button(large ? "Normal Size" : "Maximize", true,
			keyed(large ? "Back among the other panels" : "The picture over the whole window; menus, tabs and Play stay", ViewMode::Maximized).c_str(), large,
			[this] { ToggleViewMode(ViewMode::Maximized); });

		if (playing)
		{
			button(freeCamera ? "Game Camera" : "Free Camera", true, freeCamera ? "Back to what the game shows" : "Look around while the game goes on, or while it is paused",
				freeCamera, [this] { SetFreeCamera(!freeCamera); });
		}
		else
		{
			button("Animate", true, "Lets things that move by themselves do so while you edit. Nothing of it is saved.", animated, [this] { SetAnimated(!animated); });
		}

		if (!playing && IsUiStage())
		{
			const auto menu = [&](const char* name, const std::string& label, const char* tip, std::vector<Gui::MenuItem> items)
			{
				const float width = gui.MeasureText(label) + 20.0f;

				if (bar.W < width + 4.0f)
				{
					return;
				}

				const Rect place = bar.CutRight(width);
				bar.CutRight(4);

				if (gui.Button(label, place))
				{
					gui.OpenPopup(name, place);
				}

				gui.Tooltip(place, tip);
				gui.Menu(name, items);
			};
			menu("UiMotion", "Motion", "Shows how it comes, goes and moves", MakeMotionMenu());
			menu("UiAspect", std::string("Screen: ") + GetAspectName(), "How it fits screens of other shapes", MakeAspectMenu());
		}
		else if (!playing || freeCamera)
		{
			char speed[48];
			std::snprintf(speed, sizeof(speed), "%.3g m/s", settings.CameraSpeed);
			button(speed, true, "How fast the camera flies: the wheel changes it while flying, Shift is 3 and Ctrl 8 times as fast. Click for 8 m/s.", false,
				[this] { settings.CameraSpeed = EditorSettings().CameraSpeed; });
		}

		const bool seen = !playing || IsGameSceneActive() || (scene &&
			std::any_of(scene->GetRegistry().view<Engine::CameraComponent>().begin(), scene->GetRegistry().view<Engine::CameraComponent>().end(),
				[this](entt::entity entity)
				{
					return scene->GetRegistry().get<Engine::CameraComponent>(entity).Active;
				}));
		const std::string_view hint = !playing && IsUiStage() ? "Drag to move, handles to size, arrows to nudge, Alt+click for what it is in"
			: !playing || freeCamera ? "Right mouse and WASD to fly"
			: engine.IsFrozen()								 ? "Paused"
			: !seen && builders.empty()						 ? "The scene has no active Camera"
			: gameHasInput									 ? "Shift+Esc: keyboard and mouse back to the editor"
															 : "Click the picture to play";
		gui.Text(hint, bar.Inset(4, 0), gameHasInput ? Style::Text : Style::TextDim, Align::Left, Style::SmallSize);
	}

	void Editor::ScenePanel(const Rect& whole)
	{
		Rect area = whole;

		if (!modes.IsFull())
		{
			SceneStrip(area.CutTop(28));
		}

		sceneArea = area;
		sceneVisible = true;
		const bool editing = !playing || freeCamera;
		gui.PushClip(area);

		if (!shownAsset.empty() && ShownAssetView(area))
		{
			gui.PopClip();
			return;
		}

		if (editing && !IsUiStage())
		{
			OrientationWidget(area);
			DrawEntityIcons();
			DrawSplinePoints();
		}

		const Interaction it = gui.Interact("View", area);
		sceneHovered = gui.IsHovered(area);

		if (editing || navigation != 0)
		{
			Navigate(area, engineDelta);
		}

		if (!editing)
		{
			if (it.Pressed && !gameHasInput)
			{
				SetPlayInput(true);
			}

			gui.PopClip();
			return;
		}

		if (navigation == 0 && !gui.GetDrag() && !gizmo.IsDragging() && UseUi(it))
		{
			gui.PopClip();
			return;
		}

		if (navigation == 0 && !gui.GetDrag() && animation.UseView(it))
		{
			gui.PopClip();
			return;
		}

		const Point pixel = ToView(gui.GetMouse());
		const auto frame = GetGizmoFrame();
		gizmoEnding = false;

		if (!gizmo.IsDragging())
		{
			if (frame && gui.IsHovered(area) && navigation == 0 && !gui.IsAlt() && !it.Dragging && !gui.GetDrag() && !IsOverSplineDot(gui.GetMouse()))
			{
				gizmo.Hover(GetOverlayView(), *frame, tool, pixel.X, pixel.Y);
			}
			else
			{
				gizmo.ClearHover();
			}
		}

		const bool free = gui.IsHovered(area) && navigation == 0 && !gui.IsAlt() && !gui.GetDrag() && !gizmo.IsHovered() && !gizmo.IsDragging();

		bool taken = false;

		if (it.Pressed && gui.IsAlt())
		{
			navigation = 3;
			viewTarget.reset();
		}
		else if (!plugins.GetTool().empty() && !playing)
		{
			const Point mouse = gui.GetMouse();
			ScenePointer pointer{ .Pointer = it, .At = mouse, .Ray = PointerRay(mouse), .Free = free };

			if (free || it.Held || it.Released)
			{
				pointer.Entity = PickEntity(mouse);
				pointer.Place = PlaceAt(mouse);
			}

			taken = plugins.UseTool(gui, pointer);
		}
		else if (UseSplineTool(it, free))
		{
		}
		else if (it.Pressed && gizmo.IsHovered() && frame)
		{
			BeginGizmo(gui.GetMouse());
		}
		else if (it.DragStarted && navigation == 0 && !gizmo.IsDragging())
		{
			marquee = Point{ gui.GetMouse().X - it.Delta.X, gui.GetMouse().Y - it.Delta.Y };
		}

		if (gizmo.IsDragging())
		{
			if (gui.KeyPressed(KeyCode::Escape))
			{
				gizmo.End();
				Defer([this] { session.Abandon("gizmo"); });
			}
			else
			{
				UseGizmo();

				if (it.Released || !gui.IsMouseDown())
				{
					gizmoEnding = true; // The last step still counts.
					gizmo.End();
					Defer([this] { session.Seal(); });
				}
			}
		}
		else if (marquee)
		{
			const Point mouse = gui.GetMouse();
			const Rect box{ std::min(marquee->X, mouse.X), std::min(marquee->Y, mouse.Y), std::abs(mouse.X - marquee->X), std::abs(mouse.Y - marquee->Y) };
			gui.Box(box, WithAlpha(Style::Accent, 0.14f), Style::Accent);

			if (gui.KeyPressed(KeyCode::Escape))
			{
				marquee.reset();
			}
			else if (!gui.IsMouseDown())
			{
				const bool more = gui.IsShift() || gui.IsControl();
				PointIds points = more ? splinePoints : PointIds();
				bool any = false;

				// Points of the line that is being worked on come first.
				if (const std::uint64_t id = GetEditedSpline(); id != 0)
				{
					const Curve& curve = curves.at(id);

					for (std::size_t point = 0; point < curve.Source.Points.size(); ++point)
					{
						bool visible = false;
						const Point place = Project(At(curve.World, curve.Source.Points[point]), visible);

						if (visible && box.Contains(place))
						{
							any = true;

							if (std::find(points.begin(), points.end(), point) == points.end())
							{
								points.push_back(point);
							}
						}
					}
				}

				if (any)
				{
					SelectPoints(std::move(points));
					marquee.reset();
					gui.PopClip();
					return;
				}

				EntityIds ids = more ? selection : EntityIds();
				const std::unordered_set<std::uint64_t> before(ids.begin(), ids.end());

				for (const EntityRecord& record : session.GetDocument().GetEntities())
				{
					bool visible = false;
					const Point point = Project(GetMarkPosition(record), visible);

					if (visible && box.Contains(point) && session.GetDocument().IsEnabled(record.Id) && !before.contains(record.Id))
					{
						ids.push_back(record.Id);
					}
				}

				Select(std::move(ids));
				marquee.reset();
			}
		}
		else if (it.Clicked && navigation == 0 && !taken)
		{
			const std::uint64_t id = PickEntity(gui.GetMouse());

			if (gui.IsShift() || gui.IsControl())
			{
				EntityIds next = selection;
				const auto found = std::find(next.begin(), next.end(), id);

				if (found != next.end())
				{
					next.erase(found);
				}
				else if (id != 0)
				{
					next.push_back(id);
				}

				Select(std::move(next));
			}
			else
			{
				Select(id != 0 ? EntityIds{ id } : EntityIds());
			}

			revealEntity = id;
		}

		if (gizmo.IsDragging() && !gizmoReadout.empty())
		{
			const Rect tag{ gui.GetMouse().X + 18, gui.GetMouse().Y + 16, gui.MeasureText(gizmoReadout) + 14, 20 };
			gui.Fill(tag, Hex(0x000000, 0.75f), Style::Radius);
			gui.Text(gizmoReadout, tag, Style::TextStrong, Align::Center);
		}

		if (const DragPayload* drag = gui.GetDrag(); drag && drag->Type == "asset")
		{
			const std::string path = drag->Data;
			const int over = gui.DropTarget(area, "asset");

			if (over != 0)
			{
				gui.Box(area, Color{ 0, 0, 0, 0 }, Style::Accent, 0.0f, 2.0f);
			}

			if (over == 2)
			{
				Defer([this, path, at = gui.GetMouse()] { DropAsset(path, at); });
			}
		}

		gui.PopClip();
	}

	void Editor::DrawEntityIcons()
	{
		if (!settings.ShowIcons)
		{
			return;
		}

		const auto& document = session.GetDocument();

		for (const EntityRecord& record : document.GetEntities())
		{
			if (!HasIcon(record))
			{
				continue;
			}

			bool visible = false;
			const glm::vec3 position = GetMarkPosition(record);
			const Point point = Project(position, visible);

			if (!visible || !sceneArea.Contains(point) || !IsIconNear(record, glm::length(position - engine.GetCameraSystem()->GetCamera().GetPosition())))
			{
				continue;
			}

			const bool selected = IsSelected(record.Id);

			if (selected && !playing && (tool != Tool::Select || GetCurve(record.Id)))
			{
				continue; // The handles are there.
			}

			const Rect rect{ point.X - 12, point.Y - 12, 24, 24 };
			gui.Fill(rect.Inset(-1, -1), Hex(0x000000, 0.45f), 13.0f);
			gui.DrawIcon(IconOf(record), rect, selected ? Style::AccentBright : Style::Text);
		}
	}

	void Editor::OrientationWidget(const Rect& area)
	{
		// Three axes in the corner; a click on one looks along it.
		const Point center{ area.Right() - 50, area.Y + 50 };
		const auto& camera = engine.GetCameraSystem()->GetCamera();
		const glm::vec3 right = camera.GetRight();
		const glm::vec3 up = camera.GetUp();
		const glm::vec3 forward = camera.GetForward();
		const Color* colors[3] = { &Style::AxisX, &Style::AxisY, &Style::AxisZ };
		constexpr const char* names[3] = { "X", "Y", "Z" };
		constexpr std::pair<float, float> looks[6] = { { 90.0f, 0.0f }, { -90.0f, 0.0f }, { 0.0f, -89.0f }, { 0.0f, 89.0f }, { 0.0f, 0.0f }, { 180.0f, 0.0f } };
		std::array<int, 6> order{ 0, 1, 2, 3, 4, 5 };
		const auto depth = [&](int end)
		{
			return forward[end / 2] * (end % 2 == 0 ? 1.0f : -1.0f);
		};
		std::sort(order.begin(), order.end(),
			[&](int a, int b)
			{
				return depth(a) > depth(b);
			});
		gui.PushId("Axes");

		for (const int end : order)
		{
			const int axis = end / 2;
			const float sign = end % 2 == 0 ? 1.0f : -1.0f;
			const Point tip{ center.X + right[axis] * sign * 32.0f, center.Y - up[axis] * sign * 32.0f };
			const float radius = sign > 0.0f ? 8.5f : 5.0f;
			const Rect ball{ tip.X - radius, tip.Y - radius, radius * 2, radius * 2 };
			const float dim = 0.55f + 0.45f * std::clamp(0.5f - depth(end) * 0.5f, 0.0f, 1.0f);
			const Interaction it = gui.Interact(std::string(sign > 0.0f ? "+" : "-") + names[axis], ball);

			if (sign > 0.0f)
			{
				gui.Fill(ball, it.Hovered ? Style::TextStrong : Color{ colors[axis]->R * dim, colors[axis]->G * dim, colors[axis]->B * dim, 1.0f }, radius);
				gui.Text(names[axis], ball, Hex(0x000000), Align::Center, 10.0f, Font::Bold);
			}
			else
			{
				gui.Box(ball, Hex(0x000000, 0.6f), it.Hovered ? Style::TextStrong : WithAlpha(*colors[axis], dim), radius, 1.5f);
			}

			if (it.Clicked)
			{
				ViewCamera target = view;
				const glm::vec3 pivot = view.Position + Direction(view.Yaw, view.Pitch) * view.Distance;
				target.Yaw = looks[end].first;
				target.Pitch = looks[end].second;
				target.Position = pivot - Direction(target.Yaw, target.Pitch) * target.Distance;
				viewTarget = target;
			}
		}

		gui.PopId();
	}

	// --- Over the picture -------------------------------------------------------------

	void Editor::DrawSceneOverlay()
	{
		auto& renderer = *engine.GetRenderer();
		renderer.ClearOverlay();

		if (!scene || !sceneVisible)
		{
			return;
		}

		const bool editing = !playing || freeCamera;
		UpdateGrid(editing && settings.ShowGrid && !IsUiStage());

		if (!editing || IsUiStage())
		{
			return;
		}

		SceneOverlay overlay;
		const auto& document = session.GetDocument();
		const auto& registry = scene->GetRegistry();

		// The lines of the widget in the corner.
		{
			const Point center = ToView({ sceneArea.Right() - 50, sceneArea.Y + 50 });
			const auto overlayView = GetOverlayView();
			const auto unproject = [&](float x, float y)
			{
				const auto ray = Engine::PointerRay(overlayView, x, y);
				return ToOverlay(ToVec(ray.Origin) + ToVec(ray.Direction) * 0.5f);
			};
			const auto& camera = engine.GetCameraSystem()->GetCamera();
			const Color* colors[3] = { &Style::AxisX, &Style::AxisY, &Style::AxisZ };

			for (int axis = 0; axis < 3; ++axis)
			{
				const float x = camera.GetRight()[axis] * 25.0f * interfaceScale;
				const float y = -camera.GetUp()[axis] * 25.0f * interfaceScale;
				overlay.Line(unproject(center.X, center.Y), unproject(center.X + x, center.Y + y), { colors[axis]->R, colors[axis]->G, colors[axis]->B, 0.9f },
					2.0f * interfaceScale);
			}
		}

		// Thousands of boxes over each other say nothing, and take their time.
		for (const std::uint64_t id : std::span(selection).first(std::min(selection.size(), MaxOutlines)))
		{
			const entt::entity entity = spawner->Find(id);

			if (!scene->IsValid(entity))
			{
				continue;
			}

			const EntityRecord& record = *document.Find(id);
			const glm::mat4 matrix = LiveMatrix(id);
			const glm::vec3 position(matrix[3]);
			glm::mat3 turn(1.0f);

			for (int i = 0; i < 3; ++i)
			{
				const glm::vec3 axis(matrix[i]);
				turn[i] = glm::length(axis) > 1.0e-8f ? glm::normalize(axis) : turn[i];
			}

			if (const auto bounds = HasBody(record) ? Engine::GetShapeBounds(*scene, entity, &content) : std::nullopt)
			{
				DrawBox(overlay, matrix, bounds->first, bounds->second, SelectColor, 2.0f * interfaceScale);
			}

			if (const auto* light = registry.try_get<Engine::Light>(entity))
			{
				const glm::vec3 forward = -turn[2];

				if (light->Kind == Engine::LightKind::Point)
				{
					for (int i = 0; i < 3; ++i)
					{
						DrawCircle(overlay, position, glm::mat3(1.0f)[i] * light->Range, glm::mat3(1.0f)[(i + 1) % 3] * light->Range, HintColor);
					}
				}
				else if (light->Kind == Engine::LightKind::Spot)
				{
					const float reach = std::cos(light->OuterCone) * light->Range;
					const float radius = std::sin(light->OuterCone) * light->Range;
					DrawCircle(overlay, position + forward * reach, turn[0] * radius, turn[1] * radius, HintColor);

					for (int i = 0; i < 4; ++i)
					{
						const float a = static_cast<float>(i) * Pi * 0.5f;
						overlay.Line(ToOverlay(position), ToOverlay(position + forward * reach + (turn[0] * std::cos(a) + turn[1] * std::sin(a)) * radius), HintColor,
							1.5f);
					}
				}
				else
				{
					for (int i = 0; i < 9; ++i)
					{
						const float a = static_cast<float>(i) * Pi / 4.0f;
						const glm::vec3 from = position + (i < 8 ? (turn[0] * std::cos(a) + turn[1] * std::sin(a)) * 0.45f : glm::vec3(0.0f));
						overlay.Line(ToOverlay(from), ToOverlay(from + forward * (i < 8 ? 1.4f : 2.4f)), HintColor, 1.5f);
					}
				}
			}

			if (const auto* camera = registry.try_get<Engine::CameraComponent>(entity))
			{
				// What it sees, up to a few metres.
				const float reach = std::min(camera->Far, 4.0f);
				const float high = std::tan(glm::radians(camera->FieldOfView) * 0.5f) * reach;
				const float wide = high * 16.0f / 9.0f;
				glm::vec3 corners[4];

				for (int i = 0; i < 4; ++i)
				{
					corners[i] = position - turn[2] * reach + turn[0] * (i == 0 || i == 3 ? -wide : wide) + turn[1] * (i < 2 ? -high : high);
					overlay.Line(ToOverlay(position), ToOverlay(corners[i]), HintColor, 1.5f);
				}

				for (int i = 0; i < 4; ++i)
				{
					overlay.Line(ToOverlay(corners[i]), ToOverlay(corners[(i + 1) % 4]), HintColor, 1.5f);
				}
			}

			DrawCollider(overlay, record, matrix, turn);
		}

		DrawSplines(overlay);

		if (!playing)
		{
			plugins.DrawOverlays(overlay);
			animation.DrawOverlay(overlay);
		}

		if (const auto frame = GetGizmoFrame())
		{
			gizmo.Draw(overlay, GetOverlayView(), *frame, tool);
		}

		renderer.SetOverlay(std::move(overlay));
	}

	void Editor::DrawCollider(SceneOverlay& overlay, const EntityRecord& record, const glm::mat4& matrix, const glm::mat3& turn) const
	{
		const auto* body = record.Find("Rigidbody");
		const Engine::TypeDesc* type = types.Find("Rigidbody");

		if (!body || !type)
		{
			return;
		}

		// Read through its description: in the editor there is no live body.
		const auto object = std::static_pointer_cast<Engine::Rigidbody>(type->Make());
		type->Write(object.get(), body->Fields);
		const glm::vec3 position(matrix[3]);
		const glm::vec3 scale(glm::length(glm::vec3(matrix[0])), glm::length(glm::vec3(matrix[1])), glm::length(glm::vec3(matrix[2])));
		const float widest = std::max({ scale.x, scale.y, scale.z });

		switch (object->collider.type)
		{
		case Engine::ColliderType::Box:
			DrawBox(overlay, matrix, -object->collider.box.halfExtents, object->collider.box.halfExtents, ColliderColor, 1.5f);
			break;
		case Engine::ColliderType::Sphere:
		{
			const float radius = object->collider.sphere.radius * widest;

			for (int i = 0; i < 3; ++i)
			{
				DrawCircle(overlay, position, turn[i] * radius, turn[(i + 1) % 3] * radius, ColliderColor);
			}

			break;
		}
		case Engine::ColliderType::Capsule:
		{
			const float radius = object->collider.capsule.radius * std::max(scale.x, scale.z);
			const glm::vec3 half = turn[1] * object->collider.capsule.halfHeight * scale.y;

			for (const float side : { -1.0f, 1.0f })
			{
				const glm::vec3 center = position + half * side;
				DrawCircle(overlay, center, turn[0] * radius, turn[2] * radius, ColliderColor);
				DrawCircle(overlay, center, turn[0] * radius, turn[1] * radius * side, ColliderColor, 0.0f, Pi);
				DrawCircle(overlay, center, turn[2] * radius, turn[1] * radius * side, ColliderColor, 0.0f, Pi);
			}

			for (int i = 0; i < 4; ++i)
			{
				const float a = static_cast<float>(i) * Pi * 0.5f;
				const glm::vec3 out = (turn[0] * std::cos(a) + turn[2] * std::sin(a)) * radius;
				overlay.Line(ToOverlay(position + half + out), ToOverlay(position - half + out), ColliderColor, 1.5f);
			}

			break;
		}
		default:
			break;
		}
	}

	// A plane with lines on it, in the scene itself, so that things stand in front of it. It
	// follows the camera in whole steps and grows with the height.
	void Editor::UpdateGrid(bool wanted)
	{
		const auto& render = engine.GetRenderServices();
		auto& registry = scene->GetRegistry();

		if (!wanted)
		{
			if (scene->IsValid(gridEntity))
			{
				scene->DestroyEntity(gridEntity);
			}

			gridEntity = entt::null;
			return;
		}

		if (!gridReady)
		{
			gridReady = true;
			constexpr int size = 2048;
			std::vector<std::uint8_t> pixels(static_cast<std::size_t>(size) * size * 4, 255);
			// A line each metre, a stronger one each ten, fading out to the edge.
			const float perMetre = static_cast<float>(size) / GridSize;

			for (int y = 0; y < size; ++y)
			{
				for (int x = 0; x < size; ++x)
				{
					const float u = (static_cast<float>(x) + 0.5f) / perMetre - GridSize * 0.5f;
					const float v = (static_cast<float>(y) + 0.5f) / perMetre - GridSize * 0.5f;
					const auto line = [&](float spacing, float width)
					{
						const float du = std::abs(u / spacing - std::round(u / spacing)) * spacing * perMetre;
						const float dv = std::abs(v / spacing - std::round(v / spacing)) * spacing * perMetre;
						return std::clamp(width - std::min(du, dv) + 0.5f, 0.0f, 1.0f);
					};
					const float edge = std::clamp(1.0f - std::hypot(u, v) / (GridSize * 0.5f), 0.0f, 1.0f);
					const float strength = std::max(line(1.0f, 0.5f) * 0.30f, line(10.0f, 0.7f) * 0.75f) * edge * edge;
					pixels[(static_cast<std::size_t>(y) * size + static_cast<std::size_t>(x)) * 4 + 3] = static_cast<std::uint8_t>(strength * 255.0f + 0.5f);
				}
			}

			gridTexture = render.Meshes->RegisterTexture("Editor/Grid", size, size, pixels, false);
			gridMesh = render.Meshes->Register("Editor/Grid", Engine::ProceduralMeshes::MakePlane(GridSize, 1, 1.0f));
			Engine::MaterialDesc desc;
			desc.Name = "Editor/Grid";
			desc.BaseColor = { 1.0f, 1.0f, 1.0f, 1.0f };
			desc.BaseColorTexture = gridTexture;
			desc.Emissive = { 0.16f, 0.24f, 0.38f };
			desc.Blend = Engine::MaterialBlend::Transparent;
			desc.DoubleSided = true;
			desc.Unlit = true;
			gridMaterial = render.Materials->GetOrCreate(desc);
		}

		if (!scene->IsValid(gridEntity))
		{
			gridEntity = scene->CreateEntity("Editor Grid");
			registry.emplace<Engine::Transform>(gridEntity);
			Engine::MeshRenderer mesh;
			mesh.Parts.push_back({ gridMesh, gridMaterial });
			mesh.Flags = Swim::Render::RenderObjectFlags::Visible;
			registry.emplace<Engine::MeshRenderer>(gridEntity, std::move(mesh));
		}

		const float step = std::abs(view.Position.y) > 60.0f ? 10.0f : 1.0f;
		auto& transform = registry.get<Engine::Transform>(gridEntity);
		// A little above the ground, where a floor would hide it, and less than can be seen.
		const glm::vec3 place(std::round(view.Position.x / (10.0f * step)) * 10.0f * step, 0.004f * step, std::round(view.Position.z / (10.0f * step)) * 10.0f * step);

		if (transform.GetPosition() != place || transform.GetScale().x != step)
		{
			transform.SetPosition(place);
			transform.SetScale(glm::vec3(step));
		}
	}

} // namespace SwimEditor
