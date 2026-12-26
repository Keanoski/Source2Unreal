// Copyright (c) 2026 .keano. MIT License.
// Finds map, model, material and texture files, and extracts missing ones from the game with Source 2 Viewer.
#pragma once

#include "CoreMinimal.h"

THIRD_PARTY_INCLUDES_START
#include "Cs2Scene.h"
#include "Cs2Content.h"
THIRD_PARTY_INCLUDES_END

class UVmapImportOptions;

inline FString ToFString(const std::string& Text) { return FString(UTF8_TO_TCHAR(Text.c_str())); }
inline std::string ToStdString(const FString& Text) { return std::string(TCHAR_TO_UTF8(*Text)); }

class FVmapContent
{
public:
	FVmapContent(const UVmapImportOptions& Options, const FString& InMapFile);

	/** Full path of a content file such as "materials/dev/black.vmat", or an empty string. */
	FString Find(const FString& ContentPath) const;

	/** Decompiles the map if it is a package (.vpk). Returns the .vmap to load, or an empty string. */
	FString Prepare(FString& OutError);
	/** Whether a package had to be decompiled for this import, so that assets made from it may be outdated. */
	bool IsFreshPackage() const { return bFreshPackage; }

	/** Loads another map, keeping it in memory for the whole import. */
	const cs2::DmxDocument* LoadMap(const FString& FullPath, FString& OutError);
	const cs2::DmxDocument* FindMap(const FString& MapPath);

	/** Reads a model description and checks that its mesh files can be used. */
	bool LoadModel(const FString& ModelPath, cs2::ModelInfo& Out) const;
	bool LoadMaterial(const FString& MaterialPath, cs2::MaterialInfo& Out) const;
	bool LoadSmartProp(const FString& SmartPropPath, cs2::Kv3Value& Out) const;
	/** Reads a model mesh or animation file. */
	bool LoadDmx(const FString& ContentPath, cs2::DmxDocument& Out) const;

	/** Extracts whatever is not available yet from the addon and the game. Returns false when the user cancelled. */
	bool Extract(const TSet<FString>& ContentPaths);

	bool CanExtract() const { return !CliPath.IsEmpty() && Sources.Num() > 0; }
	/** Where else files were found, for the report. */
	const TArray<FString>& GetNotes() const { return Notes; }
	/** Why extraction is not possible, for the report. */
	FString DescribeMissingSetup() const;

private:
	struct FSource
	{
		FString Path;
		bool bFolder = false;
		FString CacheFolder;
	};

	bool IsUsable(const FString& ContentPath) const;
	bool RunCli(const FSource& Source, const TArray<FString>& Paths);
	/** Runs Source 2 Viewer behind a progress bar. Returns false when the user cancelled. */
	bool RunTool(const FString& Arguments, float Amount, float PerLine, const FText& Title, FString& OutLog, int32& OutReturnCode);
	/** Decompiles the map in a package, or reuses the result of an earlier import, and adds its files to the search. */
	bool Unpack(const FString& Package, FString& OutMap, FString& OutError);
	static FString FindUnpackedMap(const FString& Folder, const FString& PreferredName);
	/** Runs Source 2 Viewer as often as the length of a command line requires. */
	bool ExtractFrom(const FSource& Source, const TArray<FString>& Paths);

	FString MapFile;
	FString MapFolder;
	FString Cache;
	/** Folders laid out like an addon that can hold compiled maps, for the 3D skybox of a package. */
	TArray<FString> PackageRoots;
	bool bFreshPackage = false;
	FString CliPath;
	FString GameRoot;
	TArray<FString> Roots;
	TArray<FSource> Sources;
	/** Compiled addons of other names, most similar first. A copied or renamed addon has its compiled files there. */
	TArray<FSource> OtherAddons;
	TArray<FString> Notes;
	TMap<FString, TUniquePtr<cs2::DmxDocument>> Maps;
	TSet<FString> Attempted;
};
