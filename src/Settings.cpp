#include "Settings.h"

namespace
{
    constexpr auto kIniPath = "Data/SKSE/Plugins/BodyPhysicsTuner.ini";

    std::string Lower(std::string_view a_text)
    {
        std::string out(a_text);
        std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return out;
    }

    std::string Trim(std::string_view a_text)
    {
        const auto first = a_text.find_first_not_of(" \t\r\n");
        if (first == std::string_view::npos) {
            return {};
        }
        const auto last = a_text.find_last_not_of(" \t\r\n");
        return std::string(a_text.substr(first, last - first + 1));
    }

    float ToFloat(const std::string& a_text, float a_fallback)
    {
        float value = a_fallback;
        auto  result = std::from_chars(a_text.data(), a_text.data() + a_text.size(), value);
        return result.ec == std::errc() ? value : a_fallback;
    }
}

const char* PartName(Part a_part)
{
    switch (a_part) {
    case Part::Breasts:  return "Breasts";
    case Part::Butt:     return "Butt";
    case Part::Belly:    return "Belly";
    case Part::Legs:     return "Legs";
    case Part::Genitals: return "Genitals";
    default:             return "Other";
    }
}

Part ClassifyBone(std::string_view a_boneName)
{
    const auto name = Lower(a_boneName);
    auto has = [&](std::string_view a_key) { return name.find(a_key) != std::string::npos; };

    if (has("breast")) return Part::Breasts;
    if (has("butt")) return Part::Butt;
    if (has("belly")) return Part::Belly;
    if (has("pussy") || has("vagina") || has("clit") || has("labia") || has("anus")) return Part::Genitals;
    if (has("thigh") || has("calf") || has(" leg")) return Part::Legs;
    return Part::Other;
}

bool PartTune::IsDefault() const
{
    return *this == PartTune{};
}

Settings& Settings::Get()
{
    static Settings instance;
    return instance;
}

void Settings::Load()
{
    std::ifstream file(kIniPath);
    if (!file) {
        logger::info("No settings file yet, using defaults");
        return;
    }

    std::string section;
    std::string line;
    while (std::getline(file, line)) {
        line = Trim(line);
        if (line.empty() || line[0] == ';' || line[0] == '#') {
            continue;
        }
        if (line.front() == '[' && line.back() == ']') {
            section = Lower(Trim(line.substr(1, line.size() - 2)));
            continue;
        }
        const auto eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const auto key = Lower(Trim(line.substr(0, eq)));
        const auto value = Trim(line.substr(eq + 1));

        if (section == "general") {
            if (key == "mode") {
                mode = Lower(value) == "off" ? Mode::Off : Mode::Player;
            } else if (key == "livepreview") {
                livePreview = value != "0" && Lower(value) != "false";
            }
            continue;
        }

        for (int i = 0; i < kPartCount; ++i) {
            if (section != Lower(PartName(static_cast<Part>(i)))) {
                continue;
            }
            auto& tune = saved[i];
            if (key == "customgravity") tune.customGravity = value != "0" && Lower(value) != "false";
            else if (key == "gravity") tune.gravity = ToFloat(value, tune.gravity);
            else if (key == "weight") tune.weight = ToFloat(value, tune.weight);
            else if (key == "sag") tune.sag = ToFloat(value, tune.sag);
            else if (key == "calm") tune.calm = ToFloat(value, tune.calm);
            else if (key == "firmness") tune.firmness = ToFloat(value, tune.firmness);
            else if (key == "range") tune.range = ToFloat(value, tune.range);
            else if (key == "bounce") tune.bounce = ToFloat(value, tune.bounce);
        }
    }
    logger::info("Settings loaded (mode = {})", mode == Mode::Off ? "Off" : "Player");
}

void Settings::Save() const
{
    std::ofstream file(kIniPath, std::ios::trunc);
    if (!file) {
        logger::error("Could not write {}", kIniPath);
        return;
    }

    file << "; Body Physics Tuner - written by the in-game menu. You don't need to edit this.\n\n";
    file << "[General]\n";
    file << "Mode = " << (mode == Mode::Off ? "Off" : "Player") << "\n";
    file << "LivePreview = " << (livePreview ? 1 : 0) << "\n";

    for (int i = 0; i < kPartCount; ++i) {
        const auto& t = saved[i];
        file << "\n[" << PartName(static_cast<Part>(i)) << "]\n";
        file << std::format("CustomGravity = {}\nGravity = {:.3f}\nWeight = {:.3f}\nSag = {:.3f}\nCalm = {:.3f}\nFirmness = {:.3f}\nRange = {:.3f}\nBounce = {:.3f}\n",
            t.customGravity ? 1 : 0, t.gravity, t.weight, t.sag, t.calm, t.firmness, t.range, t.bounce);
    }
    logger::info("Settings saved");
}
