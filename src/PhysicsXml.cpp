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

        void ScaleText(pugi::xml_node a_parent, const char* a_tag, float a_factor, float a_min, float a_max, int& a_changed)
        {
            if (a_factor == 1.0f) {
                return;
            }
            auto node = a_parent.child(a_tag);
            if (!node) {
                return;
            }
            if (auto value = ParseFloat(node.text().as_string())) {
                SetNumber(node.text(), *value, std::clamp(*value * a_factor, a_min, a_max), a_changed);
            }
        }

        constexpr const char* kAxes[3] = { "x", "y", "z" };

        void ScaleAxis(pugi::xml_node a_parent, const char* a_tag, int a_axis, float a_factor, float a_min, float a_max, int& a_changed)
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
                SetAttr(attr, *value, std::clamp(*value * a_factor, a_min, a_max), a_changed, node);
            }
        }

        void ScaleXYZ(pugi::xml_node a_parent, const char* a_tag, const Axis3& a_factor, float a_min, float a_max, int& a_changed)
        {
            for (int i = 0; i < 3; ++i) {
                ScaleAxis(a_parent, a_tag, i, a_factor[i], a_min, a_max, a_changed);
            }
        }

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

        void ApplyBone(pugi::xml_node a_bone, const PartTune& a_t, int& a_changed)
        {
            constexpr float big = 1e9f;
            const auto&     adv = a_t.adv;

            ScaleText(a_bone, "mass", a_t.weight, 0.0001f, big, a_changed);

            // gravity: your own value, or the file's value pulled toward full gravity by "Let it hang"
            if (a_t.customGravity) {
                auto existing = a_bone.child("gravity-factor");
                // a bone without gravity-factor uses full gravity (1.0)
                const float old = existing ? ParseFloat(existing.text().as_string()).value_or(1.0f) : 1.0f;
                auto        node = existing ? existing : a_bone.append_child("gravity-factor");
                if (!existing) {
                    node.text().set(FormatFloat(old).c_str());
                }
                // FSMP clamps gravity-factor to 0..1. Above 1 the same drop is made with extra weight.
                SetNumber(node.text(), old, std::min(a_t.gravity, 1.0f), a_changed);
                if (a_t.gravity > 1.0f) {
                    ScaleText(a_bone, "mass", a_t.gravity, 0.0001f, big, a_changed);
                }
            } else if (a_t.hang > 0.0f) {
                if (auto node = a_bone.child("gravity-factor")) {
                    const float old = ParseFloat(node.text().as_string()).value_or(1.0f);
                    SetNumber(node.text(), old, Lerp(old, std::max(old, 1.0f), a_t.hang), a_changed);
                }
            }

            CalmDamping(a_bone, "linearDamping", a_t.calm, a_changed);
            CalmDamping(a_bone, "angularDamping", a_t.calm, a_changed);
            ScaleText(a_bone, "restitution", a_t.bounce, 0.0f, 1.0f, a_changed);

            ScaleXYZ(a_bone, "inertia", adv.inertia, 0.0f, big, a_changed);
            ScaleText(a_bone, "friction", adv.friction, 0.0f, big, a_changed);
            ScaleText(a_bone, "rollingFriction", adv.rollingFriction, 0.0f, big, a_changed);
            ScaleText(a_bone, "margin-multiplier", adv.marginMultiplier, 0.0f, big, a_changed);

            if (adv.comOffset != kZero3) {
                auto transform = ChildOrCreate(a_bone, "centerOfMassTransform");
                auto origin = ChildOrCreate(transform, "origin");
                AddXYZ(origin, adv.comOffset, a_changed);
            }
        }

        void ApplySpring(pugi::xml_node a_spring, const PartTune& a_t, int& a_changed)
        {
            constexpr float big = 1e9f;
            const auto&     adv = a_t.adv;

            // "Let it hang": along one axis, much softer and more room downward
            Axis3 hangStiff{};
            Axis3 hangLower{};
            if (a_t.hang > 0.0f) {
                hangStiff[a_t.hangAxis] = Lerp(1.0f, 0.08f, a_t.hang);
                hangLower[a_t.hangAxis] = Lerp(1.0f, 3.0f, a_t.hang);
            }

            ScaleXYZ(a_spring, "linearStiffness", Mul(Mul(Uniform(a_t.firmness), adv.stiffness), hangStiff), 0.0f, big, a_changed);
            ScaleXYZ(a_spring, "angularStiffness", Mul(Uniform(a_t.firmness), adv.angStiffness), 0.0f, big, a_changed);
            ScaleXYZ(a_spring, "linearDamping", Mul(Uniform(a_t.calm), adv.springDamping), 0.0f, big, a_changed);
            ScaleXYZ(a_spring, "angularDamping", Mul(Uniform(a_t.calm), adv.angSpringDamping), 0.0f, big, a_changed);
            ScaleXYZ(a_spring, "linearLowerLimit", Mul(Mul(Uniform(a_t.range), adv.lowerLimit), hangLower), -big, big, a_changed);
            ScaleXYZ(a_spring, "linearUpperLimit", Mul(Uniform(a_t.range), adv.upperLimit), -big, big, a_changed);
            ScaleXYZ(a_spring, "angularLowerLimit", Mul(Uniform(a_t.range), adv.angLowerLimit), -3.1f, 3.1f, a_changed);
            ScaleXYZ(a_spring, "angularUpperLimit", Mul(Uniform(a_t.range), adv.angUpperLimit), -3.1f, 3.1f, a_changed);
            ScaleXYZ(a_spring, "linearEquilibrium", Uniform(a_t.sag), -big, big, a_changed);
            ScaleXYZ(a_spring, "linearBounce", Mul(Uniform(a_t.bounce), adv.linBounce), 0.0f, 1.0f, a_changed);
            ScaleXYZ(a_spring, "angularBounce", Mul(Uniform(a_t.bounce), adv.angBounce), 0.0f, 1.0f, a_changed);

            if (adv.restOffset != kZero3) {
                AddXYZ(ChildOrCreate(a_spring, "linearEquilibrium"), adv.restOffset, a_changed);
            }
            if (adv.restAngle != kZero3) {
                AddXYZ(ChildOrCreate(a_spring, "angularEquilibrium"), adv.restAngle, a_changed);
            }
        }

        // <stiffspring-constraint>: keeps the two bones between min and max distance (x their starting distance)
        void ApplyStiffSpring(pugi::xml_node a_spring, const PartTune& a_t, int& a_changed)
        {
            constexpr float big = 1e9f;
            const float     hangSoft = a_t.hang > 0.0f ? Lerp(1.0f, 0.08f, a_t.hang) : 1.0f;
            const float     hangRoom = a_t.hang > 0.0f ? Lerp(1.0f, 3.0f, a_t.hang) : 1.0f;
            const auto&     adv = a_t.adv;
            const float     stiff = a_t.firmness * adv.stiffness[a_t.hangAxis] * hangSoft;
            ScaleText(a_spring, "stiffness", stiff, 0.0f, big, a_changed);
            ScaleText(a_spring, "damping", a_t.calm * adv.springDamping[a_t.hangAxis], 0.0f, big, a_changed);

            const float room = a_t.range * hangRoom;
            if (auto node = a_spring.child("maxDistanceFactor")) {
                if (auto v = ParseFloat(node.text().as_string())) {
                    SetNumber(node.text(), *v, 1.0f + (*v - 1.0f) * room * adv.upperLimit[a_t.hangAxis], a_changed);
                }
            }
            if (auto node = a_spring.child("minDistanceFactor")) {
                if (auto v = ParseFloat(node.text().as_string())) {
                    SetNumber(node.text(), *v, std::max(0.0f, 1.0f - (1.0f - *v) * room * adv.lowerLimit[a_t.hangAxis]), a_changed);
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

        std::array<int, kPartCount> gravityCount{};
        for (auto& bone : file->bones) {
            bone.dynamic = PropFloat(bone.props, "mass").value_or(0.0f) > 0.0f;
            bone.part = ClassifyBone(bone.name);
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
            spring.part = ClassifyBone(owner);
            auto& info = file->parts[static_cast<int>(spring.part)];
            info.springs++;
            (spring.kind == SpringKind::Generic ? info.genericSprings : spring.kind == SpringKind::StiffSpring ? info.stiffSprings : info.coneSprings)++;
        }

        file->groups = groupCount;
        logger::info("Read {}: {} bones, {} springs, {} body bones", a_dataPath, file->bones.size(), file->springs.size(), file->BodyBones());
        return file;
    }

    Result Generate(const File& a_file, const Tuning& a_tuning, const std::array<float, kPartCount>* a_mass, const std::array<float, kPartCount>* a_room)
    {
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

        for (const auto& bone : a_file.bones) {
            auto element = system.append_child("bone");
            element.append_attribute("name") = bone.name.c_str();
            for (const auto& [tag, node] : bone.props) {
                element.append_copy(node);
            }
            if (bone.dynamic) {
                t_owner = bone.name;
                ApplyBone(element, parts[static_cast<int>(bone.part)], changed);
            }
        }

        // springs are written out in full (no templates), loose ones first, then each group
        std::vector<pugi::xml_node> groups;
        for (int g = 0; g < a_file.groups; ++g) {
            groups.push_back(pugi::xml_node{});
        }
        for (const auto& spring : a_file.springs) {
            pugi::xml_node parent = system;
            if (spring.group >= 0 && spring.group < a_file.groups) {
                if (!groups[spring.group]) {
                    groups[spring.group] = system.append_child("constraint-group");
                }
                parent = groups[spring.group];
            }
            auto element = parent.append_child(SpringTag(spring.kind));
            element.append_attribute("bodyA") = spring.bodyA.c_str();
            element.append_attribute("bodyB") = spring.bodyB.c_str();
            for (const auto& [tag, node] : spring.props) {
                element.append_copy(node);
            }
            t_owner = std::format("spring {} -> {}", spring.bodyB, spring.bodyA);
            const auto& tune = parts[static_cast<int>(spring.part)];
            switch (spring.kind) {
            case SpringKind::StiffSpring:
                ApplyStiffSpring(element, tune, changed);
                break;
            case SpringKind::ConeTwist:
                ApplyConeTwist(element, tune, changed);
                break;
            default:
                ApplySpring(element, tune, changed);
                break;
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

        std::ostringstream stream;
        out.save(stream, "  ", pugi::format_default, pugi::encoding_utf8);
        result.xml = stream.str();
        return result;
    }
}
