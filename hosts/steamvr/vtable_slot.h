// Vtable slots: the pointer exchange of the taps.
#pragma once
#include <string>

namespace lhsync {

// Exchanges *slot from expected to desired with the slot's page made writable for the exchange. false: *error holds
// why; the slot is unchanged.
bool ExchangeSlot(void **slot, void *expected, void *desired, std::string *error);

// Keeps the module that holds address loaded until the process ends. false: *error holds why.
bool PinModule(void *address, std::string *error);

}  // namespace lhsync
