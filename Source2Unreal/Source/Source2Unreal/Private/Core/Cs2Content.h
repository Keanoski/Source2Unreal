// Copyright (c) 2026 .keano. MIT License.
// Text formats: .vmdl (KeyValues3) and .vmat (KeyValues1).
#pragma once

#include "Cs2Mesh.h"

#include <map>
#include <utility>

namespace cs2
{
	/** Minimal KeyValues3 text tree. */
	struct Kv3Value
	{
		enum class EKind { Null, Text, Array, Object };
		EKind Kind = EKind::Null;
		std::string Text;
		std::vector<Kv3Value> Items;
		/** Parallel to Items for objects. */
		std::vector<std::string> Keys;

		const Kv3Value* Find(const char* Key) const;
		std::string GetText(const char* Key) const;
		Vec3 GetVec3(const char* Key, const Vec3& Default) const;
	};
	bool ParseKv3(const std::string& Text, Kv3Value& Out);

	struct ModelMeshFile
	{
		std::string Name;
		std::string File;
		ModelFilter Filter;
		Affine Transform;
	};

	struct ModelAnimationFile
	{
		std::string Name;
		std::string File;
		bool bLooping = false;
	};

	struct ModelInfo
	{
		/** Highest detail meshes of the default body groups. */
		std::vector<ModelMeshFile> Meshes;
		std::vector<ModelAnimationFile> Animations;
		/** Skin name to material replacements. */
		std::map<std::string, std::vector<std::pair<std::string, std::string>>> Skins;
		std::vector<std::string> SkinOrder;
	};
	bool ParseVmdl(const std::string& Text, ModelInfo& Out);

	struct MaterialLayer
	{
		std::string Color, Normal, Roughness, Metalness, AmbientOcclusion;
		float ConstColor[3] = { 1, 1, 1 };
		float ConstRoughness = 1;
		float ConstMetalness = 0;
	};

	/** Mod2x darkens or brightens what is behind it, middle grey changes nothing. */
	enum class EMaterialBlend { Opaque, Masked, Translucent, Mod2x };

	struct MaterialInfo
	{
		std::string Shader;
		MaterialLayer Layers[2];
		bool bTwoLayers = false;
		std::string Translucency;
		std::string SelfIllumMask;
		bool bSelfIllum = false;
		float SelfIllumTint[3] = { 1, 1, 1 };
		float SelfIllumStrength = 1;
		float Tint[3] = { 1, 1, 1 };
		float ModelTintAmount = 1;
		float Opacity = 1;
		float AlphaTest = 0.5f;
		float UVScale[2] = { 1, 1 };
		float UVOffset[2] = { 0, 0 };
		EMaterialBlend Blend = EMaterialBlend::Opaque;
		bool bTwoSided = false;
		/** Lies directly on another surface. */
		bool bDecal = false;
		/** A helper for Hammer that the game never shows. */
		bool bNoDraw = false;
	};
	bool ParseVmat(const std::string& Text, MaterialInfo& Out);
}
