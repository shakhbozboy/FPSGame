#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "FPSGrenadeData.h"
#include "FPSKnifeData.h"
#include "FPSCharacter.generated.h"

class UCameraComponent;
class USkeletalMeshComponent;
class UInputMappingContext;
class UInputAction;
class AFPSWeapon;
class UAnimationAsset;
class UPoseableMeshComponent;
class UAnimMontage;
struct FInputActionValue;
enum class EGrenadeNotify : uint8;

UCLASS()
class FPSGAME_API AFPSCharacter : public ACharacter
{
	GENERATED_BODY()

public:
	AFPSCharacter();

	bool IsDead() const { return bPlayerDead; }
	double GetBodyFireTime() const { return BodyFireTime; }

	// Keeps at most 12 wound patches on the body; the oldest goes first.
	void AddWoundPatch(UStaticMeshComponent* Patch)
	{
		WoundPatches.Add(Patch);
		if (WoundPatches.Num() > 12)
		{
			if (WoundPatches[0])
			{
				WoundPatches[0]->DestroyComponent();
			}
			WoundPatches.RemoveAt(0);
		}
	}
	double GetBodyReloadTime() const { return BodyReloadTime; }
	// Last knife slash / grenade throw seen on this machine; the body plays an arm swing from it.
	double GetBodyMeleeTime() const { return BodyMeleeTime; }
	// What the body holds: 0 = gun, 1 = knife, 2 = grenade (works for other players' copies too).
	int32 GetHeldKind() const;
	double GetBodyThrowTime() const { return BodyThrowTime; }

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual void NotifyControllerChanged() override;

	virtual float TakeDamage(float DamageAmount, struct FDamageEvent const& DamageEvent, AController* EventInstigator, AActor* DamageCauser) override;

	UFUNCTION(BlueprintPure, Category = "Weapon")
	AFPSWeapon* GetCurrentWeapon() const { return CurrentWeapon; }

	UFUNCTION(BlueprintPure, Category = "Health")
	float GetCurrentHealth() const { return CurrentHealth; }

	UFUNCTION(BlueprintPure, Category = "Health")
	float GetMaxHealth() const { return MaxHealth; }

	UFUNCTION(BlueprintPure, Category = "Movement")
	bool IsWalking() const { return bIsWalking; }

	bool IsScoped() const { return bScoped; }

	void SwitchToLastWeapon() { EquipLastWeapon(); }

	int32 GetWeaponSlot(const AFPSWeapon* Weapon) const { return Weapons.IndexOfByKey(Weapon); }
	// Shows the hitmarker on the shooter's screen (sent over the network when the shooter is a client).
	void NotifyHitMarker(bool bHeadshot);

	// --- Multiplayer RPCs
	UFUNCTION(Server, Reliable)
	void ServerEquipSlot(int32 InSlot);

	UFUNCTION(Server, Reliable)
	void ServerFireShots(int32 InSlot, FVector EyeLocation, const TArray<FVector>& Directions);

	// --- Knife. The owner predicts the first-person swing; the server sweeps and damages at the hit frame.
	UFUNCTION(Server, Reliable)
	void Server_KnifeAttack(int32 InSlot, EKnifeAttack Attack);

	UFUNCTION(Server, Unreliable)
	void Server_KnifeInspect(bool bStart);

	// Cosmetic: other players' copies play the third-person attack (the owner never replays it).
	UFUNCTION(NetMulticast, Reliable)
	void Multicast_PlayKnifeAttack(EKnifeAttack AttackType);

	UFUNCTION(NetMulticast, Unreliable)
	void Multicast_KnifeInspect(bool bStart);

	// Blood / decal / hit sound at the hit point, for everyone.
	UFUNCTION(NetMulticast, Unreliable)
	void Multicast_KnifeImpact(FVector_NetQuantize Point, FVector_NetQuantizeNormal Normal, FVector_NetQuantizeNormal Direction,
		uint8 Surface, bool bFlesh, AActor* HitActor);

	// Called by AFPSWeapon on the owning machine.
	void OnKnifeDraw(AFPSWeapon* Weapon, UAnimMontage* Montage);
	void OnKnifeInspect(AFPSWeapon* Weapon, UAnimMontage* Montage, bool bStart);
	void OnKnifeAttackStarted(AFPSWeapon* Weapon, EKnifeAttack Attack);

	// Body animation state (works for other players' copies too).
	UFUNCTION(BlueprintPure, Category = "Knife")
	bool IsKnifeEquipped() const { return GetHeldKind() == 1; }
	UFUNCTION(BlueprintPure, Category = "Knife")
	EKnifeAttack GetKnifeAttackType() const;
	UFUNCTION(BlueprintPure, Category = "Knife")
	bool IsKnifeInspecting() const;

	// Console / key: knife inspect.
	UFUNCTION(Exec)
	void Inspect();

	// Esc: open or close the in-game menu.
	void TogglePauseMenu();

	// Tab held: scoreboard on the HUD.
	void ShowScoreboard() { SetScoreboardVisible(true); }
	void HideScoreboard() { SetScoreboardVisible(false); }
	void SetScoreboardVisible(bool bVisible);

	// --- Bot control (AFPSBotController). Same code paths as the player's buttons, so bots use every weapon
	// (guns, scope, knife slash/stab, grenade pin-pull and throw) exactly like players do.
	void BotPressPrimary(bool bDown);
	void BotPressSecondary(bool bDown);
	void BotEquipSlot(int32 Slot) { EquipSlot(Slot); }
	void BotReload() { Reload(); }
	// Walking is silent (no footsteps), like holding Shift.
	void BotSetWalking(bool bWalk) { bIsWalking = bWalk; }
	int32 GetNumWeapons() const { return Weapons.Num(); }
	AFPSWeapon* GetWeaponInSlot(int32 Slot) const { return Weapons.IsValidIndex(Slot) ? Weapons[Slot].Get() : nullptr; }
	int32 GetCurrentSlot() const { return CurrentSlot; }
	// Where this character looks from (the camera), used for sight lines and aiming.
	FVector GetEyeLocation() const;
	// Point to aim at on this character: head or chest.
	FVector GetAimPoint(bool bHead) const;

	// --- Grenade. The owner predicts the first-person side; the server runs the release and spawns the projectile.
	UFUNCTION(Server, Reliable)
	void Server_GrenadePinPull(int32 InSlot);

	UFUNCTION(Server, Reliable)
	void Server_GrenadeThrow(int32 InSlot, EGrenadeThrowMode Mode);

	// bDropLive: the pin was out when switching away and the grenade is dropped at the feet.
	UFUNCTION(Server, Reliable)
	void Server_GrenadeCancel(int32 InSlot, bool bDropLive);

	// Cosmetic: other players' copies play the third-person pin-pull / throw (the owner never replays it).
	UFUNCTION(NetMulticast, Reliable)
	void Multicast_PlayPinPullMontage();

	UFUNCTION(NetMulticast, Reliable)
	void Multicast_PlayThrowMontage(EGrenadeThrowMode ThrowMode, bool bLastGrenade);

	// Called by AFPSWeapon on the owning machine.
	void OnGrenadeDraw(AFPSWeapon* Weapon);
	void OnGrenadePinPullStarted(AFPSWeapon* Weapon);
	void OnGrenadeThrowStarted(AFPSWeapon* Weapon, EGrenadeThrowMode Mode);
	void OnGrenadeCancelled(AFPSWeapon* Weapon, bool bDropLive);
	// Notify_PinPulled / Notify_Release / Notify_Recover from either mesh.
	void HandleGrenadeNotify(EGrenadeNotify Notify, USkeletalMeshComponent* MeshComp);
	// Camera position and aim, valid on the owner and on the server.
	void GetThrowViewPoint(FVector& OutLocation, FRotator& OutRotation) const;

	// Body animation state (works for other players' copies too).
	UFUNCTION(BlueprintPure, Category = "Grenade")
	bool IsHoldingGrenade() const { return GetHeldKind() == 2; }
	UFUNCTION(BlueprintPure, Category = "Grenade")
	EGrenadeThrowMode GetGrenadeThrowMode() const;
	UFUNCTION(BlueprintPure, Category = "Grenade")
	bool IsGrenadePinPulled() const;
	double GetBodyPinPullTime() const { return BodyPinPullTime; }
	// The grenade in the third-person hand is hidden from the release frame until the next draw.
	void SetThirdPersonGrenadeVisible(bool bVisible);

	// Knife slash (bThrow = false) or grenade throw (true) shown on everyone's copy of this player.
	UFUNCTION(NetMulticast, Unreliable)
	void MulticastActionFX(bool bThrow);

	UFUNCTION(NetMulticast, Unreliable)
	void MulticastShotFX(int32 InSlot, const TArray<FVector>& Impacts);

	UFUNCTION(Client, Reliable)
	void ClientHitMarker(bool bHeadshot);

	// Played to the player who got shot: body-hit sound, or the headshot sound if one is set up.
	UFUNCTION(Client, Unreliable)
	void ClientTookHit(bool bHeadshot);

	// Sent to the victim with where the damage came from, for the red direction indicator.
	UFUNCTION(Client, Unreliable)
	void ClientDamageFrom(FVector_NetQuantize SourceLocation);

	// Helmet: a headshot on a helmeted player plays the helmet clink, otherwise the bare headshot sound.
	// Everyone spawns with one for now (no armor shop yet). Console: Helmet  (takes yours off / puts it on).
	UPROPERTY(Replicated)
	bool bHasHelmet = true;

	UFUNCTION(Exec)
	void Helmet();

	UFUNCTION(Server, Reliable)
	void ServerSetHelmet(bool bOn);

	// Reload shown to other players.
	UFUNCTION(Server, Reliable)
	void ServerReloadFX();
	UFUNCTION(NetMulticast, Unreliable)
	void MulticastReloadFX();

	// Console: host a LAN game on this map, or join one by IP address.
	UFUNCTION(Exec)
	void Host();

	UFUNCTION(Exec)
	void Join(const FString& Address);

	// Backend: list running servers, join one from the list, or queue for a match.
	UFUNCTION(Exec)
	void Servers();

	UFUNCTION(Exec)
	void JoinServer(int32 Number);

	UFUNCTION(Exec)
	void FindMatch();

	UFUNCTION(Exec)
	void CancelMatch();

	int32 GetZoomLevel() const { return ZoomLevel; }
	void ForceUnscope() { SetScoped(false); }
	// Small breathing drift while scoped; added to both the camera and the bullet direction.
	FRotator GetScopeSway() const { return ScopeSway; }
	void ShowHitMarker(bool bHeadshot);
	float GetHitMarkerAge() const;
	bool WasHitMarkerHeadshot() const { return bHitMarkerHead; }

	// Recent "shot from here" indicators (world source position and when it arrived).
	struct FDamageIndicator { FVector Source; float Time; };
	const TArray<FDamageIndicator>& GetDamageIndicators() const { return DamageIndicators; }
	static constexpr float DamageIndicatorDuration = 1.5f;

	// Spawns a practice dummy (and optionally a thin wall in front of it) where you are looking.
	UFUNCTION(Exec)
	void SpawnDummy(int32 bWithWall = 0);

	// Shows sniper state, zoom, spread and cooldown, and draws the bullet ray and spread cone.
	UFUNCTION(Exec)
	void SniperDebug();

	float GetRunSpeed() const { return RunSpeed; }

	void AddViewPunch(const FRotator& Kick);

	// Explosion nearby: shakes the view for a moment; Strength 0..1 (1 = right next to it).
	void AddExplosionShake(float Strength) { ShakeStrength = FMath::Max(ShakeStrength * FMath::Max(0.f, 1.f - ShakeAge / 0.5f), Strength); ShakeAge = 0.f; }

	UFUNCTION(BlueprintPure, Category = "Camera")
	float GetCameraFOV() const;

	// CS2-style viewmodel console commands.
	UFUNCTION(Exec)
	void viewmodel_fov(float Value);

	UFUNCTION(Exec)
	void viewmodel_offset_x(float Value);

	UFUNCTION(Exec)
	void viewmodel_offset_y(float Value);

	UFUNCTION(Exec)
	void viewmodel_offset_z(float Value);

	// Grip tuning: nudge the current gun in the right hand / the left hand on the gun (cm, degrees). GripPrint shows values.
	UFUNCTION(Exec)
	void GunNudge(float X, float Y, float Z, float Pitch = 0.f, float Yaw = 0.f, float Roll = 0.f);
	UFUNCTION(Exec)
	void LeftNudge(float X, float Y, float Z, float Pitch = 0.f, float Yaw = 0.f, float Roll = 0.f);
	UFUNCTION(Exec)
	void GripPrint();
	// Sets the gun's hand offset absolutely: MoveGun X Y Z Pitch Yaw Roll (cm, degrees). MoveGun 0 0 0 resets.
	UFUNCTION(Exec)
	void MoveGun(float X, float Y, float Z, float Pitch = 0.f, float Yaw = 0.f, float Roll = 0.f);

	UFUNCTION(Exec)
	void viewmodel_presetpos(int32 Preset);

	// Console: SelectWeapon 1/2/3
	UFUNCTION(Exec)
	void SelectWeapon(int32 SlotNumber);

	// Debug: set the view pitch in degrees (negative looks down).
	UFUNCTION(Exec)
	void LookPitch(float Pitch);

	// Toggle a third-person camera to see how the character holds the gun (V key, or console "ThirdPerson").
	UFUNCTION(Exec)
	void ThirdPerson();

	// Shows the grenade state and predicted arc.
	UFUNCTION(Exec)
	void GrenadeDebug();

	// Prints how far the current gun's barrel is tilted from the view direction (degrees).
	UFUNCTION(Exec)
	void GunAngle();

protected:
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override;

	void StartWalk();
	void StopWalk();
	void StartCrouch();
	void StopCrouch();
	void UpdateMoveSpeed();

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UInputAction> WalkAction;

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UInputAction> CrouchAction;

	UPROPERTY(EditDefaultsOnly, Category = "Movement")
	float RunSpeed = 500.f;

	UPROPERTY(EditDefaultsOnly, Category = "Movement")
	float WalkSpeed = 260.f;

	UPROPERTY(EditDefaultsOnly, Category = "Movement")
	float CrouchSpeed = 170.f;

	UPROPERTY(EditDefaultsOnly, Category = "Camera")
	float ViewPunchRecoverySpeed = 9.f;

	UPROPERTY(EditDefaultsOnly, Category = "Camera")
	float GunKickBack = 1.6f;

	UPROPERTY(EditDefaultsOnly, Category = "Camera")
	float GunKickUp = 0.35f;

	UPROPERTY(EditDefaultsOnly, Category = "Camera")
	float GunKickRecoverySpeed = 14.f;

	// Viewmodel settings in CS2 units (1 unit = 1 inch). The mesh's Blueprint location is the anchor at CS2 defaults.
	UPROPERTY(EditDefaultsOnly, Category = "Viewmodel", meta = (ClampMin = "54", ClampMax = "68"))
	float ViewmodelFOV = 60.f;

	UPROPERTY(EditDefaultsOnly, Category = "Viewmodel", meta = (ClampMin = "-2.5", ClampMax = "2.5"))
	float ViewmodelOffsetX = 1.f;

	UPROPERTY(EditDefaultsOnly, Category = "Viewmodel", meta = (ClampMin = "-2", ClampMax = "2"))
	float ViewmodelOffsetY = 1.f;

	UPROPERTY(EditDefaultsOnly, Category = "Viewmodel", meta = (ClampMin = "-2", ClampMax = "2"))
	float ViewmodelOffsetZ = -1.f;

	// Squashes first-person geometry toward the camera so the gun never clips into walls.
	UPROPERTY(EditDefaultsOnly, Category = "Viewmodel", meta = (ClampMin = "0.01", ClampMax = "1"))
	float ViewmodelScale = 0.3f;

	// Viewmodel motion: lag behind mouse turns, walk bob, idle breathing. Kept subtle like CS2.
	UPROPERTY(EditDefaultsOnly, Category = "Viewmodel|Motion")
	float SwayAmount = 0.06f;

	UPROPERTY(EditDefaultsOnly, Category = "Viewmodel|Motion")
	float SwayMax = 2.f;

	UPROPERTY(EditDefaultsOnly, Category = "Viewmodel|Motion")
	float SwaySmoothing = 10.f;

	UPROPERTY(EditDefaultsOnly, Category = "Viewmodel|Motion")
	float BobAmount = 0.6f;

	UPROPERTY(EditDefaultsOnly, Category = "Viewmodel|Motion")
	float BobFrequency = 1.6f;

	UPROPERTY(EditDefaultsOnly, Category = "Viewmodel|Motion")
	float BreathAmount = 0.15f;

	void UpdateViewmodelMotion(float DeltaSeconds, FVector& OutLocation, FRotator& OutRotation);
	FRotator LastControlRotation = FRotator::ZeroRotator;
	FRotator SwayRotation = FRotator::ZeroRotator;
	float BobPhase = 0.f;
	float BobWeight = 0.f;
	float MotionTime = 0.f;

	void ApplyViewmodelSettings();
	FVector GetViewmodelOffset() const;

	void OnWeaponFired();

	bool bIsWalking = false;

	// Time of the last shot seen on this machine; the body animation plays the fire clip from it.
	double BodyFireTime = -100.0;
	double BodyReloadTime = -100.0;
	double BodyMeleeTime = -100.0;
	double BodyThrowTime = -100.0;
	double BodyPinPullTime = -100.0;
	EKnifeAttack BodyKnifeAttack = EKnifeAttack::None;
	bool bBodyKnifeInspecting = false;
	FTimerHandle TimerHandle_KnifeStabHit;
	const UFPSKnifeData* GetHeldKnifeData() const;
	EGrenadeThrowMode BodyThrowMode = EGrenadeThrowMode::Strong;
	bool bBodyLastGrenade = false;
	FTimerHandle TimerHandle_TPGrenadeRelease;
	FTimerHandle TimerHandle_TPGrenadeShow;
	void PlayThirdPersonGrenadeMontage(UAnimMontage* Montage);
	const UFPSGrenadeData* GetHeldGrenadeData() const;

	// Seen by other players: pin is out / the throw mode being held.
	UPROPERTY(Replicated)
	bool bRepGrenadePinPulled = false;

	UPROPERTY(Replicated)
	EGrenadeThrowMode RepGrenadeThrowMode = EGrenadeThrowMode::Strong;
	float ShakeStrength = 0.f;
	float ShakeAge = 10.f;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> WoundPatches;

	// Footsteps: running on the ground is heard by everyone nearby; walking (Shift) and crouching are silent.
	void UpdateFootsteps(float DeltaSeconds);
	UPROPERTY(Transient)
	TArray<TObjectPtr<USoundBase>> FootstepSounds;

	UPROPERTY(Transient)
	TArray<TObjectPtr<USoundBase>> MetalFootstepSounds;
	float StepDistance = 0.f;
	int32 LastStepIndex = -1;

	// Muzzle flash on the gun other players see.
	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> ThirdPersonMuzzle;
	FTimerHandle TimerHandle_ThirdPersonMuzzle;

	// Extra pieces of a multi-part gun, attached under ThirdPersonWeapon.
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> ThirdPersonParts;

	UPROPERTY(ReplicatedUsing = OnRep_PlayerDead)
	bool bPlayerDead = false;
	FRotator ViewPunch = FRotator::ZeroRotator;
	FVector GunKick = FVector::ZeroVector;
	FVector FirstPersonMeshBaseLocation = FVector::ZeroVector;

	void Move(const FInputActionValue& Value);
	void Look(const FInputActionValue& Value);
	void StartJump();
	void StopJump();
	void StartFire();
	void StopFire();
	void Reload();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Camera")
	TObjectPtr<UCameraComponent> FirstPersonCamera;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Mesh")
	TObjectPtr<USkeletalMeshComponent> FirstPersonMesh;

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UInputMappingContext> DefaultMappingContext;

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UInputAction> MoveAction;

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UInputAction> LookAction;

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UInputAction> JumpAction;

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UInputAction> FireAction;

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UInputAction> ReloadAction;

	void PlayFirstPersonAction(UAnimationAsset* Anim);
	void ReturnToIdle();

	UPROPERTY(EditDefaultsOnly, Category = "Mesh")
	TObjectPtr<UAnimationAsset> FirstPersonIdleAnim;

	UPROPERTY(EditDefaultsOnly, Category = "Mesh")
	TObjectPtr<UAnimationAsset> FirstPersonFireAnim;

	UPROPERTY(EditDefaultsOnly, Category = "Mesh")
	TObjectPtr<UAnimationAsset> FirstPersonReloadAnim;

	FTimerHandle TimerHandle_ReturnToIdle;

	UPROPERTY(EditDefaultsOnly, Category = "Mesh")
	TArray<FName> FirstPersonHiddenBones = { TEXT("neck_01") };

	// Optional mesh drawn as the first-person arms (sleeves/gloves). Must use UE mannequin bone names; empty = FirstPersonMesh's mesh.
	UPROPERTY(EditDefaultsOnly, Category = "Viewmodel")
	TObjectPtr<USkeletalMesh> ViewmodelArmsMesh;

	// Material slots of the viewmodel arms mesh to hide (torso, legs, head...), drawn with ViewmodelHiddenMaterial.
	UPROPERTY(EditDefaultsOnly, Category = "Viewmodel")
	TArray<int32> ViewmodelArmsHiddenSlots;

	UPROPERTY(EditDefaultsOnly, Category = "Viewmodel")
	TObjectPtr<UMaterialInterface> ViewmodelHiddenMaterial;

	// Visible arms: a posable copy of the animated FirstPersonMesh so the left hand can be IK'd onto the weapon.
	UPROPERTY(VisibleAnywhere, Category = "Mesh")
	TObjectPtr<UPoseableMeshComponent> ViewmodelArms;

	// First-person sleeves over the survivalist's first-person arms (follows ViewmodelArms' pose).
	UPROPERTY(Transient)
	TObjectPtr<USkeletalMeshComponent> ViewmodelSleeves;

	UPROPERTY(EditDefaultsOnly, Category = "Mesh|IK")
	FName LeftHandIKSocket = TEXT("GripPoint_002");

	// Extra offset of the left hand target in weapon-socket space, for fine tuning.
	UPROPERTY(EditDefaultsOnly, Category = "Mesh|IK")
	FVector LeftHandIKOffset = FVector::ZeroVector;

	// Slides the left hand target this far along the barrel (towards the muzzle), in cm.
	UPROPERTY(EditDefaultsOnly, Category = "Mesh|IK")
	float LeftHandForwardOnBarrel = 34.f;

	// Drops the left hand target below the barrel line so the hand wraps the handguard from underneath, in cm.
	UPROPERTY(EditDefaultsOnly, Category = "Mesh|IK")
	float LeftHandBelowBarrel = 0.5f;

	// Moves the left hand target to the camera's right, onto the gun's centre line, in cm.
	UPROPERTY(EditDefaultsOnly, Category = "Mesh|IK")
	float LeftHandRight = 8.f;

	// Extra bend per finger joint (degrees) so the left fingers close around the handguard.
	UPROPERTY(EditDefaultsOnly, Category = "Mesh|IK")
	float LeftFingerCurl = 50.f;

	// True: the left hand keeps the animation's wrist angle and finger shape and is only moved onto the gun.
	UPROPERTY(EditDefaultsOnly, Category = "Mesh|IK")
	bool bKeepAnimatedHandShape = true;

	// Camera-space nudge (X forward, Y right, Z up) for the left hand when using the animated hand shape.
	UPROPERTY(EditDefaultsOnly, Category = "Mesh|IK")
	FVector AnimatedHandOffset = FVector(0.f, 4.f, 3.f);

	// How much the left fingers point up (vs. across to the right) when wrapping the handguard.
	UPROPERTY(EditDefaultsOnly, Category = "Mesh|IK", meta = (ClampMin = "0", ClampMax = "1"))
	float LeftFingerUpBias = 0.35f;

	void PoseLeftHandGrip(const FVector& BarrelDirWorld, bool bOrientHand);
	bool bLoggedLeftHandGrip = false;

	UPROPERTY(EditDefaultsOnly, Category = "Mesh|IK")
	float LeftShoulderDrop = 32.f;

	UPROPERTY(EditDefaultsOnly, Category = "Mesh|IK")
	float LeftShoulderOut = -2.f;

	UPROPERTY(EditDefaultsOnly, Category = "Mesh|IK")
	float LeftHandIKBlendSpeed = 10.f;

	void UpdateViewmodelArms(float DeltaSeconds);
	float LeftHandIKAlpha = 1.f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon")
	FName WeaponAttachSocket = TEXT("HandGrip_R");

	// Used only when WeaponLoadout is empty.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon")
	TSubclassOf<AFPSWeapon> StarterWeaponClass;

	// Weapons in slot order: key 1 = first entry, 2 = second, 3 = third.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon")
	TArray<TSubclassOf<AFPSWeapon>> WeaponLoadout;

	// 0-based slot equipped on spawn.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon")
	int32 StartingWeaponSlot = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Weapon")
	TObjectPtr<AFPSWeapon> CurrentWeapon;

	UPROPERTY()
	TArray<TObjectPtr<AFPSWeapon>> Weapons;

	int32 CurrentSlot = INDEX_NONE;
	int32 LastSlot = INDEX_NONE;

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UInputAction> WeaponSlot1Action;

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UInputAction> WeaponSlot2Action;

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UInputAction> WeaponSlot3Action;

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UInputAction> WeaponSlot4Action;

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UInputAction> WeaponSlot5Action;

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UInputAction> WeaponSlot6Action;

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UInputAction> WeaponSlot7Action;

	// Right click: sniper scope.
	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UInputAction> ScopeAction;

	bool bScoped = false;
	int32 ZoomLevel = 0;

	// Weapon slot other players see in this character's hand.
	UPROPERTY(ReplicatedUsing = OnRep_ReplicatedSlot)
	int32 ReplicatedSlot = INDEX_NONE;

	UFUNCTION()
	void OnRep_ReplicatedSlot();

	UFUNCTION()
	void OnRep_PlayerDead();

	// Direction (and strength) of the killing hit, so every machine throws the ragdoll the same way.
	UPROPERTY(Replicated)
	FVector_NetQuantize10 DeathImpulse = FVector::ZeroVector;

	// Body goes limp and falls, the gun drops, and the owner's view moves out to watch.
	void StartRagdoll();
	void StartRagdollPhysics();
	// Team B wears the survivalist model (own skeleton, converted clips).
	void TryApplyTeamLook();
	// Random colour variant per clothing part, the same on every machine for the same player.
	void ApplyOutfitVariants(const FString& PlayerName);
	FName GetUpperChestBone() const;
	FTimerHandle TimerHandle_TeamLook;
	FTimerHandle TimerHandle_DeathRagdoll;
	bool bDeathClipPlayed = false;
	bool bRagdolled = false;

	UFUNCTION()
	void OnRep_Health(float OldHealth);

	// Third-person copy of the held gun, seen by everyone except the owner.
	UPROPERTY(VisibleAnywhere, Category = "Weapon")
	TObjectPtr<UStaticMeshComponent> ThirdPersonWeapon;

	void UpdateThirdPersonWeapon(int32 InSlot);
	void SetupLocalView();
	bool bLocalViewApplied = false;
	float ZoomFromFOV = 90.f;
	float ZoomToFOV = 90.f;
	float ZoomStartTime = -100.f;
	FRotator ScopeSway = FRotator::ZeroRotator;
	float HitMarkerTime = -100.f;
	bool bHitMarkerHead = false;
	TArray<FDamageIndicator> DamageIndicators;
	void SetZoomLevel(int32 NewLevel);
	void AimAt(const FVector& Target);
	FVector ThrowPoseLocation = FVector::ZeroVector;
	FRotator ThrowPoseRotation = FRotator::ZeroRotator;
	FVector ThrowPoseStartLocation = FVector::ZeroVector;
	FRotator ThrowPoseStartRotation = FRotator::ZeroRotator;
	int32 LastGrenadeState = -1;
	bool bGrenadeLeftArmShown = false;
	void UpdateGrenadePose(FVector& MotionLocation, FRotator& MotionRotation);
	void UpdateKnifePose(FVector& MotionLocation, FRotator& MotionRotation);
	void OnSecondaryPressed();
	void OnSecondaryReleased();
	void ToggleScope();
	void SetScoped(bool bNewScoped);

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UInputAction> LastWeaponAction;

	// Knife inspect key (optional; the "Inspect" console command works too).
	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UInputAction> InspectAction;

	UPROPERTY(EditDefaultsOnly, Category = "Input")
	TObjectPtr<UInputAction> ThirdPersonAction;

	// Third-person view camera, offset behind and to the right of the first-person camera.
	UPROPERTY(VisibleAnywhere, Category = "Camera")
	TObjectPtr<UCameraComponent> ThirdPersonCamera;

	bool bThirdPerson = false;
	void ApplyViewModeToPrimitives();

	void EquipSlot(int32 Slot);
	void EquipLastWeapon();
	void OnWeaponReloadStarted();
	UAnimationAsset* GetActiveIdleAnim() const;

	FQuat FirstPersonMeshBaseRotation = FQuat::Identity;

	UPROPERTY(EditDefaultsOnly, Category = "Health")
	float MaxHealth = 100.f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, ReplicatedUsing = OnRep_Health, Category = "Health")
	float CurrentHealth = 100.f;
};
