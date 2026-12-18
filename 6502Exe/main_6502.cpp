#include <stdio.h>
#include <stdlib.h>
#include <fstream>
#include <conio.h>
#include <windows.h>

// Type aliases matching 6502 hardware data widths
using Byte = unsigned char;   // 8-bit unsigned value (0x00 to 0xFF)
using Word = unsigned short;  // 16-bit unsigned address/value (0x0000 to 0xFFFF)
using u32 = unsigned int;     // 32-bit unsigned integer for memory sizes and loop counters
using s32 = int;              // 32-bit signed integer for cycle counts (prevents unsigned underflow)

/// <summary>
/// Represents the 64 KB addressable memory space ($0000 to $FFFF) of the MOS Technology 6502 CPU.
/// Models a flat 65,536-byte address bus covering Zero Page ($0000-$00FF), the Hardware Stack ($0100-$01FF),
/// general RAM, memory-mapped I/O, and ROM/Interrupt Vectors ($FFFA-$FFFF).
/// </summary>
struct Mem {
	/// <summary>
	/// Total addressable memory size of the 6502 CPU: 64 KB (65,536 bytes, spanning $0000 to $FFFF).
	/// Calculated from the 16-bit address bus (2^16 = 2^10 * 2^6 = 1024 * 64).
	/// Declared 'static constexpr' so a single compile-time constant is shared across all Mem instances without taking up struct memory.
	/// </summary>
	static constexpr u32 MAX_MEM = 1024 * 64;

	/// <summary>
	/// Backing byte array storing all 65,536 bytes of emulated 6502 system memory ($0000 to $FFFF).
	/// </summary>
	Byte Data[MAX_MEM];

	// W65C51N ACIA Memory-Mapped Register Addresses (Ben Eater 6502 Memory Map)
	static constexpr Word ACIA_DATA = 0x5000; // Transmit / Receive Data Register
	static constexpr Word ACIA_STATUS = 0x5001; // Status Register (Bit 3 = RX Full, Bit 4 = TX Empty)
	static constexpr Word ACIA_CMD = 0x5002; // Command Register
	static constexpr Word ACIA_CTRL = 0x5003; // Control Register

	/// <summary>
	/// Clears all 65,536 bytes of memory to 0x00.
	/// </summary>
	void Initialize() {
		for (u32 i = 0; i < MAX_MEM; i++)
			Data[i] = 0;
	}

	/// <summary>
	/// Read-only subscript operator: allows reading a byte via mem[address] on a const Mem object.
	/// Returns a copy of the byte so the caller can inspect memory without modifying the underlying array.
	/// </summary>
	/// <param name="address">32-bit memory address ($0000 to $FFFF; uses u32 to allow bounds checking >= 65,536).</param>
	/// <returns>A copy of the 8-bit Byte stored at Data[address].</returns>
	Byte operator[](u32 address) const {
		return Data[address];
	}

	/// <summary>
	/// Read/write subscript operator: allows reading or modifying a byte directly via mem[address] = value.
	/// Returns a non-const reference (Byte&) directly to the element in the Data array so assignment updates memory in place.
	/// </summary>
	/// <param name="address">32-bit memory address ($0000 to $FFFF; uses u32 to allow bounds checking >= 65,536).</param>
	/// <returns>A modifiable reference (Byte&) to Data[address].</returns>
	Byte& operator[](u32 address) {
		return Data[address];
	}

	/// <summary>
	/// Loads a binary ROM image (such as a 32 KB wozmon.bin) into memory starting at 'startAddress'.
	/// </summary>
	/// <param name="filePath">Full path to the .bin file on disk.</param>
	/// <param name="startAddress">Starting 16-bit load address (e.g., 0x8000 for a 32 KB EEPROM).</param>
	/// <returns>True if the file opened and loaded successfully; false otherwise.</returns>
	bool LoadROM(const char* filePath, Word startAddress) {
		std::ifstream file(filePath, std::ios::binary | std::ios::ate);
		if (!file.is_open()) {
			printf("ERROR: Could not open ROM file: %s\n", filePath);
			return false;
		}

		std::streamsize size = file.tellg();
		file.seekg(0, std::ios::beg);

		if (startAddress + size > MAX_MEM) {
			printf("ERROR: ROM file (%lld bytes) exceeds 64 KB memory space at $%04X\n",
				static_cast<long long>(size), startAddress);
			return false;
		}

		file.read(reinterpret_cast<char*>(&Data[startAddress]), size);
		return true;
	}

	/// <summary>
	/// Bus Read: intercepts memory-mapped I/O addresses ($5000-$5003) before falling back to RAM/ROM.
	/// </summary>
	Byte Read(Word address) {
		if (address == ACIA_STATUS) {
			Byte status = 0x10;
			if (_kbhit()) 
				status |= 0x08;
			return status;
		}
		if (address == ACIA_DATA) {
			if (_kbhit()) {
				int ch = _getch();

				// Handle Windows extended keys (arrows, Delete, etc. send 0x00 or 0xE0 first)
				if (ch == 0 || ch == 0xE0) {
					int ext = _getch(); // Consume the second scan-code byte
					if (ext == 0x53)   // Delete key -> treat as Backspace (0x08)
						return 0x08;
					return 0x00;        // Ignore arrow keys so they don't print garbage
				}

				// Convert DEL (0x7F) to Backspace (0x08)
				if (ch == 0x7F) ch = 0x08;

				// Convert lowercase letters to uppercase for WozMon
				if (ch >= 'a' && ch <= 'z') 
					ch -= 32;

				return (Byte)ch;
			}
			return 0x00;
		}
		return Data[address];
	}

	/// <summary>
	/// Bus Write: intercepts memory-mapped I/O ($5000) to print characters to the Windows console,
	/// and protects ROM ($8000-$FFFF) from accidental writes.
	/// </summary>
	void Write(Word address, Byte value) {
		if (address == ACIA_DATA) {
			char ch = (char)(value & 0x7F);
			if (ch == '\r') {
				putchar('\r');
				putchar('\n');
			}
			else if (ch == 0x08) {
				putchar('\b');
				putchar(' ');
				putchar('\b');
			}
			else 
				putchar(ch);
			fflush(stdout);
			return;
		}
		if (address >= ACIA_STATUS && address <= ACIA_CTRL) {
			// Store ACIA control/command configuration bytes in RAM for inspection
			Data[address] = value;
			return;
		}
		if (address >= 0x8000) {
			// Ignore writes to ROM address space ($8000-$FFFF) just like a real AT28C256 EEPROM
			return;
		}
		Data[address] = value;
	}
};

/// <summary>
/// Emulates the MOS Technology 6502 microprocessor registers, status flags, and instruction execution.
/// </summary>
struct CPU {
	Word PC;       // Program Counter: holds the 16-bit address of the next instruction byte to fetch
	Byte SP;       // Stack Pointer: 8-bit offset into hardware stack Page 1 ($0100 + SP)
	Byte A, X, Y;  // 8-bit Accumulator (A) and Index Registers (X, Y)

	// Processor Status (P) register flags, packed into 1-bit bit-fields (0 = clear, 1 = set)
	Byte C : 1;    // Carry Flag: set on unsigned overflow/underflow
	Byte Z : 1;    // Zero Flag: set when an operation result equals 0x00
	Byte I : 1;    // Interrupt Disable: prevents maskable IRQ interrupts when set
	Byte D : 1;    // Decimal Mode: switches ADC/SBC to Binary-Coded Decimal (BCD) arithmetic when set
	Byte B : 1;    // Break Command: set when a software BRK instruction triggers an interrupt
	Byte V : 1;    // Overflow Flag: set on signed arithmetic overflow
	Byte N : 1;    // Negative Flag: mirrors bit 7 (sign bit) of the result

	// =========================================================================
	// Supported 6502 Instruction Opcodes (Existing + All WozMon Opcodes)
	// =========================================================================

	// --- Load & Store ---
	static constexpr Byte INS_LDA_IM = 0xA9; // LDA Immediate: load literal byte into A (2 bytes, 2 cycles)
	static constexpr Byte INS_LDA_ZP = 0xA5; // LDA Zero Page: load byte from $00xx into A (2 bytes, 3 cycles)
	static constexpr Byte INS_LDA_ZPX = 0xB5; // LDA Zero Page,X: load byte from $(00xx + X) & $FF into A (2 bytes, 4 cycles)
	static constexpr Byte INS_LDA_ABS = 0xAD; // LDA Absolute: load byte from $xxxx into A (3 bytes, 4 cycles)
	static constexpr Byte INS_LDA_ABSY = 0xB9; // LDA Absolute,Y: load byte from ($xxxx + Y) into A (3 bytes, 4+ cycles)
	static constexpr Byte INS_LDA_INDX = 0xA1; // LDA (Indirect,X): load byte from pointer at $(00xx + X) into A (2 bytes, 6 cycles)
	static constexpr Byte INS_LDA_INDY = 0xB1; // LDA (Indirect),Y: load byte from (pointer at $00xx) + Y into A (2 bytes, 5+ cycles)
	static constexpr Byte INS_STX_ZP = 0x86; // STX Zero Page: store X into $00xx (2 bytes, 3 cycles)
	static constexpr Byte INS_LDX_IM = 0xA2; // LDX Immediate: load literal byte into X (2 bytes, 2 cycles)
	static constexpr Byte INS_LDY_IM = 0xA0; // LDY Immediate: load literal byte into Y (2 bytes, 2 cycles)

	static constexpr Byte INS_STA_ZP = 0x85; // STA Zero Page: store A into $00xx (2 bytes, 3 cycles)
	static constexpr Byte INS_STA_ABS = 0x8D; // STA Absolute: store A into $xxxx (3 bytes, 4 cycles)
	static constexpr Byte INS_STA_ABSY = 0x99; // STA Absolute,Y: store A into ($xxxx + Y) (3 bytes, 5 cycles)
	static constexpr Byte INS_STA_INDX = 0x81; // STA (Indirect,X): store A into pointer at $(00xx + X) (2 bytes, 6 cycles)
	static constexpr Byte INS_STA_INDY = 0x91; // STA (Indirect),Y: store A into (pointer at $00xx) + Y (2 bytes, 6 cycles)
	static constexpr Byte INS_STA_ZPX = 0x95; // STA Zero Page,X: store A into $(00xx + X) & $FF (2 bytes, 4 cycles)
	static constexpr Byte INS_CMP_ZP = 0xC5; // CMP Zero Page: compare A with byte at $00xx (2 bytes, 3 cycles)
	static constexpr Byte INS_SBC_ZP = 0xE5; // SBC Zero Page: subtract byte at $00xx with borrow from A (2 bytes, 3 cycles)
	static constexpr Byte INS_EOR_IM = 0x49; // EOR Immediate: bitwise XOR A with literal byte (2 bytes, 2 cycles)
	static constexpr Byte INS_DEX = 0xCA; // DEX: decrement X by 1 (1 byte, 2 cycles)
	static constexpr Byte INS_BVC = 0x50; // BVC: branch if Overflow Clear (V == 0) (2 bytes, 2+ cycles)
	static constexpr Byte INS_SBC_IM = 0xE9; // SBC Immediate: subtract literal byte with borrow from A (2 bytes, 2 cycles)

	static constexpr Byte INS_STY_ZP = 0x84; // STY Zero Page: store Y into $00xx (2 bytes, 3 cycles)

	// --- Register Transfers ---
	static constexpr Byte INS_TAX = 0xAA; // TAX: transfer A to X (1 byte, 2 cycles)

	// --- Arithmetic & Comparisons ---
	static constexpr Byte INS_ADC_IM = 0x69; // ADC Immediate: add literal byte + Carry to A (2 bytes, 2 cycles)
	static constexpr Byte INS_CMP_IM = 0xC9; // CMP Immediate: compare A with literal byte (2 bytes, 2 cycles)
	static constexpr Byte INS_CPY_IM = 0xC0; // CPY Immediate: compare Y with literal byte (2 bytes, 2 cycles)

	// --- Increments & Decrements ---
	static constexpr Byte INS_INC_ZP = 0xE6; // INC Zero Page: increment byte at $00xx by 1 (2 bytes, 5 cycles)
	static constexpr Byte INS_INY = 0xC8; // INY: increment Y by 1 (1 byte, 2 cycles)
	static constexpr Byte INS_DEY = 0x88; // DEY: decrement Y by 1 (1 byte, 2 cycles)

	// --- Logical & Bitwise ---
	static constexpr Byte INS_AND_IM = 0x29; // AND Immediate: bitwise AND A with literal byte (2 bytes, 2 cycles)
	static constexpr Byte INS_ORA_IM = 0x09; // ORA Immediate: bitwise OR A with literal byte (2 bytes, 2 cycles)
	static constexpr Byte INS_BIT_ABS = 0x2C; // BIT Absolute: test bits in memory at $xxxx with A (3 bytes, 4 cycles)

	// --- Shifts & Rotates ---
	static constexpr Byte INS_ASL_A = 0x0A; // ASL Accumulator: arithmetic shift left A by 1 bit (1 byte, 2 cycles)
	static constexpr Byte INS_LSR_A = 0x4A; // LSR Accumulator: logical shift right A by 1 bit (1 byte, 2 cycles)
	static constexpr Byte INS_ROL_A = 0x2A; // ROL Accumulator: rotate left A through Carry by 1 bit (1 byte, 2 cycles)
	static constexpr Byte INS_ROL_ZP = 0x26; // ROL Zero Page: rotate byte at $00xx left through Carry (2 bytes, 5 cycles)

	// --- Jumps & Subroutines ---
	static constexpr Byte INS_JMP_ABS = 0x4C; // JMP Absolute: jump to 16-bit target address (3 bytes, 3 cycles)
	static constexpr Byte INS_JMP_IND = 0x6C; // JMP Indirect: jump to 16-bit address stored at $xxxx (3 bytes, 5 cycles)
	static constexpr Byte INS_JSR = 0x20; // JSR Absolute: push return address - 1 to stack and jump (3 bytes, 6 cycles)
	static constexpr Byte INS_RTS = 0x60; // RTS: pull return address from stack and resume at address + 1 (1 byte, 6 cycles)

	// --- Branches (Relative) ---
	static constexpr Byte INS_BCC = 0x90; // BCC: branch if Carry Clear (C == 0) (2 bytes, 2+ cycles)
	static constexpr Byte INS_BCS = 0xB0; // BCS: branch if Carry Set (C == 1) (2 bytes, 2+ cycles)
	static constexpr Byte INS_BEQ = 0xF0; // BEQ: branch if Equal / Zero Set (Z == 1) (2 bytes, 2+ cycles)
	static constexpr Byte INS_BMI = 0x30; // BMI: branch if Minus / Negative Set (N == 1) (2 bytes, 2+ cycles)
	static constexpr Byte INS_BNE = 0xD0; // BNE: branch if Not Equal / Zero Clear (Z == 0) (2 bytes, 2+ cycles)
	static constexpr Byte INS_BPL = 0x10; // BPL: branch if Plus / Negative Clear (N == 0) (2 bytes, 2+ cycles)

	// --- Status Flag Clear ---
	static constexpr Byte INS_CLD = 0xD8; // CLD: clear Decimal Mode flag (D = 0) (1 byte, 2 cycles)
	static constexpr Byte INS_CLI = 0x58; // CLI: clear Interrupt Disable flag (I = 0) (1 byte, 2 cycles)

	// --- System / No-Op ---
	static constexpr Byte INS_NOP = 0xEA; // NOP: no operation (1 byte, 2 cycles)

	// --- 65C02 Extensions (Used by Ben Eater's WozMon) ---
	static constexpr Byte INS_DEC_A = 0x3A; // DEC Accumulator (65C02): decrement A by 1 (1 byte, 2 cycles)
	static constexpr Byte INS_INC_A = 0x1A; // INC Accumulator (65C02): increment A by 1 (1 byte, 2 cycles)
	static constexpr Byte INS_BRA = 0x80; // BRA (65C02): branch always unconditionally (2 bytes, 3+ cycles)
	static constexpr Byte INS_PHX = 0xDA; // PHX (65C02): push X onto stack (1 byte, 3 cycles)
	static constexpr Byte INS_PLX = 0xFA; // PLX (65C02): pull X from stack (1 byte, 4 cycles)
	static constexpr Byte INS_PHY = 0x5A; // PHY (65C02): push Y onto stack (1 byte, 3 cycles)
	static constexpr Byte INS_PLY = 0x7A; // PLY (65C02): pull Y from stack (1 byte, 4 cycles)
	static constexpr Byte INS_STZ_ZP = 0x64; // STZ Zero Page (65C02): store zero into $00xx (2 bytes, 3 cycles)
	static constexpr Byte INS_STZ_ABS = 0x9C; // STZ Absolute (65C02): store zero into $xxxx (3 bytes, 4 cycles)
	static constexpr Byte INS_CPY_ZP = 0xC4; // CPY Zero Page: compare Y with byte at $00xx (2 bytes, 3 cycles)
	static constexpr Byte INS_BIT_ZP = 0x24; // BIT Zero Page: test bits in byte at $00xx with A (2 bytes, 3 cycles)
	static constexpr Byte INS_TXA = 0x8A; // TXA: transfer X to A (1 byte, 2 cycles)
	static constexpr Byte INS_INX = 0xE8; // INX: increment X by 1 (1 byte, 2 cycles)

	// --- Stack Operations ---
	static constexpr Byte INS_PHA = 0x48; // PHA: push A onto stack (1 byte, 3 cycles)
	static constexpr Byte INS_PLA = 0x68; // PLA: pull A from stack (1 byte, 4 cycles)

	/// <summary>
	/// Resets the CPU to its initial power-on state and initializes memory.
	/// Note: Call mem.Initialize() and mem.LoadROM() BEFORE calling cpu.Reset(mem).
	/// Reference: https://c64-wiki.com
	/// - Reset vector is located at $FFFC/$FFFD.
	/// - Hardware stack resides in Page 1 ($0100-$01FF).
	/// </summary>
	/// <param name="mem">Reference to the 64 KB memory space to initialize.</param>
	void Reset(Mem& mem) {
		// Read the 16-bit little-endian Reset Vector stored at $FFFC (low) and $FFFD (high)
		PC = mem.Read(0xFFFC) | (mem.Read(0xFFFD) << 8);
		SP = 0xFD;                      // Authentic 6502 post-reset Stack Pointer ($01FD)
		C = Z = D = B = V = N = 0;      // Clear arithmetic/status flags
		I = 1;                          // Interrupts disabled on reset until CLI executes
		A = X = Y = 0;                  // Clear registers
	}

	// =========================================================================
	// Memory & Stack Helper Functions
	// =========================================================================

// =========================================================================
// Memory & Stack Helper Functions
// =========================================================================

/// <summary>
/// Fetches the next 8-bit byte from the instruction stream at PC, advances PC by 1, and consumes 1 cycle.
/// Used during Cycle 1 of every instruction to fetch the opcode, as well as subsequent cycles to read
/// inline immediate operands or 8-bit address offsets.
/// </summary>
/// <param name="cycles">Remaining clock cycles (decremented by 1).</param>
/// <param name="mem">Reference to the 64 KB system memory space ($0000-$FFFF).</param>
/// <returns>The 8-bit Byte fetched via mem.Read(PC).</returns>
	Byte FetchByte(s32& cycles, Mem& mem) {
		Byte data = mem.Read(PC);
		PC++;
		cycles--;
		return data;
	}

	/// <summary>
	/// Fetches a 16-bit little-endian Word from the instruction stream at PC, advances PC by 2, and consumes 2 cycles.
	/// Reads the low byte at PC first and the high byte at (PC + 1) second, shifting the high byte left by 8
	/// bits to assemble the full 16-bit operand or target address.
	/// </summary>
	/// <param name="cycles">Remaining clock cycles (decremented by 2).</param>
	/// <param name="mem">Reference to the 64 KB system memory space ($0000-$FFFF).</param>
	/// <returns>The assembled 16-bit Word read from the instruction stream.</returns>
	Word FetchWord(s32& cycles, Mem& mem) {
		Word data = mem.Read(PC);
		PC++;
		data |= (mem.Read(PC) << 8);
		PC++;
		cycles -= 2;
		return data;
	}

	/// <summary>
	/// Reads a single 8-bit byte from any 16-bit memory address ($0000-$FFFF) and consumes 1 cycle.
	/// Routes through mem.Read() so memory-mapped I/O addresses (such as the $5000-$5003 ACIA) are intercepted.
	/// Does NOT modify the Program Counter (PC).
	/// </summary>
	/// <param name="cycles">Remaining clock cycles (decremented by 1).</param>
	/// <param name="address">The 16-bit target memory address to read from.</param>
	/// <param name="mem">Reference to the 64 KB system memory space ($0000-$FFFF).</param>
	/// <returns>The 8-bit Byte returned by mem.Read(address).</returns>
	Byte ReadByte(s32& cycles, Word address, Mem& mem) {
		Byte data = mem.Read(address);
		cycles--;
		return data;
	}

	/// <summary>
	/// Reads a 16-bit little-endian Word from any memory address ($0000-$FFFF) and consumes 2 cycles.
	/// Reads the low byte at 'address' first and the high byte at 'address + 1' second without modifying PC.
	/// </summary>
	/// <param name="cycles">Remaining clock cycles (decremented by 2).</param>
	/// <param name="address">The starting 16-bit memory address of the little-endian Word.</param>
	/// <param name="mem">Reference to the 64 KB system memory space ($0000-$FFFF).</param>
	/// <returns>The assembled 16-bit Word stored at address and address + 1.</returns>
	Word ReadWord(s32& cycles, Word address, Mem& mem) {
		Byte lowByte = ReadByte(cycles, address, mem);
		Byte highByte = ReadByte(cycles, address + 1, mem);
		return lowByte | (highByte << 8);
	}

	/// <summary>
	/// Writes a single 8-bit byte to any 16-bit memory address ($0000-$FFFF) and consumes 1 cycle.
	/// Routes through mem.Write() so writes to memory-mapped I/O ($5000) print to the console and ROM ($8000-$FFFF) is protected.
	/// Does not modify the Program Counter (PC).
	/// </summary>
	/// <param name="value">The 8-bit Byte to write into memory.</param>
	/// <param name="cycles">Remaining clock cycles (decremented by 1).</param>
	/// <param name="address">The 16-bit target memory address.</param>
	/// <param name="mem">Reference to the 64 KB system memory space ($0000-$FFFF).</param>
	void WriteByte(Byte value, s32& cycles, Word address, Mem& mem) {
		mem.Write(address, value);
		cycles--;
	}

	/// <summary>
	/// Pushes a single 8-bit byte onto the hardware stack at ($0100 + SP), decrements SP by 1, and consumes 1 cycle.
	/// Because the 6502 stack grows downward from $01FF toward $0100, the byte is written at the current SP
	/// slot before decrementing SP to point to the next available empty slot.
	/// </summary>
	/// <param name="value">The 8-bit Byte to push onto the stack.</param>
	/// <param name="cycles">Remaining clock cycles (decremented by 1).</param>
	/// <param name="mem">Reference to the 64 KB system memory space ($0000-$FFFF).</param>
	void PushByteToStack(Byte value, s32& cycles, Mem& mem) {
		mem.Write(0x0100 + SP, value);
		SP--;
		cycles--;
	}

	/// <summary>
	/// Pushes a 16-bit Word onto the hardware stack ($0100 + SP), decrements SP by 2, and consumes 2 cycles.
	/// Pushes the high byte first (at SP) and the low byte second (at SP - 1) so the 16-bit value sits in
	/// memory in standard little-endian order for PopWordFromStack or RTS.
	/// </summary>
	/// <param name="value">The 16-bit Word (such as a return address) to push onto the stack.</param>
	/// <param name="cycles">Remaining clock cycles (decremented by 2).</param>
	/// <param name="mem">Reference to the 64 KB system memory space ($0000-$FFFF).</param>
	void PushWordToStack(Word value, s32& cycles, Mem& mem) {
		PushByteToStack((value >> 8) & 0xFF, cycles, mem);
		PushByteToStack(value & 0xFF, cycles, mem);
	}

	/// <summary>
	/// Increments the Stack Pointer (SP) by 1, pulls a single byte from the hardware stack ($0100 + SP),
	/// and consumes 1 cycle.
	/// Because SP always points to the next available empty slot on the 6502 stack, SP must be incremented
	/// before reading the top value on the stack.
	/// </summary>
	/// <param name="cycles">Remaining clock cycles (decremented by 1).</param>
	/// <param name="mem">Reference to the 64 KB system memory space ($0000-$FFFF).</param>
	/// <returns>The 8-bit Byte pulled from the top of the stack.</returns>
	Byte PopByteFromStack(s32& cycles, Mem& mem) {
		SP++;
		Byte value = mem.Read(0x0100 + SP);
		cycles--;
		return value;
	}

	/// <summary>
	/// Pulls a 16-bit little-endian Word from the hardware stack ($0100 + SP), increments SP by 2, and consumes 2 cycles.
	/// Reads the low byte first (at SP + 1) and the high byte second (at SP + 2), matching the reverse order
	/// of PushWordToStack.
	/// </summary>
	/// <param name="cycles">Remaining clock cycles (decremented by 2).</param>
	/// <param name="mem">Reference to the 64 KB system memory space ($0000-$FFFF).</param>
	/// <returns>The reconstructed 16-bit Word pulled from the stack.</returns>
	Word PopWordFromStack(s32& cycles, Mem& mem) {
		Byte lowByte = PopByteFromStack(cycles, mem);
		Byte highByte = PopByteFromStack(cycles, mem);
		return lowByte | (highByte << 8);
	}

	/// <summary>
	/// Updates the Zero (Z) and Negative (N) processor status flags based on an 8-bit result.
	/// Sets Z to 1 if the value is 0x00 (otherwise 0), and sets N to match bit 7 (0x80, the two's
	/// complement sign bit) of the value.
	/// </summary>
	/// <param name="regValue">The 8-bit register or operation result to evaluate.</param>
	void SetZeroAndNegativeFlags(Byte regValue) {
		Z = (regValue == 0);
		N = (regValue & 0b10000000) > 0;
	}

	/// <summary>
	/// Executes a relative branch instruction (BCC, BCS, BEQ, BMI, BNE, or BPL) and consumes 1 to 3 cycles.
	/// Fetches a signed 8-bit offset (-128 to +127) relative to the PC of the next instruction. If the
	/// branch condition is true, adds the offset to PC and deducts 1 extra cycle—plus 1 additional cycle
	/// if the branch crosses a 256-byte memory page boundary.
	/// </summary>
	/// <param name="condition">Boolean flag condition determining whether the branch is taken.</param>
	/// <param name="cycles">Remaining clock cycles (decremented by 1 if not taken, 2 if taken, or 3 if page crossed).</param>
	/// <param name="mem">Reference to the 64 KB system memory space ($0000-$FFFF).</param>
	void ExecuteBranch(bool condition, s32& cycles, Mem& mem) {
		// Signed 8-bit offset (-128 to +127) relative to the PC after fetching the branch operand
		signed char offset = (signed char)FetchByte(cycles, mem);
		if (condition) {
			Word oldPC = PC;
			PC += offset;
			cycles--; // +1 cycle when branch is taken

			// +1 additional cycle if branching across a 256-byte page boundary
			if ((oldPC & 0xFF00) != (PC & 0xFF00))
				cycles--;
		}
	}

	/// <summary>
	/// Resolves a Zero Page Pre-Indexed Indirect address—written as ($zp,X)—and consumes 4 cycles.
	/// Fetches an 8-bit Zero Page base address from the instruction stream, adds the X register (wrapping
	/// within Zero Page $00-$FF), and reads the 16-bit little-endian target address stored at that pointer.
	/// </summary>
	/// <param name="cycles">Remaining clock cycles (decremented by 4: 1 to fetch base, 1 to add X, and 2 to read the 16-bit pointer).</param>
	/// <param name="mem">Reference to the 64 KB system memory space ($0000-$FFFF).</param>
	/// <returns>The final 16-bit effective target address stored at $(zpBase + X) &amp; $FF.</returns>
	Word GetAddrIndirectX(s32& cycles, Mem& mem) {
		Byte zpBase = FetchByte(cycles, mem);
		Byte zpPtr = zpBase + X; // Wraps within Zero Page ($00-$FF)
		cycles--;                // 1 cycle to add X
		Byte lowByte = ReadByte(cycles, zpPtr, mem);
		Byte highByte = ReadByte(cycles, (Byte)(zpPtr + 1), mem);
		return lowByte | (highByte << 8);
	}

	/// <summary>
	/// Resolves a Zero Page Post-Indexed Indirect address—written as ($zp),Y—and consumes 3 to 4 cycles.
	/// Fetches an 8-bit Zero Page pointer from the instruction stream, reads the 16-bit little-endian base
	/// address stored at $00zp/$00(zp+1) (wrapping within Zero Page), and adds the Y register to get the
	/// final 16-bit effective address.
	/// </summary>
	/// <param name="cycles">Remaining clock cycles (decremented by 3, or 4 if a page boundary is crossed).</param>
	/// <param name="mem">Reference to the 64 KB system memory space ($0000-$FFFF).</param>
	/// <param name="checkPageCross">If true (used by read instructions like LDA), deducts 1 extra cycle when adding Y crosses a 256-byte page boundary.</param>
	/// <returns>The final 16-bit effective target address (baseAddress + Y).</returns>
	Word GetAddrIndirectY(s32& cycles, Mem& mem, bool checkPageCross) {
		Byte zpPtr = FetchByte(cycles, mem);
		Byte lowByte = ReadByte(cycles, zpPtr, mem);
		Byte highByte = ReadByte(cycles, (Byte)(zpPtr + 1), mem);
		Word baseAddr = lowByte | (highByte << 8);
		Word effectiveAddr = baseAddr + Y;

		// Read instructions (like LDA) add 1 cycle if crossing a page boundary; STA always takes the cycle
		if (checkPageCross && ((baseAddr & 0xFF00) != (effectiveAddr & 0xFF00)))
			cycles--;

		return effectiveAddr;
	}

	/// <summary>
	/// Runs the 6502 fetch-decode-execute cycle loop until the requested clock cycle budget is exhausted.
	/// Note: Because instructions are executed atomically, a multi-cycle instruction may run slightly past
	/// 0 cycles (leaving 'cycles' negative), which is why 'cycles' uses a signed 32-bit integer (s32).
	/// </summary>
	/// <param name="cycles">The minimum number of clock cycles to execute.</param>
	/// <param name="mem">Reference to the 64 KB system memory space ($0000-$FFFF).</param>
	void Execute(s32 cycles, Mem& mem) {
		while (cycles > 0) {
			// Cycle 1 of every instruction: fetch the opcode at PC and advance PC
			Byte instruction = FetchByte(cycles, mem);

			switch (instruction) {
				// =================================================================
				// LOAD & STORE INSTRUCTIONS
				// =================================================================
			case INS_LDA_IM: {
				// LDA Immediate ($A9) - 2 bytes, 2 cycles
				// Cycle 1: Fetch opcode (0xA9) at PC and increment PC.
				// Cycle 2: Fetch literal operand byte at PC, load into A, and increment PC.
				// Flags:   Update Z and N.
				A = FetchByte(cycles, mem);
				SetZeroAndNegativeFlags(A);
				break;
			}
			case INS_LDA_ZP: {
				// LDA Zero Page ($A5) - 2 bytes, 3 cycles
				// Cycle 1: Fetch opcode (0xA5) at PC and increment PC.
				// Cycle 2: Fetch 8-bit Zero Page address ($00-$FF) at PC and increment PC.
				// Cycle 3: Read byte stored at $00xx into A.
				// Flags:   Update Z and N.
				Byte zeroPageAddress = FetchByte(cycles, mem);
				A = ReadByte(cycles, zeroPageAddress, mem);
				SetZeroAndNegativeFlags(A);
				break;
			}
			case INS_LDA_ZPX: {
				// LDA Zero Page,X ($B5) - 2 bytes, 4 cycles
				// Cycle 1: Fetch opcode (0xB5) at PC and increment PC.
				// Cycle 2: Fetch 8-bit Zero Page base address at PC and increment PC.
				// Cycle 3: Add X to base address (wraps within $00-$FF) and spend 1 internal cycle.
				// Cycle 4: Read byte stored at $(00xx + X) & $FF into A.
				// Flags:   Update Z and N.
				Byte zeroPageAddress = FetchByte(cycles, mem);
				zeroPageAddress += X;
				cycles--;
				A = ReadByte(cycles, zeroPageAddress, mem);
				SetZeroAndNegativeFlags(A);
				break;
			}
			case INS_LDA_ABS: {
				// LDA Absolute ($AD) - 3 bytes, 4 cycles
				// Cycle 1:   Fetch opcode (0xAD) at PC and increment PC.
				// Cycle 2-3: Fetch 16-bit target address at PC and increment PC by 2.
				// Cycle 4:   Read byte at target address into A.
				// Flags:     Update Z and N.
				Word absAddress = FetchWord(cycles, mem);
				A = ReadByte(cycles, absAddress, mem);
				SetZeroAndNegativeFlags(A);
				break;
			}
			case INS_LDA_ABSY: {
				// LDA Absolute,Y ($B9) - 3 bytes, 4 cycles (+1 if page crossed)
				// Cycle 1:   Fetch opcode (0xB9) at PC and increment PC.
				// Cycle 2-3: Fetch 16-bit base address at PC and increment PC by 2.
				// Cycle 4:   Add Y to base address and read byte into A (+1 cycle if page crossed).
				// Flags:     Update Z and N.
				Word baseAddress = FetchWord(cycles, mem);
				Word effectiveAddr = baseAddress + Y;
				if ((baseAddress & 0xFF00) != (effectiveAddr & 0xFF00)) {
					cycles--; // +1 cycle if crossing a 256-byte page boundary
				}
				A = ReadByte(cycles, effectiveAddr, mem);
				SetZeroAndNegativeFlags(A);
				break;
			}
			case INS_LDA_INDX: {
				// LDA (Indirect,X) ($A1) - 2 bytes, 6 cycles
				// Cycle 1:   Fetch opcode (0xA1) at PC and increment PC.
				// Cycle 2:   Fetch Zero Page base address.
				// Cycle 3:   Add X to Zero Page base address (wraps at $FF).
				// Cycle 4-5: Read 16-bit target address from $(zp + X).
				// Cycle 6:   Read byte at target address into A.
				// Flags:     Update Z and N.
				Word effectiveAddr = GetAddrIndirectX(cycles, mem);
				A = ReadByte(cycles, effectiveAddr, mem);
				SetZeroAndNegativeFlags(A);
				break;
			}
			case INS_LDA_INDY: {
				// LDA (Indirect),Y ($B1) - 2 bytes, 5 cycles (+1 if page crossed)
				// Cycle 1:   Fetch opcode (0xB1) at PC and increment PC.
				// Cycle 2:   Fetch Zero Page pointer address.
				// Cycle 3-4: Read 16-bit base address from $00xx and add Y.
				// Cycle 5:   Read byte at (base + Y) into A (+1 cycle if page crossed).
				// Flags:     Update Z and N.
				Word effectiveAddr = GetAddrIndirectY(cycles, mem, true);
				A = ReadByte(cycles, effectiveAddr, mem);
				SetZeroAndNegativeFlags(A);
				break;
			}
			case INS_LDY_IM: {
				// LDY Immediate ($A0) - 2 bytes, 2 cycles
				// Cycle 1: Fetch opcode (0xA0) at PC and increment PC.
				// Cycle 2: Fetch literal operand byte into Y and increment PC.
				// Flags:   Update Z and N.
				Y = FetchByte(cycles, mem);
				SetZeroAndNegativeFlags(Y);
				break;
			}
			case INS_STA_ZP: {
				// STA Zero Page ($85) - 2 bytes, 3 cycles
				// Cycle 1: Fetch opcode (0x85) at PC and increment PC.
				// Cycle 2: Fetch 8-bit Zero Page address at PC and increment PC.
				// Cycle 3: Write A into $00xx.
				// Flags:   None affected.
				Byte zeroPageAddress = FetchByte(cycles, mem);
				WriteByte(A, cycles, zeroPageAddress, mem);
				break;
			}
			case INS_STA_ABS: {
				// STA Absolute ($8D) - 3 bytes, 4 cycles
				// Cycle 1:   Fetch opcode (0x8D) at PC and increment PC.
				// Cycle 2-3: Fetch 16-bit target address at PC and increment PC by 2.
				// Cycle 4:   Write A into target address.
				// Flags:     None affected.
				Word absAddress = FetchWord(cycles, mem);
				WriteByte(A, cycles, absAddress, mem);
				break;
			}
			case INS_STA_ABSY: {
				// STA Absolute,Y ($99) - 3 bytes, 5 cycles
				// Cycle 1:   Fetch opcode (0x99) at PC and increment PC.
				// Cycle 2-3: Fetch 16-bit base address at PC and increment PC by 2.
				// Cycle 4:   Add Y to base address and spend 1 internal cycle.
				// Cycle 5:   Write A into (baseAddress + Y).
				// Flags:     None affected.
				Word baseAddress = FetchWord(cycles, mem);
				Word effectiveAddr = baseAddress + Y;
				cycles--;
				WriteByte(A, cycles, effectiveAddr, mem);
				break;
			}

			case INS_STA_INDX: {
				// STA (Indirect,X) ($81) - 2 bytes, 6 cycles
				// Cycle 1:   Fetch opcode (0x81) at PC and increment PC.
				// Cycle 2-5: Resolve 16-bit pointer at $(zp + X).
				// Cycle 6:   Write A into target address.
				// Flags:     None affected.
				Word effectiveAddr = GetAddrIndirectX(cycles, mem);
				WriteByte(A, cycles, effectiveAddr, mem);
				break;
			}
			case INS_STA_INDY: {
				// STA (Indirect),Y ($91) - 2 bytes, 6 cycles
				// Cycle 1:   Fetch opcode (0x91) at PC and increment PC.
				// Cycle 2-5: Read 16-bit base address at $00xx and add Y (1 internal cycle).
				// Cycle 6:   Write A into (base + Y).
				// Flags:     None affected.
				Word effectiveAddr = GetAddrIndirectY(cycles, mem, false);
				cycles--; // STA (Indirect),Y always spends 1 internal cycle for indexing
				WriteByte(A, cycles, effectiveAddr, mem);
				break;
			}
			case INS_STY_ZP: {
				// STY Zero Page ($84) - 2 bytes, 3 cycles
				// Cycle 1: Fetch opcode (0x84) at PC and increment PC.
				// Cycle 2: Fetch 8-bit Zero Page address at PC and increment PC.
				// Cycle 3: Write Y into $00xx.
				// Flags:   None affected.
				Byte zeroPageAddress = FetchByte(cycles, mem);
				WriteByte(Y, cycles, zeroPageAddress, mem);
				break;
			}
			// =================================================================
			// REGISTER TRANSFERS
			// =================================================================
			case INS_TAX: {
				// TAX ($AA) - 1 byte, 2 cycles
				// Cycle 1: Fetch opcode (0xAA) at PC and increment PC.
				// Cycle 2: Copy A into X and spend 1 internal cycle.
				// Flags:   Update Z and N.
				X = A;
				cycles--;
				SetZeroAndNegativeFlags(X);
				break;
			}
			// =================================================================
			// ARITHMETIC & COMPARISONS
			// =================================================================
			case INS_ADC_IM: {
				// ADC Immediate ($69) - 2 bytes, 2 cycles (Binary mode)
				// Cycle 1: Fetch opcode (0x69) at PC and increment PC.
				// Cycle 2: Fetch operand, compute A + operand + C, store in A.
				// Flags:   Update C (carry out > 0xFF), Z, V (signed overflow), and N.
				Byte operand = FetchByte(cycles, mem);
				Word sum = (Word)A + (Word)operand + (Word)C;
				C = (sum > 0xFF);
				// Signed overflow occurs if A and operand have the same sign, but result has a different sign
				V = (~(A ^ operand) & (A ^ sum) & 0x80) > 0;
				A = (Byte)(sum & 0xFF);
				SetZeroAndNegativeFlags(A);
				break;
			}
			case INS_CMP_IM: {
				// CMP Immediate ($C9) - 2 bytes, 2 cycles
				// Cycle 1: Fetch opcode (0xC9) at PC and increment PC.
				// Cycle 2: Fetch operand and compute (A - operand) without modifying A.
				// Flags:   C = (A >= operand), Z = (A == operand), N = bit 7 of (A - operand).
				Byte operand = FetchByte(cycles, mem);
				Byte diff = A - operand;
				C = (A >= operand);
				SetZeroAndNegativeFlags(diff);
				break;
			}
			case INS_CPY_IM: {
				// CPY Immediate ($C0) - 2 bytes, 2 cycles
				// Cycle 1: Fetch opcode (0xC0) at PC and increment PC.
				// Cycle 2: Fetch operand and compute (Y - operand) without modifying Y.
				// Flags:   C = (Y >= operand), Z = (Y == operand), N = bit 7 of (Y - operand).
				Byte operand = FetchByte(cycles, mem);
				Byte diff = Y - operand;
				C = (Y >= operand);
				SetZeroAndNegativeFlags(diff);
				break;
			}
			// =================================================================
			// INCREMENTS & DECREMENTS
			// =================================================================
			case INS_INC_ZP: {
				// INC Zero Page ($E6) - 2 bytes, 5 cycles
				// Cycle 1: Fetch opcode (0xE6) at PC and increment PC.
				// Cycle 2: Fetch 8-bit Zero Page address at PC and increment PC.
				// Cycle 3: Read current value at $00xx.
				// Cycle 4: Increment value by 1 (1 internal cycle).
				// Cycle 5: Write incremented value back to $00xx.
				// Flags:   Update Z and N.
				Byte zeroPageAddress = FetchByte(cycles, mem);
				Byte value = ReadByte(cycles, zeroPageAddress, mem);
				value++;
				cycles--;
				WriteByte(value, cycles, zeroPageAddress, mem);
				SetZeroAndNegativeFlags(value);
				break;
			}
			case INS_INY: {
				// INY ($C8) - 1 byte, 2 cycles
				// Cycle 1: Fetch opcode (0xC8) at PC and increment PC.
				// Cycle 2: Increment Y by 1 (wraps $FF -> $00) and spend 1 internal cycle.
				// Flags:   Update Z and N.
				Y++;
				cycles--;
				SetZeroAndNegativeFlags(Y);
				break;
			}
			case INS_DEY: {
				// DEY ($88) - 1 byte, 2 cycles
				// Cycle 1: Fetch opcode (0x88) at PC and increment PC.
				// Cycle 2: Decrement Y by 1 (wraps $00 -> $FF) and spend 1 internal cycle.
				// Flags:   Update Z and N.
				Y--;
				cycles--;
				SetZeroAndNegativeFlags(Y);
				break;
			}
			// =================================================================
			// LOGICAL & BITWISE
			// =================================================================
			case INS_AND_IM: {
				// AND Immediate ($29) - 2 bytes, 2 cycles
				// Cycle 1: Fetch opcode (0x29) at PC and increment PC.
				// Cycle 2: Fetch operand and perform bitwise A = A & operand.
				// Flags:   Update Z and N.
				A &= FetchByte(cycles, mem);
				SetZeroAndNegativeFlags(A);
				break;
			}
			case INS_ORA_IM: {
				// ORA Immediate ($09) - 2 bytes, 2 cycles
				// Cycle 1: Fetch opcode (0x09) at PC and increment PC.
				// Cycle 2: Fetch operand and perform bitwise A = A | operand.
				// Flags:   Update Z and N.
				A |= FetchByte(cycles, mem);
				SetZeroAndNegativeFlags(A);
				break;
			}
			case INS_BIT_ABS: {
				// BIT Absolute ($2C) - 3 bytes, 4 cycles (Used by WozMon to skip 2-byte instructions!)
				// Cycle 1:   Fetch opcode (0x2C) at PC and increment PC.
				// Cycle 2-3: Fetch 16-bit target address at PC and increment PC by 2.
				// Cycle 4:   Read byte at target address and test bits against A without changing A.
				// Flags:     Z = ((A & value) == 0), N = bit 7 of value, V = bit 6 of value.
				Word absAddress = FetchWord(cycles, mem);
				Byte value = ReadByte(cycles, absAddress, mem);
				Z = ((A & value) == 0);
				N = (value & 0b10000000) > 0;
				V = (value & 0b01000000) > 0;
				break;
			}
			// =================================================================
			// SHIFTS & ROTATES
			// =================================================================
			case INS_ASL_A: {
				// ASL Accumulator ($0A) - 1 byte, 2 cycles
				// Cycle 1: Fetch opcode (0x0A) at PC and increment PC.
				// Cycle 2: Shift A left by 1 bit; old bit 7 moves into Carry (C), bit 0 becomes 0.
				// Flags:   Update C, Z, and N.
				C = (A & 0b10000000) > 0;
				A <<= 1;
				cycles--;
				SetZeroAndNegativeFlags(A);
				break;
			}
			case INS_LSR_A: {
				// LSR Accumulator ($4A) - 1 byte, 2 cycles
				// Cycle 1: Fetch opcode (0x4A) at PC and increment PC.
				// Cycle 2: Shift A right by 1 bit; old bit 0 moves into Carry (C), bit 7 becomes 0.
				// Flags:   Update C, Z, and N (N is always 0).
				C = (A & 0b00000001) > 0;
				A >>= 1;
				cycles--;
				SetZeroAndNegativeFlags(A);
				break;
			}
			case INS_ROL_A: {
				// ROL Accumulator ($2A) - 1 byte, 2 cycles
				// Cycle 1: Fetch opcode (0x2A) at PC and increment PC.
				// Cycle 2: Rotate A left by 1 bit; old Carry moves into bit 0, old bit 7 moves into Carry.
				// Flags:   Update C, Z, and N.
				Byte oldCarry = C;
				C = (A & 0b10000000) > 0;
				A = (A << 1) | oldCarry;
				cycles--;
				SetZeroAndNegativeFlags(A);
				break;
			}
			case INS_ROL_ZP: {
				// ROL Zero Page ($26) - 2 bytes, 5 cycles
				// Cycle 1: Fetch opcode (0x26) at PC and increment PC.
				// Cycle 2: Fetch 8-bit Zero Page address ($00-$FF) at PC and increment PC.
				// Cycle 3: Read current byte at $00xx.
				// Cycle 4: Rotate left through Carry (old Carry -> bit 0, old bit 7 -> Carry) (1 internal cycle).
				// Cycle 5: Write rotated byte back to $00xx.
				// Flags:   Update C, Z, and N.
				Byte zeroPageAddress = FetchByte(cycles, mem);
				Byte value = ReadByte(cycles, zeroPageAddress, mem);
				Byte oldCarry = C;
				C = (value & 0b10000000) > 0;
				value = (value << 1) | oldCarry;
				cycles--;
				WriteByte(value, cycles, zeroPageAddress, mem);
				SetZeroAndNegativeFlags(value);
				break;
			}
			// =================================================================
			// JUMPS & SUBROUTINES
			// =================================================================
			case INS_JMP_ABS: {
				// JMP Absolute ($4C) - 3 bytes, 3 cycles
				// Cycle 1:   Fetch opcode (0x4C) at PC and increment PC.
				// Cycle 2-3: Fetch 16-bit target address and load directly into PC.
				// Flags:     None affected.
				PC = FetchWord(cycles, mem);
				break;
			}
			case INS_JMP_IND: {
				// JMP Indirect ($6C) - 3 bytes, 5 cycles
				// Cycle 1:   Fetch opcode (0x6C) at PC and increment PC.
				// Cycle 2-3: Fetch 16-bit pointer address at PC.
				// Cycle 4-5: Read 16-bit destination address stored at pointer (emulates 6502 page-wrap bug).
				// Flags:     None affected.
				Word ptrAddress = FetchWord(cycles, mem);
				// Authentic NMOS 6502 quirk: if pointer low byte is 0xFF, high byte wraps within same page
				if ((ptrAddress & 0x00FF) == 0x00FF) {
					Byte lowByte = ReadByte(cycles, ptrAddress, mem);
					Byte highByte = ReadByte(cycles, ptrAddress & 0xFF00, mem);
					PC = lowByte | (highByte << 8);
				}
				else {
					PC = ReadWord(cycles, ptrAddress, mem);
				}
				break;
			}
			case INS_JSR: {
				// JSR Absolute ($20) - 3 bytes, 6 cycles
				// Cycle 1:   Fetch opcode (0x20) at PC and increment PC.
				// Cycle 2-3: Fetch 16-bit target subroutine address and increment PC by 2.
				// Cycle 4-5: Push return address (PC - 1) onto stack ($0100 + SP) and decrement SP by 2.
				// Cycle 6:   Set PC to target subroutine address and spend 1 internal cycle.
				// Flags:     None affected.
				Word subAddress = FetchWord(cycles, mem);
				PushWordToStack(PC - 1, cycles, mem);
				PC = subAddress;
				cycles--;
				break;
			}
			case INS_RTS: {
				// RTS ($60) - 1 byte, 6 cycles
				// Cycle 1:   Fetch opcode (0x60) at PC and increment PC.
				// Cycle 2:   Spend 1 internal cycle.
				// Cycle 3-4: Pull 16-bit return address from stack ($0100 + SP) and increment SP by 2.
				// Cycle 5-6: Increment pulled address by 1 to point to next instruction after JSR (2 cycles).
				// Flags:     None affected.
				cycles--;
				Word returnAddress = PopWordFromStack(cycles, mem);
				PC = returnAddress + 1;
				cycles -= 2;
				break;
			}
			// =================================================================
			// RELATIVE BRANCHES
			// =================================================================
			case INS_BCC: {
				// BCC ($90) - 2 bytes, 2 cycles (+1 if taken, +2 if page crossed): Branch if Carry Clear (C == 0).
				ExecuteBranch(C == 0, cycles, mem);
				break;
			}
			case INS_BCS: {
				// BCS ($B0) - 2 bytes, 2 cycles (+1 if taken, +2 if page crossed): Branch if Carry Set (C == 1).
				ExecuteBranch(C == 1, cycles, mem);
				break;
			}
			case INS_BEQ: {
				// BEQ ($F0) - 2 bytes, 2 cycles (+1 if taken, +2 if page crossed): Branch if Equal / Zero Set (Z == 1).
				ExecuteBranch(Z == 1, cycles, mem);
				break;
			}
			case INS_BMI: {
				// BMI ($30) - 2 bytes, 2 cycles (+1 if taken, +2 if page crossed): Branch if Minus / Negative Set (N == 1).
				ExecuteBranch(N == 1, cycles, mem);
				break;
			}
			case INS_BNE: {
				// BNE ($D0) - 2 bytes, 2 cycles (+1 if taken, +2 if page crossed): Branch if Not Equal / Zero Clear (Z == 0).
				ExecuteBranch(Z == 0, cycles, mem);
				break;
			}
			case INS_BPL: {
				// BPL ($10) - 2 bytes, 2 cycles (+1 if taken, +2 if page crossed): Branch if Plus / Negative Clear (N == 0).
				ExecuteBranch(N == 0, cycles, mem);
				break;
			}
			// =================================================================
			// STATUS FLAG & SYSTEM INSTRUCTIONS
			// =================================================================
			case INS_CLD: {
				// CLD ($D8) - 1 byte, 2 cycles
				// Cycle 1: Fetch opcode (0xD8) at PC and increment PC.
				// Cycle 2: Clear Decimal Mode flag (D = 0) and spend 1 internal cycle.
				D = 0;
				cycles--;
				break;
			}
			case INS_CLI: {
				// CLI ($58) - 1 byte, 2 cycles
				// Cycle 1: Fetch opcode (0x58) at PC and increment PC.
				// Cycle 2: Clear Interrupt Disable flag (I = 0) and spend 1 internal cycle.
				I = 0;
				cycles--;
				break;
			}
			case INS_NOP: {
				// NOP ($EA) - 1 byte, 2 cycles
				// Cycle 1: Fetch opcode (0xEA) at PC and increment PC.
				// Cycle 2: Spend 1 internal cycle doing nothing.
				cycles--;
				break;
			}
			// =================================================================
			// 65C02 EXTENSIONS
			// =================================================================
			case INS_DEC_A: {
				// DEC Accumulator ($3A - 65C02) - 1 byte, 2 cycles
				// Cycle 1: Fetch opcode (0x3A) at PC and increment PC.
				// Cycle 2: Decrement A by 1 (wraps $00 -> $FF) and spend 1 internal cycle.
				// Flags:   Update Z and N.
				A--;
				cycles--;
				SetZeroAndNegativeFlags(A);
				break;
			}
			case INS_INC_A: {
				// INC Accumulator ($1A - 65C02) - 1 byte, 2 cycles
				// Cycle 1: Fetch opcode (0x1A) at PC and increment PC.
				// Cycle 2: Increment A by 1 (wraps $FF -> $00) and spend 1 internal cycle.
				// Flags:   Update Z and N.
				A++;
				cycles--;
				SetZeroAndNegativeFlags(A);
				break;
			}
			case INS_BRA: {
				// BRA ($80 - 65C02) - 2 bytes, 3 cycles (+1 if page crossed)
				// Cycle 1: Fetch opcode (0x80) at PC and increment PC.
				// Cycle 2: Fetch signed 8-bit relative offset at PC and increment PC.
				// Cycle 3: Add offset to PC unconditionally (+1 extra cycle if crossing a 256-byte page boundary).
				// Flags:   None affected.
				ExecuteBranch(true, cycles, mem);
				break;
			}
			case INS_PHX: {
				// PHX ($DA - 65C02) - 1 byte, 3 cycles
				// Cycle 1: Fetch opcode (0xDA) at PC and increment PC.
				// Cycle 2: Spend 1 internal cycle.
				// Cycle 3: Push X register onto hardware stack ($0100 + SP) and decrement SP by 1.
				// Flags:   None affected.
				PushByteToStack(X, cycles, mem);
				cycles--;
				break;
			}
			case INS_PLX: {
				// PLX ($FA - 65C02) - 1 byte, 4 cycles
				// Cycle 1:   Fetch opcode (0xFA) at PC and increment PC.
				// Cycle 2-3: Spend 2 internal cycles preparing stack read.
				// Cycle 4:   Increment SP by 1 and pull top byte from hardware stack ($0100 + SP) into X.
				// Flags:     Update Z and N.
				X = PopByteFromStack(cycles, mem);
				cycles -= 2;
				SetZeroAndNegativeFlags(X);
				break;
			}
			case INS_PHY: {
				// PHY ($5A - 65C02) - 1 byte, 3 cycles
				// Cycle 1: Fetch opcode (0x5A) at PC and increment PC.
				// Cycle 2: Spend 1 internal cycle.
				// Cycle 3: Push Y register onto hardware stack ($0100 + SP) and decrement SP by 1.
				// Flags:   None affected.
				PushByteToStack(Y, cycles, mem);
				cycles--;
				break;
			}
			case INS_PLY: {
				// PLY ($7A - 65C02) - 1 byte, 4 cycles
				// Cycle 1:   Fetch opcode (0x7A) at PC and increment PC.
				// Cycle 2-3: Spend 2 internal cycles preparing stack read.
				// Cycle 4:   Increment SP by 1 and pull top byte from hardware stack ($0100 + SP) into Y.
				// Flags:     Update Z and N.
				Y = PopByteFromStack(cycles, mem);
				cycles -= 2;
				SetZeroAndNegativeFlags(Y);
				break;
			}
			case INS_STZ_ZP: {
				// STZ Zero Page ($64 - 65C02) - 2 bytes, 3 cycles
				// Cycle 1: Fetch opcode (0x64) at PC and increment PC.
				// Cycle 2: Fetch 8-bit Zero Page address ($00-$FF) at PC and increment PC.
				// Cycle 3: Write 0x00 directly into $00xx without modifying any CPU registers.
				// Flags:   None affected.
				Byte zeroPageAddress = FetchByte(cycles, mem);
				WriteByte(0x00, cycles, zeroPageAddress, mem);
				break;
			}
			case INS_STZ_ABS: {
				// STZ Absolute ($9C - 65C02) - 3 bytes, 4 cycles
				// Cycle 1:   Fetch opcode (0x9C) at PC and increment PC.
				// Cycle 2-3: Fetch 16-bit target address at PC and increment PC by 2.
				// Cycle 4:   Write 0x00 directly into target address without modifying any CPU registers.
				// Flags:     None affected.
				Word absAddress = FetchWord(cycles, mem);
				WriteByte(0x00, cycles, absAddress, mem);
				break;
			}
			case INS_STA_ZPX: {
				// STA Zero Page,X ($95) - 2 bytes, 4 cycles
				Byte zeroPageAddress = FetchByte(cycles, mem);
				zeroPageAddress += X;
				cycles--;
				WriteByte(A, cycles, zeroPageAddress, mem);
				break;
			}
			case INS_CMP_ZP: {
				// CMP Zero Page ($C5) - 2 bytes, 3 cycles
				Byte zeroPageAddress = FetchByte(cycles, mem);
				Byte operand = ReadByte(cycles, zeroPageAddress, mem);
				Byte diff = A - operand;
				C = (A >= operand);
				SetZeroAndNegativeFlags(diff);
				break;
			}
			case INS_SBC_ZP: {
				// SBC Zero Page ($E5) - 2 bytes, 3 cycles
				Byte zeroPageAddress = FetchByte(cycles, mem);
				Byte operand = ReadByte(cycles, zeroPageAddress, mem) ^ 0xFF;
				Word sum = (Word)A + (Word)operand + (Word)C;
				C = (sum > 0xFF);
				V = (~(A ^ operand) & (A ^ sum) & 0x80) > 0;
				A = (Byte)(sum & 0xFF);
				SetZeroAndNegativeFlags(A);
				break;
			}
			case INS_LDX_IM: {
				// LDX Immediate ($A2) - 2 bytes, 2 cycles
				// Cycle 1: Fetch opcode (0xA2) at PC and increment PC.
				// Cycle 2: Fetch literal operand byte into X and increment PC.
				// Flags:   Update Z and N.
				X = FetchByte(cycles, mem);
				SetZeroAndNegativeFlags(X);
				break;
			}
			case INS_EOR_IM: {
				// EOR Immediate ($49) - 2 bytes, 2 cycles
				// Cycle 1: Fetch opcode (0x49) at PC and increment PC.
				// Cycle 2: Fetch literal operand byte at PC, perform bitwise A = A ^ operand, and increment PC.
				// Flags:   Update Z and N.
				A ^= FetchByte(cycles, mem);
				SetZeroAndNegativeFlags(A);
				break;
			}
			case INS_DEX: {
				// DEX ($CA) - 1 byte, 2 cycles
				// Cycle 1: Fetch opcode (0xCA) at PC and increment PC.
				// Cycle 2: Decrement X by 1 (wraps $00 -> $FF) and spend 1 internal cycle.
				// Flags:   Update Z and N.
				X--;
				cycles--;
				SetZeroAndNegativeFlags(X);
				break;
			}
			case INS_BVC: {
				// BVC ($50) - 2 bytes, 2 cycles (+1 if taken, +2 if page crossed)
				// Cycle 1: Fetch opcode (0x50) at PC and increment PC.
				// Cycle 2: Fetch signed 8-bit relative offset at PC and increment PC.
				// Cycle 3: If Overflow flag is clear (V == 0), add offset to PC (+1 cycle if page crossed).
				// Flags:   None affected.
				ExecuteBranch(V == 0, cycles, mem);
				break;
			}
			case INS_SBC_IM: {
				// SBC Immediate ($E9) - 2 bytes, 2 cycles (Binary mode: A - operand - (1 - C))
				// Cycle 1: Fetch opcode (0xE9) at PC and increment PC.
				// Cycle 2: Fetch literal operand, invert bits (ones' complement), and add to A + C.
				// Flags:   Update C (set if no borrow / result >= 0), Z, V (signed overflow), and N.
				Byte operand = FetchByte(cycles, mem) ^ 0xFF;
				Word sum = (Word)A + (Word)operand + (Word)C;
				C = (sum > 0xFF);
				// Signed overflow occurs if A and inverted operand have the same sign, but result differs
				V = (~(A ^ operand) & (A ^ sum) & 0x80) > 0;
				A = (Byte)(sum & 0xFF);
				SetZeroAndNegativeFlags(A);
				break;
			}
			case INS_STX_ZP: {
				// STX Zero Page ($86) - 2 bytes, 3 cycles
				// Cycle 1: Fetch opcode (0x86) at PC and increment PC.
				// Cycle 2: Fetch 8-bit Zero Page address ($00-$FF) at PC and increment PC.
				// Cycle 3: Write X into $00xx.
				// Flags:   None affected.
				Byte zeroPageAddress = FetchByte(cycles, mem);
				WriteByte(X, cycles, zeroPageAddress, mem);
				break;
			}
			case INS_CPY_ZP: {
				// CPY Zero Page ($C4) - 2 bytes, 3 cycles
				// Cycle 1: Fetch opcode (0xC4) at PC and increment PC.
				// Cycle 2: Fetch 8-bit Zero Page address ($00-$FF) at PC and increment PC.
				// Cycle 3: Read byte at $00xx and compute (Y - operand) without modifying Y.
				// Flags:   C = (Y >= operand), Z = (Y == operand), N = bit 7 of (Y - operand).
				Byte zeroPageAddress = FetchByte(cycles, mem);
				Byte operand = ReadByte(cycles, zeroPageAddress, mem);
				Byte diff = Y - operand;
				C = (Y >= operand);
				SetZeroAndNegativeFlags(diff);
				break;
			}
			case INS_BIT_ZP: {
				// BIT Zero Page ($24) - 2 bytes, 3 cycles
				// Cycle 1: Fetch opcode (0x24) at PC and increment PC.
				// Cycle 2: Fetch 8-bit Zero Page address ($00-$FF) at PC and increment PC.
				// Cycle 3: Read byte at $00xx and test bits against A without modifying A.
				// Flags:   Z = ((A & value) == 0), N = bit 7 of value, V = bit 6 of value.
				Byte zeroPageAddress = FetchByte(cycles, mem);
				Byte value = ReadByte(cycles, zeroPageAddress, mem);
				Z = ((A & value) == 0);
				N = (value & 0b10000000) > 0;
				V = (value & 0b01000000) > 0;
				break;
			}
			case INS_TXA: {
				// TXA ($8A) - 1 byte, 2 cycles
				// Cycle 1: Fetch opcode (0x8A) at PC and increment PC.
				// Cycle 2: Copy X into A and spend 1 internal cycle.
				// Flags:   Update Z and N.
				A = X;
				cycles--;
				SetZeroAndNegativeFlags(A);
				break;
			}
			case INS_INX: {
				// INX ($E8) - 1 byte, 2 cycles
				// Cycle 1: Fetch opcode (0xE8) at PC and increment PC.
				// Cycle 2: Increment X by 1 (wraps $FF -> $00) and spend 1 internal cycle.
				// Flags:   Update Z and N.
				X++;
				cycles--;
				SetZeroAndNegativeFlags(X);
				break;
			}
			// =================================================================
			// STACK OPERATIONS
			// =================================================================
			case INS_PHA: {
				// PHA ($48) - 1 byte, 3 cycles
				// Cycle 1: Fetch opcode (0x48) at PC and increment PC.
				// Cycle 2: Spend 1 internal cycle.
				// Cycle 3: Push Accumulator (A) onto hardware stack ($0100 + SP) and decrement SP by 1.
				// Flags:   None affected.
				PushByteToStack(A, cycles, mem);
				cycles--;
				break;
			}
			case INS_PLA: {
				// PLA ($68) - 1 byte, 4 cycles
				// Cycle 1:   Fetch opcode (0x68) at PC and increment PC.
				// Cycle 2-3: Spend 2 internal cycles preparing stack read.
				// Cycle 4:   Increment SP by 1 and pull top byte from hardware stack ($0100 + SP) into A.
				// Flags:     Update Z and N.
				A = PopByteFromStack(cycles, mem);
				cycles -= 2;
				SetZeroAndNegativeFlags(A);
				break;
			}

			default: {
				printf("Instruction not handled: 0x%02X at PC = 0x%04X\n", instruction, PC - 1);
				exit(1);
			}
			}
		}
	}
};

/// <summary>
/// Entry point: sets up memory and CPU, loads a small inline test program at $FFFC, and executes it.
/// </summary>
int main() {
	Mem mem;               // Allocate 64KB (65,536 bytes) of emulated system memory
	CPU cpu;               // Instantiate the 6502 CPU state (registers, flags, PC, SP)

	// Clear all 64 KB of RAM first
	mem.Initialize();

	// Load your 32 KB WozMon binary image into $8000-$FFFF
	const char* romPath = "C:\\Users\\cnaus\\Store and Go\\Software Projects\\Build a 6502 Computer\\Code\\wozmon-emu6502.bin";

	if (!mem.LoadROM(romPath, 0x8000))
		return 1;

	// Reset CPU (reads Reset Vector from $FFFC/$FFFD and sets PC to $FE00 or $FF00)
	cpu.Reset(mem);

	printf("6502 C++ Emulator Booted! Reset Vector -> PC = $%04X\n", cpu.PC);
	printf("Type the Apple-1 Test Program or Wozmon commands and press Enter:\n\n");
	printf("Press F12 at any time to exit cleanly.\n\n");

	// Run WozMon continuously in 1,000-cycle slices until F12 is pressed
	while (true) {
		// Check if F12 is pressed (high bit 0x8000 = key currently held down)
		if (GetAsyncKeyState(VK_F12) & 0x8000) {
			printf("\n\n[6502 Emulator Stopped Cleanly]\n");
			break;
		}
		cpu.Execute(1000, mem);
	}

	// =========================================================================
	// TEST 1: Load Accumulator Immediate (LDA #$42) - [2 Cycles]
	// =========================================================================
	// mem[0xFFFC] = CPU::INS_LDA_IM; // Opcode 0xA9: Load A with the next byte (2 cycles)
	// mem[0xFFFD] = 0x42;            // Literal value 0x42 to load into register A
	// =========================================================================

	// =========================================================================
	// TEST 2: Load Accumulator Zero Page (LDA $42) - [3 Cycles]
	// =========================================================================
	// mem[0xFFFC] = CPU::INS_LDA_ZP; // Opcode 0xA5: Load A from Zero Page address (3 cycles)
	// mem[0xFFFD] = 0x42;            // Zero Page address ($0042) to read from
	// mem[0x0042] = 0x84;            // Data stored at $0042 to be loaded into A (sets N flag)
	// =========================================================================

	// =========================================================================
	// TEST 3: Jump to Subroutine & Load Immediate - [8 Cycles + 1]
	// =========================================================================
	// mem[0xFFFC] = CPU::INS_JSR;    // Opcode 0x20: Jump to Subroutine (6 cycles)
	// mem[0xFFFD] = 0x42;            // Target address low byte  ($42)
	// mem[0xFFFE] = 0x42;            // Target address high byte ($42) -> Full address: $4242
	// mem[0x4242] = CPU::INS_LDA_IM; // Opcode 0xA9: Load Accumulator Immediate (2 cycles)
	// mem[0x4243] = 0x84;            // Immediate value to load into register A (sets N flag)
	// =========================================================================

	// =========================================================================
	// TEST 4 (ACTIVE): JSR, Subroutine Load, RTS & Post-Return Add - [16 Cycles]
	// =========================================================================
	// Start of inline test program at Reset PC ($FFFC)
	//mem[0xFFFC] = CPU::INS_JSR;    // Opcode 0x20: Jump to Subroutine at $4242 (6 cycles)
	//mem[0xFFFD] = 0x42;            // Target address low byte  ($42)
	//mem[0xFFFE] = 0x42;            // Target address high byte ($42)
	//mem[0xFFFF] = CPU::INS_ADC_IM; // Opcode 0x69: Runs AFTER RTS returns to $FFFF (2 cycles)
	//mem[0x0000] = 0x01;            // Immediate operand (+1) wraps PC from $FFFF to $0000

	// Subroutine located at $4242
	//mem[0x4242] = CPU::INS_LDA_IM; // Opcode 0xA9: Load Accumulator Immediate (2 cycles)
	//mem[0x4243] = 0x84;            // Load 0x84 into register A (sets N = 1)
	//mem[0x4244] = CPU::INS_RTS;    // Opcode 0x60: Return from Subroutine to $FFFF (6 cycles)
	// =========================================================================

	// Run the CPU for 16 clock cycles:
	// - 6 cycles: JSR $4242   (pushes $FFFE to stack, SP becomes 0xFD, jumps to $4242)
	// - 2 cycles: LDA #$84    (A = 0x84)
	// - 6 cycles: RTS         (pulls $FFFE from stack, SP returns to 0xFF, sets PC = $FFFF)
	// - 2 cycles: ADC #$01    (adds 1 to A -> A = 0x85, proving execution resumed at $FFFF)
	//cpu.Execute(/*2*//*3*//*9*/16, mem);

	return 0;
}
