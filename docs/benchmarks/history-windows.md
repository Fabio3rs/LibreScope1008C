# C19 — Histórico do daemon no simulador Windows

Base de código `2c5e2d4`, Windows x64 em VM AMD EPYC-Milan, MinGW GCC 13.1 Release. SHA-256 do executável medido `CBA8BC1D118BA15C12B6AD7E2469DFFFF7C6969694CF0F98E6344A12352AA250`.

Cada cenário teve três execuções de cinco segundos com oito canais, Triggered, taxa solicitada de 200 kSa/s por canal e gravação LSREC float32. Cada execução criou seu próprio processo e diretório. O cliente consultou o daemon por named pipe aproximadamente a cada 50 ms. Na variante com regiões, o cliente solicitou quatro blocos de CH2 por consulta após o preenchimento inicial. A taxa solicitada expressa a escala do sinal simulado. A contagem gravada mede a entrega efetiva durante o ensaio.

| Cenário | Blocos verificados por execução | Pico residente observado | P95 das consultas |
| --- | ---: | ---: | ---: |
| Histórico desligado, consulta de estado | 155–158 | 8,27–8,28 MiB | 0,120–0,153 ms |
| Histórico de 16 MiB, consulta de estado | 159–160 | 24,96–24,98 MiB | 0,133–0,159 ms |
| Histórico de 16 MiB, leitura de regiões | 152–160 | 25,74–26,07 MiB | 0,992–1,039 ms por região |

O maior orçamento ativo atingiu 16.764.800 bytes retidos e expirou entre 22 e 30 blocos por execução. A variante de regiões fez entre 94 e 95 leituras por execução. As nove gravações passaram em `--verify-file --expect-blocks`, sem descarte informado pela fila nem perda de publicação de histórico. Os percentis são intervalos dos P95 de cada execução medidos do lado do cliente. O pico residente é o máximo das amostragens do processo durante a captura.

O teste mede simulação curta, sem renderização, USB, pressão de I/O ou DSP concorrente. A variação de blocos entre rodadas não demonstra alteração de vazão causada pela retenção. Desligar a retenção ainda executa o caminho de publicação até a verificação do orçamento. Os resultados dão uma referência de custo em memória e latência para este ambiente. Perfis maiores, longa duração, disco lento e hardware físico seguem pendentes.

```powershell
python scripts/windows/benchmark-history.py .work/c01-win64-gui/librescope_acqd.exe
python scripts/windows/benchmark-history.py .work/c01-win64-gui/librescope_acqd.exe --regions
```

Registros locais em `.work/c19-history-summary-probe.jsonl` e `.work/c19-history-region-probe.jsonl`.
