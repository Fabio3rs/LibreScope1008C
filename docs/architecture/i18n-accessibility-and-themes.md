# Internationalization, Accessibility, and Theme Architecture (G35)

## 1. Overview

G35 covers internationalization (i18n), adaptive visual themes, graticule styles and intensity, accessibility, and locale-aware number formatting in the LibreScope1008C project plan.

## 2. Internationalization and localization

- The `I18n.qml` singleton holds translation catalogs and helpers for formatting numbers and physical quantities.
- Supported locales
  - `pt-BR` (Brazilian Portuguese, default)
  - `en-US` (English)
  - `es-ES` (Spanish)
- Technical conventions
  - All locales preserve physical units (`V`, `mV`, `s`, `ms`, `us`, `ns`, `Hz`, `kHz`, `MHz`, `%`, `Sa/s`, `RPM`) and channel identifiers (`CH1` through `CH8`, `MATH`, `REF`).
  - Locale-aware number formatting
    - For on-screen readings, `QLocale` uses a decimal comma (`,`) in `pt-BR` and `es-ES` (for example, `5,00 V`) and a decimal point (`.`) in `en-US` (for example, `5.00 V`).
    - Scientific CSV and TXT exports use a decimal point (`.`) for compatibility with NumPy, pandas, MATLAB, and automation scripts. CSV follows RFC 4180 conventions.

## 3. Adaptive themes and visual accessibility

- The `ScopeTheme.qml` singleton provides these themes.
  - `automotive_dark` is a high-contrast dark theme for automotive workshops and benches (background `#121214`, surface `#1A1A1E`).
  - `light` is a light theme for bright environments and bench displays (background `#F8FAFC`, surface `#FFFFFF`).
  - `high_contrast` is designed for the WCAG AAA contrast target. It uses fully saturated primary colors against pure black (`#000000`).
- Adaptive channel palettes
  - In the `light` theme, channel colors remain recognizable against a white background. For example, CH1 changes from yellow to dark amber (`#B45309`), and CH2 changes from cyan to sky blue (`#0284C7`).
  - In the `high_contrast` theme, all eight channels use primary and secondary colors at 100% brightness.

## 4. Graticule styles and intensity

- Graticule styles
  - `crosshairs` draws continuous central axes with a tick at each division, as on analog CRT oscilloscopes.
  - `solid` draws a solid orthogonal grid.
  - `dashed` draws a dashed grid.
  - `dotted` draws a dotted grid.
- Intensity is adjustable from 10% to 100%. The application stores the value in `session_document`. The preferences dialog provides a touch-friendly slider.

## 5. Preferences dialog (`PreferencesDialog.qml`)

- Tabs and sections use touch targets at least 44×44 px.
  - Language selection (`pt-BR`, `en-US`, `es-ES`).
  - Visual theme with immediate palette preview.
  - Grid style and intensity slider.
  - Visibility controls for the toolbar, sidebar, and measurement panel.
  - Keyboard shortcut `Ctrl+P` and a dedicated toolbar button.

## 6. Validation and evidence

- Steps 15–18 in `tests/test_quick_smoke.cpp` cover the following.
  - Display and capture of the preferences dialog (`docs/screenshots/QtQuick-Preferences.png`).
  - Live theme switching (`docs/screenshots/QtQuick-Theme-Light.png` and `docs/screenshots/QtQuick-Theme-HighContrast.png`).
  - Crosshair rendering (`docs/screenshots/QtQuick-Grid-Crosshairs.png`).
  - Locale-aware number formatting in `pt-BR` and `en-US` (`docs/screenshots/QtQuick-Language-English.png`).
- The CTest suite passed 45 out of 45 tests (100%).
