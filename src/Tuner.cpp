#include "Forces.h"
#include "Frame.h"
#include "Tuner.h"

#include "DynamicHDT.h"

namespace Tuner
{
    namespace
    {
        constexpr auto kGeneratedRel = R"(SKSE\Plugins\BodyPhysicsTuner\Generated)";
        constexpr int  kMaxRetries = 4;

        // What the menu asks for. "Original" means: switch back to the untouched file.
        struct Request
        {
            bool   original = false;
            Tuning tune{};
        };

        // A generated file and everything it was made from, to change it while it runs (plugin forces)
        struct Built
        {
            const PhysicsXml::File* file = nullptr;
            Tuning                  tune{};
            PhysicsXml::Env         env{};
            PhysicsXml::Result      result{};
        };

        // everything about one physics file
        struct Slot
        {
            std::shared_ptr<const Built> built;            // the last file we made
            bool                         onBody = false;   // ... and it is on the character, as far as we know
            RE::FormID                         addonID = 0;  // the armor addon that carries the physics
            RE::FormID                         armorID = 0;  // the armor it belongs to (for equip events)
            std::string                        originalPath;
            std::shared_ptr<PhysicsXml::File>  file;

            // what should be on the character right now (re-applied after RaceMenu / re-equip)
            std::optional<Request> active;
            std::optional<Request> pending;
            bool                   inFlight = false;
            std::uint32_t          sendSeq = 0;  // identifies the change that is waiting for FSMP's answer
            Tuning                 saved{};

            int                      lastChanged = 0;
            std::vector<std::string> lastChanges;
            double                   lastApply = 0.0;
            std::string              activeFile;
            bool                     tuningActive = false;
            std::array<PhysicsXml::Drop, kPartCount> dropFile{}, dropNow{};
            std::array<int, kPartCount>              capped{};
            std::array<Axis3, kPartCount>            downOf{};

            std::vector<Axis3> sag;            // which way is down for every spring
            const void*        sagFile = nullptr;

            std::vector<BodySize::ShapeReport> shapeReports;
            bool                               shapesInspected = false;

            // the watcher: is our file still on the character?
            int                missing = 0;      // checks in a row without an answer
            bool               fixing = false;   // a re-apply is already scheduled
            std::deque<double> refits;           // when we had to put our file back
            double             restUntil = 0.0;  // another mod keeps winning: leave it alone until then
            std::string        fight;

            std::string status = "Waiting for a game to be loaded.";
            Light       light = Light::Waiting;
        };

        struct State
        {
            std::mutex mutex;

            Slot slots[kChannels];
            bool discovering = false;
            std::unordered_map<RE::FormID, std::string> originals;  // addon -> its untouched file

            Mode          mode = Mode::Player;
            std::uint32_t watch = 0;             // only the newest watcher loop keeps running
            double        lastSearch = 0.0;
            bool          raceMenuLive = false;  // we keep RaceMenu un-paused
            int           racePauses = 0;        // pauses others added in the last seconds
            std::string   softPlugin, shapePhysics;

            std::vector<std::shared_ptr<const Cbpc::File>> cbpcFiles;
            std::string cbpcStatus;

            BodySize::Sizes measured{};
            BodySize::Sizes usedSizes{};  // what the weight on your character is based on
            BodySize::Sizes seenSizes{};  // the last look, to see if a slider is still moving
            BodySize::Sizes normal = Settings::DefaultNormal();
            BodySize::Scale scale{};
            std::string     support;
            bool            supportKnown = false;
            bool            hasMeasured = false;

            std::string   sessionTag;
            std::uint32_t counter = 0;
        };

        State& S()
        {
            static State state;
            return state;
        }

        std::atomic<bool> g_paused{ false };
        std::atomic<bool> g_raceOpen{ false };  // RaceMenu is open

        std::atomic<float> g_fps{ 60.0f };

        void SetStatus(int a_ch, std::string a_text, Light a_light)
        {
            std::scoped_lock lock(S().mutex);
            S().slots[a_ch].status = std::move(a_text);
            S().slots[a_ch].light = a_light;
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
            return Lower(a_path).find("bodyphysicstuner\\generated") != std::string::npos ||
                   Lower(a_path).find("bodyphysicstuner/generated") != std::string::npos;
        }

        std::string FileName(const std::string& a_path)
        {
            const auto slash = a_path.find_last_of("\\/");
            return slash == std::string::npos ? a_path : a_path.substr(slash + 1);
        }

        std::filesystem::path GeneratedDir()
        {
            return std::filesystem::path("Data") / kGeneratedRel;
        }

        // removes our old temporary files, except the ones in use
        void CleanGenerated(const std::vector<std::string>& a_keep)
        {
            std::error_code ec;
            if (!std::filesystem::exists(GeneratedDir(), ec)) {
                return;
            }
            for (const auto& entry : std::filesystem::directory_iterator(GeneratedDir(), ec)) {
                if (entry.path().extension() == ".xml" && std::ranges::find(a_keep, entry.path().filename().string()) == a_keep.end()) {
                    std::filesystem::remove(entry.path(), ec);
                }
            }
        }

        std::string SamePath(std::string a_path)
        {
            std::ranges::replace(a_path, '/', '\\');
            a_path = Lower(std::move(a_path));
            return a_path.starts_with("data\\") ? a_path.substr(5) : a_path;
        }

        constexpr int kMinBodyBones = 3;  // fewer moving body bones = not a body physics file

        bool RaceMenuOpen()
        {
            auto* ui = RE::UI::GetSingleton();
            return ui && ui->IsMenuOpen(RE::RaceSexMenu::MENU_NAME);
        }

        // Loading always pauses. RaceMenu pauses unless you chose to keep the tuning on in RaceMenu.
        bool GamePaused()
        {
            auto* ui = RE::UI::GetSingleton();
            if (!ui) {
                return false;
            }
            return ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME) || (RaceMenuOpen() && !Settings::Get().raceMenuKeep);
        }

        int DelayMs()
        {
            return static_cast<int>(std::clamp(Settings::Get().raceMenuDelay, 0.5f, 30.0f) * 1000.0f);
        }

        double NowSeconds()
        {
            return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        }

        // ------------------------------------------------------------------
        // Finding the physics file
        // ------------------------------------------------------------------

        struct Found
        {
            RE::FormID  addonID = 0;
            RE::FormID  armorID = 0;
            std::string path;
        };

        void ProcessPending(int a_ch);

        void FinishDiscover(std::vector<Found> a_found)
        {
            struct Candidate
            {
                Found                             found;
                std::string                       original;
                std::shared_ptr<PhysicsXml::File> file;
                int                               score = -1;
                bool                              soft = false;
            };
            std::vector<Candidate> candidates;

            {
                std::scoped_lock lock(S().mutex);
                for (const auto& found : a_found) {
                    if (found.path.empty()) {
                        continue;
                    }
                    std::string original = found.path;
                    if (IsOurFile(found.path)) {
                        auto it = S().originals.find(found.addonID);
                        if (it == S().originals.end()) {
                            continue;
                        }
                        original = it->second;
                    } else {
                        S().originals[found.addonID] = found.path;
                    }
                    candidates.push_back({ found, original, nullptr, -1 });
                }
            }

            for (auto& candidate : candidates) {
                candidate.file = PhysicsXml::Load(candidate.original);
                candidate.score = candidate.file->error.empty() ? candidate.file->BodyBones() : -1;
                candidate.soft = candidate.score >= kMinBodyBones && PhysicsXml::IsSoftbody(*candidate.file);
                logger::info("Physics item {:08X}: {} (score {}{})", candidate.found.addonID, candidate.original, candidate.score, candidate.soft ? ", softbody" : "");
            }

            const Candidate* best[kChannels]{};
            const Candidate* any = nullptr;
            for (const auto& c : candidates) {
                auto& slot = best[c.soft ? kSoftbody : kBody];
                if (c.score >= kMinBodyBones && (!slot || c.score > slot->score)) {
                    slot = &c;
                }
                if (!any || c.score > any->score) {
                    any = &c;
                }
            }

            {
                std::scoped_lock lock(S().mutex);
                S().discovering = false;
                S().lastSearch = NowSeconds();
                for (int ch = 0; ch < kChannels; ++ch) {
                    auto& slot = S().slots[ch];
                    slot.missing = 0;
                    if (const auto* c = best[ch]) {
                        if (slot.file && slot.addonID == c->found.addonID && SamePath(slot.originalPath) == SamePath(c->original)) {
                            continue;  // nothing new
                        }
                        if (slot.active && !slot.active->original && !slot.pending) {
                            slot.pending = slot.active;  // a new item or file: put your tuning on it
                        }
                        slot.addonID = c->found.addonID;
                        slot.armorID = c->found.armorID;
                        slot.originalPath = c->original;
                        slot.file = c->file;
                        slot.shapesInspected = false;
                        slot.dropFile = PhysicsXml::Generate(*c->file, Tuning{}).drop;
                        slot.dropNow = slot.dropFile;
                        slot.status = std::format("Found {}: {}", ch == kSoftbody ? "SOFTBODY's physics" : "your body physics", FileName(c->original));
                        slot.light = Light::Good;
                        continue;
                    }
                    slot.file.reset();
                    slot.addonID = slot.armorID = 0;
                    slot.originalPath.clear();
                    slot.tuningActive = false;
                    if (ch == kSoftbody) {
                        slot.status = "SOFTBODY's physics isn't on your character right now.";
                        slot.light = Light::Waiting;
                    } else if (best[kSoftbody]) {
                        slot.status = "Your body runs on SOFTBODY: tune it in the SOFTBODY tab.";
                        slot.light = Light::Good;
                    } else if (!any) {
                        slot.status = "No body physics found on your character. Turn on your body's SMP physics (for 3BA: its physics toggle). It's found by itself, or press Rescan.";
                        slot.light = Light::Problem;
                    } else if (any->score < 0) {
                        slot.status = any->file->error;
                        slot.light = Light::Problem;
                    } else {
                        // a hair, clothing or collision-helper file with a stray body bone is not your body physics
                        slot.status = std::format("Your body's SMP physics isn't on. The only physics found is {} ({} body bones) - that's hair, "
                                                  "clothing or a helper, not your body. Turn your body's SMP on (3BA: its physics item or MCM toggle).",
                            FileName(any->original), any->score);
                        slot.light = Light::Problem;
                    }
                }
            }
            for (int ch = 0; ch < kChannels; ++ch) {
                if (best[ch]) {
                    RunOnMain([ch] { ProcessPending(ch); });  // carry on with whatever the menu asked for
                }
            }
        }

        void Discover(int a_attempt = 0, bool a_quiet = false)
        {
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (GamePaused() || !player || !player->Get3D()) {
                if (!a_quiet) {
                    SetStatus(kBody, "Waiting for your character to load...", Light::Waiting);
                }
                if (a_attempt < 10 && !a_quiet) {
                    RunLater(2000, [a_attempt] { Discover(a_attempt + 1); });
                }
                return;
            }
            {
                std::scoped_lock lock(S().mutex);
                if (S().discovering) {
                    return;
                }
                S().discovering = true;
            }
            if (!a_quiet) {
                SetStatus(kBody, "Looking for your body physics...", Light::Busy);
            }

            std::vector<std::pair<RE::TESObjectARMO*, RE::TESObjectARMA*>> addons;
            std::vector<RE::TESObjectARMO*> armors;
            for (std::uint32_t bit = 0; bit < 32; ++bit) {
                const auto slot = static_cast<RE::BGSBipedObjectForm::BipedObjectSlot>(1u << bit);
                if (auto* armor = player->GetWornArmor(slot); armor && std::ranges::find(armors, armor) == armors.end()) {
                    armors.push_back(armor);
                }
            }
            if (auto* skin = player->GetSkin(); skin && std::ranges::find(armors, skin) == armors.end()) {
                armors.push_back(skin);
            }

            auto* race = player->GetRace();
            for (auto* armor : armors) {
                for (auto* addon : armor->armorAddons) {
                    if (addon && (!race || addon->IsValidRace(race))) {
                        addons.emplace_back(armor, addon);
                    }
                }
            }

            auto found = std::make_shared<std::vector<Found>>();
            auto foundMutex = std::make_shared<std::mutex>();
            auto remaining = std::make_shared<std::atomic<int>>(static_cast<int>(addons.size()) + 1);

            auto done = std::make_shared<std::atomic<bool>>(false);

            // runs FinishDiscover once: when every answer is in, or after a timeout
            auto finishAll = [found, foundMutex, done]() {
                if (done->exchange(true)) {
                    return;
                }
                std::vector<Found> copy;
                {
                    std::scoped_lock lock(*foundMutex);
                    copy = *found;
                }
                RunOnMain([copy = std::move(copy)]() mutable { FinishDiscover(std::move(copy)); });
            };
            auto finishOne = [remaining, finishAll]() {
                if (remaining->fetch_sub(1) == 1) {
                    finishAll();
                }
            };
            RunLater(6000, [finishAll] { finishAll(); });

            for (auto& [armor, addon] : addons) {
                const auto addonID = addon->GetFormID();
                const auto armorID = armor->GetFormID();
                const bool sent = DynamicHDT::QueryCurrentPhysicsFile(player, addon, [=](std::string a_path) {
                    {
                        std::scoped_lock lock(*foundMutex);
                        found->push_back({ addonID, armorID, std::move(a_path) });
                    }
                    finishOne();
                });
                if (!sent) {
                    finishOne();
                }
            }
            finishOne();  // the "+1" above: makes sure we finish even with zero addons
        }

        // ------------------------------------------------------------------
        // Applying
        // ------------------------------------------------------------------

        void Finish(int a_ch)
        {
            bool again = false;
            {
                std::scoped_lock lock(S().mutex);
                S().slots[a_ch].inFlight = false;
                again = S().slots[a_ch].pending.has_value();
            }
            if (again) {
                RunOnMain([a_ch] { ProcessPending(a_ch); });
            }
        }

        // Works out how the file must look for this request and writes it. Returns false if it couldn't be written.
        bool WriteFile(int a_ch, RE::Actor* a_player, const PhysicsXml::File& a_file, const Tuning& a_tune, RE::FormID a_addon, const std::string& a_name)
        {
            std::error_code ec;
            std::filesystem::create_directories(GeneratedDir(), ec);

            // real size: measure the body as it is right now (after BodySlide, RaceMenu, weight)
            const auto measured = BodySize::Measure(a_player, a_file, a_addon);
            // which way is down (kept from the last time you stood upright)
            auto sag = BodySize::SagDirections(a_player, a_file);

            BodySize::Scale scale;
            PhysicsXml::Env env;
            env.capPerMass = CapPerMass();
            std::string support;
            env.helper = BodySize::HelperBones(a_player, a_file, &support);
            env.arm = BodySize::BreastArms(a_player, a_file);
            env.firstTag = Settings::Get().pluginForces && Forces::Connected() ? Forces::NewTags() : 0;
            if (a_ch == kBody && a_tune.size.enabled) {
                bool changed = false;
                {
                    std::scoped_lock lock(S().mutex);
                    changed = !S().supportKnown || S().support != support;
                    S().support = support;
                    S().supportKnown = true;
                }
                if (changed) {
                    logger::info("Real size, breasts tilt: {}", std::ranges::any_of(env.arm, [](const Axis3& a) { return a != kZero3; }) ? "yes" : "no (unusual skeleton, they only sink)");
                    logger::info("Real size, breasts: {}", support.empty() ? "held by a helper bone (soft above, firm below)" : "springy stop instead of a helper bone, because " + support);
                }
            }
            {
                std::scoped_lock lock(S().mutex);
                auto& slot = S().slots[a_ch];
                for (int i = 0; i < kPartCount; ++i) {
                    if (measured[i] > 0.0) {
                        S().measured[i] = measured[i];
                        S().hasMeasured = true;
                        if (S().normal[i] <= 0.0) {
                            S().normal[i] = measured[i];  // no real-life number for this part: your current shape is "normal"
                        }
                    }
                }
                scale = BodySize::ComputeScale(S().measured, S().normal, a_tune.size);
                if (a_ch == kBody) {
                    S().usedSizes = S().measured;
                }
                S().scale = scale;
                if (!sag.empty()) {
                    slot.sag = std::move(sag);
                    slot.sagFile = &a_file;
                } else if (slot.sagFile != &a_file) {
                    slot.sag.clear();
                }
                env.sag = slot.sag;
                slot.downOf.fill(kZero3);
                for (std::size_t i = 0; i < env.sag.size() && i < a_file.springs.size(); ++i) {
                    auto& down = slot.downOf[static_cast<int>(a_file.springs[i].part)];
                    if (down == kZero3) {
                        down = env.sag[i];
                    }
                }
            }
            const auto generated = PhysicsXml::Generate(a_file, a_tune, &scale.mass, &scale.room, &env);
            if (a_ch == kBody && a_tune.size.enabled) {
                logger::info("Real size: effect {:.2f}, heaviness {:.2f}, swing {:.2f}, after {:.2f}, tilt {:.2f}, sink {:.2f}, side {:.2f}, front {:.2f}, press {:.2f}, off body {:.2f}, brake {:.2f}, ribs {:.2f}, stretch {:.2f} | breasts {:.0f} ml = {:.2f}x weight, butt {:.0f} ml = {:.2f}x", a_tune.size.effect,
                    a_tune.size.heavy, a_tune.size.swing, a_tune.size.after, a_tune.size.tilt, a_tune.size.sink, a_tune.size.side, a_tune.size.front, a_tune.size.press, a_tune.size.clear, a_tune.size.brake, a_tune.size.ribs, a_tune.size.stretch, measured[0], scale.mass[0], measured[1], scale.mass[1]);
            }
            const auto original = PhysicsXml::Generate(a_file, Tuning{}, nullptr, nullptr, &env);
            {
                std::scoped_lock lock(S().mutex);
                auto& slot = S().slots[a_ch];
                slot.lastChanged = generated.changedValues;
                slot.lastChanges = generated.changes;
                slot.dropNow = generated.drop;
                slot.dropFile = original.drop;
                slot.capped = generated.capped;
            }
            Forces::Add(generated.live);
            {
                auto built = std::make_shared<Built>(Built{ &a_file, a_tune, env, generated });
                std::scoped_lock lock(S().mutex);
                S().slots[a_ch].built = std::move(built);
                S().slots[a_ch].onBody = false;
            }
            std::ofstream out(GeneratedDir() / a_name, std::ios::binary | std::ios::trunc);
            out << generated.xml;
            return static_cast<bool>(out);
        }

        // The file for these values, worked out from what we measured last time. Nothing is written.
        std::optional<PhysicsXml::Result> Imagine(int a_ch, const Tuning& a_tune, std::shared_ptr<const Built>& a_built)
        {
            std::shared_ptr<PhysicsXml::File> file;
            BodySize::Scale                   scale;
            {
                std::scoped_lock lock(S().mutex);
                const auto& slot = S().slots[a_ch];
                if (!slot.built || !slot.onBody || slot.built->result.live.empty() || slot.built->file != slot.file.get()) {
                    return std::nullopt;
                }
                a_built = slot.built;
                file = slot.file;
                scale = BodySize::ComputeScale(S().usedSizes, S().normal, a_tune.size);
            }
            auto wanted = PhysicsXml::Generate(*file, a_tune, &scale.mass, &scale.room, &a_built->env);
            if (wanted.live.size() != a_built->result.live.size()) {
                return std::nullopt;
            }
            return wanted;
        }

        // Only values that plugin forces can change? Then FSMP keeps its file and nothing restarts.
        bool ChangeLive(int a_ch, const Tuning& a_tune)
        {
            std::shared_ptr<const Built> built;
            if (!Settings::Get().pluginForces || !Forces::Connected()) {
                return false;
            }
            auto wanted = Imagine(a_ch, a_tune, built);
            if (!wanted || !PhysicsXml::OnlyLiveChanges(built->result, *wanted)) {
                return false;
            }
            Forces::Change(wanted->live);
            std::scoped_lock lock(S().mutex);
            auto& slot = S().slots[a_ch];
            slot.lastChanged = wanted->changedValues;
            slot.lastChanges = std::move(wanted->changes);
            slot.dropNow = wanted->drop;
            slot.capped = wanted->capped;
            slot.lastApply = NowSeconds();
            slot.status = "Your tuning is on your character.";
            slot.light = Light::Good;
            return true;
        }

        void Send(int a_ch, Request a_request, int a_attempt)
        {
            Frame::RestoreSkeleton();  // FSMP takes the skeleton's own shape as the starting point
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (GamePaused() || !player || !player->Get3D()) {
                std::scoped_lock lock(S().mutex);
                auto& slot = S().slots[a_ch];
                if (!slot.pending) {
                    slot.pending = a_request;
                }
                slot.inFlight = false;
                slot.status = GamePaused() ? "Paused while RaceMenu / loading is open. It continues when you close it." : "Waiting for your character to load...";
                slot.light = Light::Waiting;
                return;
            }

            std::shared_ptr<PhysicsXml::File> file;
            RE::FormID addonID = 0;
            std::string originalPath;
            {
                std::scoped_lock lock(S().mutex);
                file = S().slots[a_ch].file;
                addonID = S().slots[a_ch].addonID;
                originalPath = S().slots[a_ch].originalPath;
            }

            if (!file || addonID == 0) {
                {
                    std::scoped_lock lock(S().mutex);
                    if (!S().slots[a_ch].pending) {
                        S().slots[a_ch].pending = a_request;  // picked up again once the file is found
                    }
                    S().slots[a_ch].inFlight = false;
                }
                if (a_ch == kBody) {
                    Discover();
                }
                return;
            }

            auto* addon = RE::TESForm::LookupByID<RE::TESObjectARMA>(addonID);
            if (!addon) {
                SetStatus(a_ch, "The physics item is gone. Press Rescan.", Light::Problem);
                Finish(a_ch);
                return;
            }

            if (!a_request.original && ChangeLive(a_ch, a_request.tune)) {
                Finish(a_ch);
                return;
            }

            std::string newPath;
            std::string keepName;
            if (a_request.original) {
                newPath = originalPath;
                std::scoped_lock lock(S().mutex);
                S().slots[a_ch].dropNow = S().slots[a_ch].dropFile;
                S().slots[a_ch].onBody = false;
            } else {
                std::uint32_t number = 0;
                std::string   tag;
                {
                    std::scoped_lock lock(S().mutex);
                    number = ++S().counter;
                    tag = S().sessionTag;
                }
                auto stem = std::filesystem::path(FileName(originalPath)).stem().string().substr(0, 40);
                std::ranges::replace_if(stem, [](unsigned char c) { return !std::isalnum(c) && c != '-' && c != '_'; }, '_');
                keepName = std::format("{}_{}_{}.xml", stem, tag, number);
                newPath = std::format("{}\\{}", kGeneratedRel, keepName);
                if (!WriteFile(a_ch, player, *file, a_request.tune, addonID, keepName)) {
                    SetStatus(a_ch, "Couldn't write the tuned file (is the Data folder read-only?).", Light::Problem);
                    Finish(a_ch);
                    return;
                }
            }

            SetStatus(a_ch, "Applying...", Light::Busy);
            std::uint32_t seq = 0;
            {
                std::scoped_lock lock(S().mutex);
                seq = ++S().slots[a_ch].sendSeq;
            }
            auto isCurrent = [seq, a_ch] {
                std::scoped_lock lock(S().mutex);
                return S().slots[a_ch].sendSeq == seq;
            };
            RunLater(8000, [seq, a_ch] {
                bool stuck = false;
                {
                    std::scoped_lock lock(S().mutex);
                    auto& slot = S().slots[a_ch];
                    stuck = slot.sendSeq == seq && slot.inFlight;
                    if (stuck) {
                        ++slot.sendSeq;  // ignore a late answer
                    }
                }
                if (stuck) {
                    SetStatus(a_ch, "FSMP didn't answer. Try again, or press Rescan.", Light::Problem);
                    Finish(a_ch);
                }
            });
            const bool sent = DynamicHDT::ReloadPhysicsFile(player, addon, newPath, [a_ch, a_request, a_attempt, newPath, isCurrent](bool a_success) {
                if (!isCurrent()) {
                    return;  // the watchdog already gave up on this one
                }
                if (a_success) {
                    std::vector<std::string> keep;
                    {
                        std::scoped_lock lock(S().mutex);
                        auto& slot = S().slots[a_ch];
                        slot.tuningActive = !a_request.original;
                        slot.onBody = !a_request.original;
                        slot.activeFile = newPath;
                        slot.lastApply = NowSeconds();
                        slot.status = a_request.original ? "Showing the original physics." : "Your tuning is on your character.";
                        slot.light = Light::Good;
                        for (const auto& other : S().slots) {
                            keep.push_back(FileName(other.activeFile));
                        }
                    }
                    CleanGenerated(keep);
                    logger::info("Switched {} physics to {}", a_ch == kSoftbody ? "softbody" : "body", newPath);
                    Finish(a_ch);
                } else if (a_attempt < kMaxRetries) {
                    SetStatus(a_ch, "The physics item isn't ready yet, trying again...", Light::Busy);
                    RunLater(1500, [a_ch, a_request, a_attempt, isCurrent] {
                        if (isCurrent()) {
                            Send(a_ch, a_request, a_attempt + 1);
                        }
                    });
                } else {
                    SetStatus(a_ch, "FSMP didn't accept the change. Try Rescan, or check that the body's SMP physics is on.", Light::Problem);
                    logger::warn("ReloadPhysicsFile failed for {}", newPath);
                    Finish(a_ch);
                }
            });
            if (!sent) {
                SetStatus(a_ch, "Couldn't reach FSMP's DynamicHDT functions. Is FSMP (Faster HDT-SMP) installed?", Light::Problem);
                Finish(a_ch);
            }
        }

        void ProcessPending(int a_ch)
        {
            std::optional<Request> request;
            {
                std::scoped_lock lock(S().mutex);
                auto& slot = S().slots[a_ch];
                if (slot.inFlight || !slot.pending) {
                    return;
                }
                if (a_ch == kSoftbody && !slot.file) {
                    return;  // waits until SOFTBODY's physics shows up
                }
                request = std::move(slot.pending);
                slot.pending.reset();
                slot.inFlight = true;
            }
            Send(a_ch, *request, 0);
        }

        void Queue(int a_ch, Request a_request, bool a_remember)
        {
            {
                std::scoped_lock lock(S().mutex);
                auto& slot = S().slots[a_ch];
                slot.pending = a_request;
                if (a_remember) {  // you asked for it: start fresh with the watcher
                    slot.active = a_request;
                    slot.refits.clear();
                    slot.restUntil = 0.0;
                    slot.fight.clear();
                }
            }
            RunOnMain([a_ch] { ProcessPending(a_ch); });
        }

        // Put back whatever should be active (after RaceMenu, re-equip, loading).
        void Restore(int a_ch)
        {
            std::optional<Request> active;
            {
                std::scoped_lock lock(S().mutex);
                S().slots[a_ch].fixing = false;
                S().slots[a_ch].onBody = false;  // our file isn't there any more, or doesn't fit the body: make a new one
                active = S().slots[a_ch].active;
            }
            if (active && !active->original) {
                Queue(a_ch, *active, false);
            }
        }

        void RestoreAll()
        {
            for (int ch = 0; ch < kChannels; ++ch) {
                {
                    std::scoped_lock lock(S().mutex);
                    S().slots[ch].refits.clear();
                    S().slots[ch].restUntil = 0.0;
                    S().slots[ch].fight.clear();
                }
                Restore(ch);
            }
        }

        // ------------------------------------------------------------------
        // Physics in RaceMenu
        //
        // FSMP looks every frame if the game is paused, and stops all physics if it is. One un-pause when RaceMenu opens is
        // not enough: overlays add their own pause (PrismaUI raises the game's pause counter directly, without a menu
        // flag), so physics would stop and start all the time. That's why this runs every frame while RaceMenu is open.
        // What others added is not given back afterwards: PrismaUI only un-counts its pause if the counter is above 0, so
        // giving it back could leave the game frozen for good. RepairPauseCount catches plugins that don't check.
        // Everything here runs on the game's main thread.
        // ------------------------------------------------------------------
        struct RaceLive
        {
            bool              on = false;
            bool              touchedMenu = false;   // RaceMenu's own pause flag was removed
            std::atomic<bool> queued = false;
            std::atomic<bool> running = false;
            // for the log
            int               logged = 0;
            int               pauses = 0;
            int               noTime = 0;
            int               frames = 0;
            int               rebuilds = 0;
            double            report = 0.0;
            const void*       body = nullptr;
            int               turns = 0, roots = 0;
            float             maxTurn = 0.0f;
            const void*       top = nullptr;
            RE::NiMatrix3     facing;
            bool              known = false;
        };

        RaceLive g_race;

        std::string MenuName(RE::UI* a_ui, const RE::IMenu* a_menu)
        {
            for (auto& [name, entry] : a_ui->menuMap) {
                if (entry.menu.get() == a_menu) {
                    return name.c_str();
                }
            }
            return "?";
        }

        // these may pause: you're reading or typing something, or the game is busy
        bool MayPause(const std::string& a_name)
        {
            return a_name == RE::Console::MENU_NAME || a_name == RE::LoadingMenu::MENU_NAME || a_name == RE::MainMenu::MENU_NAME ||
                   a_name == RE::JournalMenu::MENU_NAME || a_name == RE::MessageBoxMenu::MENU_NAME;
        }

        void NotePause(const std::string& a_what)
        {
            ++g_race.pauses;
            if (g_race.logged < 12) {
                ++g_race.logged;
                logger::info("RaceMenu: removed a pause ({})", a_what);
            }
        }

        // a pause taken back twice makes the counter wrap around below 0, and the game would think it's paused forever
        void RepairPauseCount()
        {
            auto* ui = RE::UI::GetSingleton();
            if (ui && static_cast<std::int32_t>(ui->numPausesGame) < 0) {
                logger::info("Repaired the game's pause counter (it was {})", static_cast<std::int32_t>(ui->numPausesGame));
                ui->numPausesGame = 0;
            }
        }

        void StopRaceLive()
        {
            if (!g_race.on) {
                return;
            }
            g_race.on = false;
            if (auto* ui = RE::UI::GetSingleton()) {
                RepairPauseCount();
                auto menu = ui->IsMenuOpen(RE::RaceSexMenu::MENU_NAME) ? ui->GetMenu(RE::RaceSexMenu::MENU_NAME) : nullptr;
                if (menu && g_race.touchedMenu && !menu->menuFlags.all(RE::IMenu::Flag::kPausesGame)) {
                    menu->menuFlags.set(RE::IMenu::Flag::kPausesGame);  // you switched it off with RaceMenu still open
                    ++ui->numPausesGame;
                    if (auto* main = RE::Main::GetSingleton()) {
                        main->GetRuntimeData().freezeTime = true;
                    }
                }
            }
            logger::info("RaceMenu: live physics off");
            g_race.touchedMenu = false;
            std::scoped_lock lock(S().mutex);
            S().raceMenuLive = false;
        }

        std::string CameraNote()
        {
            auto* camera = RE::PlayerCamera::GetSingleton();
            if (!camera || !camera->currentState) {
                return "";
            }
            return std::format(", camera state {}, weapon {}", static_cast<int>(camera->currentState->id), camera->GetRuntimeData2().isWeapSheathed ? "away" : "drawn");
        }

        // Fast turns and rebuilt skeletons make FSMP restart its physics. (Frame.cpp watches the bones themselves.)
        void WatchBones(RE::PlayerCharacter* a_player)
        {
            auto* root = a_player->Get3D(false);
            if (!root) {
                return;
            }
            const RE::NiAVObject* top = root;
            while (top->parent) {
                top = top->parent;
            }
            g_race.roots += g_race.known && top != g_race.top ? 1 : 0;
            g_race.top = top;
            if (auto* npc = root->GetObjectByName("NPC")) {
                if (g_race.known) {
                    float same = 0.0f;
                    for (int r = 0; r < 3; ++r) {
                        for (int c = 0; c < 3; ++c) {
                            same += npc->world.rotate.entry[r][c] * g_race.facing.entry[r][c];
                        }
                    }
                    const float degrees = std::acos(std::clamp((same - 1.0f) * 0.5f, -1.0f, 1.0f)) * 57.2958f;
                    g_race.maxTurn = std::max(g_race.maxTurn, degrees);
                    g_race.turns += degrees > 9.0f ? 1 : 0;  // FSMP: 10 radians per second = 9.5 degrees per frame at 60 FPS
                }
                g_race.facing = npc->world.rotate;
                g_race.known = true;
            }
        }

        // once per frame, inside the game's update and before FSMP checks for a pause
        void RaceLiveFrame()
        {
            const auto& settings = Settings::Get();
            auto*       ui = RE::UI::GetSingleton();
            auto*       main = RE::Main::GetSingleton();
            if (!ui || !main || !RaceMenuOpen() || !settings.raceMenuKeep || !settings.raceMenuLive || ui->IsMenuOpen(RE::LoadingMenu::MENU_NAME)) {
                StopRaceLive();
                return;
            }
            if (!g_race.on) {
                g_race.on = true;
                g_race.logged = g_race.pauses = g_race.noTime = g_race.frames = g_race.rebuilds = 0;
                g_race.report = NowSeconds();
                g_race.body = nullptr;
                g_race.known = false;
                g_race.turns = g_race.roots = 0;
                g_race.maxTurn = 0.0f;
                logger::info("RaceMenu: live physics on ({})", Frame::CanRunPaused() ? "the game stays paused, only the physics runs" : "the whole game is un-paused");
                Frame::StartRecording(4.0f, 10.0f, "racemenu");
                std::scoped_lock lock(S().mutex);
                S().raceMenuLive = true;
            }

            // Normal case: the game stays paused, and only FSMP is told that it isn't (see Frame.cpp). The un-pausing below is
            // for setups where that isn't possible. It lets the whole world run behind RaceMenu, which stops your character
            // from turning.
            const bool unpause = !Frame::CanRunPaused();

            // 1. menus that ask for a pause
            int allowed = 0;
            if (unpause) for (auto& entry : ui->menuStack) {
                auto* menu = entry.get();
                if (!menu || !menu->menuFlags.all(RE::IMenu::Flag::kPausesGame)) {
                    continue;
                }
                const auto name = MenuName(ui, menu);
                if (MayPause(name)) {
                    ++allowed;
                    continue;
                }
                // without the flag, closing it doesn't un-count a pause that is already gone
                menu->menuFlags.reset(RE::IMenu::Flag::kPausesGame);
                --ui->numPausesGame;
                g_race.touchedMenu |= name == RE::RaceSexMenu::MENU_NAME;
                NotePause(name);
            }
            // 2. whatever is left was counted by a plugin directly (or taken back by one: then it's too low)
            const int extra = unpause ? static_cast<std::int32_t>(ui->numPausesGame) - allowed : 0;
            if (extra != 0) {
                ui->numPausesGame = static_cast<std::uint32_t>(allowed);
                if (extra > 0) {
                    NotePause("counted directly by another plugin, for example PrismaUI");
                }
            }
            // 3. frozen time
            if (unpause && allowed == 0 && main->GetRuntimeData().freezeTime) {
                main->GetRuntimeData().freezeTime = false;
                if (extra <= 0) {
                    NotePause("frozen time");
                }
            }

            // what the log needs to tell the possible causes apart
            ++g_race.frames;
            if (auto* timer = RE::BSTimer::GetSingleton(); timer && timer->realTimeDelta <= 0.0f) {
                ++g_race.noTime;
            }
            if (auto* player = RE::PlayerCharacter::GetSingleton()) {
                const void* body = player->Get3D(false);
                if (g_race.body && body != g_race.body) {
                    ++g_race.rebuilds;
                }
                g_race.body = body;
                WatchBones(player);
            }
            if (const auto now = NowSeconds(); now - g_race.report >= 5.0) {
                logger::info("RaceMenu, last {:.0f} s: {} frames, {} pauses removed, {} frames without time, character rebuilt {}x, {} menus may pause",
                    now - g_race.report, g_race.frames, g_race.pauses, g_race.noTime, g_race.rebuilds, allowed);
                {
                    std::scoped_lock lock(S().mutex);
                    S().racePauses = g_race.pauses;
                }
                g_race.report = now;
                g_race.frames = g_race.pauses = g_race.noTime = g_race.rebuilds = 0;
                logger::info("          big turns {} (fastest {:.2f} degrees per frame), 3D root changed {}x{}", g_race.turns, g_race.maxTurn, g_race.roots, CameraNote());
                if (g_race.turns > 0) {
                    logger::info("          Those turns are faster than FSMP's 'Limit Rotations' allows. If physics flickers, switch that off in FSMP's own menu.");
                }
                g_race.turns = g_race.roots = 0;
                g_race.maxTurn = 0.0f;
            }
        }

        // SKSE runs queued tasks once per frame. This keeps exactly one waiting for as long as RaceMenu is open.
        void StartRaceLive()
        {
            if (g_race.running.exchange(true)) {
                return;
            }
            std::thread([] {
                using namespace std::chrono_literals;
                int closed = 0;
                while (closed < 3) {
                    if (!g_race.queued.exchange(true)) {
                        RunOnMain([] {
                            RaceLiveFrame();
                            g_race.queued = false;
                        });
                    }
                    std::this_thread::sleep_for(2ms);
                    if (!g_raceOpen.load() && !g_race.queued.load()) {
                        ++closed;  // a few more rounds, so the pauses are given back
                    }
                }
                g_race.running = false;
                if (g_raceOpen.load()) {
                    StartRaceLive();  // opened again in the meantime
                }
            }).detach();
        }

        // ------------------------------------------------------------------
        // The watcher: is our file still on the character, and which file does the body use now?
        // Every 3 seconds (every second in RaceMenu). It only asks FSMP one question, so it costs nothing.
        // ------------------------------------------------------------------
        constexpr std::size_t kMaxRefits = 4;        // put our file back at most this often...
        constexpr double      kRefitWindow = 40.0;   // ...within this many seconds
        constexpr double      kRest = 60.0;          // then leave it alone for this long

        void OnCurrentFile(int a_ch, RE::FormID a_addon, const std::string& a_path)
        {
            bool        search = false;
            bool        refit = false;
            std::string adopt;
            {
                std::scoped_lock lock(S().mutex);
                auto& slot = S().slots[a_ch];
                if (slot.addonID != a_addon || !slot.file || slot.inFlight || slot.pending || slot.fixing) {
                    return;
                }
                if (a_path.empty()) {
                    // taken off, or the body is being rebuilt right now
                    if (++slot.missing >= 3) {
                        slot.missing = 0;
                        search = true;
                    }
                } else {
                    slot.missing = 0;
                    if (!IsOurFile(a_path)) {
                        if (SamePath(a_path) != SamePath(slot.originalPath)) {
                            adopt = a_path;  // another mod picked a different file: that's the new base
                        }
                        refit = slot.active && !slot.active->original;
                    }
                }
            }
            if (!adopt.empty()) {
                logger::info("The {} physics file is now {}", a_ch == kSoftbody ? "softbody" : "body", adopt);
                auto file = PhysicsXml::Load(adopt);
                const bool fits = file->error.empty() && file->BodyBones() >= kMinBodyBones && PhysicsXml::IsSoftbody(*file) == (a_ch == kSoftbody);
                std::scoped_lock lock(S().mutex);
                S().originals[a_addon] = adopt;
                if (fits) {
                    auto& slot = S().slots[a_ch];
                    slot.originalPath = adopt;
                    slot.file = file;
                    slot.shapesInspected = false;
                    slot.tuningActive = false;
                } else {
                    search = true;  // something else entirely (e.g. switched to SOFTBODY): look again
                    refit = false;
                }
            }
            if (refit) {
                std::scoped_lock lock(S().mutex);
                auto&      slot = S().slots[a_ch];
                const auto now = NowSeconds();
                while (!slot.refits.empty() && now - slot.refits.front() > kRefitWindow) {
                    slot.refits.pop_front();
                }
                if (now < slot.restUntil) {
                    refit = false;
                } else if (slot.refits.size() >= kMaxRefits) {
                    // every reload restarts the physics, so an endless tug of war would look like broken physics
                    refit = false;
                    slot.refits.clear();
                    slot.restUntil = now + kRest;
                    slot.fight = a_path;
                    slot.tuningActive = false;
                    slot.status = std::format("Something keeps switching your physics back to {}. Your tuning rests for a minute so the physics isn't "
                                              "restarted all the time. (In RaceMenu this is normal while you drag sliders.)", FileName(a_path));
                    slot.light = Light::Problem;
                    logger::warn("Re-applied {} times in {:.0f} s, something keeps setting {}. Resting for {:.0f} s.", kMaxRefits, kRefitWindow, a_path, kRest);
                } else {
                    slot.refits.push_back(now);
                    slot.fixing = true;
                    logger::info("The physics file was reset to {}, putting the tuning back{}", a_path, RaceMenuOpen() ? " (RaceMenu is open)" : "");
                }
            }
            if (refit) {
                // In RaceMenu every rebuild resets the file. Wait longer each time, so it settles instead of restarting over and over.
                int wait = 700;
                if (RaceMenuOpen()) {
                    std::scoped_lock lock(S().mutex);
                    const auto times = std::max<std::size_t>(S().slots[a_ch].refits.size(), 1);
                    wait = std::min(DelayMs() * (1 << (times - 1)), 10000);
                }
                RunLater(wait, [a_ch] { Restore(a_ch); });
            }
            if (search) {
                Discover(0, true);
            }
        }

        // Your body can change without a new physics file: RaceMenu sliders, weight, body morphs. Then the weight has to follow.
        // It waits until you let go of the slider, because every change restarts the physics.
        void CheckSize(RE::Actor* a_player)
        {
            std::shared_ptr<const PhysicsXml::File> file;
            RE::FormID                              addon = 0;
            {
                std::scoped_lock lock(S().mutex);
                auto& slot = S().slots[kBody];
                if (!slot.file || !slot.active || slot.active->original || !slot.active->tune.size.enabled || slot.inFlight || slot.pending || slot.fixing) {
                    return;
                }
                file = slot.file;
                addon = slot.addonID;
            }
            const auto now = BodySize::Measure(a_player, *file, addon);
            bool       changed = false, steady = true;
            {
                std::scoped_lock lock(S().mutex);
                for (int i = 0; i < kPartCount; ++i) {
                    if (now[i] > 50.0 && S().usedSizes[i] > 50.0) {
                        changed |= std::abs(now[i] / S().usedSizes[i] - 1.0) > 0.03;
                        steady &= S().seenSizes[i] > 0.0 && std::abs(now[i] / S().seenSizes[i] - 1.0) < 0.005;
                    }
                }
                S().seenSizes = now;
            }
            if (changed && steady) {
                logger::info("Your size changed (breasts now {:.0f} ml, butt {:.0f} ml): adjusting the weight", now[0], now[1]);
                Restore(kBody);
            }
        }

        void Watch(std::uint32_t a_id)
        {
            RE::FormID addons[kChannels]{};
            bool       search = false;
            {
                std::scoped_lock lock(S().mutex);
                if (S().watch != a_id) {
                    return;  // a newer loop took over
                }
                for (int ch = 0; ch < kChannels; ++ch) {
                    addons[ch] = S().slots[ch].file ? S().slots[ch].addonID : 0;
                }
                // nothing found, or SOFTBODY is installed but not on you: look again now and then (you may switch it on)
                const bool wanting = (!addons[kBody] && !addons[kSoftbody]) || (!S().softPlugin.empty() && !addons[kSoftbody]);
                search = wanting && !S().discovering && NowSeconds() - S().lastSearch > 15.0;
            }
            RunLater(RaceMenuOpen() ? 700 : 3000, [a_id] { Watch(a_id); });
            RepairPauseCount();

            auto* player = RE::PlayerCharacter::GetSingleton();
            if (GamePaused() || !player || !player->Get3D()) {
                return;
            }
            CheckSize(player);
            for (int ch = 0; ch < kChannels; ++ch) {
                auto* addon = addons[ch] ? RE::TESForm::LookupByID<RE::TESObjectARMA>(addons[ch]) : nullptr;
                if (addon) {
                    DynamicHDT::QueryCurrentPhysicsFile(player, addon, [ch, id = addons[ch]](std::string a_path) {
                        RunOnMain([ch, id, path = std::move(a_path)] { OnCurrentFile(ch, id, path); });
                    });
                }
            }
            if (search) {
                Discover(0, true);
            }
        }

        // ------------------------------------------------------------------
        // Game events
        // ------------------------------------------------------------------

        class Events :
            public RE::BSTEventSink<RE::MenuOpenCloseEvent>,
            public RE::BSTEventSink<RE::TESEquipEvent>
        {
        public:
            static Events* Get()
            {
                static Events instance;
                return &instance;
            }

            RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
            {
                if (a_event && a_event->menuName == RE::RaceSexMenu::MENU_NAME) {
                    const bool keep = Settings::Get().raceMenuKeep;
                    g_paused = a_event->opening && !keep;
                    g_raceOpen = a_event->opening;
                    if (a_event->opening) {
                        StartRaceLive();  // does nothing unless you switched on physics in RaceMenu
                    }
                    if (!a_event->opening) {
                        Frame::RestoreSkeleton();
                        // RaceMenu rebuilds your character, which resets the physics file. Put the tuning back.
                        RunLater(DelayMs(), RestoreAll);
                    }
                }
                return RE::BSEventNotifyControl::kContinue;
            }

            RE::BSEventNotifyControl ProcessEvent(const RE::TESEquipEvent* a_event, RE::BSTEventSource<RE::TESEquipEvent>*) override
            {
                if (!a_event || !a_event->actor || !a_event->equipped) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                if (a_event->actor.get() != RE::PlayerCharacter::GetSingleton()) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                for (int ch = 0; ch < kChannels; ++ch) {
                    RE::FormID armorID = 0;
                    {
                        std::scoped_lock lock(S().mutex);
                        armorID = S().slots[ch].armorID;
                    }
                    if (armorID != 0 && a_event->baseObject == armorID) {
                        // the physics item was put on again, which resets its physics file
                        RunLater(1500, [ch] { Restore(ch); });
                    }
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
            S().sessionTag = std::format("{:x}", std::chrono::duration_cast<std::chrono::seconds>(now).count() & 0xFFFFFF);
            S().mode = Settings::Get().mode;
            S().slots[kBody].saved = Settings::Get().saved;
            S().slots[kSoftbody].saved = Settings::Get().softbody;
            S().normal = Settings::Get().sizeNormal;
            // which related mods are in the load order
            if (auto* data = RE::TESDataHandler::GetSingleton()) {
                for (auto* mod : data->files) {
                    const std::string name = mod ? std::string(mod->fileName) : std::string();
                    if (name.empty() || (!data->LookupLoadedModByName(name) && !data->LookupLoadedLightModByName(name))) {
                        continue;
                    }
                    const auto lower = Lower(name);
                    if (S().softPlugin.empty() && (lower.find("softbody") != std::string::npos || lower.starts_with("hdt smp object"))) {
                        S().softPlugin = name;
                    }
                    if (lower.find("shapephysics") != std::string::npos || lower.find("shape physics") != std::string::npos) {
                        S().shapePhysics = name;
                    }
                }
            }
        }
        CleanGenerated({});
        {
            auto cbpc = Cbpc::LoadAll();
            std::scoped_lock lock(S().mutex);
            S().cbpcFiles.assign(cbpc.begin(), cbpc.end());
        }

        if (auto* ui = RE::UI::GetSingleton()) {
            static_cast<RE::BSTEventSource<RE::MenuOpenCloseEvent>*>(ui)->AddEventSink(static_cast<RE::BSTEventSink<RE::MenuOpenCloseEvent>*>(Events::Get()));
        }
        if (auto* events = RE::ScriptEventSourceHolder::GetSingleton()) {
            static_cast<RE::BSTEventSource<RE::TESEquipEvent>*>(events)->AddEventSink(static_cast<RE::BSTEventSink<RE::TESEquipEvent>*>(Events::Get()));
        }
        logger::info("Tuner ready");
    }

    void OnGameLoaded()
    {
        std::uint32_t watch = 0;
        {
            std::scoped_lock lock(S().mutex);
            for (auto& slot : S().slots) {
                const auto saved = slot.saved;
                const auto seq = slot.sendSeq + 1;  // answers from before the load don't count
                slot = Slot{};
                slot.saved = saved;
                slot.sendSeq = seq;
                if (S().mode == Mode::Player && saved != Tuning{}) {
                    slot.active = Request{ false, saved };
                    slot.pending = slot.active;
                }
                slot.status = "Waiting for your character to load...";
            }
            S().discovering = false;
            S().hasMeasured = false;
            S().measured = {};
            watch = ++S().watch;
        }
        // give the body and FSMP a moment to build their physics
        RunLater(4000, [] { Discover(); });
        RunLater(12000, [watch] { Watch(watch); });
    }

    namespace
    {
        void FillView(View& a_out, const Slot& a_slot)
        {
            a_out.status = a_slot.status;
            a_out.light = a_slot.light;
            a_out.sourcePath = a_slot.originalPath;
            a_out.sourceFile = FileName(a_slot.originalPath);
            a_out.file = a_slot.file;
            a_out.addonID = a_slot.addonID;
            a_out.tuningActive = a_slot.tuningActive;
            a_out.lastChangedValues = a_slot.lastChanged;
            a_out.lastChanges = a_slot.lastChanges;
            a_out.lastApplySeconds = a_slot.lastApply;
            a_out.activeFile = a_slot.activeFile;
            a_out.dropFile = a_slot.dropFile;
            a_out.dropNow = a_slot.dropNow;
            a_out.capped = a_slot.capped;
            a_out.downOf = a_slot.downOf;
            a_out.fight = a_slot.fight;
            a_out.shapeReports = a_slot.shapeReports;
            a_out.shapesInspected = a_slot.shapesInspected;
            auto* addon = a_slot.addonID ? RE::TESForm::LookupByID<RE::TESObjectARMA>(a_slot.addonID) : nullptr;
            if (addon) {
                auto* player = RE::PlayerCharacter::GetSingleton();
                auto* base = player ? player->GetActorBase() : nullptr;
                const int sex = base && base->GetSex() == RE::SEX::kFemale ? 1 : 0;
                const char* model = addon->bipedModels[sex].GetModel();
                if (!model || !*model) {
                    model = addon->bipedModels[1 - sex].GetModel();
                }
                a_out.physicsModel = model ? model : "";
                if (auto* armor = a_slot.armorID ? RE::TESForm::LookupByID<RE::TESObjectARMO>(a_slot.armorID) : nullptr) {
                    a_out.physicsItem = armor->GetName() && *armor->GetName() ? armor->GetName() : std::format("{:08X}", a_slot.armorID);
                }
            }
        }
    }

    FrameInfo GetFrameInfo()
    {
        std::scoped_lock lock(S().mutex);
        const auto& slot = S().slots[kBody];
        return { slot.file, slot.tuningActive && slot.file, slot.activeFile, slot.inFlight || slot.pending || slot.fixing };
    }

    bool PhysicsDespitePause()
    {
        const auto& settings = Settings::Get();
        auto*       ui = RE::UI::GetSingleton();
        if (!ui || !g_raceOpen || !settings.raceMenuKeep || !settings.raceMenuLive || !RaceMenuOpen()) {
            return false;
        }
        for (const auto name : { RE::LoadingMenu::MENU_NAME, RE::MainMenu::MENU_NAME, RE::Console::MENU_NAME, RE::JournalMenu::MENU_NAME, RE::MessageBoxMenu::MENU_NAME }) {
            if (ui->IsMenuOpen(name)) {
                return false;  // a real pause
            }
        }
        return true;
    }

    bool InRaceMenu()
    {
        return g_raceOpen;
    }

    Snapshot GetSnapshot()
    {
        std::scoped_lock lock(S().mutex);
        Snapshot snap;
        FillView(snap, S().slots[kBody]);
        FillView(snap.soft, S().slots[kSoftbody]);
        snap.softPlugin = S().softPlugin;
        snap.shapePhysics = S().shapePhysics;
        snap.paused = g_paused.load();
        snap.raceMenuOpen = RaceMenuOpen();
        snap.raceMenuLive = S().raceMenuLive;
        snap.racePauses = S().racePauses;
        snap.cbpcFiles = S().cbpcFiles;
        snap.cbpcStatus = S().cbpcStatus;
        snap.measured = S().measured;
        snap.normal = S().normal;
        snap.scale = S().scale;
        snap.hasMeasured = S().hasMeasured;
        snap.support = S().support;
        return snap;
    }

    void ReportFps(float a_fps)
    {
        // smoothed, so one hiccup doesn't change your physics
        if (a_fps > 1.0f) {
            g_fps = g_fps.load() * 0.98f + a_fps * 0.02f;
        }
    }

    float CapPerMass()
    {
        // FSMP calculates once per frame, but never less than 60 times per second
        const float steps = std::round(std::clamp(g_fps.load(), 60.0f, 240.0f) / 10.0f) * 10.0f;
        return steps * steps / 16.0f;
    }

    void Apply(const Tuning& a_tuning, Channel a_channel)
    {
        Queue(a_channel, Request{ false, a_tuning }, true);
    }

    void Preview(const Tuning& a_tuning)
    {
        static std::mutex            mutex;
        static std::optional<Tuning> next;
        {
            std::scoped_lock lock(mutex);
            const bool waiting = next.has_value();
            next = a_tuning;  // only the newest one counts
            if (waiting) {
                return;
            }
        }
        RunOnMain([] {
            std::optional<Tuning> tune;
            {
                std::scoped_lock lock(mutex);
                tune.swap(next);
            }
            std::shared_ptr<const Built> built;
            if (!tune) {
                return;
            }
            const auto wanted = Imagine(kBody, *tune, built);
            // these change how strong the springs are: a preview would lie, so they wait until you let go
            if (wanted && built->tune.size.swing == tune->size.swing && built->tune.size.after == tune->size.after && built->tune.size.effect == tune->size.effect) {
                Forces::Change(wanted->live);
            }
        });
    }

    float Stretch()
    {
        std::scoped_lock lock(S().mutex);
        const auto& slot = S().slots[kBody];
        return slot.tuningActive && slot.active && !slot.active->original && slot.active->tune.size.enabled ? slot.active->tune.size.stretch : 0.0f;
    }

    void ApplyBoth(const Tuning& a_body, const Tuning& a_soft)
    {
        Apply(a_body, kBody);
        Apply(a_soft, kSoftbody);
    }

    void ShowOriginal()
    {
        Queue(kBody, Request{ true, {} }, true);
        Queue(kSoftbody, Request{ true, {} }, true);
    }

    void Rescan()
    {
        {
            std::scoped_lock lock(S().mutex);
            for (auto& slot : S().slots) {
                slot.file.reset();
                slot.addonID = 0;
                slot.armorID = 0;
                slot.refits.clear();
                slot.restUntil = 0.0;
                slot.fight.clear();
                if (slot.active && !slot.pending) {
                    slot.pending = slot.active;  // re-apply after the file is found again
                }
            }
        }
        RunOnMain([] { Discover(); });

        auto cbpc = Cbpc::LoadAll();
        std::scoped_lock lock(S().mutex);
        S().cbpcFiles.assign(cbpc.begin(), cbpc.end());
    }

    void SetMode(Mode a_mode, const Tuning& a_body, const Tuning& a_soft)
    {
        {
            std::scoped_lock lock(S().mutex);
            S().mode = a_mode;
        }
        SetSaved(a_body, a_soft);
        if (a_mode == Mode::Off) {
            ShowOriginal();
        } else {
            ApplyBoth(a_body, a_soft);
        }
    }

    void SetSaved(const Tuning& a_body, const Tuning& a_soft)
    {
        std::scoped_lock lock(S().mutex);
        S().slots[kBody].saved = a_body;
        S().slots[kSoftbody].saved = a_soft;
    }

    void ApplyCbpc(std::shared_ptr<const Cbpc::File> a_file, const CbpcTunes& a_tunes)
    {
        if (!a_file) {
            return;
        }
        RunOnMain([a_file, a_tunes] {
            const int changed = Cbpc::Write(*a_file, a_tunes);
            std::string status;
            if (changed < 0) {
                status = std::format("Couldn't write {}. See the log.", a_file->name);
            } else {
                Cbpc::ReloadInGame();
                status = std::format("{}: {} values changed, CBPC reloaded.", a_file->name, changed);
            }
            std::scoped_lock lock(S().mutex);
            S().cbpcStatus = std::move(status);
        });
    }

    void RestoreCbpc(std::shared_ptr<const Cbpc::File> a_file)
    {
        if (!a_file) {
            return;
        }
        RunOnMain([a_file] {
            const bool ok = Cbpc::Restore(*a_file);
            if (ok) {
                Cbpc::ReloadInGame();
            }
            std::scoped_lock lock(S().mutex);
            S().cbpcStatus = ok ? std::format("{} is back to its original values.", a_file->name) : std::format("Couldn't restore {}. See the log.", a_file->name);
        });
    }

    void UseCurrentSizeAsNormal()
    {
        RunOnMain([] {
            {
                std::scoped_lock lock(S().mutex);
                for (int i = 0; i < kPartCount; ++i) {
                    if (S().measured[i] > 0.0) {
                        S().normal[i] = S().measured[i];
                    }
                }
            }
            RestoreAll();
        });
    }

    void MeasureAgain()
    {
        RunOnMain([] {
            auto* player = RE::PlayerCharacter::GetSingleton();
            for (int ch = 0; ch < kChannels; ++ch) {
                std::shared_ptr<PhysicsXml::File> file;
                std::optional<Request>            active;
                RE::FormID                        addon = 0;
                {
                    std::scoped_lock lock(S().mutex);
                    file = S().slots[ch].file;
                    active = S().slots[ch].active;
                    addon = S().slots[ch].addonID;
                }
                if (!player || !file) {
                    continue;
                }
                if (active && !active->original) {
                    Queue(ch, *active, false);  // applying measures the body first
                    continue;
                }
                const auto measured = BodySize::Measure(player, *file, addon);
                std::scoped_lock lock(S().mutex);
                for (int i = 0; i < kPartCount; ++i) {
                    if (measured[i] > 0.0) {
                        S().measured[i] = measured[i];
                        S().hasMeasured = true;
                    }
                }
                S().scale = BodySize::ComputeScale(S().measured, S().normal, S().slots[kBody].saved.size);
            }
        });
    }

    BodySize::Sizes NormalSize()
    {
        std::scoped_lock lock(S().mutex);
        return S().normal;
    }

    void SetNormalSize(const BodySize::Sizes& a_normal)
    {
        std::scoped_lock lock(S().mutex);
        S().normal = a_normal;
    }

    void InspectShapes(std::vector<std::string> a_extraMeshes, Channel a_channel)
    {
        RunOnMain([extra = std::move(a_extraMeshes), a_channel] {
            std::shared_ptr<PhysicsXml::File> file;
            RE::FormID                        addon = 0;
            {
                std::scoped_lock lock(S().mutex);
                file = S().slots[a_channel].file;
                addon = S().slots[a_channel].addonID;
            }
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (!file || !player) {
                return;
            }
            auto reports = BodySize::InspectShapes(player, *file, extra, addon);
            std::scoped_lock lock(S().mutex);
            S().slots[a_channel].shapeReports = std::move(reports);
            S().slots[a_channel].shapesInspected = true;
        });
    }
}
