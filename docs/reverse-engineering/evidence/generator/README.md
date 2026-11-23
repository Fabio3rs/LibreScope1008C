# Evidências do gerador digital

As capturas em `captures/` são PCAPNG completos comprimidos com gzip. A descompressão preserva os bytes originais e a numeração dos quadros citados no [relatório do gerador](../../generator.md).

| Captura arquivada | Nome original | Resultado |
| --- | --- | --- |
| [40 e 300 posições](captures/scope-generator-40-and-300-positions.pcapng.gz) | `captura_tela_gerador.pcapng` | Três Downloads confirmados com saída habilitada no protocolo. |
| [1.440 posições, estado desconhecido](captures/scope-generator-1440-output-state-unknown.pcapng.gz) | `nova_Captura.pcapng` | 24 blocos confirmados. A captura começou sem registrar o estado da saída. |
| [1.440 posições, saída desligada](captures/scope-generator-1440-output-off.pcapng.gz) | `nova_saida.pcapng` | Saída desligada confirmada por BB e 24 blocos confirmados. |

| Padrão | Nome original | Origem |
| --- | --- | --- |
| [40 posições](patterns/scope-default-40-positions.squ) | `hantek_save_generator_screen.squ` | Padrão alternado salvo no Scope. |
| [100 posições](patterns/scope-edited-100-positions.squ) | `teste3.squ` | Padrão editado salvo no Scope. |
| [300 posições](patterns/scope-edited-300-positions.squ) | `teste4.squ` | Padrão editado salvo no Scope e confirmado no PCAP. |
| [63 posições](patterns/synthetic-63-positions.squ) | `ensaio-63-posicoes.squ` | Padrão sintético que cruza a primeira fronteira B8. |
| [1.440 posições](patterns/synthetic-1440-positions.squ) | `ensaio-1440-posicoes.squ` | Padrão sintético confirmado nos dois Downloads de 24 blocos. |

Na raiz do repositório, com o TShark no PATH:

```text
python tools/usb_trace_analysis/generator.py docs/reverse-engineering/evidence/generator/captures/scope-generator-1440-output-off.pcapng.gz --bus 1 --device 2
```
