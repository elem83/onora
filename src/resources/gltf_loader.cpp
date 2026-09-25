#define GLM_ENABLE_EXPERIMENTAL
#include "gltf_loader.h"

#include "thread_pool.h"

#include <cgltf.h>

#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtx/matrix_decompose.hpp>
#include <meshoptimizer.h>
#include <print>
#include <stb_image.h>
#include <unordered_set>

namespace {
auto mat4FromCgltf(const float* m) -> glm::mat4 {
    return glm::make_mat4(m);
}
auto decomposeNodeTransform(const cgltf_node& node, glm::mat4& out) -> void {
    if (node.has_matrix) {
        out = mat4FromCgltf(node.matrix);
        return;
    }
    glm::mat4 t(1.0f), r(1.0f), s(1.0f);
    if (node.has_translation) {
        t = glm::translate(glm::mat4(1.0f), glm::vec3(node.translation[0], node.translation[1], node.translation[2]));
    }
    if (node.has_rotation) {
        glm::quat q(node.rotation[3], node.rotation[0], node.rotation[1], node.rotation[2]);
        r = glm::mat4_cast(q);
    }
    if (node.has_scale) {
        s = glm::scale(glm::mat4(1.0f), glm::vec3(node.scale[0], node.scale[1], node.scale[2]));
    }
    out = t * r * s;
}
}  // namespace

auto GltfLoader::load(const std::string& path, BufferManager& bufferManager, TextureManager& texManager,
                      MaterialManager& matManager, VkCommandBuffer cmd) -> std::optional<LoadedGltf> {
    cgltf_options options{};
    cgltf_data* data = nullptr;
    cgltf_result result = cgltf_parse_file(&options, path.c_str(), &data);
    if (result != cgltf_result_success) {
        std::println(stderr, "Onora: failed to parse glTF: {}", path);
        return std::nullopt;
    }
    result = cgltf_load_buffers(&options, data, path.c_str());
    if (result != cgltf_result_success) {
        std::println(stderr, "Onora: failed to load glTF buffers: {}", path);
        cgltf_free(data);
        return std::nullopt;
    }

    LoadedGltf out;
    out.baseMaterial = matManager.getMaterialCount();
    uint32_t baseMaterial = out.baseMaterial;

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
            pbrMat.albedoTexture = textureIndices[pbr.base_color_texture.texture - data->textures];
        }
        if (pbr.metallic_roughness_texture.texture) {
            pbrMat.metallicRoughnessTexture = textureIndices[pbr.metallic_roughness_texture.texture - data->textures];
        }
        if (mat.normal_texture.texture) {
            pbrMat.normalTexture = textureIndices[mat.normal_texture.texture - data->textures];
            pbrMat.normalScale = static_cast<float>(mat.normal_texture.scale);
        }
        if (mat.occlusion_texture.texture) {
            pbrMat.occlusionTexture = textureIndices[mat.occlusion_texture.texture - data->textures];
            pbrMat.occlusionStrength = 1.0f;
        }
        if (mat.emissive_texture.texture) {
            pbrMat.emissiveTexture = textureIndices[mat.emissive_texture.texture - data->textures];
        }
        pbrMat.emissiveFactor = glm::vec3(mat.emissive_factor[0], mat.emissive_factor[1], mat.emissive_factor[2]);
        if (mat.has_transmission) {
            pbrMat.transmissionFactor = static_cast<float>(mat.transmission.transmission_factor);
            if (mat.transmission.transmission_texture.texture) {
                pbrMat.transmissionTexture =
                    textureIndices[mat.transmission.transmission_texture.texture - data->textures];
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
                pbrMat.alphaMode = AlphaMode::OPAQUE_;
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
        size_t totalV = 0, totalI = 0;
        for (auto& res : meshResults[i]) {
            if (!res.valid) {
                continue;
            }
            totalV += res.vertices.size();
            totalI += res.hasIndices ? res.indices.size() : res.vertices.size();
        }
        std::vector<Vertex> allVertices;
        allVertices.reserve(totalV);
        std::vector<uint32_t> allIndices;
        allIndices.reserve(totalI);
        struct PrimOffset {
            uint32_t firstIndex = 0;
            uint32_t indexCount = 0;
            int32_t vertexOffset = 0;
        };
        std::vector<PrimOffset> offsets;
        offsets.reserve(meshResults[i].size());
        for (auto& res : meshResults[i]) {
            if (!res.valid) {
                continue;
            }
            if (!res.hasIndices) {
                res.indices.resize(res.vertices.size());
                for (size_t k = 0; k < res.vertices.size(); k++) {
                    res.indices[k] = static_cast<uint32_t>(k);
                }
                res.hasIndices = true;
            }
            PrimOffset off{};
            off.firstIndex = static_cast<uint32_t>(allIndices.size());
            off.indexCount = res.indexCount;
            off.vertexOffset = static_cast<int32_t>(allVertices.size());
            for (auto& ix : res.indices) {
                ix += static_cast<uint32_t>(off.vertexOffset);
            }
            allVertices.insert(allVertices.end(), res.vertices.begin(), res.vertices.end());
            allIndices.insert(allIndices.end(), res.indices.begin(), res.indices.end());
            offsets.push_back(off);
        }
        GpuBuffer sharedVB = bufferManager.createVertexBuffer(allVertices);
        GpuBuffer sharedIB = bufferManager.createIndexBuffer(allIndices);
        size_t k = 0;
        for (auto& res : meshResults[i]) {
            if (!res.valid) {
                continue;
            }
            MeshPrimitive meshPrim{};
            meshPrim.vertexBuffer = sharedVB;
            meshPrim.indexBuffer = sharedIB;
            meshPrim.firstIndex = offsets[k].firstIndex;
            meshPrim.vertexOffset = offsets[k].vertexOffset;
            meshPrim.materialIndex = res.materialIndex;
            meshPrim.aabbMin = res.bmin;
            meshPrim.aabbMax = res.bmax;
            meshPrim.hasBounds = true;
            if (res.hasIndices) {
                meshPrim.indexCount = res.indexCount;
            } else {
                meshPrim.indexCount = res.indexCount;
            }
            meshData.primitives.push_back(meshPrim);
            k++;
        }
        out.meshes.push_back(std::move(meshData));
    }
    for (cgltf_size i = 0; i < data->nodes_count; i++) {
        GltfNodeInfo ni;
        ni.name = data->nodes[i].name ? data->nodes[i].name : "";
        decomposeNodeTransform(data->nodes[i], ni.localTransform);
        if (data->nodes[i].mesh) {
            ni.meshIndex = static_cast<int>(data->nodes[i].mesh - data->meshes);
        }
        out.nodes.push_back(std::move(ni));
    }
    for (cgltf_size i = 0; i < data->nodes_count; i++) {
        const auto& node = data->nodes[i];
        for (cgltf_size j = 0; j < node.children_count; j++) {
            auto childIdx = static_cast<uint32_t>(node.children[j] - data->nodes);
            out.nodes[i].children.push_back(childIdx);
            out.nodes[childIdx].parent = static_cast<uint32_t>(i);
        }
    }
    if (data->scenes_count > 0 && data->scenes[0].nodes_count > 0) {
        const cgltf_scene& scene = data->scenes[0];
        for (cgltf_size i = 0; i < scene.nodes_count; i++) {
            out.rootNodes.push_back(static_cast<uint32_t>(scene.nodes[i] - data->nodes));
        }
    } else {
        for (cgltf_size i = 0; i < data->nodes_count; i++) {
            if (out.nodes[i].parent == UINT32_MAX) {
                out.rootNodes.push_back(static_cast<uint32_t>(i));
            }
        }
    }
    cgltf_free(data);
    std::println("Onora: loaded glTF {} ({} nodes, {} meshes)", path, out.nodes.size(), out.meshes.size());
    return out;
}
