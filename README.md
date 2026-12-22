# 6502 CPU Emulator

A cycle-accurate MOS Technology 6502 / 65C02 CPU emulator written in C++. Built from scratch in Visual Studio to simulate 6502 instruction execution, memory mapping, and classic monitor programs like Steve Wozniak's **WozMon**.

## Features
* **6502 CPU Core (`m6502.h` / `m6502.cpp`):** Emulates registers (`A`, `X`, `Y`, `PC`, `SP`), processor status flags (`N`, `V`, `B`, `D`, `I`, `Z`, `C`), and cycle-by-cycle instruction timing.
* **64KB Address Space:** Full 65,536-byte (`0x0000`–`0xFFFF`) memory model supporting RAM, ROM images, and memory-mapped I/O.
* **WozMon Support (`wozmon-emu6502.bin`):** Includes a 32KB ROM binary configured for `$8000`–`$FFFF` with WozMon mapped at `$FF00` and the reset vector at `$FFFC`–`$FFFD`.

## Project Structure
* `main_6502.cpp` – Entry point, memory initialization, ROM loading, and execution loop.
* `m6502.h` / `m6502.cpp` – CPU state definitions, addressing modes, and opcode execution logic.
* `wozmon-emu6502.bin` – Pre-assembled 32KB ROM binary containing WozMon.
* `6502Emulator.slnx` / `6502Emulator.vcxproj` – Visual Studio solution and project files.

## Getting Started

### Prerequisites
* Windows with **Visual Studio** (Desktop development with C++ workload installed).

### Building and Running
   1. Clone the repository:
   ```bash
      git clone https://github.com/cnaustin/6502Emulator.git && cd 6502Emulator
   ```

2. Open `6502Emulator.slnx` in Visual Studio.
3. Ensure `wozmon-emu6502.bin` is placed in the working directory (or update the file path in `main_6502.cpp`).
4. Select **Debug** or **Release** (`x64`) and press **Ctrl + F5** to build and run.

## Memory Map

| Address Range | Description |
| :--- | :--- |
| `$0000` – `$00FF` | Zero Page (WozMon pointers & scratchpad) |
| `$0100` – `$01FF` | Hardware Stack |
| `$0200` – `$027F` | WozMon Character Input Buffer |
| `$8000` – `$FFFF` | 32KB ROM Image (`wozmon-emu6502.bin`) |
| `$FF00` – `$FFFF` | WozMon Entry & Reset Vector (`$FFFC`) |

## Roadmap
* [ ] Complete remaining 6502/65C02 instruction opcodes and addressing modes
* [ ] Add W65C51 ACIA serial UART emulation for interactive WozMon terminal I/O
* [ ] Add W65C22 VIA and 1602 LCD peripheral simulation

## Acknowledgments
* Inspired by Steve Wozniak's Apple 1 Computer program.
