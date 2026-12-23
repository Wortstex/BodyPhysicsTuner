#include "Settings.h"

namespace
{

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

    bool ToBool(const std::string& a_text)
    {
        return a_text != "0" && Lower(a_text) != "false";
    }

    std::vector<std::string> SplitList(const std::string& a_text, char a_sep)
    {
        std::vector<std::string> out;
        std::stringstream        stream(a_text);
        std::string              item;
        while (std::getline(stream, item, a_sep)) {
            item = Trim(item);
            if (!item.empty()) {
                out.push_back(item);
            }
        }
        return out;
    }

    // Every float of a part, by name. Used for both reading and writing, so they can't drift apart.
    template <class Fn>
    void VisitFloats(PartTune& a_t, Fn&& a_fn)
    {
        a_fn("Gravity", a_t.gravity);
        a_fn("Weight", a_t.weight);
        a_fn("Sag", a_t.sag);
        a_fn("Calm", a_t.calm);
        a_fn("Firmness", a_t.firmness);
        a_fn("Range", a_t.range);
        a_fn("Bounce", a_t.bounce);
        a_fn("Hang", a_t.hang);

        auto axis = [&](const char* a_name, Axis3& a_value) {
            a_fn(std::string(a_name) + "X", a_value.x);
            a_fn(std::string(a_name) + "Y", a_value.y);
            a_fn(std::string(a_name) + "Z", a_value.z);
        };
        auto& a = a_t.adv;
        axis("LowerLimit", a.lowerLimit);
        axis("UpperLimit", a.upperLimit);
        axis("AngLowerLimit", a.angLowerLimit);
        axis("AngUpperLimit", a.angUpperLimit);
        axis("Stiffness", a.stiffness);
        axis("AngStiffness", a.angStiffness);
        axis("SpringDamping", a.springDamping);
        axis("AngSpringDamping", a.angSpringDamping);
        axis("RestOffset", a.restOffset);
        axis("RestAngle", a.restAngle);
        axis("LinBounce", a.linBounce);
        axis("AngBounce", a.angBounce);
        axis("Inertia", a.inertia);
        axis("ComOffset", a.comOffset);
        a_fn("Friction", a.friction);
        a_fn("RollingFriction", a.rollingFriction);
        a_fn("MarginMultiplier", a.marginMultiplier);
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

bool Settings::LoadFrom(const std::filesystem::path& a_path)
{
    std::ifstream file(a_path);
    if (!file) {
        logger::info("No settings file at {}, using defaults", a_path.string());
        return false;
    }

    std::string section;
    std::string sectionRaw;
    std::string line;
    bool        hasAfter = false;
    while (std::getline(file, line)) {
        line = Trim(line);
        if (line.empty() || line[0] == ';' || line[0] == '#') {
            continue;
        }
        if (line.front() == '[' && line.back() == ']') {
            sectionRaw = Trim(line.substr(1, line.size() - 2));
            section = Lower(sectionRaw);
            continue;
        }
        const auto eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        // "SB ..." sections belong to SOFTBODY's own physics file
        const bool  soft = section.starts_with("sb ");
        const auto  sec = soft ? section.substr(3) : section;
        const auto  secRaw = soft ? sectionRaw.substr(3) : sectionRaw;
        auto&       target = soft ? softbody : saved;
        const auto keyRaw = Trim(line.substr(0, eq));
        const auto key = Lower(keyRaw);
        const auto value = Trim(line.substr(eq + 1));

        if (section == "general") {
            if (key == "mode") {
                mode = Lower(value) == "off" ? Mode::Off : Mode::Player;
            } else if (key == "livepreview") {
                livePreview = ToBool(value);
            } else if (key == "realsize") {
                saved.size.enabled = ToBool(value);
            } else if (key == "realsizeeffect") {
                saved.size.effect = std::clamp(ToFloat(value, 1.0f), 0.0f, 2.0f);
            } else if (key == "heaviness") {
                saved.size.heavy = std::clamp(ToFloat(value, 1.0f), 0.0f, 2.0f);
            } else if (key == "autorecord") {
                autoRecord = ToBool(value);
            } else if (key == "swing") {
                saved.size.swing = std::clamp(ToFloat(value, 0.5f), 0.0f, 1.0f);
            } else if (key == "afterswing") {
                saved.size.after = std::clamp(ToFloat(value, 0.7f), 0.0f, 1.0f);
                hasAfter = true;
            } else if (key == "tilt") {
                saved.size.tilt = std::clamp(ToFloat(value, 1.0f), 0.0f, 2.0f);
            } else if (key == "sink") {
                saved.size.sink = std::clamp(ToFloat(value, 1.0f), 0.0f, 2.0f);
            } else if (key == "sidemovement") {
                saved.size.side = std::clamp(ToFloat(value, 1.0f), 0.0f, 2.0f);
            } else if (key == "frontmovement") {
                saved.size.front = std::clamp(ToFloat(value, 1.0f), 0.0f, 2.0f);
            } else if (key == "pressin") {
                saved.size.press = std::clamp(ToFloat(value, 0.1f), 0.0f, 1.0f);
            } else if (key == "speedbrake") {
                saved.size.brake = std::clamp(ToFloat(value, 0.5f), 0.0f, 1.0f);
            } else if (key == "ribcontact") {
                saved.size.ribs = std::clamp(ToFloat(value, 1.0f), 0.0f, 1.5f);
            } else if (key == "squashstretch") {
                saved.size.stretch = std::clamp(ToFloat(value, 0.0f), 0.0f, 2.0f);
            } else if (key == "keepoffbody") {
                saved.size.clear = std::clamp(ToFloat(value, 1.0f), 0.0f, 2.0f);
            } else if (key == "keepgamerunning") {
                keepGameRunning = ToBool(value);
            } else if (key == "showonbody") {
                showOnBody = ToBool(value);
            } else if (key == "highlightstyle") {
                highlightStyle = std::clamp(static_cast<int>(ToFloat(value, 0.0f)), 0, 1);
            } else if (key == "showbones") {
                showBones = ToBool(value);
            } else if (key == "racemenukeep") {
                raceMenuKeep = ToBool(value);
            } else if (key == "pluginforces") {
                pluginForces = ToBool(value);
            } else if (key == "racemenulive") {
                raceMenuLive = ToBool(value);
            } else if (key == "racemenudelay") {
                raceMenuDelay = std::clamp(ToFloat(value, 2.0f), 0.5f, 30.0f);
            }
            continue;
        }

        if (section == "ranges") {
            const auto parts = SplitList(value, ',');
            if (parts.size() == 2) {
                const float lo = ToFloat(parts[0], 0.0f);
                const float hi = ToFloat(parts[1], 1.0f);
                if (hi > lo) {
                    ranges[keyRaw] = { lo, hi };
                }
            }
            continue;
        }

        // (the old "Normal Size" section of versions before 2.6 held wrong numbers and is ignored)
        if (section == "normal volume") {
            for (int i = 0; i < kPartCount; ++i) {
                if (key == Lower(PartName(static_cast<Part>(i)))) {
                    sizeNormal[i] = std::max(0.0, static_cast<double>(ToFloat(value, 0.0f)));
                }
            }
            continue;
        }

        if (section == "npcs") {
            if (key == "on") {
                npcsOn = ToBool(value);
            } else if (key == "max") {
                npcMax = std::clamp(static_cast<int>(ToFloat(value, 15.0f)), 1, 60);
            }
            continue;
        }

        if (sec.starts_with("extra shape ")) {
            const auto mesh = secRaw.substr(12);
            auto it = std::ranges::find_if(target.extraShapes, [&](const ExtraShape& e) { return e.mesh == mesh; });
            if (it == target.extraShapes.end()) {
                target.extraShapes.push_back({ mesh });
                it = std::prev(target.extraShapes.end());
            }
            if (key == "kind") it->perVertex = Lower(value) == "points";
            else if (key == "margin") it->margin = std::max(0.0f, ToFloat(value, 0.3f));
            else if (key == "penetration") it->penetration = std::max(0.0f, ToFloat(value, 1.0f));
            continue;
        }

        if (sec.starts_with("shape ")) {
            auto& shape = target.shapes[secRaw.substr(6)];
            if (key == "margin") shape.margin = ToFloat(value, 1.0f);
            else if (key == "penetration") shape.penetration = ToFloat(value, 1.0f);
            else if (key == "allowtags") shape.allowTags = SplitList(value, ',');
            else if (key == "blocktags") shape.blockTags = SplitList(value, ',');
            else if (key == "skinthreshold") shape.skinThreshold = std::clamp(ToFloat(value, 0.0f), 0.0f, 0.95f);
            continue;
        }

        if (sec == "raw") {
            target.raw[keyRaw] = ToFloat(value, 0.0f);
            continue;
        }

        if (section == "cbpc") {
            const auto parts = SplitList(value, ',');
            CbpcTune   tune;
            if (!parts.empty()) tune.mul = ToFloat(parts[0], 1.0f);
            if (parts.size() > 1) tune.add = ToFloat(parts[1], 0.0f);
            cbpc[keyRaw] = tune;
            continue;
        }

        for (int i = 0; i < kPartCount; ++i) {
            if (sec != Lower(PartName(static_cast<Part>(i)))) {
                continue;
            }
            auto& tune = target.parts[i];
            if (key == "customgravity") {
                tune.customGravity = ToBool(value);
            } else if (key == "hangdirection") {  // ("HangAxis" of older versions pointed the wrong way: ignored)
                tune.hangAxis = std::clamp(static_cast<int>(ToFloat(value, -1.0f)), -1, 2);
            } else {
                VisitFloats(tune, [&](const std::string& a_name, float& a_value) {
                    if (Lower(a_name) == key) {
                        a_value = ToFloat(value, a_value);
                    }
                });
            }
        }
    }
    logger::info("Settings loaded from {} (mode = {})", a_path.string(), mode == Mode::Off ? "Off" : "Player");
    if (!hasAfter) {  // written by an older version, where Swing meant distance and duration at once
        saved.size.swing = SizeTune{}.swing;
    }
    softbody.size = saved.size;  // the Size tab is one set of values for both
    return true;
}

bool Settings::SaveTo(const std::filesystem::path& a_path) const
{
    std::error_code ec;
    if (a_path.has_parent_path()) {
        std::filesystem::create_directories(a_path.parent_path(), ec);
    }
    std::ofstream file(a_path, std::ios::trunc);
    if (!file) {
        logger::error("Could not write {}", a_path.string());
        return false;
    }

    file << "; Body Physics Tuner - written by the in-game menu. You don't need to edit this.\n\n";
    file << "[General]\n";
    file << "Mode = " << (mode == Mode::Off ? "Off" : "Player") << "\n";
    file << "LivePreview = " << (livePreview ? 1 : 0) << "\n";
    file << "RealSize = " << (saved.size.enabled ? 1 : 0) << "\n";
    file << std::format("RealSizeEffect = {:.3f}\n", saved.size.effect);
    file << std::format("Heaviness = {:.3f}\n", saved.size.heavy);
    file << std::format("Swing = {:.3f}\n", saved.size.swing);
    file << std::format("AfterSwing = {:.3f}\n", saved.size.after);
    file << std::format("Tilt = {:.3f}\n", saved.size.tilt);
    file << std::format("Sink = {:.3f}\n", saved.size.sink);
    file << std::format("SideMovement = {:.3f}\n", saved.size.side);
    file << std::format("FrontMovement = {:.3f}\n", saved.size.front);
    file << std::format("PressIn = {:.3f}\n", saved.size.press);
    file << std::format("KeepOffBody = {:.3f}\n", saved.size.clear);
    file << std::format("SpeedBrake = {:.3f}\n", saved.size.brake);
    file << std::format("RibContact = {:.3f}\n", saved.size.ribs);
    file << std::format("SquashStretch = {:.3f}\n", saved.size.stretch);
    file << "KeepGameRunning = " << (keepGameRunning ? 1 : 0) << "\n";
    file << "ShowOnBody = " << (showOnBody ? 1 : 0) << "\n";
    file << "HighlightStyle = " << highlightStyle << "\n";
    file << "ShowBones = " << (showBones ? 1 : 0) << "\n";
    file << "RaceMenuKeep = " << (raceMenuKeep ? 1 : 0) << "\n";
    file << std::format("RaceMenuDelay = {:.2f}\n", raceMenuDelay);
    file << "AutoRecord = " << (autoRecord ? 1 : 0) << "\n";
    file << "PluginForces = " << (pluginForces ? 1 : 0) << "\n";
    file << "RaceMenuLive = " << (raceMenuLive ? 1 : 0) << "\n";

    if (!ranges.empty()) {
        file << "\n[Ranges]\n";
        for (const auto& [id, range] : ranges) {
            file << std::format("{} = {:.4f},{:.4f}\n", id, range.first, range.second);
        }
    }

    file << "\n[NPCs]\n";
    file << "On = " << (npcsOn ? 1 : 0) << "\n";
    file << "Max = " << npcMax << "\n";

    if (std::ranges::any_of(sizeNormal, [](double v) { return v > 0.0; })) {
        file << "\n[Normal Volume]\n";
        for (int i = 0; i < kPartCount; ++i) {
            if (sizeNormal[i] > 0.0) {
                file << std::format("{} = {:.6g}\n", PartName(static_cast<Part>(i)), sizeNormal[i]);
            }
        }
    }

    auto writeTuning = [&](const Tuning& a_tuning, const char* a_prefix) {
        for (int i = 0; i < kPartCount; ++i) {
            auto t = a_tuning.parts[i];
            if (t.IsDefault()) {
                continue;
            }
            file << "\n[" << a_prefix << PartName(static_cast<Part>(i)) << "]\n";
            file << "CustomGravity = " << (t.customGravity ? 1 : 0) << "\n";
            if (t.hangAxis >= 0) {
                file << "HangDirection = " << t.hangAxis << "\n";
            }
            const PartTune defaults{};
            auto           d = defaults;
            std::vector<float> defaultValues;
            VisitFloats(d, [&](const std::string&, float& a_value) { defaultValues.push_back(a_value); });
            std::size_t index = 0;
            VisitFloats(t, [&](const std::string& a_name, float& a_value) {
                if (a_value != defaultValues[index++]) {
                    file << std::format("{} = {:.4f}\n", a_name, a_value);
                }
            });
        }

        for (const auto& [name, shape] : a_tuning.shapes) {
            if (shape == ShapeTune{}) {
                continue;
            }
            file << "\n[" << a_prefix << "Shape " << name << "]\n";
            file << std::format("Margin = {:.4f}\nPenetration = {:.4f}\n", shape.margin, shape.penetration);
            std::string tags;
            for (const auto& tag : shape.allowTags) {
                tags += (tags.empty() ? "" : ",") + tag;
            }
            file << "AllowTags = " << tags << "\n";
            std::string blocked;
            for (const auto& tag : shape.blockTags) {
                blocked += (blocked.empty() ? "" : ",") + tag;
            }
            file << "BlockTags = " << blocked << "\n";
            file << std::format("SkinThreshold = {:.3f}\n", shape.skinThreshold);
        }

        for (const auto& extra : a_tuning.extraShapes) {
            file << "\n[" << a_prefix << "Extra Shape " << extra.mesh << "]\n";
            file << "Kind = " << (extra.perVertex ? "points" : "triangles") << "\n";
            file << std::format("Margin = {:.4f}\nPenetration = {:.4f}\n", extra.margin, extra.penetration);
        }
        if (!a_tuning.raw.empty()) {
            file << "\n[" << a_prefix << "Raw]\n";
            for (const auto& [key, value] : a_tuning.raw) {
                file << std::format("{} = {:.7g}\n", key, value);
            }
        }
    };
    writeTuning(saved, "");
    writeTuning(softbody, "SB ");

    if (!cbpc.empty()) {
        file << "\n[CBPC]\n";
        for (const auto& [key, tune] : cbpc) {
            if (tune != CbpcTune{}) {
                file << std::format("{} = {:.4f},{:.4f}\n", key, tune.mul, tune.add);
            }
        }
    }
    logger::info("Settings saved to {}", a_path.string());
    return true;
}

namespace
{
    const std::filesystem::path kPresetDir = "Data/SKSE/Plugins/BodyPhysicsTuner/Presets";
}

std::string Settings::CleanPresetName(const std::string& a_name)
{
    std::string out;
    for (unsigned char c : a_name) {
        if (std::isalnum(c) || c == ' ' || c == '-' || c == '_' || c == '.') {
            out += static_cast<char>(c);
        }
    }
    out = Trim(out);
    while (!out.empty() && out.back() == '.') {
        out.pop_back();
    }
    return out.substr(0, 60);
}

std::filesystem::path Settings::PresetPath(const std::string& a_name)
{
    return kPresetDir / (CleanPresetName(a_name) + ".ini");
}

std::vector<std::string> Settings::ListPresets()
{
    std::vector<std::string> names;
    std::error_code          ec;
    if (!std::filesystem::exists(kPresetDir, ec)) {
        return names;
    }
    for (const auto& entry : std::filesystem::directory_iterator(kPresetDir, ec)) {
        if (entry.is_regular_file() && Lower(entry.path().extension().string()) == ".ini") {
            names.push_back(entry.path().stem().string());
        }
    }
    std::ranges::sort(names);
    return names;
}

bool Settings::SavePreset(const std::string& a_name) const
{
    if (CleanPresetName(a_name).empty()) {
        return false;
    }
    return SaveTo(PresetPath(a_name));
}

bool Settings::DeletePreset(const std::string& a_name)
{
    std::error_code ec;
    return std::filesystem::remove(PresetPath(a_name), ec);
}
