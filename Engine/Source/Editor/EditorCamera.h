#pragma once

#include "Core/Components.h"
#include "Graphics/Renderer.h"

#include <glm/glm.hpp>

/**
 * The editor viewport's camera, which is not part of the scene: it orbits a target point. Yaw turns around world +Y,
 * pitch tilts up and down (clamped short of straight up and down), and the camera sits Distance away from the target
 * looking at it. At yaw 0 and pitch 0 it looks down -Z, like a camera entity with no rotation.
 */
class FEditorCamera
{
public:
	/** Turns the camera around the target by radians of yaw and pitch. */
	void Orbit(float DeltaYaw, float DeltaPitch);

	/**
	 * Slides camera and target across the view plane, so a point under the cursor follows it: Delta is the cursor's
	 * movement in pixels and ViewportHeight the viewport's height in pixels.
	 */
	void Pan(const glm::vec2& Delta, float ViewportHeight);

	/** Moves towards the target (positive steps) or away from it; each step changes the distance by 15%. */
	void Zoom(float Steps);

	/** Aims at Center from far enough away to see a sphere of Radius, keeping the viewing direction. */
	void Frame(const glm::vec3& Center, float Radius);

	glm::vec3 GetTarget() const { return Target; }
	float GetDistance() const { return Distance; }
	float GetYaw() const { return Yaw; }
	float GetPitch() const { return Pitch; }
	glm::vec3 GetPosition() const;

	/** Camera to world transform. */
	glm::mat4 GetCameraToWorld() const;

	/** The view for FRenderer::Render. */
	FRenderView GetView() const;

	/** Projection settings and clear colour of the view. */
	FCameraComponent Lens;

	static constexpr float MinDistance = 0.05f;
	static constexpr float MaxDistance = 10000.0f;
	/** Pitch stays this far (radians) from straight up and down, where the orbit would flip. */
	static constexpr float PitchLimit = 1.55f;

private:
	glm::vec3 Target{0.0f};
	float Distance = 10.0f;
	float Yaw = 0.6f;
	float Pitch = -0.45f;
};
