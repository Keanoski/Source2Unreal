// Copyright (c) 2026 .keano. MIT License.
#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"
#include "UObject/Object.h"
#include "VmapImportOptions.generated.h"

/** Settings of the CS2 map import. Remembered between imports. */
UCLASS(BlueprintType, Config = EditorPerProjectUserSettings)
class SOURCE2UNREAL_API UVmapImportOptions : public UObject
{
	GENERATED_BODY()

public:
	/** The map to import: a Hammer map (.vmap), or a compiled one (.vpk) such as those in game/csgo/maps or from the workshop. A .vpk needs the Source 2 Viewer CLI. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "Map", meta = (FilePathFilter = "CS2 map (*.vmap;*.vpk)|*.vmap;*.vpk"))
	FFilePath MapFile;

	/** Content folder that receives the level and its assets. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "Map", meta = (ContentDir))
	FDirectoryPath Destination;

	/** Create a new level. When off, everything is added to the level that is open now. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "Map")
	bool bCreateNewLevel = true;

	/** Unreal units (cm) per Hammer unit. 2.54 is true scale: one Hammer unit is one inch. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "Map", meta = (ClampMin = "0.01", ClampMax = "100"))
	float UnitScale = 2.54f;

	/** For big maps: joins world brushes, instances repeated props, leaves out clips and triggers, limits textures and shadow casting lights, and uses Nanite almost everywhere. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "Lightweight")
	bool bLightweight = false;

	/** How many local lights keep their shadows, strongest first. Ignored when MegaLights is on in the project, which handles all of them. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "Lightweight", meta = (ClampMin = "0", EditCondition = "bLightweight"))
	int32 MaxShadowLights = 32;

	/** Largest width or height of textures in use. The full image stays in the asset, so this can be undone per texture. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "Lightweight", meta = (ClampMin = "64", ClampMax = "8192", EditCondition = "bLightweight"))
	int32 MaxTextureSize = 2048;

	/** Source2Viewer-CLI.exe, used to open .vpk maps and to get props, materials and textures out of the game files. Without it only files that are already decompiled are used. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "Game Assets", meta = (FilePathFilter = "Source 2 Viewer CLI (*.exe)|*.exe"))
	FFilePath Source2ViewerCli;

	/** The "Counter-Strike Global Offensive" folder. Leave empty to find it from the location of the map. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "Game Assets")
	FDirectoryPath GameFolder;

	/** More folders to look in, laid out like an addon (with materials, models and maps folders), e.g. an earlier Source 2 Viewer export. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "Game Assets")
	TArray<FDirectoryPath> ExtraContentFolders;

	/** Keep materials, textures and prop meshes that an earlier import already made. Turn off to rebuild them. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "Game Assets")
	bool bReuseExistingAssets = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "What to Import")
	bool bImportMaterials = true;

	/** Every entity with a model: prop_static, prop_dynamic, prop_physics... */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "What to Import")
	bool bImportProps = true;

	/** Rebuild smart props from the rules in their .vsmart file and the settings stored in the map. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "What to Import", meta = (EditCondition = "bImportProps"))
	bool bImportSmartProps = true;

	/** Props that play an animation in the map become skeletal meshes with that animation. When off they are static. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "What to Import", meta = (EditCondition = "bImportProps"))
	bool bImportAnimations = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "What to Import")
	bool bImportLights = true;

	/** Overlays (decals), draped over the geometry behind them. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "What to Import")
	bool bImportOverlays = true;

	/** The 3D skybox map, enlarged and in place. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "What to Import")
	bool bImport3DSkybox = true;

	/** Clip brushes as invisible collision. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "What to Import")
	bool bImportClips = true;

	/** Trigger brushes (buy zones, bomb sites, trigger_*) as invisible overlap volumes. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "What to Import")
	bool bImportTriggers = true;

	/** Spawn points become Player Starts; other point entities become Target Points with their keys as actor tags. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "What to Import")
	bool bImportEntities = true;

	/** Leave out objects that are hidden in Hammer. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "What to Import")
	bool bSkipHiddenObjects = false;

	/** Leave out objects marked "editor only", which the game never shows either. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "What to Import")
	bool bSkipEditorOnlyObjects = true;

	/** Join world brushes into larger meshes, one per grid cell. Fewer actors and draw calls, but brushes can no longer be moved one by one. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "Geometry")
	bool bMergeWorldGeometry = false;

	/** Size of a merge cell in Hammer units. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "Geometry", meta = (ClampMin = "256", EditCondition = "bMergeWorldGeometry"))
	float MergeCellSize = 2048.0f;

	/** Use Nanite on opaque meshes with at least this many triangles. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "Geometry")
	bool bEnableNanite = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "Geometry", meta = (ClampMin = "0", EditCondition = "bEnableNanite"))
	int32 NaniteMinTriangles = 1000;

	/** Multiplies the brightness of all imported lights. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "Lighting", meta = (ClampMin = "0"))
	float LightIntensityScale = 1.0f;

	/** Add a sky atmosphere, a sky light and fog when the map has a sun or a sky. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "Lighting")
	bool bCreateSky = true;

	/** Save the level and all new assets when the import is done. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "Map")
	bool bSaveWhenDone = true;

	UVmapImportOptions();

	/** Takes over the settings from before the plugin was renamed, if nothing was saved under the new name yet. */
	void LoadOldSettings();
};
