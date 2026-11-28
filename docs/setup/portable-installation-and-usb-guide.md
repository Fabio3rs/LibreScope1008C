# Guia de Instalação Portátil, Drivers e Acesso USB (G38)

## 1. Visão Geral
Este guia reúne instalação, permissões USB, driver WinUSB e diagnóstico para Linux x86-64, Windows 10/11 e Raspberry Pi. O estado de validação de cada plataforma está na [matriz de funcionalidades](../parity/feature-matrix.md#8-plataformas-desempenho-e-distribuição). Em resumo: a aquisição física foi exercitada no Windows e no WSL2 com USB/IP; Linux nativo e Raspberry Pi ainda não têm ensaio físico registrado.

## 2. Caminhos usados pelos programas
- **Gravações:** `librescope_acqd --output` e `--serve NOME DIRETORIO` gravam somente no caminho informado. O diretório do serviço precisa existir.
- **Endpoint do serviço:** no Linux, socket em `$XDG_RUNTIME_DIR/librescope-v1/NOME` (ou um diretório privado por usuário no diretório temporário); no Windows, `\\.\pipe\librescope-v1-NOME`. Detalhes em [`local-service.md`](../architecture/local-service.md#multiple-instances).
- **Preferências da GUI:** armazenamento padrão do `QSettings`, ou um arquivo INI com `hantek_quick --settings ARQUIVO`.
- **Formas de onda de referência AMR:** procuradas no caminho informado, em `LIBRESCOPE_RESOURCE_DIR`, e em `Hantek1008C/Auto/wfm` e `replay-tests/` relativos ao diretório de trabalho (`PresetDatabase::resolve_reference_path`). A GUI também tenta `..`, `../..` e o diretório do executável. Esses arquivos vêm do software do fabricante e não fazem parte do repositório ([procedência](../licenses/provenance.md#4-materiais-do-fabricante-não-versionados)).
- O código atual não usa `$XDG_DATA_HOME` nem `%LOCALAPPDATA%`. A camada "User Environment" do `librescope_doctor` sempre reporta OK e não testa diretórios.

## 3. Configuração de Acesso USB no Linux e Raspberry Pi

### 3.1. Identidade de Hardware
- **Vendor ID (VID):** `0x0783`
- **Product ID (PID):** `0x5725`, observado no aparelho e no INF do fabricante. A regra udev, o INF do projeto e o doctor também aceitam `0x1008`, sem procedência registrada
- **Endpoints:** `0x81` (Bulk IN) e `0x02` (Bulk OUT), confirmados na enumeração física no WSL2 (C15)
- **Interface USB:** Interface #0 (Bulk transfer)

### 3.2. Instalação da Regra udev (`udev/99-hantek1008c.rules`)
Para permitir que usuários comuns acessem o osciloscópio sem necessidade de executar a aplicação como `root`:
```bash
sudo bash udev/install_udev.sh
```

Na instalação pelo CMake, execute o mesmo script no prefixo instalado, por exemplo `sudo bash /usr/local/share/librescope/udev/install_udev.sh`. O pacote instala a regra ao lado do script em `${CMAKE_INSTALL_DATADIR}/librescope/udev`, e o script aplica a regra ao sistema com privilégios administrativos.

O script executa automaticamente:
1. Cópia da regra para `/etc/udev/rules.d/99-hantek1008c.rules`
2. Recarregamento das regras com `udevadm control --reload-rules && udevadm trigger`
3. Inclusão do usuário no grupo `plugdev`, que recebe acesso de leitura e escrita aos nós USB do Hantek com modo `0660`.

### 3.3. Raspberry Pi
Use o mesmo script udev. As recomendações de alimentação USB e de driver gráfico da versão anterior deste guia não tinham ensaio no Pi e foram removidas. Se o aparelho reenumerar ou a gravação registrar lacunas, teste com um hub USB alimentado e anote a configuração. Procedimento e estado em [`raspberry-pi-compatibility.md`](../architecture/raspberry-pi-compatibility.md).

## 4. Configuração de Driver no Windows (WinUSB)

### 4.1. Pacote WinUSB Nativo (`installer/windows/hantek1008c_winusb.inf`)
O LibreScope utiliza o driver padrão da Microsoft (`WinUSB.sys`). O INF
no repositório é um modelo de empacotamento e depende do catálogo assinado
`hantek1008c.cat`, que ainda não é distribuído com o projeto.

### 4.2. Registro do Pacote via PowerShell
Com o pacote assinado completo, execute em um prompt de PowerShell como Administrador.
Para consultar a associação atual sem elevar privilégios, acrescente `-Inspect`.
`-ListCompatible` mostra os pacotes compatíveis já registrados no Windows.
`-BackupDirectory <nova-pasta>` exporta o pacote OEM ativo, com um manifesto
da instância e hashes SHA-256 dos arquivos. Use `-InstanceId` para selecionar
o aparelho quando houver mais de um.
```powershell
powershell -ExecutionPolicy Bypass -File installer\windows\install_driver_win.ps1
```
O caminho acima é relativo ao checkout. No ZIP instalado, o script está em
`share/librescope/windows/install_driver_win.ps1` e o executável
`librescope_driver.exe` está em `bin`.

O script registra o pacote no repositório do Windows. Se um Hantek presente
ainda estiver com outro driver, o script retorna 1. Para trocar a associação
da instância, use o Gerenciador de Dispositivos ou o procedimento abaixo.

### 4.3. Instalação Manual via Zadig
Use este fluxo para associar o WinUSB a partir da distribuição atual do projeto.
1. Baixe o utilitário Zadig (https://zadig.akeo.ie/).
2. Conecte o Hantek 1008C e abra o Zadig.
3. Marque `Options` $\to$ `List All Devices`.
4. Selecione `Hantek1008C` (VID: `0783`, PID: `5725`).
5. Escolha o driver alvo `WinUSB` e clique em `Replace Driver`.

### 4.4. Troca entre pacotes já registrados

Use `-Inspect` para anotar a instância USB e o INF do driver original.
Use `-ListCompatible` para localizar o nome publicado do pacote WinUSB
no Windows. Os nomes `oemN.inf` variam entre máquinas.

```powershell
librescope_driver --dry-run '<ID da instância USB>' '<INF publicado do WinUSB>'
librescope_driver --apply '<ID da instância USB>' '<INF publicado do WinUSB>'
librescope_doctor --protocol --json
```

Execute `--apply` em um terminal elevado após fechar o software original,
o LibreScope e o serviço de aquisição. Para restaurar o driver original,
repita o comando com o INF original. O código de saída 3 indica que o
Windows pediu reinício antes da verificação. Na distribuição instalada,
o script PowerShell e o INF modelo ficam em `share/librescope/windows`.

## Instalação por pacote Debian

Instale a variante headless ou gráfica correspondente à arquitetura e à distribuição do sistema. Use `apt install ./arquivo.deb` para resolver as dependências declaradas. No Ubuntu Noble mínimo, habilite o componente `universe` nos repositórios APT antes de instalar a variante gráfica, pois os pacotes Qt e QML vêm desse componente.

Ao gerar um DEB nativo, disponibilize `dpkg-shlibdeps` (pacote `dpkg-dev`) para que o CPack derive as versões mínimas das bibliotecas vinculadas. Para um build cruzado, informe as dependências da distribuição alvo por `CPACK_DEBIAN_PACKAGE_DEPENDS` ao configurar o CMake.

Confira os símbolos exigidos pelos executáveis com `readelf --version-info` e as dependências publicadas com `dpkg-deb -f pacote.deb Depends`. No build ARM64 cruzado validado com o runtime do Ubuntu 24.04, os executáveis exigiram `GLIBC_2.38` e `GLIBCXX_3.4.32`. Esse pacote foi gerado com `libusb-1.0-0, libc6 (>= 2.38), libstdc++6 (>= 13.1)`. Para um destino com bibliotecas anteriores, compile com o sysroot desse destino ou faça um build nativo.

## Modo quiosque para telas sensíveis ao toque

`hantek_quick --kiosk` inicia em tela cheia. Acrescente `--no-cursor` para
ocultar o ponteiro ou `--software` para selecionar a renderização por
software. O botão **Janela** na barra superior volta ao modo janela por
toque. **Esc** também sai da tela cheia e **F11** alterna entre os modos.
Para encerrar a aplicação por toque, volte ao modo janela e use o botão
de fechar do sistema.

O layout foi exercitado em 800 × 480 e 1024 × 600 nos testes Qt Quick.
Em Linux, a sessão gráfica e os plugins disponíveis no Qt instalado
determinam o backend de plataforma. O pacote Debian gráfico recomenda
`qt6-wayland` para sessões Wayland. Se a instalação foi feita com
`--no-install-recommends`, instale esse módulo para usar Wayland.
A execução física em Raspberry Pi,
incluindo Wayland, X11 e EGLFS, depende de validação no equipamento.

## 5. Ferramenta de Diagnóstico Multi-Camada (`librescope_doctor`)
A ferramenta `librescope_doctor` enumera o Hantek sem abrir a interface por padrão.
Para verificar a abertura e o acesso exclusivo à interface USB, encerre outras
sessões de aquisição e execute `librescope_doctor --claim --json`. O modo
`--claim` retorna 1 se o dispositivo estiver ausente ou se a abertura ou o
acesso exclusivo falhar. O resultado cobre o transporte até a reivindicação
da interface.
Com `--protocol --json`, o diagnóstico também consulta a versão do firmware
ARM pelo comando USB `E9`, após obter acesso exclusivo. Erros de envio,
recepção ou resposta inválida retornam 1.

```bash
# Execução direta
./build/librescope_doctor

# Ou via CLI principal
./build/hantek_cli --doctor

# Saída estruturada para scripts de integração
./build/librescope_doctor --json
```

### 5.1. Camadas Avaliadas pelo Doctor:
1. **Host & OS:** Detecta sistema operacional, arquitetura do executável e, no Linux, o modelo em `/proc/device-tree/model`.
2. **Ambiente de Usuário:** Informativo; atualmente sempre reporta OK.
3. **Subsistema libusb:** Verifica versão e inicialização da biblioteca USB.
4. **Enumeração de Hardware:** Busca pelo hardware no barramento USB, tratando ausência e múltiplas unidades.
5. **Permissões e Driver:** Distingue com exatidão:
   - `LIBUSB_ERROR_ACCESS`: Permissão negada (falta udev no Linux ou WinUSB no Windows).
   - `LIBUSB_ERROR_NOT_SUPPORTED`: Driver incompatível ativo (driver proprietário no Windows).
   - `LIBUSB_ERROR_BUSY`: Dispositivo ocupado por outro processo ou daemon concorrente.
6. **Protocolo e Handshake:** Reivindicação da interface #0 e validação de comunicação bi-direcional.

## 6. Verificação Automatizada
- `TestPortableDiagnostics` confere a regra udev, o INF WinUSB, as constantes de transporte e a resolução de arquivos.
- `TestDoctorPassive` executa o doctor sem dispositivo; `TestDoctorUsbStages` (Linux) exercita 18 combinações com libusb simulado.
- `TestLinuxInstalledHeadless` / `TestWindowsInstalledHeadless` instalam o build em um prefixo temporário e gravam com o simulador.
