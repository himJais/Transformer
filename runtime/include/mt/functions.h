#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "mt/message.h"

namespace mt {

// A function that rules can call. The generator checks calls against it and generated code runs it.
struct Function {
    std::string name;
    std::vector<Type> parameters;
    bool variadic = false;  // the last parameter may be repeated
    Type result = Type::text;
    // Returns no value on failure, which makes the rule not match.
    std::function<std::optional<Value>(const std::vector<Value>& arguments)> implementation;
    // Optional extra check at generation time. Arguments that are not constant are empty. Returns the problem, or
    // an empty string.
    std::function<std::string(const std::vector<std::optional<Value>>& arguments)> check;

    bool accepts(const std::vector<Type>& arguments) const;
};

template <typename T>
constexpr Type type_for() {
    if constexpr (std::is_same_v<T, std::string>) {
        return Type::text;
    } else if constexpr (std::is_same_v<T, Decimal>) {
        return Type::number;
    } else if constexpr (std::is_same_v<T, bool>) {
        return Type::boolean;
    } else {
        static_assert(std::is_same_v<T, DateTime>, "rule functions use std::string, Decimal, bool and DateTime");
        return Type::date;
    }
}

class FunctionRegistry {
public:
    // Registers a C++ function. Its signature supplies the parameter types and the result type. A name can be
    // registered several times with different parameters.
    template <typename Result, typename... Parameters>
    Function& add(const std::string& name, std::optional<Result> (*function)(Parameters...)) {
        Function entry;
        entry.name = name;
        entry.parameters = {type_for<std::decay_t<Parameters>>()...};
        entry.result = type_for<Result>();
        entry.implementation = [function](const std::vector<Value>& arguments) {
            return invoke(function, arguments, std::index_sequence_for<Parameters...>{});
        };
        return insert(std::move(entry));
    }

    // Registers a function that takes one or more arguments of the same type.
    template <typename Result, typename Parameter>
    Function& add_variadic(const std::string& name,
                           std::optional<Result> (*function)(const std::vector<Parameter>& arguments)) {
        Function entry;
        entry.name = name;
        entry.parameters = {type_for<Parameter>()};
        entry.variadic = true;
        entry.result = type_for<Result>();
        entry.implementation = [function](const std::vector<Value>& arguments) -> std::optional<Value> {
            std::vector<Parameter> typed;
            typed.reserve(arguments.size());
            for (const Value& argument : arguments) typed.push_back(std::get<Parameter>(argument));
            return wrap(function(typed));
        };
        return insert(std::move(entry));
    }

    const std::vector<Function>& functions() const { return functions_; }

private:
    template <typename Result>
    static std::optional<Value> wrap(std::optional<Result> result) {
        if (!result) return std::nullopt;
        return Value(*std::move(result));
    }

    template <typename Result, typename... Parameters, std::size_t... Index>
    static std::optional<Value> invoke(std::optional<Result> (*function)(Parameters...),
                                       [[maybe_unused]] const std::vector<Value>& arguments,
                                       std::index_sequence<Index...> /*indexes*/) {
        return wrap(function(std::get<std::decay_t<Parameters>>(arguments[Index])...));
    }

    // Throws std::logic_error if the name is invalid or reserved, or the signature is already registered.
    Function& insert(Function entry);

    std::vector<Function> functions_;
};

// Defined in functions/custom_functions.cpp, the place for your own functions.
void register_custom_functions(FunctionRegistry& registry);

// All built-in and custom functions, except the three below.
const FunctionRegistry& function_registry();

// lookup, first_non_empty and now need more than argument values, so the generator handles them itself.
bool is_special_function(const std::string& name);

// For generated code. Throws std::logic_error if there is no such function.
const Function& find_function(const std::string& name, const std::vector<Type>& arguments);

}  // namespace mt
