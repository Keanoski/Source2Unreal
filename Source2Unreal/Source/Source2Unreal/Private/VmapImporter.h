// Copyright (c) 2026 .keano. MIT License.
// Runs an import from start to finish.
#pragma once

#include "CoreMinimal.h"
#include "VmapAssets.h"
#include "VmapImportLibrary.h"

class AActor;
class UInstancedStaticMeshComponent;
class ULocalLightComponent;
class UMaterialInterface;
class UPrimitiveComponent;
class UStaticMeshComponent;

class FVmapImporter
{
public:
	explicit FVmapImporter(const UVmapImportOptions& InOptions) : Options(InOptions) {}
	FVmapImportResult Run();

private:
	struct FGeometry
	{
		UStaticMesh* Visible = nullptr;
		UStaticMesh* Collision = nullptr;
		UStaticMesh* PlayerCollision = nullptr;
		UStaticMesh* Trigger = nullptr;
	};

	/** Equal props that become one instanced actor. */
	struct FPropBatch
	{
		UStaticMesh* Mesh = nullptr;
		/** Null where the mesh's own material is used. */
		TArray<UMaterialInterface*> Materials;
		cs2::Vec4 Tint;
		FString Label;
		FString Folder;
		FName ClassName;
		bool bCollision = true;
		bool bShadow = true;
		TArray<FTransform> Transforms;
	};

	bool GatherAssets();
	void PlaceBatches();
	void LimitShadows();
	void SetUpProp(UPrimitiveComponent& Component, const FPropBatch& Prop) const;
	bool GatherSmartProps();
	bool OpenLevel();
	bool ImportMeshes();
	void ImportOverlays();
	void ImportCables();
	bool ImportEntities();
	void ImportProp(const cs2::SceneEntity& Entity);
	/** Null when the prop does not play an animation. */
	UPrimitiveComponent* SpawnAnimated(const cs2::SceneEntity& Entity, const FVmapModel& Model, const FString& ModelPath, const FString& Label, const FString& Folder);
	bool ImportLight(const cs2::SceneEntity& Entity);
	void ImportSky();
	void Report();

	const FGeometry& GetGeometry(const cs2::SceneNode& Node, bool bTrigger);
	AActor* SpawnMesh(UStaticMesh* Mesh, const FTransform& Transform, const FString& Label, const FString& Folder, const cs2::Vec4& Tint);
	static void ApplyTint(UPrimitiveComponent& Component, const cs2::Vec4& Tint);
	template <typename T> T* Spawn(const FTransform& Transform, const FString& Label, const FString& Folder);
	void SpawnInvisible(UStaticMesh* Mesh, const FTransform& Transform, const FString& Label, const FString& Folder, FName Profile, const FString& ClassName);

	FTransform ToTransform(const cs2::Affine& Source) const;
	static bool IsTriggerClass(const std::string& ClassName);
	FString MeshAssetPath(const cs2::SceneNode& Node, const TCHAR* Suffix) const;

	const UVmapImportOptions& Options;
	FVmapImportResult Result;
	TUniquePtr<FVmapContent> Content;
	TUniquePtr<FVmapAssets> Assets;
	const cs2::DmxDocument* Root = nullptr;
	cs2::Scene Scene;
	FString MapName;
	UWorld* World = nullptr;
	TMap<TPair<const cs2::DmxDocument*, int32>, FGeometry> Geometry;
	TMap<const cs2::DmxDocument*, FString> DocumentNames;
	TMap<FString, FPropBatch> Batches;
	/** Shadow casting local lights and how strong they are. */
	TArray<TPair<float, ULocalLightComponent*>> ShadowLights;
};
