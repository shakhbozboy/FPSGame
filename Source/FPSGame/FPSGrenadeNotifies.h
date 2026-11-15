#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimNotifies/AnimNotify.h"
#include "FPSGrenadeNotifies.generated.h"

class UAnimSequenceBase;

UENUM()
enum class EGrenadeNotify : uint8
{
	PinPulled,
	Release,
	Recover,
	HitCheck
};

// Weapon montage notifies (grenade and knife). Base: forwards the event to the owning AFPSCharacter, which knows whether this mesh is the
// first-person arms (drives the owner's state) or the third-person body (cosmetic only).
UCLASS(Abstract)
class FPSGAME_API UAnimNotify_GrenadeBase : public UAnimNotify
{
	GENERATED_BODY()

public:
	virtual void Notify(USkeletalMeshComponent* MeshComp, UAnimSequenceBase* Animation, const FAnimNotifyEventReference& EventReference) override;

	// Seconds from the montage start at which the first notify of this class fires; < 0 if it has none.
	static float FindNotifyTime(const UAnimSequenceBase* Animation, TSubclassOf<UAnimNotify_GrenadeBase> NotifyClass);

protected:
	EGrenadeNotify Type = EGrenadeNotify::Release;
};

// Pin comes out: pin sound, pin removed from the mesh.
UCLASS(meta = (DisplayName = "Notify_PinPulled"))
class FPSGAME_API UAnimNotify_PinPulled : public UAnimNotify_GrenadeBase
{
	GENERATED_BODY()
public:
	UAnimNotify_PinPulled() { Type = EGrenadeNotify::PinPulled; }
	virtual FString GetNotifyName_Implementation() const override { return TEXT("Notify_PinPulled"); }
};

// The exact frame the grenade leaves the hand: the server spawns the projectile here, the held mesh hides.
UCLASS(meta = (DisplayName = "Notify_Release"))
class FPSGAME_API UAnimNotify_Release : public UAnimNotify_GrenadeBase
{
	GENERATED_BODY()
public:
	UAnimNotify_Release() { Type = EGrenadeNotify::Release; }
	virtual FString GetNotifyName_Implementation() const override { return TEXT("Notify_Release"); }
};

// Knife: the exact frame of the damaging sweep (done by the server).
UCLASS(meta = (DisplayName = "Notify_HitCheck"))
class FPSGAME_API UAnimNotify_HitCheck : public UAnimNotify_GrenadeBase
{
	GENERATED_BODY()
public:
	UAnimNotify_HitCheck() { Type = EGrenadeNotify::HitCheck; }
	virtual FString GetNotifyName_Implementation() const override { return TEXT("Notify_HitCheck"); }
};

// From here the next action is allowed (grenade throws and knife attacks).
UCLASS(meta = (DisplayName = "Notify_Recover"))
class FPSGAME_API UAnimNotify_Recover : public UAnimNotify_GrenadeBase
{
	GENERATED_BODY()
public:
	UAnimNotify_Recover() { Type = EGrenadeNotify::Recover; }
	virtual FString GetNotifyName_Implementation() const override { return TEXT("Notify_Recover"); }
};
