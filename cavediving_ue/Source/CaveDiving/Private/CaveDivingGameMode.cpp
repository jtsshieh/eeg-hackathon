#include "CaveDivingGameMode.h"
#include "CaveDivingCharacter.h"
#include "CaveTunnelGenerator.h"
#include "CaveExitTrigger.h"
#include "SlateRecoveryTrigger.h"
#include "AirPocket.h"
#include "HorrorDirector.h"
#include "CaveDivingHUD.h"
#include "IMUBridgeSubsystem.h"
#include "Engine/World.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/ExponentialHeightFog.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/PointLightComponent.h"
#include "GameFramework/PlayerStart.h"
#include "Engine/PointLight.h"
#include "Engine/DirectionalLight.h"
#include "Components/DirectionalLightComponent.h"
#include "Engine/SkyLight.h"
#include "Components/SkyLightComponent.h"
#include "Kismet/GameplayStatics.h"
#include "GameFramework/PlayerController.h"

ACaveDivingGameMode::ACaveDivingGameMode()
{
	DefaultPawnClass = ACaveDivingCharacter::StaticClass();
	HUDClass = ACaveDivingHUD::StaticClass();
	PrimaryActorTick.bCanEverTick = true;
}

void ACaveDivingGameMode::StartPlay()
{
	Oxygen = MaxOxygen;
	Result = EDiveResult::Diving;
	SpawnEnvironment();
	Super::StartPlay();
}

float ACaveDivingGameMode::ComputePlayerSpineU() const
{
	if (!Tunnel) return 0.f;
	APawn* P = UGameplayStatics::GetPlayerPawn(this, 0);
	if (!P) return 0.f;
	const FVector PawnLoc = P->GetActorLocation();
	// Coarse search of the spine for the closest point. 32 samples is plenty
	// for an alarm-only-progress signal — we don't need pixel-precision.
	const int32 Samples = 32;
	float BestU = 0.f; float BestSq = TNumericLimits<float>::Max();
	for (int32 i = 0; i <= Samples; ++i)
	{
		const float U = (float)i / (float)Samples;
		const float DSq = FVector::DistSquared(PawnLoc, Tunnel->GetSpinePointWorld(U));
		if (DSq < BestSq) { BestSq = DSq; BestU = U; }
	}
	return BestU;
}

void ACaveDivingGameMode::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	UIMUBridgeSubsystem* Bridge = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UIMUBridgeSubsystem>() : nullptr;

	DiveSeconds += DeltaSeconds;
	if (Horror)
	{
		Horror->PlayerSpineU = ComputePlayerSpineU();
		Horror->DiveSeconds  = DiveSeconds;
	}

	if (Result == EDiveResult::Diving)
	{
		const float Depth = FMath::Max(GetDepthMeters(), 1.f);
		const float DepthMultiplier = 1.f + (Depth / 30.f);   // 1x at the surface, 2x at 30m
		Oxygen -= DeltaSeconds * DepthMultiplier;
		if (Oxygen <= 0.f)
		{
			Oxygen = 0.f;
			Result = EDiveResult::Drowned;
			if (Bridge)
			{
				Bridge->SendVitals(0.f, GetDepthMeters(), DiveSeconds, TEXT("OUT OF AIR"));
				Bridge->SendHaptic(TEXT("critical"), 1.0f);
				Bridge->SendAudio(TEXT("flatline"), false, 1.0f);
			}
		}
	}

	if (ImpactCooldown > 0.f) ImpactCooldown = FMath::Max(0.f, ImpactCooldown - DeltaSeconds);

	// Per-area color grading by depth (spec §4): pale-cyan-white shallow,
	// crushed-blue mid-cave, near-black at the deepest.
	if (GlobalPP)
	{
		const float D = GetDepthMeters();
		const float t = FMath::Clamp(D / 40.f, 0.f, 1.f);                 // 0 surface, 1 at 40m+
		// Three anchor gains across the depth band; lerp between them.
		const FVector4 Shallow(1.05, 1.05, 1.10, 1.0);
		const FVector4 Mid    (0.85, 0.95, 1.10, 1.0);
		const FVector4 Deep   (0.45, 0.65, 0.95, 1.0);
		FVector4 Gain;
		if (t < 0.5f)
		{
			const float k = t / 0.5f;
			Gain = Shallow + (Mid - Shallow) * k;
		}
		else
		{
			const float k = (t - 0.5f) / 0.5f;
			Gain = Mid + (Deep - Mid) * k;
		}
		GlobalPP->Settings.bOverride_ColorGain = 1;
		GlobalPP->Settings.ColorGain = Gain;
	}

	// --- Periodic vitals push to phone HUD (5 Hz) -----------------------
	VitalsAccum += DeltaSeconds;
	if (Bridge && VitalsAccum >= 0.2f)
	{
		VitalsAccum = 0.f;

		FString Label;
		switch (Result)
		{
			case EDiveResult::Escaped:  Label = TEXT("ESCAPED"); break;
			case EDiveResult::Drowned:  Label = TEXT("OUT OF AIR"); break;
			default:
				if (Oxygen < 30.f)         Label = TEXT("CRITICAL: AIR");
				else if (Oxygen < 60.f)    Label = TEXT("WARN: LOW AIR");
				else if (GetDepthMeters() > 28.f) Label = TEXT("CAUTION: DEEP");
				else                        Label = TEXT("LINK");
				break;
		}

		Bridge->SendVitals(GetOxygenFraction(), GetDepthMeters(), DiveSeconds, Label);
		LastLabelSent = Label;
	}

	// --- Low-air alarm haptic cadence -----------------------------------
	if (Bridge && Result == EDiveResult::Diving)
	{
		AlarmAccum += DeltaSeconds;
		if (Oxygen < 30.f && AlarmAccum >= 1.5f)
		{
			AlarmAccum = 0.f;
			Bridge->SendHaptic(TEXT("alarm"), 1.0f);
		}
		else if (Oxygen < 60.f && AlarmAccum >= 4.0f)
		{
			AlarmAccum = 0.f;
			Bridge->SendHaptic(TEXT("warn"), 0.7f);
		}
	}
}

bool ACaveDivingGameMode::GetObjectiveLocation(FVector& OutLoc, FString& OutLabel) const
{
	if (!Tunnel) return false;
	if (Result != EDiveResult::Diving) return false;

	if (!bSlateRecovered)
	{
		OutLoc   = Tunnel->GetSpinePointWorld(0.86f);   // Vahl's body / slate location
		OutLabel = TEXT("SLATE");
		return true;
	}
	OutLoc   = Tunnel->ExitPoint;
	OutLabel = TEXT("EXIT");
	return true;
}

void ACaveDivingGameMode::RefillOxygen(float Seconds)
{
	if (Result != EDiveResult::Diving) return;
	const float Before = Oxygen;
	Oxygen = FMath::Clamp(Oxygen + Seconds, 0.f, MaxOxygen);
	if (Oxygen - Before > 1.0f)   // crossed a 1s boundary; HUD will refresh on next tick
	{
		// no-op; vitals push handles it
	}
}

void ACaveDivingGameMode::NotifySlateRecovered()
{
	if (bSlateRecovered) return;
	bSlateRecovered = true;
	UE_LOG(LogTemp, Display, TEXT("Vahl's slate recovered. Return to entrance to escape."));
	if (UIMUBridgeSubsystem* B = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UIMUBridgeSubsystem>() : nullptr)
	{
		B->SendVitals(GetOxygenFraction(), GetDepthMeters(), DiveSeconds, TEXT("SLATE RECOVERED"));
		B->SendHaptic(TEXT("warn"), 0.85f);
		B->SendAudio(TEXT("slate_pickup"), false, 1.0f);
	}
}

void ACaveDivingGameMode::NotifyEscaped()
{
	if (Result != EDiveResult::Diving) return;

	// Gate the escape on having actually recovered the slate. Hitting the
	// exit chamber without the slate is a "you didn't finish the objective"
	// nudge, not a win.
	if (!bSlateRecovered)
	{
		if (UIMUBridgeSubsystem* B = GetGameInstance()
			? GetGameInstance()->GetSubsystem<UIMUBridgeSubsystem>() : nullptr)
		{
			B->SendVitals(GetOxygenFraction(), GetDepthMeters(), DiveSeconds, TEXT("FIND THE SLATE FIRST"));
			B->SendHaptic(TEXT("warn"), 0.6f);
		}
		return;
	}

	{
		Result = EDiveResult::Escaped;
		UE_LOG(LogTemp, Display, TEXT("Player escaped the cave with %.0fs O2 to spare."), Oxygen);

		if (UIMUBridgeSubsystem* B = GetGameInstance()
			? GetGameInstance()->GetSubsystem<UIMUBridgeSubsystem>() : nullptr)
		{
			B->SendVitals(GetOxygenFraction(), GetDepthMeters(), DiveSeconds, TEXT("ESCAPED"));
			B->SendHaptic(TEXT("warn"), 1.0f);
			B->SendAudio(TEXT("escape_chime"), false, 1.0f);
		}
	}
}

void ACaveDivingGameMode::NotifyWallImpact(float ImpactIntensity)
{
	if (Result != EDiveResult::Diving) return;
	if (ImpactCooldown > 0.f) return;

	const float I = FMath::Clamp(ImpactIntensity, 0.f, 1.f);

	// Tier the cooldown by impact intensity. A gentle scrape should still
	// produce a frequent "tap-tap-tap" feel; only severe hits get the long
	// debounce that prevents alarm haptics from looping.
	if      (I > 0.55f) ImpactCooldown = 0.8f;
	else if (I > 0.20f) ImpactCooldown = 0.45f;
	else                ImpactCooldown = 0.18f;

	UE_LOG(LogTemp, Verbose, TEXT("[Impact] intensity=%.2f cooldown=%.2fs"), I, ImpactCooldown);

	if (UIMUBridgeSubsystem* B = GetGameInstance()
		? GetGameInstance()->GetSubsystem<UIMUBridgeSubsystem>() : nullptr)
	{
		// AGGRESSIVE HAPTICS — light "tap" patterns barely registered for the
		// user, so every wall hit fires at least a "warn" at full intensity,
		// and harder hits escalate to "critical".
		const FString Pattern = (I > 0.55f) ? TEXT("critical") : TEXT("warn");
		B->SendHaptic(Pattern, 1.0f);

		if (I > 0.55f)
		{
			B->SendVitals(GetOxygenFraction(), GetDepthMeters(), DiveSeconds, TEXT("SUIT IMPACT"));
			B->SendAudio(TEXT("suit_thud"), false, FMath::Lerp(0.6f, 1.0f, I));
		}
	}
}

float ACaveDivingGameMode::GetDepthMeters() const
{
	if (APawn* P = UGameplayStatics::GetPlayerPawn(this, 0))
	{
		// Surface assumed at z=0 in the level. UE units are cm.
		return FMath::Max(0.f, -P->GetActorLocation().Z) / 100.f;
	}
	return 0.f;
}

void ACaveDivingGameMode::SpawnEnvironment()
{
	UWorld* W = GetWorld();
	if (!W) return;

	// 1) The cave tunnel
	{
		FActorSpawnParameters P; P.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Tunnel = W->SpawnActor<ACaveTunnelGenerator>(FVector::ZeroVector, FRotator::ZeroRotator, P);
		if (Tunnel)
		{
			Tunnel->Seed = CaveSeed;
			Tunnel->Regenerate();
		}
	}

	// 2) Exponential height fog — murky water, but tuned so the player can
	//    actually see ~10–15 m which matches real cenote visibility.
	{
		AExponentialHeightFog* Fog = W->SpawnActor<AExponentialHeightFog>();
		if (Fog && Fog->GetComponent())
		{
			UExponentialHeightFogComponent* C = Fog->GetComponent();
			C->SetFogDensity(0.08f);                                       // was 0.45 — way too thick
			C->SetFogHeightFalloff(0.005f);
			C->SetFogInscatteringColor(FLinearColor(0.08f, 0.20f, 0.28f));
			C->SetVolumetricFog(true);
			C->SetVolumetricFogScatteringDistribution(0.2f);
			C->SetVolumetricFogExtinctionScale(0.8f);                      // was 2.5
			C->SetVolumetricFogAlbedo(FColor::FromHex(TEXT("4A6E88")));
			C->SetVolumetricFogDistance(6000.f);
			C->SetStartDistance(100.f);
		}
	}

	// 3) Unbound post-process — global underwater grade
	{
		GlobalPP = W->SpawnActor<APostProcessVolume>();
		APostProcessVolume* PP = GlobalPP;
		if (PP)
		{
			PP->bUnbound = true;
			FPostProcessSettings& S = PP->Settings;
			// Histogram auto-exposure with tighter max so the headlamp's hot
			// spot doesn't pull exposure all the way down (which would crush
			// the surrounding walls into pure black).
			S.bOverride_AutoExposureBias = 1;   S.AutoExposureBias = 1.0f;
			S.bOverride_AutoExposureMethod = 1; S.AutoExposureMethod = AEM_Histogram;
			S.bOverride_AutoExposureMinBrightness = 1; S.AutoExposureMinBrightness = 0.005f;
			S.bOverride_AutoExposureMaxBrightness = 1; S.AutoExposureMaxBrightness = 1.5f;
			S.bOverride_AutoExposureSpeedUp = 1;       S.AutoExposureSpeedUp = 4.f;
			S.bOverride_AutoExposureSpeedDown = 1;     S.AutoExposureSpeedDown = 2.f;
			S.bOverride_AutoExposureApplyPhysicalCameraExposure = 1;
			S.AutoExposureApplyPhysicalCameraExposure = 0;
			// Histogram percentile clamps further bound exposure influence
			S.bOverride_AutoExposureLowPercent  = 1; S.AutoExposureLowPercent  = 30.f;
			S.bOverride_AutoExposureHighPercent = 1; S.AutoExposureHighPercent = 80.f;

			// Cool grade (gentle)
			S.bOverride_ColorSaturation = 1;     S.ColorSaturation = FVector4(0.85, 1.00, 1.15, 1.0);
			S.bOverride_ColorContrast   = 1;     S.ColorContrast   = FVector4(1.05, 1.05, 1.05, 1.0);
			S.bOverride_ColorGain       = 1;     S.ColorGain       = FVector4(0.95, 1.00, 1.10, 1.0);

			// Bloom essentially OFF — the headlamp on dark walls produces strong
			// HDR values that bloom amplifies into a screen-filling white halo.
			S.bOverride_BloomIntensity = 1;          S.BloomIntensity = 0.05f;
			S.bOverride_BloomThreshold = 1;          S.BloomThreshold = 4.0f;
			S.bOverride_SceneFringeIntensity = 1;    S.SceneFringeIntensity = 0.4f;
			S.bOverride_VignetteIntensity = 1;       S.VignetteIntensity = 0.25f;

			S.bOverride_AmbientOcclusionIntensity = 1; S.AmbientOcclusionIntensity = 0.4f;
			S.bOverride_AmbientOcclusionRadius    = 1; S.AmbientOcclusionRadius    = 60.f;

			S.bOverride_DynamicGlobalIlluminationMethod = 1;
			S.DynamicGlobalIlluminationMethod = EDynamicGlobalIlluminationMethod::Lumen;
			S.bOverride_ReflectionMethod = 1;
			S.ReflectionMethod = EReflectionMethod::Lumen;
		}
	}

	// 4) Ambient sea light + sky
	{
		ADirectionalLight* DL = W->SpawnActor<ADirectionalLight>(FVector(0, 0, 5000.f), FRotator(-60.f, 0.f, 0.f));
		if (DL)
		{
			UDirectionalLightComponent* DC = Cast<UDirectionalLightComponent>(DL->GetLightComponent());
			if (DC)
			{
				DC->SetMobility(EComponentMobility::Movable);
				DC->SetIntensity(0.4f);
				DC->SetLightColor(FLinearColor(0.18f, 0.32f, 0.45f));
				DC->SetCastShadows(false);
			}
		}

		ASkyLight* Sky = W->SpawnActor<ASkyLight>();
		if (Sky)
		{
			USkyLightComponent* SC = Sky->GetLightComponent();
			SC->SetMobility(EComponentMobility::Movable);
			SC->SourceType = SLS_SpecifiedCubemap;
			SC->SetIntensity(0.25f);
			SC->SetLightColor(FLinearColor(0.10f, 0.20f, 0.30f));
			SC->RecaptureSky();
		}
	}

	// 5) Ambient bioluminescent point lights along the spine — cave is otherwise
	//    pitch black past the headlamp cone, so a few faint cool-blue accents
	//    give depth and a sense of forward progress.
	if (Tunnel && AmbientLightCount > 0)
	{
		FRandomStream Rng(CaveSeed ^ 0xA17B);
		for (int32 i = 0; i < AmbientLightCount; ++i)
		{
			const float U = (i + 0.5f) / (float)AmbientLightCount;
			const FVector P = Tunnel->GetSpinePointWorld(U)
			                  + FVector(0.f, Rng.FRandRange(-180.f, 180.f), Rng.FRandRange(-120.f, 120.f));
			APointLight* PL = W->SpawnActor<APointLight>(P, FRotator::ZeroRotator);
			if (PL)
			{
				UPointLightComponent* C = Cast<UPointLightComponent>(PL->GetLightComponent());
				if (C)
				{
					C->SetMobility(EComponentMobility::Movable);
					C->SetIntensity(Rng.FRandRange(60.f, 220.f));
					C->SetAttenuationRadius(420.f);
					// Mostly cool blue with the occasional warmer accent (mineral)
					const bool bWarm = Rng.FRand() < 0.18f;
					C->SetLightColor(bWarm
						? FLinearColor(1.0f, 0.65f, 0.4f)
						: FLinearColor(0.35f, 0.7f, 1.0f));
					C->SetCastShadows(false);
					C->SetVolumetricScatteringIntensity(1.5f);
				}
			}
		}
	}

	// 6) Horror director — fires authored beats at spine progress / dive time.
	{
		Horror = W->SpawnActor<AHorrorDirector>();
		if (Horror)
		{
			auto AddBeat = [this](FName Id, float U, float T, EHorrorIntensity I,
				const TCHAR* Label, const TCHAR* Audio, const TCHAR* Haptic)
			{
				FHorrorBeat B;
				B.Id = Id;
				B.MinSpineU = U;
				B.MinDiveSeconds = T;
				B.Intensity = I;
				B.Label = Label;
				B.AudioId = Audio;
				B.HapticPattern = Haptic;
				B.bOneShot = true;
				Horror->Beats.Add(B);
			};
			// Spec §9 authored beats, mapped to our 5-area spine:
			AddBeat(TEXT("BEAT_DistantClick"), 0.f, 90.f, EHorrorIntensity::Low,    TEXT("CAUTION"),       TEXT("distant_click"), TEXT("tap"));
			AddBeat(TEXT("BEAT_LineTwitch"),   0.18f, 0.f, EHorrorIntensity::Low,    TEXT("LINE TWITCH"),   TEXT("line_twitch"),   TEXT("tap"));
			AddBeat(TEXT("BEAT_VahlCutter"),   0.22f, 0.f, EHorrorIntensity::Medium, TEXT("VAHL'S CUTTER"), TEXT("metal_clink"),   TEXT("warn"));
			AddBeat(TEXT("BEAT_VahlTank"),     0.32f, 0.f, EHorrorIntensity::Medium, TEXT("VAHL'S TANK"),   TEXT("bubbles_long"),  TEXT("warn"));
			AddBeat(TEXT("BEAT_LineCut"),      0.50f, 0.f, EHorrorIntensity::Climax, TEXT("LINE CUT — NO RETURN"), TEXT("line_cut"), TEXT("critical"));
			AddBeat(TEXT("BEAT_LightFlicker"), 0.72f, 0.f, EHorrorIntensity::High,   TEXT("LIGHT FLICKER"), TEXT("light_pop"),     TEXT("warn"));
			AddBeat(TEXT("BEAT_VahlBody"),     0.84f, 0.f, EHorrorIntensity::Climax, TEXT("VAHL'S BODY"),   TEXT("low_drone"),     TEXT("alarm"));
		}
	}

	// 6.5) Air pockets at the chamber ceilings — surface here to refill O2.
	if (Tunnel)
	{
		const float PocketUs[] = { 0.10f, 0.32f, 0.62f };  // entrance pool, cathedral, deep chamber 2
		for (float U : PocketUs)
		{
			FVector PocketLoc = Tunnel->GetSpinePointWorld(U);
			PocketLoc.Z += 220.f;     // float them at the ceiling of the chamber
			W->SpawnActor<AAirPocket>(PocketLoc, FRotator::ZeroRotator);
		}
	}

	// 6a) Vahl / slate recovery objective in the SUMP at U≈0.86
	if (Tunnel)
	{
		const FVector SlateLoc = Tunnel->GetSpinePointWorld(0.86f);
		W->SpawnActor<ASlateRecoveryTrigger>(SlateLoc, FRotator::ZeroRotator);
	}

	// 6b) Exit goal at the far end of the tunnel — only counts as ESCAPED
	//     after NotifySlateRecovered has fired.
	if (Tunnel)
	{
		const FVector ExitWorld = Tunnel->ExitPoint;
		W->SpawnActor<ACaveExitTrigger>(ExitWorld, FRotator::ZeroRotator);
	}

	// 7) Player at the cave entrance, slightly inset along the spine.
	//    The default GameMode flow already auto-spawns our DefaultPawnClass
	//    (ACaveDivingCharacter) at level load. Reposition that pawn instead
	//    of spawning a second one — otherwise the auto-spawned one becomes
	//    an orphaned floating actor.
	{
		FVector SpawnLoc = FVector(0.f, 0.f, 100.f);
		FRotator SpawnRot = FRotator::ZeroRotator;
		if (Tunnel)
		{
			const FVector A = Tunnel->GetSpinePointWorld(0.0f);
			const FVector B = Tunnel->GetSpinePointWorld(0.02f);
			const FVector Dir = (B - A).GetSafeNormal();
			SpawnLoc = A + Dir * SpawnInsetCm;
			SpawnRot = Dir.Rotation();
		}

		APlayerController* PC = UGameplayStatics::GetPlayerController(W, 0);
		APawn* Existing = PC ? PC->GetPawn() : nullptr;
		if (Existing)
		{
			Existing->SetActorLocationAndRotation(SpawnLoc, SpawnRot, false, nullptr, ETeleportType::TeleportPhysics);
			if (PC) PC->SetControlRotation(SpawnRot);
		}
		else if (PC)
		{
			FActorSpawnParameters P; P.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			ACaveDivingCharacter* Player = W->SpawnActor<ACaveDivingCharacter>(SpawnLoc, SpawnRot, P);
			if (Player) PC->Possess(Player);
		}
	}
}
