#include "IMUBridgeSubsystem.h"
#include "WebSocketsModule.h"
#include "Modules/ModuleManager.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Engine/World.h"
#include "TimerManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogIMUBridge, Log, All);

namespace
{
	constexpr int32 GyroBiasSamples = 50;       // ~1s at 50Hz
	constexpr float MadgwickBeta    = 0.1f;
	// Loosened pre-data-collection: was 1.4 g / 350 ms, but those values
	// were tuned for arm-overhead crawl strokes, not breaststroke. A real
	// breaststroke peaks ~0.7–1.0 g per hand. Will be retuned against
	// recorded swim data — see /record endpoints on the bridge.
	constexpr float StrokePeakG     = 0.85f;
	constexpr float StrokeMinDtMs   = 250.f;
	constexpr float GravityLpfAlpha = 0.92f;    // gravity tracker

	double NowMs()
	{
		return FPlatformTime::Seconds() * 1000.0;
	}
}

void UIMUBridgeSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	FWebSocketsModule& WSModule = FModuleManager::LoadModuleChecked<FWebSocketsModule>(TEXT("WebSockets"));
	(void)WSModule;

	for (FHandState& H : Hands)
	{
		H = FHandState();
		H.Orientation = FQuat::Identity;
	}

	ConnectTo(TEXT("ws://127.0.0.1:3000/"));
}

void UIMUBridgeSubsystem::Deinitialize()
{
	if (Socket.IsValid() && Socket->IsConnected())
	{
		Socket->Close();
	}
	Socket.Reset();
	Super::Deinitialize();
}

void UIMUBridgeSubsystem::ConnectTo(const FString& Url)
{
	if (Socket.IsValid())
	{
		Socket->OnConnected().Clear();
		Socket->OnConnectionError().Clear();
		Socket->OnClosed().Clear();
		Socket->OnMessage().Clear();
		if (Socket->IsConnected()) Socket->Close();
		Socket.Reset();
	}

	CurrentUrl = Url;
	Socket = FWebSocketsModule::Get().CreateWebSocket(Url, TEXT("ws"));

	Socket->OnConnected().AddUObject(this, &UIMUBridgeSubsystem::HandleConnect);
	Socket->OnConnectionError().AddUObject(this, &UIMUBridgeSubsystem::HandleConnectionError);
	Socket->OnClosed().AddUObject(this, &UIMUBridgeSubsystem::HandleClosed);
	Socket->OnMessage().AddUObject(this, &UIMUBridgeSubsystem::HandleMessage);

	UE_LOG(LogIMUBridge, Display, TEXT("Connecting to %s"), *Url);
	Socket->Connect();
}

void UIMUBridgeSubsystem::HandleConnect()
{
	UE_LOG(LogIMUBridge, Display, TEXT("WebSocket connected to %s"), *CurrentUrl);
}

void UIMUBridgeSubsystem::HandleConnectionError(const FString& Error)
{
	UE_LOG(LogIMUBridge, Warning, TEXT("WebSocket error: %s — retrying in 2s"), *Error);
	if (UWorld* W = GetWorld())
	{
		W->GetTimerManager().SetTimer(ReconnectTimer, [WeakThis=TWeakObjectPtr<UIMUBridgeSubsystem>(this)]()
		{
			if (UIMUBridgeSubsystem* S = WeakThis.Get())
			{
				S->ConnectTo(S->CurrentUrl);
			}
		}, 2.0f, false);
	}
}

void UIMUBridgeSubsystem::HandleClosed(int32 StatusCode, const FString& Reason, bool bClean)
{
	UE_LOG(LogIMUBridge, Warning, TEXT("WebSocket closed (%d clean=%d): %s"), StatusCode, bClean, *Reason);
	for (FHandState& H : Hands) H.bConnected = false;
	if (UWorld* W = GetWorld())
	{
		W->GetTimerManager().SetTimer(ReconnectTimer, [WeakThis=TWeakObjectPtr<UIMUBridgeSubsystem>(this)]()
		{
			if (UIMUBridgeSubsystem* S = WeakThis.Get())
			{
				S->ConnectTo(S->CurrentUrl);
			}
		}, 2.0f, false);
	}
}

void UIMUBridgeSubsystem::HandleMessage(const FString& MessageJson)
{
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(MessageJson);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid()) return;

	const FString Type = Root->GetStringField(TEXT("type"));
	if (Type != TEXT("sample")) return;

	const FString HandStr = Root->HasField(TEXT("hand")) ? Root->GetStringField(TEXT("hand")) : FString(TEXT("left"));
	const EDiveHand Hand = (HandStr.Equals(TEXT("right"), ESearchCase::IgnoreCase)) ? EDiveHand::Right : EDiveHand::Left;

	const TSharedPtr<FJsonObject>* AccelObj = nullptr;
	const TSharedPtr<FJsonObject>* GyroObj  = nullptr;
	if (!Root->TryGetObjectField(TEXT("accel"), AccelObj)) return;
	if (!Root->TryGetObjectField(TEXT("gyro"),  GyroObj))  return;

	const FVector A((*AccelObj)->GetNumberField(TEXT("x")),
	                (*AccelObj)->GetNumberField(TEXT("y")),
	                (*AccelObj)->GetNumberField(TEXT("z")));
	const FVector G((*GyroObj)->GetNumberField(TEXT("x")),
	                (*GyroObj)->GetNumberField(TEXT("y")),
	                (*GyroObj)->GetNumberField(TEXT("z")));

	const double TMs = Root->HasField(TEXT("t")) ? Root->GetNumberField(TEXT("t")) : NowMs();
	IngestSample(Hand, A, G, TMs);
}

void UIMUBridgeSubsystem::IngestSample(EDiveHand Hand, const FVector& Accel, const FVector& Gyro, double TMs)
{
	const int32 Idx = (int32)Hand;
	FHandState& H = Hands[Idx];
	H.bConnected = true;
	H.Sample.Accel = Accel;
	H.Sample.Gyro  = Gyro;
	H.Sample.TimestampMs = TMs;
	H.Sample.bValid = true;
	H.LastSeenMs = NowMs();

	const double LastMs = LastSampleMs[Idx];
	const float DtSec = (LastMs > 0.0) ? FMath::Clamp((float)((TMs - LastMs) * 0.001), 0.001f, 0.1f) : 0.02f;
	LastSampleMs[Idx] = TMs;

	CalibrateGyroBias(H, Gyro);
	UpdateMadgwick(H, Accel, Gyro - H.GyroBias, DtSec);

	// Coordinated breaststroke detection: only fires when BOTH hands show
	// the synchronised opposite-sign rotation that real breaststrokes
	// produce. See DetectBreaststroke().
	DetectBreaststroke();

	const bool bAll = Hands[0].bConnected && Hands[1].bConnected;
	if (bAll != bAllConnectedLastTick)
	{
		bAllConnectedLastTick = bAll;
		OnConnectionChanged.Broadcast(bAll);
	}
}

void UIMUBridgeSubsystem::CalibrateGyroBias(FHandState& State, const FVector& GyroDps)
{
	const int32 Idx = (&State == &Hands[0]) ? 0 : 1;
	if (CalibrationSamples[Idx] >= GyroBiasSamples) return;

	CalibrationAccum[Idx] += GyroDps;
	CalibrationSamples[Idx]++;
	if (CalibrationSamples[Idx] == GyroBiasSamples)
	{
		State.GyroBias = CalibrationAccum[Idx] / (float)GyroBiasSamples;
		UE_LOG(LogIMUBridge, Display, TEXT("Hand %d gyro bias: (%.2f, %.2f, %.2f) dps"),
			Idx, State.GyroBias.X, State.GyroBias.Y, State.GyroBias.Z);
	}
}

// Madgwick IMU update (no magnetometer). q is body->world rotation.
// Reference: Madgwick 2010, "Efficient orientation filter for inertial and magnetic sensor arrays".
void UIMUBridgeSubsystem::UpdateMadgwick(FHandState& State, const FVector& AccelG, const FVector& GyroDps, float DtSec)
{
	const float gx = FMath::DegreesToRadians(GyroDps.X);
	const float gy = FMath::DegreesToRadians(GyroDps.Y);
	const float gz = FMath::DegreesToRadians(GyroDps.Z);

	float ax = AccelG.X, ay = AccelG.Y, az = AccelG.Z;
	const float Norm = FMath::Sqrt(ax*ax + ay*ay + az*az);

	float q0 = State.Orientation.W;
	float q1 = State.Orientation.X;
	float q2 = State.Orientation.Y;
	float q3 = State.Orientation.Z;

	// Rate of change from gyro
	float qDot0 = 0.5f * (-q1*gx - q2*gy - q3*gz);
	float qDot1 = 0.5f * ( q0*gx + q2*gz - q3*gy);
	float qDot2 = 0.5f * ( q0*gy - q1*gz + q3*gx);
	float qDot3 = 0.5f * ( q0*gz + q1*gy - q2*gx);

	if (Norm > 1e-3f)
	{
		ax /= Norm; ay /= Norm; az /= Norm;

		// Gradient descent step toward measured gravity
		const float _2q0 = 2.f*q0, _2q1 = 2.f*q1, _2q2 = 2.f*q2, _2q3 = 2.f*q3;
		const float _4q0 = 4.f*q0, _4q1 = 4.f*q1, _4q2 = 4.f*q2;
		const float _8q1 = 8.f*q1, _8q2 = 8.f*q2;
		const float q0q0 = q0*q0, q1q1 = q1*q1, q2q2 = q2*q2, q3q3 = q3*q3;

		float s0 = _4q0*q2q2 + _2q2*ax + _4q0*q1q1 - _2q1*ay;
		float s1 = _4q1*q3q3 - _2q3*ax + 4.f*q0q0*q1 - _2q0*ay - _4q1 + _8q1*q1q1 + _8q1*q2q2 + _4q1*az;
		float s2 = 4.f*q0q0*q2 + _2q0*ax + _4q2*q3q3 - _2q3*ay - _4q2 + _8q2*q1q1 + _8q2*q2q2 + _4q2*az;
		float s3 = 4.f*q1q1*q3 - _2q1*ax + 4.f*q2q2*q3 - _2q2*ay;

		const float sNorm = FMath::Sqrt(s0*s0 + s1*s1 + s2*s2 + s3*s3);
		if (sNorm > 1e-6f)
		{
			s0 /= sNorm; s1 /= sNorm; s2 /= sNorm; s3 /= sNorm;
			qDot0 -= MadgwickBeta * s0;
			qDot1 -= MadgwickBeta * s1;
			qDot2 -= MadgwickBeta * s2;
			qDot3 -= MadgwickBeta * s3;
		}
	}

	q0 += qDot0 * DtSec;
	q1 += qDot1 * DtSec;
	q2 += qDot2 * DtSec;
	q3 += qDot3 * DtSec;

	const float qN = FMath::Sqrt(q0*q0 + q1*q1 + q2*q2 + q3*q3);
	if (qN > 1e-6f)
	{
		State.Orientation = FQuat(q1/qN, q2/qN, q3/qN, q0/qN);
	}
}

// Coordinated breaststroke detector — derived from a recorded swim, where
// the cleanest single-number phase signal was the difference between the
// right and left hands' gyro-Y axes:
//
//   Outward sweep (PROPULSION):  R.gy ≈ +200 dps,  L.gy ≈ −200 dps
//                                R.gy − L.gy peaks near +375 dps
//   Recovery     (NO PROPEL):    signs reverse, R.gy − L.gy goes < 0
//   At rest:                     |R.gy − L.gy| < 30 dps
//
// The two hands' chips are mounted mirrored (the rest accel.z is opposite
// across hands), so a synchronised wrist rotation produces opposite gy
// signs — `R.gy − L.gy` cancels noise and amplifies the coordinated signal.
void UIMUBridgeSubsystem::DetectBreaststroke()
{
	const FHandState& L = Hands[(int32)EDiveHand::Left];
	const FHandState& R = Hands[(int32)EDiveHand::Right];
	if (!L.bConnected || !R.bConnected) return;

	const double Now = NowMs();
	// Both hands' samples must be recent — if one hand stopped streaming,
	// the previous sample is stale and the difference is meaningless.
	if (Now - L.LastSeenMs > 300.0) return;
	if (Now - R.LastSeenMs > 300.0) return;

	const float PhaseSignal = R.Sample.Gyro.Y - L.Sample.Gyro.Y;

	// Threshold sized well above the rest-state noise (±30 dps in CSV) and
	// well below the propulsion peak (≈ +375 dps).
	constexpr float PropulsionThreshold = 150.f;
	constexpr double Refractory = 700.0;     // one stroke cycle ≈ 1s

	if (PhaseSignal > PropulsionThreshold && (Now - LastPropulsionMs) > Refractory)
	{
		LastPropulsionMs = Now;
		// Magnitude scales with how vigorous the stroke is. 250 dps is a
		// modest stroke (mag ≈ 1.0); 375 dps is a vigorous one (mag ≈ 1.5).
		const float Magnitude = FMath::Clamp(PhaseSignal / 250.f, 0.6f, 1.5f);
		UE_LOG(LogIMUBridge, Display,
			TEXT("[Stroke] propulsion phase=%.0f dps mag=%.2f"),
			PhaseSignal, Magnitude);
		// Hand argument is now vestigial — fires once per breaststroke, not per hand.
		OnSwimStroke.Broadcast(EDiveHand::Right, Magnitude);
	}
}

float UIMUBridgeSubsystem::GetFusedYawRadians() const
{
	const bool L = Hands[0].bConnected;
	const bool R = Hands[1].bConnected;
	if (!L && !R) return 0.f;

	// Average forward VECTORS, not yaw angles. Arithmetic-averaging two
	// angles is broken at the ±π boundary — e.g. averaging +179° and
	// −179° gives 0° (camera snaps half-way around) instead of 180°.
	// Vector sum handles the wrap implicitly.
	FVector Sum = FVector::ZeroVector;
	if (L) Sum += Hands[0].Orientation.GetForwardVector();
	if (R) Sum += Hands[1].Orientation.GetForwardVector();
	if (Sum.IsNearlyZero(1e-3f)) return 0.f;

	// Negate to match the user's expectation: controller-left → camera-left.
	const float Yaw = -FMath::Atan2(Sum.Y, Sum.X);
	return FMath::UnwindRadians(Yaw - YawZeroOffsetRad);
}

float UIMUBridgeSubsystem::GetFusedPitchRadians() const
{
	// Pitch is intentionally derived from a single hand (right preferred).
	// Empirically — see the recorded swim CSV — the two controllers' chips
	// are mounted mirrored: at rest the right hand's accel.z is +0.78 g
	// while the left hand's is −0.65 g. Averaging the hands' forward-vector
	// elevations therefore CANCELS the pitch signal (right tilts up = +Z,
	// left tilts up = −Z due to the flip). Until we add per-hand mounting-
	// sign calibration, sourcing pitch from one hand gives a stable read.
	const FHandState& Pref = Hands[1].bConnected ? Hands[1] : Hands[0];
	if (!Pref.bConnected) return 0.f;

	const FVector F = Pref.Orientation.GetForwardVector();
	const float Horiz = FMath::Sqrt(F.X * F.X + F.Y * F.Y);
	return FMath::Atan2(F.Z, Horiz);
}

// --- Outbound messaging ----------------------------------------------------

namespace
{
	FString JsonEscape(const FString& In)
	{
		FString Out; Out.Reserve(In.Len() + 8);
		for (TCHAR c : In)
		{
			switch (c)
			{
				case '\\': Out += TEXT("\\\\"); break;
				case '\"': Out += TEXT("\\\""); break;
				case '\n': Out += TEXT("\\n"); break;
				case '\r': Out += TEXT("\\r"); break;
				case '\t': Out += TEXT("\\t"); break;
				default:
					if ((uint16)c < 0x20)
					{
						Out += FString::Printf(TEXT("\\u%04x"), (uint16)c);
					}
					else Out.AppendChar(c);
					break;
			}
		}
		return Out;
	}
}

void UIMUBridgeSubsystem::SendVitals(float OxygenFraction, float DepthMeters, float DiveSecondsLeft, const FString& Label)
{
	if (!Socket.IsValid() || !Socket->IsConnected()) return;
	const FString Json = FString::Printf(
		TEXT("{\"type\":\"vitals\",\"o2\":%.3f,\"depth\":%.2f,\"time\":%.0f,\"label\":\"%s\"}"),
		FMath::Clamp(OxygenFraction, 0.f, 1.f),
		DepthMeters,
		DiveSecondsLeft,
		*JsonEscape(Label));
	Socket->Send(Json);
}

void UIMUBridgeSubsystem::SendHaptic(const FString& Pattern, float Intensity)
{
	if (!Socket.IsValid() || !Socket->IsConnected()) return;
	const FString Json = FString::Printf(
		TEXT("{\"type\":\"haptic\",\"pattern\":\"%s\",\"intensity\":%.2f,\"sharpness\":0.7}"),
		*JsonEscape(Pattern),
		FMath::Clamp(Intensity, 0.f, 1.f));
	Socket->Send(Json);
}

void UIMUBridgeSubsystem::SendAudio(const FString& AudioId, bool bLoop, float Volume)
{
	if (!Socket.IsValid() || !Socket->IsConnected()) return;
	const FString Json = FString::Printf(
		TEXT("{\"type\":\"audio\",\"action\":\"play\",\"id\":\"%s\",\"loop\":%s,\"volume\":%.2f}"),
		*JsonEscape(AudioId),
		bLoop ? TEXT("true") : TEXT("false"),
		FMath::Clamp(Volume, 0.f, 1.f));
	Socket->Send(Json);
}

void UIMUBridgeSubsystem::StopAudio()
{
	if (!Socket.IsValid() || !Socket->IsConnected()) return;
	Socket->Send(FString(TEXT("{\"type\":\"audio\",\"action\":\"stop\"}")));
}

void UIMUBridgeSubsystem::RecenterYaw()
{
	// Same sign convention as GetFusedYawRadians (negated) so the recentre
	// offset cancels correctly.
	auto YawOf = [](const FQuat& Q) -> float
	{
		const FVector Fwd = Q.GetForwardVector();
		return -FMath::Atan2(Fwd.Y, Fwd.X);
	};

	float Sum = 0.f;
	int32 N = 0;
	if (Hands[0].bConnected) { Sum += YawOf(Hands[0].Orientation); ++N; }
	if (Hands[1].bConnected) { Sum += YawOf(Hands[1].Orientation); ++N; }
	YawZeroOffsetRad = (N > 0) ? (Sum / (float)N) : 0.f;
	UE_LOG(LogIMUBridge, Display, TEXT("Recentered yaw to %.2f rad"), YawZeroOffsetRad);
}
