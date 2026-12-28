# Design

The engine turns an input message into an output message using configured rules only. A command-line generator
validates the configuration and writes C++ source, which is compiled with a small runtime library.

```
rules.csv + input.json + output.json + lookup tables
        |  mt_generate (validates, fails the build on errors)
        v
<name>.h / <name>.cpp / <name>_report.txt
        |  compiled and linked with mt_runtime
        v
mt::generated::<name>::transform(reader, writer, options)  ->  Result
```

## Components

| Component | Folder | Responsibility |
|---|---|---|
| Runtime library `mt_runtime` | `runtime/` | Exact decimals, dates, built-in functions, reader and writer interfaces, JSON adapter, warnings, evaluation |
| Custom functions | `functions/` | Your own rule functions, compiled into the runtime library |
| Generator library `mt_generator` | `generator/` | CSV, message definition and lookup loading, rule parser, type checker, code writer |
| Generator tool `mt_generate` | `generator/src/main.cpp` | Command-line wrapper around the library |
| Network library `mt_net` | `net/` | Optional TCP client with timeouts and message framing. Uses the runtime only to read its JSON configuration |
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
- Unknown properties, duplicate paths, and names used in two ways (`a` and `a.b`, or `a[]` and `a.b`) are errors.
- `[]` after a name marks a list: `order.items[].price`, or `tags[]` for a list of plain values.

**Paths.** Names are separated by dots. A name that is not a plain identifier goes in backticks inside
expressions: `` card.`expiry-date` ``. In the `target` column and in message definitions the backticks are only
needed when the name itself contains a dot, bracket or backtick. A backtick inside backticks is doubled.

**Lookup tables (CSV or JSON).** In CSV the first column is the key and every other column is a value. In JSON a table
is `{"key": "value"}` or `{"key": {"column": "value"}}`. Keys must be unique. A table is named after its file, so
`currency.csv` is used as `lookup('currency', code)`, or `lookup('currency', code, 'column')` if it has several value
columns. The result is always text. Only the columns that rules use are compiled in.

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

There are no implicit conversions. Both sides of a comparison must have the same type, and booleans can only be
compared with `=` and `!=`. Text is compared byte by byte.

Types are text, number, boolean and date. Dates exist only inside rules: convert them with `parse_date` and
`format_date`.

## Evaluation

- For each output field, rules run in priority order. The first rule whose condition is true and whose expression
  can be evaluated wins.
- A field that is missing, null, of the wrong type or too long makes the rule not match, and so does a failed
  calculation. Each case logs one warning.
- If the winning result does not fit the output field, the output field has no value. Lower-priority rules and
  the default are **not** tried, because the configured rule did match and replacing its answer would hide a problem.
- All output fields are evaluated before anything is written, so a rejected message produces no output.

## Functions

Positions and lengths count characters (Unicode code points). "Fails" means that the rule does not match.

| Function | Result |
|---|---|
| `concat(text, ...)` | The texts joined |
| `substring(text, start)`, `substring(text, start, length)` | Part of the text. `start` counts from 1. Characters beyond the end are ignored |
| `trim(text)` | Text without spaces, tabs and line breaks at both ends |
| `upper(text)`, `lower(text)` | Changes the letters A to Z only, so the result does not depend on the machine's language |
| `pad_left(text, length, pad)`, `pad_right(...)` | Text extended with the character `pad`. Longer text is returned unchanged |
| `replace(text, from, to)` | Every occurrence replaced. Fails if `from` is empty |
| `mask(text)`, `mask(text, first, last)` | Keeps the last 4 characters, or the given numbers, and replaces the rest with `*`. Text too short to hide anything is masked completely |
| `round(number)`, `round(number, places)` | Rounded half away from zero |
| `min(number, ...)`, `max(number, ...)`, `abs(number)` | |
| `parse_date(text, pattern)` | A date. Fails unless the text matches exactly and is a real date with year, month and day |
| `format_date(date, pattern)` | Text |
| `now()` | The current date and time in UTC, read once for each message. `Options::clock` replaces it in tests |
| `lookup(table, key)`, `lookup(table, key, column)` | Text from a lookup table. Fails if the key is absent |
| `first_non_empty(value, ...)` | The first argument that is not missing, null or empty text. Later arguments are not evaluated. Fails if there is none |
| `to_text(number)`, `to_text(boolean)` | Plain notation, or `true` and `false` |
| `to_number(text)` | Fails unless the whole text is a number such as `-12.50` |
| `shift_decimal(number, places)` | Custom function: moves the decimal point, so `shift_decimal(12.34, 2)` is `1234` |

Date patterns use `yyyy`, `yy` (2000 to 2099), `MM`, `dd`, `HH`, `mm` and `ss`. `T`, `Z` and characters that are not
letters stand for themselves.

An argument of `first_non_empty` may be any expression. It counts as empty if a field inside it is missing or null. Any
other failure, such as a wrong type, still makes the rule not match.

**Registration.** `FunctionRegistry::add` takes a name and a C++ function, and derives the parameter types and the
result type from its signature, so the two cannot disagree. The generator checks calls against the same registry that
generated code uses. A name may be registered for several parameter lists. `lookup`, `first_non_empty` and `now` need
more than argument values and are handled by the generator itself.

## Lists

A rule for `lines[].amount` that reads `order.items[].price` runs once for each item, in order. It can also read fields
outside the list, such as `order.currency`.

- Each output list is filled from one input list at the same depth, which the rules determine. Rules that read no list
  use the one determined by the other rules of that output list.
- The generator rejects a mapping if the item to use or the number of items is not clear: a rule that reads a list for a
  target outside a list, two unrelated lists in one rule, rules that fill one output list from different input lists, or
  an output list for which no rule reads a list.
- An item without any values stays in the output as `{}`, or as `null` in a list of plain values, so positions match.
- An empty input list gives an empty output list. If the input list is missing, null or not a list, the output list is
  left out and its mandatory fields count as missing.
- A mandatory field in a list is mandatory for each item. Errors and warnings show the item, counted from 0:
  `lines[1].amount`.

## Checks at generation time

Besides types, names and duplicate priorities, the generator calculates constant expressions and reports those that
always fail. It also rejects results that can be shown to be too long: constants, `concat`, `pad_left`, `pad_right` and
`lookup` with a minimum length above the field's `max_length`.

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
class Reader {
    virtual ReadStatus read(const FieldInfo& field, const Position& position, Value& out) const = 0;
    virtual ReadStatus list_size(const ListInfo& list, const Position& parent, std::size_t& out) const = 0;
};
class Writer {
    virtual void write_list(const ListInfo& list, const Position& parent, std::size_t size) = 0;
    virtual void write(const FieldInfo& field, const Position& position, const Value& value) = 0;
};
```

Generated code sees only these two classes. `FieldInfo` holds the parsed path and a stable index, so an adapter for
a C++ struct can switch on the index. `Position` holds one item index for each `[]` in the path.

The tests run the examples through a second adapter, a flat map, to show that generated code does not depend on JSON.

## Network component

`mt_net` uses the sockets of the operating system directly, so it adds no dependency. A `Connection` sends and receives
whole messages, each with a length in front. Every operation has a deadline for the whole message, so a slow sender
cannot extend it. A `Client` keeps one connection, handles one exchange at a time, and closes the connection after any
error so that a late reply is never matched to the next request. It checks before each request whether the connection
was closed while idle, and then connects again. It does not resend requests. Error messages never hold message content.

Not included: encryption (TLS), several outstanding requests on one connection, and heartbeats.

## Protection against code injection

Rules are parsed into a syntax tree and code is written from the tree. Rule ids and the transformation name are
restricted to safe characters. All other configuration text appears only inside string literals in which every
character except letters, digits, spaces and `_ - .` is written as an octal escape. A digit that follows an escape is escaped too.

## Dependencies

| Library | Why |
|---|---|
| nlohmann/json 3.12.0 | JSON parsing in the JSON adapter and the generator. Used through its event interface to keep the source text of numbers. |
| GoogleTest 1.17.0 | Tests only |

An installed copy is used when CMake finds one. Otherwise the release is downloaded and its checksum verified.
