#include "CaveExitTrigger.h"
#include "Components/SphereComponent.h"
#include "Components/PointLightComponent.h"
#include "CaveDivingCharacter.h"
#include "CaveDivingGameMode.h"
#include "Kismet/GameplayStatics.h"

ACaveExitTrigger::ACaveExitTrigger()
{
	PrimaryActorTick.bCanEverTick = false;

	Sphere = CreateDefaultSubobject<USphereComponent>(TEXT("Sphere"));
	Sphere->InitSphereRadius(220.f);
	Sphere->SetCollisionProfileName(TEXT("OverlapAllDynamic"));
	RootComponent = Sphere;

	// Bright inviting greenish glow visible through the fog as a "way out" beacon.
	GuideLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("GuideLight"));
	GuideLight->SetupAttachment(RootComponent);
	GuideLight->SetIntensity(60000.f);
	GuideLight->SetAttenuationRadius(2200.f);
	GuideLight->SetLightColor(FLinearColor(0.55f, 1.0f, 0.85f));   // teal-green daylight
	GuideLight->SetVolumetricScatteringIntensity(4.f);
	GuideLight->SetCastShadows(false);

	Sphere->OnComponentBeginOverlap.AddDynamic(this, &ACaveExitTrigger::OnOverlap);
}

void ACaveExitTrigger::OnOverlap(UPrimitiveComponent*, AActor* Other,
	UPrimitiveComponent*, int32, bool, const FHitResult&)
{
	if (bReached) return;
	if (!Cast<ACaveDivingCharacter>(Other)) return;

	bReached = true;
	if (ACaveDivingGameMode* GM = Cast<ACaveDivingGameMode>(UGameplayStatics::GetGameMode(this)))
	{
		GM->NotifyEscaped();
	}
}
