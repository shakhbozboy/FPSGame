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

	// Held Tab: the scoreboard.
	bool bShowScoreboard = false;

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

	// Rounds and clock at the top, round / match result banner, and the Tab scoreboard.
	void DrawMatchInfo(const class AFPSGameState* GS, const class AFPSPlayerState* MyPS);
	void DrawScoreboard(const class AFPSGameState* GS, const class AFPSPlayerState* MyPS);
	// Text centred on X, with a dark shadow.
	void DrawCentered(const FString& Text, const FLinearColor& Color, float X, float Y, float Scale);
};
