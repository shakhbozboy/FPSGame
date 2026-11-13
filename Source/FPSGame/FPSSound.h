#pragma once

#include "CoreMinimal.h"
#include "Sound/SoundAttenuation.h"

// Shared distance fall-off settings for sounds other players make (steps, shots, reloads).
// Full volume inside InnerRadius, fading to silence over FalloffDistance beyond it.
inline USoundAttenuation* FPSGetAttenuation(float InnerRadius, float FalloffDistance)
{
	static TMap<FIntPoint, TObjectPtr<USoundAttenuation>> Cache;
	const FIntPoint Key(FMath::RoundToInt(InnerRadius), FMath::RoundToInt(FalloffDistance));
	if (TObjectPtr<USoundAttenuation>* Found = Cache.Find(Key))
	{
		return *Found;
	}
	USoundAttenuation* Att = NewObject<USoundAttenuation>(GetTransientPackage());
	Att->AddToRoot();
	Att->Attenuation.bAttenuate = true;
	Att->Attenuation.bSpatialize = true;
	Att->Attenuation.AttenuationShape = EAttenuationShape::Sphere;
	Att->Attenuation.AttenuationShapeExtents = FVector(InnerRadius, 0.f, 0.f);
	Att->Attenuation.FalloffDistance = FalloffDistance;
	Cache.Add(Key, Att);
	return Att;
}
