#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Chaos/ChaosEngineInterface.h"
#include "FPSKnifeData.generated.h"

class UAnimMontage;
class UAnimationAsset;
class USoundBase;
class UMaterialInterface;
class UStaticMesh;

// SlashA = left-to-right, SlashB = right-to-left (left click alternates), Stab = right click.
UENUM(BlueprintType)
enum class EKnifeAttack : uint8
{
	None,
	SlashA,
	SlashB,
	Stab
};

UENUM(BlueprintType)
enum class EKnifeState : uint8
{
	Draw, Idle, Inspect, Attacking, Recover
};

USTRUCT(BlueprintType)
struct FKnifeAttackTuning
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Knife")
	float FrontDamage = 40.f;

	// Damage when the attacker is behind the victim (see UFPSKnifeData::BackstabDot).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Knife")
	float BackDamage = 55.f;

	// Sweep length from the camera (cm).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Knife")
	float Range = 70.f;

	// Sweep sphere radius (cm): more forgiving than a line trace.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Knife")
	float Radius = 12.f;

	// Camera kick on the swing, and the stronger one when it connects (degrees).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Knife")
	FRotator SwingKick = FRotator(0.6f, 0.f, 0.f);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Knife")
	FRotator HitKick = FRotator(1.5f, 0.f, 0.f);

	// Small forward step on the attack (cm/s velocity change; 0 = none).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Knife")
	float LungeImpulse = 0.f;

	// Fallback timeline when the montage (or its notifies) is missing: seconds from the click.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Knife|Fallback Timing")
	float HitTime = 0.12f;

	// Next attack allowed from here (Notify_Recover).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Knife|Fallback Timing")
	float RecoverTime = 0.4f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Knife|Fallback Timing")
	float TotalTime = 0.5f;
};

// Montages for one view. Draw and Inspect may hold several variations (one is picked at random).
USTRUCT(BlueprintType)
struct FKnifeMontageSet
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Knife")
	TArray<TObjectPtr<UAnimMontage>> Draw;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Knife")
	TArray<TObjectPtr<UAnimMontage>> Inspect;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Knife")
	TObjectPtr<UAnimMontage> SlashA;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Knife")
	TObjectPtr<UAnimMontage> SlashB;

	// The stab is one attack: wind-up followed by the hit montage (Notify_HitCheck / Notify_Recover live in StabHit).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Knife")
	TObjectPtr<UAnimMontage> StabWindup;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Knife")
	TObjectPtr<UAnimMontage> StabHit;

	UAnimMontage* GetAttack(EKnifeAttack Attack) const
	{
		return Attack == EKnifeAttack::SlashA ? SlashA.Get() : Attack == EKnifeAttack::SlashB ? SlashB.Get() : Attack == EKnifeAttack::Stab ? StabHit.Get() : nullptr;
	}
};

// All tunable values of a knife. A skin is another asset with a different mesh and animations, same logic.
UCLASS(BlueprintType)
class FPSGAME_API UFPSKnifeData : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UFPSKnifeData();

	const FKnifeAttackTuning& GetTuning(EKnifeAttack Attack) const { return Attack == EKnifeAttack::Stab ? Stab : Slash; }

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Attack")
	FKnifeAttackTuning Slash;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Attack")
	FKnifeAttackTuning Stab;

	// Wind-up time before the stab's hit montage starts (when there is no StabWindup montage).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Attack")
	float StabWindupTime = 0.35f;

	// Attacker counts as behind the victim when dot(victim forward, attacker forward) is above this.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Attack", meta = (ClampMin = "-1", ClampMax = "1"))
	float BackstabDot = 0.5f;

	// The server accepts the next attack this much before its own recover point (network jitter).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Attack")
	float ServerCooldownTolerance = 0.05f;

	// Optional headshot rule: multiplier for head/neck bones (1 = none).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Attack")
	float HeadMultiplier = 1.f;

	// Movement speed with the knife out, in CS units (inches/s) times SpeedUnitScale.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Movement")
	float MoveSpeed = 250.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Movement")
	float SpeedUnitScale = 2.54f;

	// --- Timing (fallbacks when a montage is missing)
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Timing")
	float DrawTime = 0.6f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Timing")
	float InspectTime = 2.f;

	// --- Hold pose (first-person procedural)
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hold")
	float BreathAmount = 0.3f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hold")
	float BreathSpeed = 0.9f;

	// At full run speed the arm drops this much (cm).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hold")
	float RunLowerAmount = 2.5f;

	// --- Skin
	// Replaces the weapon's display mesh (empty = keep the Blueprint's).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Skin")
	TObjectPtr<UStaticMesh> KnifeMesh;

	// --- Sounds
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sound")
	TObjectPtr<USoundBase> DrawSound;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sound")
	TObjectPtr<USoundBase> WhooshSound;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sound")
	TObjectPtr<USoundBase> FleshHitSound;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sound")
	TObjectPtr<USoundBase> SurfaceHitSound;

	// Per physical material; anything not listed uses SurfaceHitSound.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sound")
	TMap<TEnumAsByte<EPhysicalSurface>, TObjectPtr<USoundBase>> SurfaceSounds;

	// --- Impact
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Impact")
	TObjectPtr<UMaterialInterface> SurfaceDecal;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Impact")
	FVector SurfaceDecalSize = FVector(2.f, 4.f, 1.5f);

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Impact")
	TMap<TEnumAsByte<EPhysicalSurface>, TObjectPtr<UMaterialInterface>> SurfaceDecals;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Impact")
	float SurfaceDecalLifetime = 20.f;

	// Hit / whoosh sounds heard by others: full volume inside this radius, then fading out over SoundFalloff (cm).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sound")
	float SoundInnerRadius = 200.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sound")
	float SoundFalloff = 1500.f;

	// --- Animation
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animation")
	FKnifeMontageSet FirstPerson;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animation")
	FKnifeMontageSet ThirdPerson;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animation")
	FName ThirdPersonHandSocket = TEXT("hand_r_knife");
};
