#pragma once

#include <ArduinoJson.h>

namespace dash {

// Reads a JSON number as the double its text meant.
//
// ArduinoJson 7 stores numbers with few significant digits as float, so "0.1" comes back
// as 0.100000001490116. A DBC factor of 0.1 must stay 0.1, so a value that is exactly a
// float is turned back into the shortest decimal that gives that float, and read again as
// a double. Returns `fallback` when the value is not a number.
double jsonNumber(JsonVariantConst v, double fallback);

}  // namespace dash
