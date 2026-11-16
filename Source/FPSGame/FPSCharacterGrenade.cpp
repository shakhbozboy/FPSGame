// Grenade half of AFPSCharacter: first-person montages (owner), RPCs, and the third-person body other players see.
#include "FPSCharacter.h"
#include "FPSLocalView.h"
#include "FPSWeapon.h"
#include "FPSGrenadeData.h"
#include "FPSGrenadeNotifies.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimInstance.h"
#include "Camera/CameraComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Kismet/GameplayStatics.h"
#include "TimerManager.h"

const UFPSGrenadeData* AFPSCharacter::GetHeldGrenadeData() const
{
	const int32 Slot = IsLocallyControlled() ? GetWeaponSlot(CurrentWeapon) : ReplicatedSlot;
	const AFPSWeapon* Weapon = Weapons.IsValidIndex(Slot) ? Weapons[Slot].Get() : nullptr;
	return Weapon && Weapon->IsThrowable() ? Weapon->GetGrenadeData() : nullptr;
}

EGrenadeThrowMode AFPSCharacter::GetGrenadeThrowMode() const
{
	if (IsLocallyControlled() && CurrentWeapon && CurrentWeapon->IsThrowable())
	{
		return CurrentWeapon->GetThrowMode();
	}
	return BodyThrowTime > BodyPinPullTime ? BodyThrowMode : RepGrenadeThrowMode;
}

bool AFPSCharacter::IsGrenadePinPulled() const
{
	if (IsLocallyControlled() && CurrentWeapon && CurrentWeapon->IsThrowable())
	{
		return CurrentWeapon->IsPinPulled();
	}
	return bRepGrenadePinPulled;
}

void AFPSCharacter::GetThrowViewPoint(FVector& OutLocation, FRotator& OutRotation) const
{
	OutLocation = FirstPersonCamera->GetComponentLocation();
	// The server has the client's control rotation; that's the "camera forward" the throw uses.
	OutRotation = Controller ? Controller->GetControlRotation() : GetBaseAimRotation();
}

void AFPSCharacter::SetThirdPersonGrenadeVisible(bool bVisible)
{
	if (ThirdPersonWeapon)
	{
		ThirdPersonWeapon->SetHiddenInGame(!bVisible, true);
	}
}

void AFPSCharacter::PlayThirdPersonGrenadeMontage(UAnimMontage* Montage)
{
	UAnimInstance* Anim = GetMesh() ? GetMesh()->GetAnimInstance() : nullptr;
	if (Anim && Montage)
	{
		Anim->Montage_Play(Montage);
	}
}

// --- Owner side (prediction): first-person montage now, tell the server.

void AFPSCharacter::OnGrenadeDraw(AFPSWeapon* Weapon)
{
	if (!IsLocallyControlled() || Weapon != CurrentWeapon)
	{
		return;
	}
	const UFPSGrenadeData* D = Weapon->GetGrenadeData();
	if (D->FirstPerson.Draw)
	{
		// Draw (~0.5 s), then the looping hold pose (ReturnToIdle picks the grenade's hold loop).
		PlayFirstPersonAction(D->FirstPerson.Draw);
	}
}

void AFPSCharacter::OnGrenadePinPullStarted(AFPSWeapon* Weapon)
{
	const UFPSGrenadeData* D = Weapon->GetGrenadeData();
	if (D->FirstPerson.PinPull)
	{
		PlayFirstPersonAction(D->FirstPerson.PinPull);
	}
	if (HasAuthority())
	{
		Server_GrenadePinPull_Implementation(GetWeaponSlot(Weapon));
	}
	else
	{
		Server_GrenadePinPull(GetWeaponSlot(Weapon));
	}
}

void AFPSCharacter::OnGrenadeThrowStarted(AFPSWeapon* Weapon, EGrenadeThrowMode Mode)
{
	const UFPSGrenadeData* D = Weapon->GetGrenadeData();
	if (UAnimMontage* Montage = D->FirstPerson.GetThrow(Mode))
	{
		PlayFirstPersonAction(Montage);
	}
	if (HasAuthority())
	{
		Server_GrenadeThrow_Implementation(GetWeaponSlot(Weapon), Mode);
	}
	else
	{
		Server_GrenadeThrow(GetWeaponSlot(Weapon), Mode);
	}
}

void AFPSCharacter::OnGrenadeCancelled(AFPSWeapon* Weapon, bool bDropLive)
{
	GetWorldTimerManager().ClearTimer(TimerHandle_ReturnToIdle);
	if (HasAuthority())
	{
		Server_GrenadeCancel_Implementation(GetWeaponSlot(Weapon), bDropLive);
	}
	else
	{
		Server_GrenadeCancel(GetWeaponSlot(Weapon), bDropLive);
	}
}

// --- Server

void AFPSCharacter::Server_GrenadePinPull_Implementation(int32 InSlot)
{
	if (!Weapons.IsValidIndex(InSlot) || !Weapons[InSlot]->IsThrowable() || bPlayerDead || InSlot != ReplicatedSlot)
	{
		return;
	}
	bRepGrenadePinPulled = true;
	Multicast_PlayPinPullMontage();
}

void AFPSCharacter::Server_GrenadeThrow_Implementation(int32 InSlot, EGrenadeThrowMode Mode)
{
	if (!Weapons.IsValidIndex(InSlot) || bPlayerDead || InSlot != ReplicatedSlot)
	{
		return;
	}
	AFPSWeapon* Weapon = Weapons[InSlot];
	if (!Weapon->IsThrowable() || !Weapon->ServerBeginThrow(Mode))
	{
		return; // Already throwing (no double projectile) or out of grenades.
	}
	RepGrenadeThrowMode = Mode;
	bRepGrenadePinPulled = false;
	const bool bLast = !Weapon->GetGrenadeData()->bInfiniteSupply && Weapon->GetServerGrenadeCount() <= 1;
	Multicast_PlayThrowMontage(Mode, bLast);
}

void AFPSCharacter::Server_GrenadeCancel_Implementation(int32 InSlot, bool bDropLive)
{
	if (!Weapons.IsValidIndex(InSlot) || !Weapons[InSlot]->IsThrowable() || bPlayerDead || InSlot != ReplicatedSlot)
	{
		return;
	}
	// Only a grenade the server saw being pinned can be dropped live.
	const bool bWasPinned = bRepGrenadePinPulled;
	bRepGrenadePinPulled = false;
	if (bDropLive && bWasPinned)
	{
		Weapons[InSlot]->ServerDropLive();
	}
	else
	{
		Weapons[InSlot]->ServerCancelThrow();
	}
}

// --- Everyone (cosmetic). The owner already played its first-person version, so it skips these.

void AFPSCharacter::Multicast_PlayPinPullMontage_Implementation()
{
	if (FPSIsLocalHuman(this))
	{
		return;
	}
	BodyPinPullTime = GetWorld()->GetTimeSeconds();
	if (const UFPSGrenadeData* D = GetHeldGrenadeData())
	{
		PlayThirdPersonGrenadeMontage(D->ThirdPerson.PinPull);
	}
}

void AFPSCharacter::Multicast_PlayThrowMontage_Implementation(EGrenadeThrowMode ThrowMode, bool bLastGrenade)
{
	if (FPSIsLocalHuman(this))
	{
		return;
	}
	BodyThrowTime = GetWorld()->GetTimeSeconds();
	BodyThrowMode = ThrowMode;
	bBodyLastGrenade = bLastGrenade;
	const int32 Slot = ReplicatedSlot;
	AFPSWeapon* Weapon = Weapons.IsValidIndex(Slot) ? Weapons[Slot].Get() : nullptr;
	if (!Weapon || !Weapon->IsThrowable())
	{
		return;
	}
	const UFPSGrenadeData* D = Weapon->GetGrenadeData();
	UAnimMontage* Montage = D->ThirdPerson.GetThrow(ThrowMode);
	PlayThirdPersonGrenadeMontage(Montage);
	// Release frame: from the montage's Notify_Release when there is one, else the same timeline the server uses.
	if (UAnimNotify_GrenadeBase::FindNotifyTime(Montage, UAnimNotify_Release::StaticClass()) < 0.f)
	{
		GetWorldTimerManager().SetTimer(TimerHandle_TPGrenadeRelease, FTimerDelegate::CreateWeakLambda(this, [this]()
		{
			HandleGrenadeNotify(EGrenadeNotify::Release, GetMesh());
		}), FMath::Max(Weapon->GetReleaseDelay(ThrowMode, false), KINDA_SMALL_NUMBER), false);
	}
	// The next grenade appears in the hand when the throw is over (unless that was the last one).
	GetWorldTimerManager().SetTimer(TimerHandle_TPGrenadeShow, FTimerDelegate::CreateWeakLambda(this, [this]()
	{
		if (!bBodyLastGrenade && !bPlayerDead && GetHeldKind() == 2)
		{
			SetThirdPersonGrenadeVisible(true);
		}
	}), FMath::Max(Weapon->GetThrowDuration(ThrowMode, false), KINDA_SMALL_NUMBER), false);
}

void AFPSCharacter::HandleGrenadeNotify(EGrenadeNotify Notify, USkeletalMeshComponent* MeshComp)
{
	if (MeshComp == FirstPersonMesh)
	{
		// The owner's arms drive the owner's state (pin sound, hiding the held grenade, knife hit feedback, recover).
		if (IsLocallyControlled() && CurrentWeapon && CurrentWeapon->IsThrowable())
		{
			CurrentWeapon->HandleFirstPersonNotify(Notify);
		}
		else if (IsLocallyControlled() && CurrentWeapon && CurrentWeapon->IsMelee())
		{
			CurrentWeapon->HandleKnifeNotify(Notify);
		}
		return;
	}
	if (MeshComp != GetMesh() || FPSIsLocalHuman(this))
	{
		return; // The owner never sees their own body's version.
	}
	switch (Notify)
	{
	case EGrenadeNotify::PinPulled:
		if (const UFPSGrenadeData* D = GetHeldGrenadeData())
		{
			if (D->PinPullSound)
			{
				UGameplayStatics::PlaySoundAtLocation(this, D->PinPullSound, GetActorLocation());
			}
		}
		break;
	case EGrenadeNotify::Release:
		// Leaves the hand on this frame; the replicated projectile appears at the same moment from the server.
		GetWorldTimerManager().ClearTimer(TimerHandle_TPGrenadeRelease);
		SetThirdPersonGrenadeVisible(false);
		break;
	default:
		break;
	}
}
