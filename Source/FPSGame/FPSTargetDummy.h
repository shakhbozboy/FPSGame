#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "FPSTargetDummy.generated.h"

class UStaticMeshComponent;

// Practice target with head / body / legs parts (component tags drive the damage multipliers).
UCLASS()
class FPSGAME_API AFPSTargetDummy : public AActor
{
	GENERATED_BODY()

public:
	AFPSTargetDummy();

	virtual float TakeDamage(float DamageAmount, struct FDamageEvent const& DamageEvent, AController* EventInstigator, AActor* DamageCauser) override;

private:
	void ResetDummy();

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<USceneComponent> Root;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UStaticMeshComponent> Legs;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UStaticMeshComponent> Body;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UStaticMeshComponent> Head;

	float Health = 100.f;
	FTimerHandle TimerHandle_Reset;
};
