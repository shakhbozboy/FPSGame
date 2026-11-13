#include "FPSExplosionFX.h"
#include "FPSCharacter.h"
#include "Components/StaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/DecalComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace
{
	template <typename T>
	T* LoadCached(TWeakObjectPtr<T>& Cache, const TCHAR* Path)
	{
		if (!Cache.IsValid())
		{
			Cache = LoadObject<T>(nullptr, Path);
		}
		return Cache.Get();
	}
	TWeakObjectPtr<UStaticMesh> GSphere;
	TWeakObjectPtr<UMaterialInterface> GGlow, GSmoke, GScorch;

	constexpr float Lifetime = 3.f;

	// Colour of the fireball over its life: white-yellow -> orange -> dark red -> gone.
	FLinearColor FireColor(float T, float& OutIntensity)
	{
		const FLinearColor Hot(1.f, 0.85f, 0.55f), Orange(1.f, 0.35f, 0.06f), Red(0.45f, 0.05f, 0.01f);
		if (T < 0.25f)
		{
			OutIntensity = FMath::Lerp(60.f, 25.f, T / 0.25f);
			return FMath::Lerp(Hot, Orange, T / 0.25f);
		}
		const float U = FMath::Clamp((T - 0.25f) / 0.75f, 0.f, 1.f);
		OutIntensity = FMath::Lerp(25.f, 0.f, U);
		return FMath::Lerp(Orange, Red, U);
	}
}

AFPSExplosionFX::AFPSExplosionFX()
{
	PrimaryActorTick.bCanEverTick = true;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetReplicates(false);
	InitialLifeSpan = Lifetime;
}

void AFPSExplosionFX::SpawnExplosion(UWorld* World, const FVector& Location, float Radius)
{
	if (!World || World->GetNetMode() == NM_DedicatedServer)
	{
		return;
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (AFPSExplosionFX* FX = World->SpawnActor<AFPSExplosionFX>(Location, FRotator::ZeroRotator, Params))
	{
		FX->Start(Radius);
	}
}

void AFPSExplosionFX::Start(float Radius)
{
	UWorld* World = GetWorld();
	const FVector Origin = GetActorLocation();
	UStaticMesh* Sphere = LoadCached(GSphere, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	UMaterialInterface* GlowMat = LoadCached(GGlow, TEXT("/Game/FX/Explosion/M_FXGlow.M_FXGlow"));
	UMaterialInterface* SmokeMat = LoadCached(GSmoke, TEXT("/Game/FX/Explosion/M_FXSmoke.M_FXSmoke"));
	UMaterialInterface* ScorchMat = LoadCached(GScorch, TEXT("/Game/FX/Explosion/M_Scorch.M_Scorch"));

	// Ground under the blast: orients the shockwave and scorch, and gives sparks a floor to bounce on.
	FHitResult Ground;
	FCollisionQueryParams Query(SCENE_QUERY_STAT(ExplosionGround), false, this);
	const bool bGround = World->LineTraceSingleByChannel(Ground, Origin + FVector(0.f, 0.f, 20.f), Origin - FVector(0.f, 0.f, 200.f), ECC_Visibility, Query);
	if (bGround)
	{
		GroundNormal = Ground.ImpactNormal;
		GroundZ = Ground.ImpactPoint.Z;
	}

	auto MakePiece = [&](UMaterialInterface* Mat) -> FPiece
	{
		FPiece P;
		P.Mesh = NewObject<UStaticMeshComponent>(this);
		P.Mesh->SetStaticMesh(Sphere);
		P.Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		P.Mesh->CastShadow = false;
		P.Mesh->SetupAttachment(RootComponent);
		P.Mesh->RegisterComponent();
		P.Mesh->SetWorldLocation(Origin);
		P.Mesh->SetWorldScale3D(FVector(0.01f));
		if (Mat)
		{
			P.Mat = UMaterialInstanceDynamic::Create(Mat, this);
			P.Mesh->SetMaterial(0, P.Mat);
			Keep.Add(P.Mat);
		}
		Keep.Add(P.Mesh);
		return P;
	};

	// 1. Light flash.
	Light = NewObject<UPointLightComponent>(this);
	Light->SetupAttachment(RootComponent);
	Light->RegisterComponent();
	Light->SetWorldLocation(Origin + GroundNormal * 40.f);
	Light->SetLightColor(FLinearColor(1.f, 0.7f, 0.4f));
	Light->SetAttenuationRadius(FMath::Max(Radius * 1.3f, 900.f));
	Light->SetIntensity(80000.f);
	Light->SetCastShadows(false);

	// 2. Fireball: puffs pushed outward (mostly away from the ground), slowing as they grow.
	if (Sphere && GlowMat)
	{
		for (int32 i = 0; i < 14; ++i)
		{
			FPiece P = MakePiece(GlowMat);
			FVector Dir = FMath::VRand();
			if ((Dir | GroundNormal) < 0.f)
			{
				Dir = Dir - 1.6f * (Dir | GroundNormal) * GroundNormal;
			}
			P.Velocity = Dir.GetSafeNormal() * FMath::FRandRange(250.f, 650.f);
			P.Size = FMath::FRandRange(0.9f, 1.6f);
			P.Delay = FMath::FRandRange(0.f, 0.04f);
			Fireball.Add(P);
		}
	}

	// 3. Smoke: bigger, slower puffs that start as the fire fades and drift up.
	if (Sphere && SmokeMat)
	{
		for (int32 i = 0; i < 9; ++i)
		{
			FPiece P = MakePiece(SmokeMat);
			FVector Dir = FMath::VRand();
			Dir.Z = FMath::Abs(Dir.Z) * 0.5f;
			P.Velocity = Dir.GetSafeNormal() * FMath::FRandRange(40.f, 120.f) + FVector(0.f, 0.f, FMath::FRandRange(40.f, 90.f));
			P.Size = FMath::FRandRange(1.6f, 2.6f);
			P.Delay = FMath::FRandRange(0.08f, 0.2f);
			P.Mesh->SetHiddenInGame(true);
			Smoke.Add(P);
		}
	}

	// 4. Sparks: small hot streaks flung out with gravity.
	if (Sphere && GlowMat)
	{
		for (int32 i = 0; i < 30; ++i)
		{
			FPiece P = MakePiece(GlowMat);
			FVector Dir = FMath::VRand();
			Dir.Z = FMath::Abs(Dir.Z) * 0.8f + 0.15f;
			P.Velocity = Dir.GetSafeNormal() * FMath::FRandRange(600.f, 1500.f);
			P.Size = FMath::FRandRange(0.012f, 0.025f);
			P.Delay = FMath::FRandRange(0.f, 0.05f);
			if (P.Mat)
			{
				P.Mat->SetVectorParameterValue(TEXT("Color"), FLinearColor(1.f, 0.6f, 0.2f));
			}
			Sparks.Add(P);
		}
	}

	// 5. Shockwave: flat ring on the ground, expanding fast.
	if (Sphere && GlowMat)
	{
		Ring = MakePiece(GlowMat);
		Ring.Mesh->SetWorldLocationAndRotation((bGround ? Ground.ImpactPoint : Origin) + GroundNormal * 5.f, FRotationMatrix::MakeFromZ(GroundNormal).Rotator());
		if (Ring.Mat)
		{
			Ring.Mat->SetVectorParameterValue(TEXT("Color"), FLinearColor(1.f, 0.75f, 0.45f));
		}
	}

	// 6. Scorch mark on the floor.
	if (bGround && ScorchMat && Ground.GetComponent())
	{
		FRotator Rot = (-GroundNormal).Rotation();
		Rot.Roll = FMath::FRandRange(0.f, 360.f);
		const float Size = FMath::FRandRange(90.f, 120.f);
		if (UDecalComponent* Scorch = UGameplayStatics::SpawnDecalAttached(ScorchMat, FVector(30.f, Size, Size), Ground.GetComponent(), NAME_None, Ground.ImpactPoint, Rot, EAttachLocation::KeepWorldPosition, 20.f))
		{
			Scorch->SetFadeScreenSize(0.0005f);
			Scorch->SetFadeOut(15.f, 5.f);
		}
	}

	// 7. Camera shake for local players, strong close and fading to nothing at 1.5x the blast radius.
	for (TActorIterator<AFPSCharacter> It(World); It; ++It)
	{
		if (It->IsLocallyControlled())
		{
			const float Dist = FVector::Dist(It->GetActorLocation(), Origin);
			const float Strength = FMath::Clamp(1.f - Dist / (Radius * 1.5f), 0.f, 1.f);
			if (Strength > 0.f)
			{
				It->AddExplosionShake(Strength);
			}
		}
	}
}

void AFPSExplosionFX::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	Age += DeltaSeconds;

	if (Light)
	{
		const float T = Age / 0.18f;
		Light->SetIntensity(T < 1.f ? 80000.f * FMath::Square(1.f - T) : 0.f);
	}

	// Fireball: grows fast, slows down, colour cools, gone by ~0.55 s.
	for (FPiece& P : Fireball)
	{
		const float Local = Age - P.Delay;
		const float T = FMath::Clamp(Local / 0.55f, 0.f, 1.f);
		P.Velocity *= FMath::Max(0.f, 1.f - 6.f * DeltaSeconds);
		P.Mesh->AddWorldOffset(P.Velocity * DeltaSeconds + FVector(0.f, 0.f, 30.f * DeltaSeconds));
		const float Grow = 1.f - FMath::Pow(1.f - FMath::Clamp(Local / 0.2f, 0.f, 1.f), 3.f);
		P.Mesh->SetWorldScale3D(FVector(P.Size * (0.2f + Grow) * (T < 1.f ? 1.f : 0.f)));
		float Intensity = 0.f;
		const FLinearColor Color = FireColor(T, Intensity);
		if (P.Mat)
		{
			P.Mat->SetVectorParameterValue(TEXT("Color"), Color);
			P.Mat->SetScalarParameterValue(TEXT("Intensity"), Intensity);
		}
		P.Mesh->SetHiddenInGame(Local < 0.f || T >= 1.f);
	}

	// Smoke: appears as the fire dies, swells, rises, fades out by ~2.6 s.
	for (FPiece& P : Smoke)
	{
		const float Local = Age - P.Delay;
		if (Local < 0.f)
		{
			continue;
		}
		P.Mesh->SetHiddenInGame(false);
		const float T = FMath::Clamp(Local / 2.4f, 0.f, 1.f);
		P.Velocity *= FMath::Max(0.f, 1.f - 0.8f * DeltaSeconds);
		P.Mesh->AddWorldOffset(P.Velocity * DeltaSeconds);
		P.Mesh->SetWorldScale3D(FVector(P.Size * (0.6f + 1.4f * FMath::Sqrt(T))));
		if (P.Mat)
		{
			const float FadeIn = FMath::Clamp(Local / 0.25f, 0.f, 1.f);
			P.Mat->SetScalarParameterValue(TEXT("Opacity"), 0.55f * FadeIn * (1.f - T));
		}
	}

	// Sparks: ballistic, bounce on the floor, streak along their motion, burn out by ~0.9 s.
	for (FPiece& P : Sparks)
	{
		const float Local = Age - P.Delay;
		const float T = FMath::Clamp(Local / 0.9f, 0.f, 1.f);
		if (Local < 0.f || T >= 1.f)
		{
			P.Mesh->SetHiddenInGame(true);
			continue;
		}
		P.Mesh->SetHiddenInGame(false);
		P.Velocity.Z -= 980.f * DeltaSeconds;
		FVector Pos = P.Mesh->GetComponentLocation() + P.Velocity * DeltaSeconds;
		if (Pos.Z < GroundZ + 2.f && P.Velocity.Z < 0.f)
		{
			Pos.Z = GroundZ + 2.f;
			P.Velocity.Z *= -0.35f;
			P.Velocity.X *= 0.6f;
			P.Velocity.Y *= 0.6f;
		}
		P.Mesh->SetWorldLocation(Pos);
		const float Stretch = FMath::Clamp(P.Velocity.Size() / 150.f, 1.f, 8.f);
		P.Mesh->SetWorldRotation(FRotationMatrix::MakeFromX(P.Velocity).Rotator());
		P.Mesh->SetWorldScale3D(FVector(P.Size * Stretch, P.Size, P.Size));
		if (P.Mat)
		{
			P.Mat->SetScalarParameterValue(TEXT("Intensity"), 40.f * (1.f - T));
		}
	}

	// Shockwave ring: flat, out to ~7 m in 0.25 s, fading.
	if (Ring.Mesh)
	{
		const float T = FMath::Clamp(Age / 0.25f, 0.f, 1.f);
		const float R = 7.f * (1.f - FMath::Square(1.f - T));
		Ring.Mesh->SetRelativeScale3D(FVector(R, R, 0.02f));
		if (Ring.Mat)
		{
			Ring.Mat->SetScalarParameterValue(TEXT("Intensity"), 6.f * (1.f - T));
		}
		Ring.Mesh->SetHiddenInGame(T >= 1.f);
	}
}
