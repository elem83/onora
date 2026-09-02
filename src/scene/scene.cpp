#include "scene.h"

#include "thread_pool.h"

#include <cgltf.h>
#include <cstdint>

#include <algorithm>
#include <glm/gtc/type_ptr.hpp>
#include <meshoptimizer.h>
#include <print>
#include <stb_image.h>
#include <unordered_set>

namespace {

auto mat4FromCgltf(const float* m) -> glm::mat4 {
    return glm::make_mat4(m);
}

auto decomposeNodeTransform(const cgltf_node& node, glm::mat4& outMatrix) -> void {
    if (node.has_matrix) {
        outMatrix = mat4FromCgltf(node.matrix);
    } else {
        glm::mat4 t(1.0f);
        glm::mat4 r(1.0f);
        glm::mat4 s(1.0f);

        if (node.has_translation) {
            t = glm::translate(glm::mat4(1.0f),
                               glm::vec3(node.translation[0], node.translation[1], node.translation[2]));
        }
        if (node.has_rotation) {
            glm::quat q(node.rotation[3], node.rotation[0], node.rotation[1], node.rotation[2]);
            r = glm::mat4_cast(q);
        }
        if (node.has_scale) {
            s = glm::scale(glm::mat4(1.0f), glm::vec3(node.scale[0], node.scale[1], node.scale[2]));
        }

        outMatrix = t * r * s;
    }
}

}  // namespace

auto Scene::loadGLB(const std::string& path, BufferManager& bufferManager, TextureManager& texManager,
                    MaterialManager& matManager, VkCommandBuffer cmd) -> bool {
    cgltf_options options{};
    cgltf_data* data = nullptr;

    cgltf_result result = cgltf_parse_file(&options, path.c_str(), &data);
    if (result != cgltf_result_success) {
        std::println(stderr, "Onora: failed to parse glTF: {}", path);
        return false;
    }

    result = cgltf_load_buffers(&options, data, path.c_str());
    if (result != cgltf_result_success) {
        std::println(stderr, "Onora: failed to load glTF buffers: {}", path);
        cgltf_free(data);
        return false;
    }

    uint32_t baseMaterial = matManager.getMaterialCount();
    auto baseMesh = static_cast<uint32_t>(m_meshes.size());
    auto baseNode = static_cast<uint32_t>(m_nodes.size());

    std::vector<uint32_t> textureIndices(data->textures_count, UINT32_MAX);

    std::unordered_set<cgltf_size> linearTextures;
    for (cgltf_size i = 0; i < data->materials_count; i++) {
        const auto& mat = data->materials[i];
        const auto& pbr = mat.pbr_metallic_roughness;
        if (pbr.metallic_roughness_texture.texture) {
            linearTextures.insert(pbr.metallic_roughness_texture.texture - data->textures);
        }
        if (mat.normal_texture.texture) {
            linearTextures.insert(mat.normal_texture.texture - data->textures);
        }
        if (mat.occlusion_texture.texture) {
            linearTextures.insert(mat.occlusion_texture.texture - data->textures);
        }
        if (mat.has_transmission && mat.transmission.transmission_texture.texture) {
            linearTextures.insert(mat.transmission.transmission_texture.texture - data->textures);
        }
    }

    if (data->textures_count > 0) {
        struct DecodedTex {
            stbi_uc* pixels = nullptr;
            int w = 0, h = 0;
        };
        std::vector<DecodedTex> decoded(data->textures_count);
        {
            ThreadPool pool;
            std::vector<std::future<void>> futs;
            futs.reserve(data->textures_count);
            for (cgltf_size i = 0; i < data->textures_count; i++) {
                const auto& tex = data->textures[i];
                if (!tex.image || !tex.image->buffer_view) {
                    continue;
                }
                const auto* bv = tex.image->buffer_view;
                const uint8_t* imgData = static_cast<const uint8_t*>(bv->buffer->data) + bv->offset;
                int dataSize = static_cast<int>(bv->size);
                futs.emplace_back(pool.submit([&, i, imgData, dataSize] -> void {
                    int w, h, c;
                    stbi_uc* px = stbi_load_from_memory(imgData, dataSize, &w, &h, &c, STBI_rgb_alpha);
                    if (px) {
                        decoded[i].pixels = px;
                        decoded[i].w = w;
                        decoded[i].h = h;
                    }
                }));
            }
            for (auto& f : futs) {
                f.get();
            }
        }
        for (cgltf_size i = 0; i < data->textures_count; i++) {
            if (!decoded[i].pixels) {
                continue;
            }
            bool isSRGB = linearTextures.find(i) == linearTextures.end();
            textureIndices[i] = texManager.loadFromPixels(decoded[i].pixels, static_cast<uint32_t>(decoded[i].w),
                                                          static_cast<uint32_t>(decoded[i].h), 4, cmd, isSRGB);
            stbi_image_free(decoded[i].pixels);
        }
    }

    for (cgltf_size i = 0; i < data->materials_count; i++) {
        const auto& mat = data->materials[i];
        PbrMaterial pbrMat{};

        const auto& pbr = mat.pbr_metallic_roughness;

        pbrMat.albedoFactor = glm::vec4(pbr.base_color_factor[0], pbr.base_color_factor[1], pbr.base_color_factor[2],
                                        pbr.base_color_factor[3]);
        pbrMat.metallicFactor = pbr.metallic_factor;
        pbrMat.roughnessFactor = pbr.roughness_factor;

        if (pbr.base_color_texture.texture) {
            uint32_t texIdx = textureIndices[pbr.base_color_texture.texture - data->textures];
            pbrMat.albedoTexture = texIdx;
        }
        if (pbr.metallic_roughness_texture.texture) {
            uint32_t texIdx = textureIndices[pbr.metallic_roughness_texture.texture - data->textures];
            pbrMat.metallicRoughnessTexture = texIdx;
        }
        if (mat.normal_texture.texture) {
            uint32_t texIdx = textureIndices[mat.normal_texture.texture - data->textures];
            pbrMat.normalTexture = texIdx;
            pbrMat.normalScale = static_cast<float>(mat.normal_texture.scale);
        }
        if (mat.occlusion_texture.texture) {
            uint32_t texIdx = textureIndices[mat.occlusion_texture.texture - data->textures];
            pbrMat.occlusionTexture = texIdx;
            pbrMat.occlusionStrength = 1.0f;
        }
        if (mat.emissive_texture.texture) {
            uint32_t texIdx = textureIndices[mat.emissive_texture.texture - data->textures];
            pbrMat.emissiveTexture = texIdx;
        }
        pbrMat.emissiveFactor = glm::vec3(mat.emissive_factor[0], mat.emissive_factor[1], mat.emissive_factor[2]);

        if (mat.has_transmission) {
            pbrMat.transmissionFactor = static_cast<float>(mat.transmission.transmission_factor);
            if (mat.transmission.transmission_texture.texture) {
                uint32_t texIdx = textureIndices[mat.transmission.transmission_texture.texture - data->textures];
                pbrMat.transmissionTexture = texIdx;
            }
        }

        switch (mat.alpha_mode) {
            case cgltf_alpha_mode_mask:
                pbrMat.alphaMode = AlphaMode::MASK;
                pbrMat.alphaCutoff = static_cast<float>(mat.alpha_cutoff);
                if (pbrMat.alphaCutoff <= 0.0f) {
                    pbrMat.alphaCutoff = 0.5f;
                }
                break;
            case cgltf_alpha_mode_blend:
                pbrMat.alphaMode = AlphaMode::BLEND;
                break;
            default:
                pbrMat.alphaMode = AlphaMode::OPAQUE;
                break;
        }
        if (pbrMat.transmissionFactor > 0.01f) {
            pbrMat.alphaMode = AlphaMode::BLEND;
        }

        matManager.addMaterial(pbrMat);
    }

    struct PrimJob {
        const cgltf_primitive* prim = nullptr;
        uint32_t materialIndex = 0;
    };
    struct PrimResult {
        std::vector<Vertex> vertices;
        std::vector<uint32_t> indices;
        glm::vec3 bmin{FLT_MAX}, bmax{-FLT_MAX};
        uint32_t materialIndex = 0;
        uint32_t indexCount = 0;
        bool hasIndices = false;
        bool valid = false;
    };

    std::vector<std::vector<PrimJob>> meshJobs(data->meshes_count);
    std::vector<std::vector<PrimResult>> meshResults(data->meshes_count);
    size_t totalPrims = 0;
    for (cgltf_size i = 0; i < data->meshes_count; i++) {
        const auto& gltfMesh = data->meshes[i];
        for (cgltf_size j = 0; j < gltfMesh.primitives_count; j++) {
            const auto& prim = gltfMesh.primitives[j];
            if (prim.type != cgltf_primitive_type_triangles) {
                continue;
            }
            uint32_t mi = prim.material ? (static_cast<uint32_t>(prim.material - data->materials) + baseMaterial) : 0;
            meshJobs[i].push_back({.prim = &prim, .materialIndex = mi});
            totalPrims++;
        }
        meshResults[i].resize(meshJobs[i].size());
    }

    if (totalPrims > 0) {
        ThreadPool pool;
        std::vector<std::future<void>> futs;
        futs.reserve(totalPrims);
        for (cgltf_size i = 0; i < data->meshes_count; i++) {
            for (size_t j = 0; j < meshJobs[i].size(); j++) {
                futs.emplace_back(pool.submit([&, i, j] -> void {
                    const cgltf_primitive* prim = meshJobs[i][j].prim;
                    PrimResult res;
                    res.materialIndex = meshJobs[i][j].materialIndex;

                    const uint8_t* posBase = nullptr;
                    cgltf_size posStride = 0;
                    const uint8_t* normBase = nullptr;
                    cgltf_size normStride = 0;
                    const uint8_t* uvBase = nullptr;
                    cgltf_size uvStride = 0;
                    const uint8_t* tanBase = nullptr;
                    cgltf_size tanStride = 0;
                    cgltf_size vertexCount = 0;

                    for (cgltf_size k = 0; k < prim->attributes_count; k++) {
                        const auto& attr = prim->attributes[k];
                        const auto* accessor = attr.data;
                        const uint8_t* base = static_cast<const uint8_t*>(accessor->buffer_view->buffer->data) +
                                              accessor->buffer_view->offset + accessor->offset;
                        cgltf_size stride = accessor->stride;
                        if (stride == 0) {
                            cgltf_size compSize = 4;
                            switch (accessor->component_type) {
                                case cgltf_component_type_r_8u:
                                case cgltf_component_type_r_8:
                                    compSize = 1;
                                    break;
                                case cgltf_component_type_r_16u:
                                case cgltf_component_type_r_16:
                                    compSize = 2;
                                    break;
                                default:
                                    compSize = 4;
                                    break;
                            }
                            cgltf_size compCount = 1;
                            switch (accessor->type) {
                                case cgltf_type_vec2:
                                    compCount = 2;
                                    break;
                                case cgltf_type_vec3:
                                    compCount = 3;
                                    break;
                                case cgltf_type_vec4:
                                    compCount = 4;
                                    break;
                                default:
                                    compCount = 1;
                                    break;
                            }
                            stride = compSize * compCount;
                        }
                        switch (attr.type) {
                            case cgltf_attribute_type_position:
                                posBase = base;
                                posStride = stride;
                                vertexCount = accessor->count;
                                break;
                            case cgltf_attribute_type_normal:
                                normBase = base;
                                normStride = stride;
                                break;
                            case cgltf_attribute_type_texcoord:
                                if (attr.index == 0) {
                                    uvBase = base;
                                    uvStride = stride;
                                }
                                break;
                            case cgltf_attribute_type_tangent:
                                tanBase = base;
                                tanStride = stride;
                                break;
                            default:
                                break;
                        }
                    }
                    if (!posBase || vertexCount == 0) {
                        meshResults[i][j] = std::move(res);
                        return;
                    }
                    std::vector<Vertex> vertices(vertexCount);
                    for (cgltf_size v = 0; v < vertexCount; v++) {
                        Vertex vert{};
                        const auto* pp = reinterpret_cast<const float*>(posBase + v * posStride);
                        vert.position = {pp[0], pp[1], pp[2]};
                        glm::vec3 n{0.0f, 1.0f, 0.0f};
                        if (normBase) {
                            const auto* np = reinterpret_cast<const float*>(normBase + v * normStride);
                            n = {np[0], np[1], np[2]};
                        }
                        auto encN = Vertex::octEncode(n);
                        vert.normalOct[0] = encN[0];
                        vert.normalOct[1] = encN[1];
                        glm::vec2 uv{0.0f, 0.0f};
                        if (uvBase) {
                            const auto* up = reinterpret_cast<const float*>(uvBase + v * uvStride);
                            uv = {up[0], up[1]};
                        }
                        auto encUv = Vertex::halfEncode(uv);
                        vert.uvHalf[0] = encUv[0];
                        vert.uvHalf[1] = encUv[1];
                        glm::vec3 tan{1.0f, 0.0f, 0.0f};
                        if (tanBase) {
                            const auto* tp = reinterpret_cast<const float*>(tanBase + v * tanStride);
                            tan = {tp[0], tp[1], tp[2]};
                        }
                        auto encT = Vertex::octEncode(tan);
                        vert.tangentOct[0] = encT[0];
                        vert.tangentOct[1] = encT[1];
                        vertices[v] = vert;
                    }
                    std::vector<uint32_t> indices;
                    uint32_t indexCount = 0;
                    bool hasIndices = false;
                    if (prim->indices) {
                        const auto* indexAccessor = prim->indices;
                        indexCount = static_cast<uint32_t>(indexAccessor->count);
                        indices.resize(indexAccessor->count);
                        const uint8_t* indexData =
                            static_cast<const uint8_t*>(indexAccessor->buffer_view->buffer->data) +
                            indexAccessor->buffer_view->offset + indexAccessor->offset;
                        for (cgltf_size idx = 0; idx < indexAccessor->count; idx++) {
                            switch (indexAccessor->component_type) {
                                case cgltf_component_type_r_16u:
                                    indices[idx] = reinterpret_cast<const uint16_t*>(indexData)[idx];
                                    break;
                                case cgltf_component_type_r_32u:
                                    indices[idx] = reinterpret_cast<const uint32_t*>(indexData)[idx];
                                    break;
                                case cgltf_component_type_r_8u:
                                    indices[idx] = indexData[idx];
                                    break;
                                default:
                                    indices[idx] = static_cast<uint32_t>(idx);
                                    break;
                            }
                        }
                        hasIndices = true;
                    } else {
                        indexCount = static_cast<uint32_t>(vertexCount);
                    }
                    glm::vec3 bmin{FLT_MAX}, bmax{-FLT_MAX};
                    for (auto& vtx : vertices) {
                        bmin = glm::min(bmin, vtx.position);
                        bmax = glm::max(bmax, vtx.position);
                    }
                    if (!vertices.empty() && !indices.empty()) {
                        size_t vertexCountOpt = vertices.size();
                        size_t indexCountOpt = indices.size();
                        std::vector<uint32_t> remapTable(vertexCountOpt);
                        size_t uniqueVertices =
                            meshopt_generateVertexRemap(remapTable.data(), indices.data(), indexCountOpt,
                                                        vertices.data(), vertexCountOpt, sizeof(Vertex));
                        std::vector<Vertex> optVertices(uniqueVertices);
                        std::vector<uint32_t> optIndices(indexCountOpt);
                        meshopt_remapVertexBuffer(optVertices.data(), vertices.data(), vertexCountOpt, sizeof(Vertex),
                                                  remapTable.data());
                        meshopt_remapIndexBuffer(optIndices.data(), indices.data(), indexCountOpt, remapTable.data());
                        meshopt_optimizeVertexCache(optIndices.data(), optIndices.data(), indexCountOpt,
                                                    optVertices.size());
                        meshopt_optimizeOverdraw(optIndices.data(), optIndices.data(), indexCountOpt,
                                                 reinterpret_cast<const float*>(&optVertices[0].position),
                                                 optVertices.size(), sizeof(Vertex), 1.05f);
                        meshopt_optimizeVertexFetch(optVertices.data(), optIndices.data(), indexCountOpt,
                                                    optVertices.data(), optVertices.size(), sizeof(Vertex));
                        vertices = std::move(optVertices);
                        indices = std::move(optIndices);
                    }
                    res.vertices = std::move(vertices);
                    res.indices = std::move(indices);
                    res.bmin = bmin;
                    res.bmax = bmax;
                    res.indexCount = indexCount;
                    res.hasIndices = hasIndices;
                    res.valid = true;
                    meshResults[i][j] = std::move(res);
                }));
            }
        }
        for (auto& f : futs) {
            f.get();
        }
    }

    for (cgltf_size i = 0; i < data->meshes_count; i++) {
        MeshData meshData;
        for (auto& res : meshResults[i]) {
            if (!res.valid) {
                continue;
            }
            MeshPrimitive meshPrim{};
            meshPrim.vertexBuffer = bufferManager.createVertexBuffer(res.vertices);
            meshPrim.materialIndex = res.materialIndex;
            meshPrim.aabbMin = res.bmin;
            meshPrim.aabbMax = res.bmax;
            meshPrim.hasBounds = true;
            if (res.hasIndices) {
                meshPrim.indexCount = res.indexCount;
                meshPrim.indexBuffer = bufferManager.createIndexBuffer(res.indices);
            } else {
                meshPrim.indexCount = res.indexCount;
            }
            meshData.primitives.push_back(meshPrim);
        }
        m_meshes.push_back(std::move(meshData));
    }

    for (cgltf_size i = 0; i < data->nodes_count; i++) {
        m_nodes.emplace_back();
        m_nodes.back().name = data->nodes[i].name ? data->nodes[i].name : "";
        decomposeNodeTransform(data->nodes[i], m_nodes.back().localTransform);

        if (data->nodes[i].mesh) {
            m_nodes.back().meshIndex =
                static_cast<int>(data->nodes[i].mesh - data->meshes) + static_cast<int>(baseMesh);
        }
    }

    for (cgltf_size i = 0; i < data->nodes_count; i++) {
        const auto& node = data->nodes[i];
        for (cgltf_size j = 0; j < node.children_count; j++) {
            auto childIdx = static_cast<uint32_t>(node.children[j] - data->nodes);
            m_nodes[baseNode + i].children.push_back(baseNode + childIdx);
            m_nodes[baseNode + childIdx].parent = baseNode + static_cast<uint32_t>(i);
        }
    }

    std::vector<uint32_t> newRootNodes;
    if (data->scenes_count > 0 && data->scenes[0].nodes_count > 0) {
        const cgltf_scene& scene = data->scenes[0];
        for (cgltf_size i = 0; i < scene.nodes_count; i++) {
            auto nodeIdx = static_cast<uint32_t>(scene.nodes[i] - data->nodes) + baseNode;
            m_rootNodes.push_back(nodeIdx);
            newRootNodes.push_back(nodeIdx);
        }
    } else {
        for (cgltf_size i = 0; i < data->nodes_count; i++) {
            if (m_nodes[baseNode + i].parent == UINT32_MAX) {
                m_rootNodes.push_back(baseNode + static_cast<uint32_t>(i));
                newRootNodes.push_back(baseNode + static_cast<uint32_t>(i));
            }
        }
    }

    m_materialManager = &matManager;
    for (uint32_t rootIdx : newRootNodes) {
        traverseNode(rootIdx, glm::mat4(1.0f));
    }
    updateRenderObjects(&matManager);

    std::println("Onora: loaded scene from {} ({} nodes, {} meshes, {} materials)", path, m_nodes.size(),
                 m_meshes.size(), data->materials_count);

    cgltf_free(data);
    return true;
}

auto Scene::traverseNode(uint32_t nodeIndex, const glm::mat4& parentTransform) -> void {
    auto& node = m_nodes[nodeIndex];
    node.worldTransform = parentTransform * node.localTransform;

    if (node.meshIndex >= 0) {
        node.materialIndex = 0;
    }

    for (uint32_t childIdx : node.children) {
        traverseNode(childIdx, node.worldTransform);
    }
}

auto Scene::cloneNodeRecursive(uint32_t srcIdx, uint32_t newParent, const glm::mat4* rootTransform) -> uint32_t {
    const SceneNode& src = m_nodes[srcIdx];
    SceneNode dst = src;
    dst.parent = newParent;
    dst.children.clear();
    dst.worldTransform = glm::mat4(1.0f);
    if (rootTransform && newParent == UINT32_MAX) {
        dst.localTransform = *rootTransform * dst.localTransform;
    }
    auto newIdx = static_cast<uint32_t>(m_nodes.size());
    m_nodes.push_back(std::move(dst));
    for (uint32_t childSrc : src.children) {
        uint32_t childNew = cloneNodeRecursive(childSrc, newIdx, nullptr);
        m_nodes[newIdx].children.push_back(childNew);
    }
    return newIdx;
}

auto Scene::instantiate(const std::vector<uint32_t>& protoRoots, const glm::mat4& transform) -> void {
    for (uint32_t protoRoot : protoRoots) {
        uint32_t newRoot = cloneNodeRecursive(protoRoot, UINT32_MAX, &transform);
        m_rootNodes.push_back(newRoot);
        traverseNode(newRoot, glm::mat4(1.0f));
    }
    updateRenderObjects(m_materialManager);
}

auto Scene::computeWorldTransforms() -> void {
    for (uint32_t rootIdx : m_rootNodes) {
        traverseNode(rootIdx, glm::mat4(1.0f));
    }
    updateRenderObjects(m_materialManager);
}

auto Scene::updateRenderObjects(const MaterialManager* matManager) -> void {
    if (matManager) {
        m_materialManager = matManager;
    }
    m_renderObjects.clear();

    for (const auto& node : m_nodes) {
        if (node.meshIndex < 0 || static_cast<size_t>(node.meshIndex) >= m_meshes.size()) {
            continue;
        }

        const auto& meshData = m_meshes[node.meshIndex];
        for (const auto& prim : meshData.primitives) {
            RenderObject obj{};
            obj.mesh = const_cast<MeshPrimitive*>(&prim);
            obj.transform = node.worldTransform;
            obj.material = prim.materialIndex;

            uint64_t isBlend = 0;
            if (m_materialManager) {
                isBlend = (m_materialManager->getAlphaMode(obj.material) == AlphaMode::BLEND) ? 1ULL : 0ULL;
            }
            auto matKey = static_cast<uint64_t>(obj.material & 0x7FFFFFFF);
            auto meshKey =
                static_cast<uint64_t>(reinterpret_cast<uintptr_t>(obj.mesh->vertexBuffer.buffer) & 0xFFFFFFFF);
            obj.sortKey = (isBlend << 63) | (matKey << 32) | meshKey;

            m_renderObjects.push_back(obj);
        }
    }

    std::sort(m_renderObjects.begin(), m_renderObjects.end(),
              [](const RenderObject& a, const RenderObject& b) -> bool { return a.sortKey < b.sortKey; });
}

auto Scene::destroy(BufferManager& bufferManager) -> void {
    for (auto& mesh : m_meshes) {
        for (auto& prim : mesh.primitives) {
            bufferManager.destroyBuffer(prim.vertexBuffer);
            bufferManager.destroyBuffer(prim.indexBuffer);
        }
    }
    m_nodes.clear();
    m_meshes.clear();
    m_rootNodes.clear();
    m_renderObjects.clear();
    m_materialManager = nullptr;
}

namespace {
auto makeVertex(glm::vec3 pos, glm::vec3 n, glm::vec2 uv) -> Vertex {
    Vertex v{};
    v.position = pos;
    auto encN = Vertex::octEncode(n);
    v.normalOct[0] = encN[0];
    v.normalOct[1] = encN[1];
    auto encUv = Vertex::halfEncode(uv);
    v.uvHalf[0] = encUv[0];
    v.uvHalf[1] = encUv[1];
    glm::vec3 tan = glm::vec3(1, 0, 0);
    if (std::abs(glm::dot(n, tan)) > 0.9f) {
        tan = glm::vec3(0, 0, 1);
    }
    tan = glm::normalize(tan - n * glm::dot(n, tan));
    auto encT = Vertex::octEncode(tan);
    v.tangentOct[0] = encT[0];
    v.tangentOct[1] = encT[1];
    return v;
}
auto buildCube(const glm::vec3& he) -> std::pair<std::vector<Vertex>, std::vector<uint32_t>> {
    std::vector<Vertex> verts;
    verts.reserve(48);
    std::vector<uint32_t> idx;
    idx.reserve(72);
    auto pushFace = [&](glm::vec3 n, glm::vec3 u, glm::vec3 v) -> void {
        auto base = static_cast<uint32_t>(verts.size());
        glm::vec3 c0 = n * he + u * he + v * he;
        glm::vec3 c1 = n * he + u * he - v * he;
        glm::vec3 c2 = n * he - u * he - v * he;
        glm::vec3 c3 = n * he - u * he + v * he;
        verts.push_back(makeVertex(glm::vec3(c0.x, c0.y, c0.z), n, glm::vec2(0, 0)));
        verts.push_back(makeVertex(glm::vec3(c1.x, c1.y, c1.z), n, glm::vec2(1, 0)));
        verts.push_back(makeVertex(glm::vec3(c2.x, c2.y, c2.z), n, glm::vec2(1, 1)));
        verts.push_back(makeVertex(glm::vec3(c3.x, c3.y, c3.z), n, glm::vec2(0, 1)));
        idx.push_back(base + 0);
        idx.push_back(base + 1);
        idx.push_back(base + 2);
        idx.push_back(base + 0);
        idx.push_back(base + 2);
        idx.push_back(base + 3);
        verts.push_back(makeVertex(glm::vec3(c0.x, c0.y, c0.z), -n, glm::vec2(0, 0)));
        verts.push_back(makeVertex(glm::vec3(c1.x, c1.y, c1.z), -n, glm::vec2(1, 0)));
        verts.push_back(makeVertex(glm::vec3(c2.x, c2.y, c2.z), -n, glm::vec2(1, 1)));
        verts.push_back(makeVertex(glm::vec3(c3.x, c3.y, c3.z), -n, glm::vec2(0, 1)));
        idx.push_back(base + 4);
        idx.push_back(base + 6);
        idx.push_back(base + 5);
        idx.push_back(base + 4);
        idx.push_back(base + 7);
        idx.push_back(base + 6);
    };
    pushFace({1, 0, 0}, {0, 0, 1}, {0, 1, 0});
    pushFace({-1, 0, 0}, {0, 0, -1}, {0, 1, 0});
    pushFace({0, 1, 0}, {1, 0, 0}, {0, 0, -1});
    pushFace({0, -1, 0}, {1, 0, 0}, {0, 0, 1});
    pushFace({0, 0, 1}, {-1, 0, 0}, {0, 1, 0});
    pushFace({0, 0, -1}, {1, 0, 0}, {0, 1, 0});
    return {verts, idx};
}
auto buildPlane(const glm::vec2& he) -> std::pair<std::vector<Vertex>, std::vector<uint32_t>> {
    std::vector<Vertex> verts;
    verts.reserve(8);
    verts.push_back(makeVertex({-he.x, 0, -he.y}, {0, 1, 0}, {0, 0}));
    verts.push_back(makeVertex({he.x, 0, -he.y}, {0, 1, 0}, {1, 0}));
    verts.push_back(makeVertex({he.x, 0, he.y}, {0, 1, 0}, {1, 1}));
    verts.push_back(makeVertex({-he.x, 0, he.y}, {0, 1, 0}, {0, 1}));
    verts.push_back(makeVertex({-he.x, 0, -he.y}, {0, -1, 0}, {0, 0}));
    verts.push_back(makeVertex({he.x, 0, -he.y}, {0, -1, 0}, {1, 0}));
    verts.push_back(makeVertex({he.x, 0, he.y}, {0, -1, 0}, {1, 1}));
    verts.push_back(makeVertex({-he.x, 0, he.y}, {0, -1, 0}, {0, 1}));
    std::vector<uint32_t> idx = {0, 1, 2, 0, 2, 3, 4, 6, 5, 4, 7, 6};
    return {verts, idx};
}
}  // namespace

auto Scene::addCube(BufferManager& bufferManager, MaterialManager& matManager, uint32_t textureIndex,
                    const glm::vec4& albedo, float metallic, float roughness, const glm::mat4& transform,
                    const glm::vec3& halfExtents, bool update) -> uint32_t {
    auto [verts, idx] = buildCube(halfExtents);
    PbrMaterial mat{};
    mat.albedoTexture = textureIndex;
    mat.albedoFactor = albedo;
    mat.metallicFactor = metallic;
    mat.roughnessFactor = roughness;
    uint32_t matIdx = matManager.addMaterial(mat);
    m_materialManager = &matManager;
    MeshData md;
    MeshPrimitive prim{};
    prim.vertexBuffer = bufferManager.createVertexBuffer(verts);
    prim.indexBuffer = bufferManager.createIndexBuffer(idx);
    prim.indexCount = static_cast<uint32_t>(idx.size());
    prim.materialIndex = matIdx;
    prim.aabbMin = -halfExtents;
    prim.aabbMax = halfExtents;
    prim.hasBounds = true;
    md.primitives.push_back(prim);
    auto meshIdx = static_cast<uint32_t>(m_meshes.size());
    m_meshes.push_back(std::move(md));
    SceneNode node{};
    node.name = "cube";
    node.localTransform = transform;
    node.worldTransform = transform;
    node.meshIndex = static_cast<int>(meshIdx);
    auto nodeIdx = static_cast<uint32_t>(m_nodes.size());
    m_nodes.push_back(std::move(node));
    m_rootNodes.push_back(nodeIdx);
    if (update) {
        updateRenderObjects(&matManager);
    }
    return nodeIdx;
}

auto Scene::createSharedMaterial(MaterialManager& matManager, uint32_t textureIndex, const glm::vec4& albedo,
                                 float metallic, float roughness) -> MaterialHandle {
    PbrMaterial mat{};
    mat.albedoTexture = textureIndex;
    mat.albedoFactor = albedo;
    mat.metallicFactor = metallic;
    mat.roughnessFactor = roughness;
    m_materialManager = &matManager;
    return matManager.addMaterial(mat);
}

auto Scene::createSharedCubeMesh(BufferManager& bufferManager, MaterialHandle material, const glm::vec3& halfExtents)
    -> uint32_t {
    auto [verts, idx] = buildCube(halfExtents);
    MeshData md;
    MeshPrimitive prim{};
    prim.vertexBuffer = bufferManager.createVertexBuffer(verts);
    prim.indexBuffer = bufferManager.createIndexBuffer(idx);
    prim.indexCount = static_cast<uint32_t>(idx.size());
    prim.materialIndex = material;
    prim.aabbMin = -halfExtents;
    prim.aabbMax = halfExtents;
    prim.hasBounds = true;
    md.primitives.push_back(prim);
    auto meshIdx = static_cast<uint32_t>(m_meshes.size());
    m_meshes.push_back(std::move(md));
    return meshIdx;
}

auto Scene::addCubeInstance(uint32_t meshIdx, const glm::mat4& transform) -> uint32_t {
    SceneNode node{};
    node.name = "cube";
    node.localTransform = transform;
    node.worldTransform = transform;
    node.meshIndex = static_cast<int>(meshIdx);
    auto nodeIdx = static_cast<uint32_t>(m_nodes.size());
    m_nodes.push_back(std::move(node));
    m_rootNodes.push_back(nodeIdx);
    return nodeIdx;
}

auto Scene::addPlane(BufferManager& bufferManager, MaterialManager& matManager, uint32_t textureIndex,
                     const glm::vec4& albedo, float metallic, float roughness, const glm::mat4& transform,
                     const glm::vec2& halfExtents) -> uint32_t {
    auto [verts, idx] = buildPlane(halfExtents);
    for (auto& v : verts) {
        auto uv = glm::unpackHalf2x16(static_cast<uint32_t>(v.uvHalf[0]) | (static_cast<uint32_t>(v.uvHalf[1]) << 16));
        uv *= glm::vec2(halfExtents.x * 0.5f, halfExtents.y * 0.5f);
        auto enc = Vertex::halfEncode(uv);
        v.uvHalf[0] = enc[0];
        v.uvHalf[1] = enc[1];
    }
    PbrMaterial mat{};
    mat.albedoTexture = textureIndex;
    mat.albedoFactor = albedo;
    mat.metallicFactor = metallic;
    mat.roughnessFactor = roughness;
    uint32_t matIdx = matManager.addMaterial(mat);
    m_materialManager = &matManager;
    MeshData md;
    MeshPrimitive prim{};
    prim.vertexBuffer = bufferManager.createVertexBuffer(verts);
    prim.indexBuffer = bufferManager.createIndexBuffer(idx);
    prim.indexCount = static_cast<uint32_t>(idx.size());
    prim.materialIndex = matIdx;
    prim.aabbMin = glm::vec3(-halfExtents.x, -0.01f, -halfExtents.y);
    prim.aabbMax = glm::vec3(halfExtents.x, 0.01f, halfExtents.y);
    prim.hasBounds = true;
    md.primitives.push_back(prim);
    auto meshIdx = static_cast<uint32_t>(m_meshes.size());
    m_meshes.push_back(std::move(md));
    SceneNode node{};
    node.name = "plane";
    node.localTransform = transform;
    node.worldTransform = transform;
    node.meshIndex = static_cast<int>(meshIdx);
    auto nodeIdx = static_cast<uint32_t>(m_nodes.size());
    m_nodes.push_back(std::move(node));
    m_rootNodes.push_back(nodeIdx);
    updateRenderObjects(&matManager);
    return nodeIdx;
}
