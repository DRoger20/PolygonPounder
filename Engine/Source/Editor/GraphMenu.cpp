#include "Editor/GraphMenu.h"

namespace
{
constexpr const char* AddPopupName = "##AddNode";
constexpr const char* NodePopupName = "##NodeMenu";
} // namespace

void FGraphMenu::Open(const FGraphMenuRequest& InRequest)
{
	Request = InRequest;
	Filter.Clear();
	ImGui::OpenPopup(Request.Node ? NodePopupName : AddPopupName);
}

std::optional<size_t> FGraphMenu::Draw(std::span<const FGraphMenuItem> Items, FGraphActions& Actions)
{
	if (ImGui::BeginPopup(NodePopupName))
	{
		Actions.bDuplicate |= ImGui::MenuItem("Duplicate", "Ctrl+D");
		Actions.bCopy |= ImGui::MenuItem("Copy", "Ctrl+C");
		Actions.bCut |= ImGui::MenuItem("Cut", "Ctrl+X");
		Actions.bDelete |= ImGui::MenuItem("Delete", "Del");
		if (ImGui::IsKeyPressed(ImGuiKey_Escape))
		{
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}
	std::optional<size_t> Chosen;
	ImGui::SetNextWindowSizeConstraints(ImVec2(260.0f, 0.0f), ImVec2(420.0f, 420.0f));
	if (ImGui::BeginPopup(AddPopupName))
	{
		Chosen = DrawItems(Items);
		// The search field would take the first Escape for itself.
		if (Chosen || ImGui::IsKeyPressed(ImGuiKey_Escape))
		{
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}
	return Chosen;
}

std::optional<size_t> FGraphMenu::DrawItems(std::span<const FGraphMenuItem> Items)
{
	if (ImGui::IsWindowAppearing())
	{
		ImGui::SetKeyboardFocusHere();
	}
	ImGui::SetNextItemWidth(-1.0f);
	if (ImGui::InputTextWithHint(
			"##Search", "Search", Filter.InputBuf, IM_ARRAYSIZE(Filter.InputBuf), ImGuiInputTextFlags_AutoSelectAll))
	{
		Filter.Build();
	}
	const bool bEnter = ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_Enter);
	std::optional<size_t> Chosen;
	const auto DrawItem = [&Chosen](const FGraphMenuItem& Item, size_t Index)
	{
		ImGui::PushID(static_cast<int>(Index));
		if (ImGui::Selectable(Item.Title.c_str()))
		{
			Chosen = Index;
		}
		if (!Item.Tooltip.empty())
		{
			ImGui::SetItemTooltip("%s", Item.Tooltip.c_str());
		}
		ImGui::PopID();
	};
	if (Filter.IsActive())
	{
		std::optional<size_t> First;
		for (size_t Index = 0; Index < Items.size(); ++Index)
		{
			const FGraphMenuItem& Item = Items[Index];
			if (Filter.PassFilter((Item.Title + " " + Item.Keywords).c_str()))
			{
				First = First ? First : Index;
				DrawItem(Item, Index);
			}
		}
		if (!First)
		{
			ImGui::TextDisabled("There is no node of that name");
		}
		// Enter takes the first.
		return bEnter ? First : Chosen;
	}
	// Items of a category follow each other.
	for (size_t Begin = 0; Begin < Items.size();)
	{
		size_t End = Begin;
		while (End < Items.size() && Items[End].Category == Items[Begin].Category)
		{
			++End;
		}
		if (ImGui::TreeNodeEx(Items[Begin].Category.c_str(), ImGuiTreeNodeFlags_SpanAvailWidth))
		{
			for (size_t Index = Begin; Index < End; ++Index)
			{
				DrawItem(Items[Index], Index);
			}
			ImGui::TreePop();
		}
		Begin = End;
	}
	return Chosen;
}
