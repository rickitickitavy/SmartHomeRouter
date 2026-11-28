#include "InterChipSlave.h"

#if defined(BOARD_ROLE_HOST)

// Host IDF links FirmwareOta.cpp (shared with slave). Slave-apply helpers reference
// INTER_CHIP_SLAVE; on host those paths never run, but the linker still needs symbols.

InterChipSlave INTER_CHIP_SLAVE;

bool InterChipSlave::completeCommandResult(uint8_t /*seq*/, bool /*ok*/) {
    return false;
}

bool InterChipSlave::hasOutboundPending() const {
    return false;
}

#endif
