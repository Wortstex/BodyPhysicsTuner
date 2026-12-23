#include "BodySize.h"

#ifndef BPT_TEST
#include "Frame.h"
#endif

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

        // Skyrim SE keeps skinned positions as 3 full floats, whatever the mesh's "full precision" flag says
        // (FSMP reads them the same way). Reading them as half floats gives garbage.
        Vec Position(const MeshView& a_mesh, std::uint32_t a_index)
        {
            const auto* v = a_mesh.vertices + static_cast<std::size_t>(a_index) * a_mesh.stride;
            return { Read<float>(v), Read<float>(v + 4), Read<float>(v + 8) };
        }
    }

    int SideOf(std::string_view a_boneName)
    {
        std::string name = " ";
        for (unsigned char c : a_boneName) {
            name += std::isalnum(c) ? static_cast<char>(std::tolower(c)) : ' ';
        }
        name += ' ';
        if (name.find(" l ") != std::string::npos || name.find("left") != std::string::npos) return 1;
        if (name.find(" r ") != std::string::npos || name.find("right") != std::string::npos) return 2;
        return 0;
    }

    Sizes MeasureView(const MeshView& a_mesh)
    {
        Sizes result{};
        if (!a_mesh.vertices || a_mesh.stride < a_mesh.skinOffset + 12 || a_mesh.stride < 12 || a_mesh.vertexCount == 0) {
            return result;
        }
        constexpr int   kGroups = kPartCount * 3;
        constexpr float kEdge = 0.15f;  // skin that belongs to a part by less than this is not counted

        // how much of every vertex belongs to every group
        std::vector<std::array<float, kGroups>> share(a_mesh.vertexCount);
        std::array<bool, kGroups>               used{};
        for (std::uint32_t v = 0; v < a_mesh.vertexCount; ++v) {
            share[v].fill(0.0f);
            const auto* s = a_mesh.vertices + static_cast<std::size_t>(v) * a_mesh.stride + a_mesh.skinOffset;
            for (int i = 0; i < 4; ++i) {
                const float weight = HalfToFloat(Read<std::uint16_t>(s + i * 2));
                const auto  bone = s[8 + i];
                if (weight > 0.0f && bone < a_mesh.boneGroup.size() && a_mesh.boneGroup[bone] >= 0) {
                    share[v][a_mesh.boneGroup[bone]] += std::min(weight, 1.0f);
                    used[a_mesh.boneGroup[bone]] = true;
                }
            }
        }

        for (int g = 0; g < kGroups; ++g) {
            if (!used[g]) {
                continue;
            }
            std::vector<std::array<std::uint16_t, 3>> skin;
            std::unordered_map<std::uint32_t, int>    edges;  // open edges: used by exactly one triangle
            auto key = [](std::uint16_t a, std::uint16_t b) { return static_cast<std::uint32_t>(std::min(a, b)) << 16 | std::max(a, b); };
            for (const auto& block : a_mesh.triangles) {
                for (std::uint32_t t = 0; block.list && t < block.count; ++t) {
                    const std::array<std::uint16_t, 3> tri{ block.list[t * 3], block.list[t * 3 + 1], block.list[t * 3 + 2] };
                    if (tri[0] >= a_mesh.vertexCount || tri[1] >= a_mesh.vertexCount || tri[2] >= a_mesh.vertexCount) {
                        continue;
                    }
                    if ((share[tri[0]][g] + share[tri[1]][g] + share[tri[2]][g]) / 3.0f < kEdge) {
                        continue;
                    }
                    skin.push_back(tri);
                    ++edges[key(tri[0], tri[1])];
                    ++edges[key(tri[1], tri[2])];
                    ++edges[key(tri[2], tri[0])];
                }
            }
            // the middle of the bulge's edge = the plane it sits on
            Vec    base, baseAll;
            double length = 0.0, lengthAll = 0.0;
            for (const auto& [edge, count] : edges) {
                if (count != 1) {
                    continue;
                }
                const Vec    a = Position(a_mesh, edge >> 16), b = Position(a_mesh, edge & 0xFFFF);
                const Vec    d = a - b;
                const double l = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
                // the two sides of a texture seam share a place but not a vertex: both appear once. They are inside the
                // bulge, so only count edges where the skin really starts to belong to the body instead
                baseAll = baseAll + (a + b) * (0.5 * l);
                lengthAll += l;
                const float  mine = (share[edge >> 16][g] + share[edge & 0xFFFF][g]) * 0.5f;
                if (mine > 0.6f) {
                    continue;
                }
                base = base + (a + b) * (0.5 * l);
                length += l;
            }
            if (length > 0.0) {
                base = base * (1.0 / length);
            } else if (lengthAll > 0.0) {
                base = baseAll * (1.0 / lengthAll);
            }  // else a closed mesh: any point works
            double volume = 0.0;
            for (const auto& tri : skin) {
                volume += Det(Position(a_mesh, tri[0]) - base, Position(a_mesh, tri[1]) - base, Position(a_mesh, tri[2]) - base) / 6.0;
            }
            volume = std::abs(volume) * kMlPerUnit3;
            if (std::isfinite(volume) && volume < 200000.0) {  // more than 200 litres is not a body part
                result[g / 3] += volume;
            }
        }
        return result;
    }

    Scale ComputeScale(const Sizes& a_measured, const Sizes& a_normal, const SizeTune& a_tune)
    {
        Scale scale;
        for (int p = 0; p < kPartCount; ++p) {
            float ratio = 1.0f;
            // a few millilitres only means the bone barely holds any skin: not a size
            if (a_measured[p] > 50.0 && a_normal[p] > 50.0) {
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
            if (!a_out.desc.Flag(RE::BSGraphics::Vertex::VF_SKINNED) || !a_out.desc.Flag(RE::BSGraphics::Vertex::VF_VERTEX)) {
                return false;
            }
            a_out.vertices = first.buffData->rawVertexData;
            a_out.vertexCount = a_out.partitions->vertexCount;
            a_out.boneCount = a_out.skinData->GetBoneCount();
            return a_out.desc.Stride() >= a_out.desc.Offset(RE::BSGraphics::Vertex::VA_SKINNING) + 12 && a_out.desc.Stride() >= 16;
        }

        // moving bones of the file -> group (part * 3 + side)
        std::unordered_map<std::string, int> GroupOfBones(const PhysicsXml::File& a_file)
        {
            std::unordered_map<std::string, int> out;
            for (const auto& bone : a_file.bones) {
                if (bone.dynamic) {
                    out[Lower(bone.name)] = static_cast<int>(bone.part) * 3 + SideOf(bone.name);
                }
            }
            return out;
        }

        // the 3D of the item that carries the physics file (hidden collision meshes live there)
        RE::NiAVObject* ItemModel(RE::Actor* a_actor, RE::FormID a_addon)
        {
            const auto& biped = a_actor->GetBiped(false);
            if (biped && a_addon) {
                for (auto& object : biped->objects) {
                    if (object.addon && object.addon->GetFormID() == a_addon && object.partClone) {
                        return object.partClone.get();
                    }
                }
            }
            return nullptr;
        }

        // How likely a mesh is the skin you see: visible first, then painted with the skin shader, then not a
        // helper mesh inside the physics item.
        int SkinScore(RE::BSGeometry* a_geometry, RE::NiAVObject* a_root, RE::NiAVObject* a_item)
        {
            bool visible = true;
            bool inItem = false;
            for (RE::NiAVObject* at = a_geometry; at; at = at->parent) {
                visible = visible && !at->GetAppCulled();
                inItem |= at == a_item;
                if (at == a_root) {
                    break;
                }
            }
            bool  skin = false;
            auto* shader = a_geometry->GetGeometryRuntimeData().shaderProperty.get();
            if (!shader) {
                visible = false;  // nothing to draw it with: an invisible collision mesh
            } else if (shader->material) {
                skin = shader->material->GetFeature() == RE::BSShaderMaterial::Feature::kFaceGenRGBTint;
            }
            return (visible ? 4 : 0) + (skin ? 2 : 0) + (inItem ? 0 : 1);
        }

        struct Candidate
        {
            SkinView                    view;
            int                         score = 0;
            std::array<int, kPartCount> bones{};  // moving bones of each part in this mesh
        };

        std::vector<Candidate> FindSkins(RE::Actor* a_actor, const std::unordered_map<std::string, int>& a_groups, RE::FormID a_addon)
        {
            std::vector<Candidate> out;
            auto*                  root = a_actor->Get3D(false);
            auto*                  item = ItemModel(a_actor, a_addon);
            if (!root) {
                return out;
            }
            RE::BSVisit::TraverseScenegraphGeometries(root, [&](RE::BSGeometry* a_geometry) {
                Candidate c;
                if (Open(a_geometry, c.view)) {
                    bool any = false;
                    for (std::uint32_t b = 0; b < c.view.boneCount; ++b) {
                        if (auto* bone = c.view.skin->bones[b]) {
                            if (auto it = a_groups.find(Lower(bone->name.c_str())); it != a_groups.end()) {
                                ++c.bones[it->second / 3];
                                any = true;
                            }
                        }
                    }
                    if (any) {
                        c.score = SkinScore(a_geometry, root, item);
                        out.push_back(c);
                    }
                }
                return RE::BSVisit::BSVisitControl::kContinue;
            });
            return out;
        }

        const Candidate* BestFor(const std::vector<Candidate>& a_skins, int a_part)
        {
            const Candidate* best = nullptr;
            for (const auto& c : a_skins) {
                if (c.bones[a_part] == 0) {
                    continue;
                }
                if (!best || std::tuple(c.score, c.bones[a_part], c.view.vertexCount) > std::tuple(best->score, best->bones[a_part], best->view.vertexCount)) {
                    best = &c;
                }
            }
            return best;
        }

        RE::NiPoint3 RawPosition(const SkinView& a_view, std::uint32_t a_index)
        {
            const auto* v = a_view.vertices + static_cast<std::size_t>(a_index) * a_view.desc.Stride();
            return { Read<float>(v), Read<float>(v + 4), Read<float>(v + 8) };
        }

        // The skin of one part, worked out once and then only moved with the bones each frame
        struct HighlightCache
        {
            struct Point
            {
                std::uint32_t                vertex = 0;
                std::array<std::uint8_t, 4>  bone{};
                std::array<float, 4>         weight{};
                float                        mine = 0.0f;
            };
            RE::NiPointer<RE::BSGeometry>             geometry;  // keeps the mesh alive while we use it
            const void*                               vertices = nullptr;
            const void*                               skin = nullptr;
            std::shared_ptr<const PhysicsXml::File>   file;
            int                                       part = -1;
            RE::FormID                                actor = 0;
            std::vector<Point>                        points;
            std::vector<std::array<std::uint16_t, 3>> triangles;
            std::vector<char>                         boneIsMine;
            bool                                      inverted = false;  // triangles go around the other way
            std::chrono::steady_clock::time_point     checked{};
        };
        // never destroyed on purpose: releasing a mesh while the game shuts down could crash on exit
        HighlightCache& g_cache = *new HighlightCache;

        void BuildCache(const SkinView& a_view, const std::unordered_map<std::string, int>& a_groups, int a_part)
        {
            constexpr std::size_t kMaxTriangles = 9000;
            g_cache.points.clear();
            g_cache.triangles.clear();
            g_cache.boneIsMine.assign(a_view.boneCount, 0);
            for (std::uint32_t b = 0; b < a_view.boneCount; ++b) {
                if (auto* bone = a_view.skin->bones[b]) {
                    auto it = a_groups.find(Lower(bone->name.c_str()));
                    g_cache.boneIsMine[b] = it != a_groups.end() && it->second / 3 == a_part;
                }
            }
            std::vector<int> slot(a_view.vertexCount, -1);
            const auto       skinOffset = a_view.desc.Offset(RE::BSGraphics::Vertex::VA_SKINNING);
            for (std::uint32_t v = 0; v < a_view.vertexCount && g_cache.points.size() < 0xFFF0; ++v) {
                const auto* s = a_view.vertices + static_cast<std::size_t>(v) * a_view.desc.Stride() + skinOffset;
                HighlightCache::Point p;
                p.vertex = v;
                float total = 0.0f;
                for (int i = 0; i < 4; ++i) {
                    const float weight = HalfToFloat(Read<std::uint16_t>(s + i * 2));
                    const auto  bone = s[8 + i];  // counts through the whole mesh's bone list (same as FSMP)
                    if (weight > 0.0f && bone < a_view.boneCount && a_view.skin->bones[bone]) {
                        p.bone[i] = bone;
                        p.weight[i] = std::min(weight, 1.0f);
                        total += p.weight[i];
                        p.mine += g_cache.boneIsMine[bone] ? p.weight[i] : 0.0f;
                    }
                }
                if (total <= 0.0f || p.mine / total < 0.1f) {
                    continue;
                }
                for (auto& w : p.weight) {
                    w /= total;
                }
                p.mine = std::min(p.mine / total, 1.0f);
                slot[v] = static_cast<int>(g_cache.points.size());
                g_cache.points.push_back(p);
            }
            for (std::uint32_t i = 0; i < a_view.partitions->numPartitions; ++i) {
                const auto& partition = a_view.partitions->partitions[i];
                for (std::uint32_t t = 0; partition.triList && t < partition.triangles; ++t) {
                    const auto a = partition.triList[t * 3], b = partition.triList[t * 3 + 1], c = partition.triList[t * 3 + 2];
                    if (a < slot.size() && b < slot.size() && c < slot.size() && slot[a] >= 0 && slot[b] >= 0 && slot[c] >= 0 && g_cache.triangles.size() < kMaxTriangles) {
                        g_cache.triangles.push_back({ static_cast<std::uint16_t>(slot[a]), static_cast<std::uint16_t>(slot[b]), static_cast<std::uint16_t>(slot[c]) });
                    }
                }
            }
            // Which side is out? The whole mesh is a (nearly) closed body, so its enclosed volume is positive if the triangles
            // go around the usual way. (Asking a single part doesn't work: butt and legs aren't one bulge.)
            Vec                middle;
            const std::uint32_t step = std::max<std::uint32_t>(1, a_view.vertexCount / 500);
            int                counted = 0;
            for (std::uint32_t v = 0; v < a_view.vertexCount; v += step, ++counted) {
                const auto at = RawPosition(a_view, v);
                middle = middle + Vec{ at.x, at.y, at.z };
            }
            middle = middle * (1.0 / std::max(counted, 1));
            double volume = 0.0;
            for (std::uint32_t i = 0; i < a_view.partitions->numPartitions; ++i) {
                const auto& partition = a_view.partitions->partitions[i];
                for (std::uint32_t t = 0; partition.triList && t < partition.triangles; ++t) {
                    Vec  corner[3];
                    bool fine = true;
                    for (int c = 0; c < 3; ++c) {
                        const std::uint32_t v = partition.triList[t * 3 + c];
                        fine = fine && v < a_view.vertexCount;
                        if (fine) {
                            const auto at = RawPosition(a_view, v);
                            corner[c] = Vec{ at.x, at.y, at.z } - middle;
                        }
                    }
                    if (fine) {
                        volume += Det(corner[0], corner[1], corner[2]);
                    }
                }
            }
            g_cache.inverted = volume < 0.0;
            logger::info("Show on my body: {} on mesh {}: {} points, {} triangles{}", PartName(static_cast<Part>(a_part)), a_view.geometry->name.c_str(),
                g_cache.points.size(), g_cache.triangles.size(), g_cache.inverted ? ", turned around" : "");
        }
    }

    Sizes Measure(RE::Actor* a_actor, const PhysicsXml::File& a_file, RE::FormID a_addon)
    {
        Sizes best{};
        if (!a_actor || !a_actor->Get3D(false)) {
            return best;
        }
        const auto groups = GroupOfBones(a_file);
        const auto skins = FindSkins(a_actor, groups, a_addon);
        std::unordered_map<const Candidate*, Sizes> done;
        for (int p = 0; p < kPartCount; ++p) {
            const auto* c = BestFor(skins, p);
            if (!c || static_cast<Part>(p) == Part::Other) {
                continue;
            }
            auto it = done.find(c);
            if (it == done.end()) {
                MeshView view;
                view.vertices = c->view.vertices;
                view.vertexCount = c->view.vertexCount;
                view.stride = c->view.desc.Stride();
                view.skinOffset = c->view.desc.Offset(RE::BSGraphics::Vertex::VA_SKINNING);
                view.boneGroup.assign(c->view.boneCount, -1);
                for (std::uint32_t b = 0; b < c->view.boneCount; ++b) {
                    if (auto* bone = c->view.skin->bones[b]) {
                        if (auto g = groups.find(Lower(bone->name.c_str())); g != groups.end()) {
                            view.boneGroup[b] = g->second;
                        }
                    }
                }
                for (std::uint32_t i = 0; i < c->view.partitions->numPartitions; ++i) {
                    const auto& partition = c->view.partitions->partitions[i];
                    view.triangles.push_back({ partition.triList, partition.triangles });
                }
                Sizes sizes{};
                if (!SafeMeasure(&view, &sizes)) {
                    logger::warn("Couldn't read mesh {} for size", c->view.geometry->name.c_str());
                    sizes = {};
                }
                it = done.emplace(c, sizes).first;
            }
            best[p] = it->second[p];
        }
        return best;
    }

    std::vector<Axis3> SagDirections(RE::Actor* a_actor, const PhysicsXml::File& a_file)
    {
        std::vector<Axis3> out;
        auto*              root = a_actor ? a_actor->Get3D(false) : nullptr;
        if (!root || a_actor->IsInRagdollState()) {
            return out;
        }
        if (auto* state = a_actor->AsActorState(); state && state->GetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal) {
            return out;
        }
        for (std::size_t i = 0; i < a_file.springs.size(); ++i) {
            const auto& spring = a_file.springs[i];
            const auto  frame = PhysicsXml::FrameOf(a_file, i);
            // the still bone (skeleton side) gives the direction; the moving one may be swinging right now
            auto* node = root->GetObjectByName(frame.movingIsA ? spring.bodyB : spring.bodyA);
            if (!node) {
                node = root->GetObjectByName(frame.movingIsA ? spring.bodyA : spring.bodyB);
            }
            if (!node) {
                out.push_back(kZero3);  // unknown: the generator uses its own guess
                continue;
            }
            const auto& r = node->world.rotate;
            // world down (0, 0, -1) seen from the bone = minus the third row of its rotation
            const float down[3] = { -r.entry[2][0], -r.entry[2][1], -r.entry[2][2] };
            const float x = frame.quat[0], y = frame.quat[1], z = frame.quat[2], w = frame.quat[3];
            const float axis[3][3] = {
                { 1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w) },
                { 2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w) },
                { 2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y) },
            };
            Axis3 sag{ 0, 0, 0 };
            for (int a = 0; a < 3; ++a) {
                sag[a] = frame.Sign() * (axis[a][0] * down[0] + axis[a][1] * down[1] + axis[a][2] * down[2]);
            }
            out.push_back(sag);
        }
        return out;
    }

    std::vector<Axis3> BreastArms(RE::Actor* a_actor, const PhysicsXml::File& a_file)
    {
        std::vector<Axis3> out(a_file.springs.size(), kZero3);
        auto*              root = a_actor ? a_actor->Get3D(false) : nullptr;
        if (!root || !PhysicsXml::HasSimpleBreasts(a_file)) {
            return out;
        }
        for (std::size_t i = 0; i < a_file.springs.size(); ++i) {
            if (!PhysicsXml::HoldsBreast(a_file, i)) {
                continue;
            }
            const auto& spring = a_file.springs[i];
            const auto  frame = PhysicsXml::FrameOf(a_file, i);
            auto*       moving = root->GetObjectByName(frame.movingIsA ? spring.bodyA : spring.bodyB);
            auto*       still = root->GetObjectByName(frame.movingIsA ? spring.bodyB : spring.bodyA);
            if (!moving || !still || moving->parent != still) {
                continue;
            }
            const auto  rest = Frame::RestLocal(moving);
            const float x = frame.quat[0], y = frame.quat[1], z = frame.quat[2], w = frame.quat[3];
            const auto& t = rest.translate;
            out[i] = Axis3{
                (1 - 2 * (y * y + z * z)) * t.x + 2 * (x * y + z * w) * t.y + 2 * (x * z - y * w) * t.z,
                2 * (x * y - z * w) * t.x + (1 - 2 * (x * x + z * z)) * t.y + 2 * (y * z + x * w) * t.z,
                2 * (x * z + y * w) * t.x + 2 * (y * z - x * w) * t.y + (1 - 2 * (x * x + y * y)) * t.z,
            };
            const float length = std::sqrt(out[i].x * out[i].x + out[i].y * out[i].y + out[i].z * out[i].z);
            if (!(length > 0.5f && length < 20.0f)) {
                out[i] = kZero3;
            }
        }
        return out;
    }

    std::vector<std::string> HelperBones(RE::Actor* a_actor, const PhysicsXml::File& a_file, std::string* a_why)
    {
        std::vector<std::string> out(a_file.springs.size());
        auto  why = [&](std::string a_text) { if (a_why) *a_why = std::move(a_text); };
        auto* root = a_actor ? a_actor->Get3D(false) : nullptr;
        if (!root) {
            why("your character isn't loaded");
            return out;
        }
        if (!PhysicsXml::HasSimpleBreasts(a_file)) {
            why("this body isn't built like 3BA");
            return out;
        }
        // bones that any mesh on the character is attached to (clothing made for older bodies could use one)
        std::unordered_set<std::string> used;
        RE::BSVisit::TraverseScenegraphGeometries(root, [&](RE::BSGeometry* a_geometry) {
            SkinView view;
            if (Open(a_geometry, view)) {
                for (std::uint32_t b = 0; b < view.boneCount; ++b) {
                    if (auto* bone = view.skin->bones[b]) {
                        used.insert(Lower(bone->name.c_str()));
                    }
                }
            }
            return RE::BSVisit::BSVisitControl::kContinue;
        });
        int found = 0;
        why("no spare bone in the skeleton (XP32 / XPMSSE has one)");
        for (std::size_t i = 0; i < a_file.springs.size(); ++i) {
            if (!PhysicsXml::HoldsBreast(a_file, i)) {
                continue;
            }
            const auto& spring = a_file.springs[i];
            const auto  frame = PhysicsXml::FrameOf(a_file, i);
            const auto& movingName = frame.movingIsA ? spring.bodyA : spring.bodyB;
            const auto& stillName = frame.movingIsA ? spring.bodyB : spring.bodyA;
            const int   side = SideOf(movingName);
            if (side == 0) {
                continue;
            }
            const std::string name = side == 1 ? "NPC L ScaleBreast" : "NPC R ScaleBreast";
            auto*             object = root->GetObjectByName(name);
            auto*             node = object ? object->AsNode() : nullptr;
            auto*             moving = root->GetObjectByName(movingName);
            auto*             still = root->GetObjectByName(stillName);
            if (!node || !moving || !still) {
                continue;
            }
            // it must be an empty end of the skeleton that nothing else uses
            bool empty = true;
            for (auto& child : node->GetChildren()) {
                empty = empty && !child;
            }
            const bool inFile = std::ranges::any_of(a_file.bones, [&](const PhysicsXml::Bone& b) { return Lower(b.name) == Lower(name); });
            if (!empty || inFile || used.contains(Lower(name))) {
                why("the spare bone is used by something else (clothing or another mod)");
                continue;
            }
            // the breast bone must point the same way as the bone it hangs on (within about 15 degrees)
            float same = 0.0f;
            for (int r = 0; r < 3; ++r) {
                for (int c = 0; c < 3; ++c) {
                    same += moving->world.rotate.entry[r][c] * still->world.rotate.entry[r][c];
                }
            }
            if ((same - 1.0f) * 0.5f < 0.966f) {
                why("the breast bones of this skeleton point in different directions");
                continue;
            }
            out[i] = name;
            ++found;
        }
        if (found > 0) {
            why("");
        }
        return out;
    }

    Highlight HighlightPart(RE::Actor* a_actor, const std::shared_ptr<const PhysicsXml::File>& a_file, int a_part, RE::FormID a_addon)
    {
        Highlight out;
        if (!a_actor || !a_actor->Get3D(false) || !a_file || a_part < 0 || a_part >= kPartCount) {
            g_cache = {};
            return out;
        }
        // look for the right mesh twice a second (clothes, RaceMenu rebuilds); move the points every frame
        const auto now = std::chrono::steady_clock::now();
        if (!g_cache.geometry || g_cache.file != a_file || g_cache.part != a_part || g_cache.actor != a_actor->GetFormID() ||
            now - g_cache.checked > std::chrono::milliseconds(500)) {
            const auto  groups = GroupOfBones(*a_file);
            const auto  skins = FindSkins(a_actor, groups, a_addon);
            const auto* best = BestFor(skins, a_part);
            if (!best) {
                g_cache = {};
                return out;
            }
            const bool same = g_cache.geometry.get() == best->view.geometry && g_cache.vertices == best->view.vertices && g_cache.skin == best->view.skin &&
                              g_cache.file == a_file && g_cache.part == a_part;
            if (!same) {
                g_cache.geometry.reset(best->view.geometry);
                g_cache.vertices = best->view.vertices;
                g_cache.skin = best->view.skin;
                g_cache.file = a_file;
                g_cache.part = a_part;
                g_cache.actor = a_actor->GetFormID();
                BuildCache(best->view, groups, a_part);
            }
            g_cache.checked = now;
        }

        SkinView view;
        if (!Open(g_cache.geometry.get(), view) || view.vertices != g_cache.vertices || view.skin != g_cache.skin || view.boneCount != g_cache.boneIsMine.size()) {
            g_cache = {};
            return out;
        }
        out.mesh = view.geometry->name.c_str();

        // skin each point: world = sum of weight * (bone world * skin-to-bone) * point
        std::vector<RE::NiTransform>                         transform(view.boneCount);
        std::vector<char>                                    ready(view.boneCount, 0);
        std::vector<std::pair<RE::NiPoint3, float>>          centers(view.boneCount);
        out.points.reserve(g_cache.points.size());
        out.weights.reserve(g_cache.points.size());
        for (const auto& p : g_cache.points) {
            const auto   local = RawPosition(view, p.vertex);
            RE::NiPoint3 world{};
            for (int i = 0; i < 4; ++i) {
                const auto b = p.bone[i];
                if (p.weight[i] <= 0.0f || !view.skin->bones[b]) {
                    continue;
                }
                if (!ready[b]) {
                    transform[b] = view.skin->bones[b]->world * view.skinData->GetBoneDataSkinToBone(b);
                    ready[b] = 1;
                }
                world += transform[b] * local * p.weight[i];
            }
            for (int i = 0; i < 4; ++i) {
                if (p.weight[i] > 0.0f && g_cache.boneIsMine[p.bone[i]]) {
                    centers[p.bone[i]].first += world * p.weight[i];
                    centers[p.bone[i]].second += p.weight[i];
                }
            }
            out.points.push_back(world);
            out.weights.push_back(p.mine);
        }
        out.triangles = g_cache.triangles;
        out.inverted = g_cache.inverted;
        for (std::uint32_t b = 0; b < view.boneCount; ++b) {
            if (centers[b].second > 0.0f && view.skin->bones[b]) {
                out.boneCenters.emplace_back(view.skin->bones[b]->name.c_str(), centers[b].first / centers[b].second);
            }
        }
        return out;
    }

    std::vector<ShapeReport> InspectShapes(RE::Actor* a_actor, const PhysicsXml::File& a_file, const std::vector<std::string>& a_extraMeshes, RE::FormID a_addon)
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
        std::unordered_map<std::string, int> partOfBone;
        for (const auto& [name, group] : GroupOfBones(a_file)) {
            partOfBone[name] = group / 3;
        }

        auto visit = [&](RE::NiAVObject* a_root, bool a_item) {
            RE::BSVisit::TraverseScenegraphGeometries(a_root, [&](RE::BSGeometry* a_geometry) {
                const auto name = Lower(a_geometry->name.c_str());
                for (auto& report : reports) {
                    if (Lower(report.name) != name) {
                        continue;
                    }
                    if (a_item) {
                        report.inItem = true;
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
                                const std::string boneName = bone->name.c_str();
                                if (std::ranges::find(report.movingBones, boneName) == report.movingBones.end()) {
                                    report.movingBones.push_back(boneName);
                                }
                            }
                        }
                    }
                }
                return RE::BSVisit::BSVisitControl::kContinue;
            });
        };
        visit(root, false);

        // FSMP only looks inside the physics item's own 3D: check that too
        if (a_addon) {
            const auto& biped = a_actor->GetBiped(false);
            if (biped) {
                for (auto& object : biped->objects) {
                    if (object.addon && object.addon->GetFormID() == a_addon && object.partClone) {
                        visit(object.partClone.get(), true);
                        for (auto& report : reports) {
                            report.itemChecked = true;
                        }
                    }
                }
            }
        }
        return reports;
    }
#endif
}
