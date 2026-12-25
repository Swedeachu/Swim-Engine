#include "Editor/Core/DockLayout.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace SwimEditor
{

	using Swim::Tooling::Json;

	namespace
	{

		std::unique_ptr<DockNode> MakeTabs(std::vector<std::string> tabs)
		{
			auto node = std::make_unique<DockNode>();
			node->Active = tabs.front();
			node->Tabs = std::move(tabs);
			return node;
		}

		std::unique_ptr<DockNode> MakeSplit(bool stacked, float share, std::unique_ptr<DockNode> first, std::unique_ptr<DockNode> second)
		{
			auto node = std::make_unique<DockNode>();
			node->Stacked = stacked;
			node->Share = share;
			node->First = std::move(first);
			node->Second = std::move(second);
			return node;
		}

		DockNode* FindIn(DockNode& node, std::string_view panel)
		{
			if (node.IsSplit())
			{
				DockNode* found = FindIn(*node.First, panel);
				return found ? found : FindIn(*node.Second, panel);
			}

			return std::find(node.Tabs.begin(), node.Tabs.end(), panel) != node.Tabs.end() ? &node : nullptr;
		}

		void RemoveTab(DockNode& node, std::string_view panel)
		{
			const auto found = std::find(node.Tabs.begin(), node.Tabs.end(), panel);
			const auto index = static_cast<std::size_t>(found - node.Tabs.begin());
			node.Tabs.erase(found);

			if (node.Active == panel)
			{
				node.Active = node.Tabs.empty() ? std::string() : node.Tabs[std::min(index, node.Tabs.size() - 1)];
			}
		}

		// Splits with an empty side become the other side.
		void Collapse(std::unique_ptr<DockNode>& node)
		{
			if (!node->IsSplit())
			{
				return;
			}

			Collapse(node->First);
			Collapse(node->Second);
			const auto empty = [](const DockNode& side)
			{
				return !side.IsSplit() && side.Tabs.empty();
			};

			if (empty(*node->First))
			{
				auto rest = std::move(node->Second);
				node = std::move(rest);
			}
			else if (empty(*node->Second))
			{
				auto rest = std::move(node->First);
				node = std::move(rest);
			}
		}

		// The stack becomes a split of itself and the new one. In place, so that pointers to
		// other nodes stay good.
		void SplitNode(DockNode& node, std::unique_ptr<DockNode> added, DockSide side)
		{
			auto old = std::make_unique<DockNode>(std::move(node));
			const bool first = side == DockSide::Left || side == DockSide::Top;
			const bool stacked = side == DockSide::Top || side == DockSide::Bottom;
			node = DockNode{};
			node.Stacked = stacked;
			node.Share = first ? 0.33f : 0.67f;
			node.First = first ? std::move(added) : std::move(old);
			node.Second = first ? std::move(old) : std::move(added);
		}

		Json NodeToJson(const DockNode& node)
		{
			Json json = Json::MakeObject();

			if (node.IsSplit())
			{
				json["Split"] = Json(node.Stacked ? "Rows" : "Columns");
				json["Share"] = Json(node.Share);
				json["First"] = NodeToJson(*node.First);
				json["Second"] = NodeToJson(*node.Second);
				return json;
			}

			Json tabs = Json::MakeArray();

			for (const std::string& tab : node.Tabs)
			{
				tabs.Push(Json(tab));
			}

			json["Tabs"] = std::move(tabs);
			json["Active"] = Json(node.Active);
			return json;
		}

		std::unique_ptr<DockNode> NodeFromJson(const Json& json, std::set<std::string>& unused, int depth)
		{
			if (depth > 32 || !json.IsObject())
			{
				return nullptr;
			}

			if (json.Contains("Split"))
			{
				auto first = NodeFromJson(json["First"], unused, depth + 1);
				auto second = NodeFromJson(json["Second"], unused, depth + 1);

				if (!first || !second)
				{
					return first ? std::move(first) : std::move(second);
				}

				const float share = json["Share"].AsFloat(0.5f);
				return MakeSplit(json["Split"].AsString() == "Rows", std::isfinite(share) ? std::clamp(share, 0.02f, 0.98f) : 0.5f, std::move(first),
					std::move(second));
			}

			std::vector<std::string> tabs;

			for (const Json& tab : json["Tabs"].GetArray())
			{
				if (unused.erase(tab.AsString()) > 0)
				{
					tabs.push_back(tab.AsString());
				}
			}

			if (tabs.empty())
			{
				return nullptr;
			}

			auto node = MakeTabs(std::move(tabs));
			const std::string& active = json["Active"].AsString();

			if (std::find(node->Tabs.begin(), node->Tabs.end(), active) != node->Tabs.end())
			{
				node->Active = active;
			}

			return node;
		}

	} // namespace

	DockLayout::DockLayout() : root(std::make_unique<DockNode>()) {}

	DockLayout DockLayout::MakeDefault()
	{
		DockLayout layout;
		auto top = MakeSplit(false, 0.2f, MakeTabs({ "Entities" }), MakeTabs({ "Scene" }));
		auto left = MakeSplit(true, 0.7f, std::move(top), MakeTabs({ "Assets", "Console" }));
		layout.root = MakeSplit(false, 0.79f, std::move(left), MakeTabs({ "Inspector", "History" }));
		return layout;
	}

	DockNode* DockLayout::FindNode(std::string_view panel) const
	{
		if (DockNode* node = FindIn(*root, panel))
		{
			return node;
		}

		for (const auto& floating : floats)
		{
			if (DockNode* node = FindIn(floating->Node, panel))
			{
				return node;
			}
		}

		return nullptr;
	}

	void DockLayout::Close(std::string_view panel)
	{
		if (DockNode* node = FindNode(panel))
		{
			RemoveTab(*node, std::string(panel));
			Collapse(root);
			std::erase_if(floats,
				[](const auto& floating)
				{
					return floating->Node.Tabs.empty();
				});
		}
	}

	bool DockLayout::Dock(std::string_view panelName, std::string_view target, DockSide side, int tabIndex)
	{
		const std::string panel(panelName);
		DockNode* node = FindNode(target);

		if (!node)
		{
			return false;
		}

		DockNode* source = FindNode(panel);
		const bool floating = std::any_of(floats.begin(), floats.end(),
			[&](const auto& entry)
			{
				return &entry->Node == node;
			});

		if (floating && panel == "Scene")
		{
			return false; // The scene is drawn under the docked panels; it cannot leave them.
		}

		if (side == DockSide::Center)
		{
			auto index = tabIndex < 0 ? node->Tabs.size() : std::min(static_cast<std::size_t>(tabIndex), node->Tabs.size());

			if (source == node)
			{
				const auto old = static_cast<std::size_t>(std::find(node->Tabs.begin(), node->Tabs.end(), panel) - node->Tabs.begin());
				index -= old < index ? 1 : 0;
			}

			if (source)
			{
				RemoveTab(*source, panel);
			}

			node->Tabs.insert(node->Tabs.begin() + static_cast<std::ptrdiff_t>(std::min(index, node->Tabs.size())), panel);
			node->Active = panel;
		}
		else
		{
			if (floating || (source == node && node->Tabs.size() == 1))
			{
				return false; // Floating stacks are not split; one panel has no other side.
			}

			if (source)
			{
				RemoveTab(*source, panel);
			}

			SplitNode(*node, MakeTabs({ panel }), side);
		}

		Collapse(root);
		std::erase_if(floats,
			[](const auto& entry)
			{
				return entry->Node.Tabs.empty();
			});
		return true;
	}

	void DockLayout::DockRoot(std::string_view panel, DockSide side)
	{
		if (!root->IsSplit() && root->Tabs.size() <= 1 && (root->Tabs.empty() || root->Tabs.front() == panel))
		{
			Close(panel);
			root = MakeTabs({ std::string(panel) });
			return;
		}

		Close(panel);
		SplitNode(*root, MakeTabs({ std::string(panel) }), side == DockSide::Center ? DockSide::Right : side);
		root->Share = side == DockSide::Left || side == DockSide::Top ? 0.25f : 0.75f;
	}

	void DockLayout::Float(std::string_view panel, float x, float y, float w, float h)
	{
		Close(panel);
		auto floating = std::make_unique<DockFloat>();
		floating->X = x;
		floating->Y = y;
		floating->W = w;
		floating->H = h;
		floating->Node.Tabs = { std::string(panel) };
		floating->Node.Active = std::string(panel);
		floats.push_back(std::move(floating));
	}

	void DockLayout::Show(std::string_view panel)
	{
		if (DockNode* node = FindNode(panel))
		{
			node->Active = std::string(panel);
			return;
		}

		// Beside what it usually shares a place with, else at its usual edge.
		const std::vector<std::vector<std::string>> friends{ { "Assets", "Console", "Animation" }, { "Inspector", "History", "Plugins" } };

		for (const auto& group : friends)
		{
			if (std::find(group.begin(), group.end(), panel) != group.end())
			{
				for (const std::string& other : group)
				{
					if (other != panel && IsOpen(other))
					{
						Dock(panel, other, DockSide::Center);
						return;
					}
				}
			}
		}

		const bool bottom = panel == "Assets" || panel == "Console";

		if (bottom && IsOpen("Scene") && Dock(panel, "Scene", DockSide::Bottom))
		{
			return;
		}

		// Panels of plugins: with the inspector, rather than each in a column of its own.
		if (panel != "Entities" && panel != "Inspector" && IsOpen("Inspector") && Dock(panel, "Inspector", DockSide::Center))
		{
			return;
		}

		DockRoot(panel, panel == "Entities" ? DockSide::Left : DockSide::Right);
	}

	Json DockLayout::ToJson() const
	{
		Json json = Json::MakeObject();
		json["Root"] = NodeToJson(*root);
		Json list = Json::MakeArray();

		for (const auto& floating : floats)
		{
			Json item = NodeToJson(floating->Node);
			item["Place"] = Json::MakeArray();

			for (const float value : { floating->X, floating->Y, floating->W, floating->H })
			{
				item["Place"].Push(Json(value));
			}

			list.Push(std::move(item));
		}

		json["Floating"] = std::move(list);
		return json;
	}

	bool DockLayout::FromJson(const Json& json, const std::vector<std::string>& known, DockLayout& result)
	{
		std::set<std::string> unused(known.begin(), known.end());
		DockLayout layout;
		auto node = NodeFromJson(json["Root"], unused, 0);

		if (!node || !FindIn(*node, "Scene"))
		{
			return false;
		}

		layout.root = std::move(node);

		for (const Json& item : json["Floating"].GetArray())
		{
			auto tabs = NodeFromJson(item, unused, 0);

			if (tabs && !tabs->IsSplit())
			{
				auto floating = std::make_unique<DockFloat>();
				const auto number = [&](std::size_t i, float fallback)
				{
					const float value = item["Place"][i].AsFloat(fallback);
					return std::isfinite(value) ? value : fallback;
				};
				floating->X = number(0, 100.0f);
				floating->Y = number(1, 100.0f);
				floating->W = std::max(160.0f, number(2, 360.0f));
				floating->H = std::max(100.0f, number(3, 320.0f));
				floating->Node = std::move(*tabs);
				layout.floats.push_back(std::move(floating));
			}
		}

		result = std::move(layout);
		return true;
	}

} // namespace SwimEditor
