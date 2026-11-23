# Driver do Hantek 1008C no Windows

O script `inspect-hantek-driver.ps1` consulta a instância USB presente de VID/PID 0783:5725. Se houver dois instrumentos, passe o caminho exato com `-InstanceId`. Rode a inspeção antes e depois de cada troca.

Para investigar uma queda do passthrough, execute `.\scripts\windows\inspect-hantek-driver.ps1 -History`. A consulta inclui instâncias ausentes e informa a presença atual, o hub pai e os horários locais da última chegada e remoção conhecidos pelo Windows. Use `-InstanceId` para selecionar uma delas. O modo de histórico é somente leitura.

## Preparar o backup

Feche Scope, LibreScope e os programas de captura USB. Com o driver Hantek associado ao aparelho, use uma nova pasta local para cada exportação. O parâmetro `-WhatIf` apresenta a operação prevista.

```powershell
.\scripts\windows\inspect-hantek-driver.ps1
.\scripts\windows\inspect-hantek-driver.ps1 -ExportVendorDriver .work\backup-original -WhatIf
.\scripts\windows\inspect-hantek-driver.ps1 -ExportVendorDriver .work\backup-original
```

Confira os arquivos do pacote e o catálogo assinado. Guarde o manifesto backup.json com a instância, o INF, a versão e as somas SHA-256. O nome do INF publicado varia por instalação.

## Associar o WinUSB

No Zadig oficial, em uma sessão administrativa, habilite Options → List All Devices. Confira o USB ID 0783:5725, o driver anterior e o dispositivo de destino. Nesta VM o dispositivo também apareceu como YDJ-2088. Escolha WinUSB e use Replace Driver. Na inspeção subsequente, confira a mesma instância, serviço WinUSB e código de problema zero. Com o instrumento livre, faça uma captura Triggered curta usando o daemon e a opção --verify.

## Restaurar a referência do fabricante

Feche a aquisição. No Gerenciador de Dispositivos, localize o Hantek pelo caminho da instância em Detalhes. Use Reverter Driver, se disponível, ou Atualizar driver → Procurar no computador → Permitir que eu escolha → Com disco. Selecione o arquivo hantek1008.inf do pacote exportado. Após a instalação, execute a inspeção, confira serviço DSO6CDE, provedor e versão do manifesto e teste uma captura de CH1 no Scope. A importação de um INF com PnPUtil só comprova sua presença no Driver Store.

A associação com WinUSB foi validada na VM com Windows, libusb e captura física. O pacote de retorno foi exportado e comparado com o original. O retorno ao Scope após essa troca ainda aguarda um ensaio de bancada.

Na última verificação da VM, o Driver Store já continha `oem30.inf` (Hantek, `hantek1008.inf`) e `oem31.inf` (libwdi, `ydj-2088.inf`). O dispositivo estava associado ao segundo, com serviço WinUSB. Esses nomes publicados são locais à VM. A sessão de terminal estava sem elevação, portanto o teste de reassociação segue pendente em uma sessão administrativa. Os três arquivos do backup coincidiram por SHA-256 com a distribuição Win10 e a assinatura do catálogo foi validada. O relatório está em `.work/driver-backup/vendor-package-verification.json`.
