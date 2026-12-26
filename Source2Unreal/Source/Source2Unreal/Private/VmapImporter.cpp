// Copyright (c) 2026 .keano. MIT License.
#include "VmapImporter.h"

#include <algorithm>
#include <cstring>

THIRD_PARTY_INCLUDES_START
#include "Cs2Overlay.h"
#include "Cs2SmartProp.h"
THIRD_PARTY_INCLUDES_END

#include "Animation/AnimSequence.h"
#include "Animation/SkeletalMeshActor.h"
#include "AssetCompilingManager.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/RectLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/PointLight.h"
#include "Engine/RectLight.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkyLight.h"
#include "Engine/SpotLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/TargetPoint.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "GameFramework/PlayerStart.h"
#include "HAL/IConsoleManager.h"
#include "LevelEditorSubsystem.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopedSlowTask.h"
#include "Materials/MaterialInterface.h"
#include "UObject/Package.h"
#include "VmapImportOptions.h"
#include "VmapLog.h"

#define LOCTEXT_NAMESPACE "VmapImporter"

namespace VmapImporterPrivate
{
	/** Things the game needs for itself but that mean nothing in Unreal. */
	bool IsIgnoredEntity(const std::string& ClassName)
	{
		static const TSet<FString> Ignored = {
			TEXT(""), TEXT("worldspawn"), TEXT("skybox_reference"), TEXT("sky_camera"), TEXT("env_sky"), TEXT("env_gradient_fog"), TEXT("env_cubemap_fog"),
			TEXT("env_combined_light_probe_volume"), TEXT("env_light_probe_volume"), TEXT("env_cubemap"), TEXT("env_cubemap_box"),
			TEXT("lightmap_player_space"), TEXT("env_volumetric_fog_controller"), TEXT("env_volumetric_fog_volume"), TEXT("info_null"),
		};
		return Ignored.Contains(ToFString(ClassName));
	}

	bool IsSpawn(const std::string& ClassName)
	{
		return cs2::StartsWith(ClassName, "info_player_") || cs2::StartsWith(ClassName, "info_deathmatch_spawn") || cs2::StartsWith(ClassName, "info_armsrace_");
	}

	FLinearColor ToLinear(const cs2::Vec4& Color)
	{
		return FLinearColor::FromSRGBColor(FLinearColor(Color.X, Color.Y, Color.Z).ToFColor(false));
	}
}

FTransform FVmapImporter::ToTransform(const cs2::Affine& Source) const
{
	// Source is right handed with Y to the left, Unreal left handed with Y to the right: conjugate by a mirror of Y.
	const auto Axis = [](const cs2::Vec3& V, double Sign) { return FVector(V.X * Sign, -V.Y * Sign, V.Z * Sign); };
	const FMatrix Matrix(Axis(Source.AxisX, 1), Axis(Source.AxisY, -1), Axis(Source.AxisZ, 1), Axis(Source.Origin, 1) * Options.UnitScale);
	FTransform Transform(Matrix);
	Transform.NormalizeRotation();
	return Transform;
}

bool FVmapImporter::IsTriggerClass(const std::string& ClassName)
{
	return cs2::StartsWith(ClassName, "trigger_") || cs2::StartsWith(ClassName, "func_buyzone") || cs2::StartsWith(ClassName, "func_bomb_target")
		|| cs2::StartsWith(ClassName, "func_hostage_rescue") || cs2::StartsWith(ClassName, "func_nav_") || cs2::StartsWith(ClassName, "func_no")
		|| cs2::StartsWith(ClassName, "post_processing_volume") || cs2::StartsWith(ClassName, "env_volumetric_fog") || cs2::StartsWith(ClassName, "point_nav");
}

FString FVmapImporter::MeshAssetPath(const cs2::SceneNode& Node, const TCHAR* Suffix) const
{
	const FString* Document = DocumentNames.Find(Node.Doc);
	const FString DocumentName = Document ? *Document : MapName;
	// The element index is unique within a file, the node id is what Hammer shows.
	const FString Name = FString::Printf(TEXT("%s_%d_%d"), *FPaths::GetBaseFilename(DocumentName), Node.Doc->GetInt(Node.Element, "nodeID"), Node.Element);
	return FVmapAssets::MakeAssetPath(Assets->MapFolder() / TEXT("Meshes"), DocumentName + TEXT("/") + Name, TEXT("SM_"), Suffix);
}

FVmapImportResult FVmapImporter::Run()
{
	FString MapFile = Options.MapFile.FilePath;
	if (MapFile.IsEmpty() || !FPaths::FileExists(MapFile))
	{
		Result.Error = TEXT("Choose a .vmap or .vpk file first.");
		return Result;
	}
	if (!FPackageName::IsValidLongPackageName(Options.Destination.Path.IsEmpty() ? TEXT("/Game/CS2") : Options.Destination.Path / TEXT("Check")))
	{
		Result.Error = FString::Printf(TEXT("'%s' is not a valid content folder. Use something like /Game/CS2."), *Options.Destination.Path);
		return Result;
	}
	if (GEditor->PlayWorld)
	{
		Result.Error = TEXT("Stop Play In Editor before importing.");
		return Result;
	}

	const double StartTime = FPlatformTime::Seconds();
	FScopedSlowTask Task(100.0f, LOCTEXT("Importing", "Importing CS2 map..."));
	Task.MakeDialog(true);

	Task.EnterProgressFrame(5.0f, LOCTEXT("Reading", "Reading map..."));
	Content = MakeUnique<FVmapContent>(Options, MapFile);
	MapFile = Content->Prepare(Result.Error);
	if (MapFile.IsEmpty()) { return Result; }
	MapName = FPaths::GetBaseFilename(MapFile);
	Root = Content->LoadMap(FPaths::ConvertRelativePathToFull(MapFile), Result.Error);
	if (!Root) { return Result; }

	cs2::SceneOptions SceneOptions;
	SceneOptions.bSkipHidden = Options.bSkipHiddenObjects;
	SceneOptions.bSkipEditorOnly = Options.bSkipEditorOnlyObjects;
	SceneOptions.bSkybox = Options.bImport3DSkybox;
	SceneOptions.bSmartProps = Options.bImportProps && Options.bImportSmartProps;
	DocumentNames.Add(Root, MapName);
	cs2::BuildScene(*Root, SceneOptions, [this](const std::string& Path)
	{
		const FString MapPath = ToFString(Path);
		const cs2::DmxDocument* Document = Content->FindMap(MapPath);
		if (Document && !DocumentNames.Contains(Document))
		{
			// Two prefabs can share a file name, so keep the folders below "maps".
			FString Name = FPaths::GetBaseFilename(MapPath, false);
			Name.RemoveFromStart(TEXT("maps/"));
			DocumentNames.Add(Document, Name);
		}
		return Document;
	}, Scene);

	const auto Cancelled = [this]() { Result.Error = TEXT("The import was cancelled."); return Result; };

	Task.EnterProgressFrame(25.0f, LOCTEXT("Gathering", "Collecting props and materials..."));
	if (!GatherAssets() || Task.ShouldCancel()) { return Cancelled(); }

	Task.EnterProgressFrame(5.0f, LOCTEXT("CreatingLevel", "Creating level..."));
	if (!OpenLevel()) { return Result; }
	Assets = MakeUnique<FVmapAssets>(Options, *Content, MapName);

	Task.EnterProgressFrame(25.0f, LOCTEXT("Meshes", "Creating world geometry..."));
	if (!ImportMeshes()) { return Cancelled(); }
	if (Options.bImportOverlays) { ImportOverlays(); }
	ImportCables();

	Task.EnterProgressFrame(20.0f, LOCTEXT("Entities", "Placing props, lights and entities..."));
	if (!ImportEntities()) { return Cancelled(); }

	Task.EnterProgressFrame(15.0f, LOCTEXT("BuildMeshes", "Building meshes..."));
	Assets->BuildQueuedMeshes();
	FAssetCompilingManager::Get().FinishAllCompilation();

	Task.EnterProgressFrame(5.0f, LOCTEXT("Saving", "Saving..."));
	World->MarkPackageDirty();
	if (Options.bSaveWhenDone)
	{
		if (!UEditorLoadingAndSavingUtils::SavePackages(Assets->GetPackages(), true)) { Result.Warnings.Add(TEXT("Some assets could not be saved.")); }
		if (Options.bCreateNewLevel) { GEditor->GetEditorSubsystem<ULevelEditorSubsystem>()->SaveCurrentLevel(); }
	}
	GEditor->RedrawLevelEditingViewports();

	Result.bSuccess = true;
	Report();
	UE_LOG(LogVmapImporter, Display, TEXT("Imported %s in %.1f s: %d mesh actors, %d props (%d smart props, %d animated), %d lights, %d entities, %d warnings"),
		*MapName, FPlatformTime::Seconds() - StartTime, Result.NumMeshActors, Result.NumProps, Result.NumSmartProps, Result.NumAnimated, Result.NumLights, Result.NumEntities, Result.Warnings.Num());
	for (const FString& Warning : Result.Warnings) { UE_LOG(LogVmapImporter, Warning, TEXT("%s"), *Warning); }
	return Result;
}

bool FVmapImporter::GatherSmartProps()
{
	// A smart prop can place other smart props, so keep going until nothing new turns up.
	TMap<FString, TUniquePtr<cs2::Kv3Value>> Files;
	TSet<FString> Wanted;
	for (const cs2::SceneNode& Node : Scene.SmartProps) { Wanted.Add(ToFString(cs2::NormalizePath(Node.Doc->GetString(Node.Element, "smartPropFilename")))); }
	for (int32 Round = 0; Round < 32 && Wanted.Num() > 0; ++Round)
	{
		if (!Content->Extract(Wanted)) { return false; }
		std::set<std::string> References;
		for (const FString& Path : Wanted)
		{
			TUniquePtr<cs2::Kv3Value> File = MakeUnique<cs2::Kv3Value>();
			if (Content->LoadSmartProp(Path, *File)) { cs2::CollectSmartPropReferences(*File, References); }
			else { File.Reset(); }
			Files.Add(Path, MoveTemp(File));
		}
		Wanted.Reset();
		for (const std::string& Reference : References)
		{
			const FString Path = ToFString(Reference);
			if (!Files.Contains(Path)) { Wanted.Add(Path); }
		}
	}

	cs2::SmartPropNotes Notes;
	const auto Find = [&Files](const std::string& Path) -> const cs2::Kv3Value*
	{
		const TUniquePtr<cs2::Kv3Value>* File = Files.Find(ToFString(Path));
		return File ? File->Get() : nullptr;
	};
	for (const cs2::SceneNode& Node : Scene.SmartProps)
	{
		if (cs2::BuildSmartProp(Node, Find, Scene.Entities, Notes) > 0) { ++Result.NumSmartProps; }
	}
	for (const std::string& File : Notes.MissingFiles) { Result.Warnings.Add(FString::Printf(TEXT("Smart prop not found: %s"), *ToFString(File))); }
	for (const auto& Item : Notes.Simplified) { Result.Warnings.Add(FString::Printf(TEXT("Smart props, simplified %d x: %s"), Item.second, *ToFString(Item.first))); }
	return true;
}

bool FVmapImporter::GatherAssets()
{
	cs2::SetNoDrawMaterials({});
	if (!Scene.SmartProps.empty() && !GatherSmartProps()) { return false; }

	TSet<FString> ModelPaths, MaterialPaths;
	if (Options.bImportProps)
	{
		for (const cs2::SceneEntity& Entity : Scene.Entities)
		{
			const FString Model = ToFString(cs2::NormalizePath(Entity.Get("model")));
			if (Model.EndsWith(TEXT(".vmdl"))) { ModelPaths.Add(Model); }
			const FString Override = ToFString(cs2::NormalizePath(Entity.Get("materialoverride")));
			if (Override.EndsWith(TEXT(".vmat"))) { MaterialPaths.Add(Override); }
			for (const auto& Replacement : Entity.Materials) { MaterialPaths.Add(ToFString(Replacement.second)); }
		}
		if (!Content->Extract(ModelPaths)) { return false; }
	}
	if (!Options.bImportMaterials) { return true; }

	const auto AddMaterial = [&MaterialPaths](const std::string& Path)
	{
		const std::string Normal = cs2::NormalizePath(Path);
		if (cs2::ClassifyMaterial(Normal) == cs2::EMaterialUse::Visible) { MaterialPaths.Add(ToFString(Normal)); }
	};
	TSet<TPair<const cs2::DmxDocument*, int32>> Seen;
	for (const cs2::SceneNode& Node : Scene.Meshes)
	{
		bool bAlreadyIn = false;
		Seen.Add({ Node.Doc, Node.Element }, &bAlreadyIn);
		if (bAlreadyIn || (Node.bOverlay && !Options.bImportOverlays)) { continue; }
		for (const std::string& Material : Node.Doc->GetStrings(Node.Doc->GetElement(Node.Element, "meshData"), "materials")) { AddMaterial(Material); }
	}
	for (const cs2::SceneNode& Cable : Scene.Cables) { AddMaterial(Cable.Doc->GetString(Cable.Element, "materialName")); }

	for (const FString& ModelPath : ModelPaths)
	{
		cs2::ModelInfo Info;
		if (!Content->LoadModel(ModelPath, Info)) { continue; }
		for (const auto& Skin : Info.Skins) { for (const auto& Remap : Skin.second) { AddMaterial(Remap.second); } }
		for (const cs2::ModelMeshFile& Mesh : Info.Meshes)
		{
			cs2::DmxDocument Document;
			if (!Content->LoadDmx(ToFString(Mesh.File), Document)) { continue; }
			for (int32 Element = 0; Element < Document.Num(); ++Element)
			{
				if (Document.TypeOf(Element) == "DmeMaterial") { AddMaterial(Document.GetString(Element, "mtlName")); }
			}
		}
	}
	if (!Content->Extract(MaterialPaths)) { return false; }

	std::vector<std::string> NoDraw;
	for (const FString& Path : MaterialPaths)
	{
		cs2::MaterialInfo Info;
		if (Content->LoadMaterial(Path, Info) && Info.bNoDraw) { NoDraw.push_back(ToStdString(Path)); }
	}
	cs2::SetNoDrawMaterials(std::move(NoDraw));
	return true;
}

bool FVmapImporter::OpenLevel()
{
	if (Options.bCreateNewLevel)
	{
		FString Base = Options.Destination.Path.IsEmpty() ? FString(TEXT("/Game/CS2")) : Options.Destination.Path;
		while (Base.EndsWith(TEXT("/"))) { Base.LeftChopInline(1); }
		const FString Wanted = FVmapAssets::MakeAssetPath(Base, MapName / MapName, TEXT(""));
		FString Path = Wanted;
		for (int32 Number = 2; FPackageName::DoesPackageExist(Path) || FindPackage(nullptr, *Path); ++Number) { Path = FString::Printf(TEXT("%s_%d"), *Wanted, Number); }

		if (!FEditorFileUtils::SaveDirtyPackages(true, true, false))
		{
			Result.Error = TEXT("The import was cancelled.");
			return false;
		}
		if (!GEditor->GetEditorSubsystem<ULevelEditorSubsystem>()->NewLevel(Path, false))
		{
			Result.Error = FString::Printf(TEXT("Could not create the level %s."), *Path);
			return false;
		}
		Result.LevelPath = Path;
	}
	World = GEditor->GetEditorWorldContext().World();
	if (!World)
	{
		Result.Error = TEXT("No level is open.");
		return false;
	}
	if (Result.LevelPath.IsEmpty()) { Result.LevelPath = World->GetPackage()->GetName(); }
	return true;
}

template <typename T> T* FVmapImporter::Spawn(const FTransform& Transform, const FString& Label, const FString& Folder)
{
	FActorSpawnParameters Parameters;
	Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Parameters.OverrideLevel = World->GetCurrentLevel();
	Parameters.ObjectFlags = RF_Transactional;
	T* Actor = World->SpawnActor<T>(T::StaticClass(), Transform, Parameters);
	if (Actor)
	{
		// Light actors ship with a rotation of their own that would otherwise be combined with ours.
		Actor->SetActorTransform(Transform);
		Actor->SetActorLabel(Label, false);
		Actor->SetFolderPath(FName(*(MapName / Folder)));
	}
	return Actor;
}

void FVmapImporter::ApplyTint(UPrimitiveComponent& Component, const cs2::Vec4& Tint)
{
	const FLinearColor Color = VmapImporterPrivate::ToLinear(Tint);
	if (Color.Equals(FLinearColor::White, 0.001f)) { return; }
	// The materials expect one minus the tint, see FVmapAssets::GetMaster.
	Component.SetDefaultCustomPrimitiveDataVector3(0, FVector(1.0f - Color.R, 1.0f - Color.G, 1.0f - Color.B));
}

AActor* FVmapImporter::SpawnMesh(UStaticMesh* Mesh, const FTransform& Transform, const FString& Label, const FString& Folder, const cs2::Vec4& Tint)
{
	AStaticMeshActor* Actor = Spawn<AStaticMeshActor>(Transform, Label, Folder);
	if (!Actor) { return nullptr; }
	UStaticMeshComponent* Component = Actor->GetStaticMeshComponent();
	Component->SetMobility(EComponentMobility::Static);
	Component->SetStaticMesh(Mesh);
	ApplyTint(*Component, Tint);
	return Actor;
}

void FVmapImporter::SpawnInvisible(UStaticMesh* Mesh, const FTransform& Transform, const FString& Label, const FString& Folder, FName Profile, const FString& ClassName)
{
	AStaticMeshActor* Actor = Cast<AStaticMeshActor>(SpawnMesh(Mesh, Transform, Label, Folder, cs2::Vec4{ 1, 1, 1, 1 }));
	if (!Actor) { return; }
	UStaticMeshComponent* Component = Actor->GetStaticMeshComponent();
	Component->SetVisibility(false);
	Component->SetHiddenInGame(true);
	Component->SetCastShadow(false);
	Component->SetCollisionProfileName(Profile);
	Component->SetGenerateOverlapEvents(Profile == TEXT("Trigger"));
	if (!ClassName.IsEmpty()) { Actor->Tags.Add(FName(*ClassName)); }
	++Result.NumMeshActors;
}

const FVmapImporter::FGeometry& FVmapImporter::GetGeometry(const cs2::SceneNode& Node, bool bTrigger)
{
	const TPair<const cs2::DmxDocument*, int32> Key(Node.Doc, Node.Element);
	if (const FGeometry* Found = Geometry.Find(Key)) { return *Found; }

	FGeometry Out;
	cs2::TriMesh Mesh;
	if (cs2::ReadHammerMesh(*Node.Doc, Node.Element, Mesh))
	{
		const auto Extract = [&](cs2::EMaterialUse Use, EVmapMeshUse MeshUse, const TCHAR* Suffix) -> UStaticMesh*
		{
			std::vector<bool> Keep;
			for (const std::string& Material : Mesh.Materials) { Keep.push_back((bTrigger ? cs2::EMaterialUse::Trigger : cs2::ClassifyMaterial(Material)) == Use); }
			const cs2::TriMesh Part = Mesh.Filtered(Keep);
			return Part.TriMaterial.empty() ? nullptr : Assets->CreateMesh(MeshAssetPath(Node, Suffix), Part, MeshUse);
		};
		Out.Visible = Extract(cs2::EMaterialUse::Visible, EVmapMeshUse::Visible, TEXT(""));
		if (Options.bImportClips)
		{
			Out.Collision = Extract(cs2::EMaterialUse::Collision, EVmapMeshUse::Collision, TEXT("_Clip"));
			Out.PlayerCollision = Extract(cs2::EMaterialUse::PlayerCollision, EVmapMeshUse::Collision, TEXT("_PlayerClip"));
		}
		if (Options.bImportTriggers) { Out.Trigger = Extract(cs2::EMaterialUse::Trigger, EVmapMeshUse::Trigger, TEXT("_Trigger")); }
	}
	return Geometry.Add(Key, Out);
}

bool FVmapImporter::ImportMeshes()
{
	TMap<FIntVector, cs2::TriMesh> Cells;
	FScopedSlowTask Task(static_cast<float>(Scene.Meshes.size()), LOCTEXT("WorldGeometry", "Creating world geometry..."));
	for (const cs2::SceneNode& Node : Scene.Meshes)
	{
		Task.EnterProgressFrame(1.0f);
		if (Task.ShouldCancel()) { return false; }
		if (Node.bOverlay) { continue; }

		const bool bTrigger = IsTriggerClass(Node.ClassName);
		if (bTrigger && !Options.bImportTriggers) { continue; }

		const FTransform Transform = ToTransform(Node.World);
		const FString ClassName = ToFString(Node.ClassName);
		const FString Label = FString::Printf(TEXT("%s_%d"), ClassName.IsEmpty() ? TEXT("Mesh") : *ClassName, Node.Doc->GetInt(Node.Element, "nodeID"));
		const FString Folder = ToFString(Node.Path);

		// Only plain world brushes are merged; tool brushes keep their own actors because they behave differently.
		if (Options.bMergeWorldGeometry && Node.ClassName.empty() && !Node.bSkybox)
		{
			cs2::TriMesh Mesh;
			if (!cs2::ReadHammerMesh(*Node.Doc, Node.Element, Mesh)) { continue; }
			std::vector<bool> Keep;
			bool bAllVisible = true;
			for (const std::string& Material : Mesh.Materials)
			{
				const cs2::EMaterialUse Use = cs2::ClassifyMaterial(Material);
				Keep.push_back(Use == cs2::EMaterialUse::Visible);
				const bool bLeftOut = Use == cs2::EMaterialUse::Discard || (Use == cs2::EMaterialUse::Trigger ? !Options.bImportTriggers : !Options.bImportClips);
				bAllVisible = bAllVisible && (Use == cs2::EMaterialUse::Visible || bLeftOut);
			}
			if (bAllVisible)
			{
				const double Size = FMath::Max(256.0f, Options.MergeCellSize);
				const cs2::Vec3& At = Node.World.Origin;
				const FIntVector Cell(FMath::FloorToInt32(At.X / Size), FMath::FloorToInt32(At.Y / Size), FMath::FloorToInt32(At.Z / Size));
				const cs2::Affine ToCell = cs2::Affine::FromTranslation(cs2::Vec3(-Cell.X * Size, -Cell.Y * Size, -Cell.Z * Size)) * Node.World;
				Cells.FindOrAdd(Cell).Append(Mesh.Filtered(Keep), ToCell, Node.Tint);
				continue;
			}
		}

		const FGeometry Parts = GetGeometry(Node, bTrigger);
		if (Parts.Visible)
		{
			AActor* Actor = SpawnMesh(Parts.Visible, Transform, Label, Folder.IsEmpty() ? FString(TEXT("World")) : FString(TEXT("World")) / Folder, Node.Tint);
			if (Actor && !ClassName.IsEmpty()) { Actor->Tags.Add(FName(*ClassName)); }
			if (Actor && Node.bSkybox) { Actor->SetActorEnableCollision(false); }
			++Result.NumMeshActors;
		}
		if (Node.bSkybox) { continue; }
		if (Parts.Collision) { SpawnInvisible(Parts.Collision, Transform, Label + TEXT("_Clip"), TEXT("Clips"), TEXT("BlockAll"), ClassName); }
		if (Parts.PlayerCollision) { SpawnInvisible(Parts.PlayerCollision, Transform, Label + TEXT("_PlayerClip"), TEXT("Clips"), TEXT("InvisibleWall"), ClassName); }
		if (Parts.Trigger) { SpawnInvisible(Parts.Trigger, Transform, Label, TEXT("Triggers"), TEXT("Trigger"), ClassName); }
	}

	for (TPair<FIntVector, cs2::TriMesh>& Cell : Cells)
	{
		if (Cell.Value.TriMaterial.empty()) { continue; }
		const double Size = FMath::Max(256.0f, Options.MergeCellSize);
		const FString Name = FString::Printf(TEXT("World_%d_%d_%d"), Cell.Key.X, Cell.Key.Y, Cell.Key.Z);
		UStaticMesh* Mesh = Assets->CreateMesh(FVmapAssets::MakeAssetPath(Assets->MapFolder() / TEXT("Meshes"), Name, TEXT("SM_")), Cell.Value, EVmapMeshUse::Visible);
		const cs2::Affine Placement = cs2::Affine::FromTranslation(cs2::Vec3(Cell.Key.X * Size, Cell.Key.Y * Size, Cell.Key.Z * Size));
		SpawnMesh(Mesh, ToTransform(Placement), Name, TEXT("World"), cs2::Vec4{ 1, 1, 1, 1 });
		++Result.NumMeshActors;
	}
	return true;
}

void FVmapImporter::ImportOverlays()
{
	const bool bAny = std::any_of(Scene.Meshes.begin(), Scene.Meshes.end(), [](const cs2::SceneNode& Node) { return Node.bOverlay; });
	if (!bAny) { return; }

	std::vector<cs2::WorldPiece> Pieces;
	for (const cs2::SceneNode& Node : Scene.Meshes)
	{
		if (Node.bOverlay || IsTriggerClass(Node.ClassName)) { continue; }
		cs2::TriMesh Mesh;
		if (!cs2::ReadHammerMesh(*Node.Doc, Node.Element, Mesh)) { continue; }
		std::vector<bool> Keep;
		for (const std::string& Material : Mesh.Materials) { Keep.push_back(cs2::ClassifyMaterial(Material) == cs2::EMaterialUse::Visible); }
		cs2::WorldPiece Piece;
		Piece.Mesh.Append(Mesh.Filtered(Keep), Node.World, cs2::Vec4{ 1, 1, 1, 1 });
		Piece.ComputeBounds();
		Pieces.push_back(std::move(Piece));
	}

	int32 Number = 0;
	int32 NumFloating = 0;
	for (const cs2::SceneNode& Node : Scene.Meshes)
	{
		if (!Node.bOverlay) { continue; }
		cs2::TriMesh Local, Draped;
		if (!cs2::ReadHammerMesh(*Node.Doc, Node.Element, Local)) { continue; }
		Draped.Append(Local, Node.World, cs2::Vec4{ 1, 1, 1, 1 });

		// Stacked overlays are told apart by a tiny extra distance per render order.
		const int32 Order = FMath::Clamp(Node.Doc->GetInt(Node.Element, "renderOrder"), 0, 20);
		if (!cs2::ProjectOverlay(Draped, Pieces, Node.Doc->GetFloat(Node.Element, "projectionFar", 128.0f), 0.1 + 0.05 * Order)) { ++NumFloating; }

		// Every overlay is draped differently, so each one gets its own mesh, stored around the overlay's origin.
		cs2::TriMesh Final;
		Final.Append(Draped, cs2::Affine::FromTranslation(Node.World.Origin * -1.0), cs2::Vec4{ 1, 1, 1, 1 });
		UStaticMesh* Mesh = Assets->CreateMesh(MeshAssetPath(Node, *FString::Printf(TEXT("_Overlay%d"), Number)), Final, EVmapMeshUse::Overlay);
		AStaticMeshActor* Actor = Cast<AStaticMeshActor>(SpawnMesh(Mesh, ToTransform(cs2::Affine::FromTranslation(Node.World.Origin)),
			FString::Printf(TEXT("Overlay_%d"), Node.Doc->GetInt(Node.Element, "nodeID")), TEXT("Overlays"), Node.Tint));
		if (Actor)
		{
			UStaticMeshComponent* Component = Actor->GetStaticMeshComponent();
			Component->SetCastShadow(false);
			Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Component->SetTranslucentSortPriority(Order);
			Component->bAffectDistanceFieldLighting = false;
			++Result.NumMeshActors;
		}
		++Number;
	}
	if (NumFloating > 0) { Result.Warnings.Add(FString::Printf(TEXT("%d overlays have no brush behind them (they may lie on a prop) and were placed as they are in Hammer."), NumFloating)); }
}

void FVmapImporter::ImportCables()
{
	int32 Number = 0;
	for (const cs2::SceneNode& Node : Scene.Cables)
	{
		cs2::TriMesh Mesh;
		if (!cs2::ReadCable(*Node.Doc, Node.Element, Mesh)) { continue; }
		// Instances share the asset path, so the running number keeps them apart.
		UStaticMesh* Asset = Assets->CreateMesh(MeshAssetPath(Node, *FString::Printf(TEXT("_Cable%d"), Number++)), Mesh, EVmapMeshUse::Visible);
		if (SpawnMesh(Asset, ToTransform(Node.World), FString::Printf(TEXT("Cable_%d"), Node.Doc->GetInt(Node.Element, "nodeID")), TEXT("Cables"), Node.Tint)) { ++Result.NumMeshActors; }
	}
}

bool FVmapImporter::ImportEntities()
{
	FScopedSlowTask Task(static_cast<float>(Scene.Entities.size()), LOCTEXT("PlacingEntities", "Placing props, lights and entities..."));
	for (const cs2::SceneEntity& Entity : Scene.Entities)
	{
		Task.EnterProgressFrame(1.0f);
		if (Task.ShouldCancel()) { return false; }

		if (ToFString(cs2::NormalizePath(Entity.Get("model"))).EndsWith(TEXT(".vmdl")))
		{
			if (Options.bImportProps) { ImportProp(Entity); }
			continue;
		}
		// Only geometry matters in the 3D skybox.
		if (Entity.bSkybox) { continue; }
		if (cs2::StartsWith(Entity.ClassName, "light_"))
		{
			if (Options.bImportLights && ImportLight(Entity)) { ++Result.NumLights; }
			continue;
		}
		if (!Options.bImportEntities || VmapImporterPrivate::IsIgnoredEntity(Entity.ClassName)) { continue; }

		const FString ClassName = ToFString(Entity.ClassName);
		const FString Name = ToFString(Entity.Get("targetname"));
		const FString Label = Name.IsEmpty() ? ClassName : Name;
		FTransform Transform = ToTransform(Entity.World);
		Transform.SetScale3D(FVector::OneVector);
		AActor* Actor = nullptr;
		if (VmapImporterPrivate::IsSpawn(Entity.ClassName))
		{
			// CS2 spawns mark the feet of a player, Unreal's the middle of the capsule.
			Transform.AddToTranslation(FVector(0, 0, 92.0));
			Transform.SetRotation(FRotator(0, Transform.Rotator().Yaw, 0).Quaternion());
			APlayerStart* Start = Spawn<APlayerStart>(Transform, Label, TEXT("Spawns"));
			if (Start)
			{
				Start->PlayerStartTag = cs2::Contains(Entity.ClassName, "counterterrorist") ? FName(TEXT("CT")) : cs2::Contains(Entity.ClassName, "terrorist") ? FName(TEXT("T")) : FName(*ClassName);
			}
			Actor = Start;
		}
		else { Actor = Spawn<ATargetPoint>(Transform, Label, FString(TEXT("Entities")) / ClassName); }
		if (!Actor) { continue; }

		Actor->Tags.Add(FName(*ClassName));
		for (const std::pair<const std::string, std::string>& Key : Entity.Keys)
		{
			const FString Tag = ToFString(Key.first) + TEXT("=") + ToFString(Key.second);
			if (!Key.second.empty() && Key.first != "classname" && Tag.Len() < 512) { Actor->Tags.Add(FName(*Tag)); }
		}
		++Result.NumEntities;
	}
	PlaceBatches();
	if (Options.bLightweight) { LimitShadows(); }
	if (Options.bCreateSky) { ImportSky(); }
	return true;
}

UPrimitiveComponent* FVmapImporter::SpawnAnimated(const cs2::SceneEntity& Entity, const FVmapModel& Model, const FString& ModelPath, const FString& Label, const FString& Folder)
{
	if (!Options.bImportAnimations) { return nullptr; }
	const cs2::ModelAnimationFile* Animation = nullptr;
	bool bLoop = false;
	for (const char* Key : { "startinganim", "defaultanim", "idleanim" })
	{
		const std::string Name = Entity.Get(Key);
		if (Name.empty()) { continue; }
		for (const cs2::ModelAnimationFile& File : Model.Info.Animations)
		{
			if (!Animation && cs2::EqualsNoCase(File.Name, Name)) { Animation = &File; }
		}
		if (!Animation) { continue; }
		const std::string Mode = cs2::ToLower(Entity.Get(std::strcmp(Key, "startinganim") == 0 ? "startinganimationloopmode" : "idleanimationloopmode"));
		bLoop = cs2::Contains(Mode, "not_looping") ? false : cs2::Contains(Mode, "looping") || Animation->bLooping;
		break;
	}
	if (!Animation) { return nullptr; }

	UAnimSequence* Sequence = nullptr;
	USkeletalMesh* Mesh = Assets->GetAnimatedModel(ModelPath, *Animation, Sequence);
	if (!Mesh || !Sequence)
	{
		Result.Warnings.AddUnique(FString::Printf(TEXT("The animation '%s' of %s could not be read, so it stands still."), *ToFString(Animation->Name), *ModelPath));
		return nullptr;
	}
	const cs2::Affine Placement = Entity.World * Model.Info.Meshes[0].Transform;
	ASkeletalMeshActor* Actor = Spawn<ASkeletalMeshActor>(ToTransform(Placement), Label, Folder);
	if (!Actor) { return nullptr; }
	USkeletalMeshComponent* Component = Actor->GetSkeletalMeshComponent();
	Component->SetSkeletalMeshAsset(Mesh);
	Component->OverrideAnimationData(Sequence, bLoop, true);
	// Also moves in the editor, until the level is loaded again.
	Component->SetUpdateAnimationInEditor(true);
	++Result.NumAnimated;
	return Component;
}

void FVmapImporter::SetUpProp(UPrimitiveComponent& Component, const FPropBatch& Prop) const
{
	if (!Prop.bCollision) { Component.SetCollisionEnabled(ECollisionEnabled::NoCollision); }
	if (!Prop.bShadow) { Component.SetCastShadow(false); }
	for (int32 Slot = 0; Slot < Prop.Materials.Num(); ++Slot)
	{
		if (Prop.Materials[Slot]) { Component.SetMaterial(Slot, Prop.Materials[Slot]); }
	}
}

void FVmapImporter::PlaceBatches()
{
	for (const TPair<FString, FPropBatch>& Item : Batches)
	{
		const FPropBatch& Prop = Item.Value;
		if (Prop.Transforms.Num() == 1)
		{
			AStaticMeshActor* Actor = Cast<AStaticMeshActor>(SpawnMesh(Prop.Mesh, Prop.Transforms[0], Prop.Label, Prop.Folder, Prop.Tint));
			if (!Actor) { continue; }
			Actor->Tags.Add(Prop.ClassName);
			SetUpProp(*Actor->GetStaticMeshComponent(), Prop);
			continue;
		}
		AActor* Actor = Spawn<AActor>(FTransform::Identity, FString::Printf(TEXT("%s_x%d"), *Prop.Label, Prop.Transforms.Num()), Prop.Folder);
		if (!Actor) { continue; }
		UInstancedStaticMeshComponent* Component = NewObject<UInstancedStaticMeshComponent>(Actor, TEXT("Instances"), RF_Transactional);
		Component->SetMobility(EComponentMobility::Static);
		Component->SetStaticMesh(Prop.Mesh);
		Component->SetCollisionProfileName(TEXT("BlockAll"));
		ApplyTint(*Component, Prop.Tint);
		SetUpProp(*Component, Prop);
		Actor->SetRootComponent(Component);
		Actor->AddInstanceComponent(Component);
		Component->AddInstances(Prop.Transforms, false);
		Component->RegisterComponent();
		Actor->Tags.Add(Prop.ClassName);
	}
	Batches.Reset();
}

void FVmapImporter::LimitShadows()
{
	const IConsoleVariable* MegaLights = IConsoleManager::Get().FindConsoleVariable(TEXT("r.MegaLights.EnableForProject"));
	if ((MegaLights && MegaLights->GetInt() != 0) || ShadowLights.Num() <= Options.MaxShadowLights) { return; }
	ShadowLights.Sort([](const TPair<float, ULocalLightComponent*>& A, const TPair<float, ULocalLightComponent*>& B) { return A.Key > B.Key; });
	const int32 Kept = FMath::Max(0, Options.MaxShadowLights);
	for (int32 Index = Kept; Index < ShadowLights.Num(); ++Index) { ShadowLights[Index].Value->SetCastShadows(false); }
	Result.Warnings.Add(FString::Printf(TEXT("Lightweight: the %d strongest of %d local lights cast shadows, the others can shine through walls."), Kept, ShadowLights.Num()));
}

void FVmapImporter::ImportProp(const cs2::SceneEntity& Entity)
{
	const FString ModelPath = ToFString(cs2::NormalizePath(Entity.Get("model")));
	const FVmapModel* Model = Assets->GetModel(ModelPath);
	if (!Model) { return; }

	cs2::Vec4 Tint = Entity.GetColor("rendercolor");
	Tint.X *= Entity.Tint.X;
	Tint.Y *= Entity.Tint.Y;
	Tint.Z *= Entity.Tint.Z;
	const FString Name = ToFString(Entity.Get("targetname"));
	const FString Label = Name.IsEmpty() ? FPaths::GetBaseFilename(ModelPath) : Name;
	const FString Folder = Entity.bSkybox ? FString(TEXT("World/3D Skybox/Props")) : FString(TEXT("Props")) / ToFString(Entity.ClassName);
	FPropBatch Prop;
	Prop.Mesh = Model->Mesh;
	Prop.Tint = Tint;
	Prop.Label = Label;
	Prop.Folder = Folder;
	Prop.ClassName = FName(*ToFString(Entity.ClassName));
	Prop.bCollision = !Entity.bSkybox && Entity.Get("solid", "6") != "0";
	Prop.bShadow = Entity.GetFloat("disableshadows", 0) != 1;
	Prop.Materials.Init(nullptr, Model->Slots.Num());

	const FString Override = ToFString(cs2::NormalizePath(Entity.Get("materialoverride")));
	std::string Skin = cs2::ToLower(Entity.Get("skin"));
	if (Model->Info.Skins.find(Skin) == Model->Info.Skins.end())
	{
		// Older maps store the number of the skin.
		const int32 Index = Skin.empty() ? 0 : FCString::Atoi(*ToFString(Skin));
		if (Index > 0 && Index < static_cast<int32>(Model->Info.SkinOrder.size())) { Skin = Model->Info.SkinOrder[Index]; }
	}
	const auto Remaps = Model->Info.Skins.find(Skin);
	for (int32 Slot = 0; Slot < Model->Slots.Num(); ++Slot)
	{
		FString Material;
		if (Override.EndsWith(TEXT(".vmat"))) { Material = Override; }
		else if (Remaps != Model->Info.Skins.end())
		{
			for (const auto& Remap : Remaps->second) { if (ToFString(Remap.first) == Model->Slots[Slot]) { Material = ToFString(Remap.second); } }
		}
		for (const auto& Replacement : Entity.Materials)
		{
			if (ToFString(Replacement.first) == (Material.IsEmpty() ? Model->Slots[Slot] : Material)) { Material = ToFString(Replacement.second); }
		}
		if (!Material.IsEmpty()) { Prop.Materials[Slot] = Assets->GetMaterial(Material); }
	}
	++Result.NumProps;

	if (UPrimitiveComponent* Animated = SpawnAnimated(Entity, *Model, ModelPath, Label, Folder))
	{
		ApplyTint(*Animated, Tint);
		SetUpProp(*Animated, Prop);
		Animated->GetOwner()->Tags.Add(Prop.ClassName);
		return;
	}

	// Named props and mirrored ones keep an actor of their own.
	const FTransform Transform = ToTransform(Entity.World);
	const bool bShared = Options.bLightweight && Name.IsEmpty() && Transform.GetDeterminant() > 0.0;
	FString Key = Model->Mesh->GetPathName() + TEXT("|") + Folder + FString::Printf(TEXT("|%d%d|%.4f %.4f %.4f"), Prop.bCollision, Prop.bShadow, Tint.X, Tint.Y, Tint.Z);
	for (const UMaterialInterface* Material : Prop.Materials) { Key += TEXT("|") + GetPathNameSafe(Material); }
	if (!bShared) { Key += FString::Printf(TEXT("|own %d"), Batches.Num()); }
	Batches.FindOrAdd(Key, Prop).Transforms.Add(Transform);
}

bool FVmapImporter::ImportLight(const cs2::SceneEntity& Entity)
{
	const std::string& Class = Entity.ClassName;
	FTransform Transform = ToTransform(Entity.World);
	Transform.SetScale3D(FVector::OneVector);
	const FString Name = ToFString(Entity.Get("targetname"));
	const FString Label = Name.IsEmpty() ? ToFString(Class) : Name;
	const FString Folder = TEXT("Lights");

	const cs2::Vec4 Gamma = cs2::GetLightColor(Entity);
	const FLinearColor Color = VmapImporterPrivate::ToLinear(cs2::Vec4{ Gamma.X * Entity.Tint.X, Gamma.Y * Entity.Tint.Y, Gamma.Z * Entity.Tint.Z, 1 });
	const float BrightnessScale = Entity.GetFloat("brightnessscale", 1.0f) * Options.LightIntensityScale;
	float Size[4] = { 16.0f, 16.0f, 0.0f, 0.0f };
	cs2::ParseFloats(Entity.Get("size_params"), Size);

	const auto Common = [&](ULightComponent* Light)
	{
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetLightColor(Color, true);
		Light->SetCastShadows(Entity.GetFloat("castshadows", 1) != 0);
		if (Entity.GetFloat("enabled", 1) == 0) { Light->SetVisibility(false); }
	};
	const auto Local = [&](ULocalLightComponent* Light)
	{
		Common(Light);
		// light_omni2, light_barn and light_rect store an exposure value, the older entities a linear one.
		const bool bExposure = Class == "light_omni2" || Class == "light_barn" || Class == "light_rect";
		const float Brightness = Entity.GetFloat("brightness", bExposure ? 0.0f : 1.0f);
		const double Candela = bExposure ? cs2::CandelaFromBrightness(Brightness) : cs2::CandelaFromBrightness(0) * Brightness;
		Light->SetIntensityUnits(ELightUnits::Candelas);
		Light->SetIntensity(static_cast<float>(Candela) * BrightnessScale);
		Light->SetAttenuationRadius(FMath::Max(8.0f, Entity.GetFloat("range", 512.0f) * Options.UnitScale));
		if (Light->CastShadows && Light->GetVisibleFlag()) { ShadowLights.Emplace(Light->Intensity * Light->AttenuationRadius, Light); }
	};

	if (Class == "light_environment" || Class == "light_directional" || Class == "light_ortho")
	{
		ADirectionalLight* Actor = Spawn<ADirectionalLight>(Transform, Label, Folder);
		if (!Actor) { return false; }
		UDirectionalLightComponent* Light = Cast<UDirectionalLightComponent>(Actor->GetLightComponent());
		Common(Light);
		// The same exposure as the local lights: brightness 1 equals one local light of 0 EV seen from 100 units.
		const double Metres = 100.0 * 0.0254;
		Light->SetIntensity(static_cast<float>(Entity.GetFloat("brightness", 1.0f) * cs2::CandelaFromBrightness(0) / (Metres * Metres)) * BrightnessScale);
		Light->SetAtmosphereSunLight(Class == "light_environment");
		Light->SetLightSourceAngle(Entity.GetFloat("angulardiameter", 0.5f));
		return true;
	}

	if (Class == "light_rect" || Class == "light_barn")
	{
		ARectLight* Actor = Spawn<ARectLight>(Transform, Label, Folder);
		if (!Actor) { return false; }
		URectLightComponent* Light = Cast<URectLightComponent>(Actor->GetLightComponent());
		Local(Light);
		Light->SetSourceWidth(FMath::Max(1.0f, Size[0] * 2.0f * Options.UnitScale));
		Light->SetSourceHeight(FMath::Max(1.0f, Size[1] * 2.0f * Options.UnitScale));
		if (Class == "light_barn")
		{
			// The third size value is one over the distance of the frustum's apex; zero means parallel sides.
			const float HalfAngle = FMath::RadiansToDegrees(FMath::Atan(FMath::Max(Size[0], Size[1]) * FMath::Max(0.0f, Size[2])));
			Light->SetBarnDoorAngle(FMath::Clamp(HalfAngle, 0.0f, 88.0f));
			Light->SetBarnDoorLength(FMath::Clamp(FMath::Max(Size[0], Size[1]) * 2.0f * Options.UnitScale, 20.0f, 200.0f));
		}
		return true;
	}

	float Inner = Entity.GetFloat("inner_angle", 0.0f);
	float Outer = Entity.GetFloat("outer_angle", 180.0f);
	const bool bSpot = Class == "light_spot";
	if (bSpot)
	{
		Inner = Entity.GetFloat("innerconeangle", 30.0f);
		Outer = Entity.GetFloat("outerconeangle", 45.0f);
	}
	if (bSpot || (Class == "light_omni2" && Outer <= 80.0f))
	{
		ASpotLight* Actor = Spawn<ASpotLight>(Transform, Label, Folder);
		if (!Actor) { return false; }
		USpotLightComponent* Light = Cast<USpotLightComponent>(Actor->GetLightComponent());
		Local(Light);
		Light->SetOuterConeAngle(FMath::Clamp(Outer, 1.0f, 80.0f));
		Light->SetInnerConeAngle(FMath::Clamp(Inner, 0.0f, FMath::Clamp(Outer, 1.0f, 80.0f)));
		return true;
	}
	if (Class == "light_omni2" || Class == "light_omni")
	{
		APointLight* Actor = Spawn<APointLight>(Transform, Label, Folder);
		if (!Actor) { return false; }
		Local(Cast<UPointLightComponent>(Actor->GetLightComponent()));
		return true;
	}
	Result.Warnings.AddUnique(FString::Printf(TEXT("Light type %s is not supported."), *ToFString(Class)));
	return false;
}

void FVmapImporter::ImportSky()
{
	const cs2::SceneEntity* Sun = nullptr;
	const cs2::SceneEntity* Sky = nullptr;
	const cs2::SceneEntity* Fog = nullptr;
	for (const cs2::SceneEntity& Entity : Scene.Entities)
	{
		if (Entity.bSkybox) { continue; }
		if (!Sun && Entity.ClassName == "light_environment") { Sun = &Entity; }
		if (!Sky && Entity.ClassName == "env_sky") { Sky = &Entity; }
		if (Entity.GetFloat("startdisabled", 0) == 0 && (Entity.ClassName == "env_gradient_fog" || (!Fog && Entity.ClassName == "env_cubemap_fog"))) { Fog = &Entity; }
	}
	if (!Sun && !Sky) { return; }

	const FString Folder = TEXT("Lights/Sky");
	Spawn<ASkyAtmosphere>(FTransform::Identity, TEXT("SkyAtmosphere"), Folder);
	if (ASkyLight* Actor = Spawn<ASkyLight>(FTransform(FVector(0, 0, 500)), TEXT("SkyLight"), Folder))
	{
		USkyLightComponent* Light = Actor->GetLightComponent();
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetRealTimeCaptureEnabled(true);
		Light->SetIntensity(Sun ? FMath::Max(0.0f, Sun->GetFloat("skyintensity", 1.0f)) * Options.LightIntensityScale : Options.LightIntensityScale);
	}
	if (!Fog) { return; }

	const bool bGradient = Fog->ClassName == "env_gradient_fog";
	const float Start = Fog->GetFloat(bGradient ? "fogstart" : "cubemapfogstartdistance", 0.0f) * Options.UnitScale;
	const float End = FMath::Max(Start + 100.0f, Fog->GetFloat(bGradient ? "fogend" : "cubemapfogenddistance", 6000.0f) * Options.UnitScale);
	if (AExponentialHeightFog* Actor = Spawn<AExponentialHeightFog>(FTransform(ToTransform(Fog->World).GetLocation()), ToFString(Fog->ClassName), Folder))
	{
		UExponentialHeightFogComponent* Component = Actor->GetComponent();
		// Source's fog grows with a power of the distance, Unreal's is exponential, density per 1000 units. Make both half opaque at the same distance.
		const float Exponent = FMath::Clamp(Fog->GetFloat(bGradient ? "fogfalloffexponent" : "cubemapfogfalloffexponent", 2.0f), 0.1f, 16.0f);
		Component->SetFogDensity(FMath::Clamp(1000.0f / (FMath::Pow(0.5f, 1.0f / Exponent) * (End - Start)), 0.0001f, 0.5f));
		if (bGradient)
		{
			// The same for the height: half as dense where the original one is.
			const float Low = Fog->GetFloat("fogstartheight", 0.0f) * Options.UnitScale, High = Fog->GetFloat("fogendheight", 0.0f) * Options.UnitScale;
			const bool bHeight = Fog->GetFloat("heightfog", 0) != 0 && High - Low > 1.0f;
			const float Vertical = FMath::Clamp(Fog->GetFloat("fogverticalexponent", 1.0f), 0.1f, 16.0f);
			Component->SetFogHeightFalloff(bHeight ? FMath::Clamp(1000.0f / ((1.0f - FMath::Pow(0.5f, 1.0f / Vertical)) * (High - Low)), 0.001f, 2.0f) : 0.001f);
			if (bHeight) { Actor->SetActorLocation(FVector(Actor->GetActorLocation().X, Actor->GetActorLocation().Y, Low)); }
		}
		Component->SetStartDistance(Start);
		Component->SetFogMaxOpacity(FMath::Clamp(Fog->GetFloat(bGradient ? "fogmaxopacity" : "cubemapfogmaxopacity", 1.0f), 0.0f, 1.0f));
		if (bGradient) { Component->SetFogInscatteringColor(VmapImporterPrivate::ToLinear(Fog->GetColor("fogcolor")) * Fog->GetFloat("fogstrength", 1.0f)); }
	}
}

void FVmapImporter::Report()
{
	Result.Warnings.Append(Content->GetNotes());
	const TSet<FString>& Missing = Assets->GetMissing();
	if (Missing.Num() > 0)
	{
		const FString Setup = Content->DescribeMissingSetup();
		if (!Setup.IsEmpty()) { Result.Warnings.Add(Setup); }
		int32 Models = 0, Materials = 0, Textures = 0;
		TArray<FString> Sorted = Missing.Array();
		Sorted.Sort();
		for (const FString& Path : Sorted)
		{
			if (Path.EndsWith(TEXT(".vmdl"))) { ++Models; }
			else if (Path.EndsWith(TEXT(".vmat"))) { ++Materials; }
			else { ++Textures; }
			UE_LOG(LogVmapImporter, Warning, TEXT("Not found: %s"), *Path);
		}
		Result.Warnings.Add(FString::Printf(TEXT("Not found: %d models, %d materials, %d textures. The Output Log has the full list."), Models, Materials, Textures));
		if (Models > 0 && Setup.IsEmpty()) { Result.Warnings.Add(TEXT("Custom models are read from their compiled version. If yours are missing, open the addon in the CS2 Workshop Tools so they get compiled, then import again.")); }
	}
	for (const std::string& File : Scene.MissingFiles) { Result.Warnings.Add(FString::Printf(TEXT("Prefab not found: %s"), *ToFString(File))); }
	for (const auto& Item : Scene.Skipped) { Result.Warnings.Add(FString::Printf(TEXT("Skipped %d x %s"), Item.second, *ToFString(Item.first))); }
}

#undef LOCTEXT_NAMESPACE
