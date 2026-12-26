// Copyright (c) 2026 .keano. MIT License.
// Creates textures, materials and static meshes.
#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"
#include "VmapContent.h"

class UAnimSequence;
class UMaterial;
class UMaterialInterface;
class USkeletalMesh;
class UStaticMesh;
class UTexture2D;
class UVmapImportOptions;

enum class EVmapMeshUse : uint8 { Visible, Overlay, Collision, Trigger };

struct FVmapModel
{
	UStaticMesh* Mesh = nullptr;
	/** Material path per slot, to apply skins. */
	TArray<FString> Slots;
	cs2::ModelInfo Info;
};

/** A model with a skeleton, for props that move. */
struct FVmapAnimatedModel
{
	USkeletalMesh* Mesh = nullptr;
	/** Null when the file could not be read. */
	TMap<FString, UAnimSequence*> Animations;
	cs2::Skeleton Skeleton;
	/** Asset name of every joint, plus the extra root if there is one. */
	TArray<FName> BoneNames;
	bool bExtraRoot = false;
};

class FVmapAssets
{
public:
	FVmapAssets(const UVmapImportOptions& InOptions, FVmapContent& InContent, const FString& InMapName);

	UMaterialInterface* GetMaterial(const FString& MaterialPath);
	/** Null when the model is not available. */
	const FVmapModel* GetModel(const FString& ModelPath);

	/** The skeletal version of a model that GetModel knows, and one of its animations. Null when either is not available. */
	USkeletalMesh* GetAnimatedModel(const FString& ModelPath, const cs2::ModelAnimationFile& Animation, UAnimSequence*& OutSequence);

	/** Queues a mesh for building. The mesh is in Hammer space; assets are mirrored to Unreal's left handed space. */
	UStaticMesh* CreateMesh(const FString& PackagePath, const cs2::TriMesh& Mesh, EVmapMeshUse Use);
	void BuildQueuedMeshes();

	FString MapFolder() const { return Destination / MapName; }
	const TArray<UPackage*>& GetPackages() const { return Packages; }
	const TSet<FString>& GetMissing() const { return Missing; }

	/** Turns a content path into a valid asset path below a folder. */
	static FString MakeAssetPath(const FString& Folder, const FString& ContentPath, const TCHAR* Prefix, const TCHAR* Suffix = TEXT(""));

private:
	enum class ETextureUse : uint8 { Color, Normal, Mask };
	/** Decals sit on another surface and are drawn a little closer to the camera. */
	enum class EMaster : uint8 { Standard, Blend, Decal, DecalMod2x, Count };

	UTexture2D* GetTexture(const FString& TexturePath, ETextureUse Use);
	UTexture2D* CreateSolidTexture(const TCHAR* Name, FColor Color, ETextureUse Use);
	void ConfigureTexture(UTexture2D& Texture, ETextureUse Use) const;
	UMaterial* GetMaster(EMaster Kind);
	void LimitSize(UTexture2D& Texture);
	UPackage* MakePackage(const FString& PackagePath);
	void Created(UObject* Asset, bool bIsNew);
	bool IsOpaque(const UStaticMesh& Mesh) const;
	bool CreateSkeletalMesh(const FString& ModelPath, const cs2::TriMesh& Mesh, FVmapAnimatedModel& Out);
	UAnimSequence* CreateAnimation(const FString& PackagePath, const cs2::AnimationClip& Clip, const FVmapAnimatedModel& Model);
	FTransform ToBoneTransform(const cs2::Vec3& Position, const cs2::Vec4& Rotation, float Scale = 1.0f) const;

	const UVmapImportOptions& Options;
	FVmapContent& Content;
	FString MapName;
	FString Destination;
	TMap<FString, UTexture2D*> Textures;
	TMap<FString, UMaterialInterface*> Materials;
	TMap<FString, TUniquePtr<FVmapModel>> Models;
	TMap<FString, TUniquePtr<FVmapAnimatedModel>> AnimatedModels;
	UMaterial* Masters[static_cast<int32>(EMaster::Count)] = {};
	UTexture2D* WhiteColor = nullptr;
	UTexture2D* WhiteMask = nullptr;
	UTexture2D* FlatNormal = nullptr;
	TArray<UStaticMesh*> Queue;
	TArray<UPackage*> Packages;
	TArray<TStrongObjectPtr<UObject>> KeepAlive;
	TSet<FString> Missing;
};
