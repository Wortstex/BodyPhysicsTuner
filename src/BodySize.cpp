#include "BodySize.h"

namespace BodySize
{
    namespace
    {
        struct Vec
        {
            double x = 0, y = 0, z = 0;
        };

        Vec    operator-(Vec a, Vec b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
        Vec    operator+(Vec a, Vec b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
        Vec    operator*(Vec a, double s) { return { a.x * s, a.y * s, a.z * s }; }
        double Det(Vec a, Vec b, Vec c)
        {
            return a.x * (b.y * c.z - b.z * c.y) - a.y * (b.x * c.z - b.z * c.x) + a.z * (b.x * c.y - b.y * c.x);
        }

        float HalfToFloat(std::uint16_t a_half)
        {
            const std::uint32_t sign = (a_half >> 15) & 1;
            const std::uint32_t exponent = (a_half >> 10) & 0x1F;
            const std::uint32_t mantissa = a_half & 0x3FF;
            float               value = 0.0f;
            if (exponent == 0) {
                value = std::ldexp(static_cast<float>(mantissa), -24);
            } else if (exponent == 31) {
                value = 0.0f;  // inf / NaN: treat as nothing
            } else {
                value = std::ldexp(static_cast<float>(mantissa | 0x400), static_cast<int>(exponent) - 25);
            }
            return sign ? -value : value;
        }

        template <class T>
        T Read(const std::uint8_t* a_at)
        {
            T value;
            std::memcpy(&value, a_at, sizeof(T));
            return value;
        }

        Vec Position(const MeshView& a_mesh, std::uint32_t a_index)
        {
            const auto* v = a_mesh.vertices + static_cast<std::size_t>(a_index) * a_mesh.stride + a_mesh.posOffset;
            if (a_mesh.fullPrecision) {
                return { Read<float>(v), Read<float>(v + 4), Read<float>(v + 8) };
            }
            return { HalfToFloat(Read<std::uint16_t>(v)), HalfToFloat(Read<std::uint16_t>(v + 2)), HalfToFloat(Read<std::uint16_t>(v + 4)) };
        }

        // how much of this vertex belongs to each part (0..1)
        void PartWeights(const MeshView& a_mesh, const MeshView::Partition& a_part, std::uint32_t a_index, std::array<float, kPartCount>& a_out)
        {
            a_out.fill(0.0f);
            const auto* s = a_mesh.vertices + static_cast<std::size_t>(a_index) * a_mesh.stride + a_mesh.skinOffset;
            for (int i = 0; i < 4; ++i) {
                const float weight = HalfToFloat(Read<std::uint16_t>(s + i * 2));
                const auto  bone = s[8 + i];
                if (weight <= 0.0f || bone >= a_part.boneToPart.size()) {
                    continue;
                }
                const int part = a_part.boneToPart[bone];
                if (part >= 0 && part < kPartCount) {
                    a_out[part] += std::min(weight, 1.0f);
                }
            }
        }

        template <class F>
        void ForEachTriangle(const MeshView& a_mesh, F&& a_func)
        {
            std::array<float, kPartCount> w0{}, w1{}, w2{};
            for (const auto& partition : a_mesh.partitions) {
                for (std::uint32_t t = 0; t < partition.triangleCount; ++t) {
                    const auto i0 = partition.triangles[t * 3];
                    const auto i1 = partition.triangles[t * 3 + 1];
                    const auto i2 = partition.triangles[t * 3 + 2];
                    if (i0 >= a_mesh.vertexCount || i1 >= a_mesh.vertexCount || i2 >= a_mesh.vertexCount) {
                        continue;
                    }
                    PartWeights(a_mesh, partition, i0, w0);
                    PartWeights(a_mesh, partition, i1, w1);
                    PartWeights(a_mesh, partition, i2, w2);
                    const Vec p0 = Position(a_mesh, i0);
                    const Vec p1 = Position(a_mesh, i1);
                    const Vec p2 = Position(a_mesh, i2);
                    for (int p = 0; p < kPartCount; ++p) {
                        const double w = (w0[p] + w1[p] + w2[p]) / 3.0;
                        if (w > 0.05) {
                            a_func(p, w, p0, p1, p2);
                        }
                    }
                }
            }
        }
    }

    Sizes MeasureView(const MeshView& a_mesh)
    {
        Sizes result{};
        if (!a_mesh.vertices || a_mesh.stride == 0 || a_mesh.vertexCount == 0) {
            return result;
        }

        // 1) the weighted center of each part
        std::array<Vec, kPartCount>    center{};
        std::array<double, kPartCount> total{};
        ForEachTriangle(a_mesh, [&](int p, double w, Vec a, Vec b, Vec c) {
            center[p] = center[p] + (a + b + c) * (w / 3.0);
            total[p] += w;
        });
        for (int p = 0; p < kPartCount; ++p) {
            if (total[p] > 0.0) {
                center[p] = center[p] * (1.0 / total[p]);
            }
        }

        // 2) the volume the part's surface encloses around that center
        ForEachTriangle(a_mesh, [&](int p, double w, Vec a, Vec b, Vec c) {
            result[p] += w * std::abs(Det(a - center[p], b - center[p], c - center[p])) / 6.0;
        });
        return result;
    }

    Scale ComputeScale(const Sizes& a_measured, const Sizes& a_normal, const SizeTune& a_tune)
    {
        Scale scale;
        for (int p = 0; p < kPartCount; ++p) {
            float ratio = 1.0f;
            if (a_measured[p] > 0.0 && a_normal[p] > 0.0) {
                ratio = static_cast<float>(std::clamp(a_measured[p] / a_normal[p], 0.1, 10.0));
            }
            scale.ratio[p] = ratio;
            if (a_tune.enabled) {
                // mass follows volume; movement room follows length (volume^1/3)
                scale.mass[p] = std::pow(ratio, a_tune.effect);
                scale.room[p] = std::pow(ratio, a_tune.effect / 3.0f);
            } else {
                scale.mass[p] = 1.0f;
                scale.room[p] = 1.0f;
            }
        }
        return scale;
    }

#ifndef BPT_TEST
    namespace
    {
        struct Desc
        {
            std::uint64_t raw = 0;
            std::uint32_t Offset(RE::BSGraphics::Vertex::Attribute a) const { return static_cast<std::uint32_t>((raw >> (4 * static_cast<std::uint8_t>(a) + 2)) & 0x3C); }
            bool          Flag(std::uint16_t f) const { return ((raw >> 44) & f) != 0; }
            std::uint32_t Stride() const { return static_cast<std::uint32_t>(raw & 0xF) * 4; }
        };

        // Reading the mesh touches engine memory. If anything is off, give up quietly instead of crashing.
        bool SafeMeasure(const MeshView* a_view, Sizes* a_out)
        {
#ifdef _MSC_VER
            __try {
                *a_out = MeasureView(*a_view);
                return true;
            } __except (1) {
                return false;
            }
#else
            *a_out = MeasureView(*a_view);
            return true;
#endif
        }

        std::string Lower(std::string a_text)
        {
            std::ranges::transform(a_text, a_text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return a_text;
        }
    }

    Sizes Measure(RE::Actor* a_actor, const PhysicsXml::File& a_file)
    {
        Sizes best{};
        auto* root = a_actor ? a_actor->Get3D(false) : nullptr;
        if (!root) {
            return best;
        }

        std::unordered_map<std::string, int> partOfBone;
        for (const auto& bone : a_file.bones) {
            if (bone.dynamic && bone.part != Part::Other) {
                partOfBone[Lower(bone.name)] = static_cast<int>(bone.part);
            }
        }
        std::set<std::string> shapeNames;  // meshes the physics file itself names (the body)
        for (const auto& shape : a_file.shapes) {
            shapeNames.insert(Lower(shape.name));
        }

        Sizes namedTotal{};
        bool  foundNamed = false;
        Sizes largest{};

        RE::BSVisit::TraverseScenegraphGeometries(root, [&](RE::BSGeometry* a_geometry) {
            auto& data = a_geometry->GetGeometryRuntimeData();
            auto* skin = data.skinInstance.get();
            auto* partitionData = skin ? skin->skinPartition.get() : nullptr;
            auto* skinData = skin ? skin->skinData.get() : nullptr;
            if (!partitionData || !skinData || !skin->bones || partitionData->numPartitions == 0) {
                return RE::BSVisit::BSVisitControl::kContinue;
            }
            const auto boneCount = skinData->GetBoneCount();
            auto&      first = partitionData->partitions[0];
            if (!first.buffData || !first.buffData->rawVertexData) {
                return RE::BSVisit::BSVisitControl::kContinue;
            }

            Desc desc;
            std::memcpy(&desc.raw, &first.vertexDesc, sizeof(desc.raw));
            if (!desc.Flag(RE::BSGraphics::Vertex::VF_SKINNED) || desc.Stride() == 0) {
                return RE::BSVisit::BSVisitControl::kContinue;
            }

            MeshView view;
            view.vertices = first.buffData->rawVertexData;
            view.vertexCount = partitionData->vertexCount;
            view.stride = desc.Stride();
            view.posOffset = desc.Offset(RE::BSGraphics::Vertex::VA_POSITION);
            view.skinOffset = desc.Offset(RE::BSGraphics::Vertex::VA_SKINNING);
            view.fullPrecision = desc.Flag(RE::BSGraphics::Vertex::VF_FULLPREC);

            bool anyPart = false;
            for (std::uint32_t i = 0; i < partitionData->numPartitions; ++i) {
                auto&                partition = partitionData->partitions[i];
                MeshView::Partition  out;
                out.triangles = partition.triList;
                out.triangleCount = partition.triangles;
                out.boneToPart.assign(partition.numBones, -1);
                for (std::uint16_t b = 0; b < partition.numBones && partition.bones; ++b) {
                    const auto global = partition.bones[b];
                    if (global >= boneCount || !skin->bones[global]) {
                        continue;
                    }
                    auto it = partOfBone.find(Lower(skin->bones[global]->name.c_str()));
                    if (it != partOfBone.end()) {
                        out.boneToPart[b] = it->second;
                        anyPart = true;
                    }
                }
                if (out.triangles && out.triangleCount > 0) {
                    view.partitions.push_back(std::move(out));
                }
            }
            if (!anyPart) {
                return RE::BSVisit::BSVisitControl::kContinue;
            }

            Sizes sizes{};
            if (!SafeMeasure(&view, &sizes)) {
                logger::warn("Couldn't read mesh {} for size", a_geometry->name.c_str());
                return RE::BSVisit::BSVisitControl::kContinue;
            }
            const bool named = shapeNames.contains(Lower(a_geometry->name.c_str()));
            for (int p = 0; p < kPartCount; ++p) {
                if (named) {
                    namedTotal[p] += sizes[p];
                }
                largest[p] = std::max(largest[p], sizes[p]);
            }
            foundNamed |= named;
            return RE::BSVisit::BSVisitControl::kContinue;
        });

        // the body mesh named in the physics file is the most reliable; clothing could make it look bigger
        best = foundNamed ? namedTotal : largest;
        return best;
    }

    namespace
    {
        struct SkinView
        {
            RE::BSGeometry*      geometry = nullptr;
            RE::NiSkinInstance*  skin = nullptr;
            RE::NiSkinData*      skinData = nullptr;
            RE::NiSkinPartition* partitions = nullptr;
            const std::uint8_t*  vertices = nullptr;
            std::uint32_t        vertexCount = 0;
            Desc                 desc;
            std::uint32_t        boneCount = 0;
        };

        bool Open(RE::BSGeometry* a_geometry, SkinView& a_out)
        {
            auto& data = a_geometry->GetGeometryRuntimeData();
            a_out.geometry = a_geometry;
            a_out.skin = data.skinInstance.get();
            a_out.partitions = a_out.skin ? a_out.skin->skinPartition.get() : nullptr;
            a_out.skinData = a_out.skin ? a_out.skin->skinData.get() : nullptr;
            if (!a_out.partitions || !a_out.skinData || !a_out.skin->bones || a_out.partitions->numPartitions == 0) {
                return false;
            }
            auto& first = a_out.partitions->partitions[0];
            if (!first.buffData || !first.buffData->rawVertexData) {
                return false;
            }
            std::memcpy(&a_out.desc.raw, &first.vertexDesc, sizeof(a_out.desc.raw));
            if (!a_out.desc.Flag(RE::BSGraphics::Vertex::VF_SKINNED) || a_out.desc.Stride() == 0) {
                return false;
            }
            a_out.vertices = first.buffData->rawVertexData;
            a_out.vertexCount = a_out.partitions->vertexCount;
            a_out.boneCount = a_out.skinData->GetBoneCount();
            return true;
        }

        RE::NiPoint3 RawPosition(const SkinView& a_view, std::uint32_t a_index)
        {
            const auto* v = a_view.vertices + static_cast<std::size_t>(a_index) * a_view.desc.Stride() + a_view.desc.Offset(RE::BSGraphics::Vertex::VA_POSITION);
            if (a_view.desc.Flag(RE::BSGraphics::Vertex::VF_FULLPREC)) {
                return { Read<float>(v), Read<float>(v + 4), Read<float>(v + 8) };
            }
            return { HalfToFloat(Read<std::uint16_t>(v)), HalfToFloat(Read<std::uint16_t>(v + 2)), HalfToFloat(Read<std::uint16_t>(v + 4)) };
        }

        // the 4 (global bone, weight) pairs of a vertex inside one partition
        int Influences(const SkinView& a_view, const RE::NiSkinPartition::Partition& a_part, std::uint32_t a_index,
            std::array<std::uint16_t, 4>& a_bones, std::array<float, 4>& a_weights)
        {
            const auto* s = a_view.vertices + static_cast<std::size_t>(a_index) * a_view.desc.Stride() + a_view.desc.Offset(RE::BSGraphics::Vertex::VA_SKINNING);
            int count = 0;
            for (int i = 0; i < 4; ++i) {
                const float weight = HalfToFloat(Read<std::uint16_t>(s + i * 2));
                const auto  local = s[8 + i];
                if (weight <= 0.0f || local >= a_part.numBones || !a_part.bones) {
                    continue;
                }
                const auto global = a_part.bones[local];
                if (global >= a_view.boneCount || !a_view.skin->bones[global]) {
                    continue;
                }
                a_bones[count] = global;
                a_weights[count] = std::min(weight, 1.0f);
                ++count;
            }
            return count;
        }

        std::unordered_map<std::string, int> DynamicPartBones(const PhysicsXml::File& a_file)
        {
            std::unordered_map<std::string, int> out;
            for (const auto& bone : a_file.bones) {
                if (bone.dynamic) {
                    out[Lower(bone.name)] = static_cast<int>(bone.part);
                }
            }
            return out;
        }

        std::set<std::string> ShapeNames(const PhysicsXml::File& a_file)
        {
            std::set<std::string> names;
            for (const auto& shape : a_file.shapes) {
                names.insert(Lower(shape.name));
            }
            return names;
        }

        // cached list of the vertices that belong to a part, so each frame only has to move them
        struct HighlightCache
        {
            const void*                 geometry = nullptr;
            std::uint32_t               vertexCount = 0;
            int                         part = -1;
            const PhysicsXml::File*     file = nullptr;
            std::vector<std::pair<std::uint32_t, std::uint16_t>> vertices;  // (vertex, partition)
        };
        HighlightCache g_cache;
    }

    Highlight HighlightPart(RE::Actor* a_actor, const PhysicsXml::File& a_file, int a_part, std::size_t a_maxPoints)
    {
        Highlight out;
        auto* root = a_actor ? a_actor->Get3D(false) : nullptr;
        if (!root || a_part < 0 || a_part >= kPartCount) {
            return out;
        }
        const auto partOfBone = DynamicPartBones(a_file);
        const auto shapeNames = ShapeNames(a_file);

        // the mesh to use: one named in the physics file that has this part's bones, else any that has them
        SkinView best{};
        bool     bestNamed = false;
        int      bestBones = 0;
        RE::BSVisit::TraverseScenegraphGeometries(root, [&](RE::BSGeometry* a_geometry) {
            SkinView view;
            if (!Open(a_geometry, view)) {
                return RE::BSVisit::BSVisitControl::kContinue;
            }
            int partBones = 0;
            for (std::uint32_t b = 0; b < view.boneCount; ++b) {
                if (auto* bone = view.skin->bones[b]) {
                    auto it = partOfBone.find(Lower(bone->name.c_str()));
                    partBones += (it != partOfBone.end() && it->second == a_part) ? 1 : 0;
                }
            }
            if (partBones == 0) {
                return RE::BSVisit::BSVisitControl::kContinue;
            }
            const bool named = shapeNames.contains(Lower(a_geometry->name.c_str()));
            if ((named && !bestNamed) || (named == bestNamed && partBones > bestBones)) {
                best = view;
                bestNamed = named;
                bestBones = partBones;
            }
            return RE::BSVisit::BSVisitControl::kContinue;
        });
        if (!best.geometry) {
            return out;
        }

        std::array<std::uint16_t, 4> bones{};
        std::array<float, 4>         weights{};
        auto partWeight = [&](std::uint32_t a_vertex, const RE::NiSkinPartition::Partition& a_p) {
            float total = 0.0f;
            const int n = Influences(best, a_p, a_vertex, bones, weights);
            for (int i = 0; i < n; ++i) {
                auto it = partOfBone.find(Lower(best.skin->bones[bones[i]]->name.c_str()));
                if (it != partOfBone.end() && it->second == a_part) {
                    total += weights[i];
                }
            }
            return std::min(total, 1.0f);
        };

        // (re)build the list of this part's vertices when the mesh or part changed
        if (g_cache.geometry != best.geometry || g_cache.vertexCount != best.vertexCount || g_cache.part != a_part || g_cache.file != &a_file) {
            g_cache = {};
            g_cache.geometry = best.geometry;
            g_cache.vertexCount = best.vertexCount;
            g_cache.part = a_part;
            g_cache.file = &a_file;
            std::vector<bool> seen(best.vertexCount, false);
            std::vector<std::pair<std::uint32_t, std::uint16_t>> all;
            for (std::uint16_t p = 0; p < best.partitions->numPartitions; ++p) {
                auto& partition = best.partitions->partitions[p];
                if (!partition.triList) {
                    continue;
                }
                for (std::uint32_t t = 0; t < partition.triangles * 3u; ++t) {
                    const auto v = partition.triList[t];
                    if (v >= best.vertexCount || seen[v]) {
                        continue;
                    }
                    seen[v] = true;
                    if (partWeight(v, partition) > 0.3f) {
                        all.emplace_back(v, p);
                    }
                }
            }
            const std::size_t step = std::max<std::size_t>(1, (all.size() + a_maxPoints - 1) / std::max<std::size_t>(a_maxPoints, 1));
            for (std::size_t i = 0; i < all.size(); i += step) {
                g_cache.vertices.push_back(all[i]);
            }
        }

        // skin each vertex: world = sum of weight * (bone world * skin-to-bone) * vertex
        std::unordered_map<std::uint16_t, RE::NiTransform> boneXf;
        auto transformOf = [&](std::uint16_t a_bone) -> const RE::NiTransform& {
            auto it = boneXf.find(a_bone);
            if (it == boneXf.end()) {
                it = boneXf.emplace(a_bone, best.skin->bones[a_bone]->world * best.skinData->GetBoneDataSkinToBone(a_bone)).first;
            }
            return it->second;
        };

        std::unordered_map<std::string, std::pair<RE::NiPoint3, float>> centers;
        for (const auto& [v, p] : g_cache.vertices) {
            auto&      partition = best.partitions->partitions[p];
            const int  n = Influences(best, partition, v, bones, weights);
            const auto local = RawPosition(best, v);
            RE::NiPoint3 world{};
            float        total = 0.0f;
            float        mine = 0.0f;
            for (int i = 0; i < n; ++i) {
                world += transformOf(bones[i]) * local * weights[i];
                total += weights[i];
            }
            if (total <= 0.0f) {
                continue;
            }
            world = world / total;
            for (int i = 0; i < n; ++i) {
                const auto name = std::string(best.skin->bones[bones[i]]->name.c_str());
                auto it = partOfBone.find(Lower(name));
                if (it != partOfBone.end() && it->second == a_part) {
                    mine += weights[i];
                    auto& c = centers[name];
                    c.first += world * weights[i];
                    c.second += weights[i];
                }
            }
            out.points.push_back(world);
            out.weights.push_back(std::min(mine / total, 1.0f));
        }
        for (auto& [name, c] : centers) {
            if (c.second > 0.0f) {
                out.boneCenters.emplace_back(name, c.first / c.second);
            }
        }
        return out;
    }

    std::vector<ShapeReport> InspectShapes(RE::Actor* a_actor, const PhysicsXml::File& a_file, const std::vector<std::string>& a_extraMeshes)
    {
        std::vector<ShapeReport> reports;
        for (const auto& shape : a_file.shapes) {
            reports.push_back({ shape.name });
        }
        for (const auto& mesh : a_extraMeshes) {
            reports.push_back({ mesh });
        }
        auto* root = a_actor ? a_actor->Get3D(false) : nullptr;
        if (!root) {
            return reports;
        }
        const auto partOfBone = DynamicPartBones(a_file);
        RE::BSVisit::TraverseScenegraphGeometries(root, [&](RE::BSGeometry* a_geometry) {
            const auto name = Lower(a_geometry->name.c_str());
            for (auto& report : reports) {
                if (Lower(report.name) != name) {
                    continue;
                }
                report.found = true;
                SkinView view;
                if (!Open(a_geometry, view)) {
                    continue;
                }
                report.vertices += view.vertexCount;
                for (std::uint32_t b = 0; b < view.boneCount; ++b) {
                    if (auto* bone = view.skin->bones[b]) {
                        auto it = partOfBone.find(Lower(bone->name.c_str()));
                        if (it != partOfBone.end()) {
                            report.parts[it->second] = true;
                            report.moves = true;
                        }
                    }
                }
            }
            return RE::BSVisit::BSVisitControl::kContinue;
        });
        return reports;
    }
#endif
}
