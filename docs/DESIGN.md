# Design

The engine turns an input message into an output message using configured rules only. A command-line generator
validates the configuration and writes C++ source, which is compiled with a small runtime library.

```
rules.csv + input.json + output.json (+ lookups)
        |  mt_generate (validates, fails the build on errors)
        v
<name>.h / <name>.cpp / <name>_report.txt
        |  compiled and linked with mt_runtime
        v
mt::generated::<name>::transform(reader, writer, options)  ->  Result
```

Sections marked **[planned]** describe agreed design that is not implemented yet.

## Components

| Component | Folder | Responsibility |
|---|---|---|
| Runtime library `mt_runtime` | `runtime/` | Exact decimals, values, reader and writer interfaces, JSON adapter, warnings, evaluation helpers |
| Generator library `mt_generator` | `generator/` | CSV and message definition loading, rule parser, type checker, code writer |
| Generator tool `mt_generate` | `generator/src/main.cpp` | Command-line wrapper around the library |
| CMake function `mt_add_transformation` | `cmake/` | Runs the generator whenever a configuration file changes and builds the result |

## Configuration format

**Rules (CSV, RFC 4180 quoting).** The header must be
`rule_id,target,priority,condition,expression,description`. Rule ids use letters, digits, `_`, `-` and `.`.
Priorities are whole numbers from 1, and 1 is the highest.

**Message definitions (JSON).**

```json
{"fields": [
  {"path": "field4", "type": "number", "max_length": 10, "mandatory": false, "default": 0, "sensitive": false}
]}
```

- `path` and `type` (`text`, `number` or `boolean`) are required. The other properties are optional.
- `max_length` counts characters for text. For numbers it counts digits, without the sign and decimal point.
- `default` is allowed in output definitions only.
- `mandatory` on an *input* field is documentation only. A missing input field makes a rule not match; it does
  not reject the message. An input value longer than its `max_length` is treated like a value of the wrong type.
- Unknown properties, duplicate paths, and a path that is both a value and a parent (`a` and `a.b`) are errors.

**Paths.** Names are separated by dots. A name that is not a plain identifier goes in backticks inside
expressions: `` card.`expiry-date` ``. In the `target` column and in message definitions the backticks are only
needed when the name itself contains a dot, bracket or backtick. A backtick inside backticks is doubled.

**Lookup tables [planned].**

## Rule grammar

Keywords are not case-sensitive. Operators are listed from the loosest to the tightest binding.

```
expression  = and { "OR" and }
and         = not { "AND" not }
not         = "NOT" not | comparison
comparison  = sum [ ("=" | "!=" | "<" | "<=" | ">" | ">=") sum ]
sum         = product { ("+" | "-") product }
product     = unary { ("*" | "/") unary }
unary       = "-" unary | primary
primary     = number | text | "TRUE" | "FALSE" | call | path | "(" expression ")"
call        = identifier "(" [ expression { "," expression } ] ")"
path        = name [ "[]" ] { "." name [ "[]" ] }
name        = identifier | "`" characters "`"
text        = "'" characters "'"          a quote inside text is doubled: 'it''s'
```

The parser accepts calls and `[]` already. Until functions and lists are built, the type checker reports them as
unknown functions and unsupported lists.

There are no implicit conversions. Both sides of a comparison must have the same type, and booleans can only be
compared with `=` and `!=`. Text is compared byte by byte.

## Evaluation

- For each output field, rules run in priority order. The first rule whose condition is true and whose expression
  can be evaluated wins.
- A field that is missing, null, of the wrong type or too long makes the rule not match, and so does a failed
  calculation. Each case logs one warning.
- If the winning result does not fit the output field, the output field has no value. Lower-priority rules and
  the default are **not** tried, because the configured rule did match and replacing its answer would hide a problem.
- All output fields are evaluated before anything is written, so a rejected message produces no output.

## Decimals

`mt::Decimal` is a whole number coefficient with a decimal scale, limited to 200 digits. Addition, subtraction and
multiplication are exact, and a result beyond the limit counts as a failed calculation. Division gives at most 34
significant digits, rounded half away from zero. Trailing zeros after the decimal point are not kept, so `50.00`
is written as `50`.

JSON numbers are built from their source text. nlohmann/json also calculates a `double` internally while
scanning; that value is ignored, and the JSON writer does not use the library.

## Warnings and sensitive data

A warning holds the rule id, the field path and a fixed description. It never holds a field value, whether or not
the field is marked sensitive, so values cannot leak. JSON syntax errors report a position only, because the
library's own message can quote the input.

## Adapter interface

```cpp
class Reader { virtual ReadStatus read(const FieldInfo& field, Value& out) const = 0; };
class Writer { virtual void write(const FieldInfo& field, const Value& value) = 0; };
```

Generated code sees only these two classes. `FieldInfo` holds the parsed path and a stable index, so an adapter for
a C++ struct can switch on the index. **[planned]** For lists, both calls gain a position (one index for each `[]` in
the path) and `Reader` gains `list_size`.

## Function interface [planned]

One registration table shared by the generator and the runtime holds the name, parameter types, return type and
C++ implementation of each function. The generator checks calls against it, and generated code calls the
implementation directly. A function reports failure by returning no value, which makes the rule not match.

## Protection against code injection

Rules are parsed into a syntax tree and code is written from the tree. Rule ids and the transformation name are
restricted to safe characters. All other configuration text appears only inside string literals in which every
character except letters, digits and spaces is written as an octal escape. A digit that follows an escape is escaped too.

## Dependencies

| Library | Why |
|---|---|
| nlohmann/json 3.12.0 | JSON parsing in the JSON adapter and the generator. Used through its event interface to keep the source text of numbers. |
| GoogleTest 1.17.0 | Tests only |

An installed copy is used when CMake finds one. Otherwise the release is downloaded and its checksum verified.
