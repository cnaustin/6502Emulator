#pragma once
#include <cstdint>

namespace m6502 {
   using Byte = uint8_t;
   using Word = uint16_t;

   struct CPU {
      Word PC;
      Byte SP;
      Byte A, X, Y;

      void Reset();
   };
}
