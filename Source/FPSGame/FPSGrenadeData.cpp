#include "FPSGrenadeData.h"

UFPSGrenadeData::UFPSGrenadeData()
{
	// CS2 throw strengths (675 * (0.3 + 0.7 * strength)), rounded: strong 1.0, medium 0.5, soft 0.0.
	Strong.Speed = 750.f;
	Strong.SpawnDrop = 8.f;
	Strong.ReleaseTime = 0.1f;
	Strong.RecoverTime = 0.25f;
	Strong.TotalTime = 0.75f;

	Medium.Speed = 490.f;
	Medium.SpawnDrop = 23.f;
	Medium.ReleaseTime = 0.1f;
	Medium.RecoverTime = 0.25f;
	Medium.TotalTime = 0.75f;

	Soft.Speed = 225.f;
	Soft.SpawnDrop = 38.f;
	Soft.ReleaseTime = 0.12f;
	Soft.RecoverTime = 0.28f;
	Soft.TotalTime = 0.8f;
}
