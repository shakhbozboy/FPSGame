#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimInstanceProxy.h"
#include "FPSBodyAnimInstance.generated.h"

class UAnimSequence;

// Evaluates the body pose on the animation thread: locomotion clip (cross-faded), the rifle
// fire clip on the upper body after a shot, and a procedural crouch (hips down, feet kept planted).
USTRUCT()
struct FFPSBodyAnimProxy : public FAnimInstanceProxy
{
	GENERATED_BODY()

	FFPSBodyAnimProxy() {}
	FFPSBodyAnimProxy(UAnimInstance* InInstance) : FAnimInstanceProxy(InInstance) {}

	virtual void PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds) override;
	virtual bool Evaluate(FPoseContext& Output) override;

	const UAnimSequence* Current = nullptr;
	const UAnimSequence* Previous = nullptr;
	const UAnimSequence* Fire = nullptr;
	const UAnimSequence* Reload = nullptr;
	float ReloadTime = 0.f;
	float ReloadWeight = 0.f;
	float Kick = 0.f;
	float CurrentTime = 0.f;
	float PreviousTime = 0.f;
	float BlendAlpha = 1.f;
	float FireTime = 0.f;
	float FireWeight = 0.f;
	float Crouch = 0.f;
};

UCLASS(Transient, NotBlueprintable)
class FPSGAME_API UFPSBodyAnimInstance : public UAnimInstance
{
	GENERATED_BODY()

public:
	virtual void NativeUpdateAnimation(float DeltaSeconds) override;

	// How far the hips drop when fully crouched (cm).
	float CrouchDepth = 50.f;

protected:
	virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override { return new FFPSBodyAnimProxy(this); }

private:
	void LoadAnims();

	UPROPERTY(Transient)
	TMap<FName, TObjectPtr<UAnimSequence>> Anims;

	UPROPERTY(Transient)
	TObjectPtr<UAnimSequence> FireAnim;

	UPROPERTY(Transient)
	TObjectPtr<UAnimSequence> ReloadAnim;

	UPROPERTY(Transient)
	TObjectPtr<UAnimSequence> Current;

	UPROPERTY(Transient)
	TObjectPtr<UAnimSequence> Previous;

	float CurrentTime = 0.f;
	float PreviousTime = 0.f;
	float BlendAlpha = 1.f;
	float Crouch = 0.f;
	float FireTime = 100.f;
	double LastSeenShot = -100.0;
	float ReloadTime = 100.f;
	double LastSeenReload = -100.0;

	friend struct FFPSBodyAnimProxy;
};
