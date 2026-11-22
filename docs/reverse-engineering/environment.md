# Ambiente de Desenvolvimento e Ferramentas

## 1. Visão Geral do Sistema Operacional e Host
- **Sistema Operacional:** Windows 10/11 (Host de análise e engenharia reversa)
- **Alvo da Reconstrução:** Linux x86_64 / C++23 nativo
- **Repositório do Projeto:** `c:\Users\Hantek1008c`

## 2. Compiladores e Ferramentas de Construção
- **GCC (g++):** `16.2.0` (MinGW-W64 i686-ucrt-posix-dwarf / WinLibs)
  - Caminho: `C:\winlibsmingw32\bin\g++.exe`
  - Suporte a C++23: Completo (`-std=c++23 -static -lstdc++exp`)
- **LLVM / Clang (clang++):** `23.1.6` (Target: `x86_64-pc-windows-msvc`)
  - Caminho: `C:\Users\Fulano de Tal\.llvm\toolchains\llvmorg-23.1.6\bin\clang++.exe`
  - Ferramentas LLVM auxiliares: `llvm-readobj.exe`, `llvm-objdump.exe`
- **CMake:** `3.22.0-rc1`
  - Caminho: `C:\Program Files\CMake\bin\cmake.exe`

## 3. Ambiente de Engenharia Reversa
- **Ghidra MCP Server:** Plugin de LaurieWired conectado ao CodeBrowser do Ghidra.
  - Programa ativo no Ghidra: `Scope.exe` (`C:/Program Files (x86)/Hantek1008C/Scope.exe`)
  - Formato: PE32 (x86:LE:32:default)
  - Funções identificadas: 4.601 funções (1.057 importadas)
  - Endereço Base (Image Base): `0x00400000`
- **Ferramentas Complementares de Análise:**
  - `llvm-objdump` / `llvm-readobj` para inspeção estática rápida de tabelas de importação, exportação e desmontagem precisa das DLLs satélites sem corromper a sessão ativa do Ghidra.
  - Scripts Python para verificação estrutural e decodificação binária direta.
