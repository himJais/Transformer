# Card authorization example

Turns an authorization request into JSON keyed by field number. The final configuration must follow Visa's
specification, which is not public. Until it is supplied, everything marked `PLACEHOLDER` in the rules and listed here
is an assumption taken from the project brief, not from that specification:

- the message type `0100`
- the maximum lengths in `output.json`, and which fields are mandatory
- the set of output fields: only 2, 4 and 49 are mapped

Do not commit Visa's specification or values taken from it to a public repository.

`currencies.csv` holds ISO 4217 numeric codes and decimal places. Add the currencies you need.
