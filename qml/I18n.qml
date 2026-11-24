pragma Singleton
import QtQuick

QtObject {
    id: i18n

    property string language: "pt-BR" // "pt-BR", "en-US", "es-ES"

    readonly property var translations: ({
        "pt-BR": {
            "funcoes": "Funções",
            "simulador": "Simulador",
            "replay": "Replay",
            "servico_local": "Serviço local",
            "iniciar": "▶ Iniciar",
            "pausar": "⏸ Pausar",
            "parar_gravacao": "Parar gravação",
            "conectar": "Conectar",
            "single": "Single",
            "taxa": "Taxa:",
            "por_canal": " por canal",
            "cursores": "Cursores 📐",
            "analises": "Análises 🔬",
            "diagnostico": "Diagnóstico 🚗",
            "gerador": "Gerador ⚡",
            "sessao": "Sessão 💾",
            "relatorio": "Relatório 📄",
            "abrir": "Abrir...",
            "aquisicao": "Aquisição",
            "gravando": "Gravando",
            "conectado": "Conectado",
            "desconectado": "Desconectado",
            "kiosk": "Kiosk",
            "janela": "Janela",
            "canais_analogicos": "Canais Analógicos",
            "disparo": "Disparo",
            "subida": "Subida ↗",
            "descida": "Descida ↘",
            "diagnostico_banner": "Diagnóstico:",
            "aguardando_sinal": "Aguardando sinal...",
            "preferencias": "Preferências ⚙"
        },
        "en-US": {
            "funcoes": "Functions",
            "simulador": "Simulator",
            "replay": "Replay",
            "servico_local": "Local service",
            "iniciar": "▶ Run",
            "pausar": "⏸ Pause",
            "parar_gravacao": "Stop recording",
            "conectar": "Connect",
            "single": "Single",
            "taxa": "Rate:",
            "por_canal": " per channel",
            "cursores": "Cursors 📐",
            "analises": "Analysis 🔬",
            "diagnostico": "Diagnosis 🚗",
            "gerador": "Generator ⚡",
            "sessao": "Session 💾",
            "relatorio": "Report 📄",
            "abrir": "Open...",
            "aquisicao": "Acquisition",
            "gravando": "Recording",
            "conectado": "Connected",
            "desconectado": "Disconnected",
            "kiosk": "Kiosk",
            "janela": "Window",
            "canais_analogicos": "Analog Channels",
            "disparo": "Trigger",
            "subida": "Rising ↗",
            "descida": "Falling ↘",
            "diagnostico_banner": "Diagnosis:",
            "aguardando_sinal": "Waiting for signal...",
            "preferencias": "Preferences ⚙"
        },
        "es-ES": {
            "funcoes": "Funciones",
            "simulador": "Simulador",
            "replay": "Reproducción",
            "servico_local": "Servicio local",
            "iniciar": "▶ Iniciar",
            "pausar": "⏸ Pausar",
            "parar_gravacao": "Detener grabación",
            "conectar": "Conectar",
            "single": "Único",
            "taxa": "Tasa:",
            "por_canal": " por canal",
            "cursores": "Cursores 📐",
            "analises": "Análisis 🔬",
            "diagnostico": "Diagnóstico 🚗",
            "gerador": "Generador ⚡",
            "sessao": "Sesión 💾",
            "relatorio": "Informe 📄",
            "abrir": "Abrir...",
            "aquisicao": "Adquisición",
            "gravando": "Grabando",
            "conectado": "Conectado",
            "desconectado": "Desconectado",
            "kiosk": "Kiosco",
            "janela": "Ventana",
            "canais_analogicos": "Canales Analógicos",
            "disparo": "Disparo",
            "subida": "Subida ↗",
            "descida": "Bajada ↘",
            "diagnostico_banner": "Diagnóstico:",
            "aguardando_sinal": "Esperando señal...",
            "preferencias": "Preferencias ⚙"
        }
    })

    function tr(key, fallback) {
        const langMap = translations[language] || translations["pt-BR"]
        if (langMap && langMap[key] !== undefined) return langMap[key]
        return fallback !== undefined ? fallback : key
    }

    function formatNumber(num, decimals) {
        if (!isFinite(num)) return "—"
        const d = (decimals !== undefined) ? decimals : 2
        const s = Number(num).toFixed(d)
        if (language === "en-US") return s
        return s.replace(".", ",")
    }

    function channelRateText(hz) {
        if (!(hz > 0)) return "—"
        const scale = hz >= 1000000 ? 1000000 : hz >= 1000 ? 1000 : 1
        const unit = scale === 1000000 ? " MSa/s" : scale === 1000 ? " kSa/s" : " Sa/s"
        const val = formatNumber(hz / scale, scale === 1 ? 0 : (scale === 1000 ? 1 : 2))
        return val + unit + tr("por_canal", " por canal")
    }
}
