#pragma once
// The version of `sec`. A frozen project (§2.1a) records it, and is warned when
// another one builds it: raise it with any change to the language, or to the
// C++ that is written for a model that was accepted before.

namespace se {

constexpr const char* kVersion = "0.4.1";

}  // namespace se
