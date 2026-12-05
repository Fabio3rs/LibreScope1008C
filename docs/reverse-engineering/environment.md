# Development Environment and Tools

## 1. Overview of the Operating System and Host
- **Operating System:** Windows 10/11 (Reverse Engineering and Analysis Host)
- **Reconstruction target:** Linux x86_64 / C++23 native
- **Project Repository:** `c:\Users\Hantek1008c`

## 2. Build compilers and tools
- **GCC (g++):** `16.2.0` (MinGW-W64 i686-ucrt-posix-dwarf / WinLibs)
  - Path: `C:\winlibsmingw32\bin\g++.exe`
  - C++23 Support: Complete (`-std=c++23 -static -lstdc++exp`)
- **LLVM / Clang (clang++):** `23.1.6` (Target: `x86_64-pc-windows-msvc`)
  - Path: `C:\Users\Fulano de Tal\.llvm\toolchains\llvmorg-23.1.6\bin\clang++.exe`
  - Ferramentas LLVM auxiliares: `llvm-readobj.exe`, `llvm-objdump.exe`
- **CMake:** `3.22.0-rc1`
  - Path: `C:\Program Files\CMake\bin\cmake.exe`

## 3. Reverse Engineering Environment
- **Ghidra MCP Server:**LaurieWired Plugin connected to Ghidra CodeBrowser.
  - Active program in Ghidra: `Scope.exe` (`C:/Program Files (x86)/Hantek1008C/Scope.exe`)
  - Formato: PE32 (x86:LE:32:default)
  - Functions identified: 4.601 functions (1.057 imported)
  - Base Address: `0x00400000`
- **Additional Analysis Tools:**
  - `llvm-objdump` / `llvm-readobj` for quick static inspection of accurate import, export and disassembly tables of DLLs satellites without corrupting the active Ghidra session.
  - Python Scripts for structural verification and direct binary decoding.
