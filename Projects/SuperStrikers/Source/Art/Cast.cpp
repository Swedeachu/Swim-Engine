#include "Art/Cast.h"

#include "GameFiles.h"

#include "Engine/Runtime/UiRuntime.h"
#include "Engine/Systems/Renderer/Runtime/MeshLibrary.h"
#include "Engine/Systems/Renderer/Runtime/RenderServices.h"
#include "Engine/Systems/Scene/Scene.h"
#include "Engine/Systems/SceneFile/SceneContent.h"
#include "Art/CastPoses.h"
#include "Art/CastStore.h"
#include "Sim/Teams.h"

#include <algorithm>
#include <compare>
#include <map>
#include <vector>

namespace SuperStrikers
{

	namespace
	{

		using namespace Art;

		// One model with the paint that goes on it.
		struct Order
		{
			enum class Kind : std::uint8_t
			{
				Person,
				Ball,
				Ice,
			};

			Kind What = Kind::Person;
			int Team = 0;
			Part Who = Part::Captain;
			bool Away = false;

			auto operator<=>(const Order&) const = default;
		};

		struct Store
		{
			std::map<Order, bool> Shown; // What was asked for, and whether it is there.
			std::map<Order, Model> Models;
			std::vector<Order> Wanted; // By the last Prepare.
			std::uint64_t Serial = 0;
			bool All = false;
		};

		Store& Shared()
		{
			static Store store;
			return store;
		}

		// Nothing to read or show without a renderer.
		Engine::SceneContent* ContentOf(Engine::Scene& scene)
		{
			const auto* render = scene.GetRenderServices();
			return render && render->HasRenderer() ? scene.GetContent() : nullptr;
		}

		bool IsResident(const Engine::MeshLibrary& meshes, const Engine::MaterialDesc& desc)
		{
			return std::ranges::all_of(std::initializer_list{ desc.BaseColorTexture, desc.MetallicRoughnessTexture, desc.NormalTexture, desc.EmissiveTexture }, [&](const auto& texture) { return !texture || meshes.IsResident(texture); });
		}

		// Asks for its files, and says whether all of them have arrived.
		bool Fetch(Engine::SceneContent& content, const Order& order)
		{
			std::string kit = IceFile;
			std::vector<std::string> looks{ IceMaterial };

			if (order.What == Order::Kind::Ball)
			{
				kit = BallFile;
				looks = { GetBallMaterial(order.Team) };
			}
			else if (order.What == Order::Kind::Person)
			{
				const Model& model = ModelOf(order.Team, order.Who, order.Away);
				kit = model.Kit;
				looks = { model.Look };
				looks.insert(looks.end(), model.Backs.begin(), model.Backs.end());
			}

			bool there = content.GetKit(kit) != nullptr;

			for (const std::string& look : looks)
			{
				Engine::MaterialDesc desc;
				there = content.GetMaterialDesc(look, desc) && IsResident(*content.GetRender()->Meshes, desc) && there;
			}

			return there;
		}

		std::vector<Order> Sides(int home, int away)
		{
			using Kind = Order::Kind;
			const bool clash = KitsClash(home, away);
			std::vector<Order> orders{ { Kind::Person, home, Part::Captain, false }, { Kind::Person, away, Part::Captain, clash } };

			if (clash && home != away)
			{
				// As the menus show them: in their own colours.
				orders.push_back({ Kind::Person, away, Part::Captain, false });
			}

			for (const auto& [team, other] : { std::pair{ home, false }, std::pair{ away, clash } })
			{
				orders.push_back({ Kind::Person, team, Part::Keeper, other });
				orders.push_back({ Kind::Person, team, Part::Minion, other });
			}

			orders.push_back({ Kind::Ball, home, Part::Captain, false });
			orders.push_back({ Kind::Ice, 0, Part::Captain, false });
			return orders;
		}

		// A renderer that started over (another device) has none of it any more.
		void Notice(const Engine::SceneContent& content, Store& store)
		{
			const auto* ui = content.GetRender()->Ui;

			if (const std::uint64_t serial = ui ? ui->GetSerial() : 0; serial != store.Serial)
			{
				store.Serial = serial;

				for (auto& [order, shown] : store.Shown)
				{
					shown = false;
				}
			}
		}

	} // namespace

	namespace Art
	{

		const Model& ModelOf(int team, Part part, bool away)
		{
			auto [at, added] = Shared().Models.try_emplace({ Order::Kind::Person, team, part, away });
			Model& model = at->second;

			if (added)
			{
				const BodyAsset body = ReadBody(team, part);
				const Coat coat = CoatOf(team, away);
				model.Style = body.Style;
				model.Bones = MakeSkeleton(body);
				model.Kit = GetCastModel(team, part) + ".glb";
				model.Look = GetCastMaterial(team, part, coat);

				for (int slot = 2; part == Part::Minion && slot < MaxPerTeam; ++slot)
				{
					model.Backs.push_back(GetCastMaterial(team, part, coat, ShirtNumber(slot)));
				}
			}

			return model;
		}

		bool IsShown(int team, Part part, bool away)
		{
			const auto& shown = Shared().Shown;
			const auto found = shown.find({ Order::Kind::Person, team, part, away });
			return found != shown.end() && found->second;
		}

		std::vector<Layer> LayersOf(Engine::SceneContent& content, const Model& model, int slot)
		{
			std::vector<Layer> layers;
			const Engine::ModelKit* kit = content.GetKit(model.Kit);

			const std::string back = model.Backs.empty() ? "" : model.Backs.at(static_cast<std::size_t>(slot - 2));

			for (const auto& [node, material] : { std::pair{ "Body", model.Look }, std::pair{ "Back", back } })
			{
				const Engine::ModelPiece* piece = kit && !material.empty() ? kit->Find(node) : nullptr;

				if (piece && !piece->Skins.empty())
				{
					layers.push_back({ piece->Skins.front().Mesh, material });
				}
			}

			return layers;
		}

	} // namespace Art

	void Cast::Prepare(Engine::Scene& scene, int homeTeam, int awayTeam)
	{
		PrepareMoves();

		if (Engine::SceneContent* content = ContentOf(scene))
		{
			Store& store = Shared();
			Notice(*content, store);
			store.Wanted = Sides(ClampTeam(homeTeam), ClampTeam(awayTeam));

			for (const Order& order : store.Wanted)
			{
				store.Shown[order] = Fetch(*content, order);
			}
		}
	}

	void Cast::PrepareAll(Engine::Scene& scene)
	{
		Store& store = Shared();

		if (!ContentOf(scene) || store.All)
		{
			return;
		}

		store.All = true;

		for (const Part part : { Part::Captain, Part::Keeper, Part::Minion })
		{
			for (int team = 0; team < TeamCount; ++team)
			{
				store.Shown.try_emplace({ Order::Kind::Person, team, part, false }, false);
			}
		}
	}

	bool Cast::Update(Engine::Scene& scene)
	{
		Engine::SceneContent* content = ContentOf(scene);

		if (!content)
		{
			return true;
		}

		Store& store = Shared();
		Notice(*content, store);
		UpdateMoves();

		for (auto& [order, shown] : store.Shown)
		{
			shown = shown || Fetch(*content, order);
		}

		return AreMovesReady() && std::ranges::all_of(store.Wanted, [&](const Order& order) { return store.Shown[order]; });
	}

	bool Cast::Ready(int team, int slot) { return team >= 0 && team < 2 * TeamCount && IsShown(team, PartOf(slot), false); }

	float Cast::Progress()
	{
		Store& store = Shared();
		const auto there = std::ranges::count_if(store.Wanted, [&](const Order& order) { return store.Shown[order]; });
		return store.Wanted.empty() ? 1.0f : static_cast<float>(there) / static_cast<float>(store.Wanted.size());
	}

} // namespace SuperStrikers
