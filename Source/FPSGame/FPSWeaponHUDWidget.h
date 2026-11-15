#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "FPSWeaponHUDWidget.generated.h"

class UTextBlock;
class AFPSCharacter;
class AFPSWeapon;

// Bottom-left HUD block (weapon name, health, ammo / reload / grenade count) and the grenade trajectory arc.
// Works as plain C++ (builds a default bottom-left layout), or as the parent of a Widget Blueprint:
// name its text blocks WeaponNameText / HealthText / AmmoText and they are filled in; anything missing is skipped.
UCLASS(Blueprintable)
class FPSGAME_API UFPSWeaponHUDWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	virtual bool Initialize() override;

	// Values a Widget Blueprint can bind to directly.
	UFUNCTION(BlueprintPure, Category = "Weapon HUD")
	FText GetWeaponName() const;

	// "Ammo: 25 / 90", "Reloading...", "Grenades: 1 / 1", or empty (knife).
	UFUNCTION(BlueprintPure, Category = "Weapon HUD")
	FText GetAmmoLine() const;

	UFUNCTION(BlueprintPure, Category = "Weapon HUD")
	FText GetHealthLine() const;

	UFUNCTION(BlueprintPure, Category = "Weapon HUD")
	bool IsHoldingThrowable() const;

	UFUNCTION(BlueprintPure, Category = "Weapon HUD")
	int32 GetGrenadeCount() const;

	UFUNCTION(BlueprintPure, Category = "Weapon HUD")
	int32 GetGrenadeMaxCount() const;

protected:
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	virtual int32 NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> WeaponNameText;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> AmmoText;

	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UTextBlock> HealthText;

	// Default layout (used when there is no Widget Blueprint design).
	UPROPERTY(EditDefaultsOnly, Category = "Weapon HUD|Style")
	int32 FontSize = 20;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon HUD|Style")
	FLinearColor WeaponNameColor = FLinearColor::White;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon HUD|Style")
	FLinearColor AmmoColor = FLinearColor::Yellow;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon HUD|Style")
	FLinearColor HealthColor = FLinearColor::Green;

	// Distance from the bottom-left corner of the screen (UI units).
	UPROPERTY(EditDefaultsOnly, Category = "Weapon HUD|Style")
	FVector2D Margin = FVector2D(40.f, 30.f);

	// Gap between lines (UI units).
	UPROPERTY(EditDefaultsOnly, Category = "Weapon HUD|Style")
	float LineGap = 4.f;

	// Grenade arc: every Nth predicted point is drawn as a dot of this size.
	UPROPERTY(EditDefaultsOnly, Category = "Weapon HUD|Trajectory")
	int32 ArcDotStride = 2;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon HUD|Trajectory")
	float ArcDotSize = 4.f;

	UPROPERTY(EditDefaultsOnly, Category = "Weapon HUD|Trajectory")
	FLinearColor ArcColor = FLinearColor(1.f, 1.f, 1.f, 0.8f);

private:
	AFPSCharacter* GetCharacter() const;
	AFPSWeapon* GetWeapon() const;
	void BuildDefaultLayout();
	// Screen points of the arc this frame (viewport pixels).
	TArray<FVector2D> ArcScreenPoints;
};
