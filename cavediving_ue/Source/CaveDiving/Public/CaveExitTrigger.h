#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "CaveExitTrigger.generated.h"

class USphereComponent;
class UPointLightComponent;

/**
 * Goal volume placed at the end of the procedural cave. When the player
 * overlaps it, the GameMode's "ESCAPED" state is set and the HUD shows
 * the win banner.
 */
UCLASS()
class CAVEDIVING_API ACaveExitTrigger : public AActor
{
	GENERATED_BODY()
public:
	ACaveExitTrigger();

	UPROPERTY(VisibleAnywhere) USphereComponent* Sphere = nullptr;
	UPROPERTY(VisibleAnywhere) UPointLightComponent* GuideLight = nullptr;

	UFUNCTION() void OnOverlap(UPrimitiveComponent* OverlappedComp, AActor* Other,
		UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& Sweep);

	bool bReached = false;
};
