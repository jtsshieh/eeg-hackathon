#include "CaveDivingHUD.h"
#include "CaveDivingGameMode.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Kismet/GameplayStatics.h"

void ACaveDivingHUD::DrawHUD()
{
	Super::DrawHUD();
	if (!Canvas) return;

	const float W = Canvas->SizeX;
	const float H = Canvas->SizeY;

	// AHUD::DrawHUD continues running while the world is paused — that's how
	// the pause overlay shows up on top.
	const bool bPaused = UGameplayStatics::IsGamePaused(this);

	ACaveDivingGameMode* GM = Cast<ACaveDivingGameMode>(UGameplayStatics::GetGameMode(this));

	// In-game HUD is intentionally minimal: only the current objective.
	// All telemetry (gas, depth, dive time, NDL, air time, hand-connection
	// indicators) lives on the phone HUD over the BLE bridge — putting it
	// on-screen too pulls the player out of the simulation.
	if (GM)
	{
		const FString Obj = GM->IsSlateRecovered()
			? TEXT("OBJECTIVE: ESCAPE TO ENTRANCE")
			: TEXT("OBJECTIVE: RECOVER VAHL'S SLATE");
		float TW, TH; GetTextSize(Obj, TW, TH, GEngine->GetMediumFont(), 1.1f);
		DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.45f),
			(W - TW) * 0.5f - 12.f, 18.f, TW + 24.f, TH + 12.f);
		DrawText(Obj,
			GM->IsSlateRecovered() ? FLinearColor(0.6f, 1.0f, 0.7f) : FLinearColor(0.7f, 0.85f, 1.0f),
			(W - TW) * 0.5f, 22.f, GEngine->GetMediumFont(), 1.1f);
	}

	// Center banner — outcomes
	if (GM)
	{
		switch (GM->GetResult())
		{
			case EDiveResult::Escaped:
				DrawCenterBanner(TEXT("YOU ESCAPED THE CAVE"), FLinearColor(0.4f, 1.0f, 0.7f));
				break;
			case EDiveResult::Drowned:
				DrawCenterBanner(TEXT("OUT OF AIR"),           FLinearColor(1.0f, 0.3f, 0.3f));
				break;
			default: break;
		}
	}

	if (bPaused)
	{
		DrawPauseOverlay();
	}
}

void ACaveDivingHUD::DrawPauseOverlay()
{
	if (!Canvas) return;
	const float W = Canvas->SizeX;
	const float H = Canvas->SizeY;

	// Full-screen dim
	DrawRect(FLinearColor(0.f, 0.05f, 0.10f, 0.78f), 0.f, 0.f, W, H);

	// Title
	const FString Title(TEXT("PAUSED"));
	float TW, TH;
	GetTextSize(Title, TW, TH, GEngine->GetLargeFont(), 3.0f);
	const float TitleY = H * 0.30f;
	DrawText(Title, FLinearColor(0.65f, 0.85f, 1.0f),
		(W - TW) * 0.5f, TitleY, GEngine->GetLargeFont(), 3.0f);

	// Subtitle
	const FString Subtitle(TEXT("DIVE SUSPENDED"));
	GetTextSize(Subtitle, TW, TH, GEngine->GetMediumFont(), 1.2f);
	DrawText(Subtitle, FLinearColor(0.55f, 0.75f, 0.95f),
		(W - TW) * 0.5f, TitleY + 80.f, GEngine->GetMediumFont(), 1.2f);

	// Help text — list of controls and how to resume
	struct FLine { FString Text; float Scale; };
	const FLine Lines[] = {
		{ TEXT("ESC          resume dive"),        1.0f },
		{ TEXT("WASD         swim / strafe"),      1.0f },
		{ TEXT("MOUSE        look"),               1.0f },
		{ TEXT("SPACE        breathe in (rise)"),  1.0f },
		{ TEXT("LEFT SHIFT   breathe out (sink)"), 1.0f },
		{ TEXT("R            re-centre yaw"),      1.0f },
	};
	float Y = TitleY + 160.f;
	for (const FLine& L : Lines)
	{
		GetTextSize(L.Text, TW, TH, GEngine->GetMediumFont(), L.Scale);
		DrawText(L.Text, FLinearColor(0.85f, 0.92f, 0.98f),
			(W - TW) * 0.5f, Y, GEngine->GetMediumFont(), L.Scale);
		Y += TH + 8.f;
	}

	// Footer
	const FString Footer(TEXT("press ESC to resume"));
	GetTextSize(Footer, TW, TH, GEngine->GetSmallFont(), 1.2f);
	DrawText(Footer, FLinearColor(0.45f, 0.65f, 0.85f),
		(W - TW) * 0.5f, H - 80.f, GEngine->GetSmallFont(), 1.2f);
}

void ACaveDivingHUD::DrawCenterBanner(const FString& Text, const FLinearColor& Color)
{
	if (!Canvas) return;
	float TW, TH;
	GetTextSize(Text, TW, TH, GEngine->GetLargeFont(), 2.0f);
	const float X = (Canvas->SizeX - TW) * 0.5f;
	const float Y = (Canvas->SizeY - TH) * 0.5f;
	DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.65f), X - 24.f, Y - 16.f, TW + 48.f, TH + 32.f);
	DrawText(Text, Color, X, Y, GEngine->GetLargeFont(), 2.0f);
}
