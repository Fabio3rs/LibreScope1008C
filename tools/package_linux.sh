#!/bin/bash
# Script de empacotamento e distribuicao para Linux x86_64 e Raspberry Pi OS (ARM64)
set -euo pipefail

BUILD_DIR="${1:-build}"
DIST_DIR="${2:-dist/librescope1008c-linux}"

echo "=== LibreScope 1008C - Linux Packaging Script (G39) ==="

mkdir -p "${DIST_DIR}/bin"
mkdir -p "${DIST_DIR}/share/librescope/Hantek1008C/Auto/wfm"
mkdir -p "${DIST_DIR}/share/librescope/udev"
mkdir -p "${DIST_DIR}/share/applications"
mkdir -p "${DIST_DIR}/share/icons/hicolor/scalable/apps"

echo "[1/4] Copiando binarios compilados..."
cp "${BUILD_DIR}/hantek_quick" "${DIST_DIR}/bin/"
cp "${BUILD_DIR}/librescope_acqd" "${DIST_DIR}/bin/"
cp "${BUILD_DIR}/hantek_cli" "${DIST_DIR}/bin/"
cp "${BUILD_DIR}/librescope_doctor" "${DIST_DIR}/bin/"
cp "${BUILD_DIR}/librescope_export" "${DIST_DIR}/bin/"
cp "${BUILD_DIR}/librescope_recovery" "${DIST_DIR}/bin/"
chmod +x "${DIST_DIR}/bin/"*

echo "[2/4] Copiando presets automotivos e regras udev..."
cp Hantek1008C/Auto/wfm/*.amr "${DIST_DIR}/share/librescope/Hantek1008C/Auto/wfm/"
cp udev/* "${DIST_DIR}/share/librescope/udev/"

echo "[3/4] Criando desktop entry para integracao com o sistema..."
cat << 'EOF' > "${DIST_DIR}/share/applications/librescope.desktop"
[Desktop Entry]
Name=LibreScope 1008C
Comment=Osciloscópio Automotivo de 8 Canais e Datalogger de Alta Precisão
Exec=hantek_quick
Icon=librescope
Terminal=false
Type=Application
Categories=Development;Engineering;Electronics;
Keywords=Oscilloscope;Hantek;1008C;Automotive;DAQ;
EOF

echo "[4/4] Gerando arquivo tarball compactado..."
tar -czf "dist/LibreScope1008C-v1.0.0-linux-$(uname -m).tar.gz" -C dist "$(basename "${DIST_DIR}")"

echo "[OK] Pacote Linux gerado com sucesso em dist/LibreScope1008C-v1.0.0-linux-$(uname -m).tar.gz"
