#include "CaveDivingCharacter.h"
#include "CaveDivingGameMode.h"
#include "Camera/CameraComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SphereComponent.h"
#include "GameFramework/PlayerController.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"

ACaveDivingCharacter::ACaveDivingCharacter()
{
	PrimaryActorTick.bCanEverTick = true;

	// We rotate the pawn manually in Tick from the IMU/control rotation.
	// Letting APawn auto-rotate to controller yaw on top of that produces
	// the "snapping" effect the user reported — disable all three.
	bUseControllerRotationYaw   = false;
	bUseControllerRotationPitch = false;
	bUseControllerRotationRoll  = false;

	Collision = CreateDefaultSubobject<USphereComponent>(TEXT("Collision"));
	Collision->InitSphereRadius(45.f);
	Collision->SetCollisionProfileName(TEXT("Pawn"));
	RootComponent = Collision;

	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(RootComponent);
	Camera->SetRelativeLocation(FVector(0.f, 0.f, 30.f));
	Camera->bUsePawnControlRotation = false;
	Camera->FieldOfView = 95.f;          // wide-FOV mask gives that close-mask underwater feel
	Camera->PostProcessSettings.bOverride_AutoExposureBias = 1;
	Camera->PostProcessSettings.AutoExposureBias = -0.5f;
	Camera->PostProcessSettings.bOverride_VignetteIntensity = 1;
	Camera->PostProcessSettings.VignetteIntensity = 0.7f;
	Camera->PostProcessSettings.bOverride_BloomIntensity = 1;
	Camera->PostProcessSettings.BloomIntensity = 0.5f;
	Camera->PostProcessSettings.bOverride_FilmSlope = 1;
	Camera->PostProcessSettings.FilmSlope = 1.0f;
	Camera->PostProcessSettings.bOverride_ColorSaturation = 1;
	Camera->PostProcessSettings.ColorSaturation = FVector4(0.55, 0.85, 1.05, 1.0);  // pull warmth, push blue
	Camera->PostProcessSettings.bOverride_ColorContrast = 1;
	Camera->PostProcessSettings.ColorContrast = FVector4(1.05, 1.05, 1.05, 1.0);
	Camera->PostProcessSettings.bOverride_SceneFringeIntensity = 1;
	Camera->PostProcessSettings.SceneFringeIntensity = 1.5f;

	// Bright primary dive beam in candelas. The cavern-walls albedo is mid-gray
	// so we need real brightness for the headlamp to actually push it forward.
	Headlamp = CreateDefaultSubobject<USpotLightComponent>(TEXT("Headlamp"));
	Headlamp->SetupAttachment(Camera);
	Headlamp->SetRelativeLocation(FVector(20.f, 0.f, -5.f));
	Headlamp->SetIntensityUnits(ELightUnits::Candelas);
	Headlamp->SetIntensity(3000.f);
	Headlamp->SetAttenuationRadius(3000.f);
	Headlamp->SetInnerConeAngle(12.f);
	Headlamp->SetOuterConeAngle(38.f);
	Headlamp->SetLightColor(FLinearColor(1.0f, 0.97f, 0.92f));
	Headlamp->SetCastShadows(true);
	Headlamp->SetVolumetricScatteringIntensity(1.5f);
	Headlamp->SetSourceRadius(2.f);

	// Cool fill so unlit walls aren't pure black.
	FillLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("FillLight"));
	FillLight->SetupAttachment(Camera);
	FillLight->SetRelativeLocation(FVector(0.f, 0.f, 0.f));
	FillLight->SetIntensityUnits(ELightUnits::Candelas);
	FillLight->SetIntensity(120.f);
	FillLight->SetAttenuationRadius(800.f);
	FillLight->SetLightColor(FLinearColor(0.35f, 0.60f, 0.90f));
	FillLight->SetCastShadows(false);
}

void ACaveDivingCharacter::BeginPlay()
{
	Super::BeginPlay();
	// Spawn at rest. The pawn is repositioned by the GameMode after the cave
	// generates, and any residual velocity from the spawn-time teleport
	// would otherwise carry the player along the descent path before drag
	// arrests it.
	Velocity = FVector::ZeroVector;
	Buoyancy = 0.f;

	if (UGameInstance* GI = GetGameInstance())
	{
		Bridge = GI->GetSubsystem<UIMUBridgeSubsystem>();
		if (Bridge)
		{
			Bridge->OnSwimStroke.AddUObject(this, &ACaveDivingCharacter::HandleStroke);
		}
	}

	if (APlayerController* PC = Cast<APlayerController>(GetController()))
	{
		PC->SetInputMode(FInputModeGameOnly());
		PC->bShowMouseCursor = false;
	}
}

void ACaveDivingCharacter::HandleStroke(EDiveHand /*Hand*/, float Magnitude)
{
	// The IMUBridgeSubsystem now fires this delegate once per detected
	// breaststroke (cross-hand coordination already vetted upstream from
	// the gyro phase signal). We just translate magnitude into thrust here.
	const float Mag = FMath::Min(Magnitude, MaxStrokeMagnitude);

	// Thrust along the BODY forward (XY plane), not the camera forward —
	// IMU jitter on the camera forward would yank the swim direction
	// every frame. Body forward is the smoothed yaw only, so swims feel
	// stable regardless of where the player is looking.
	FVector BodyForward = GetActorForwardVector();
	BodyForward.Z = 0.f;
	BodyForward = BodyForward.GetSafeNormal();
	if (BodyForward.IsNearlyZero(1e-3f)) BodyForward = FVector::ForwardVector;

	// Queue the impulse — Tick drains PendingThrust into Velocity over a
	// short window so the camera doesn't teleport on a single peak.
	PendingThrust += BodyForward * (StrokeImpulse * Mag);
}

void ACaveDivingCharacter::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	// Once the dive is over, no more input — let the body drift to a stop.
	if (ACaveDivingGameMode* GM = Cast<ACaveDivingGameMode>(UGameplayStatics::GetGameMode(this)))
	{
		if (GM->GetResult() != EDiveResult::Diving)
		{
			Velocity *= FMath::Pow(0.92f, DeltaSeconds * 60.f);   // strong drag once dead/escaped
			AddActorWorldOffset(Velocity * DeltaSeconds, true);
			return;
		}
	}

	if (Bridge && Bridge->IsConnected())
	{
		// Near-1:1 mapping with a *small* low-pass to filter per-frame IMU
		// jitter. InterpSpeed=22 corresponds to a ~45 ms half-life — slow
		// enough to kill single-sample noise, fast enough that a deliberate
		// head turn still feels real-time.
		const float TargetYawDeg   = FMath::RadiansToDegrees(Bridge->GetFusedYawRadians());
		const float TargetPitchDeg = FMath::RadiansToDegrees(Bridge->GetFusedPitchRadians());

		const float Alpha = FMath::Clamp(DeltaSeconds * 22.f, 0.f, 1.f);

		// Wrap-aware shortest-angle interpolation for yaw so swings past
		// ±180° don't take the long way around.
		const float YawDelta = FMath::FindDeltaAngleDegrees(SmoothedYawDeg, TargetYawDeg);
		SmoothedYawDeg   = FMath::UnwindDegrees(SmoothedYawDeg + YawDelta * Alpha);
		// Pitch can't wrap (clamped ±85°) so a plain lerp is fine.
		SmoothedPitchDeg = FMath::Clamp(
			FMath::Lerp(SmoothedPitchDeg, TargetPitchDeg, Alpha),
			-85.f, 85.f);

		SetActorRotation(FRotator(0.f, SmoothedYawDeg, 0.f));
		Camera->SetRelativeRotation(FRotator(SmoothedPitchDeg, 0.f, 0.f));
	}
	else
	{
		// Keyboard/mouse fallback: yaw and pitch are accumulated in
		// MouseYawDeg / MousePitchDeg from input axis bindings — we don't
		// route through PlayerController rotation because its built-in
		// clamping and quaternion-normalization causes a "snap" feel
		// when the user looks past the pitch limit.
		MousePitchDeg = FMath::Clamp(MousePitchDeg, -85.f, 85.f);
		MouseYawDeg   = FMath::UnwindDegrees(MouseYawDeg);
		SetActorRotation(FRotator(0.f, MouseYawDeg, 0.f));
		Camera->SetRelativeRotation(FRotator(MousePitchDeg, 0.f, 0.f));
	}

	// Drain the pending stroke thrust into velocity over a short window
	// instead of dumping it in a single frame. Half-life ~80 ms (rate 8 / s).
	if (!PendingThrust.IsNearlyZero(1.f))
	{
		const float Drain = FMath::Min(1.f, DeltaSeconds * 8.f);
		const FVector Step = PendingThrust * Drain;
		Velocity += Step;
		PendingThrust -= Step;
	}
	else
	{
		PendingThrust = FVector::ZeroVector;
	}

	if (Velocity.SizeSquared() > MaxSpeed * MaxSpeed)
	{
		Velocity = Velocity.GetSafeNormal() * MaxSpeed;
	}

	// Buoyancy: apply vertical accel from current trim, then auto-recenter
	// toward 0 when the player isn't actively breathing in or out.
	Velocity.Z += Buoyancy * BuoyancyAccel * DeltaSeconds;
	const float Recenter = BuoyancyRecenter * DeltaSeconds;
	if (Buoyancy >  Recenter) Buoyancy -= Recenter;
	else if (Buoyancy < -Recenter) Buoyancy += Recenter;
	else Buoyancy = 0.f;

	// Apply velocity with quadratic-ish water drag (per-frame)
	const float DragK = FMath::Pow(WaterDrag, DeltaSeconds * 60.f);
	Velocity *= DragK;
	if (Velocity.SizeSquared() < 0.5f) Velocity = FVector::ZeroVector;

	const FVector Delta = Velocity * DeltaSeconds;
	const FVector PreVel = Velocity;
	FHitResult Hit;
	AddActorWorldOffset(Delta, true, &Hit);
	if (Hit.bBlockingHit)
	{
		// Compute impact intensity = component of velocity into the wall.
		// MaxSpeed (450 cm/s) hitting head-on => intensity 1.0.
		const FVector N = Hit.ImpactNormal;
		const float HeadOn = FMath::Max(0.f, -FVector::DotProduct(PreVel, N));
		const float Intensity = FMath::Clamp(HeadOn / FMath::Max(MaxSpeed, 1.f), 0.f, 1.f);

		// Slide along the wall, lightly bleed normal component. The previous
		// 0.7 multiplier made the player feel like they were being grabbed
		// by every wall — 0.92 keeps tangential speed almost intact.
		Velocity = FVector::VectorPlaneProject(Velocity, N) * 0.92f;

		// Notify game mode for haptic feedback. Threshold dropped from 0.10
		// → 0.025 so even gentle scrapes ping the phone — players touching
		// the cave wall while drifting at a few cm/s should still feel it.
		if (Intensity > 0.025f)
		{
			if (ACaveDivingGameMode* GM = Cast<ACaveDivingGameMode>(UGameplayStatics::GetGameMode(this)))
			{
				GM->NotifyWallImpact(Intensity);
			}
		}
	}
}

void ACaveDivingCharacter::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	Super::SetupPlayerInputComponent(PlayerInputComponent);

	// Mouse/WASD fallback. Bind to local accumulators (not PC rotation) so
	// looking around is smooth and unclamped at the source.
	PlayerInputComponent->BindAxis(TEXT("Turn"),         this, &ACaveDivingCharacter::TurnInput);
	PlayerInputComponent->BindAxis(TEXT("LookUp"),       this, &ACaveDivingCharacter::LookUpInput);
	PlayerInputComponent->BindAction(TEXT("Recenter"), IE_Pressed, this, &ACaveDivingCharacter::StrobeRecenter);
	PlayerInputComponent->BindAxis(TEXT("MoveForward"),  this, &ACaveDivingCharacter::MoveForward);

	// Pause must fire while the game is paused too — otherwise once you
	// pause you can't unpause. bExecuteWhenPaused is a per-binding flag.
	{
		FInputActionBinding& PauseBinding =
			PlayerInputComponent->BindAction(TEXT("Pause"), IE_Pressed, this, &ACaveDivingCharacter::TogglePause);
		PauseBinding.bExecuteWhenPaused = true;
	}
	// Breathing-trim (spec §5): held-key axis bindings shift the diver's
	// buoyancy up or down. Releasing both keys recenters toward neutral.
	PlayerInputComponent->BindAxis(TEXT("BreatheIn"),    this, &ACaveDivingCharacter::BreatheIn);
	PlayerInputComponent->BindAxis(TEXT("BreatheOut"),   this, &ACaveDivingCharacter::BreatheOut);
}

void ACaveDivingCharacter::MoveForward(float Axis)
{
	if (FMath::Abs(Axis) < 0.01f) return;
	const FVector Forward = Camera->GetForwardVector();
	// Continuous keyboard thrust — much stronger than per-tick fraction so the
	// fallback is actually playable. Frame-rate independent via GetWorld()->DeltaSeconds.
	const float Dt = GetWorld() ? GetWorld()->GetDeltaSeconds() : 0.016f;
	Velocity += Forward * (StrokeImpulse * 4.f * Axis * Dt);
	if (Velocity.SizeSquared() > MaxSpeed * MaxSpeed)
	{
		Velocity = Velocity.GetSafeNormal() * MaxSpeed;
	}
}

void ACaveDivingCharacter::TurnInput(float Axis)
{
	// Mouse-right (positive MouseX in UE) turns the camera right (yaw +).
	MouseYawDeg += Axis * MouseSensitivity;
}

void ACaveDivingCharacter::BreatheIn(float Axis)
{
	if (Axis > 0.5f) Buoyancy = FMath::Clamp(Buoyancy + BreatheInRate * GetWorld()->GetDeltaSeconds(), -1.f, 1.f);
}

void ACaveDivingCharacter::BreatheOut(float Axis)
{
	if (Axis > 0.5f) Buoyancy = FMath::Clamp(Buoyancy - BreatheOutRate * GetWorld()->GetDeltaSeconds(), -1.f, 1.f);
}

void ACaveDivingCharacter::LookUpInput(float Axis)
{
	// Non-inverted: mouse moved up looks up. The DefaultInput.ini already
	// scales MouseY by -1, so this subtraction completes the flip the user
	// asked for. Mouse-up → pitch increases → camera looks up.
	MousePitchDeg = FMath::Clamp(MousePitchDeg - Axis * MouseSensitivity, -85.f, 85.f);
}

void ACaveDivingCharacter::StrobeRecenter()
{
	if (Bridge) Bridge->RecenterYaw();
	MouseYawDeg = 0.f;
	MousePitchDeg = 0.f;
}

void ACaveDivingCharacter::TogglePause()
{
	UWorld* W = GetWorld();
	if (!W) return;
	const bool bWasPaused = UGameplayStatics::IsGamePaused(this);
	UGameplayStatics::SetGamePaused(this, !bWasPaused);

	// When pausing, free the cursor so the user can read/click the pause
	// overlay; when resuming, recapture for game look.
	if (APlayerController* PC = Cast<APlayerController>(GetController()))
	{
		if (!bWasPaused)
		{
			PC->bShowMouseCursor = true;
			PC->SetInputMode(FInputModeGameAndUI());
		}
		else
		{
			PC->bShowMouseCursor = false;
			PC->SetInputMode(FInputModeGameOnly());
		}
	}
}
