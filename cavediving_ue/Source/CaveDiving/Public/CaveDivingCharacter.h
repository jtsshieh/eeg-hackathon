#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "IMUBridgeSubsystem.h"
#include "CaveDivingCharacter.generated.h"

class UCameraComponent;
class USpotLightComponent;
class UPointLightComponent;
class USphereComponent;
class UNiagaraComponent;
class UFloatingPawnMovement;

/**
 * First-person diver. Camera yaw/pitch is driven by the fused orientation of
 * the two Arduino IMUs (via UIMUBridgeSubsystem). A "swim stroke" event from
 * either hand applies a forward impulse; water drag brings velocity back down.
 *
 * Falls back to keyboard/mouse if the bridge isn't connected so the project is
 * still playable in the editor without hardware.
 */
UCLASS()
class CAVEDIVING_API ACaveDivingCharacter : public APawn
{
	GENERATED_BODY()
public:
	ACaveDivingCharacter();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void SetupPlayerInputComponent(UInputComponent* InputComponent) override;

protected:
	UPROPERTY(VisibleAnywhere) USphereComponent*       Collision = nullptr;
	UPROPERTY(VisibleAnywhere) UCameraComponent*       Camera    = nullptr;
	UPROPERTY(VisibleAnywhere) USpotLightComponent*    Headlamp  = nullptr;
	UPROPERTY(VisibleAnywhere) UPointLightComponent*   FillLight = nullptr;

	/** Forward impulse magnitude per stroke, cm/s. Reduced from 280 so a
	 *  single peak doesn't punch the camera forward an obviously discrete
	 *  amount. The PendingThrust ramp spreads it over ~120ms anyway. */
	UPROPERTY(EditAnywhere, Category="Dive") float StrokeImpulse = 140.f;
	/** Cap how much a "magnitude=N" stroke can multiply the impulse. */
	UPROPERTY(EditAnywhere, Category="Dive") float MaxStrokeMagnitude = 1.4f;
	/** Velocity is multiplied by Drag^(60*Dt) per second — water resistance. */
	UPROPERTY(EditAnywhere, Category="Dive") float WaterDrag = 0.97f;
	/** Hard cap on swim speed cm/s. */
	UPROPERTY(EditAnywhere, Category="Dive") float MaxSpeed  = 450.f;

	// --- Buoyancy / breathing trim (spec §5) -----------------------------
	/** Vertical force per unit buoyancy, cm/s² applied along world +Z. */
	UPROPERTY(EditAnywhere, Category="Dive|Buoyancy") float BuoyancyAccel = 80.f;
	/** Per-second buoyancy delta when BreatheIn is held. */
	UPROPERTY(EditAnywhere, Category="Dive|Buoyancy") float BreatheInRate = 0.6f;
	/** Per-second buoyancy delta when BreatheOut is held. */
	UPROPERTY(EditAnywhere, Category="Dive|Buoyancy") float BreatheOutRate = 0.6f;
	/** Auto-recenter buoyancy toward 0 (neutral trim) when neither held. */
	UPROPERTY(EditAnywhere, Category="Dive|Buoyancy") float BuoyancyRecenter = 0.5f;

	void HandleStroke(EDiveHand Hand, float Magnitude);

	/** Max ms between left + right stroke peaks to count as a breaststroke. */
	UPROPERTY(EditAnywhere, Category="Dive") float BreaststrokePairMs = 350.f;
	/** Refractory between breaststroke firings. */
	UPROPERTY(EditAnywhere, Category="Dive") float BreaststrokeRefractoryMs = 600.f;

private:
	UPROPERTY() UIMUBridgeSubsystem* Bridge = nullptr;
	FVector Velocity = FVector::ZeroVector;
	FVector PendingThrust = FVector::ZeroVector;        // ramped into Velocity over a few frames
	float SmoothedYawDeg   = 0.f;
	float SmoothedPitchDeg = 0.f;

	// Per-hand stroke timing for breaststroke detection
	double LastLeftStrokeMs   = 0.0;
	double LastRightStrokeMs  = 0.0;
	float  LastLeftMagnitude  = 0.f;
	float  LastRightMagnitude = 0.f;
	double LastBreaststrokeMs = 0.0;

	// Keyboard fallback
	void MoveForward(float Axis);
	void TurnInput(float Axis);
	void LookUpInput(float Axis);
	void BreatheIn(float Axis);
	void BreatheOut(float Axis);
	void StrobeRecenter();
	void TogglePause();

	float Buoyancy = 0.f;          // -1..+1, scaled by BuoyancyAccel

	float MouseYawDeg   = 0.f;
	float MousePitchDeg = 0.f;
	UPROPERTY(EditAnywhere, Category="Dive") float MouseSensitivity = 2.0f;
};
