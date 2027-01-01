#pragma once

#include "Core/CoreTypes.h"
#include "Core/MeshData.h"

#include <glm/glm.hpp>

#include <span>
#include <vector>

/**
 * Finds what cannot be seen because something else is in front of it, before anything is drawn: a picture of how far
 * away the nearest surface is, drawn on the CPU from the meshes that hide the most, and then asked about the boxes
 * around all others. It is coarse, but never in a way that something which shows is called hidden, but for gaps
 * narrower than one of its samples.
 *
 * The picture is made of tiles of 8 x 8 samples. A tile knows the distance within which all of it is covered, and a
 * second one for which samples are covered so far, as several triangles cover most tiles together (after Hasselgren,
 * Andersson and Akenine-Moeller, Masked Software Occlusion Culling).
 */
class FOcclusionBuffer
{
public:
	/** Begins a new picture as a camera sees it, for an image of this size. Nothing hides anything yet. */
	void Begin(const glm::mat4& InViewProjection, uint32 ImageWidth, uint32 ImageHeight);

	/** No picture: nothing is hidden. */
	void Clear();

	/**
	 * Draws the triangles of a mesh, three indices each, as the renderer does: counter-clockwise ones only, or those of
	 * both sides. The result is the better the nearer ones come first.
	 */
	void AddOccluder(std::span<const glm::vec3> Positions,
					 std::span<const uint32> Indices,
					 const glm::mat4& World,
					 bool bBothSides);

	/**
	 * True if a box moved by World is behind what was drawn, all of it that is in the image. Not for one that is
	 * outside of the image, or that the camera is in.
	 */
	bool IsHidden(const FBounds& Bounds, const glm::mat4& World) const;

	/** Triangles that were drawn since Begin. */
	uint32 GetNumTriangles() const { return NumTriangles; }

private:
	// Distances are 1 / distance along the view: they change evenly over a surface in the image, and 0 is infinitely
	// far.
	struct FTile
	{
		/** All of the tile is covered by something at least this near. */
		float Covered = 0.0f;
		/** The samples in Mask are covered by something at least this near. */
		float Partly = 0.0f;
		uint64 Mask = 0;
	};

	/** x and y in samples from the top left, z: 1 / distance. */
	struct FCorner
	{
		double X;
		double Y;
		float Nearness;
	};

	void DrawTriangle(const FCorner& A, const FCorner& B, const FCorner& C);
	static void Cover(FTile& Tile, uint64 Mask, float Nearness);
	FCorner Project(const glm::vec4& Clip) const;

	glm::mat4 ViewProjection{1.0f};
	int32 TilesX = 0;
	int32 TilesY = 0;
	std::vector<FTile> Tiles;
	uint32 NumTriangles = 0;
};
