// Copyright (c) 2026 .keano. MIT License.
#include "Cs2Scene.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <unordered_set>

namespace cs2
{
	std::string SceneEntity::Get(const char* Key, const char* Default) const
	{
		const auto Found = Keys.find(Key);
		return Found != Keys.end() ? Found->second : std::string(Default);
	}

	float SceneEntity::GetFloat(const char* Key, float Default) const
	{
		float Values[4] = {};
		// Compiled maps can hold "NaN".
		return ParseFloats(Get(Key), Values) > 0 && std::isfinite(Values[0]) ? Values[0] : Default;
	}

	Vec4 SceneEntity::GetColor(const char* Key) const
	{
		float Values[4] = { 255, 255, 255, 255 };
		ParseFloats(Get(Key), Values);
		return Vec4{ Values[0] / 255.0f, Values[1] / 255.0f, Values[2] / 255.0f, Values[3] / 255.0f };
	}

	double CandelaFromBrightness(double ExposureValue)
	{
		return std::exp2(ExposureValue) * 100.0 * 100.0 / (40.0 * 3.14159265358979);
	}

	Vec4 GetLightColor(const SceneEntity& Entity)
	{
		if (Entity.GetFloat("colormode", 0) == 0) { return Entity.GetColor("color"); }
		const double T = std::max(1000.0, static_cast<double>(Entity.GetFloat("colortemperature", 6600))) / 100.0;
		const auto Channel = [](double Value) { return static_cast<float>(std::min(255.0, std::max(0.0, Value)) / 255.0); };
		Vec4 Color;
		Color.X = Channel(T > 66 ? 329.69873 * std::pow(T - 60, -0.13320476) : 255);
		Color.Y = Channel(T > 66 ? 288.12216 * std::pow(T - 60, -0.075514846) : 99.4708 * std::log(T) - 161.11957);
		Color.Z = Channel(T >= 66 ? 255 : (T > 10 ? 138.51773 * std::log(T - 10) - 305.0448 : 0));
		Color.W = 1;
		return Color;
	}

	namespace ScenePrivate
	{
		struct Context
		{
			const DmxDocument* Doc = nullptr;
			/** Places the coordinates stored in the file into the world. Node transforms in a .vmap are absolute, not relative to their parent. */
			Affine FileToWorld;
			Vec4 Tint{ 1, 1, 1, 1 };
			std::string ClassName;
			int32_t Entity = -1;
			bool bSkybox = false;
			std::string Path;
			int32_t Depth = 0;
		};

		Vec4 Multiply(const Vec4& A, const Vec4& B) { return Vec4{ A.X * B.X, A.Y * B.Y, A.Z * B.Z, A.W * B.W }; }

		Affine LocalTransform(const DmxDocument& Doc, int32_t Node)
		{
			return Affine::FromSource(Doc.GetVec3(Node, "origin"), Doc.GetVec3(Node, "angles"), Doc.GetVec3(Node, "scales", Vec3(1, 1, 1)));
		}

		struct Builder
		{
			const SceneOptions& Options;
			const FindMapFunction& FindMap;
			Scene& Out;
			std::vector<const DmxDocument*> OpenFiles;
			std::map<const DmxDocument*, std::unordered_set<int32_t>> Hidden;

			const std::unordered_set<int32_t>& HiddenNodes(const DmxDocument& Doc)
			{
				const auto Found = Hidden.find(&Doc);
				if (Found != Hidden.end()) { return Found->second; }
				std::unordered_set<int32_t>& Set = Hidden[&Doc];
				const int32_t Manager = Doc.GetElement(0, "visbility");
				const std::vector<int32_t> Nodes = Doc.GetInts(Manager, "nodes");
				const std::vector<int32_t> Flags = Doc.GetInts(Manager, "hiddenFlags");
				for (size_t Index = 0; Index < Nodes.size() && Index < Flags.size(); ++Index)
				{
					if (Flags[Index] != 0) { Set.insert(Nodes[Index]); }
				}
				return Set;
			}

			void Children(const Context& Ctx, int32_t Node)
			{
				for (const int32_t Child : Ctx.Doc->GetInts(Node, "children")) { Visit(Ctx, Child); }
			}

			void File(const Context& Ctx, const DmxDocument& Doc)
			{
				if (std::find(OpenFiles.begin(), OpenFiles.end(), &Doc) != OpenFiles.end()) { return; }
				OpenFiles.push_back(&Doc);
				Context Inner = Ctx;
				Inner.Doc = &Doc;
				Children(Inner, Doc.GetElement(0, "world"));
				OpenFiles.pop_back();
			}

			static std::string BaseName(const std::string& MapPath)
			{
				const size_t Slash = MapPath.find_last_of('/');
				const std::string Name = Slash == std::string::npos ? MapPath : MapPath.substr(Slash + 1);
				return Name.substr(0, Name.find_last_of('.'));
			}

			const DmxDocument* Open(const std::string& MapPath)
			{
				const DmxDocument* Doc = MapPath.empty() ? nullptr : FindMap(MapPath);
				if (!Doc && !MapPath.empty() && std::find(Out.MissingFiles.begin(), Out.MissingFiles.end(), MapPath) == Out.MissingFiles.end())
				{
					Out.MissingFiles.push_back(MapPath);
				}
				return Doc;
			}

			void Visit(const Context& Parent, int32_t Node)
			{
				const DmxDocument& Doc = *Parent.Doc;
				if (!Doc.IsValid(Node) || Parent.Depth > 96) { return; }
				if (Options.bSkipEditorOnly && Doc.GetBool(Node, "editorOnly")) { ++Out.Skipped["editor-only objects"]; return; }
				if (Options.bSkipHidden && (Doc.GetBool(Node, "force_hidden") || HiddenNodes(Doc).count(Node))) { ++Out.Skipped["hidden objects"]; return; }

				const std::string& Type = Doc.TypeOf(Node);
				const Affine Local = LocalTransform(Doc, Node);
				Context Ctx = Parent;
				++Ctx.Depth;

				SceneNode Item;
				Item.Doc = &Doc;
				Item.Element = Node;
				Item.World = Parent.FileToWorld * Local;
				Item.Tint = Parent.Tint;
				Item.ClassName = Parent.ClassName;
				Item.Entity = Parent.Entity;
				Item.bSkybox = Parent.bSkybox;
				Item.Path = Parent.Path;

				if (Type == "CMapMesh" || Type == "CMapStaticOverlay")
				{
					Item.Tint = Multiply(Item.Tint, Doc.GetColor(Node, "tintColor"));
					Item.bOverlay = Type == "CMapStaticOverlay";
					Out.Meshes.push_back(Item);
					Children(Ctx, Node);
				}
				else if (Type == "CMapEntity" || Type == "CMapPath" || Type == "CMapCable")
				{
					SceneEntity Entity;
					static_cast<SceneNode&>(Entity) = Item;
					const int32_t Properties = Doc.GetElement(Node, "entity_properties");
					for (int32_t Index = 0; Index < Doc.NumAttributes(Properties); ++Index)
					{
						std::string Key, Value;
						Doc.GetAttribute(Properties, Index, Key, Value);
						Entity.Keys[ToLower(Key)] = Value;
					}
					Entity.ClassName = ToLower(Entity.Get("classname"));
					if (Type == "CMapCable")
					{
						// The path nodes hold file coordinates, so the cable only needs the transform of its file.
						Item.World = Parent.FileToWorld;
						Item.Tint = Multiply(Item.Tint, Doc.GetColor(Node, "tintColor"));
						Item.ClassName.clear();
						Out.Cables.push_back(Item);
						return;
					}
					Out.Entities.push_back(Entity);
					Ctx.ClassName = Entity.ClassName;
					Ctx.Entity = static_cast<int32_t>(Out.Entities.size()) - 1;
					if (Type == "CMapPath") { return; }
					Children(Ctx, Node);

					if (Entity.ClassName == "skybox_reference" && Options.bSkybox && !Parent.bSkybox)
					{
						Skybox(Parent, Entity);
					}
				}
				else if (Type == "CMapInstance")
				{
					const int32_t Target = Doc.GetElement(Node, "target");
					Ctx.FileToWorld = Parent.FileToWorld * Local * LocalTransform(Doc, Target).Inverse();
					Ctx.Tint = Multiply(Parent.Tint, Doc.GetColor(Node, "tintColor"));
					if (Target >= 0) { Children(Ctx, Target); }
				}
				else if (Type == "CMapPrefab")
				{
					const std::string MapPath = NormalizePath(Doc.GetString(Node, "targetMapPath"));
					if (const DmxDocument* Prefab = Open(MapPath))
					{
						Ctx.FileToWorld = Parent.FileToWorld * Local;
						Ctx.Tint = Multiply(Parent.Tint, Doc.GetColor(Node, "tintColor"));
						Ctx.Path = Parent.Path + "/" + BaseName(MapPath);
						File(Ctx, *Prefab);
					}
				}
				else if (Type == "CMapGroup" || Type == "CMapWorldLayer")
				{
					const std::string Layer = Doc.GetString(Node, "worldLayerName");
					if (!Layer.empty()) { Ctx.Path = Parent.Path + "/" + Layer; }
					Children(Ctx, Node);
				}
				else if (Type == "CMapSmartProp")
				{
					Item.Tint = Multiply(Item.Tint, Doc.GetColor(Node, "tintColor"));
					if (Options.bSmartProps) { Out.SmartProps.push_back(Item); }
				}
				else if (Type != "CMapNavData" && Type != "CMapCordon" && Type != "CMapPathNode")
				{
					++Out.Skipped[Type];
					Children(Ctx, Node);
				}
			}

			void Skybox(const Context& Parent, const SceneEntity& Reference)
			{
				const DmxDocument* Sky = Open(NormalizePath(Reference.Get("targetmapname")));
				if (!Sky) { return; }

				// The sky map is built small around its sky_camera and drawn enlarged by the camera's scale.
				Vec3 Camera;
				double Scale = 16;
				for (int32_t Index = 0; Index < Sky->Num(); ++Index)
				{
					if (Sky->TypeOf(Index) != "CMapEntity") { continue; }
					const int32_t Properties = Sky->GetElement(Index, "entity_properties");
					if (Sky->GetString(Properties, "classname") != "sky_camera") { continue; }
					Camera = Sky->GetVec3(Index, "origin");
					float Values[4] = {};
					if (ParseFloats(Sky->GetString(Properties, "scale"), Values) > 0 && Values[0] > 0) { Scale = Values[0]; }
					break;
				}
				Context Ctx = Parent;
				Ctx.FileToWorld = Affine::FromTranslation(Reference.World.Origin) * Affine::FromScale(Scale) * Affine::FromTranslation(Camera * -1.0);
				Ctx.bSkybox = true;
				Ctx.ClassName.clear();
				Ctx.Entity = -1;
				Ctx.Path = "/3D Skybox";
				File(Ctx, *Sky);
			}
		};
	}

	void BuildScene(const DmxDocument& Root, const SceneOptions& Options, const FindMapFunction& FindMap, Scene& Out)
	{
		ScenePrivate::Builder Builder{ Options, FindMap, Out, {}, {} };
		ScenePrivate::Context Ctx;
		Builder.File(Ctx, Root);
	}
}
