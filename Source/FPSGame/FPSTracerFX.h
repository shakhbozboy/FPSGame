#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "FPSTracerFX.generated.h"

class UStaticMeshComponent;
class UMaterialInterface;

// A bright 20 m streak that flies from the muzzle to the hit point and disappears (visual only).
// Its width follows the distance to the camera, so it reads as a thin line on screen at any range.
UCLASS(Transient, NotBlueprintable)
class FPSGAME_API AFPSTracerFX : public AActor
{
	GENERATED_BODY()

public:
	AFPSTracerFX();
	virtual void Tick(float DeltaSeconds) override;

	static void SpawnTracer(UWorld* World, const FVector& From, const FVector& To, UStaticMesh* Mesh, UMaterialInterface* Material);

private:
	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> Streak;

	FVector From = FVector::ZeroVector;
	FVector To = FVector::ZeroVector;
	float Duration = 0.1f;
	float Age = 0.f;
};
