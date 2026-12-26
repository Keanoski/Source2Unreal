// Copyright (c) 2026 .keano. MIT License.
#include "VmapAssets.h"

#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "BoneWeights.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "MaterialEditingLibrary.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionCameraPositionWS.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionLinearInterpolate.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionOneMinus.h"
#include "Materials/MaterialExpressionPower.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionSubtract.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Materials/MaterialInstanceConstant.h"
#include "MeshDescription.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopedSlowTask.h"
#include "PhysicsEngine/BodySetup.h"
#include "ReferenceSkeleton.h"
#include "SkeletalMeshAttributes.h"
#include "SkinnedAssetCompiler.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshCompiler.h"
#include "StaticToSkeletalMeshConverter.h"
#include "UObject/Package.h"
#include "VmapImportOptions.h"
#include "VmapLog.h"

#define LOCTEXT_NAMESPACE "VmapAssets"

namespace VmapAssetsPrivate
{
	/** Raise when the master materials change, so old ones are not reused. */
	constexpr int32 MasterVersion = 3;

	FString Sanitize(const FString& Text)
	{
		FString Out;
		for (const TCHAR Character : Text)
		{
			const bool bValid = (Character >= TEXT('a') && Character <= TEXT('z')) || (Character >= TEXT('A') && Character <= TEXT('Z'))
				|| (Character >= TEXT('0') && Character <= TEXT('9')) || Character == TEXT('_') || Character == TEXT('-');
			Out.AppendChar(bValid ? Character : TEXT('_'));
		}
		return Out.IsEmpty() ? FString(TEXT("_")) : Out;
	}

	FLinearColor FromGamma(const float Color[3], float Alpha = 1.0f)
	{
		// Tints can be brighter than one, which the byte based conversions would clamp.
		const auto Channel = [](float Value) { return Value <= 0.04045f ? FMath::Max(0.0f, Value) / 12.92f : FMath::Pow((Value + 0.055f) / 1.055f, 2.4f); };
		return FLinearColor(Channel(Color[0]), Channel(Color[1]), Channel(Color[2]), Alpha);
	}

	/** Small helper to write material graphs. */
	struct FGraph
	{
		UMaterial* Material;
		int32 Row = 0;

		template <typename T> T* Add(int32 Column)
		{
			return CastChecked<T>(UMaterialEditingLibrary::CreateMaterialExpression(Material, T::StaticClass(), -2000 + Column * 260, Row++ * 60 - 900));
		}
		UMaterialExpression* Multiply(UMaterialExpression* A, UMaterialExpression* B, int32 OutputB = 0)
		{
			UMaterialExpressionMultiply* Node = Add<UMaterialExpressionMultiply>(4);
			Node->A.Connect(0, A);
			Node->B.Connect(OutputB, B);
			return Node;
		}
		UMaterialExpression* Lerp(UMaterialExpression* A, UMaterialExpression* B, UMaterialExpression* Alpha)
		{
			UMaterialExpressionLinearInterpolate* Node = Add<UMaterialExpressionLinearInterpolate>(6);
			if (A) { Node->A.Connect(0, A); }
			else { Node->ConstA = 1.0f; }
			Node->B.Connect(0, B);
			Node->Alpha.Connect(0, Alpha);
			return Node;
		}
		UMaterialExpression* OneMinus(UMaterialExpression* Input, int32 Output = 0)
		{
			UMaterialExpressionOneMinus* Node = Add<UMaterialExpressionOneMinus>(3);
			Node->Input.Connect(Output, Input);
			return Node;
		}
		UMaterialExpressionScalarParameter* Scalar(const TCHAR* Name, float Default)
		{
			UMaterialExpressionScalarParameter* Node = Add<UMaterialExpressionScalarParameter>(2);
			Node->ParameterName = Name;
			Node->DefaultValue = Default;
			return Node;
		}
		UMaterialExpressionVectorParameter* Vector(const TCHAR* Name, const FLinearColor& Default)
		{
			UMaterialExpressionVectorParameter* Node = Add<UMaterialExpressionVectorParameter>(2);
			Node->ParameterName = Name;
			Node->DefaultValue = Default;
			return Node;
		}
		UMaterialExpression* Mask(UMaterialExpression* Input, bool bR, bool bG, bool bB)
		{
			UMaterialExpressionComponentMask* Node = Add<UMaterialExpressionComponentMask>(3);
			Node->Input.Connect(0, Input);
			Node->R = bR;
			Node->G = bG;
			Node->B = bB;
			Node->A = false;
			return Node;
		}
		UMaterialExpressionTextureSampleParameter2D* Texture(const FString& Name, UTexture2D* Default, EMaterialSamplerType Type, UMaterialExpression* UV)
		{
			UMaterialExpressionTextureSampleParameter2D* Node = Add<UMaterialExpressionTextureSampleParameter2D>(3);
			Node->ParameterName = FName(*Name);
			Node->Texture = Default;
			Node->SamplerType = Type;
			Node->SamplerSource = SSM_Wrap_WorldGroupSettings;
			Node->Coordinates.Connect(0, UV);
			return Node;
		}
		/** Red channel of a mask texture. */
		UMaterialExpression* Channel(const FString& Name, UTexture2D* Default, UMaterialExpression* UV)
		{
			UMaterialExpressionTextureSampleParameter2D* Sample = Texture(Name, Default, SAMPLERTYPE_Masks, UV);
			return Mask(Sample, true, false, false);
		}
	};
}

FVmapAssets::FVmapAssets(const UVmapImportOptions& InOptions, FVmapContent& InContent, const FString& InMapName)
	: Options(InOptions)
	, Content(InContent)
	, MapName(VmapAssetsPrivate::Sanitize(InMapName))
	, Destination(InOptions.Destination.Path)
{
	while (Destination.EndsWith(TEXT("/"))) { Destination.LeftChopInline(1); }
	if (Destination.IsEmpty()) { Destination = TEXT("/Game/CS2"); }
	WhiteColor = CreateSolidTexture(TEXT("T_WhiteColor"), FColor::White, ETextureUse::Color);
	WhiteMask = CreateSolidTexture(TEXT("T_WhiteMask"), FColor::White, ETextureUse::Mask);
	FlatNormal = CreateSolidTexture(TEXT("T_FlatNormal"), FColor(128, 128, 255), ETextureUse::Normal);
}

FString FVmapAssets::MakeAssetPath(const FString& Folder, const FString& ContentPath, const TCHAR* Prefix, const TCHAR* Suffix)
{
	TArray<FString> Parts;
	FPaths::GetPath(ContentPath).ParseIntoArray(Parts, TEXT("/"));
	FString Out = Folder;
	for (const FString& Part : Parts) { Out /= VmapAssetsPrivate::Sanitize(Part); }
	return Out / (Prefix + VmapAssetsPrivate::Sanitize(FPaths::GetBaseFilename(ContentPath)) + Suffix);
}

UPackage* FVmapAssets::MakePackage(const FString& PackagePath)
{
	UPackage* Package = CreatePackage(*PackagePath);
	Package->FullyLoad();
	return Package;
}

void FVmapAssets::Created(UObject* Asset, bool bIsNew)
{
	if (bIsNew) { FAssetRegistryModule::AssetCreated(Asset); }
	Asset->MarkPackageDirty();
	Packages.AddUnique(Asset->GetPackage());
	KeepAlive.Emplace(Asset);
}

void FVmapAssets::ConfigureTexture(UTexture2D& Texture, ETextureUse Use) const
{
	Texture.SRGB = Use == ETextureUse::Color;
	Texture.CompressionSettings = Use == ETextureUse::Normal ? TC_Normalmap : Use == ETextureUse::Mask ? TC_Masks : TC_Default;
	Texture.LODGroup = Use == ETextureUse::Normal ? TEXTUREGROUP_WorldNormalMap : TEXTUREGROUP_World;
	// Source 2 normal maps have green pointing up, Unreal wants it pointing down.
	Texture.bFlipGreenChannel = Use == ETextureUse::Normal;
	Texture.VirtualTextureStreaming = false;
	const int32 Width = static_cast<int32>(Texture.Source.GetSizeX());
	const int32 Height = static_cast<int32>(Texture.Source.GetSizeY());
	if (!FMath::IsPowerOfTwo(Width) || !FMath::IsPowerOfTwo(Height))
	{
		// Other sizes get no mips and shimmer at a distance.
		Texture.PowerOfTwoMode = ETexturePowerOfTwoSetting::StretchToPowerOfTwo;
	}
	if (Options.bLightweight && FMath::Max(Width, Height) > Options.MaxTextureSize) { Texture.MaxTextureSize = Options.MaxTextureSize; }
}

void FVmapAssets::LimitSize(UTexture2D& Texture)
{
	if (!Options.bLightweight || FMath::Max(Texture.Source.GetSizeX(), Texture.Source.GetSizeY()) <= Options.MaxTextureSize) { return; }
	if (Texture.MaxTextureSize > 0 && Texture.MaxTextureSize <= Options.MaxTextureSize) { return; }
	Texture.PreEditChange(nullptr);
	Texture.MaxTextureSize = Options.MaxTextureSize;
	Texture.PostEditChange();
	Created(&Texture, false);
}

UTexture2D* FVmapAssets::CreateSolidTexture(const TCHAR* Name, FColor Color, ETextureUse Use)
{
	const FString Path = Destination / TEXT("Shared") / Name;
	if (UTexture2D* Existing = LoadObject<UTexture2D>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet)) { return Existing; }
	UTexture2D* Texture = NewObject<UTexture2D>(MakePackage(Path), Name, RF_Public | RF_Standalone);
	TArray<FColor> Pixels;
	Pixels.Init(Color, 16);
	Texture->PreEditChange(nullptr);
	Texture->Source.Init(4, 4, 1, 1, TSF_BGRA8, reinterpret_cast<const uint8*>(Pixels.GetData()));
	ConfigureTexture(*Texture, Use);
	Texture->PostEditChange();
	Created(Texture, true);
	return Texture;
}

UTexture2D* FVmapAssets::GetTexture(const FString& TexturePath, ETextureUse Use)
{
	if (TexturePath.IsEmpty()) { return nullptr; }
	const TCHAR* Suffix = Use == ETextureUse::Normal ? TEXT("_N") : Use == ETextureUse::Mask ? TEXT("_M") : TEXT("_C");
	const FString Path = MakeAssetPath(Destination / TEXT("Textures"), TexturePath, TEXT("T_"), Suffix);
	if (UTexture2D** Found = Textures.Find(Path)) { return *Found; }
	UTexture2D*& Entry = Textures.Add(Path, nullptr);

	UTexture2D* Existing = LoadObject<UTexture2D>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (Existing && Options.bReuseExistingAssets)
	{
		LimitSize(*Existing);
		return Entry = Existing;
	}

	const FString File = Content.Find(TexturePath);
	FImage Image;
	if (File.IsEmpty() || !FImageUtils::LoadImage(*File, Image) || Image.SizeX <= 0 || Image.SizeY <= 0)
	{
		Missing.Add(TexturePath);
		return Entry = Existing;
	}

	UTexture2D* Texture = Existing ? Existing : NewObject<UTexture2D>(MakePackage(Path), *FPackageName::GetShortName(Path), RF_Public | RF_Standalone);
	Texture->PreEditChange(nullptr);
	Texture->Source.Init(Image);
	ConfigureTexture(*Texture, Use);
	FString Settings;
	if (Use == ETextureUse::Normal && FFileHelper::LoadFileToString(Settings, *FPaths::ChangeExtension(File, TEXT("txt"))) && Settings.Contains(TEXT("legacy_source1_inverted_normal")))
	{
		// Textures brought over from Source 1 already point down.
		Texture->bFlipGreenChannel = false;
	}
	Texture->PostEditChange();
	Created(Texture, !Existing);
	return Entry = Texture;
}

UMaterial* FVmapAssets::GetMaster(EMaster Kind)
{
	using namespace VmapAssetsPrivate;

	const bool bTwoLayers = Kind == EMaster::Blend;
	const bool bDecal = Kind == EMaster::Decal || Kind == EMaster::DecalMod2x;
	UMaterial*& Master = Masters[static_cast<int32>(Kind)];
	if (Master) { return Master; }
	const FString Name = FString::Printf(TEXT("M_CS2_%s_v%d"), bTwoLayers ? TEXT("Blend") : Kind == EMaster::Decal ? TEXT("Decal") : bDecal ? TEXT("DecalMod2x") : TEXT("Standard"), MasterVersion);
	const FString Path = Destination / TEXT("Shared") / Name;
	Master = LoadObject<UMaterial>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (Master) { return Master; }

	Master = NewObject<UMaterial>(MakePackage(Path), *Name, RF_Public | RF_Standalone);
	Master->TranslucencyLightingMode = TLM_SurfacePerPixelLighting;
	FGraph Graph{ Master };

	UMaterialExpressionTextureCoordinate* RawUV = Graph.Add<UMaterialExpressionTextureCoordinate>(0);
	UMaterialExpressionVectorParameter* UVScale = Graph.Vector(TEXT("UVScale"), FLinearColor(1, 1, 0, 0));
	UMaterialExpressionAdd* UV = Graph.Add<UMaterialExpressionAdd>(2);
	UV->A.Connect(0, Graph.Multiply(RawUV, Graph.Mask(UVScale, true, true, false)));
	UMaterialExpressionVectorParameter* UVOffset = Graph.Vector(TEXT("UVOffset"), FLinearColor(0, 0, 0, 0));
	UV->B.Connect(0, Graph.Mask(UVOffset, true, true, false));

	UMaterialExpression* Results[5][2] = {};
	for (int32 Layer = 0; Layer < (bTwoLayers ? 2 : 1); ++Layer)
	{
		const FString Suffix = Layer == 0 ? FString() : FString(TEXT("2"));
		Results[0][Layer] = Graph.Multiply(
			Graph.Texture(TEXT("BaseColorMap") + Suffix, WhiteColor, SAMPLERTYPE_Color, UV),
			Graph.Vector(*(TEXT("BaseColorTint") + Suffix), FLinearColor::White));
		Results[1][Layer] = Graph.Texture(TEXT("NormalMap") + Suffix, FlatNormal, SAMPLERTYPE_Normal, UV);
		Results[2][Layer] = Graph.Multiply(Graph.Channel(TEXT("RoughnessMap") + Suffix, WhiteMask, UV), Graph.Scalar(*(TEXT("Roughness") + Suffix), 1.0f));
		Results[3][Layer] = Graph.Multiply(Graph.Channel(TEXT("MetallicMap") + Suffix, WhiteMask, UV), Graph.Scalar(*(TEXT("Metallic") + Suffix), 0.0f));
		Results[4][Layer] = Graph.Channel(TEXT("AmbientOcclusionMap") + Suffix, WhiteMask, UV);
	}

	// Vertex alpha holds one minus the layer weight, because meshes without painted colours read as white.
	UMaterialExpressionVertexColor* VertexColor = Graph.Add<UMaterialExpressionVertexColor>(1);
	if (bTwoLayers)
	{
		UMaterialExpression* Weight = Graph.OneMinus(VertexColor, 4);
		for (int32 Index = 0; Index < 5; ++Index) { Results[Index][0] = Graph.Lerp(Results[Index][0], Results[Index][1], Weight); }
	}

	// Painted tint, stored gamma encoded.
	UMaterialExpressionPower* PaintTint = Graph.Add<UMaterialExpressionPower>(3);
	PaintTint->Base.Connect(0, VertexColor);
	PaintTint->ConstExponent = 2.2f;
	// Object tint arrives as custom primitive data 0-2, also as one minus the colour so that zero means white.
	UMaterialExpressionVectorParameter* ObjectTint = Graph.Vector(TEXT("InverseObjectTint"), FLinearColor(0, 0, 0, 0));
	ObjectTint->bUseCustomPrimitiveData = true;
	ObjectTint->PrimitiveDataIndex = 0;
	UMaterialExpression* AppliedTint = Graph.Lerp(nullptr, Graph.OneMinus(ObjectTint), Graph.Scalar(TEXT("ObjectTintAmount"), 1.0f));
	UMaterialExpression* BaseColor = Graph.Multiply(Graph.Multiply(Results[0][0], PaintTint), AppliedTint);

	UMaterialExpression* Opacity = Graph.Multiply(Graph.Channel(TEXT("OpacityMap"), WhiteMask, UV), Graph.Scalar(TEXT("Opacity"), 1.0f));
	UMaterialExpression* Glow = Graph.Multiply(Graph.Channel(TEXT("EmissiveMask"), WhiteMask, UV), Graph.Vector(TEXT("EmissiveColor"), FLinearColor(0, 0, 0, 0)));

	UMaterialEditorOnlyData* Outputs = Master->GetEditorOnlyData();
	Outputs->BaseColor.Connect(0, BaseColor);
	Outputs->Normal.Connect(0, Results[1][0]);
	Outputs->Roughness.Connect(0, Results[2][0]);
	Outputs->Metallic.Connect(0, Results[3][0]);
	Outputs->AmbientOcclusion.Connect(0, Results[4][0]);
	Outputs->Opacity.Connect(0, Opacity);
	Outputs->OpacityMask.Connect(0, Opacity);
	Outputs->EmissiveColor.Connect(0, Graph.Multiply(Glow, BaseColor));

	if (Kind == EMaster::DecalMod2x)
	{
		// Doubles in gamma space, so middle grey leaves the surface as it is: (2 * c ^ (1 / 2.2)) ^ 2.2 = 4.6 * c.
		UMaterialExpression* Factor = Graph.Multiply(BaseColor, Graph.Scalar(TEXT("Mod2xScale"), 4.6f));
		Outputs->EmissiveColor.Connect(0, Graph.Lerp(nullptr, Factor, Opacity));
		Master->SetShadingModel(MSM_Unlit);
		Master->BlendMode = BLEND_Modulate;
	}
	if (bDecal)
	{
		// Pull it towards the camera by a fraction of the distance. It stays on the same spot of the screen, but never fights with the surface under it.
		UMaterialExpressionWorldPosition* Position = Graph.Add<UMaterialExpressionWorldPosition>(5);
		Position->WorldPositionShaderOffset = WPT_ExcludeAllShaderOffsets;
		UMaterialExpressionSubtract* ToCamera = Graph.Add<UMaterialExpressionSubtract>(6);
		ToCamera->A.Connect(0, Graph.Add<UMaterialExpressionCameraPositionWS>(5));
		ToCamera->B.Connect(0, Position);
		Outputs->WorldPositionOffset.Connect(0, Graph.Multiply(ToCamera, Graph.Scalar(TEXT("PullToCamera"), 0.002f)));
	}

	// Set directly: SetMaterialUsage would compile at once, before the material knows which textures it references.
	Master->bUsedWithNanite = true;
	Master->bUsedWithSkeletalMesh = true;
	UMaterialEditingLibrary::RecompileMaterial(Master);
	Created(Master, true);
	return Master;
}

UMaterialInterface* FVmapAssets::GetMaterial(const FString& MaterialPath)
{
	using namespace VmapAssetsPrivate;

	const FString Path = MakeAssetPath(Destination / TEXT("Materials"), MaterialPath, TEXT("MI_"));
	if (UMaterialInterface** Found = Materials.Find(Path)) { return *Found; }

	UMaterialInstanceConstant* Existing = LoadObject<UMaterialInstanceConstant>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
	cs2::MaterialInfo Info;
	const bool bLoaded = Options.bImportMaterials && Content.LoadMaterial(MaterialPath, Info);
	if (Options.bImportMaterials && !bLoaded) { Missing.Add(MaterialPath); }

	const bool bDecal = bLoaded && (Info.bDecal || (Info.Blend != cs2::EMaterialBlend::Opaque && MaterialPath.Contains(TEXT("decal"))));
	const EMaster Kind = !bLoaded ? EMaster::Standard : Info.Blend == cs2::EMaterialBlend::Mod2x ? EMaster::DecalMod2x : bDecal ? EMaster::Decal : Info.bTwoLayers ? EMaster::Blend : EMaster::Standard;

	// An instance made while the source file was missing has no texture; give it another chance now.
	UTexture* ExistingColor = nullptr;
	bool bComplete = Existing && Existing->GetTextureParameterValue(FName(TEXT("BaseColorMap")), ExistingColor) && ExistingColor != WhiteColor;
	const bool bOwnParent = Existing && Existing->Parent && Existing->Parent->GetName().StartsWith(TEXT("M_CS2_"));
	if (bOwnParent && bLoaded)
	{
		// Decals and see-through materials of earlier versions lacked their opacity.
		UTexture* ExistingOpacity = nullptr;
		const bool bNoOpacity = !Info.Translucency.empty() && (!Existing->GetTextureParameterValue(FName(TEXT("OpacityMap")), ExistingOpacity) || ExistingOpacity == WhiteMask);
		const bool bSolidEffect = Info.Blend == cs2::EMaterialBlend::Translucent && Info.Shader.find("csgo_effects") != std::string::npos && Existing->GetBlendMode() == BLEND_Opaque;
		if (bNoOpacity || bSolidEffect || (Kind >= EMaster::Decal && Existing->Parent != GetMaster(Kind))) { bComplete = false; }
	}
	if (Existing && Options.bReuseExistingAssets && (bComplete || !bLoaded))
	{
		// Move instances of an earlier version of this plugin to the current master, but leave a parent chosen by hand alone.
		if (bLoaded && bOwnParent && Existing->Parent != GetMaster(Kind))
		{
			Existing->SetParentEditorOnly(GetMaster(Kind));
			UMaterialEditingLibrary::UpdateMaterialInstance(Existing);
			Created(Existing, false);
		}
		return Materials.Add(Path, Existing);
	}

	UMaterialInstanceConstant* Instance = Existing ? Existing : NewObject<UMaterialInstanceConstant>(MakePackage(Path), *FPackageName::GetShortName(Path), RF_Public | RF_Standalone);
	Instance->ClearParameterValuesEditorOnly();
	Instance->SetParentEditorOnly(GetMaster(Kind));

	const auto SetTexture = [&](const TCHAR* Name, const FString& File, ETextureUse Use)
	{
		UTexture2D* Texture = GetTexture(File, Use);
		if (Texture) { Instance->SetTextureParameterValueEditorOnly(FMaterialParameterInfo(FName(Name)), Texture); }
		return Texture != nullptr;
	};
	const auto SetScalar = [&](const TCHAR* Name, float Value) { Instance->SetScalarParameterValueEditorOnly(FMaterialParameterInfo(FName(Name)), Value); };
	const auto SetVector = [&](const TCHAR* Name, const FLinearColor& Value) { Instance->SetVectorParameterValueEditorOnly(FMaterialParameterInfo(FName(Name)), Value); };

	if (bLoaded)
	{
		for (int32 Index = 0; Index < (Kind == EMaster::Blend ? 2 : 1); ++Index)
		{
			const cs2::MaterialLayer& Layer = Info.Layers[Index];
			const FString Suffix = Index == 0 ? FString() : FString(TEXT("2"));
			const bool bColor = SetTexture(*(TEXT("BaseColorMap") + Suffix), ToFString(Layer.Color), ETextureUse::Color);
			SetTexture(*(TEXT("NormalMap") + Suffix), ToFString(Layer.Normal), ETextureUse::Normal);
			const bool bRoughness = SetTexture(*(TEXT("RoughnessMap") + Suffix), ToFString(Layer.Roughness), ETextureUse::Mask);
			const bool bMetal = SetTexture(*(TEXT("MetallicMap") + Suffix), ToFString(Layer.Metalness), ETextureUse::Mask);
			SetTexture(*(TEXT("AmbientOcclusionMap") + Suffix), ToFString(Layer.AmbientOcclusion), ETextureUse::Mask);

			FLinearColor Tint = FromGamma(Info.Tint);
			if (!bColor) { Tint *= FromGamma(Layer.ConstColor); }
			SetVector(*(TEXT("BaseColorTint") + Suffix), Tint);
			SetScalar(*(TEXT("Roughness") + Suffix), bRoughness ? 1.0f : FMath::Clamp(Layer.ConstRoughness, 0.0f, 1.0f));
			SetScalar(*(TEXT("Metallic") + Suffix), bMetal ? 1.0f : FMath::Clamp(Layer.ConstMetalness, 0.0f, 1.0f));
		}
		SetVector(TEXT("UVScale"), FLinearColor(Info.UVScale[0], Info.UVScale[1], 0, 0));
		SetVector(TEXT("UVOffset"), FLinearColor(Info.UVOffset[0], Info.UVOffset[1], 0, 0));
		SetScalar(TEXT("ObjectTintAmount"), FMath::Clamp(Info.ModelTintAmount, 0.0f, 1.0f));
		SetTexture(TEXT("OpacityMap"), ToFString(Info.Translucency), ETextureUse::Mask);
		SetScalar(TEXT("Opacity"), Info.Opacity);
		if (Info.bSelfIllum)
		{
			SetTexture(TEXT("EmissiveMask"), ToFString(Info.SelfIllumMask), ETextureUse::Mask);
			SetVector(TEXT("EmissiveColor"), FromGamma(Info.SelfIllumTint) * Info.SelfIllumStrength);
		}
	}
	else
	{
		SetVector(TEXT("BaseColorTint"), FLinearColor(0.18f, 0.18f, 0.18f));
		SetScalar(TEXT("Roughness"), 0.8f);
	}

	FMaterialInstanceBasePropertyOverrides& Overrides = Instance->BasePropertyOverrides;
	Overrides.bOverride_BlendMode = Info.Blend != cs2::EMaterialBlend::Opaque && Info.Blend != cs2::EMaterialBlend::Mod2x;
	Overrides.BlendMode = Info.Blend == cs2::EMaterialBlend::Masked ? BLEND_Masked : Info.Blend == cs2::EMaterialBlend::Translucent ? BLEND_Translucent : BLEND_Opaque;
	Overrides.bOverride_TwoSided = Info.bTwoSided;
	Overrides.TwoSided = Info.bTwoSided;
	Overrides.bOverride_OpacityMaskClipValue = Info.Blend == cs2::EMaterialBlend::Masked;
	Overrides.OpacityMaskClipValue = FMath::Clamp(Info.AlphaTest, 0.01f, 0.99f);

	UMaterialEditingLibrary::UpdateMaterialInstance(Instance);
	Created(Instance, !Existing);
	return Materials.Add(Path, Instance);
}

const FVmapModel* FVmapAssets::GetModel(const FString& ModelPath)
{
	if (const TUniquePtr<FVmapModel>* Found = Models.Find(ModelPath)) { return Found->Get(); }

	TUniquePtr<FVmapModel> Model = MakeUnique<FVmapModel>();
	cs2::TriMesh Mesh;
	if (Content.LoadModel(ModelPath, Model->Info))
	{
		for (const cs2::ModelMeshFile& File : Model->Info.Meshes)
		{
			cs2::DmxDocument Document;
			if (Content.LoadDmx(ToFString(File.File), Document)) { cs2::ReadModelMesh(Document, File.Filter, File.Transform, Mesh); }
		}
	}

	std::vector<bool> Keep;
	for (const std::string& Material : Mesh.Materials) { Keep.push_back(cs2::ClassifyMaterial(Material) == cs2::EMaterialUse::Visible); }
	const bool bFound = !Mesh.TriMaterial.empty();
	Mesh = Mesh.Filtered(Keep);
	if (Mesh.TriMaterial.empty())
	{
		// A model that only consists of tool materials was found, there is just nothing to see.
		if (!bFound || !ModelPath.StartsWith(TEXT("maps/"))) { Missing.Add(ModelPath); }
		Models.Add(ModelPath, nullptr);
		return nullptr;
	}

	for (const std::string& Material : Mesh.Materials) { Model->Slots.Add(ToFString(Material)); }
	const FString Path = MakeAssetPath(Destination / TEXT("Models"), ModelPath, TEXT("SM_"));
	// Models below "maps" are part of a compiled map, so they change with it.
	const bool bReuse = Options.bReuseExistingAssets && !(Content.IsFreshPackage() && ModelPath.StartsWith(TEXT("maps/")));
	Model->Mesh = bReuse ? LoadObject<UStaticMesh>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet) : nullptr;
	if (!Model->Mesh || Model->Mesh->GetStaticMaterials().Num() != Model->Slots.Num())
	{
		Model->Mesh = CreateMesh(Path, Mesh, EVmapMeshUse::Visible);
	}
	else if (Options.bLightweight && !Model->Mesh->GetNaniteSettings().bEnabled && Mesh.NumTriangles() >= Options.NaniteMinTriangles && IsOpaque(*Model->Mesh))
	{
		FStaticMeshCompilingManager::Get().FinishCompilation(MakeArrayView(&Model->Mesh, 1));
		FMeshNaniteSettings Nanite = Model->Mesh->GetNaniteSettings();
		Nanite.bEnabled = true;
		Model->Mesh->SetNaniteSettings(Nanite);
		Queue.Add(Model->Mesh);
		Created(Model->Mesh, false);
	}
	return Models.Add(ModelPath, MoveTemp(Model)).Get();
}

bool FVmapAssets::IsOpaque(const UStaticMesh& Mesh) const
{
	for (const FStaticMaterial& Slot : Mesh.GetStaticMaterials())
	{
		if (Slot.MaterialInterface && IsTranslucentBlendMode(Slot.MaterialInterface->GetBlendMode())) { return false; }
	}
	return true;
}

namespace VmapAssetsPrivate
{
	FVector3f ToPosition(const cs2::Vec3& P, float Scale)
	{
		return FVector3f(static_cast<float>(P.X * Scale), static_cast<float>(-P.Y * Scale), static_cast<float>(P.Z * Scale));
	}

	/** Copies a mesh into a description whose attributes are registered. Returns the slot name of every material. */
	TArray<FName> FillDescription(FMeshDescription& Description, FStaticMeshAttributes& Attributes, const cs2::TriMesh& Mesh, float Scale, bool bLinearColors, TArray<FVertexID>& Vertices)
	{
		Description.ReserveNewVertices(static_cast<int32>(Mesh.Positions.size()));
		Description.ReserveNewVertexInstances(static_cast<int32>(Mesh.Corners.size()));
		Description.ReserveNewTriangles(Mesh.NumTriangles());

		TVertexAttributesRef<FVector3f> Positions = Attributes.GetVertexPositions();
		TVertexInstanceAttributesRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals();
		TVertexInstanceAttributesRef<FVector2f> UVs = Attributes.GetVertexInstanceUVs();
		TVertexInstanceAttributesRef<FVector4f> Colors = Attributes.GetVertexInstanceColors();
		TPolygonGroupAttributesRef<FName> SlotNames = Attributes.GetPolygonGroupMaterialSlotNames();

		Vertices.Reserve(static_cast<int32>(Mesh.Positions.size()));
		for (const cs2::Vec3& P : Mesh.Positions)
		{
			const FVertexID Vertex = Description.CreateVertex();
			Positions[Vertex] = ToPosition(P, Scale);
			Vertices.Add(Vertex);
		}

		TArray<FName> Slots;
		TArray<FPolygonGroupID> Groups;
		for (size_t Index = 0; Index < Mesh.Materials.size(); ++Index)
		{
			const FName SlotName(*FString::Printf(TEXT("%s_%d"), *Sanitize(FPaths::GetBaseFilename(ToFString(Mesh.Materials[Index]))), static_cast<int32>(Index)));
			const FPolygonGroupID Group = Description.CreatePolygonGroup();
			SlotNames[Group] = SlotName;
			Groups.Add(Group);
			Slots.Add(SlotName);
		}

		for (int32 Tri = 0; Tri < Mesh.NumTriangles(); ++Tri)
		{
			FVertexInstanceID Instances[3];
			for (int32 K = 0; K < 3; ++K)
			{
				// Mirroring the Y axis turns the counter clockwise Source winding into the one Unreal expects.
				const cs2::MeshCorner& Corner = Mesh.Corners[static_cast<size_t>(Tri) * 3 + K];
				Instances[K] = Description.CreateVertexInstance(Vertices[Corner.Vertex]);
				Normals[Instances[K]] = FVector3f(static_cast<float>(Corner.Normal.X), static_cast<float>(-Corner.Normal.Y), static_cast<float>(Corner.Normal.Z)).GetSafeNormal();
				UVs.Set(Instances[K], 0, FVector2f(Corner.UV.X, Corner.UV.Y));
				// Static meshes store colours gamma encoded and convert them on their own, skeletal meshes take them as they are.
				const FLinearColor Tint = bLinearColors ? FromGamma(Corner.Tint) : FLinearColor(Corner.Tint[0], Corner.Tint[1], Corner.Tint[2]);
				Colors[Instances[K]] = FVector4f(Tint.R, Tint.G, Tint.B, 1.0f - Corner.Blend);
			}
			Description.CreateTriangle(Groups[Mesh.TriMaterial[Tri]], Instances);
		}
		return Slots;
	}
}

UStaticMesh* FVmapAssets::CreateMesh(const FString& PackagePath, const cs2::TriMesh& Mesh, EVmapMeshUse Use)
{
	FMeshDescription Description;
	FStaticMeshAttributes Attributes(Description);
	Attributes.Register();
	TArray<FVertexID> Vertices;
	const TArray<FName> SlotNames = VmapAssetsPrivate::FillDescription(Description, Attributes, Mesh, Options.UnitScale, true, Vertices);
	const bool bNeedsMaterial = Use == EVmapMeshUse::Visible || Use == EVmapMeshUse::Overlay;
	TArray<FStaticMaterial> Slots;
	for (int32 Index = 0; Index < SlotNames.Num(); ++Index)
	{
		Slots.Emplace(bNeedsMaterial ? GetMaterial(ToFString(Mesh.Materials[Index])) : nullptr, SlotNames[Index], SlotNames[Index]);
	}

	UStaticMesh* Existing = LoadObject<UStaticMesh>(nullptr, *PackagePath, nullptr, LOAD_NoWarn | LOAD_Quiet);
	UStaticMesh* Asset = Existing ? Existing : NewObject<UStaticMesh>(MakePackage(PackagePath), *FPackageName::GetShortName(PackagePath), RF_Public | RF_Standalone);
	if (Existing)
	{
		// Keep the old render data until the build replaces it: a component must not be given a mesh whose resources were released.
		FStaticMeshCompilingManager::Get().FinishCompilation(MakeArrayView(&Asset, 1));
	}
	Asset->SetNumSourceModels(1);
	FMeshBuildSettings& Settings = Asset->GetSourceModel(0).BuildSettings;
	Settings.bRecomputeNormals = false;
	Settings.bRecomputeTangents = true;
	Settings.bUseMikkTSpace = true;
	Settings.bRemoveDegenerates = true;
	Settings.bGenerateLightmapUVs = false;
	Asset->SetStaticMaterials(Slots);
	Asset->SetLightingGuid();
	Asset->CreateMeshDescription(0, MoveTemp(Description));
	Asset->CommitMeshDescription(0);

	FMeshNaniteSettings Nanite = Asset->GetNaniteSettings();
	Nanite.bEnabled = Use == EVmapMeshUse::Visible && Options.bEnableNanite && Mesh.NumTriangles() >= Options.NaniteMinTriangles && IsOpaque(*Asset);
	Asset->SetNaniteSettings(Nanite);

	Asset->CreateBodySetup();
	if (UBodySetup* Body = Asset->GetBodySetup())
	{
		Body->Modify();
		Body->RemoveSimpleCollision();
		if (Use == EVmapMeshUse::Trigger)
		{
			// Overlaps need simple collision; trigger brushes are convex in practice.
			FKConvexElem Hull;
			for (const cs2::Vec3& P : Mesh.Positions) { Hull.VertexData.Add(FVector(VmapAssetsPrivate::ToPosition(P, Options.UnitScale))); }
			Hull.UpdateElemBox();
			Body->AggGeom.ConvexElems.Add(Hull);
			Body->CollisionTraceFlag = CTF_UseSimpleAsComplex;
		}
		else { Body->CollisionTraceFlag = CTF_UseComplexAsSimple; }
		Body->InvalidatePhysicsData();
	}

	Queue.Add(Asset);
	Created(Asset, !Existing);
	return Asset;
}

FTransform FVmapAssets::ToBoneTransform(const cs2::Vec3& Position, const cs2::Vec4& Rotation, float Scale) const
{
	// The same mirror of Y as for everything else.
	FQuat Quat(-Rotation.X, Rotation.Y, -Rotation.Z, Rotation.W);
	Quat.Normalize();
	return FTransform(Quat, FVector(Position.X, -Position.Y, Position.Z) * Options.UnitScale, FVector(Scale));
}

bool FVmapAssets::CreateSkeletalMesh(const FString& ModelPath, const cs2::TriMesh& Mesh, FVmapAnimatedModel& Out)
{
	const FString Path = MakeAssetPath(Destination / TEXT("Models"), ModelPath, TEXT("SKM_"));
	if (USkeletalMesh* Existing = LoadObject<USkeletalMesh>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet))
	{
		// Never rebuilt in place: actors of an open level may be showing it. Delete the asset to get a new one.
		if (Existing->GetSkeleton() && Existing->GetMaterials().Num() == static_cast<int32>(Mesh.Materials.size())) { Out.Mesh = Existing; return true; }
		UE_LOG(LogVmapImporter, Warning, TEXT("%s does not match its model any more. Delete it and import again."), *Path);
		return false;
	}

	FMeshDescription Description;
	FSkeletalMeshAttributes Attributes(Description);
	Attributes.Register();
	TArray<FVertexID> Vertices;
	const TArray<FName> SlotNames = VmapAssetsPrivate::FillDescription(Description, Attributes, Mesh, Options.UnitScale, false, Vertices);

	FReferenceSkeleton Reference;
	{
		FReferenceSkeletonModifier Modifier(Reference, nullptr);
		const int32 Offset = Out.bExtraRoot ? 1 : 0;
		Attributes.ReserveNewBones(Out.BoneNames.Num());
		FSkeletalMeshAttributes::FBoneNameAttributesRef BoneNames = Attributes.GetBoneNames();
		FSkeletalMeshAttributes::FBoneParentIndexAttributesRef BoneParents = Attributes.GetBoneParentIndices();
		FSkeletalMeshAttributes::FBonePoseAttributesRef BonePoses = Attributes.GetBonePoses();
		for (int32 Bone = 0; Bone < Out.BoneNames.Num(); ++Bone)
		{
			const bool bRoot = Bone < Offset;
			const int32 Parent = bRoot ? INDEX_NONE : Out.Skeleton.Joints[Bone - Offset].Parent + Offset;
			const FTransform Pose = bRoot ? FTransform::Identity : ToBoneTransform(Out.Skeleton.Joints[Bone - Offset].Position, Out.Skeleton.Joints[Bone - Offset].Rotation);
			Modifier.Add(FMeshBoneInfo(Out.BoneNames[Bone], Out.BoneNames[Bone].ToString(), Parent), Pose);
			const FBoneID Id = Attributes.CreateBone();
			BoneNames.Set(Id, Out.BoneNames[Bone]);
			BoneParents.Set(Id, Parent);
			BonePoses.Set(Id, Pose);
		}
	}

	FSkinWeightsVertexAttributesRef Weights = Attributes.GetVertexSkinWeights();
	for (int32 Vertex = 0; Vertex < Vertices.Num(); ++Vertex)
	{
		const cs2::VertexInfluence& Influence = Mesh.Influences[Vertex];
		TArray<UE::AnimationCore::FBoneWeight, TInlineAllocator<4>> Bones;
		for (int32 K = 0; K < 4; ++K)
		{
			if (Influence.Weight[K] > 0.0f) { Bones.Emplace(static_cast<FBoneIndexType>(Influence.Joint[K] + (Out.bExtraRoot ? 1 : 0)), Influence.Weight[K]); }
		}
		Weights.Set(Vertices[Vertex], Bones);
	}

	TArray<FSkeletalMaterial> Slots;
	for (int32 Index = 0; Index < SlotNames.Num(); ++Index)
	{
		Slots.Emplace(GetMaterial(ToFString(Mesh.Materials[Index])), SlotNames[Index], SlotNames[Index]);
	}

	USkeletalMesh* Asset = NewObject<USkeletalMesh>(MakePackage(Path), *FPackageName::GetShortName(Path), RF_Public | RF_Standalone);
	const FMeshDescription* Descriptions[] = { &Description };
	if (!FStaticToSkeletalMeshConverter::InitializeSkeletalMeshFromMeshDescriptions(Asset, Descriptions, Slots, Reference, false, true))
	{
		Asset->ClearFlags(RF_Public | RF_Standalone);
		Asset->MarkAsGarbage();
		return false;
	}

	const FString SkeletonPath = MakeAssetPath(Destination / TEXT("Models"), ModelPath, TEXT("SKEL_"));
	USkeleton* Skeleton = LoadObject<USkeleton>(nullptr, *SkeletonPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
	const bool bNewSkeleton = Skeleton == nullptr;
	if (bNewSkeleton) { Skeleton = NewObject<USkeleton>(MakePackage(SkeletonPath), *FPackageName::GetShortName(SkeletonPath), RF_Public | RF_Standalone); }
	Asset->SetSkeleton(Skeleton);
	if (!Skeleton->MergeAllBonesToBoneTree(Asset)) { Skeleton->RecreateBoneTree(Asset); }
	Skeleton->SetPreviewMesh(Asset);
	Created(Skeleton, bNewSkeleton);
	Created(Asset, true);

	USkinnedAsset* Compiling = Asset;
	FSkinnedAssetCompilingManager::Get().FinishCompilation(MakeArrayView(&Compiling, 1));
	Out.Mesh = Asset;
	return true;
}

UAnimSequence* FVmapAssets::CreateAnimation(const FString& PackagePath, const cs2::AnimationClip& Clip, const FVmapAnimatedModel& Model)
{
	if (UAnimSequence* Existing = LoadObject<UAnimSequence>(nullptr, *PackagePath, nullptr, LOAD_NoWarn | LOAD_Quiet))
	{
		if (Existing->GetSkeleton() == Model.Mesh->GetSkeleton()) { return Existing; }
		UE_LOG(LogVmapImporter, Warning, TEXT("%s belongs to another skeleton. Delete it and import again."), *PackagePath);
		return nullptr;
	}

	UAnimSequence* Sequence = NewObject<UAnimSequence>(MakePackage(PackagePath), *FPackageName::GetShortName(PackagePath), RF_Public | RF_Standalone);
	Sequence->SetSkeleton(Model.Mesh->GetSkeleton());
	Sequence->SetPreviewMesh(Model.Mesh);

	// A sequence of N frames has N + 1 keys.
	const int32 NumKeys = FMath::Max(2, Clip.NumFrames);
	const int32 Whole = FMath::RoundToInt32(Clip.FrameRate);
	const FFrameRate Rate = FMath::IsNearlyEqual(Clip.FrameRate, static_cast<double>(Whole), 0.001) ? FFrameRate(Whole, 1) : FFrameRate(FMath::RoundToInt32(Clip.FrameRate * 1000.0), 1000);
	double Reach = 0.0;

	IAnimationDataController& Controller = Sequence->GetController();
	Controller.OpenBracket(LOCTEXT("ImportAnimation", "Import CS2 animation"), false);
	Controller.InitializeModel();
	Controller.SetFrameRate(Rate, false);
	Controller.SetNumberOfFrames(NumKeys - 1, false);
	for (const cs2::AnimationTrack& Track : Clip.Tracks)
	{
		const int32 Index = Model.Skeleton.Find(Track.Joint);
		if (Index == INDEX_NONE) { continue; }
		const cs2::Joint& Joint = Model.Skeleton.Joints[Index];
		TArray<FVector> Positions, Scales;
		TArray<FQuat> Rotations;
		for (int32 Key = 0; Key < NumKeys; ++Key)
		{
			const size_t Frame = static_cast<size_t>(FMath::Min(Key, Clip.NumFrames - 1));
			const FTransform Pose = ToBoneTransform(
				Frame < Track.Positions.size() ? Track.Positions[Frame] : Joint.Position,
				Frame < Track.Rotations.size() ? Track.Rotations[Frame] : Joint.Rotation,
				Frame < Track.Scales.size() ? Track.Scales[Frame] : 1.0f);
			Positions.Add(Pose.GetTranslation());
			Rotations.Add(Pose.GetRotation());
			Scales.Add(Pose.GetScale3D());
			if (Joint.Parent < 0) { Reach = FMath::Max(Reach, FVector::Dist(Pose.GetTranslation(), ToBoneTransform(Joint.Position, Joint.Rotation).GetTranslation())); }
		}
		const FName BoneName = Model.BoneNames[Index + (Model.bExtraRoot ? 1 : 0)];
		if (Controller.AddBoneCurve(BoneName, false)) { Controller.SetBoneTrackKeys(BoneName, Positions, Rotations, Scales, false); }
	}
	Controller.NotifyPopulated();
	Controller.CloseBracket(false);

	// Without a physics asset the bounds stay those of the bind pose, and the prop would vanish when it moves out of them.
	const FBoxSphereBounds Bounds = Model.Mesh->GetImportedBounds();
	const FVector Margin(Reach + Bounds.SphereRadius + Bounds.Origin.Size());
	Model.Mesh->SetPositiveBoundsExtension(Model.Mesh->GetPositiveBoundsExtension().ComponentMax(Margin));
	Model.Mesh->SetNegativeBoundsExtension(Model.Mesh->GetNegativeBoundsExtension().ComponentMax(Margin));
	Model.Mesh->CalculateExtendedBounds();
	Model.Mesh->MarkPackageDirty();
	Packages.AddUnique(Model.Mesh->GetPackage());

	Created(Sequence, true);
	return Sequence;
}

USkeletalMesh* FVmapAssets::GetAnimatedModel(const FString& ModelPath, const cs2::ModelAnimationFile& Animation, UAnimSequence*& OutSequence)
{
	OutSequence = nullptr;
	const FVmapModel* Static = GetModel(ModelPath);
	if (!Static) { return nullptr; }

	TUniquePtr<FVmapAnimatedModel>* Found = AnimatedModels.Find(ModelPath);
	if (!Found)
	{
		TUniquePtr<FVmapAnimatedModel> Model = MakeUnique<FVmapAnimatedModel>();
		cs2::TriMesh Mesh;
		bool bComplete = true;
		for (const cs2::ModelMeshFile& File : Static->Info.Meshes)
		{
			// The placement of the file inside the model is applied to the actor, so the joints keep their own space.
			cs2::DmxDocument Document;
			bComplete = Content.LoadDmx(ToFString(File.File), Document) && cs2::ReadModelMesh(Document, File.Filter, cs2::Affine(), Mesh, &Model->Skeleton) && bComplete;
		}
		std::vector<bool> Keep;
		for (const std::string& Material : Mesh.Materials) { Keep.push_back(cs2::ClassifyMaterial(Material) == cs2::EMaterialUse::Visible); }
		Mesh = Mesh.Filtered(Keep);

		int32 NumRoots = 0;
		TSet<FName> Used;
		for (const cs2::Joint& Joint : Model->Skeleton.Joints) { NumRoots += Joint.Parent < 0 ? 1 : 0; }
		// Unreal wants exactly one root.
		Model->bExtraRoot = NumRoots > 1;
		if (Model->bExtraRoot) { Model->BoneNames.Add(TEXT("CS2_Root")); Used.Add(TEXT("CS2_Root")); }
		for (const cs2::Joint& Joint : Model->Skeleton.Joints)
		{
			const FString Base = VmapAssetsPrivate::Sanitize(ToFString(Joint.Name));
			FName Name(*Base);
			for (int32 Number = 2; Used.Contains(Name); ++Number) { Name = FName(*FString::Printf(TEXT("%s_%d"), *Base, Number)); }
			Used.Add(Name);
			Model->BoneNames.Add(Name);
		}

		const bool bUsable = bComplete && !Mesh.TriMaterial.empty() && Mesh.Influences.size() == Mesh.Positions.size() && Model->Skeleton.Joints.size() < 30000;
		if (!bUsable || !CreateSkeletalMesh(ModelPath, Mesh, *Model)) { Model->Mesh = nullptr; }
		Found = &AnimatedModels.Add(ModelPath, MoveTemp(Model));
	}
	FVmapAnimatedModel& Model = **Found;
	if (!Model.Mesh) { return nullptr; }

	const FString Name = ToFString(Animation.Name);
	if (UAnimSequence** Known = Model.Animations.Find(Name)) { OutSequence = *Known; }
	else
	{
		cs2::DmxDocument Document;
		cs2::AnimationClip Clip;
		if (Content.LoadDmx(ToFString(Animation.File), Document) && cs2::ReadAnimation(Document, Clip))
		{
			OutSequence = CreateAnimation(MakeAssetPath(Destination / TEXT("Models"), ModelPath, TEXT("AS_"), *(TEXT("_") + VmapAssetsPrivate::Sanitize(Name))), Clip, Model);
		}
		Model.Animations.Add(Name, OutSequence);
	}
	return OutSequence ? Model.Mesh : nullptr;
}

void FVmapAssets::BuildQueuedMeshes()
{
	if (Queue.IsEmpty()) { return; }
	constexpr int32 BatchSize = 256;
	FScopedSlowTask Task(static_cast<float>(Queue.Num()), LOCTEXT("Building", "Building static meshes..."));
	Task.MakeDialog();
	for (int32 Start = 0; Start < Queue.Num(); Start += BatchSize)
	{
		const int32 Count = FMath::Min(BatchSize, Queue.Num() - Start);
		Task.EnterProgressFrame(static_cast<float>(Count));
		const TArray<UStaticMesh*> Batch(Queue.GetData() + Start, Count);
		UStaticMesh::BatchBuild(Batch, true);
	}
	for (UStaticMesh* Mesh : Queue) { Mesh->MarkPackageDirty(); }
	Queue.Reset();
}

#undef LOCTEXT_NAMESPACE
