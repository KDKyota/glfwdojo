#pragma once

#include "HeightField.h"
#include "TerrainMesh.h"
#include "gl/DecodedImage.h"
#include "scene/SceneLayout.h"
#include <exec/ensure_started.hpp>
#include <exec/static_thread_pool.hpp>
#include <optional>
#include <stdexec/execution.hpp>
#include <utility>
#include <vector>

namespace gl
{
/// @brief 地形の起動時並列処理における CPU 側の処理の準備結果
struct PreparedTerrain
{
    HeightField heightField;
    TerrainMeshData meshData;
    DecodedImage decodedColorMap;
};

/// @brief 地形 1 つぶんの CPU 側の準備を行う GL を呼ばないのでワーカースレッドから呼べる
/// @param spawn
/// @return PreparedTerrain 構造体
inline PreparedTerrain PrepareTerrain(const layout::HeightMapSpawn& spawn)
{
    HeightField heightField(spawn.filepath, spawn.origin, spawn.extent);
    TerrainMeshData meshData =
        BuildTerrainMesh(heightField, spawn.extent, spawn.cellCountX, spawn.cellCountZ, spawn.uvTileSize);
    DecodedImage decodedColorMap = DecodedImage::FromFile(spawn.baseColorTexturePath.c_str(), false, ColorSpace::SRGB);

    return {std::move(heightField), std::move(meshData), std::move(decodedColorMap)};
}

/// @brief 地形作成準備を始める関数 Sceneコンストラクタの最初でワーカースレッドで開始し、最後に受け取る想定
inline auto StartPrepareTerrain(exec::static_thread_pool::scheduler scheduler)
{
    // 準備作業を並列化（現時点では地形が一つしかないのであまり意味はない）
    // clang-format off
    auto prepareTerrainTask = stdexec::schedule(scheduler)
        | stdexec::then([] {
            std::vector<std::optional<gl::PreparedTerrain>> preparedTerrains(gl::layout::heightMapSpawns.size());
            return preparedTerrains;
        })
        | stdexec::bulk(stdexec::par, gl::layout::heightMapSpawns.size(), [](std::size_t i, std::vector<std::optional<gl::PreparedTerrain>>& prepared){
            prepared[i] = gl::PrepareTerrain(gl::layout::heightMapSpawns[i]);
        }
        )
        | exec::ensure_started();
    // clang-format on

    return prepareTerrainTask;
}
} // namespace gl