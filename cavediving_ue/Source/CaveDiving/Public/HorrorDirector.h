#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "HorrorDirector.generated.h"

class UPointLightComponent;

UENUM(BlueprintType)
enum class EHorrorIntensity : uint8 { Low, Medium, High, Climax };

USTRUCT(BlueprintType)
struct FHorrorBeat
{
	GENERATED_BODY()

	/** Stable id, used for cooldowns / one-shot tracking. */
	UPROPERTY(EditAnywhere) FName Id;

	/** The beat fires when the player's spine-progress (0..1) crosses this value. */
	UPROPERTY(EditAnywhere) float MinSpineU = 0.f;

	/** Or when DiveSeconds >= this (whichever comes first). 0 = ignore. */
	UPROPERTY(EditAnywhere) float MinDiveSeconds = 0.f;

	UPROPERTY(EditAnywhere) EHorrorIntensity Intensity = EHorrorIntensity::Medium;

	/** Shown on the phone HUD when the beat fires. */
	UPROPERTY(EditAnywhere) FString Label;

	/** Phone audio cue id (the iOS app picks the actual asset by id). */
	UPROPERTY(EditAnywhere) FString AudioId;

	/** Haptic pattern: tap / warn / alarm / critical. Empty = no haptic. */
	UPROPERTY(EditAnywhere) FString HapticPattern;

	/** One-shot — never re-fires. */
	UPROPERTY(EditAnywhere) bool bOneShot = true;

	UPROPERTY() bool bFired = false;
};

/**
 * Lightweight scare director: walks an authored list of FHorrorBeat entries
 * each Tick, fires those whose conditions are met, and routes their effects
 * through the existing bridge messaging stack — phone HUD label, haptic
 * pattern, audio cue. Also flickers the player's headlamp briefly during
 * climax beats so there's an in-world visual reaction even without a Niagara
 * VFX or Level Sequence asset.
 *
 * Spawned and configured by ACaveDivingGameMode at StartPlay so the beat
 * table comes pre-populated for the 5-area spine.
 */
UCLASS()
class CAVEDIVING_API AHorrorDirector : public AActor
{
	GENERATED_BODY()
public:
	AHorrorDirector();
	virtual void Tick(float DeltaSeconds) override;

	UPROPERTY(EditAnywhere, Category="Horror") TArray<FHorrorBeat> Beats;

	/** Caller updates these every Tick from the GameMode. */
	float PlayerSpineU = 0.f;
	float DiveSeconds = 0.f;

	/** Trigger one-off climax flicker on the player's headlamp via this multicast. */
	DECLARE_MULTICAST_DELEGATE(FOnClimaxBeat);
	FOnClimaxBeat OnClimaxBeat;

private:
	float SinceLastBeat = 0.f;
};
