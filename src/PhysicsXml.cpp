#include "PhysicsXml.h"

namespace PhysicsXml
{
    namespace
    {
        using Templates = std::unordered_map<std::string, Props>;

        std::string_view Trim(std::string_view a_text)
        {
            const auto first = a_text.find_first_not_of(" \t\r\n");
            if (first == std::string_view::npos) {
                return {};
            }
            const auto last = a_text.find_last_not_of(" \t\r\n");
            return a_text.substr(first, last - first + 1);
        }

        std::optional<float> ParseFloat(std::string_view a_text)
        {
            a_text = Trim(a_text);
            float value = 0.0f;
            auto  result = std::from_chars(a_text.data(), a_text.data() + a_text.size(), value);
            if (result.ec != std::errc()) {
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

        void Merge(Props& a_props, pugi::xml_node a_element)
        {
            for (auto child : a_element.children()) {
                if (child.type() != pugi::node_element) {
                    continue;
                }
                const std::string tag = child.name();
                auto it = std::ranges::find_if(a_props, [&](const auto& p) { return p.first == tag; });
                if (it != a_props.end()) {
                    it->second = child;
                } else {
                    a_props.emplace_back(tag, child);
                }
            }
        }

        const Props& FindTemplate(const Templates& a_templates, const std::string& a_name)
        {
            auto it = a_templates.find(a_name);
            if (it == a_templates.end()) {
                it = a_templates.find("");
            }
            return it->second;
        }

        // SMP default blocks: an unnamed default changes "the current default" and inherits from it;
        // a named one starts from what it extends (or from the current default).
        void ReadDefault(Templates& a_templates, pugi::xml_node a_element)
        {
            // same as FSMP: start from what it extends (missing/empty = the current unnamed default)
            const std::string name = a_element.attribute("name").as_string();
            const std::string extends = a_element.attribute("extends").as_string();
            Props base = FindTemplate(a_templates, extends);
            Merge(base, a_element);
            a_templates[name] = std::move(base);
        }

        std::optional<float> PropFloat(const Props& a_props, std::string_view a_tag)
        {
            for (const auto& [tag, node] : a_props) {
                if (tag == a_tag) {
                    return ParseFloat(node.text().as_string());
                }
            }
            return std::nullopt;
        }

        // ---- editing helpers on the generated document ----

        float Lerp(float a, float b, float t) { return a + (b - a) * t; }

        // A readable list of what changed, shown in the menu as proof ("L Breast01  mass  2 -> 6").
        thread_local std::vector<std::string>* t_log = nullptr;
        thread_local std::string               t_owner;
        constexpr std::size_t                  kMaxLog = 400;

        void Log(const std::string& a_what, float a_old, float a_new)
        {
            if (t_log && t_log->size() < kMaxLog) {
                t_log->push_back(std::format("{}  {}  {} -> {}", t_owner, a_what, FormatFloat(a_old), FormatFloat(a_new)));
            }
        }

        // Sets a number and counts it if it really changed.
        void SetNumber(pugi::xml_text a_text, float a_old, float a_new, int& a_changed)
        {
            if (std::abs(a_new - a_old) > 1e-6f * std::max(1.0f, std::abs(a_old))) {
                a_text.set(FormatFloat(a_new).c_str());
                ++a_changed;
                const auto element = a_text.data().parent();
                Log(element ? element.name() : "value", a_old, a_new);
            }
        }

        void SetAttr(pugi::xml_attribute a_attr, float a_old, float a_new, int& a_changed, pugi::xml_node a_owner = {})
        {
            if (std::abs(a_new - a_old) > 1e-6f * std::max(1.0f, std::abs(a_old))) {
                a_attr.set_value(FormatFloat(a_new).c_str());
                ++a_changed;
                Log(a_owner ? std::format("{}.{}", a_owner.name(), a_attr.name()) : std::string(a_attr.name()), a_old, a_new);
            }
        }

        // a_seed: multiplying 0 gives 0, so a slider would be dead where the file has 0.
        // With a seed, going above x1 adds (factor - 1) * seed there instead.
        void ScaleText(pugi::xml_node a_parent, const char* a_tag, float a_factor, float a_min, float a_max, int& a_changed, float a_seed = 0.0f)
        {
            if (a_factor == 1.0f) {
                return;
            }
            auto node = a_parent.child(a_tag);
            if (!node) {
                return;
            }
            if (auto value = ParseFloat(node.text().as_string())) {
                const float next = *value == 0.0f && a_factor > 1.0f ? (a_factor - 1.0f) * a_seed : *value * a_factor;
                SetNumber(node.text(), *value, std::clamp(next, a_min, a_max), a_changed);
            }
        }

        constexpr const char* kAxes[3] = { "x", "y", "z" };

        void ScaleAxis(pugi::xml_node a_parent, const char* a_tag, int a_axis, float a_factor, float a_min, float a_max, int& a_changed, float a_seed = 0.0f)
        {
            if (a_factor == 1.0f) {
                return;
            }
            auto node = a_parent.child(a_tag);
            if (!node) {
                return;
            }
            auto attr = node.attribute(kAxes[a_axis]);
            if (!attr) {
                return;
            }
            if (auto value = ParseFloat(attr.as_string())) {
                const float next = *value == 0.0f && a_factor > 1.0f ? (a_factor - 1.0f) * a_seed : *value * a_factor;
                SetAttr(attr, *value, std::clamp(next, a_min, a_max), a_changed, node);
            }
        }

        void ScaleXYZ(pugi::xml_node a_parent, const char* a_tag, const Axis3& a_factor, float a_min, float a_max, int& a_changed, float a_seed = 0.0f)
        {
            for (int i = 0; i < 3; ++i) {
                ScaleAxis(a_parent, a_tag, i, a_factor[i], a_min, a_max, a_changed, a_seed);
            }
        }

        float Square(float a_value) { return a_value * a_value; }

        Axis3 Uniform(float a_value) { return Axis3{ a_value, a_value, a_value }; }

        Axis3 Mul(const Axis3& a, const Axis3& b) { return Axis3{ a.x * b.x, a.y * b.y, a.z * b.z }; }

        // Adds an offset to x/y/z of an element, creating it (with zeros) if the file doesn't have it.
        void AddXYZ(pugi::xml_node a_node, const Axis3& a_delta, int& a_changed)
        {
            if (a_delta == kZero3 || !a_node) {
                return;
            }
            for (int i = 0; i < 3; ++i) {
                if (a_delta[i] == 0.0f) {
                    continue;
                }
                auto attr = a_node.attribute(kAxes[i]);
                if (!attr) {
                    attr = a_node.append_attribute(kAxes[i]);
                    attr.set_value("0");
                }
                const float old = ParseFloat(attr.as_string()).value_or(0.0f);
                SetAttr(attr, old, old + a_delta[i], a_changed, a_node);
            }
        }

        pugi::xml_node ChildOrCreate(pugi::xml_node a_parent, const char* a_tag)
        {
            auto node = a_parent.child(a_tag);
            if (!node) {
                node = a_parent.append_child(a_tag);
            }
            return node;
        }

        // Bone damping is a 0..1 "share of motion removed". Calm > 1 removes more, < 1 removes less.
        void CalmDamping(pugi::xml_node a_parent, const char* a_tag, float a_calm, int& a_changed)
        {
            if (a_calm == 1.0f) {
                return;
            }
            auto node = a_parent.child(a_tag);
            if (!node) {
                return;
            }
            if (auto value = ParseFloat(node.text().as_string())) {
                const float keep = (1.0f - std::clamp(*value, 0.0f, 1.0f)) / a_calm;
                SetNumber(node.text(), *value, std::clamp(1.0f - keep, 0.0f, 0.99f), a_changed);
            }
        }

        // ---- the physics of hanging ----
        // A part hangs still where spring pull = gravity pull:  drop = weight * gravity / spring strength.
        // So "Let it hang" picks a drop and works out the spring strength for it, instead of just multiplying.

        // how far "Let it hang" = 1 lets a part drop, in game units
        float FullHang(Part a_part)
        {
            switch (a_part) {
            case Part::Breasts:  return 8.0f;
            case Part::Butt:     return 4.0f;
            case Part::Belly:    return 5.0f;
            case Part::Legs:     return 2.5f;
            case Part::Genitals: return 2.0f;
            default:             return 4.0f;
            }
        }

        constexpr float kHangSwing = 120.0f;  // spring strength per mass while hanging: about 1.7 swings per second

        // the part of a spring's drop: bones that hang on another moving bone only add a share
        float HangTarget(const PartTune& a_t, Part a_part, float a_room, bool a_anchored)
        {
            return a_t.hang * FullHang(a_part) * a_room * (a_anchored ? 1.0f : 0.35f);
        }

        // The file may leave a setting out; the engine then uses a built-in value. Write that first so a slider can change it.
        void FillIn(pugi::xml_node a_parent, const char* a_tag, const char* a_builtIn)
        {
            if (!a_parent.child(a_tag)) {
                a_parent.append_child(a_tag).text().set(a_builtIn);
            }
        }

        void FillInXYZ(pugi::xml_node a_parent, const char* a_tag)
        {
            auto node = ChildOrCreate(a_parent, a_tag);
            for (const char* axis : kAxes) {
                if (!node.attribute(axis)) {
                    node.append_attribute(axis) = "0";
                }
            }
        }

        const Axis3 kOnes{ 1.0f, 1.0f, 1.0f };

        // "Real size" for parts that hang: full gravity, like everything else in the world.
        // The body you made in BodySlide is drawn hanging already, so the springs carry most of the pull while you
        // stand upright. What's left to see grows with the size: twice the volume hangs about 1.6x as far.
        // As soon as you bend, lie down or jump, the full weight shows.
        constexpr float kRealGravity = 1.0f;

        // Breasts, "Real size": two springs instead of one.
        // Measured on a real breast that was lifted and dropped (Cai, Chen et al. 2018, J. Biomechanics): below its resting
        // place it is about 9x as stiff as above it (658 vs 73.5 N/m). Skin and ligaments are slack while it rises and pull
        // tight when it drops. That is what heavy looks like: slow at the top, caught firmly at the bottom.
        // Half a swing took 0.143 s above and 0.05 s below, for a small breast of about 0.16 kg.
        constexpr float kTissueAbove = 22.0f;      // radians per second
        constexpr float kTissueBelow = 62.8f;
        constexpr float kTissueMass = 0.34f;       // that breast compared to "normal" (500 ml each)
        constexpr float kTissueSide = 1.7f;        // forward and sideways: between the two (not measured by anyone I know of)
        constexpr float kTissueRise = 1.7f;        // room above the modeled place, game units at normal size
        constexpr float kTissueDrop = 5.0f;        // room downward past the resting place, if a helper bone catches it
        constexpr float kTissueStop = 0.2f;        // ... and without a helper bone: a springy stop just below it
        constexpr float kTissueStopBounce = 0.6f;

        // The numbers above are for a bare breast without any support. In Skyrim the body bobs, starts and stops much harder
        // than a person, so a big one gets thrown around - which looks light, not heavy. "Swing" goes from held firmly (0) to
        // the measured one (1): firmer, much calmer and with less room, while it still hangs just as low.
        constexpr float kHeldSpeed = 1.6f;       // times as fast
        constexpr float kHeldSize = 1.0f / 6.0f; // size slows it down less
        constexpr float kHeldAbove = 1.4f;       // also firm above the resting place, or it would float up while running
        constexpr float kHeldRise = 1.0f;
        constexpr float kHeldDrop = 2.0f;

        constexpr float kTiltRest = 0.21f;       // radians a breast of normal size tilts down at rest
        constexpr float kTiltMost = 0.80f;
        constexpr float kClear = 0.25f;          // share of the breast's radius it moves out, times how far it tilts
        constexpr float kBreastRadius = 3.46f;   // game units, a ball of 500 ml
        constexpr float kTurnSign = -1.0f;
        constexpr float kHeldTilt = 17.0f, kFreeTilt = 12.0f;  // radians per second
        constexpr float kTurnArm = 11.0f;        // 3.3 units squared
        constexpr float kFrontCalm = 3.0f;       // the front bones when held firmly: times as calm
        constexpr float kFrontRoom = 0.6f;       // ... and this much of their room

        // Butt, "Real size": muscle with a layer of fat on it. Much firmer than a breast: short, quick wobbles, hardly any hanging.
        // (Relaxed leg tissue wobbles at 10-15 Hz. I found no measurement for the butt itself, so these are chosen by eye.)
        constexpr float kButtSpeed = 23.0f;   // radians per second at normal size
        constexpr float kButtSink = 0.35f;    // game units at normal size
        constexpr float kButtRoom = 1.1f;
        constexpr float kButtTurn = 0.06f;    // radians

        constexpr float kSwingRoom = 5.0f;      // room to swing further down than it rests, game units at normal size
        constexpr float kRiseRoom = 3.0f;       // room to rise above its modeled place

        // how far a part of normal size visibly sinks while standing, in game units
        // A breast that can tilt sinks half as far: it gets down by turning, not by sliding
        float RealSink(Part a_part, bool a_tilts) { return a_part == Part::Breasts ? (a_tilts ? 0.45f : 1.4f) : 0.8f; }

        // "After-swing": how fast movement dies out, as a share of critical damping (1 = no swing at all). Measured on real
        // breasts: about 0.2. In the game that looks dead, because half of the energy already goes into the firm lower side.
        float Calm(const SizeTune& a_size) { return 0.5f * std::pow(0.08f, std::clamp(a_size.after, 0.0f, 1.0f)); }

        struct SpringLoad;
        float TissueSink(const SpringLoad& a_load, Part a_part);
        int   OutAxis(const SpringLoad& a_load);

        bool HasRealWeight(const SizeTune& a_size, const PartTune& a_t, Part a_part)
        {
            return a_size.enabled && a_size.effect > 0.05f && (a_part == Part::Breasts || a_part == Part::Butt) && !a_t.customGravity && a_t.hang <= 0.0f;
        }

        void ApplyBone(pugi::xml_node a_bone, const PartTune& a_t, Part a_part, float a_room, bool a_realWeight, int& a_changed)
        {
            constexpr float big = 1e9f;
            const auto&     adv = a_t.adv;

            ScaleText(a_bone, "mass", a_t.weight * (a_t.customGravity ? std::max(a_t.gravity, 1.0f) : 1.0f), 0.0001f, big, a_changed);

            // gravity: your own value or the file's; "Let it hang" needs enough of it to pull the part down
            auto        existing = a_bone.child("gravity-factor");
            const float old = existing ? ParseFloat(existing.text().as_string()).value_or(1.0f) : 1.0f;
            // FSMP clamps gravity-factor to 0..1. Above 1 the same extra drop is made with extra weight (above).
            float want = a_t.customGravity ? std::clamp(a_t.gravity, 0.0f, 1.0f) : old;
            if (a_t.hang > 0.0f) {
                want = std::max(want, std::min(1.0f, HangTarget(a_t, a_part, a_room, true) * kHangSwing / kGravity));
            }
            if (a_realWeight) {
                want = std::max(want, kRealGravity);
            }
            if (want != old) {
                auto node = existing ? existing : a_bone.append_child("gravity-factor");
                SetNumber(node.text(), old, want, a_changed);
            }

            if (a_t.bounce > 1.0f) FillIn(a_bone, "restitution", "0");
            if (a_t.calm > 1.0f) {
                FillIn(a_bone, "linearDamping", "0");
                FillIn(a_bone, "angularDamping", "0");
            }
            if (adv.rollingFriction > 1.0f) FillIn(a_bone, "rollingFriction", "0");
            if (adv.marginMultiplier != 1.0f) FillIn(a_bone, "margin-multiplier", "1");
            CalmDamping(a_bone, "linearDamping", a_t.calm, a_changed);
            CalmDamping(a_bone, "angularDamping", a_t.calm, a_changed);
            ScaleText(a_bone, "restitution", a_t.bounce, 0.0f, 1.0f, a_changed, 0.15f);

            ScaleXYZ(a_bone, "inertia", adv.inertia, 0.0f, big, a_changed);
            ScaleText(a_bone, "friction", adv.friction, 0.0f, big, a_changed, 0.2f);
            ScaleText(a_bone, "rollingFriction", adv.rollingFriction, 0.0f, big, a_changed, 0.1f);
            ScaleText(a_bone, "margin-multiplier", adv.marginMultiplier, 0.0f, big, a_changed, 0.5f);

            if (adv.comOffset != kZero3) {
                auto transform = ChildOrCreate(a_bone, "centerOfMassTransform");
                auto origin = ChildOrCreate(transform, "origin");
                AddXYZ(origin, adv.comOffset, a_changed);
            }
        }

        // what a spring is attached to and has to carry
        struct SpringLoad
        {
            Axis3 sag{ 0, 0, 0 };        // how the numbers change when the part drops one unit
            float massBefore = 0.0f;     // the moving mass the engine sees, original file
            float massNow = 0.0f;        // ... with your weight
            float pull = 0.0f;           // gravity pull on it with your values (mass * acceleration)
            float pullPlain = 0.0f;      // ... without the extra gravity "Let it hang" asked for
            float sizeMass = 1.0f;       // how much heavier "Real size" made it
            float sharedBy = 1.0f;       // how many springs hold this bone together
            float heavy = 1.0f;          // your "Heaviness"
            float sagSign = 1.0f;        // are this spring's numbers counted with the movement (1) or against it (-1)?
            float turnSign = 1.0f;       // the same for angles
            SizeTune size{};             // the Size tab
            bool  mirrored = false;      // this spring's numbers count the other way round than in the file
            float tissue = 0.0f;         // breasts with "Real size": how fast this size swings, compared to the measured breast (0 = off)
            float swing = 0.3f;          // your "Swing"
            Axis3 arm{ 0, 0, 0 };        // from the bone it hangs on to the breast bone (0,0,0 = unknown: no tilting)
            bool  butt = false;          // the butt with "Real size"
            bool  helper = false;        // a helper bone does the firm part below the resting place
            bool  sized = false;         // "Real size" is on
            bool  realWeight = false;    // ... and gives this part real weight
            bool  anchored = true;       // tied to the skeleton (not to another moving bone)
        };

        // The same spring, counted from the other bone: every number changes its sign, and lower and upper limits swap
        void MirrorSpring(pugi::xml_node a_spring, bool a_refA)
        {
            ChildOrCreate(a_spring, "useLinearReferenceFrameA").text().set(a_refA ? "true" : "false");
            auto minus = [](pugi::xml_attribute a_from) { return a_from ? -ParseFloat(a_from.as_string()).value_or(0.0f) : 0.0f; };
            for (const auto& [lowerTag, upperTag] : { std::pair{ "linearLowerLimit", "linearUpperLimit" }, std::pair{ "angularLowerLimit", "angularUpperLimit" } }) {
                auto lower = a_spring.child(lowerTag), upper = a_spring.child(upperTag);
                if (!lower || !upper) {
                    continue;
                }
                for (const char* axis : kAxes) {
                    const float lo = minus(upper.attribute(axis)), hi = minus(lower.attribute(axis));
                    if (lower.attribute(axis)) lower.attribute(axis) = lo;
                    if (upper.attribute(axis)) upper.attribute(axis) = hi;
                }
            }
            for (const char* tag : { "linearEquilibrium", "angularEquilibrium" }) {
                for (const char* axis : kAxes) {
                    if (auto a = a_spring.child(tag).attribute(axis)) a = minus(a);
                }
            }
        }

        void ApplySpring(pugi::xml_node a_spring, const PartTune& a_t, Part a_part, float a_room, const SpringLoad& a_load, float a_cap, int& a_changed)
        {
            constexpr float big = 1e9f;
            const auto&     adv = a_t.adv;

            if (a_t.bounce > 1.0f || adv.linBounce != kOnes) FillInXYZ(a_spring, "linearBounce");
            if (a_t.bounce > 1.0f || adv.angBounce != kOnes) FillInXYZ(a_spring, "angularBounce");
            if (a_t.hang > 0.0f) FillInXYZ(a_spring, "linearDamping");
            ScaleXYZ(a_spring, "angularStiffness", Mul(Uniform(a_t.firmness), adv.angStiffness), 0.0f, big, a_changed);
            ScaleXYZ(a_spring, "linearDamping", Mul(Uniform(a_t.calm), adv.springDamping), 0.0f, big, a_changed);
            ScaleXYZ(a_spring, "angularDamping", Mul(Uniform(a_t.calm), adv.angSpringDamping), 0.0f, big, a_changed);
            // Range scales the room there is; the per-axis rows can also open a direction the file has locked (0)
            ScaleXYZ(a_spring, "linearLowerLimit", Uniform(a_t.range), -big, big, a_changed);
            ScaleXYZ(a_spring, "linearUpperLimit", Uniform(a_t.range), -big, big, a_changed);
            ScaleXYZ(a_spring, "angularLowerLimit", Uniform(a_t.range), -3.1f, 3.1f, a_changed);
            ScaleXYZ(a_spring, "angularUpperLimit", Uniform(a_t.range), -3.1f, 3.1f, a_changed);
            ScaleXYZ(a_spring, "linearLowerLimit", adv.lowerLimit, -big, big, a_changed, -1.0f);
            ScaleXYZ(a_spring, "linearUpperLimit", adv.upperLimit, -big, big, a_changed, 1.0f);
            ScaleXYZ(a_spring, "angularLowerLimit", adv.angLowerLimit, -3.1f, 3.1f, a_changed, -0.05f);
            ScaleXYZ(a_spring, "angularUpperLimit", adv.angUpperLimit, -3.1f, 3.1f, a_changed, 0.05f);
            ScaleXYZ(a_spring, "linearBounce", Mul(Uniform(a_t.bounce), adv.linBounce), 0.0f, 1.0f, a_changed, 0.15f);
            ScaleXYZ(a_spring, "angularBounce", Mul(Uniform(a_t.bounce), adv.angBounce), 0.0f, 1.0f, a_changed, 0.15f);

            auto attrOf = [&](const char* a_tag, int a_axis) { return a_spring.child(a_tag).attribute(kAxes[a_axis]); };
            auto number = [&](const char* a_tag, int a_axis) { return ParseFloat(attrOf(a_tag, a_axis).as_string()).value_or(0.0f); };

            // Sag: scales the built-in droop; without one, going above x1 adds a droop toward the feet
            const bool hasDroop = number("linearEquilibrium", 0) != 0.0f || number("linearEquilibrium", 1) != 0.0f || number("linearEquilibrium", 2) != 0.0f;
            if (hasDroop) {
                ScaleXYZ(a_spring, "linearEquilibrium", Uniform(a_t.sag), -big, big, a_changed);
            } else if (a_t.sag > 1.0f && a_load.anchored) {
                const float add = a_t.sag - 1.0f;
                AddXYZ(ChildOrCreate(a_spring, "linearEquilibrium"), Axis3{ a_load.sag.x * add, a_load.sag.y * add, a_load.sag.z * add }, a_changed);
                for (int i = 0; i < 3; ++i) {  // and room to get there
                    const float to = a_load.sag[i] * add * 1.2f;
                    const char* tag = to > 0.0f ? "linearUpperLimit" : "linearLowerLimit";
                    const float now = number(tag, i);
                    if (std::abs(to) > 0.1f && number("linearLowerLimit", i) <= number("linearUpperLimit", i) && std::abs(now) < std::abs(to)) {
                        if (auto a = attrOf(tag, i)) SetAttr(a, now, to, a_changed, a_spring.child(tag));
                    }
                }
            }
            if (adv.restOffset != kZero3) {
                AddXYZ(ChildOrCreate(a_spring, "linearEquilibrium"), Mul(adv.restOffset, Uniform(a_load.mirrored ? -1.0f : 1.0f)), a_changed);
            }
            if (adv.restAngle != kZero3) {
                AddXYZ(ChildOrCreate(a_spring, "angularEquilibrium"), Mul(adv.restAngle, Uniform(a_load.mirrored ? -1.0f : 1.0f)), a_changed);
            }

            // Tilting: the whole breast turns down around the place where it is attached, like a real one. All its bones turn
            // together, so the shape stays. The spring is as strong as the weight needs, and it rests at the angle we want.
            if (a_load.tissue > 0.0f && a_load.arm != kZero3) {
                int down = 0, out = 0;
                for (int i = 1; i < 3; ++i) {
                    if (std::abs(a_load.sag[i]) > std::abs(a_load.sag[down])) down = i;
                    if (std::abs(a_load.arm[i]) > std::abs(a_load.arm[out])) out = i;
                }
                if (down != out) {
                    const int   axis = 3 - down - out;  // it turns around the direction that is left
                    // sag says how the numbers change when it drops; these numbers count against the movement (3BA) or with it
                    const float drop = a_load.sag[down] * a_load.sagSign > 0.0f ? 1.0f : -1.0f;
                    const bool  even = (axis + 1) % 3 == out;
                    const float turn = (even ? 1.0f : -1.0f) * (a_load.arm[out] > 0.0f ? 1.0f : -1.0f) * drop * a_load.turnSign;
                    const float reach = std::abs(a_load.arm[out]);
                    const float inertia = a_load.massNow * (reach * reach + kTurnArm);
                    const float speed = Lerp(kHeldTilt, kFreeTilt, a_load.swing);
                    const float strength = inertia * speed * speed * a_t.firmness * adv.angStiffness[axis];
                    const float rest = std::min(kTiltRest * a_load.size.tilt * a_load.heavy * std::cbrt(a_load.sizeMass), kTiltMost);
                    const float pulled = a_load.pull * reach / std::max(strength, 1.0f);
                    const float room = Lerp(0.20f, 0.30f, a_load.swing) * a_t.range / std::max(a_room, 0.1f);
                    const float upward = Lerp(0.05f, 0.12f, a_load.swing) * a_t.range / std::max(a_room, 0.1f);
                    FillInXYZ(a_spring, "angularStiffness");
                    FillInXYZ(a_spring, "angularDamping");
                    FillInXYZ(a_spring, "angularEquilibrium");
                    auto put = [&](const char* a_tag, float a_value) {
                        if (auto a = attrOf(a_tag, axis)) SetAttr(a, number(a_tag, axis), a_value, a_changed, a_spring.child(a_tag));
                    };
                    put("angularStiffness", strength);
                    put("angularDamping", 2.0f * Calm(a_load.size) * inertia * speed * a_t.calm * adv.angSpringDamping[axis]);
                    put("angularEquilibrium", turn * (rest - pulled));
                    const float lowest = turn * (rest + room), highest = -turn * upward;
                    put("angularLowerLimit", std::min(lowest, highest));
                    put("angularUpperLimit", std::max(lowest, highest));
                    // turning left and right: the file's spring is made for a light bone, with real weight it would drift for seconds
                    const float yaw = strength / std::clamp(a_load.size.side, 0.25f, 2.0f);
                    if (auto a = attrOf("angularStiffness", down); a && number("angularStiffness", down) < yaw) {
                        SetAttr(a, number("angularStiffness", down), yaw, a_changed, a_spring.child("angularStiffness"));
                        if (auto d = attrOf("angularDamping", down)) {
                            SetAttr(d, number("angularDamping", down), 2.0f * Calm(a_load.size) * std::sqrt(yaw * inertia) * a_t.calm * adv.angSpringDamping[down], a_changed, a_spring.child("angularDamping"));
                        }
                    }
                    ChildOrCreate(a_spring, "angularStiffnessLimited").text().set("false");
                }
            }

            // Spring strength. The engine never uses more than cap * mass. Files often ask for much more, and then
            // Firmness or Weight would change a number without changing anything you can see. So changes start
            // from the strength that is really used.
            const bool  limited = std::string_view(a_spring.child("linearStiffnessLimited").text().as_string("true")) != "false";
            const float usable = limited && a_load.massBefore > 0.0f ? a_cap * a_load.massBefore : big;
            const float target = a_t.hang > 0.0f ? HangTarget(a_t, a_part, a_room, a_load.anchored) : 0.0f;
            // Bigger parts are held by more tissue. With the same springs, 6x the mass would swing in slow motion.
            // Springs grow with it, only a bit less than the mass, so big parts swing slower but don't float.
            // "Heaviness" decides how much slower: heavy things take their time.
            const float sizeSpring = !a_load.sized    ? 1.0f :
                                     a_load.realWeight ? std::pow(a_load.sizeMass, std::clamp(1.0f - 0.45f * a_load.heavy, 0.35f, 1.0f)) * (1.0f - 0.15f * a_load.heavy) * Lerp(1.8f, 1.0f, a_load.swing) :
                                                         std::pow(a_load.sizeMass, 5.0f / 6.0f);
            const bool  weightChanged = std::abs(a_load.massNow - a_load.massBefore) > 1e-6f * a_load.massBefore;
            for (int i = 0; i < 3; ++i) {
                auto attr = attrOf("linearStiffness", i);
                if (!attr) {
                    continue;
                }
                const float old = number("linearStiffness", i);
                const float factor = a_t.firmness * adv.stiffness[i];
                float       next = (weightChanged || factor < 1.0f ? std::min(old, usable) : old) * factor * sizeSpring;

                const float along = std::abs(a_load.sag[i]);  // how much this axis points at the floor
                if (target > 0.0f && along > 0.25f && a_load.pull > 0.0f) {
                    // the file may rest the part a bit higher or lower than modeled: count that in
                    const float rest = number("linearEquilibrium", i) * (a_load.sag[i] > 0.0f ? 1.0f : -1.0f);
                    const float stretch = std::max(target * along - rest, 0.05f);
                    const float soft = a_load.pull * along / stretch;
                    const float held = std::min(next, limited && a_load.massNow > 0.0f ? a_cap * a_load.massNow : big);
                    if (a_load.pullPlain * along < stretch * held) {  // it wouldn't drop that far by itself
                        const bool softer = soft < next;
                        next = soft;
                        // soft springs swing for a long time: keep it from wobbling forever
                        if (auto damping = attrOf("linearDamping", i); damping && softer) {
                            const float was = number("linearDamping", i);
                            const float calm = 0.7f * std::sqrt(next * a_load.massNow) * std::max(a_t.calm, 0.1f);
                            if (calm > was) {
                                SetAttr(damping, was, calm, a_changed, a_spring.child("linearDamping"));
                            }
                        }
                    }
                    // make sure there is room on the side it drops to
                    const float room = target * along * 1.35f;
                    const float lo = number("linearLowerLimit", i);
                    const float hi = number("linearUpperLimit", i);
                    if (lo <= hi) {
                        if (a_load.sag[i] > 0.0f && hi < room) {
                            if (auto a = attrOf("linearUpperLimit", i)) SetAttr(a, hi, room, a_changed, a_spring.child("linearUpperLimit"));
                        } else if (a_load.sag[i] < 0.0f && lo > -room) {
                            if (auto a = attrOf("linearLowerLimit", i)) SetAttr(a, lo, -room, a_changed, a_spring.child("linearLowerLimit"));
                        }
                    }
                }
                if (a_load.tissue > 0.0f) {
                    // same tissue, more of it: swings slower with the cube root of the weight
                    float speed = kTissueAbove * a_load.tissue * (along > 0.5f ? Lerp(kHeldAbove, 1.0f, a_load.swing) : kTissueSide);
                    if (!a_load.anchored) {
                        speed = std::min(kTissueBelow * 0.64f * a_load.tissue, Lerp(28.0f, 14.7f, a_load.swing));  // front part follows closely
                    }
                    if (a_load.anchored && along <= 0.5f && a_load.arm != kZero3 && i != OutAxis(a_load)) {
                        speed /= std::sqrt(std::clamp(a_load.size.side, 0.25f, 2.0f));
                    }
                    speed = std::min(speed, std::sqrt(a_cap) * 2.0f);
                    next = a_load.massNow * speed * speed * factor / (a_load.anchored ? 1.0f : a_load.sharedBy);
                }
                SetAttr(attr, old, std::clamp(next, 0.0f, big), a_changed, a_spring.child("linearStiffness"));

                const float held = std::min(next, limited && a_load.massNow > 0.0f && a_load.tissue <= 0.0f ? a_cap * a_load.massNow : big);
                // damping has to grow with the weight too, or heavy parts swing forever
                if (weightChanged || a_load.sized) {
                    if (auto damping = attrOf("linearDamping", i)) {
                        const float was = number("linearDamping", i);
                        const float before = std::min(old, usable) * a_load.massBefore;
                        float       goal = before > 0.0f ? was * std::sqrt(held * a_load.massNow / before) : was;
                        if (a_load.sized) {
                            goal = std::max(goal, 2.0f * (a_load.realWeight ? Calm(a_load.size) : 0.18f) * std::sqrt(held * a_load.massNow) * std::max(a_t.calm, 0.1f));
                        }
                        if (a_load.tissue > 0.0f) {
                            goal = 2.0f * std::max(Calm(a_load.size), a_load.anchored ? 0.0f : 0.1f) * std::sqrt(held * a_load.massNow) * std::max(a_t.calm * adv.springDamping[i], 0.1f);
                            SetAttr(damping, was, goal, a_changed, a_spring.child("linearDamping"));
                        } else if (goal > was) {
                            SetAttr(damping, was, goal, a_changed, a_spring.child("linearDamping"));
                        }
                    }
                }
                if (a_load.realWeight && held > 0.0f) {
                    const float side = a_load.sag[i] > 0.0f ? 1.0f : -1.0f;
                    const float sink = RealSink(a_part, a_load.arm != kZero3) * a_load.heavy * (a_part == Part::Breasts ? a_load.size.sink : 1.0f) * std::pow(a_load.sizeMass, 2.0f / 3.0f) * (a_load.anchored ? 1.0f : 0.35f);
                    const float drop = a_load.pull / a_load.sharedBy * along / held;
                    // firm springs wouldn't let it hang that low by themselves: then its resting place is moved down instead
                    if (along > 0.05f && (drop > sink * along || a_load.tissue > 0.0f)) {
                        Axis3 lift{ 0, 0, 0 };
                        lift[i] = -side * (drop - sink * along);
                        AddXYZ(ChildOrCreate(a_spring, "linearEquilibrium"), lift, a_changed);
                    }
                    // Room to show the weight. Body files leave more room up than down (made for almost no gravity), so a
                    // heavy part slams into the bottom and gets thrown up. Heavy things do the opposite: lots of room to
                    // drop, little to fly up. The sides get enough to lean over when you bend or lie down.
                    const float lo = number("linearLowerLimit", i), hi = number("linearUpperLimit", i);
                    const bool  locked = lo > hi || (lo == 0.0f && hi == 0.0f);
                    if (!locked) {
                        auto set = [&](const char* a_tag, float a_old, float a_new) {
                            if (a_new != a_old) {
                                if (auto a = attrOf(a_tag, i)) SetAttr(a, a_old, a_new, a_changed, a_spring.child(a_tag));
                            }
                        };
                        const float size = std::cbrt(a_load.sizeMass) * (a_load.anchored ? 1.0f : 0.35f);
                        const float roomDown = side > 0.0f ? hi : -lo;
                        const float roomUp = side > 0.0f ? -lo : hi;
                        float       down = std::max(roomDown, sink * 0.8f);
                        float       up = std::max(roomUp, sink * 0.8f);
                        if (along > 0.5f) {
                            down = std::max(roomDown, sink + kSwingRoom * size);
                            up = std::min(roomUp, std::max(kRiseRoom * size, 0.5f));
                            if (a_load.tissue > 0.0f && a_load.anchored) {
                                // (Range already includes the part's size)
                                up = Lerp(kHeldRise, kTissueRise, a_load.swing) * a_t.range * (side > 0.0f ? adv.lowerLimit[i] : adv.upperLimit[i]);
                                down = sink + (a_load.helper ? Lerp(kHeldDrop, kTissueDrop, a_load.swing) : kTissueStop) * a_t.range * (side > 0.0f ? adv.upperLimit[i] : adv.lowerLimit[i]);
                                if (!a_load.helper) {
                                    FillInXYZ(a_spring, "linearBounce");
                                    if (auto b = attrOf("linearBounce", i)) {
                                        SetAttr(b, number("linearBounce", i), kTissueStopBounce * a_load.swing, a_changed, a_spring.child("linearBounce"));
                                    }
                                }
                            }
                        }
                        float upper = side > 0.0f ? down : up;
                        float lower = side > 0.0f ? -up : -down;
                        if (a_load.tissue > 0.0f && a_load.arm != kZero3 && along <= 0.5f) {
                            if (i == OutAxis(a_load)) {
                                // The chest is a wall: forward is free, backward almost not. And while a breast hangs, its underside
                                // turns toward the body, so it needs to sit a little further out.
                                const float out = a_load.arm[i] * a_load.sagSign > 0.0f ? 1.0f : -1.0f;
                                const float clear = kClear * a_load.size.clear * kBreastRadius * std::cbrt(a_load.sizeMass) *
                                                    std::sin(std::min(kTiltRest * a_load.size.tilt * a_load.heavy * std::cbrt(a_load.sizeMass), kTiltMost));
                                Axis3 move{ 0, 0, 0 };
                                move[i] = out * clear;
                                AddXYZ(ChildOrCreate(a_spring, "linearEquilibrium"), move, a_changed);
                                const float room = out > 0.0f ? upper : -lower;
                                const float back = Lerp(0.15f, room, std::clamp(a_load.size.press, 0.0f, 1.0f)) - clear;
                                upper = out > 0.0f ? room + clear : back;
                                lower = out > 0.0f ? -back : -(room + clear);
                            } else {
                                upper *= std::max(a_load.size.side, 0.05f);
                                lower *= std::max(a_load.size.side, 0.05f);
                            }
                        }
                        set("linearUpperLimit", hi, upper);
                        set("linearLowerLimit", lo, lower);
                    }
                }
            }
        }

        // which of the spring's axes points away from the chest
        int OutAxis(const SpringLoad& a_load)
        {
            int out = 0;
            for (int i = 1; i < 3; ++i) {
                if (std::abs(a_load.arm[i]) > std::abs(a_load.arm[out])) out = i;
            }
            return out;
        }

        float TissueSink(const SpringLoad& a_load, Part a_part)
        {
            return RealSink(a_part, a_load.arm != kZero3) * a_load.heavy * (a_part == Part::Breasts ? a_load.size.sink : 1.0f) * std::pow(a_load.sizeMass, 2.0f / 3.0f);
        }

        void ApplyButt(pugi::xml_node a_spring, const PartTune& a_t, float a_room, const SpringLoad& a_load, int& a_changed)
        {
            const auto& adv = a_t.adv;
            auto put = [&](const char* a_tag, int a_axis, float a_value) {
                FillInXYZ(a_spring, a_tag);
                auto a = a_spring.child(a_tag).attribute(kAxes[a_axis]);
                SetAttr(a, ParseFloat(a.as_string()).value_or(0.0f), a_value, a_changed, a_spring.child(a_tag));
            };
            const float length = std::cbrt(a_load.sizeMass);
            const float mass = a_load.massNow / a_load.sharedBy;
            const float speed = kButtSpeed * Lerp(1.4f, 0.8f, a_load.swing) * std::pow(std::max(length, 0.3f), -0.75f);
            const float calm = std::clamp(1.4f * Calm(a_load.size), 0.05f, 0.7f) * a_t.calm;
            const float range = a_t.range / std::max(a_room, 0.1f);
            for (int i = 0; i < 3; ++i) {
                const float down = a_load.sag[i];
                const float k = mass * speed * speed * a_t.firmness * adv.stiffness[i];
                const float sink = kButtSink * a_load.heavy * length * down;
                const float room = Lerp(0.35f, kButtRoom, a_load.swing) * length * range;
                put("linearStiffness", i, k);
                put("linearDamping", i, 2.0f * calm * adv.springDamping[i] * mass * speed);
                put("linearEquilibrium", i, sink - a_load.pull / a_load.sharedBy * down / std::max(k, 1.0f) + adv.restOffset[i] * (a_load.mirrored ? -1.0f : 1.0f));
                put("linearLowerLimit", i, -room * adv.lowerLimit[i] + std::min(sink, 0.0f));
                put("linearUpperLimit", i, room * adv.upperLimit[i] + std::max(sink, 0.0f));
                put("linearBounce", i, 0.0f);
                const float inertia = mass * 2.0f;
                put("angularStiffness", i, inertia * speed * speed * adv.angStiffness[i]);
                put("angularDamping", i, 2.0f * calm * inertia * speed * adv.angSpringDamping[i]);
                put("angularLowerLimit", i, -kButtTurn * range * adv.angLowerLimit[i]);
                put("angularUpperLimit", i, kButtTurn * range * adv.angUpperLimit[i]);
                put("angularBounce", i, 0.0f);
            }
            ChildOrCreate(a_spring, "linearStiffnessLimited").text().set("false");
        }

        // The numbers of a finished spring
        LiveValues ReadLive(pugi::xml_node a_spring)
        {
            auto read = [&](const char* a_tag) {
                Axis3 out{ 0, 0, 0 };
                for (int i = 0; i < 3; ++i) {
                    out[i] = ParseFloat(a_spring.child(a_tag).attribute(kAxes[i]).as_string()).value_or(0.0f);
                }
                return out;
            };
            LiveValues v;
            v.stiffness = read("linearStiffness");
            v.damping = read("linearDamping");
            v.rest = read("linearEquilibrium");
            v.turnStiffness = read("angularStiffness");
            v.turnDamping = read("angularDamping");
            v.turnRest = read("angularEquilibrium");
            return v;
        }

        // Where the ribs are and which points of the breast can rest on them
        void AddRibs(LiveSpring& a_out, const SpringLoad& a_load)
        {
            constexpr float kChest = 10.0f;  // about 14 cm: half the width of a ribcage
            const int       out = OutAxis(a_load);
            int             down = 0;
            for (int i = 1; i < 3; ++i) {
                if (std::abs(a_load.sag[i]) > std::abs(a_load.sag[down])) down = i;
            }
            if (down == out) {
                return;
            }
            const int   side = 3 - down - out;
            const float length = std::cbrt(a_load.sizeMass);
            const float radius = std::min(kBreastRadius * length, kChest * 0.9f);
            const float downSign = a_load.sag[down] > 0.0f ? 1.0f : -1.0f;  // (numbers count with the movement here)
            // (gravity on the front and the springs of the front bones hold it at about 80% of the angle asked for)
            const float tilt = 0.8f * std::min(kTiltRest * a_load.size.tilt * a_load.heavy * length, kTiltMost);
            const float clear = kClear * a_load.size.clear * kBreastRadius * length * std::sin(tilt);
            a_out.outAxis = out;
            a_out.downAxis = down;
            a_out.outSign = a_load.arm[out] > 0.0f ? 1.0f : -1.0f;
            a_out.chest = kChest;
            const float spots[3][2] = { { 0.9f, 0.0f }, { 0.65f, 0.65f }, { 0.65f, -0.65f } };  // down, sideways
            for (int i = 0; i < 3; ++i) {
                const float d = spots[i][0] * radius, s = spots[i][1] * radius;
                const float o = std::sqrt(kChest * kChest - s * s) - kChest;  // on the ribs
                a_out.touch[i] = Axis3{ 0, 0, 0 };
                a_out.touch[i][down] = d * downSign;
                a_out.touch[i][side] = s;
                a_out.touch[i][out] = o * a_out.outSign;
                // hanging: turned down, a bit lower, a bit further out
                const float restOut = o * std::cos(tilt) - d * std::sin(tilt) + clear;
                a_out.now.touchRest[i] = std::max(0.0f, kChest - std::sqrt(s * s + (restOut + kChest) * (restOut + kChest)));
            }
        }

        // The firm part below the resting place. FSMP has no spring that works in one direction only (its "non-Hookean"
        // settings do nothing in current builds: the change to Bullet they need isn't applied). So a helper bone does it:
        // it sits still at the resting place on a stiff spring, and the breast can push it down but not pull it up.
        void AddHelper(pugi::xml_node a_system, pugi::xml_node a_spring, const std::string& a_bone, const SpringFrame& a_frame, const SpringLoad& a_load, float a_cap, Part a_part)
        {
            int axis = 0;
            for (int i = 1; i < 3; ++i) {
                if (std::abs(a_load.sag[i]) > std::abs(a_load.sag[axis])) axis = i;
            }
            const float side = a_load.sag[axis] > 0.0f ? 1.0f : -1.0f;
            const float sink = TissueSink(a_load, a_part) * std::abs(a_load.sag[axis]);
            // FSMP's steps get longer when your FPS drops, up to 1/60 s: design for that, or it explodes after a slowdown
            const float step = std::max(1.0f / 60.0f, 0.25f / std::sqrt(a_cap));
            // As measured, the lower side is 2.85x as fast. That firm floor also stops all movement after a swing or two, so
            // "After-swing" makes it softer.
            const float above = std::min(kTissueAbove * a_load.tissue * Lerp(kHeldAbove, 1.0f, a_load.swing), 0.85f / step);
            const float firm = Lerp(kTissueBelow / kTissueAbove, 1.1f, 1.0f - Square(1.0f - std::clamp(a_load.size.after, 0.0f, 1.0f)));
            const float below = std::min(above * firm, 0.9f / step);
            // too light a helper on a stiff spring makes the simulation explode; too heavy a one swallows the bounce
            const float x = below * step * below * step;
            const float light = std::clamp(x / (2.5f - x), 0.15f, 0.6f);
            const float mass = a_load.massNow * light;
            const float hold = a_load.massNow * ((1.0f + light) * below * below - above * above);

            auto xyz = [](pugi::xml_node a_node, const char* a_tag, float a_x, float a_y, float a_z) {
                auto child = a_node.append_child(a_tag);
                child.append_attribute("x") = a_x;
                child.append_attribute("y") = a_y;
                child.append_attribute("z") = a_z;
            };
            auto text = [](pugi::xml_node a_node, const char* a_tag, float a_value) { a_node.append_child(a_tag).text().set(a_value); };

            auto bone = a_system.insert_child_before("bone", a_system.first_child());
            bone.append_attribute("name") = a_bone.c_str();
            text(bone, "mass", mass);
            xyz(bone, "inertia", mass * 25.0f, mass * 25.0f, mass * 25.0f);
            for (const char* tag : { "linearDamping", "angularDamping", "friction", "rollingFriction", "restitution", "gravity-factor", "wind-factor" }) {
                text(bone, tag, 0.0f);
            }

            auto axisOnly = [&](float a_value, float a_others) {
                Axis3 v{ a_others, a_others, a_others };
                v[axis] = a_value;
                return v;
            };
            auto make = [&](const char* a_moving, const char* a_still, bool a_frameOnMoving) {
                auto c = a_system.append_child("generic-constraint");
                c.append_attribute("bodyA") = a_frame.movingIsA ? a_moving : a_still;
                c.append_attribute("bodyB") = a_frame.movingIsA ? a_still : a_moving;
                auto frame = c.append_child(a_frame.movingIsA == a_frameOnMoving ? "frameInA" : "frameInB");
                auto basis = frame.append_child("basis");
                const char* names[4] = { "x", "y", "z", "w" };
                for (int i = 0; i < 4; ++i) {
                    basis.append_attribute(names[i]) = a_frame.quat[i];
                }
                xyz(frame, "origin", 0, 0, 0);
                c.append_child("useLinearReferenceFrameA").text().set(a_frame.refA ? "true" : "false");
                return c;
            };
            const char* moving = a_spring.attribute(a_frame.movingIsA ? "bodyA" : "bodyB").value();
            const char* still = a_spring.attribute(a_frame.movingIsA ? "bodyB" : "bodyA").value();
            {
                auto c = make(a_bone.c_str(), still, false);
                auto lo = axisOnly(-60.0f, 0.0f), hi = axisOnly(60.0f, 0.0f), k = axisOnly(hold, 0.0f);
                auto d = axisOnly(2.0f * 0.5f * Calm(a_load.size) * a_load.massNow * below, 0.0f), rest = axisOnly(side * sink, 0.0f);
                xyz(c, "linearLowerLimit", lo.x, lo.y, lo.z);
                xyz(c, "linearUpperLimit", hi.x, hi.y, hi.z);
                xyz(c, "angularLowerLimit", 0, 0, 0);
                xyz(c, "angularUpperLimit", 0, 0, 0);
                xyz(c, "linearStiffness", k.x, k.y, k.z);
                xyz(c, "angularStiffness", 0, 0, 0);
                xyz(c, "linearDamping", d.x, d.y, d.z);
                xyz(c, "angularDamping", 0, 0, 0);
                xyz(c, "linearEquilibrium", rest.x, rest.y, rest.z);
                xyz(c, "angularEquilibrium", 0, 0, 0);
                xyz(c, "linearBounce", 0, 0, 0);
                xyz(c, "angularBounce", 0, 0, 0);
                c.append_child("linearStiffnessLimited").text().set("false");
                c.append_child("springDampingLimited").text().set("true");
            }
            {
                // free in every direction, except: the breast can't go below the helper (lower > upper = free)
                auto c = make(moving, a_bone.c_str(), true);
                auto lo = axisOnly(side > 0.0f ? -90.0f : 0.0f, 1.0f), hi = axisOnly(side > 0.0f ? 0.0f : 90.0f, -1.0f);
                xyz(c, "linearLowerLimit", lo.x, lo.y, lo.z);
                xyz(c, "linearUpperLimit", hi.x, hi.y, hi.z);
                xyz(c, "angularLowerLimit", 1, 1, 1);
                xyz(c, "angularUpperLimit", -1, -1, -1);
                for (const char* tag : { "linearStiffness", "angularStiffness", "linearDamping", "angularDamping", "linearEquilibrium", "angularEquilibrium", "linearBounce", "angularBounce" }) {
                    xyz(c, tag, 0, 0, 0);
                }
            }
        }

        // <stiffspring-constraint>: keeps the two bones between min and max distance (x their starting distance)
        void ApplyStiffSpring(pugi::xml_node a_spring, const PartTune& a_t, int& a_changed)
        {
            constexpr float big = 1e9f;
            const float     hangSoft = a_t.hang > 0.0f ? Lerp(1.0f, 0.08f, a_t.hang) : 1.0f;
            const float     hangRoom = a_t.hang > 0.0f ? Lerp(1.0f, 3.0f, a_t.hang) : 1.0f;
            const auto&     adv = a_t.adv;
            const int       axis = a_t.hangAxis < 0 ? 2 : a_t.hangAxis;
            const float     stiff = a_t.firmness * adv.stiffness[axis] * hangSoft;
            ScaleText(a_spring, "stiffness", stiff, 0.0f, big, a_changed);
            ScaleText(a_spring, "damping", a_t.calm * adv.springDamping[axis], 0.0f, big, a_changed);

            const float room = a_t.range * hangRoom;
            if (auto node = a_spring.child("maxDistanceFactor")) {
                if (auto v = ParseFloat(node.text().as_string())) {
                    SetNumber(node.text(), *v, 1.0f + (*v - 1.0f) * room * adv.upperLimit[axis], a_changed);
                }
            }
            if (auto node = a_spring.child("minDistanceFactor")) {
                if (auto v = ParseFloat(node.text().as_string())) {
                    SetNumber(node.text(), *v, std::max(0.0f, 1.0f - (1.0f - *v) * room * adv.lowerLimit[axis]), a_changed);
                }
            }
        }

        // <conetwist-constraint>: a joint with angle limits (X = twist, Y = plane, Z = cone)
        void ApplyConeTwist(pugi::xml_node a_spring, const PartTune& a_t, int& a_changed)
        {
            const auto& adv = a_t.adv;
            const float hangRoom = a_t.hang > 0.0f ? Lerp(1.0f, 2.0f, a_t.hang) : 1.0f;
            auto        scaleAngle = [&](std::initializer_list<const char*> a_names, float a_factor) {
                for (auto name : a_names) {
                    if (auto node = a_spring.child(name)) {
                        if (auto v = ParseFloat(node.text().as_string())) {
                            SetNumber(node.text(), *v, std::clamp(*v * a_factor, 0.0f, 3.14f), a_changed);
                        }
                    }
                }
            };
            const float range = a_t.range * hangRoom;
            scaleAngle({ "twistSpan", "twistLimit", "limitX" }, range * 0.5f * (adv.angLowerLimit.x + adv.angUpperLimit.x));
            scaleAngle({ "swingSpan2", "planeLimit", "limitY" }, range * 0.5f * (adv.angLowerLimit.y + adv.angUpperLimit.y));
            scaleAngle({ "swingSpan1", "coneLimit", "limitZ" }, range * 0.5f * (adv.angLowerLimit.z + adv.angUpperLimit.z));
            // softer limits when less firm (0 = hard stop, 1 = soft)
            if (auto node = a_spring.child("limitSoftness")) {
                if (auto v = ParseFloat(node.text().as_string())) {
                    SetNumber(node.text(), *v, std::clamp(*v / std::max(a_t.firmness, 0.01f), 0.0f, 1.0f), a_changed);
                }
            }
        }

        const char* SpringTag(SpringKind a_kind)
        {
            switch (a_kind) {
            case SpringKind::StiffSpring:
                return "stiffspring-constraint";
            case SpringKind::ConeTwist:
                return "conetwist-constraint";
            default:
                return "generic-constraint";
            }
        }

        bool IsShape(std::string_view a_tag)
        {
            return a_tag == "per-triangle-shape" || a_tag == "per-vertex-shape";
        }

        void ApplyShape(pugi::xml_node a_shape, const ShapeTune& a_t, int& a_changed, const std::vector<std::string>& a_movingBones)
        {
            // only skin that a moving bone controls strongly takes part in collision (FSMP <weight-threshold>)
            if (a_t.skinThreshold > 0.0f) {
                for (const auto& bone : a_movingBones) {
                    pugi::xml_node existing;
                    for (auto child : a_shape.children("weight-threshold")) {
                        if (std::string_view(child.attribute("bone").as_string()) == bone) {
                            existing = child;
                        }
                    }
                    const float old = existing ? ParseFloat(existing.text().as_string()).value_or(0.0f) : 0.0f;
                    if (a_t.skinThreshold > old) {
                        auto node = existing ? existing : a_shape.append_child("weight-threshold");
                        if (!existing) {
                            node.append_attribute("bone") = bone.c_str();
                        }
                        node.text().set(FormatFloat(a_t.skinThreshold).c_str());
                        ++a_changed;
                        if (t_log && t_log->size() < kMaxLog) {
                            t_log->push_back(std::format("{}  skin threshold {}  {} -> {}", t_owner, bone, FormatFloat(old), FormatFloat(a_t.skinThreshold)));
                        }
                    }
                }
            }

            ScaleText(a_shape, "margin", a_t.margin, 0.0f, 1e6f, a_changed);
            ScaleText(a_shape, "prenetration", a_t.penetration, 0.0f, 1e6f, a_changed);
            ScaleText(a_shape, "penetration", a_t.penetration, 0.0f, 1e6f, a_changed);

            std::vector<pugi::xml_node> remove;
            for (auto child : a_shape.children("no-collide-with-tag")) {
                const std::string tag(Trim(child.text().as_string()));
                if (std::ranges::find(a_t.allowTags, tag) != a_t.allowTags.end()) {
                    remove.push_back(child);
                }
            }
            for (auto node : remove) {
                if (t_log && t_log->size() < kMaxLog) {
                    t_log->push_back(std::format("{}  now collides with  {}", t_owner, Trim(node.text().as_string())));
                }
                a_shape.remove_child(node);
                ++a_changed;
            }
            for (const auto& tag : a_t.blockTags) {
                bool already = false;
                for (auto child : a_shape.children("no-collide-with-tag")) {
                    already |= Trim(child.text().as_string()) == tag;
                }
                if (!already) {
                    a_shape.append_child("no-collide-with-tag").text().set(tag.c_str());
                    ++a_changed;
                    if (t_log && t_log->size() < kMaxLog) {
                        t_log->push_back(std::format("{}  no longer collides with  {}", t_owner, tag));
                    }
                }
            }
        }

        // ---- single values (the XML editor) ----
        // key: "bone|L Breast01|mass", "spring|3|A>B|linearStiffness.z", "bone|X|centerOfMassTransform/origin.y"
        std::string BoneKey(const std::string& a_name) { return "bone|" + a_name + "|"; }
        std::string SpringKey(std::size_t a_index, const Spring& a_spring) { return std::format("spring|{}|{}>{}|", a_index, a_spring.bodyB, a_spring.bodyA); }

        void CollectValues(pugi::xml_node a_node, const std::string& a_prefix, const std::string& a_path, std::vector<RawValue>& a_out)
        {
            for (const char* axis : { "x", "y", "z", "w" }) {
                if (auto attr = a_node.attribute(axis)) {
                    if (auto v = ParseFloat(attr.as_string())) {
                        a_out.push_back({ a_prefix + a_path + "." + axis, a_path + " " + axis, *v });
                    }
                }
            }
            bool nested = false;
            for (auto child : a_node.children()) {
                if (child.type() == pugi::node_element) {
                    nested = true;
                    CollectValues(child, a_prefix, a_path + "/" + child.name(), a_out);
                }
            }
            if (!nested) {
                if (auto v = ParseFloat(a_node.text().as_string())) {
                    a_out.push_back({ a_prefix + a_path, a_path, *v });
                }
            }
        }

        void ApplyRaw(pugi::xml_node a_element, const std::string& a_prefix, const std::map<std::string, float>& a_raw, int& a_changed)
        {
            for (auto it = a_raw.lower_bound(a_prefix); it != a_raw.end() && it->first.starts_with(a_prefix); ++it) {
                std::string path = it->first.substr(a_prefix.size());
                std::string axis;
                if (const auto dot = path.rfind('.'); dot != std::string::npos) {
                    axis = path.substr(dot + 1);
                    path.resize(dot);
                }
                auto node = a_element.first_element_by_path(path.c_str());
                if (!node) {
                    continue;
                }
                if (axis.empty()) {
                    SetNumber(node.text(), ParseFloat(node.text().as_string()).value_or(0.0f), it->second, a_changed);
                } else if (auto attr = node.attribute(axis.c_str())) {
                    SetAttr(attr, ParseFloat(attr.as_string()).value_or(0.0f), it->second, a_changed, node);
                }
            }
        }

        // ---- where the part comes to rest under gravity (a small solver, only up/down) ----
        // Each spring direction works on its own, so this solves X, Y and Z one after another.
        // All values are turned so that "+" is the side the part drops to.
        struct RestSpring
        {
            int   moving = -1;   // bone index
            int   other = -1;    // bone index, -1 = the skeleton
            float share[3]{};    // how much each axis points at the floor
            float k[3]{}, rest[3]{};
            float down[3]{ 1e9f, 1e9f, 1e9f }, up[3]{ 1e9f, 1e9f, 1e9f };
        };

        void SolveRest(const std::vector<RestSpring>& a_springs, const std::vector<float>& a_pull, const std::vector<Part>& a_partOf, std::array<Drop, kPartCount>& a_out)
        {
            const auto count = a_pull.size();
            std::vector<std::vector<std::pair<const RestSpring*, bool>>> of(count);
            std::vector<const RestSpring*> holder(count, nullptr);
            for (const auto& s : a_springs) {
                of[s.moving].emplace_back(&s, true);
                if (!holder[s.moving]) {
                    holder[s.moving] = &s;
                }
                if (s.other >= 0) {
                    of[s.other].emplace_back(&s, false);
                }
            }
            std::vector<float> drop(count, 0.0f);
            std::vector<char>  stopped(count, 0);
            for (int axis = 0; axis < 3; ++axis) {
                std::vector<float> z(count, 0.0f);
                std::vector<char>  stop(count, 0);
                for (int round = 0; round < 400; ++round) {
                    float moved = 0.0f;
                    for (std::size_t b = 0; b < count; ++b) {
                        if (!holder[b]) {
                            continue;
                        }
                        const float pull = a_pull[b] * holder[b]->share[axis];
                        float force = pull, stiff = 0.0f, lo = -1e9f, hi = 1e9f;
                        for (const auto& [s, moving] : of[b]) {
                            const int   partner = moving ? s->other : s->moving;
                            const float base = partner >= 0 ? z[partner] : 0.0f;
                            force += s->k[axis] * (moving ? base + s->rest[axis] : base - s->rest[axis]);
                            stiff += s->k[axis];
                            lo = std::max(lo, base - (moving ? s->up[axis] : s->down[axis]));
                            hi = std::min(hi, base + (moving ? s->down[axis] : s->up[axis]));
                        }
                        const float want = stiff > 1e-6f ? force / stiff : (pull > 1e-3f ? hi : 0.0f);
                        const float next = std::clamp(want, std::min(lo, hi), std::max(lo, hi));
                        moved = std::max(moved, std::abs(next - z[b]));
                        z[b] = next;
                        stop[b] = want > hi + 0.02f;
                    }
                    if (moved < 1e-4f) {
                        break;
                    }
                }
                for (std::size_t b = 0; b < count; ++b) {
                    if (holder[b]) {
                        drop[b] += z[b] * holder[b]->share[axis];
                        stopped[b] |= stop[b] && holder[b]->share[axis] > 0.5f;
                    }
                }
            }
            for (std::size_t b = 0; b < count; ++b) {
                auto& out = a_out[static_cast<int>(a_partOf[b])];
                if (holder[b] && std::abs(drop[b]) < 1e6f && (!out.known || drop[b] > out.units)) {
                    out = { drop[b], stopped[b] != 0, true };
                }
            }
        }

        std::filesystem::path DiskPath(std::string a_dataPath)
        {
            std::ranges::replace(a_dataPath, '/', '\\');
            std::string lower = a_dataPath;
            std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (lower.starts_with("data\\")) {
                a_dataPath = a_dataPath.substr(5);
            }
            return std::filesystem::path("Data") / a_dataPath;
        }
    }

    int File::BodyBones() const
    {
        int count = 0;
        for (int i = 0; i < kPartCount; ++i) {
            if (static_cast<Part>(i) != Part::Other) {
                count += parts[i].bones;
            }
        }
        return count;
    }

    std::uint32_t TagOf(float a_linear, float a_angular)
    {
        const float one = (a_linear - 0.30f) * 1048576.0f, two = (a_angular - 0.20f) * 1048576.0f;
        if (!(one > 0.5f && one < kLastTag + 0.5f) || std::abs(one - two) > 0.12f || std::abs(one - std::round(one)) > 0.08f) {
            return 0;
        }
        return static_cast<std::uint32_t>(std::lround(one));
    }

    bool OnlyLiveChanges(const Result& a_inUse, const Result& a_wanted)
    {
        if (a_inUse.live.empty() || a_inUse.live.size() != a_wanted.live.size()) {
            return false;
        }
        pugi::xml_document one, two;
        if (!one.load_string(a_inUse.xml.c_str()) || !two.load_string(a_wanted.xml.c_str())) {
            return false;
        }
        auto close = [](const char* a_a, const char* a_b, float a_room) {
            if (std::strcmp(a_a, a_b) == 0) {
                return true;
            }
            const auto a = ParseFloat(a_a), b = ParseFloat(a_b);
            return a && b && std::abs(*a - *b) <= std::max(a_room, 1e-4f * std::max(std::abs(*a), std::abs(*b)));
        };
        std::function<bool(pugi::xml_node, pugi::xml_node, float)> same = [&](pugi::xml_node a, pugi::xml_node b, float a_room) {
            if (std::strcmp(a.name(), b.name()) != 0 || !close(a.text().as_string(), b.text().as_string(), a_room)) {
                return false;
            }
            auto x = a.first_attribute(), y = b.first_attribute();
            for (; x && y; x = x.next_attribute(), y = y.next_attribute()) {
                if (std::strcmp(x.name(), y.name()) != 0 || !close(x.as_string(), y.as_string(), a_room)) {
                    return false;
                }
            }
            if (x || y) {
                return false;
            }
            const LiveSpring* spring = nullptr;
            if (std::string_view(a.name()) == "generic-constraint") {
                for (const auto& s : a_inUse.live) {
                    if (s.bodyA == a.attribute("bodyA").as_string() && s.bodyB == a.attribute("bodyB").as_string()) {
                        spring = &s;
                    }
                }
            }
            auto p = a.first_child(), q = b.first_child();
            for (; p && q; p = p.next_sibling(), q = q.next_sibling()) {
                if (p.type() == pugi::node_pcdata) {
                    continue;
                }
                float room = 0.0f;
                if (spring) {
                    const std::string_view tag = p.name();
                    if (tag == "linearEquilibrium" || tag == "angularEquilibrium") {
                        continue;
                    }
                    if (tag.ends_with("Limit")) {  // limits can't change live; a little difference doesn't matter
                        const bool  linear = tag.starts_with("linear");
                        float       widest = 0.0f;
                        const auto  lo = a.child(linear ? "linearLowerLimit" : "angularLowerLimit"), hi = a.child(linear ? "linearUpperLimit" : "angularUpperLimit");
                        for (const char* axis : kAxes) {
                            widest = std::max(widest, ParseFloat(hi.attribute(axis).as_string()).value_or(0.0f) - ParseFloat(lo.attribute(axis).as_string()).value_or(0.0f));
                        }
                        room = 0.2f * widest;
                    }
                }
                if (!same(p, q, room)) {
                    return false;
                }
            }
            return !p && !q;
        };
        return same(one.child("system"), two.child("system"), 0.0f);
    }

    SpringFrame FrameOf(const File& a_file, std::size_t a_spring)
    {
        SpringFrame out;
        const auto& spring = a_file.springs[a_spring];
        auto        moves = [&](const std::string& a_name) {
            return std::ranges::any_of(a_file.bones, [&](const Bone& b) { return b.dynamic && b.name == a_name; });
        };
        out.movingIsA = moves(spring.bodyA) || !moves(spring.bodyB);
        for (const auto& [tag, node] : spring.props) {
            if (tag == "useLinearReferenceFrameA") {
                out.refA = std::string_view(Trim(node.text().as_string())) == "true";
            } else if (tag == "frameInB" || tag == "frameInA") {
                out.frameInA = tag == "frameInA";
                if (auto basis = node.child("basis")) {
                    float q[4] = { basis.attribute("x").as_float(0), basis.attribute("y").as_float(0), basis.attribute("z").as_float(0), basis.attribute("w").as_float(1) };
                    const float length = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
                    if (length > 1e-4f) {
                        for (int i = 0; i < 4; ++i) {
                            out.quat[i] = q[i] / length;
                        }
                    }
                }
            }
        }
        return out;
    }

    bool HoldsBreast(const File& a_file, std::size_t a_spring)
    {
        const auto& spring = a_file.springs[a_spring];
        if (spring.kind != SpringKind::Generic || spring.part != Part::Breasts) {
            return false;
        }
        auto moves = [&](const std::string& a_name) {
            return std::ranges::any_of(a_file.bones, [&](const Bone& b) { return b.dynamic && b.name == a_name; });
        };
        return moves(spring.bodyA) != moves(spring.bodyB);
    }

    bool HasSimpleBreasts(const File& a_file)
    {
        const auto breastBones = std::ranges::count_if(a_file.bones, [](const Bone& b) { return b.dynamic && b.part == Part::Breasts; });
        if (IsSoftbody(a_file) || breastBones > 8) {  // many small bones: they need their own balance
            return false;
        }
        std::unordered_map<std::string, int> springsOf;
        for (std::size_t i = 0; i < a_file.springs.size(); ++i) {
            if (HoldsBreast(a_file, i)) {
                const auto& spring = a_file.springs[i];
                ++springsOf[FrameOf(a_file, i).movingIsA ? spring.bodyA : spring.bodyB];
            }
        }
        return !springsOf.empty() && springsOf.size() <= 2 && std::ranges::all_of(springsOf, [](const auto& e) { return e.second == 1; });
    }

    bool IsSoftbody(const File& a_file)
    {
        std::string path = a_file.dataPath;
        std::ranges::transform(path, path.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        // 3BA has 6 moving breast bones; SOFTBODY builds each breast from dozens
        return path.find("softbody") != std::string::npos || a_file.parts[static_cast<int>(Part::Breasts)].bones > 12;
    }

    std::vector<RawValue> BoneValues(const File& a_file, std::size_t a_bone)
    {
        std::vector<RawValue> out;
        for (const auto& [tag, node] : a_file.bones[a_bone].props) {
            CollectValues(node, BoneKey(a_file.bones[a_bone].name), tag, out);
        }
        return out;
    }

    std::vector<RawValue> SpringValues(const File& a_file, std::size_t a_spring)
    {
        std::vector<RawValue> out;
        for (const auto& [tag, node] : a_file.springs[a_spring].props) {
            CollectValues(node, SpringKey(a_spring, a_file.springs[a_spring]), tag, out);
        }
        return out;
    }

    std::shared_ptr<File> Load(const std::string& a_dataPath)
    {
        auto file = std::make_shared<File>();
        file->dataPath = a_dataPath;

        const auto path = DiskPath(a_dataPath);
        std::error_code ec;
        if (!std::filesystem::exists(path, ec)) {
            file->error = "The physics file isn't a loose file (it may be packed inside a BSA archive), so it can't be read.";
            return file;
        }

        const auto result = file->doc.load_file(path.wstring().c_str());
        if (!result) {
            file->error = std::format("The physics file couldn't be read: {}", result.description());
            return file;
        }

        auto system = file->doc.child("system");
        if (!system) {
            file->error = "This doesn't look like an SMP physics file (no <system> element).";
            return file;
        }

        Templates boneTemplates{ { "", {} } };
        std::array<Templates, 3> springTemplates{ Templates{ { "", {} } }, Templates{ { "", {} } }, Templates{ { "", {} } } };
        int       groupCount = 0;

        auto springKind = [](std::string_view a_tag) -> std::optional<SpringKind> {
            if (a_tag == "generic-constraint") return SpringKind::Generic;
            if (a_tag == "stiffspring-constraint") return SpringKind::StiffSpring;
            if (a_tag == "conetwist-constraint") return SpringKind::ConeTwist;
            return std::nullopt;
        };
        auto defaultKind = [](std::string_view a_tag) -> std::optional<SpringKind> {
            if (a_tag == "generic-constraint-default") return SpringKind::Generic;
            if (a_tag == "stiffspring-constraint-default") return SpringKind::StiffSpring;
            if (a_tag == "conetwist-constraint-default") return SpringKind::ConeTwist;
            return std::nullopt;
        };
        // a spring or a spring default, inside or outside a <constraint-group>; true if handled
        auto readSpring = [&](pugi::xml_node a_element, int a_group) {
            const std::string_view tag = a_element.name();
            if (auto kind = defaultKind(tag)) {
                ReadDefault(springTemplates[static_cast<int>(*kind)], a_element);
                return true;
            }
            if (auto kind = springKind(tag)) {
                Spring spring;
                spring.kind = *kind;
                spring.group = a_group;
                spring.bodyA = a_element.attribute("bodyA").as_string();
                spring.bodyB = a_element.attribute("bodyB").as_string();
                spring.props = FindTemplate(springTemplates[static_cast<int>(*kind)], a_element.attribute("template").as_string());
                Merge(spring.props, a_element);
                file->springs.push_back(std::move(spring));
                return true;
            }
            return false;
        };
        std::unordered_map<std::string, std::size_t> boneIndex;

        for (auto element : system.children()) {
            if (element.type() != pugi::node_element) {
                continue;
            }
            const std::string_view tag = element.name();

            if (tag == "bone-default") {
                ReadDefault(boneTemplates, element);
            } else if (tag == "bone") {
                Bone bone;
                bone.name = element.attribute("name").as_string();
                bone.props = FindTemplate(boneTemplates, element.attribute("template").as_string());
                Merge(bone.props, element);

                if (auto it = boneIndex.find(bone.name); it != boneIndex.end()) {
                    file->bones[it->second] = std::move(bone);  // a later declaration wins
                } else {
                    boneIndex[bone.name] = file->bones.size();
                    file->bones.push_back(std::move(bone));
                }
            } else if (readSpring(element, -1)) {
                // handled
            } else if (tag == "constraint-group") {
                const int group = groupCount++;
                for (auto child : element.children()) {
                    if (child.type() == pugi::node_element) {
                        readSpring(child, group);
                    }
                }
            } else {
                file->passthrough.push_back(element);
                if (IsShape(tag)) {
                    ShapeInfo shape;
                    shape.name = element.attribute("name").as_string();
                    shape.kind = std::string(tag);
                    for (auto child : element.children("tag")) {
                        shape.tags.emplace_back(Trim(child.text().as_string()));
                    }
                    for (auto child : element.children("no-collide-with-tag")) {
                        shape.noCollideTags.emplace_back(Trim(child.text().as_string()));
                    }
                    for (auto child : element.children("can-collide-with-tag")) {
                        shape.canCollideTags.emplace_back(Trim(child.text().as_string()));
                    }
                    if (auto shared = element.child("shared")) {
                        shape.shared = std::string(Trim(shared.text().as_string()));
                    }
                    shape.margin = ParseFloat(element.child("margin").text().as_string()).value_or(0.0f);
                    auto pen = element.child("prenetration");
                    if (!pen) {
                        pen = element.child("penetration");
                    }
                    shape.penetration = ParseFloat(pen.text().as_string()).value_or(0.0f);
                    file->shapes.push_back(std::move(shape));
                }
            }
        }

        // SOFTBODY has many bones whose names we may not know: they belong to the part they are tied to
        {
            std::string lower = a_dataPath;
            std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            for (auto& bone : file->bones) {
                bone.part = ClassifyBone(bone.name);
            }
            for (int round = 0; round < 12 && lower.find("softbody") != std::string::npos; ++round) {
                bool any = false;
                for (const auto& spring : file->springs) {
                    auto a = boneIndex.find(spring.bodyA);
                    auto b = boneIndex.find(spring.bodyB);
                    if (a == boneIndex.end() || b == boneIndex.end()) {
                        continue;
                    }
                    auto& pa = file->bones[a->second].part;
                    auto& pb = file->bones[b->second].part;
                    if (pa == Part::Other && pb != Part::Other) {
                        pa = pb;
                        any = true;
                    } else if (pb == Part::Other && pa != Part::Other && PropFloat(file->bones[b->second].props, "mass").value_or(0.0f) > 0.0f) {
                        pb = pa;
                        any = true;
                    }
                }
                if (!any) {
                    break;
                }
            }
        }

        std::array<int, kPartCount> gravityCount{};
        for (auto& bone : file->bones) {
            bone.dynamic = PropFloat(bone.props, "mass").value_or(0.0f) > 0.0f;
            if (!bone.dynamic) {
                continue;
            }
            auto& info = file->parts[static_cast<int>(bone.part)];
            info.bones++;
            info.boneNames.push_back(bone.name);
            info.fileGravity += PropFloat(bone.props, "gravity-factor").value_or(1.0f);
            gravityCount[static_cast<int>(bone.part)]++;
        }
        for (int i = 0; i < kPartCount; ++i) {
            if (gravityCount[i] > 0) {
                file->parts[i].fileGravity /= static_cast<float>(gravityCount[i]);
            }
        }

        auto isDynamic = [&](const std::string& a_name) {
            auto it = boneIndex.find(a_name);
            return it != boneIndex.end() && file->bones[it->second].dynamic;
        };
        for (auto& spring : file->springs) {
            const auto& owner = isDynamic(spring.bodyA) || !isDynamic(spring.bodyB) ? spring.bodyA : spring.bodyB;
            const auto  known = boneIndex.find(owner);
            spring.part = known != boneIndex.end() ? file->bones[known->second].part : ClassifyBone(owner);
            auto& info = file->parts[static_cast<int>(spring.part)];
            info.springs++;
            for (const auto& [propTag, node] : spring.props) {
                if (propTag == "linearEquilibrium") {
                    info.hasSag |= node.attribute("x").as_float() != 0.0f || node.attribute("y").as_float() != 0.0f || node.attribute("z").as_float() != 0.0f;
                }
            }
            (spring.kind == SpringKind::Generic ? info.genericSprings : spring.kind == SpringKind::StiffSpring ? info.stiffSprings : info.coneSprings)++;
        }

        file->groups = groupCount;
        logger::info("Read {}: {} bones, {} springs, {} body bones", a_dataPath, file->bones.size(), file->springs.size(), file->BodyBones());
        return file;
    }

    Result Generate(const File& a_file, const Tuning& a_tuning, const std::array<float, kPartCount>* a_mass, const std::array<float, kPartCount>* a_room, const Env* a_env)
    {
        static const Env defaultEnv;
        const Env&       env = a_env ? *a_env : defaultEnv;
        // "Real size" works through the same sliders: more weight, more room
        TuneSet parts = a_tuning.parts;
        for (int i = 0; i < kPartCount; ++i) {
            if (a_mass) {
                parts[i].weight *= (*a_mass)[i];
            }
            if (a_room) {
                parts[i].range *= (*a_room)[i];
            }
        }

        Result result;
        int&   changed = result.changedValues;
        t_log = &result.changes;
        struct ResetLog
        {
            ~ResetLog() { t_log = nullptr; }
        } resetLog;

        pugi::xml_document out;
        auto decl = out.append_child(pugi::node_declaration);
        decl.append_attribute("version") = "1.0";
        decl.append_attribute("encoding") = "UTF-8";

        auto source = a_file.doc.child("system");
        auto system = out.append_child("system");
        for (auto attr : source.attributes()) {
            system.append_attribute(attr.name()) = attr.value();
        }
        system.append_child(pugi::node_comment)
            .set_value(std::format(" Generated by Body Physics Tuner from {} - temporary file, safe to delete ", a_file.dataPath).c_str());

        // masses and gravity before / after, so springs know what they carry
        std::unordered_map<std::string, int> indexOf;
        std::vector<float>                   massBefore(a_file.bones.size(), 0.0f), massNow(a_file.bones.size(), 0.0f), pull(a_file.bones.size(), 0.0f), plain(a_file.bones.size(), 0.0f), massFinal(a_file.bones.size(), 0.0f), pullFinal(a_file.bones.size(), 0.0f);
        std::vector<Part>                    partOf(a_file.bones.size(), Part::Other);
        auto roomOf = [&](Part a_part) { return a_room ? (*a_room)[static_cast<int>(a_part)] : 1.0f; };

        // Breasts with "Real size": the base bone carries the size and the weight. The bones in front of it stay as light as
        // the file's author made them (for hardly any gravity) - with real weight on them they tilt and flop around.
        const bool simpleBreasts = HasSimpleBreasts(a_file);
        const bool frontLight = simpleBreasts && HasRealWeight(a_tuning.size, a_tuning.parts[static_cast<int>(Part::Breasts)], Part::Breasts);
        std::unordered_set<std::string> front;
        PartTune                        frontTune = parts[static_cast<int>(Part::Breasts)];
        if (frontLight) {
            for (const auto& bone : a_file.bones) {
                if (bone.dynamic && bone.part == Part::Breasts) {
                    front.insert(bone.name);
                }
            }
            for (std::size_t i = 0; i < a_file.springs.size(); ++i) {
                if (HoldsBreast(a_file, i)) {
                    front.erase(FrameOf(a_file, i).movingIsA ? a_file.springs[i].bodyA : a_file.springs[i].bodyB);
                }
            }
            frontTune = a_tuning.parts[static_cast<int>(Part::Breasts)];
            const float swing = std::clamp(a_tuning.size.swing, 0.0f, 1.0f);
            const float jiggle = std::clamp(a_tuning.size.front, 0.0f, 2.0f);
            frontTune.calm *= Lerp(kFrontCalm, 0.6f, std::clamp(a_tuning.size.after, 0.0f, 1.0f));
            frontTune.range *= Lerp(kFrontRoom, 1.0f, swing) * Lerp(0.15f, 1.0f, std::min(jiggle, 1.0f)) * std::max(jiggle, 1.0f);
            frontTune.firmness *= std::pow(4.0f, 1.0f - jiggle);
        }

        for (const auto& bone : a_file.bones) {
            const auto index = indexOf.size();
            indexOf[bone.name] = static_cast<int>(index);
            partOf[index] = bone.part;
            auto element = system.append_child("bone");
            element.append_attribute("name") = bone.name.c_str();
            for (const auto& [tag, node] : bone.props) {
                element.append_copy(node);
            }
            if (bone.dynamic) {
                t_owner = bone.name;
                massBefore[index] = ParseFloat(element.child("mass").text().as_string()).value_or(0.0f);
                if (front.contains(bone.name)) {
                    ApplyBone(element, frontTune, bone.part, 1.0f, false, changed);
                } else {
                    ApplyBone(element, parts[static_cast<int>(bone.part)], bone.part, roomOf(bone.part), HasRealWeight(a_tuning.size, a_tuning.parts[static_cast<int>(bone.part)], bone.part), changed);
                    if (frontLight && bone.part == Part::Breasts) {
                        // It hangs about 3.3 units in front of the point that holds it. With the file's tiny resistance to turning,
                        // springs strong enough for the weight would make it twitch around itself.
                        const float mass = ParseFloat(element.child("mass").text().as_string()).value_or(0.0f);
                        FillInXYZ(element, "inertia");
                        for (const char* axis : kAxes) {
                            if (auto a = element.child("inertia").attribute(axis)) {
                                const float was = ParseFloat(a.as_string()).value_or(0.0f);
                                SetAttr(a, was, std::max(was, mass * kTurnArm), changed, element.child("inertia"));
                            }
                        }
                    }
                }
            }
            massNow[index] = std::max(0.0f, ParseFloat(element.child("mass").text().as_string()).value_or(0.0f));
            const auto gravity = element.child("gravity-factor");
            const float factor = std::clamp(gravity ? ParseFloat(gravity.text().as_string()).value_or(1.0f) : 1.0f, 0.0f, 1.0f);
            pull[index] = massNow[index] * kGravity * factor;
            const auto& partTune = parts[static_cast<int>(bone.part)];
            const float ownFactor = partTune.customGravity ? partTune.gravity : PropFloat(bone.props, "gravity-factor").value_or(1.0f);
            plain[index] = massNow[index] * kGravity * std::min(factor, std::clamp(ownFactor, 0.0f, 1.0f));

            // values typed in the XML editor come last and don't change anything else
            t_owner = bone.name;
            ApplyRaw(element, BoneKey(bone.name), a_tuning.raw, changed);
            massFinal[index] = std::max(0.0f, ParseFloat(element.child("mass").text().as_string()).value_or(0.0f));
            const auto gravityFinal = element.child("gravity-factor");
            pullFinal[index] = massFinal[index] * kGravity * std::clamp(gravityFinal ? ParseFloat(gravityFinal.text().as_string()).value_or(1.0f) : 1.0f, 0.0f, 1.0f);
        }

        // which moving bone hangs on which: a spring also carries everything below it
        std::vector<SpringFrame> frames;
        std::vector<int>         movingOf, otherOf, parent(a_file.bones.size(), -1);
        std::vector<char> mirrored;
        auto isAnchored = [&](std::size_t a_index) {  // tied to the skeleton
            const auto& s = a_file.springs[a_index];
            auto moves = [&](const std::string& a_name) {
                auto it = indexOf.find(a_name);
                return it != indexOf.end() && massBefore[it->second] > 0.0f;
            };
            return moves(s.bodyA) != moves(s.bodyB);
        };
        for (std::size_t i = 0; i < a_file.springs.size(); ++i) {
            const auto& spring = a_file.springs[i];
            frames.push_back(FrameOf(a_file, i));
            // Which bone's axes count? 3BA uses the breast's own: once it tilts, "down" points partly into the chest, so its weight
            // pushes it backward into the body and squashes it. With real weight the chest's axes have to count.
            const bool breast = frontLight && i < env.arm.size() && env.arm[i] != kZero3 && HoldsBreast(a_file, i);
            const bool butt = spring.kind == SpringKind::Generic && spring.part == Part::Butt && movingOf.size() == i && isAnchored(i) &&
                              HasRealWeight(a_tuning.size, a_tuning.parts[static_cast<int>(Part::Butt)], Part::Butt);
            mirrored.push_back((breast || butt) && frames.back().Sign() < 0.0f);
            if (mirrored.back()) {
                frames.back().refA = !frames.back().refA;
            }
            auto find = [&](const std::string& a_name) {
                auto it = indexOf.find(a_name);
                return it != indexOf.end() && massBefore[it->second] > 0.0f ? it->second : -1;
            };
            const int a = find(spring.bodyA), b = find(spring.bodyB);
            movingOf.push_back(frames.back().movingIsA ? a : b);
            otherOf.push_back(frames.back().movingIsA ? b : a);
            if (movingOf.back() >= 0 && otherOf.back() >= 0 && parent[movingOf.back()] < 0) {
                parent[movingOf.back()] = otherOf.back();
            }
        }
        std::vector<float> carried = pull, carriedPlain = plain;
        for (std::size_t b = 0; b < parent.size(); ++b) {
            int depth = 0;
            for (int up = parent[b]; up >= 0 && up != static_cast<int>(b) && depth < 32; up = parent[up], ++depth) {
                carried[up] += pull[b];
                carriedPlain[up] += plain[b];
            }
        }
        std::vector<RestSpring> restSprings;
        // gives a bone its number (the bones are written already)
        std::vector<std::string> tagged;
        auto tagOf = [&](const std::string& a_bone) -> std::uint32_t {
            auto it = std::ranges::find(tagged, a_bone);
            if (it != tagged.end()) {
                return env.firstTag + static_cast<std::uint32_t>(it - tagged.begin());
            }
            const auto tag = env.firstTag + static_cast<std::uint32_t>(tagged.size());
            tagged.push_back(a_bone);
            for (auto bone : system.children("bone")) {
                if (a_bone == bone.attribute("name").as_string()) {
                    ChildOrCreate(bone, "linearDamping").text().set(std::format("{:.9f}", TagLinear(tag)).c_str());
                    ChildOrCreate(bone, "angularDamping").text().set(std::format("{:.9f}", TagAngular(tag)).c_str());
                }
            }
            return tag;
        };

        // springs are written out in full (no templates), loose ones first, then each group
        std::vector<pugi::xml_node> groups;
        for (int g = 0; g < a_file.groups; ++g) {
            groups.push_back(pugi::xml_node{});
        }
        for (std::size_t springIndex = 0; springIndex < a_file.springs.size(); ++springIndex) {
            const auto&    spring = a_file.springs[springIndex];
            pugi::xml_node parentNode = system;
            if (spring.group >= 0 && spring.group < a_file.groups) {
                if (!groups[spring.group]) {
                    groups[spring.group] = system.append_child("constraint-group");
                }
                parentNode = groups[spring.group];
            }
            auto element = parentNode.append_child(SpringTag(spring.kind));
            element.append_attribute("bodyA") = spring.bodyA.c_str();
            element.append_attribute("bodyB") = spring.bodyB.c_str();
            for (const auto& [tag, node] : spring.props) {
                element.append_copy(node);
            }
            t_owner = std::format("spring {} -> {}", spring.bodyB, spring.bodyA);
            if (mirrored[springIndex]) {
                MirrorSpring(element, frames[springIndex].refA);
            }
            const bool  inFront = frontLight && spring.part == Part::Breasts && !HoldsBreast(a_file, springIndex);
            const auto& tune = inFront ? frontTune : parts[static_cast<int>(spring.part)];
            switch (spring.kind) {
            case SpringKind::StiffSpring:
                ApplyStiffSpring(element, tune, changed);
                break;
            case SpringKind::ConeTwist:
                ApplyConeTwist(element, tune, changed);
                break;
            default:
                {
                    const int  moving = movingOf[springIndex];
                    const int  other = otherOf[springIndex];
                    SpringLoad load;
                    load.anchored = other < 0;
                    // which way is down for this spring's numbers
                    const float sign = frames[springIndex].Sign();
                    Axis3 sag = springIndex < env.sag.size() ? env.sag[springIndex] : Axis3{ 0.0f, 0.0f, -sign };
                    if (sag == kZero3) {
                        sag = Axis3{ 0.0f, 0.0f, -sign };
                    }
                    if (mirrored[springIndex]) {
                        sag = Axis3{ -sag.x, -sag.y, -sag.z };
                        load.mirrored = true;
                    }
                    load.sag = sag;
                    load.sagSign = sign;
                    load.turnSign = kTurnSign * sign;
                    if (tune.hangAxis >= 0) {  // you chose the axis: keep only that one, on the side that points down
                        load.sag = kZero3;
                        load.sag[tune.hangAxis] = std::abs(sag[tune.hangAxis]) > 0.05f ? (sag[tune.hangAxis] > 0 ? 1.0f : -1.0f) : -sign;
                    }
                    auto together = [&](const std::vector<float>& a_m) {  // two moving bones share the motion
                        if (moving < 0) return 0.0f;
                        return other < 0 ? a_m[moving] : a_m[moving] * a_m[other] / std::max(a_m[moving] + a_m[other], 1e-9f);
                    };
                    load.massBefore = together(massBefore);
                    load.massNow = together(massNow);
                    load.sharedBy = static_cast<float>(std::max<std::ptrdiff_t>(1, moving >= 0 ? std::ranges::count(movingOf, moving) : 1));
                    load.sized = a_tuning.size.enabled && a_tuning.size.effect > 0.05f && moving >= 0;
                    load.sizeMass = a_mass ? (*a_mass)[static_cast<int>(spring.part)] : 1.0f;
                    load.size = a_tuning.size;
                    load.heavy = a_tuning.size.heavy;
                    load.swing = std::clamp(a_tuning.size.swing, 0.0f, 1.0f);
                    load.sized = load.sized && !inFront;
                    load.realWeight = load.sized && HasRealWeight(a_tuning.size, a_tuning.parts[static_cast<int>(spring.part)], spring.part);
                    if (inFront) {
                        load.massNow = load.massBefore;  // it moves with the heavy base, its own springs needn't change
                    }
                    if (load.realWeight && spring.part == Part::Breasts && simpleBreasts) {
                        load.tissue = std::max(0.5f, 1.25f - 0.25f * load.heavy) * Lerp(kHeldSpeed, 1.0f, load.swing) *
                                      std::cbrt(kTissueMass) * std::pow(std::max(load.sizeMass, 0.05f), -Lerp(kHeldSize, 1.0f / 3.0f, load.swing));
                        load.helper = load.anchored && springIndex < env.helper.size() && !env.helper[springIndex].empty() && tune.hangAxis < 0 &&
                                      frames[springIndex].movingIsA != frames[springIndex].frameInA;
                        // the engine's own strength limit would make small breasts too soft (this stays well inside what is stable)
                        ChildOrCreate(element, "linearStiffnessLimited").text().set("false");
                    }
                    if (load.tissue > 0.0f && load.anchored && springIndex < env.arm.size() && frames[springIndex].movingIsA != frames[springIndex].frameInA) {
                        load.arm = env.arm[springIndex];
                    }
                    load.butt = load.realWeight && spring.part == Part::Butt && load.anchored;
                    load.pull = moving >= 0 ? carried[moving] : 0.0f;
                    load.pullPlain = moving >= 0 ? carriedPlain[moving] : 0.0f;
                    if (load.butt) {
                        ApplyButt(element, tune, roomOf(spring.part), load, changed);
                    } else {
                        ApplySpring(element, tune, spring.part, inFront ? 1.0f : roomOf(spring.part), load, env.capPerMass, changed);
                    }
                    if (load.helper) {
                        AddHelper(system, element, env.helper[springIndex], frames[springIndex], load, env.capPerMass, spring.part);
                    }
                    ApplyRaw(element, SpringKey(springIndex, spring), a_tuning.raw, changed);

                    // plugin forces: note what this spring does, so the difference can be added while it runs
                    const auto& frame = frames[springIndex];
                    const bool  straight = std::abs(frame.quat[3]) > 0.9999f && frame.Sign() > 0.0f && frame.movingIsA != frame.frameInA;
                    const bool  holds = load.tissue > 0.0f && load.anchored && load.arm != kZero3;
                    if (env.firstTag != 0 && moving >= 0 && (holds || load.butt) && straight) {
                        LiveSpring live;
                        live.tag = tagOf(frame.movingIsA ? spring.bodyA : spring.bodyB);
                        live.bodyA = spring.bodyA;
                        live.bodyB = spring.bodyB;
                        live.now = ReadLive(element);
                        live.now.brake = 0.24f * std::clamp(a_tuning.size.brake, 0.0f, 1.0f);
                        if (holds) {
                            live.pivot = Axis3{ -load.arm.x, -load.arm.y, -load.arm.z };
                            live.now.ribs = 2.0f * std::clamp(a_tuning.size.ribs, 0.0f, 1.5f);
                            AddRibs(live, load);
                        }
                        live.index = static_cast<int>(result.live.size());
                        live.file = live.now;
                        result.live.push_back(live);
                        if (load.helper && holds) {
                            for (auto c : system.children("generic-constraint")) {
                                const std::string a = c.attribute("bodyA").as_string(), b = c.attribute("bodyB").as_string();
                                const auto&       bone = env.helper[springIndex];
                                if ((a == bone && b == live.bodyB && frame.movingIsA) || (b == bone && a == live.bodyA && !frame.movingIsA)) {
                                    LiveSpring floor;
                                    floor.tag = tagOf(bone);
                                    floor.floor = true;
                                    floor.bodyA = a;
                                    floor.bodyB = b;
                                    floor.now = floor.file = ReadLive(c);
                                    floor.index = static_cast<int>(result.live.size());
                                    result.live.push_back(floor);
                                }
                            }
                        }
                    }

                    // for the drop estimate: this spring as the engine will use it, along the real down
                    if (moving >= 0) {
                        auto at = [&](const char* a_tag, int a_axis, float a_missing) {
                            auto attr = element.child(a_tag).attribute(kAxes[a_axis]);
                            return attr ? ParseFloat(attr.as_string()).value_or(a_missing) : a_missing;
                        };
                        const bool limited = std::string_view(element.child("linearStiffnessLimited").text().as_string("true")) != "false";
                        const float usable = limited ? env.capPerMass * together(massFinal) : 1e9f;
                        RestSpring rest{ moving, other };
                        bool       capped = false;
                        for (int i = 0; i < 3; ++i) {
                            const float along = std::abs(sag[i]);
                            const float k = at("linearStiffness", i, 0.0f);
                            capped |= along > 0.25f && k > usable * 1.001f;
                            const float side = sag[i] < 0.0f ? -1.0f : 1.0f;
                            rest.share[i] = along;
                            rest.k[i] = std::min(k, usable);
                            rest.rest[i] = at("linearEquilibrium", i, 0.0f) * side;
                            const float lo = at("linearLowerLimit", i, 1.0f), hi = at("linearUpperLimit", i, -1.0f);
                            if (lo <= hi) {
                                rest.down[i] = side > 0 ? hi : -lo;
                                rest.up[i] = side > 0 ? -lo : hi;
                                if (load.tissue > 0.0f && load.anchored && along > 0.5f) {  // caught at the resting place
                                    rest.down[i] = std::min(rest.down[i], TissueSink(load, spring.part) * along + 0.2f);
                                }
                            }
                        }
                        result.capped[static_cast<int>(spring.part)] += capped ? 1 : 0;
                        restSprings.push_back(rest);
                    }
                }
                break;
            }
            if (spring.kind != SpringKind::Generic) {
                ApplyRaw(element, SpringKey(springIndex, spring), a_tuning.raw, changed);
            }
        }

        std::vector<std::string> movingBones;
        for (const auto& bone : a_file.bones) {
            if (bone.dynamic) {
                movingBones.push_back(bone.name);
            }
        }

        for (auto node : a_file.passthrough) {
            auto copy = system.append_copy(node);
            if (IsShape(node.name())) {
                auto it = a_tuning.shapes.find(node.attribute("name").as_string());
                if (it != a_tuning.shapes.end()) {
                    t_owner = std::format("shape {}", it->first);
                    ApplyShape(copy, it->second, changed, movingBones);
                }
            }
        }

        // collision meshes you added yourself (must be inside the same .nif)
        for (const auto& extra : a_tuning.extraShapes) {
            const bool exists = extra.mesh.empty() || std::ranges::any_of(a_file.shapes, [&](const ShapeInfo& s) { return s.name == extra.mesh; });
            if (exists) {
                continue;
            }
            auto element = system.append_child(extra.perVertex ? "per-vertex-shape" : "per-triangle-shape");
            element.append_attribute("name") = extra.mesh.c_str();
            element.append_child("tag").text().set(extra.mesh.c_str());
            element.append_child("margin").text().set(FormatFloat(extra.margin).c_str());
            if (!extra.perVertex) {
                element.append_child("prenetration").text().set(FormatFloat(extra.penetration).c_str());
            }
            ++changed;
            if (t_log && t_log->size() < kMaxLog) {
                t_log->push_back(std::format("added collision shape {} ({})", extra.mesh, extra.perVertex ? "points" : "triangles"));
            }
            if (auto it = a_tuning.shapes.find(extra.mesh); it != a_tuning.shapes.end()) {
                t_owner = std::format("shape {}", extra.mesh);
                ApplyShape(element, it->second, changed, movingBones);
            }
        }

        SolveRest(restSprings, pullFinal, partOf, result.drop);

        std::ostringstream stream;
        out.save(stream, "  ", pugi::format_default, pugi::encoding_utf8);
        result.xml = stream.str();
        return result;
    }
}
