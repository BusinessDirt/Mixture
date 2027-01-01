#include "mxpch.hpp"
#include "Mixture/Scripting/ScriptAsset.hpp"
#include <algorithm>

namespace Mixture
{
	Ref<IAsset> ScriptSerializer::Load(const Vector<char>& data, const AssetMetadata& metadata)
	{
		if (metadata.Type != AssetType::Script || metadata.FilePath.extension() != ".lua" || data.empty() || data.size() > ScriptLimit || std::ranges::find(data, '\0') != data.end())
			return nullptr;
		return CreateRef<ScriptAsset>(metadata, std::string(data.begin(), data.end()));
	}
} // namespace Mixture
