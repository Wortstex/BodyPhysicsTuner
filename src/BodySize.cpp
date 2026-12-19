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
#endif
}
