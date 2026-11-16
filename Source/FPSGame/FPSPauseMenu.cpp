#include "FPSPauseMenu.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	TSharedPtr<SFPSPauseMenu> GPauseMenu;
	TWeakObjectPtr<APlayerController> GPauseOwner;

	// Same look as the start menu.
	const FLinearColor PanelColor(0.02f, 0.025f, 0.03f, 0.92f);
	const FName MenuMap(TEXT("/Game/Maps/MenuMap"));

	FSlateFontInfo Font(int32 Size, bool bBold = false)
	{
		return FCoreStyle::GetDefaultFontStyle(bBold ? "Bold" : "Regular", Size);
	}
}

bool SFPSPauseMenu::IsOpen()
{
	return GPauseMenu.IsValid();
}

void SFPSPauseMenu::Toggle(APlayerController* InPC)
{
	if (GPauseMenu.IsValid())
	{
		Close();
		return;
	}
	if (!InPC || !InPC->IsLocalController() || !GEngine || !GEngine->GameViewport)
	{
		return;
	}
	GPauseOwner = InPC;
	GPauseMenu = SNew(SFPSPauseMenu).OwnerPC(InPC);
	GEngine->GameViewport->AddViewportWidgetContent(GPauseMenu.ToSharedRef(), 200);

	// Mouse to the menu; the character gets no input (no turning or shooting) until it closes.
	FInputModeUIOnly Mode;
	Mode.SetWidgetToFocus(GPauseMenu);
	Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	InPC->SetInputMode(Mode);
	InPC->bShowMouseCursor = true;
	InPC->FlushPressedKeys(); // a trigger held when Esc was pressed must not keep firing
}

void SFPSPauseMenu::Close()
{
	if (GEngine && GEngine->GameViewport && GPauseMenu.IsValid())
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(GPauseMenu.ToSharedRef());
	}
	if (APlayerController* P = GPauseOwner.Get())
	{
		P->SetInputMode(FInputModeGameOnly());
		P->bShowMouseCursor = false;
	}
	GPauseMenu.Reset();
	GPauseOwner.Reset();
}

FReply SFPSPauseMenu::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (InKeyEvent.GetKey() == EKeys::Escape)
	{
		Close(); // Esc again goes back to the game
		return FReply::Handled();
	}
	return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
}

bool SFPSPauseMenu::CanRestart() const
{
	const APlayerController* P = PC.Get();
	const UWorld* World = P ? P->GetWorld() : nullptr;
	return World && World->GetAuthGameMode() != nullptr;
}

void SFPSPauseMenu::Construct(const FArguments& InArgs)
{
	PC = InArgs._OwnerPC;

	auto MakeButton = [](const FText& Label, FOnClicked OnClicked)
	{
		return SNew(SButton)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.ContentPadding(FMargin(18.f, 10.f))
			.OnClicked(OnClicked)
			[
				SNew(STextBlock).Text(Label).Font(Font(16, true))
			];
	};

	ChildSlot
	[
		SNew(SOverlay)
		+ SOverlay::Slot()
		[
			SNew(SBorder)
			.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
			.BorderBackgroundColor(FLinearColor(0.f, 0.f, 0.f, 0.45f))
		]
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
		[
			SNew(SBox).WidthOverride(360.f)
			[
				SNew(SBorder)
				.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
				.BorderBackgroundColor(PanelColor)
				.Padding(28.f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0, 0, 0, 18)
					[
						SNew(STextBlock).Text(FText::FromString(TEXT("MENU"))).Font(Font(28, true))
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
					[
						MakeButton(FText::FromString(TEXT("Resume")), FOnClicked::CreateSP(this, &SFPSPauseMenu::OnResume))
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
					[
						SNew(SBox)
						.ToolTipText_Lambda([this]() { return FText::FromString(CanRestart()
							? TEXT("Start the match again with the same bots and settings")
							: TEXT("Only the host can restart the match")); })
						[
							SNew(SButton)
							.HAlign(HAlign_Center)
							.VAlign(VAlign_Center)
							.ContentPadding(FMargin(18.f, 10.f))
							.IsEnabled_Lambda([this]() { return CanRestart(); })
							.OnClicked(FOnClicked::CreateSP(this, &SFPSPauseMenu::OnRestart))
							[
								SNew(STextBlock).Text(FText::FromString(TEXT("Restart match"))).Font(Font(16, true))
							]
						]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
					[
						SNew(SBox)
						.ToolTipText(FText::FromString(TEXT("Leave this match and pick new teams, bots and skill")))
						[
							MakeButton(FText::FromString(TEXT("Main menu")), FOnClicked::CreateSP(this, &SFPSPauseMenu::OnMainMenu))
						]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 14)
					[
						MakeButton(FText::FromString(TEXT("Quit")), FOnClicked::CreateSP(this, &SFPSPauseMenu::OnQuit))
					]
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
					[
						SNew(STextBlock).Text(FText::FromString(TEXT("Esc to resume"))).Font(Font(11)).ColorAndOpacity(FLinearColor(0.6f, 0.6f, 0.6f))
					]
				]
			]
		]
	];
}

FReply SFPSPauseMenu::OnResume()
{
	Close();
	return FReply::Handled();
}

FReply SFPSPauseMenu::OnRestart()
{
	APlayerController* P = PC.Get();
	UWorld* World = P ? P->GetWorld() : nullptr;
	AGameModeBase* GameMode = World ? World->GetAuthGameMode() : nullptr;
	if (!GameMode)
	{
		return FReply::Handled();
	}
	Close();
	UE_LOG(LogTemp, Warning, TEXT("[MENU] restart match %s"), *World->URL.ToString());
	// Reloads the same map with the same URL options (listen, bots, skill); joined players travel along.
	World->ServerTravel(TEXT("?Restart"), false);
	return FReply::Handled();
}

FReply SFPSPauseMenu::OnMainMenu()
{
	APlayerController* P = PC.Get();
	if (!P)
	{
		return FReply::Handled();
	}
	Close();
	UE_LOG(LogTemp, Warning, TEXT("[MENU] leaving the match for the start menu"));
	// Standalone again: hosting stops (players who joined are disconnected), the start menu opens.
	UGameplayStatics::OpenLevel(P, MenuMap, true);
	return FReply::Handled();
}

FReply SFPSPauseMenu::OnQuit()
{
	if (APlayerController* P = PC.Get())
	{
		UKismetSystemLibrary::QuitGame(P, P, EQuitPreference::Quit, false);
	}
	return FReply::Handled();
}
