#include "FPSImpactFX.h"
#include "FPSSound.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Kismet/GameplayStatics.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Sound/SoundBase.h"

namespace
{
	constexpr float ImpactLifetime = 0.35f;
	constexpr int32 NumSparks = 7;

	USoundBase* PickSound(uint8 Surface)
	{
		// Generated clips in /Game/Audio/Surfaces: 3 metal pings, 3 concrete cracks (wood uses concrete, lower).
		const TCHAR* Base = Surface == FPSSurface::Metal ? TEXT("Impact_Metal") : TEXT("Impact_Concrete");
		const int32 N = FMath::RandRange(1, 3);
		const FString Path = FString::Printf(TEXT("/Game/Audio/Surfaces/%s_%02d.%s_%02d"), Base, N, Base, N);
		return LoadObject<USoundBase>(nullptr, *Path);
	}
}

uint8 FPSSurface::Of(const FHitResult& Hit)
{
	return Hit.PhysMaterial.IsValid() ? (uint8)Hit.PhysMaterial->SurfaceType.GetValue() : 0;
}

AFPSImpactFX::AFPSImpactFX()
{
	PrimaryActorTick.bCanEverTick = true;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetReplicates(false);
	InitialLifeSpan = ImpactLifetime;
}

void AFPSImpactFX::Play(UWorld* World, const FHitResult& Hit, UStaticMesh* SparkMesh, UMaterialInterface* SparkMaterial)
{
	if (!World || World->GetNetMode() == NM_DedicatedServer)
	{
		return;
	}
	const uint8 Surface = FPSSurface::Of(Hit);
	if (USoundBase* Sound = PickSound(Surface))
	{
		const float Pitch = (Surface == FPSSurface::Wood ? 0.75f : 1.f) * FMath::FRandRange(0.92f, 1.08f);
		UGameplayStatics::PlaySoundAtLocation(World, Sound, Hit.ImpactPoint, FRotator::ZeroRotator, Surface == FPSSurface::Metal ? 0.8f : 0.6f, Pitch, 0.f, FPSGetAttenuation(150.f, 2500.f));
	}
	if (Surface != FPSSurface::Metal || !SparkMesh)
	{
		return;
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AFPSImpactFX* FX = World->SpawnActor<AFPSImpactFX>(Hit.ImpactPoint + Hit.ImpactNormal * 2.f, FRotator::ZeroRotator, Params);
	if (!FX)
	{
		return;
	}
	FX->Flash = NewObject<UPointLightComponent>(FX);
	FX->Flash->SetupAttachment(FX->RootComponent);
	FX->Flash->SetLightColor(FLinearColor(1.f, 0.7f, 0.35f));
	FX->Flash->SetAttenuationRadius(220.f);
	FX->Flash->SetIntensity(1800.f);
	FX->Flash->SetCastShadows(false);
	FX->Flash->RegisterComponent();
	// Sparks fly off the surface in a cone around its normal and fall under gravity.
	const FVector N = Hit.ImpactNormal.GetSafeNormal();
	for (int32 i = 0; i < NumSparks; ++i)
	{
		UStaticMeshComponent* S = NewObject<UStaticMeshComponent>(FX);
		S->SetStaticMesh(SparkMesh);
		if (SparkMaterial)
		{
			S->SetMaterial(0, SparkMaterial);
		}
		S->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		S->CastShadow = false;
		S->SetupAttachment(FX->RootComponent);
		S->SetUsingAbsoluteLocation(true);
		S->SetUsingAbsoluteRotation(true);
		S->SetUsingAbsoluteScale(true);
		S->RegisterComponent();
		FX->Sparks.Add(S);
		FX->SparkPos.Add(FX->GetActorLocation());
		FX->SparkVel.Add((N + FMath::VRand() * 0.8f).GetSafeNormal() * FMath::FRandRange(250.f, 700.f));
	}
}

void AFPSImpactFX::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	Age += DeltaSeconds;
	const float Fade = FMath::Clamp(1.f - Age / ImpactLifetime, 0.f, 1.f);
	if (Flash)
	{
		Flash->SetIntensity(1800.f * FMath::Square(FMath::Clamp(1.f - Age / 0.08f, 0.f, 1.f)));
	}
	for (int32 i = 0; i < Sparks.Num(); ++i)
	{
		SparkVel[i].Z -= 980.f * DeltaSeconds;
		SparkPos[i] += SparkVel[i] * DeltaSeconds;
		// Engine cylinder: 100 cm tall along Z; a short glowing streak along the velocity, shrinking as it cools.
		const FVector Dir = SparkVel[i].GetSafeNormal();
		const float Len = FMath::Clamp(SparkVel[i].Size() * 0.012f, 1.f, 7.f) * Fade;
		Sparks[i]->SetWorldLocationAndRotation(SparkPos[i] - Dir * Len * 0.5f, FRotationMatrix::MakeFromZ(Dir).Rotator());
		Sparks[i]->SetWorldScale3D(FVector(0.004f, 0.004f, FMath::Max(Len, 0.01f) / 100.f));
	}
}
