# Arquitetura de Internacionalização, Acessibilidade e Temas (G35)

## 1. Visão Geral
A etapa **G35** conclui os requisitos de internacionalização (i18n), temas visuais adaptativos, estilos e intensidade da grade/retículo, acessibilidade e formatação numérica adaptativa em conformidade com o plano mestre do **LibreScope1008C**.

## 2. Internacionalização e Localização (I18n)
- **Singleton `I18n.qml`**: Centraliza os catálogos de tradução e funções auxiliares de formatação de grandezas físicas e números.
- **Idiomas Suportados**:
  - `pt-BR` (Português do Brasil - Padrão)
  - `en-US` (Inglês Internacional)
  - `es-ES` (Espanhol)
- **Preservação Técnica Estrita**:
  - Unidades físicas (`V`, `mV`, `s`, `ms`, `us`, `ns`, `Hz`, `kHz`, `MHz`, `%`, `Sa/s`, `RPM`) e identificadores de canal (`CH1`..`CH8`, `MATH`, `REF`) são universais e estritamente preservados em todos os idiomas.
  - Formatação numérica adaptativa:
    - Na tela e leitura em tempo real: `QLocale` formata valores decimais com vírgula (`,`) para `pt-BR` e `es-ES` (ex: `5,00 V`), e ponto (`.`) para `en-US` (ex: `5.00 V`).
    - Na exportação de dados científicos (CSV / TXT): segue estritamente a norma RFC 4180 com ponto decimal (`.`), garantindo compatibilidade direta com NumPy, pandas, MATLAB e scripts de automação.

## 3. Temas Dinâmicos e Acessibilidade Visual
- **Singleton `ScopeTheme.qml`**:
  - `automotive_dark`: Tema escuro de alto contraste otimizado para oficina e bancada automotiva (fundo `#121214`, superfície `#1A1A1E`).
  - `light`: Tema claro projetado para ambientes ensolarados ou telas de bancada com alta luminosidade ambiente (fundo `#F8FAFC`, superfície `#FFFFFF`).
  - `high_contrast`: Tema de contraste extremo atendendo a requisitos de acessibilidade (WCAG AAA), utilizando saturação máxima de cores primárias sobre preto puro (`#000000`).
- **Paletas Adaptativas de Canais**:
  - No tema `light`, as cores dos canais se ajustam para manter legibilidade sobre fundo branco sem perder a correspondência cromática original (ex: CH1 amarelo migra para âmbar escuro `#B45309`, CH2 ciano migra para azul celeste `#0284C7`).
  - No tema `high_contrast`, os 8 canais recebem cores primárias e secundárias com brilho 100%.

## 4. Retículo e Grade Configurável
- **Estilos de Grade**:
  - `crosshairs` (retículo tradicional com eixos centrais contínuos e marcas de escala a cada divisão, idêntico a tubos de raios catódicos de osciloscópios analógicos).
  - `solid` (grade ortogonal sólida).
  - `dashed` (grade tracejada).
  - `dotted` (grade pontilhada).
- **Intensidade Configurável**:
  - Faixa contínua de 10% a 100% (armazenada em `session_document` e controlada por slider touch-friendly no diálogo de preferências).

## 5. Modal de Preferências (`PreferencesDialog.qml`)
- Abas e seções touch-friendly (alvos de toque mínimos de 44x44 px):
  - Seleção de Idioma (`pt-BR`, `en-US`, `es-ES`).
  - Tema Visual com visualização imediata da paleta.
  - Estilo da Grade e Slider de Intensidade.
  - Visibilidade de Painéis (Barra de Ferramentas, Barra Lateral, Painel de Medidas).
  - Atalho de teclado `Ctrl+P` e botão dedicado na barra de ferramentas.

## 6. Validação e Evidências
- `tests/test_quick_smoke.cpp`: Passos 15, 16, 17 e 18 validam:
  - Exibição e captura do diálogo de preferências (`docs/screenshots/QtQuick-Preferences.png`).
  - Troca dinâmica de temas (`docs/screenshots/QtQuick-Theme-Light.png` e `docs/screenshots/QtQuick-Theme-HighContrast.png`).
  - Renderização do retículo em cruz (`docs/screenshots/QtQuick-Grid-Crosshairs.png`).
  - Formatação decimal de grandezas em `pt-BR` e `en-US` (`docs/screenshots/QtQuick-Language-English.png`).
- Suite CTest: 45/45 testes passando (100% de sucesso).
