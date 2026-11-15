#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "FPSHUD.generated.h"

class UFPSWeaponHUDWidget;

UCLASS()
class FPSGAME_API AFPSHUD : public AHUD
{
	GENERATED_BODY()

public:
	virtual void BeginPlay() override;
	virtual void DrawHUD() override;

protected:
	// Weapon name, ammo / grenade count and the grenade arc (UMG). A Widget Blueprint subclass can replace the layout.
	UPROPERTY(EditDefaultsOnly, Category = "HUD")
	TSubclassOf<UFPSWeaponHUDWidget> WeaponWidgetClass;

	UPROPERTY(Transient)
	TObjectPtr<UFPSWeaponHUDWidget> WeaponWidget;

private:
	/** Black mask with a round hole and a smooth dark rim, generated once at runtime. */
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> ScopeMask;

	UTexture2D* GetScopeMask();
};
