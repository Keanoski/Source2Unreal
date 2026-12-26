// Copyright (c) 2026 .keano. MIT License.
// Flattens a .vmap node tree (groups, instances, prefabs, 3D skybox) into world space lists.
#pragma once

#include "Cs2Mesh.h"

#include <functional>
#include <map>

namespace cs2
{
	struct SceneOptions
	{
		bool bSkipHidden = false;
		bool bSkipEditorOnly = true;
		bool bSkybox = true;
		bool bSmartProps = true;
	};

	struct SceneNode
	{
		const DmxDocument* Doc = nullptr;
		int32_t Element = -1;
		Affine World;
		Vec4 Tint{ 1, 1, 1, 1 };
		/** Entity this belongs to, or this entity's own class. Empty for world geometry. */
		std::string ClassName;
		/** Index into Scene::Entities for meshes tied to an entity. */
		int32_t Entity = -1;
		bool bSkybox = false;
		bool bOverlay = false;
		/** Names of the enclosing prefabs and named groups, for outliner folders. */
		std::string Path;
	};

	struct SceneEntity : SceneNode
	{
		/** Keys are lower case. */
		std::map<std::string, std::string> Keys;
		/** Material replacements of a smart prop. */
		std::vector<std::pair<std::string, std::string>> Materials;
		std::string Get(const char* Key, const char* Default = "") const;
		float GetFloat(const char* Key, float Default) const;
		Vec4 GetColor(const char* Key) const;
	};

	struct Scene
	{
		std::vector<SceneNode> Meshes;
		std::vector<SceneNode> Cables;
		std::vector<SceneNode> SmartProps;
		std::vector<SceneEntity> Entities;
		std::map<std::string, int32_t> Skipped;
		std::vector<std::string> MissingFiles;
	};

	/** Loads another map by its content path, e.g. "maps/prefabs/door.vmap". Returns null when missing. */
	using FindMapFunction = std::function<const DmxDocument*(const std::string& MapPath)>;

	void BuildScene(const DmxDocument& Root, const SceneOptions& Options, const FindMapFunction& FindMap, Scene& Out);

	/** Light brightness as Source 2 defines it: exposure value at 100 units, converted to candela. */
	double CandelaFromBrightness(double ExposureValue);
	/** Colour of a light entity, gamma space, colour temperature applied. */
	Vec4 GetLightColor(const SceneEntity& Entity);
}
