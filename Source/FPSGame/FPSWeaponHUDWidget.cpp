#include "FPSWeaponHUDWidget.h"
#include "FPSCharacter.h"
#include "FPSWeapon.h"
#include "Blueprint/WidgetTree.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/TextBlock.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "GameFramework/PlayerController.h"

#define LOCTEXT_NAMESPACE "FPSWeaponHUD"

bool UFPSWeaponHUDWidget::Initialize()
{
	const bool bOk = Super::Initialize();
	if (bOk && WidgetTree && !WidgetTree->RootWidget)
	{
		BuildDefaultLayout(); // Plain C++ class, no designer layout.
	}
	return bOk;
}

void UFPSWeaponHUDWidget::BuildDefaultLayout()
{
	UCanvasPanel* Root = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("Root"));
	WidgetTree->RootWidget = Root;

	// One left-aligned column in the bottom-left corner, so every line shares the same left edge.
	UVerticalBox* Column = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("Column"));
	UCanvasPanelSlot* ColumnSlot = Root->AddChildToCanvas(Column);
	ColumnSlot->SetAnchors(FAnchors(0.f, 1.f));
	ColumnSlot->SetAlignment(FVector2D(0.f, 1.f));
	ColumnSlot->SetAutoSize(true);
	ColumnSlot->SetPosition(FVector2D(Margin.X, -Margin.Y));

	auto AddLine = [&](FName Name, const FLinearColor& Color) -> UTextBlock*
	{
		UTextBlock* Text = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), Name);
		Text->SetFont(FCoreStyle::GetDefaultFontStyle("Bold", FontSize));
		Text->SetColorAndOpacity(FSlateColor(Color));
		Text->SetShadowOffset(FVector2D(1.f, 1.f));
		Text->SetShadowColorAndOpacity(FLinearColor(0.f, 0.f, 0.f, 0.6f));
		Text->SetJustification(ETextJustify::Left);
		UVerticalBoxSlot* Slot = Column->AddChildToVerticalBox(Text);
		Slot->SetHorizontalAlignment(HAlign_Left);
		Slot->SetPadding(FMargin(0.f, LineGap * 0.5f));
		return Text;
	};
	// Same order as before: weapon, health, ammo.
	WeaponNameText = AddLine(TEXT("WeaponNameText"), WeaponNameColor);
	HealthText = AddLine(TEXT("HealthText"), HealthColor);
	AmmoText = AddLine(TEXT("AmmoText"), AmmoColor);
}

AFPSCharacter* UFPSWeaponHUDWidget::GetCharacter() const
{
	const APlayerController* PC = GetOwningPlayer();
	return PC ? Cast<AFPSCharacter>(PC->GetPawn()) : nullptr;
}

AFPSWeapon* UFPSWeaponHUDWidget::GetWeapon() const
{
	const AFPSCharacter* Char = GetCharacter();
	return Char ? Char->GetCurrentWeapon() : nullptr;
}

FText UFPSWeaponHUDWidget::GetWeaponName() const
{
	const AFPSWeapon* Weapon = GetWeapon();
	return Weapon ? Weapon->GetWeaponName() : FText::GetEmpty();
}

bool UFPSWeaponHUDWidget::IsHoldingThrowable() const
{
	const AFPSWeapon* Weapon = GetWeapon();
	return Weapon && Weapon->IsThrowable();
}

int32 UFPSWeaponHUDWidget::GetGrenadeCount() const
{
	const AFPSWeapon* Weapon = GetWeapon();
	return Weapon && Weapon->IsThrowable() ? Weapon->GetGrenadeCount() : 0;
}

int32 UFPSWeaponHUDWidget::GetGrenadeMaxCount() const
{
	const AFPSWeapon* Weapon = GetWeapon();
	return Weapon && Weapon->IsThrowable() ? Weapon->GetGrenadeMaxCount() : 0;
}

FText UFPSWeaponHUDWidget::GetHealthLine() const
{
	const AFPSCharacter* Char = GetCharacter();
	return Char ? FText::Format(LOCTEXT("Health", "Health: {0} / {1}"), FMath::RoundToInt(Char->GetCurrentHealth()), FMath::RoundToInt(Char->GetMaxHealth()))
		: FText::GetEmpty();
}

FText UFPSWeaponHUDWidget::GetAmmoLine() const
{
	const AFPSWeapon* Weapon = GetWeapon();
	if (!Weapon || Weapon->IsMelee())
	{
		return FText::GetEmpty();
	}
	if (Weapon->IsThrowable())
	{
		return FText::Format(LOCTEXT("Grenades", "Grenades: {0} / {1}"), Weapon->GetGrenadeCount(), Weapon->GetGrenadeMaxCount());
	}
	if (Weapon->IsReloading())
	{
		return LOCTEXT("Reloading", "Reloading...");
	}
	return FText::Format(LOCTEXT("Ammo", "Ammo: {0} / {1}"), Weapon->GetCurrentAmmo(),
		Weapon->UsesReserveAmmo() ? Weapon->GetReserveAmmo() : Weapon->GetMaxAmmo());
}

void UFPSWeaponHUDWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	if (WeaponNameText)
	{
		WeaponNameText->SetText(GetWeaponName());
	}
	if (HealthText)
	{
		HealthText->SetText(GetHealthLine());
	}
	if (AmmoText)
	{
		// Knife: no ammo line, and no empty gap left under Health.
		const FText Line = GetAmmoLine();
		AmmoText->SetText(Line);
		AmmoText->SetVisibility(Line.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
	}

	// Grenade arc, projected to the screen for NativePaint (only the owner's widget exists, so only the owner sees it).
	ArcScreenPoints.Reset();
	TArray<FVector> Arc;
	AFPSWeapon* Weapon = GetWeapon();
	APlayerController* PC = GetOwningPlayer();
	if (PC && Weapon && Weapon->IsThrowable() && Weapon->GetTrajectoryPreview(Arc))
	{
		for (int32 i = 1; i < Arc.Num(); i += FMath::Max(ArcDotStride, 1))
		{
			FVector2D Screen;
			// Viewport-relative position in widget (DPI-scaled) space.
			if (UWidgetLayoutLibrary::ProjectWorldLocationToWidgetPosition(PC, Arc[i], Screen, false))
			{
				ArcScreenPoints.Add(Screen);
			}
		}
	}
}

int32 UFPSWeaponHUDWidget::NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const int32 Layer = Super::NativePaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);
	const FSlateBrush* Brush = FCoreStyle::Get().GetBrush("WhiteBrush");
	const FVector2D Size(ArcDotSize, ArcDotSize);
	for (const FVector2D& Point : ArcScreenPoints)
	{
		FSlateDrawElement::MakeBox(OutDrawElements, Layer + 1,
			AllottedGeometry.ToPaintGeometry(Size, FSlateLayoutTransform(Point - Size * 0.5f)), Brush, ESlateDrawEffect::None, ArcColor);
	}
	return Layer + 1;
}

#undef LOCTEXT_NAMESPACE
