# Binary and Library Inventory (Hantek 1008C v1.0.14)

The original binaries are located in `C:\Program Files (x86)\Hantek1008C\` and a local reference copy is in `c:\Users\Hantek1008c\Hantek1008C\`.

## 1. Table of Binary Modules

| Binary | Tamanho (bytes) | Arquitetura | Runtime / Primary Dependencies | Primary Functional Responsibility |
| :--- | :--- | :--- | :--- | :--- |
| `Scope.exe` | 4.573.696 | PE32 x86 | MFC140U, VCRUNTIME140, Gdiplus | GUI MFC main application, window management, document templates, thread orchestration. |
| `HTNTLVDll.dll` | 334.336 | PE32 x86 | KERNEL32, SETUPAPI | **Hantek 1008 Hardware Board ("NT Low Voltage" / Mini DSO)**.It performs enumeration SetupAPI (`VID_0783&PID_5725`), communication USB Win32 (`CreateFile`, `ReadFile`, `WriteFile`, overlapped I/O) and signal generator. |
| `HTHardDll.dll` | 73.728 | PE32 x86 | HTSoftDll, KERNEL32 | Hardware layer for legados/FPGA models (DSO-2000/5000 with SDRAM/FPGA). Only 14 imported symbols by Scope.exe (mainly generic DDS). |
| `HTSoftDll.dll` | 57.344 | PE32 x86 | KERNEL32 | DSO software algorithms: interpolation (sinc/linear), sine tables, soft-trigger, decimation, pass/fail. |
| `HTDisplayDll.dll` | 53.248 | PE32 x86 | GDI32, USER32, KERNEL32 | Graphic rendering GDI: grids (YT, XY, ARB, Logic Analyzer), cursors, channel pentagons, knobs and level markers. |
| `MeasDll.dll` | 53.248 | PE32 x86 | KERNEL32 | Automatic measurement algorithms (Vpp, Vmax, Vmin, Vtop, Vbase, Vrms, Freq, Period, Duty, Rise/Fall time, AMCalSecondaryIgnitionPlugLead). |
| `HTFFTDll.dll` | 53.248 | PE32 x86 | KERNEL32 | FFT algorithm (`dsoHTFFT`) for spectral channel analysis. |
| `HTLANDll.dll` | 69.632 | PE32 x86 | HTSoftDll, WS2_32, KERNEL32 | Communication with models with Ethernet/LAN. network interface |
| `HTETSDll.dll` | 45.056 | PE32 x86 | KERNEL32 | Support for equivalent time sampling (ETS / TDC) - not applicable to 1008C. |
| `CyUSB.dll` | 139.264 | .NET CLR | mscoree.dll | Managed library Cypress USB (.NET wrapper - maintained in the package for compatibility, not called by native `Scope.exe`). |
| `QRGenerator.dll` | 57.344 | PE32 x86 | KERNEL32 | QR Code Generator (`_DllGenneratorQR@16`). |

## 2. Drivers and Identification USB
- **INF file:**`Driver/Win10/HANTEK1008.inf`
- **Binary driver:** `Hantek1008AMD64.sys` / `Hantek1008X86.sys` (Cypress CyUSB repacked)
- **Vendor ID (VID):** `0x0783`
- **Product ID (PID):** `0x5725`
- **Device Class GUID:** `{36FC9E60-C465-11CF-8056-445566778899}` (USB Devices)
- **Inner GUID interface:**`{4b6c73b2-015b-4855-8bb1-a7a6c03afa87}` (GUID statically encoded in `HTNTLVDll.dll`)

## 4. Cryptographic Integrity Manifesto (SHA-256)

The hashes below have been checked in the local copy. The 19 other inventoried files coincide with the installation in Program Files (x86). The Default.set installed is the same size, but SHA-256 C2AA47CB410D847BF88E5670612E5681BBA0F6B9E9D201D11FF50AB45B24F63F.

| File | Tamanho (bytes) | SHA-256 |
|---|---:|---|
| `Hantek1008C\Scope.exe` | 4.573.696 | `AADA415A9B864592CE670BCA061E23DD4E2EF46A319B03713A07E63D3903DAB9` |
| `Hantek1008C\HTNTLVDll.dll` | 334.336 | `C4E15D775B9B8286473FA63CF0650321066825F3B4D1C18C28DDA89809AC9117` |
| `Hantek1008C\CyUSB.dll` | 139.264 | `A25768599A1280A13C795F6E981ACB91C4328C54D489195919E8F2474033D5B5` |
| `Hantek1008C\HTDisplayDll.dll` | 53.248 | `A462C5BCBF55725E51F99F5441B85A6F61D5EF127C80DDCD99D2BCD9B7C3C326` |
| `Hantek1008C\HTETSDll.dll` | 45.056 | `0A6B8A0FF7AC44E02B4B2F80201AF19A9D78E5348E5CD9B404CFBF9637762BB6` |
| `Hantek1008C\HTFFTDll.dll` | 53.248 | `C9CA173DBD06B65F73617AF9B6DAF23F7ACA332CB7C854293A7DFF44C7FB8075` |
| `Hantek1008C\HTHardDll.dll` | 73.728 | `6B9657910C81CEAC604C4AA17BDB11A8F8B8BE91A8941EC660699332206AB3FF` |
| `Hantek1008C\HTLANDll.dll` | 69.632 | `06C0DEB36544F7E95F1446AFD925CDD0995EE20AA0E6D9B9BC706797440F18BA` |
| `Hantek1008C\HTSoftDll.dll` | 57.344 | `303E86EDA6C72945F02C212B03CF5E4F39A7077DCF13FDCF40ED76E306BB12DE` |
| `Hantek1008C\MeasDll.dll` | 53.248 | `B082BF76496CEB78AAEF167399D5C3D532857F7474E6986EDF72FC9F0EEF1365` |
| `Hantek1008C\QRGenerator.dll` | 57.344 | `92AF0DD4167D092E73EECAFEF3E2B0FF9CE0F3E2A9B04D10A3CADA85C964DA54` |
| `Hantek1008C\UNWISE.EXE` | 153.088 | `69B9DD6160524E0EB44905224F5B1747DFCE43243C00C11C87F5C2EC55102876` |
| `Hantek1008C\Default.set` | 3.074 | `0E3DDBA59905F10A1A5B39A317592322120D11BE94DC50180F8EB72303E7C5C7` |
| `Hantek1008C\DSOHelp-English.chm` | 1.681.952 | `1D4F850BB7ED5836F6C8223CFF1C26367745465FE98934BCB0686899883C6227` |
| `Hantek1008C\language\Lan_English.lug` | 15.733 | `9DDA2A8FE1C8A874EC84622DF4F280528DAA2A65A7A2F6FD8229F9A470FD0D22` |
| `Hantek1008C\language\Lan_German.lug` | 29.170 | `29EB1451DD2C906B627FD7751AE711780A57A8396AA67EB5453573CE1C9A6CAC` |
| `Hantek1008C\language\Lan_Chinese.lug` | 13.010 | `85BBDA67E9E5D3567BA1634119D192F9909B63025D6190B38F0BB3E459284767` |
| `Hantek1008C\Driver\Win10\HANTEK1008AMD64.Sys` | 74.488 | `09349D1158715A17EE66768DC5A8587347DAC35C9DBE9B613936B7584675A3F0` |
| `Hantek1008C\Driver\Win10\HANTEK1008X86.sys` | 48.504 | `2FE1D5DC4F76FCA89F4A752182A3A9B6E923F6D575458E720DF005498C1F7E5B` |
| `Hantek1008C\Driver\Win10\HANTEK1008.inf` | 2.851 | `0A6158A24C2E168EE80A1FDC174002AC7342A41E21D41BA071CB28CAE2345356` |

