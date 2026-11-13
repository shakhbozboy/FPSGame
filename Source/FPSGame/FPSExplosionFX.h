#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "FPSExplosionFX.generated.h"

class UStaticMeshComponent;
class UPointLightComponent;
class UMaterialInstanceDynamic;

// Layered HE explosion, visual only: light flash, fireball, smoke, sparks, ground shockwave,
// scorch decal and camera shake for nearby players. Spawn on every machine that should see it.
UCLASS(Transient, NotBlueprintable)
class FPSGAME_API AFPSExplosionFX : public AActor
{
	GENERATED_BODY()

public:
	AFPSExplosionFX();
	virtual void Tick(float DeltaSeconds) override;

	static void SpawnExplosion(UWorld* World, const FVector& Location, float Radius);

private:
	void Start(float Radius);

	struct FPiece
	{
		TObjectPtr<UStaticMeshComponent> Mesh;
		TObjectPtr<UMaterialInstanceDynamic> Mat;
		FVector Velocity = FVector::ZeroVector;
		float Size = 1.f;
		float Delay = 0.f;
	};
	TArray<FPiece> Fireball;
	TArray<FPiece> Smoke;
	TArray<FPiece> Sparks;
	FPiece Ring;

	UPROPERTY(Transient)
	TObjectPtr<UPointLightComponent> Light;

	// Strong references so the components and materials aren't collected.
	UPROPERTY(Transient)
	TArray<TObjectPtr<UObject>> Keep;

	FVector GroundNormal = FVector::UpVector;
	float GroundZ = -1e9f;
	float Age = 0.f;
};
