#include "Editor/Timeline.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

float FTimeline::GetTime(float X) const
{
	return std::clamp(Start + GetSeconds(X - Left), Start, End);
}

float GetTimelineStep(const FTimeline& Timeline, float MinPixels)
{
	const float AtLeast = std::max(Timeline.GetSeconds(MinPixels), 1e-4f);
	const float Power = std::pow(10.0f, std::floor(std::log10(AtLeast)));
	for (const float Factor : {1.0f, 2.0f, 5.0f})
	{
		if (Power * Factor >= AtLeast * 0.999f)
		{
			return Power * Factor;
		}
	}
	return Power * 10.0f;
}

bool DrawTimelineRuler(const char* Id, const FTimeline& Timeline, float& Time)
{
	const float Height = ImGui::GetFrameHeight();
	const ImVec2 Origin(Timeline.Left, ImGui::GetCursorScreenPos().y);
	ImDrawList& DrawList = *ImGui::GetWindowDrawList();
	DrawList.AddRectFilled(
		Origin, ImVec2(Origin.x + Timeline.Width, Origin.y + Height), ImGui::GetColorU32(ImGuiCol_FrameBg));

	const float Step = GetTimelineStep(Timeline, 64.0f);
	const ImU32 Color = ImGui::GetColorU32(ImGuiCol_TextDisabled);
	// Five parts between two numbers, the first of which may be before the beginning.
	const auto First = static_cast<int64>(std::ceil(Timeline.Start / Step * 5.0f - 1e-3f));
	const auto Last = static_cast<int64>(std::floor(Timeline.End / Step * 5.0f + 1e-3f));
	for (int64 Index = First; Index <= Last; ++Index)
	{
		const bool bNumber = Index % 5 == 0;
		const float At = static_cast<float>(Index) * Step / 5.0f;
		const float X = Timeline.GetX(At);
		DrawList.AddLine(ImVec2(X, Origin.y + Height * (bNumber ? 0.45f : 0.75f)), ImVec2(X, Origin.y + Height), Color);
		if (bNumber)
		{
			char Text[32];
			std::snprintf(Text, sizeof(Text), "%.*f", Step < 0.1f ? 2 : (Step < 1.0f ? 1 : 0), static_cast<double>(At));
			DrawList.AddText(ImVec2(X + 3.0f, Origin.y), Color, Text);
		}
	}

	ImGui::SetCursorScreenPos(Origin);
	ImGui::InvisibleButton(Id, ImVec2(std::max(Timeline.Width, 1.0f), Height));
	if (!ImGui::IsItemActive())
	{
		return false;
	}
	Time = Timeline.GetTime(ImGui::GetIO().MousePos.x);
	return true;
}

void DrawTimelineHead(const FTimeline& Timeline, float Time, float Top, float Bottom)
{
	if (Time < Timeline.Start || Time > Timeline.End)
	{
		return;
	}
	const float X = Timeline.GetX(Time);
	const ImU32 Color = IM_COL32(230, 80, 60, 255);
	ImDrawList& DrawList = *ImGui::GetWindowDrawList();
	DrawList.AddLine(ImVec2(X, Top), ImVec2(X, Bottom), Color, 1.5f);
	DrawList.AddTriangleFilled(ImVec2(X - 5.0f, Top), ImVec2(X + 5.0f, Top), ImVec2(X, Top + 8.0f), Color);
}

FTimelineMark DrawTimelineMark(const char* Id,
							   const FTimeline& Timeline,
							   float& Time,
							   float Top,
							   float Height,
							   bool bSelected,
							   const std::string& Label)
{
	FTimelineMark Mark;
	const float Radius = std::min(Height * 0.35f, 7.0f);
	const ImVec2 Before = ImGui::GetCursorScreenPos();
	ImGui::SetCursorScreenPos(ImVec2(Timeline.GetX(Time) - Radius, Top));
	// Those drawn last are on top, and have the mouse before those under them.
	ImGui::SetNextItemAllowOverlap();
	ImGui::InvisibleButton(Id, ImVec2(Radius * 2.0f, Height));
	Mark.bPressed = ImGui::IsItemActivated();
	if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f))
	{
		Mark.bDragged = true;
		Time = Timeline.GetTime(ImGui::GetIO().MousePos.x);
	}
	Mark.bDropped = ImGui::IsItemDeactivated() && ImGui::GetMouseDragDelta(ImGuiMouseButton_Left, 2.0f).x != 0.0f;
	const bool bLit = bSelected || ImGui::IsItemHovered() || ImGui::IsItemActive();
	if (ImGui::IsItemHovered() && !Label.empty())
	{
		ImGui::SetTooltip("%s", Label.c_str());
	}
	ImGui::SetCursorScreenPos(Before);

	const ImVec2 Middle(Timeline.GetX(Time), Top + Height * 0.5f);
	ImDrawList& DrawList = *ImGui::GetWindowDrawList();
	const ImVec2 Corners[] = {ImVec2(Middle.x, Middle.y - Radius),
							  ImVec2(Middle.x + Radius, Middle.y),
							  ImVec2(Middle.x, Middle.y + Radius),
							  ImVec2(Middle.x - Radius, Middle.y)};
	DrawList.AddConvexPolyFilled(Corners, 4, bLit ? IM_COL32(255, 200, 60, 255) : IM_COL32(170, 170, 170, 255));
	DrawList.AddPolyline(Corners, 4, IM_COL32(20, 20, 20, 255), 1.0f, ImDrawFlags_Closed);
	if (!Label.empty())
	{
		DrawList.AddText(ImVec2(Middle.x + Radius + 3.0f, Middle.y - ImGui::GetFontSize() * 0.5f),
						 ImGui::GetColorU32(bSelected ? ImGuiCol_Text : ImGuiCol_TextDisabled),
						 Label.c_str());
	}
	return Mark;
}
