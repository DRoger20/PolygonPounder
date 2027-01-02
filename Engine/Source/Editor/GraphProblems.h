#pragma once

#include "Editor/NodeGraph.h"

#include <imgui.h>

#include <algorithm>
#include <string>
#include <vector>

// The list of what is wrong with a graph, below its canvas. A problem has the Node that it is at, by its id, and a
// Message, whose first line the list shows.

inline constexpr size_t MaxGraphProblemLines = 4;

/** How much room to leave below the canvas for the list: none without problems. */
inline float GetGraphProblemsHeight(size_t NumProblems)
{
	const size_t NumLines = std::min(NumProblems, MaxGraphProblemLines);
	return NumLines == 0 ? 0.0f : static_cast<float>(NumLines) * ImGui::GetTextLineHeightWithSpacing() + 8.0f;
}

/** Draws the list into what is left of the window. A click shows the node. */
template <typename TProblem>
void DrawGraphProblems(const std::vector<TProblem>& Problems, FNodeGraphCanvas& Canvas)
{
	if (Problems.empty())
	{
		return;
	}
	if (ImGui::BeginChild("##Problems"))
	{
		for (size_t Index = 0; Index < Problems.size(); ++Index)
		{
			const TProblem& Problem = Problems[Index];
			ImGui::PushID(static_cast<int>(Index));
			ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.45f, 0.4f, 1.0f));
			const std::string Line = Problem.Message.substr(0, Problem.Message.find('\n'));
			if (ImGui::Selectable(Line.c_str()))
			{
				Canvas.Select({Problem.Node});
				Canvas.FrameContent(/*bSelectionOnly*/ true);
			}
			ImGui::PopStyleColor();
			ImGui::SetItemTooltip("%s", Problem.Message.c_str());
			ImGui::PopID();
		}
	}
	ImGui::EndChild();
}
