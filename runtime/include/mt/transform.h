#pragma once

#include <string>
#include <vector>

#include "mt/message.h"

namespace mt {

// Describes why a rule did not match or a result was dropped. Never contains field values.
struct Warning {
    std::string rule_id;  // empty if the problem concerns a whole list
    std::string field;    // path of the field or list concerned; empty for a failed calculation
    std::string problem;  // fixed text
};

class Logger {
public:
    virtual ~Logger() = default;
    // Must be safe to call from several threads if the logger is shared between them.
    virtual void warn(const Warning& warning) = 0;
};

// Supplies the time for now(). It is read once for each message.
class Clock {
public:
    virtual ~Clock() = default;
    // Must be safe to call from several threads if the clock is shared between them.
    virtual DateTime now() const = 0;
};

struct Options {
    Logger* logger = nullptr;      // no logging when null
    const Clock* clock = nullptr;  // the system clock, in UTC, when null
};

enum class ErrorCode { none, invalid_input, missing_mandatory_fields };

struct Result {
    ErrorCode code = ErrorCode::none;
    std::string message;                      // never contains field values
    std::vector<std::string> missing_fields;  // for missing_mandatory_fields

    explicit operator bool() const { return code == ErrorCode::none; }
};

// The signature of every generated transform function.
using TransformFunction = Result (*)(const Reader& input, Writer& output, const Options& options);

}  // namespace mt
