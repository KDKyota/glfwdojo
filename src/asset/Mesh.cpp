#include "asset/Mesh.h"

#include <limits>

Mesh::Mesh(std::vector<gl::Vertex> vertices, std::vector<unsigned int> indices, gl::PbrMaterial material,
           bool isSkinned)
    : vertices_(std::move(vertices)), indices_(std::move(indices)), material_(std::move(material)),
      isSkinned_(isSkinned)
{
    computeBounds();
    setupMesh();
}

/// 頂点からバインドポーズの AABB を求める
void Mesh::computeBounds()
{
    if (vertices_.empty())
        return;

    boundsMin_ = glm::vec3(std::numeric_limits<float>::max());
    boundsMax_ = glm::vec3(std::numeric_limits<float>::lowest());
    for (const gl::Vertex& vertex : vertices_)
    {
        boundsMin_ = glm::min(boundsMin_, vertex.position);
        boundsMax_ = glm::max(boundsMax_, vertex.position);
    }
}

/// VAO を組み立て 頂点属性 location を設定する
void Mesh::setupMesh()
{
    VAO_.create();
    VBO_.create();
    EBO_.create();

    glBindVertexArray(VAO_);
    glBindBuffer(GL_ARRAY_BUFFER, VBO_);

    glBufferData(GL_ARRAY_BUFFER, vertices_.size() * sizeof(gl::Vertex), vertices_.data(), GL_STATIC_DRAW);

    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, EBO_);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, indices_.size() * sizeof(unsigned int), indices_.data(), GL_STATIC_DRAW);

    const GLsizei stride = sizeof(gl::Vertex);

    /*
     * 頂点属性 location 番号
     *   0  position
     *   1  normal
     *   2  uv
     *   3  tangent
     *   4  bitangent
     *   5  インスタンスごとの位置オフセット（Mesh は使わない）
     *   6  boneIds
     *   7  boneWeights
     */
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(gl::Vertex, position));

    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(gl::Vertex, normal));

    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(gl::Vertex, uv));

    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(gl::Vertex, tangent));

    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 3, GL_FLOAT, GL_FALSE, stride, (void*)offsetof(gl::Vertex, bitangent));

    // location 5 は使わない point_shadow_depth.vert の aOffset がそこを読み 未有効化で既定値 (0,0,0)
    // になる依存に合わせている
    glEnableVertexAttribArray(6);
    // 整数として渡すので I 付き GL_INT を glVertexAttribPointer で送ると float に変換されて壊れる
    glVertexAttribIPointer(6, gl::kMaxBoneInfluence, GL_INT, stride, (void*)offsetof(gl::Vertex, boneIds));

    glEnableVertexAttribArray(7);
    glVertexAttribPointer(7, gl::kMaxBoneInfluence, GL_FLOAT, GL_FALSE, stride,
                          (void*)offsetof(gl::Vertex, boneWeights));

    glBindVertexArray(0);
}

void Mesh::Draw(gl::Shader& shader) const
{
    material_.bindMaps(shader);
    material_.applyToShader(shader);
    glBindVertexArray(VAO_);
    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(indices_.size()), GL_UNSIGNED_INT, 0);
    glBindVertexArray(0);
}
