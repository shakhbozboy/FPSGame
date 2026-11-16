#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "FPSImpactFX.generated.h"

class UPointLightComponent;
class UStaticMeshComponent;

// Surfaces set up in Config/DefaultEngine.ini [/Script/Engine.PhysicsSettings].
namespace FPSSurface
{
	constexpr uint8 Metal = 1; // SurfaceType1: containers, drums, barrels (PM_Metal)
	constexpr uint8 Wood = 2;  // SurfaceType2: crates (PM_Wood)

	// Surface of a hit (needs a trace with bReturnPhysicalMaterial).
	uint8 Of(const FHitResult& Hit);
}

// Bullet impact: a sound for the surface, and on metal a short spark burst with a flash.
UCLASS(NotPlaceable, Transient)
class FPSGAME_API AFPSImpactFX : public AActor
{
	GENERATED_BODY()

public:
	AFPSImpactFX();

	// Plays the impact for Hit (any machine with a view; nothing on a dedicated server). The spark streaks
	// use the tracer mesh and glowing material, so they read as hot metal.
	static void Play(UWorld* World, const FHitResult& Hit, UStaticMesh* SparkMesh, UMaterialInterface* SparkMaterial);

	virtual void Tick(float DeltaSeconds) override;

private:
	UPROPERTY()
	TObjectPtr<UPointLightComponent> Flash;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> Sparks;

	TArray<FVector> SparkPos;
	TArray<FVector> SparkVel;
	float Age = 0.f;
};
