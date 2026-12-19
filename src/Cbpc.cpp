#include "Cbpc.h"

namespace Cbpc
{
    namespace
    {
        const std::filesystem::path kPluginDir{ "Data/SKSE/Plugins" };
        const std::filesystem::path kBackupDir{ "Data/SKSE/Plugins/BodyPhysicsTuner/CBPC_Originals" };

        std::string Lower(std::string a_text)
        {
            std::ranges::transform(a_text, a_text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return a_text;
        }

        std::optional<float> ParseFloat(std::string_view a_text)
        {
            float value = 0.0f;
            auto  result = std::from_chars(a_text.data(), a_text.data() + a_text.size(), value);
            if (result.ec != std::errc() || result.ptr != a_text.data() + a_text.size()) {
                return std::nullopt;
            }
            return value;
        }

        std::string FormatFloat(float a_value)
        {
            if (std::abs(a_value) < 1e-7f) {
                a_value = 0.0f;
            }
            return std::format("{:.6g}", a_value);
        }

        Line ParseLine(const std::string& a_raw)
        {
            Line line;
            line.raw = a_raw;

            std::string text = a_raw;
            if (!text.empty() && text.back() == '\r') {
                text.pop_back();
            }
            const auto first = text.find_first_not_of(" \t");
            if (first == std::string::npos) {
                return line;
            }
            const std::string_view body(text.data() + first, text.size() - first);
            if (body.starts_with("#") || body.starts_with(";") || body.starts_with("//") || body.starts_with("[")) {
                return line;
            }

            std::vector<std::string> tokens;
            std::stringstream        stream{ std::string(body) };
            std::string              token;
            while (stream >> token) {
                tokens.push_back(token);
            }

            // trailing tokens that are numbers are the values; the rest is the key
            std::size_t firstValue = tokens.size();
            while (firstValue > 0 && ParseFloat(tokens[firstValue - 1])) {
                --firstValue;
            }
            if (firstValue == 0 || firstValue == tokens.size()) {
                return line;
            }

            std::string key;
            for (std::size_t i = 0; i < firstValue; ++i) {
                key += (i ? " " : "") + tokens[i];
            }
            const auto dot = key.rfind('.');
            if (dot == std::string::npos || dot == 0 || dot + 1 >= key.size()) {
                return line;
            }

            line.key = key;
            line.node = key.substr(0, dot);
            line.param = key.substr(dot + 1);
            if (Lower(line.node) == "tuning") {
                return line;  // CBPC's own settings, not physics
            }
            for (std::size_t i = firstValue; i < tokens.size(); ++i) {
                line.values.push_back(*ParseFloat(tokens[i]));
            }
            line.part = ClassifyBone(line.node);
            line.isValue = true;
            return line;
        }

        bool IsBounceConfig(const std::filesystem::path& a_path)
        {
            const auto name = Lower(a_path.filename().string());
            // same rule as CBPC itself: cbpconfig*.txt or cbpconfig*.ini
            return name.starts_with("cbpconfig") && (name.ends_with(".txt") || name.ends_with(".ini"));
        }
    }

    std::string Key(const std::string& a_file, Part a_part, const std::string& a_param)
    {
        return std::format("{}|{}|{}", a_file, PartName(a_part), a_param);
    }

    bool HasBackup(const File& a_file)
    {
        std::error_code ec;
        return std::filesystem::exists(kBackupDir / a_file.name, ec);
    }

    std::vector<std::shared_ptr<File>> LoadAll()
    {
        std::vector<std::shared_ptr<File>> files;
        std::error_code                     ec;
        if (!std::filesystem::exists(kPluginDir, ec)) {
            return files;
        }

        for (const auto& entry : std::filesystem::directory_iterator(kPluginDir, ec)) {
            if (!entry.is_regular_file(ec) || !IsBounceConfig(entry.path())) {
                continue;
            }
            auto file = std::make_shared<File>();
            file->name = entry.path().filename().string();
            file->path = entry.path();

            // always start from the original values
            const auto     source = HasBackup(*file) ? kBackupDir / file->name : file->path;
            std::ifstream  in(source, std::ios::binary);
            std::string    raw;
            while (std::getline(in, raw)) {
                if (!raw.empty() && raw.back() == '\r') {
                    file->crlf = true;
                }
                file->lines.push_back(ParseLine(raw));
            }

            for (const auto& line : file->lines) {
                if (!line.isValue) {
                    continue;
                }
                auto& info = file->parts[static_cast<int>(line.part)];
                if (std::ranges::find(info.nodes, line.node) == info.nodes.end()) {
                    info.nodes.push_back(line.node);
                }
                auto it = std::ranges::find_if(info.params, [&](const Param& p) { return p.name == line.param; });
                if (it == info.params.end()) {
                    info.params.push_back({ line.param, 0, line.values.front(), true });
                    it = std::prev(info.params.end());
                }
                it->count++;
                for (float v : line.values) {
                    if (v != 0.0f) {
                        it->allZero = false;
                    }
                }
            }
            logger::info("CBPC config {}: {} lines", file->name, file->lines.size());
            files.push_back(std::move(file));
        }
        std::ranges::sort(files, {}, [](const auto& f) { return f->name; });
        return files;
    }

    int Write(const File& a_file, const CbpcTunes& a_tunes)
    {
        std::error_code ec;
        std::filesystem::create_directories(kBackupDir, ec);
        if (!HasBackup(a_file)) {
            std::filesystem::copy_file(a_file.path, kBackupDir / a_file.name, ec);
            if (ec) {
                logger::error("Could not back up {}: {}", a_file.name, ec.message());
                return -1;
            }
        }

        int         changed = 0;
        std::string out;
        const char* eol = a_file.crlf ? "\r\n" : "\n";
        for (const auto& line : a_file.lines) {
            std::string text = line.raw;
            if (!text.empty() && text.back() == '\r') {
                text.pop_back();
            }
            if (line.isValue) {
                auto it = a_tunes.find(Key(a_file.name, line.part, line.param));
                if (it != a_tunes.end() && it->second != CbpcTune{}) {
                    const auto indent = text.substr(0, text.find_first_not_of(" \t"));
                    text = indent + line.key;
                    for (float v : line.values) {
                        const float now = v * it->second.mul + it->second.add;
                        text += " " + FormatFloat(now);
                        if (std::abs(now - v) > 1e-6f) {
                            ++changed;
                        }
                    }
                }
            }
            out += text;
            out += eol;
        }

        std::ofstream file(a_file.path, std::ios::binary | std::ios::trunc);
        file << out;
        if (!file) {
            logger::error("Could not write {}", a_file.name);
            return -1;
        }
        return changed;
    }

    bool Restore(const File& a_file)
    {
        if (!HasBackup(a_file)) {
            return true;  // never changed
        }
        std::error_code ec;
        std::filesystem::copy_file(kBackupDir / a_file.name, a_file.path, std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) {
            logger::error("Could not restore {}: {}", a_file.name, ec.message());
            return false;
        }
        std::filesystem::remove(kBackupDir / a_file.name, ec);  // the live file is the original again
        return true;
    }

    void ReloadInGame()
    {
#ifndef BPT_TEST
        auto* script = RE::IFormFactory::Create<RE::Script>();
        if (!script) {
            return;
        }
        script->SetCommand("cbpc reload");
        script->CompileAndRun(RE::PlayerCharacter::GetSingleton());
        delete script;
        logger::info("Ran 'cbpc reload'");
#endif
    }

    const char* Describe(std::string_view a_param)
    {
        const auto p = Lower(std::string(a_param));
        if (p == "stiffness") return "WHAT IT IS\nThe spring that pulls the part back to its resting place.\n\nHIGHER: firmer, moves less, snaps back fast.\nLOWER: softer, moves more.\n\nEXAMPLE: x0.5 = noticeably softer bounce when walking.";
        if (p == "stiffness2") return "WHAT IT IS\nA second spring that gets much stronger the further the part moves. It keeps big swings in check without making small movement stiff.\n\nHIGHER: big swings get stopped sooner.\nLOWER: big swings can go further.";
        if (p == "damping") return "WHAT IT IS\nHow quickly movement settles.\n\nHIGHER: one or two wobbles and it's still.\nLOWER: keeps jiggling longer.\n\nEXAMPLE: x1.5 = calmer when you stop running.";
        if (p == "maxoffset") return "WHAT IT IS\nThe furthest the part may move from its resting place (a hard limit).\n\nHIGHER: bigger swings and more room to drop.\nLOWER: contained movement.";
        if (p == "gravitybias") return "WHAT IT IS\nCBPC's gravity: a constant pull downward that makes the part sag from its modeled shape. 0 = none.\n\nHIGHER: sags lower.\nLOWER: sits higher.\n\nEXAMPLE: set it to 2-5 for a visible natural sag.";
        if (p == "gravitycorrection") return "WHAT IT IS\nLifts the resting point back up to cancel part of the sag from gravityBias, so it only shows while moving.\n\nHIGHER: less visible sag at rest.\nLOWER: the sag shows all the time.";
        if (p == "timetick" || p == "timestep") return "WHAT IT IS\nThe size of one simulation step.\n\nSMALLER: smoother but costs more.\nBIGGER: cheaper but can look jerky.\n\nUsually leave it alone.";
        if (p.starts_with("linear")) return "WHAT IT IS\nHow much the part follows body movement in this direction (X = side, Y = forward/back, Z = up/down).\n\nHIGHER: moves more that way.\nLOWER: moves less that way. 0 = not at all.\n\nEXAMPLE: linearZ x1.5 = more up/down bounce when running.";
        if (p.starts_with("rotational")) return "WHAT IT IS\nHow much the part tilts around this axis when the body moves.\n\nHIGHER: tips more.\nLOWER: stays more upright.";
        if (p.starts_with("cogoffset")) return "WHAT IT IS\nMoves the part's center of gravity, like moving the weight on a pendulum.\n\nHIGHER: swings and tips more.\nLOWER: steadier.";
        if (p.starts_with("collision")) return "WHAT IT IS\nHow this part reacts when it touches something (hands, other bodies, the floor).\n\nHIGHER/LOWER changes how hard it's pushed away or how much it may sink in, depending on the name.";
        if (p.starts_with("amplitude") || p.find("amplitude") != std::string::npos) return "WHAT IT IS\nOverall strength of the movement.\n\nHIGHER: everything moves more.\nLOWER: everything moves less.";
        return "A CBPC setting from your config file.";
    }
}
