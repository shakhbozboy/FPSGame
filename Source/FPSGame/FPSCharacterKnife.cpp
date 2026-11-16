// Knife half of AFPSCharacter: first-person montages (owner), RPCs, third-person attack and impact FX for everyone.
#include "FPSCharacter.h"
#include "FPSLocalView.h"
#include "FPSWeapon.h"
#include "FPSKnifeData.h"
#include "FPSBloodFX.h"
#include "FPSSound.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "TimerManager.h"

const UFPSKnifeData* AFPSCharacter::GetHeldKnifeData() const
{
	const int32 Slot = IsLocallyControlled() ? GetWeaponSlot(CurrentWeapon) : ReplicatedSlot;
	const AFPSWeapon* Weapon = Weapons.IsValidIndex(Slot) ? Weapons[Slot].Get() : nullptr;
	return Weapon && Weapon->IsMelee() ? Weapon->GetKnifeData() : nullptr;
}

EKnifeAttack AFPSCharacter::GetKnifeAttackType() const
{
	if (IsLocallyControlled() && CurrentWeapon && CurrentWeapon->IsMelee())
	{
		return CurrentWeapon->GetKnifeAttack();
	}
	return BodyKnifeAttack;
}

bool AFPSCharacter::IsKnifeInspecting() const
{
	if (IsLocallyControlled() && CurrentWeapon && CurrentWeapon->IsMelee())
	{
		return CurrentWeapon->GetKnifeState() == EKnifeState::Inspect;
	}
	return bBodyKnifeInspecting;
}

// --- Owner side (prediction)

void AFPSCharacter::OnKnifeDraw(AFPSWeapon* Weapon, UAnimMontage* Montage)
{
	if (!IsLocallyControlled() || Weapon != CurrentWeapon)
	{
		return;
	}
	if (Montage)
	{
		PlayFirstPersonAction(Montage);
	}
	if (USoundBase* Sound = Weapon->GetKnifeData()->DrawSound)
	{
		FPSPlayOwnerSound2D(this, Sound);
	}
}

void AFPSCharacter::OnKnifeInspect(AFPSWeapon* Weapon, UAnimMontage* Montage, bool bStart)
{
	if (!IsLocallyControlled())
	{
		return;
	}
	if (bStart && Montage)
	{
		PlayFirstPersonAction(Montage);
	}
	else if (!bStart)
	{
		GetWorldTimerManager().ClearTimer(TimerHandle_ReturnToIdle);
		ReturnToIdle();
	}
	if (HasAuthority())
	{
		Multicast_KnifeInspect(bStart);
	}
	else
	{
		Server_KnifeInspect(bStart);
	}
}

void AFPSCharacter::OnKnifeAttackStarted(AFPSWeapon* Weapon, EKnifeAttack Attack)
{
	const UFPSKnifeData* D = Weapon->GetKnifeData();
	const FKnifeAttackTuning& Tuning = D->GetTuning(Attack);
	GetWorldTimerManager().ClearTimer(TimerHandle_KnifeStabHit);
	if (Attack == EKnifeAttack::Stab && D->FirstPerson.StabWindup)
	{
		// Wind-up first, then the thrust montage (which carries Notify_HitCheck / Notify_Recover).
		PlayFirstPersonAction(D->FirstPerson.StabWindup);
		if (UAnimMontage* HitMontage = D->FirstPerson.StabHit)
		{
			TWeakObjectPtr<AFPSWeapon> WeakWeapon(Weapon);
			GetWorldTimerManager().SetTimer(TimerHandle_KnifeStabHit, FTimerDelegate::CreateWeakLambda(this, [this, WeakWeapon, HitMontage]()
			{
				if (WeakWeapon.IsValid() && WeakWeapon.Get() == CurrentWeapon)
				{
					PlayFirstPersonAction(HitMontage);
				}
			}), FMath::Max(Weapon->GetKnifeWindup(Attack, true), KINDA_SMALL_NUMBER), false);
		}
	}
	else if (UAnimMontage* Montage = D->FirstPerson.GetAttack(Attack))
	{
		PlayFirstPersonAction(Montage);
	}
	if (D->WhooshSound)
	{
		FPSPlayOwnerSound2D(this, D->WhooshSound);
	}
	AddViewPunch(Tuning.SwingKick);
	if (Tuning.LungeImpulse > 0.f && GetCharacterMovement()->IsMovingOnGround())
	{
		// Small forward step on the heavy stab.
		GetCharacterMovement()->AddImpulse(GetActorForwardVector() * Tuning.LungeImpulse, true);
	}
	if (HasAuthority())
	{
		Server_KnifeAttack_Implementation(GetWeaponSlot(Weapon), Attack);
	}
	else
	{
		Server_KnifeAttack(GetWeaponSlot(Weapon), Attack);
	}
}

// --- Server

void AFPSCharacter::Server_KnifeAttack_Implementation(int32 InSlot, EKnifeAttack Attack)
{
	if (!Weapons.IsValidIndex(InSlot) || bPlayerDead || InSlot != ReplicatedSlot || !Weapons[InSlot]->IsMelee())
	{
		return;
	}
	if (Weapons[InSlot]->ServerBeginKnifeAttack(Attack))
	{
		Multicast_PlayKnifeAttack(Attack);
	}
}

void AFPSCharacter::Server_KnifeInspect_Implementation(bool bStart)
{
	if (bPlayerDead || GetHeldKind() != 1)
	{
		return;
	}
	Multicast_KnifeInspect(bStart);
}

// --- Everyone (cosmetic)

void AFPSCharacter::Multicast_PlayKnifeAttack_Implementation(EKnifeAttack AttackType)
{
	if (FPSIsLocalHuman(this))
	{
		return; // The owner already played the first-person version.
	}
	BodyKnifeAttack = AttackType;
	bBodyKnifeInspecting = false;
	BodyMeleeTime = GetWorld()->GetTimeSeconds();
	const UFPSKnifeData* D = GetHeldKnifeData();
	UAnimInstance* Anim = GetMesh() ? GetMesh()->GetAnimInstance() : nullptr;
	if (!D || !Anim)
	{
		return;
	}
	if (D->WhooshSound)
	{
		UGameplayStatics::PlaySoundAtLocation(this, D->WhooshSound, GetActorLocation(), FRotator::ZeroRotator, 1.f, 1.f, 0.f,
			FPSGetAttenuation(D->SoundInnerRadius, D->SoundFalloff));
	}
	GetWorldTimerManager().ClearTimer(TimerHandle_KnifeStabHit);
	if (AttackType == EKnifeAttack::Stab && D->ThirdPerson.StabWindup)
	{
		Anim->Montage_Play(D->ThirdPerson.StabWindup);
		if (UAnimMontage* HitMontage = D->ThirdPerson.StabHit)
		{
			GetWorldTimerManager().SetTimer(TimerHandle_KnifeStabHit, FTimerDelegate::CreateWeakLambda(this, [this, HitMontage]()
			{
				if (UAnimInstance* A = GetMesh()->GetAnimInstance()) { A->Montage_Play(HitMontage); }
			}), FMath::Max(D->ThirdPerson.StabWindup->GetPlayLength(), KINDA_SMALL_NUMBER), false);
		}
	}
	else if (UAnimMontage* Montage = D->ThirdPerson.GetAttack(AttackType))
	{
		Anim->Montage_Play(Montage);
	}
}

void AFPSCharacter::Multicast_KnifeInspect_Implementation(bool bStart)
{
	if (FPSIsLocalHuman(this))
	{
		return;
	}
	bBodyKnifeInspecting = bStart;
	const UFPSKnifeData* D = GetHeldKnifeData();
	UAnimInstance* Anim = GetMesh() ? GetMesh()->GetAnimInstance() : nullptr;
	if (D && Anim && bStart && D->ThirdPerson.Inspect.Num() > 0)
	{
		Anim->Montage_Play(D->ThirdPerson.Inspect[FMath::RandHelper(D->ThirdPerson.Inspect.Num())]);
	}
	else if (Anim && !bStart && D)
	{
		for (const TObjectPtr<UAnimMontage>& Montage : D->ThirdPerson.Inspect)
		{
			Anim->Montage_Stop(0.15f, Montage);
		}
	}
}

void AFPSCharacter::Multicast_KnifeImpact_Implementation(FVector_NetQuantize Point, FVector_NetQuantizeNormal Normal, FVector_NetQuantizeNormal Direction,
	uint8 Surface, bool bFlesh, AActor* HitActor)
{
	const UFPSKnifeData* D = GetHeldKnifeData();
	if (!D)
	{
		D = GetDefault<UFPSKnifeData>();
	}
	USoundBase* Sound = nullptr;
	if (bFlesh)
	{
		FHitResult Hit;
		Hit.ImpactPoint = Hit.Location = Point;
		Hit.ImpactNormal = Hit.Normal = Normal;
		Hit.HitObjectHandle = FActorInstanceHandle(HitActor);
		AFPSBloodFX::SpawnBloodHit(GetWorld(), Hit, Direction);
		Sound = D->FleshHitSound;
	}
	else
	{
		const TEnumAsByte<EPhysicalSurface> Type((EPhysicalSurface)Surface);
		const TObjectPtr<USoundBase>* FoundSound = D->SurfaceSounds.Find(Type);
		Sound = FoundSound ? FoundSound->Get() : D->SurfaceHitSound.Get();
		const TObjectPtr<UMaterialInterface>* FoundDecal = D->SurfaceDecals.Find(Type);
		if (UMaterialInterface* Decal = FoundDecal ? FoundDecal->Get() : D->SurfaceDecal.Get())
		{
			FRotator Rotation = (-FVector(Normal)).Rotation();
			Rotation.Roll = FMath::FRandRange(0.f, 360.f);
			UGameplayStatics::SpawnDecalAtLocation(this, Decal, D->SurfaceDecalSize, Point, Rotation, D->SurfaceDecalLifetime);
		}
	}
	if (Sound)
	{
		UGameplayStatics::PlaySoundAtLocation(this, Sound, Point, FRotator::ZeroRotator, 1.f, 1.f, 0.f,
			FPSGetAttenuation(D->SoundInnerRadius, D->SoundFalloff));
	}
}
