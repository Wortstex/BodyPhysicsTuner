#include "Overlay.h"

#include "BodySize.h"

namespace Overlay
{
    namespace
    {
        struct Target
        {
            std::string bone;
            std::string frameBone;              // the spring's frame belongs to this bone (bodyB)
            float       quat[4]{ 0, 0, 0, 1 };  // frameInB basis (x, y, z, w)
            bool        hasFrame = false;
        };

        struct State
        {
            std::mutex                              mutex;
            std::shared_ptr<const PhysicsXml::File> file;
            int                                     part = -1;
            bool                                    axes = false;
            std::vector<Target>                     targets;  // built when file/part change
            std::vector<Marker>                     markers;
            std::vector<Point>                      cloud;
            bool                                    busy = false;
            std::chrono::steady_clock::time_point   last{};
        };

        State& S()
        {
            static State state;
            return state;
        }

        constexpr float kAxisLength = 6.0f;  // game units (about 8 cm)

        std::vector<Target> BuildTargets(const PhysicsXml::File& a_file, int a_part)
        {
            std::vector<Target> targets;
            for (const auto& bone : a_file.bones) {
                if (!bone.dynamic || static_cast<int>(bone.part) != a_part) {
                    continue;
                }
                Target t;
                t.bone = bone.name;
                // the first spring that moves this bone decides the arrow directions
                for (const auto& spring : a_file.springs) {
                    if (spring.bodyA != bone.name && spring.bodyB != bone.name) {
                        continue;
                    }
                    t.frameBone = spring.bodyB;
                    t.hasFrame = true;
                    for (const auto& [tag, node] : spring.props) {
                        if (tag == "frameInB") {
                            if (auto basis = node.child("basis")) {
                                t.quat[0] = basis.attribute("x").as_float(0.0f);
                                t.quat[1] = basis.attribute("y").as_float(0.0f);
                                t.quat[2] = basis.attribute("z").as_float(0.0f);
                                t.quat[3] = basis.attribute("w").as_float(1.0f);
                            }
                        }
                    }
                    break;
                }
                targets.push_back(std::move(t));
            }
            return targets;
        }

        // column i of a quaternion's rotation matrix
        RE::NiPoint3 QuatAxis(const float q[4], int i)
        {
            const float x = q[0], y = q[1], z = q[2], w = q[3];
            switch (i) {
            case 0:
                return { 1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w) };
            case 1:
                return { 2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w) };
            default:
                return { 2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y) };
            }
        }

        RE::NiPoint3 Rotate(const RE::NiMatrix3& m, const RE::NiPoint3& v)
        {
            return { m.entry[0][0] * v.x + m.entry[0][1] * v.y + m.entry[0][2] * v.z,
                m.entry[1][0] * v.x + m.entry[1][1] * v.y + m.entry[1][2] * v.z,
                m.entry[2][0] * v.x + m.entry[2][1] * v.y + m.entry[2][2] * v.z };
        }

        bool ToScreen(RE::NiCamera* a_camera, const RE::NiPoint3& a_world, float& a_x, float& a_y)
        {
            float z = 0.0f;
            if (!a_camera->WorldPtToScreenPt3(a_world, a_x, a_y, z, 1e-5f) || z < 0.0f) {
                return false;
            }
            a_y = 1.0f - a_y;
            return a_x >= -0.1f && a_x <= 1.1f && a_y >= -0.1f && a_y <= 1.1f;
        }

        constexpr std::size_t kMaxPoints = 450;

        // main thread
        void Sample()
        {
            std::vector<Target>                     targets;
            std::shared_ptr<const PhysicsXml::File> file;
            int                                     part = -1;
            bool                                    axes = false;
            {
                std::scoped_lock lock(S().mutex);
                targets = S().targets;
                file = S().file;
                part = S().part;
                axes = S().axes;
            }
            std::vector<Marker> markers;
            std::vector<Point>  cloud;
            auto*               player = RE::PlayerCharacter::GetSingleton();
            auto*               root = player ? player->Get3D(false) : nullptr;
            auto*               camera = RE::Main::WorldRootCamera();
            if (root && camera && file) {
                // the part's real skin, wherever physics and animation put it this frame
                const auto highlight = BodySize::HighlightPart(player, *file, part, kMaxPoints);
                for (std::size_t i = 0; i < highlight.points.size(); ++i) {
                    Point p;
                    p.weight = highlight.weights[i];
                    if (ToScreen(camera, highlight.points[i], p.x, p.y)) {
                        cloud.push_back(p);
                    }
                }
                auto centerOf = [&](const std::string& a_bone) -> std::optional<RE::NiPoint3> {
                    for (const auto& [name, center] : highlight.boneCenters) {
                        const bool same = name.size() == a_bone.size() &&
                                          std::ranges::equal(name, a_bone, [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); });
                        if (same) {
                            return center;
                        }
                    }
                    return std::nullopt;
                };

                for (const auto& t : targets) {
                    auto* node = root->GetObjectByName(t.bone);
                    if (!node) {
                        continue;
                    }
                    Marker m;
                    m.name = t.bone;
                    // on the skin this bone moves; the bone itself if it moves no skin we could read
                    const auto pos = centerOf(t.bone).value_or(node->world.translate);
                    if (!ToScreen(camera, pos, m.x, m.y)) {
                        continue;
                    }
                    if (axes && t.hasFrame) {
                        auto* frameNode = root->GetObjectByName(t.frameBone);
                        if (frameNode) {
                            m.hasAxes = true;
                            for (int i = 0; i < 3; ++i) {
                                auto dir = Rotate(frameNode->world.rotate, QuatAxis(t.quat, i));
                                const auto end = pos + dir * kAxisLength;
                                m.axisVisible[i] = ToScreen(camera, end, m.axis[i][0], m.axis[i][1]);
                            }
                        }
                    }
                    markers.push_back(std::move(m));
                }
            }
            std::scoped_lock lock(S().mutex);
            S().markers = std::move(markers);
            S().cloud = std::move(cloud);
            S().busy = false;
        }
    }

    void Want(std::shared_ptr<const PhysicsXml::File> a_file, int a_part, bool a_axes)
    {
        bool schedule = false;
        {
            std::scoped_lock lock(S().mutex);
            if (!a_file || a_part < 0) {
                S().file.reset();
                S().part = -1;
                S().targets.clear();
                S().markers.clear();
                S().cloud.clear();
                return;
            }
            if (S().file != a_file || S().part != a_part) {
                S().file = a_file;
                S().part = a_part;
                S().targets = BuildTargets(*a_file, a_part);
                S().markers.clear();
                S().cloud.clear();
            }
            S().axes = a_axes;
            const auto now = std::chrono::steady_clock::now();
            if (!S().busy && now - S().last > std::chrono::milliseconds(33)) {
                S().busy = true;
                S().last = now;
                schedule = true;
            }
        }
        if (schedule) {
            if (auto* tasks = SKSE::GetTaskInterface()) {
                tasks->AddTask(Sample);
            } else {
                std::scoped_lock lock(S().mutex);
                S().busy = false;
            }
        }
    }

    std::vector<Marker> Markers()
    {
        std::scoped_lock lock(S().mutex);
        return S().markers;
    }

    std::vector<Point> Cloud()
    {
        std::scoped_lock lock(S().mutex);
        return S().cloud;
    }
}
