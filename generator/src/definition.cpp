#include "definition.h"

#include <algorithm>
#include <set>
#include <stdexcept>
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
        field.steps = parse_path(required_text("path"));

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

// Makes sure that every name has one meaning: a value, an object or a list.
class Structure {
public:
    // Throws std::runtime_error if the field contradicts an earlier one.
    void add(const FieldInfo& field) {
        std::vector<PathStep> prefix;
        for (std::size_t i = 0; i < field.steps.size(); ++i) {
            const char* inner = i + 1 == field.steps.size() ? "a value" : "an object";
            prefix.push_back(PathStep{field.steps[i].name, false});
            if (field.steps[i].is_list) {
                use(prefix, "a list", field);
                prefix.back().is_list = true;
            }
            use(prefix, inner, field);
        }
    }

private:
    struct Use {
        std::string meaning;
        std::string field;
    };

    void use(const std::vector<PathStep>& prefix, const std::string& meaning, const FieldInfo& field) {
        const std::string name = format_path(prefix);
        const auto entry = uses_.emplace(name, Use{meaning, format_path(field.steps)});
        const Use& earlier = entry.first->second;
        if (entry.second) return;
        if (earlier.meaning != meaning) {
            throw std::runtime_error("\"" + name + "\" is " + meaning + " here but " + earlier.meaning + " in field \"" +
                                     earlier.field + "\"");
        }
        if (meaning == "a value") throw std::runtime_error("this path is already defined");
    }

    std::map<std::string, Use> uses_;
};

}  // namespace

const FieldInfo* Definition::find(const std::vector<PathStep>& path) const {
    const std::string wanted = format_path(path);
    const auto it = std::find_if(fields.begin(), fields.end(),
                                 [&](const FieldInfo& field) { return format_path(field.steps) == wanted; });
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

    Structure structure;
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
            structure.add(field);
            definition.fields.push_back(std::move(field));
            definition.defaults.push_back(std::move(default_value));
        } catch (const std::runtime_error& error) {
            report(where + ": " + error.what());
        }
    }
    return definition;
}

}  // namespace mt::gen
