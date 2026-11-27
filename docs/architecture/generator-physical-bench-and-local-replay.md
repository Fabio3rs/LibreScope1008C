# Caracterização física e reprodução local do gerador (G31)

## Evidência disponível

As capturas do aplicativo original mostram o envio de uma tabela finita por BF/B8, o temporizador configurado por B9 e o estado solicitado por BB. A maior tabela observada contém 1.440 posições, transmitidas em 24 pacotes B8. Os ACKs e a leitura de volta verificam o protocolo e o conteúdo da tabela no host. O local da memória e o mecanismo que atualiza as saídas seguem em aberto. Veja o [estudo do protocolo e das capturas](../reverse-engineering/generator.md).

O manual identifica oito saídas digitais D0–D7 com níveis LVTTL e distingue o conector digital da saída de compensação da ponta de prova. A pinagem do exemplar, o terra, os níveis medidos e a carga admissível precisam ser identificados antes do ensaio. O plano de consolidação exige autorização específica para ativar saídas físicas, conectar cargas e investigar persistência.

## Ensaio de bancada

1. Registrar modelo, revisão da placa, firmware, driver, instrumento e carga. Identificar o conector e o terra no exemplar. Começar com entrada de medição de alta impedância e confirmar os níveis antes de aplicar carga.
2. Com a saída desabilitada, enviar um padrão com marcadores distintos por trilha e uma marca única por ciclo. Correlacionar os bytes enviados e a leitura de volta, quando disponível.
3. Medir a ordem D0–D7, os níveis alto e baixo, o período, o duty cycle, os tempos de subida e descida, o skew entre trilhas e o jitter. Registrar condições e resolução da medição. Conferir separadamente os intervalos abaixo, em e acima de 20 µs.
4. Registrar simultaneamente o sinal elétrico e a captura USB. Medir vários ciclos em um intervalo sem B8 com alimentação mantida. Registrar os demais comandos observados, incluindo possíveis pings. Isso permite distinguir repetição sem reenvio contínuo de uma condição de barramento sem tráfego.
5. Confirmar a parada no instrumento e conservar os carimbos do comando BB, do ACK e da última transição. Qualquer ensaio de desconexão ou persistência requer procedimento e autorização próprios.
6. Testar coexistência elétrica com aquisição e medir integridade das amostras e temporização das saídas. A versão atual do daemon exige acesso em momentos separados. As transações observadas no aplicativo original são evidência de atividade de protocolo.

## Auxílio do CLI

O comando abaixo configura uma tabela de 40 posições, solicita ativação, aguarda, solicita a parada e lê a tabela de volta após a confirmação da parada.

```bash
hantek_cli --mode sim --generator --gen-preset square --gen-speed-us 50 --gen-suspend 0 --gen-readback
```

Em bancada autorizada, a opção `--mode usb` seleciona o Hantek. `--gen-suspend` controla a espera antes da parada. O watchdog USB continua operando durante a espera. O CLI trata erro de confirmação de parada, falha de leitura e divergência da tabela como falhas do ensaio. O intervalo apresentado pelo CLI é a configuração enviada pelo host.

## Estado do aceite

G31 permanece pendente. A evidência de protocolo e os testes do host estão disponíveis. A observação elétrica de D0–D7, a reprodução com alimentação mantida, o comportamento ao parar ou perder comunicação e a coexistência física ainda precisam de instrumentação no exemplar.
