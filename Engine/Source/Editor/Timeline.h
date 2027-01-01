#pragma once

#include "Core/CoreTypes.h"

#include <imgui.h>

#include <string>

/**
 * Seconds along the width of a panel, for the rows of the Animation panel and the Sequencer: which pixel stands for
 * which time.
 */
struct FTimeline
{
	/** Where the time Start is on the screen, and how many pixels there are to End. */
	float Left = 0.0f;
	float Width = 1.0f;
	/** In seconds. End is after Start. */
	float Start = 0.0f;
	float End = 1.0f;

	float GetX(float Time) const { return Left + (Time - Start) / (End - Start) * Width; }
	/** Kept between Start and End. */
	float GetTime(float X) const;
	/** Seconds that so many pixels stand for. */
	float GetSeconds(float Pixels) const { return Pixels / Width * (End - Start); }
};

/** The time between two numbers on a ruler: 1, 2 or 5 times a power of ten, at least MinPixels apart. */
float GetTimelineStep(const FTimeline& Timeline, float MinPixels);

/**
 * A row with the times on it, where the mouse puts Time by clicking and dragging. Returns true in the frames in which
 * it does.
 */
bool DrawTimelineRuler(const char* Id, const FTimeline& Timeline, float& Time);

/** The line that shows where Time is, from Top down to Bottom on the screen. */
void DrawTimelineHead(const FTimeline& Timeline, float Time, float Top, float Bottom);

/** What the mouse did to something on a timeline. */
struct FTimelineMark
{
	/** It was pressed on. */
	bool bPressed = false;
	/** It is being dragged, and Time follows. */
	bool bDragged = false;
	/** It was let go of after a drag. */
	bool bDropped = false;
};

/**
 * A mark at a time, such as a key or an event, in the middle of a row that is Height pixels high and begins at Top on
 * the screen. The mouse drags it along the row, which changes Time. Label is written beside it.
 */
FTimelineMark DrawTimelineMark(const char* Id,
							   const FTimeline& Timeline,
							   float& Time,
							   float Top,
							   float Height,
							   bool bSelected,
							   const std::string& Label = {});
