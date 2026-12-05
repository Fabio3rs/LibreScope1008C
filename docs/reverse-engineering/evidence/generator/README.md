# Digital generator evidence

Catches in `captures/` are PCAPNG complete tablets with gzip. Decompression preserves the original bytes and numbering of the tables cited in [generator report](../../generator.md).

| Filed Capture | Nome original | Result |
| --- | --- | --- |
| [40 and 300 positions](captures/scope-generator-40-and-300-positions.pcapng.gz) | `captura_tela_gerador.pcapng` | Three confirmed Downloads with protocol-enabled output. |
| [1.440 positions, unknown status](captures/scope-generator-1440-output-state-unknown.pcapng.gz) | `nova_Captura.pcapng` | 24 confirmed blocks. Capture started without registering output status. |
| [1.440 positions, output off](captures/scope-generator-1440-output-off.pcapng.gz) | `nova_saida.pcapng` | Off output confirmed by BB and 24 confirmed blocks. |

| Default | Nome original | Origem |
| --- | --- | --- |
| [40 positions](patterns/scope-default-40-positions.squ) | `hantek_save_generator_screen.squ` | Alternate pattern saved in Scope. |
| [100 positions](patterns/scope-edited-100-positions.squ) | `teste3.squ` | Edit pattern saved in Scope. |
| [300 positions](patterns/scope-edited-300-positions.squ) | `teste4.squ` | Edit pattern saved in Scope and confirmed in PCAP. |
| [63 positions](patterns/synthetic-63-positions.squ) | `ensaio-63-posicoes.squ` | Synthetic pattern crossing the first border B8. |
| [1.440 positions](patterns/synthetic-1440-positions.squ) | `ensaio-1440-posicoes.squ` | Synthetic pattern confirmed in the two 24 blocks Downloads. |

In the repository root, with TShark in PATH:

```text
python tools/usb_trace_analysis/generator.py docs/reverse-engineering/evidence/generator/captures/scope-generator-1440-output-off.pcapng.gz --bus 1 --device 2
```
