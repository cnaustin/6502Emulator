#include "m6502.h"

void m6502::CPU::Reset() {
   PC = 0xFFFC;
   SP = 0xFF;
   A = X = Y = 0;
}