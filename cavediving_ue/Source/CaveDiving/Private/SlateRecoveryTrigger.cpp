#include "SlateRecoveryTrigger.h"
#include "Components/SphereComponent.h"
#include "Components/PointLightComponent.h"
#include "CaveDivingCharacter.h"
#include "CaveDivingGameMode.h"
#include "Kismet/GameplayStatics.h"

ASlateRecoveryTrigger::ASlateRecoveryTrigger()
{
	PrimaryActorTick.bCanEverTick = true;

	Sphere = CreateDefaultSubobject<USphereComponent>(TEXT("Sphere"));
	Sphere->InitSphereRadius(160.f);
	Sphere->SetCollisionProfileName(TEXT("OverlapAllDynamic"));
	RootComponent = Sphere;

	// Vahl's primary dive light, still on, dim and red — the visual
	// reference the player is searching for through the fog.
	BodyGlow = CreateDefaultSubobject<UPointLightComponent>(TEXT("BodyGlow"));
	BodyGlow->SetupAttachment(RootComponent);
	BodyGlow->SetIntensityUnits(ELightUnits::Candelas);
	BodyGlow->SetIntensity(50.f);
	BodyGlow->SetAttenuationRadius(900.f);
	BodyGlow->SetLightColor(FLinearColor(1.0f, 0.55f, 0.35f));   // dim warm
	BodyGlow->SetVolumetricScatteringIntensity(2.0f);
	BodyGlow->SetCastShadows(false);

	// Slate / data pad — soft cyan flicker, narrow attenuation
	SlateGlow = CreateDefaultSubobject<UPointLightComponent>(TEXT("SlateGlow"));
	SlateGlow->SetupAttachment(RootComponent);
	SlateGlow->SetRelativeLocation(FVector(40.f, 0.f, 20.f));
	SlateGlow->SetIntensityUnits(ELightUnits::Candelas);
	SlateGlow->SetIntensity(8.f);
	SlateGlow->SetAttenuationRadius(280.f);
	SlateGlow->SetLightColor(FLinearColor(0.45f, 0.85f, 1.0f));
	SlateGlow->SetCastShadows(false);

	Sphere->OnComponentBeginOverlap.AddDynamic(this, &ASlateRecoveryTrigger::OnOverlap);
}

void ASlateRecoveryTrigger::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	// Flicker the slate light so it reads as a working device, not a static prop.
	FlickerAccum += DeltaSeconds;
	const float t = FlickerAccum;
	const float baseI = bRecovered ? 0.f : 8.f;
	const float wobble = 0.5f + 0.5f * FMath::Sin(t * 7.3f) * FMath::Sin(t * 0.91f);
	if (SlateGlow) SlateGlow->SetIntensity(baseI * (0.6f + 0.5f * wobble));
}

void ASlateRecoveryTrigger::OnOverlap(UPrimitiveComponent*, AActor* Other,
	UPrimitiveComponent*, int32, bool, const FHitResult&)
{
	if (bRecovered) return;
	if (!Cast<ACaveDivingCharacter>(Other)) return;

	bRecovered = true;
	if (ACaveDivingGameMode* GM = Cast<ACaveDivingGameMode>(UGameplayStatics::GetGameMode(this)))
	{
		GM->NotifySlateRecovered();
	}
}
