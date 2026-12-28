#include "definition.h"

#include <algorithm>
#include <set>
#include <string_view>
#include <utility>

#include "mt/json.h"

namespace mt::gen {
namespace {

using Kind = JsonNode::Kind;

std::string repeated_member(const JsonNode& object) {
    std::set<std::string> seen;
    for (const auto& member : object.members) {
        if (!seen.insert(member.first).second) return member.first;
    }
    return "";
}

// Throws std::runtime_error with the problem.
struct FieldLoader {
    const JsonNode& entry;
    bool is_output;

    [[noreturn]] static void fail(const std::string& problem) { throw std::runtime_error(problem); }

    bool flag(const char* name) const {
        const JsonNode* node = entry.find(name);
        if (node == nullptr) return false;
        if (node->kind != Kind::boolean) fail(std::string("\"") + name + "\" must be true or false");
        return node->boolean;
    }

    std::string required_text(const char* name) const {
        const JsonNode* node = entry.find(name);
        if (node == nullptr || node->kind != Kind::text) fail(std::string("\"") + name + "\" must be given as text");
        return node->text;
    }

    FieldInfo load(std::optional<Value>& default_value) const {
        if (entry.kind != Kind::object) fail("must be an object");
        static const std::set<std::string> known = {"path",      "type",    "max_length",
                                                    "mandatory", "default", "sensitive"};
        for (const auto& member : entry.members) {
            if (known.count(member.first) == 0) fail("unknown property \"" + member.first + "\"");
        }
        const std::string repeated = repeated_member(entry);
        if (!repeated.empty()) fail("property \"" + repeated + "\" is repeated");

        FieldInfo field;
        field.path = required_text("path");
        for (PathStep& step : parse_path(field.path)) {
            if (step.is_list) fail("lists are not supported yet");
            field.names.push_back(std::move(step.name));
        }

        const std::string type = required_text("type");
        if (type == "text") field.type = Type::text;
        else if (type == "number") field.type = Type::number;
        else if (type == "boolean") field.type = Type::boolean;
        else fail("unknown type \"" + type + "\"; use text, number or boolean");

        if (const JsonNode* length = entry.find("max_length")) {
            const Decimal limit(1000000000);
            if (length->kind != Kind::number || Decimal::compare(length->number, Decimal(1)) < 0 ||
                Decimal::compare(length->number, limit) > 0 ||
                length->number.to_string().find('.') != std::string::npos) {
                fail("\"max_length\" must be a whole number from 1");
            }
            if (field.type == Type::boolean) fail("\"max_length\" does not apply to a boolean");
            field.max_length = static_cast<std::size_t>(std::stoul(length->number.to_string()));
        }
        field.mandatory = flag("mandatory");
        field.sensitive = flag("sensitive");

        if (const JsonNode* node = entry.find("default")) {
            if (!is_output) fail("\"default\" is allowed in the output definition only");
            if (node->kind == Kind::text) default_value = node->text;
            else if (node->kind == Kind::number) default_value = node->number;
            else if (node->kind == Kind::boolean) default_value = node->boolean;
            else fail("\"default\" must be text, a number or a boolean");
            if (!fits(field, *default_value)) fail("the default does not fit the field's type or max_length");
        }
        return field;
    }
};

}  // namespace

const FieldInfo* Definition::find(const std::vector<PathStep>& path) const {
    const auto matches = [&](const FieldInfo& field) {
        return std::equal(field.names.begin(), field.names.end(), path.begin(), path.end(),
                          [](const std::string& name, const PathStep& step) { return name == step.name; });
    };
    const auto it = std::find_if(fields.begin(), fields.end(), matches);
    return it == fields.end() ? nullptr : &*it;
}

Definition load_definition(const SourceFile& file, bool is_output, std::vector<std::string>& errors) {
    Definition definition;
    const auto report = [&](const std::string& problem) { errors.push_back(file.name + ": " + problem); };

    JsonNode root;
    std::string problem;
    if (!parse_json(file.text, root, problem)) {
        report(problem);
        return definition;
    }
    const JsonNode* entries = root.find("fields");
    if (root.kind != Kind::object || root.members.size() != 1 || entries == nullptr || entries->kind != Kind::array) {
        report("must be an object whose only property is the list \"fields\"");
        return definition;
    }

    std::map<std::vector<std::string>, std::string> seen;
    for (std::size_t i = 0; i < entries->items.size(); ++i) {
        const JsonNode& entry = entries->items[i];
        std::string where = "field " + std::to_string(i + 1);
        if (const JsonNode* path = entry.find("path")) {
            if (path->kind == Kind::text) where += " (" + path->text + ")";
        }
        try {
            std::optional<Value> default_value;
            FieldInfo field = FieldLoader{entry, is_output}.load(default_value);
            field.index = definition.fields.size();
            if (!seen.emplace(field.names, field.path).second) FieldLoader::fail("this path is already defined");
            definition.fields.push_back(std::move(field));
            definition.defaults.push_back(std::move(default_value));
        } catch (const std::runtime_error& error) {
            report(where + ": " + error.what());
        }
    }

    // A path cannot be both a value and the parent of another field.
    for (const auto& field : definition.fields) {
        std::vector<std::string> parent = field.names;
        for (parent.pop_back(); !parent.empty(); parent.pop_back()) {
            const auto it = seen.find(parent);
            if (it != seen.end()) report(it->second + ": is a value but also contains " + field.path);
        }
    }
    return definition;
}

}  // namespace mt::gen
