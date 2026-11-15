#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "FPSGrenade.generated.h"

class USphereComponent;
class UStaticMeshComponent;
class UProjectileMovementComponent;
class UPointLightComponent;
class USoundBase;
class UMaterialInterface;

// Thrown grenade: bounces, then explodes after its fuse and damages everything in range.
UCLASS()
class FPSGAME_API AFPSGrenade : public AActor
{
	GENERATED_BODY()

public:
	AFPSGrenade();

	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	void Launch(UStaticMesh* Mesh, const FVector& Velocity, float InFuseTime, float InDamage, float InRadius,
		AController* InInstigator, USoundBase* InSound, UMaterialInterface* FlashMaterial,
		float GravityScale, float Bounciness, float Friction);

private:
	void Explode();

	UFUNCTION(NetMulticast, Reliable)
	void MulticastExplodeFX();

	UFUNCTION()
	void OnRep_Visuals();

	UPROPERTY(ReplicatedUsing = OnRep_Visuals)
	TObjectPtr<UStaticMesh> ReplicatedMesh;

	UPROPERTY(ReplicatedUsing = OnRep_Visuals)
	TObjectPtr<UMaterialInterface> ReplicatedFlashMaterial;
	void UpdateFlash();

	UFUNCTION()
	void OnBounce(const FHitResult& ImpactResult, const FVector& ImpactVelocity);

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<USphereComponent> Collision;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UStaticMeshComponent> Body;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UStaticMeshComponent> Flash;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UPointLightComponent> FlashLight;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UProjectileMovementComponent> Movement;

	// Replicated so clients of a dedicated server can play it (Launch only runs on the server).
	UPROPERTY(Replicated)
	TObjectPtr<USoundBase> ExplosionSound;

	TWeakObjectPtr<AController> InstigatorController;
	float Damage = 100.f;
	float Radius = 400.f;
	float ExplodeTime = 0.f;
	FRotator Spin = FRotator::ZeroRotator;
	FTimerHandle TimerHandle_Fuse;
	FTimerHandle TimerHandle_Flash;
};
