#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class APlayerController;

// In-game menu on Esc: resume, restart the match (host), back to the start menu, or quit.
// The match keeps running underneath (it is multiplayer); only this player's input goes to the menu.
class SFPSPauseMenu : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SFPSPauseMenu) {}
		SLATE_ARGUMENT(TWeakObjectPtr<APlayerController>, OwnerPC)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	// Opens it for this local player, or closes it if it is already open.
	static void Toggle(APlayerController* PC);
	static bool IsOpen();

	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

private:
	static void Close();
	// Restarting is the host's call (it reloads the map for everyone); players who joined see it greyed out.
	bool CanRestart() const;

	FReply OnResume();
	FReply OnRestart();
	FReply OnMainMenu();
	FReply OnQuit();

	TWeakObjectPtr<APlayerController> PC;
};
