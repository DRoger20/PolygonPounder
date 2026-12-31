#include "Editor/EditorCamera.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

void FEditorCamera::Orbit(float DeltaYaw, float DeltaPitch)
{
	Yaw = std::remainder(Yaw + DeltaYaw, 2.0f * glm::pi<float>());
	Pitch = std::clamp(Pitch + DeltaPitch, -PitchLimit, PitchLimit);
}

void FEditorCamera::Pan(const glm::vec2& Delta, float ViewportHeight)
{
	if (ViewportHeight <= 0.0f)
	{
		return;
	}
	// The view plane through the target spans this many world units over the viewport's height.
	const float WorldPerPixel = 2.0f * Distance * std::tan(glm::radians(Lens.FovYDegrees) * 0.5f) / ViewportHeight;
	const glm::mat4 CameraToWorld = GetCameraToWorld();
	const glm::vec3 Right(CameraToWorld[0]);
	const glm::vec3 Up(CameraToWorld[1]);
	// Dragging right moves the scene right, so the camera moves left; screen y grows downwards.
	Target += (-Delta.x * Right + Delta.y * Up) * WorldPerPixel;
}

void FEditorCamera::Zoom(float Steps)
{
	Distance = std::clamp(Distance * std::pow(0.85f, Steps), MinDistance, MaxDistance);
}

void FEditorCamera::Look(float DeltaYaw, float DeltaPitch)
{
	const glm::vec3 Position = GetPosition();
	Orbit(DeltaYaw, DeltaPitch);
	// The rotation is turned; the camera goes back where it was, with the target in front of it.
	const glm::vec3 Forward = -glm::vec3(GetCameraToWorld()[2]);
	Target = Position + Forward * Distance;
}

void FEditorCamera::Fly(const glm::vec3& Direction, float DeltaSeconds)
{
	glm::vec3 Clamped = Direction;
	if (const float Length = glm::length(Clamped); Length > 1.0f)
	{
		Clamped /= Length;
	}
	const glm::mat4 CameraToWorld = GetCameraToWorld();
	const glm::vec3 Move = glm::vec3(CameraToWorld[0]) * Clamped.x + glm::vec3(0.0f, 1.0f, 0.0f) * Clamped.y +
						   glm::vec3(CameraToWorld[2]) * Clamped.z;
	// The camera keeps its distance from the target, so both move.
	Target += Move * FlySpeed * DeltaSeconds;
}

glm::vec3 FEditorCamera::GetRayDirection(const glm::vec2& Ndc, float AspectRatio) const
{
	const float TanHalfFov = std::tan(glm::radians(Lens.FovYDegrees) * 0.5f);
	return glm::normalize(
		glm::vec3(GetCameraToWorld() * glm::vec4(Ndc.x * TanHalfFov * AspectRatio, Ndc.y * TanHalfFov, -1.0f, 0.0f)));
}

glm::vec3 FEditorCamera::GetGroundPoint(const glm::vec2& Ndc, float AspectRatio) const
{
	const glm::vec3 Direction = GetRayDirection(Ndc, AspectRatio);
	const glm::vec3 Position = GetPosition();
	if (Direction.y < 0.0f && Position.y > 0.0f)
	{
		const float Along = -Position.y / Direction.y;
		if (Along <= MaxGroundDistance)
		{
			// Exactly on it, whatever rounding says.
			glm::vec3 Point = Position + Direction * Along;
			Point.y = 0.0f;
			return Point;
		}
	}
	return Position + Direction * Distance;
}

void FEditorCamera::ChangeFlySpeed(float Steps)
{
	FlySpeed = std::clamp(FlySpeed * std::pow(1.25f, Steps), MinFlySpeed, MaxFlySpeed);
}

void FEditorCamera::Frame(const glm::vec3& Center, float Radius)
{
	Target = Center;
	const float HalfFov = glm::radians(Lens.FovYDegrees) * 0.5f;
	Distance = std::clamp(std::max(Radius, 0.01f) / std::sin(HalfFov) * 1.1f, MinDistance, MaxDistance);
}

glm::vec3 FEditorCamera::GetPosition() const
{
	return glm::vec3(GetCameraToWorld()[3]);
}

glm::mat4 FEditorCamera::GetCameraToWorld() const
{
	const glm::quat Rotation =
		glm::angleAxis(Yaw, glm::vec3(0.0f, 1.0f, 0.0f)) * glm::angleAxis(Pitch, glm::vec3(1.0f, 0.0f, 0.0f));
	// The camera looks down its -Z, so it sits on its +Z side of the target.
	const glm::vec3 Position = Target + Rotation * glm::vec3(0.0f, 0.0f, Distance);
	return glm::translate(glm::mat4(1.0f), Position) * glm::mat4_cast(Rotation);
}

FRenderView FEditorCamera::GetView() const
{
	FRenderView View;
	View.CameraToWorld = GetCameraToWorld();
	View.Camera = Lens;
	return View;
}
