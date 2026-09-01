#define CGLTF_IMPLEMENTATION
#include "mesh_loader.h"

#include <cgltf.h>

#include <meshoptimizer.h>
#include <print>

auto MeshLoader::init(BufferManager& buffers) -> void {
    m_buffers = &buffers;
}

auto MeshLoader::loadGLB(const std::string& path) -> std::optional<MeshData> {
    cgltf_options options{};
    cgltf_data* data = nullptr;

    cgltf_result result = cgltf_parse_file(&options, path.c_str(), &data);
    if (result != cgltf_result_success) {
        std::println(stderr, "Onora: failed to parse glTF file: {}", path);
        return std::nullopt;
    }

    result = cgltf_load_buffers(&options, data, path.c_str());
    if (result != cgltf_result_success) {
        std::println(stderr, "Onora: failed to load glTF buffers: {}", path);
        cgltf_free(data);
        return std::nullopt;
    }

    MeshData meshData;

    for (cgltf_size i = 0; i < data->meshes_count; i++) {
        const auto& mesh = data->meshes[i];

        for (cgltf_size j = 0; j < mesh.primitives_count; j++) {
            const auto& primitive = mesh.primitives[j];

            if (primitive.type != cgltf_primitive_type_triangles) {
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

            for (cgltf_size k = 0; k < primitive.attributes_count; k++) {
                const auto& attr = primitive.attributes[k];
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
            if (primitive.indices) {
                const auto* indexAccessor = primitive.indices;
                indexCount = static_cast<uint32_t>(indexAccessor->count);
                indices.resize(indexCount);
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
                meshopt_optimizeVertexCache(indices.data(), indices.data(), indexCount, vertexCount);
                meshopt_optimizeOverdraw(indices.data(), indices.data(), indexCount,
                                         reinterpret_cast<const float*>(vertices.data()), vertexCount, sizeof(Vertex),
                                         1.05f);
                std::vector<Vertex> remapped(vertices.size());
                size_t remappedVertices = meshopt_optimizeVertexFetch(remapped.data(), indices.data(), indexCount,
                                                                      vertices.data(), vertexCount, sizeof(Vertex));
                remapped.resize(remappedVertices);
                vertices = std::move(remapped);
            }

            MeshPrimitive meshPrim{};
            meshPrim.vertexBuffer = m_buffers->createVertexBuffer(vertices);
            meshPrim.materialIndex =
                primitive.material ? static_cast<uint32_t>(primitive.material - data->materials) : 0;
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

            if (!indices.empty()) {
                meshPrim.indexCount = indexCount;
                meshPrim.indexBuffer = m_buffers->createIndexBuffer(indices);
            } else {
                meshPrim.indexCount = vertexCount;
            }

            meshData.primitives.push_back(meshPrim);
        }
    }

    cgltf_free(data);
    std::println("Onora: loaded mesh from {} ({} primitives)", path, meshData.primitives.size());
    return meshData;
}

auto MeshLoader::destroyMesh(MeshData& mesh) -> void {
    if (!m_buffers) {
        return;
    }
    for (auto& prim : mesh.primitives) {
        m_buffers->destroyBuffer(prim.vertexBuffer);
        m_buffers->destroyBuffer(prim.indexBuffer);
    }
    mesh.primitives.clear();
}

auto MeshLoader::destroy() -> void {
    m_buffers = nullptr;
}
