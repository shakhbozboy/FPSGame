#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "FPSBloodFX.generated.h"

class UStaticMeshComponent;

// Short-lived blood spray at a bullet hit: droplets thrown along the shot plus a small burst.
UCLASS(Transient, NotBlueprintable)
class FPSGAME_API AFPSBloodFX : public AActor
{
	GENERATED_BODY()

public:
	AFPSBloodFX();
	virtual void Tick(float DeltaSeconds) override;

	// Spray, wound mark on the hit player's body and a splatter on a surface just behind them.
	// Visual only; call on every machine that should see it.
	static void SpawnBloodHit(UWorld* World, const FHitResult& Hit, const FVector& ShotDirection);

private:
	void Start(const FVector& ShotDirection);

	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> Drops;
	TArray<FVector> Velocities;
	TArray<float> Sizes;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> Burst;

	float Age = 0.f;
	static constexpr float Lifetime = 0.9f;
};
