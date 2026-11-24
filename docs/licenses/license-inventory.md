# Inventario de Licencas de Terceiros e Componentes

## 1. Codigo Proprio do Projeto (LibreScope1008C)
- **Licenca:** MIT (SPDX: MIT)
- **Direito Autoral:** (c) 2026 LibreScope1008C Contributors
- **Politica de Implementacao:** Reconstrucao limpa (clean room) orientada por evidencias de engenharia reversa.

## 2. Bibliotecas de Terceiros Utilizadas

| Componente | Origem / Repositorio | Licenca SPDX | Uso no Projeto |
| :--- | :--- | :--- | :--- |
| **json11** | vendor/json11 | MIT | Serializacao de sessao e IPC |
| **libusb-1.0** | libusb/libusb | LGPL-2.1-or-later | Comunicacao USB multiplataforma |
| **Qt 6 (Core, Quick, Gui)** | The Qt Company | LGPL-3.0-only | Interface grafica Scene Graph |
| **GoogleTest** | vendor/googletest | BSD-3-Clause | Suite de testes unitarios C++ |

## 3. Conformidade e Redistribuicao
- As bibliotecas sob licenca LGPL sao vinculadas dinamicamente (DLL no Windows, shared object .so no Linux), permitindo substituicao de bibliotecas pelo usuario.
- Nenhum codigo de terceiros com restricoes incompativeis foi incorporado ao binario final.
