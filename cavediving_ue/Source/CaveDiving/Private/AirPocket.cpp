#include "AirPocket.h"
#include "Components/SphereComponent.h"
#include "Components/PointLightComponent.h"
#include "CaveDivingCharacter.h"
#include "CaveDivingGameMode.h"
#include "Kismet/GameplayStatics.h"

AAirPocket::AAirPocket()
{
	PrimaryActorTick.bCanEverTick = true;

	Volume = CreateDefaultSubobject<USphereComponent>(TEXT("Volume"));
	Volume->InitSphereRadius(260.f);
	Volume->SetCollisionProfileName(TEXT("OverlapAllDynamic"));
	RootComponent = Volume;

	// Bright warm "way up" beacon at the dome ceiling — visible through fog,
	// reads as "there's air up there" without needing a UI label.
	CeilingGlow = CreateDefaultSubobject<UPointLightComponent>(TEXT("CeilingGlow"));
	CeilingGlow->SetupAttachment(RootComponent);
	CeilingGlow->SetRelativeLocation(FVector(0.f, 0.f, 200.f));
	CeilingGlow->SetIntensityUnits(ELightUnits::Candelas);
	CeilingGlow->SetIntensity(35.f);
	CeilingGlow->SetAttenuationRadius(900.f);
	CeilingGlow->SetLightColor(FLinearColor(1.0f, 0.85f, 0.55f));
	CeilingGlow->SetVolumetricScatteringIntensity(2.5f);
	CeilingGlow->SetCastShadows(false);
}

void AAirPocket::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	bPlayerBreathing = false;
	APawn* P = UGameplayStatics::GetPlayerPawn(this, 0);
	if (!P) return;

	// Inside the overlap sphere?
	const FVector PawnLoc = P->GetActorLocation();
	const FVector PocketLoc = GetActorLocation();
	const float DSq = FVector::DistSquared(PawnLoc, PocketLoc);
	if (!Volume) return;
	const float R = Volume->GetScaledSphereRadius();
	if (DSq > R * R) return;

	// Above the water-line? Only THEN are they breathing real air.
	if (PawnLoc.Z < PocketLoc.Z + WaterLineZ) return;

	bPlayerBreathing = true;

	if (ACaveDivingGameMode* GM = Cast<ACaveDivingGameMode>(UGameplayStatics::GetGameMode(this)))
	{
		GM->RefillOxygen(RegenPerSec * DeltaSeconds);
	}
}
