#include "Frame.h"

#include "Overlay.h"
#include "Settings.h"
#include "Tuner.h"

namespace Frame
{
    namespace
    {
        using Clock = std::chrono::steady_clock;

        std::atomic<bool> g_ready{ false };
        std::atomic<int>  g_restoredShown{ 0 };
        std::atomic<bool> g_pausedFails{ false };  // physics didn't move in a paused RaceMenu on this setup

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
            // the bones' own data (place seen from the bone above)
            std::vector<int>                           above;    // index of the bone above, -1 = the anchor
            std::vector<char>                          moves;    // FSMP moves this one
            std::vector<RE::NiTransform>               rest;     // without physics
            std::vector<RE::NiTransform>               written;  // what we stored
            std::vector<char>                          held;     // stored right now
            int                                        lostInARow = 0;
            bool                                       breast = false;
            std::size_t                                tip = 0;     // the moving bone furthest away
        };

        struct Watch
        {
            const void*                             root = nullptr;
            std::shared_ptr<const PhysicsXml::File> file;
            double                                  built = 0.0;
            std::vector<Chain>                      chains;
            std::string                             activeFile;
            double                                  switched = 0.0;  // when the physics last changed

            // for the log
            double report = 0.0;
            double last = 0.0;
            int    frames = 0, missed = 0, repaired = 0, restarts = 0, longest = 0, streak = 0;
            float  shortest = 1.0f, slowest = 0.0f;
            int          single = 0, rewritten = 0;
            bool         holding = false;
            // for recording by itself
            RE::NiPoint3 place;
            float        running = 0.0f;
            std::string  recorded;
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

        void Record(RE::NiAVObject* a_root, const Tuner::FrameInfo& a_info, int a_missed)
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
                std::error_code ec;  // now: the file is replaced as soon as you move a slider
                std::filesystem::copy_file(std::filesystem::path("Data") / g_rec.physicsFile, LogFolder() / std::format("BodyPhysicsTuner_{}.xml", g_rec.name),
                    std::filesystem::copy_options::overwrite_existing, ec);
                if (ec) {
                    logger::warn("Recording: could not copy {} ({})", g_rec.physicsFile, ec.message());
                }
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
            // a slider was moved: stop here, so the recording and its physics file belong together
            const bool other = g_rec.name == "motion" && a_info.activeFile != g_rec.physicsFile;
            if (now >= g_rec.end || other || g_rec.nodes.empty()) {
                FinishRecording();
                return;
            }
            g_rec.status = std::format("Recording: {:.0f} s left. Walk, run, stop, jump, bend over.", std::ceil(g_rec.end - now));
            const auto* timer = RE::BSTimer::GetSingleton();
            auto        row = std::back_inserter(g_rec.rows);
            std::format_to(row, "{:.4f},{:.5f},{},{}", now - g_rec.start, timer ? timer->realTimeDelta : 0.0f, a_missed, Tuner::InRaceMenu() ? 1 : 0);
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

        bool Same(const RE::NiTransform& a_one, const RE::NiTransform& a_other)
        {
            return std::memcmp(&a_one, &a_other, sizeof(RE::NiTransform)) == 0;
        }

        // the bones' own data back to how it was without physics
        void PutBackRest()
        {
            for (auto& chain : g_watch.chains) {
                for (std::size_t i = 0; i < chain.nodes.size() && i < chain.held.size(); ++i) {
                    if (chain.held[i] && Same(chain.nodes[i]->local, chain.written[i])) {
                        chain.nodes[i]->local = chain.rest[i];
                    }
                    chain.held[i] = 0;
                }
            }
            g_watch.holding = false;
        }

        // the pose into the bones' own data
        void StorePose()
        {
            for (auto& chain : g_watch.chains) {
                if (chain.kept.size() != chain.nodes.size() || chain.off < 0.05f) {
                    continue;
                }
                for (std::size_t i = 0; i < chain.nodes.size(); ++i) {
                    if (!chain.moves[i]) {
                        continue;
                    }
                    auto& local = chain.nodes[i]->local;
                    if (!chain.held[i]) {
                        chain.rest[i] = local;
                    } else if (!Same(local, chain.written[i])) {
                        ++g_watch.rewritten;
                        chain.rest[i] = local;  // someone set it anew (animation, or a RaceMenu slider): that's the new base
                    }
                    const auto& above = chain.above[i] < 0 ? chain.anchor->world : chain.nodes[chain.above[i]]->world;
                    chain.written[i] = above.Invert() * chain.nodes[i]->world;
                    local = chain.written[i];
                    chain.held[i] = 1;
                }
            }
            g_watch.holding = true;
        }

        void Build(RE::NiAVObject* a_root, const std::shared_ptr<const PhysicsXml::File>& a_file)
        {
            // bones that hold a stored pose right now: their real rest data is only known to us
            std::unordered_map<const RE::NiAVObject*, RE::NiTransform> restOf;
            for (const auto& old : g_watch.chains) {
                for (std::size_t i = 0; i < old.nodes.size(); ++i) {
                    if (old.held[i] && Same(old.nodes[i]->local, old.written[i])) {
                        restOf[old.nodes[i].get()] = old.rest[i];
                    }
                }
            }
            const bool                          holding = g_watch.holding;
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
                for (const auto& one : chain.nodes) {
                    int above = -1;
                    for (std::size_t i = 0; i < chain.above.size() && above < 0; ++i) {
                        above = chain.nodes[i].get() == one->parent ? static_cast<int>(i) : -1;
                    }
                    chain.above.push_back(above);
                    chain.moves.push_back(moving.contains(one.get()) ? 1 : 0);
                    const auto known = restOf.find(one.get());
                    chain.rest.push_back(known != restOf.end() ? known->second : one->local);
                }
                chain.written = chain.rest;
                chain.held.assign(chain.nodes.size(), 0);
                for (std::size_t i = 0; i < chain.nodes.size(); ++i) {
                    const auto bone = std::ranges::find_if(a_file->bones, [&](const PhysicsXml::Bone& b) { return b.dynamic && chain.nodes[i]->name == b.name.c_str(); });
                    if (bone != a_file->bones.end() && bone->part == Part::Breasts) {
                        chain.breast = true;
                        chain.tip = i;  // parents come first, so the last one is the tip
                    }
                }
                // same chain as before: keep what we know
                for (auto& old : g_watch.chains) {
                    if (old.top.get() == node && old.nodes.size() == chain.nodes.size()) {
                        chain.kept = std::move(old.kept);
                        chain.off = old.off;
                        chain.keptAt = old.keptAt;
                        chain.blend = old.blend;
                        chain.from = std::move(old.from);
                        chain.rest = std::move(old.rest);
                        chain.written = std::move(old.written);
                        chain.held = std::move(old.held);
                        chain.lostInARow = old.lostInARow;
                        old.nodes.clear();  // taken over
                    }
                }
                chains.push_back(std::move(chain));
            }
            PutBackRest();  // whatever wasn't taken over
            g_watch.chains = std::move(chains);
            g_watch.holding = holding;
            g_watch.root = a_root;
            g_watch.file = a_file;
            g_watch.built = Now();
        }

        float OffBy(const Chain& a_chain)
        {
            const auto animated = a_chain.anchor->world * a_chain.rest.front();
            return animated.translate.GetDistance(a_chain.top->world.translate);
        }

        // Single bones that fell back to their un-hung place while the rest of the chain is fine
        int RepairSingle(Chain& a_chain, const RE::NiTransform& a_toAnchor)
        {
            std::vector<RE::NiTransform> rest(a_chain.nodes.size());
            std::vector<std::size_t>     lost;
            for (std::size_t i = 0; i < a_chain.nodes.size(); ++i) {
                rest[i] = a_chain.above[i] < 0 ? a_chain.rest[i] : rest[a_chain.above[i]] * a_chain.rest[i];
                const auto now = (a_toAnchor * a_chain.nodes[i]->world).translate;
                if (now.GetDistance(rest[i].translate) < 0.5f && now.GetDistance(a_chain.kept[i].translate) > 1.0f) {
                    lost.push_back(i);
                }
            }
            if (lost.empty()) {
                a_chain.lostInARow = 0;
                return 0;
            }
            if (++a_chain.lostInARow > 6) {  // not a glitch: it really starts from there
                a_chain.lostInARow = 0;
                a_chain.blend = 1.0f;
                a_chain.from.clear();
                for (const auto& pose : a_chain.kept) {
                    a_chain.from.push_back(pose.translate);
                }
                return 0;
            }
            for (const auto i : lost) {
                a_chain.nodes[i]->world = a_chain.anchor->world * a_chain.kept[i];
            }
            return static_cast<int>(lost.size());
        }

        // how many bones had lost their physics pose in this frame
        // a_careful: also look for single bones and restarts. Only in RaceMenu and right after a change: while you run, real
        // movement can look the same, and "repairing" it would make the body stiff.
        int KeepPose(bool a_race, bool a_careful)
        {
            constexpr float kNothing = 0.002f;  // the animation's own place, nothing added
            const double    now = Now();
            const double    hold = a_race ? 3.0 : 0.5;
            const float     step = g_watch.last > 0.0 ? static_cast<float>(std::min(now - g_watch.last, 0.1)) : 0.0f;
            bool            missed = false;
            bool            repaired = false;
            int             bones = 0;
            for (auto& chain : g_watch.chains) {
                if (!chain.top->parent || chain.top->parent != chain.anchor.get()) {
                    g_watch.built = 0.0;  // the skeleton changed: look again next frame
                    continue;
                }
                const float off = OffBy(chain);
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
                    bones += static_cast<int>(chain.nodes.size());
                    continue;
                }
                const auto toAnchor = chain.anchor->world.Invert();
                if (a_careful && known && chain.kept.size() == chain.nodes.size() && chain.blend <= 0.0f) {
                    const int single = RepairSingle(chain, toAnchor);
                    g_watch.single += single;
                    bones += single;
                }
                // Physics is there. Did it start over from the un-hung shape? Then ease into it instead of jumping.
                if (a_careful && known && off < 0.5f && chain.off > 1.5f && chain.blend <= 0.0f) {
                    ++g_watch.restarts;
                    chain.blend = 1.0f;
                    chain.from.clear();
                    for (const auto& pose : chain.kept) {
                        chain.from.push_back(pose.translate);
                    }
                }
                chain.kept.resize(chain.nodes.size());
                for (std::size_t i = 0; i < chain.nodes.size(); ++i) {
                    chain.kept[i] = toAnchor * chain.nodes[i]->world;
                }
                if (chain.blend > 0.0f && chain.from.size() == chain.nodes.size()) {
                    for (std::size_t i = 0; i < chain.nodes.size(); ++i) {
                        chain.kept[i].translate = chain.kept[i].translate * (1.0f - chain.blend) + chain.from[i] * chain.blend;
                        chain.nodes[i]->world = chain.anchor->world * chain.kept[i];
                    }
                    chain.off = OffBy(chain);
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
            return bones;
        }

        // ---------------- squash and stretch ----------------
        // Flesh keeps its volume: pulled long it gets thinner, pressed together it gets rounder. The physics only moves bones, so
        // this is added to the picture: the skin around the breast's axis is drawn closer to it or further away. FSMP never sees
        // it, it's taken out again before the next calculation.
        std::uintptr_t g_beforeTarget = 0;  // where the game's call went after "Before" (below) was put in

        using Stretched = std::vector<std::pair<RE::NiPointer<RE::NiAVObject>, RE::NiMatrix3>>;
        Stretched& g_stretched = *new Stretched;

        void Unstretch()
        {
            for (auto& [node, rotate] : g_stretched) {
                node->world.rotate = rotate;
            }
            g_stretched.clear();
        }

        void Stretch(float a_amount)
        {
            g_stretched.clear();  // the bones were placed anew since then
            if (a_amount <= 0.01f || g_beforeTarget == 0) {  // only if it can be taken out again
                return;
            }
            for (auto& chain : g_watch.chains) {
                if (!chain.breast || chain.tip == 0 || chain.tip >= chain.nodes.size()) {
                    continue;
                }
                auto rest = chain.rest[chain.tip];
                for (int up = chain.above[chain.tip]; up > 0; up = chain.above[up]) {
                    rest = chain.rest[up] * rest;
                }
                // from the first breast bone to the tip: there the skin is all breast
                const float before = rest.translate.Length() * chain.nodes.front()->world.scale;
                const auto  along = chain.nodes[chain.tip]->world.translate - chain.nodes.front()->world.translate;
                const float now = along.Length();
                if (!(before > 1.0f) || !(now > 0.5f)) {
                    continue;
                }
                const float length = std::clamp(now / before, 0.7f, 1.5f);
                const float width = std::clamp(std::pow(length, -0.5f * a_amount), 0.75f, 1.3f);
                const float d[3] = { along.x / now, along.y / now, along.z / now };
                for (std::size_t i = 0; i < chain.nodes.size(); ++i) {
                    if (!chain.moves[i]) {
                        continue;
                    }
                    auto&      rotate = chain.nodes[i]->world.rotate;
                    const auto old = rotate;
                    g_stretched.emplace_back(chain.nodes[i], old);
                    for (int c = 0; c < 3; ++c) {
                        const float share = d[0] * old.entry[0][c] + d[1] * old.entry[1][c] + d[2] * old.entry[2][c];
                        for (int r = 0; r < 3; ++r) {
                            rotate.entry[r][c] = width * old.entry[r][c] + (1.0f - width) * d[r] * share;
                        }
                    }
                }
            }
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
            if (g_watch.report > 0.0 && now - g_watch.report < 7.0 && (a_race || g_watch.missed > 0 || g_watch.restarts > 0 || g_watch.single > 0)) {
                logger::info("Pose keeper, last {:.0f} s{}: {} frames, physics pose was missing in {} (longest {} in a row), put back in {}, simulation started over {}x | "
                             "frame times {:.1f} to {:.1f} ms | single bones put back: {}, pose stored in skeleton: {}, rewritten by others: {}",
                    now - g_watch.report, a_race ? " (RaceMenu)" : "", g_watch.frames, g_watch.missed, g_watch.longest, g_watch.repaired, g_watch.restarts,
                    g_watch.shortest * 1000.0f, g_watch.slowest * 1000.0f, g_watch.single, g_watch.holding ? "yes" : "no", g_watch.rewritten);
            }
            g_watch.report = now;
            g_watch.frames = g_watch.missed = g_watch.repaired = g_watch.restarts = g_watch.longest = g_watch.single = g_watch.rewritten = 0;
            g_watch.shortest = 1.0f;
            g_watch.slowest = 0.0f;
        }

        // start by itself when you begin to run after the physics changed
        void AutoRecord(RE::NiAVObject* a_root, const Tuner::FrameInfo& a_info, float a_step)
        {
            const auto  place = a_root->world.translate;
            const float speed = a_step > 0.0f ? place.GetDistance(g_watch.place) / a_step : 0.0f;
            g_watch.place = place;
            g_watch.running = speed > 150.0f && speed < 2000.0f ? g_watch.running + a_step : 0.0f;
            if (g_watch.running > 0.3f && Settings::Get().autoRecord && a_info.active && !a_info.busy && g_watch.recorded != a_info.activeFile) {
                g_watch.recorded = a_info.activeFile;
                StartRecording(0.0f, 20.0f, "motion");
            }
        }

        // Does FSMP really calculate while RaceMenu is paused? If not a single bone moves for 4 seconds after your tuning was put
        // on, it doesn't, and the game has to be un-paused after all.
        void CheckAlive()
        {
            static std::vector<RE::NiPoint3> before;
            static int          moved = 0;
            static bool         checking = false, done = false;
            static double       since = 0.0;
            if (g_watch.chains.empty()) {
                return;
            }
            if (since != g_watch.switched) {
                since = g_watch.switched;
                checking = true;
                done = false;
                moved = 0;
            }
            std::vector<RE::NiPoint3> places;
            for (const auto& chain : g_watch.chains) {
                places.push_back((chain.anchor->world.Invert() * chain.top->world).translate);
            }
            const double age = Now() - since;
            if (checking && !done && age > 1.0) {
                bool any = false;
                for (std::size_t i = 0; i < places.size() && before.size() == places.size(); ++i) {
                    any = any || places[i].GetDistance(before[i]) > 0.0001f;
                }
                moved += any ? 1 : 0;
                if (age > 5.0) {
                    done = true;
                    logger::info("RaceMenu: physics moved in {} frames while the game was paused", moved);
                    if (moved < 3) {
                        g_pausedFails = true;
                        logger::info("RaceMenu: that means it stands still, un-pausing the game instead (until you restart)");
                    }
                }
            }
            before = std::move(places);
        }

        void AfterPhysics()
        {
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* root = player ? player->Get3D(false) : nullptr;
            if (!root) {
                PutBackRest();
                g_watch.chains.clear();
                g_watch.root = nullptr;
                return;
            }
            const auto info = Tuner::GetFrameInfo();
            if (info.file) {
                if (g_watch.root != root || g_watch.file != info.file || Now() - g_watch.built > 1.0) {
                    if (g_watch.root != root) {
                        PutBackRest();
                        g_watch.chains.clear();
                    }
                    Build(root, info.file);
                }
                const bool  race = Tuner::InRaceMenu();
                const bool  live = race && Settings::Get().raceMenuKeep && Settings::Get().raceMenuLive;
                const float step = g_watch.last > 0.0 ? static_cast<float>(std::min(Now() - g_watch.last, 0.1)) : 0.0f;
                int         missed = 0;
                if (info.active) {
                    if (g_watch.activeFile != info.activeFile || info.busy) {
                        g_watch.activeFile = info.activeFile;
                        g_watch.switched = Now();
                    }
                    if (live && !info.busy && CanRunPaused()) {
                        CheckAlive();
                    }
                    missed = KeepPose(race, race || Now() - g_watch.switched < 2.0);
                } else {
                    for (auto& chain : g_watch.chains) {
                        chain.kept.clear();
                        chain.blend = 0.0f;
                    }
                }
                if (live && info.active && !info.busy) {
                    StorePose();
                } else if (g_watch.holding) {
                    PutBackRest();
                }
                AutoRecord(root, info, step);
                Report(race);
                Record(root, info, missed);
                Stretch(info.active ? Tuner::Stretch() : 0.0f);
            }
            Overlay::OnFrame();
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

        // ---------------- physics while the game is paused ----------------
        // FSMP runs right after the game's own update: it looks at the pause counter and the frozen time, and then starts
        // calculating or not. "Before" sits between the game and FSMP and hides the pause, "After" sits behind FSMP and puts it
        // back. All of it on the main thread, within a fraction of a millisecond.
        struct Hidden
        {
            bool          on = false;
            std::uint32_t pauses = 0;
            bool          frozen = false;
            bool          timed = false;
            float         delta = 0.0f, real = 0.0f;
            double        last = 0.0;
        };
        Hidden            g_hidden;
        std::atomic<bool> g_canRunPaused{ false };

        void HidePause(RE::Main* a_main)
        {
            const double now = Now();
            const float  passed = static_cast<float>(std::clamp(now - g_hidden.last, 0.001, 0.1));
            g_hidden.last = now;
            auto* ui = RE::UI::GetSingleton();
            auto& data = a_main->GetRuntimeData();
            if (g_hidden.on || !ui || data.quitGame || !Tuner::PhysicsDespitePause()) {
                return;
            }
            const auto count = static_cast<std::int32_t>(ui->numPausesGame);
            if (count <= 0 && !data.freezeTime) {
                return;  // not paused
            }
            g_hidden.on = true;
            g_hidden.pauses = count > 0 ? ui->numPausesGame : 0;
            g_hidden.frozen = data.freezeTime;
            ui->numPausesGame -= g_hidden.pauses;
            data.freezeTime = false;
            g_hidden.timed = false;
            if (auto* timer = RE::BSTimer::GetSingleton(); timer && (timer->pauseCount != 0 || timer->realTimeDelta <= 0.0f || timer->delta <= 0.0f)) {
                g_hidden.timed = true;  // the game's clock stands still as well: use the real one
                g_hidden.delta = timer->delta;
                g_hidden.real = timer->realTimeDelta;
                timer->delta = timer->realTimeDelta = passed;
            }
        }

        void ShowPause(RE::Main* a_main)
        {
            if (!g_hidden.on) {
                return;
            }
            g_hidden.on = false;
            if (auto* ui = RE::UI::GetSingleton()) {
                ui->numPausesGame += g_hidden.pauses;  // added, not set: someone may have changed it in between
            }
            if (g_hidden.frozen) {
                a_main->GetRuntimeData().freezeTime = true;
            }
            if (auto* timer = RE::BSTimer::GetSingleton(); timer && g_hidden.timed) {
                timer->delta = g_hidden.delta;
                timer->realTimeDelta = g_hidden.real;
            }
        }

        struct Before
        {
            static void thunk(RE::Main* a_main)
            {
                func(a_main);  // the game
                Unstretch();
                if (CanRunPaused()) {
                    HidePause(a_main);
                }
            }
            static inline REL::Relocation<decltype(thunk)> func;
        };

        struct After
        {
            static void thunk(RE::Main* a_main)
            {
                func(a_main);  // FSMP, and "Before" inside it
                ShowPause(a_main);
            }
            static inline REL::Relocation<decltype(thunk)> func;
        };

        // the call FSMP uses for its own update
        std::uintptr_t UpdateSite()
        {
            const auto version = REL::Module::get().version();
            if (REL::Module::IsVR() || version > REL::Version(1, 6, 1179, 0)) {
                return 0;
            }
            const REL::Relocation<std::uintptr_t> site{ RELOCATION_ID(35551, 36544), REL::VariantOffset(0x11F, 0x160, 0x11F) };
            return *reinterpret_cast<const std::uint8_t*>(site.address()) == 0xE8 ? site.address() : 0;
        }

        std::uintptr_t CallTarget(std::uintptr_t a_site)
        {
            return a_site + 5 + *reinterpret_cast<const std::int32_t*>(a_site + 1);
        }

        void InstallAfter()
        {
            const auto site = UpdateSite();
            if (!site || !g_beforeTarget) {
                logger::info("RaceMenu: can't run physics in a paused game here, un-pausing it instead");
                return;
            }
            if (CallTarget(site) == g_beforeTarget) {  // nobody came after us, so FSMP isn't between the two
                logger::info("RaceMenu: FSMP isn't where it was expected, un-pausing the game instead");
                return;
            }
            After::func = SKSE::GetTrampoline().write_call<5>(site, After::thunk, true);
            g_canRunPaused = true;
            logger::info("RaceMenu: physics can run while the game stays paused");
        }
    }

    void InstallEarly()
    {
        if (const auto site = UpdateSite()) {
            Before::func = SKSE::GetTrampoline().write_call<5>(site, Before::thunk, true);
            g_beforeTarget = CallTarget(site);
        }
    }

    bool CanRunPaused() { return g_canRunPaused && !g_pausedFails; }

    RE::NiTransform RestLocal(const RE::NiAVObject* a_bone)
    {
        for (const auto& chain : g_watch.chains) {
            for (std::size_t i = 0; i < chain.nodes.size(); ++i) {
                if (chain.nodes[i].get() == a_bone && chain.held[i] && Same(chain.nodes[i]->local, chain.written[i])) {
                    return chain.rest[i];
                }
            }
        }
        return a_bone->local;
    }

    void Reserve()
    {
        SKSE::AllocTrampoline(3 * 14);
    }

    void Install()
    {
        InstallAfter();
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
    }

    void RestoreSkeleton()
    {
        PutBackRest();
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
