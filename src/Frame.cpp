#include "Frame.h"

#include "Overlay.h"
#include "Settings.h"
#include "Tuner.h"
#include "UI.h"

namespace Frame
{
    namespace
    {
        using Clock = std::chrono::steady_clock;

        std::atomic<bool> g_ready{ false };
        std::atomic<int>  g_restoredShown{ 0 };

        double Now() { return std::chrono::duration<double>(Clock::now().time_since_epoch()).count(); }

        // One chain of physics bones, e.g. the left breast: everything below the first moving bone
        struct Chain
        {
            RE::NiPointer<RE::NiAVObject>              top;     // first moving bone
            RE::NiPointer<RE::NiAVObject>              anchor;  // what it hangs on
            std::vector<RE::NiPointer<RE::NiAVObject>> nodes;   // top and everything below it, parents first
            std::vector<RE::NiTransform>               kept;    // last physics pose, seen from the anchor
            float                                      off = 0.0f;       // how far physics had moved the top bone in that pose
            double                                     keptAt = 0.0;
            float                                      blend = 0.0f;     // 1..0 while easing into a restarted simulation
            std::vector<RE::NiPoint3>                  from;
        };

        struct Watch
        {
            const void*                             root = nullptr;
            std::shared_ptr<const PhysicsXml::File> file;
            double                                  built = 0.0;
            std::vector<Chain>                      chains;

            // for the log
            double report = 0.0;
            double last = 0.0;
            int    frames = 0, missed = 0, repaired = 0, restarts = 0, longest = 0, streak = 0;
            float  shortest = 1.0f, slowest = 0.0f;
            // what the screen really showed
            RE::NiPoint3 left;
            bool         check = false;
            int          drawn = 0, lost = 0;
        };
        Watch& g_watch = *new Watch;  // never destroyed: releasing meshes while the game shuts down could crash

        // ---------------- recorder ----------------
        struct Recorder
        {
            std::mutex                                 mutex;
            bool                                       armed = false;
            double                                     start = 0.0, end = 0.0;
            std::string                                name;
            std::string                                status;
            std::vector<std::string>                   bones;
            std::vector<RE::NiPointer<RE::NiAVObject>> nodes;
            RE::NiPoint3                               origin;
            std::string                                rows;
            std::string                                physicsFile;
        };
        Recorder& g_rec = *new Recorder;

        std::filesystem::path LogFolder()
        {
            auto folder = SKSE::log::log_directory();
            return folder ? *folder : std::filesystem::path{};
        }

        void FinishRecording()
        {
            const auto folder = LogFolder();
            const auto csv = folder / std::format("BodyPhysicsTuner_{}.csv", g_rec.name);
            std::string head = "t,dt,missed,racemenu";
            for (const auto& bone : g_rec.bones) {
                for (const char* column : { "x", "y", "z", "r00", "r01", "r02", "r10", "r11", "r12", "r20", "r21", "r22", "s" }) {
                    head += std::format(",{}|{}", bone, column);
                }
            }
            std::error_code ec;
            std::filesystem::copy_file(std::filesystem::path("Data") / g_rec.physicsFile, folder / std::format("BodyPhysicsTuner_{}.xml", g_rec.name),
                std::filesystem::copy_options::overwrite_existing, ec);
            std::thread([csv, head = std::move(head), rows = std::move(g_rec.rows)] {
                std::ofstream out(csv, std::ios::binary | std::ios::trunc);
                out << head << "\n" << rows;
                logger::info("Recording saved: {} ({} KB)", csv.filename().string(), rows.size() / 1024);
            }).detach();
            g_rec.rows = {};
            g_rec.nodes.clear();
            g_rec.armed = false;
            g_rec.status = std::format("Saved: BodyPhysicsTuner_{}.csv", g_rec.name);
        }

        void Record(RE::NiAVObject* a_root, const Tuner::FrameInfo& a_info, bool a_missed)
        {
            std::scoped_lock lock(g_rec.mutex);
            if (!g_rec.armed) {
                return;
            }
            const double now = Now();
            if (now < g_rec.start) {
                g_rec.status = std::format("Recording starts in {:.0f}...", std::ceil(g_rec.start - now));
                return;
            }
            if (g_rec.nodes.empty()) {
                g_rec.bones.clear();
                g_rec.physicsFile = a_info.activeFile;
                std::set<std::string> names{ "NPC", "NPC COM [COM ]", "NPC Spine2 [Spn2]", "NPC Pelvis [Pelv]", "NPC L ScaleBreast", "NPC R ScaleBreast" };
                for (std::size_t i = 0; i < a_info.file->springs.size(); ++i) {
                    names.insert(a_info.file->springs[i].bodyA);
                    names.insert(a_info.file->springs[i].bodyB);
                }
                for (const auto& name : names) {
                    if (auto* node = a_root->GetObjectByName(name)) {
                        g_rec.bones.push_back(name);
                        g_rec.nodes.emplace_back(node);
                    }
                }
                g_rec.origin = a_root->world.translate;
            }
            if (now >= g_rec.end || g_rec.nodes.empty()) {
                FinishRecording();
                return;
            }
            g_rec.status = std::format("Recording: {:.0f} s left. Walk, run, stop, jump, bend over.", std::ceil(g_rec.end - now));
            const auto* timer = RE::BSTimer::GetSingleton();
            auto        row = std::back_inserter(g_rec.rows);
            std::format_to(row, "{:.4f},{:.5f},{},{}", now - g_rec.start, timer ? timer->realTimeDelta : 0.0f, a_missed ? 1 : 0, Tuner::InRaceMenu() ? 1 : 0);
            for (const auto& node : g_rec.nodes) {
                const auto& w = node->world;
                std::format_to(row, ",{:.3f},{:.3f},{:.3f}", w.translate.x - g_rec.origin.x, w.translate.y - g_rec.origin.y, w.translate.z - g_rec.origin.z);
                for (int r = 0; r < 3; ++r) {
                    for (int c = 0; c < 3; ++c) {
                        std::format_to(row, ",{:.4f}", w.rotate.entry[r][c]);
                    }
                }
                std::format_to(row, ",{:.4f}", w.scale);
            }
            g_rec.rows += "\n";
        }

        // ---------------- pose keeper ----------------
        void AddBelow(RE::NiAVObject* a_object, std::vector<RE::NiPointer<RE::NiAVObject>>& a_out)
        {
            auto* node = a_object ? a_object->AsNode() : nullptr;
            if (!node || a_out.size() > 64) {
                return;
            }
            a_out.emplace_back(node);
            for (auto& child : node->GetChildren()) {
                AddBelow(child.get(), a_out);
            }
        }

        void Build(RE::NiAVObject* a_root, const std::shared_ptr<const PhysicsXml::File>& a_file)
        {
            std::vector<Chain>                  chains;
            std::unordered_set<RE::NiAVObject*> moving;
            for (const auto& bone : a_file->bones) {
                if (auto* node = bone.dynamic ? a_root->GetObjectByName(bone.name) : nullptr; node && node->parent) {
                    moving.insert(node);
                }
            }
            for (auto* node : moving) {
                bool below = false;  // hangs on another moving bone: belongs to that chain
                for (RE::NiAVObject* at = node->parent; at && at != a_root && !below; at = at->parent) {
                    below = moving.contains(at);
                }
                if (below) {
                    continue;
                }
                Chain chain;
                chain.top.reset(node);
                chain.anchor.reset(node->parent);
                AddBelow(node, chain.nodes);
                // same chain as before: keep what we know
                for (auto& old : g_watch.chains) {
                    if (old.top.get() == node && old.nodes.size() == chain.nodes.size()) {
                        chain.kept = std::move(old.kept);
                        chain.off = old.off;
                        chain.keptAt = old.keptAt;
                        chain.blend = old.blend;
                        chain.from = std::move(old.from);
                    }
                }
                chains.push_back(std::move(chain));
            }
            g_watch.chains = std::move(chains);
            g_watch.root = a_root;
            g_watch.file = a_file;
            g_watch.built = Now();
        }

        float OffBy(const RE::NiAVObject* a_node)
        {
            const auto animated = a_node->parent->world * a_node->local;
            return animated.translate.GetDistance(a_node->world.translate);
        }

        // true if at least one chain had lost its physics pose in this frame
        bool KeepPose(bool a_race)
        {
            constexpr float kNothing = 0.002f;  // the animation's own place, nothing added
            const double    now = Now();
            const double    hold = a_race ? 3.0 : 0.5;
            const float     step = g_watch.last > 0.0 ? static_cast<float>(std::min(now - g_watch.last, 0.1)) : 0.0f;
            bool            missed = false;
            bool            repaired = false;
            for (auto& chain : g_watch.chains) {
                if (!chain.top->parent || chain.top->parent != chain.anchor.get()) {
                    g_watch.built = 0.0;  // the skeleton changed: look again next frame
                    continue;
                }
                const float off = OffBy(chain.top.get());
                const bool  known = !chain.kept.empty() && chain.off > 0.1f && now - chain.keptAt < hold;
                if (off < kNothing) {
                    if (!known) {
                        continue;
                    }
                    missed = true;
                    for (std::size_t i = 0; i < chain.nodes.size(); ++i) {
                        chain.nodes[i]->world = chain.anchor->world * chain.kept[i];
                    }
                    repaired = true;
                    continue;
                }
                // Physics is there. Did it start over from the un-hung shape? Then ease into it instead of jumping.
                if (known && off < 0.5f && chain.off > 1.5f && chain.blend <= 0.0f) {
                    ++g_watch.restarts;
                    chain.blend = 1.0f;
                    chain.from.clear();
                    for (const auto& pose : chain.kept) {
                        chain.from.push_back(pose.translate);
                    }
                }
                const auto toAnchor = chain.anchor->world.Invert();
                chain.kept.resize(chain.nodes.size());
                for (std::size_t i = 0; i < chain.nodes.size(); ++i) {
                    chain.kept[i] = toAnchor * chain.nodes[i]->world;
                }
                if (chain.blend > 0.0f && chain.from.size() == chain.nodes.size()) {
                    for (std::size_t i = 0; i < chain.nodes.size(); ++i) {
                        chain.kept[i].translate = chain.kept[i].translate * (1.0f - chain.blend) + chain.from[i] * chain.blend;
                        chain.nodes[i]->world = chain.anchor->world * chain.kept[i];
                    }
                    chain.off = OffBy(chain.top.get());
                    chain.blend -= step / 0.4f;
                } else {
                    chain.off = off;
                }
                chain.keptAt = now;
            }
            g_watch.missed += missed ? 1 : 0;
            g_watch.repaired += repaired ? 1 : 0;
            g_watch.streak = missed ? g_watch.streak + 1 : 0;
            g_watch.longest = std::max(g_watch.longest, g_watch.streak);
            return missed;
        }

        void Report(bool a_race)
        {
            const double now = Now();
            if (g_watch.last > 0.0) {
                const float gap = static_cast<float>(now - g_watch.last);
                g_watch.shortest = std::min(g_watch.shortest, gap);
                g_watch.slowest = std::max(g_watch.slowest, gap);
            }
            g_watch.last = now;
            ++g_watch.frames;
            if (now - g_watch.report < 5.0) {
                return;
            }
            g_restoredShown = g_watch.repaired;
            if (g_watch.report > 0.0 && now - g_watch.report < 7.0 && (a_race || g_watch.missed > 0 || g_watch.restarts > 0 || g_watch.lost > 0)) {
                logger::info("Pose keeper, last {:.0f} s{}: {} frames, physics pose was missing in {} (longest {} in a row), put back in {}, simulation started over {}x | "
                             "frame times {:.1f} to {:.1f} ms | on screen: {} checked, {} lost after us",
                    now - g_watch.report, a_race ? " (RaceMenu)" : "", g_watch.frames, g_watch.missed, g_watch.longest, g_watch.repaired, g_watch.restarts,
                    g_watch.shortest * 1000.0f, g_watch.slowest * 1000.0f, g_watch.drawn, g_watch.lost);
            }
            g_watch.report = now;
            g_watch.frames = g_watch.missed = g_watch.repaired = g_watch.restarts = g_watch.longest = g_watch.drawn = g_watch.lost = 0;
            g_watch.shortest = 1.0f;
            g_watch.slowest = 0.0f;
        }

        void AfterPhysics()
        {
            g_watch.check = false;
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* root = player ? player->Get3D(false) : nullptr;
            if (!root) {
                g_watch.chains.clear();
                g_watch.root = nullptr;
                return;
            }
            const auto info = Tuner::GetFrameInfo();
            if (info.file) {
                if (g_watch.root != root || g_watch.file != info.file || Now() - g_watch.built > 1.0) {
                    if (g_watch.root != root) {
                        g_watch.chains.clear();
                    }
                    Build(root, info.file);
                }
                const bool race = Tuner::InRaceMenu();
                bool       missed = false;
                if (info.active) {
                    missed = KeepPose(race);
                    if (!g_watch.chains.empty() && g_watch.chains.front().off > 0.1f) {
                        g_watch.left = g_watch.chains.front().top->world.translate;
                        g_watch.check = true;
                    }
                } else {
                    for (auto& chain : g_watch.chains) {
                        chain.kept.clear();
                        chain.blend = 0.0f;
                    }
                }
                Report(race);
                Record(root, info, missed);
            }
            Overlay::OnFrame();
        }

        // drawn on top of the finished frame: is the pose we left still there?
        void __stdcall AtTheEnd()
        {
            if (!g_watch.check || g_watch.chains.empty()) {
                return;
            }
            g_watch.check = false;
            ++g_watch.drawn;
            if (g_watch.chains.front().top->world.translate.GetDistance(g_watch.left) > 0.05f) {
                ++g_watch.lost;
            }
        }

        struct Hook
        {
            static void thunk(void* a_this)
            {
                func(a_this);  // the game, then FSMP
                AfterPhysics();
            }
            static inline REL::Relocation<decltype(thunk)> func;
        };
    }

    void Reserve()
    {
        SKSE::AllocTrampoline(14);
    }

    void Install()
    {
        // the same call FSMP uses for "put the result on the characters"
        const auto version = REL::Module::get().version();
        if (REL::Module::IsVR() || version > REL::Version(1, 6, 1179, 0)) {
            logger::warn("Pose keeper: not made for this game version ({}), switched off", version.string("."));
            return;
        }
        const REL::Relocation<std::uintptr_t> site{ RELOCATION_ID(35565, 36564), REL::VariantOffset(0x56D, 0x9DC, 0x611) };
        if (*reinterpret_cast<const std::uint8_t*>(site.address()) != 0xE8) {
            logger::warn("Pose keeper: the game code looks different than expected, switched off");
            return;
        }
        Hook::func = SKSE::GetTrampoline().write_call<5>(site.address(), Hook::thunk, true);
        g_ready = true;
        logger::info("Pose keeper ready");
        UI::AddDrawCallback(AtTheEnd);
    }

    bool Ready() { return g_ready; }
    int  Restored() { return g_restoredShown; }

    void StartRecording(float a_delay, float a_seconds, const std::string& a_name)
    {
        std::scoped_lock lock(g_rec.mutex);
        if (g_rec.armed || !g_ready) {
            return;
        }
        g_rec.name = a_name;
        g_rec.rows.clear();
        g_rec.nodes.clear();
        g_rec.start = Now() + a_delay;
        g_rec.end = g_rec.start + a_seconds;
        g_rec.status = "Recording starts soon...";
        g_rec.armed = true;
        logger::info("Recording \"{}\" for {:.0f} s", a_name, a_seconds);
    }

    std::string RecordingStatus()
    {
        std::scoped_lock lock(g_rec.mutex);
        return g_rec.status;
    }
}
