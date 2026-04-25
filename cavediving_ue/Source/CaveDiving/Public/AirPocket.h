#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "AirPocket.generated.h"

class USphereComponent;
class UPointLightComponent;

/**
 * A pocket of trapped air at the ceiling of a cave chamber. The player can
 * surface above the pocket's water-line to refill O2. Visually a soft warm
 * glow at the ceiling so the player can spot it through the fog.
 *
 * Geometry: a sphere overlap volume. Inside the sphere AND above the
 * relative water-line Z, GameMode applies a regen rate to the oxygen tank.
 */
UCLASS()
class CAVEDIVING_API AAirPocket : public AActor
{
	GENERATED_BODY()
public:
	AAirPocket();
	virtual void Tick(float DeltaSeconds) override;

	UPROPERTY(VisibleAnywhere) USphereComponent*     Volume      = nullptr;
	UPROPERTY(VisibleAnywhere) UPointLightComponent* CeilingGlow = nullptr;

	/** Z (in actor-relative space) above which the player is breathing air.
	 *  Below the line they're still submerged in water. */
	UPROPERTY(EditAnywhere, Category="AirPocket") float WaterLineZ = 0.f;

	/** O2 seconds restored per real second of breathing. */
	UPROPERTY(EditAnywhere, Category="AirPocket") float RegenPerSec = 12.f;

	/** Was the player breathing this pocket on the last tick? */
	bool bPlayerBreathing = false;
};
