#include "FPSBotSettings.h"

UFPSBotSettings::UFPSBotSettings()
{
	// Easy: slow, inaccurate, only notices gunfire, stands in the open.
	Easy.SightRange = 2500.f;
	Easy.FieldOfView = 90.f;
	Easy.HearingRange = 2000.f;
	Easy.bHearsQuietSounds = false;
	Easy.MemorySeconds = 3.f;
	Easy.ReactionTime = 0.9f;
	Easy.InitialAimError = 9.f;
	Easy.SettledAimError = 4.f;
	Easy.AimSettleTime = 1.2f;
	Easy.TurnSpeed = 160.f;
	Easy.FireTolerance = 6.f;
	Easy.HeadshotChance = 0.f;
	Easy.BurstLength = 0.6f;
	Easy.BurstPause = 0.6f;
	Easy.SprayDistance = 1500.f;
	Easy.ThinkInterval = 0.35f;
	Easy.bStrafes = false;
	Easy.bStopsToShoot = false;
	Easy.CrouchChance = 0.f;
	Easy.RetreatHealth = 0.f;
	Easy.bUsesCover = false;
	Easy.GrenadeChance = 0.f;
	Easy.KnifeDistance = 0.f;
	Easy.bSwitchesToPistol = false;
	Easy.bSneaks = false;
	Easy.FlankChance = 0.f;
	Easy.bHelpsTeammates = false;

	// Medium: reasonable aim, hears footsteps, takes cover when hurt.
	Medium.SightRange = 3500.f;
	Medium.FieldOfView = 100.f;
	Medium.HearingRange = 3000.f;
	Medium.bHearsQuietSounds = true;
	Medium.MemorySeconds = 5.f;
	Medium.ReactionTime = 0.55f;
	Medium.InitialAimError = 5.5f;
	Medium.SettledAimError = 2.2f;
	Medium.AimSettleTime = 0.9f;
	Medium.TurnSpeed = 280.f;
	Medium.FireTolerance = 4.f;
	Medium.HeadshotChance = 0.1f;
	Medium.BurstLength = 0.4f;
	Medium.BurstPause = 0.4f;
	Medium.SprayDistance = 900.f;
	Medium.ThinkInterval = 0.22f;
	Medium.bStrafes = true;
	Medium.bStopsToShoot = false;
	Medium.CrouchChance = 0.1f;
	Medium.RetreatHealth = 30.f;
	Medium.bUsesCover = true;
	Medium.GrenadeChance = 0.2f;
	Medium.KnifeDistance = 150.f;
	Medium.bSwitchesToPistol = false;
	Medium.bSneaks = false;
	Medium.FlankChance = 0.1f;
	Medium.bHelpsTeammates = true;

	// Hard: quick and accurate, stops to shoot, sneaks, flanks, uses grenades.
	Hard.SightRange = 5000.f;
	Hard.FieldOfView = 110.f;
	Hard.HearingRange = 4000.f;
	Hard.bHearsQuietSounds = true;
	Hard.MemorySeconds = 7.f;
	Hard.ReactionTime = 0.3f;
	Hard.InitialAimError = 3.f;
	Hard.SettledAimError = 1.f;
	Hard.AimSettleTime = 0.5f;
	Hard.TurnSpeed = 480.f;
	Hard.FireTolerance = 2.5f;
	Hard.HeadshotChance = 0.3f;
	Hard.BurstLength = 0.3f;
	Hard.BurstPause = 0.25f;
	Hard.SprayDistance = 700.f;
	Hard.ThinkInterval = 0.12f;
	Hard.bStrafes = true;
	Hard.bStopsToShoot = true;
	Hard.CrouchChance = 0.3f;
	Hard.RetreatHealth = 40.f;
	Hard.bUsesCover = true;
	Hard.GrenadeChance = 0.5f;
	Hard.KnifeDistance = 170.f;
	Hard.bSwitchesToPistol = true;
	Hard.bSneaks = true;
	Hard.FlankChance = 0.3f;
	Hard.bHelpsTeammates = true;

	// Expert: near-instant reactions, tight aim, headshots, counter-strafes, flanks often.
	Expert.SightRange = 7000.f;
	Expert.FieldOfView = 120.f;
	Expert.HearingRange = 5000.f;
	Expert.bHearsQuietSounds = true;
	Expert.MemorySeconds = 9.f;
	Expert.ReactionTime = 0.16f;
	Expert.InitialAimError = 1.6f;
	Expert.SettledAimError = 0.4f;
	Expert.AimSettleTime = 0.25f;
	Expert.TurnSpeed = 800.f;
	Expert.FireTolerance = 1.5f;
	Expert.HeadshotChance = 0.55f;
	Expert.BurstLength = 0.22f;
	Expert.BurstPause = 0.18f;
	Expert.SprayDistance = 600.f;
	Expert.ThinkInterval = 0.08f;
	Expert.bStrafes = true;
	Expert.bStopsToShoot = true;
	Expert.CrouchChance = 0.4f;
	Expert.RetreatHealth = 50.f;
	Expert.bUsesCover = true;
	Expert.GrenadeChance = 0.8f;
	Expert.KnifeDistance = 180.f;
	Expert.bSwitchesToPistol = true;
	Expert.bSneaks = true;
	Expert.FlankChance = 0.5f;
	Expert.bHelpsTeammates = true;

	Names = { TEXT("Alpha"), TEXT("Bravo"), TEXT("Charlie"), TEXT("Delta"), TEXT("Echo"), TEXT("Foxtrot"), TEXT("Golf"),
		TEXT("Hotel"), TEXT("India"), TEXT("Juliet"), TEXT("Kilo"), TEXT("Lima"), TEXT("Mike"), TEXT("November") };
}
