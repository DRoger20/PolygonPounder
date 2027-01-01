#include "Physics/Joints.h"

#include "Core/Log.h"
#include "Physics/JoltConversions.h"

#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/PointConstraint.h>
#include <Jolt/Physics/Constraints/SliderConstraint.h>

#include <algorithm>
#include <cfloat>
#include <cmath>

namespace
{
bool UsesAxis(EJointType Type)
{
	return Type == EJointType::Hinge || Type == EJointType::Slider;
}

/** Whether two joints have the same settings, apart from the ones that decide where they are. */
bool SameTuning(const FJointComponent& A, const FJointComponent& B)
{
	return A.bLimits == B.bLimits && A.LimitMin == B.LimitMin && A.LimitMax == B.LimitMax && A.bMotor == B.bMotor &&
		   A.MotorSpeed == B.MotorSpeed && A.MotorForce == B.MotorForce && A.SpringFrequency == B.SpringFrequency &&
		   A.SpringDamping == B.SpringDamping && A.bCollideConnected == B.bCollideConnected &&
		   A.BreakForce == B.BreakForce && A.BreakTorque == B.BreakTorque;
}

/** Some vector of length one that is perpendicular to another of length one. */
glm::vec3 MakePerpendicular(const glm::vec3& Axis)
{
	return ToGlm(ToJolt(Axis).GetNormalizedPerpendicular());
}

std::pair<JPH::BodyID, JPH::BodyID> MakePair(JPH::BodyID A, JPH::BodyID B)
{
	return B < A ? std::pair(B, A) : std::pair(A, B);
}

/** Where an end of a constraint is in the world. */
JPH::RVec3 GetWorldPoint(const JPH::Body& Body, const JPH::Mat44& ConstraintToBody)
{
	return Body.GetCenterOfMassTransform() * ConstraintToBody.GetTranslation();
}
} // namespace

FJointSet::~FJointSet()
{
	for (auto& [Entity, Joint] : Joints)
	{
		if (Joint.Constraint != nullptr)
		{
			System.RemoveConstraint(Joint.Constraint);
		}
	}
}

void FJointSet::Sync(const FScene& Scene, const FJointBodyLookup& FindBody)
{
	const FRegistry& Registry = Scene.GetRegistry();
	for (auto Joint = Joints.begin(); Joint != Joints.end();)
	{
		if (Registry.IsValid(Joint->first) && Registry.FindComponent<FJointComponent>(Joint->first) != nullptr)
		{
			++Joint;
			continue;
		}
		Release(Joint->second);
		Joint = Joints.erase(Joint);
	}
	Registry.ForEach<FJointComponent>([&](FEntity Entity, const FJointComponent& Component)
									  { SyncJoint(Scene, Entity, Component, FindBody); });
	if (bIgnoredPairsChanged)
	{
		UpdateIgnoredPairs();
	}
}

std::optional<FJointSet::FAttachment>
FJointSet::FindAttachment(const FScene& Scene, FEntity Entity, const FJointBodyLookup& FindBody)
{
	glm::mat4 ToBody(1.0f);
	for (FEntity Current = Entity; !Current.IsNull(); Current = Scene.GetParent(Current))
	{
		if (const std::optional<FJointBody> Body = FindBody(Current))
		{
			return FAttachment{Current, *Body, ToBody};
		}
		ToBody = Scene.GetRegistry().GetComponent<FTransformComponent>(Current).GetLocalMatrix() * ToBody;
	}
	return std::nullopt;
}

void FJointSet::SyncJoint(const FScene& Scene,
						  FEntity Entity,
						  const FJointComponent& Component,
						  const FJointBodyLookup& FindBody)
{
	const FRegistry& Registry = Scene.GetRegistry();
	FJoint& Joint = Joints[Entity];
	if (Component.bBroken)
	{
		Release(Joint);
		// Mended, it holds the bodies as they are then.
		Joint.Placement.reset();
		Joint.Problem.clear();
		return;
	}

	std::string Problem;
	const std::optional<FAttachment> Owner = FindAttachment(Scene, Entity, FindBody);
	// The world is like a body at its origin.
	std::optional<FAttachment> Connected = FAttachment{NullEntity, FJointBody{}, glm::mat4(1.0f)};
	if (!Component.Connected.IsNull())
	{
		Connected.reset();
		// An entity that was destroyed has taken the joint with it, which is no mistake.
		if (Registry.IsValid(Component.Connected))
		{
			Connected = FindAttachment(Scene, Component.Connected, FindBody);
			if (!Connected)
			{
				Problem = "'" + Registry.GetComponent<FNameComponent>(Component.Connected).Name +
						  "', which it is connected to, has no physics body";
			}
		}
	}
	const glm::vec3 OwnerAxis =
		Owner ? Owner->Body.Scale * (glm::mat3(Owner->ToBody) * Component.Axis) : glm::vec3(0.0f);
	const float AxisLength = glm::length(OwnerAxis);
	if (!Owner)
	{
		Problem = "neither its entity nor a parent of it has a physics body";
	}
	else if (Connected && Connected->Entity == Owner->Entity)
	{
		Problem = "it is connected to its own body";
	}
	else if (UsesAxis(Component.Type) && !(AxisLength > 1e-6f))
	{
		Problem = "its Axis has no direction";
	}
	if (Problem != Joint.Problem)
	{
		Joint.Problem = Problem;
		if (!Problem.empty())
		{
			PP_LOG(Physics,
				   Warning,
				   "The joint of '%s' holds nothing: %s",
				   Registry.GetComponent<FNameComponent>(Entity).Name.c_str(),
				   Problem.c_str());
		}
	}
	if (!Problem.empty() || !Connected)
	{
		Release(Joint);
		return;
	}

	FPlacement Placement;
	Placement.Type = Component.Type;
	Placement.Owner = Owner->Entity;
	Placement.Connected = Connected->Entity;
	Placement.OwnerPoint = Owner->Body.Scale * glm::vec3(Owner->ToBody * glm::vec4(Component.Anchor, 1.0f));
	Placement.OwnerAxis = UsesAxis(Component.Type) ? OwnerAxis / AxisLength : glm::vec3(0.0f, 1.0f, 0.0f);
	if (Component.Type == EJointType::Distance)
	{
		Placement.ConnectedPoint =
			Connected->Body.Scale * glm::vec3(Connected->ToBody * glm::vec4(Component.ConnectedAnchor, 1.0f));
	}
	Placement.ConnectedScale = Connected->Body.Scale;
	if (Joint.Placement != Placement)
	{
		Release(Joint);
		Place(Joint, Placement, Owner->Body, Connected->Body);
	}

	if (Joint.Constraint == nullptr)
	{
		Joint.Settings = Component;
		Joint.OwnerBody = Owner->Body.Id;
		Joint.ConnectedBody = Connected->Body.Id;
		CreateConstraint(Joint);
	}
	else if (!SameTuning(Joint.Settings, Component))
	{
		bIgnoredPairsChanged |= Joint.Settings.bCollideConnected != Component.bCollideConnected;
		Joint.Settings = Component;
		Tune(Joint);
		WakeBodies(Joint);
	}
}

void FJointSet::Place(FJoint& Joint, const FPlacement& Placement, const FJointBody& Owner, const FJointBody& Connected)
{
	Joint.Placement = Placement;
	Joint.OwnerFrame = {Placement.OwnerPoint, Placement.OwnerAxis, MakePerpendicular(Placement.OwnerAxis)};

	// Both ends are the same place now, but for the ones a Distance joint keeps apart.
	const glm::vec3 WorldPoint = Owner.Position + Owner.Rotation * Joint.OwnerFrame.Point;
	const glm::quat ToConnected = glm::conjugate(Connected.Rotation);
	const glm::quat OwnerToConnected = ToConnected * Owner.Rotation;
	Joint.ConnectedFrame = {ToConnected * (WorldPoint - Connected.Position),
							OwnerToConnected * Joint.OwnerFrame.Axis,
							OwnerToConnected * Joint.OwnerFrame.Normal};
	if (Placement.Type == EJointType::Distance)
	{
		Joint.RestDistance = glm::distance(Joint.ConnectedFrame.Point, Placement.ConnectedPoint);
		Joint.ConnectedFrame.Point = Placement.ConnectedPoint;
	}
}

void FJointSet::CreateConstraint(FJoint& Joint)
{
	const auto GetCenterOfMass = [this](JPH::BodyID Id)
	{
		const JPH::BodyLockRead Lock(System.GetBodyLockInterface(), Id);
		return Lock.Succeeded() ? Lock.GetBody().GetShape()->GetCenterOfMass() : JPH::Vec3::sZero();
	};
	// Jolt's first body is the one the angles and positions of the second are measured from.
	const FFrame& First = Joint.ConnectedFrame;
	const FFrame& Second = Joint.OwnerFrame;
	const JPH::RVec3 Point1(ToJolt(First.Point) - GetCenterOfMass(Joint.ConnectedBody));
	const JPH::RVec3 Point2(ToJolt(Second.Point) - GetCenterOfMass(Joint.OwnerBody));
	const auto Create = [&](auto& Settings)
	{
		Settings.mSpace = JPH::EConstraintSpace::LocalToBodyCOM;
		Settings.mPoint1 = Point1;
		Settings.mPoint2 = Point2;
		Joint.Constraint = System.GetBodyInterface().CreateConstraint(&Settings, Joint.ConnectedBody, Joint.OwnerBody);
	};
	switch (Joint.Settings.Type)
	{
		case EJointType::Fixed:
		{
			JPH::FixedConstraintSettings Settings;
			Settings.mAxisX1 = ToJolt(First.Axis);
			Settings.mAxisY1 = ToJolt(First.Normal);
			Settings.mAxisX2 = ToJolt(Second.Axis);
			Settings.mAxisY2 = ToJolt(Second.Normal);
			Create(Settings);
			break;
		}
		case EJointType::Ball:
		{
			JPH::PointConstraintSettings Settings;
			Create(Settings);
			break;
		}
		case EJointType::Hinge:
		{
			JPH::HingeConstraintSettings Settings;
			Settings.mHingeAxis1 = ToJolt(First.Axis);
			Settings.mNormalAxis1 = ToJolt(First.Normal);
			Settings.mHingeAxis2 = ToJolt(Second.Axis);
			Settings.mNormalAxis2 = ToJolt(Second.Normal);
			Create(Settings);
			break;
		}
		case EJointType::Slider:
		{
			JPH::SliderConstraintSettings Settings;
			Settings.mSliderAxis1 = ToJolt(First.Axis);
			Settings.mNormalAxis1 = ToJolt(First.Normal);
			Settings.mSliderAxis2 = ToJolt(Second.Axis);
			Settings.mNormalAxis2 = ToJolt(Second.Normal);
			Create(Settings);
			break;
		}
		case EJointType::Distance:
		{
			JPH::DistanceConstraintSettings Settings;
			Create(Settings);
			break;
		}
	}
	Tune(Joint);
	System.AddConstraint(Joint.Constraint);
	WakeBodies(Joint);
	bIgnoredPairsChanged = true;
}

void FJointSet::Tune(FJoint& Joint)
{
	const FJointComponent& Settings = Joint.Settings;
	const JPH::SpringSettings Spring(JPH::ESpringMode::FrequencyAndDamping,
									 std::max(Settings.SpringFrequency, 0.0f),
									 std::max(Settings.SpringDamping, 0.0f));
	const JPH::EMotorState MotorState = Settings.bMotor ? JPH::EMotorState::Velocity : JPH::EMotorState::Off;
	const float MotorForce = std::max(Settings.MotorForce, 0.0f);
	switch (Settings.Type)
	{
		case EJointType::Fixed:
		case EJointType::Ball:
			break;
		case EJointType::Hinge:
		{
			JPH::HingeConstraint& Hinge = static_cast<JPH::HingeConstraint&>(*Joint.Constraint);
			const float Min = std::clamp(glm::radians(Settings.LimitMin), -JPH::JPH_PI, 0.0f);
			const float Max = std::clamp(glm::radians(Settings.LimitMax), 0.0f, JPH::JPH_PI);
			Hinge.SetLimits(Settings.bLimits ? Min : -JPH::JPH_PI, Settings.bLimits ? Max : JPH::JPH_PI);
			Hinge.SetLimitsSpringSettings(Spring);
			Hinge.GetMotorSettings().SetTorqueLimit(MotorForce);
			Hinge.SetTargetAngularVelocity(glm::radians(Settings.MotorSpeed));
			Hinge.SetMotorState(MotorState);
			break;
		}
		case EJointType::Slider:
		{
			JPH::SliderConstraint& Slider = static_cast<JPH::SliderConstraint&>(*Joint.Constraint);
			Slider.SetLimits(Settings.bLimits ? std::min(Settings.LimitMin, 0.0f) : -FLT_MAX,
							 Settings.bLimits ? std::max(Settings.LimitMax, 0.0f) : FLT_MAX);
			Slider.SetLimitsSpringSettings(Spring);
			Slider.GetMotorSettings().SetForceLimit(MotorForce);
			Slider.SetTargetVelocity(Settings.MotorSpeed);
			Slider.SetMotorState(MotorState);
			break;
		}
		case EJointType::Distance:
		{
			JPH::DistanceConstraint& Distance = static_cast<JPH::DistanceConstraint&>(*Joint.Constraint);
			const float Min = std::max(Settings.LimitMin, 0.0f);
			const float Max = std::max(Settings.LimitMax, Min);
			Distance.SetDistance(Settings.bLimits ? Min : Joint.RestDistance,
								 Settings.bLimits ? Max : Joint.RestDistance);
			Distance.SetLimitsSpringSettings(Spring);
			break;
		}
	}
}

void FJointSet::Release(FJoint& Joint)
{
	if (Joint.Constraint == nullptr)
	{
		return;
	}
	System.RemoveConstraint(Joint.Constraint);
	Joint.Constraint = nullptr;
	WakeBodies(Joint);
	bIgnoredPairsChanged = true;
}

void FJointSet::ReleaseBody(JPH::BodyID Body)
{
	for (auto& [Entity, Joint] : Joints)
	{
		if (Joint.OwnerBody == Body || Joint.ConnectedBody == Body)
		{
			Release(Joint);
		}
	}
}

void FJointSet::WakeBodies(const FJoint& Joint)
{
	JPH::BodyInterface& Interface = System.GetBodyInterface();
	for (const JPH::BodyID Id : {Joint.OwnerBody, Joint.ConnectedBody})
	{
		if (!Id.IsInvalid())
		{
			Interface.ActivateBody(Id);
			// Whether the two collide may have changed, and Jolt remembers the contacts of bodies that stay in place.
			Interface.InvalidateContactCache(Id);
		}
	}
}

void FJointSet::UpdateIgnoredPairs()
{
	IgnoredPairs.clear();
	for (const auto& [Entity, Joint] : Joints)
	{
		if (Joint.Constraint != nullptr && !Joint.ConnectedBody.IsInvalid() && !Joint.Settings.bCollideConnected)
		{
			IgnoredPairs.push_back(MakePair(Joint.OwnerBody, Joint.ConnectedBody));
		}
	}
	std::sort(IgnoredPairs.begin(), IgnoredPairs.end());
	bIgnoredPairsChanged = false;
}

bool FJointSet::ShouldIgnoreContacts(JPH::BodyID A, JPH::BodyID B) const
{
	return std::binary_search(IgnoredPairs.begin(), IgnoredPairs.end(), MakePair(A, B));
}

std::pair<float, float> FJointSet::GetImpulses(const FJoint& Joint)
{
	// Motors are not counted: what they drive gives way.
	switch (Joint.Settings.Type)
	{
		case EJointType::Fixed:
		{
			const JPH::FixedConstraint& Fixed = static_cast<const JPH::FixedConstraint&>(*Joint.Constraint);
			return {Fixed.GetTotalLambdaPosition().Length(), Fixed.GetTotalLambdaRotation().Length()};
		}
		case EJointType::Ball:
			return {static_cast<const JPH::PointConstraint&>(*Joint.Constraint).GetTotalLambdaPosition().Length(),
					0.0f};
		case EJointType::Hinge:
		{
			const JPH::HingeConstraint& Hinge = static_cast<const JPH::HingeConstraint&>(*Joint.Constraint);
			const JPH::Vector<2> Twist = Hinge.GetTotalLambdaRotation();
			return {Hinge.GetTotalLambdaPosition().Length(),
					glm::length(glm::vec3(Twist[0], Twist[1], Hinge.GetTotalLambdaRotationLimits()))};
		}
		case EJointType::Slider:
		{
			const JPH::SliderConstraint& Slider = static_cast<const JPH::SliderConstraint&>(*Joint.Constraint);
			const JPH::Vector<2> Pull = Slider.GetTotalLambdaPosition();
			return {glm::length(glm::vec3(Pull[0], Pull[1], Slider.GetTotalLambdaPositionLimits())),
					Slider.GetTotalLambdaRotation().Length()};
		}
		case EJointType::Distance:
			return {std::abs(static_cast<const JPH::DistanceConstraint&>(*Joint.Constraint).GetTotalLambdaPosition()),
					0.0f};
	}
	return {0.0f, 0.0f};
}

std::vector<FJointBreakEvent> FJointSet::BreakOverloaded(FScene& Scene, float DeltaSeconds)
{
	std::vector<FJointBreakEvent> Events;
	for (auto& [Entity, Joint] : Joints)
	{
		const float BreakForce = Joint.Settings.BreakForce;
		const float BreakTorque = Joint.Settings.BreakTorque;
		if (Joint.Constraint == nullptr || (BreakForce <= 0.0f && BreakTorque <= 0.0f))
		{
			continue;
		}
		const auto [Impulse, AngularImpulse] = GetImpulses(Joint);
		const float Force = Impulse / DeltaSeconds;
		const float Torque = AngularImpulse / DeltaSeconds;
		const bool bTornOff = BreakForce > 0.0f && Force > BreakForce;
		if (!bTornOff && !(BreakTorque > 0.0f && Torque > BreakTorque))
		{
			continue;
		}
		Scene.GetRegistry().GetComponent<FJointComponent>(Entity).bBroken = true;
		Events.push_back({Entity, Joint.Placement->Owner, Joint.Placement->Connected, bTornOff ? Force : Torque});
		Release(Joint);
	}
	// The same ones in the same order in each run.
	std::sort(Events.begin(),
			  Events.end(),
			  [](const FJointBreakEvent& A, const FJointBreakEvent& B) { return A.Joint.Index < B.Joint.Index; });
	return Events;
}

void FJointSet::WriteBack(FScene& Scene) const
{
	for (const auto& [Entity, Joint] : Joints)
	{
		if (Joint.Constraint == nullptr)
		{
			continue;
		}
		float& Position = Scene.GetRegistry().GetComponent<FJointComponent>(Entity).Position;
		switch (Joint.Settings.Type)
		{
			case EJointType::Fixed:
			case EJointType::Ball:
				Position = 0.0f;
				break;
			case EJointType::Hinge:
				Position = glm::degrees(static_cast<const JPH::HingeConstraint&>(*Joint.Constraint).GetCurrentAngle());
				break;
			case EJointType::Slider:
				Position = static_cast<const JPH::SliderConstraint&>(*Joint.Constraint).GetCurrentPosition();
				break;
			case EJointType::Distance:
			{
				const JPH::TwoBodyConstraint& Constraint = *Joint.Constraint;
				Position = JPH::Vec3(GetWorldPoint(*Constraint.GetBody1(), Constraint.GetConstraintToBody1Matrix()) -
									 GetWorldPoint(*Constraint.GetBody2(), Constraint.GetConstraintToBody2Matrix()))
							   .Length();
				break;
			}
		}
	}
}
