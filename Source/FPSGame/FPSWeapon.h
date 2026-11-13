#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "FPSWeapon.generated.h"

class USkeletalMeshComponent;
class UStaticMeshComponent;
class UPointLightComponent;
class UMaterialInterface;
class USoundBase;

class UAnimationAsset;
class AFPSGrenade;

UENUM(BlueprintType)
enum class ELeftHandMode : uint8
{
	// IK the support hand onto the weapon (LeftHandGrip, or the GripPoint_002 fallback).
	IKGrip,
	// Leave the left arm exactly as the weapon's idle animation poses it (e.g. two-handed pistol).
	Animated,
	// Hide the left arm (one-handed hold).
	Hidden
};

UENUM(BlueprintType)
enum class EGrenadeState : uint8
{
	Equip, Idle, PinPull, Hold, Throw, PostThrow
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnAmmoChanged, int32, CurrentAmmo, int32, MaxAmmo);
DECLARE_MULTICAST_DELEGATE(FOnWeaponAction);

UCLASS()
class FPSGAME_API AFPSWeapon : public AActor
{
	GENERATED_BODY()

public:
	AFPSWeapon();

	virtual void Tick(float DeltaSeconds) override;

	UPROPERTY(BlueprintAssignable, Category = "Weapon")
	FOnAmmoChanged OnAmmoChanged;

	FOnWeaponAction OnFired;
	FOnWeaponAction OnReloadStarted;

	void StartFire();
	void StopFire();
	void StartReload();

	USkeletalMeshComponent* GetWeaponMesh() const { return WeaponMesh; }

	// World transform the support (left) hand bone should match, if this weapon defines one.
	bool GetLeftHandGripWorld(FTransform& OutTransform) const;

	// Attaches so the weapon's grip socket sits exactly on the given hand socket.
	void AttachToHand(USceneComponent* HandMesh, FName HandSocket);

	UFUNCTION(BlueprintPure, Category = "Weapon")
	bool IsReloading() const { return bIsReloading; }

	UFUNCTION(BlueprintPure, Category = "Weapon")
	int32 GetCurrentAmmo() const { return CurrentAmmo; }

	UFUNCTION(BlueprintPure, Category = "Weapon")
	int32 GetMaxAmmo() const { return MaxAmmo; }

	// Current inaccuracy cone half-angle in degrees, used for bullets and the crosshair.
	UFUNCTION(BlueprintPure, Category = "Weapon")
	float GetCurrentSpread() const;

	// Spread the situation calls for right now (no smoothing).
	float GetTargetSpread() const;

	UFUNCTION(BlueprintPure, Category = "Weapon")
	FText GetWeaponName() const { return WeaponName; }

	UAnimationAsset* GetIdleAnim() const { return IdleAnim; }
	UAnimationAsset* GetReloadAnim() const { return ReloadAnim; }
	ELeftHandMode GetLeftHandMode() const { return LeftHandMode; }
	const FVector& GetViewmodelLocationOffset() const { return ViewmodelLocationOffset; }
	const FRotator& GetViewmodelRotationOffset() const { return ViewmodelRotationOffset; }

	// Shows/hides the weapon when switching; also stops any firing in progress.
	void SetEquipped(bool bEquipped);

	// --- Multiplayer: the server re-runs hits sent by the owning client; other players get effects only.
	TArray<FVector> ServerFire(const FVector& EyeLocation, const TArray<FVector>& Directions, AController* InstigatorController);
	void MeleeHit(const FVector& EyeLocation, const FVector& Direction, AController* InstigatorController);
	void SpawnGrenade(const FVector& Location, const FVector& Velocity, AController* InstigatorController);
	// Another player's shot: sound, tracers from MuzzleLocation, blood, and (unless the server already made them) bullet holes.
	void PlayRemoteShotFX(const FVector& FromLocation, const FVector& MuzzleLocation, const TArray<FVector>& Impacts, bool bBulletHoles);
	UStaticMeshComponent* GetDisplayMeshComponent() const { return DisplayMesh; }
	UStaticMeshComponent* GetMuzzleFlashComponent() const { return MuzzleFlashMesh; }
	USoundBase* GetReloadSound() const { return ReloadSound; }

	bool IsMelee() const { return bMelee; }
	bool IsThrowable() const { return bThrowable; }

	EGrenadeState GetGrenadeState() const { return GrenadeState; }
	// 0..1 progress through the current grenade state.
	float GetGrenadeStateAlpha() const;
	// 0 = underhand lob .. 1 = full overhand throw.
	float GetGrenadePower() const { return CurrentPower; }
	// Primary = left mouse, secondary = right mouse.
	void SetGrenadeButton(bool bPrimary, bool bPressed);
	void SetGrenadeDebug(bool bEnabled) { bGrenadeDebug = bEnabled; }
	bool IsGrenadeDebug() const { return bGrenadeDebug; }

	// Camera FOV while scoped; 0 = this weapon has no scope.
	float GetScopedFOV() const { return ScopedFOV; }

	// FOV for each zoom level (right click cycles through them, then back to unscoped).
	int32 GetNumZoomLevels() const { return ZoomLevelFOV.Num() > 0 ? ZoomLevelFOV.Num() : (ScopedFOV > 0.f ? 1 : 0); }
	float GetZoomFOV(int32 Level) const { return ZoomLevelFOV.IsValidIndex(Level - 1) ? ZoomLevelFOV[Level - 1] : ScopedFOV; }
	bool IsBoltCycling() const { return bBoltCycling; }
	// 0..1 through the bolt cycle (0 when not cycling).
	float GetBoltAlpha() const;
	float GetMoveSpeedScale(bool bScopedNow) const { return bScopedNow ? ScopedMoveSpeedScale : MoveSpeedScale; }
	int32 GetReserveAmmo() const { return ReserveAmmo; }
	bool UsesReserveAmmo() const { return MaxReserveAmmo >= 0; }
	// Seconds until the weapon can fire again (bolt, deploy).
	float GetFireCooldown() const;
	void PlayScopeSound(bool bZoomIn);
	void SetWeaponDebug(bool bEnabled) { bWeaponDebug = bEnabled; }
	bool IsWeaponDebug() const { return bWeaponDebug; }
	// Test helper: empties magazine and reserve.
	void DebugEmpty() { CurrentAmmo = 0; ReserveAmmo = 0; OnAmmoChanged.Broadcast(CurrentAmmo, MaxAmmo); }

	// Hides the gun model (while looking through the scope) without unequipping it.
	void SetModelHidden(bool bHideModel);

	// 0..1..0 over a knife slash; the character moves the arm (and the knife with it) by this.
	float GetSwingAmount() const;

protected:
	virtual void BeginPlay() override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Weapon")
	TObjectPtr<USkeletalMeshComponent> WeaponMesh;

	// Optional visual model shown instead of WeaponMesh; WeaponMesh still provides grip/muzzle sockets.
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Weapon")
	TObjectPtr<UStaticMeshComponent> DisplayMesh;

	// Extra static mesh parts (imported model pieces) attached to DisplayMesh at BeginPlay.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon")
	TArray<TObjectPtr<UStaticMesh>> DisplayParts;

	UPROPERTY(VisibleAnywhere, Category = "Weapon|FX")
	TObjectPtr<UStaticMeshComponent> MuzzleFlashMesh;

	UPROPERTY(VisibleAnywhere, Category = "Weapon|FX")
	TObjectPtr<UPointLightComponent> MuzzleFlashLight;

	UPROPERTY(VisibleAnywhere, Category = "Weapon|FX")
	TObjectPtr<UStaticMeshComponent> TracerMesh;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon")
	FText WeaponName = NSLOCTEXT("FPSWeapon", "DefaultName", "Rifle");

	// Hold to keep firing (rifle) vs. one shot per click (pistol, shotgun).
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Stats")
	bool bAutomatic = true;

	// Bullets per trigger pull; above 1 makes a shotgun. Damage applies per pellet.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Stats", meta = (ClampMin = "1"))
	int32 PelletsPerShot = 1;

	// Minimum cone half-angle (degrees) for pellets, so shotgun pellets always spread.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Stats")
	float PelletSpread = 0.f;

	// Knife: left click slashes whatever is in front of you instead of shooting. No ammo or reload.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Melee")
	bool bMelee = false;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Melee")
	float MeleeRange = 120.f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Melee")
	float MeleeRadius = 12.f;

	// Length of the slash animation (seconds).
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Melee")
	float SwingDuration = 0.3f;

	// FOV for zoom 1, zoom 2, ... Empty = single zoom at ScopedFOV.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Sniper")
	TArray<float> ZoomLevelFOV;

	// Bolt action: after each shot the bolt cycles for TimeBetweenShots and blocks firing.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Sniper")
	bool bBoltAction = false;

	// Drop out of the scope after each shot; the player rescopes by hand.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Sniper")
	bool bUnscopeAfterShot = true;

	// Time after switching to this weapon before it can fire (quick-switch replaces the bolt wait with this).
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Sniper")
	float DeployTime = 0.5f;

	// Extra spread while scoped and moving at full run speed.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Sniper")
	float ScopedMovingSpread = 5.f;

	// Time after stopping before scoped accuracy is perfect again.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Sniper")
	float ScopedSettleTime = 0.15f;

	// Run speed multiplier while holding this weapon.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Sniper")
	float MoveSpeedScale = 1.f;

	// Run speed multiplier while scoped.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Sniper")
	float ScopedMoveSpeedScale = 1.f;

	// Spare rounds; -1 = unlimited reloads.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Sniper")
	int32 MaxReserveAmmo = -1;

	// Damage multipliers by body part (component tag Head/Legs or bone name).
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Sniper")
	float HeadMultiplier = 4.f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Sniper")
	float LegMultiplier = 0.75f;

	// Stomach (between the legs and the chest) takes a little more than the chest, as in CS.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Sniper")
	float StomachMultiplier = 1.25f;

	// Thickest surface (cm) a bullet can pass through; 0 = no wallbang.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Sniper")
	float PenetrationPower = 0.f;

	// Damage kept per surface passed (before thickness falloff).
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Sniper")
	float PenetrationDamageScale = 0.6f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Sniper")
	int32 MaxPenetrations = 2;

	// Extra damage scale per physical surface type when passing through it.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Sniper")
	TMap<TEnumAsByte<EPhysicalSurface>, float> PenetrationMaterialScale;

	// How long the tracer and muzzle flash stay visible.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Sniper")
	float TracerTime = 0.035f;

	// Fraction of the bolt cycle at which the casing ejects.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Sniper")
	float ShellEjectFraction = 0.4f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Sniper")
	TObjectPtr<USoundBase> FireEchoSound;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Sniper")
	TObjectPtr<USoundBase> BoltUpSound;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Sniper")
	TObjectPtr<USoundBase> BoltBackSound;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Sniper")
	TObjectPtr<USoundBase> BoltForwardSound;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Sniper")
	TObjectPtr<USoundBase> ScopeInSound;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Sniper")
	TObjectPtr<USoundBase> ScopeOutSound;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Sniper")
	TObjectPtr<USoundBase> EmptySound;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Sniper")
	TObjectPtr<USoundBase> HeadshotSound;

	// Sniper scope: right click zooms to this FOV and uses ScopedSpread. 0 = no scope.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Scope")
	float ScopedFOV = 0.f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Scope")
	float ScopedSpread = 0.f;

	// Grenade: left click throws one instead of shooting; Damage is the blast damage at the centre.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Grenade")
	bool bThrowable = false;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Grenade")
	TObjectPtr<UStaticMesh> GrenadeMesh;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Grenade")
	float MinThrowSpeed = 0.f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Grenade")
	float MaxThrowSpeed = 1900.f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Grenade")
	float LobFloorSpeed = 350.f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Grenade")
	float ThrowPitchOffset = 10.f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Grenade")
	float PlayerVelocityScale = 1.25f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Grenade")
	float GrenadeGravityScale = 0.4f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Grenade")
	float GrenadeBounciness = 0.45f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Grenade")
	float GrenadeFriction = 0.2f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Grenade")
	float FuseTime = 1.6f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Grenade")
	float EquipTime = 0.4f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Grenade")
	float PinPullTime = 0.3f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Grenade")
	float ThrowTime = 0.18f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Grenade")
	float ReleaseFraction = 0.45f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Grenade")
	float PostThrowTime = 0.6f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Grenade")
	float LobPower = 0.2f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Grenade")
	float MediumPower = 0.5f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Grenade")
	bool bAutoSwitchAfterThrow = false;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Grenade")
	bool bKeepGrenadeOnCancel = true;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Grenade")
	TObjectPtr<USoundBase> PinPullSound;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Grenade")
	TObjectPtr<USoundBase> SpoonSound;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Grenade")
	TObjectPtr<USoundBase> ThrowSound;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Grenade")
	float ExplosionRadius = 400.f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Grenade")
	TObjectPtr<USoundBase> ExplosionSound;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Stats")
	float Damage = 36.f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Stats")
	float FireRange = 20000.f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Stats")
	float TimeBetweenShots = 0.1f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Ammo")
	int32 MaxAmmo = 30;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Ammo")
	float ReloadTime = 2.5f;

	// Cumulative aim offset per shot in degrees: X = pitch up, Y = yaw right.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Recoil")
	TArray<FVector2D> SprayPattern;

	// How many pattern steps recover per second while not firing.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Recoil")
	float SprayRecoveryRate = 9.f;

	// Fraction of the pattern that visibly kicks the camera.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Recoil")
	float ViewPunchScale = 0.5f;

	// Camera kick (degrees up) added on every shot on top of the pattern.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Recoil")
	float ShotKickPitch = 0.25f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Accuracy")
	float StandingSpread = 0.08f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Accuracy")
	float CrouchSpread = 0.04f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Accuracy")
	float MaxMovingSpread = 5.f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Accuracy")
	float WalkingSpreadScale = 0.25f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Accuracy")
	float AirSpread = 8.f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Accuracy")
	float SpreadPerSprayShot = 0.07f;

	// Spread never goes above this (degrees).
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Accuracy")
	float MaxSpread = 12.f;

	// Inaccuracy grows fast and recovers slowly, so you need a moment after stopping or landing.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Accuracy")
	float SpreadRiseTime = 0.05f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Accuracy")
	float SpreadRecoverTime = 0.3f;

	// Crouching also shrinks the moving penalty.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Accuracy")
	float CrouchMoveScale = 0.7f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|FX")
	TObjectPtr<USoundBase> FireSound;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|FX")
	float FireSoundPitch = 1.f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|FX")
	TObjectPtr<USoundBase> ReloadSound;

	// First-person arm animations for this weapon; empty uses the character's defaults.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Viewmodel")
	TObjectPtr<UAnimationAsset> IdleAnim;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Viewmodel")
	TObjectPtr<UAnimationAsset> ReloadAnim;

	// Extra viewmodel placement for this weapon, in camera space (cm / degrees), on top of the character's anchor.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Viewmodel")
	FVector ViewmodelLocationOffset = FVector::ZeroVector;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Viewmodel")
	FRotator ViewmodelRotationOffset = FRotator::ZeroRotator;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Attach")
	ELeftHandMode LeftHandMode = ELeftHandMode::IKGrip;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|FX")
	TObjectPtr<UMaterialInterface> BulletHoleDecal;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|FX")
	TObjectPtr<UMaterialInterface> TracerMaterial;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|FX")
	TObjectPtr<UMaterialInterface> MuzzleFlashMaterial;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|FX")
	FName MuzzleSocketName = "Muzzle";

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Attach")
	FName GripSocketName = "GripPoint";

	// Extra hand-space adjustment applied after grip alignment.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Attach")
	FTransform HandAdjustment;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Attach")
	bool bHasLeftHandGrip = false;

	// Left hand_l bone transform in weapon-mesh space: where the support hand sits on the handguard and how it's turned.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon|Attach", meta = (EditCondition = "bHasLeftHandGrip"))
	FTransform LeftHandGrip;

private:
	void Fire();
	void MeleeSwing();
	void SetGrenadeState(EGrenadeState NewState);
	float GetGrenadeStateDuration() const;
	void ComputeThrow(FVector& OutLocation, FVector& OutVelocity) const;
	void ReleaseGrenade(bool bDropAtFeet);
	void DrawGrenadeDebug() const;
	void TickBolt();
	void EjectShell();
	bool ApplyBulletHit(const FHitResult& Hit, const FVector& ShotDirection, float BaseDamage, AController* InstigatorController, bool bApplyDamage);
	void SpawnBulletDecal(const FHitResult& Hit, const FVector& Normal);
	FVector FireTrace(const FVector& EyeLocation, const FVector& ShotDirection, AController* InstigatorController, bool bShowTracer, bool bApplyDamage = true);
	void FinishReload();
	void HideShotFX();
	float GetDecayedSprayProgress() const;
	FVector2D GetPatternOffset(int32 ShotIndex) const;

	UPROPERTY()
	int32 CurrentAmmo = 0;

	bool bIsReloading = false;

	mutable float SmoothedSpread = -1.f;
	mutable double SmoothedSpreadTime = 0.0;

	FTimerHandle TimerHandle_ShotTimerExpired;
	FTimerHandle TimerHandle_Reload;
	FTimerHandle TimerHandle_HideFX;
	float SwingStartTime = -100.f;
	EGrenadeState GrenadeState = EGrenadeState::Equip;
	float GrenadeStateTime = 0.f;
	float CurrentPower = 1.f;
	bool bPrimaryHeld = false;
	bool bSecondaryHeld = false;
	bool bGrenadeReleased = false;
	bool bGrenadeDebug = false;
	int32 DebugFreezeState = -1;
	bool bBoltCycling = false;
	int32 BoltEventIndex = 0;
	float NextFireTime = 0.f;
	float LastMovingTime = -100.f;
	int32 ReserveAmmo = 0;
	bool bWeaponDebug = false;

	float LastFireTime = -100.f;
	float SprayProgress = 0.f;
};
