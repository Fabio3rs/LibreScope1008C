# Ensaio manual de gravação USB por oito horas

O pacote instala os dois scripts e este guia em `share/librescope/soak` sob o prefixo de instalação. Ao usar o pacote, substitua `tools/run_manual_soak.py` nos comandos abaixo pelo caminho do script instalado.

Use Python 3, o `librescope_acqd` da revisão candidata e um Hantek já acessível pelo backend USB. Execute os comandos na raiz do repositório. Feche outras aplicações que estejam usando o osciloscópio. No WSL2, confirme que `lsusb` lista `0783:5725` e grave em um filesystem Linux, como `/var/tmp`. No Windows, confirme a associação WinUSB e use um volume local com espaço disponível.

## Capturar

No Linux ou no WSL2, substitua o caminho do binário pelo da instalação ou do build.

```sh
python3 tools/run_manual_soak.py capture /caminho/librescope_acqd /var/tmp/librescope-usb-8h
```

No PowerShell, ajuste os caminhos para o seu build e volume.

```powershell
py -3 tools/run_manual_soak.py capture .\build_qt6_official\librescope_acqd.exe "$env:USERPROFILE\librescope-usb-8h"
```

O diretório de destino deve ser novo, com o diretório pai já existente. Os padrões são Roll de oito canais, Raw16, índice de taxa 10, segmentos de cinco minutos e sincronização ao fechar. A fila é a padrão do daemon (4.096 blocos, com teto de RAM automático); `--queue-blocks N` a substitui. O daemon roda por 28.810 segundos para dar margem ao mínimo de 28.800 segundos entre os blocos verificados. A execução fica em primeiro plano. Use outro terminal para acompanhar `capture.log` e mantenha a máquina e o USB ativos. O diretório contém o log, `run.json` com a linha de comando, o SHA-256 do daemon antes da captura e o código de saída após o encerramento, os segmentos e o manifesto.

Para investigar pausas ou retomadas, acrescente `--usb-timing` ao comando de captura física. O log registra as consultas, drenagens e tentativas de rearme do daemon quando disponíveis.

Para comparar o agrupamento de escritas, acrescente `--flush-ms N` à captura (1 a 60.000 ms). Sem a opção, vale o padrão de 250 ms do daemon. Um intervalo maior pode reduzir as chamadas de escrita, mas mantém mais dados no buffer C por mais tempo. A opção de sincronização no fechamento continua ativa.

Quando uma troca USB falha durante a aquisição, a linha `[LACUNA]` registra o opcode e a direção IN ou OUT, se conhecidos. Preserve essa linha junto com o manifesto e o resultado da auditoria.

## Validar

Rode o validador depois que o daemon encerrar.

```sh
python3 tools/run_manual_soak.py validate /caminho/librescope_acqd /var/tmp/librescope-usb-8h
```

```powershell
py -3 tools/run_manual_soak.py validate .\build_qt6_official\librescope_acqd.exe "$env:USERPROFILE\librescope-usb-8h"
```

A saída zero exige encerramento bem-sucedido do daemon em `run.json`, resumo de `capture.log` com zero overruns e descartes de fila, manifesto final normal, pelo menos oito horas verificadas, zero lacunas, CRCs corretos, sequência e identidade coerentes, trailers normais e totais consistentes. Guarde o JSON da auditoria, o log, a revisão do binário e os arquivos da sessão. O JSON reporta cadência de entrega e retrocessos no eixo estimado pelo relógio do host. Essas medidas não determinam continuidade do ADC.

O daemon atual também expõe o contador de overruns de cada trailer. O auditor rejeita um contador diferente de zero mesmo quando os CRCs e o manifesto conferem. Versões antigas do executável podem omitir esse campo.

Durante a captura, acrescente `--checkpoint --min-span-seconds 0` para checar os segmentos já fechados, após a primeira rotação. Para investigar uma sessão com uma lacuna conhecida, acrescente também `--expected-gaps 1`. Esse modo inspeciona os dados disponíveis. O aceite de oito horas exige zero lacunas e um manifesto final. Se a máquina cair, preserve a pasta original e inicie a próxima tentativa em outra pasta. Para inspecionar uma tentativa interrompida, use `librescope_recovery --rebuild-manifest` e o auditor `audit_soak_manifest.py` em modo checkpoint. Quando o processo morre durante uma escrita (`SIGKILL`, queda de energia), o último segmento costuma terminar com um bloco incompleto. Nesse caso, gere o manifesto com `--skip-damaged` e audite com `--checkpoint --allow-interrupted-tail`. O auditor verifica o segmento omitido (identidade, tamanho, CRC do arquivo, sequência e um único bloco final rompido) e o informa em `omitted_torn_tail`, fora dos totais. Os blocos válidos desse segmento são recuperados à parte com `librescope_recovery SEGMENTO NOVO_ARQUIVO`.

O campo `manifest_sha256` no JSON identifica os bytes do manifesto que o auditor leu. Nas novas capturas, a validação final compara esse valor com o SHA-256 salvo em `run.json` ao fechar a sessão. Capturas anteriores sem esse campo continuam legíveis. Durante a gravação, o manifesto no disco pode avançar para a próxima rotação enquanto a auditoria ainda verifica os segmentos do checkpoint anterior.

## Teste rápido do roteiro

```sh
python3 tools/run_manual_soak.py capture /caminho/librescope_acqd /var/tmp/librescope-smoke --device sim --seconds 4 --rotate-seconds 1
python3 tools/run_manual_soak.py validate /caminho/librescope_acqd /var/tmp/librescope-smoke --device sim --min-span-seconds 3
```

O smoke usa o simulador e grava Float32. Ele exercita a criação, a rotação e a validação final. A validação final espera uma captura USB por padrão e confere o backend registrado no comando em `run.json` e verifica o formato Raw16 e a presença dos oito canais no cabeçalho de cada segmento. Use `--device sim` para validar explicitamente uma sessão simulada.

Com o projeto compilado, `ctest --test-dir <build> -R TestManualSoakWorkflow --output-on-failure` automatiza esse smoke. O teste também verifica que a duração padrão de oito horas recusa uma sessão curta, que um diretório usado não é sobrescrito e que um overrun no log impede o aceite final.

## Teste de retomada USB em bancada

Use uma sessão exclusiva de dois minutos, independente do ensaio de oito horas. No Windows, execute os mesmos comandos com `py -3` e caminhos Windows para os binários e a pasta.

```sh
python3 tools/run_manual_soak.py capture /caminho/librescope_acqd /var/tmp/librescope-usb-retomada --seconds 120 --rotate-seconds 10 --usb-timing
```

Faça uma captura para a retirada física do cabo USB e outra, em um diretório novo, para o corte da alimentação do instrumento. Se retirar o cabo também cortar a alimentação, registre que o ensaio exercitou os dois eventos juntos.

Após a primeira rotação, provoque a interrupção e espere o log registrá-la. Restabeleça a conexão antes de terminar o tempo da sessão. Se estiver usando WSL2 e o dispositivo tiver saído do Linux, restabeleça o encaminhamento USB/IP e anote essa intervenção. Mantenha o mesmo daemon em execução e confirme que os blocos voltaram a chegar. Um ensaio com apenas detach e attach documenta a recuperação do encaminhamento USB/IP.

Depois do encerramento, rode o auditor em modo final com a contagem esperada de lacunas.

```sh
python3 tools/run_manual_soak.py validate /caminho/librescope_acqd /var/tmp/librescope-usb-retomada --min-span-seconds 0 --expected-gaps 1 --verify-gap-export /caminho/librescope_export
```

Guarde o log com o opcode, a sequência esperada, as tentativas de rearme e a sequência retomada. Confira em `run.json` a saída zero e em `capture.log` os contadores de overruns e descartes de fila. No replay, navegue para os dois lados da lacuna e exporte um recorte que cruze a fronteira. No CSV, apenas a primeira amostra válida após a retomada deve ter `Gap=1`. Registre separadamente se o USB/IP precisou de nova associação e quanto tempo transcorreu até a retomada do daemon.

Use `librescope_acqd --scan-gaps <segmento.lsrec>` no segmento que contém a retomada. O campo JSONL `block_time_delta_ns` é a diferença exata entre os carimbos de início dos blocos adjacentes. Ele pode ser negativo se os carimbos retrocederem ou nulo se faltar um dos dois blocos. Em Roll com relógio do host, o valor mede o intervalo entre entregas e não determina quantas amostras do ADC foram perdidas.

Com `--verify-gap-export`, o auditor exporta e confere as duas amostras ao redor de cada fronteira em arquivos temporários. Para guardar um CSV da fronteira como evidência, use o `sample_index` de `gap_boundaries` na saída do auditor. Esse é o índice global da primeira amostra retomada, inclusive se ela abrir um novo segmento. Subtraia 1 e use esse valor em `--start`:

```sh
librescope_export /var/tmp/librescope-usb-retomada/roll.lsrec.manifest.json --time-ref sample --start INDICE_ANTERIOR --count 2 -o retomada.csv
```

Para uma única interrupção no meio da sessão, confira que as duas linhas consecutivas têm `Gap=0` e `Gap=1`, respectivamente. Quando duas lacunas são retomadas em amostras consecutivas, as duas linhas trazem `Gap=1`. O auditor exige uma sequência retomada para cada lacuna ao verificar as fronteiras. Se o arquivo terminar na interrupção, o ensaio de retomada falha, mesmo que os dados anteriores tenham sido preservados.
