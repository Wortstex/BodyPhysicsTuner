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

        struct State
        {
            std::mutex mutex;

            // what we tune
            RE::FormID                         addonID = 0;  // the armor addon that carries the body physics
            RE::FormID                         armorID = 0;  // the armor it belongs to (for equip events)
            std::string                        originalPath;
            std::shared_ptr<PhysicsXml::File>  file;
            std::unordered_map<RE::FormID, std::string> originals;  // addon -> its untouched file

            // what should be on the character right now (re-applied after RaceMenu / re-equip)
            std::optional<Request> active;
            std::optional<Request> pending;
            bool                   inFlight = false;
            bool                   discovering = false;

            Mode   mode = Mode::Player;
            Tuning saved{};

            int         lastChanged = 0;
            std::vector<std::string> lastChanges;
            double      lastApply = 0.0;
            std::string activeFile;
            bool        raceMenuWatch = false;   // a RaceMenu watcher loop is running
            bool        raceMenuLive = false;    // we un-paused RaceMenu
            std::vector<BodySize::ShapeReport> shapeReports;
            bool        shapesInspected = false;
            bool        raceMenuWatchTick = false;
            bool        raceMenuFixing = false;  // a re-apply is already scheduled

            std::vector<std::shared_ptr<const Cbpc::File>> cbpcFiles;
            std::string cbpcStatus;

            BodySize::Sizes measured{};
            BodySize::Sizes normal{};
            BodySize::Scale scale{};
            bool            hasMeasured = false;

            std::string status = "Waiting for a game to be loaded.";
            Light       light = Light::Waiting;
            bool        tuningActive = false;

            std::string   sessionTag;
            std::uint32_t counter = 0;
            std::uint32_t sendSeq = 0;  // identifies the change that is waiting for FSMP's answer
        };

        State& S()
        {
            static State state;
            return state;
        }

        std::atomic<bool> g_paused{ false };

        void SetStatus(std::string a_text, Light a_light)
        {
            std::scoped_lock lock(S().mutex);
            S().status = std::move(a_text);
            S().light = a_light;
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

        void CleanGenerated(const std::string& a_keepName)
        {
            std::error_code ec;
            if (!std::filesystem::exists(GeneratedDir(), ec)) {
                return;
            }
            for (const auto& entry : std::filesystem::directory_iterator(GeneratedDir(), ec)) {
                if (entry.path().extension() == ".xml" && entry.path().filename().string() != a_keepName) {
                    std::filesystem::remove(entry.path(), ec);
                }
            }
        }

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

        void ProcessPending();

        void FinishDiscover(std::vector<Found> a_found)
        {
            struct Candidate
            {
                Found                             found;
                std::string                       original;
                std::shared_ptr<PhysicsXml::File> file;
                int                               score = -1;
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
                logger::info("Physics item {:08X}: {} (score {})", candidate.found.addonID, candidate.original, candidate.score);
            }

            auto best = std::ranges::max_element(candidates, {}, &Candidate::score);
            if (best == candidates.end()) {
                SetStatus("No body physics found on your character. Turn on your body's SMP physics (for 3BA: its physics toggle), then press Rescan.", Light::Problem);
                std::scoped_lock lock(S().mutex);
                S().discovering = false;
                return;
            }
            if (best->score < 0) {
                SetStatus(best->file->error, Light::Problem);
            } else if (best->score == 0) {
                SetStatus(std::format("Found {}, but it has no breast/butt/belly bones. Is the body's SMP physics turned on?", FileName(best->original)), Light::Problem);
            }

            const bool usable = best->score > 0;
            {
                std::scoped_lock lock(S().mutex);
                S().discovering = false;
                if (usable) {
                    S().addonID = best->found.addonID;
                    S().armorID = best->found.armorID;
                    S().originalPath = best->original;
                    S().file = best->file;
                    S().status = std::format("Found your body physics: {}", FileName(best->original));
                    S().light = Light::Good;
                }
            }
            if (usable) {
                RunOnMain(ProcessPending);  // carry on with whatever the menu asked for
            }
        }

        void Discover(int a_attempt = 0)
        {
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (GamePaused() || !player || !player->Get3D()) {
                SetStatus("Waiting for your character to load...", Light::Waiting);
                if (a_attempt < 10) {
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
            SetStatus("Looking for your body physics...", Light::Busy);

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

        void Finish()
        {
            bool again = false;
            {
                std::scoped_lock lock(S().mutex);
                S().inFlight = false;
                again = S().pending.has_value();
            }
            if (again) {
                RunOnMain(ProcessPending);
            }
        }

        void Send(Request a_request, int a_attempt)
        {
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (GamePaused() || !player || !player->Get3D()) {
                std::scoped_lock lock(S().mutex);
                if (!S().pending) {
                    S().pending = a_request;
                }
                S().inFlight = false;
                S().status = GamePaused() ? "Paused while RaceMenu / loading is open. It continues when you close it." : "Waiting for your character to load...";
                S().light = Light::Waiting;
                return;
            }

            std::shared_ptr<PhysicsXml::File> file;
            RE::FormID addonID = 0;
            std::string originalPath;
            {
                std::scoped_lock lock(S().mutex);
                file = S().file;
                addonID = S().addonID;
                originalPath = S().originalPath;
            }

            if (!file || addonID == 0) {
                {
                    std::scoped_lock lock(S().mutex);
                    if (!S().pending) {
                        S().pending = a_request;  // picked up again once the file is found
                    }
                    S().inFlight = false;
                }
                Discover();
                return;
            }

            auto* addon = RE::TESForm::LookupByID<RE::TESObjectARMA>(addonID);
            if (!addon) {
                SetStatus("The physics item is gone. Press Rescan.", Light::Problem);
                Finish();
                return;
            }

            std::string newPath;
            std::string keepName;
            if (a_request.original) {
                newPath = originalPath;
            } else {
                std::uint32_t number = 0;
                std::string   tag;
                {
                    std::scoped_lock lock(S().mutex);
                    number = ++S().counter;
                    tag = S().sessionTag;
                }
                auto stem = std::filesystem::path(FileName(originalPath)).stem().string();
                std::ranges::replace_if(stem, [](unsigned char c) { return !std::isalnum(c) && c != '-' && c != '_'; }, '_');
                keepName = std::format("{}_{}_{}.xml", stem, tag, number);
                newPath = std::format("{}\\{}", kGeneratedRel, keepName);

                std::error_code ec;
                std::filesystem::create_directories(GeneratedDir(), ec);
                // real size: measure the body as it is right now (after BodySlide, RaceMenu, weight)
                const auto measured = BodySize::Measure(player, *file);
                BodySize::Scale scale;
                {
                    std::scoped_lock lock(S().mutex);
                    for (int i = 0; i < kPartCount; ++i) {
                        if (S().normal[i] <= 0.0 && measured[i] > 0.0) {
                            S().normal[i] = measured[i];  // first time: your current shape is "normal"
                        }
                    }
                    S().measured = measured;
                    S().hasMeasured = true;
                    scale = BodySize::ComputeScale(measured, S().normal, a_request.tune.size);
                    S().scale = scale;
                }
                const auto generated = PhysicsXml::Generate(*file, a_request.tune, &scale.mass, &scale.room);
                {
                    std::scoped_lock lock(S().mutex);
                    S().lastChanged = generated.changedValues;
                    S().lastChanges = generated.changes;
                }
                std::ofstream out(GeneratedDir() / keepName, std::ios::binary | std::ios::trunc);
                out << generated.xml;
                if (!out) {
                    SetStatus("Couldn't write the tuned file (is the Data folder read-only?).", Light::Problem);
                    Finish();
                    return;
                }
            }

            SetStatus("Applying...", Light::Busy);
            std::uint32_t seq = 0;
            {
                std::scoped_lock lock(S().mutex);
                seq = ++S().sendSeq;
            }
            auto isCurrent = [seq] {
                std::scoped_lock lock(S().mutex);
                return S().sendSeq == seq;
            };
            RunLater(8000, [seq] {
                bool stuck = false;
                {
                    std::scoped_lock lock(S().mutex);
                    stuck = S().sendSeq == seq && S().inFlight;
                    if (stuck) {
                        ++S().sendSeq;  // ignore a late answer
                    }
                }
                if (stuck) {
                    SetStatus("FSMP didn't answer. Try again, or press Rescan.", Light::Problem);
                    Finish();
                }
            });
            const bool sent = DynamicHDT::ReloadPhysicsFile(player, addon, newPath, [a_request, a_attempt, newPath, keepName, isCurrent](bool a_success) {
                if (!isCurrent()) {
                    return;  // the watchdog already gave up on this one
                }
                if (a_success) {
                    {
                        std::scoped_lock lock(S().mutex);
                        S().tuningActive = !a_request.original;
                        S().activeFile = newPath;
                        S().lastApply = NowSeconds();
                        S().status = a_request.original ? "Showing the original physics." : "Your tuning is on your character.";
                        S().light = Light::Good;
                    }
                    CleanGenerated(keepName);
                    logger::info("Switched body physics to {}", newPath);
                    Finish();
                } else if (a_attempt < kMaxRetries) {
                    SetStatus("The physics item isn't ready yet, trying again...", Light::Busy);
                    RunLater(1500, [a_request, a_attempt] { Send(a_request, a_attempt + 1); });
                } else {
                    SetStatus("FSMP didn't accept the change. Try Rescan, or check that the body's SMP physics is on.", Light::Problem);
                    logger::warn("ReloadPhysicsFile failed for {}", newPath);
                    Finish();
                }
            });
            if (!sent) {
                SetStatus("Couldn't reach FSMP's DynamicHDT functions. Is FSMP (Faster HDT-SMP) installed?", Light::Problem);
                Finish();
            }
        }

        void ProcessPending()
        {
            std::optional<Request> request;
            {
                std::scoped_lock lock(S().mutex);
                if (S().inFlight || !S().pending) {
                    return;
                }
                request = std::move(S().pending);
                S().pending.reset();
                S().inFlight = true;
            }
            Send(*request, 0);
        }

        void Queue(Request a_request, bool a_remember)
        {
            {
                std::scoped_lock lock(S().mutex);
                S().pending = a_request;
                if (a_remember) {
                    S().active = a_request;
                }
            }
            RunOnMain(ProcessPending);
        }

        // Put back whatever should be active (after RaceMenu, re-equip, loading).
        void Restore()
        {
            std::optional<Request> active;
            {
                std::scoped_lock lock(S().mutex);
                active = S().active;
            }
            if (active && !active->original) {
                Queue(*active, false);
            }
        }

        void UnpauseRaceMenu()
        {
            auto* ui = RE::UI::GetSingleton();
            if (!ui || !ui->IsMenuOpen(RE::RaceSexMenu::MENU_NAME)) {
                return;
            }
            auto menu = ui->GetMenu(RE::RaceSexMenu::MENU_NAME);
            if (!menu || !menu->menuFlags.all(RE::IMenu::Flag::kPausesGame)) {
                return;
            }
            // remove the flag so closing doesn't un-count a pause we took away
            menu->menuFlags.reset(RE::IMenu::Flag::kPausesGame);
            if (ui->numPausesGame > 0) {
                --ui->numPausesGame;
            }
            if (auto* main = RE::Main::GetSingleton()) {
                main->GetRuntimeData().freezeTime = false;
            }
            std::scoped_lock lock(S().mutex);
            S().raceMenuLive = true;
            logger::info("RaceMenu un-paused so physics can run");
        }

        // While RaceMenu is open (and you chose to keep the tuning on): every second, check whether
        // RaceMenu's rebuild reset the physics file. If so, wait your delay so everything settles, then put it back.
        void RaceMenuWatch()
        {
            if (!RaceMenuOpen() || !Settings::Get().raceMenuKeep) {
                std::scoped_lock lock(S().mutex);
                S().raceMenuWatch = false;
                return;
            }
            RE::FormID  addonID = 0;
            std::string active;
            bool        tuned = false;
            {
                std::scoped_lock lock(S().mutex);
                if (S().raceMenuWatch && !S().raceMenuWatchTick) {
                    return;  // another loop is already running
                }
                S().raceMenuWatch = true;
                S().raceMenuWatchTick = false;
                addonID = S().addonID;
                active = S().activeFile;
                tuned = S().active && !S().active->original;
            }
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* addon = addonID ? RE::TESForm::LookupByID<RE::TESObjectARMA>(addonID) : nullptr;
            auto  again = [] {
                RunLater(1000, [] {
                    {
                        std::scoped_lock lock(S().mutex);
                        S().raceMenuWatchTick = true;
                    }
                    RaceMenuWatch();
                });
            };
            if (!tuned || !player || !addon || !player->Get3D()) {
                again();
                return;
            }
            const bool sent = DynamicHDT::QueryCurrentPhysicsFile(player, addon, [active, again](std::string a_path) {
                auto norm = [](std::string p) {
                    std::ranges::replace(p, '/', '\\');
                    std::ranges::transform(p, p.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                    return p;
                };
                bool reset = norm(a_path) != norm(active);
                if (reset) {
                    std::scoped_lock lock(S().mutex);
                    if (S().raceMenuFixing) {
                        reset = false;
                    } else {
                        S().raceMenuFixing = true;
                    }
                }
                if (reset) {
                    RunLater(DelayMs(), [] {
                        {
                            std::scoped_lock lock(S().mutex);
                            S().raceMenuFixing = false;
                        }
                        Restore();
                    });
                }
                again();
            });
            if (!sent) {
                again();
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
                    if (a_event->opening && keep) {
                        // let RaceMenu and other mods finish building the character, then watch for resets
                        RunLater(DelayMs(), RaceMenuWatch);
                        if (Settings::Get().raceMenuLive) {
                            // RaceMenu pauses the game, and FSMP stops all physics while the game is paused.
                            // Un-pause it (like SkyrimSouls does for other menus), one frame later so the pause is counted first.
                            RunOnMain(UnpauseRaceMenu);
                        }
                    }
                    if (!a_event->opening) {
                        std::scoped_lock lock(S().mutex);
                        S().raceMenuLive = false;
                    }
                    if (!a_event->opening) {
                        // RaceMenu rebuilds your character, which resets the physics file. Put the tuning back.
                        RunLater(DelayMs(), Restore);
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
                RE::FormID armorID = 0;
                {
                    std::scoped_lock lock(S().mutex);
                    armorID = S().armorID;
                }
                if (armorID != 0 && a_event->baseObject == armorID) {
                    // the physics item was put on again, which resets its physics file
                    RunLater(1500, Restore);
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
            S().saved = Settings::Get().saved;
            S().normal = Settings::Get().sizeNormal;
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
        {
            std::scoped_lock lock(S().mutex);
            S().file.reset();
            S().addonID = 0;
            S().armorID = 0;
            S().originalPath.clear();
            S().pending.reset();
            S().tuningActive = false;
            S().active.reset();
            if (S().mode == Mode::Player) {
                if (S().saved != Tuning{}) {
                    S().active = Request{ false, S().saved };
                }
            }
            S().status = "Waiting for your character to load...";
            S().light = Light::Waiting;
        }

        // give the body and FSMP a moment to build their physics
        RunLater(4000, [] {
            std::optional<Request> active;
            {
                std::scoped_lock lock(S().mutex);
                active = S().active;
            }
            if (active) {
                Queue(*active, false);
            } else {
                Discover();
            }
        });
    }

    Snapshot GetSnapshot()
    {
        std::scoped_lock lock(S().mutex);
        Snapshot snap;
        snap.status = S().status;
        snap.light = S().light;
        snap.sourcePath = S().originalPath;
        snap.sourceFile = FileName(S().originalPath);
        snap.file = S().file;
        snap.paused = g_paused.load();
        snap.tuningActive = S().tuningActive;
        snap.lastChangedValues = S().lastChanged;
        snap.lastChanges = S().lastChanges;
        snap.lastApplySeconds = S().lastApply;
        snap.raceMenuOpen = RaceMenuOpen();
        snap.raceMenuLive = S().raceMenuLive;
        snap.shapeReports = S().shapeReports;
        if (auto* addon = S().addonID ? RE::TESForm::LookupByID<RE::TESObjectARMA>(S().addonID) : nullptr) {
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* base = player ? player->GetActorBase() : nullptr;
            const int sex = base && base->GetSex() == RE::SEX::kFemale ? 1 : 0;
            const char* model = addon->bipedModels[sex].GetModel();
            if (!model || !*model) {
                model = addon->bipedModels[1 - sex].GetModel();
            }
            snap.physicsModel = model ? model : "";
            if (auto* armor = S().armorID ? RE::TESForm::LookupByID<RE::TESObjectARMO>(S().armorID) : nullptr) {
                snap.physicsItem = armor->GetName() && *armor->GetName() ? armor->GetName() : std::format("{:08X}", S().armorID);
            }
        }
        snap.shapesInspected = S().shapesInspected;
        snap.activeFile = S().activeFile;
        snap.cbpcFiles = S().cbpcFiles;
        snap.cbpcStatus = S().cbpcStatus;
        snap.measured = S().measured;
        snap.normal = S().normal;
        snap.scale = S().scale;
        snap.hasMeasured = S().hasMeasured;
        return snap;
    }

    void Apply(const Tuning& a_tuning)
    {
        Queue(Request{ false, a_tuning }, true);
    }

    void ShowOriginal()
    {
        Queue(Request{ true, {} }, true);
    }

    void Rescan()
    {
        {
            std::scoped_lock lock(S().mutex);
            S().file.reset();
            S().addonID = 0;
            S().armorID = 0;
        }
        {
            std::scoped_lock lock(S().mutex);
            if (S().active && !S().pending) {
                S().pending = S().active;  // re-apply after the file is found again
            }
        }
        RunOnMain([] { Discover(); });

        auto cbpc = Cbpc::LoadAll();
        std::scoped_lock lock(S().mutex);
        S().cbpcFiles.assign(cbpc.begin(), cbpc.end());
    }

    void SetMode(Mode a_mode, const Tuning& a_saved)
    {
        {
            std::scoped_lock lock(S().mutex);
            S().mode = a_mode;
            S().saved = a_saved;
        }
        if (a_mode == Mode::Off) {
            ShowOriginal();
        } else {
            Apply(a_saved);
        }
    }

    void SetSaved(const Tuning& a_saved)
    {
        std::scoped_lock lock(S().mutex);
        S().saved = a_saved;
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
            Restore();
        });
    }

    void MeasureAgain()
    {
        RunOnMain([] {
            std::optional<Request> active;
            {
                std::scoped_lock lock(S().mutex);
                active = S().active;
            }
            if (active && !active->original) {
                Queue(*active, false);  // applying measures the body first
                return;
            }
            // nothing applied: just measure for the display
            auto* player = RE::PlayerCharacter::GetSingleton();
            std::shared_ptr<PhysicsXml::File> file;
            {
                std::scoped_lock lock(S().mutex);
                file = S().file;
            }
            if (player && file) {
                const auto measured = BodySize::Measure(player, *file);
                std::scoped_lock lock(S().mutex);
                S().measured = measured;
                S().hasMeasured = true;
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

    void InspectShapes(std::vector<std::string> a_extraMeshes)
    {
        RunOnMain([extra = std::move(a_extraMeshes)] {
            std::shared_ptr<PhysicsXml::File> file;
            {
                std::scoped_lock lock(S().mutex);
                file = S().file;
            }
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (!file || !player) {
                return;
            }
            auto reports = BodySize::InspectShapes(player, *file, extra);
            std::scoped_lock lock(S().mutex);
            S().shapeReports = std::move(reports);
            S().shapesInspected = true;
        });
    }
}
