#include "Core/Components.h"
#include "Core/Frustum.h"

#include <doctest/doctest.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <limits>
#include <vector>

namespace
{
/** What a camera at Position sees that looks down -Z, 90 degrees high and wide, from 1 to 100 m. */
FFrustum MakeFrustum(const glm::vec3& Position = glm::vec3(0.0f))
{
	FCameraView View;
	View.CameraToWorld = glm::translate(glm::mat4(1.0f), Position);
	View.Camera.FovYDegrees = 90.0f;
	View.Camera.NearPlane = 1.0f;
	View.Camera.FarPlane = 100.0f;
	return FFrustum(View.GetViewProjectionMatrix(1.0f));
}

/** A box of 1 m. */
constexpr FBounds Box{glm::vec3(-0.5f), glm::vec3(0.5f)};

glm::mat4 At(float X, float Y, float Z)
{
	return glm::translate(glm::mat4(1.0f), glm::vec3(X, Y, Z));
}
} // namespace

TEST_CASE("A frustum holds what is in front of the camera and nothing beside, behind or beyond it")
{
	const FFrustum Frustum = MakeFrustum();
	CHECK(Frustum.Intersects(Box, At(0.0f, 0.0f, -10.0f)));

	// At 10 m it is 20 m wide and high. A box that is only partly outside is in it.
	for (const float Sign : {-1.0f, 1.0f})
	{
		CHECK(Frustum.Intersects(Box, At(Sign * 10.4f, 0.0f, -10.0f)));
		CHECK_FALSE(Frustum.Intersects(Box, At(Sign * 11.1f, 0.0f, -10.0f)));
		CHECK(Frustum.Intersects(Box, At(0.0f, Sign * 10.4f, -10.0f)));
		CHECK_FALSE(Frustum.Intersects(Box, At(0.0f, Sign * 11.1f, -10.0f)));
	}
	CHECK(Frustum.Intersects(Box, At(0.0f, 0.0f, -0.6f)));
	CHECK_FALSE(Frustum.Intersects(Box, At(0.0f, 0.0f, -0.4f)));
	CHECK_FALSE(Frustum.Intersects(Box, At(0.0f, 0.0f, 10.0f)));
	CHECK(Frustum.Intersects(Box, At(0.0f, 0.0f, -100.4f)));
	CHECK_FALSE(Frustum.Intersects(Box, At(0.0f, 0.0f, -100.6f)));
}

TEST_CASE("A frustum follows the camera it is made for")
{
	const FFrustum Frustum = MakeFrustum(glm::vec3(1000.0f, 0.0f, 0.0f));
	CHECK(Frustum.Intersects(Box, At(1000.0f, 0.0f, -10.0f)));
	CHECK_FALSE(Frustum.Intersects(Box, At(0.0f, 0.0f, -10.0f)));
}

TEST_CASE("Boxes are tested where their matrix puts them: turned, stretched, mirrored and flat")
{
	const FFrustum Frustum = MakeFrustum();
	// A pole of 6 m whose middle is 2 m outside: standing it misses the frustum, lying down it reaches in.
	const FBounds Pole{glm::vec3(-0.1f, -3.0f, -0.1f), glm::vec3(0.1f, 3.0f, 0.1f)};
	const glm::mat4 Beside = At(12.0f, 0.0f, -10.0f);
	CHECK_FALSE(Frustum.Intersects(Pole, Beside));
	const glm::mat4 Lying = Beside * glm::mat4_cast(glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 0.0f, 1.0f)));
	CHECK(Frustum.Intersects(Pole, Lying));

	CHECK(Frustum.Intersects(Box, glm::scale(Beside, glm::vec3(6.0f, 1.0f, 1.0f))));
	CHECK(Frustum.Intersects(Box, glm::scale(Beside, glm::vec3(-6.0f, 1.0f, 1.0f))));

	// A box that is not around its origin.
	const FBounds Shifted{glm::vec3(-8.0f, -0.5f, -0.5f), glm::vec3(-7.0f, 0.5f, 0.5f)};
	CHECK(Frustum.Intersects(Shifted, Beside));
	CHECK_FALSE(Frustum.Intersects(Shifted, At(-12.0f, 0.0f, -10.0f)));

	const FBounds Ground{glm::vec3(-500.0f, 0.0f, -500.0f), glm::vec3(500.0f, 0.0f, 500.0f)};
	CHECK(Frustum.Intersects(Ground, At(0.0f, -1.0f, 0.0f)));
	CHECK_FALSE(Frustum.Intersects(Ground, At(0.0f, -1.0f, 500.0f)));
}

TEST_CASE("A box all around the camera is in its frustum, and boxes without usable numbers are kept")
{
	const FFrustum Frustum = MakeFrustum();
	CHECK(Frustum.Intersects(Box, glm::scale(glm::mat4(1.0f), glm::vec3(5000.0f))));

	const float NaN = std::numeric_limits<float>::quiet_NaN();
	CHECK(Frustum.Intersects(Box, At(NaN, 0.0f, 10.0f)));
	CHECK(Frustum.Intersects(Box, glm::mat4(NaN)));
}

TEST_CASE("Shapes given by their corners are outside when all of these are beyond the same side")
{
	const FFrustum Frustum = MakeFrustum();
	const auto Intersects = [&Frustum](const std::vector<glm::vec3>& Points) { return Frustum.Intersects(Points); };
	CHECK(Intersects({glm::vec3(0.0f, 0.0f, -10.0f)}));
	CHECK_FALSE(Intersects({glm::vec3(0.0f, 0.0f, 10.0f), glm::vec3(3.0f, 0.0f, 5.0f)}));
	// All corners are outside, but the middle is not.
	CHECK(Intersects({glm::vec3(-500.0f, 0.0f, -10.0f), glm::vec3(500.0f, 0.0f, -10.0f)}));
}
