// Copyright (c) 2026 .keano. MIT License.
// Rebuilds smart props. A map only stores which .vsmart was used, its parameters, and the choices made in Hammer;
// this follows the rules in the .vsmart to work out which models go where.
#pragma once

#include "Cs2Content.h"
#include "Cs2Scene.h"

#include <set>

namespace cs2
{
	/** Returns the parsed .vsmart for a content path, or null when it is not available. */
	using FindSmartPropFunction = std::function<const Kv3Value*(const std::string& Path)>;

	struct SmartPropNotes
	{
		std::set<std::string> MissingFiles;
		/** Features that were left out or simplified, with how often. */
		std::map<std::string, int32_t> Simplified;
	};

	/** Appends one entity per model to Out. Returns how many were added. */
	int32_t BuildSmartProp(const SceneNode& Node, const FindSmartPropFunction& FindSmartProp, std::vector<SceneEntity>& Out, SmartPropNotes& Notes);

	/** Paths of the other smart props a .vsmart places. */
	void CollectSmartPropReferences(const Kv3Value& Root, std::set<std::string>& Out);

	/** Evaluates one smart prop expression, for tests. Unknown names count as zero. */
	double EvaluateSmartPropExpression(const std::string& Text, const std::map<std::string, double>& Variables, bool& bOk);
}
