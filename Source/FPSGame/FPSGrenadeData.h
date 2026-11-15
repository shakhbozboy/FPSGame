#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "FPSGrenadeData.generated.h"

class UAnimMontage;
class USoundBase;

// Strong = left click (overhand), Medium = both buttons (low overhand), Soft = right click (underhand lob).
UENUM(BlueprintType)
enum class EGrenadeThrowMode : uint8
{
	Strong,
	Medium,
	Soft
};

// What happens to a grenade whose pin is out when the player switches weapons.
UENUM(BlueprintType)
enum class EGrenadeSwitchBehavior : uint8
{
	// The grenade stays pin-pulled; coming back to it goes straight to Holding.
	KeepPinPulled,
	// The pin goes back in; coming back starts from Idle.
	ReinsertPin,
	// The grenade is dropped at the player's feet with its fuse running.
	DropLive
};

// The montages for one view (first-person arms or third-person body). Any entry may be empty;
// the procedural pose and the fallback timings in UFPSGrenadeData are used instead.
USTRUCT(BlueprintType)
struct FGrenadeMontageSet
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Grenade")
	TObjectPtr<UAnimMontage> Draw;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Grenade")
	TObjectPtr<UAnimMontage> PinPull;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Grenade")
	TObjectPtr<UAnimMontage> ThrowStrong;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Grenade")
	TObjectPtr<UAnimMontage> ThrowMedium;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Grenade")
	TObjectPtr<UAnimMontage> ThrowSoft;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Grenade")
	TObjectPtr<UAnimMontage> Holster;

	UAnimMontage* GetThrow(EGrenadeThrowMode Mode) const
	{
		return Mode == EGrenadeThrowMode::Strong ? ThrowStrong.Get() : Mode == EGrenadeThrowMode::Medium ? ThrowMedium.Get() : ThrowSoft.Get();
	}
};

// Per-mode throw tuning.
USTRUCT(BlueprintType)
struct FGrenadeThrowTuning
{
	GENERATED_BODY()

	// Launch speed in game units (see UFPSGrenadeData::SpeedUnitScale).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Grenade")
	float Speed = 750.f;

	// The projectile starts this far below the camera (cm); underhand tosses leave the hand lower.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Grenade")
	float SpawnDrop = 8.f;

	// Fallback timeline when the montage is missing (seconds from the start of the throw).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Grenade|Fallback Timing")
	float ReleaseTime = 0.1f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Grenade|Fallback Timing")
	float RecoverTime = 0.25f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Grenade|Fallback Timing")
	float TotalTime = 0.75f;
};

// All tunable values of a throwable weapon. Assign one per grenade type on the weapon Blueprint.
UCLASS(BlueprintType)
class FPSGAME_API UFPSGrenadeData : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UFPSGrenadeData();

	const FGrenadeThrowTuning& GetTuning(EGrenadeThrowMode Mode) const
	{
		return Mode == EGrenadeThrowMode::Strong ? Strong : Mode == EGrenadeThrowMode::Medium ? Medium : Soft;
	}

	// --- Throw
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Throw")
	FGrenadeThrowTuning Strong;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Throw")
	FGrenadeThrowTuning Medium;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Throw")
	FGrenadeThrowTuning Soft;

	// Speeds above are in CS units (inches); this converts them to cm. Set to 1 to enter speeds in cm/s.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Throw")
	float SpeedUnitScale = 2.54f;

	// The throw is aimed this many degrees above the view; the bend shrinks toward straight up / down.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Throw")
	float ThrowPitchOffset = 10.f;

	// Launch velocity = direction * speed + owner velocity * this.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Throw")
	float OwnerVelocityScale = 1.25f;

	// The projectile starts this far in front of the camera (cm), so it doesn't clip into walls.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Throw")
	float SpawnForwardOffset = 40.f;

	// Radius used to check whether the spawn point is inside geometry.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Throw")
	float SpawnClearanceRadius = 5.f;

	// Releasing both buttons within this many seconds of each other still counts as a medium throw.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Throw")
	float MediumReleaseGrace = 0.1f;

	// Camera kick on release (degrees).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Throw")
	FRotator ReleaseCameraTilt = FRotator(-0.7f, 0.25f, 0.f);

	// --- Projectile
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Projectile")
	float FuseTime = 1.6f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Projectile")
	float GravityScale = 0.83f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Projectile")
	float Bounciness = 0.45f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Projectile")
	float Friction = 0.2f;

	// --- Inventory
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Inventory", meta = (ClampMin = "1"))
	int32 MaxCount = 1;

	// Practice: the count never goes down.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Inventory")
	bool bInfiniteSupply = false;

	// After the last grenade is thrown, switch back to the previous weapon. Otherwise draw the next one.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Inventory")
	bool bSwitchAwayWhenEmpty = true;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Inventory")
	EGrenadeSwitchBehavior SwitchBehavior = EGrenadeSwitchBehavior::KeepPinPulled;

	// --- Fallback timings (used when the montage for that step is missing)
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Fallback Timing")
	float DrawTime = 0.5f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Fallback Timing")
	float PinPullTime = 0.3f;

	// Fraction of the pin-pull at which the pin comes out.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Fallback Timing", meta = (ClampMin = "0", ClampMax = "1"))
	float PinOutFraction = 0.75f;

	// --- Hold pose (procedural, first person)
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hold")
	float IdleSwayAmount = 0.35f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Hold")
	float IdleSwaySpeed = 1.3f;

	// --- Trajectory preview (owner only)
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Preview")
	bool bShowTrajectory = true;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Preview")
	float PreviewSimFrequency = 20.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Preview")
	float PreviewMaxTime = 2.f;

	// --- Sounds
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sound")
	TObjectPtr<USoundBase> PinPullSound;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sound")
	TObjectPtr<USoundBase> SpoonSound;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Sound")
	TObjectPtr<USoundBase> ThrowSound;

	// --- Animation
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animation")
	FGrenadeMontageSet FirstPerson;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animation")
	FGrenadeMontageSet ThirdPerson;

	// Looping hold pose on the first-person arms after the draw (empty = the weapon's idle anim).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animation")
	TObjectPtr<UAnimationAsset> FirstPersonHoldLoop;

	// Body socket the third-person grenade is attached to (falls back to hand_r).
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Animation")
	FName ThirdPersonHandSocket = TEXT("hand_r_grenade");
};
