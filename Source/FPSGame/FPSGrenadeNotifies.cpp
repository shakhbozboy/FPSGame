#include "FPSGrenadeNotifies.h"
#include "FPSCharacter.h"
#include "Animation/AnimSequenceBase.h"
#include "Animation/AnimMontage.h"
#include "Components/SkeletalMeshComponent.h"

void UAnimNotify_GrenadeBase::Notify(USkeletalMeshComponent* MeshComp, UAnimSequenceBase* Animation, const FAnimNotifyEventReference& EventReference)
{
	Super::Notify(MeshComp, Animation, EventReference);
	if (AFPSCharacter* Character = MeshComp ? Cast<AFPSCharacter>(MeshComp->GetOwner()) : nullptr)
	{
		Character->HandleGrenadeNotify(Type, MeshComp);
	}
}

float UAnimNotify_GrenadeBase::FindNotifyTime(const UAnimSequenceBase* Animation, TSubclassOf<UAnimNotify_GrenadeBase> NotifyClass)
{
	if (!Animation)
	{
		return -1.f;
	}
	float Best = -1.f;
	for (const FAnimNotifyEvent& Event : Animation->Notifies)
	{
		if (Event.Notify && Event.Notify->IsA(NotifyClass))
		{
			const float Time = Event.GetTriggerTime();
			Best = Best < 0.f ? Time : FMath::Min(Best, Time);
		}
	}
	return Best;
}
