#define CGLTF_IMPLEMENTATION
#include "mesh_loader.h"

#include <cgltf.h>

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

            const float* positions = nullptr;
            const float* normals = nullptr;
            const float* uvs = nullptr;
            const float* tangents = nullptr;

            cgltf_size vertexCount = 0;

            for (cgltf_size k = 0; k < primitive.attributes_count; k++) {
                const auto& attr = primitive.attributes[k];
                const auto* accessor = attr.data;

                switch (attr.type) {
                    case cgltf_attribute_type_position:
                        positions = reinterpret_cast<const float*>(
                            static_cast<const uint8_t*>(accessor->buffer_view->buffer->data) +
                            accessor->buffer_view->offset + accessor->offset);
                        vertexCount = accessor->count;
                        break;
                    case cgltf_attribute_type_normal:
                        normals = reinterpret_cast<const float*>(
                            static_cast<const uint8_t*>(accessor->buffer_view->buffer->data) +
                            accessor->buffer_view->offset + accessor->offset);
                        break;
                    case cgltf_attribute_type_texcoord:
                        if (attr.index == 0) {
                            uvs = reinterpret_cast<const float*>(
                                static_cast<const uint8_t*>(accessor->buffer_view->buffer->data) +
                                accessor->buffer_view->offset + accessor->offset);
                        }
                        break;
                    case cgltf_attribute_type_tangent:
                        tangents = reinterpret_cast<const float*>(
                            static_cast<const uint8_t*>(accessor->buffer_view->buffer->data) +
                            accessor->buffer_view->offset + accessor->offset);
                        break;
                    default:
                        break;
                }
            }

            if (!positions || vertexCount == 0) {
                continue;
            }

            std::vector<Vertex> vertices(vertexCount);
            for (cgltf_size v = 0; v < vertexCount; v++) {
                auto& vert = vertices[v];
                vert.position = {positions[v * 3 + 0], positions[v * 3 + 1], positions[v * 3 + 2]};
                vert.normal = normals ? glm::vec3(normals[v * 3 + 0], normals[v * 3 + 1], normals[v * 3 + 2])
                                      : glm::vec3(0.0f, 1.0f, 0.0f);
                vert.uv = uvs ? glm::vec2(uvs[v * 2 + 0], uvs[v * 2 + 1]) : glm::vec2(0.0f);
                vert.tangent = tangents ? glm::vec4(tangents[v * 4 + 0], tangents[v * 4 + 1], tangents[v * 4 + 2],
                                                    tangents[v * 4 + 3])
                                        : glm::vec4(1.0f, 0.0f, 0.0f, 1.0f);
            }

            MeshPrimitive meshPrim{};
            meshPrim.vertexBuffer = m_buffers->createVertexBuffer(vertices);
            meshPrim.materialIndex =
                primitive.material ? static_cast<uint32_t>(primitive.material - data->materials) : 0;

            if (primitive.indices) {
                const auto* indexAccessor = primitive.indices;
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
