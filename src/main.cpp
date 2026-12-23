#include "Forces.h"
#include "Frame.h"
#include "Npcs.h"
#include "Settings.h"
#include "Tuner.h"
#include "UI.h"

namespace
{
    void SetupLog()
    {
        auto folder = SKSE::log::log_directory();
        if (!folder) {
            return;
        }
        auto path = *folder / "BodyPhysicsTuner.log";
        // keep the log of the previous session: it's needed when something went wrong before a restart
        std::error_code ec;
        std::filesystem::copy_file(path, *folder / "BodyPhysicsTuner.prev.log", std::filesystem::copy_options::overwrite_existing, ec);
        auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path.string(), true);
        auto log = std::make_shared<spdlog::logger>("log", std::move(sink));
        log->set_level(spdlog::level::info);
        log->flush_on(spdlog::level::info);
        spdlog::set_default_logger(std::move(log));
    }

    void OnMessage(SKSE::MessagingInterface::Message* a_message)
    {
        switch (a_message->type) {
        case SKSE::MessagingInterface::kPostLoad:
            // every plugin is loaded now, so SKSE Menu Framework can be found
            UI::Register();
            Forces::Listen();
            Frame::InstallEarly();  // before FSMP takes its place in the frame
            break;
        case SKSE::MessagingInterface::kDataLoaded:
            Settings::Get().Load();
            UI::LoadFromSettings();
            Tuner::Init();
            Npcs::Init();
            Frame::Install();
            break;
        case SKSE::MessagingInterface::kPostLoadGame:
        case SKSE::MessagingInterface::kNewGame:
            Tuner::OnGameLoaded();
            Npcs::OnGameLoaded();
            break;
        default:
            break;
        }
    }
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
    SKSE::Init(a_skse);
    SetupLog();
    Frame::Reserve();
    logger::info("Body Physics Tuner loaded");
    SKSE::GetMessagingInterface()->RegisterListener(OnMessage);
    return true;
}
