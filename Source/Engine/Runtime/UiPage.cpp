#include "Engine/Runtime/UiPage.h"

#include "Engine/Components/UiCanvas.h"
#include "Engine/Runtime/SceneUi.h"
#include "Engine/Runtime/UiLibrary.h"
#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"

namespace Engine
{

	UiPage::UiPage(Scene& scene, std::string path, int order) : scene(scene), order(order)
	{
		const RenderServices* render = scene.GetRenderServices();
		UiLibrary* library = render && render->Ui ? render->Ui->GetLibrary() : nullptr;

		if (!library)
		{
			none = std::make_unique<UiLibrary>();
			none->SetProject(scene.GetProjectFiles(), scene.GetTypes(), nullptr);
			library = none.get();
		}

		document = render && render->Ui ? render->Ui->CreateDocument() : std::make_shared<Swim::UI::UiDocument>();
		Swim::UI::UiStyle all;
		all.Width = Swim::UI::UiLength::Percent(1.0f);
		all.Height = Swim::UI::UiLength::Percent(1.0f);
		all.Flow = Swim::UI::UiFlow::Overlay;
		document->SetStyle(document->GetRoot(), all);
		view = std::make_unique<UiView>(document, document->GetRoot(), *library);
		there = view->Load(std::move(path));
		entity = scene.CreateEntity();
		Place();
		view->Show();
	}

	UiPage::~UiPage()
	{
		view.reset();

		if (scene.IsValid(entity))
		{
			scene.DestroyEntity(entity);
		}
	}

	void UiPage::SetVisible(bool value)
	{
		visible = value;
		Place();
	}

	void UiPage::SetInteractive(bool value)
	{
		interactive = value;
		Place();
	}

	void UiPage::Update(float seconds)
	{
		view->Update(seconds);
		Place(); // The prefab may be another one now.
	}

	void UiPage::Place()
	{
		if (scene.IsValid(entity))
		{
			UiCanvas canvas = MakeUiCanvas(view->GetParts().Screen, document);
			canvas.Order += order;
			canvas.Visible = canvas.Visible && visible;
			canvas.Interactive = canvas.Interactive && interactive;
			scene.GetRegistry().emplace_or_replace<UiCanvas>(entity, canvas);
		}
	}

} // namespace Engine
