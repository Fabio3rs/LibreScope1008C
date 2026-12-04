#pragma once

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QStandardPaths>
#include <QSettings>
#include <QTimer>
#include <QUrl>
#include <QUuid>

#include "hantek/presentation/oscilloscope_controller.hpp"

namespace hantek::qml {

class UsbCalibrationTool : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(QUrl savedProfile READ savedProfile NOTIFY savedProfileChanged)

public:
    explicit UsbCalibrationTool(presentation::OscilloscopeController& scope, QObject* parent = nullptr)
        : QObject(parent), scope_(scope) {
        const auto last = QSettings().value("calibration/lastProfile").toString();
        if (QFileInfo(last).isFile()) {
            saved_ = QUrl::fromLocalFile(last);
        }
        poll_.setSingleShot(true);
        poll_.setInterval(250);
        connect(&poll_, &QTimer::timeout, this, [this] { check(false); });
    }

    bool busy() const { return busy_; }
    QString message() const { return message_; }
    QUrl savedProfile() const { return saved_; }
    Q_INVOKABLE QString localPath(const QUrl& url) const { return url.toLocalFile(); }

    Q_INVOKABLE void measure(const QUrl& input, int channel, int range, double volts, bool temperature = false) {
        if (busy_ || (channel && !input.isLocalFile())) {
            return;
        }
        const auto appData = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        const auto directory = QDir(appData).filePath(QStringLiteral("calibration"));
        if (appData.isEmpty() || !QDir().mkpath(directory)) {
            finish(false, tr("Não foi possível criar a pasta dos perfis."));
            return;
        }
        output_ = QUrl::fromLocalFile(QDir(directory).filePath(QUuid::createUuid().toString(QUuid::WithoutBraces) + ".json"));
        busy_ = true;
        message_ = temperature ? tr("Consultando a temperatura…") : channel ? tr("Atualizando o zero e medindo a referência…")
                           : tr("Medindo o zero dos oito canais nas três faixas…");
        emit changed();
        scope_.measure_usb_calibration(input.toLocalFile(), output_.toLocalFile(), channel, range, volts, reply(), temperature);
    }

    Q_INVOKABLE void checkTemperature(const QUrl& profile) {
        if (profile.isLocalFile()) {
            measure(profile, 0, 0, 0, true);
        }
    }

    Q_INVOKABLE void cancel() {
        if (busy_) {
            poll_.stop();
            message_ = tr("Cancelando e restaurando as entradas…");
            emit changed();
            check(true);
        }
    }

    Q_INVOKABLE QString coverage(const QUrl& profile, int channel, int range) const {
        QFile file(profile.toLocalFile());
        if (channel < 1 || channel > 8 || range < 1 || range > 3 ||
            !file.open(QIODevice::ReadOnly)) {
            return {};
        }
        const auto curves = QJsonDocument::fromJson(file.read(32769)).object()["curves"].toArray();
        const auto points = curves.at(range - 1).toArray().at(channel - 1).toArray();
        if (points.isEmpty()) {
            return tr("Zero e escala linear");
        }
        const auto minimum = points.first().toArray().at(1).toDouble();
        const auto maximum = points.last().toArray().at(1).toDouble();
        if (minimum >= 0 || maximum <= 0) {
            return tr("Falta um ponto do outro lado de 0 V");
        }
        return tr("Curva medida de %L1 a %L2 V").arg(minimum).arg(maximum);
    }

    Q_INVOKABLE void exportProfile(const QUrl& source, const QUrl& destination) {
        message_ = source.isLocalFile() && destination.isLocalFile() &&
                   QFile::copy(source.toLocalFile(), destination.toLocalFile())
            ? tr("Perfil exportado.") : tr("Escolha um arquivo de destino novo.");
        emit changed();
    }

signals:
    void changed();
    void savedProfileChanged();

private:
    presentation::OscilloscopeController::UsbCalibrationReply reply() {
        return [self = QPointer(this)](bool busy, bool saved, const QString& error) {
            if (!self) {
                return;
            }
            if (busy) {
                self->poll_.start();
            } else {
                self->finish(saved, error);
            }
        };
    }

    void check(bool cancel) {
        scope_.get_usb_calibration(output_.toLocalFile(), cancel, reply());
    }

    void finish(bool saved, const QString& error) {
        poll_.stop();
        busy_ = false;
        if (saved) {
            saved_ = output_;
            QSettings().setValue("calibration/lastProfile", saved_.toLocalFile());
            emit savedProfileChanged();
        }
        message_ = saved ? tr("Medição salva. Selecione Usar perfil para aplicá-la.")
                         : (error.isEmpty() ? tr("A medição não foi concluída.") : error);
        emit changed();
    }

    presentation::OscilloscopeController& scope_;
    QTimer poll_;
    bool busy_{};
    QString message_;
    QUrl output_;
    QUrl saved_;
};

} // namespace hantek::qml
