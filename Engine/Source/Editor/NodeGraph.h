#pragma once

#include "Core/CoreTypes.h"

#include <glm/glm.hpp>
#include <imgui.h>
#include <nvrhi/nvrhi.h>

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Nodes with pins that are connected with lines, as in Unreal's Material Editor and Blueprints. The canvas draws what
// it is told to and says what the user did; whoever owns the graph changes it, and draws the changed one in the next
// frame.

enum class EGraphPinShape : uint8
{
	/** A value. */
	Circle,
	/** What happens next. */
	Arrow,
};

struct FGraphPin
{
	/** What the pin is known by; no other one on the same side of its node has it. */
	std::string Name;
	/** What is written beside it. */
	std::string Label;
	ImU32 Color = IM_COL32_WHITE;
	EGraphPinShape Shape = EGraphPinShape::Circle;
	/** For inputs: what flows in while nothing is connected. */
	std::string Value;
	std::string Tooltip;
	/** Whether what is connected to it has no effect as the graph is: it is drawn darker. */
	bool bUnused = false;
};

struct FGraphNode
{
	uint32 Id = 0;
	std::string Title;
	/** A second, smaller line below the title. */
	std::string Subtitle;
	std::string Tooltip;
	/** Of the title. */
	ImU32 Color = IM_COL32(90, 90, 90, 255);
	/** The upper left corner. */
	glm::vec2 Position{0.0f};
	std::vector<FGraphPin> Inputs;
	std::vector<FGraphPin> Outputs;
	/** Whether there is room for an image below the pins, so that nodes do not grow once theirs is there. */
	bool bHasImage = false;
	nvrhi::ITexture* Image = nullptr;
	/** A colour in the image's place, for nodes without one. */
	std::optional<ImU32> Swatch;
	/** What is wrong with it; empty for nothing. */
	std::string Problem;
};

/** From an output to an input. */
struct FGraphLink
{
	uint32 From = 0;
	std::string Output;
	uint32 To = 0;
	std::string Input;

	bool operator==(const FGraphLink&) const = default;
};

struct FGraphPinRef
{
	uint32 Node = 0;
	std::string Pin;
	bool bOutput = false;

	bool operator==(const FGraphPinRef&) const = default;
};

/** All there is to draw. Later nodes are above earlier ones. */
struct FGraphContent
{
	std::vector<FGraphNode> Nodes;
	std::vector<FGraphLink> Links;
};

/**
 * Places for nodes that have none, such as those of a graph that an agent wrote: in columns, each node left of all
 * that it leads to and about as high up as those. By id.
 */
std::map<uint32, glm::vec2> ArrangeGraph(const FGraphContent& Content);

/** Where a menu was asked for: with the right button, or by letting go of a new line where there is nothing. */
struct FGraphMenuRequest
{
	/** In the graph. */
	glm::vec2 Position{0.0f};
	/** The node below the mouse, which is selected then. */
	std::optional<uint32> Node;
	/** Where the new line comes from. */
	std::optional<FGraphPinRef> Pin;
};

/** What the user did in a frame. */
struct FGraphActions
{
	/** How far the selected nodes were dragged, not 0 in each frame of a drag. */
	glm::vec2 Moved{0.0f};
	std::optional<FGraphLink> Connect;
	/** A pin whose lines are to go. */
	std::optional<FGraphPinRef> Break;
	std::optional<FGraphMenuRequest> Menu;
	std::optional<uint32> DoubleClicked;
	/** About the selected nodes. */
	bool bDelete = false;
	bool bDuplicate = false;
	bool bCopy = false;
	bool bCut = false;
	/** At FNodeGraphCanvas::GetMouse. */
	bool bPaste = false;
};

/**
 * Where graphs are drawn, and what the user has chosen in one.
 *
 * The right or middle button moves the view and the wheel zooms. A click selects a node, with Ctrl or Shift one more,
 * and dragging from an empty place those in a box; dragging a node moves all that are selected. Dragging from a pin
 * connects it, and Alt and a click takes a pin's lines away. F shows the selected nodes, or all.
 */
class FNodeGraphCanvas
{
public:
	/** Why an output and an input cannot be connected, or an empty text if they can. Shown while a line is dragged. */
	using FCheckLink = std::function<std::string(const FGraphLink& Link)>;

	/** Draws the graph into what is left of the window. Id tells it from others in the window. */
	FGraphActions Draw(const char* Id, const FGraphContent& Content, const FCheckLink& CheckLink);

	const std::vector<uint32>& GetSelection() const { return Selection; }
	void Select(std::vector<uint32> Ids) { Selection = std::move(Ids); }
	bool IsSelected(uint32 Node) const;

	/** Shows all nodes, or the selected ones, in the next frame that is drawn. */
	void FrameContent(bool bSelectionOnly);

	/** Whether the mouse drags something, which is one change however many frames it takes. */
	bool IsDragging() const { return Drag != EDrag::None && Drag != EDrag::View; }

	/** Where the mouse was in the last frame, in the graph. */
	const glm::vec2& GetMouse() const { return Mouse; }
	/** What was in the middle of the last frame, in the graph. */
	glm::vec2 GetCenter() const;
	float GetZoom() const { return Zoom; }

	/** Where the last frame had a pin or the title of a node on the screen, for tests. Nothing for what is not there.
	 */
	std::optional<glm::vec2> FindPin(const FGraphPinRef& Pin) const;
	std::optional<glm::vec2> FindTitle(uint32 Node) const;

	static constexpr float MinZoom = 0.2f;
	static constexpr float MaxZoom = 1.5f;
	/** What nodes are moved by at least. */
	static constexpr float GridSize = 10.0f;

private:
	enum class EDrag : uint8
	{
		None,
		View,
		Nodes,
		Box,
		Line,
	};

	/** A node as it is on the canvas, in the graph's units. */
	struct FLayout
	{
		const FGraphNode* Node = nullptr;
		glm::vec2 Size{0.0f};
		float TitleHeight = 0.0f;
		/** The middles of the pins. */
		std::vector<glm::vec2> Inputs;
		std::vector<glm::vec2> Outputs;
	};

	static FLayout MakeLayout(const FGraphNode& Node);
	const FLayout* FindLayout(uint32 Node) const;
	const FLayout* FindNodeAt(const glm::vec2& Place) const;
	/** The pin at a place, or nearly. */
	std::optional<FGraphPinRef> FindPinAt(const glm::vec2& Place) const;
	static std::optional<glm::vec2> FindPin(const FLayout& Layout, const FGraphPinRef& Pin);

	glm::vec2 ToScreen(const glm::vec2& Place) const { return Origin + (Place - Scroll) * Zoom; }
	glm::vec2 ToGraph(const glm::vec2& Screen) const { return (Screen - Origin) / Zoom + Scroll; }

	void MoveView(bool bHovered);
	void HandleMouse(bool bHovered, const FCheckLink& CheckLink, FGraphActions& Actions);
	void HandleKeys(FGraphActions& Actions);
	void DrawGrid(ImDrawList& DrawList) const;
	void DrawLinks(ImDrawList& DrawList, const FGraphContent& Content) const;
	void DrawNode(ImDrawList& DrawList, const FLayout& Layout, const FGraphContent& Content) const;
	void
	DrawPin(ImDrawList& DrawList, const FGraphPin& Pin, const glm::vec2& Place, bool bOutput, bool bConnected) const;
	void DrawLine(ImDrawList& DrawList, const glm::vec2& From, const glm::vec2& To, ImU32 Color) const;
	void ApplyFraming();

	std::vector<uint32> Selection;
	/** What of the graph is at the canvas's upper left corner. */
	glm::vec2 Scroll{0.0f};
	float Zoom = 1.0f;
	/** On the screen. */
	glm::vec2 Origin{0.0f};
	glm::vec2 Extent{1.0f};
	glm::vec2 Mouse{0.0f};

	EDrag Drag = EDrag::None;
	/** Where the drag began, in the graph. */
	glm::vec2 DragStart{0.0f};
	/** How far the nodes were moved since. */
	glm::vec2 DragMoved{0.0f};
	FGraphPinRef DragPin;
	/** A click on one of several selected nodes selects it alone, unless it becomes a drag. */
	std::optional<uint32> ClickedNode;
	/** What was selected when a box was begun that adds to it. */
	std::vector<uint32> BoxSelection;
	/** Whether the right button has moved the view since it went down, so that it asks for no menu. */
	bool bViewMoved = false;
	/** 0: no, 1: the selection, 2: all. */
	int32 Framing = 2;

	/** Of the last frame. Their nodes are only there while it is drawn. */
	std::vector<FLayout> Layouts;
	/** What FindPin and FindTitle know. */
	struct FDrawnPin
	{
		FGraphPinRef Pin;
		glm::vec2 Place{0.0f};
	};
	std::vector<FDrawnPin> DrawnPins;
	std::vector<std::pair<uint32, glm::vec2>> DrawnTitles;
};
