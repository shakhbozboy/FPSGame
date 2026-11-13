#include "FPSTracerFX.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Camera/PlayerCameraManager.h"

namespace
{
	constexpr float StreakLength = 2000.f;    // cm (20 m)
	constexpr float StreakSpeed = 25000.f;    // cm/s, fast but still visible for a few frames
	constexpr float PixelWidthAngle = 0.0012f; // width as a fraction of camera distance (~1.5 px at 1080p)
	constexpr float MinWidth = 0.4f;          // cm
}

AFPSTracerFX::AFPSTracerFX()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetReplicates(false);
	InitialLifeSpan = 1.f;
}

void AFPSTracerFX::SpawnTracer(UWorld* World, const FVector& From, const FVector& To, UStaticMesh* Mesh, UMaterialInterface* Material)
{
	if (!World || !Mesh || World->GetNetMode() == NM_DedicatedServer || FVector::Dist(From, To) < 50.f)
	{
		return;
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AFPSTracerFX* FX = World->SpawnActor<AFPSTracerFX>(From, FRotator::ZeroRotator, Params);
	if (!FX)
	{
		return;
	}
	FX->From = From;
	FX->To = To;
	FX->Duration = FMath::Clamp((FVector::Dist(From, To) + StreakLength) / StreakSpeed, 0.05f, 0.4f);
	FX->Streak = NewObject<UStaticMeshComponent>(FX);
	FX->Streak->SetStaticMesh(Mesh);
	if (Material)
	{
		FX->Streak->SetMaterial(0, Material);
	}
	FX->Streak->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	FX->Streak->CastShadow = false;
	FX->Streak->SetupAttachment(FX->RootComponent);
	FX->Streak->RegisterComponent();
	FX->Streak->SetHiddenInGame(true);
}

void AFPSTracerFX::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	Age += DeltaSeconds;
	if (!Streak)
	{
		return;
	}
	const FVector Path = To - From;
	const float Total = Path.Size();
	const FVector Dir = Path / FMath::Max(Total, 1.f);
	// Head runs from the muzzle to the hit; the tail trails 20 m behind and catches up at the end.
	const float Head = FMath::Min(Age / Duration * (Total + StreakLength), Total);
	const float Tail = FMath::Clamp(Head - StreakLength, 0.f, Total);
	if (Age >= Duration || Head - Tail < 1.f)
	{
		Destroy();
		return;
	}
	const FVector A = From + Dir * Tail;
	const FVector B = From + Dir * Head;
	const FVector Mid = (A + B) * 0.5f;

	float CameraDist = 1000.f;
	if (const APlayerCameraManager* Cam = UGameplayStatics::GetPlayerCameraManager(this, 0))
	{
		// Long streak: size it from its closest point to the camera so the near end stays thin.
		const FVector CamLoc = Cam->GetCameraLocation();
		CameraDist = FVector::Dist(CamLoc, FMath::ClosestPointOnSegment(CamLoc, A, B));
	}
	const float Width = FMath::Max(MinWidth, CameraDist * PixelWidthAngle);
	// Engine cylinder: 100 cm tall, 100 cm across, axis along Z.
	Streak->SetWorldLocationAndRotation(Mid, FRotationMatrix::MakeFromZ(Dir).Rotator());
	Streak->SetWorldScale3D(FVector(Width / 100.f, Width / 100.f, (Head - Tail) / 100.f));
	Streak->SetHiddenInGame(false);
}
