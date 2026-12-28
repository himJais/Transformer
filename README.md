# Transformer

A configurable message transformation engine in C++17. You edit a rules table, a generator turns it into C++, and
the build compiles that into a library your application calls. New mappings need no hand-written code.

## Status

The path from configuration to a tested transformation works for nested fields, comparisons, `AND`/`OR`/`NOT`,
exact arithmetic, priorities, defaults and mandatory fields. Functions, lookup tables and lists are not built yet.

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

[docs/DESIGN.md](docs/DESIGN.md) describes the configuration format, rule grammar, evaluation rules and interfaces.
