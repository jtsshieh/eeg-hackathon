#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SlateRecoveryTrigger.generated.h"

class USphereComponent;
class UPointLightComponent;

/**
 * Vahl's body / slate site. The player must overlap this trigger to recover
 * the slate; once recovered, the cave's exit trigger becomes a valid escape.
 * Renders a small dim point light + flickering "slate-glow" so the player
 * can spot it through the volumetric fog.
 */
UCLASS()
class CAVEDIVING_API ASlateRecoveryTrigger : public AActor
{
	GENERATED_BODY()
public:
	ASlateRecoveryTrigger();

	UPROPERTY(VisibleAnywhere) USphereComponent*       Sphere    = nullptr;
	UPROPERTY(VisibleAnywhere) UPointLightComponent*   BodyGlow  = nullptr;
	UPROPERTY(VisibleAnywhere) UPointLightComponent*   SlateGlow = nullptr;

	UFUNCTION() void OnOverlap(UPrimitiveComponent* OverlappedComp, AActor* Other,
		UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& Sweep);

	virtual void Tick(float DeltaSeconds) override;

	bool bRecovered = false;
private:
	float FlickerAccum = 0.f;
};
