#include "Engine/Runtime/LoadingCard.h"

#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/UI/UiWidgets.h"

#include <algorithm>
#include <cmath>
#include <random>
#include <utility>

namespace Engine
{

	using namespace Swim::UI;

	namespace
	{

		constexpr std::int32_t Order = 80; // Below the engine's own (90).

	} // namespace

	void LoadingCard::Check(const UiRuntime& ui)
	{
		if (std::exchange(serial, ui.GetSerial()) != ui.GetSerial())
		{
			up -= document ? 1 : 0;
			view.reset();
			document.reset();
			shown = 0.0f; // The cover that was up went too.
			Forget();
		}
	}

	void LoadingCard::SetOpacity(UiNodeId node, float opacity)
	{
		auto style = document->GetStyle(node);
		style.Opacity = std::clamp(opacity, 0.0f, 1.0f);
		document->SetStyle(node, style);
	}

	UiView& LoadingCard::UsePrefab(UiRuntime& ui, std::string path)
	{
		UiStyle page = document->GetStyle(root);
		page.Flow = UiFlow::Overlay; // The prefab says where all of it goes.
		document->SetStyle(root, page);
		view = std::make_unique<UiView>(document, root, *ui.GetLibrary());
		view->Load(std::move(path));
		view->Show();
		return *view;
	}

	int LoadingCard::RandomTip()
	{
		static std::mt19937 random{ std::random_device{}() };
		return static_cast<int>(random() % static_cast<unsigned>(std::max(tipCount, 1)));
	}

	void LoadingCard::Drop(UiRuntime& ui)
	{
		if (document)
		{
			ui.RemoveOverlay(overlay);
			ui.SetSceneOpacity(1.0f);
			view.reset();
			document.reset();
			--up;
		}

		time = 0.0f;
		bar = 0.0f;
		heldOpacity = 1.0f;
	}

	void LoadingCard::Ensure(UiRuntime& ui, const std::string& scene)
	{
		std::string wanted = GetKey(scene);

		if (document && key == wanted)
		{
			return;
		}

		Drop(ui);
		key = std::move(wanted);
		document = ui.CreateDocument();
		++up;
		UiStyle page;
		page.Width = page.Height = UiLength::Percent(1.0f);
		root = CreateStyledNode(*document, document->GetRoot(), page);
		Build(ui, scene);
		tip = RandomTip();
		tipTime = 0.0f;

		if (tipCount > 0)
		{
			ShowTip(ui, tip);
		}

		last = std::chrono::steady_clock::now();
		overlay = ui.AddOverlay(document, Order, 1080.0f, 1600.0f);
		ui.SetOverlayVisible(overlay, true);
	}

	void LoadingCard::Step(UiRuntime& ui)
	{
		const auto now = std::chrono::steady_clock::now();
		// A long frame (a scene switching) does not make it leap.
		const float dt = std::min(std::chrono::duration<float>(now - last).count(), 0.05f);
		last = now;
		time += dt;
		tipTime += dt;

		if (tipCount > 0 && tipTime > tipSeconds)
		{
			tip = (tip + 1 + (tipCount > 1 ? RandomTip() % (tipCount - 1) : 0)) % tipCount;
			tipTime = 0.0f;
			ShowTip(ui, tip);
		}

		const float opacity = held ? std::max(shown, heldOpacity) : shown;
		SetOpacity(root, opacity);
		// The scene shows behind it, but not the scene's menus and gauges: gone before it is half there.
		ui.SetSceneOpacity(std::clamp(1.0f - opacity * 2.0f, 0.0f, 1.0f));

		if (view)
		{
			view->Update(dt);
		}

		Animate(ui, dt, opacity);
	}

	void LoadingCard::Cover(UiRuntime& ui, const std::string& scene, float value)
	{
		Check(ui);
		shown = value;

		if (shown <= 0.0f && !held)
		{
			Drop(ui);
			Removed();
			return;
		}

		Ensure(ui, scene);

		if (!held)
		{
			Step(ui);
		}
	}

	void LoadingCard::Hold(UiRuntime& ui, bool value, const std::string& scene)
	{
		Check(ui);
		held = value;

		if (held)
		{
			heldOpacity = 1.0f;
			Ensure(ui, scene);
		}
		else if (shown <= 0.0f)
		{
			Drop(ui);
			Removed();
		}
	}

	void LoadingCard::Update(Scene& scene, float dt, float progress, float opacity)
	{
		auto* render = scene.GetRenderServices();

		if (!render || !render->Ui)
		{
			return;
		}

		Check(*render->Ui);

		if (!document)
		{
			return;
		}

		heldOpacity = opacity;
		bar += (progress - bar) * (1.0f - std::exp(-dt * barRate));
		Step(*render->Ui);
	}

} // namespace Engine
