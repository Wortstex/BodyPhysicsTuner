#include "Npcs.h"

#include "Forces.h"

#include "BodySize.h"
#include "DynamicHDT.h"
#include "PhysicsXml.h"
#include "Tuner.h"

namespace Npcs
{
    namespace
    {
        constexpr auto kNpcRel = R"(SKSE\Plugins\BodyPhysicsTuner\Generated\NPC)";
        constexpr int  kStepMs = 250;  // time between two NPCs

        struct Entry
        {
            std::string name;
            RE::FormID  addonID = 0;
            RE::FormID  armorID = 0;
            std::string original;   // the NPC's untouched physics file
            std::string current;    // our generated file they use now ("" = original)
            std::string status = "Waiting";
            float       sizeRatio = 0.0f;
        };

        enum class Job
        {
            Apply,
            Restore
        };

        struct State
        {
            std::mutex                         mutex;
            bool                               on = false;
            Tuning                             tuning{};
            int                                max = 15;
            std::map<RE::FormID, Entry>        entries;
            std::deque<std::pair<RE::FormID, Job>> queue;
            bool                               working = false;
            std::uint32_t                      counter = 0;
            std::string                        tag;
            std::map<std::string, std::shared_ptr<PhysicsXml::File>> files;  // cache by path
        };

        State& S()
        {
            static State state;
            return state;
        }

        void RunOnMain(std::function<void()> a_fn)
        {
            if (auto* tasks = SKSE::GetTaskInterface()) {
                tasks->AddTask(std::move(a_fn));
            }
        }

        void RunLater(int a_ms, std::function<void()> a_fn)
        {
            std::thread([a_ms, fn = std::move(a_fn)]() mutable {
                std::this_thread::sleep_for(std::chrono::milliseconds(a_ms));
                RunOnMain(std::move(fn));
            }).detach();
        }

        std::string Lower(std::string a_text)
        {
            std::ranges::transform(a_text, a_text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return a_text;
        }

        bool IsOurFile(const std::string& a_path)
        {
            return Lower(a_path).find("bodyphysicstuner") != std::string::npos;
        }

        std::filesystem::path NpcDir() { return std::filesystem::path("Data") / kNpcRel; }

        void RemoveOurFile(const std::string& a_dataPath)
        {
            if (a_dataPath.empty() || !IsOurFile(a_dataPath)) {
                return;
            }
            std::error_code ec;
            std::filesystem::remove(std::filesystem::path("Data") / a_dataPath, ec);
        }

        bool GamePaused()
        {
            auto* ui = RE::UI::GetSingleton();
            return ui && (ui->IsMenuOpen(RE::RaceSexMenu::MENU_NAME) || ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME));
        }

        RE::Actor* Find(RE::FormID a_id)
        {
            auto* actor = RE::TESForm::LookupByID<RE::Actor>(a_id);
            if (!actor || (actor->GetFormID() == 0x14) || actor->IsDisabled() || !actor->Get3D(false)) {
                return nullptr;
            }
            return actor;
        }

        std::shared_ptr<PhysicsXml::File> LoadCached(const std::string& a_path)
        {
            {
                std::scoped_lock lock(S().mutex);
                if (auto it = S().files.find(Lower(a_path)); it != S().files.end()) {
                    return it->second;
                }
            }
            auto file = PhysicsXml::Load(a_path);
            std::scoped_lock lock(S().mutex);
            S().files[Lower(a_path)] = file;
            return file;
        }

        void SetEntry(RE::FormID a_id, std::function<void(Entry&)> a_edit)
        {
            std::scoped_lock lock(S().mutex);
            a_edit(S().entries[a_id]);
        }

        void Pump();

        void Next()
        {
            RunLater(kStepMs, [] {
                {
                    std::scoped_lock lock(S().mutex);
                    S().working = false;
                }
                Pump();
            });
        }

        // ---------------- give back the original ----------------
        void DoRestore(RE::FormID a_id)
        {
            Entry entry;
            {
                std::scoped_lock lock(S().mutex);
                auto it = S().entries.find(a_id);
                if (it == S().entries.end()) {
                    Next();
                    return;
                }
                entry = it->second;
            }
            auto* actor = Find(a_id);
            auto* addon = RE::TESForm::LookupByID<RE::TESObjectARMA>(entry.addonID);
            if (!actor || !addon || entry.current.empty() || entry.original.empty()) {
                RemoveOurFile(entry.current);
                std::scoped_lock lock(S().mutex);
                S().entries.erase(a_id);
                Next();
                return;
            }
            const bool sent = DynamicHDT::ReloadPhysicsFile(actor, addon, entry.original, [a_id, old = entry.current](bool) {
                RunOnMain([a_id, old] {
                    RemoveOurFile(old);
                    {
                        std::scoped_lock lock(S().mutex);
                        S().entries.erase(a_id);
                    }
                    Next();
                });
            });
            if (!sent) {
                Next();
            }
        }

        // ---------------- put the tuning on one NPC ----------------
        void ApplyFound(RE::FormID a_id, std::vector<std::tuple<RE::FormID, RE::FormID, std::string>> a_found)
        {
            auto* actor = Find(a_id);
            if (!actor) {
                SetEntry(a_id, [](Entry& e) { e.status = "Gone"; });
                Next();
                return;
            }

            // pick the item whose physics file has the most body bones
            std::shared_ptr<PhysicsXml::File> bestFile;
            RE::FormID                        bestAddon = 0, bestArmor = 0;
            std::string                       bestOriginal;
            int                               bestScore = 2;  // fewer than 3 body bones = hair or clothing, not a body
            for (auto& [addonID, armorID, path] : a_found) {
                if (path.empty()) {
                    continue;
                }
                std::string original = path;
                if (IsOurFile(path)) {
                    std::scoped_lock lock(S().mutex);
                    auto it = S().entries.find(a_id);
                    if (it == S().entries.end() || it->second.original.empty()) {
                        continue;
                    }
                    original = it->second.original;
                }
                auto file = LoadCached(original);
                const int score = file->error.empty() ? file->BodyBones() : 0;
                if (score > bestScore) {
                    bestScore = score;
                    bestFile = file;
                    bestAddon = addonID;
                    bestArmor = armorID;
                    bestOriginal = original;
                }
            }
            if (!bestFile) {
                SetEntry(a_id, [](Entry& e) { e.status = "No body physics"; });
                Next();
                return;
            }

            Tuning tuning;
            std::uint32_t number = 0;
            std::string   tag;
            {
                std::scoped_lock lock(S().mutex);
                tuning = S().tuning;
                if (PhysicsXml::IsSoftbody(*bestFile)) {
                    tuning = Settings::Get().softbody;  // SOFTBODY has its own values
                    tuning.size = S().tuning.size;
                }
                number = ++S().counter;
                tag = S().tag;
            }

            // their own body size, compared to your "normal"
            const auto measured = BodySize::Measure(actor, *bestFile, bestAddon);
            const auto scale = BodySize::ComputeScale(measured, Tuner::NormalSize(), tuning.size);
            float      biggest = 0.0f;
            for (int i = 0; i < kPartCount; ++i) {
                if (measured[i] > 0.0) {
                    biggest = std::max(biggest, scale.ratio[i]);
                }
            }

            PhysicsXml::Env env;
            env.capPerMass = Tuner::CapPerMass();
            env.sag = BodySize::SagDirections(actor, *bestFile);
            env.helper = BodySize::HelperBones(actor, *bestFile);
            env.arm = BodySize::BreastArms(actor, *bestFile);
            env.firstTag = Settings::Get().pluginForces && Forces::Connected() ? Forces::NewTags() : 0;
            const auto generated = PhysicsXml::Generate(*bestFile, tuning, &scale.mass, &scale.room, &env);
            Forces::Add(generated.live);
            const auto name = std::format("{:08X}_{}_{}.xml", a_id, tag, number);
            const auto newPath = std::format("{}\\{}", kNpcRel, name);
            std::error_code ec;
            std::filesystem::create_directories(NpcDir(), ec);
            {
                std::ofstream out(NpcDir() / name, std::ios::binary | std::ios::trunc);
                out << generated.xml;
                if (!out) {
                    SetEntry(a_id, [](Entry& e) { e.status = "Couldn't write file"; });
                    Next();
                    return;
                }
            }

            auto* addon = RE::TESForm::LookupByID<RE::TESObjectARMA>(bestAddon);
            const bool sent = addon && DynamicHDT::ReloadPhysicsFile(actor, addon, newPath, [=](bool a_ok) {
                RunOnMain([=] {
                    std::string old;
                    {
                        std::scoped_lock lock(S().mutex);
                        auto& e = S().entries[a_id];
                        if (a_ok) {
                            old = e.current;
                            e.addonID = bestAddon;
                            e.armorID = bestArmor;
                            e.original = bestOriginal;
                            e.current = newPath;
                            e.sizeRatio = biggest;
                            e.status = "Tuned";
                        } else {
                            e.status = "FSMP said no";
                        }
                    }
                    if (a_ok) {
                        RemoveOurFile(old);
                    } else {
                        RemoveOurFile(newPath);
                    }
                    Next();
                });
            });
            if (!sent) {
                RemoveOurFile(newPath);
                SetEntry(a_id, [](Entry& e) { e.status = "FSMP not reachable"; });
                Next();
            }
        }

        void DoApply(RE::FormID a_id)
        {
            auto* actor = Find(a_id);
            if (!actor) {
                SetEntry(a_id, [](Entry& e) { e.status = "Not loaded"; });
                Next();
                return;
            }
            SetEntry(a_id, [&](Entry& e) {
                e.name = actor->GetDisplayFullName() ? actor->GetDisplayFullName() : "";
                e.status = "Working...";
            });

            std::vector<std::pair<RE::TESObjectARMO*, RE::TESObjectARMA*>> addons;
            std::vector<RE::TESObjectARMO*>                                armors;
            for (std::uint32_t bit = 0; bit < 32; ++bit) {
                const auto slot = static_cast<RE::BGSBipedObjectForm::BipedObjectSlot>(1u << bit);
                if (auto* armor = actor->GetWornArmor(slot); armor && std::ranges::find(armors, armor) == armors.end()) {
                    armors.push_back(armor);
                }
            }
            if (auto* skin = actor->GetSkin(); skin && std::ranges::find(armors, skin) == armors.end()) {
                armors.push_back(skin);
            }
            auto* race = actor->GetRace();
            for (auto* armor : armors) {
                for (auto* addon : armor->armorAddons) {
                    if (addon && (!race || addon->IsValidRace(race))) {
                        addons.emplace_back(armor, addon);
                    }
                }
            }

            using Found = std::tuple<RE::FormID, RE::FormID, std::string>;
            auto found = std::make_shared<std::vector<Found>>();
            auto foundMutex = std::make_shared<std::mutex>();
            auto remaining = std::make_shared<std::atomic<int>>(static_cast<int>(addons.size()) + 1);
            auto done = std::make_shared<std::atomic<bool>>(false);

            auto finishAll = [a_id, found, foundMutex, done]() {
                if (done->exchange(true)) {
                    return;
                }
                std::vector<Found> copy;
                {
                    std::scoped_lock lock(*foundMutex);
                    copy = *found;
                }
                RunOnMain([a_id, copy = std::move(copy)]() mutable { ApplyFound(a_id, std::move(copy)); });
            };
            auto finishOne = [remaining, finishAll]() {
                if (remaining->fetch_sub(1) == 1) {
                    finishAll();
                }
            };
            RunLater(5000, [finishAll] { finishAll(); });

            for (auto& [armor, addon] : addons) {
                const auto addonID = addon->GetFormID();
                const auto armorID = armor->GetFormID();
                const bool sent = DynamicHDT::QueryCurrentPhysicsFile(actor, addon, [=](std::string a_path) {
                    {
                        std::scoped_lock lock(*foundMutex);
                        found->emplace_back(addonID, armorID, std::move(a_path));
                    }
                    finishOne();
                });
                if (!sent) {
                    finishOne();
                }
            }
            finishOne();
        }

        void Pump()
        {
            if (GamePaused()) {
                RunLater(2000, Pump);
                return;
            }
            std::pair<RE::FormID, Job> job;
            {
                std::scoped_lock lock(S().mutex);
                if (S().working || S().queue.empty()) {
                    return;
                }
                job = S().queue.front();
                S().queue.pop_front();
                S().working = true;
            }
            if (job.second == Job::Apply) {
                DoApply(job.first);
            } else {
                DoRestore(job.first);
            }
        }

        void Enqueue(RE::FormID a_id, Job a_job)
        {
            {
                std::scoped_lock lock(S().mutex);
                auto& q = S().queue;
                if (std::ranges::find(q, std::make_pair(a_id, a_job)) != q.end()) {
                    return;
                }
                q.emplace_back(a_id, a_job);
            }
            RunOnMain(Pump);
        }

        // the nearest NPCs with 3D, closest first
        std::vector<RE::FormID> Nearby(int a_max)
        {
            std::vector<std::pair<float, RE::FormID>> list;
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* lists = RE::ProcessLists::GetSingleton();
            if (!player || !lists) {
                return {};
            }
            for (auto& handle : lists->highActorHandles) {
                auto actor = handle.get();
                if (!actor || (actor->GetFormID() == 0x14) || actor->IsDisabled() || !actor->Get3D(false)) {
                    continue;
                }
                list.emplace_back(player->GetDistance(actor.get()), actor->GetFormID());
            }
            std::ranges::sort(list);
            std::vector<RE::FormID> ids;
            for (auto& [distance, id] : list) {
                if (static_cast<int>(ids.size()) >= a_max) {
                    break;
                }
                ids.push_back(id);
            }
            return ids;
        }

        void ApplyNearby()
        {
            int max = 15;
            std::vector<RE::FormID> already;
            {
                std::scoped_lock lock(S().mutex);
                if (!S().on) {
                    return;
                }
                max = S().max;
                for (auto& [id, e] : S().entries) {
                    if (!e.current.empty()) {
                        already.push_back(id);
                    }
                }
            }
            // re-apply to those who have it (new values), then fill up with the nearest
            for (auto id : already) {
                Enqueue(id, Job::Apply);
            }
            int count = static_cast<int>(already.size());
            for (auto id : Nearby(max)) {
                if (count >= max) {
                    break;
                }
                if (std::ranges::find(already, id) == already.end()) {
                    Enqueue(id, Job::Apply);
                    ++count;
                }
            }
        }

        class Events :
            public RE::BSTEventSink<RE::TESObjectLoadedEvent>,
            public RE::BSTEventSink<RE::TESEquipEvent>
        {
        public:
            static Events* Get()
            {
                static Events instance;
                return &instance;
            }

            RE::BSEventNotifyControl ProcessEvent(const RE::TESObjectLoadedEvent* a_event, RE::BSTEventSource<RE::TESObjectLoadedEvent>*) override
            {
                if (!a_event) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                const auto id = a_event->formID;
                if (!a_event->loaded) {
                    // they left: their physics is gone with their 3D, forget them
                    std::string old;
                    {
                        std::scoped_lock lock(S().mutex);
                        if (auto it = S().entries.find(id); it != S().entries.end()) {
                            old = it->second.current;
                            S().entries.erase(it);
                        }
                    }
                    RemoveOurFile(old);
                    return RE::BSEventNotifyControl::kContinue;
                }
                bool wanted = false;
                {
                    std::scoped_lock lock(S().mutex);
                    const int tuned = static_cast<int>(std::ranges::count_if(S().entries, [](const auto& e) { return !e.second.current.empty(); }));
                    wanted = S().on && (S().entries.contains(id) || tuned < S().max);
                }
                if (wanted) {
                    RunLater(3000, [id] {
                        if (Find(id)) {
                            Enqueue(id, Job::Apply);
                        }
                    });
                }
                return RE::BSEventNotifyControl::kContinue;
            }

            RE::BSEventNotifyControl ProcessEvent(const RE::TESEquipEvent* a_event, RE::BSTEventSource<RE::TESEquipEvent>*) override
            {
                if (!a_event || !a_event->actor || !a_event->equipped) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                const auto id = a_event->actor->GetFormID();
                bool       again = false;
                {
                    std::scoped_lock lock(S().mutex);
                    auto it = S().entries.find(id);
                    again = S().on && it != S().entries.end() && it->second.armorID == a_event->baseObject;
                }
                if (again) {
                    RunLater(1500, [id] { Enqueue(id, Job::Apply); });  // putting the item on again resets its physics
                }
                return RE::BSEventNotifyControl::kContinue;
            }
        };
    }

    void Init()
    {
        {
            std::scoped_lock lock(S().mutex);
            const auto now = std::chrono::system_clock::now().time_since_epoch();
            S().tag = std::format("{:x}", std::chrono::duration_cast<std::chrono::seconds>(now).count() & 0xFFFFFF);
            S().on = Settings::Get().npcsOn;
            S().tuning = Settings::Get().saved;
            S().max = Settings::Get().npcMax;
        }
        std::error_code ec;
        std::filesystem::remove_all(NpcDir(), ec);  // leftovers from last time

        if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) {
            static_cast<RE::BSTEventSource<RE::TESObjectLoadedEvent>*>(events)->AddEventSink(static_cast<RE::BSTEventSink<RE::TESObjectLoadedEvent>*>(Events::Get()));
            static_cast<RE::BSTEventSource<RE::TESEquipEvent>*>(events)->AddEventSink(static_cast<RE::BSTEventSink<RE::TESEquipEvent>*>(Events::Get()));
        }
    }

    void OnGameLoaded()
    {
        {
            std::scoped_lock lock(S().mutex);
            S().entries.clear();
            S().queue.clear();
            S().files.clear();
        }
        std::error_code ec;
        std::filesystem::remove_all(NpcDir(), ec);
        RunLater(6000, ApplyNearby);
    }

    void TurnOn(const Tuning& a_tuning, int a_max)
    {
        {
            std::scoped_lock lock(S().mutex);
            S().on = true;
            S().tuning = a_tuning;
            S().max = std::clamp(a_max, 1, 60);
            S().files.clear();  // read physics files fresh
        }
        RunOnMain(ApplyNearby);
    }

    void Update(const Tuning& a_tuning, int a_max)
    {
        {
            std::scoped_lock lock(S().mutex);
            S().tuning = a_tuning;
            S().max = std::clamp(a_max, 1, 60);
            if (!S().on) {
                return;
            }
        }
        RunOnMain(ApplyNearby);
    }

    void TurnOff()
    {
        std::vector<RE::FormID> ids;
        {
            std::scoped_lock lock(S().mutex);
            S().on = false;
            S().queue.clear();
            for (auto& [id, e] : S().entries) {
                ids.push_back(id);
            }
        }
        for (auto id : ids) {
            Enqueue(id, Job::Restore);
        }
    }

    Snapshot GetSnapshot()
    {
        std::scoped_lock lock(S().mutex);
        Snapshot snap;
        snap.on = S().on;
        snap.waiting = static_cast<int>(S().queue.size());
        for (auto& [id, e] : S().entries) {
            if (!e.current.empty()) {
                ++snap.tuned;
            }
            snap.rows.push_back({ e.name.empty() ? std::format("{:08X}", id) : e.name, e.status, e.sizeRatio });
        }
        return snap;
    }
}
