#include "Forces.h"

#include <BulletDynamics/ConstraintSolver/btTypedConstraint.h>
#include <BulletDynamics/Dynamics/btRigidBody.h>
#include <LinearMath/btAlignedObjectArray.h>

#ifndef BPT_TEST
// Only the headers of the physics library are used, FSMP brings the library itself. Some compilers still want this one function
// (it's for saving to disk and never called).
const char* btTypedConstraint::serialize(void*, btSerializer*) const { return ""; }
#endif

namespace Forces
{
    namespace
    {
        using PhysicsXml::LiveSpring;
        using Table = std::unordered_map<std::uint32_t, std::vector<LiveSpring>>;  // by the bone's number

        std::mutex                   g_mutex;
        std::shared_ptr<const Table> g_table = std::make_shared<Table>();
        std::deque<std::uint32_t>    g_order;  // oldest first
        std::atomic<std::uint32_t>   g_next{ 1 };
        std::atomic<bool>            g_connected{ false };
        std::atomic<int>             g_working{ 0 };
        std::string                  g_status = "Not connected yet";

        constexpr std::size_t kKeep = 1500;

        btVector3 Vec(const Axis3& a_v) { return btVector3(a_v.x, a_v.y, a_v.z); }
        bool      Good(const btVector3& a_v) { return std::isfinite(a_v.x()) && std::isfinite(a_v.y()) && std::isfinite(a_v.z()); }

        // the skeleton bone this one hangs on
        const btRigidBody* AnchorOf(btRigidBody& a_body)
        {
            for (int i = 0; i < a_body.getNumConstraintRefs(); ++i) {
                auto* c = a_body.getConstraintRef(i);
                if (!c) {
                    continue;
                }
                const auto& a = c->getRigidBodyA();
                const auto& other = &a == &a_body ? c->getRigidBodyB() : a;
                if (other.isStaticOrKinematicObject()) {
                    return &other;
                }
            }
            return nullptr;
        }

        // The rounded ribcage: a standing cylinder behind the breast. Three points of the breast's underside rest on it. A breast
        // that hangs normally only just touches, so it hangs as the sliders say; pushed further it gets a soft, growing push back.
        btVector3 Ribs(const LiveSpring& a_s, const btTransform& a_anchor, btRigidBody& a_body, const btVector3& a_pivot, const btVector3& a_anchorVel, float a_step, btVector3& a_turn)
        {
            const auto&    r = a_s.now;
            const float    mass = 1.0f / a_body.getInvMass();
            const float    speed = std::min(26.0f, 0.45f / a_step);
            const float    k = mass * speed * speed * r.ribs / 3.0f;
            const float    d = mass * speed * 0.6f * r.ribs / 3.0f;
            const auto     toAnchor = a_anchor.getBasis().transpose();
            btVector3      total(0, 0, 0);
            for (int i = 0; i < 3; ++i) {
                const btVector3 point = a_body.getWorldTransform() * (a_pivot + Vec(a_s.touch[i]));
                const btVector3 p = toAnchor * (point - a_anchor.getOrigin());
                float           side = 0.0f, out = 0.0f;
                for (int a = 0; a < 3; ++a) {
                    if (a == a_s.outAxis) out = p[a] * a_s.outSign;
                    else if (a != a_s.downAxis) side = p[a];
                }
                const float across = std::sqrt(side * side + (out + a_s.chest) * (out + a_s.chest));
                const float deep = a_s.chest - across - r.touchRest[i];  // how much further in than when it just hangs
                if (deep <= 0.0f || across < 1e-3f) {
                    continue;
                }
                btVector3 away(0, 0, 0);
                away[a_s.outAxis] = (out + a_s.chest) / across * a_s.outSign;
                away[3 - a_s.outAxis - a_s.downAxis] = side / across;
                away = a_anchor.getBasis() * away;
                const btVector3 at = point - a_body.getWorldTransform().getOrigin();
                const float     in = -(a_body.getVelocityInLocalPoint(at) - a_anchorVel).dot(away);
                const float     push = std::clamp(k * std::min(deep, 6.0f) + d * in, 0.0f, mass * 6000.0f);
                total += away * push;
                a_turn += at.cross(away * push);
            }
            return total;
        }

        // Bullet's own way to count angles (generic 6dof spring 2, XYZ)
        btVector3 Angles(const btMatrix3x3& m)
        {
            const float middle = std::clamp(static_cast<float>(m[2][0]), -1.0f, 1.0f);
            return btVector3(std::atan2(-m[2][1], m[2][2]), std::asin(middle), std::atan2(-m[1][0], m[0][0]));
        }

        void Apply(const LiveSpring& a_s, btRigidBody& a_body, float a_step)
        {
            const float mass = 1.0f / a_body.getInvMass();
            const float limit = 0.5f / a_step;  // more than this per second would overshoot and explode
            const auto* anchor = AnchorOf(a_body);
            if (!anchor) {
                return;
            }
            const auto&     place = anchor->getWorldTransform();
            const auto      toAnchor = place.getBasis().transpose();
            const btVector3 pivot = Vec(a_s.pivot);  // where it's attached, seen from the bone
            const btVector3 at = a_body.getWorldTransform().getBasis() * pivot;
            const btVector3 center = a_body.getWorldTransform().getOrigin();
            const btVector3 anchorVel = anchor->getVelocityInLocalPoint(center + at - place.getOrigin());
            const btVector3 vel = a_body.getVelocityInLocalPoint(at) - anchorVel;
            const btVector3 x = toAnchor * (center + at - place.getOrigin());
            if (!Good(x) || !Good(vel) || x.length() > 200.0f) {
                return;
            }

            // 1. where your sliders want it to rest now, minus where the file rests it
            const auto &f = a_s.file, &n = a_s.now;
            btVector3   push(0, 0, 0), turn(0, 0, 0);
            for (int i = 0; i < 3; ++i) {
                push[i] = n.stiffness[i] * n.rest[i] - f.stiffness[i] * f.rest[i];
                turn[i] = -(n.turnStiffness[i] * n.turnRest[i] - f.turnStiffness[i] * f.turnRest[i]);  // Bullet counts these angles backward
            }
            if (a_s.floor) {  // a light bone on a very stiff spring: only its height
                for (int i = 0; i < 3; ++i) {
                    push[i] = f.stiffness[i] * (n.rest[i] - f.rest[i]);
                }
            } else if (f.stiffness != n.stiffness || f.turnStiffness != n.turnStiffness) {  // while you drag Heaviness
                const btMatrix3x3 seen = toAnchor * a_body.getWorldTransform().getBasis();
                const btVector3   angle = Angles(seen);
                const btVector3   spin = toAnchor * (a_body.getAngularVelocity() - anchor->getAngularVelocity()), v = toAnchor * vel;
                for (int i = 0; i < 3; ++i) {
                    push[i] += -std::min(n.stiffness[i] - f.stiffness[i], mass * limit * limit * 0.25f) * x[i] - std::min(n.damping[i] - f.damping[i], mass * limit) * v[i];
                    turn[i] += (n.turnStiffness[i] - f.turnStiffness[i]) * angle[i] - (n.turnDamping[i] - f.turnDamping[i]) * spin[i];
                }
            }
            push = place.getBasis() * push;
            turn = place.getBasis() * turn;

            // 2. the speed brake: nothing at walking pace, strong when it gets thrown
            btVector3 brake(0, 0, 0);
            if (n.brake > 0.0f) {
                const btVector3 v = a_body.getLinearVelocity() - anchor->getVelocityInLocalPoint(center - place.getOrigin());
                brake = v * (-mass * std::min(n.brake * v.length(), limit));
            }

            // 3. the ribs
            btVector3 ribTurn(0, 0, 0), rib(0, 0, 0);
            if (n.ribs > 0.0f && a_s.chest > 0.0f) {
                rib = Ribs(a_s, place, a_body, pivot, anchorVel, a_step, ribTurn);
            }

            if (Good(push) && Good(turn) && Good(brake) && Good(rib) && Good(ribTurn)) {
                a_body.applyCentralForce(push + brake + rib);
                a_body.applyTorque(at.cross(push) + turn + ribTurn);
            }
        }
    }

    std::uint32_t NewTags()
    {
        // 32 per file is more than one file ever needs
        auto now = g_next.load();
        while (!g_next.compare_exchange_weak(now, now + 64 > PhysicsXml::kLastTag ? 1 : now + 32)) {}
        return now;
    }

    void Add(const std::vector<LiveSpring>& a_springs)
    {
        if (a_springs.empty()) {
            return;
        }
        std::scoped_lock lock(g_mutex);
        auto table = std::make_shared<Table>(*g_table);
        for (const auto& s : a_springs) {
            std::erase(g_order, s.tag);
            table->erase(s.tag);
        }
        for (const auto& s : a_springs) {
            auto& list = (*table)[s.tag];
            if (list.empty()) {
                g_order.push_back(s.tag);
            }
            list.push_back(s);
        }
        while (g_order.size() > kKeep) {
            table->erase(g_order.front());
            g_order.pop_front();
        }
        g_table = std::move(table);
    }

    void Change(const std::vector<LiveSpring>& a_springs)
    {
        std::scoped_lock lock(g_mutex);
        auto table = std::make_shared<Table>(*g_table);
        for (const auto& s : a_springs) {
            if (auto it = table->find(s.tag); it != table->end()) {
                for (auto& spring : it->second) {
                    if (spring.index == s.index) {
                        spring.now = s.now;
                    }
                }
            }
        }
        g_table = std::move(table);
    }

    void Step(const btAlignedObjectArray<btCollisionObject*>& a_objects, float a_time)
    {
        std::shared_ptr<const Table> table;
        {
            std::scoped_lock lock(g_mutex);
            table = g_table;
        }
        if (table->empty() || !(a_time > 0.0f)) {
            g_working = 0;
            return;
        }
        // The force stays the same for the whole frame, even if FSMP splits it into several calculations
        const float step = std::clamp(a_time, 1.0f / 300.0f, 0.1f);

        // Our bones carry a number hidden in the last digits of their damping
        thread_local std::vector<std::pair<const LiveSpring*, btRigidBody*>> found;
        found.clear();
        for (int i = 0; i < a_objects.size(); ++i) {
            auto* body = btRigidBody::upcast(a_objects[i]);
            if (!body || body->isStaticOrKinematicObject() || !(body->getInvMass() > 0.0f)) {
                continue;
            }
            const auto tag = PhysicsXml::TagOf(body->getLinearDamping(), body->getAngularDamping());
            if (tag == 0) {
                continue;
            }
            if (auto it = table->find(tag); it != table->end()) {
                for (const auto& spring : it->second) {
                    found.emplace_back(&spring, body);
                }
            }
        }
        for (const auto& [spring, body] : found) {
            Apply(*spring, *body, step);
        }
        g_working = static_cast<int>(found.size());
    }

    bool Connected() { return g_connected; }
    int  Working() { return g_working; }

    std::string Status()
    {
        std::scoped_lock lock(g_mutex);
        return g_status;
    }

#ifndef BPT_TEST
    namespace
    {
        // FSMP's plugin interface, version 2. Order and types must stay exactly like this.
        struct PreStepEvent
        {
            const btAlignedObjectArray<btCollisionObject*>& objects;
            float                                           timeStep;
        };
        struct PostStepEvent;

        class PluginInterface
        {
        public:
            struct Version
            {
                int major, minor, patch;
            };
            struct VersionInfo
            {
                Version interfaceVersion;
                Version bulletVersion;
            };

            virtual ~PluginInterface() = default;
            virtual const VersionInfo& getVersionInfo() const = 0;
            virtual void               addListener(RE::BSTEventSink<PreStepEvent>*) = 0;
            virtual void               removeListener(RE::BSTEventSink<PreStepEvent>*) = 0;
            virtual void               addListener(RE::BSTEventSink<PostStepEvent>*) = 0;
            virtual void               removeListener(RE::BSTEventSink<PostStepEvent>*) = 0;
        };

        class Listener : public RE::BSTEventSink<PreStepEvent>
        {
        public:
            RE::BSEventNotifyControl ProcessEvent(const PreStepEvent* a_event, RE::BSTEventSource<PreStepEvent>*) override
            {
                if (a_event) {
                    Step(a_event->objects, a_event->timeStep);
                }
                return RE::BSEventNotifyControl::kContinue;
            }
        };

        void Say(std::string a_text)
        {
            logger::info("Plugin forces: {}", a_text);
            std::scoped_lock lock(g_mutex);
            g_status = std::move(a_text);
        }

        void OnFsmp(SKSE::MessagingInterface::Message* a_message)
        {
            if (!a_message || a_message->type != 0 || !a_message->data || g_connected) {
                return;
            }
            auto*       fsmp = static_cast<PluginInterface*>(a_message->data);
            const auto& info = fsmp->getVersionInfo();
            const auto  text = std::format("interface {}.{}, physics library {}.{}", info.interfaceVersion.major, info.interfaceVersion.minor, info.bulletVersion.major, info.bulletVersion.minor);
            // 3.24 to 3.26 store everything we touch at the same place (compared file by file)
            if (info.interfaceVersion.major != 2 || info.bulletVersion.major != 3 || info.bulletVersion.minor < 24 || info.bulletVersion.minor > 26) {
                Say(std::format("off, this FSMP is different than expected ({})", text));
                return;
            }
            static Listener listener;
            fsmp->addListener(static_cast<RE::BSTEventSink<PreStepEvent>*>(&listener));
            g_connected = true;
            Say(std::format("connected ({})", text));
        }
    }

    void Listen()
    {
        if (!SKSE::GetMessagingInterface()->RegisterListener("hdtsmp64", OnFsmp)) {
            Say("off, FSMP wasn't found");
        }
    }
#endif
}
