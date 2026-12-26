// Copyright (c) 2026 .keano. MIT License.
#include "Cs2Content.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace cs2
{
	namespace ContentPrivate
	{
		struct Kv3Parser
		{
			const std::string& Text;
			size_t Pos = 0;
			int32_t Depth = 0;

			void Space()
			{
				while (Pos < Text.size())
				{
					const char C = Text[Pos];
					if (C == ' ' || C == '\t' || C == '\r' || C == '\n' || C == ',') { ++Pos; }
					else if (Text.compare(Pos, 2, "//") == 0) { Pos = std::min(Text.size(), Text.find('\n', Pos)); }
					else if (Text.compare(Pos, 2, "/*") == 0) { const size_t End = Text.find("*/", Pos + 2); Pos = End == std::string::npos ? Text.size() : End + 2; }
					else if (Text.compare(Pos, 4, "<!--") == 0) { const size_t End = Text.find("-->", Pos); Pos = End == std::string::npos ? Text.size() : End + 3; }
					else { break; }
				}
			}

			bool Quoted(std::string& Out)
			{
				if (Text.compare(Pos, 3, "\"\"\"") == 0)
				{
					const size_t End = Text.find("\"\"\"", Pos + 3);
					if (End == std::string::npos) { return false; }
					Out = Text.substr(Pos + 3, End - Pos - 3);
					Pos = End + 3;
					return true;
				}
				++Pos;
				while (Pos < Text.size() && Text[Pos] != '"')
				{
					if (Text[Pos] == '\\' && Pos + 1 < Text.size()) { ++Pos; }
					Out += Text[Pos++];
				}
				if (Pos >= Text.size()) { return false; }
				++Pos;
				return true;
			}

			std::string Word()
			{
				const size_t Start = Pos;
				while (Pos < Text.size() && !std::strchr(" \t\r\n,=:{}[]\"", Text[Pos])) { ++Pos; }
				return Text.substr(Start, Pos - Start);
			}

			bool Value(Kv3Value& Out)
			{
				if (Depth > 200) { return false; }
				Space();
				if (Pos >= Text.size()) { return false; }
				const char C = Text[Pos];
				if (C == '"') { Out.Kind = Kv3Value::EKind::Text; return Quoted(Out.Text); }
				if (C == '{' || C == '[')
				{
					const bool bObject = C == '{';
					Out.Kind = bObject ? Kv3Value::EKind::Object : Kv3Value::EKind::Array;
					++Pos;
					++Depth;
					for (;;)
					{
						Space();
						if (Pos >= Text.size()) { return false; }
						if (Text[Pos] == (bObject ? '}' : ']')) { ++Pos; break; }
						if (bObject)
						{
							std::string Key;
							if (Text[Pos] == '"') { if (!Quoted(Key)) { return false; } }
							else { Key = Word(); }
							Space();
							if (Pos >= Text.size() || Text[Pos] != '=') { return false; }
							++Pos;
							Out.Keys.push_back(Key);
						}
						Kv3Value Item;
						if (!Value(Item)) { return false; }
						Out.Items.push_back(std::move(Item));
					}
					--Depth;
					return true;
				}
				const std::string Token = Word();
				if (Token.empty()) { return false; }
				// Flagged values look like resource:"path" or soundevent:"name".
				if (Pos < Text.size() && Text[Pos] == ':') { ++Pos; return Value(Out); }
				Out.Kind = Token == "null" ? Kv3Value::EKind::Null : Kv3Value::EKind::Text;
				Out.Text = Token;
				return true;
			}
		};

		template <typename F> void ForEachNode(const Kv3Value& Value, const F& Visitor)
		{
			if (Value.Kind == Kv3Value::EKind::Object) { Visitor(Value); }
			for (const Kv3Value& Item : Value.Items) { ForEachNode(Item, Visitor); }
		}

		bool Has(const std::vector<std::string>& Names, const std::string& Name) { return std::find(Names.begin(), Names.end(), Name) != Names.end(); }

		/** "mesh_references" of current files hold objects, "meshes" of older ones plain names. */
		void MeshNames(const Kv3Value& Node, std::vector<std::string>& Out)
		{
			for (const char* Key : { "mesh_references", "meshes" })
			{
				const Kv3Value* List = Node.Find(Key);
				if (!List) { continue; }
				for (const Kv3Value& Item : List->Items)
				{
					Out.push_back(Item.Kind == Kv3Value::EKind::Object ? Item.GetText("mesh_name") : Item.Text);
				}
			}
		}
	}

	const Kv3Value* Kv3Value::Find(const char* Key) const
	{
		for (size_t Index = 0; Index < Keys.size() && Index < Items.size(); ++Index)
		{
			if (Keys[Index] == Key) { return &Items[Index]; }
		}
		return nullptr;
	}

	std::string Kv3Value::GetText(const char* Key) const
	{
		const Kv3Value* Item = Find(Key);
		return Item && Item->Kind == EKind::Text ? Item->Text : std::string();
	}

	Vec3 Kv3Value::GetVec3(const char* Key, const Vec3& Default) const
	{
		const Kv3Value* Item = Find(Key);
		if (!Item || Item->Items.size() < 3) { return Default; }
		return Vec3(std::atof(Item->Items[0].Text.c_str()), std::atof(Item->Items[1].Text.c_str()), std::atof(Item->Items[2].Text.c_str()));
	}

	bool ParseKv3(const std::string& Text, Kv3Value& Out)
	{
		ContentPrivate::Kv3Parser Parser{ Text };
		if (Text.compare(0, 3, "\xEF\xBB\xBF") == 0) { Parser.Pos = 3; }
		return Parser.Value(Out) && Out.Kind == Kv3Value::EKind::Object;
	}

	bool ParseVmdl(const std::string& Text, ModelInfo& Out)
	{
		using namespace ContentPrivate;
		Kv3Value Root;
		if (!ParseKv3(Text, Root)) { return false; }

		std::vector<ModelMeshFile> All;
		std::vector<std::string> FirstLod, InLod, AllLods, OtherChoices, FirstChoices;
		bool bSeenLod = false;
		Vec3 Translate;
		ForEachNode(Root, [&](const Kv3Value& Node)
		{
			const std::string Class = Node.GetText("_class");
			if (Class == "RenderMeshFile")
			{
				ModelMeshFile Mesh;
				Mesh.Name = Node.GetText("name");
				Mesh.File = NormalizePath(Node.GetText("filename"));
				const std::string ScaleText = Node.GetText("import_scale");
				const double Scale = ScaleText.empty() ? 1.0 : std::atof(ScaleText.c_str());
				Mesh.Transform = Affine::FromSource(Node.GetVec3("import_translation", Vec3()), Node.GetVec3("import_rotation", Vec3()), Vec3(Scale, Scale, Scale));
				if (const Kv3Value* Filter = Node.Find("import_filter"))
				{
					Mesh.Filter.bExcludeByDefault = Filter->GetText("exclude_by_default") == "true";
					if (const Kv3Value* List = Filter->Find("exception_list"))
					{
						for (const Kv3Value& Item : List->Items) { Mesh.Filter.Exceptions.push_back(Item.Text); }
					}
				}
				All.push_back(Mesh);
			}
			else if (Class == "AnimFile")
			{
				Out.Animations.push_back(ModelAnimationFile{ Node.GetText("name"), NormalizePath(Node.GetText("source_filename")), Node.GetText("looping") == "true" });
			}
			else if (Class == "LODGroup")
			{
				std::vector<std::string> Names;
				MeshNames(Node, Names);
				InLod.insert(InLod.end(), Names.begin(), Names.end());
				if (!bSeenLod && !Names.empty()) { FirstLod = Names; bSeenLod = true; }
			}
			else if (Class == "LODGroupAll") { MeshNames(Node, AllLods); }
			else if (Class == "BodyGroup")
			{
				bool bFirst = true;
				if (const Kv3Value* Choices = Node.Find("children"))
				{
					for (const Kv3Value& Choice : Choices->Items)
					{
						MeshNames(Choice, bFirst ? FirstChoices : OtherChoices);
						bFirst = false;
					}
				}
			}
			else if (Class == "ModelModifier_Translate") { Translate = Translate + Node.GetVec3("translation", Vec3()); }
			else if (Class == "MaterialGroup" || Class == "DefaultMaterialGroup")
			{
				const std::string Name = ToLower(Node.GetText("name"));
				Out.SkinOrder.push_back(Name);
				std::vector<std::pair<std::string, std::string>>& Skin = Out.Skins[Name];
				if (const Kv3Value* Remaps = Node.Find("remaps"))
				{
					for (const Kv3Value& Remap : Remaps->Items)
					{
						Skin.emplace_back(NormalizePath(Remap.GetText("from")), NormalizePath(Remap.GetText("to")));
					}
				}
			}
		});

		for (ModelMeshFile& Mesh : All)
		{
			if (Has(InLod, Mesh.Name) && !Has(FirstLod, Mesh.Name) && !Has(AllLods, Mesh.Name)) { continue; }
			if (Has(OtherChoices, Mesh.Name) && !Has(FirstChoices, Mesh.Name)) { continue; }
			Mesh.Transform.Origin = Mesh.Transform.Origin + Translate;
			Out.Meshes.push_back(Mesh);
		}
		return !Out.Meshes.empty();
	}

	bool ParseVmat(const std::string& Text, MaterialInfo& Out)
	{
		// Only the top level of the first block matters; nested blocks repeat keys under other meanings.
		std::map<std::string, std::string> Keys;
		{
			size_t Pos = Text.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;
			int32_t Depth = 0;
			std::string Pending;
			bool bPending = false;
			while (Pos < Text.size())
			{
				const char C = Text[Pos];
				if (C == ' ' || C == '\t' || C == '\r' || C == '\n') { ++Pos; continue; }
				if (Text.compare(Pos, 2, "//") == 0) { Pos = std::min(Text.size(), Text.find('\n', Pos)); continue; }
				if (C == '{') { ++Depth; ++Pos; bPending = false; continue; }
				if (C == '}') { --Depth; ++Pos; bPending = false; continue; }
				std::string Token;
				if (C == '"')
				{
					const size_t End = Text.find('"', Pos + 1);
					if (End == std::string::npos) { break; }
					Token = Text.substr(Pos + 1, End - Pos - 1);
					Pos = End + 1;
				}
				else
				{
					const size_t Start = Pos;
					while (Pos < Text.size() && !std::strchr(" \t\r\n{}\"", Text[Pos])) { ++Pos; }
					Token = Text.substr(Start, Pos - Start);
				}
				if (Depth != 1) { continue; }
				if (bPending) { Keys[ToLower(Pending)] = Token; bPending = false; }
				else { Pending = Token; bPending = true; }
			}
		}
		if (Keys.empty()) { return false; }
		{
			// Stands in the "Attributes" block, as mapbuilder.nodraw "1".
			const std::string Lower = ToLower(Text);
			const size_t At = Lower.find("mapbuilder.nodraw");
			const size_t Value = At == std::string::npos ? At : Lower.find_first_not_of("\" \t", At + std::strlen("mapbuilder.nodraw"));
			Out.bNoDraw = Value != std::string::npos && Lower[Value] == '1';
		}

		const auto Get = [&Keys](const std::string& Key) { const auto Found = Keys.find(Key); return Found != Keys.end() ? Found->second : std::string(); };
		const auto First = [&Get](std::initializer_list<const char*> Names) { for (const char* Name : Names) { const std::string V = Get(Name); if (!V.empty()) { return V; } } return std::string(); };
		const auto Number = [&Get](const char* Key, float Default) { float V[4]; return ParseFloats(Get(Key), V) > 0 ? V[0] : Default; };
		const auto Triple = [&Get](const char* Key, float Target[3]) { float V[4]; if (ParseFloats(Get(Key), V) >= 3) { Target[0] = V[0]; Target[1] = V[1]; Target[2] = V[2]; } };
		// A texture slot holds a file name or a constant such as "[1.0 1.0 1.0 0.0]".
		const auto Slot = [](const std::string& Value, std::string& File, float* Constant, int32_t Num)
		{
			if (Value.empty()) { return; }
			if (Value[0] != '[') { File = NormalizePath(Value); return; }
			float V[4];
			if (ParseFloats(Value, V) >= Num) { for (int32_t K = 0; K < Num; ++K) { Constant[K] = V[K]; } }
		};

		Out.Shader = ToLower(Get("shader"));
		const float Metal = Number("g_flmetalness", 0);
		Out.Layers[0].ConstMetalness = Metal;
		Slot(First({ "texturecolor", "texturecolor1", "texturecolora", "texturelayer1color", "texturecolor0", "texturealbedo", "decalcolor", "texturedecalcolor" }), Out.Layers[0].Color, Out.Layers[0].ConstColor, 3);
		Slot(First({ "texturenormal", "texturenormal1", "texturenormala", "texturelayer1normal", "texturenormal0" }), Out.Layers[0].Normal, nullptr, 0);
		Slot(First({ "textureroughness", "textureroughness1", "textureroughnessa", "texturelayer1roughness", "textureroughness0" }), Out.Layers[0].Roughness, &Out.Layers[0].ConstRoughness, 1);
		Slot(First({ "texturemetalness", "texturemetalness1", "texturemetalnessa", "texturelayer1metalness", "texturemetalness0" }), Out.Layers[0].Metalness, &Out.Layers[0].ConstMetalness, 1);
		float Unused[4] = {};
		Slot(First({ "textureambientocclusion", "textureambientocclusion1", "textureambientocclusiona", "texturelayer1ambientocclusion" }), Out.Layers[0].AmbientOcclusion, Unused, 1);

		Slot(First({ "texturecolor2", "texturecolorb", "texturelayer2color" }), Out.Layers[1].Color, Out.Layers[1].ConstColor, 3);
		Slot(First({ "texturenormal2", "texturenormalb", "texturelayer2normal" }), Out.Layers[1].Normal, nullptr, 0);
		Slot(First({ "textureroughness2", "textureroughnessb", "texturelayer2roughness" }), Out.Layers[1].Roughness, &Out.Layers[1].ConstRoughness, 1);
		Slot(First({ "texturemetalness2", "texturemetalnessb", "texturelayer2metalness" }), Out.Layers[1].Metalness, &Out.Layers[1].ConstMetalness, 1);
		Slot(First({ "textureambientocclusion2", "textureambientocclusionb", "texturelayer2ambientocclusion" }), Out.Layers[1].AmbientOcclusion, Unused, 1);
		Out.bTwoLayers = !Out.Layers[1].Color.empty();

		Slot(First({ "texturetranslucency", "texturetranslucency1", "texturelayer1translucency", "decaltranslucency", "texturedecaltranslucency" }), Out.Translucency, &Out.Opacity, 1);
		Out.Opacity *= Number("g_flopacityscale", 1);
		Out.AlphaTest = Number("g_flalphatestreference", 0.5f);
		Triple("g_vcolortint", Out.Tint);
		if (Get("g_vcolortint").empty()) { Triple("g_vcolortint1", Out.Tint); }
		Out.ModelTintAmount = Number("g_flmodeltintamount", 1);

		const auto Pair = [&Get](const char* A, const char* B, float X, float Y, float Target[2])
		{
			float V[4];
			const std::string Value = Get(A).empty() ? Get(B) : Get(A);
			const int32_t Num = ParseFloats(Value, V);
			Target[0] = Num > 0 ? V[0] : X;
			Target[1] = Num > 1 ? V[1] : Y;
		};
		float Centre[2], Offset[2];
		Pair("g_vtexcoordscale", "g_vtexcoordscale1", 1, 1, Out.UVScale);
		Pair("g_vtexcoordoffset", "g_vtexcoordoffset1", 0, 0, Offset);
		Pair("g_vtexcoordcenter", "g_vtexcoordcenter1", 0.5f, 0.5f, Centre);
		for (int32_t K = 0; K < 2; ++K) { Out.UVOffset[K] = Centre[K] - Centre[K] * Out.UVScale[K] + Offset[K]; }

		Out.bSelfIllum = Number("f_self_illum", 0) != 0 || Number("f_selfillum", 0) != 0;
		if (Out.bSelfIllum)
		{
			Slot(Get("textureselfillummask"), Out.SelfIllumMask, Unused, 1);
			Triple("g_vselfillumtint", Out.SelfIllumTint);
			Out.SelfIllumStrength = Number("g_flselfillumscale", 1) * std::exp2(std::min(16.0f, Number("g_flselfillumbrightness", 0)));
		}

		Out.bTwoSided = Number("f_render_backfaces", 0) != 0;
		Out.bDecal = Number("f_overlay", 0) != 0 || Contains(Out.Shader, "static_overlay") || Contains(Out.Shader, "decal");
		if (Contains(Out.Shader, "decalmodulate")) { Out.Blend = EMaterialBlend::Mod2x; }
		else if (Contains(Out.Shader, "static_overlay"))
		{
			const float Mode = Number("f_blend_mode", 0);
			Out.Blend = Mode == 2 ? EMaterialBlend::Masked : Mode == 3 ? EMaterialBlend::Mod2x : EMaterialBlend::Translucent;
		}
		else if (Contains(Out.Shader, "csgo_effects"))
		{
			// Dust sheets, light shafts and glows. Always see-through, and thinned out by moving masks that are averaged here.
			Out.Blend = EMaterialBlend::Translucent;
			if (Out.Translucency.empty()) { Out.Translucency = Out.Layers[0].Color; }
			Out.Opacity *= 0.3f;
		}
		else if (Number("f_alpha_test", 0) != 0 || Contains(Out.Shader, "foliage")) { Out.Blend = EMaterialBlend::Masked; }
		else if (Number("f_translucent", 0) != 0) { Out.Blend = EMaterialBlend::Translucent; }
		else if (Contains(Out.Shader, "glass"))
		{
			Out.Blend = EMaterialBlend::Translucent;
			if (Out.Translucency.empty()) { Out.Opacity = std::min(Out.Opacity, 0.35f); }
		}
		return true;
	}
}
