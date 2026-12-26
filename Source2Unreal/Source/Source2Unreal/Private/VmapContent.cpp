// Copyright (c) 2026 .keano. MIT License.
#include "VmapContent.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopedSlowTask.h"
#include "VmapImportOptions.h"
#include "VmapLog.h"

#define LOCTEXT_NAMESPACE "VmapContent"

namespace VmapContentPrivate
{
	bool ReadBytes(const FString& Path, std::vector<uint8_t>& Out)
	{
		TArray64<uint8> Bytes;
		if (Path.IsEmpty() || !FFileHelper::LoadFileToArray(Bytes, *Path, FILEREAD_Silent)) { return false; }
		Out.assign(Bytes.GetData(), Bytes.GetData() + Bytes.Num());
		return true;
	}

	bool ReadText(const FString& Path, std::string& Out)
	{
		std::vector<uint8_t> Bytes;
		if (!ReadBytes(Path, Bytes)) { return false; }
		Out.assign(Bytes.begin(), Bytes.end());
		return true;
	}

	/** Files that only exist compiled carry a "_c" suffix. */
	bool IsExtractable(const FString& ContentPath)
	{
		return ContentPath.EndsWith(TEXT(".vmdl")) || ContentPath.EndsWith(TEXT(".vmat")) || ContentPath.EndsWith(TEXT(".vsmart"));
	}
}

FVmapContent::FVmapContent(const UVmapImportOptions& Options, const FString& InMapFile)
{
	FString Map = FPaths::ConvertRelativePathToFull(InMapFile);
	FPaths::NormalizeFilename(Map);
	MapFile = Map;
	MapFolder = FPaths::GetPath(Map);

	// Content paths are relative to the folder that holds "maps".
	const FString Lower = Map.ToLower();
	const int32 MapsAt = Lower.Find(TEXT("/maps/"), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	const FString AddonRoot = MapsAt != INDEX_NONE ? Map.Left(MapsAt) : MapFolder;
	Roots.Add(AddonRoot);
	PackageRoots.Add(AddonRoot);
	for (const FDirectoryPath& Extra : Options.ExtraContentFolders)
	{
		if (!Extra.Path.IsEmpty()) { Roots.AddUnique(FPaths::ConvertRelativePathToFull(Extra.Path)); }
	}

	GameRoot = Options.GameFolder.Path.IsEmpty() ? FString() : FPaths::ConvertRelativePathToFull(Options.GameFolder.Path);
	if (GameRoot.IsEmpty())
	{
		const int32 ContentAt = Lower.Find(TEXT("/content/csgo_addons/"), ESearchCase::CaseSensitive);
		TArray<FString> Candidates;
		if (ContentAt != INDEX_NONE) { Candidates.Add(Map.Left(ContentAt)); }
		// Compiled maps are in the game's own folder or, from the workshop, elsewhere in the same Steam library.
		const int32 GameAt = Lower.Find(TEXT("/game/csgo"), ESearchCase::CaseSensitive);
		if (GameAt != INDEX_NONE) { Candidates.Add(Map.Left(GameAt)); }
		const int32 SteamAt = Lower.Find(TEXT("/steamapps/"), ESearchCase::CaseSensitive);
		if (SteamAt != INDEX_NONE) { Candidates.Add(Map.Left(SteamAt) / TEXT("steamapps/common/Counter-Strike Global Offensive")); }
		Candidates.Add(TEXT("C:/Program Files (x86)/Steam/steamapps/common/Counter-Strike Global Offensive"));
		for (const TCHAR* Drive : { TEXT("C"), TEXT("D"), TEXT("E"), TEXT("F"), TEXT("G") })
		{
			Candidates.Add(FString::Printf(TEXT("%s:/SteamLibrary/steamapps/common/Counter-Strike Global Offensive"), Drive));
		}
		for (const FString& Candidate : Candidates)
		{
			if (FPaths::DirectoryExists(Candidate / TEXT("game/csgo"))) { GameRoot = Candidate; break; }
		}
	}

	CliPath = Options.Source2ViewerCli.FilePath.IsEmpty() ? FString() : FPaths::ConvertRelativePathToFull(Options.Source2ViewerCli.FilePath);
	if (CliPath.IsEmpty() || !FPaths::FileExists(CliPath))
	{
		CliPath.Reset();
		if (const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Source2Unreal")))
		{
			const FString Bundled = FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir() / TEXT("Tools/Source2Viewer-CLI.exe"));
			if (FPaths::FileExists(Bundled)) { CliPath = Bundled; }
		}
	}

	// Earlier versions had another name. Their extracted files are still good.
	Cache = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("CS2VmapImporter"));
	if (!FPaths::DirectoryExists(Cache)) { Cache = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Source2Unreal")); }
	if (!GameRoot.IsEmpty())
	{
		// The addon's own compiled files win over the game's.
		const FString AddonName = FPaths::GetCleanFilename(AddonRoot);
		const FString Compiled = GameRoot / TEXT("game/csgo_addons") / AddonName;
		if (FPaths::DirectoryExists(Compiled)) { Sources.Add({ Compiled, true, Cache / TEXT("addons") / AddonName }); }
		for (const TCHAR* Folder : { TEXT("csgo"), TEXT("csgo_imported"), TEXT("csgo_core"), TEXT("core") })
		{
			const FString Package = GameRoot / TEXT("game") / Folder / TEXT("pak01_dir.vpk");
			if (FPaths::FileExists(Package)) { Sources.Add({ Package, false, Cache / TEXT("game") }); }
		}
	}
	if (!GameRoot.IsEmpty())
	{
		const FString AddonName = FPaths::GetCleanFilename(AddonRoot);
		TArray<FString> Names;
		IFileManager::Get().FindFiles(Names, *(GameRoot / TEXT("game/csgo_addons/*")), false, true);
		const auto Similarity = [&AddonName](const FString& Name)
		{
			int32 Same = 0;
			while (Same < Name.Len() && Same < AddonName.Len() && FChar::ToLower(Name[Same]) == FChar::ToLower(AddonName[Same])) { ++Same; }
			return Same;
		};
		Names.Sort([&Similarity](const FString& A, const FString& B)
		{
			const int32 SameA = Similarity(A), SameB = Similarity(B);
			return SameA != SameB ? SameA > SameB : A < B;
		});
		for (const FString& Name : Names)
		{
			if (!Name.Equals(AddonName, ESearchCase::IgnoreCase)) { OtherAddons.Add({ GameRoot / TEXT("game/csgo_addons") / Name, true, Cache / TEXT("addons") / Name }); }
		}
	}
	for (const FSource& Source : Sources) { Roots.AddUnique(Source.CacheFolder); }
	Roots.AddUnique(Cache / TEXT("game"));
	if (!GameRoot.IsEmpty()) { PackageRoots.AddUnique(GameRoot / TEXT("game/csgo")); }
}

FString FVmapContent::Prepare(FString& OutError)
{
	if (!MapFile.EndsWith(TEXT(".vpk"), ESearchCase::IgnoreCase)) { return MapFile; }

	// Big packages are split. Only the part ending in "_dir" can be opened, the numbered ones hold its data.
	FString Package = MapFile;
	const FString Name = FPaths::GetBaseFilename(MapFile);
	if (Name.Len() > 4 && Name[Name.Len() - 4] == TEXT('_') && Name.Right(3).IsNumeric())
	{
		const FString Directory = MapFolder / Name.LeftChop(3) + TEXT("dir.vpk");
		if (FPaths::FileExists(Directory)) { Package = Directory; }
	}
	if (CliPath.IsEmpty())
	{
		OutError = TEXT("A .vpk map has to be decompiled first. Choose Source2Viewer-CLI.exe under Game Assets (free, https://s2v.app).");
		return FString();
	}

	FString Map;
	if (!Unpack(Package, Map, OutError)) { return FString(); }
	MapFolder = FPaths::GetPath(Map);
	return Map;
}

FString FVmapContent::FindUnpackedMap(const FString& Folder, const FString& PreferredName)
{
	TArray<FString> Files;
	IFileManager::Get().FindFilesRecursive(Files, *Folder, TEXT("*.vmap"), true, false);
	FString Best;
	int64 BestScore = -1;
	for (const FString& File : Files)
	{
		// Parts of a very big map, the main file refers to them.
		if (File.Contains(TEXT("_autosplit_part"))) { continue; }
		const bool bPreferred = FPaths::GetBaseFilename(File).Equals(PreferredName, ESearchCase::IgnoreCase);
		const int64 Score = bPreferred ? MAX_int64 : IFileManager::Get().FileSize(*File);
		if (Score > BestScore) { Best = File; BestScore = Score; }
	}
	return Best;
}

bool FVmapContent::Unpack(const FString& Package, FString& OutMap, FString& OutError)
{
	IFileManager& Files = IFileManager::Get();
	const FString Name = FPaths::GetBaseFilename(Package);
	// Different packages can have the same name, for example an official map and a remake.
	const FString Folder = Cache / TEXT("maps") / FString::Printf(TEXT("%s_%08x"), *Name, FCrc::StrCrc32(*Package.ToLower()));
	const FString MapOutput = Folder / TEXT("map"), InnerOutput = Folder / TEXT("inner"), Done = Folder / TEXT("done.txt");
	const FString Stamp = FString::Printf(TEXT("1 %lld %s"), Files.FileSize(*Package), *Files.GetTimeStamp(*Package).ToString());
	const auto Platform = [](FString Path) { FPaths::MakePlatformFilename(Path); return Path; };

	FString OldStamp, Log;
	int32 ReturnCode = 0;
	const bool bReady = FFileHelper::LoadFileToString(OldStamp, *Done, FFileHelper::EHashOptions::None, FILEREAD_Silent) && OldStamp == Stamp;
	if (!bReady)
	{
		Files.DeleteDirectory(*Folder, false, true);
		Files.MakeDirectory(*MapOutput, true);
		bFreshPackage = true;
		UE_LOG(LogVmapImporter, Display, TEXT("Decompiling %s"), *Package);
		const int32 Threads = FMath::Clamp(FPlatformMisc::NumberOfCores() - 1, 1, 8);
		const FString Arguments = FString::Printf(TEXT("-i \"%s\" -o \"%s\" -d -e \"vmap_c\" --threads %d"), *Platform(Package), *Platform(MapOutput), Threads);
		if (!RunTool(Arguments, 2000.0f, 1.0f, FText::Format(LOCTEXT("Decompiling", "Decompiling {0}..."), FText::FromString(Name)), Log, ReturnCode))
		{
			OutError = TEXT("The import was cancelled.");
			return false;
		}
	}

	OutMap = FindUnpackedMap(MapOutput, Name);
	if (OutMap.IsEmpty())
	{
		// Workshop downloads hold the packages of their maps.
		if (!bReady)
		{
			Files.MakeDirectory(*InnerOutput, true);
			FString InnerLog;
			const FString Arguments = FString::Printf(TEXT("-i \"%s\" -o \"%s\" -e \"vpk\""), *Platform(Package), *Platform(InnerOutput));
			if (!RunTool(Arguments, 10.0f, 1.0f, FText::Format(LOCTEXT("Opening", "Opening {0}..."), FText::FromString(Name)), InnerLog, ReturnCode))
			{
				OutError = TEXT("The import was cancelled.");
				return false;
			}
		}
		TArray<FString> Inner;
		Files.FindFilesRecursive(Inner, *InnerOutput, TEXT("*.vpk"), true, false);
		// The main map is the biggest one. Skyboxes and menu backgrounds are small.
		Inner.Sort([&Files](const FString& A, const FString& B) { return Files.FileSize(*A) > Files.FileSize(*B); });
		if (Inner.IsEmpty())
		{
			UE_LOG(LogVmapImporter, Error, TEXT("Source 2 Viewer returned %d for %s:\n%s"), ReturnCode, *Package, *Log.Right(4000));
			OutError = FString::Printf(TEXT("There is no map in %s. Maps are in game/csgo/maps, or in steamapps/workshop/content/730 for the workshop. The pak01 files only hold assets."), *FPaths::GetCleanFilename(Package));
			return false;
		}
		if (Inner.Num() > 1) { Notes.Add(FString::Printf(TEXT("%s holds %d maps, the biggest one was imported: %s"), *FPaths::GetCleanFilename(Package), Inner.Num(), *FPaths::GetBaseFilename(Inner[0]))); }
		PackageRoots.Insert(InnerOutput, 0);
		if (!Unpack(Inner[0], OutMap, OutError)) { return false; }
	}
	else
	{
		Roots.Insert(MapOutput, 0);
	}
	if (!bReady) { FFileHelper::SaveStringToFile(Stamp, *Done); }

	// Its own assets go into another folder, because the decompiled map brings model files of the same names.
	const FString AssetOutput = Folder / TEXT("assets");
	Sources.Insert({ Package, false, AssetOutput }, 0);
	Roots.Insert(AssetOutput, 1);
	return true;
}

FString FVmapContent::DescribeMissingSetup() const
{
	if (CliPath.IsEmpty()) { return TEXT("Source2Viewer-CLI.exe is not set, so props and materials could not be taken from the game files."); }
	if (Sources.IsEmpty()) { return TEXT("The Counter-Strike 2 installation was not found. Set 'Game Folder' in the import options."); }
	return FString();
}

FString FVmapContent::Find(const FString& ContentPath) const
{
	if (ContentPath.IsEmpty() || ContentPath.Contains(TEXT(".."))) { return FString(); }
	for (const FString& Root : Roots)
	{
		const FString Path = Root / ContentPath;
		if (FPaths::FileExists(Path)) { return Path; }
	}
	return FString();
}

const cs2::DmxDocument* FVmapContent::LoadMap(const FString& FullPath, FString& OutError)
{
	const FString Key = FullPath.ToLower();
	if (const TUniquePtr<cs2::DmxDocument>* Found = Maps.Find(Key)) { return Found->Get(); }

	std::vector<uint8_t> Bytes;
	if (!VmapContentPrivate::ReadBytes(FullPath, Bytes))
	{
		OutError = FString::Printf(TEXT("Could not read %s"), *FullPath);
		return nullptr;
	}
	TUniquePtr<cs2::DmxDocument> Document = MakeUnique<cs2::DmxDocument>();
	std::string Error;
	if (!Document->Load(std::move(Bytes), Error))
	{
		OutError = FString::Printf(TEXT("%s: %s"), *FPaths::GetCleanFilename(FullPath), *ToFString(Error));
		Document.Reset();
	}
	return Maps.Add(Key, MoveTemp(Document)).Get();
}

const cs2::DmxDocument* FVmapContent::FindMap(const FString& MapPath)
{
	FString Path = Find(MapPath);
	if (Path.IsEmpty())
	{
		// Maps that were copied out of their addon keep their prefabs next to them at best.
		for (const FString& Candidate : { MapFolder / FPaths::GetCleanFilename(MapPath), MapFolder / TEXT("prefabs") / FPaths::GetCleanFilename(MapPath) })
		{
			if (FPaths::FileExists(Candidate)) { Path = Candidate; break; }
		}
	}
	if (Path.IsEmpty() && !CliPath.IsEmpty() && !MapPath.Contains(TEXT("..")))
	{
		// The 3D skybox of a compiled map is a package of its own.
		for (const FString& PackageRoot : TArray<FString>(PackageRoots))
		{
			const FString Package = PackageRoot / FPaths::ChangeExtension(MapPath, TEXT("vpk"));
			if (!FPaths::FileExists(Package)) { continue; }
			FString UnpackError;
			if (!Unpack(Package, Path, UnpackError)) { UE_LOG(LogVmapImporter, Warning, TEXT("%s"), *UnpackError); }
			break;
		}
	}
	if (Path.IsEmpty()) { return nullptr; }
	FString Error;
	const cs2::DmxDocument* Document = LoadMap(Path, Error);
	if (!Document && !Error.IsEmpty()) { UE_LOG(LogVmapImporter, Warning, TEXT("%s"), *Error); }
	return Document;
}

bool FVmapContent::LoadModel(const FString& ModelPath, cs2::ModelInfo& Out) const
{
	// An addon's own .vmdl often points at an .fbx. The version decompiled into the cache has .dmx meshes, so look further.
	for (const FString& Root : Roots)
	{
		std::string Text;
		if (!VmapContentPrivate::ReadText(Root / ModelPath, Text)) { continue; }
		cs2::ModelInfo Info;
		if (!cs2::ParseVmdl(Text, Info)) { continue; }
		bool bUsable = true;
		for (const cs2::ModelMeshFile& Mesh : Info.Meshes)
		{
			const FString File = ToFString(Mesh.File);
			bUsable = bUsable && File.EndsWith(TEXT(".dmx")) && !Find(File).IsEmpty();
		}
		if (bUsable) { Out = MoveTemp(Info); return true; }
	}
	return false;
}

bool FVmapContent::LoadMaterial(const FString& MaterialPath, cs2::MaterialInfo& Out) const
{
	std::string Text;
	return VmapContentPrivate::ReadText(Find(MaterialPath), Text) && cs2::ParseVmat(Text, Out);
}

bool FVmapContent::LoadSmartProp(const FString& SmartPropPath, cs2::Kv3Value& Out) const
{
	std::string Text;
	return VmapContentPrivate::ReadText(Find(SmartPropPath), Text) && cs2::ParseKv3(Text, Out);
}

bool FVmapContent::LoadDmx(const FString& ContentPath, cs2::DmxDocument& Out) const
{
	std::vector<uint8_t> Bytes;
	if (!VmapContentPrivate::ReadBytes(Find(ContentPath), Bytes)) { return false; }
	std::string Error;
	if (Out.Load(std::move(Bytes), Error)) { return true; }
	UE_LOG(LogVmapImporter, Warning, TEXT("%s: %s"), *ContentPath, *ToFString(Error));
	return false;
}

bool FVmapContent::IsUsable(const FString& ContentPath) const
{
	if (ContentPath.EndsWith(TEXT(".vmdl")))
	{
		cs2::ModelInfo Unused;
		return LoadModel(ContentPath, Unused);
	}
	return !Find(ContentPath).IsEmpty();
}

bool FVmapContent::Extract(const TSet<FString>& ContentPaths)
{
	TArray<FString> Missing;
	for (const FString& Path : ContentPaths)
	{
		if (VmapContentPrivate::IsExtractable(Path) && !Attempted.Contains(Path) && !IsUsable(Path)) { Missing.Add(Path); }
	}
	if (Missing.IsEmpty() || !CanExtract()) { return true; }
	Missing.Sort();
	Attempted.Append(Missing);

	FScopedSlowTask Task(static_cast<float>(Sources.Num()), FText::Format(LOCTEXT("Extracting", "Extracting {0} files with Source 2 Viewer..."), Missing.Num()));
	Task.MakeDialog(true);
	for (const FSource& Source : Sources)
	{
		Task.EnterProgressFrame(1.0f);
		if (Missing.IsEmpty()) { break; }

		if (!ExtractFrom(Source, Missing)) { return false; }
		Missing.RemoveAll([this](const FString& Path) { return IsUsable(Path); });
	}

	for (const FSource& Source : OtherAddons)
	{
		if (Missing.IsEmpty()) { break; }
		const TArray<FString> Present = Missing.FilterByPredicate([&Source](const FString& Path) { return FPaths::FileExists(Source.Path / (Path + TEXT("_c"))); });
		if (Present.IsEmpty()) { continue; }
		Roots.AddUnique(Source.CacheFolder);
		if (!ExtractFrom(Source, Present)) { return false; }
		const int32 Found = Missing.RemoveAll([this](const FString& Path) { return IsUsable(Path); });
		if (Found > 0) { Notes.Add(FString::Printf(TEXT("%d files came from the addon '%s', because this one has no compiled version of them."), Found, *FPaths::GetCleanFilename(Source.Path))); }
	}
	return true;
}

bool FVmapContent::ExtractFrom(const FSource& Source, const TArray<FString>& Paths)
{
	// Windows limits a command line to 32767 characters.
	TArray<FString> Batch;
	int32 Length = 0;
	for (int32 Index = 0; Index <= Paths.Num(); ++Index)
	{
		if (Batch.Num() > 0 && (Index == Paths.Num() || Length + Paths[Index].Len() > 24000))
		{
			if (!RunCli(Source, Batch)) { return false; }
			Batch.Reset();
			Length = 0;
		}
		// A comma or a quote would break the filter list.
		if (Index < Paths.Num() && !Paths[Index].Contains(TEXT(",")) && !Paths[Index].Contains(TEXT("\"")))
		{
			Batch.Add(Paths[Index]);
			Length += Paths[Index].Len() + 3;
		}
	}
	return true;
}

bool FVmapContent::RunCli(const FSource& Source, const TArray<FString>& Paths)
{
	IFileManager::Get().MakeDirectory(*Source.CacheFolder, true);
	FString Input = Source.Path;
	FString Output = Source.CacheFolder;
	FPaths::MakePlatformFilename(Input);
	FPaths::MakePlatformFilename(Output);

	const FString Filter = FString::JoinBy(Paths, TEXT(","), [](const FString& Path) { return Path + TEXT("_c"); });
	const int32 Threads = FMath::Clamp(FPlatformMisc::NumberOfCores() - 1, 1, 8);
	const FString Arguments = FString::Printf(TEXT("-i \"%s\" -o \"%s\" -d -e \"vmdl_c,vmat_c,vsmart_c\" -f \"%s\" --threads %d%s"),
		*Input, *Output, *Filter, Threads, Source.bFolder ? TEXT(" --recursive") : TEXT(""));
	UE_LOG(LogVmapImporter, Log, TEXT("Extracting %d files from %s"), Paths.Num(), *Source.Path);

	FString Log;
	int32 ReturnCode = 0;
	if (!RunTool(Arguments, static_cast<float>(Paths.Num()), 0.25f, FText::FromString(FPaths::GetBaseFilename(Source.Path)), Log, ReturnCode)) { return false; }
	if (ReturnCode != 0)
	{
		// Also returned when a package simply has none of the files.
		UE_LOG(LogVmapImporter, Log, TEXT("Source 2 Viewer returned %d for %s:\n%s"), ReturnCode, *Source.Path, *Log.Right(2000));
	}
	return true;
}

bool FVmapContent::RunTool(const FString& Arguments, float Amount, float PerLine, const FText& Title, FString& OutLog, int32& OutReturnCode)
{
	OutLog.Reset();
	OutReturnCode = 0;
	void* ReadPipe = nullptr;
	void* WritePipe = nullptr;
	FPlatformProcess::CreatePipe(ReadPipe, WritePipe);
	FProcHandle Process = FPlatformProcess::CreateProc(*CliPath, *Arguments, false, true, true, nullptr, 0, *FPaths::GetPath(CliPath), WritePipe);
	if (!Process.IsValid())
	{
		FPlatformProcess::ClosePipe(ReadPipe, WritePipe);
		UE_LOG(LogVmapImporter, Error, TEXT("Could not start %s"), *CliPath);
		OutReturnCode = -1;
		return true;
	}

	FScopedSlowTask Task(Amount, Title);
	Task.MakeDialog(true);
	bool bCancelled = false;
	const auto Drain = [&]()
	{
		const FString Text = FPlatformProcess::ReadPipe(ReadPipe);
		if (Text.IsEmpty()) { return; }
		OutLog += Text;
		int32 Lines = 0;
		for (const TCHAR Character : Text) { Lines += Character == TEXT('\n') ? 1 : 0; }
		Task.EnterProgressFrame(FMath::Min(static_cast<float>(Lines) * PerLine, FMath::Max(0.0f, Amount - Task.CompletedWork - Task.CurrentFrameScope)));
	};
	while (FPlatformProcess::IsProcRunning(Process))
	{
		Drain();
		Task.TickProgress();
		if (Task.ShouldCancel())
		{
			FPlatformProcess::TerminateProc(Process, true);
			bCancelled = true;
			break;
		}
		FPlatformProcess::Sleep(0.05f);
	}
	Drain();
	if (!bCancelled) { FPlatformProcess::GetProcReturnCode(Process, &OutReturnCode); }
	FPlatformProcess::CloseProc(Process);
	FPlatformProcess::ClosePipe(ReadPipe, WritePipe);
	return !bCancelled;
}

#undef LOCTEXT_NAMESPACE
