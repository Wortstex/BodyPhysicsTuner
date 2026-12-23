#include "Overlay.h"

#include "BodySize.h"
#include "Frame.h"

namespace Overlay
{
    namespace
    {
        struct Target
        {
            std::string bone;
            std::string frameBone;              // the still bone whose directions the spring uses
            float       quat[4]{ 0, 0, 0, 1 };  // turned by this
            float       sign = 1.0f;            // -1: higher numbers move the part against the arrow, so we flip the arrow
            bool        hasFrame = false;
        };

        struct State
        {
            std::mutex                            mutex;
            Request                               request;
            std::vector<Target>                   targets;  // built when file/part change
            std::vector<Marker>                   markers;
            std::vector<Point>                    points;
            std::vector<Triangle>                 triangles;
            std::string                           mesh;
            bool                                  busy = false;
            std::chrono::steady_clock::time_point last{};
        };

        State& S()
        {
            static State state;
            return state;
        }

        constexpr float       kAxisLength = 6.0f;  // game units (about 8 cm)
        constexpr std::size_t kMaxDots = 700;
        constexpr std::size_t kMaxPainted = 3500;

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
                for (std::size_t i = 0; i < a_file.springs.size(); ++i) {
                    const auto& spring = a_file.springs[i];
                    if (spring.bodyA != bone.name && spring.bodyB != bone.name) {
                        continue;
                    }
                    const auto frame = PhysicsXml::FrameOf(a_file, i);
                    t.frameBone = frame.movingIsA ? spring.bodyB : spring.bodyA;
                    std::copy(std::begin(frame.quat), std::end(frame.quat), std::begin(t.quat));
                    t.sign = frame.Sign();
                    t.hasFrame = spring.kind == PhysicsXml::SpringKind::Generic;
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

        // main thread
        void Sample()
        {
            Request             request;
            std::vector<Target> targets;
            {
                std::scoped_lock lock(S().mutex);
                request = S().request;
                targets = S().targets;
            }
            std::vector<Marker>   markers;
            std::vector<Point>    points;
            std::vector<Triangle> triangles;
            std::string           mesh;
            auto*                 player = RE::PlayerCharacter::GetSingleton();
            auto*                 root = player ? player->Get3D(false) : nullptr;
            auto*                 camera = RE::Main::WorldRootCamera();
            if (root && camera && request.file) {
                // the part's real skin, wherever physics and animation put it this frame
                const auto highlight = BodySize::HighlightPart(player, request.file, request.part, request.addon);
                mesh = highlight.mesh;

                std::vector<Point> screen(highlight.points.size());
                std::vector<char>  visible(highlight.points.size(), 0);
                for (std::size_t i = 0; i < highlight.points.size(); ++i) {
                    screen[i].weight = highlight.weights[i];
                    visible[i] = ToScreen(camera, highlight.points[i], screen[i].x, screen[i].y);
                }

                // only skin that faces the camera
                std::vector<char>          front(screen.size(), 0);
                std::vector<std::uint32_t> facing;
                for (std::uint32_t t = 0; t < highlight.triangles.size(); ++t) {
                    const auto& [a, b, c] = highlight.triangles[t];
                    if (!visible[a] || !visible[b] || !visible[c]) {
                        continue;
                    }
                    const float turn = (screen[b].x - screen[a].x) * (screen[c].y - screen[a].y) - (screen[b].y - screen[a].y) * (screen[c].x - screen[a].x);
                    if (highlight.inverted ? turn > 0.0f : turn < 0.0f) {
                        facing.push_back(t);
                        front[a] = front[b] = front[c] = 1;
                    }
                }

                if (facing.empty()) {
                    // you are looking at the other side of it: show where it is anyway, but faint
                    for (std::uint32_t t = 0; t < highlight.triangles.size(); ++t) {
                        const auto& [a, b, c] = highlight.triangles[t];
                        if (visible[a] && visible[b] && visible[c]) {
                            front[a] = front[b] = front[c] = 1;
                        }
                    }
                    for (auto& point : screen) {
                        point.weight *= 0.25f;
                    }
                }

                if (request.paint && !facing.empty() && facing.size() <= kMaxPainted) {
                    triangles.reserve(facing.size());
                    for (const auto t : facing) {
                        const auto& [a, b, c] = highlight.triangles[t];
                        triangles.push_back({ { screen[a], screen[b], screen[c] } });
                    }
                } else {
                    const auto        total = static_cast<std::size_t>(std::ranges::count(front, 1));
                    const std::size_t step = std::max<std::size_t>(1, (total + kMaxDots - 1) / kMaxDots);
                    std::size_t       n = 0;
                    for (std::size_t i = 0; i < screen.size(); ++i) {
                        if (front[i] && n++ % step == 0) {
                            points.push_back(screen[i]);
                        }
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
                    if (request.axes && t.hasFrame) {
                        if (auto* frameNode = root->GetObjectByName(t.frameBone)) {
                            m.hasAxes = true;
                            for (int i = 0; i < 3; ++i) {
                                const auto dir = Rotate(frameNode->world.rotate, QuatAxis(t.quat, i));
                                const auto end = pos + dir * (kAxisLength * t.sign);
                                m.axisVisible[i] = ToScreen(camera, end, m.axis[i][0], m.axis[i][1]);
                            }
                        }
                    }
                    markers.push_back(std::move(m));
                }
            }
            std::scoped_lock lock(S().mutex);
            S().markers = std::move(markers);
            S().points = std::move(points);
            S().triangles = std::move(triangles);
            S().mesh = std::move(mesh);
            S().busy = false;
        }
    }

    void Want(const Request& a_request)
    {
        bool schedule = false;
        {
            std::scoped_lock lock(S().mutex);
            if (!a_request.file || a_request.part < 0) {
                S().request = {};
                S().targets.clear();
                S().markers.clear();
                S().points.clear();
                S().triangles.clear();
                S().mesh.clear();
                return;
            }
            if (S().request.file != a_request.file || S().request.part != a_request.part) {
                S().targets = BuildTargets(*a_request.file, a_request.part);
                S().markers.clear();
                S().points.clear();
                S().triangles.clear();
            }
            S().request = a_request;
            const auto now = std::chrono::steady_clock::now();
            // every frame, so it sticks to the skin (the lock is a safety net should a task ever get lost)
            if (!S().busy || now - S().last > std::chrono::seconds(2)) {
                S().busy = true;
                S().last = now;
                schedule = true;
            }
        }
        if (schedule && !Frame::Ready()) {
            if (auto* tasks = SKSE::GetTaskInterface()) {
                tasks->AddTask(Sample);
            } else {
                std::scoped_lock lock(S().mutex);
                S().busy = false;
            }
        }
    }

    void OnFrame()
    {
        bool wanted = false;
        {
            std::scoped_lock lock(S().mutex);
            wanted = S().busy;
        }
        if (wanted) {
            Sample();
        }
    }

    std::vector<Marker> Markers()
    {
        std::scoped_lock lock(S().mutex);
        return S().markers;
    }

    std::vector<Point> Points()
    {
        std::scoped_lock lock(S().mutex);
        return S().points;
    }

    std::vector<Triangle> Triangles()
    {
        std::scoped_lock lock(S().mutex);
        return S().triangles;
    }

    std::string MeshName()
    {
        std::scoped_lock lock(S().mutex);
        return S().mesh;
    }
}
