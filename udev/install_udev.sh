#!/bin/bash
# Script de instalação de regras udev para Hantek 1008C no Linux / Raspberry Pi OS
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
TARGET_RULE="/etc/udev/rules.d/99-hantek1008c.rules"

echo "=== Instalador de Regras udev do LibreScope 1008C ==="

if [[ $EUID -ne 0 ]]; then
    echo "[INFO] Solicitando privilégios de superusuário (sudo)..."
    exec sudo bash "$0" "$@"
fi

echo "[1/3] Copiando regra udev para ${TARGET_RULE}..."
groupadd -f plugdev
cp "${SCRIPT_DIR}/99-hantek1008c.rules" "${TARGET_RULE}"
chmod 644 "${TARGET_RULE}"

echo "[2/3] Recarregando subsistema udev..."
if command -v udevadm >/dev/null 2>&1; then
    udevadm control --reload-rules
    udevadm trigger --subsystem-match=usb
    echo "      udev recarregado com sucesso."
else
    echo "      [AVISO] 'udevadm' não encontrado. Reinicie o serviço udev manualmente."
fi

echo "[3/3] Verificando grupos de acesso..."
CURRENT_USER="${SUDO_USER:-$(id -un)}"
if id -nG "${CURRENT_USER}" | grep -qw "plugdev"; then
    echo "      Usuário '${CURRENT_USER}' já pertence ao grupo 'plugdev'."
else
    echo "      Adicionando '${CURRENT_USER}' ao grupo 'plugdev'..."
    usermod -aG plugdev "${CURRENT_USER}"
    echo "      [AVISO] Faça logout e login novamente para aplicar a adesão ao grupo plugdev."
fi

echo ""
echo "[OK] Instalação concluída com sucesso! Conecte ou desconecte/reconecte o Hantek 1008C."
