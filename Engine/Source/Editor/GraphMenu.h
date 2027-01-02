#pragma once

#include "Editor/NodeGraph.h"

#include <imgui.h>

#include <optional>
#include <span>
#include <string>

/** A kind of node that can be added to a graph. */
struct FGraphMenuItem
{
	std::string Category;
	std::string Title;
	std::string Tooltip;
	/** What finds it too, such as the name that it has in files. */
	std::string Keywords;
};

/**
 * The menus of a node graph: on an empty place the nodes that can be added, by category and with a field to search for
 * one, and on a node what can be done with the selected ones.
 */
class FGraphMenu
{
public:
	/** Opens the menu that was asked for, in the same window as Draw. */
	void Open(const FGraphMenuRequest& InRequest);

	/** What the menu that was opened last is about. */
	const FGraphMenuRequest& GetRequest() const { return Request; }

	/**
	 * Draws the menu while it is open. Returns which of the items is to be added, and sets in Actions what is to be
	 * done with the selected nodes.
	 */
	std::optional<size_t> Draw(std::span<const FGraphMenuItem> Items, FGraphActions& Actions);

private:
	std::optional<size_t> DrawItems(std::span<const FGraphMenuItem> Items);

	FGraphMenuRequest Request;
	ImGuiTextFilter Filter;
};
