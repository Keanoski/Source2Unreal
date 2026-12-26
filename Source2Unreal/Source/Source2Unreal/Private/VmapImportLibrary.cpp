// Copyright (c) 2026 .keano. MIT License.
#include "VmapImportLibrary.h"

#include "Misc/ConfigCacheIni.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "VmapImporter.h"
#include "VmapImportOptions.h"
#include "VmapLog.h"

UVmapImportOptions::UVmapImportOptions()
{
	Destination.Path = TEXT("/Game/CS2");
}

void UVmapImportOptions::LoadOldSettings()
{
	const TCHAR* OldSection = TEXT("/Script/CS2VmapImporter.VmapImportOptions");
	if (!GConfig || GConfig->DoesSectionExist(*GetClass()->GetPathName(), GEditorPerProjectIni)) { return; }
	for (TFieldIterator<FProperty> Property(GetClass()); Property; ++Property)
	{
		FString Value;
		if (Property->HasAnyPropertyFlags(CPF_Config) && !Property->IsA<FArrayProperty>() && GConfig->GetString(OldSection, *Property->GetName(), Value, GEditorPerProjectIni))
		{
			Property->ImportText_InContainer(*Value, this, this, PPF_None);
		}
	}
}

FVmapImportResult UVmapImportLibrary::ImportVmapWithOptions(UVmapImportOptions* Options)
{
	FVmapImportResult Result;
	if (!Options)
	{
		Result.Error = TEXT("No options given.");
		return Result;
	}
	// Creating a level collects garbage.
	const TStrongObjectPtr<UVmapImportOptions> KeepAlive(Options);
	if (Options->bLightweight)
	{
		UVmapImportOptions* Light = DuplicateObject(Options, GetTransientPackage());
		const TStrongObjectPtr<UVmapImportOptions> KeepLight(Light);
		Light->bMergeWorldGeometry = true;
		Light->bImportClips = false;
		Light->bImportTriggers = false;
		Light->bEnableNanite = true;
		Light->NaniteMinTriangles = FMath::Min(Light->NaniteMinTriangles, 128);
		Result = FVmapImporter(*Light).Run();
	}
	else { Result = FVmapImporter(*Options).Run(); }
	if (!Result.bSuccess) { UE_LOG(LogVmapImporter, Error, TEXT("Import failed: %s"), *Result.Error); }
	return Result;
}

FVmapImportResult UVmapImportLibrary::ImportVmap(const FString& MapFile, const FString& Destination)
{
	UVmapImportOptions* Options = DuplicateObject(GetDefault<UVmapImportOptions>(), GetTransientPackage());
	Options->MapFile.FilePath = MapFile;
	Options->Destination.Path = Destination;
	return ImportVmapWithOptions(Options);
}
