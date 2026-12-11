#include "SceneTerrain.h"
#include <iostream>
#include <memory>
#include <vector>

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

    SceneTerrain::SceneTerrain(TextureCache &cache, std::vector<std::optional<PreparedTerrain>> &&preparedTerrains)
    {

        for (auto &prepared : preparedTerrains) // ループ内でstd::move(prepared)があるので &preparedにはconstを付けない
        {
            PbrMaterial material{};
            material.baseColorMap = cache.getDecodedImage(prepared.value().decodedColorMap);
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
