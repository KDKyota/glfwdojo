#pragma once

#include <utility>
#include "HeightField.h"
#include "TerrainMesh.h"
#include "gl/DecodedImage.h"
#include "scene/SceneLayout.h"

namespace gl {
/// @brief 地形の起動時並列処理における CPU 側の処理の準備結果
struct PreparedTerrain {
    HeightField heightField;
    TerrainMeshData meshData;
    DecodedImage decodedColorMap;
};

/// @brief 地形 1 つぶんの CPU 側の準備を行う GL を呼ばないのでワーカースレッドから呼べる
/// @param spawn 
/// @return PreparedTerrain 構造体
inline PreparedTerrain PrepareTerrain(const layout::HeightMapSpawn &spawn)
{
    HeightField heightField(spawn.filepath, spawn.origin, spawn.extent);
    TerrainMeshData meshData = BuildTerrainMesh(heightField, spawn.extent, spawn.cellCountX, spawn.cellCountZ, spawn.uvTileSize);
    DecodedImage decodedColorMap = DecodedImage::FromFile(spawn.baseColorTexturePath.c_str(), false, ColorSpace::SRGB);
    
    return {std::move(heightField), std::move(meshData), std::move(decodedColorMap)};
}

} // namespace gl