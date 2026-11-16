// Bot control surface of AFPSCharacter: the bot presses the same "buttons" a player does.
#include "FPSCharacter.h"
#include "FPSWeapon.h"
#include "Camera/CameraComponent.h"
#include "Components/SkeletalMeshComponent.h"

void AFPSCharacter::BotPressPrimary(bool bDown)
{
	if (bDown)
	{
		StartFire();
	}
	else
	{
		StopFire();
	}
}

void AFPSCharacter::BotPressSecondary(bool bDown)
{
	if (bDown)
	{
		OnSecondaryPressed();
	}
	else
	{
		OnSecondaryReleased();
	}
}

FVector AFPSCharacter::GetEyeLocation() const
{
	return FirstPersonCamera ? FirstPersonCamera->GetComponentLocation() : GetActorLocation() + FVector(0.f, 0.f, BaseEyeHeight);
}

FVector AFPSCharacter::GetAimPoint(bool bHead) const
{
	static const FName HeadBone(TEXT("head"));
	static const FName ChestBone(TEXT("spine_03"));
	const USkeletalMeshComponent* Body = GetMesh();
	const FName Bone = bHead ? HeadBone : ChestBone;
	if (Body && Body->GetSkeletalMeshAsset() && Body->DoesSocketExist(Bone))
	{
		return Body->GetSocketLocation(Bone);
	}
	return GetActorLocation() + FVector(0.f, 0.f, bHead ? 60.f : 30.f);
}
