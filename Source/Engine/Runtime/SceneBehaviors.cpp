#include "Engine/Runtime/SceneBehaviors.h"

#include "Engine/Components/CameraComponent.h"
#include "Engine/Components/Transform.h"
#include "Engine/Components/UiCanvas.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Runtime/Volumes.h"
#include "Engine/Systems/Camera/CameraSystem.h"
#include "Engine/Systems/Reflection/TypeRegistry.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/UI/UiWidgets.h"

namespace Engine
{

	int FlyCamera::Init()
	{
		SetInputGate(
			[this]
			{
				const auto* render = scene->GetRenderServices();
				return render && render->Ui && render->Ui->IsCapturingInput();
			});

		if (const Transform* transform = GetTransform(); transform && cameraSystem)
		{
			auto& registry = scene->GetRegistry();
			Camera& camera = cameraSystem->GetCamera();
			camera.SetPosition(transform->GetWorldPosition(registry));
			camera.SetRotation(transform->GetWorldRotation(registry));

			if (const auto* lens = registry.try_get<CameraComponent>(entity))
			{
				camera.SetFieldOfView(lens->FieldOfView);
				camera.SetClipPlanes(lens->Near, lens->Far);
			}

			cameraSystem->RequestCameraCut();
		}

		return FlyCameraController::Init();
	}

	void FlyCamera::Update(double dt)
	{
		FlyCameraController::Update(dt);
		Keep();
	}

	void FlyCamera::Keep()
	{
		Transform* transform = GetTransform();

		// Under a parent the entity goes where that takes it, so only a free one follows.
		if (!transform || !cameraSystem || scene->GetParent(entity) != entt::null)
		{
			return;
		}

		const Camera& camera = cameraSystem->GetCamera();
		transform->SetPosition(camera.GetPosition());
		transform->SetRotation(camera.GetRotation());

		if (auto* lens = scene->GetRegistry().try_get<CameraComponent>(entity))
		{
			lens->FieldOfView = camera.GetFieldOfView();
		}
	}

	int PauseMenuBehavior::Awake()
	{
		scene->AddEnabledStates(entity, EngineState::Paused);
		return 0;
	}

	int PauseMenuBehavior::Init()
	{
		ApplyVolume(*scene);
		PauseMenu::Desc desc;
		desc.Title = Title.empty() ? scene->GetName() : Title;
		desc.Lines = Lines;
		desc.MenuScene = MenuScene;
		desc.MenuTitle = MenuTitle;
		desc.Volume = FindMasterVolume(*scene);
		menu.Build(*scene, std::move(desc));
		return 0;
	}

	void PauseMenuBehavior::Update(double)
	{
		menu.Update(*scene);
	}

	int PauseMenuBehavior::Exit()
	{
		menu.Reset();
		return 0;
	}

	int WorldLabel::Init()
	{
		const auto* render = scene->GetRenderServices();

		if (!render || !render->Ui)
		{
			return 0;
		}

		using namespace Swim::UI;
		UiCanvas canvas;
		canvas.Document = render->Ui->CreateDocument();
		UiStyle style;
		style.Padding = { 14, 6, 14, 6 };
		style.Background = { Background.r, Background.g, Background.b, Background.a };
		style.CornerRadius = 10;
		style.AlignSelf = UiAlign::Center;
		const auto box = CreateStyledNode(*canvas.Document, canvas.Document->GetRoot(), style);
		UiStyle words;
		words.TextColor = { Color.r, Color.g, Color.b, Color.a };
		const auto label = CreateLabel(*canvas.Document, box, render->Ui->GetBoldFonts(), Text, Size, words);
		// The canvas is as wide as the words may get; the box in it takes what they need.
		canvas.Size = { Size * (static_cast<float>(Text.size()) + 4.0f), Size * 2.3f };
		(void)label;
		canvas.Mode = UiCanvasMode::Billboard;
		canvas.UnitsPerPixel = MetresPerPixel;
		canvas.ConstantScreenSize = Scale > 0.0f;
		canvas.ScreenPixelsPerCanvasPixel = Scale;
		canvas.Interactive = false;
		canvas.FadeStart = FadeStart;
		canvas.FadeEnd = FadeEnd;
		scene->AddComponent<UiCanvas>(entity, canvas);
		return 0;
	}

	void RegisterSceneBehaviors(TypeRegistry& types)
	{
		types.Behavior<FlyCamera>("FlyCamera",
			{ .Category = "Camera", .Tooltip = "Right mouse and W A S D fly the camera on this entity about. The wheel zooms." })
			.Field(
				"Speed",
				[](FlyCamera& fly) -> float&
				{
					return fly.GetSettings().MoveSpeed;
				},
				{ .Tooltip = "Metres per second.", .Min = 0.01, .Max = 1000.0, .Step = 0.05 })
			.Field(
				"Boost",
				[](FlyCamera& fly) -> float&
				{
					return fly.GetSettings().BoostMultiplier;
				},
				{ .Tooltip = "Times the speed with Ctrl held.", .Min = 1.0, .Max = 100.0, .Step = 0.05 })
			.Field(
				"Sensitivity",
				[](FlyCamera& fly) -> float&
				{
					return fly.GetSettings().MouseSensitivity;
				},
				{ .Tooltip = "Degrees per pixel.", .Min = 0.001, .Max = 5.0, .Step = 0.002 });
		types.Behavior<PauseMenuBehavior>("PauseMenu",
			{ .Category = "Interface", .Tooltip = "Escape opens a menu: resume, start over, volume. Put it on an entity of its own." })
			.Field("Title", &PauseMenuBehavior::Title, { .Tooltip = "Empty: the scene's name." })
			.Field("Lines", &PauseMenuBehavior::Lines, { .Tooltip = "Such as the controls." })
			.Field("MenuScene", &PauseMenuBehavior::MenuScene, { .Tooltip = "Where it leads back to, such as Scenes/Menu.swimscene. Empty: nowhere." })
			.Field("MenuTitle", &PauseMenuBehavior::MenuTitle);
		types.Behavior<WorldLabel>("Label", { .Category = "Interface", .Tooltip = "Words at this place that face the camera." })
			.Field("Text", &WorldLabel::Text)
			.Field("Size", &WorldLabel::Size, { .Tooltip = "Of the letters.", .Min = 4.0, .Max = 200.0, .Step = 0.25 })
			.Field("Color", &WorldLabel::Color, { .Flags = FieldFlags::Color })
			.Field("Background", &WorldLabel::Background, { .Flags = FieldFlags::Color })
			.Field("Scale", &WorldLabel::Scale, { .Tooltip = "The same on the screen at any distance. 0: it has a size in the world.", .Min = 0.0, .Max = 10.0, .Step = 0.01 })
			.Field("MetresPerPixel", &WorldLabel::MetresPerPixel, { .Tooltip = "Where Scale is 0.", .Min = 0.0001, .Step = 0.0002 })
			.Field("FadeStart", &WorldLabel::FadeStart, { .Tooltip = "Metres from the camera.", .Min = 0.0, .Step = 0.2 })
			.Field("FadeEnd", &WorldLabel::FadeEnd, { .Tooltip = "Gone from here on. 0: never.", .Min = 0.0, .Step = 0.2 });
	}

} // namespace Engine
