#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "CaveDivingGameMode.generated.h"

class ACaveTunnelGenerator;

UENUM(BlueprintType)
enum class EDiveResult : uint8
{
	Diving,
	Escaped,
	Drowned,
};

UCLASS()
class CAVEDIVING_API ACaveDivingGameMode : public AGameModeBase
{
	GENERATED_BODY()
public:
	ACaveDivingGameMode();

	virtual void StartPlay() override;
	virtual void Tick(float DeltaSeconds) override;

	UFUNCTION(BlueprintCallable, Category="Dive")
	void NotifyEscaped();

	/** Player overlapped Vahl's body / picked up the slate. Without this the
	 *  exit trigger does NOT count as escape — first you have to recover. */
	UFUNCTION(BlueprintCallable, Category="Dive")
	void NotifySlateRecovered();

	/** Player smacked a wall; intensity 0..1. Triggers haptic + suit-impact label. */
	UFUNCTION(BlueprintCallable, Category="Dive")
	void NotifyWallImpact(float ImpactIntensity);

	UFUNCTION(BlueprintCallable, Category="Dive") bool IsSlateRecovered() const { return bSlateRecovered; }

	/** Add seconds back to the oxygen tank (capped at MaxOxygen). Called by air pockets. */
	UFUNCTION(BlueprintCallable, Category="Dive")
	void RefillOxygen(float Seconds);

	/** World-space location of the current objective: Vahl's body before
	 *  recovery, the exit chamber after. Used by the HUD compass arrow. */
	UFUNCTION(BlueprintCallable, Category="Dive")
	bool GetObjectiveLocation(FVector& OutLoc, FString& OutLabel) const;

	UFUNCTION(BlueprintCallable, Category="Dive") float GetOxygenFraction() const { return Oxygen / FMath::Max(MaxOxygen, 1.f); }
	UFUNCTION(BlueprintCallable, Category="Dive") float GetOxygenSeconds() const { return Oxygen; }
	UFUNCTION(BlueprintCallable, Category="Dive") EDiveResult GetResult() const { return Result; }
	UFUNCTION(BlueprintCallable, Category="Dive") float GetDepthMeters() const;

protected:
	UPROPERTY(EditAnywhere, Category="World") int32 CaveSeed = 1337;
	/** Player spawn offset from cave-entry point along the spine forward direction. */
	UPROPERTY(EditAnywhere, Category="World") float SpawnInsetCm = 200.f;

	/** Total oxygen tank in seconds. ~6 minutes is realistic for a single AL80 at this depth. */
	UPROPERTY(EditAnywhere, Category="Dive") float MaxOxygen = 360.f;

	/** Number of ambient bioluminescent point lights along the tunnel. */
	UPROPERTY(EditAnywhere, Category="World") int32 AmbientLightCount = 22;

	void SpawnEnvironment();

private:
	UPROPERTY() ACaveTunnelGenerator*   Tunnel    = nullptr;
	UPROPERTY() class AHorrorDirector*  Horror    = nullptr;
	UPROPERTY() class APostProcessVolume* GlobalPP = nullptr;
	float Oxygen = 360.f;
	float DiveSeconds = 0.f;
	EDiveResult Result = EDiveResult::Diving;
	bool bSlateRecovered = false;

	float ComputePlayerSpineU() const;

	// Vitals push throttle
	float VitalsAccum = 0.f;
	// Low-air alarm cadence
	float AlarmAccum = 0.f;
	// Suit-impact debounce
	float ImpactCooldown = 0.f;
	// Last label sent so we don't spam identical strings
	FString LastLabelSent;
};
