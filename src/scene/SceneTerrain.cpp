#include "SceneTerrain.h"
#include <iostream>
#include <memory>
#include <stdexec/execution.hpp>
#include <exec/static_thread_pool.hpp>
#include <vector>
#include <optional>

namespace gl
{

    // 呼び出し時に関数の戻り値を直接渡せるように&&を利用
    TerrainData::TerrainData(PreparedTerrain &&preparedTerrain, gl::PbrMaterial material)
        : heightField(std::move(preparedTerrain.heightField)), mesh(Mesh(std::move(preparedTerrain.meshData.vertices), std::move(preparedTerrain.meshData.indices), std::move(material), false)) {}

    /* Mesh SceneTerrain::buildMesh(HeightField &field, PbrMaterial material, const layout::HeightMapSpawn &spawn)
    {
        TerrainMeshData meshData =
            BuildTerrainMesh(field, spawn.extent, spawn.cellCountX, spawn.cellCountZ, spawn.uvTileSize);
        Mesh mesh(std::move(meshData.vertices), std::move(meshData.indices), std::move(material), false);
        return mesh;
    } */

    SceneTerrain::SceneTerrain(TextureCache &cache)
    {

        exec::static_thread_pool pool(2); // 今はスレッド数が少なくて十分だけど地形の数が増えれば見直す必要がある
        auto scheduler = pool.get_scheduler();

        std::vector<std::optional<PreparedTerrain>> preparedTerrains(layout::heightMapSpawns.size());
        // 準備作業を並列化（現時点では地形が一つしかないのであまり意味はない）
        auto prepareTerrainTask = stdexec::schedule(scheduler)
            | stdexec::bulk(stdexec::par, layout::heightMapSpawns.size(), [&](std::size_t i){
                preparedTerrains[i] = PrepareTerrain(layout::heightMapSpawns[i]);
            });
        
        stdexec::sync_wait(std::move(prepareTerrainTask));

        for (auto &prepared : preparedTerrains) // ループ内でstd::move(prepared)があるので &preparedにはconstを付けない
        {
            PbrMaterial material{};
            material.baseColorMap = cache.getDecodedImage(prepared->decodedColorMap);
            material.roughness = 0.85f;
            terrains_.push_back(std::make_unique<TerrainData>(std::move(prepared.value()), std::move(material)));
        }
        
        
        /* for (const auto &spawn : layout::heightMapSpawns)
        {
            PbrMaterial material{};
            PreparedTerrain prepared = PrepareTerrain(spawn);
            material.baseColorMap = cache.getDecodedImage(prepared.decodedColorMap);
            material.roughness = 0.85f;
            terrains_.push_back(std::make_unique<TerrainData>(std::move(prepared), std::move(material)));
        } */


    }

    void SceneTerrain::Draw(Shader &shader) const
    {
        for (const auto &terrain : terrains_)
        {
            shader.setBool("hasBones", false);
            shader.setMat4("model", glm::mat4(1.f));
            terrain->mesh.Draw(shader);
        }
    }

    std::vector<const HeightField *> SceneTerrain::getHeightFields() const
    {
        std::vector<const HeightField *> result;
        for (const auto &terrain : terrains_)
        {
            result.push_back(&terrain->heightField);
        }
        return result;
    }

    void SceneTerrain::DrawIntersectWithSphere(Shader &shader, glm::vec3 lightPos, float attenuationRadius) const
    {
        for (const auto &terrain : terrains_)
        {
            glm::vec3 closest = glm::clamp(lightPos, terrain->mesh.BoundsMin(), terrain->mesh.BoundsMax());
            if (dot(closest - lightPos, closest - lightPos) <= attenuationRadius * attenuationRadius)
            {
                shader.setBool("hasBones", false);
                shader.setMat4("model", glm::mat4(1.f));
                terrain->mesh.Draw(shader);
            }
        }
    }

} // namespace gl
