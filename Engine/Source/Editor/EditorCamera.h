#pragma once

#include "Core/Components.h"
#include "Graphics/Renderer.h"

#include <glm/glm.hpp>

/**
 * The editor viewport's camera, which is not part of the scene: it looks at a target point. Yaw turns around world +Y,
 * pitch tilts up and down (clamped short of straight up and down), and the camera sits Distance away from the target
 * looking at it. At yaw 0 and pitch 0 it looks down -Z, like a camera entity with no rotation. It orbits the target, or
 * flies, turning where it stands and taking the target along, as Unreal's does with the right mouse button held.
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

	/** Turns the camera where it stands by radians of yaw and pitch: the target moves, staying in front of it. */
	void Look(float DeltaYaw, float DeltaPitch);

	/**
	 * Moves camera and target together, at FlySpeed for DeltaSeconds, along Direction: x to the camera's right, y up
	 * the world (not the camera), z backwards from where the camera looks. A direction longer than 1 is shortened to 1.
	 */
	void Fly(const glm::vec3& Direction, float DeltaSeconds);

	/** The way from the camera through a point of the view, of length 1. Ndc and AspectRatio as in GetGroundPoint. */
	glm::vec3 GetRayDirection(const glm::vec2& Ndc, float AspectRatio) const;

	/**
	 * Where something put at a point of the view goes if there is nothing to put it on: where the ray from the camera
	 * through it meets the ground (the plane y = 0) within MaxGroundDistance, else Distance along the ray. Ndc is the
	 * point in normalised device coordinates, -1 to 1 with +y up; AspectRatio is the view's width over its height.
	 */
	glm::vec3 GetGroundPoint(const glm::vec2& Ndc, float AspectRatio) const;

	/** Changes the flying speed by steps of 25% (positive is faster), between MinFlySpeed and MaxFlySpeed. */
	void ChangeFlySpeed(float Steps);
	float GetFlySpeed() const { return FlySpeed; }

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
	/** Flying speeds in metres per second. */
	static constexpr float MinFlySpeed = 0.1f;
	static constexpr float MaxFlySpeed = 500.0f;
	static constexpr float DefaultFlySpeed = 5.0f;
	/** The farthest ground GetGroundPoint puts things on, in metres. */
	static constexpr float MaxGroundDistance = 100.0f;

private:
	glm::vec3 Target{0.0f};
	float Distance = 10.0f;
	float Yaw = 0.6f;
	float Pitch = -0.45f;
	float FlySpeed = DefaultFlySpeed;
};
