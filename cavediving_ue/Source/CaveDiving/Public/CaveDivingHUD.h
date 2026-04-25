#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "CaveDivingHUD.generated.h"

UCLASS()
class CAVEDIVING_API ACaveDivingHUD : public AHUD
{
	GENERATED_BODY()
public:
	virtual void DrawHUD() override;

private:
	void DrawCenterBanner(const FString& Text, const FLinearColor& Color);
	void DrawPauseOverlay();
};
