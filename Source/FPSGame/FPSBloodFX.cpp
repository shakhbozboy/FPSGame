#include "FPSBloodFX.h"
#include "FPSCharacter.h"
#include "Components/StaticMeshComponent.h"
#include "Components/DecalComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInterface.h"

namespace
{
	UMaterialInterface* BloodMaterial()
	{
		static TWeakObjectPtr<UMaterialInterface> Cached;
		if (!Cached.IsValid())
		{
			Cached = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/FX/Blood/M_Blood.M_Blood"));
		}
		return Cached.Get();
	}

	UMaterialInterface* BloodDecalMaterial()
	{
		static TWeakObjectPtr<UMaterialInterface> Cached;
		if (!Cached.IsValid())
		{
			Cached = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/FX/Blood/M_BloodDecal.M_BloodDecal"));
		}
		return Cached.Get();
	}

	UStaticMesh* SphereMesh()
	{
		static TWeakObjectPtr<UStaticMesh> Cached;
		if (!Cached.IsValid())
		{
			Cached = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
		}
		return Cached.Get();
	}
}

AFPSBloodFX::AFPSBloodFX()
{
	PrimaryActorTick.bCanEverTick = true;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetReplicates(false);
	InitialLifeSpan = Lifetime + 0.1f;
}

void AFPSBloodFX::Start(const FVector& ShotDirection)
{
	UStaticMesh* Sphere = SphereMesh();
	UMaterialInterface* Mat = BloodMaterial();
	if (!Sphere)
	{
		return;
	}
	auto MakeSphere = [&]()
	{
		UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this);
		C->SetStaticMesh(Sphere);
		if (Mat)
		{
			C->SetMaterial(0, Mat);
		}
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->CastShadow = false;
		C->SetupAttachment(RootComponent);
		C->RegisterComponent();
		return C;
	};

	// Droplets mostly continue along the bullet, some kick back toward the shooter.
	const FVector Dir = ShotDirection.GetSafeNormal();
	for (int32 i = 0; i < 60; ++i)
	{
		const bool bBack = i < 15;
		const FVector Spread = FMath::VRand() * FMath::FRandRange(60.f, 220.f);
		const FVector Vel = (bBack ? -Dir * FMath::FRandRange(80.f, 200.f) : Dir * FMath::FRandRange(250.f, 650.f)) + Spread + FVector(0.f, 0.f, FMath::FRandRange(60.f, 220.f));
		UStaticMeshComponent* Drop = MakeSphere();
		// Mostly tiny mist drops, a few slightly larger ones.
		const float Size = FMath::FRand() < 0.8f ? FMath::FRandRange(0.004f, 0.009f) : FMath::FRandRange(0.01f, 0.016f);
		Drop->SetWorldScale3D(FVector(Size));
		Drops.Add(Drop);
		Velocities.Add(Vel);
		Sizes.Add(Size);
	}
}

void AFPSBloodFX::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	Age += DeltaSeconds;
	const float T = FMath::Clamp(Age / Lifetime, 0.f, 1.f);
	for (int32 i = 0; i < Drops.Num(); ++i)
	{
		Velocities[i].Z -= 980.f * DeltaSeconds;
		Velocities[i] *= FMath::Max(0.f, 1.f - 1.5f * DeltaSeconds);
		Drops[i]->AddWorldOffset(Velocities[i] * DeltaSeconds);
		// Stretch along the direction of travel, shrink away near the end.
		const float Shrink = 1.f - FMath::Square(T);
		Drops[i]->SetWorldRotation(FRotationMatrix::MakeFromX(Velocities[i]).Rotator());
		const float Stretch = FMath::Clamp(Velocities[i].Size() / 120.f, 1.f, 6.f);
		Drops[i]->SetWorldScale3D(FVector(Sizes[i] * Stretch, Sizes[i], Sizes[i]) * Shrink);
	}
	if (Burst)
	{
		// Quick puff: grows for the first fifth, then collapses.
		const float B = T < 0.2f ? T / 0.2f : FMath::Max(0.f, 1.f - (T - 0.2f) / 0.3f);
		Burst->SetWorldScale3D(FVector(0.1f + 0.3f * B) * (T < 0.5f ? 1.f : 0.f));
	}
}

void AFPSBloodFX::SpawnBloodHit(UWorld* World, const FHitResult& Hit, const FVector& ShotDirection)
{
	if (!World || World->GetNetMode() == NM_DedicatedServer)
	{
		return;
	}
	const FVector Dir = ShotDirection.GetSafeNormal();
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (AFPSBloodFX* FX = World->SpawnActor<AFPSBloodFX>(Hit.ImpactPoint, FRotator::ZeroRotator, Params))
	{
		FX->Start(Dir);
	}

	UMaterialInterface* Decal = BloodDecalMaterial();
	AFPSCharacter* Victim = Cast<AFPSCharacter>(Hit.GetActor());
	if (!Decal || !Victim)
	{
		return;
	}

	// Wound on the body. The bullet hit the collision capsule, so find the real body surface along the shot first.
	USkeletalMeshComponent* Body = Victim->GetMesh();
	if (Body && Body->GetSkeletalMeshAsset())
	{
		FVector Point = Hit.ImpactPoint;
		FVector Normal = -Dir;
		FHitResult BodyHit;
		if (Body->LineTraceComponent(BodyHit, Hit.ImpactPoint - Dir * 10.f, Hit.ImpactPoint + Dir * 80.f, FCollisionQueryParams(SCENE_QUERY_STAT(BloodWound), false)))
		{
			Point = BodyHit.ImpactPoint;
			Normal = BodyHit.ImpactNormal;
		}
		const FName Bone = Body->FindClosestBone(Point);

		FRotator Rot = Dir.Rotation();
		Rot.Roll = FMath::FRandRange(0.f, 360.f);
		const float Size = FMath::FRandRange(4.f, 6.f);
		if (UDecalComponent* WoundDecal = UGameplayStatics::SpawnDecalAttached(Decal, FVector(12.f, Size, Size), Body, Bone, Point, Rot, EAttachLocation::KeepWorldPosition, 0.f))
		{
			WoundDecal->SetFadeScreenSize(0.0005f);
		}

		// A flat dark-red patch stuck to the bone, so the wound shows even where decals don't draw.
		if (UStaticMesh* Sphere = SphereMesh())
		{
			UStaticMeshComponent* Patch = NewObject<UStaticMeshComponent>(Victim);
			Patch->SetStaticMesh(Sphere);
			if (UMaterialInterface* Mat = BloodMaterial())
			{
				Patch->SetMaterial(0, Mat);
			}
			Patch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Patch->CastShadow = false;
			Patch->SetupAttachment(Body, Bone);
			Patch->RegisterComponent();
			const float R = FMath::FRandRange(0.03f, 0.045f);
			FRotator PatchRot = FRotationMatrix::MakeFromZ(Normal).Rotator();
			Patch->SetWorldLocationAndRotation(Point - Normal * 0.6f, PatchRot);
			Patch->SetWorldScale3D(FVector(R, R * FMath::FRandRange(0.55f, 0.85f), 0.008f));
			Victim->AddWoundPatch(Patch);
		}
	}

	// Splatter on a wall or floor just behind the player.
	FCollisionQueryParams Query(SCENE_QUERY_STAT(BloodSplatter), false, Victim);
	FHitResult Wall;
	const FVector From = Hit.ImpactPoint + Dir * 20.f;
	const FVector To = From + (Dir + FVector(0.f, 0.f, -0.35f)).GetSafeNormal() * 220.f;
	if (World->LineTraceSingleByChannel(Wall, From, To, ECC_Visibility, Query) && Wall.GetComponent() && !Cast<APawn>(Wall.GetActor()))
	{
		FRotator Rot = (-Wall.ImpactNormal).Rotation();
		Rot.Roll = FMath::FRandRange(0.f, 360.f);
		const float Size = FMath::FRandRange(14.f, 26.f);
		if (UDecalComponent* Splat = UGameplayStatics::SpawnDecalAttached(Decal, FVector(6.f, Size, Size), Wall.GetComponent(), NAME_None, Wall.ImpactPoint, Rot, EAttachLocation::KeepWorldPosition, 30.f))
		{
			Splat->SetFadeScreenSize(0.0005f);
		}
	}
}
