#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "IWebSocket.h"
#include "IMUBridgeSubsystem.generated.h"

UENUM(BlueprintType)
enum class EDiveHand : uint8
{
	Left  UMETA(DisplayName="Left"),
	Right UMETA(DisplayName="Right"),
};

USTRUCT(BlueprintType)
struct FIMUSample
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly) FVector Accel = FVector::ZeroVector;     // g
	UPROPERTY(BlueprintReadOnly) FVector Gyro  = FVector::ZeroVector;     // deg/s
	UPROPERTY(BlueprintReadOnly) double  TimestampMs = 0.0;
	UPROPERTY(BlueprintReadOnly) bool    bValid = false;
};

USTRUCT(BlueprintType)
struct FHandState
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly) FIMUSample Sample;
	UPROPERTY(BlueprintReadOnly) FQuat       Orientation = FQuat::Identity;  // Madgwick output, body->world
	UPROPERTY(BlueprintReadOnly) FVector     GyroBias = FVector::ZeroVector; // deg/s, calibrated at start
	UPROPERTY(BlueprintReadOnly) bool        bConnected = false;
	UPROPERTY(BlueprintReadOnly) double      LastSeenMs = 0.0;

	// Stroke detection state
	double LastStrokeMs = 0.0;
	float  AccelHighPass = 0.f;   // |linear accel| smoothed
	float  GravityLPF[3] = {0,0,1};
};

DECLARE_MULTICAST_DELEGATE_TwoParams(FOnSwimStroke, EDiveHand /*hand*/, float /*magnitude*/);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnConnectionChanged, bool /*allHandsConnected*/);

/**
 * Long-lived subsystem that owns the WebSocket to the Node bridge,
 * decodes per-hand IMU samples, runs a Madgwick filter for orientation,
 * and emits high-level events (swim stroke).
 *
 * Read access from the Pawn each Tick via GetHand(EDiveHand) /
 * GetFusedYaw() / OnSwimStroke delegate.
 */
UCLASS()
class CAVEDIVING_API UIMUBridgeSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()
public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	UFUNCTION(BlueprintCallable, Category="Dive")
	const FHandState& GetHand(EDiveHand Hand) const { return Hands[(int32)Hand]; }

	/** Average yaw (radians) of both hands, intended to drive camera/body yaw.
	 *  Falls back to whichever hand is connected if only one is available. */
	UFUNCTION(BlueprintCallable, Category="Dive")
	float GetFusedYawRadians() const;

	/** Same idea for pitch — used as a small look-up/down bias. */
	UFUNCTION(BlueprintCallable, Category="Dive")
	float GetFusedPitchRadians() const;

	UFUNCTION(BlueprintCallable, Category="Dive")
	bool IsConnected() const { return Hands[0].bConnected || Hands[1].bConnected; }

	/** Re-zero the yaw reference (call when player presses "recenter"). */
	UFUNCTION(BlueprintCallable, Category="Dive")
	void RecenterYaw();

	FOnSwimStroke OnSwimStroke;
	FOnConnectionChanged OnConnectionChanged;

	/** Connect to a different bridge URL (default ws://127.0.0.1:3000/). */
	UFUNCTION(BlueprintCallable, Category="Dive")
	void ConnectTo(const FString& Url);

	// --- Outbound messaging ------------------------------------------------
	// The bridge accepts `{ type: "vitals" | "haptic" | "audio" | "display" }`
	// JSON messages on the game websocket and forwards them to companion
	// phone clients. These helpers wrap the wire format.

	/** Send oxygen/depth/elapsed-time to the phone HUD. O2 is 0..1,
	 *  Depth in meters, DiveTimeSeconds is total elapsed since dive start
	 *  (counts UP, not down — the HUD displays it as "DIVE TIME elapsed"). */
	UFUNCTION(BlueprintCallable, Category="Dive")
	void SendVitals(float OxygenFraction, float DepthMeters, float DiveTimeSeconds, const FString& Label);

	/** Trigger a haptic on the phone. Patterns the iOS app understands:
	 *  "tap", "warn", "alarm", "critical". Intensity 0..1. */
	UFUNCTION(BlueprintCallable, Category="Dive")
	void SendHaptic(const FString& Pattern, float Intensity);

	/** Play an audio clip on the phone. Empty Url = use built-in fallback. */
	UFUNCTION(BlueprintCallable, Category="Dive")
	void SendAudio(const FString& AudioId, bool bLoop, float Volume);

	/** Tell the phone to stop any currently playing audio. */
	UFUNCTION(BlueprintCallable, Category="Dive")
	void StopAudio();

private:
	void HandleMessage(const FString& MessageJson);
	void HandleConnect();
	void HandleConnectionError(const FString& Error);
	void HandleClosed(int32 StatusCode, const FString& Reason, bool bClean);

	void IngestSample(EDiveHand Hand, const FVector& Accel, const FVector& Gyro, double TMs);
	void UpdateMadgwick(FHandState& State, const FVector& AccelG, const FVector& GyroDps, float DtSec);
	void CalibrateGyroBias(FHandState& State, const FVector& GyroDps);

	/** Coordinated breaststroke detection across BOTH hands. Fires
	 *  OnSwimStroke once per outward-sweep phase when the right and left
	 *  hands' gy axes show the synchronised opposite-sign rotation that
	 *  characterises a real breaststroke push. */
	void DetectBreaststroke();
	double LastPropulsionMs = 0.0;

	TSharedPtr<IWebSocket> Socket;
	FHandState Hands[2];
	float YawZeroOffsetRad = 0.f;
	double LastSampleMs[2] = {0.0, 0.0};
	int32  CalibrationSamples[2] = {0, 0};
	FVector CalibrationAccum[2] = { FVector::ZeroVector, FVector::ZeroVector };
	FString CurrentUrl;
	FTimerHandle ReconnectTimer;
	bool bAllConnectedLastTick = false;
};
