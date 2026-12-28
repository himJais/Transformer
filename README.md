# Transformer

A configurable message transformation engine in C++17. You edit a rules table, a generator turns it into C++, and
the build compiles that into a library your application calls. New mappings need no hand-written code.

## Status

The engine, the examples and the TCP component work. Still to come is the benchmark. In the card example, values that
depend on Visa's specification are placeholders; see [examples/card](examples/card/README.md).

## Build and test

You need CMake 3.25 or later and a C++17 compiler. From a clean checkout:

```
cmake --workflow --preset default
```

This generates, builds and tests everything in `build/`. The first run downloads nlohmann/json and GoogleTest unless
they are installed.

## Try a rule change

`examples/generic/rules.csv` holds two rules for `field4`:

```csv
rule_id,target,priority,condition,expression,description
R1,field4,1,field1 > 100,field1 * 50,Large values
R2,field4,2,field1 > 40 AND field2 > 0,40 * field1,Standard values
```

Change a value and run the command again. The generator runs, and the tests that expect the old value fail. A mistake in
the file stops the build with the file, row, rule id and problem.

## Use a transformation

```cmake
mt_add_transformation(my_mapping INPUT input.json OUTPUT output.json RULES rules.csv)
target_link_libraries(my_app PRIVATE my_mapping)
```

```cpp
#include "my_mapping.h"
#include "mt/json.h"

mt::JsonResult result = mt::transform_json(mt::generated::my_mapping::transform, input_text);
if (!result) { /* result.code, result.message, result.missing_fields */ }
```

To receive warnings, pass `mt::Options` with your own `mt::Logger`. Warnings never contain field values.

## Exchange messages over TCP

`mt_net` is a separate library that connects to TCP endpoints, sends a message and waits for the reply. The engine does
not depend on it.

```json
{"endpoints": [{"name": "host-a", "host": "host.example", "port": 5000, "receive_timeout_ms": 10000}]}
```

```cpp
#include "mt/net/tcp.h"  // link with mt_net

std::vector<mt::net::Endpoint> endpoints;
std::string error;
if (!mt::net::load_endpoints(json_text, endpoints, error)) { /* error */ }

mt::net::Client client(endpoints[0]);  // connects on first use and keeps the connection
std::string reply;
mt::net::Status status = client.exchange(result.output, reply);
if (!status) { /* status.code, status.message */ }
```

| Property | Default | Meaning |
|---|---|---|
| `name`, `host`, `port` | required | |
| `connect_timeout_ms`, `send_timeout_ms` | 5000 | |
| `receive_timeout_ms` | 30000 | For the whole reply |
| `length_bytes` | 2 | Size of the big-endian length in front of each message, 1 to 4 |
| `length_includes_itself` | false | Whether the length also counts its own bytes |
| `max_message_bytes` | 65535 | |

A request is never sent twice. After a timeout or a lost connection the application cannot know whether the other side
processed the request, so it must decide whether to repeat or reverse it. **The connection is not encrypted.** Do not
send real card data over an untrusted network without a secure tunnel.

## Add a rule

Add a row to the rules file. Priority 1 is tried first, and an empty condition means always.

```csv
R3,field4,3,"field1 > 0 AND NOT field2 = 5","round(field1 / 3, 2)",Small values
```

Text goes in single quotes, and names that are not plain identifiers go in backticks: `` card.`expiry-date` ``. Put a cell
that contains a comma in double quotes.

## Add a message field

Add an entry to the input or output definition. Mark lists with `[]`.

```json
{"path": "lines[].amount", "type": "number", "max_length": 12, "mandatory": true}
```

## Add a lookup table

Create a CSV file whose first column is the key, for example `units.csv`:

```csv
unit,code,places
cent,840,2
```

List it in CMake with `LOOKUPS units.csv`, and use it in a rule: `lookup('units', unit, 'code')`.

## Add a function

`shift_decimal` in [functions/custom_functions.cpp](functions/custom_functions.cpp) is a complete example.

1. Write a C++ function. Parameters and results use `std::string` (text), `mt::Decimal` (number), `bool` (boolean) and
   `mt::DateTime` (date). Return no value if the function cannot produce a result, and the rule then does not match.

   ```cpp
   std::optional<mt::Decimal> shift_decimal(const mt::Decimal& value, const mt::Decimal& places) {
       const auto count = places.to_integer();
       if (!count) return std::nullopt;
       return mt::Decimal::shift(value, *count);
   }
   ```

2. Register it in `register_custom_functions`. The signature supplies the types.

   ```cpp
   registry.add("shift_decimal", shift_decimal);
   ```

3. Use it in a rule: `shift_decimal(to_number(amount), 2)`. The generator now checks every call to it.

Functions must be safe to call from several threads and must not throw. To keep them outside this repository, set the
CMake variable `MT_CUSTOM_FUNCTIONS` to your own source file.

[docs/DESIGN.md](docs/DESIGN.md) lists every function and describes the rule grammar, evaluation, lists and interfaces.
