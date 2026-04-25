#include "HorrorDirector.h"
#include "IMUBridgeSubsystem.h"
#include "Engine/GameInstance.h"
#include "Kismet/GameplayStatics.h"

AHorrorDirector::AHorrorDirector()
{
	PrimaryActorTick.bCanEverTick = true;
}

void AHorrorDirector::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	UIMUBridgeSubsystem* Bridge = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UIMUBridgeSubsystem>() : nullptr;

	SinceLastBeat += DeltaSeconds;

	for (FHorrorBeat& B : Beats)
	{
		if (B.bFired && B.bOneShot) continue;

		const bool bUTrigger = (B.MinSpineU > 0.f && PlayerSpineU >= B.MinSpineU);
		const bool bTTrigger = (B.MinDiveSeconds > 0.f && DiveSeconds >= B.MinDiveSeconds);
		if (!bUTrigger && !bTTrigger) continue;

		// Light cooldown so beats don't all fire on the same tick when the
		// player rushes through the cave.
		if (SinceLastBeat < 1.5f) continue;
		SinceLastBeat = 0.f;

		B.bFired = true;
		UE_LOG(LogTemp, Display, TEXT("[Horror] beat fired: %s (U=%.2f T=%.0fs intensity=%d)"),
			*B.Id.ToString(), PlayerSpineU, DiveSeconds, (int32)B.Intensity);

		if (Bridge)
		{
			if (!B.Label.IsEmpty())
			{
				// Reuse vitals as a "label flash" on the phone HUD.
				Bridge->SendVitals(0.5f, 0.f, 0.f, B.Label);
			}
			if (!B.HapticPattern.IsEmpty())
			{
				const float I = (B.Intensity == EHorrorIntensity::Climax) ? 1.0f
				              : (B.Intensity == EHorrorIntensity::High)   ? 0.85f
				              : (B.Intensity == EHorrorIntensity::Medium) ? 0.6f : 0.35f;
				Bridge->SendHaptic(B.HapticPattern, I);
			}
			if (!B.AudioId.IsEmpty())
			{
				const float V = (B.Intensity == EHorrorIntensity::Climax) ? 1.0f : 0.7f;
				Bridge->SendAudio(B.AudioId, false, V);
			}
		}

		if (B.Intensity == EHorrorIntensity::Climax)
		{
			OnClimaxBeat.Broadcast();
		}
	}
}
