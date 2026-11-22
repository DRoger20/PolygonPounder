#include "Core/Components.h"

glm::mat4 FTransformComponent::GetLocalMatrix() const
{
	glm::mat4 Matrix = glm::mat4_cast(Rotation);
	Matrix[0] *= Scale.x;
	Matrix[1] *= Scale.y;
	Matrix[2] *= Scale.z;
	Matrix[3] = glm::vec4(Position, 1.0f);
	return Matrix;
}
