#include "Core/NavigationTypes.h"

float FNavigationPath::GetLength() const
{
	float Length = 0.0f;
	for (size_t Index = 1; Index < Points.size(); ++Index)
	{
		Length += glm::distance(Points[Index - 1], Points[Index]);
	}
	return Length;
}
