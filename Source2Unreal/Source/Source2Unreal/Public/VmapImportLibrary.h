// Copyright (c) 2026 .keano. MIT License.
#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "VmapImportLibrary.generated.h"

class UVmapImportOptions;

/** What an import did. */
USTRUCT(BlueprintType)
struct SOURCE2UNREAL_API FVmapImportResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "CS2")
	bool bSuccess = false;

	/** Package path of the level, e.g. /Game/CS2/de_example/de_example. */
	UPROPERTY(BlueprintReadOnly, Category = "CS2")
	FString LevelPath;

	UPROPERTY(BlueprintReadOnly, Category = "CS2")
	FString Error;

	UPROPERTY(BlueprintReadOnly, Category = "CS2")
	int32 NumMeshActors = 0;

	UPROPERTY(BlueprintReadOnly, Category = "CS2")
	int32 NumProps = 0;

	/** Smart props that were rebuilt. Their models are counted as props. */
	UPROPERTY(BlueprintReadOnly, Category = "CS2")
	int32 NumSmartProps = 0;

	/** Props that play an animation. */
	UPROPERTY(BlueprintReadOnly, Category = "CS2")
	int32 NumAnimated = 0;

	UPROPERTY(BlueprintReadOnly, Category = "CS2")
	int32 NumLights = 0;

	UPROPERTY(BlueprintReadOnly, Category = "CS2")
	int32 NumEntities = 0;

	/** Things that could not be imported. */
	UPROPERTY(BlueprintReadOnly, Category = "CS2")
	TArray<FString> Warnings;
};

UCLASS()
class SOURCE2UNREAL_API UVmapImportLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Imports a map with the given options. Usable from Editor Utility Blueprints and Python. */
	UFUNCTION(BlueprintCallable, Category = "CS2")
	static FVmapImportResult ImportVmapWithOptions(UVmapImportOptions* Options);

	/** Imports a map with the options that were used last. */
	UFUNCTION(BlueprintCallable, Category = "CS2")
	static FVmapImportResult ImportVmap(const FString& MapFile, const FString& Destination = TEXT("/Game/CS2"));
};
