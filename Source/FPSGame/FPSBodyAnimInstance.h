#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimInstanceProxy.h"
#include "FPSGrenadeData.h"
#include "FPSKnifeData.h"
#include "FPSBodyAnimInstance.generated.h"

class UAnimSequence;

// One clip sampled at a time with a blend weight.
struct FFPSAnimSample
{
	const UAnimSequence* Seq = nullptr;
	float Time = 0.f;
	float Weight = 0.f;
	// Pelvis travel over the whole clip (a clip recorded walking forward); removed so it plays in place.
	FVector PelvisDrift = FVector::ZeroVector;
};

// Evaluates the body pose on the animation thread: 8-way walk/jog blend (phase-synced) with idle,
// jump start/apex/fall in the air, a landing dip, upper-body layers (fire, reload, knife, throw),
// recoil kick, and crouch clips (Mixamo, retargeted) on the hips and legs under the standing upper body.
USTRUCT()
struct FFPSBodyAnimProxy : public FAnimInstanceProxy
{
	GENERATED_BODY()

	FFPSBodyAnimProxy() {}
	FFPSBodyAnimProxy(UAnimInstance* InInstance) : FAnimInstanceProxy(InInstance) {}

	virtual void Initialize(UAnimInstance* InAnimInstance) override;
	virtual void PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds) override;
	virtual void UpdateAnimationNode(const FAnimationUpdateContext& InContext) override;
	virtual bool Evaluate(FPoseContext& Output) override;

	// Montages (grenade / knife) play in this slot, layered over locomotion from spine_01 up.
	FName MontageSlot;
	float SlotNodeWeight = 0.f;
	float SlotSourceWeight = 1.f;
	float SlotTotalWeight = 0.f;

	// Grenade state.
	bool bIsHoldingGrenade = false;
	bool bPinPulled = false;
	EGrenadeThrowMode ThrowMode = EGrenadeThrowMode::Strong;
	float PinPullTime = 100.f;
	EKnifeAttack AttackType = EKnifeAttack::None;
	bool bIsInspecting = false;

	TArray<FFPSAnimSample> Loco;
	TArray<FFPSAnimSample> CrouchLoco;
	TArray<FFPSAnimSample> Air;
	float AirWeight = 0.f;
	float HoldWeight = 0.f;
	const UAnimSequence* GripRef = nullptr;
	const UAnimSequence* RelaxedArm = nullptr;
	float RelaxedTime = 0.f;
	const UAnimSequence* Land = nullptr;
	float LandTime = 0.f;
	float LandWeight = 0.f;

	const UAnimSequence* Fire = nullptr;
	const UAnimSequence* Reload = nullptr;
	float ReloadTime = 0.f;
	float ReloadWeight = 0.f;
	const UAnimSequence* Melee = nullptr;
	float MeleeTime = 0.f;
	float MeleeWeight = 0.f;
	const UAnimSequence* Throw = nullptr;
	float ThrowTime = 0.f;
	float ThrowWeight = 0.f;
	float Kick = 0.f;
	float FireTime = 0.f;
	float FireWeight = 0.f;
	float Crouch = 0.f;
	const UAnimSequence* Death = nullptr;
	float DeathTime = 0.f;
	int32 HeldKind = 0; // 0 gun, 1 knife, 2 grenade
};

UCLASS(Transient, NotBlueprintable)
class FPSGAME_API UFPSBodyAnimInstance : public UAnimInstance
{
	GENERATED_BODY()

public:
	virtual void NativeUpdateAnimation(float DeltaSeconds) override;

	// Plays a death clip on the whole body, picked from the way the killing shot travelled (world space)
	// and whether the player was crouched. Returns the clip length, or 0 if there is none (ragdoll at once).
	float PlayDeath(const FVector& ShotDirection, bool bCrouched);

	// Crouch walk clip speed (cm/s) at play rate 1; faster or slower movement scales the playback.
	float CrouchClipSpeed = 120.f;

	// Montage slot evaluated natively (no Anim Blueprint): upper body from spine_01, so the legs keep running.
	UPROPERTY(EditDefaultsOnly, Category = "Montage")
	FName MontageSlot = TEXT("UpperBody");

	// Grenade state for the upper-body layer (also readable by an Anim Blueprint subclass).
	UPROPERTY(Transient, BlueprintReadOnly, Category = "Grenade")
	bool bIsHoldingGrenade = false;

	UPROPERTY(Transient, BlueprintReadOnly, Category = "Grenade")
	EGrenadeThrowMode ThrowMode = EGrenadeThrowMode::Strong;

	UPROPERTY(Transient, BlueprintReadOnly, Category = "Grenade")
	bool bPinPulled = false;

	// Knife state for the upper-body layer.
	UPROPERTY(Transient, BlueprintReadOnly, Category = "Knife")
	bool bIsKnifeEquipped = false;

	UPROPERTY(Transient, BlueprintReadOnly, Category = "Knife")
	EKnifeAttack AttackType = EKnifeAttack::None;

	UPROPERTY(Transient, BlueprintReadOnly, Category = "Knife")
	bool bIsInspecting = false;

protected:
	virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override { return new FFPSBodyAnimProxy(this); }

private:
	void LoadAnims();
	UAnimSequence* LoadBodyAnim(const FString& Path) const;
	void UpdateLocomotion(const class AFPSCharacter* Char, float DeltaSeconds);
	void UpdateAir(const class AFPSCharacter* Char, float DeltaSeconds);
	void UpdateCrouchLocomotion(float Speed, float Angle, float MoveWeight, float DeltaSeconds);

	UPROPERTY(Transient)
	TMap<FName, TObjectPtr<UAnimSequence>> Anims;

	UPROPERTY(Transient)
	TObjectPtr<UAnimSequence> FireAnim;

	UPROPERTY(Transient)
	TObjectPtr<UAnimSequence> ReloadAnim;

	UPROPERTY(Transient)
	TObjectPtr<UAnimSequence> MeleeAnim;

	UPROPERTY(Transient)
	TObjectPtr<UAnimSequence> ThrowAnim;

	// Locomotion.
	TArray<FFPSAnimSample> LocoSamples;
	TArray<FFPSAnimSample> CrouchSamples;
	TMap<const UAnimSequence*, FVector> PelvisDrift;
	FVector SmoothVelocity = FVector::ZeroVector; // local space, smoothed
	float LocoPhase = 0.f;                         // 0..1, shared by every walk/jog clip
	float CrouchPhase = 0.f;                       // 0..1, shared by the crouch walk clips
	float IdleTime = 0.f;

	// Air: current clip cross-fading from the previous one.
	TArray<FFPSAnimSample> AirSamples;
	const UAnimSequence* AirCurrent = nullptr;
	const UAnimSequence* AirPrevious = nullptr;
	float AirCurrentTime = 0.f;
	float AirPreviousTime = 0.f;
	float AirBlend = 1.f;
	float AirWeight = 0.f;
	float AirTime = 0.f;
	bool bWasInAir = false;
	float LandTime = 100.f;

	float Crouch = 0.f;
	const UAnimSequence* DeathAnim = nullptr;
	float DeathTime = 0.f;
	float DebugLogTimer = 0.f;
	int32 HeldKind = 0;
	float HoldWeight = 0.f;
	float FireTime = 100.f;
	double LastSeenShot = -100.0;
	float ReloadTime = 100.f;
	double LastSeenReload = -100.0;
	float MeleeTime = 100.f;
	double LastSeenMelee = -100.0;
	float ThrowTime = 100.f;
	double LastSeenThrow = -100.0;
	float PinPullTime = 100.f;
	double LastSeenPinPull = -100.0;

	friend struct FFPSBodyAnimProxy;
};
