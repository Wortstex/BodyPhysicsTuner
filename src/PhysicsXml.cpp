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
            const std::string name = a_element.attribute("name").as_string();
            const std::string extends = a_element.attribute("extends").as_string();

            Props base;
            if (!extends.empty()) {
                base = FindTemplate(a_templates, extends);
            } else if (a_templates.contains(name)) {
                base = a_templates.at(name);
            } else {
                base = a_templates.at("");
            }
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

        void ScaleText(pugi::xml_node a_parent, const char* a_tag, float a_factor, float a_min, float a_max)
        {
            auto node = a_parent.child(a_tag);
            if (!node) {
                return;
            }
            if (auto value = ParseFloat(node.text().as_string())) {
                node.text().set(FormatFloat(std::clamp(*value * a_factor, a_min, a_max)).c_str());
            }
        }

        void ScaleXYZ(pugi::xml_node a_parent, const char* a_tag, float a_factor, float a_min, float a_max)
        {
            auto node = a_parent.child(a_tag);
            if (!node) {
                return;
            }
            for (const char* axis : { "x", "y", "z" }) {
                auto attr = node.attribute(axis);
                if (!attr) {
                    continue;
                }
                if (auto value = ParseFloat(attr.as_string())) {
                    attr.set_value(FormatFloat(std::clamp(*value * a_factor, a_min, a_max)).c_str());
                }
            }
        }

        // Bone damping is a 0..1 "share of motion removed". Calm > 1 removes more, < 1 removes less.
        void CalmDamping(pugi::xml_node a_parent, const char* a_tag, float a_calm)
        {
            auto node = a_parent.child(a_tag);
            if (!node) {
                return;
            }
            if (auto value = ParseFloat(node.text().as_string())) {
                const float keep = (1.0f - std::clamp(*value, 0.0f, 1.0f)) / a_calm;
                node.text().set(FormatFloat(std::clamp(1.0f - keep, 0.0f, 0.99f)).c_str());
            }
        }

        void ApplyBone(pugi::xml_node a_bone, const PartTune& a_t)
        {
            constexpr float big = 1e9f;
            if (a_t.weight != 1.0f) {
                ScaleText(a_bone, "mass", a_t.weight, 0.0001f, big);
            }
            if (a_t.customGravity) {
                auto node = a_bone.child("gravity-factor");
                if (!node) {
                    node = a_bone.append_child("gravity-factor");
                }
                node.text().set(FormatFloat(a_t.gravity).c_str());
            }
            if (a_t.calm != 1.0f) {
                CalmDamping(a_bone, "linearDamping", a_t.calm);
                CalmDamping(a_bone, "angularDamping", a_t.calm);
            }
            if (a_t.bounce != 1.0f) {
                ScaleText(a_bone, "restitution", a_t.bounce, 0.0f, 1.0f);
            }
        }

        void ApplySpring(pugi::xml_node a_spring, const PartTune& a_t)
        {
            constexpr float big = 1e9f;
            if (a_t.firmness != 1.0f) {
                ScaleXYZ(a_spring, "linearStiffness", a_t.firmness, -big, big);
                ScaleXYZ(a_spring, "angularStiffness", a_t.firmness, -big, big);
            }
            if (a_t.calm != 1.0f) {
                ScaleXYZ(a_spring, "linearDamping", a_t.calm, -big, big);
                ScaleXYZ(a_spring, "angularDamping", a_t.calm, -big, big);
            }
            if (a_t.range != 1.0f) {
                ScaleXYZ(a_spring, "linearLowerLimit", a_t.range, -big, big);
                ScaleXYZ(a_spring, "linearUpperLimit", a_t.range, -big, big);
                ScaleXYZ(a_spring, "angularLowerLimit", a_t.range, -3.1f, 3.1f);
                ScaleXYZ(a_spring, "angularUpperLimit", a_t.range, -3.1f, 3.1f);
            }
            if (a_t.sag != 1.0f) {
                ScaleXYZ(a_spring, "linearEquilibrium", a_t.sag, -big, big);
            }
            if (a_t.bounce != 1.0f) {
                ScaleXYZ(a_spring, "linearBounce", a_t.bounce, 0.0f, 1.0f);
                ScaleXYZ(a_spring, "angularBounce", a_t.bounce, 0.0f, 1.0f);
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
        Templates springTemplates{ { "", {} } };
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
            } else if (tag == "generic-constraint-default") {
                ReadDefault(springTemplates, element);
            } else if (tag == "generic-constraint") {
                Spring spring;
                spring.bodyA = element.attribute("bodyA").as_string();
                spring.bodyB = element.attribute("bodyB").as_string();
                spring.props = FindTemplate(springTemplates, element.attribute("template").as_string());
                Merge(spring.props, element);
                file->springs.push_back(std::move(spring));
            } else {
                file->passthrough.push_back(element);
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
            file->parts[static_cast<int>(spring.part)].springs++;
        }

        logger::info("Read {}: {} bones, {} springs, {} body bones", a_dataPath, file->bones.size(), file->springs.size(), file->BodyBones());
        return file;
    }

    std::string Generate(const File& a_file, const TuneSet& a_tune)
    {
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
                ApplyBone(element, a_tune[static_cast<int>(bone.part)]);
            }
        }

        for (const auto& spring : a_file.springs) {
            auto element = system.append_child("generic-constraint");
            element.append_attribute("bodyA") = spring.bodyA.c_str();
            element.append_attribute("bodyB") = spring.bodyB.c_str();
            for (const auto& [tag, node] : spring.props) {
                element.append_copy(node);
            }
            ApplySpring(element, a_tune[static_cast<int>(spring.part)]);
        }

        for (auto node : a_file.passthrough) {
            system.append_copy(node);
        }

        std::ostringstream stream;
        out.save(stream, "  ", pugi::format_default, pugi::encoding_utf8);
        return stream.str();
    }
}
