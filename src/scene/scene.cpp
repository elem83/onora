#include "scene.h"

#include <cgltf.h>

#include <glm/gtc/type_ptr.hpp>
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
    uint32_t baseMesh = static_cast<uint32_t>(m_meshes.size());
    uint32_t baseNode = static_cast<uint32_t>(m_nodes.size());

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

    for (cgltf_size i = 0; i < data->textures_count; i++) {
        const auto& tex = data->textures[i];
        if (tex.image && tex.image->buffer_view) {
            const auto* bv = tex.image->buffer_view;
            const uint8_t* imgData = static_cast<const uint8_t*>(bv->buffer->data) + bv->offset;

            int w, h, channels;
            stbi_uc* pixels =
                stbi_load_from_memory(imgData, static_cast<int>(bv->size), &w, &h, &channels, STBI_rgb_alpha);
            if (pixels) {
                bool isSRGB = linearTextures.find(i) == linearTextures.end();
                textureIndices[i] = texManager.loadFromPixels(pixels, static_cast<uint32_t>(w),
                                                              static_cast<uint32_t>(h), 4, cmd, isSRGB);
                stbi_image_free(pixels);
            }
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

    MeshLoader meshLoader;
    meshLoader.init(bufferManager);

    for (cgltf_size i = 0; i < data->meshes_count; i++) {
        const auto& gltfMesh = data->meshes[i];
        MeshData meshData;

        for (cgltf_size j = 0; j < gltfMesh.primitives_count; j++) {
            const auto& prim = gltfMesh.primitives[j];

            if (prim.type != cgltf_primitive_type_triangles) {
                continue;
            }

            const uint8_t* posBase = nullptr;
            cgltf_size posStride = 0;
            const uint8_t* normBase = nullptr;
            cgltf_size normStride = 0;
            const uint8_t* uvBase = nullptr;
            cgltf_size uvStride = 0;
            const uint8_t* tanBase = nullptr;
            cgltf_size tanStride = 0;
            cgltf_size vertexCount = 0;

            for (cgltf_size k = 0; k < prim.attributes_count; k++) {
                const auto& attr = prim.attributes[k];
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
                continue;
            }

            std::vector<Vertex> vertices(vertexCount);
            for (cgltf_size v = 0; v < vertexCount; v++) {
                auto& vert = vertices[v];
                const auto* pp = reinterpret_cast<const float*>(posBase + v * posStride);
                vert.position = {pp[0], pp[1], pp[2]};
                if (normBase) {
                    const auto* np = reinterpret_cast<const float*>(normBase + v * normStride);
                    vert.normal = {np[0], np[1], np[2]};
                } else {
                    vert.normal = {0.0f, 1.0f, 0.0f};
                }
                if (uvBase) {
                    const auto* up = reinterpret_cast<const float*>(uvBase + v * uvStride);
                    vert.uv = {up[0], up[1]};
                } else {
                    vert.uv = {0.0f, 0.0f};
                }
                if (tanBase) {
                    const auto* tp = reinterpret_cast<const float*>(tanBase + v * tanStride);
                    vert.tangent = {tp[0], tp[1], tp[2], tp[3]};
                } else {
                    vert.tangent = {1.0f, 0.0f, 0.0f, 1.0f};
                }
            }

            MeshPrimitive meshPrim{};
            meshPrim.vertexBuffer = bufferManager.createVertexBuffer(vertices);
            meshPrim.materialIndex =
                prim.material ? (static_cast<uint32_t>(prim.material - data->materials) + baseMaterial) : 0;
            {
                glm::vec3 bmin{FLT_MAX}, bmax{-FLT_MAX};
                for (auto& v : vertices) {
                    bmin = glm::min(bmin, v.position);
                    bmax = glm::max(bmax, v.position);
                }
                meshPrim.aabbMin = bmin;
                meshPrim.aabbMax = bmax;
                meshPrim.hasBounds = true;
            }

            if (prim.indices) {
                const auto* indexAccessor = prim.indices;
                meshPrim.indexCount = static_cast<uint32_t>(indexAccessor->count);

                std::vector<uint32_t> indices(indexAccessor->count);
                const uint8_t* indexData = static_cast<const uint8_t*>(indexAccessor->buffer_view->buffer->data) +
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

                meshPrim.indexBuffer = bufferManager.createIndexBuffer(indices);
            } else {
                meshPrim.indexCount = vertexCount;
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

    for (uint32_t rootIdx : newRootNodes) {
        traverseNode(rootIdx, glm::mat4(1.0f));
    }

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
    uint32_t newIdx = static_cast<uint32_t>(m_nodes.size());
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
}

auto Scene::computeWorldTransforms() -> void {
    for (uint32_t rootIdx : m_rootNodes) {
        traverseNode(rootIdx, glm::mat4(1.0f));
    }
}

auto Scene::flattenToRenderObjects() const -> std::vector<RenderObject> {
    std::vector<RenderObject> objects;

    for (const auto& node : m_nodes) {
        if (node.meshIndex < 0) {
            continue;
        }

        const auto& meshData = m_meshes[node.meshIndex];
        for (const auto& prim : meshData.primitives) {
            RenderObject obj{};
            obj.mesh = const_cast<MeshPrimitive*>(&prim);
            obj.transform = node.worldTransform;
            obj.material = prim.materialIndex;
            objects.push_back(obj);
        }
    }

    return objects;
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
    m_textureIndices.clear();
}
