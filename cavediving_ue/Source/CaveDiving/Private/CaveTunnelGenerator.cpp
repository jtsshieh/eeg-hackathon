#include "CaveTunnelGenerator.h"
#include "KismetProceduralMeshLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/ConstructorHelpers.h"

ACaveTunnelGenerator::ACaveTunnelGenerator()
{
	PrimaryActorTick.bCanEverTick = false;
	Mesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Mesh"));
	Mesh->bUseAsyncCooking = false;          // sync so collision is ready when player spawns
	Mesh->bUseComplexAsSimpleCollision = true;
	Mesh->SetCollisionProfileName(TEXT("BlockAll"));
	Mesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	RootComponent = Mesh;
}

void ACaveTunnelGenerator::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	BuildMesh();
}

void ACaveTunnelGenerator::BeginPlay()
{
	Super::BeginPlay();
	BuildMesh();
}

void ACaveTunnelGenerator::Regenerate() { BuildMesh(); }

// ---------- Spine ---------------------------------------------------------
//
// The tunnel meanders left/right and dips/rises along its length. We use simple
// trig sums seeded by `Seed` so the path is deterministic but varied.

// ---------- Spine path keyframes ----------------------------------------
//
// Real cenote / cave systems aren't a meandering tube — they have wide
// chambers, tight squeezes, vertical shafts, hard elbow turns, and sloping
// passages. We keyframe a sparse list of "stations" along U=[0..1], each
// with a position offset, radius multiplier, and twist, and Catmull-Rom
// interpolate between them at runtime. Hash-jittered offsets per Seed keep
// each playthrough varied.
//
// Every cave we generate now has, in order:
//   entry         - normal radius
//   wide chamber  - 2.2x radius
//   pinch elbow   - 0.45x radius + 90deg turn (a "Major" restriction)
//   plunge shaft  - vertical drop ~2500 cm, mid-radius
//   chamber       - 2.5x radius
//   crawlway      - 0.5x radius for ~15% of the length
//   ascending     - rises 1500 cm
//   exit          - widens to 1.8x for the exit beacon

namespace
{
	struct FStation { float U; FVector Offset; float RadiusScale; };

	// Named after the spec's 5-area spine.  ENTRANCE → PASSAGE A → CATHEDRAL
	// → SQUEEZE → SUMP, with Vahl's body + slate at U=0.86 (deep in the sump),
	// then a final ascent shaft and exit chamber back at the surface.
	static const FStation kBaseStations[] = {
		// ENTRANCE POOL (depth 0–3 m)
		{ 0.00f, FVector(    0.f,     0.f,     0.f),  1.0f },   // entry pool, where Vahl tied off
		{ 0.06f, FVector( 1300.f,   200.f,    20.f),  1.2f },   // ice-tube descent
		// PASSAGE A (3–12 m)
		{ 0.14f, FVector( 3000.f,   500.f,  -400.f),  1.0f },   // passage with Vahl's cutter
		{ 0.22f, FVector( 4600.f,  -400.f,  -700.f),  1.1f },
		// CATHEDRAL (chamber, 12–20 m)
		{ 0.32f, FVector( 6300.f, -1700.f, -1100.f),  2.4f },   // open dome — primary tank here
		// SQUEEZE — point of no return (line cut on exit side). Widened from
		// 0.40/0.55 to 0.62/0.70 so the per-ring noise (which scales with
		// MeanRadius, not local radius) can't punch the actual passage to a
		// width smaller than the player's collision capsule.
		{ 0.44f, FVector( 7600.f, -2700.f, -1700.f),  0.62f },
		{ 0.52f, FVector( 8200.f, -3000.f, -2200.f),  0.70f },
		// SUMP (chamber 2 → deep) – widens, then tightens around Vahl
		{ 0.62f, FVector( 9400.f, -2400.f, -3000.f),  2.0f },   // deep chamber 2
		{ 0.74f, FVector(10800.f, -1500.f, -3700.f),  1.2f },
		{ 0.86f, FVector(11600.f,  -200.f, -4100.f),  1.5f },   // Vahl's body / slate recovery
		// ASCENT shaft + EXIT chamber back to surface
		{ 0.92f, FVector(11800.f,   900.f, -2400.f),  1.0f },
		{ 1.00f, FVector(12200.f,  1700.f,  -800.f),  1.7f },   // exit chamber
	};

	// Catmull-Rom on the 4 nearest stations
	FVector CatmullRom(const FVector& p0, const FVector& p1, const FVector& p2, const FVector& p3, float t)
	{
		const float t2 = t*t;
		const float t3 = t2*t;
		return 0.5f * (
			(2.f * p1) +
			(-p0 + p2) * t +
			(2.f*p0 - 5.f*p1 + 4.f*p2 - p3) * t2 +
			(-p0 + 3.f*p1 - 3.f*p2 + p3) * t3
		);
	}

	float CatmullRomScalar(float a, float b, float c, float d, float t)
	{
		const float t2 = t*t;
		const float t3 = t2*t;
		return 0.5f * (
			(2.f * b) +
			(-a + c) * t +
			(2.f*a - 5.f*b + 4.f*c - d) * t2 +
			(-a + 3.f*b - 3.f*c + d) * t3
		);
	}
}

FVector ACaveTunnelGenerator::SpinePoint(float U) const
{
	const int32 NumStations = sizeof(kBaseStations) / sizeof(kBaseStations[0]);
	U = FMath::Clamp(U, 0.f, 1.f);

	// Seed-based offset to vary the cave between runs.
	auto Jitter = [&](int32 idx) -> FVector
	{
		const float h1 = FMath::Sin(idx*12.9898f + Seed*0.0173f) * 43758.5453f;
		const float h2 = FMath::Sin(idx*78.2330f + Seed*0.0911f) * 43758.5453f;
		const float h3 = FMath::Sin(idx*37.7190f + Seed*0.0237f) * 43758.5453f;
		return FVector(
			(h1 - FMath::FloorToFloat(h1) - 0.5f) * 800.f,
			(h2 - FMath::FloorToFloat(h2) - 0.5f) * 800.f,
			(h3 - FMath::FloorToFloat(h3) - 0.5f) * 400.f);
	};

	// Find the segment U falls into
	int32 i = 0;
	while (i < NumStations - 1 && kBaseStations[i + 1].U < U) ++i;
	const int32 i0 = FMath::Clamp(i - 1, 0, NumStations - 1);
	const int32 i1 = FMath::Clamp(i,     0, NumStations - 1);
	const int32 i2 = FMath::Clamp(i + 1, 0, NumStations - 1);
	const int32 i3 = FMath::Clamp(i + 2, 0, NumStations - 1);

	const float u0 = kBaseStations[i1].U;
	const float u1 = kBaseStations[i2].U;
	const float t = (u1 > u0 + 1e-6f) ? (U - u0) / (u1 - u0) : 0.f;

	const FVector p0 = kBaseStations[i0].Offset + Jitter(i0);
	const FVector p1 = kBaseStations[i1].Offset + Jitter(i1);
	const FVector p2 = kBaseStations[i2].Offset + Jitter(i2);
	const FVector p3 = kBaseStations[i3].Offset + Jitter(i3);

	FVector P = CatmullRom(p0, p1, p2, p3, t);

	// Add high-frequency wiggle so the path isn't a polished spline
	P.Y += 250.f * FMath::Sin(U * 47.f + Seed * 0.41f);
	P.Z += 180.f * FMath::Sin(U * 31.f + Seed * 0.73f);
	return P;
}

FVector ACaveTunnelGenerator::SpineTangent(float U) const
{
	const float h = 1.5e-3f;
	const FVector A = SpinePoint(FMath::Clamp(U - h, 0.f, 1.f));
	const FVector B = SpinePoint(FMath::Clamp(U + h, 0.f, 1.f));
	const FVector T = (B - A).GetSafeNormal();
	return T.IsNearlyZero(1e-3f) ? FVector::ForwardVector : T;
}

float ACaveTunnelGenerator::RadiusAt(float U) const
{
	const int32 NumStations = sizeof(kBaseStations) / sizeof(kBaseStations[0]);
	U = FMath::Clamp(U, 0.f, 1.f);

	int32 i = 0;
	while (i < NumStations - 1 && kBaseStations[i + 1].U < U) ++i;
	const int32 i0 = FMath::Clamp(i - 1, 0, NumStations - 1);
	const int32 i1 = FMath::Clamp(i,     0, NumStations - 1);
	const int32 i2 = FMath::Clamp(i + 1, 0, NumStations - 1);
	const int32 i3 = FMath::Clamp(i + 2, 0, NumStations - 1);

	const float u0 = kBaseStations[i1].U;
	const float u1 = kBaseStations[i2].U;
	const float t = (u1 > u0 + 1e-6f) ? (U - u0) / (u1 - u0) : 0.f;

	const float scale = CatmullRomScalar(
		kBaseStations[i0].RadiusScale,
		kBaseStations[i1].RadiusScale,
		kBaseStations[i2].RadiusScale,
		kBaseStations[i3].RadiusScale, t);

	// High-frequency radius noise so even uniform sections aren't perfectly
	// round in cross-section
	const float noise = 0.10f * FMath::Sin(U * 73.f + Seed * 0.31f)
	                  + 0.05f * FMath::Sin(U * 191.f + Seed * 0.83f);

	return FMath::Max(MeanRadius * (scale + noise), MeanRadius * 0.32f);
}

// ---------- Cheap fractal noise -----------------------------------------
// 3-octave value-noise via FMath::PerlinNoise1D on a hashed coord; good enough
// to give the rock a non-repeating bumpy character without a real texture lookup.
float ACaveTunnelGenerator::FractalNoise(float X, float Y, float Z) const
{
	auto Hash = [](float a, float b, float c, int32 S) -> float
	{
		const float v = FMath::Sin(a*12.9898f + b*78.233f + c*37.719f + S*0.0173f) * 43758.5453f;
		return v - FMath::FloorToFloat(v); // [0,1)
	};

	float Sum = 0.f;
	float Amp = 0.5f;
	float Freq = 0.005f;
	for (int32 i = 0; i < 3; ++i)
	{
		Sum += Amp * (Hash(X*Freq, Y*Freq, Z*Freq, Seed + i*7) - 0.5f);
		Amp *= 0.55f;
		Freq *= 2.13f;
	}
	return Sum;
}

// ---------- Mesh build ---------------------------------------------------

void ACaveTunnelGenerator::BuildMesh()
{
	if (!Mesh) return;
	Mesh->ClearAllMeshSections();

	const int32 N = FMath::Max(8, RingCount);
	const int32 V = FMath::Max(6, RingVerts);

	TArray<FVector>  Verts;
	TArray<FVector>  Normals;
	TArray<FVector2D> UVs;
	TArray<int32>    Tris;
	TArray<FProcMeshTangent> Tangents;
	TArray<FLinearColor> Colors;

	Verts.Reserve(N * V);
	Normals.Reserve(N * V);
	UVs.Reserve(N * V);
	Tangents.Reserve(N * V);
	Colors.Reserve(N * V);
	Tris.Reserve(N * V * 6);

	FVector PrevUp = FVector::UpVector;

	for (int32 r = 0; r < N; ++r)
	{
		const float U = (float)r / (float)(N - 1);
		const FVector C = SpinePoint(U);
		FVector T = SpineTangent(U);
		if (!T.IsNormalized()) T = FVector::ForwardVector;

		// Parallel-transport an "up" vector along the spine to avoid twist.
		FVector Up = PrevUp - T * FVector::DotProduct(PrevUp, T);
		if (Up.IsNearlyZero(1e-3f))
		{
			Up = FVector::CrossProduct(T, FVector::RightVector).GetSafeNormal();
			if (Up.IsNearlyZero(1e-3f))
				Up = FVector::CrossProduct(T, FVector::ForwardVector).GetSafeNormal();
		}
		Up.Normalize();
		const FVector Right = FVector::CrossProduct(T, Up).GetSafeNormal();
		PrevUp = Up;

		const float R = RadiusAt(U);

		// Per-ring asymmetric squash so cross-sections aren't perfect circles
		const float Squash = 1.f + 0.30f * FMath::Sin(U * 17.f + Seed * 0.41f);
		const float Phase  = 0.7f * FMath::Sin(U * 13.f + Seed * 0.19f);

		for (int32 i = 0; i < V; ++i)
		{
			const float Theta = (float)i / (float)V * (2.f * PI);
			FVector Dir = FMath::Cos(Theta + Phase) * Up * Squash
			            + FMath::Sin(Theta + Phase) * Right / Squash;
			Dir.Normalize();

			// Two-octave radial displacement: macro shape + fine detail. The
			// per-ring noise amplitude scales with the LOCAL radius (R), not
			// MeanRadius — otherwise tight squeeze sections get punched to
			// sub-player-capsule widths and the player becomes stuck.
			const float Bump1 = FractalNoise(C.X + Dir.X * 80.f,
			                                 C.Y + Dir.Y * 80.f,
			                                 C.Z + Dir.Z * 80.f);
			const float Bump2 = FractalNoise(C.X * 3.1f + Dir.X * 220.f,
			                                 C.Y * 3.1f + Dir.Y * 220.f,
			                                 C.Z * 3.1f + Dir.Z * 220.f);
			const float LocalNoiseAmp = RingNoise * FMath::Clamp(R / MeanRadius, 0.4f, 1.2f);
			const float LocalR = R + LocalNoiseAmp * (4.f * Bump1 + 1.5f * Bump2);
			const FVector P = C + Dir * LocalR;

			Verts.Add(P);
			Normals.Add(-Dir);                             // placeholder; real normals computed below
			// Tile the texture so it stays roughly square across both axes,
			// scaled by the cross-section radius and by the cumulative
			// approximate cave length.
			const float UtileAround = (float)i / (float)V * (2.f * PI * MeanRadius / 220.f);
			const float UtileAlong  = U * 80.f;
			UVs.Add(FVector2D(UtileAround, UtileAlong));
			Tangents.Add(FProcMeshTangent(T, false));
			const float AO = FMath::Clamp(LocalR / MeanRadius, 0.55f, 1.05f);
			Colors.Add(FLinearColor(AO * 0.95f, AO * 0.92f, AO * 0.90f, 1.f));
		}
	}

	// Triangle strip joining ring r to ring r+1 — single-sided, INWARD-facing.
	// Camera is inside the tube, so the visible face must be the one whose
	// vertex order is CCW from inside (UE/Metal default front face).
	for (int32 r = 0; r < N - 1; ++r)
	{
		for (int32 i = 0; i < V; ++i)
		{
			const int32 i0 = r * V + i;
			const int32 i1 = r * V + (i + 1) % V;
			const int32 i2 = (r + 1) * V + i;
			const int32 i3 = (r + 1) * V + (i + 1) % V;
			Tris.Add(i0); Tris.Add(i1); Tris.Add(i2);
			Tris.Add(i1); Tris.Add(i3); Tris.Add(i2);
		}
	}

	// Replace the radial placeholder normals with real face-averaged smooth
	// normals derived from the displaced surface. Without this the mesh is
	// shaded as a perfect tube no matter how lumpy it actually is.
	{
		TArray<FVector> Accum; Accum.Init(FVector::ZeroVector, Verts.Num());
		for (int32 t = 0; t + 2 < Tris.Num(); t += 3)
		{
			const int32 ia = Tris[t], ib = Tris[t+1], ic = Tris[t+2];
			const FVector& A = Verts[ia]; const FVector& B = Verts[ib]; const FVector& C2 = Verts[ic];
			const FVector FN = FVector::CrossProduct(B - A, C2 - A).GetSafeNormal();
			Accum[ia] += FN; Accum[ib] += FN; Accum[ic] += FN;
		}
		for (int32 i = 0; i < Normals.Num(); ++i)
		{
			Normals[i] = Accum[i].GetSafeNormal(1e-3f, -Normals[i]);  // inward fallback
		}
	}

	Mesh->CreateMeshSection_LinearColor(0, Verts, Tris, Normals, UVs, Colors, Tangents, true);

	// Wall material:
	//   1) explicitly assigned WallMaterial (designer override) — wins
	//   2) /Game/Materials/M_CavernWalls — a textured PBR material assembled
	//      from PNGs by Content/Python/init_unreal.py at editor startup
	//   3) tinted BasicShapeMaterial dynamic instance — last-resort fallback
	UMaterialInterface* Mat = WallMaterial;
	if (!Mat)
	{
		Mat = LoadObject<UMaterialInterface>(nullptr,
			TEXT("/Game/Materials/M_CavernWalls.M_CavernWalls"));
	}
	if (!Mat)
	{
		UMaterial* Base = LoadObject<UMaterial>(nullptr,
			TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
		if (Base)
		{
			UMaterialInstanceDynamic* MID = UMaterialInstanceDynamic::Create(Base, this);
			const FLinearColor RockTint(0.22f, 0.19f, 0.16f);
			MID->SetVectorParameterValue(TEXT("Color"),     RockTint);
			MID->SetVectorParameterValue(TEXT("BaseColor"), RockTint);
			MID->SetScalarParameterValue(TEXT("Roughness"), 0.88f);
			MID->SetScalarParameterValue(TEXT("Metallic"),  0.0f);
			Mat = MID;
		}
	}
	if (Mat) Mesh->SetMaterial(0, Mat);

	// ---------- Stalactites / stalagmites (mesh section 1) ----------
	// Spawn cone-stub geometry hanging from the upper half of the tunnel and
	// rising from the lower half at deterministic positions along the spine.
	{
		TArray<FVector> SVerts; TArray<int32> STris; TArray<FVector> SNormals;
		TArray<FVector2D> SUVs; TArray<FProcMeshTangent> STangents; TArray<FLinearColor> SColors;

		FRandomStream Rng(Seed ^ 0x57AC7);
		const int32 ConeSides = 6;

		for (int32 r = 4; r < N - 4; ++r)
		{
			if (Rng.FRand() > StalactiteDensity) continue;

			const float U = (float)r / (float)(N - 1);
			const FVector C = SpinePoint(U);
			FVector T = SpineTangent(U); if (!T.IsNormalized()) T = FVector::ForwardVector;
			FVector Up = FVector::UpVector - T * FVector::DotProduct(FVector::UpVector, T);
			if (Up.IsNearlyZero(1e-3f)) Up = FVector::CrossProduct(T, FVector::RightVector).GetSafeNormal();
			Up.Normalize();
			const FVector Right = FVector::CrossProduct(T, Up).GetSafeNormal();
			const float Radius = RadiusAt(U);

			const bool bDown = Rng.FRand() < 0.6f; // ceiling stalactite vs floor stalagmite
			const float Theta = Rng.FRandRange(-PI * 0.35f, PI * 0.35f) + (bDown ? 0.f : PI);
			const FVector RootDir = (FMath::Cos(Theta) * Up + FMath::Sin(Theta) * Right).GetSafeNormal();
			const FVector RootPos = C + RootDir * Radius * 0.94f;
			const float Length = StalactiteLength * Rng.FRandRange(0.55f, 1.4f);
			const float BaseR  = Length * Rng.FRandRange(0.18f, 0.32f);
			const FVector TipPos = RootPos - RootDir * Length;

			const int32 BaseStart = SVerts.Num();
			for (int32 i = 0; i < ConeSides; ++i)
			{
				const float A = (float)i / (float)ConeSides * 2.f * PI;
				const FVector RingDir = (FMath::Cos(A) * T + FMath::Sin(A) * FVector::CrossProduct(RootDir, T).GetSafeNormal());
				const FVector RingVert = RootPos + RingDir * BaseR;
				SVerts.Add(RingVert);
				SNormals.Add((-RootDir + RingDir).GetSafeNormal());
				SUVs.Add(FVector2D((float)i / (float)ConeSides, 0.f));
				STangents.Add(FProcMeshTangent(T, false));
				SColors.Add(FLinearColor(0.7f, 0.7f, 0.75f, 1.f));
			}
			const int32 TipIdx = SVerts.Num();
			SVerts.Add(TipPos);
			SNormals.Add(-RootDir);
			SUVs.Add(FVector2D(0.5f, 1.f));
			STangents.Add(FProcMeshTangent(T, false));
			SColors.Add(FLinearColor(0.6f, 0.6f, 0.65f, 1.f));

			for (int32 i = 0; i < ConeSides; ++i)
			{
				const int32 a = BaseStart + i;
				const int32 b = BaseStart + ((i + 1) % ConeSides);
				// Both sides — stalactites are thin and the player passes around them
				STris.Add(a); STris.Add(b); STris.Add(TipIdx);
				STris.Add(a); STris.Add(TipIdx); STris.Add(b);
			}
		}

		if (SVerts.Num() > 0)
		{
			Mesh->CreateMeshSection_LinearColor(1, SVerts, STris, SNormals, SUVs, SColors, STangents, true);
			if (Mat) Mesh->SetMaterial(1, Mat);
		}
	}

	// ---------- Side branches (mesh section 2..N) ----------
	// Dead-end passages branching off the main spine — gives the player
	// somewhere to get lost. Each branch is its own short procedural tube.
	for (int32 b = 0; b < BranchAtU.Num(); ++b)
	{
		const float U = BranchAtU[b];
		BuildSideBranch(2 + b, U, Seed * 31 + b * 7919, Mat);
	}

	// Cache spine endpoints for the GameMode (player spawn + exit trigger).
	EntryPoint = GetActorTransform().TransformPosition(SpinePoint(0.f));
	ExitPoint  = GetActorTransform().TransformPosition(SpinePoint(1.f));
}

void ACaveTunnelGenerator::BuildSideBranch(int32 SectionIdx, float SpawnU,
	int32 BranchSeed, UMaterialInterface* Mat)
{
	if (!Mesh) return;

	const int32 N = FMath::Max(8, BranchRings);
	const int32 V = FMath::Max(6, RingVerts / 2);    // smaller passage, fewer verts
	FRandomStream Rng(BranchSeed);

	const FVector Origin       = SpinePoint(SpawnU);
	const FVector MainTangent  = SpineTangent(SpawnU);

	// Pick a perpendicular direction with a random tilt
	FVector Up    = FVector::UpVector - MainTangent * FVector::DotProduct(FVector::UpVector, MainTangent);
	if (Up.IsNearlyZero(1e-3f)) Up = FVector::CrossProduct(MainTangent, FVector::RightVector).GetSafeNormal();
	Up.Normalize();
	const FVector Right = FVector::CrossProduct(MainTangent, Up).GetSafeNormal();

	const float SideAngle = Rng.FRandRange(-PI * 0.45f, PI * 0.45f);
	FVector BranchDir =
		Right * FMath::Cos(SideAngle) + Up * FMath::Sin(SideAngle * 0.4f) +
		MainTangent * Rng.FRandRange(-0.25f, 0.25f);
	BranchDir.Normalize();

	TArray<FVector> Verts; TArray<FVector> Normals; TArray<FVector2D> UVs;
	TArray<int32> Tris;    TArray<FProcMeshTangent> Tangents;
	TArray<FLinearColor> Colors;
	Verts.Reserve(N * V);
	Tris.Reserve(N * V * 6);

	FVector Cursor   = Origin;
	FVector LastUp   = Up;
	FVector LastTan  = BranchDir;

	for (int32 r = 0; r < N; ++r)
	{
		// Wiggle the path so it isn't a pencil-straight line
		const float Wiggle = 0.3f * FMath::Sin(r * 0.27f + BranchSeed * 0.011f);
		FVector Tan = (LastTan + Right * Wiggle * 0.3f
		                       + Up   * Wiggle * 0.15f).GetSafeNormal();
		Cursor += Tan * BranchSpacing;

		// Parallel-transport up-vector
		FVector RingUp = LastUp - Tan * FVector::DotProduct(LastUp, Tan);
		if (RingUp.IsNearlyZero(1e-3f))
		{
			RingUp = FVector::CrossProduct(Tan, FVector::RightVector).GetSafeNormal();
		}
		RingUp.Normalize();
		const FVector RingRight = FVector::CrossProduct(Tan, RingUp).GetSafeNormal();
		LastUp = RingUp;
		LastTan = Tan;

		// Branch radius: starts at the local spine radius and tapers to a small
		// closing cap at the end. Never narrower than 95cm so the player fits.
		const float t = (float)r / (float)(N - 1);
		const float StartR = MeanRadius * 0.85f;
		const float EndR   = MeanRadius * 0.30f;
		const float TaperR = FMath::Lerp(StartR, EndR, t * t);
		const float R = FMath::Max(TaperR, 95.f);

		for (int32 i = 0; i < V; ++i)
		{
			const float Theta = (float)i / (float)V * (2.f * PI);
			const FVector Dir = (FMath::Cos(Theta) * RingUp + FMath::Sin(Theta) * RingRight).GetSafeNormal();

			const float Bump = FractalNoise(Cursor.X + Dir.X * 70.f,
			                                Cursor.Y + Dir.Y * 70.f,
			                                Cursor.Z + Dir.Z * 70.f);
			const float LocalNoiseAmp = RingNoise * FMath::Clamp(R / MeanRadius, 0.4f, 1.0f);
			const float LocalR = R + LocalNoiseAmp * 3.f * Bump;
			const FVector P = Cursor + Dir * LocalR;

			Verts.Add(P);
			Normals.Add(-Dir);
			UVs.Add(FVector2D((float)i / (float)V * (2.f * PI * MeanRadius / 220.f),
			                  (float)r * BranchSpacing / 220.f));
			Tangents.Add(FProcMeshTangent(Tan, false));
			Colors.Add(FLinearColor(0.85f, 0.82f, 0.80f, 1.f));
		}
	}

	// Inward-facing winding (matches main tunnel)
	for (int32 r = 0; r < N - 1; ++r)
	{
		for (int32 i = 0; i < V; ++i)
		{
			const int32 i0 = r * V + i;
			const int32 i1 = r * V + (i + 1) % V;
			const int32 i2 = (r + 1) * V + i;
			const int32 i3 = (r + 1) * V + (i + 1) % V;
			Tris.Add(i0); Tris.Add(i1); Tris.Add(i2);
			Tris.Add(i1); Tris.Add(i3); Tris.Add(i2);
		}
	}

	// Cap the dead end so it doesn't open back into world space
	{
		const int32 Center = Verts.Num();
		Verts.Add(Cursor);
		Normals.Add(-LastTan);
		UVs.Add(FVector2D(0.5f, 0.5f));
		Tangents.Add(FProcMeshTangent(LastTan, false));
		Colors.Add(FLinearColor(0.5f, 0.45f, 0.40f, 1.f));
		const int32 LastRingStart = (N - 1) * V;
		for (int32 i = 0; i < V; ++i)
		{
			const int32 a = LastRingStart + i;
			const int32 b = LastRingStart + (i + 1) % V;
			Tris.Add(a); Tris.Add(Center); Tris.Add(b);  // inward-facing
		}
	}

	// Smooth normals from face averaging (same trick as main tunnel)
	{
		TArray<FVector> Accum; Accum.Init(FVector::ZeroVector, Verts.Num());
		for (int32 t = 0; t + 2 < Tris.Num(); t += 3)
		{
			const int32 ia = Tris[t], ib = Tris[t+1], ic = Tris[t+2];
			const FVector FN = FVector::CrossProduct(Verts[ib] - Verts[ia], Verts[ic] - Verts[ia]).GetSafeNormal();
			Accum[ia] += FN; Accum[ib] += FN; Accum[ic] += FN;
		}
		for (int32 i = 0; i < Normals.Num(); ++i)
		{
			Normals[i] = Accum[i].GetSafeNormal(1e-3f, -Normals[i]);
		}
	}

	Mesh->CreateMeshSection_LinearColor(SectionIdx, Verts, Tris, Normals, UVs, Colors, Tangents, true);
	if (Mat) Mesh->SetMaterial(SectionIdx, Mat);
}

FVector ACaveTunnelGenerator::GetSpinePointWorld(float U) const
{
	return GetActorTransform().TransformPosition(SpinePoint(FMath::Clamp(U, 0.f, 1.f)));
}
