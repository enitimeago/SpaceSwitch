// The OpenVR driver header (third_party/openvr), included with the compiler's warnings off for its text.
#pragma once
#ifdef _MSC_VER
#pragma warning(push, 0)
#pragma warning(disable : 4100)
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#endif

#include "third_party/openvr/headers/openvr_driver.h"

#ifdef _MSC_VER
#pragma warning(pop)
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
