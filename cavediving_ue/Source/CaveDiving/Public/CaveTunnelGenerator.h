#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "ProceduralMeshComponent.h"
#include "CaveTunnelGenerator.generated.h"

/**
 * Procedural cave tunnel: a hermite-curve spine with noise-displaced ring
 * cross-sections, joined into a single inward-facing mesh with smooth normals
 * and an arbitrary triplanar-ready UV layout.
 *
 * Designed to look believable as a flooded limestone passage: irregular cross
 * section, varying radius, occasional pinch points, and a long meandering path.
 */
UCLASS()
class CAVEDIVING_API ACaveTunnelGenerator : public AActor
{
	GENERATED_BODY()
public:
	ACaveTunnelGenerator();

	UPROPERTY(VisibleAnywhere) UProceduralMeshComponent* Mesh = nullptr;

	/** Number of ring cross-sections along the spine. The new keyframed
	 *  path is ~150m long, so we need plenty of rings to track the curves. */
	UPROPERTY(EditAnywhere, Category="Cave") int32 RingCount = 360;
	/** Vertices per ring (more = rounder cross section). */
	UPROPERTY(EditAnywhere, Category="Cave") int32 RingVerts = 28;
	/** Average tunnel radius, cm. Stations multiply this. */
	UPROPERTY(EditAnywhere, Category="Cave") float MeanRadius = 320.f;
	/** Legacy knob — not used by the new keyframed pipeline but kept for compat. */
	UPROPERTY(EditAnywhere, Category="Cave") float RadiusJitter = 90.f;
	/** Per-vertex noise amplitude on each ring (cm). */
	UPROPERTY(EditAnywhere, Category="Cave") float RingNoise = 22.f;
	/** Legacy. */
	UPROPERTY(EditAnywhere, Category="Cave") float RingSpacing = 220.f;
	UPROPERTY(EditAnywhere, Category="Cave") float MeanderAmplitude = 900.f;
	/** Random seed. */
	UPROPERTY(EditAnywhere, Category="Cave") int32 Seed = 1337;

	UPROPERTY(EditAnywhere, Category="Cave") UMaterialInterface* WallMaterial = nullptr;

	/** How likely each ring is to spawn a stalactite/stalagmite (0..1). */
	UPROPERTY(EditAnywhere, Category="Cave") float StalactiteDensity = 0.18f;
	/** Average length of stalactites/stalagmites, cm. */
	UPROPERTY(EditAnywhere, Category="Cave") float StalactiteLength  = 160.f;

	/** End-of-tunnel marker, useful for spawning a goal trigger / exit. */
	UPROPERTY(BlueprintReadOnly, Category="Cave") FVector ExitPoint = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly, Category="Cave") FVector EntryPoint = FVector::ZeroVector;

	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void BeginPlay() override;

	UFUNCTION(BlueprintCallable, Category="Cave")
	void Regenerate();

	/** World-space spine sample at parameter U in [0,1]. Public so GameMode can
	 *  place ambient lights / hazards along the path. */
	UFUNCTION(BlueprintCallable, Category="Cave")
	FVector GetSpinePointWorld(float U) const;

	/** Off-spine dead-end side passages spawned at these spine-U positions. */
	UPROPERTY(EditAnywhere, Category="Cave|Branches") TArray<float> BranchAtU = { 0.18f, 0.40f, 0.65f };
	UPROPERTY(EditAnywhere, Category="Cave|Branches") int32 BranchRings = 60;
	UPROPERTY(EditAnywhere, Category="Cave|Branches") float BranchSpacing = 110.f;

private:
	void BuildMesh();
	void BuildSideBranch(int32 SectionIdx, float SpawnU, int32 BranchSeed, UMaterialInterface* Mat);
	FVector SpinePoint(float U) const;
	FVector SpineTangent(float U) const;
	float   RadiusAt(float U) const;
	float   FractalNoise(float X, float Y, float Z) const;
};
