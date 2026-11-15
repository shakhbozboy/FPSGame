#include "FPSKnifeData.h"

UFPSKnifeData::UFPSKnifeData()
{
	// Light slash: fast ~0.4 s cycle.
	Slash.FrontDamage = 40.f;
	Slash.BackDamage = 55.f;
	Slash.Range = 70.f;
	Slash.Radius = 12.f;
	Slash.SwingKick = FRotator(0.6f, 0.f, 0.f);
	Slash.HitKick = FRotator(1.4f, 0.f, 0.f);
	Slash.LungeImpulse = 0.f;
	Slash.HitTime = 0.12f;
	Slash.RecoverTime = 0.4f;
	Slash.TotalTime = 0.5f;

	// Heavy stab: wind-up, thrust, ~1.0 s cycle; a backstab kills outright.
	Stab.FrontDamage = 65.f;
	Stab.BackDamage = 180.f;
	Stab.Range = 65.f;
	Stab.Radius = 12.f;
	Stab.SwingKick = FRotator(0.9f, 0.f, 0.f);
	Stab.HitKick = FRotator(2.5f, 0.f, 0.f);
	Stab.LungeImpulse = 100.f;
	Stab.HitTime = 0.1f;
	Stab.RecoverTime = 0.65f;
	Stab.TotalTime = 0.75f;
}
