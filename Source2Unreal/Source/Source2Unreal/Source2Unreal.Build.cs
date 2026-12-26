// Copyright (c) 2026 .keano. MIT License.
using System.IO;
using UnrealBuildTool;

public class Source2Unreal : ModuleRules
{
	public Source2Unreal(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		bUseUnity = false;

		PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private", "Core"));

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"AnimationCore",
			"AssetRegistry",
			"ImageCore",
			"InputCore",
			"LevelEditor",
			"MaterialEditor",
			"MeshDescription",
			"PhysicsCore",
			"Projects",
			"PropertyEditor",
			"RenderCore",
			"SkeletalMeshDescription",
			"SkeletalMeshUtilitiesCommon",
			"Slate",
			"SlateCore",
			"StaticMeshDescription",
			"ToolMenus",
			"UnrealEd",
		});
	}
}
